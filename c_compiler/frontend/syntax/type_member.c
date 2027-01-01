//
//  type_member.c
//  c_compiler
//
#include "type_class_internal.h"
#include "type_internal.h"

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
#include "statement_semantics.h"
#include "statement_parser.h"
#include "reflection_semantics.h"
#include "symbol_table.h"
#include "syntax.h"

bool RedeclarationTypesEqual(TypeRecord* left, TypeRecord* right);
#include "semantics.h"
#include "compiler.h"
#include "errors.h"
#include "debug.h"
#include "rtti.h"
#include "set.h"

// Declares a pending implicit special member of that name first.
StructMember* FindOwnStructMember(Struct* str, String* name) {
  if (str->pending_special_members.kinds != 0 &&
      CXXNameIsPendingSpecialMember(str, name->value)) {
    CXXDeclarePendingSpecialMembersSlow(str);
  }
  return MapFindPointerKey(&str->symbol_table, name);
}

static StructMember* FindOwnStructMemberByName(Struct* str, const char* name) {
  if (str->pending_special_members.kinds != 0 &&
      CXXNameIsPendingSpecialMember(str, name)) {
    CXXDeclarePendingSpecialMembersSlow(str);
  }
  return MapFindPointerKey(&str->symbol_name_table, (void*)name);
}

static bool ParsedClassHasVirtualBases(Struct* str) {
  if (str == NULL) {
    return false;
  }
  if (StructHasVirtualBases(str)) {
    return true;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        (base->is_virtual ||
         (base->type != NULL && TypeIsStructOrUnion(base->type) &&
          StructHasVirtualBases(base->type->info.struct_info)))) {
      return true;
    }
  }
  return false;
}

static StructMember* FindDirectStructMemberByName(Struct* str,
                                                  const char* name);

typedef struct {
  Symbol* symbol;
  CXXConstructorInitList* initializers;
} PendingInlineConstructorPreamble;

typedef struct {
  Symbol* symbol;
  CXXConstructorInitList* initializers;
  // Class whose scope the initializers were parsed in, when it differs from
  // `symbol`'s owner (a primary template's list re-keyed onto a class-level
  // member template constructor).  Its nested types and members still need
  // mapping onto `symbol`'s owner.
  Struct* source_owner;
  // Set when `initializers` is still the primary constructor's list, kept
  // unsubstituted because it expands a pack of the enclosing class: each
  // instantiation substitutes `enclosing_args` followed by its own arguments
  // into it, against `enclosing_origin`'s parameters.
  Symbol* enclosing_origin;
  Vector* enclosing_args;  // Owned.
} TemplateConstructorInitializers;

static void AddOwnedAssociatedConstraint(ConstraintExpr** target,
                                         ConstraintExpr* constraint) {
  if (target == NULL || constraint == NULL) {
    return;
  }
  ConstraintExpr* current = *target;
  if (current == NULL) {
    *target = constraint;
    return;
  }
  *target = NewConjunctionConstraint(current, constraint, constraint->location);
}

static void MoveTemplateParameterConstraints(Vector* parameters,
                                             ConstraintExpr** target) {
  if (parameters == NULL || target == NULL) {
    return;
  }
  for (size_t i = 0; i < parameters->length; i++) {
    TemplateParameter* param = parameters->value.p[i];
    if (param == NULL || param->associated_constraint == NULL) {
      continue;
    }
    ConstraintExpr* constraint = param->associated_constraint;
    param->associated_constraint = NULL;
    AddOwnedAssociatedConstraint(target, constraint);
  }
}

static void FinalizeMemberFunctionTemplateConstraints(
    TypeRecord* func, Vector* member_template_parameters,
    ConstraintExpr* member_requires_clause) {
  if (func == NULL || !TypeIsFunction(func)) {
    ConstraintExprDelete(member_requires_clause);
    return;
  }
  MoveTemplateParameterConstraints(
      member_template_parameters,
      &FunctionMutableExtra(&func->info.function)->associated_constraint);
  // The callers transfer the parameter entries into the function type and clear
  // the passed-in list before calling us, so a type-constraint written as a
  // constrained template parameter (`template <Concept T>`) now lives on a
  // parameter in `func->template_parameters`.  Collect those too; otherwise the
  // constraint is silently dropped and never participates in overload
  // resolution (unlike a trailing `requires` clause, which is added below).
  MoveTemplateParameterConstraints(
      &FunctionMutableExtra(&func->info.function)->template_parameters,
      &FunctionMutableExtra(&func->info.function)->associated_constraint);
  if (member_requires_clause != NULL) {
    AddOwnedAssociatedConstraint(
        &FunctionMutableExtra(&func->info.function)->associated_constraint,
        member_requires_clause);
  }
}

static void FinalizeMemberVariableTemplate(
    Symbol* member_symbol, Vector* member_template_parameters,
    ConstraintExpr* member_template_requires_clause) {
  if (member_symbol == NULL) {
    ConstraintExprDelete(member_template_requires_clause);
    return;
  }
  member_symbol->flags.is_template = true;
  VariableTemplate* vt = malloc(sizeof(VariableTemplate));
  vt->initializer = NULL;
  vt->associated_constraint = NULL;
  VectorInit(&vt->parameters);
  VectorInit(&vt->partial_specializations);
  for (size_t i = 0; i < member_template_parameters->length; i++) {
    VectorAppend(&vt->parameters, member_template_parameters->value.p[i]);
  }
  member_template_parameters->length = 0;
  MoveTemplateParameterConstraints(&vt->parameters, &vt->associated_constraint);
  if (member_template_requires_clause != NULL) {
    AddOwnedAssociatedConstraint(&vt->associated_constraint,
                                 member_template_requires_clause);
  }
  SymbolMutableExtra(member_symbol)->variable_template = vt;
}

static Vector pending_inline_constructor_preambles;
static bool pending_inline_constructor_preambles_initialized = false;

static Vector template_constructor_initializers;
static bool template_constructor_initializers_initialized = false;

// Pairs (clone, base constructor template) for constructor templates brought
// in by `using Base::Base`.  A clone shares the base template's prototype, so
// its instantiations use the base template's mem-initializers.
static Vector inherited_constructor_template_aliases;

void TypeReleaseConstructorCaches(void) {
  VectorDestruct(&inherited_constructor_template_aliases);
  if (pending_inline_constructor_preambles_initialized) {
    for (size_t i = 0; i < pending_inline_constructor_preambles.length; i++) {
      PendingInlineConstructorPreamble* pending =
          pending_inline_constructor_preambles.value.p[i];
      if (pending == NULL) {
        continue;
      }
      if (pending->initializers != NULL) {
        SyntaxCXXConstructorInitListDestruct(pending->initializers);
        free(pending->initializers);
      }
      free(pending);
    }
    VectorDestruct(&pending_inline_constructor_preambles);
    pending_inline_constructor_preambles_initialized = false;
  }

  if (template_constructor_initializers_initialized) {
    for (size_t i = 0; i < template_constructor_initializers.length; i++) {
      TemplateConstructorInitializers* stored =
          template_constructor_initializers.value.p[i];
      if (stored == NULL) {
        continue;
      }
      if (stored->initializers != NULL) {
        SyntaxCXXConstructorInitListDestruct(stored->initializers);
        free(stored->initializers);
      }
      if (stored->enclosing_args != NULL) {
        TemplateArgumentVectorDelete(stored->enclosing_args);
      }
      free(stored);
    }
    VectorDestruct(&template_constructor_initializers);
    template_constructor_initializers_initialized = false;
  }
}

static CXXMemberUsingDeclaration* NewCXXMemberUsingDeclaration(
    TypeRecord* base_type, const char* member_name, CXXAccess access,
    SourceLocation location, bool is_pack_expansion,
    bool qualifier_names_constructor);
static void ImportCXXMemberUsingDeclaration(TypeParser* parser, Struct* owner,
                                            TypeRecord* base_type,
                                            const char* member_name,
                                            CXXAccess access,
                                            SourceLocation location,
                                            bool qualifier_names_constructor);
static bool CanOverloadStructMember(StructMember* existing,
                                    StructMember* member);
static bool CXXMemberExplicitParameterListsEqual(StructMember* left,
                                                 StructMember* right);
static StructMember* FindConstrainedMemberOverload(StructMember* first,
                                                   Symbol* candidate);
static void SetMemberFunctionAsmName(Symbol* symbol);

bool StructMemberIsNestedType(StructMember* member) {
  return member != NULL && member->symbol != NULL &&
         StorageIs(member->symbol->storage, STO(typedef));
}

StructMember* FindOwnNestedTypeMember(Struct* str, String* name) {
  StructMember* member = FindOwnStructMember(str, name);
  if (member == NULL || StructMemberIsNestedType(member)) {
    return member;
  }
  // Ordinary lookup prefers a value (including an unscoped enumerator).
  // The nested tag remains accessible with an elaborated type specifier.
  for (size_t i = 0; i < str->members.length; i++) {
    member = str->members.value.p[i];
    if (StructMemberIsNestedType(member) &&
        StringEqual(&member->symbol->name, name->value)) {
      return member;
    }
  }
  return NULL;
}

bool StructHasMemberFunction(Struct* str) {
  if (str == NULL) {
    return false;
  }
  if (str->pending_special_members.kinds != 0) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member != NULL && member->is_member_function) {
      return true;
    }
  }
  return false;
}

static bool TypeIsNamedCXXNestedType(TypeRecord* type) {
  if (!CompilerIsCXX() || type == NULL) {
    return false;
  }
  if (TypeIsStructOrUnion(type)) {
    return type->info.struct_info != NULL &&
           type->info.struct_info->tag_symbol != NULL &&
           !type->info.struct_info->tag_symbol->flags.invented;
  }
  if (TypeIsEnum(type)) {
    return type->info.enum_info != NULL &&
           type->info.enum_info->tag_symbol != NULL &&
           !type->info.enum_info->tag_symbol->flags.invented;
  }
  return false;
}

static void MarkCXXNestedClassTemplate(TypeRecord* type, Vector* parameters) {
  if (!CompilerIsCXX() || type == NULL || parameters == NULL ||
      !TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return;
  }
  Struct* nested = type->info.struct_info;
  nested->is_template = true;
  nested->template_parameter_count = (int)parameters->length;
  if (nested->tag_symbol != NULL) {
    nested->tag_symbol->flags.is_template = true;
  }
  VectorDestructWithContents(&nested->template_parameters,
                             (VectorElementDestructor)TemplateParameterDelete,
                             /*free_element=*/false);
  VectorInit(&nested->template_parameters);
  for (size_t i = 0; i < parameters->length; i++) {
    VectorAppend(&nested->template_parameters, parameters->value.p[i]);
  }
  parameters->length = 0;
}

// True when `alias_type` is a class/union/enum type that designates exactly the
// same tag as `tag` -- i.e. the existing nested-type member and the type being
// added are the same tag (a forward declaration and its completion share one
// Struct/Enum object).  Used to distinguish redeclaration from a real clash.
static bool NestedTypeMemberDesignatesTag(TypeRecord* alias_type, Symbol* tag) {
  if (alias_type == NULL || tag == NULL) {
    return false;
  }
  if (TypeIsStructOrUnion(alias_type) && alias_type->info.struct_info != NULL) {
    return alias_type->info.struct_info->tag_symbol == tag;
  }
  if (TypeIsEnum(alias_type) && alias_type->info.enum_info != NULL) {
    return alias_type->info.enum_info->tag_symbol == tag;
  }
  return false;
}

static void AddCXXNestedTypeMember(TypeParser* parser, Struct* owner,
                                   TypeRecord* type, CXXAccess access) {
  Symbol* tag = NULL;
  if (TypeIsStructOrUnion(type)) {
    tag = type->info.struct_info != NULL
        ? type->info.struct_info->tag_symbol
        : NULL;
  } else if (TypeIsEnum(type)) {
    tag = type->info.enum_info != NULL
        ? type->info.enum_info->tag_symbol
        : NULL;
  }
  if (tag == NULL) {
    return;
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    type->info.struct_info->lexical_parent = owner;
  }
  // Only a *direct* member of this class collides.  A base class's nested type
  // of the same name is lawfully hidden by this one, so do not walk bases here.
  StructMember* existing = FindOwnNestedTypeMember(owner, &tag->name);
  if (existing != NULL) {
    // Completing a previously forward-declared nested type -- `class X;`
    // followed by `class X { ... };` -- reaches here twice for the same tag,
    // which is completed in place.  Recognize that the existing alias already
    // designates this very tag and refresh it to the (now complete) type
    // instead of reporting a spurious duplicate.  A genuine redefinition of
    // the type is diagnosed earlier when the second body is parsed.
    if (existing->symbol != NULL && existing->symbol->type != NULL &&
        NestedTypeMemberDesignatesTag(existing->symbol->type, tag)) {
      SymbolSetType(existing->symbol, TypeRecordCopy(type));
      return;
    }
    SyntaxError(parser->syntax, "Duplicate nested type %s", tag->name.value);
    return;
  }

  Symbol* alias = NewSymbol(tag->name.value, TypeRecordCopy(type), STO(typedef));
  alias->location = tag->location;
  alias->flags.is_template = tag->flags.is_template;
  StructMember* member = NewStructMember(alias);
  member->access = access;
  AddStructMember(parser, owner, member);
}

static void AddCXXUnscopedEnumConstantMembers(TypeParser* parser,
                                              Struct* owner,
                                              TypeRecord* type,
                                              CXXAccess access) {
  if (!CompilerIsCXX() || owner == NULL || type == NULL ||
      !TypeIsEnum(type) || type->info.enum_info == NULL ||
      type->info.enum_info->is_scoped) {
    return;
  }
  Enum* e = type->info.enum_info;
  for (size_t i = 0; i < e->constants.length; i++) {
    Symbol* constant = e->constants.value.p[i];
    if (constant == NULL) {
      continue;
    }
    if (FindStructMember(owner, &constant->name) != NULL) {
      // The same class body can be parsed again when a class template is
      // instantiated.  The enumerators are already members.
      continue;
    }
    StructMember* member = NewStructMember(SymbolClone(constant));
    member->access = access;
    member->is_static = true;
    AddStructMember(parser, owner, member);

    // Make the constant visible by unqualified name within the class body so
    // later member declarations (e.g. array bounds) and inline member bodies
    // can use it, matching C++ class scope rules.
    Symbol* scope_constant = SymbolClone(constant);
    if (!SyntaxAddSymbol(parser->syntax, scope_constant)) {
      SymbolDelete(scope_constant);
    }
  }
}

static TypeRecord* ResolveCXXMemberUsingEnumType(
    TypeParser* parser, FullyQualifiedIdentifier* name) {
  Symbol* tag = SyntaxFindQualifiedTag(parser->syntax, name);
  if (tag != NULL && tag->type != NULL && TypeIsEnum(tag->type)) {
    return tag->type;
  }
  Symbol* symbol = SyntaxFindQualifiedSymbol(parser->syntax, name);
  if (symbol != NULL && symbol->type != NULL && TypeIsEnum(symbol->type)) {
    return symbol->type;
  }
  return NULL;
}

static void ParseCXXMemberUsingEnumDeclaration(TypeParser* parser,
                                               Struct* owner,
                                               CXXAccess access,
                                               SourceLocation location) {
  FullyQualifiedIdentifier name;
  FullyQualifiedIdentifierInit(&name);
  if (!SyntaxParseFullyQualifiedIdentifier(parser->syntax, &name)) {
    SyntaxError(parser->syntax,
                "Expected enumeration name after 'using enum'");
    FullyQualifiedIdentifierDestruct(&name);
    SyntaxRecover(parser->syntax, TC(semicolon));
    return;
  }

  TypeRecord* type = ResolveCXXMemberUsingEnumType(parser, &name);
  if (type == NULL || type->info.enum_info == NULL) {
    SyntaxError(parser->syntax, "'%s' is not an enumeration type",
                name.spelling.value);
    FullyQualifiedIdentifierDestruct(&name);
    return;
  }

  Enum* e = type->info.enum_info;
  for (size_t i = 0; i < e->constants.length; i++) {
    Symbol* constant = e->constants.value.p[i];
    if (constant == NULL) {
      continue;
    }
    if (FindStructMember(owner, &constant->name) != NULL) {
      SyntaxError(parser->syntax, "Duplicate enum constant %s",
                  constant->name.value);
      continue;
    }
    Symbol* member_symbol = SymbolClone(constant);
    member_symbol->location = location;
    StructMember* member = NewStructMember(member_symbol);
    member->access = access;
    member->is_static = true;
    member->is_using_declaration = true;
    AddStructMember(parser, owner, member);

    Symbol* scope_constant = SymbolClone(constant);
    scope_constant->location = location;
    if (!SyntaxAddSymbol(parser->syntax, scope_constant)) {
      SymbolDelete(scope_constant);
    }
  }
  FullyQualifiedIdentifierDestruct(&name);
}

static void AttachMemberAliasTemplate(TypeParser* parser, Symbol* alias,
                                     Vector* own_parameters) {
  if (parser == NULL || parser->syntax == NULL || alias == NULL) {
    return;
  }
  Syntax* syntax = parser->syntax;
  if (SymbolExtraOf(alias)->alias_template == NULL) {
    SymbolMutableExtra(alias)->alias_template = malloc(sizeof(AliasTemplate));
    VectorInit(&SymbolExtraOf(alias)->alias_template->parameters);
    SymbolExtraOf(alias)
        ->alias_template->ctad_names_template_template_parameter = false;
  }
  // A member alias is parsed while the enclosing class parameters are still
  // on `current_template_parameters`.  Those belong to the class.  Recording
  // them here makes the alias's first pack the class pack, so
  // `EnableIfCompatible<F>` swallows `F` into `Args...` and the alias no
  // longer denotes `is_invocable_r<R, F, Args...>`.
  Vector* parameters = own_parameters != NULL ? own_parameters
                                              : syntax->current_template_parameters;
  if (parameters == NULL) {
    return;
  }
  for (size_t p = 0; p < parameters->length; p++) {
    VectorAppend(&SymbolExtraOf(alias)->alias_template->parameters,
                 TemplateParameterCopy(parameters->value.p[p]));
  }
}

static void AddCXXNestedAliasMember(TypeParser* parser, Struct* owner,
                                    const char* name, TypeRecord* type,
                                    CXXAccess access,
                                    SourceLocation location,
                                    bool is_template_alias,
                                    Vector* alias_parameters) {
  if (!CompilerIsCXX() || owner == NULL || name == NULL || type == NULL) {
    return;
  }
  // Only a *direct* member of this class collides: a derived class may lawfully
  // redefine (hide) a nested type or typedef inherited from a base class, so the
  // duplicate check must not walk base classes.
  if (FindDirectStructMemberByName(owner, name) != NULL) {
    SyntaxError(parser->syntax, "Duplicate nested type %s", name);
    return;
  }

  Symbol* alias = NewSymbol(name, type, STO(typedef));
  alias->location = location;
  alias->flags.is_template = is_template_alias;
  if (is_template_alias) {
    AttachMemberAliasTemplate(parser, alias, alias_parameters);
  }
  StructMember* member = NewStructMember(alias);
  member->access = access;
  AddStructMember(parser, owner, member);
  TypeParserAdoptTypedefLinkageName(parser, alias);

  // Also make the alias visible by unqualified name within the class body so
  // later member declarations and inline member bodies can use it as a type.
  // The class-body symbol scope opened in ParseStructBody owns the lookup; the
  // injected symbol is tracked in all_local_symbols and freed at end of
  // compilation, so closing that scope does not free it.
  Symbol* scope_alias = NewSymbol(name, type, STO(typedef));
  scope_alias->location = location;
  scope_alias->flags.is_template = is_template_alias;
  if (is_template_alias) {
    AttachMemberAliasTemplate(parser, scope_alias, alias_parameters);
  }
  LocalSymbolTable* saved_scope = parser->syntax->local_symbol_stack;
  if (is_template_alias && saved_scope != NULL && saved_scope->prev != NULL) {
    parser->syntax->local_symbol_stack = saved_scope->prev;
  }
  if (!SyntaxAddSymbol(parser->syntax, scope_alias)) {
    SymbolDelete(scope_alias);
  }
  parser->syntax->local_symbol_stack = saved_scope;
}

static void ParseCXXMemberUsingAlias(TypeParser* parser, Struct* owner,
                                     CXXAccess access,
                                     SourceLocation location,
                                     bool is_template_alias,
                                     Vector* alias_parameters) {
  if (!LexLookingAt(parser->lex, TOK(identifier))) {
    SyntaxError(parser->syntax, "Expected alias name after using");
    SyntaxRecover(parser->syntax, TC(semicolon));
    return;
  }
  String alias_name;
  StringInit(&alias_name, parser->lex->spelling.value);
  LexNextToken(parser->lex);
  // `using Name [[deprecated]] = T;` — attributes sit between the name and `=`.
  Vector alias_attributes;
  VectorInit(&alias_attributes);
  while (SyntaxParseAnyAttribute(parser->syntax, &alias_attributes)) {
  }
  AttributeListDestruct(&alias_attributes);
  if (!LexMatch(parser->lex, TOK(equal))) {
    SyntaxError(parser->syntax, "Expected = in using alias declaration");
    StringDestruct(&alias_name);
    SyntaxRecover(parser->syntax, TC(semicolon));
    return;
  }
  bool saved_parsing_type_id = parser->parsing_type_id;
  parser->parsing_type_id = true;
  TypeRecord* type = TypeParserParseType(parser, true);
  parser->parsing_type_id = saved_parsing_type_id;
  Symbol* parsed = TypeParserParseDeclarator(parser, type);
  if (parsed != NULL) {
    SyntaxApplyDeclarationAttributes(parser->syntax, parsed);
  }
  TypeRecord* alias_type = parsed != NULL ? parsed->type : type;
  AddCXXNestedAliasMember(parser, owner, alias_name.value, alias_type, access,
                          location, is_template_alias, alias_parameters);
  if (parsed != NULL) {
    SymbolDelete(parsed);
  }
  StringDestruct(&alias_name);
}

// Skip one balanced open/close pair starting at `open`.
static void SkipBalancedTokens(Lex* lex, Token open, Token close) {
  int depth = 0;
  while (!LexEof(lex)) {
    if (LexLookingAt(lex, open)) {
      depth++;
    } else if (LexLookingAt(lex, close)) {
      depth--;
    }
    LexNextToken(lex);
    if (depth == 0) {
      return;
    }
  }
}

// Skip one `[[...]]`, `__attribute__((...))`, or `__declspec(...)` without
// parsing it.  Used only to tell an alias (`using Name [[attr]] = T`) from a
// using-declaration (`using Base::member`).
static void SkipAttributeSpecifier(Lex* lex) {
  if (LexLookingAt(lex, TOK(attribute)) || LexLookingAt(lex, TOK(declspec))) {
    LexNextToken(lex);
    if (LexLookingAt(lex, TOK(lparen))) {
      SkipBalancedTokens(lex, TOK(lparen), TOK(rparen));
    }
    return;
  }
  if (LexLookingAt(lex, TOK(lsquare))) {
    SkipBalancedTokens(lex, TOK(lsquare), TOK(rsquare));
  }
}

