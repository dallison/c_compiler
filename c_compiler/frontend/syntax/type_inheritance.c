//
//  type_inheritance.c
//  c_compiler
//
#include "type_class_internal.h"
#include "type_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include <assert.h>
#include "concepts.h"
#include "constexpr.h"
#include "dstring.h"
#include "expr_evaluator.h"
#include "expr_parser.h"
#include "expr_semantics.h"
#include "reflection_semantics.h"
#include "statement_semantics.h"
#include "statement_parser.h"
#include "symbol_table.h"
#include "syntax.h"
#include "semantics.h"
#include "compiler.h"
#include "errors.h"
#include "debug.h"
#include "rtti.h"
#include "set.h"

static bool CXXMemberFunctionSignaturesMatch(Syntax* syntax, TypeRecord* a,
                                             TypeRecord* b,
                                             bool allow_dependent);

bool StructHasBaseStruct(Struct* str, Struct* target, int* offset) {
  if (str == NULL || target == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    if (base_struct == target) {
      if (offset != NULL) {
        *offset = base->byte_offset;
      }
      return true;
    }
    int nested_offset = 0;
    if (StructHasBaseStruct(base_struct, target, &nested_offset)) {
      if (offset != NULL) {
        *offset = base->byte_offset + nested_offset;
      }
      return true;
    }
  }
  return false;
}

bool StructHasBaseType(Syntax* syntax, Struct* str, TypeRecord* target,
                              int* offset) {
  if (str == NULL || target == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL) {
      continue;
    }
    TypeRecord* base_type =
        TypeMaterializeClassTemplateSpecialization(syntax, base->type);
    bool matches = TypeEqual(base_type, target);
    if (matches) {
      if (offset != NULL) {
        *offset = base->byte_offset;
      }
      if (base_type != base->type) {
        TypeRecordDelete(base_type);
      }
      return true;
    }
    if (TypeIsStructOrUnion(base_type) && base_type->info.struct_info != NULL) {
      int nested_offset = 0;
      if (StructHasBaseType(syntax, base_type->info.struct_info, target,
                            &nested_offset)) {
        if (offset != NULL) {
          *offset = base->byte_offset + nested_offset;
        }
        if (base_type != base->type) {
          TypeRecordDelete(base_type);
        }
        return true;
      }
    }
    if (base_type != base->type) {
      TypeRecordDelete(base_type);
    }
  }
  return false;
}

static CXXAccess ParseBaseAccess(TypeParser* parser, bool is_class) {
  if (LexMatch(parser->lex, TOK(public))) {
    return kAccessPublic;
  }
  if (LexMatch(parser->lex, TOK(protected))) {
    return kAccessProtected;
  }
  if (LexMatch(parser->lex, TOK(private))) {
    return kAccessPrivate;
  }
  return is_class ? kAccessPrivate : kAccessPublic;
}

bool ParseCXXClassFinalSpecifier(TypeParser* parser) {
  if (!CompilerIsCXX() || !LexLookingAt(parser->lex, TOK(identifier)) ||
      !StringEqual(&parser->lex->spelling, "final")) {
    return false;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  if (LexLookingAt(parser->lex, TOK(lbrace)) ||
      LexLookingAt(parser->lex, TOK(colon))) {
    LexCheckpointDestruct(&checkpoint);
    return true;
  }
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return false;
}

void ParseCXXBaseSpecifiers(TypeParser* parser, Vector* bases,
                                   bool is_union, bool is_class) {
  if (!CompilerIsCXX() || is_union || !LexMatch(parser->lex, TOK(colon))) {
    return;
  }
  do {
    bool is_virtual = false;
    if (LexMatch(parser->lex, TOK(virtual))) {
      is_virtual = true;
    }
    CXXAccess access = ParseBaseAccess(parser, is_class);
    if (LexMatch(parser->lex, TOK(virtual))) {
      is_virtual = true;
    }
    TypeRecord* base_type = NULL;
    if (CompilerCXXAtLeast(kLanguageStandardCXX26) &&
        LexLookingAt(parser->lex, TOK(splice_open))) {
      SourceLocation location = parser->lex->current_token_location;
      LexNextToken(parser->lex);
      ASTNode* reflection =
          SyntaxParseExpression(parser->syntax, TC(spliceclose));
      SyntaxNeedBracket(parser->syntax, TOK(splice_close), TC(type));
      base_type = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
      TypeMutableDependent(base_type)->dependent_splice_expr =
          NewSpliceASTNode(reflection, kSpliceBase, location);
      // The class is laid out as soon as its body is parsed, so a splice that
      // does not depend on a template parameter names its base right away.
      if (!parser->syntax->parsing_template_declaration &&
          parser->syntax->current_template_parameter_count == 0) {
        base_type = SemanticResolveDependentSpliceType(base_type, NULL);
        if (TypeDependentOf(base_type)->dependent_splice_expr != NULL) {
          // Diagnosed; leave the base out.
          TypeRecordDelete(base_type);
          continue;
        }
      }
    } else {
      base_type = TypeParserParseType(parser, true);
    }
    if (!parser->syntax->parsing_template_declaration &&
        parser->syntax->current_template_parameter_count == 0) {
      // `Owner<Args>::type` still reports as template-dependent because of
      // `dependent_member_name`, even when Args are concrete.  Materialize
      // so a base such as `MakeDependent<Base, Ns...>::type` becomes Base.
      TypeRecord* materialized_base =
          TypeMaterializeClassTemplateSpecialization(parser->syntax, base_type);
      if (materialized_base != base_type) {
        TypeRecordDelete(base_type);
        base_type = materialized_base;
      }
    }
    bool is_pack_expansion = CompilerIsCXX() &&
                             LexMatch(parser->lex, TOK(ellipsis));
    int placeholder_index = -1;
    bool is_template_parameter_base =
        TypeIsTemplateParameterPlaceholder(base_type, &placeholder_index);
    bool pack_expansion_names_pack =
        CurrentTemplateParameterIsPack(parser->syntax, placeholder_index) ||
        TypeContainsParameterPack(parser->syntax, base_type);
    if (is_pack_expansion && !pack_expansion_names_pack) {
      SyntaxError(parser->syntax,
                  "base class pack expansion requires a template parameter pack");
      TypeRecordDelete(base_type);
      continue;
    }
    if (!is_pack_expansion && base_type != NULL &&
        TypeContainsUnexpandedParameterPack(parser->syntax, base_type)) {
      SyntaxError(parser->syntax,
                  "base specifier contains an unexpanded parameter pack; "
                  "add '...' to expand it");
      TypeRecordDelete(base_type);
      continue;
    }
    bool allow_dependent_pack_base =
        is_pack_expansion && pack_expansion_names_pack;
    bool is_dependent_named_base =
        base_type != NULL &&
        (TypeContainsTemplateParameter(base_type) ||
         (base_type->template_origin != NULL &&
          base_type->template_arguments != NULL));
    if (base_type == NULL ||
        (!is_template_parameter_base && !allow_dependent_pack_base &&
         !is_dependent_named_base &&
         (!TypeIsStructOrUnion(base_type) ||
          base_type->info.struct_info == NULL))) {
      SyntaxError(parser->syntax, "base class must be a class or struct type");
      TypeRecordDelete(base_type);
      continue;
    }
    Struct* base_struct =
        TypeIsStructOrUnion(base_type) ? base_type->info.struct_info : NULL;
    if (!is_template_parameter_base && !allow_dependent_pack_base &&
        !TypeContainsTemplateParameter(base_type) &&
        (base_struct == parser->syntax->cxx_class_head ||
         base_struct == parser->cxx_member_owner)) {
      SyntaxError(parser->syntax, "recursive base class");
      TypeRecordDelete(base_type);
      continue;
    }
    if (!is_template_parameter_base && !allow_dependent_pack_base &&
        SyntaxRejectIncompleteObjectType(parser->syntax, base_type, true,
                                         "Base class has incomplete type "
                                         "'%s'")) {
      TypeRecordDelete(base_type);
      continue;
    }
    if (!is_template_parameter_base && base_struct != NULL &&
        base_struct->is_final) {
      const char* base_name =
          base_struct->tag_name != NULL
              ? base_struct->tag_name->value
              : "<anonymous>";
      SyntaxError(parser->syntax, "cannot derive from final base class %s",
                  base_name);
    }
    if (!is_template_parameter_base && !allow_dependent_pack_base &&
        TypeIsStructOrUnion(base_type)) {
      TypeRecordCalculateSize(base_type);
    }
    CXXBaseSpecifier* base =
        NewCXXBaseSpecifier(base_type, access, is_virtual);
    base->is_pack_expansion = is_pack_expansion;
    VectorAppend(bases, base);
    // `base_type` was returned with refs==0 (a fresh, unowned copy) and
    // NewCXXBaseSpecifier took the single owning reference for the base
    // specifier.  Do NOT release it here: doing so would drop the count back to
    // zero and free the record while the base specifier still points at it.
    // That is harmless for bases whose distinguishing state lives on a
    // registered struct, but for a deferred dependent template-id base (e.g.
    // `integral_constant<size_t, N>` parsed inside a class template) the
    // template arguments live only on this record, so freeing it silently
    // dropped them and broke later instantiation of the derived template.
  } while (LexMatch(parser->lex, TOK(comma)));
}

void LayoutCXXBaseSpecifiers(Struct* str) {
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->is_virtual) {
      continue;
    }
    if (base->type == NULL || !TypeIsStructOrUnion(base->type)) {
      continue;
    }
    // A class-template base can finish instantiation after this base
    // specifier's TypeRecord cached an intermediate size.  Synchronize it from
    // the authoritative Struct before using it to advance the derived layout.
    TypeRecordCalculateSize(base->type);
    AlignNextOffset(str, base->type);
    base->byte_offset = str->next_offset;
    int base_size = base->type->size;
    if (TypeIsStructOrUnion(base->type) &&
        base->type->info.struct_info != NULL) {
      base_size = base->type->info.struct_info->non_virtual_size;
    }
    if (!str->is_union) {
      str->next_offset += base_size;
      str->size = str->next_offset;
    } else if (base->type->size > str->size) {
      str->size = base->type->size;
    }
  }
}