static bool CXXMemberUsingLooksLikeAlias(TypeParser* parser) {
  if (!LexLookingAt(parser->lex, TOK(identifier))) {
    return false;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  while (LexLookingAt(parser->lex, TOK(attribute)) ||
         LexLookingAt(parser->lex, TOK(declspec)) ||
         (LexLookingAt(parser->lex, TOK(lsquare)) &&
          SyntaxLookingAtCXXAttribute(parser->syntax))) {
    SkipAttributeSpecifier(parser->lex);
  }
  bool is_alias = LexLookingAt(parser->lex, TOK(equal));
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return is_alias;
}

static void ParseCXXMemberUsingDeclaration(TypeParser* parser, Struct* owner,
                                           CXXAccess access,
                                           SourceLocation location) {
  if (CXXMemberUsingLooksLikeAlias(parser)) {
    ParseCXXMemberUsingAlias(parser, owner, access, location,
                             /*is_template_alias=*/false, NULL);
    return;
  }

  // `using typename Base::iterator` introduces the nested type immediately,
  // even when Base is dependent ([namespace.udecl]).
  if (LexLookingAt(parser->lex, TOK(typename))) {
    LexCheckpoint checkpoint;
    LexCheckpointSave(parser->lex, &checkpoint);
    LexNextToken(parser->lex);
    FullyQualifiedIdentifier name;
    FullyQualifiedIdentifierInit(&name);
    bool parsed_name = SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
        parser->syntax, &name, TC(decl));
    String member_name;
    StringInit(&member_name, NULL);
    if (parsed_name && name.is_qualified && name.components.length >= 2) {
      StringSetString(&member_name,
                      name.components.value.p[name.components.length - 1]);
    }
    FullyQualifiedIdentifierDestruct(&name);
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    if (member_name.length == 0) {
      SyntaxError(parser->syntax,
                  "Member using declaration requires Base::member");
      StringDestruct(&member_name);
      SyntaxRecover(parser->syntax, TC(semicolon));
      return;
    }
    bool saved_parsing_type_id = parser->parsing_type_id;
    parser->parsing_type_id = true;
    TypeRecord* type = TypeParserParseType(parser, true);
    parser->parsing_type_id = saved_parsing_type_id;
    AddCXXNestedAliasMember(parser, owner, member_name.value, type, access,
                            location, /*is_template_alias=*/false, NULL);
    StringDestruct(&member_name);
    return;
  }

  FullyQualifiedIdentifier name;
  FullyQualifiedIdentifierInit(&name);
  if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(parser->syntax, &name,
                                                         TC(decl))) {
    SyntaxError(parser->syntax, "Expected qualified name after using");
    FullyQualifiedIdentifierDestruct(&name);
    SyntaxRecover(parser->syntax, TC(semicolon));
    return;
  }
  bool is_pack_expansion = LexMatch(parser->lex, TOK(ellipsis));
  if (!name.is_qualified || name.components.length < 2) {
    SyntaxError(parser->syntax,
                "Member using declaration requires Base::member");
    FullyQualifiedIdentifierDestruct(&name);
    return;
  }

  size_t base_component = name.components.length - 2;
  String* base_name = name.components.value.p[base_component];
  String* member_name =
      name.components.value.p[name.components.length - 1];
  Symbol* base_symbol = NULL;
  if (name.components.length == 2 && !name.absolute) {
    base_symbol = SyntaxFindSymbol(parser->syntax, base_name);
    if (base_symbol == NULL) {
      base_symbol = SyntaxFindTag(parser->syntax, base_name);
    }
  } else {
    base_symbol = SyntaxFindQualifiedPrefixSymbol(
        parser->syntax, &name, name.components.length - 1);
  }
  if ((base_symbol == NULL || base_symbol->type == NULL) && owner != NULL) {
    for (size_t i = 0; i < owner->bases.length; i++) {
      CXXBaseSpecifier* base = owner->bases.value.p[i];
      if (base == NULL || base->type == NULL ||
          !TypeIsStructOrUnion(base->type) ||
          base->type->info.struct_info == NULL ||
          base->type->info.struct_info->tag_name == NULL) {
        continue;
      }
      if (StringEqual(base_name, base->type->info.struct_info->tag_name->value)) {
        base_symbol = base->type->info.struct_info->tag_symbol;
        break;
      }
    }
  }
  if (base_symbol == NULL || base_symbol->type == NULL) {
    SyntaxError(parser->syntax, "No such base class %s", base_name->value);
    FullyQualifiedIdentifierDestruct(&name);
    return;
  }

  TypeRecord* base_type = NULL;
  Vector* base_args = NULL;
  if (base_symbol->flags.is_template &&
      base_component < name.template_arguments.length) {
    base_args = TemplateArgumentVectorCopy(
        name.template_arguments.value.p[base_component]);
  }
  // `using Derived::Base::member` with no argument list names the base
  // specialization already declared on Derived (`FlatTuple::FlatTupleBase`),
  // not the primary class template.
  if (base_symbol->flags.is_template && base_args == NULL && owner != NULL) {
    TypeRecord* inherited = NULL;
    int matches = 0;
    for (size_t i = 0; i < owner->bases.length; i++) {
      CXXBaseSpecifier* base = owner->bases.value.p[i];
      if (base == NULL || base->type == NULL) {
        continue;
      }
      Symbol* origin = base->type->template_origin;
      bool same_template =
          origin == base_symbol ||
          (origin == NULL && TypeIsStructOrUnion(base->type) &&
           base->type->info.struct_info != NULL &&
           base->type->info.struct_info->tag_symbol == base_symbol);
      if (!same_template) {
        continue;
      }
      inherited = base->type;
      matches++;
    }
    if (matches == 1) {
      base_type = TypeRecordCopy(inherited);
    }
  }
  if (base_type == NULL && base_symbol->flags.is_template && base_args != NULL &&
      !parser->syntax->parsing_template_declaration &&
      TypeIsStructOrUnion(base_symbol->type)) {
    base_type = InstantiateSimpleClassTemplate(parser, base_symbol, base_args);
    VectorDestructWithContents(base_args,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
    base_args = NULL;
  } else if (base_type == NULL) {
    base_type = TypeRecordCopy(base_symbol->type);
    if (base_symbol->flags.is_template && base_args != NULL) {
      base_type->template_origin = base_symbol;
      if (base_type->template_arguments != NULL) {
        VectorDeleteWithContents(
            base_type->template_arguments,
            (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
      }
      base_type->template_arguments = base_args;
      base_args = NULL;
    }
  }
  int placeholder_index = -1;
  bool is_template_parameter_base =
      TypeIsTemplateParameterPlaceholder(base_type, &placeholder_index);
  if (is_pack_expansion &&
      !CurrentTemplateParameterIsPack(parser->syntax, placeholder_index)) {
    SyntaxError(parser->syntax,
                "member using pack expansion requires a template parameter pack");
    TypeRecordDelete(base_type);
    FullyQualifiedIdentifierDestruct(&name);
    return;
  }

  bool is_dependent = is_template_parameter_base ||
                      TypeContainsTemplateParameter(base_type);
  bool qualifier_names_constructor =
      StringEqual(base_name, member_name->value);
  if (is_dependent || parser->syntax->parsing_template_declaration) {
    VectorAppend(&owner->member_using_declarations,
                 NewCXXMemberUsingDeclaration(base_type, member_name->value,
                                              access, location,
                                              is_pack_expansion,
                                              qualifier_names_constructor));
  } else {
    ImportCXXMemberUsingDeclaration(parser, owner, base_type,
                                    member_name->value, access, location,
                                    qualifier_names_constructor);
  }
  TypeRecordDelete(base_type);
  FullyQualifiedIdentifierDestruct(&name);
}

static void ParseCXXMemberTypedef(TypeParser* parser, Struct* owner,
                                  CXXAccess access,
                                  SourceLocation location) {
  Storage old_storage = parser->storage;
  parser->storage = STO(typedef);
  unsigned enum_bodies_before = parser->syntax->enum_bodies_parsed;
  TypeRecord* type = TypeParserParseType(parser, true);
  // `typedef enum { NORMAL, OVERPASS } MethodType;` still injects the
  // unscoped enumerators as class members, so `ConstMethod::OVERPASS` works.
  if (TypeIsEnum(type) &&
      parser->syntax->enum_bodies_parsed != enum_bodies_before) {
    AddCXXUnscopedEnumConstantMembers(parser, owner, type, access);
  }
  while (!LexEof(parser->lex)) {
    Symbol* alias = TypeParserParseDeclarator(parser, type);
    if (alias == NULL) {
      SyntaxError(parser->syntax, "Invalid typedef member");
      break;
    }
    AddCXXNestedAliasMember(parser, owner, alias->name.value, alias->type,
                            access, alias->location != 0 ? alias->location
                                                         : location,
                            /*is_template_alias=*/false, NULL);
    SymbolDelete(alias);
    if (!LexMatch(parser->lex, TOK(comma))) {
      break;
    }
  }
  parser->storage = old_storage;
}

static CXXMemberUsingDeclaration* NewCXXMemberUsingDeclaration(
    TypeRecord* base_type, const char* member_name, CXXAccess access,
    SourceLocation location, bool is_pack_expansion,
    bool qualifier_names_constructor) {
  CXXMemberUsingDeclaration* decl = malloc(sizeof(CXXMemberUsingDeclaration));
  decl->base_type = TypeRecordCopy(base_type);
  StringInit(&decl->member_name, member_name);
  decl->access = access;
  decl->location = location;
  decl->is_pack_expansion = is_pack_expansion;
  decl->qualifier_names_constructor = qualifier_names_constructor;
  return decl;
}

static StructMember* CloneCXXMemberUsingMember(StructMember* member,
                                               CXXAccess access,
                                               int byte_offset) {
  if (member == NULL || member->symbol == NULL) {
    return NULL;
  }
  StructMember* clone = NewStructMember(SymbolClone(member->symbol));
  clone->byte_offset = byte_offset;
  clone->bit_offset = member->bit_offset;
  clone->bit_size = member->bit_size;
  clone->is_bit_field = member->is_bit_field;
  clone->index = member->index;
  clone->cxx_vcall_offset = member->cxx_vcall_offset;
  clone->is_anon = member->is_anon;
  clone->is_static = member->is_static;
  clone->is_mutable = member->is_mutable;
  clone->is_member_function = member->is_member_function;
  clone->is_using_declaration = true;
  clone->access = access;
  return clone;
}

// [namespace.udecl]/15: a direct member function in a derived class hides a
// base-class member function introduced by a using-declaration when they have
// the same parameter-type-list, cv-qualifiers, and ref-qualifier (and neither
// is a template, or for inherited constructors with matching parameter lists).
static bool CXXDerivedMemberHidesUsingMember(StructMember* derived,
                                             StructMember* using_member) {
  if (derived == NULL || using_member == NULL ||
      derived->is_using_declaration || !using_member->is_using_declaration ||
      derived->symbol == NULL || using_member->symbol == NULL) {
    return false;
  }
  TypeRecord* derived_type = derived->symbol->type;
  TypeRecord* using_type = using_member->symbol->type;
  if (!TypeIsFunction(derived_type) || !TypeIsFunction(using_type)) {
    return false;
  }
  if (derived_type->info.function.is_constructor ||
      using_type->info.function.is_constructor) {
    return derived_type->info.function.is_constructor &&
           using_type->info.function.is_constructor &&
           CXXMemberExplicitParameterListsEqual(derived, using_member);
  }
  if (derived->symbol->flags.is_template ||
      using_member->symbol->flags.is_template) {
    return false;
  }
  if (!derived->is_static && !using_member->is_static) {
    if (derived_type->info.function.is_const_member !=
            using_type->info.function.is_const_member ||
        derived_type->info.function.is_volatile_member !=
            using_type->info.function.is_volatile_member ||
        derived_type->info.function.ref_qualifier !=
            using_type->info.function.ref_qualifier) {
      return false;
    }
  }
  return CXXMemberExplicitParameterListsEqual(derived, using_member);
}

// Adds a member selected by a class-scope using-declaration, preserving normal
// hiding when the derived class already declares the same signature.
// Returns false when `member` was not added (and has been deleted).
static bool AddCXXMemberUsingFunction(TypeParser* parser, Struct* owner,
                                      StructMember* member) {
  if (member == NULL) {
    return false;
  }
  StructMember* existing = FindOwnStructMember(owner, &member->symbol->name);
  if (existing != NULL) {
    if (TypeIsFunction(member->symbol->type)) {
      for (StructMember* candidate = existing; candidate != NULL;
           candidate = candidate->overload_next) {
        if (CXXDerivedMemberHidesUsingMember(candidate, member)) {
          StructMemberDelete(member);
          return false;
        }
      }
    }
    if (!CanOverloadStructMember(existing, member)) {
      String member_name;
      StringInit(&member_name, NULL);
      SymbolFunctionDiagnosticName(member->symbol, &member_name);
      SyntaxError(parser->syntax, "Duplicate class member %s",
                  member_name.value);
      StringDestruct(&member_name);
      StructMemberDelete(member);
      return false;
    }
    // SFINAE pairs such as `insert(T&&)` with `int = enable_if<C>` versus
    // `int&...` share a call signature.  They are still distinct overloads.
    if (FindConstrainedMemberOverload(existing, member->symbol) != NULL) {
      String member_name;
      StringInit(&member_name, NULL);
      SymbolFunctionDiagnosticName(member->symbol, &member_name);
      SyntaxError(parser->syntax, "Duplicate class member %s",
                  member_name.value);
      StringDestruct(&member_name);
      StructMemberDelete(member);
      return false;
    }
    AppendStructMemberOverload(parser, owner, existing, member);
  } else {
    AddStructMember(parser, owner, member);
  }
  return true;
}

// A member function declared by the class hides a base member function brought
// in by an earlier using-declaration with the same signature ([namespace.udecl]/15).
// `member` takes the place of the hidden member in `str`; returns false when
// there is none.
bool ReplaceHiddenUsingMember(TypeParser* parser, Struct* str,
                              StructMember* first, StructMember* member) {
  StructMember* previous = NULL;
  for (StructMember* hidden = first; hidden != NULL;
       previous = hidden, hidden = hidden->overload_next) {
    if (!CXXDerivedMemberHidesUsingMember(member, hidden)) {
      continue;
    }
    for (size_t i = 0; i < str->members.length; i++) {
      if (str->members.value.p[i] == hidden) {
        str->members.value.p[i] = member;
        break;
      }
    }
    member->index = hidden->index;
    member->overload_next = hidden->overload_next;
    member->symbol->member_lookup_class = str;
    member->symbol->flags.is_overloaded = hidden->symbol->flags.is_overloaded;
    StructMember* head = first;
    if (previous != NULL) {
      previous->overload_next = member;
    } else {
      head = member;
    }
    // The lookup tables' keys may point into the hidden member's name.
    MapKeyType key;
    key.p = &hidden->symbol->name;
    MapRemove(&str->symbol_table, key);
    key.p = hidden->symbol->name.value;
    MapRemove(&str->symbol_name_table, key);
    StructInsertMemberIntoTables(str, head);
    RegisterCXXVirtualMember(parser, str, member);
    SetMemberFunctionAsmName(member->symbol);
    StructMemberDelete(hidden);
    return true;
  }
  return false;
}

static void ImportCXXMemberUsingDeclaration(TypeParser* parser, Struct* owner,
                                            TypeRecord* base_type,
                                            const char* member_name,
                                            CXXAccess access,
                                            SourceLocation location,
                                            bool qualifier_names_constructor) {
  if (owner == NULL || base_type == NULL || member_name == NULL) {
    return;
  }
  TypeRecord* lookup_base =
      TypeMaterializeClassTemplateSpecialization(parser->syntax, base_type);
  if (!TypeIsStructOrUnion(lookup_base) ||
      lookup_base->info.struct_info == NULL) {
    SyntaxError(parser->syntax,
                "member using declaration requires a class base");
    if (lookup_base != base_type) {
      TypeRecordDelete(lookup_base);
    }
    return;
  }
  Struct* base_struct = lookup_base->info.struct_info;
  const char* lookup_member_name = member_name;
  bool inherits_constructor = qualifier_names_constructor;
  if (base_struct->tag_name != NULL) {
    if (qualifier_names_constructor) {
      lookup_member_name = base_struct->tag_name->value;
    } else if (strcmp(member_name, base_struct->tag_name->value) == 0) {
      inherits_constructor = true;
    } else if (lookup_base->template_origin != NULL &&
               strcmp(member_name,
                      lookup_base->template_origin->name.value) == 0) {
      lookup_member_name = base_struct->tag_name->value;
      inherits_constructor = true;
    }
  }
  int base_offset = 0;
  if (!StructHasBaseStruct(owner, base_struct, &base_offset) &&
      !StructHasBaseType(parser->syntax, owner, lookup_base, &base_offset)) {
    SyntaxError(parser->syntax,
                "using declaration base is not a base class");
    if (lookup_base != base_type) {
      TypeRecordDelete(lookup_base);
    }
    return;
  }
  CXXAccess ignored_access = kAccessPublic;
  Struct* ignored_owner = NULL;
  int member_offset = 0;
  StructMember* first = FindStructMemberWithAccessAndOffsetByName(
      base_struct, lookup_member_name, &ignored_access, &ignored_owner,
      &member_offset);
  if (first == NULL) {
    SyntaxError(parser->syntax, "No such base class member %s", member_name);
    if (lookup_base != base_type) {
      TypeRecordDelete(lookup_base);
    }
    return;
  }
  if (ignored_access == kAccessPrivate) {
    SyntaxError(parser->syntax, "%s is a private member of %s", member_name,
                ignored_owner != NULL && ignored_owner->tag_name != NULL
                    ? ignored_owner->tag_name->value
                    : "<anonymous>");
    if (lookup_base != base_type) {
      TypeRecordDelete(lookup_base);
    }
    return;
  }
  bool imported = false;
  for (StructMember* member = first; member != NULL;
       member = member->overload_next) {
    if (inherits_constructor && member->is_member_function &&
        member->symbol != NULL && member->symbol->type != NULL &&
        TypeIsFunction(member->symbol->type) &&
        member->symbol->type->info.function.is_constructor) {
      Symbol* inheriting =
          NewCXXInheritingConstructor(owner, member->symbol, location);
      if (inheriting != NULL) {
        StructMember* constructor = NewStructMember(inheriting);
        constructor->is_member_function = true;
        constructor->is_using_declaration = true;
        constructor->access = access;
        AddCXXMemberUsingFunction(parser, owner, constructor);
        imported = true;
        continue;
      }
    }
    int byte_offset = base_offset + member_offset;
    if (member->is_member_function) {
      byte_offset = base_offset + CXXBaseOffsetForMember(base_struct, member);
    }
    StructMember* clone =
        CloneCXXMemberUsingMember(member, access, byte_offset);
    if (clone != NULL) {
      clone->symbol->location = location;
      // An inherited constructor template or C variadic constructor is found
      // under the base class's name, but it participates in overload
      // resolution as a constructor of the derived class.  Keep the cloned
      // function type (and therefore its base-subobject `this` adjustment),
      // while publishing it under the derived class name.  It constructs only
      // the base subobject.
      bool inherited_constructor =
          clone->is_member_function && clone->symbol->type != NULL &&
          TypeIsFunction(clone->symbol->type) &&
          clone->symbol->type->info.function.is_constructor &&
          inherits_constructor && owner->tag_name != NULL;
      if (inherited_constructor) {
        StringSetString(&clone->symbol->name, owner->tag_name);
        // An inherited Base(const Base&) is not a copy constructor of the
        // derived class; leaving that kind set suppresses the implicit one.
        // Only copy a special-member type that needs changing.  An ordinary
        // constructor (especially a variadic function template) must retain
        // its original prototype symbols because identifiers in its deferred
        // body refer to those symbols when its parameter pack is expanded.
        if (clone->symbol->type->info.function.cxx_special_member_kind !=
            kCXXSpecialMemberNone) {
          TypeRecord* func = TypeRecordCopy(clone->symbol->type);
          func->info.function.cxx_special_member_kind = kCXXSpecialMemberNone;
          func->info.function.is_trivial_special_member = false;
          SymbolSetType(clone->symbol, func);
        }
      }
      Symbol* clone_symbol = clone->symbol;
      if (AddCXXMemberUsingFunction(parser, owner, clone) &&
          inherited_constructor && clone_symbol->flags.is_template) {
        VectorAppend(&inherited_constructor_template_aliases, clone_symbol);
        VectorAppend(&inherited_constructor_template_aliases, member->symbol);
      }
      imported = true;
    }
  }
  if (!imported) {
    SyntaxError(parser->syntax, "No such base class member %s", member_name);
  }
  if (lookup_base != base_type) {
    TypeRecordDelete(lookup_base);
  }
}

static void ApplyCXXMemberUsingDeclaration(TypeParser* parser, Struct* owner,
                                           CXXMemberUsingDeclaration* decl,
                                           Vector* args) {
  if (decl == NULL || decl->base_type == NULL) {
    return;
  }
  int pack_index = -1;
  if (decl->is_pack_expansion &&
      TypeIsTemplateParameterPlaceholder(decl->base_type, &pack_index) &&
      pack_index >= 0 && args != NULL && (size_t)pack_index < args->length) {
    TemplateArgument* pack = args->value.p[pack_index];
    if (pack != NULL && pack->pack_arguments != NULL) {
      for (size_t i = 0; i < pack->pack_arguments->length; i++) {
        TemplateArgument* element = pack->pack_arguments->value.p[i];
        if (element == NULL || element->kind != kTemplateParameterType ||
            element->type == NULL) {
          SyntaxError(parser->syntax,
                      "member using pack expansion requires class types");
          continue;
        }
        ImportCXXMemberUsingDeclaration(parser, owner, element->type,
                                        decl->member_name.value, decl->access,
                                        decl->location,
                                        decl->qualifier_names_constructor);
      }
      return;
    }
  }
  TypeRecord* base_type =
      args != NULL ? SubstituteTemplateParameters(parser, decl->base_type, args)
                   : TypeRecordCopy(decl->base_type);
  // A using-declaration written as `Derived::Base::member` stores the primary
  // template when the qualifier has no argument list.  After instantiation,
  // bind it to the unique base that specializes that template.
  if (owner != NULL && base_type != NULL && TypeIsStructOrUnion(base_type) &&
      base_type->info.struct_info != NULL) {
    Symbol* origin = base_type->template_origin;
    if (origin == NULL) {
      origin = base_type->info.struct_info->tag_symbol;
    }
    const char* origin_name =
        origin != NULL ? origin->name.value
                       : (base_type->info.struct_info->tag_name != NULL
                              ? base_type->info.struct_info->tag_name->value
                              : NULL);
    if (origin != NULL || origin_name != NULL) {
      TypeRecord* inherited = NULL;
      int matches = 0;
      for (size_t i = 0; i < owner->bases.length; i++) {
        CXXBaseSpecifier* base = owner->bases.value.p[i];
        if (base == NULL || base->type == NULL ||
            base->type->template_origin == NULL) {
          continue;
        }
        bool same = base->type->template_origin == origin;
        if (!same && origin_name != NULL &&
            base->type->template_origin->name.value != NULL &&
            strcmp(base->type->template_origin->name.value, origin_name) ==
                0) {
          same = true;
        }
        if (!same) {
          continue;
        }
        inherited = base->type;
        matches++;
      }
      if (matches == 1 && inherited != base_type) {
        TypeRecordDelete(base_type);
        base_type = TypeRecordCopy(inherited);
      }
    }
  }
  ImportCXXMemberUsingDeclaration(parser, owner, base_type,
                                  decl->member_name.value, decl->access,
                                  decl->location,
                                  decl->qualifier_names_constructor);
  TypeRecordDelete(base_type);
}

void ApplyCXXMemberUsingDeclarations(TypeParser* parser, Struct* owner,
                                            Struct* template_struct,
                                            Vector* args) {
  if (!CompilerIsCXX() || owner == NULL || template_struct == NULL) {
    return;
  }
  for (size_t i = 0; i < template_struct->member_using_declarations.length;
       i++) {
    ApplyCXXMemberUsingDeclaration(
        parser, owner, template_struct->member_using_declarations.value.p[i],
        args);
  }
}

static StructMember* FindStructMemberRec(Struct* str, String* name, int depth) {
  // Linear hierarchies such as std::make_index_sequence<N> are N bases deep.
  // 64 is too shallow for that; 1024 matches a typical template-depth limit
  // and still stops a cyclic base walk.
  if (str == NULL || name == NULL || depth > 1024) {
    return NULL;
  }
  StructMember* member = FindOwnStructMember(str, name);
  if (member != NULL) {
    return member;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL ||
        TypeContainsTemplateParameter(base->type)) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    if (base_struct == str) {
      continue;
    }
    member = FindStructMemberRec(base_struct, name, depth + 1);
    if (member != NULL) {
      return member;
    }
  }
  return NULL;
}

StructMember* FindStructMember(Struct* str, String* name) {
  return FindStructMemberRec(str, name, 0);
}

// A conversion operator is a member function whose synthesized name matches the
// name derived from its result type (e.g. a member named "operator long" whose
// result type is `long`).  Regular operator overloads such as "operator+" never
// satisfy this because their name is unrelated to the return type.
static bool MemberIsConversionOperator(StructMember* member) {
  if (member == NULL || !member->is_member_function || member->symbol == NULL ||
      !TypeIsFunction(member->symbol->type) ||
      member->symbol->type->next == NULL) {
    return false;
  }
  // Every conversion name starts this way; skip formatting the result type of
  // the other members.
  if (strncmp(member->symbol->name.value, "operator ", 9) != 0) {
    return false;
  }
  String expected;
  ConversionOperatorName(member->symbol->type->next, &expected);
  bool matches = strcmp(expected.value, member->symbol->name.value) == 0;
  StringDestruct(&expected);
  return matches;
}

// Append every conversion-operator member reachable from `str`, including those
// inherited from base classes, to `out` (a Vector of StructMember*).  Only the
// head of each overload chain is recorded; overloads that share a name (e.g.
// const/non-const) also share a result type, so callers ranking by result type
// do not need the whole chain.
// [class.conv.fct]: a conversion function hides a base class conversion
// function to the same type; for templates, one with the same dependent
// conversion type (`operator Action<R(Args...)>` in both DoAllAction levels).
static bool ConversionOperatorHides(StructMember* derived, StructMember* base) {
  if (strcmp(derived->symbol->name.value, base->symbol->name.value) != 0 ||
      derived->symbol->flags.is_template != base->symbol->flags.is_template) {
    return false;
  }
  return !derived->symbol->flags.is_template ||
         TypeEqual(derived->symbol->type->next, base->symbol->type->next);
}

void CollectConversionOperators(Struct* str, Vector* out) {
  if (str == NULL || out == NULL) {
    return;
  }
  size_t own_begin = out->length;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (MemberIsConversionOperator(member)) {
      VectorAppend(out, member);
    }
  }
  size_t own_end = out->length;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL ||
        base->type->info.struct_info == str) {
      continue;
    }
    Vector inherited;
    VectorInit(&inherited);
    CollectConversionOperators(base->type->info.struct_info, &inherited);
    for (size_t j = 0; j < inherited.length; j++) {
      StructMember* candidate = inherited.value.p[j];
      bool hidden = false;
      for (size_t k = own_begin; k < own_end && !hidden; k++) {
        hidden = ConversionOperatorHides(out->value.p[k], candidate);
      }
      if (!hidden) {
        VectorAppend(out, candidate);
      }
    }
    VectorDestruct(&inherited);
  }
}

// Anonymous aggregates are layout members under a compiler-invented name.
// That name is not inserted into the lookup tables (a user cannot spell it),
// but defaulted special members still copy the aggregate as one object and
// name it internally.  Resolve only that invented spelling.
static StructMember* FindInventedLayoutMemberByName(Struct* str,
                                                    const char* name) {
  if (str == NULL || name == NULL || strncmp(name, "__invented__", 12) != 0) {
    return NULL;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || !member->is_anon) {
      continue;
    }
    if (strcmp(member->symbol->name.value, name) == 0) {
      return member;
    }
  }
  return NULL;
}

static StructMember* FindDirectStructMemberByName(Struct* str,
                                                  const char* name) {
  if (str == NULL || name == NULL) {
    return NULL;
  }
  StructMember* member = FindOwnStructMemberByName(str, name);
  if (member != NULL) {
    return member;
  }
  return FindInventedLayoutMemberByName(str, name);
}

static StructMember* FindStructMemberByNameRec(Struct* str, const char* name,
                                               int depth) {
  if (str == NULL || name == NULL || depth > 1024) {
    return NULL;
  }
  StructMember* member = FindDirectStructMemberByName(str, name);
  if (member != NULL) {
    return member;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    if (base_struct == str) {
      continue;
    }
    member = FindStructMemberByNameRec(base_struct, name, depth + 1);
    if (member != NULL) {
      return member;
    }
  }
  return NULL;
}

StructMember* FindStructMemberByName(Struct* str, const char* name) {
  return FindStructMemberByNameRec(str, name, 0);
}

static CXXAccess CombineInheritedAccess(CXXAccess base_access,
                                        CXXAccess member_access) {
  if (member_access == kAccessPrivate || base_access == kAccessPrivate) {
    return kAccessPrivate;
  }
  if (member_access == kAccessProtected || base_access == kAccessProtected) {
    return kAccessProtected;
  }
  return kAccessPublic;
}

static StructMember* FindStructMemberWithAccessByNameFromBase(
    Struct* str, const char* name, CXXAccess inherited, int inherited_offset,
    CXXAccess* access, Struct** owner, int* byte_offset) {
  if (str == NULL || name == NULL) {
    return NULL;
  }
  StructMember* member = FindDirectStructMemberByName(str, name);
  if (member != NULL) {
    if (access != NULL) {
      *access = CombineInheritedAccess(inherited, member->access);
    }
    if (owner != NULL) {
      *owner = str;
    }
    if (byte_offset != NULL) {
      *byte_offset = inherited_offset + member->byte_offset;
    }
    return member;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type != NULL && TypeIsStructOrUnion(base->type) &&
        base->type->info.struct_info != NULL) {
      member = FindStructMemberWithAccessByNameFromBase(
          base->type->info.struct_info, name,
          CombineInheritedAccess(inherited, base->access),
          inherited_offset + base->byte_offset, access, owner, byte_offset);
      if (member != NULL) {
        return member;
      }
    }
  }
  return NULL;
}

static StructMember* FindStructMemberWithAccessFromBase(Struct* str,
                                                        String* name,
                                                        CXXAccess inherited,
                                                        int inherited_offset,
                                                        CXXAccess* access,
                                                        Struct** owner,
                                                        int* byte_offset) {
  StructMember* member = FindOwnStructMember(str, name);
  if (member != NULL) {
    if (access != NULL) {
      *access = CombineInheritedAccess(inherited, member->access);
    }
    if (owner != NULL) {
      *owner = str;
    }
    if (byte_offset != NULL) {
      *byte_offset = inherited_offset + member->byte_offset;
    }
    return member;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type != NULL && TypeIsStructOrUnion(base->type) &&
        base->type->info.struct_info != NULL) {
      member = FindStructMemberWithAccessFromBase(
          base->type->info.struct_info, name,
          CombineInheritedAccess(inherited, base->access),
          inherited_offset + base->byte_offset, access, owner, byte_offset);
      if (member != NULL) {
        return member;
      }
    }
  }
  return NULL;
}

StructMember* FindStructMemberWithAccess(Struct* str, String* name,
                                         CXXAccess* access,
                                         Struct** owner) {
  return FindStructMemberWithAccessAndOffset(str, name, access, owner, NULL);
}

StructMember* FindStructMemberWithAccessByName(Struct* str, const char* name,
                                               CXXAccess* access,
                                               Struct** owner) {
  return FindStructMemberWithAccessAndOffsetByName(str, name, access, owner,
                                                   NULL);
}

StructMember* FindStructMemberWithAccessAndOffset(Struct* str, String* name,
                                                  CXXAccess* access,
                                                  Struct** owner,
                                                  int* byte_offset) {
  StructMember* member = FindOwnStructMember(str, name);
  if (member != NULL) {
    if (access != NULL) {
      *access = member->access;
    }
    if (owner != NULL) {
      *owner = str;
    }
    if (byte_offset != NULL) {
      *byte_offset = member->byte_offset;
    }
    return member;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type != NULL && TypeIsStructOrUnion(base->type) &&
        base->type->info.struct_info != NULL) {
      member = FindStructMemberWithAccessFromBase(
          base->type->info.struct_info, name, base->access, base->byte_offset,
          access, owner, byte_offset);
      if (member != NULL) {
        return member;
      }
    }
  }
  return NULL;
}

StructMember* FindStructMemberWithAccessAndOffsetByName(
    Struct* str, const char* name, CXXAccess* access, Struct** owner,
    int* byte_offset) {
  if (str == NULL || name == NULL) {
    return NULL;
  }
  StructMember* member = FindDirectStructMemberByName(str, name);
  if (member != NULL) {
    if (access != NULL) {
      *access = member->access;
    }
    if (owner != NULL) {
      *owner = str;
    }
    if (byte_offset != NULL) {
      *byte_offset = member->byte_offset;
    }
    return member;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type != NULL && TypeIsStructOrUnion(base->type) &&
        base->type->info.struct_info != NULL) {
      member = FindStructMemberWithAccessByNameFromBase(
          base->type->info.struct_info, name, base->access, base->byte_offset,
          access, owner, byte_offset);
      if (member != NULL) {
        return member;
      }
    }
  }
  return NULL;
}

// Static `void f(S*)` and instance `void f()` both lower to a prototype whose
// first parameter is `S*`.  Implicit `this` is not part of the overload's
// parameter-type-list, so those two signatures are distinct.
static bool MemberFunctionsHaveSameObjectParameter(TypeRecord* left,
                                                   TypeRecord* right) {
  if (!TypeIsFunction(left) || !TypeIsFunction(right)) {
    return true;
  }
  return FunctionHasImplicitThisParameter(left) ==
         FunctionHasImplicitThisParameter(right);
}

StructMember* FindStructMemberOverload(StructMember* first, TypeRecord* type) {
  for (StructMember* overload = first; overload != NULL;
       overload = overload->overload_next) {
    if (overload->symbol == NULL || overload->symbol->type == NULL) {
      continue;
    }
    bool overload_is_template =
        overload->symbol->flags.is_template;
    bool type_is_template =
        TypeIsFunction(type) &&
        FunctionExtraOf(&type->info.function)->template_parameter_count > 0;
    if (overload_is_template != type_is_template) {
      continue;
    }
    if (!MemberFunctionsHaveSameObjectParameter(overload->symbol->type, type)) {
      continue;
    }
    if (TypeEqual(overload->symbol->type, type) ||
        (TypeIsFunction(type) &&
         RedeclarationTypesEqual(overload->symbol->type, type))) {
      return overload;
    }
  }
  return NULL;
}

// SFINAE overloads that share a call signature still differ when their
// template-parameter lists do: `typename = enable_if_t<!C>` vs
// `enable_if_t<C, int> = 0` (Abseil Span view vs non-view constructors).
static bool MemberFunctionTemplateParameterListsDiffer(Symbol* left,
                                                       Symbol* right) {
  if (left == NULL || right == NULL || left->type == NULL ||
      right->type == NULL || !TypeIsFunction(left->type) ||
      !TypeIsFunction(right->type)) {
    return false;
  }
  const Vector* left_params =
      &FunctionExtraOf(&left->type->info.function)->template_parameters;
  const Vector* right_params =
      &FunctionExtraOf(&right->type->info.function)->template_parameters;
  if (left_params->length != right_params->length) {
    return left_params->length != 0 && right_params->length != 0;
  }
  for (size_t i = 0; i < left_params->length; i++) {
    TemplateParameter* left_param = left_params->value.p[i];
    TemplateParameter* right_param = right_params->value.p[i];
    if (left_param == NULL || right_param == NULL) {
      continue;
    }
    if (left_param->kind != right_param->kind ||
        left_param->is_parameter_pack != right_param->is_parameter_pack) {
      return true;
    }
    if (left_param->kind == kTemplateParameterNonType &&
        !TypeEqual(left_param->type, right_param->type)) {
      return true;
    }
    if (left_param->kind == kTemplateParameterType &&
        ((left_param->default_type != NULL) !=
             (right_param->default_type != NULL) ||
         (left_param->default_type != NULL &&
          !TypeEqual(left_param->default_type, right_param->default_type)))) {
      return true;
    }
  }
  return false;
}

// Like FindStructMemberOverload, but for functions that share the same
// signature it additionally requires their associated constraints
// (requires-clauses / constrained template parameters) to be equivalent before
// treating them as the *same* declaration. This includes constrained
// non-template members of class templates, such as conditionally trivial
// special members.
static StructMember* FindConstrainedMemberOverload(StructMember* first,
                                                   Symbol* candidate) {
  if (candidate == NULL) {
    return NULL;
  }
  bool candidate_is_template = TypeIsFunction(candidate->type) &&
                               FunctionExtraOf(&candidate->type->info.function)
                                       ->template_parameter_count > 0;
  for (StructMember* overload = first; overload != NULL;
       overload = overload->overload_next) {
    if (overload->symbol == NULL) {
      continue;
    }
    bool overload_is_template = overload->symbol->flags.is_template;
    if (overload_is_template != candidate_is_template) {
      continue;
    }
    if (!MemberFunctionsHaveSameObjectParameter(overload->symbol->type,
                                               candidate->type) ||
        !TypeEqual(overload->symbol->type, candidate->type)) {
      continue;
    }
    if (MemberFunctionTemplateParameterListsDiffer(overload->symbol,
                                                   candidate)) {
      continue;
    }
    if (!ConceptsFunctionTemplateConstraintsEquivalent(overload->symbol,
                                                       candidate)) {
      continue;
    }
    return overload;
  }
  return NULL;
}

static bool CheckStructMember(Struct* str, String* name) {
  return FindOwnStructMember(str, name) == NULL;
}

void StructInsertMemberIntoTables(Struct* str, StructMember* member) {
  if (str == NULL || member == NULL || member->symbol == NULL) {
    return;
  }
  // Keep the non-type declaration visible regardless of declaration order
  // or whether we are rebuilding a template specialization's tables.
  if (StructMemberIsNestedType(member)) {
    StructMember* visible =
        MapFindPointerKey(&str->symbol_table, &member->symbol->name);
    if (visible != NULL && !StructMemberIsNestedType(visible)) {
      return;
    }
  }
  MapKeyValue kv;
  kv.key.p = &member->symbol->name;
  kv.value.p = member;
  MapInsert(&str->symbol_table, kv);
  kv.key.p = member->symbol->name.value;
  MapInsert(&str->symbol_name_table, kv);
}

void StructRebuildMemberLookupTables(Struct* str) {
  if (str == NULL) {
    return;
  }
  // Overloads are appended to the member vector after their chain head, while
  // lookup tables must keep pointing at that head.  Rebuild in reverse so the
  // first declaration for each name is installed last.
  for (size_t i = str->members.length; i > 0; i--) {
    StructMember* member = (StructMember*)VectorGet(&str->members, i - 1);
    if (member == NULL || member->symbol == NULL) {
      continue;
    }
    StructInsertMemberIntoTables(str, member);
  }
}

// Most implicitly declared members are never odr-used, so their mangled names
// are formed only when first read.
static void SetMemberFunctionAsmName(Symbol* symbol) {
  if (symbol != NULL && symbol->type != NULL && TypeIsFunction(symbol->type) &&
      symbol->type->info.function.is_implicitly_declared) {
    SymbolDeferCXXMangledAsmName(symbol);
  } else {
    SymbolSetCXXMangledAsmName(symbol);
  }
}

void AddStructMember(TypeParser* parser, Struct* str, StructMember* member) {
  if (member->is_member_function) {
    RegisterCXXVirtualMember(parser, str, member);
    if (member->symbol != NULL) {
      member->symbol->member_lookup_class = str;
    }
    SetMemberFunctionAsmName(member->symbol);
  } else if (member->is_static && member->symbol != NULL) {
    SymbolMutableExtra(member->symbol)->static_data_member_class = str;
    SymbolSetCXXDataAsmName(member->symbol, str);
  }
  VectorAppend(&str->members, member);
  StructInsertMemberIntoTables(str, member);
}

static bool LexMatchContextualIdentifier(Lex* lex, const char* name) {
  if (!LexLookingAt(lex, TOK(identifier)) ||
      !StringEqual(&lex->spelling, name)) {
    return false;
  }
  LexNextToken(lex);
  return true;
}

static void ParseCXXVirtSpecifiers(TypeParser* parser, TypeRecord* func) {
  if (!CompilerIsCXX() || func == NULL || !TypeIsFunction(func)) {
    return;
  }
  bool progress = true;
  while (progress) {
    progress = false;
    if (LexMatchContextualIdentifier(parser->lex, "override")) {
      if (func->info.function.is_override) {
        SyntaxError(parser->syntax, "duplicate override specifier");
      }
      func->info.function.is_override = true;
      // `value() override = 0` is virtual even without the `virtual` keyword.
      func->info.function.is_virtual = true;
      progress = true;
    } else if (LexMatchContextualIdentifier(parser->lex, "final")) {
      if (func->info.function.is_final) {
        SyntaxError(parser->syntax, "duplicate final specifier");
      }
      func->info.function.is_final = true;
      progress = true;
    }
  }
}

void ParseCXXPureSpecifier(TypeParser* parser, TypeRecord* func) {
  if (!CompilerIsCXX() || func == NULL || !TypeIsFunction(func) ||
      !LexMatch(parser->lex, TOK(equal))) {
    return;
  }
  if (LexMatch(parser->lex, TOK(default))) {
    func->info.function.is_defaulted = true;
    func->info.function.is_explicitly_defaulted = true;
    func->info.function.is_constexpr_eligible = true;
    // [dcl.fct.def.default]: only a function defaulted on its first
    // declaration is implicitly inline; `T::~T() = default;` is a strong
    // definition.
    if (parser->cxx_member_definition == NULL) {
      func->info.function.is_inline = true;
    }
    if (parser->cxx_member_definition == NULL &&
        FunctionExtraOf(&func->info.function)->contract_assertions.length !=
            0) {
      SyntaxError(parser->syntax,
                  "a function defaulted on its first declaration cannot "
                  "have contract assertions");
    }
    return;
  }
  if (LexMatch(parser->lex, TOK(delete))) {
    func->info.function.is_deleted = true;
    func->info.function.is_explicitly_deleted = true;
    SyntaxParseCXXDeletedFunctionReason(parser->syntax, func);
    return;
  }
  if (!LexLookingAt(parser->lex, TOK(number)) || parser->lex->number != 0) {
    SyntaxError(parser->syntax,
                "function specifier must be '= 0', '= default', or '= delete'");
    if (!LexLookingAt(parser->lex, TOK(semicolon)) &&
        !LexLookingAt(parser->lex, TOK(rbrace))) {
      LexNextToken(parser->lex);
    }
    return;
  }
  LexNextToken(parser->lex);
  if (!func->info.function.is_virtual) {
    SyntaxError(parser->syntax, "pure specifier requires a virtual function");
  }
  func->info.function.is_pure_virtual = true;
}

static bool CXXMemberExplicitParameterListsEqual(StructMember* left,
                                                 StructMember* right) {
  if (left == NULL || right == NULL || left->symbol == NULL ||
      right->symbol == NULL || !TypeIsFunction(left->symbol->type) ||
      !TypeIsFunction(right->symbol->type)) {
    return false;
  }
  Vector* left_params = &left->symbol->type->info.function.prototype;
  Vector* right_params = &right->symbol->type->info.function.prototype;
  size_t left_start =
      left->is_static ||
              FunctionHasExplicitObjectParameter(left->symbol->type)
          ? 0
          : 1;
  size_t right_start =
      right->is_static ||
              FunctionHasExplicitObjectParameter(right->symbol->type)
          ? 0
          : 1;
  if (left_params->length < left_start ||
      right_params->length < right_start ||
      left_params->length - left_start != right_params->length - right_start) {
    return false;
  }
  for (size_t i = 0; i < left_params->length - left_start; i++) {
    Symbol* left_param = left_params->value.p[left_start + i];
    Symbol* right_param = right_params->value.p[right_start + i];
    if (left_param == NULL || right_param == NULL ||
        !TypeEqual(left_param->type, right_param->type)) {
      return false;
    }
  }
  return true;
}

static bool CanOverloadStructMember(StructMember* existing,
                                    StructMember* member) {
  if (!CompilerIsCXX() || existing == NULL || member == NULL ||
      !existing->is_member_function || !member->is_member_function) {
    return false;
  }
  for (StructMember* candidate = existing; candidate != NULL;
       candidate = candidate->overload_next) {
    if (candidate->is_static != member->is_static &&
        CXXMemberExplicitParameterListsEqual(candidate, member)) {
      return false;
    }
  }
  return true;
}

static bool ParseCXXExplicitSpecifier(TypeParser* parser, bool* saw_explicit) {
  *saw_explicit = false;
  if (!CompilerIsCXX() || !LexMatch(parser->lex, TOK(explicit))) {
    return false;
  }
  *saw_explicit = true;
  if (!LexMatch(parser->lex, TOK(lparen))) {
    return true;
  }
  ASTNode* expr =
      SyntaxParseExpression(parser->syntax, TC(closebra) | TC(exprsep));
  // A value-dependent condition (e.g. `explicit(sizeof(T) > 4)`) is detected on
  // the parsed (pre-analysis) tree, before constant-folding could collapse it
  // to the placeholder's size.  The unanalyzed condition is stashed and
  // re-folded per instantiation (see ParseCXXExplicitDeclarationSpecifier and
  // InstantiateMemberFunctionType); mirrors static_assert deferral.
  if (parser->syntax->parsing_template_declaration &&
      ExpressionIsTemplateDependent(expr)) {
    SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(decl));
    parser->syntax->pending_explicit_condition = expr;
    return true;
  }
  expr = AnalyzeExpression(expr);
  int64_t value = 0;
  bool ok = EvaluateIntegerExpression(expr, &value);
  if (!ok) {
    SyntaxError(parser->syntax,
                "explicit specifier must be a constant expression");
  }
  ASTNodeDelete(expr);
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(decl));
  return ok && value != 0;
}

static void SetStructMemberOverloadAsmName(Struct* str,
                                           StructMember* first,
                                           StructMember* overload) {
  (void)str;
  (void)first;
  SetMemberFunctionAsmName(overload->symbol);
}

void AppendStructMemberOverload(TypeParser* parser, Struct* str,
                                       StructMember* first,
                                       StructMember* member) {
  if (member->is_member_function && member->symbol != NULL) {
    member->symbol->member_lookup_class = str;
  }
  VectorAppend(&str->members, member);
  StructMember* tail = first;
  while (tail->overload_next != NULL) {
    tail = tail->overload_next;
  }
  tail->overload_next = member;
  first->symbol->flags.is_overloaded = true;
  member->symbol->flags.is_overloaded = true;
  RegisterCXXVirtualMember(parser, str, member);
  SetStructMemberOverloadAsmName(str, first, first);
  SetStructMemberOverloadAsmName(str, first, member);
  (void)parser;
}

static bool SkipInlineMemberFunctionBody(TypeParser* parser) {
  if (!LexMatch(parser->lex, TOK(lbrace))) {
    return false;
  }
  int brace_count = 1;
  while (brace_count > 0 && !LexEof(parser->lex)) {
    if (LexLookingAt(parser->lex, TOK(lbrace))) {
      brace_count++;
    } else if (LexLookingAt(parser->lex, TOK(rbrace))) {
      brace_count--;
    }
    LexNextToken(parser->lex);
  }
  return true;
}

static void SkipBalanced(TypeParser* parser, Token open, Token close) {
  if (!LexMatch(parser->lex, open)) {
    return;
  }
  int depth = 1;
  while (depth > 0 && !LexEof(parser->lex)) {
    if (LexLookingAt(parser->lex, open)) {
      depth++;
    } else if (LexLookingAt(parser->lex, close)) {
      depth--;
    }
    LexNextToken(parser->lex);
  }
}

// Skip a constructor mem-initializer list (`: a(x), b{y}`) so the following
// function body can be captured with it and re-parsed in complete-class
// context.  Brace initializers are consumed here; the function body's `{` is
// left unconsumed.
static void SkipCXXConstructorInitializerList(TypeParser* parser) {
  if (!LexMatch(parser->lex, TOK(colon))) {
    return;
  }
  while (!LexEof(parser->lex) && !LexLookingAt(parser->lex, TOK(lbrace))) {
    while (!LexEof(parser->lex) &&
           !LexLookingAt(parser->lex, TOK(lparen)) &&
           !LexLookingAt(parser->lex, TOK(lbrace))) {
      LexNextToken(parser->lex);
    }
    if (LexLookingAt(parser->lex, TOK(lparen))) {
      SkipBalanced(parser, TOK(lparen), TOK(rparen));
    } else if (LexLookingAt(parser->lex, TOK(lbrace))) {
      SkipBalanced(parser, TOK(lbrace), TOK(rbrace));
    } else {
      break;
    }
    LexMatch(parser->lex, TOK(ellipsis));
    if (!LexMatch(parser->lex, TOK(comma))) {
      break;
    }
  }
}