static bool SameStructType(TypeRecord* left, TypeRecord* right) {
  return left != NULL && right != NULL && TypeIsStructOrUnion(left) &&
         TypeIsStructOrUnion(right) && left->info.struct_info != NULL &&
         left->info.struct_info == right->info.struct_info;
}

static CXXVirtualBaseInfo* FindCXXVirtualBaseInfo(Struct* str,
                                                  TypeRecord* type) {
  if (str == NULL || type == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (SameStructType(base->type, type)) {
      return base;
    }
  }
  return NULL;
}

static CXXVirtualBaseInfo* AddCXXVirtualBaseInfo(Struct* str,
                                                 TypeRecord* type,
                                                 CXXAccess access) {
  CXXVirtualBaseInfo* existing = FindCXXVirtualBaseInfo(str, type);
  if (existing != NULL) {
    if (access == kAccessPrivate || existing->access == kAccessPrivate) {
      existing->access = kAccessPrivate;
    } else if (access == kAccessProtected ||
               existing->access == kAccessProtected) {
      existing->access = kAccessProtected;
    }
    return existing;
  }
  CXXVirtualBaseInfo* base =
      NewCXXVirtualBaseInfo(type, access, (int)str->virtual_bases.length);
  VectorAppend(&str->virtual_bases, base);
  return base;
}

static void CollectCXXVirtualBasesFromBase(Struct* str,
                                           CXXBaseSpecifier* base) {
  if (str == NULL || base == NULL || base->type == NULL ||
      !TypeIsStructOrUnion(base->type) ||
      base->type->info.struct_info == NULL) {
    return;
  }
  Struct* base_struct = base->type->info.struct_info;
  if (base->is_virtual) {
    AddCXXVirtualBaseInfo(str, base->type, base->access);
  }
  for (size_t i = 0; i < base_struct->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* inherited = base_struct->virtual_bases.value.p[i];
    AddCXXVirtualBaseInfo(str, inherited->type, inherited->access);
  }
}

void CollectCXXVirtualBases(Struct* str) {
  if (!CompilerIsCXX() || str == NULL) {
    return;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CollectCXXVirtualBasesFromBase(str, str->bases.value.p[i]);
  }
}

bool StructHasVirtualBases(Struct* str) {
  return str != NULL && str->virtual_bases.length > 0;
}