static bool SkipConstructorInitializersAndBody(TypeParser* parser) {
  SkipCXXConstructorInitializerList(parser);
  return SkipInlineMemberFunctionBody(parser);
}

static void SkipCatchHandlers(TypeParser* parser) {
  while (LexMatch(parser->lex, TOK(catch))) {
    if (LexLookingAt(parser->lex, TOK(lparen))) {
      SkipBalanced(parser, TOK(lparen), TOK(rparen));
    }
    if (LexLookingAt(parser->lex, TOK(lbrace))) {
      SkipBalanced(parser, TOK(lbrace), TOK(rbrace));
    }
  }
}

static void AddTemplateParameterScopeSymbols(
    Syntax* syntax, const Vector* template_parameters) {
  if (template_parameters == NULL) {
    return;
  }
  for (size_t i = 0; i < template_parameters->length; i++) {
    TemplateParameter* parameter = template_parameters->value.p[i];
    if (parameter == NULL || parameter->name.length == 0) {
      continue;
    }
    TypeRecord* parameter_type = NULL;
    if (parameter->kind == kTemplateParameterType) {
      parameter_type =
          NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
      parameter_type->template_parameter_index = parameter->index;
      TypeMutableDependent(parameter_type)->template_parameter_name =
          NewString(parameter->name.value);
    } else if (parameter->type != NULL) {
      parameter_type = TypeRecordCopy(parameter->type);
    } else {
      continue;
    }
    // NTTPs must not be typedefs: `StorageT<I>` would then parse `I` as the
    // parameter's *type* (`int`) rather than as a dependent value, and the
    // template-id would look concrete.
    Storage storage = parameter->kind == kTemplateParameterType ? STO(typedef)
                                                                : STO(implicit);
    Symbol* symbol = NewSymbol(parameter->name.value, parameter_type, storage);
    symbol->flags.invented = true;
    symbol->flags.is_template_parameter = true;
    symbol->flags.is_template_type_parameter =
        parameter->kind == kTemplateParameterType;
    symbol->flags.is_parameter_pack = parameter->is_parameter_pack;
    symbol->template_parameter_index = parameter->index;
    SyntaxAddSymbol(syntax, symbol);
  }
}

static void AddFunctionTemplateParameterScopeSymbols(Syntax* syntax,
                                                     TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func)) {
    return;
  }
  AddTemplateParameterScopeSymbols(
      syntax, &FunctionExtraOf(&func->info.function)->template_parameters);
}

// Inline bodies of a nested class are replayed when the enclosing class is
// finished, after the nested class template's parameter scope has been closed.
// `open_class` is the class whose scope is still active; every class between
// the member's owner and that class must have its template parameters
// reinstalled or names such as `T` in `Manager<T>::Value` are not found.
static void AddClosedClassTemplateParameterSymbols(Syntax* syntax,
                                                   Struct* owner,
                                                   Struct* open_class) {
  if (owner == NULL || owner == open_class) {
    return;
  }
  AddClosedClassTemplateParameterSymbols(syntax, owner->lexical_parent,
                                         open_class);
  AddTemplateParameterScopeSymbols(syntax, &owner->template_parameters);
}

static Vector* InnermostClosedClassTemplateParameters(Struct* owner,
                                                      Struct* open_class) {
  for (Struct* scope = owner; scope != NULL && scope != open_class;
       scope = scope->lexical_parent) {
    if (scope->template_parameters.length > 0) {
      return &scope->template_parameters;
    }
  }
  return NULL;
}

static void AddInlineFunctionScopeSymbols(Syntax* syntax, TypeRecord* func) {
  Vector* formals = &func->info.function.prototype;
  for (size_t i = 0; i < formals->length; i++) {
    Symbol* formal = formals->value.p[i];
    // A function parameter is a block-scope name and hides a class member of
    // the same name in the body ([basic.scope.block], [basic.lookup.unqual]).
    // Marking it block-scope makes the member name-hiding redirect (see
    // BuildValueName in expr_parser.c) leave references to the parameter alone
    // instead of rewriting them to `this->member`.  This matters once inline
    // bodies are parsed in complete-class context, where a later-declared
    // member (e.g. `data()`/`size()`) is visible while the body is analyzed.
    formal->flags.is_block_scope = true;
    InsertLocalSymbol(syntax->local_symbol_stack, formal);
  }
}

// Parse a constructor/destructor's trailing requires-clause (C++20), e.g.
// `Class() requires C<T> = default;`.  The regular function-declarator path
// handles this in ParseCXXTrailingRequiresClause, but constructors are parsed
// through a dedicated path that must consume the clause before the pure/default
// specifier is examined, otherwise the leftover `requires` token is mistaken
// for the start of a new member declaration.
static void ParseCXXSpecialMemberTrailingRequires(TypeParser* parser,
                                                   TypeRecord* func) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX20) || func == NULL ||
      !TypeIsFunction(func) ||
      !LexLookingAt(parser->lex, TOK(requires))) {
    return;
  }
  SyntaxOpenScope(parser->syntax);
  if (parser->cxx_member_owner != NULL) {
    SyntaxInsertClassMembersForConstraint(parser->syntax,
                                          parser->cxx_member_owner);
  }
  for (size_t i = 0; i < func->info.function.prototype.length; i++) {
    Symbol* formal = func->info.function.prototype.value.p[i];
    if (formal != NULL && formal->name.length > 0) {
      InsertLocalSymbol(parser->syntax->local_symbol_stack, formal);
    }
  }
  ConstraintExpr* constraint = ConceptsParseRequiresClause(parser->syntax);
  SyntaxCloseScope(parser->syntax);
  if (constraint != NULL) {
    AddOwnedAssociatedConstraint(
        &FunctionMutableExtra(&func->info.function)->associated_constraint,
        constraint);
  }
}

void QueueInlineMemberFunctionDefinition(Symbol* symbol) {
  CompilerQueuePendingFunctionDefinition(symbol);
}

static void QueueInlineConstructorPreamble(Symbol* symbol,
                                           CXXConstructorInitList* initializers) {
  if (symbol == NULL || initializers == NULL) {
    return;
  }
  if (!pending_inline_constructor_preambles_initialized) {
    VectorInit(&pending_inline_constructor_preambles);
    pending_inline_constructor_preambles_initialized = true;
  }
  PendingInlineConstructorPreamble* pending =
      malloc(sizeof(PendingInlineConstructorPreamble));
  pending->symbol = symbol;
  pending->initializers = initializers;
  VectorAppend(&pending_inline_constructor_preambles, pending);
}

static void QueueTemplateConstructorInitializers(
    Symbol* symbol, CXXConstructorInitList* initializers) {
  if (symbol == NULL || initializers == NULL) {
    return;
  }
  if (!template_constructor_initializers_initialized) {
    VectorInit(&template_constructor_initializers);
    template_constructor_initializers_initialized = true;
  }
  TemplateConstructorInitializers* stored =
      malloc(sizeof(TemplateConstructorInitializers));
  stored->symbol = symbol;
  stored->initializers = initializers;
  stored->source_owner = NULL;
  stored->enclosing_origin = NULL;
  stored->enclosing_args = NULL;
  VectorAppend(&template_constructor_initializers, stored);
}

static TemplateConstructorInitializers* FindTemplateConstructorInitializersEntry(
    Symbol* symbol) {
  if (!template_constructor_initializers_initialized || symbol == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < template_constructor_initializers.length; i++) {
    TemplateConstructorInitializers* stored =
        template_constructor_initializers.value.p[i];
    if (stored != NULL && stored->symbol == symbol) {
      return stored;
    }
  }
  for (size_t i = 0; i + 1 < inherited_constructor_template_aliases.length;
       i += 2) {
    if (inherited_constructor_template_aliases.value.p[i] == symbol) {
      return FindTemplateConstructorInitializersEntry(
          inherited_constructor_template_aliases.value.p[i + 1]);
    }
  }
  return NULL;
}

void RegisterTemplateConstructorInitializers(
    Symbol* symbol, CXXConstructorInitList* initializers) {
  if (FindTemplateConstructorInitializers(symbol) == NULL) {
    QueueTemplateConstructorInitializers(symbol, initializers);
  }
}