static bool TypeHasNonTrivialDestructorImpl(TypeRecord* type, Set* visited) {
  if (!CompilerIsCXX() || type == NULL) {
    return false;
  }
  while (TypeIsFixedArray(type)) {
    type = type->next;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  // Guard against cycles in the type graph (CRTP bases, self-referential
  // instantiations) which would otherwise recurse without bound.
  if (SetContains(visited, str)) {
    return false;
  }
  SetInsert(visited, str);
  bool destructor_pending = (str->pending_special_members.kinds &
                             (1u << kCXXSpecialMemberDestructor)) != 0;
  if (str->tag_name != NULL && !destructor_pending) {
    String destructor_name;
    StringInit(&destructor_name, "~");
    StringAppendString(&destructor_name, str->tag_name);
    StructMember* destructor = FindStructMember(str, &destructor_name);
    StringDestruct(&destructor_name);
    if (destructor != NULL && destructor->is_member_function &&
        destructor->symbol != NULL && destructor->symbol->type != NULL &&
        destructor->symbol->type->info.function.is_destructor) {
      FunctionInfo* info = &destructor->symbol->type->info.function;
      // A user-declared, non-defaulted destructor is user-provided (hence
      // non-trivial), and so is a virtual one.  `is_user_provided` is only set
      // on the defining declaration, which for an out-of-line definition is a
      // different symbol than the in-class member found here, so key off
      // implicit/defaulted instead.
      if ((info->is_user_declared && !info->is_defaulted) ||
          info->is_virtual) {
        return true;
      }
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && TypeHasNonTrivialDestructorImpl(base->type, visited)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base != NULL && TypeHasNonTrivialDestructorImpl(base->type, visited)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->is_member_function || member->is_static ||
        member->is_using_declaration || member->symbol == NULL) {
      continue;
    }
    if (TypeHasNonTrivialDestructorImpl(member->symbol->type, visited)) {
      return true;
    }
  }
  return false;
}

// Whether destroying an object of `type` runs any non-trivial destructor.
// Computed structurally rather than trusting a cached triviality flag, which is
// unreliable for template instantiations (it is copied verbatim from the still
// dependent primary template).  A destructor is non-trivial if the class has a
// user-provided or virtual destructor, or any base or non-static data member
// (recursively) has a non-trivial destructor.
bool TypeHasNonTrivialDestructor(TypeRecord* type) {
  Set visited;
  SetInitForPointers(&visited);
  bool result = TypeHasNonTrivialDestructorImpl(type, &visited);
  SetDestruct(&visited);
  return result;
}

void CopyCXXBaseVirtualMembers(Struct* str) {
  if (!CompilerIsCXX() || str->virtual_members.length != 0) {
    return;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    for (size_t j = 0; j < base_struct->virtual_members.length; j++) {
      VectorAppend(&str->virtual_members, base_struct->virtual_members.value.p[j]);
    }
  }
}

// True if the first polymorphic base of `str` is a non-virtual base at offset
// 0, whose vptr `str` then shares (the primary base of Itanium C++ ABI 2.4).
// Otherwise `str` needs its own vptr: a virtual call loads `__vptr` at offset 0
// of the receiver's class, and a vtable installed in a virtual or secondary
// base's vptr could not give its slots a single `this` adjustment.
static bool StructHasPrimaryBase(Struct* str) {
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type != NULL && TypeIsStructOrUnion(base->type) &&
        base->type->info.struct_info != NULL &&
        base->type->info.struct_info->virtual_members.length > 0) {
      return !base->is_virtual && base->byte_offset == 0;
    }
  }
  return false;
}

static TypeRecord* NewCXXVTableEntryType(void) {
  TypeRecord* void_type = NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  return NewPointerTo(kQualPlain, void_type);
}

static TypeRecord* NewCXXVPtrType(void) {
  TypeRecord* entry_type = NewCXXVTableEntryType();
  return NewPointerTo(kQualPlain, entry_type);
}

static TypeRecord* NewCXXVBPtrType(void) {
  TypeRecord* entry_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  return NewPointerTo(kQualPlain, entry_type);
}

void AddCXXVPtrMember(TypeParser* parser, Struct* str) {
  if (!CompilerIsCXX() || str->vptr_member != NULL ||
      str->virtual_members.length == 0 || StructHasPrimaryBase(str)) {
    return;
  }
  int ptr_size = SizeofPointer();
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    base->byte_offset += ptr_size;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member->is_static || member->is_member_function ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    member->byte_offset += ptr_size;
  }
  str->next_offset += ptr_size;
  str->current_offset += ptr_size;
  str->size += ptr_size;
  if (ptr_size > str->alignment) {
    str->alignment = ptr_size;
  }

  Symbol* symbol =
      NewSymbol("__vptr", NewCXXVPtrType(), STO(implicit));
  symbol->flags.invented = true;
  symbol->flags.is_defined = true;
  symbol->location = parser->lex->current_token_location;
  StructMember* member = NewStructMember(symbol);
  member->access = kAccessPublic;
  member->byte_offset = 0;
  member->index = str->members.length;
  str->vptr_member = member;
  VectorAppend(&str->members, member);
  StructInsertMemberIntoTables(str, member);
}

void AddCXXVBPtrMember(TypeParser* parser, Struct* str) {
  if (!CompilerIsCXX() || str == NULL || str->vbptr_member != NULL ||
      str->virtual_bases.length == 0) {
    return;
  }
  Symbol* symbol =
      NewSymbol("__vbptr", NewCXXVBPtrType(), STO(implicit));
  symbol->flags.invented = true;
  symbol->flags.is_defined = true;
  symbol->location = parser->lex->current_token_location;
  StructMember* member = NewStructMember(symbol);
  member->access = kAccessPublic;
  AlignNextOffset(str, symbol->type);
  member->byte_offset = str->next_offset;
  member->index = str->members.length;
  UpdateStructSize(str, symbol->type, str->is_union);
  str->vbptr_member = member;
  VectorAppend(&str->members, member);
  StructInsertMemberIntoTables(str, member);
}

void LayoutCXXVirtualBaseSpecifiers(Struct* str) {
  if (!CompilerIsCXX() || str == NULL || str->virtual_bases.length == 0) {
    return;
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    // As for non-virtual bases, refresh a possibly stale template
    // specialization size before appending the shared virtual-base subobject.
    TypeRecordCalculateSize(base->type);
    AlignNextOffset(str, base->type);
    base->byte_offset = str->next_offset;
    if (!str->is_union) {
      str->next_offset += base->type->size;
      str->size = str->next_offset;
    } else if (base->type->size > str->size) {
      str->size = base->type->size;
    }
  }
}

static TypeRecord* NewCXXVTableType(size_t slots) {
  TypeRecord* entry_type = NewCXXVTableEntryType();
  TypeRecord* array_type =
      NewBasicArrayTypeRecord(kQualPlain, (int)slots, false);
  TypeRecordChain(array_type, entry_type);
  TypeRecordCalculateSize(array_type);
  return array_type;
}

static bool CXXVirtualNamesCompatible(StructMember* candidate,
                                      StructMember* base_member) {
  if (candidate == NULL || candidate->symbol == NULL ||
      candidate->symbol->type == NULL || base_member == NULL ||
      base_member->symbol == NULL || base_member->symbol->type == NULL) {
    return false;
  }
  TypeRecord* candidate_func = candidate->symbol->type;
  TypeRecord* base_func = base_member->symbol->type;
  if (candidate_func->info.function.is_destructor &&
      base_func->info.function.is_destructor) {
    return true;
  }
  return StringEqualString(&candidate->symbol->name, &base_member->symbol->name);
}

static StructMember* FindCXXDeclaredOverrider(Syntax* syntax, Struct* str,
                                              StructMember* base_member) {
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* candidate = str->members.value.p[i];
    if (candidate == NULL || !candidate->is_member_function ||
        candidate->symbol == NULL || candidate->symbol->type == NULL ||
        !candidate->symbol->type->info.function.is_virtual ||
        !CXXVirtualNamesCompatible(candidate, base_member)) {
      continue;
    }
    bool allow_dependent =
        candidate->symbol->type->info.function.is_override ||
        candidate->symbol->type->info.function.is_final;
    if (CXXMemberFunctionSignaturesMatch(syntax, candidate->symbol->type,
                                         base_member->symbol->type,
                                         allow_dependent)) {
      return candidate;
    }
  }
  return NULL;
}