void SetTemplateConstructorInitializersOrigin(Symbol* symbol,
                                              Struct* source_owner,
                                              Symbol* enclosing_origin,
                                              Vector* enclosing_args) {
  TemplateConstructorInitializers* stored =
      FindTemplateConstructorInitializersEntry(symbol);
  if (stored == NULL) {
    if (enclosing_args != NULL) {
      VectorDeleteWithContents(enclosing_args,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
    }
    return;
  }
  stored->source_owner = source_owner;
  if (enclosing_origin != NULL && enclosing_args != NULL) {
    stored->enclosing_origin = enclosing_origin;
    stored->enclosing_args = enclosing_args;
  } else if (enclosing_args != NULL) {
    VectorDeleteWithContents(enclosing_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
}

Symbol* FindTemplateConstructorInitializersEnclosing(Symbol* symbol,
                                                     Vector** enclosing_args) {
  TemplateConstructorInitializers* stored =
      FindTemplateConstructorInitializersEntry(symbol);
  if (stored == NULL || stored->enclosing_origin == NULL) {
    return NULL;
  }
  *enclosing_args = stored->enclosing_args;
  return stored->enclosing_origin;
}

// Associate the deferred constructor member-initializer list already recorded
// for `from` with `to`.  Used when a class-template instantiation creates a
// class-level member function *template* constructor (`to`) from the primary
// template's constructor (`from`): the preamble is not inserted at
// class-instantiation time (its own template parameters are still unbound), so
// the per-call instantiation must be able to rediscover the init-list keyed on
// the class-level symbol it clones from.
//
// The init-list is cloned (rather than the pointer shared) and its parameter
// references are re-pointed from `from`'s prototype to `to`'s.  The class-level
// constructor `to` has its own freshly cloned prototype, and the per-call
// preamble insertion builds its clone maps off that prototype.  If the shared
// list kept naming `from`'s parameters, those maps would miss them and a pack
// initializer such as `value(std::forward<Args>(args)...)` would fail to expand
// (its `args` pack would never be found), reintroducing the parameter's
// dependent type into `std::forward`'s explicit argument.
void CopyTemplateConstructorInitializersKey(Symbol* from, Symbol* to,
                                            Vector* enclosing_args) {
  if (from == NULL || to == NULL || from == to) {
    return;
  }
  CXXConstructorInitList* inits = FindTemplateConstructorInitializers(from);
  if (inits != NULL && FindTemplateConstructorInitializers(to) == NULL) {
    CXXConstructorInitList* cloned =
        SyntaxCXXConstructorInitListCloneDeferred(inits);
    // `from` (the primary constructor) numbers its own template parameters after
    // the enclosing class's; `to` (the class-level clone) resets its base to 0.
    // Substitute the class arguments first, then rebase, so a use of the class
    // parameter (`make_unique<S>`) is bound before the member's own parameters
    // slide down onto index 0.  Only the enclosing prefix is applied: a longer
    // vector would bind the member's parameters during this class-level clone.
    int rebase_base = TypeIsFunction(from->type)
                          ? FunctionExtraOf(&from->type->info.function)
                                ->template_parameter_base
                          : 0;
    // A constructor of `Once<R>::Adaptor<Callable>` numbers `[R, Callable, F]`.
    // Cloned into `Once<char>::Adaptor`, still a template, only `R` is bound:
    // `Callable` and `F` move down together.
    int to_base =
        TypeIsFunction(to->type)
            ? FunctionExtraOf(&to->type->info.function)->template_parameter_base
            : 0;
    if (to_base > 0 && to_base < rebase_base) {
      rebase_base -= to_base;
    }
    // `to` is a complete class's constructor template: keep the primary's
    // list and substitute every argument at once per instantiation.  The
    // class arguments alone cannot expand a class pack (`v(c(A()...))`), and
    // rebasing what they leave behind misses types inside the actuals
    // (`Once(Ignore<C>{c}, 0)`).
    if (to_base == 0 && rebase_base > 0 && enclosing_args != NULL &&
        (int)enclosing_args->length >= rebase_base) {
      QueueTemplateConstructorInitializers(to, cloned);
      TemplateConstructorInitializers* entry =
          FindTemplateConstructorInitializersEntry(to);
      entry->source_owner = FindTemplateConstructorInitializersSourceOwner(from);
      if (entry->source_owner == NULL && TypeIsFunction(from->type)) {
        entry->source_owner = from->type->info.function.cxx_member_owner;
      }
      entry->enclosing_origin = from;
      entry->enclosing_args = NewVector();
      for (int i = 0; i < rebase_base; i++) {
        VectorAppend(entry->enclosing_args,
                     TemplateArgumentCopy(enclosing_args->value.p[i]));
      }
      return;
    }
    Vector enclosing_prefix;
    Vector* subst_args = enclosing_args;
    bool own_prefix = false;
    if (enclosing_args != NULL && rebase_base > 0 &&
        (int)enclosing_args->length > rebase_base) {
      VectorInit(&enclosing_prefix);
      for (int i = 0; i < rebase_base; i++) {
        VectorAppend(&enclosing_prefix, enclosing_args->value.p[i]);
      }
      subst_args = &enclosing_prefix;
      own_prefix = true;
    }
    SyntaxCXXConstructorInitListRemapFormals(cloned, from->type, to->type,
                                             rebase_base, subst_args);
    if (own_prefix) {
      VectorDestruct(&enclosing_prefix);
    }
    QueueTemplateConstructorInitializers(to, cloned);
    Struct* source_owner = FindTemplateConstructorInitializersSourceOwner(from);
    if (source_owner == NULL && TypeIsFunction(from->type)) {
      source_owner = from->type->info.function.cxx_member_owner;
    }
    Struct* to_owner = TypeIsFunction(to->type)
                           ? to->type->info.function.cxx_member_owner
                           : NULL;
    if (source_owner != to_owner) {
      FindTemplateConstructorInitializersEntry(to)->source_owner = source_owner;
    }
  }
}

CXXConstructorInitList* FindTemplateConstructorInitializers(
    Symbol* symbol) {
  TemplateConstructorInitializers* stored =
      FindTemplateConstructorInitializersEntry(symbol);
  return stored != NULL ? stored->initializers : NULL;
}

Struct* FindTemplateConstructorInitializersSourceOwner(Symbol* symbol) {
  TemplateConstructorInitializers* stored =
      FindTemplateConstructorInitializersEntry(symbol);
  return stored != NULL ? stored->source_owner : NULL;
}

// An inline member function body whose parse was deferred until the enclosing
// class is complete.  `body_text` holds the body's macro-expanded source
// (starting at the opening '{'), captured when the body was first scanned; it is
// replayed from a string source with the preprocessor suppressed so that
// unqualified names bind in complete-class context without re-running the
// preprocessor against a possibly drifted macro state.  `body_lineno` /
// `body_file_index` / `body_path_index` / `body_is_system_header` tag the replay
// source so tokens keep their original diagnostic locations.  `initializers`
// holds the already-parsed constructor member-initializer list (owned; consumed
// by FinishInlineMemberFunctionBody).
typedef struct {
  Symbol* member_symbol;
  String body_text;
  int body_lineno;
  uint32_t body_file_index;
  size_t body_path_index;
  bool body_is_system_header;
  CXXConstructorInitList initializers;
  ParserContext old_context;
} DeferredInlineBody;

// Parse the statements of an inline member function body and perform the
// post-body bookkeeping (constructor preamble, member/base destructor calls,
// definition queueing).  Assumes a fresh function scope is open, the scope
// symbols (parameters and `this`) have been inserted, and the lexer is
// positioned at the body's opening '{'.  Consumes the body and its optional
// trailing ';', closes the scope and restores `syntax->context` to
// `old_context`.  Takes ownership of `*cxx_initializers`.
static void FinishInlineMemberFunctionBody(
    TypeParser* parser, Symbol* member_symbol,
    CXXConstructorInitList* cxx_initializers, ParserContext old_context) {
  Syntax* syntax = parser->syntax;
  LexMatch(parser->lex, TOK(lbrace));
  SyntaxRejectIncompleteFunctionDefinitionTypes(syntax, member_symbol->type);

  int errors_before = NumErrors();
  TypeRecord* old_current_function = compiler->current_function;
  compiler->current_function = member_symbol->type;
  Vector* body = NewVector();
  bool seen_statement = false;
  while (!LexLookingAt(parser->lex, TOK(rbrace)) && !LexEof(parser->lex)) {
    ASTNode* stmt;
    if (SyntaxLookingAtDeclaration(syntax)) {
      if (seen_statement) {
        SyntaxWarning(syntax, "declaration-after-statement",
                      "declaration after statement");
      }
      stmt = SyntaxParseLocalDeclaration(syntax);
    } else {
      seen_statement = true;
      stmt = SyntaxParseStatement(syntax, TC(semicolon));
    }
    if (stmt != NULL) {
      VectorAppend(body, stmt);
    }
  }

  CXXConstructorInitList* deferred_initializers = NULL;
  if (member_symbol->type->info.function.is_constructor) {
    if (syntax->parsing_template_declaration) {
      deferred_initializers =
          SyntaxCXXConstructorInitListCloneRaw(cxx_initializers);
    } else {
      deferred_initializers = malloc(sizeof(CXXConstructorInitList));
      *deferred_initializers = *cxx_initializers;
    }
  } else {
    SyntaxInsertCXXConstructorPreamble(syntax, member_symbol->type, body,
                                       cxx_initializers,
                                       member_symbol->location);
  }
  AppendCXXMemberDestructorCalls(member_symbol->type, body,
                                 member_symbol->location);
  AppendCXXBaseDestructorCalls(syntax, member_symbol->type, body,
                               member_symbol->location);
  SyntaxCloseScope(syntax);
  syntax->context = old_context;
  compiler->current_function = old_current_function;
  member_symbol->type->info.function.body =
      NewCompoundStatementASTNode(body, parser->lex->current_token_location);
  member_symbol->type->info.function.body_had_parse_errors =
      NumErrors() != errors_before;
  VectorAppend(&compiler->declaration_asts,
               member_symbol->type->info.function.body);
  SyntaxNeedBracket(syntax, TOK(rbrace), TC(decl));

  if (!syntax->parsing_template_declaration) {
    QueueInlineMemberFunctionDefinition(member_symbol);
  }
  LexMatch(parser->lex, TOK(semicolon));
  if (deferred_initializers != NULL) {
    if (syntax->parsing_template_declaration) {
      QueueTemplateConstructorInitializers(member_symbol, deferred_initializers);
      SyntaxCXXConstructorInitListDestruct(cxx_initializers);
    } else {
      QueueInlineConstructorPreamble(member_symbol, deferred_initializers);
    }
  } else {
    SyntaxCXXConstructorInitListDestruct(cxx_initializers);
  }
}

// Decide whether an inline member function body should be parsed later, once
// the whole class is defined, rather than at the point it textually appears.
// Deferring gives the body a complete-class context so unqualified names bind
// to members declared later in the class (e.g. `front()` calling `begin()`,
// or a constructor template calling a later-declared `InitializeStorage`),
// matching [class.mem]/7.  Member templates restore their template-parameter
// scope in FlushDeferredInlineMemberBodies before the body is re-parsed.
static bool ShouldDeferInlineMemberBody(TypeParser* parser,
                                        Symbol* member_symbol) {
  if (!CompilerIsCXX()) {
    return false;
  }
  if (parser->deferred_inline_bodies == NULL) {
    return false;
  }
  if (member_symbol == NULL || member_symbol->type == NULL ||
      !TypeIsFunction(member_symbol->type)) {
    return false;
  }
  return true;
}

static bool ParseInlineMemberFunctionBody(TypeParser* parser,
                                          Symbol* member_symbol) {
  Syntax* syntax = parser->syntax;
  ParserContext old_context = syntax->context;
  syntax->context = kParsingBlockScope;
  SyntaxOpenScope(syntax);
  AddInlineFunctionScopeSymbols(syntax, member_symbol->type);

  CXXConstructorInitList cxx_initializers;
  SyntaxCXXConstructorInitListInit(&cxx_initializers);
  // `try` of a function-try-block is captured with the body when parsing is
  // deferred, so the handlers are re-parsed in complete-class context.
  bool function_try = false;
  // A function-try-block is parsed immediately. Deferring it drops the
  // handler-seq from the captured body.
  if (LexMatch(parser->lex, TOK(try))) {
    function_try = true;
  }
  bool defer_mem_initializers =
      !function_try &&
      ShouldDeferInlineMemberBody(parser, member_symbol) &&
      LexLookingAt(parser->lex, TOK(colon));
  if (!defer_mem_initializers) {
    SyntaxParseCXXConstructorInitializerList(syntax, member_symbol->type,
                                             &cxx_initializers);
  }
  if (CompilerCXXAtLeast(kLanguageStandardCXX20) &&
      LexLookingAt(parser->lex, TOK(requires))) {
    ConstraintExpr* constraint = ConceptsParseRequiresClause(syntax);
    if (constraint != NULL && TypeIsFunction(member_symbol->type)) {
      AddOwnedAssociatedConstraint(
          &FunctionMutableExtra(&member_symbol->type->info.function)
               ->associated_constraint,
          constraint);
    } else {
      ConstraintExprDelete(constraint);
    }
  }
  if (!function_try && !defer_mem_initializers &&
      LexMatch(parser->lex, TOK(try))) {
    function_try = true;
    SyntaxParseCXXConstructorInitializerList(syntax, member_symbol->type,
                                             &cxx_initializers);
  }
  if (!defer_mem_initializers && !LexLookingAt(parser->lex, TOK(lbrace))) {
    SyntaxCloseScope(syntax);
    syntax->context = old_context;
    SyntaxCXXConstructorInitListDestruct(&cxx_initializers);
    return false;
  }

  member_symbol->flags.is_defined = true;
  member_symbol->flags.is_inline_defn = true;
  if (!StorageIs(member_symbol->storage, STO(static))) {
    member_symbol->flags.is_weak = true;
  }
  member_symbol->type->info.function.is_inline = true;
  member_symbol->type->info.function.definition = true;
  member_symbol->type->info.function.is_user_provided = true;
  member_symbol->value.func_defn = member_symbol;

  if (!function_try && ShouldDeferInlineMemberBody(parser, member_symbol)) {
    // Capture the body's already-expanded text (from the '{') and skip it; it is
    // re-parsed by FlushDeferredInlineMemberBodies once every member is known.
    // The constructor member-initializer list, already parsed above, is carried
    // along so the preamble can be built against the same AST.
    Lex* lex = parser->lex;
    DeferredInlineBody* deferred = malloc(sizeof(DeferredInlineBody));
    deferred->member_symbol = member_symbol;
    deferred->body_lineno = lex->source->lineno;
    deferred->body_file_index = lex->source->file_index;
    deferred->body_path_index = lex->source->path_index;
    deferred->body_is_system_header = lex->source->is_system_header;
    StringInit(&deferred->body_text, NULL);
    LexBeginCapture(lex, &deferred->body_text);
    deferred->initializers = cxx_initializers;  // ownership moved
    deferred->old_context = old_context;
    if (defer_mem_initializers) {
      LexMatch(parser->lex, TOK(try));
      SkipConstructorInitializersAndBody(parser);
      SkipCatchHandlers(parser);
    } else {
      SkipInlineMemberFunctionBody(parser);
      if (function_try) {
        SkipCatchHandlers(parser);
      }
    }
    LexEndCapture(lex);
    LexMatch(lex, TOK(semicolon));
    SyntaxCloseScope(syntax);
    syntax->context = old_context;
    VectorAppend(parser->deferred_inline_bodies, deferred);
    return true;
  }

  FinishInlineMemberFunctionBody(parser, member_symbol, &cxx_initializers,
                                 old_context);
  if (function_try) {
    SyntaxOpenScope(syntax);
    AddInlineFunctionScopeSymbols(syntax, member_symbol->type);
    Vector* catches = SyntaxParseCatchHandlers(syntax, TC(decl));
    SyntaxCloseScope(syntax);
    SyntaxWrapFunctionTryBlock(member_symbol->type, catches);
    LexMatch(parser->lex, TOK(semicolon));
  }
  return true;
}

// Re-parse the inline member function bodies whose parsing was deferred while
// the class body was scanned.  Called once the class's member declarations are
// all registered but before the class scope is torn down, so every member is
// visible to unqualified name lookup inside each body (complete-class context).
// Each body is re-lexed from its captured text; the main lexer is checkpointed
// beforehand and restored to the end-of-members position afterwards.
static void FlushDeferredInlineMemberBodies(TypeParser* parser,
                                            Vector* deferred) {
  if (deferred == NULL || deferred->length == 0) {
    return;
  }
  Syntax* syntax = parser->syntax;
  Lex* lex = parser->lex;
  // Save the lexer position at the end of the class body so parsing can resume
  // there once every deferred body has been replayed.
  LexCheckpoint end_checkpoint;
  LexCheckpointSave(lex, &end_checkpoint);
  for (size_t i = 0; i < deferred->length; i++) {
    DeferredInlineBody* entry = deferred->value.p[i];

    // Re-lex the recorded body from a throwaway string source with the
    // preprocessor suppressed, so the already-expanded text is tokenized exactly
    // as first seen.  The source is tagged with the body's original file index
    // and starting line so tokens carry correct diagnostic locations.
    String* text = NewString(NULL);
    StringSetString(text, &entry->body_text);
    Source* replay = NewSourceFromString("<deferred-inline-body>", text);
    replay->file_index = entry->body_file_index;
    replay->lineno = entry->body_lineno - 1;
    replay->path_index = entry->body_path_index;
    replay->is_system_header = entry->body_is_system_header;

    lex->source = replay;
    lex->suppress_preprocessing = true;
    LexWillChangeLine(lex);
    StringClear(&lex->line);
    lex->pos = 0;
    LexNextToken(lex);  // Prime the first token (':' or '{').

    Vector* old_template_parameters = syntax->current_template_parameters;
    int old_template_parameter_count = syntax->current_template_parameter_count;
    bool old_parsing_template = syntax->parsing_template_declaration;
    TypeRecord* func = entry->member_symbol->type;
    bool func_is_template =
        func != NULL && TypeIsFunction(func) &&
        FunctionExtraOf(&func->info.function)->template_parameter_count > 0;
    Struct* member_owner =
        func != NULL && TypeIsFunction(func)
            ? func->info.function.cxx_member_owner
            : NULL;
    // The function's own parameters replace the class list for the body, but
    // pack expansions in the body still name the class packs
    // (`Type<Elements>::type()...` inside `ElementIndex<T>`).  Those packs
    // are still on the surrounding parameter list: they are moved onto the
    // class only after the body has been parsed.
    Vector visible_parameters;
    VectorInit(&visible_parameters);
    bool using_visible_parameters = false;
    if (func_is_template) {
      if (old_template_parameters != NULL) {
        for (size_t p = 0; p < old_template_parameters->length; p++) {
          VectorAppend(&visible_parameters,
                       old_template_parameters->value.p[p]);
        }
      }
      for (Struct* scope = member_owner; scope != NULL;
           scope = scope->lexical_parent) {
        for (size_t p = 0; p < scope->template_parameters.length; p++) {
          VectorAppend(&visible_parameters,
                       scope->template_parameters.value.p[p]);
        }
      }
      const Vector* function_parameters =
          &FunctionExtraOf(&func->info.function)->template_parameters;
      for (size_t p = 0; p < function_parameters->length; p++) {
        VectorAppend(&visible_parameters, function_parameters->value.p[p]);
      }
      syntax->current_template_parameters = &visible_parameters;
      using_visible_parameters = true;
      syntax->current_template_parameter_count =
          FunctionExtraOf(&func->info.function)->template_parameter_base +
          FunctionExtraOf(&func->info.function)->template_parameter_count;
      syntax->parsing_template_declaration = true;
    } else {
      Vector* class_parameters = InnermostClosedClassTemplateParameters(
          member_owner, parser->cxx_member_owner);
      if (class_parameters != NULL &&
          (syntax->current_template_parameters == NULL ||
           syntax->current_template_parameters->length == 0)) {
        syntax->current_template_parameters = class_parameters;
        int count = syntax->current_template_parameter_count;
        for (size_t p = 0; p < class_parameters->length; p++) {
          TemplateParameter* parameter = class_parameters->value.p[p];
          if (parameter != NULL && parameter->index + 1 > count) {
            count = parameter->index + 1;
          }
        }
        syntax->current_template_parameter_count = count;
        syntax->parsing_template_declaration = true;
      } else if (class_parameters != NULL) {
        syntax->parsing_template_declaration = true;
      }
    }

    syntax->context = kParsingBlockScope;
    SyntaxOpenScope(syntax);
    // The enclosing class is still cxx_class_head when a nested class's body
    // was deferred until that class finished.  Unqualified lookup starts there
    // and would miss this function's own class (`Pointee` inside
    // `PointeeMatcher::Impl`).  Point the head at the function's class; the
    // lookup walks lexical_parent, so enclosing members stay visible.
    Struct* saved_class_head = syntax->cxx_class_head;
    if (member_owner != NULL) {
      syntax->cxx_class_head = member_owner;
    }
    AddClosedClassTemplateParameterSymbols(syntax, member_owner,
                                           parser->cxx_member_owner);
    if (func_is_template) {
      AddFunctionTemplateParameterScopeSymbols(syntax, func);
    }
    AddInlineFunctionScopeSymbols(syntax, entry->member_symbol->type);
    // Mem-initializer lists captured with the body are parsed here so
    // names such as `&Class::LaterMember<T>` resolve in complete-class context.
    TypeRecord* saved_fn = compiler->current_function;
    compiler->current_function = entry->member_symbol->type;
    bool function_try = LexMatch(lex, TOK(try));
    SyntaxParseCXXConstructorInitializerList(syntax, entry->member_symbol->type,
                                             &entry->initializers);
    compiler->current_function = saved_fn;
    FinishInlineMemberFunctionBody(parser, entry->member_symbol,
                                   &entry->initializers, entry->old_context);
    if (function_try) {
      SyntaxOpenScope(syntax);
      AddInlineFunctionScopeSymbols(syntax, entry->member_symbol->type);
      Vector* catches = SyntaxParseCatchHandlers(syntax, TC(decl));
      SyntaxCloseScope(syntax);
      SyntaxWrapFunctionTryBlock(entry->member_symbol->type, catches);
      LexMatch(lex, TOK(semicolon));
    }
    syntax->cxx_class_head = saved_class_head;

    syntax->current_template_parameters = old_template_parameters;
    syntax->current_template_parameter_count = old_template_parameter_count;
    syntax->parsing_template_declaration = old_parsing_template;
    if (using_visible_parameters) {
      VectorDestruct(&visible_parameters);
    }

    lex->suppress_preprocessing = false;
    lex->source = NULL;  // Real source is reinstated by end_checkpoint below.
    SourceDelete(replay);
    StringDestruct(&entry->body_text);
    free(entry);
  }
  LexCheckpointRestore(lex, &end_checkpoint);
  LexCheckpointDestruct(&end_checkpoint);
  VectorClear(deferred);
}

// True when the member declaration ahead declares a function (`R name(`)
// whose return type may name a specialization of the class itself.  A
// template-id followed by `::` (`Traits<Self>::type f();`) needs its members
// now, so it is excluded.
static bool MemberDeclarationLooksLikeFunction(Lex* lex) {
  LexCheckpoint checkpoint;
  LexCheckpointSave(lex, &checkpoint);
  int nesting = 0;
  int angles = 0;
  bool previous_was_identifier = false;
  bool previous_closed_angle = false;
  bool result = false;
  for (int steps = 0; steps < 256 && !LexEof(lex); steps++) {
    if (previous_closed_angle && LexLookingAt(lex, TOK(coloncolon))) {
      break;
    }
    bool closed_angle = false;
    bool is_identifier = LexLookingAt(lex, TOK(identifier));
    if (nesting == 0) {
      if (angles == 0 && (LexLookingAt(lex, TOK(semicolon)) ||
                          LexLookingAt(lex, TOK(equal)) ||
                          LexLookingAt(lex, TOK(lbrace)) ||
                          LexLookingAt(lex, TOK(rbrace)) ||
                          LexLookingAt(lex, TOK(colon)) ||
                          LexLookingAt(lex, TOK(comma)))) {
        break;
      }
      // A top-level `operator` already identifies a function. Scanning its
      // name would count the `<` in `operator<` as an unmatched template opener.
      if (angles == 0 &&
          (LexLookingAt(lex, TOK(operator)) ||
           (previous_was_identifier && LexLookingAt(lex, TOK(lparen))))) {
        result = true;
        break;
      }
      if (LexLookingAt(lex, TOK(less))) {
        angles++;
      } else if (angles > 0 && LexLookingAt(lex, TOK(greater))) {
        angles--;
        closed_angle = true;
      } else if (angles > 0 && LexLookingAt(lex, TOK(greatergreater))) {
        angles = angles > 1 ? angles - 2 : 0;
        closed_angle = true;
      }
    }
    if (LexLookingAt(lex, TOK(lparen)) || LexLookingAt(lex, TOK(lsquare)) ||
        LexLookingAt(lex, TOK(lbrace))) {
      nesting++;
    } else if (nesting > 0 && (LexLookingAt(lex, TOK(rparen)) ||
                               LexLookingAt(lex, TOK(rsquare)) ||
                               LexLookingAt(lex, TOK(rbrace)))) {
      nesting--;
    }
    previous_was_identifier = is_identifier;
    previous_closed_angle = closed_angle;
    LexNextToken(lex);
  }
  LexCheckpointRestore(lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return result;
}

// True when `function` returns a specialization that was left as the primary
// template plus arguments because `str` or a forward-declared class was
// incomplete (see MemberDeclarationLooksLikeFunction).
static bool MemberFunctionReturnTypeIsDeferred(TypeRecord* function,
                                               Struct* str) {
  TypeRecord* deferred = TypeDeferredReturnSpecialization(function);
  return deferred != NULL &&
         (TypeTemplateArgumentsNameStruct(deferred->template_arguments, str) ||
          TypeTemplateArgumentsNameIncompleteClass(
              deferred->template_arguments));
}

void TypeMaterializePendingMemberReturnType(Syntax* syntax,
                                            TypeRecord* function) {
  Vector* pending = &syntax->pending_member_return_types;
  for (size_t i = 0; i < pending->length; i++) {
    Symbol* symbol = pending->value.p[i];
    if (symbol->type != function) {
      continue;
    }
    VectorDeleteElement(pending, i);
    TypeRecord* ret =
        TypeMaterializeClassTemplateSpecialization(syntax, function->next);
    if (ret != function->next) {
      TypeRecordIncRef(ret);
      TypeRecordDelete(function->next);
      function->next = ret;
    }
    return;
  }
}

static void MaterializeMemberReturnType(Syntax* syntax, Symbol* symbol) {
  TypeRecord* materialized =
      TypeMaterializeClassTemplateSpecialization(syntax, symbol->type);
  if (materialized != symbol->type) {
    SymbolSetType(symbol, materialized);
  }
}

// Instantiate the return-type template-ids deferred while `str` was
// incomplete, and those of earlier classes waiting on a class that has since
// been defined.  Specializations still naming a forward-declared class wait in
// syntax->pending_member_return_types.
static void MaterializeDeferredMemberReturnTypes(TypeParser* parser,
                                                 Struct* str) {
  Syntax* syntax = parser->syntax;
  Vector* pending = &syntax->pending_member_return_types;
  for (size_t i = 0; i < pending->length;) {
    Symbol* symbol = pending->value.p[i];
    TypeRecord* deferred = TypeDeferredReturnSpecialization(symbol->type);
    bool waiting = deferred != NULL && TypeTemplateArgumentsNameIncompleteClass(
                                           deferred->template_arguments);
    // A class enclosing `str` is still being defined and lacks its implicit
    // special members.
    for (Struct* outer = str->lexical_parent; deferred != NULL && !waiting &&
                                              outer != NULL;
         outer = outer->lexical_parent) {
      waiting = TypeTemplateArgumentsNameStruct(deferred->template_arguments,
                                                outer);
    }
    if (waiting) {
      i++;
      continue;
    }
    VectorDeleteElement(pending, i);
    if (deferred != NULL) {
      MaterializeMemberReturnType(syntax, symbol);
    }
  }
  // A class template pattern's `iterator<Self, false>` is substituted per
  // specialization; nothing in it was deferred.
  if (str->defining_template_scope_count != 0) {
    return;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || !member->is_member_function ||
        member->symbol == NULL ||
        !MemberFunctionReturnTypeIsDeferred(member->symbol->type, str)) {
      continue;
    }
    TypeRecord* deferred = TypeDeferredReturnSpecialization(
        member->symbol->type);
    if (TypeTemplateArgumentsNameIncompleteClass(
            deferred->template_arguments)) {
      VectorAppend(pending, member->symbol);
    } else {
      MaterializeMemberReturnType(syntax, member->symbol);
    }
  }
}

void ParseMemberFunctionContracts(TypeParser* parser, TypeRecord* func,
                                  Struct* owner, bool add_implicit_this) {
  if (parser->deferred_contracts == NULL || func == NULL ||
      !TypeIsFunction(func)) {
    SyntaxParseFunctionContracts(parser->syntax, func, owner,
                                 add_implicit_this);
    return;
  }
  if (!SyntaxLookingAtFunctionContract(parser->syntax)) {
    return;
  }
  DeferredContracts* entry = malloc(sizeof(DeferredContracts));
  entry->function_type = func;
  entry->member_owner = owner;
  entry->add_implicit_this = add_implicit_this;
  LexCheckpointSave(parser->lex, &entry->checkpoint);
  VectorAppend(parser->deferred_contracts, entry);
  SyntaxSkipFunctionContracts(parser->syntax);
}

// Parse the contracts skipped by ParseMemberFunctionContracts, now that every
// member of the class can be named.
static void FlushDeferredContracts(TypeParser* parser, Vector* deferred) {
  if (deferred->length == 0) {
    return;
  }
  Syntax* syntax = parser->syntax;
  Lex* lex = parser->lex;
  LexCheckpoint end_checkpoint;
  LexCheckpointSave(lex, &end_checkpoint);
  for (size_t i = 0; i < deferred->length; i++) {
    DeferredContracts* entry = deferred->value.p[i];
    TypeRecord* func = entry->function_type;
    LexCheckpointRestore(lex, &entry->checkpoint);
    Struct* old_access_context = compiler->current_class_access_context;
    compiler->current_class_access_context = entry->member_owner;
    Vector* old_template_parameters = syntax->current_template_parameters;
    int old_template_parameter_count =
        syntax->current_template_parameter_count;
    bool old_parsing_template = syntax->parsing_template_declaration;
    // As for noexcept: only a member template replaces the class parameters.
    if (FunctionExtraOf(&func->info.function)->template_parameters.length !=
        0) {
      FunctionInfoExtra* extra = FunctionMutableExtra(&func->info.function);
      syntax->current_template_parameters = &extra->template_parameters;
      syntax->current_template_parameter_count =
          extra->template_parameter_count;
      syntax->parsing_template_declaration = true;
    }
    SyntaxOpenScope(syntax);
    AddFunctionTemplateParameterScopeSymbols(syntax, func);
    SyntaxParseFunctionContracts(syntax, func, entry->member_owner,
                                 entry->add_implicit_this);
    SyntaxCloseScope(syntax);
    SyntaxDiagnoseInvalidFunctionContracts(syntax, func);
    if (func->info.function.is_explicitly_defaulted) {
      SyntaxError(syntax,
                  "a function defaulted on its first declaration cannot "
                  "have contract assertions");
    }
    syntax->current_template_parameters = old_template_parameters;
    syntax->current_template_parameter_count = old_template_parameter_count;
    syntax->parsing_template_declaration = old_parsing_template;
    compiler->current_class_access_context = old_access_context;
    LexCheckpointDestruct(&entry->checkpoint);
    free(entry);
  }
  LexCheckpointRestore(lex, &end_checkpoint);
  LexCheckpointDestruct(&end_checkpoint);
  VectorClear(deferred);
}

static void FlushDeferredNoexceptSpecifiers(TypeParser* parser,
                                            Vector* deferred) {
  if (deferred == NULL || deferred->length == 0) {
    return;
  }
  Syntax* syntax = parser->syntax;
  Lex* lex = parser->lex;
  LexCheckpoint end_checkpoint;
  LexCheckpointSave(lex, &end_checkpoint);
  for (size_t i = 0; i < deferred->length; ++i) {
    DeferredNoexceptSpecifier* entry = deferred->value.p[i];
    LexCheckpointRestore(lex, &entry->expression_checkpoint);
    TypeRecord* old_current_function = compiler->current_function;
    Struct* old_access_context = compiler->current_class_access_context;
    compiler->current_function = entry->function_type;
    compiler->current_class_access_context =
        entry->function_type->info.function.cxx_member_owner;
    Vector* old_template_parameters = syntax->current_template_parameters;
    int old_template_parameter_count =
        syntax->current_template_parameter_count;
    bool old_parsing_template = syntax->parsing_template_declaration;
    // A non-template member of a class template still depends on the class
    // parameters (`noexcept(traits<T>::value)`).  Replacing that scope with
    // the function's empty parameter list makes the lookup fail.  A member
    // template keeps its own parameters, which already include the enclosing
    // class parameters when the member was declared.
    if (FunctionExtraOf(&entry->function_type->info.function)
            ->template_parameters.length != 0) {
      syntax->current_template_parameters =
          &FunctionMutableExtra(&entry->function_type->info.function)
               ->template_parameters;
      syntax->current_template_parameter_count =
          FunctionExtraOf(&entry->function_type->info.function)
              ->template_parameter_count;
      syntax->parsing_template_declaration = true;
    }
    SyntaxOpenScope(syntax);
    AddFunctionTemplateParameterScopeSymbols(syntax, entry->function_type);
    AddInlineFunctionScopeSymbols(syntax, entry->function_type);
    ASTNode* expression = SyntaxParseSingleExpression(syntax, TC(exprsep));
    expression = AnalyzeExpression(expression);
    int64_t value = 1;
    if (!EvaluateIntegerExpression(expression, &value)) {
      value = 0;
    }
    entry->function_type->info.function.is_noexcept = value != 0;
    ASTNodeDelete(expression);
    SyntaxCloseScope(syntax);
    syntax->current_template_parameters = old_template_parameters;
    syntax->current_template_parameter_count =
        old_template_parameter_count;
    syntax->parsing_template_declaration = old_parsing_template;
    compiler->current_function = old_current_function;
    compiler->current_class_access_context = old_access_context;
    LexCheckpointDestruct(&entry->expression_checkpoint);
    free(entry);
  }
  LexCheckpointRestore(lex, &end_checkpoint);
  LexCheckpointDestruct(&end_checkpoint);
  VectorClear(deferred);
}

bool ConstructorPreambleIsPending(TypeRecord* func) {
  if (!pending_inline_constructor_preambles_initialized || func == NULL) {
    return false;
  }
  for (size_t i = 0; i < pending_inline_constructor_preambles.length; i++) {
    PendingInlineConstructorPreamble* pending =
        pending_inline_constructor_preambles.value.p[i];
    if (pending != NULL && pending->symbol != NULL &&
        pending->symbol->type == func) {
      return true;
    }
  }
  return false;
}

void FinalizePendingInlineConstructorPreambles(TypeParser* parser,
                                                     Struct* owner) {
  if (!pending_inline_constructor_preambles_initialized || owner == NULL) {
    return;
  }
  for (size_t i = 0; i < pending_inline_constructor_preambles.length; i++) {
    PendingInlineConstructorPreamble* pending =
        pending_inline_constructor_preambles.value.p[i];
    // Nested-class bodies stay deferred until the enclosing class is complete,
    // so their preambles are queued only when that outer class is finalized.
    // Matching the owner exactly drops those constructors and leaves
    // `locale::id`'s member initializers out of the emitted function.
    if (pending == NULL || pending->symbol == NULL ||
        pending->symbol->type == NULL ||
        pending->symbol->type->info.function.cxx_member_owner == NULL) {
      continue;
    }
    (void)owner;
    TypeRecord* func = pending->symbol->type;
    CompoundStatementASTNode* body = FunctionTryBodyCompound(func);
    if (body == NULL || body->statements == NULL) {
      continue;
    }
    SyntaxInsertCXXConstructorPreamble(parser->syntax, func, body->statements,
                                       pending->initializers,
                                       pending->symbol->location);
    // The deferred preamble shifts the statement indices used by goto checks.
    CompoundASTNodeRelinkStatements(body);
    SyntaxCXXConstructorInitListDestruct(pending->initializers);
    free(pending->initializers);
    pending->initializers = NULL;
    pending->symbol = NULL;
    free(pending);
    pending_inline_constructor_preambles.value.p[i] = NULL;
  }
}

static bool ParseClassSpecialMember(TypeParser* parser, Struct* str,
                                    String* class_name, CXXAccess access,
                                    bool is_virtual, bool is_inline,
                                    bool is_constexpr, bool is_consteval,
                                    bool is_explicit, bool is_member_template,
                                    Vector* member_template_parameters,
                                    ConstraintExpr* member_template_requires_clause,
                                    int member_template_parameter_base,
                                    Vector* leading_attributes) {
  if (!CompilerIsCXX() || class_name->length == 0) {
    return false;
  }

  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  bool is_destructor = LexMatch(parser->lex, TOK(tilde));
  if (!LexLookingAt(parser->lex, TOK(identifier)) ||
      !CXXClassNameMatchesUnqualifiedTemplateName(class_name,
                                                  &parser->lex->spelling)) {
    if (is_destructor) {
      SyntaxError(parser->syntax, "Expected class name after '~'");
      LexCheckpointDestruct(&checkpoint);
      return true;
    }
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    return false;
  }

  SourceLocation location = parser->lex->current_token_location;
  LexNextToken(parser->lex);
  if (!LexMatch(parser->lex, TOK(lparen))) {
    if (is_destructor) {
      SyntaxError(parser->syntax, "Expected '(' in destructor declaration");
      LexCheckpointDestruct(&checkpoint);
      return true;
    }
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    return false;
  }
  // `T (*name)(args)` is a pointer-to-function data member, not a constructor.
  if (!is_destructor &&
      (LexLookingAt(parser->lex, TOK(star)) ||
       LexLookingAt(parser->lex, TOK(amp)) ||
       LexLookingAt(parser->lex, TOK(ampamp)))) {
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    return false;
  }
  LexCheckpointDestruct(&checkpoint);

  if ((is_constexpr || is_consteval) &&
      !CompilerCXXAtLeast(kLanguageStandardCXX26) &&
      ParsedClassHasVirtualBases(str)) {
    SyntaxError(
        parser->syntax,
        "constexpr constructor or destructor with virtual bases requires C++26");
  }

  TypeParser proto_parser;
  TypeParserInit(&proto_parser, parser->lex, parser->syntax, STO(auto),
                 kParsingPrototype);
  proto_parser.cxx_member_owner = str;
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_constexpr = is_constexpr;
  func->info.function.is_consteval = is_consteval;
  // A constructor/destructor declaration inside the class is not itself an
  // inline definition.  FinishInlineMemberFunctionBody marks it inline when a
  // body is actually present.  `inline Scope();` still records inline so the
  // out-of-line definition (`Scope::Scope() {}`) has vague linkage.
  // constexpr/consteval declarations are implicitly inline even when their
  // definition appears elsewhere.
  func->info.function.is_inline = is_inline || is_constexpr || is_consteval;
  func->info.function.is_constructor = !is_destructor;
  func->info.function.is_destructor = is_destructor;
  // Only a constructor may be declared explicit; a destructor never converts.
  func->info.function.is_explicit = is_explicit && !is_destructor;
  if (!is_destructor && parser->syntax->pending_explicit_condition != NULL) {
    FunctionMutableExtra(&func->info.function)->explicit_condition =
        parser->syntax->pending_explicit_condition;
    parser->syntax->pending_explicit_condition = NULL;
  }
  if (is_virtual && !is_destructor) {
    SyntaxError(parser->syntax, "Constructors cannot be virtual");
  }
  func->info.function.is_virtual = is_virtual && is_destructor;
  TypeRecordChain(func, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  // Parameter names have function-prototype scope.  A dedicated scope keeps
  // them visible to default arguments, noexcept, and requires-clauses, then
  // drops them so a later member cannot see `TestInfo(string test_suite_name)`
  // as an unqualified `test_suite_name`.
  SyntaxOpenScope(parser->syntax);
  ParseFunctionPrototype(&proto_parser, func);
  if (func->info.function.has_explicit_object_parameter) {
    SyntaxError(
        parser->syntax,
        "constructors and destructors cannot have an explicit object parameter");
  }
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(exprsep));
  if (LexMatch(parser->lex, TOK(const))) {
    SyntaxError(parser->syntax, "Constructors and destructors cannot be const");
  }
  ParseCXXExceptionSpecifier(parser, func);
  ParseCXXVirtSpecifiers(parser, func);
  ParseCXXSpecialMemberTrailingRequires(parser, func);
  ParseMemberFunctionContracts(parser, func, str, true);
  ParseCXXPureSpecifier(parser, func);
  SyntaxDiagnoseInvalidFunctionContracts(parser->syntax, func);
  SyntaxCloseScope(parser->syntax);
  TypeParserDestruct(&proto_parser);
  if (func->info.function.has_explicit_object_parameter) {
    func->info.function.cxx_member_owner = str;
  } else {
    TypeRecordAddCXXThisParameter(func, str, location);
  }

  String member_name;
  StringInit(&member_name, is_destructor ? "~" : "");
  StringAppendString(&member_name, class_name);
  Symbol* member_symbol = NewSymbol(member_name.value, func, STO(implicit));
  member_symbol->location = location;
  func->info.function.symbol = member_symbol;
  if (is_member_template) {
    if (is_destructor) {
      // A destructor is never a template ([class.dtor]); a template following
      // `~Class` is ill-formed.
      SyntaxError(parser->syntax, "A destructor cannot be a template");
    } else {
      // Record the constructor as a member function template so overload
      // resolution deduces its parameters at the call site, exactly like an
      // ordinary member function template (e.g. `emplace`).
      member_symbol->flags.is_template = true;
      FunctionMutableExtra(&func->info.function)->template_parameter_count =
          (int)member_template_parameters->length;
      FunctionMutableExtra(&func->info.function)->template_parameter_base =
          member_template_parameter_base;
      VectorDestructWithContents(
          &FunctionMutableExtra(&func->info.function)->template_parameters,
          (VectorElementDestructor)TemplateParameterDelete,
          /*free_element=*/false);
      VectorInit(
          &FunctionMutableExtra(&func->info.function)->template_parameters);
      for (size_t i = 0; i < member_template_parameters->length; i++) {
        VectorAppend(
            &FunctionMutableExtra(&func->info.function)->template_parameters,
            member_template_parameters->value.p[i]);
      }
      // Ownership of the parameter entries has moved into the function type;
      // clear the source so the caller's cleanup frees only the vector.
      member_template_parameters->length = 0;
    }
  }
  FinalizeMemberFunctionTemplateConstraints(
      func, member_template_parameters, member_template_requires_clause);
  // Leading attributes (`[[nodiscard]] T();`) and trailing GNU attributes
  // (`T() __attribute__((cold))`) both appertain to the special member.
  // Constructors are not parsed as ordinary declarators, so trailing attrs
  // would otherwise be read as the next member.
  if (leading_attributes != NULL && leading_attributes->length > 0) {
    SymbolAppendAttributes(member_symbol, leading_attributes);
    VectorClear(leading_attributes);
  }
  Vector trailing_attributes = {0};
  VectorInit(&trailing_attributes);
  while (SyntaxParseCXXAlignas(parser->syntax, &trailing_attributes) ||
         SyntaxParseAnyAttribute(parser->syntax, &trailing_attributes)) {
  }
  SymbolAppendAttributes(member_symbol, &trailing_attributes);
  VectorDestruct(&trailing_attributes);
  SyntaxApplyDeclarationAttributes(parser->syntax, member_symbol);
  CXXFinalizeSpecialMemberMetadata(member_symbol, str, true);
  StructMember* member = NewStructMember(member_symbol);
  member->is_member_function = true;
  member->access = access;
  StructMember* existing = FindOwnStructMember(str, &member_name);
  if (existing == NULL) {
    AddStructMember(parser, str, member);
  } else if (!ReplaceHiddenUsingMember(parser, str, existing, member)) {
    if (!CanOverloadStructMember(existing, member)) {
      String diagnostic_name;
      StringInit(&diagnostic_name, NULL);
      SymbolFunctionDiagnosticName(member_symbol, &diagnostic_name);
      SyntaxError(parser->syntax, "Duplicate class member %s",
                  diagnostic_name.value);
      StringDestruct(&diagnostic_name);
      StructMemberDelete(member);
      StringDestruct(&member_name);
      SkipInlineMemberFunctionBody(parser);
      return true;
    }
    if (FindConstrainedMemberOverload(existing, member_symbol) != NULL) {
      String diagnostic_name;
      StringInit(&diagnostic_name, NULL);
      SymbolFunctionDiagnosticName(member_symbol, &diagnostic_name);
      SyntaxError(parser->syntax, "Duplicate class member %s",
                  diagnostic_name.value);
      StringDestruct(&diagnostic_name);
      StructMemberDelete(member);
      StringDestruct(&member_name);
      SkipInlineMemberFunctionBody(parser);
      return true;
    }
    AppendStructMemberOverload(parser, str, existing, member);
  }
  StringDestruct(&member_name);
  if (func->info.function.is_defaulted) {
    // Synthesize after the complete class body has been parsed so memberwise
    // operations include data members declared later in the class.
  } else if (!func->info.function.is_deleted) {
    ParseInlineMemberFunctionBody(parser, member_symbol);
  }
  return true;
}

static bool ParseCXXConversionOperatorMember(
    TypeParser* parser, Struct* str, CXXAccess access, bool is_virtual,
    bool is_explicit, bool is_member_template,
    Vector* member_template_parameters,
    ConstraintExpr* member_template_requires_clause,
    int member_template_parameter_base) {
  if (!CompilerIsCXX() || !LexLookingAt(parser->lex, TOK(operator))) {
    return false;
  }

  SourceLocation location = parser->lex->current_token_location;
  LexNextToken(parser->lex);

  TypeRecord* return_type = ParseCXXConversionType(parser);
  if (!LexLookingAt(parser->lex, TOK(lparen))) {
    SyntaxError(parser->syntax,
                "Unsupported conversion operator target type");
    SyntaxRecover(parser->syntax, TC(semicolon) | TC(openbra) | TC(closebra));
    // This early exit precedes the template-parameter storage below, so the
    // member's requires-clause would otherwise never be consumed.  The caller
    // frees the parameter vector; free the requires-clause here to match.
    if (is_member_template) {
      ConstraintExprDelete(member_template_requires_clause);
    }
    return true;
  }
  SyntaxNeedBracket(parser->syntax, TOK(lparen), TC(decl));
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(decl));

  String member_name;
  ConversionOperatorName(return_type, &member_name);
  Symbol* member_symbol =
      NewCXXConversionOperatorSymbol(parser, str, return_type, location,
                                     is_virtual);
  TypeRecord* func = member_symbol->type;
  func->info.function.is_explicit = is_explicit;
  func->info.function.is_explicit_conversion = is_explicit;
  if (parser->syntax->pending_explicit_condition != NULL) {
    FunctionMutableExtra(&func->info.function)->explicit_condition =
        parser->syntax->pending_explicit_condition;
    parser->syntax->pending_explicit_condition = NULL;
  }
  if (is_member_template) {
    // Store the template parameters on the function type, exactly like an
    // ordinary member function template.  Deduction of the parameters happens
    // at the conversion site by matching the (dependent) target type against
    // the requested type ([temp.deduct.conv]).
    member_symbol->flags.is_template = true;
    FunctionMutableExtra(&func->info.function)->template_parameter_count =
        (int)member_template_parameters->length;
    FunctionMutableExtra(&func->info.function)->template_parameter_base =
        member_template_parameter_base;
    VectorDestructWithContents(
        &FunctionMutableExtra(&func->info.function)->template_parameters,
        (VectorElementDestructor)TemplateParameterDelete,
        /*free_element=*/false);
    VectorInit(
        &FunctionMutableExtra(&func->info.function)->template_parameters);
    for (size_t i = 0; i < member_template_parameters->length; i++) {
      VectorAppend(
          &FunctionMutableExtra(&func->info.function)->template_parameters,
          member_template_parameters->value.p[i]);
    }
    // Ownership of the parameter entries has moved into the function type.
    member_template_parameters->length = 0;
    FinalizeMemberFunctionTemplateConstraints(
        func, member_template_parameters, member_template_requires_clause);
  }
  StructMember* member = NewStructMember(member_symbol);
  member->is_member_function = true;
  member->access = access;

  StructMember* existing = FindOwnStructMember(str, &member_name);
  if (existing != NULL) {
    if (!CanOverloadStructMember(existing, member)) {
      SyntaxError(parser->syntax, "Duplicate struct/union member %s",
                  member_name.value);
      StructMemberDelete(member);
      SkipInlineMemberFunctionBody(parser);
      StringDestruct(&member_name);
      return true;
    }
    // Two conversion-operator templates can share a target type and still be
    // distinct SFINAE overloads (`enable_if<C>` vs `enable_if<!C>`).
    if (FindConstrainedMemberOverload(existing, member_symbol) != NULL) {
      SyntaxError(parser->syntax, "Duplicate struct/union member %s",
                  member_name.value);
      StructMemberDelete(member);
      SkipInlineMemberFunctionBody(parser);
      StringDestruct(&member_name);
      return true;
    }
    AppendStructMemberOverload(parser, str, existing, member);
  } else {
    AddStructMember(parser, str, member);
  }
  ParseCXXVirtSpecifiers(parser, func);
  ParseCXXPureSpecifier(parser, func);
  ParseInlineMemberFunctionBody(parser, member_symbol);
  StringDestruct(&member_name);
  return true;
}

void InjectCXXAnonymousMembers(TypeParser* parser, Struct* dest, Struct* src,
                               int base_offset) {
  if (src == NULL) {
    return;
  }
  for (size_t i = 0; i < src->members.length; i++) {
    StructMember* member = src->members.value.p[i];
    if (member == NULL) {
      continue;
    }
    Symbol* symbol = member->symbol;
    if (member->is_anon) {
      // Anonymous member, deal with recursively.  Recovery can leave an
      // anonymous `class;` / `struct;` with no definition to inject from.
      Struct* nested = (symbol != NULL && symbol->type != NULL &&
                        TypeIsStructOrUnion(symbol->type))
                           ? symbol->type->info.struct_info
                           : NULL;
      InjectCXXAnonymousMembers(parser, dest, nested,
                                base_offset + member->byte_offset);
      continue;
    }
    if (symbol == NULL) {
      continue;
    }
    if (!CheckStructMember(dest, &symbol->name)) {
      SyntaxError(parser->syntax, "Duplicate struct/union member %s",
                symbol->name.value);
    } else {
      // Insert a copy into the destination's lookup tables. The owning
      // anonymous aggregate remains the sole layout member; injected members
      // merely carry their absolute offset for direct member access.
      StructMember* dest_member = NewStructMember(symbol);
      dest_member->bit_offset = member->bit_offset;
      dest_member->bit_size = member->bit_size;
      dest_member->is_bit_field = member->is_bit_field;
      dest_member->index = member->index;
      dest_member->is_anon = member->is_anon;
      dest_member->is_mutable = member->is_mutable;
      dest_member->access = member->access;
      dest_member->byte_offset = base_offset + member->byte_offset;

      StructInsertMemberIntoTables(dest, dest_member);
    }
  }
}

static ASTNode* ParseCXXStaticDataMemberInitializer(TypeParser* parser,
                                                    Symbol* symbol) {
  if (symbol == NULL) {
    return NULL;
  }
  if (LexMatch(parser->lex, TOK(equal))) {
    parser->syntax->init_storage = symbol->storage;
    return SyntaxParseInitializer(parser->syntax, symbol, symbol->storage);
  }
  if (LexMatch(parser->lex, TOK(lbrace))) {
    return SyntaxParseBracedInitializer(parser->syntax);
  }
  return NULL;
}

static bool CXXStaticDataMemberAllowsInClassInitializer(Symbol* symbol) {
  return symbol != NULL && TypeIsConst(symbol->type) &&
         (TypeIsIntegral(symbol->type) || TypeIsEnum(symbol->type));
}

static void AnalyzeCXXStaticDataMemberConstantInitializer(TypeParser* parser,
                                                          Struct* owner,
                                                          Symbol* symbol,
                                                          ASTNode* initializer) {
  ASTNode* decl = NewVariableDeclarationASTNode(
      symbol, initializer, symbol->location);
  // The initializer is in the scope of `owner` and may use its private and
  // protected members, including from a nested class of a class template.
  Struct* saved_access = compiler->current_class_access_context;
  compiler->current_class_access_context = owner;
  SemanticAnalyzeVariableDefinition(parser->syntax,
                                    (VariableDeclarationASTNode*)decl);
  compiler->current_class_access_context = saved_access;
  // The initializer of a non-inline member gives it a value, not a
  // definition: an odr-used `static const int b = 3;` is defined by an
  // out-of-class `const int C::b;`, which must not be dropped as redundant.
  symbol->flags.is_defined = false;
  if (!symbol->flags.value_set &&
      !TypeContainsTemplateParameter(symbol->type) &&
      !ExpressionIsTemplateDependent(initializer)) {
    SyntaxError(parser->syntax,
                "Static data member initializer must be a constant expression");
  }
  ASTNodeDelete(decl);
}

static void QueueCXXInlineStaticDataMemberDefinition(TypeParser* parser,
                                                     Struct* owner,
                                                     StructMember* member,
                                                     ASTNode* initializer,
                                                     bool is_inline_member) {
  if (!CompilerIsCXX() || parser == NULL || parser->syntax == NULL ||
      owner == NULL || member == NULL || member->symbol == NULL ||
      !member->is_static || member->is_member_function ||
      parser->syntax->parsing_template_declaration) {
    return;
  }

  Symbol* symbol = member->symbol;
  bool implicit_inline = symbol->flags.is_constexpr;
  if (!is_inline_member && !implicit_inline) {
    if (initializer != NULL) {
      if (CXXStaticDataMemberAllowsInClassInitializer(symbol)) {
        AnalyzeCXXStaticDataMemberConstantInitializer(parser, owner, symbol,
                                                     initializer);
        return;
      }
      SyntaxError(parser->syntax,
                  "Static data member initializer requires inline");
    }
    return;
  }

  // `static constexpr char kName[] = "PthreadWaiter"` is the definition.
  // The omitted bound is stored as a non-flexible size of 0 so it is not a
  // flexible array member; the initializer is what completes it.
  if (initializer != NULL && TypeIsArray(symbol->type) &&
      !symbol->type->info.array.is_flexible &&
      !symbol->type->info.array.is_vla &&
      !symbol->type->info.array.is_dependent_bound &&
      symbol->type->info.array.size.fixed <= 0) {
    symbol->type->info.array.is_flexible = true;
  }
  TypeRecordCalculateSize(symbol->type);
  symbol->flags.is_defined = true;
  if (!StorageIs(symbol->storage, STO(static))) {
    symbol->flags.is_weak = true;
    SymbolSetCXXDataAsmName(symbol, owner);
  }
  if (symbol->flags.is_constexpr && initializer == NULL) {
    SyntaxError(parser->syntax,
                "constexpr variable requires an initializer");
  }

  ASTNode* decl = NewVariableDeclarationASTNode(
      symbol, initializer, symbol->location);
  bool const_eval_candidate =
      symbol->flags.is_constexpr || symbol->flags.is_constinit ||
      (TypeIsConst(symbol->type) && !TypeIsStructOrUnion(symbol->type));
  // A static data member whose own type is the enclosing class cannot be
  // evaluated here: the class is still incomplete (we are mid-definition) and
  // its constructors' inline bodies have not yet been semantically analyzed, so
  // constant-evaluating the initializer would fail.  Defer such a member to a
  // separate queue that is evaluated and code generated only once the whole
  // class -- including its inline member-function bodies -- is complete (see
  // CompileDeferredCXXStaticMembers).  Its value is a class object, so it is
  // never needed as a constant within the class body itself.  Keeping it out of
  // inline_static_member_definitions also prevents it from being code generated
  // (as a still-unevaluated dynamic initializer) before that point.
  if (const_eval_candidate && TypeIsStructOrUnion(symbol->type) &&
      symbol->type->info.struct_info == owner) {
    VectorAppend(&compiler->cxx_deferred_static_member_definitions, decl);
    return;
  }
  VectorAppend(&parser->syntax->inline_static_member_definitions, decl);
  if (!const_eval_candidate) {
    return;
  }
  // The initializer is in the scope of `owner` and may use its private
  // members (e.g. a private constructor of a comparison category).
  Struct* saved_access = compiler->current_class_access_context;
  compiler->current_class_access_context = owner;
  SemanticAnalyzeVariableDefinition(parser->syntax,
                                    (VariableDeclarationASTNode*)decl);
  compiler->current_class_access_context = saved_access;
}

static void FinishDeferredClassStaticAsserts(TypeParser* parser, Struct* str,
                                             Vector* deferred) {
  if (parser == NULL || deferred == NULL) {
    return;
  }
  for (size_t i = 0; i < deferred->length; i++) {
    ASTNode* node = deferred->value.p[i];
    if (node == NULL) {
      continue;
    }
    bool dependent = false;
    int result = SyntaxEvaluateDeferredStaticAssert(node, &dependent);
    if (result < 0 && dependent && str != NULL) {
      VectorAppend(&str->static_asserts, node);
      deferred->value.p[i] = NULL;
      continue;
    }
    if (result < 0) {
      SyntaxErrorAtLocation(
          parser->syntax, node->location,
          "static_assert expression is not an integer constant expression");
    }
  }
}

static void ParseInterleavedMemberAttributes(TypeParser* parser,
                                            Vector* attributes) {
  while (SyntaxParseCXXAlignas(parser->syntax, attributes) ||
         SyntaxParseAnyAttribute(parser->syntax, attributes)) {
  }
}

void ParseStructMembers(TypeParser* parser, Struct* str, bool is_union,
                               String* tag_name) {
  CXXAccess current_access = str->is_class ? kAccessPrivate : kAccessPublic;
  // Inline member function bodies are parsed in complete-class context: their
  // parse is deferred until every member of this class is declared.  Publish a
  // collection frame for this class body; nested classes install their own.
  Vector deferred_inline_bodies;
  VectorInit(&deferred_inline_bodies);
  Vector* saved_deferred_inline_bodies = parser->deferred_inline_bodies;
  parser->deferred_inline_bodies = &deferred_inline_bodies;
  Vector deferred_noexcept_specifiers;
  VectorInit(&deferred_noexcept_specifiers);
  Vector* saved_deferred_noexcept_specifiers =
      parser->deferred_noexcept_specifiers;
  parser->deferred_noexcept_specifiers = &deferred_noexcept_specifiers;
  Vector deferred_contracts;
  VectorInit(&deferred_contracts);
  Vector* saved_deferred_contracts = parser->deferred_contracts;
  parser->deferred_contracts = &deferred_contracts;
  Vector deferred_static_asserts;
  VectorInit(&deferred_static_asserts);
  Vector* saved_deferred_static_asserts = parser->deferred_static_asserts;
  parser->deferred_static_asserts = &deferred_static_asserts;
  Vector deferred_friend_bodies;
  VectorInit(&deferred_friend_bodies);
  Vector* saved_deferred_friend_bodies = parser->syntax->deferred_friend_bodies;
  parser->syntax->deferred_friend_bodies = &deferred_friend_bodies;
  while (!LexLookingAt(parser->lex, TOK(rbrace)) && !LexEof(parser->lex)) {
    Token token_before = parser->lex->current_token;
    SourceLocation location_before = parser->lex->current_token_location;
    int errors_before = NumErrors();
    if (CompilerIsCXX() && LexLookingAt(parser->lex, TOK(extern))) {
      LexCheckpoint extern_checkpoint;
      LexCheckpointSave(parser->lex, &extern_checkpoint);
      SourceLocation extern_location = parser->lex->current_token_location;
      LexNextToken(parser->lex);
      if (LexLookingAt(parser->lex, TOK(template))) {
        LexCheckpointDestruct(&extern_checkpoint);
        LexNextToken(parser->lex);
        ASTNode* inst = SyntaxParseExplicitInstantiationDeclaration(
            parser->syntax, extern_location);
        ASTNodeDelete(inst);
        continue;
      }
      LexCheckpointRestore(parser->lex, &extern_checkpoint);
      LexCheckpointDestruct(&extern_checkpoint);
    }
    /* C++ allows extra semicolons in a class body.  HotSpot DEBUG_ONLY()
     * expands to nothing in product builds and leaves those semicolons. */
    if (CompilerIsCXX() && LexMatch(parser->lex, TOK(semicolon))) {
      continue;
    }
    if ((CompilerIsCXX() || CompilerCAtLeast(kLanguageStandardC11)) &&
        LexLookingAt(parser->lex, TOK(static_assert))) {
      ASTNode* node = SyntaxParseStaticAssert(parser->syntax);
      if (node != NULL) {
        VectorAppend(&deferred_static_asserts, node);
      }
      continue;
    }
    if (CompilerCXXAtLeast(kLanguageStandardCXX26) &&
        LexLookingAt(parser->lex, TOK(consteval))) {
      LexCheckpoint block_checkpoint;
      LexCheckpointSave(parser->lex, &block_checkpoint);
      LexNextToken(parser->lex);
      bool is_consteval_block = LexLookingAt(parser->lex, TOK(lbrace));
      LexCheckpointRestore(parser->lex, &block_checkpoint);
      LexCheckpointDestruct(&block_checkpoint);
      if (is_consteval_block) {
        ASTNode* block = SyntaxParseConstevalBlock(
            parser->syntax, TC(type) | TC(closebrace));
        if (block != NULL) {
          SemanticAnalyzeConstevalBlockWithAccess(
              (ConstevalBlockASTNode*)block, current_access);
          ASTNodeDelete(block);
        }
        continue;
      }
    } else if (LexLookingAt(parser->lex, TOK(public))) {
      current_access = kAccessPublic;
      LexNextToken(parser->lex);
      SyntaxNeedBracket(parser->syntax, TOK(colon), TC(decl));
      continue;
    } else if (LexLookingAt(parser->lex, TOK(private))) {
      current_access = kAccessPrivate;
      LexNextToken(parser->lex);
      SyntaxNeedBracket(parser->syntax, TOK(colon), TC(decl));
      continue;
    } else if (LexLookingAt(parser->lex, TOK(protected))) {
      current_access = kAccessProtected;
      LexNextToken(parser->lex);
      SyntaxNeedBracket(parser->syntax, TOK(colon), TC(decl));
      continue;
    } else if (CompilerIsCXX() && LexLookingAt(parser->lex, TOK(friend))) {
      // Friend declarations grant access but do not introduce a member; they
      // are parsed in the enclosing namespace scope by the syntax layer.
      SyntaxParseFriendDeclaration(parser->syntax, str);
      continue;
    }

    Vector member_attributes = {0};
    VectorInit(&member_attributes);
    while (SyntaxParseCXXAlignas(parser->syntax, &member_attributes) ||
           SyntaxParseAnyAttribute(parser->syntax, &member_attributes)) {
    }
    // Attributes may precede `friend` (`[[nodiscard]] friend bool
    // operator==(T, T);`). They appertain to that friend declaration.
    if (CompilerIsCXX() && LexLookingAt(parser->lex, TOK(friend))) {
      SyntaxParseFriendDeclaration(parser->syntax, str);
      AttributeListDestruct(&member_attributes);
      continue;
    }
    parser->cxx_member_owner = str;

    if (CompilerIsCXX() && LexMatch(parser->lex, TOK(using))) {
      SourceLocation using_location = parser->lex->current_token_location;
      if (LexMatch(parser->lex, TOK(namespace))) {
        SyntaxError(parser->syntax,
                    "'using namespace' is not allowed in classes");
        SyntaxRecover(parser->syntax, TC(semicolon));
        LexMatch(parser->lex, TOK(semicolon));
        AttributeListDestruct(&member_attributes);
        continue;
      }
      if (LexMatch(parser->lex, TOK(enum))) {
        ParseCXXMemberUsingEnumDeclaration(parser, str, current_access,
                                           using_location);
      } else {
        ParseCXXMemberUsingDeclaration(parser, str, current_access,
                                       using_location);
      }
      AttributeListDestruct(&member_attributes);
      if (!LexLookingAt(parser->lex, TOK(rbrace))) {
        SyntaxNeedSemicolon(parser->syntax, TC(type));
      }
      continue;
    }

    if (CompilerIsCXX() && LexMatch(parser->lex, TOK(typedef))) {
      ParseCXXMemberTypedef(parser, str, current_access,
                            parser->lex->current_token_location);
      AttributeListDestruct(&member_attributes);
      if (!LexLookingAt(parser->lex, TOK(rbrace))) {
        SyntaxNeedSemicolon(parser->syntax, TC(type));
      }
      continue;
    }

    bool is_member_template = false;
    bool old_parsing_template = parser->syntax->parsing_template_declaration;
    int old_template_parameter_count =
        parser->syntax->current_template_parameter_count;
    Vector* old_template_parameters = parser->syntax->current_template_parameters;
    ConstraintExpr* old_requires_clause =
        parser->syntax->current_template_requires_clause;
    Vector* member_template_parameters = NULL;
    // Class parameters plus this member template's parameters.  A member
    // template does not hide the enclosing pack: `MatcherBaseImpl(Ts... params)`
    // expands the class parameter pack, not a pack of the member template.
    Vector enclosing_and_member_parameters = {0};
    ConstraintExpr* member_template_requires_clause = NULL;
    int member_template_parameter_base = old_template_parameter_count;
    if (str->template_parameter_count > member_template_parameter_base) {
      member_template_parameter_base = str->template_parameter_count;
    }
    if (CompilerIsCXX() && LexMatch(parser->lex, TOK(template))) {
      SyntaxOpenScope(parser->syntax);
      member_template_parameters =
          SyntaxParseTemplateParameterListWithBase(
              parser->syntax, member_template_parameter_base);
      parser->syntax->parsing_template_declaration = true;
      VectorInit(&enclosing_and_member_parameters);
      if (old_template_parameters != NULL) {
        for (size_t i = 0; i < old_template_parameters->length; i++) {
          VectorAppend(&enclosing_and_member_parameters,
                       old_template_parameters->value.p[i]);
        }
      }
      if (member_template_parameters != NULL) {
        for (size_t i = 0; i < member_template_parameters->length; i++) {
          VectorAppend(&enclosing_and_member_parameters,
                       member_template_parameters->value.p[i]);
        }
      }
      parser->syntax->current_template_parameters =
          &enclosing_and_member_parameters;
      parser->syntax->current_template_parameter_count =
          member_template_parameter_base +
          (int)member_template_parameters->length;
      member_template_requires_clause = ConceptsParseRequiresClause(parser->syntax);
      // `template <size_t N> __attribute__((noinline)) static void f()` —
      // attributes between the template-head and the decl-specifiers.
      while (SyntaxParseCXXAlignas(parser->syntax, &member_attributes) ||
             SyntaxParseAnyAttribute(parser->syntax, &member_attributes)) {
      }
      is_member_template = true;
    }

    if (is_member_template && CompilerIsCXX() &&
        LexLookingAt(parser->lex, TOK(friend))) {
      SyntaxParseFriendDeclaration(parser->syntax, str);
      AttributeListDestruct(&member_attributes);
      SyntaxCloseScope(parser->syntax);
      VectorDestruct(&enclosing_and_member_parameters);
      VectorDestructWithContents(member_template_parameters,
                                 (VectorElementDestructor)TemplateParameterDelete,
                                 /*free_element=*/false);
      parser->syntax->parsing_template_declaration = old_parsing_template;
      parser->syntax->current_template_parameter_count =
          old_template_parameter_count;
      parser->syntax->current_template_parameters = old_template_parameters;
      ConstraintExprDelete(member_template_requires_clause);
      parser->syntax->current_template_requires_clause = old_requires_clause;
      member_template_requires_clause = NULL;
      continue;
    }

    if (is_member_template && CompilerIsCXX() &&
        LexMatch(parser->lex, TOK(using))) {
      if (CXXMemberUsingLooksLikeAlias(parser)) {
        ParseCXXMemberUsingAlias(parser, str, current_access,
                                 parser->lex->current_token_location,
                                 /*is_template_alias=*/true,
                                 member_template_parameters);
      } else {
        SyntaxError(parser->syntax,
                    "Member using declaration cannot be a template");
        SyntaxRecover(parser->syntax, TC(semicolon));
      }
      AttributeListDestruct(&member_attributes);
      if (!LexLookingAt(parser->lex, TOK(rbrace))) {
        SyntaxNeedSemicolon(parser->syntax, TC(type));
      }
      SyntaxCloseScope(parser->syntax);
      VectorDestruct(&enclosing_and_member_parameters);
      VectorDestructWithContents(member_template_parameters,
                                 (VectorElementDestructor)TemplateParameterDelete,
                                 /*free_element=*/false);
      parser->syntax->parsing_template_declaration = old_parsing_template;
      parser->syntax->current_template_parameter_count =
          old_template_parameter_count;
      parser->syntax->current_template_parameters = old_template_parameters;
      ConstraintExprDelete(member_template_requires_clause);
      parser->syntax->current_template_requires_clause = old_requires_clause;
      member_template_requires_clause = NULL;
      continue;
    }

    ParseInterleavedMemberAttributes(parser, &member_attributes);
    // `inline friend T f();` — `friend` may follow `inline`.  The earlier
    // friend check only sees a leading `friend`.
    if (CompilerIsCXX() && LexLookingAt(parser->lex, TOK(inline))) {
      LexCheckpoint inline_friend_checkpoint;
      LexCheckpointSave(parser->lex, &inline_friend_checkpoint);
      LexNextToken(parser->lex);
      bool inline_friend = LexLookingAt(parser->lex, TOK(friend));
      LexCheckpointRestore(parser->lex, &inline_friend_checkpoint);
      LexCheckpointDestruct(&inline_friend_checkpoint);
      if (inline_friend) {
        LexNextToken(parser->lex);  // consume `inline`
        SyntaxParseFriendDeclaration(parser->syntax, str);
        AttributeListDestruct(&member_attributes);
        continue;
      }
    }
    bool is_inline_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(inline));
    ParseInterleavedMemberAttributes(parser, &member_attributes);
    bool is_constinit_member =
        CompilerIsCXX() && LexMatch(parser->lex, TOK(constinit));
    bool is_constexpr_member = false;
    bool is_consteval_member = false;
    if (CompilerIsCXX() && LexMatch(parser->lex, TOK(consteval))) {
      is_consteval_member = true;
      is_constexpr_member = true;
      if (LexMatch(parser->lex, TOK(constexpr))) {
        SyntaxError(parser->syntax,
                    "'constexpr' and 'consteval' cannot both be specified");
      }
    } else {
      is_constexpr_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(constexpr));
      if (is_constexpr_member && LexMatch(parser->lex, TOK(consteval))) {
        SyntaxError(parser->syntax,
                    "'constexpr' and 'consteval' cannot both be specified");
        is_consteval_member = true;
      }
    }
    parser->is_inline = is_inline_member;
    parser->is_constexpr = is_constexpr_member;
    parser->is_consteval = is_consteval_member;
    parser->is_constinit = is_constinit_member;
    bool saw_explicit_member = false;
    bool is_explicit_member =
        ParseCXXExplicitSpecifier(parser, &saw_explicit_member);
    if (!is_inline_member) {
      is_inline_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(inline));
      parser->is_inline = is_inline_member;
    }
    if (!is_constexpr_member && !is_consteval_member) {
      if (CompilerIsCXX() && LexMatch(parser->lex, TOK(consteval))) {
        is_consteval_member = true;
        is_constexpr_member = true;
        if (LexMatch(parser->lex, TOK(constexpr))) {
          SyntaxError(parser->syntax,
                      "'constexpr' and 'consteval' cannot both be specified");
        }
      } else {
        is_constexpr_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(constexpr));
        if (is_constexpr_member && LexMatch(parser->lex, TOK(consteval))) {
          SyntaxError(parser->syntax,
                      "'constexpr' and 'consteval' cannot both be specified");
          is_consteval_member = true;
        }
      }
      parser->is_constexpr = is_constexpr_member;
      parser->is_consteval = is_consteval_member;
    }
    if (!is_constinit_member &&
        CompilerIsCXX() && LexMatch(parser->lex, TOK(constinit))) {
      is_constinit_member = true;
      parser->is_constinit = true;
    }
    bool is_virtual_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(virtual));
    if (!is_inline_member) {
      is_inline_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(inline));
      parser->is_inline = is_inline_member;
    }
    // `constexpr inline __attribute__((always_inline)) S(...)` — attributes
    // between the decl-specifiers and a constructor or destructor name.
    ParseInterleavedMemberAttributes(parser, &member_attributes);
    if (ParseClassSpecialMember(parser, str, tag_name, current_access,
                                is_virtual_member, is_inline_member,
                                is_constexpr_member, is_consteval_member,
                                is_explicit_member, is_member_template,
                                member_template_parameters,
                                member_template_requires_clause,
                                member_template_parameter_base,
                                &member_attributes)) {
      if (is_constinit_member) {
        SyntaxError(parser->syntax,
                    "'constinit' cannot be applied to a function");
      }
      AttributeListDestruct(&member_attributes);
      if (is_member_template) {
        // A constructor template consumes the parameter entries (moving them
        // into the function type) and leaves the vector empty; a destructor
        // template is diagnosed inside ParseClassSpecialMember with its
        // entries still present.  Either way the scope, parsing flags, and the
        // (now possibly empty) parameter vector are torn down here.
        SyntaxCloseScope(parser->syntax);
        VectorDestruct(&enclosing_and_member_parameters);
      VectorDestructWithContents(member_template_parameters,
                                   (VectorElementDestructor)TemplateParameterDelete,
                                   /*free_element=*/false);
        parser->syntax->parsing_template_declaration = old_parsing_template;
        parser->syntax->current_template_parameter_count =
            old_template_parameter_count;
        parser->syntax->current_template_parameters = old_template_parameters;
        parser->syntax->current_template_requires_clause = old_requires_clause;
        member_template_requires_clause = NULL;
      }
      if (!LexLookingAt(parser->lex, TOK(rbrace))) {
        LexMatch(parser->lex, TOK(semicolon));
      }
      continue;
    }

    bool is_thread_member = false;
    bool is_static_member = false;
    while (true) {
      if (!is_thread_member &&
          (LexLookingAt(parser->lex, TOK(thread)) ||
           LexLookingAt(parser->lex, TOK(thread_local)))) {
        is_thread_member = true;
        LexNextToken(parser->lex);
      } else if (!is_static_member && LexLookingAt(parser->lex, TOK(static))) {
        is_static_member = LexMatch(parser->lex, TOK(static));
      } else if (!is_constinit_member &&
                 CompilerIsCXX() &&
                 LexMatch(parser->lex, TOK(constinit))) {
        is_constinit_member = true;
        parser->is_constinit = true;
      } else {
        break;
      }
    }
    // 'mutable' is a storage-class specifier on a data member.  Accept it in
    // either order with respect to 'static' so the (ill-formed) combination is
    // still reported by the conflict check rather than as a parse error.
    bool is_mutable_member =
        CompilerIsCXX() && LexMatch(parser->lex, TOK(mutable));
    if (is_mutable_member && !is_static_member) {
      is_static_member = LexMatch(parser->lex, TOK(static));
    }
    ParseInterleavedMemberAttributes(parser, &member_attributes);
    if (!is_inline_member) {
      is_inline_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(inline));
      parser->is_inline = is_inline_member;
    }
    ParseInterleavedMemberAttributes(parser, &member_attributes);
    if (!is_constexpr_member && !is_consteval_member) {
      if (CompilerIsCXX() && LexMatch(parser->lex, TOK(consteval))) {
        is_consteval_member = true;
        is_constexpr_member = true;
        if (LexMatch(parser->lex, TOK(constexpr))) {
          SyntaxError(parser->syntax,
                      "'constexpr' and 'consteval' cannot both be specified");
        }
      } else {
        is_constexpr_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(constexpr));
        if (is_constexpr_member && LexMatch(parser->lex, TOK(consteval))) {
          SyntaxError(parser->syntax,
                      "'constexpr' and 'consteval' cannot both be specified");
          is_consteval_member = true;
        }
      }
      parser->is_constexpr = is_constexpr_member;
      parser->is_consteval = is_consteval_member;
    }
    // `static constexpr inline` (e.g. PROTOBUF_ALWAYS_INLINE after constexpr).
    if (!is_inline_member) {
      is_inline_member = CompilerIsCXX() && LexMatch(parser->lex, TOK(inline));
      parser->is_inline = is_inline_member;
    }
    ParseInterleavedMemberAttributes(parser, &member_attributes);
    if (!is_constinit_member &&
        CompilerIsCXX() && LexMatch(parser->lex, TOK(constinit))) {
      is_constinit_member = true;
      parser->is_constinit = true;
    }
    if (is_constinit_member &&
        (is_constexpr_member || is_consteval_member)) {
      SyntaxError(parser->syntax,
                  "'constexpr' and 'constinit' cannot be combined");
    }
    if (is_virtual_member && is_static_member) {
      SyntaxError(parser->syntax, "static member functions cannot be virtual");
    }
    if (!is_static_member &&
        ParseCXXConversionOperatorMember(parser, str, current_access,
                                         is_virtual_member, is_explicit_member,
                                         is_member_template,
                                         member_template_parameters,
                                         member_template_requires_clause,
                                         member_template_parameter_base)) {
      if (is_constinit_member) {
        SyntaxError(parser->syntax,
                    "'constinit' cannot be applied to a function");
      }
      AttributeListDestruct(&member_attributes);
      if (is_member_template) {
        // The conversion operator template consumed the parameter entries
        // (moving them into the function type) and the requires-clause; tear
        // down the template scope and parsing flags, freeing only the (now
        // empty) parameter vector container.
        SyntaxCloseScope(parser->syntax);
        VectorDestruct(&enclosing_and_member_parameters);
        VectorDestructWithContents(
            member_template_parameters,
            (VectorElementDestructor)TemplateParameterDelete,
            /*free_element=*/false);
        parser->syntax->parsing_template_declaration = old_parsing_template;
        parser->syntax->current_template_parameter_count =
            old_template_parameter_count;
        parser->syntax->current_template_parameters = old_template_parameters;
        parser->syntax->current_template_requires_clause = old_requires_clause;
        member_template_requires_clause = NULL;
      }
      if (!LexLookingAt(parser->lex, TOK(rbrace))) {
        LexMatch(parser->lex, TOK(semicolon));
      }
      continue;
    }
    if (saw_explicit_member) {
      SyntaxError(parser->syntax,
                  "explicit is only supported on conversion operators");
    }
    bool possible_anon = LexLookingAt(parser->lex, TOK(union)) ||
            LexLookingAt(parser->lex, TOK(struct)) ||
            LexLookingAt(parser->lex, TOK(class)) ||
            LexLookingAt(parser->lex, TOK(enum));
    bool saved_direct_class_template = parser->parsing_direct_class_template;
    parser->parsing_direct_class_template =
        is_member_template && possible_anon &&
        !LexLookingAt(parser->lex, TOK(enum));
    // A trailing return type injects `this` unless the declarator is static.
    // `is_static_member` is tracked separately from `parser->storage`, so
    // `static auto element(...) -> decltype(...)` was given an implicit object
    // parameter and every call looked one argument short.
    Storage saved_member_storage = parser->storage;
    if (is_static_member) {
      parser->storage |= STO(static);
    }
    unsigned enum_bodies_before = parser->syntax->enum_bodies_parsed;
    bool saved_defer_class_head_ids =
        parser->syntax->defer_template_ids_naming_class_head;
    // Members of a class template are cloned per specialization, and the
    // clones would never see the deferred type materialized.
    parser->syntax->defer_template_ids_naming_class_head =
        CompilerIsCXX() && parser->syntax->cxx_class_head == str &&
        str->defining_template_scope_count == 0 &&
        MemberDeclarationLooksLikeFunction(parser->lex);
    /* Decl-specifiers may appear in any order: `const static bool`. */
    Qualifiers leading_member_quals = kQualPlain;
    if (CompilerIsCXX()) {
      while (true) {
        if (!is_static_member && LexMatch(parser->lex, TOK(static))) {
          is_static_member = true;
          continue;
        }
        if (LexMatch(parser->lex, TOK(const))) {
          leading_member_quals |= kQualConst;
          continue;
        }
        if (LexMatch(parser->lex, TOK(volatile))) {
          leading_member_quals |= kQualVolatile;
          continue;
        }
        if (!is_mutable_member && LexMatch(parser->lex, TOK(mutable))) {
          is_mutable_member = true;
          continue;
        }
        break;
      }
    }
    TypeRecord* member_type = TypeParserParseType(parser, true);
    if (leading_member_quals != kQualPlain) {
      member_type = TypeRecordAddQualifiers(member_type, leading_member_quals);
    }
    parser->syntax->defer_template_ids_naming_class_head =
        saved_defer_class_head_ids;
    parser->storage = saved_member_storage;
    parser->parsing_direct_class_template = saved_direct_class_template;
    // Unscoped enumerators are members of the enclosing class even when the
    // enum declares an object (`enum civil_kind { SKIPPED } kind;`), so
    // `civil_lookup::SKIPPED` is valid.  A bare `enum E { A };` hits this
    // once here; do not inject again on the semicolon.  Only an enum defined
    // by this declaration counts: `static const flag_type icase =
    // regex_constants::icase;` must not make every regex_constants
    // enumerator a member.
    if (TypeIsEnum(member_type) &&
        parser->syntax->enum_bodies_parsed != enum_bodies_before) {
      AddCXXUnscopedEnumConstantMembers(parser, str, member_type,
                                        current_access);
    }
    // `struct Header { ... } header;` and `enum class Kind { ... } kind;`
    // define a nested type and a member in one declaration.  The
    // semicolon-only path below never sees the declarator form, so
    // `AllocList::Header` and `View::Kind` stay unknown.
    if (possible_anon && !LexLookingAt(parser->lex, TOK(semicolon)) &&
        TypeIsNamedCXXNestedType(member_type)) {
      bool nested_here = false;
      if (TypeIsStructOrUnion(member_type) &&
          member_type->info.struct_info != NULL &&
          member_type->info.struct_info->lexical_parent == str) {
        nested_here = true;
      } else if (TypeIsEnum(member_type) &&
                 member_type->info.enum_info != NULL &&
                 member_type->info.enum_info->lexical_parent == str) {
        nested_here = true;
      }
      if (nested_here) {
        AddCXXNestedTypeMember(parser, str, member_type, current_access);
      }
    }
    bool member_decl_had_inline_body = false;
    while (!LexEof(parser->lex)) {
      bool has_inline_body = false;
      if (possible_anon && LexLookingAt(parser->lex, TOK(semicolon))) {
        if (TypeIsNamedCXXNestedType(member_type)) {
          if (is_member_template) {
            MarkCXXNestedClassTemplate(member_type, member_template_parameters);
          }
          AddCXXNestedTypeMember(parser, str, member_type, current_access);
          if (!TypeIsEnum(member_type)) {
            break;
          }
        }
        if (TypeIsEnum(member_type)) {
          break;
        }
        if (member_type == NULL || !TypeIsStructOrUnion(member_type) ||
            member_type->info.struct_info == NULL) {
          // `class;` / `struct;` with no name and no body is not an anonymous
          // aggregate.  Recovery lands here after a broken friend or similar.
          SyntaxError(parser->syntax,
                      "Anonymous class, struct or union must have a definition");
          break;
        }
        TypeRecordCalculateSize(member_type);
        AlignNextOffset(str, member_type);
        int anon_base = str->next_offset;
        InjectCXXAnonymousMembers(parser, str, member_type->info.struct_info,
                                  anon_base);

        // Make a fake member symbol to represent the anonymous member.  This
        // is inserted into the members vector but not the symbol table.
        Symbol* member_symbol = NewSymbol(SyntaxFakeName(parser->syntax),
                                          member_type, STO(implicit));
        StructMember* member = NewStructMember(member_symbol);
        member->byte_offset = anon_base;
        member->access = current_access;
        VectorAppend(&str->members, member);
        member->index = str->members.length - 1;

        // Account for the space occupied by the anonymous aggregate.  In a
        // struct we advance past it; in a union it overlays the other members
        // at the same base offset, so we only grow the union's size and leave
        // next_offset where it was.
        if (is_union) {
          if (anon_base + member_type->size > str->size) {
            str->size = anon_base + member_type->size;
          }
          str->next_offset = anon_base;
        } else {
          str->next_offset = anon_base + member_type->size;
          str->size = str->next_offset;
        }
        member->is_anon = true;
        // Syntax doesn't allow anonymous members to be in a comma-separated
        // list.
        break;
      }
      // Decl-specifiers and GNU attributes may follow the type in any order:
      // `iterator constexpr operator-`, `size_t static MakeTag(...)`, and
      // `void __attribute__((always_inline)) inline move_to(...)`.
      while (true) {
        bool progressed = false;
        if (CompilerIsCXX() && !is_constexpr_member && !is_consteval_member) {
          if (LexMatch(parser->lex, TOK(consteval))) {
            is_consteval_member = true;
            is_constexpr_member = true;
            progressed = true;
          } else if (LexMatch(parser->lex, TOK(constexpr))) {
            is_constexpr_member = true;
            progressed = true;
          }
          parser->is_constexpr = is_constexpr_member;
          parser->is_consteval = is_consteval_member;
        }
        if (CompilerIsCXX() && !is_inline_member &&
            LexMatch(parser->lex, TOK(inline))) {
          is_inline_member = true;
          parser->is_inline = is_inline_member;
          progressed = true;
        }
        if (CompilerIsCXX() && !is_static_member &&
            LexMatch(parser->lex, TOK(static))) {
          is_static_member = true;
          progressed = true;
        }
        if (SyntaxLookingAtAnyAttribute(parser->syntax) ||
            LexLookingAt(parser->lex, TOK(alignas))) {
          ParseInterleavedMemberAttributes(parser, &member_attributes);
          progressed = true;
        }
        if (!progressed) {
          break;
        }
      }
      // An omitted array bound on a static member is an incomplete type, not
      // a flexible array.  The flag is not storage class: the out-of-line
      // definition does not repeat `static`.
      parser->parsing_static_member = is_static_member;
      Symbol* member_symbol = TypeParserParseDeclarator(parser, member_type);
      parser->parsing_static_member = false;
      if (member_symbol == NULL) {
        SyntaxError(parser->syntax, "Invalid type for struct member");
      } else {
        while (SyntaxParseCXXAlignas(parser->syntax, &member_attributes) ||
               SyntaxParseAnyAttribute(parser->syntax, &member_attributes)) {
        }
        SymbolAppendAttributes(member_symbol, &member_attributes);
        VectorClear(&member_attributes);
        SyntaxApplyDeclarationAttributes(parser->syntax, member_symbol);
        // `std::ostringstream stream_;` names an alias formed while the class
        // template was only forward-declared (<iosfwd>).  A non-static data
        // member needs the complete specialization for its layout and bases,
        // and a member function's `std::ostream&` result must name the same
        // specialization as the out-of-line definition does.
        if (CompilerIsCXX() &&
            !parser->syntax->parsing_template_declaration &&
            (!is_static_member || TypeIsFunction(member_symbol->type)) &&
            (str->defining_template_scope_count != 0 ||
             !MemberFunctionReturnTypeIsDeferred(member_symbol->type, str))) {
          TypeRecord* materialized = TypeMaterializeClassTemplateSpecialization(
              parser->syntax, member_symbol->type);
          if (materialized != member_symbol->type) {
            SymbolSetType(member_symbol, materialized);
          }
        }
        StructMember* member = NewStructMember(member_symbol);
        member_symbol->flags.is_constexpr = is_constexpr_member &&
                                            !TypeIsFunction(member_symbol->type);
        member_symbol->flags.is_constinit =
            is_constinit_member && !TypeIsFunction(member_symbol->type);
        if (is_consteval_member && !TypeIsFunction(member_symbol->type)) {
          SyntaxError(parser->syntax,
                      "'consteval' can only be applied to functions");
        }
        if (member_symbol->flags.is_constexpr &&
            !TypeIsReference(member_symbol->type)) {
          // Constexpr members are const.  The parsed type may be a shared
          // interned record (`int`, `bool`), so add the qualifier on a
          // writable copy rather than mutating the canonical type.
          TypeRecord* const_type =
              TypeRecordAddQualifiers(member_symbol->type, kQualConst);
          if (const_type != member_symbol->type) {
            SymbolSetType(member_symbol, const_type);
          }
        }
        member->is_static = is_static_member;
        member->is_member_function = TypeIsFunction(member_symbol->type);
        if (member->is_member_function &&
            StringEqual(&member_symbol->name, "operator[]") &&
            !CompilerCXXAtLeast(kLanguageStandardCXX23)) {
          size_t implicit_object_parameters =
              FunctionHasImplicitThisParameter(member_symbol->type) ? 1 : 0;
          size_t explicit_parameters =
              member_symbol->type->info.function.prototype.length -
              implicit_object_parameters;
          if (explicit_parameters != 1) {
            SyntaxError(parser->syntax,
                        "operator[] requires exactly one parameter before "
                        "C++23");
          }
        }
        if (is_static_member && member->is_member_function &&
            (StringEqual(&member_symbol->name, "operator()") ||
             StringEqual(&member_symbol->name, "operator[]")) &&
            !CompilerCXXAtLeast(kLanguageStandardCXX23)) {
          SyntaxError(
              parser->syntax,
              "static operator() and operator[] require C++23");
        }
        if (is_constexpr_member && !is_consteval_member &&
            !member->is_member_function && !member->is_static) {
          SyntaxError(parser->syntax,
                      "non-static data member cannot be constexpr");
        }
        if (is_constinit_member &&
            (member->is_member_function || !member->is_static)) {
          SyntaxError(
              parser->syntax,
              member->is_member_function
                  ? "'constinit' cannot be applied to a function"
                  : "'constinit' variable must have static or thread storage duration");
        }
        if (is_thread_member) {
          member_symbol->storage |= STO(thread);
        }
        SyntaxCheckThreadLocal(parser->syntax, member_symbol, kParsingFileScope,
                               member->is_static, !member->is_static &&
                                   !member->is_member_function);
        if (member->is_member_function &&
            SymbolIsCXXAllocationFunction(member_symbol)) {
          member->is_static = true;
        }
        member->is_mutable = is_mutable_member;
        if (is_mutable_member) {
          if (member->is_static) {
            SyntaxError(parser->syntax,
                        "member cannot be declared both 'mutable' and 'static'");
            member->is_mutable = false;
          } else if (member->is_member_function) {
            SyntaxError(parser->syntax,
                        "'mutable' can only be applied to data members");
            member->is_mutable = false;
          } else if (TypeIsConst(member_symbol->type)) {
            SyntaxError(parser->syntax,
                        "'mutable' cannot be applied to a const member");
            member->is_mutable = false;
          } else if (TypeIsReference(member_symbol->type)) {
            SyntaxError(parser->syntax,
                        "'mutable' cannot be applied to a reference member");
            member->is_mutable = false;
          }
        }
        member->access = current_access;
        if (member->is_member_function) {
          member_symbol->type->info.function.is_constexpr =
              is_constexpr_member;
          member_symbol->type->info.function.is_consteval =
              is_consteval_member;
          if (is_constexpr_member || is_consteval_member) {
            member_symbol->type->info.function.is_inline = true;
          }
          if (FunctionExtraOf(&member_symbol->type->info.function)
                      ->template_parameters.length > 0 &&
              !member_symbol->flags.is_template) {
            member_symbol->flags.is_template = true;
            FunctionMutableExtra(&member_symbol->type->info.function)
                ->template_parameter_count =
                (int)FunctionExtraOf(&member_symbol->type->info.function)
                    ->template_parameters.length;
          }
        }
        bool has_explicit_object =
            member->is_member_function &&
            member_symbol->type->info.function.has_explicit_object_parameter;
        if (has_explicit_object) {
          member_symbol->type->info.function.cxx_member_owner = str;
          Symbol* object_parameter =
              member_symbol->type->info.function.prototype.value.p[0];
          TypeRecord* object_type =
              object_parameter != NULL ? object_parameter->type : NULL;
          if (TypeIsReference(object_type)) {
            object_type = object_type->next;
          }
          if (object_type != NULL &&
              !TypeContainsTemplateParameter(object_type) &&
              (!TypeIsStructOrUnion(object_type) ||
               (object_type->info.struct_info != str &&
                !StructIsDerivedFrom(object_type->info.struct_info, str,
                                     /*public_only=*/false)))) {
            SyntaxError(
                parser->syntax,
                "explicit object parameter type must name the member's class or a derived class");
          }
          if (member->is_static) {
            SyntaxError(parser->syntax,
                        "explicit object member function cannot be static");
          }
          if (is_virtual_member) {
            SyntaxError(parser->syntax,
                        "explicit object member function cannot be virtual");
          }
        } else if (member->is_member_function && !member->is_static) {
          member_symbol->type->info.function.is_virtual = is_virtual_member;
          if (!FunctionHasImplicitThisParameter(member_symbol->type)) {
            TypeRecordAddCXXThisParameter(member_symbol->type, str,
                                          member_symbol->location);
          }
        } else if (member->is_member_function) {
          member_symbol->type->info.function.cxx_member_owner = str;
          // The trailing-return parser injects `this` before it knows the
          // member is static.  A static member has no implicit object
          // parameter; leaving it makes `element(slot)` look like a
          // two-argument call.
          TypeRecordRemoveImplicitThisParameter(member_symbol->type);
        }
        if (is_member_template) {
          if (member->is_member_function) {
            member_symbol->flags.is_template = true;
            FunctionMutableExtra(&member_symbol->type->info.function)
                ->template_parameter_count =
                (int)member_template_parameters->length;
            FunctionMutableExtra(&member_symbol->type->info.function)
                ->template_parameter_base = member_template_parameter_base;
            VectorDestructWithContents(
                &FunctionMutableExtra(&member_symbol->type->info.function)
                     ->template_parameters,
                (VectorElementDestructor)TemplateParameterDelete,
                /*free_element=*/false);
            VectorInit(
                &FunctionMutableExtra(&member_symbol->type->info.function)
                     ->template_parameters);
            for (size_t i = 0; i < member_template_parameters->length; i++) {
              VectorAppend(
                  &FunctionMutableExtra(&member_symbol->type->info.function)
                       ->template_parameters,
                  member_template_parameters->value.p[i]);
            }
            member_template_parameters->length = 0;
            FinalizeMemberFunctionTemplateConstraints(
                member_symbol->type, member_template_parameters,
                member_template_requires_clause);
            member_template_requires_clause = NULL;
          } else if (TypeIsStructOrUnion(member_symbol->type) &&
                     member_symbol->type->info.struct_info != NULL &&
                     member_symbol->type->info.struct_info->tag_symbol ==
                         member_symbol &&
                     member_symbol->type->info.struct_info->lexical_parent ==
                         str) {
            // A nested class template (`template<class T> struct Inner`).
            // A variable template of some other class type
            // (`static inline std::atomic<uint32_t> hint`) must not mark
            // that class as a template; the next use then collides with
            // the tag of the specialization.
            member_symbol->flags.is_template = true;
            Struct* nested = member_symbol->type->info.struct_info;
            nested->is_template = true;
            nested->template_parameter_count =
                (int)member_template_parameters->length;
            VectorDestructWithContents(
                &nested->template_parameters,
                (VectorElementDestructor)TemplateParameterDelete,
                /*free_element=*/false);
            VectorInit(&nested->template_parameters);
            for (size_t i = 0; i < member_template_parameters->length; i++) {
              VectorAppend(&nested->template_parameters,
                           member_template_parameters->value.p[i]);
            }
            member_template_parameters->length = 0;
          } else if (!member->is_member_function) {
            FinalizeMemberVariableTemplate(member_symbol,
                                           member_template_parameters,
                                           member_template_requires_clause);
            member_template_requires_clause = NULL;
          } else {
            SyntaxError(parser->syntax,
                        "Member templates must be functions, classes, or aliases");
          }
        }
        if (member->is_member_function) {
          ParseCXXVirtSpecifiers(parser, member_symbol->type);
          ParseMemberFunctionContracts(
              parser, member_symbol->type, str,
              !member->is_static && !has_explicit_object);
          ParseCXXPureSpecifier(parser, member_symbol->type);
          SyntaxDiagnoseInvalidFunctionContracts(parser->syntax,
                                                 member_symbol->type);
          CXXFinalizeSpecialMemberMetadata(member_symbol, str, true);
          if (has_explicit_object &&
              (member_symbol->type->info.function.is_constructor ||
               member_symbol->type->info.function.is_destructor)) {
            SyntaxError(
                parser->syntax,
                "constructors and destructors cannot have an explicit object parameter");
          }
          if (member->is_static &&
              (member_symbol->type->info.function.is_override ||
               member_symbol->type->info.function.is_final ||
               member_symbol->type->info.function.is_pure_virtual)) {
            SyntaxError(parser->syntax,
                        "static member functions cannot use virtual specifiers");
          }
        }
        if (CompilerCXXAtLeast(kLanguageStandardCXX26) &&
            !member->is_member_function && !member->is_static &&
            StringEqual(&member_symbol->name, "_")) {
          member_symbol->flags.is_name_independent = true;
        }
        StructMember* existing = FindOwnStructMember(str, &member_symbol->name);
        if (existing != NULL) {
          if (member_symbol->flags.is_name_independent) {
            existing->symbol->flags.name_independent_lookup_ambiguous = true;
            member_symbol->flags.name_independent_lookup_ambiguous = true;
            AddStructMember(parser, str, member);
          } else if (StructMemberIsNestedType(existing) &&
                     !member->is_member_function) {
            // C and C++ both allow `union U { ... } U;`: the nested type and
            // the data member share a name.  Value lookup finds the object.
            AddStructMember(parser, str, member);
          } else if (!CanOverloadStructMember(existing, member)) {
            SyntaxError(parser->syntax, "Duplicate struct/union member %s",
                        member_symbol->name.value);
            StructMemberDelete(member);
            member = NULL;
          } else if (FindConstrainedMemberOverload(existing, member_symbol) !=
                     NULL) {
            SyntaxError(parser->syntax, "Duplicate struct/union member %s",
                        member_symbol->name.value);
            StructMemberDelete(member);
            member = NULL;
          } else {
            AppendStructMemberOverload(parser, str, existing, member);
          }
        } else {
          // Add to symbol table.
          AddStructMember(parser, str, member);
        }

        // Make a static member function visible by unqualified name within the
        // class body so a sibling member (e.g. a static method calling another
        // static method) can reference it without the Class:: qualifier, as
        // C++ class-scope lookup requires.  Only the first overload needs to be
        // injected: overload resolution recovers the full set from the owning
        // struct via the function's cxx_member_owner.  Non-static *non-template*
        // members stay out of this table so unqualified uses still route
        // through implicit `this->`.  Member function templates must be
        // visible though: `InitializeStorage<T>(args)` has to see a template
        // before `<` is parsed as less-than.
        if (member != NULL && member->symbol != NULL &&
            ((member->is_member_function &&
              (member->is_static || member->symbol->flags.is_template)) ||
             (member->is_static &&
              SymbolExtraOf(member->symbol)->variable_template != NULL))) {
          Symbol* scope_fn = SymbolClone(member->symbol);
          scope_fn->overload_next = NULL;
          // Member templates parse inside an extra parameter scope that is
          // closed at the end of the member.  Inject into the class body
          // scope so the name survives that pop and later deferred bodies
          // can see `foo<T>(...)` as a function template.
          LocalSymbolTable* saved_scope = parser->syntax->local_symbol_stack;
          if (is_member_template && saved_scope != NULL &&
              saved_scope->prev != NULL) {
            parser->syntax->local_symbol_stack = saved_scope->prev;
          }
          if (!SyntaxAddSymbol(parser->syntax, scope_fn)) {
            SymbolDelete(scope_fn);
          }
          parser->syntax->local_symbol_stack = saved_scope;
        }

        // Check for bitfield.
        if (member == NULL) {
          // Already diagnosed as a duplicate.
        } else if (LexMatch(parser->lex, TOK(colon))) {
          if (member->is_static || member->is_member_function) {
            SyntaxError(parser->syntax,
                        "Only non-static data members can be bitfields");
          }
          if (TypeIsAtomic(member_symbol->type)) {
            SyntaxError(parser->syntax,
                        "Atomic-qualified member cannot be a bitfield");
          }
          ParseBitField(parser, is_union, str, member_symbol, member);
          if (!member->is_static && !member->is_member_function) {
            member->default_initializer =
                SyntaxParseCXXDefaultMemberInitializer(parser->syntax);
            if (member->default_initializer != NULL &&
                member_symbol->flags.invented) {
              SyntaxError(parser->syntax,
                          "anonymous bit-field cannot have a default member "
                          "initializer");
              ASTNodeDelete(member->default_initializer);
              member->default_initializer = NULL;
            }
          }
        } else if (member->is_static || member->is_member_function) {
          if (member->is_member_function &&
              member_symbol->type->info.function.is_defaulted) {
            // Synthesize after the complete class body has been parsed so
            // memberwise operations see every data member.
          } else if (member->is_member_function &&
                     member_symbol->type->info.function.is_deleted) {
            has_inline_body = false;
          } else if (member->is_member_function) {
            has_inline_body = member->is_member_function &&
                              ParseInlineMemberFunctionBody(parser,
                                                            member_symbol);
          } else {
            ASTNode* initializer =
                ParseCXXStaticDataMemberInitializer(parser, member_symbol);
            if (SymbolExtraOf(member_symbol)->variable_template != NULL) {
              if (initializer != NULL) {
                SymbolExtraOf(member_symbol)->variable_template->initializer =
                    initializer;
              }
            } else if (initializer != NULL) {
              member->default_initializer =
                  CloneCXXDefaultMemberInitializer(initializer);
            }
            if (SymbolExtraOf(member_symbol)->variable_template != NULL) {
              // Per-use instantiation handles the initializer; do not emit a
              // static data member definition for the primary template.
            } else
              // A const integral/enum static data member with an in-class
              // initializer yields a constant usable by unqualified name in the
              // rest of the class body (array bounds, default arguments, etc.).
              // Inside a template the regular queue defers this, but such
              // initializers are typically non-dependent, so evaluate them now
              // to make the constant available.  Dependent initializers must
              // wait until template substitution; evaluating them against the
              // primary template would reject valid constexpr expressions such
              // as `static constexpr intmax_t n = f(R::num)`.
              if (parser->syntax->parsing_template_declaration &&
                  !is_inline_member && initializer != NULL &&
                  CXXStaticDataMemberAllowsInClassInitializer(member_symbol) &&
                  !TypeContainsTemplateParameter(member_symbol->type) &&
                  !DependentExpressionContainsTemplateParameter(initializer)) {
                AnalyzeCXXStaticDataMemberConstantInitializer(
                    parser, str, member_symbol, initializer);
              } else {
                QueueCXXInlineStaticDataMemberDefinition(
                    parser, str, member, initializer, is_inline_member);
              }
            // Inject a clone into the class scope so static data members
            // resolve by unqualified name in later member initializers.  For
            // non-dependent constants this clone carries the folded value; for
            // dependent class templates it preserves the symbol identity until
            // instantiation can fold the initializer.
            bool inject_scope_member =
                member_symbol->flags.value_set ||
                (parser->syntax->parsing_template_declaration &&
                 member->is_static && !member->is_member_function);
            if (inject_scope_member) {
              Symbol* scope_constant = SymbolClone(member_symbol);
              if (!SyntaxAddSymbol(parser->syntax, scope_constant)) {
                SymbolDelete(scope_constant);
              }
            }
          }
          member_decl_had_inline_body |= has_inline_body;
        } else {
          SyntaxRejectIncompleteObjectType(parser->syntax, member_symbol->type,
                                           true,
                                           "Field has incomplete type '%s'");
          member->index = str->members.length - 1;
          StructLayoutDataMember(str, member);
          member->default_initializer =
              SyntaxParseCXXDefaultMemberInitializer(parser->syntax);
        }
      }
      if (!LexMatch(parser->lex, TOK(comma))) {
        if (has_inline_body) {
          break;
        }
        break;
      }
    }

    if (!member_decl_had_inline_body && !LexLookingAt(parser->lex, TOK(rbrace))) {
      SyntaxNeedSemicolon(parser->syntax, TC(type) | TC(closebrace));
    }
    SyntaxEnsureProgress(parser->syntax, token_before, location_before,
                         errors_before, TC(closebrace));
    AttributeListDestruct(&member_attributes);
    if (is_member_template) {
      SyntaxCloseScope(parser->syntax);
      VectorDestruct(&enclosing_and_member_parameters);
      VectorDestructWithContents(member_template_parameters,
                                 (VectorElementDestructor)TemplateParameterDelete,
                                 /*free_element=*/false);
      parser->syntax->parsing_template_declaration = old_parsing_template;
      parser->syntax->current_template_parameter_count =
          old_template_parameter_count;
      parser->syntax->current_template_parameters = old_template_parameters;
      ConstraintExprDelete(member_template_requires_clause);
      parser->syntax->current_template_requires_clause = old_requires_clause;
      member_template_requires_clause = NULL;
    }
  }

  // Every member is now declared.  Implicit special members must exist before
  // inline bodies are re-parsed: `new (p) T()` is lowered to a constructor
  // call only when T's constructor is already declared, otherwise it assigns
  // a compound literal and rejects a class whose copy assignment is deleted
  // (CordRepFlat, because of std::atomic).
  ComputeCXXAggregateStatus(str);
  if (str->tag_symbol != NULL) {
    AddImplicitCXXSpecialMembers(parser, str, str->tag_symbol);
    AddImplicitCXXDestructorIfNeeded(parser, str, str->tag_symbol);
  }
  // Complete-class contexts can fold sizeof immediately. Finish the layout,
  // including hidden pointers, virtual bases and tail padding, before replay.
  UpdateCXXAbstractStatus(str);
  AddCXXVPtrMember(parser, str);
  AddCXXVBPtrMember(parser, str);
  str->non_virtual_size = str->next_offset;
  LayoutCXXVirtualBaseSpecifiers(str);
  FinalizeStructAlignment(str);
  // GNU attributes immediately after '}' belong to the type, even without
  // a declarator. Recompute the layout before inline bodies fold sizeof.
  SyntaxNeedBracket(parser->syntax, TOK(rbrace), TC(exprsep));
  if (LexLookingAt(parser->lex, TOK(attribute))) {
    Vector attributes = {0};
    while (LexMatch(parser->lex, TOK(attribute))) {
      SyntaxParseAttribute(parser->syntax, &attributes);
    }
    SymbolAppendAttributes(str->tag_symbol, &attributes);
    VectorDestruct(&attributes);
    TypeApplyStructAttributesFromSymbol(str->tag_symbol);
  }
  // The class is complete from here on: what was deferred until the closing
  // brace, including the return types below, may use it as such.
  str->being_defined = false;
  // Before the return types: materializing one can copy the function type,
  // and the copy has to carry the contracts.
  FlushDeferredContracts(parser, &deferred_contracts);
  parser->deferred_contracts = saved_deferred_contracts;
  VectorDestruct(&deferred_contracts);
  MaterializeDeferredMemberReturnTypes(parser, str);
  // Re-parse the deferred inline bodies in complete-class context, then
  // restore this frame's collection pointer.  Bodies of a nested class stay
  // deferred until the enclosing class is complete: their potential scope
  // includes members of that enclosing class declared after the nested class
  // (`HashEq<T*>::Hash` calling `HashEq::ToPtr`).
  FlushDeferredNoexceptSpecifiers(parser, &deferred_noexcept_specifiers);
  // Friend bodies name members of this class, including ones declared later
  // (`FindElement`).  Replay them while this class is still the class head.
  // Do not bubble them to an enclosing class: lookup uses cxx_class_head,
  // which is this class only until ParseStructMemberList returns.
  SyntaxFlushDeferredFriendBodies(parser->syntax);
  parser->syntax->deferred_friend_bodies = saved_deferred_friend_bodies;
  VectorDestruct(&deferred_friend_bodies);
  if (saved_deferred_inline_bodies != NULL) {
    for (size_t i = 0; i < deferred_inline_bodies.length; i++) {
      VectorAppend(saved_deferred_inline_bodies,
                   deferred_inline_bodies.value.p[i]);
    }
    VectorClear(&deferred_inline_bodies);
  } else {
    FlushDeferredInlineMemberBodies(parser, &deferred_inline_bodies);
  }
  FinishDeferredClassStaticAsserts(parser, str, &deferred_static_asserts);
  parser->deferred_inline_bodies = saved_deferred_inline_bodies;
  parser->deferred_noexcept_specifiers =
      saved_deferred_noexcept_specifiers;
  parser->deferred_static_asserts = saved_deferred_static_asserts;
  VectorDestruct(&deferred_inline_bodies);
  VectorDestruct(&deferred_noexcept_specifiers);
  VectorDestructWithContents(&deferred_static_asserts,
                             (VectorElementDestructor)ASTNodeDelete,
                             /*free_element=*/false);
}