// The overrider of `base_member` declared on a base path from `str` (at
// `offset` within `complete`) down to the `source` subobject at
// `source_offset`; `*reaches` reports whether such a path exists.  Of the
// overriders on different paths into a shared virtual base, the one in the
// most derived class dominates ([class.virtual]/2): `Right::Name` overrides
// `Module::Name` for `Diamond : Left, Right` even though `Left` comes first.
static StructMember* FindCXXOverriderOnPath(Syntax* syntax, Struct* complete,
                                            Struct* str, int offset,
                                            Struct* source, int source_offset,
                                            StructMember* base_member,
                                            bool* reaches) {
  bool is_source = str == source && offset == source_offset;
  *reaches = is_source;
  StructMember* found = NULL;
  for (size_t i = 0; !is_source && i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    int base_offset = offset + base->byte_offset;
    if (base->is_virtual) {
      CXXVirtualBaseInfo* info = FindCXXVirtualBaseInfo(complete, base->type);
      if (info == NULL) {
        continue;
      }
      base_offset = info->byte_offset;
    }
    bool base_reaches = false;
    StructMember* base_found = FindCXXOverriderOnPath(
        syntax, complete, base->type->info.struct_info, base_offset, source,
        source_offset, base_member, &base_reaches);
    if (!base_reaches) {
      continue;
    }
    *reaches = true;
    if (found == NULL ||
        (base_found != NULL &&
         StructHasBaseStruct(
             base_found->symbol->type->info.function.cxx_member_owner,
             found->symbol->type->info.function.cxx_member_owner, NULL))) {
      found = base_found;
    }
  }
  if (!*reaches) {
    return NULL;
  }
  StructMember* declared = FindCXXDeclaredOverrider(syntax, str, base_member);
  return declared != NULL ? declared : found;
}

// The final overrider of `base_member` for the vtable of the `source`
// subobject at `source_offset` in `complete`.
static StructMember* FindCXXFinalOverrider(Syntax* syntax, Struct* complete,
                                           Struct* source, int source_offset,
                                           StructMember* base_member) {
  if (complete == NULL || base_member == NULL || base_member->symbol == NULL ||
      base_member->symbol->type == NULL) {
    return base_member;
  }
  bool reaches = false;
  StructMember* overrider =
      FindCXXOverriderOnPath(syntax, complete, complete, 0, source,
                             source_offset, base_member, &reaches);
  return overrider != NULL ? overrider : base_member;
}

static Symbol* RegisterCXXThisAdjustorThunk(TypeParser* parser, Symbol* target,
                                            int adjustment) {
  if (adjustment == 0 || target == NULL) {
    return target;
  }
  // Thunks are weak: the name must identify the target and the adjustment.
  String name;
  StringInit(&name, "__davecc_this_adjustor_");
  char suffix[64];
  snprintf(suffix, sizeof(suffix), "%s%d_", adjustment < 0 ? "m" : "",
           adjustment < 0 ? -adjustment : adjustment);
  StringAppend(&name, suffix);
  StringAppend(&name, SymbolAsmNameOrName(target));
  for (size_t i = 0; i < name.length; i++) {
    char ch = name.value[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
          (ch >= '0' && ch <= '9') || ch == '_')) {
      name.value[i] = '_';
    }
  }
  for (size_t i = 0; i < compiler->cxx_this_adjustor_thunks.length; i++) {
    CXXThisAdjustorThunk* thunk = compiler->cxx_this_adjustor_thunks.value.p[i];
    if ((thunk->target == target && thunk->this_adjustment == adjustment) ||
        StringEqualString(&thunk->thunk->name, &name)) {
      StringDestruct(&name);
      return thunk->thunk;
    }
  }
  Symbol* thunk_symbol =
      NewSymbol(name.value, TypeRecordCopy(target->type), STO(static));
  thunk_symbol->flags.invented = true;
  thunk_symbol->flags.is_defined = true;
  thunk_symbol->flags.is_weak = true;
  thunk_symbol->location = parser->lex->current_token_location;
  SyntaxAddSymbol(parser->syntax, thunk_symbol);
  StringDestruct(&name);

  CXXThisAdjustorThunk* thunk = malloc(sizeof(CXXThisAdjustorThunk));
  thunk->thunk = thunk_symbol;
  thunk->target = target;
  thunk->this_adjustment = adjustment;
  VectorAppend(&compiler->cxx_this_adjustor_thunks, thunk);
  return thunk_symbol;
}

// The vtable slot target for the destructor `member`: `member` itself, or for
// one taking the hidden complete-object flag, a static function
// `void entry(Owner* self) { self->Owner::~Owner(1); }`.
static Symbol* CXXVTableSlotTarget(TypeParser* parser, StructMember* member) {
  Symbol* destructor = member->symbol;
  if (!CXXDestructorTakesCompleteObjectFlag(destructor->type)) {
    return destructor;
  }
  String name;
  StringInit(&name, "__davecc_complete_dtor_");
  StringAppend(&name, SymbolAsmNameOrName(destructor));
  for (size_t i = 0; i < name.length; i++) {
    char ch = name.value[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
          (ch >= '0' && ch <= '9') || ch == '_')) {
      name.value[i] = '_';
    }
  }
  for (size_t i = 0; i < compiler->cxx_complete_destructor_entries.length;
       i++) {
    CXXCompleteDestructorEntry* entry =
        compiler->cxx_complete_destructor_entries.value.p[i];
    if (entry->destructor == destructor ||
        StringEqualString(&entry->entry->name, &name)) {
      StringDestruct(&name);
      return entry->entry;
    }
  }
  Struct* owner = destructor->type->info.function.cxx_member_owner;
  TypeRecord* owner_type = owner->tag_symbol->type;
  SourceLocation location = parser->lex->current_token_location;
  TypeRecord* func_type = NewFunctionTypeRecord();
  TypeRecordChain(func_type, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  Symbol* self = NewSymbol("__self",
                           NewPointerTo(kQualPlain, TypeRecordCopy(owner_type)),
                           STO(auto));
  self->flags.is_argument = true;
  self->flags.invented = true;
  self->location = location;
  self->value.arg_number = 0;
  VectorAppend(&func_type->info.function.prototype, self);

  Symbol* entry_symbol = NewSymbol(name.value, func_type, STO(static));
  StringDestruct(&name);
  entry_symbol->flags.invented = true;
  entry_symbol->flags.is_defined = true;
  entry_symbol->location = location;
  func_type->info.function.symbol = entry_symbol;
  func_type->info.function.definition = true;

  ASTNode* receiver =
      NewUnaryASTNode(AST_OP(contents), TypeRecordCopy(owner_type), location,
                      NewIdentifierASTNode(self, location));
  ASTNode* qualified = NewStructMemberASTNode(member, location);
  qualified->flags |= kASTQualifiedName;
  ((StructMemberASTNode*)qualified)->owner_type = TypeRecordCopy(owner_type);
  Vector* actuals = NewVector();
  VectorAppend(actuals, NewIntConstantASTNode(
                            1, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                            location));
  ASTNode* call = NewVectorASTNode(
      AST_OP(call), NULL, location,
      NewBinaryASTNode(AST_OP(dot), NULL, location, receiver, qualified),
      actuals);
  Vector* body = NewVector();
  VectorAppend(body, NewExpressionStatementASTNode(call, location));
  func_type->info.function.body = NewCompoundStatementASTNode(body, location);
  SyntaxAddSymbol(parser->syntax, entry_symbol);

  CXXCompleteDestructorEntry* entry =
      malloc(sizeof(CXXCompleteDestructorEntry));
  entry->entry = entry_symbol;
  entry->destructor = destructor;
  entry->compiled = false;
  VectorAppend(&compiler->cxx_complete_destructor_entries, entry);
  return entry_symbol;
}

static TypeRecord* NewCXXVBTableType(size_t slots) {
  TypeRecord* entry_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  TypeRecord* array_type =
      NewBasicArrayTypeRecord(kQualPlain, (int)slots, false);
  TypeRecordChain(array_type, entry_type);
  TypeRecordCalculateSize(array_type);
  return array_type;
}

bool CXXStructHasPureVirtualMember(Struct* str) {
  if (!CompilerIsCXX() || str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->virtual_members.length; i++) {
    StructMember* member = str->virtual_members.value.p[i];
    if (member != NULL && member->symbol != NULL &&
        TypeIsFunction(member->symbol->type) &&
        member->symbol->type->info.function.is_pure_virtual) {
      return true;
    }
  }
  return false;
}

void UpdateCXXAbstractStatus(Struct* str) {
  str->is_abstract = CXXStructHasPureVirtualMember(str);
}

// Finds, along a base path from `str` at `offset` within `complete` down to the
// `source` subobject at `source_offset`, the offset of the `owner` subobject on
// that path (`owner_offset` is -1 until the path reaches `owner`).  Virtual
// bases sit at their offsets in `complete`.
static bool CXXFindOwnerOffsetOnPath(Struct* complete, Struct* str, int offset,
                                     Struct* source, int source_offset,
                                     Struct* owner, int owner_offset,
                                     int* out) {
  if (str == owner) {
    owner_offset = offset;
  }
  if (str == source && offset == source_offset) {
    if (owner_offset < 0) {
      return false;
    }
    *out = owner_offset;
    return true;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    int base_offset = offset + base->byte_offset;
    if (base->is_virtual) {
      CXXVirtualBaseInfo* info = FindCXXVirtualBaseInfo(complete, base->type);
      if (info == NULL) {
        continue;
      }
      base_offset = info->byte_offset;
    }
    if (CXXFindOwnerOffsetOnPath(complete, base->type->info.struct_info,
                                 base_offset, source, source_offset, owner,
                                 owner_offset, out)) {
      return true;
    }
  }
  return false;
}

// The `this` adjustment for the vtable of the `source` subobject at
// `source_offset` in `complete` to reach final overrider `overrider`, which
// expects the subobject of its own class through which `source` is inherited.
static int CXXThisAdjustmentForOverrider(Struct* complete, Struct* source,
                                         int source_offset,
                                         StructMember* overrider) {
  Struct* owner = overrider->symbol->type->info.function.cxx_member_owner;
  int owner_offset = 0;
  if (owner != NULL &&
      CXXFindOwnerOffsetOnPath(complete, complete, 0, source, source_offset,
                               owner, -1, &owner_offset)) {
    return owner_offset - source_offset;
  }
  return owner == complete ? -source_offset : 0;
}

static Symbol* RegisterCXXVTableForSubobject(TypeParser* parser,
                                             Struct* complete,
                                             Struct* source,
                                             int source_offset,
                                             bool in_virtual_base) {
  if (!CompilerIsCXX() || complete == NULL || source == NULL ||
      source->virtual_members.length == 0 || complete->tag_name == NULL ||
      source->tag_name == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < complete->vtable_symbols.length; i++) {
    CXXVTableInfo* info = complete->vtable_symbols.value.p[i];
    if (info->source == source && info->source_offset == source_offset) {
      return info->symbol;
    }
  }

  String name;
  StringInit(&name, "__davecc_vtbl_");
  AppendCXXVTableClassName(&name, complete);
  if (!(complete == source && source_offset == 0)) {
    StringAppend(&name, "_");
    AppendCXXVTableClassName(&name, source);
    StringAppend(&name, "_");
    char offset_suffix[32];
    snprintf(offset_suffix, sizeof(offset_suffix), "%d", source_offset);
    StringAppend(&name, offset_suffix);
  }
  // The vtable carries two RTTI header entries (offset_to_top and a pointer to
  // the complete object's type_info) immediately before the function pointers.
  // __vptr still points at the first function pointer (entry index 2) so that
  // virtual_index-based dispatch is unchanged.
  Symbol* symbol = NewSymbol(name.value,
                             NewCXXVTableType(source->virtual_members.length + 2),
                             STO(static));
  bool shared = !CXXStructIsTranslationUnitLocal(complete);
  symbol->flags.invented = true;
  symbol->flags.is_defined = true;
  symbol->flags.is_weak = shared;
  symbol->location = parser->lex->current_token_location;
  SyntaxAddSymbol(parser->syntax, symbol);
  if (complete == source && source_offset == 0) {
    complete->vtable_symbol = symbol;
  }
  StringDestruct(&name);

  InitializedStaticVariable* var = malloc(sizeof(InitializedStaticVariable));
  var->symbol = symbol;
  // Vtables are ODR entities. Inline/template constructors can be selected
  // from a different translation unit, so their referenced tables must use
  // coalescible external linkage rather than translation-unit-local symbols,
  // unless the class itself is local to this translation unit.
  var->is_global = shared;
  var->is_weak = shared;
  var->size = symbol->type->size;
  var->alignment = TypeRecordAlignment(symbol->type->next);
  VectorInit(&var->initializers);
  var->is_tls = false;
  var->is_local = false;

  int ptr_size = SizeofPointer();
  // Header entry 0: offset_to_top -- the byte distance from this subobject's
  // vptr back to the most-derived object (0 for the primary table).
  Initializer* ott = calloc(1, sizeof(Initializer));
  ott->offset = 0;
  switch (ptr_size) {
    case 8:
      ott->type = kInitTypeLong;
      ott->value._long = (uint64_t)(int64_t)(-source_offset);
      break;
    case 2:
      ott->type = kInitTypeHalf;
      ott->value.half = (uint16_t)(-source_offset);
      break;
    default:
      ott->type = kInitTypeWord;
      ott->value.word = (uint32_t)(-source_offset);
      break;
  }
  VectorAppend(&var->initializers, ott);
  // Header entry 1: pointer to the complete object's type_info.
  TypeRecord* complete_type = NewTypeRecord(kTypeStruct, kQualPlain);
  TypeRecordSetStructInfo(complete_type, complete);
  TypeRecordCalculateSize(complete_type);
  Symbol* type_info = RttiGetTypeInfoSymbol(complete_type);
  Initializer* ti = calloc(1, sizeof(Initializer));
  ti->offset = (int32_t)ptr_size;
  if (type_info != NULL) {
    ti->type = kInitTypeSymbol;
    ti->value.symbol = type_info;
  } else {
    ti->type = (ptr_size == 8) ? kInitTypeLong : kInitTypeWord;
    ti->value._long = 0;
  }
  VectorAppend(&var->initializers, ti);

  for (size_t i = 0; i < source->virtual_members.length; i++) {
    StructMember* member = source->virtual_members.value.p[i];
    member = FindCXXFinalOverrider(parser->syntax, complete, source,
                                   source_offset, member);
    if (member == NULL || member->symbol == NULL) {
      continue;
    }
    Initializer* init = calloc(1, sizeof(Initializer));
    init->offset = (int32_t)((i + 2) * SizeofPointer());
    if (member->symbol->type->info.function.is_pure_virtual) {
      if (SizeofPointer() == 8) {
        init->type = kInitTypeLong;
        init->value._long = 0;
      } else {
        init->type = kInitTypeWord;
        init->value.word = 0;
      }
    } else {
      init->type = kInitTypeSymbol;
      int adjustment = CXXThisAdjustmentForOverrider(complete, source,
                                                     source_offset, member);
      init->value.symbol = RegisterCXXThisAdjustorThunk(
          parser, CXXVTableSlotTarget(parser, member), adjustment);
    }
    VectorAppend(&var->initializers, init);
  }
  VectorAppend(&compiler->initialized_static_variables, var);
  CompilerRegisterLazyCXXStatic(var);
  CXXVTableInfo* info = malloc(sizeof(CXXVTableInfo));
  info->source = source;
  info->source_offset = source_offset;
  info->symbol = symbol;
  info->in_virtual_base = in_virtual_base;
  VectorAppend(&complete->vtable_symbols, info);
  return symbol;
}