bool ParseInjectedClassMember(TypeParser* parser, Struct* str, CXXAccess access,
                              SourceLocation location) {
  if (parser == NULL || parser->syntax == NULL || str == NULL) {
    return false;
  }
  if ((CompilerIsCXX() || CompilerCAtLeast(kLanguageStandardC11)) &&
      LexLookingAt(parser->lex, TOK(static_assert))) {
    ASTNode* node = SyntaxParseStaticAssert(parser->syntax);
    if (node != NULL && parser->deferred_static_asserts != NULL) {
      VectorAppend(parser->deferred_static_asserts, node);
    } else {
      ASTNodeDelete(node);
    }
    return true;
  }
  if (LexLookingAt(parser->lex, TOK(using)) ||
      LexLookingAt(parser->lex, TOK(typedef)) ||
      LexLookingAt(parser->lex, TOK(template)) ||
      LexLookingAt(parser->lex, TOK(friend))) {
    SyntaxErrorAtLocation(parser->syntax, location,
                          "unsupported injected class member declaration");
    return false;
  }

  parser->is_inline = false;
  parser->is_constexpr = false;
  parser->is_consteval = false;
  parser->is_constinit = false;
  parser->cxx_member_owner = str;

  TypeRecord* member_type = TypeRecordAdopt(TypeParserParseType(parser, true));
  if (member_type == NULL) {
    return false;
  }
  Symbol* member_symbol = TypeParserParseDeclarator(parser, member_type);
  if (member_symbol == NULL) {
    TypeRecordDelete(member_type);
    SyntaxError(parser->syntax, "invalid injected class member");
    return false;
  }
  if (TypeIsFunction(member_symbol->type)) {
    SymbolDelete(member_symbol);
    TypeRecordDelete(member_type);
    SyntaxErrorAtLocation(parser->syntax, location,
                          "injected class member functions are not supported");
    return false;
  }

  StructMember* member = NewStructMember(member_symbol);
  member->access = access;
  member->is_static = false;
  member->is_member_function = false;
  AddStructMember(parser, str, member);
  member->index = str->members.length - 1;
  StructLayoutDataMember(str, member);
  if (!LexLookingAt(parser->lex, TOK(semicolon))) {
    SyntaxNeedSemicolon(parser->syntax, TC(type));
  } else {
    LexNextToken(parser->lex);
  }
  TypeRecordDelete(member_type);
  return true;
}