static void RegisterCXXVSubobjectTables(TypeParser* parser,
                                        Struct* complete,
                                        Struct* source,
                                        int source_offset,
                                        bool in_virtual_base) {
  if (source == NULL) {
    return;
  }
  if (source->virtual_members.length > 0) {
    RegisterCXXVTableForSubobject(parser, complete, source, source_offset,
                                  in_virtual_base);
  }
  for (size_t i = 0; i < source->bases.length; i++) {
    CXXBaseSpecifier* base = source->bases.value.p[i];
    if (base->is_virtual || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    RegisterCXXVSubobjectTables(parser, complete, base->type->info.struct_info,
                                source_offset + base->byte_offset,
                                in_virtual_base);
  }
}

void RegisterCXXVTable(TypeParser* parser, Struct* str) {
  if (!CompilerIsCXX() || str == NULL || str->vtable_symbol != NULL ||
      str->virtual_members.length == 0 || str->tag_name == NULL) {
    return;
  }
  RegisterCXXVSubobjectTables(parser, str, str, 0, false);
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base->type != NULL && TypeIsStructOrUnion(base->type)) {
      RegisterCXXVSubobjectTables(parser, str, base->type->info.struct_info,
                                  base->byte_offset, true);
    }
  }
}

static Symbol* RegisterCXXVBTableForSubobject(TypeParser* parser,
                                              Struct* complete,
                                              Struct* source,
                                              int source_offset) {
  if (!CompilerIsCXX() || complete == NULL || source == NULL ||
      source->virtual_bases.length == 0 || complete->tag_name == NULL ||
      source->tag_name == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < complete->vbtable_symbols.length; i++) {
    CXXVBTableInfo* info = complete->vbtable_symbols.value.p[i];
    if (info->source == source && info->source_offset == source_offset) {
      return info->symbol;
    }
  }
  String name;
  StringInit(&name, "__davecc_vbtbl_");
  AppendCXXVTableClassName(&name, complete);
  StringAppend(&name, "_");
  AppendCXXVTableClassName(&name, source);
  StringAppend(&name, "_");
  char offset_suffix[32];
  snprintf(offset_suffix, sizeof(offset_suffix), "%d", source_offset);
  StringAppend(&name, offset_suffix);
  Symbol* symbol = NewSymbol(name.value,
                             NewCXXVBTableType(source->virtual_bases.length),
                             STO(static));
  bool shared = !CXXStructIsTranslationUnitLocal(complete);
  symbol->flags.invented = true;
  symbol->flags.is_defined = true;
  symbol->flags.is_weak = shared;
  symbol->location = parser->lex->current_token_location;
  SyntaxAddSymbol(parser->syntax, symbol);
  if (complete == source && source_offset == 0) {
    complete->vbtable_symbol = symbol;
  }
  StringDestruct(&name);

  InitializedStaticVariable* var = malloc(sizeof(InitializedStaticVariable));
  var->symbol = symbol;
  var->is_global = shared;
  var->is_weak = shared;
  var->size = symbol->type->size;
  var->alignment = TypeRecordAlignment(symbol->type->next);
  VectorInit(&var->initializers);
  var->is_tls = false;
  var->is_local = false;
  for (size_t i = 0; i < source->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* source_base = source->virtual_bases.value.p[i];
    CXXVirtualBaseInfo* complete_base =
        FindCXXVirtualBaseInfo(complete, source_base->type);
    int offset = complete_base != NULL
                     ? complete_base->byte_offset - source_offset
                     : source_base->byte_offset;
    Initializer* init = calloc(1, sizeof(Initializer));
    init->offset = (int32_t)(i * (size_t)SizeofType(kTypeInt));
    init->type = kInitTypeWord;
    init->value.word = (uint32_t)offset;
    VectorAppend(&var->initializers, init);
  }
  VectorAppend(&compiler->initialized_static_variables, var);
  CompilerRegisterLazyCXXStatic(var);

  CXXVBTableInfo* info = malloc(sizeof(CXXVBTableInfo));
  info->source = source;
  info->source_offset = source_offset;
  info->symbol = symbol;
  VectorAppend(&complete->vbtable_symbols, info);
  return symbol;
}

static void RegisterCXXVBSubobjectTables(TypeParser* parser,
                                         Struct* complete,
                                         Struct* source,
                                         int source_offset) {
  if (source == NULL) {
    return;
  }
  if (source->virtual_bases.length > 0) {
    RegisterCXXVBTableForSubobject(parser, complete, source, source_offset);
  }
  for (size_t i = 0; i < source->bases.length; i++) {
    CXXBaseSpecifier* base = source->bases.value.p[i];
    if (base->is_virtual || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    RegisterCXXVBSubobjectTables(parser, complete,
                                 base->type->info.struct_info,
                                 source_offset + base->byte_offset);
  }
}

void RegisterCXXVBTables(TypeParser* parser, Struct* str) {
  if (!CompilerIsCXX() || str == NULL || str->virtual_bases.length == 0 ||
      str->tag_name == NULL) {
    return;
  }
  RegisterCXXVBSubobjectTables(parser, str, str, 0);
}

Symbol* StructFindVBTableSymbol(Struct* complete, Struct* source,
                                int source_offset) {
  if (complete == NULL || source == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < complete->vbtable_symbols.length; i++) {
    CXXVBTableInfo* info = complete->vbtable_symbols.value.p[i];
    if (info->source == source && info->source_offset == source_offset) {
      return info->symbol;
    }
  }
  return NULL;
}

Symbol* StructFindVTableSymbol(Struct* complete, Struct* source,
                               int source_offset) {
  if (complete == NULL || source == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < complete->vtable_symbols.length; i++) {
    CXXVTableInfo* info = complete->vtable_symbols.value.p[i];
    if (info->source == source && info->source_offset == source_offset) {
      return info->symbol;
    }
  }
  return NULL;
}

/* A signature position that still names a template parameter cannot be
 * rejected at the template definition.  `void f() override` matches
 * `virtual T f()` once T is void, and is ill-formed only for instantiations
 * where it does not.  Positions with no template parameter stay strict, so
 * `void f(int) override` against `void f(double)` is diagnosed immediately. */
static bool CXXOverrideTypesCompatible(Syntax* syntax, TypeRecord* a,
                                      TypeRecord* b, bool allow_dependent) {
  if (TypeEqualForCXXOverride(syntax, a, b)) {
    return true;
  }
  return allow_dependent && (TypeContainsTemplateParameter(a) ||
                             TypeContainsTemplateParameter(b));
}

// Top-level cv-qualifiers on by-value parameters do not form part of a C++
// function type. Preserve qualifiers below pointers and references while
// comparing an overriding declaration with its base declaration.
static bool CXXOverrideParameterTypesCompatible(Syntax* syntax, TypeRecord* a,
                                                TypeRecord* b,
                                                bool allow_dependent) {
  if (a == NULL || b == NULL) {
    return false;
  }
  TypeRecord normalized_a = TypeRecordValue(a);
  TypeRecord normalized_b = TypeRecordValue(b);
  SetQualifiers(&normalized_a,
                GetQualifiers(&normalized_a) & ~(kQualConst | kQualVolatile));
  SetQualifiers(&normalized_b,
                GetQualifiers(&normalized_b) & ~(kQualConst | kQualVolatile));
  return CXXOverrideTypesCompatible(syntax, &normalized_a, &normalized_b,
                                    allow_dependent);
}

bool CXXDestructorTakesCompleteObjectFlag(TypeRecord* func) {
  return func != NULL && TypeIsFunction(func) &&
         func->info.function.is_destructor &&
         StructHasVirtualBases(func->info.function.cxx_member_owner);
}

static bool CXXMemberFunctionSignaturesMatch(Syntax* syntax, TypeRecord* a,
                                             TypeRecord* b,
                                             bool allow_dependent) {
  // Only the hidden complete-object flag can tell destructors' types apart.
  if (TypeIsFunction(a) && TypeIsFunction(b) &&
      a->info.function.is_destructor && b->info.function.is_destructor) {
    return true;
  }
  if (!TypeIsFunction(a) || !TypeIsFunction(b) ||
      !CXXOverrideTypesCompatible(syntax, a->next, b->next, allow_dependent) ||
      a->info.function.is_const_member != b->info.function.is_const_member ||
      a->info.function.is_volatile_member !=
          b->info.function.is_volatile_member ||
      a->info.function.ref_qualifier != b->info.function.ref_qualifier) {
    return false;
  }
  size_t a_first = a->info.function.cxx_member_owner != NULL ? 1 : 0;
  size_t b_first = b->info.function.cxx_member_owner != NULL ? 1 : 0;
  if (a->info.function.prototype.length - a_first !=
      b->info.function.prototype.length - b_first) {
    return false;
  }
  for (size_t i = 0; i < a->info.function.prototype.length - a_first; i++) {
    Symbol* a_arg = a->info.function.prototype.value.p[i + a_first];
    Symbol* b_arg = b->info.function.prototype.value.p[i + b_first];
    if (!CXXOverrideParameterTypesCompatible(
            syntax, a_arg->type, b_arg->type, allow_dependent)) {
      return false;
    }
  }
  return true;
}

static bool CXXBaseMemberFunctionMatches(Syntax* syntax, TypeRecord* derived,
                                         TypeRecord* base_type,
                                         TypeRecord* base_func) {
  TypeRecord* subst = NULL;
  TypeRecord* compared = base_func;
  if (base_type != NULL && base_type->template_arguments != NULL &&
      TypeContainsTemplateParameter(base_func)) {
    subst = TypeSubstituteTemplateType(syntax, base_func,
                                       base_type->template_arguments);
    if (subst != NULL) {
      compared = subst;
    }
  }
  /* `override` on a class template is checked again when the class is
   * instantiated.  Until then a dependent base signature (Result vs void)
   * is a possible match, not a diagnostic. */
  bool allow_dependent =
      derived != NULL && TypeIsFunction(derived) &&
      (derived->info.function.is_override || derived->info.function.is_final);
  bool match = CXXMemberFunctionSignaturesMatch(syntax, derived, compared,
                                                allow_dependent);
  if (subst != NULL) {
    TypeRecordDelete(subst);
  }
  return match;
}

// Searches a base graph for a matching virtual while tolerating malformed or
// partially instantiated base cycles. Valid C++ inheritance is acyclic, but a
// dependent specialization can transiently point back to an owner while its
// bases are being rebuilt; revisiting it must not recurse indefinitely.
static StructMember* FindCXXBaseVirtualOverrideRec(
    Syntax* syntax, Struct* str, StructMember* member, Vector* visited) {
  if (str == NULL || member == NULL || member->symbol == NULL ||
      !member->is_member_function) {
    return NULL;
  }
  for (size_t i = 0; i < visited->length; i++) {
    if (visited->value.p[i] == str) {
      return NULL;
    }
  }
  VectorAppend(visited, str);
  TypeRecord* func = member->symbol->type;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    String destructor_name = {0};
    StructMember* base_member = NULL;
    if (base_struct->pending_special_members.kinds != 0) {
      // Only a class without virtual functions leaves its special members
      // pending, so none of its own members can be overridden; looking the
      // name up would only declare them.
    } else if (func->info.function.is_destructor) {
      StringInit(&destructor_name, "~");
      StringAppendString(&destructor_name, base_struct->tag_name);
      base_member = FindStructMember(base_struct, &destructor_name);
    } else {
      base_member = FindStructMember(base_struct, &member->symbol->name);
    }
    for (StructMember* candidate = base_member; candidate != NULL;
         candidate = candidate->overload_next) {
      if (candidate->is_member_function &&
          candidate->symbol->type->info.function.is_virtual &&
          CXXBaseMemberFunctionMatches(syntax, member->symbol->type,
                                       base->type, candidate->symbol->type)) {
        if (destructor_name.value != NULL) {
          StringDestruct(&destructor_name);
        }
        return candidate;
      }
    }
    if (destructor_name.value != NULL) {
      StringDestruct(&destructor_name);
    }
    StructMember* nested =
        FindCXXBaseVirtualOverrideRec(syntax, base_struct, member, visited);
    if (nested != NULL) {
      return nested;
    }
  }
  return NULL;
}

// Entry point for virtual-override lookup; owns the per-search cycle guard.
static StructMember* FindCXXBaseVirtualOverride(Syntax* syntax, Struct* str,
                                                StructMember* member) {
  Vector visited;
  VectorInit(&visited);
  StructMember* result =
      FindCXXBaseVirtualOverrideRec(syntax, str, member, &visited);
  VectorDestruct(&visited);
  return result;
}

int CXXBaseOffsetForMember(Struct* str, StructMember* member) {
  if (str == NULL || member == NULL || member->symbol == NULL ||
      !TypeIsFunction(member->symbol->type) ||
      member->symbol->type->info.function.cxx_member_owner == NULL) {
    return 0;
  }
  Struct* owner = member->symbol->type->info.function.cxx_member_owner;
  if (owner == str) {
    return 0;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    if (base_struct == owner) {
      return base->byte_offset;
    }
    int nested_offset = CXXBaseOffsetForMember(base_struct, member);
    if (nested_offset != 0 || base_struct == owner) {
      return base->byte_offset + nested_offset;
    }
  }
  return 0;
}

static bool CXXHasNonVirtualBasePath(Struct* from, Struct* to) {
  if (from == to) {
    return true;
  }
  for (size_t i = 0; from != NULL && i < from->bases.length; i++) {
    CXXBaseSpecifier* base = from->bases.value.p[i];
    if (!base->is_virtual && base->type != NULL &&
        TypeIsStructOrUnion(base->type) &&
        CXXHasNonVirtualBasePath(base->type->info.struct_info, to)) {
      return true;
    }
  }
  return false;
}

// True if an override of `overridden` needs a new slot in `str`'s own vtable
// (Itanium C++ ABI 2.5.2).  Sharing the base's slot works only when `str`
// shares the vptr of a primary base and reaches the base at a fixed offset;
// a virtual base has none, so its vtable reaches the override through a thunk.
static bool CXXOverrideNeedsOwnSlot(Struct* str, StructMember* overridden) {
  Struct* owner = overridden->symbol->type->info.function.cxx_member_owner;
  return owner != NULL && (!StructHasPrimaryBase(str) ||
                           !CXXHasNonVirtualBasePath(str, owner));
}

void RegisterCXXVirtualMember(TypeParser* parser, Struct* str,
                                     StructMember* member) {
  if (!CompilerIsCXX() || str == NULL || member == NULL ||
      !member->is_member_function || member->is_static ||
      member->symbol == NULL || !TypeIsFunction(member->symbol->type)) {
    return;
  }
  TypeRecord* func = member->symbol->type;
  StructMember* override = FindCXXBaseVirtualOverride(parser->syntax, str, member);
  if (func->info.function.is_override && override == NULL) {
    String suffix;
    StringInit(&suffix, NULL);
    SymbolFunctionDiagnosticSuffix(member->symbol, &suffix);
    SyntaxError(parser->syntax, "%s marked override but does not override%s",
                member->symbol->name.value, suffix.value);
    StringDestruct(&suffix);
  }
  if (override != NULL) {
    if (override->symbol->type->info.function.is_final) {
      String suffix;
      StringInit(&suffix, NULL);
      SymbolFunctionDiagnosticSuffix(member->symbol, &suffix);
      SyntaxError(parser->syntax, "%s overrides final function%s",
                  member->symbol->name.value, suffix.value);
      StringDestruct(&suffix);
    }
    // A function that overrides a base virtual but carries neither `override`
    // nor `final` is well-formed, but the omission can mask accidental
    // signature mismatches.  Suggest the specifier (-Wsuggest-override, off by
    // default).  Destructors are excluded to match gcc's -Wsuggest-override.
    if (!func->info.function.is_override && !func->info.function.is_final &&
        !func->info.function.is_destructor) {
      String suffix;
      StringInit(&suffix, NULL);
      SymbolFunctionDiagnosticSuffix(member->symbol, &suffix);
      SyntaxWarning(parser->syntax, "suggest-override",
                    "%s overrides a virtual function but is not marked "
                    "'override'%s",
                    member->symbol->name.value, suffix.value);
      StringDestruct(&suffix);
    }
    func->info.function.is_virtual = true;
    if (CXXOverrideNeedsOwnSlot(str, override)) {
      bool registered =
          func->info.function.virtual_index >= 0 &&
          (size_t)func->info.function.virtual_index <
              str->virtual_members.length &&
          str->virtual_members.value.p[func->info.function.virtual_index] ==
              member;
      if (!registered) {
        func->info.function.virtual_index = -1;
      }
      member->cxx_vcall_offset = 0;
    } else {
      func->info.function.virtual_index =
          override->symbol->type->info.function.virtual_index;
      member->cxx_vcall_offset = CXXBaseOffsetForMember(str, override);
    }
  }
  if (func->info.function.is_final && !func->info.function.is_virtual) {
    String suffix;
    StringInit(&suffix, NULL);
    SymbolFunctionDiagnosticSuffix(member->symbol, &suffix);
    SyntaxError(parser->syntax, "%s marked final but is not virtual%s",
                member->symbol->name.value, suffix.value);
    StringDestruct(&suffix);
  }
  if (func->info.function.is_pure_virtual && !func->info.function.is_virtual) {
    String suffix;
    StringInit(&suffix, NULL);
    SymbolFunctionDiagnosticSuffix(member->symbol, &suffix);
    SyntaxError(parser->syntax, "%s is pure but is not virtual%s",
                member->symbol->name.value, suffix.value);
    StringDestruct(&suffix);
  }
  if (!func->info.function.is_virtual) {
    return;
  }
  // CopyCXXBaseVirtualMembers concatenates every base vtable, and each base
  // numbers its slots from zero.  An override of a non-primary base shares
  // that index with a primary-base slot, so writing by index would clobber
  // the primary vtable.  Replace the base member itself; abstractness and
  // the final-overrider walk both read this vector.
  if (override != NULL) {
    for (size_t i = 0; i < str->virtual_members.length; i++) {
      if (str->virtual_members.value.p[i] == override) {
        VectorSet(&str->virtual_members, i, member);
      }
    }
  }
  if (func->info.function.virtual_index < 0) {
    func->info.function.virtual_index = (int)str->virtual_members.length;
    VectorAppend(&str->virtual_members, member);
    return;
  }
  if (override != NULL && CXXOverrideNeedsOwnSlot(str, override)) {
    return;
  }
  if (member->cxx_vcall_offset != 0) {
    return;
  }
  size_t index = (size_t)func->info.function.virtual_index;
  while (str->virtual_members.length <= index) {
    VectorAppend(&str->virtual_members, NULL);
  }
  VectorSet(&str->virtual_members, index, member);
}
