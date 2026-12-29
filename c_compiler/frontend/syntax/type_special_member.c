//
//  type_special_member.c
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
#include "statement_semantics.h"
#include "statement_parser.h"
#include "symbol_table.h"
#include "syntax.h"
#include "typo_correction.h"
#include "semantics.h"
#include "compiler.h"
#include "errors.h"
#include "debug.h"
#include "rtti.h"
#include "set.h"

static Symbol* CXXSourceObjectParameter(TypeRecord* func);
static bool CXXFunctionNeedsMemberwiseCopy(TypeRecord* func);
static bool CXXImplicitSpecialMemberIsTrivial(Struct* str,
                                              CXXSpecialMemberKind kind);
static bool CXXUnionDefaultedSpecialMemberIsDeleted(
    Struct* str, CXXSpecialMemberKind kind);
static ASTNode* NewCXXMemberReceiver(TypeRecord* func, StructMember* member,
                                     SourceLocation location);
static ASTNode* NewCXXSourceMemberReceiver(Symbol* source, StructMember* member,
                                           SourceLocation location);

static uint8_t CXXSpecialMemberBit(CXXSpecialMemberKind kind) {
  return (uint8_t)(1u << kind);
}

static bool CXXStructHasPendingSpecialMember(const Struct* str,
                                             CXXSpecialMemberKind kind) {
  return str != NULL && kind != kCXXSpecialMemberNone &&
         (str->pending_special_members.kinds & CXXSpecialMemberBit(kind)) != 0;
}

const char* CXXClassTagWithoutNestedPrefix(const char* tag) {
  if (strncmp(tag, "$nested", 7) == 0) {
    const char* nested_name = strchr(tag + 7, '$');
    if (nested_name != NULL) {
      return nested_name + 1;
    }
  }
  return tag;
}

bool CXXClassNameMatchesUnqualifiedTemplateName(String* class_name,
                                                String* spelling) {
  if (StringEqualString(spelling, class_name)) {
    return true;
  }
  // Constructors inside a nested class-template specialization's body are
  // still spelled with the unqualified class name.
  const char* value = CXXClassTagWithoutNestedPrefix(class_name->value);
  const char* template_args = strchr(value, '<');
  if (template_args == NULL) {
    return false;
  }
  size_t base_length = (size_t)(template_args - value);
  return spelling->length == base_length &&
         strncmp(spelling->value, value, base_length) == 0;
}

static bool QualifiedNameIsSpecialMember(Symbol* owner,
                                         FullyQualifiedIdentifier* name,
                                         bool* is_destructor,
                                         String* special_member_name) {
  const char* member_name = FullyQualifiedIdentifierLast(name);
  *is_destructor = member_name[0] == '~';
  const char* source_class_name =
      *is_destructor ? member_name + 1 : member_name;
  String source;
  StringInit(&source, source_class_name);
  bool matches =
      CXXClassNameMatchesUnqualifiedTemplateName(&owner->name, &source);
  StringDestruct(&source);
  if (!matches) {
    return false;
  }
  StringSet(special_member_name, *is_destructor ? "~" : "");
  StringAppendString(special_member_name, &owner->name);
  return true;
}

Symbol* NewCXXConversionOperatorSymbol(TypeParser* parser,
                                              Struct* owner,
                                              TypeRecord* return_type,
                                              SourceLocation location,
                                              bool is_virtual) {
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_inline =
      parser->is_inline || parser->is_constexpr || parser->is_consteval;
  func->info.function.is_constexpr = parser->is_constexpr;
  func->info.function.is_consteval = parser->is_consteval;
  func->info.function.is_virtual = is_virtual;
  TypeRecordChain(func, return_type);
  while (LexLookingAt(parser->lex, TOK(const)) ||
         LexLookingAt(parser->lex, TOK(volatile))) {
    if (LexMatch(parser->lex, TOK(const))) {
      func->info.function.is_const_member = true;
    } else if (LexMatch(parser->lex, TOK(volatile))) {
      func->info.function.is_volatile_member = true;
    }
  }
  func->info.function.ref_qualifier = ParseCXXRefQualifier(parser);
  ParseCXXExceptionSpecifier(parser, func);
  TypeRecordAddCXXThisParameter(func, owner, location);

  String member_name;
  ConversionOperatorName(return_type, &member_name);
  Symbol* member_symbol = NewSymbol(member_name.value, func, STO(implicit));
  member_symbol->location = location;
  func->info.function.symbol = member_symbol;
  StringDestruct(&member_name);
  return member_symbol;
}

static void AppendConversionOwnerComponent(FullyQualifiedIdentifier* name,
                                           String* component) {
  if (name->spelling.length != 0 || name->absolute) {
    StringAppend(&name->spelling, "::");
  }
  StringAppendString(&name->spelling, component);
  VectorAppend(&name->components, NewString(component->value));
  VectorAppend(&name->template_arguments, NULL);
}

static bool ParseCXXConversionOperatorOwner(TypeParser* parser,
                                            FullyQualifiedIdentifier* owner_name) {
  if (LexMatch(parser->lex, TOK(coloncolon))) {
    owner_name->absolute = true;
    owner_name->is_qualified = true;
  }
  if (!LexLookingAt(parser->lex, TOK(identifier))) {
    return false;
  }

  while (!LexEof(parser->lex)) {
    String component;
    StringInit(&component, parser->lex->spelling.value);
    LexNextToken(parser->lex);
    AppendConversionOwnerComponent(owner_name, &component);
    StringDestruct(&component);

    if (!LexMatch(parser->lex, TOK(coloncolon))) {
      return false;
    }
    owner_name->is_qualified = true;
    if (LexLookingAt(parser->lex, TOK(operator))) {
      return true;
    }
    if (!LexLookingAt(parser->lex, TOK(identifier))) {
      return false;
    }
  }
  return false;
}

static Symbol* TryParseCXXQualifiedConversionOperatorDeclarator(
    TypeParser* parser) {
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);

  SourceLocation location = parser->lex->current_token_location;
  FullyQualifiedIdentifier owner_name;
  FullyQualifiedIdentifierInit(&owner_name);
  if (!ParseCXXConversionOperatorOwner(parser, &owner_name) ||
      !LexMatch(parser->lex, TOK(operator))) {
    FullyQualifiedIdentifierDestruct(&owner_name);
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    return NULL;
  }
  LexCheckpointDestruct(&checkpoint);

  if (!owner_name.absolute && owner_name.components.length == 1) {
    owner_name.is_qualified = false;
  }
  Symbol* owner = SyntaxFindQualifiedPrefixSymbol(
      parser->syntax, &owner_name, owner_name.components.length);
  if (owner == NULL) {
    owner = SyntaxFindQualifiedTag(parser->syntax, &owner_name);
  }
  if (owner == NULL || owner->type == NULL ||
      !TypeIsStructOrUnion(owner->type) ||
      owner->type->info.struct_info == NULL) {
    SyntaxError(parser->syntax,
                "Qualified conversion operator does not name a class member");
    FullyQualifiedIdentifierDestruct(&owner_name);
    return NULL;
  }

  parser->cxx_member_owner = owner->type->info.struct_info;
  TypeRecord* return_type = ParseCXXConversionType(parser);
  String member_name;
  ConversionOperatorName(return_type, &member_name);
  parser->cxx_member_definition =
      FindStructMember(parser->cxx_member_owner, &member_name);
  if (parser->cxx_member_definition == NULL) {
    const char* suggestion = TypoCorrectionFindMemberName(
        parser->cxx_member_owner, member_name.value);
    if (suggestion != NULL) {
      SyntaxError(parser->syntax, "No class member named %s; did you mean \"%s\"?",
                  member_name.value, suggestion);
    } else {
      SyntaxError(parser->syntax, "No class member named %s",
                  member_name.value);
    }
    StringDestruct(&member_name);
    FullyQualifiedIdentifierDestruct(&owner_name);
    return NULL;
  }

  if (!LexMatch(parser->lex, TOK(lparen))) {
    SyntaxError(parser->syntax,
                "Expected '(' in conversion operator definition");
    StringDestruct(&member_name);
    FullyQualifiedIdentifierDestruct(&owner_name);
    return NULL;
  }
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(exprsep));

  Symbol* sym =
      NewCXXConversionOperatorSymbol(parser, parser->cxx_member_owner,
                                     return_type, location,
                                     /*is_virtual=*/false);
  SymbolSetCXXMangledAsmName(sym);
  StringDestruct(&member_name);
  FullyQualifiedIdentifierDestruct(&owner_name);
  return sym;
}

static bool TemplateArgumentReferencesIndexInRange(TemplateArgument* arg,
                                                   int base, int end);

static bool TypeReferencesTemplateIndexInRange(TypeRecord* type, int base,
                                              int end) {
  if (type == NULL || base >= end) {
    return false;
  }
  if (type->template_parameter_index >= base &&
      type->template_parameter_index < end) {
    return true;
  }
  if (type->template_arguments != NULL) {
    for (size_t i = 0; i < type->template_arguments->length; i++) {
      if (TemplateArgumentReferencesIndexInRange(
              type->template_arguments->value.p[i], base, end)) {
        return true;
      }
    }
  }
  return TypeReferencesTemplateIndexInRange(type->next, base, end);
}

static bool TemplateArgumentReferencesIndexInRange(TemplateArgument* arg,
                                                   int base, int end) {
  if (arg == NULL || base >= end) {
    return false;
  }
  if (arg->template_parameter_index >= base &&
      arg->template_parameter_index < end) {
    return true;
  }
  if (arg->pack_arguments != NULL) {
    for (size_t i = 0; i < arg->pack_arguments->length; i++) {
      if (TemplateArgumentReferencesIndexInRange(arg->pack_arguments->value.p[i],
                                                base, end)) {
        return true;
      }
    }
  }
  return TypeReferencesTemplateIndexInRange(arg->type, base, end);
}

// The class component of `Matcher<T>::Matcher` is components[length - 2].
// When its template arguments name a parameter from the current template
// head, that head belongs to the class, not to the constructor.
static void NoteQualifierConsumedTemplateParameters(
    TypeParser* parser, FullyQualifiedIdentifier* name) {
  Syntax* syntax = parser->syntax;
  int listed = syntax->current_template_parameters != NULL
                   ? (int)syntax->current_template_parameters->length
                   : syntax->current_template_parameter_count;
  int base = syntax->current_template_parameter_count - listed;
  int end = base + listed;
  size_t class_index = name->components.length - 2;
  if (class_index >= name->template_arguments.length) {
    return;
  }
  Vector* args = name->template_arguments.value.p[class_index];
  if (args == NULL) {
    return;
  }
  for (size_t i = 0; i < args->length; i++) {
    if (TemplateArgumentReferencesIndexInRange(args->value.p[i], base, end)) {
      parser->qualifier_consumed_template_parameters = true;
      return;
    }
  }
}

Symbol* TypeParserParseCXXSpecialMemberDeclarator(TypeParser* parser) {
  Symbol* conversion = TryParseCXXQualifiedConversionOperatorDeclarator(parser);
  if (conversion != NULL) {
    return conversion;
  }

  SourceLocation location = parser->lex->current_token_location;
  FullyQualifiedIdentifier name;
  FullyQualifiedIdentifierInit(&name);
  if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(parser->syntax, &name,
                                                         TC(decl))) {
    FullyQualifiedIdentifierDestruct(&name);
    return NULL;
  }
  if (!name.is_qualified || name.components.length < 2) {
    FullyQualifiedIdentifierDestruct(&name);
    return NULL;
  }

  Symbol* owner = SyntaxFindQualifiedPrefixSymbol(
      parser->syntax, &name, name.components.length - 1);
  if (owner == NULL || owner->type == NULL ||
      !TypeIsStructOrUnion(owner->type) ||
      owner->type->info.struct_info == NULL) {
    SyntaxError(parser->syntax, "Qualified declarator %s does not name a class member",
                name.spelling.value);
    FullyQualifiedIdentifierDestruct(&name);
    return NULL;
  }

  bool is_destructor = false;
  String member_name;
  StringInit(&member_name, NULL);
  if (!QualifiedNameIsSpecialMember(owner, &name, &is_destructor,
                                    &member_name)) {
    StringDestruct(&member_name);
    FullyQualifiedIdentifierDestruct(&name);
    return NULL;
  }

  parser->cxx_member_owner = owner->type->info.struct_info;
  parser->cxx_member_definition =
      FindStructMember(parser->cxx_member_owner, &member_name);
  if (parser->cxx_member_definition == NULL) {
    const char* suggestion = TypoCorrectionFindMemberName(
        parser->cxx_member_owner, member_name.value);
    if (suggestion != NULL) {
      SyntaxError(parser->syntax, "No class member named %s; did you mean \"%s\"?",
                  name.spelling.value, suggestion);
    } else {
      SyntaxError(parser->syntax, "No class member named %s",
                  name.spelling.value);
    }
    StringDestruct(&member_name);
    FullyQualifiedIdentifierDestruct(&name);
    return NULL;
  }

  if (!LexMatch(parser->lex, TOK(lparen))) {
    SyntaxError(parser->syntax, "Expected '(' in special member definition");
    StringDestruct(&member_name);
    FullyQualifiedIdentifierDestruct(&name);
    return NULL;
  }

  TypeParser proto_parser;
  TypeParserInit(&proto_parser, parser->lex, parser->syntax, STO(auto),
                 kParsingPrototype);
  proto_parser.cxx_member_owner = parser->cxx_member_owner;
  // `Cord::InlineRep::InlineRep(CordRep*)` names a typedef of the enclosing
  // class.  Ordinary out-of-line members install that scope before their
  // parameter list; constructors are parsed here and otherwise would not.
  // The scope lasts through the body, like that of any other member.
  TypeParserInstallClassScope(parser, parser->cxx_member_owner);
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_inline =
      parser->is_inline || parser->is_constexpr || parser->is_consteval;
  func->info.function.is_constexpr = parser->is_constexpr;
  func->info.function.is_consteval = parser->is_consteval;
  func->info.function.is_constructor = !is_destructor;
  func->info.function.is_destructor = is_destructor;
  TypeRecordChain(func, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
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
  ParseCXXPureSpecifier(parser, func);
  SyntaxCloseScope(parser->syntax);
  TypeParserDestruct(&proto_parser);
  if (func->info.function.has_explicit_object_parameter) {
    func->info.function.cxx_member_owner = parser->cxx_member_owner;
  } else {
    TypeRecordAddCXXThisParameter(func, parser->cxx_member_owner, location);
  }

  Symbol* sym = NewSymbol(member_name.value, func, STO(implicit));
  sym->location = location;
  func->info.function.symbol = sym;
  CXXFinalizeSpecialMemberMetadata(sym, parser->cxx_member_owner, true);
  SymbolSetCXXMangledAsmName(sym);
  NoteQualifierConsumedTemplateParameters(parser, &name);
  StringDestruct(&member_name);
  FullyQualifiedIdentifierDestruct(&name);
  return sym;
}

bool SymbolIsCXXAllocationFunction(Symbol* symbol) {
  if (!CompilerIsCXX() || symbol == NULL) {
    return false;
  }
  return strcmp(symbol->name.value, "operator new") == 0 ||
         strcmp(symbol->name.value, "operator new[]") == 0 ||
         strcmp(symbol->name.value, "operator delete") == 0 ||
         strcmp(symbol->name.value, "operator delete[]") == 0;
}

static bool TypeNeedsCXXCompleteObjectArgument(TypeRecord* type) {
  return TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
         StructHasVirtualBases(type->info.struct_info);
}

static void CXXPrependCompleteObjectArgument(TypeRecord* type, Vector* actuals,
                                             SourceLocation location) {
  if (actuals == NULL || !TypeNeedsCXXCompleteObjectArgument(type)) {
    return;
  }
  ASTNode* arg =
      NewIntConstantASTNode(1, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                            location);
  if (actuals->length == 0) {
    VectorAppend(actuals, arg);
  } else {
    VectorInsertBefore(actuals, 0, arg);
  }
}

static StructMember* FindCXXDestructorForObjectType(TypeRecord* type) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL || type->info.struct_info->tag_name == NULL) {
    return NULL;
  }
  String destructor_name;
  StringInit(&destructor_name, "~");
  StringAppendString(&destructor_name, type->info.struct_info->tag_name);
  StructMember* destructor =
      FindStructMember(type->info.struct_info, &destructor_name);
  StringDestruct(&destructor_name);
  if (destructor == NULL || !destructor->is_member_function ||
      destructor->symbol == NULL || destructor->symbol->type == NULL ||
      !destructor->symbol->type->info.function.is_destructor) {
    return NULL;
  }
  return destructor;
}

static TypeRecord* CXXDestructibleElementType(TypeRecord* type) {
  while (TypeIsFixedArray(type) && type->next != NULL) {
    type = type->next;
  }
  if (TypeIsStructOrUnion(type) &&
      CXXStructHasPendingSpecialMember(type->info.struct_info,
                                       kCXXSpecialMemberDestructor)) {
    return type;
  }
  return FindCXXDestructorForObjectType(type) != NULL ? type : NULL;
}

static ASTNode* NewCXXMemberReceiver(TypeRecord* func, StructMember* member,
                                     SourceLocation location) {
  if (func == NULL || func->info.function.prototype.length == 0 ||
      member == NULL || member->symbol == NULL) {
    return NULL;
  }
  Symbol* this_symbol = func->info.function.prototype.value.p[0];
  ASTNode* this_node = NewIdentifierASTNode(this_symbol, location);
  ASTNode* member_name =
      NewStringConstantASTNode(NewString(member->symbol->name.value), NULL,
                               location);
  ASTOpcode access_op =
      TypeIsPointerOrArray(this_symbol->type) ? AST_OP(arrow) : AST_OP(dot);
  return NewBinaryASTNode(access_op, NULL, location, this_node,
                          member_name);
}

static ASTNode* NewCXXMemberDestructorCall(TypeRecord* func,
                                           TypeRecord* object_type,
                                           ASTNode* receiver,
                                           SourceLocation location) {
  if (func == NULL || object_type == NULL ||
      object_type->info.struct_info == NULL ||
      object_type->info.struct_info->tag_name == NULL) {
    ASTNodeDelete(receiver);
    return NULL;
  }
  Vector* actuals = NewVector();
  CXXPrependCompleteObjectArgument(object_type, actuals, location);
  String destructor_name;
  StringInit(&destructor_name, "~");
  StringAppendString(&destructor_name, object_type->info.struct_info->tag_name);
  ASTNode* destructor =
      NewStringConstantASTNode(NewString(destructor_name.value), NULL, location);
  StringDestruct(&destructor_name);
  ASTNode* member_access =
      NewBinaryASTNode(AST_OP(dot), NULL, location, receiver, destructor);
  ASTNode* call =
      NewVectorASTNode(AST_OP(call), NULL, location, member_access, actuals);
  return NewExpressionStatementASTNode(call, location);
}

// Applies `depth` constant subscripts (`indices[0..depth)`) to a freshly-built
// member receiver so that a multidimensional array member is addressed down to
// one of its innermost elements (e.g. `dst.g[i][j]`).
static ASTNode* ApplyConstantSubscripts(ASTNode* base, const uint64_t* indices,
                                        size_t depth, SourceLocation location) {
  ASTNode* node = base;
  for (size_t d = 0; d < depth; d++) {
    ASTNode* index = NewIntConstantASTNode(
        (int64_t)indices[d], NewTypeRecordWithSize(kTypeInt, kQualPlain),
        location);
    node = NewBinaryASTNode(AST_OP(subscript), NULL, location, node, index);
  }
  return node;
}

// Appends the destructor call(s) for a single data member to `body`.  A fixed
// array member yields one call per element in reverse index order (matching the
// reverse-of-construction destruction order); a scalar/class member yields one
// call.  Members without a non-trivial destructor append nothing.  Unlike
// AppendCXXMemberDestructorCalls this does not require `func` to be a destructor,
// so it can also synthesize a constructor's partial-construction cleanup (the
// caller decides ordering and marks the statements kASTEHCleanupOnly).
void AppendCXXSingleMemberDestructorCalls(TypeRecord* func,
                                          StructMember* member, Vector* body,
                                          SourceLocation location) {
  if (member == NULL || member->symbol == NULL || member->is_static ||
      member->is_member_function || StructMemberIsNestedType(member)) {
    return;
  }
  TypeRecord* member_type = member->symbol->type;
  TypeRecord* object_type = CXXDestructibleElementType(member_type);
  if (object_type == NULL) {
    return;
  }
  if (TypeIsFixedArray(member_type)) {
    size_t total = 1;
    size_t depth = 0;
    for (TypeRecord* t = member_type; TypeIsFixedArray(t); t = t->next) {
      total *= (size_t)t->info.array.size.fixed;
      depth++;
    }
    Vector indices;
    VectorInit(&indices);
    VectorResize(&indices, depth);
    for (size_t flat = total; flat > 0; flat--) {
      size_t rest = flat - 1;
      TypeRecord* level = member_type;
      for (size_t d = 0; d < depth; d++, level = level->next) {
        size_t stride = 1;
        for (TypeRecord* t = level->next; TypeIsFixedArray(t); t = t->next) {
          stride *= (size_t)t->info.array.size.fixed;
        }
        indices.value.u[d] = rest / stride;
        rest %= stride;
      }
      ASTNode* receiver = ApplyConstantSubscripts(
          NewCXXMemberReceiver(func, member, location), indices.value.u, depth,
          location);
      ASTNode* call =
          NewCXXMemberDestructorCall(func, object_type, receiver, location);
      if (call != NULL) {
        VectorAppend(body, call);
      }
    }
    VectorDestruct(&indices);
  } else {
    ASTNode* receiver = NewCXXMemberReceiver(func, member, location);
    ASTNode* call =
        NewCXXMemberDestructorCall(func, object_type, receiver, location);
    if (call != NULL) {
      VectorAppend(body, call);
    }
  }
}

void AppendCXXMemberDestructorCalls(TypeRecord* func, Vector* body,
                                          SourceLocation location) {
  if (!CompilerIsCXX() || func == NULL || !func->info.function.is_destructor ||
      func->info.function.cxx_member_owner == NULL) {
    return;
  }
  Struct* owner = func->info.function.cxx_member_owner;
  if (owner->is_union) {
    // Only one variant member of a union is ever alive, and which one is not
    // known statically, so a union destructor never destroys its members; the
    // owner of the union is responsible for destroying the active member
    // before the union itself dies.
    return;
  }
  for (size_t i = owner->members.length; i > 0; i--) {
    StructMember* member = owner->members.value.p[i - 1];
    AppendCXXSingleMemberDestructorCalls(func, member, body, location);
  }
}

static ASTNode* CXXMoveMemberwiseSource(ASTNode* source, TypeRecord* type,
                                        SourceLocation location) {
  // `static_cast<M&&>` collapses for a reference member: `T& &&` is `T&`, so
  // the source member binds as is; `T&& &&` is `T&&`.
  if (TypeIsReference(type) && type->declarator != kDeclRValueReference) {
    return source;
  }
  TypeRecord* reference = NewReferenceTypeRecord(kQualPlain, true);
  TypeRecordChain(reference, TypeRecordCopy(TypeIsReference(type) ? type->next
                                                                  : type));
  ASTNode* cast = NewCastASTNode(reference, location, source);
  ((CastASTNode*)cast)->kind = kCastStatic;
  return cast;
}

// Emits element-wise `dst.member[..] = src.member[..]` assignments for an array
// data member, recursing through every dimension of a multidimensional array so
// the assignment finally acts on the array's innermost (scalar or class)
// element.  Assigning a whole sub-array row (e.g. `int[2]` from an `int[2][2]`)
// is ill-formed, so a naive single-dimension loop breaks for such members.
static void AppendCXXArrayMemberwiseAssignments(
    TypeRecord* func, Symbol* source, StructMember* member,
    TypeRecord* array_type, uint64_t* indices, size_t depth,
    bool is_constructor_initializer, bool move_source, Vector* body,
    SourceLocation location) {
  TypeRecord* element_type = array_type->next;
  for (size_t index = 0; index < (size_t)array_type->info.array.size.fixed;
       index++) {
    indices[depth] = index;
    if (TypeIsFixedArray(element_type)) {
      AppendCXXArrayMemberwiseAssignments(func, source, member, element_type,
                                          indices, depth + 1,
                                          is_constructor_initializer,
                                          move_source, body, location);
      continue;
    }
    ASTNode* target =
        ApplyConstantSubscripts(NewCXXMemberReceiver(func, member, location),
                                indices, depth + 1, location);
    ASTNode* value = ApplyConstantSubscripts(
        NewCXXSourceMemberReceiver(source, member, location), indices,
        depth + 1, location);
    if (move_source) {
      value = CXXMoveMemberwiseSource(value, element_type, location);
    }
    ASTNode* assign = NewBinaryASTNode(AST_OP(assign), element_type, location,
                                       target, value);
    if (is_constructor_initializer) {
      assign->flags |= kASTCXXMemberInitializer;
    }
    VectorAppend(body, NewExpressionStatementASTNode(assign, location));
  }
}

void AppendCXXMemberwiseAssignments(TypeParser* parser, TypeRecord* func,
                                    Vector* body, Struct* owner,
                                    SourceLocation location) {
  if (parser == NULL || func == NULL || body == NULL || owner == NULL) {
    return;
  }
  Symbol* source = CXXSourceObjectParameter(func);
  if (source == NULL) {
    return;
  }
  bool is_constructor_initializer =
      func->info.function.cxx_special_member_kind ==
          kCXXSpecialMemberCopyConstructor ||
      func->info.function.cxx_special_member_kind ==
          kCXXSpecialMemberMoveConstructor;
  bool move_source =
      func->info.function.cxx_special_member_kind ==
          kCXXSpecialMemberMoveConstructor ||
      func->info.function.cxx_special_member_kind ==
          kCXXSpecialMemberMoveAssignment;
  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* member = owner->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* member_type = member->symbol->type;
    // The constructor preamble already initializes non-array members. Moving
    // a member again here would construct it from the moved-from source.
    // Fixed arrays are intentionally left for the element-wise path below.
    if (is_constructor_initializer && !TypeIsFixedArray(member_type)) {
      continue;
    }
    if (TypeIsFixedArray(member_type)) {
      size_t ndims = 0;
      for (TypeRecord* t = member_type; TypeIsFixedArray(t); t = t->next) {
        ndims++;
      }
      Vector indices;
      VectorInit(&indices);
      VectorResize(&indices, ndims);
      AppendCXXArrayMemberwiseAssignments(
          func, source, member, member_type, indices.value.u, 0,
          is_constructor_initializer, move_source, body, location);
      VectorDestruct(&indices);
    } else {
      ASTNode* target = NewCXXMemberReceiver(func, member, location);
      ASTNode* value = NewCXXSourceMemberReceiver(source, member, location);
      if (move_source) {
        value = CXXMoveMemberwiseSource(value, member_type, location);
      }
      ASTNode* assign = NewBinaryASTNode(AST_OP(assign), member_type, location,
                                         target, value);
      VectorAppend(body, NewExpressionStatementASTNode(assign, location));
    }
  }
}

static void AppendCXXAssignmentReturnThis(TypeRecord* func, Vector* body,
                                          SourceLocation location);
static bool CXXFunctionIsAssignmentOperator(TypeRecord* func);
static ASTNode* NewCXXSourceMemberReceiver(Symbol* source, StructMember* member,
                                           SourceLocation location);

static bool CXXReferenceTargetsStruct(TypeRecord* ref, Struct* owner) {
  return TypeIsReference(ref) && ref->next != NULL &&
         TypeIsStructOrUnion(ref->next) &&
         ref->next->info.struct_info == owner;
}

static bool CXXFunctionHasOnlyImplicitObjectParameters(TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func)) {
    return false;
  }
  size_t implicit_count = 0;
  if (func->info.function.cxx_member_owner != NULL) {
    implicit_count++;
  }
  if ((func->info.function.is_constructor ||
       func->info.function.is_destructor) &&
      func->info.function.cxx_member_owner != NULL &&
      StructHasVirtualBases(func->info.function.cxx_member_owner)) {
    implicit_count++;
  }
  return func->info.function.prototype.length == implicit_count;
}

static bool CXXCopyConstructorTrailingParametersAreDefaulted(
    TypeRecord* func, Symbol* source) {
  bool found_source = false;
  for (size_t i = 0; i < func->info.function.prototype.length; i++) {
    Symbol* parameter = func->info.function.prototype.value.p[i];
    if (parameter == source) {
      found_source = true;
      continue;
    }
    if (found_source && (parameter == NULL ||
                         SymbolExtraOf(parameter)->default_argument == NULL)) {
      return false;
    }
  }
  return found_source;
}

static CXXSpecialMemberKind CXXDetermineSpecialMemberKind(Symbol* symbol,
                                                         Struct* owner) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type) ||
      owner == NULL) {
    return kCXXSpecialMemberNone;
  }
  TypeRecord* func = symbol->type;
  if (func->info.function.is_destructor) {
    return kCXXSpecialMemberDestructor;
  }
  // A template is never a copy/move constructor or assignment operator, so
  // `template <bool O> C& operator=(const C<O>&)` leaves the implicit copy
  // assignment declared.
  if (symbol->flags.is_template ||
      FunctionExtraOf(&func->info.function)->template_parameter_count > 0) {
    return kCXXSpecialMemberNone;
  }
  if (func->info.function.is_constructor) {
    if (CXXFunctionHasOnlyImplicitObjectParameters(func)) {
      return kCXXSpecialMemberDefaultConstructor;
    }
    Symbol* source = CXXSourceObjectParameter(func);
    if (source != NULL && CXXReferenceTargetsStruct(source->type, owner) &&
        CXXCopyConstructorTrailingParametersAreDefaulted(func, source)) {
      return source->type->declarator == kDeclRValueReference
                 ? kCXXSpecialMemberMoveConstructor
                 : kCXXSpecialMemberCopyConstructor;
    }
    return kCXXSpecialMemberNone;
  }
  if (strcmp(symbol->name.value, "operator=") != 0 ||
      func->info.function.prototype.length < 2) {
    return kCXXSpecialMemberNone;
  }
  Symbol* source = CXXSourceObjectParameter(func);
  if (source == NULL || !CXXReferenceTargetsStruct(source->type, owner)) {
    return kCXXSpecialMemberNone;
  }
  return source->type->declarator == kDeclRValueReference
             ? kCXXSpecialMemberMoveAssignment
             : kCXXSpecialMemberCopyAssignment;
}

void CXXFinalizeSpecialMemberMetadata(Symbol* symbol, Struct* owner,
                                             bool user_declared) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    return;
  }
  TypeRecord* func = symbol->type;
  func->info.function.cxx_special_member_kind =
      CXXDetermineSpecialMemberKind(symbol, owner);
  if (user_declared) {
    func->info.function.is_user_declared = true;
  }
  if (func->info.function.is_defaulted) {
    func->info.function.is_explicitly_defaulted =
        !func->info.function.is_implicitly_declared;
    func->info.function.is_constexpr_eligible = true;
    if (func->info.function.cxx_special_member_kind !=
            kCXXSpecialMemberNone &&
        !func->info.function.is_user_provided) {
      func->info.function.is_trivial_special_member =
          !func->info.function.is_deleted &&
          CXXImplicitSpecialMemberIsTrivial(
              owner, func->info.function.cxx_special_member_kind);
    }
  }
  if (func->info.function.is_deleted) {
    func->info.function.is_explicitly_deleted =
        !func->info.function.is_implicitly_declared;
    func->info.function.is_implicitly_deleted =
        func->info.function.is_implicitly_declared;
  }
}

static bool CXXFunctionIsThreeWayComparison(TypeRecord* func) {
  return func != NULL && TypeIsFunction(func) &&
         func->info.function.symbol != NULL &&
         strcmp(func->info.function.symbol->name.value, "operator<=>") == 0;
}

static bool CXXFunctionIsEqualityComparison(TypeRecord* func) {
  return func != NULL && TypeIsFunction(func) &&
         func->info.function.symbol != NULL &&
         strcmp(func->info.function.symbol->name.value, "operator==") == 0;
}

// [class.compare.default] Array members expand recursively in subscript
// order. Balance the short-circuit tree so its depth is not the array size.
static ASTNode* CXXMemberEquality(TypeRecord* func, Symbol* source,
                                  StructMember* member, TypeRecord* type,
                                  uint64_t* indices, size_t depth,
                                  size_t first, size_t count,
                                  SourceLocation location) {
  if (count > 1) {
    size_t half = count / 2;
    ASTNode* left = CXXMemberEquality(func, source, member, type, indices,
                                      depth, first, half, location);
    ASTNode* right = CXXMemberEquality(func, source, member, type, indices,
                                       depth, first + half, count - half,
                                       location);
    return NewBinaryASTNode(AST_OP(logand), NULL, location, left, right);
  }
  if (TypeIsFixedArray(type)) {
    if (count == 0) {
      return NewIntConstantASTNode(
          1, NewTypeRecordWithSize(kTypeInt, kQualPlain), location);
    }
    indices[depth++] = first;
    type = type->next;
    if (TypeIsFixedArray(type)) {
      return CXXMemberEquality(func, source, member, type, indices, depth,
                               0, type->info.array.size.fixed, location);
    }
  }
  ASTNode* lhs = ApplyConstantSubscripts(
      NewCXXMemberReceiver(func, member, location), indices, depth, location);
  ASTNode* rhs = ApplyConstantSubscripts(
      NewCXXSourceMemberReceiver(source, member, location), indices, depth,
      location);
  return NewBinaryASTNode(AST_OP(equal), NULL, location, lhs, rhs);
}

static void AppendCXXEqualityComparison(Symbol* member_symbol, Vector* body,
                                        SourceLocation location) {
  TypeRecord* func = member_symbol->type;
  Struct* owner = func->info.function.cxx_member_owner;
  Symbol* source = CXXSourceObjectParameter(func);
  if (owner == NULL || source == NULL) {
    return;
  }
  ASTNode* result = NULL;
  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* member = owner->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    size_t depth = 0;
    for (TypeRecord* t = type; TypeIsFixedArray(t); t = t->next) ++depth;
    Vector indices;
    VectorInit(&indices);
    if (depth) VectorResize(&indices, depth);
    ASTNode* eq = CXXMemberEquality(
        func, source, member, type, indices.value.u, 0, 0,
        depth ? type->info.array.size.fixed : 1, location);
    VectorDestruct(&indices);
    result = result == NULL
                 ? eq
                 : NewBinaryASTNode(AST_OP(logand), NULL, location, result, eq);
  }
  if (result == NULL) {
    result = NewIntConstantASTNode(
        1, NewTypeRecordWithSize(kTypeInt, kQualPlain), location);
  }
  VectorAppend(body,
               NewCombinedStatementASTNode(AST_OP(return), result, NULL,
                                           location));
}

static Symbol* CXXComparisonCategoryConstant(TypeRecord* category,
                                             const char* name) {
  if (category == NULL || category->info.struct_info == NULL) {
    return NULL;
  }
  Struct* str = category->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* m = str->members.value.p[i];
    if (m != NULL && m->symbol != NULL && m->is_static &&
        strcmp(m->symbol->name.value, name) == 0) {
      return m->symbol;
    }
  }
  return NULL;
}

static ASTNode* NewCXXReturnCategoryConstant(TypeRecord* category,
                                             const char* name,
                                             SourceLocation location) {
  Symbol* constant = CXXComparisonCategoryConstant(category, name);
  if (constant == NULL) {
    return NULL;
  }
  ASTNode* value = NewIdentifierASTNode(constant, location);
  return NewCombinedStatementASTNode(AST_OP(return), value, NULL, location);
}

static bool CXXCategoryIsPartial(TypeRecord* category) {
  return CXXComparisonCategoryConstant(category, "unordered") != NULL;
}

static bool CXXFunctionIsIncrementOrDecrementOperator(Symbol* symbol) {
  return symbol != NULL && symbol->type != NULL &&
         TypeIsFunction(symbol->type) &&
         (StringEqual(&symbol->name, "operator++") ||
          StringEqual(&symbol->name, "operator--"));
}

bool CXXFunctionIsDefaultedPostfixOperator(Symbol* symbol) {
  return CXXFunctionIsIncrementOrDecrementOperator(symbol) &&
         symbol->type->info.function.is_defaulted;
}

static TypeRecord* CXXDefaultedPostfixObjectType(Symbol* symbol) {
  TypeRecord* func = symbol->type;
  if (FunctionHasImplicitThisParameter(func)) {
    Struct* owner = func->info.function.cxx_member_owner;
    if (owner == NULL) {
      return NULL;
    }
    TypeRecord* object = NewTypeRecord(
        owner->is_union ? kTypeUnion : kTypeStruct,
        func->info.function.is_volatile_member ? kQualVolatile : kQualPlain);
    TypeRecordSetStructInfo(object, owner);
    return object;
  }
  if (func->info.function.prototype.length == 0) {
    return NULL;
  }
  Symbol* first = func->info.function.prototype.value.p[0];
  if (first == NULL || !TypeIsReference(first->type) ||
      first->type->next == NULL) {
    return NULL;
  }
  return TypeRecordCopy(first->type->next);
}

static bool CXXDefaultedPostfixTypesMatch(TypeRecord* object,
                                         TypeRecord* result) {
  if (object == NULL || result == NULL || TypeIsConst(object) ||
      TypeIsConst(result) || TypeIsVolatile(result) ||
      (GetQualifiers(object) & ~kQualVolatile) != 0) {
    return false;
  }
  return TypeEqualIgnoringTopLevelQualifierMask(object, result,
                                                 kQualVolatile);
}

static TypeRecord* ValidateCXXDefaultedPostfixOperator(TypeParser* parser,
                                                       Symbol* symbol) {
  TypeRecord* func = symbol->type;
  SourceLocation location = symbol->location;
  if (!CompilerCXXAtLeast(kLanguageStandardCXX29)) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "defaulted postfix increment and decrement operators require C++29");
    return NULL;
  }
  if (symbol->flags.is_template ||
      FunctionExtraOf(&func->info.function)->template_parameter_count != 0) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "a defaulted postfix increment or decrement operator cannot be a template");
    return NULL;
  }
  if (func->info.function.prototype.length != 2) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "only postfix increment and decrement operators can be defaulted");
    return NULL;
  }
  Symbol* dummy = func->info.function.prototype.value.p[1];
  if (dummy == NULL || !TypeIsInt(dummy->type)) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "a defaulted postfix increment or decrement operator requires an int parameter");
    return NULL;
  }
  TypeRecord* object = CXXDefaultedPostfixObjectType(symbol);
  if (object == NULL ||
      (!TypeIsStructOrUnion(object) && !TypeIsEnum(object))) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "the first parameter of a defaulted postfix operator must be a reference to its operand type");
    TypeRecordDelete(object);
    return NULL;
  }
  if (func->info.function.cxx_member_owner != NULL &&
      (FunctionHasImplicitThisParameter(func) ||
       FunctionHasExplicitObjectParameter(func)) &&
      (!TypeIsStructOrUnion(object) ||
       object->info.struct_info != func->info.function.cxx_member_owner)) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "the object parameter of a defaulted postfix operator must reference its declaring class");
    TypeRecordDelete(object);
    return NULL;
  }
  if (!CXXDefaultedPostfixTypesMatch(object, func->next)) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "a defaulted postfix operator must return its operand type");
    TypeRecordDelete(object);
    return NULL;
  }
  if (TypeIsStructOrUnion(object) && !TypeIsCompleteClass(object)) {
    SyntaxErrorAtLocation(
        parser->syntax, location,
        "the operand type of a defaulted postfix operator must be complete");
    TypeRecordDelete(object);
    return NULL;
  }
  return object;
}

static ASTNode* NewCXXDefaultedPostfixObject(Symbol* symbol,
                                             TypeRecord* object_type,
                                             SourceLocation location) {
  TypeRecord* func = symbol->type;
  Symbol* object = func->info.function.prototype.value.p[0];
  ASTNode* expression = NewIdentifierASTNode(object, location);
  if (FunctionHasImplicitThisParameter(func)) {
    expression = NewUnaryASTNode(AST_OP(contents), TypeRecordCopy(object_type),
                                 location, expression);
  }
  return expression;
}

static bool CXXDefaultedPostfixPrefixIsUsable(Symbol* symbol,
                                              TypeRecord* object_type) {
  SourceLocation location = symbol->location;
  ASTOpcode prefix =
      StringEqual(&symbol->name, "operator++") ? AST_OP(preinc)
                                                : AST_OP(predec);
  ASTNode* operand =
      NewCXXDefaultedPostfixObject(symbol, object_type, location);
  ASTNode* expression =
      NewUnaryASTNode(prefix, NULL, location, operand);
  bool saved_trap = DiagnosticErrorTrapBegin();
  TypeRecord* saved_function = compiler->current_function;
  compiler->current_function = symbol->type;
  ASTNode* analyzed = AnalyzeExpression(expression);
  compiler->current_function = saved_function;
  bool failed = DiagnosticErrorTrapped();
  DiagnosticErrorTrapEnd(saved_trap);
  ASTNodeDelete(analyzed);
  return !failed;
}

static bool CXXDefaultedPostfixCopyIsUsable(TypeParser* parser, Symbol* symbol,
                                            TypeRecord* object_type) {
  Struct* owner = object_type->info.struct_info;
  if (owner == NULL || StructContainsTemplateParameter(owner) ||
      compiler->current_class_access_context == owner) {
    // A member of a class template is checked after substitution. A hidden
    // friend can be parsed before later class members, while the language gives
    // its defaulted definition complete-class context; defer that check to the
    // generated body once the class is complete.
    return true;
  }
  Symbol* temporary =
      NewSymbol("__defaulted_postfix_copy_probe",
                TypeRecordCopy(object_type), STO(auto));
  temporary->flags.is_local = true;
  temporary->flags.is_temp = true;
  temporary->flags.invented = true;
  temporary->flags.is_defined = true;
  temporary->location = symbol->location;
  Vector* actuals = NewVector();
  VectorAppend(actuals, NewCXXDefaultedPostfixObject(
                            symbol, object_type, symbol->location));
  ASTNode* expression = SyntaxNewCXXConstructorCall(
      parser->syntax, temporary, actuals, symbol->location);

  bool saved_trap = DiagnosticErrorTrapBegin();
  TypeRecord* saved_function = compiler->current_function;
  compiler->current_function = symbol->type;
  ASTNode* analyzed = AnalyzeExpression(expression);
  compiler->current_function = saved_function;
  bool failed = DiagnosticErrorTrapped();
  DiagnosticErrorTrapEnd(saved_trap);
  ASTNodeDelete(analyzed);
  SymbolDelete(temporary);
  return !failed;
}

static bool CXXDefaultedPostfixIsFriendOf(Symbol* symbol, Struct* owner) {
  for (size_t i = 0; i < owner->friend_functions.length; i++) {
    Symbol* friend_symbol = owner->friend_functions.value.p[i];
    if (friend_symbol == symbol ||
        (friend_symbol != NULL && friend_symbol->type != NULL &&
         StringEqualString(&friend_symbol->name, &symbol->name) &&
         TypeEqual(friend_symbol->type, symbol->type))) {
      return true;
    }
  }
  return false;
}

static bool CXXDefaultedPostfixCanAccessSpecialMember(
    Symbol* symbol, TypeRecord* object_type, CXXSpecialMemberKind kind) {
  if (!TypeIsStructOrUnion(object_type) ||
      object_type->info.struct_info == NULL) {
    return true;
  }
  Struct* owner = object_type->info.struct_info;
  if (symbol->type->info.function.cxx_member_owner == owner ||
      compiler->current_class_access_context == owner ||
      CXXDefaultedPostfixIsFriendOf(symbol, owner)) {
    return true;
  }
  for (size_t i = 0; i < owner->members.length; i++) {
    for (StructMember* member = owner->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      if (member->is_member_function && member->symbol != NULL &&
          member->symbol->type != NULL &&
          member->symbol->type->info.function.cxx_special_member_kind ==
              kind) {
        return member->access == kAccessPublic;
      }
    }
  }
  return true;
}

static ASTNode* NewCXXPostfixTemporaryInitializer(
    TypeParser* parser, Symbol* temporary, ASTNode* object,
    SourceLocation location) {
  if (TypeIsStructOrUnion(temporary->type)) {
    Vector* actuals = NewVector();
    VectorAppend(actuals, object);
    return SyntaxNewCXXConstructorCall(parser->syntax, temporary, actuals,
                                       location);
  }
  ASTNode* destination = NewIdentifierASTNode(temporary, location);
  destination->flags |= kASTNeedAddress | kASTIsDeclaration;
  return NewBinaryASTNode(
      AST_OP(init), TypeRecordCopy(temporary->type), location, destination,
      NewExpressionInitializerASTNode(object, location));
}

static bool CXXDefaultedPostfixOperationsAreUsable(
    TypeParser* parser, Symbol* symbol, TypeRecord* object_type) {
  return (!TypeIsStructOrUnion(object_type) ||
          (!CXXTypeSpecialMemberIsDeleted(
               object_type, kCXXSpecialMemberCopyConstructor) &&
           !CXXTypeSpecialMemberIsDeleted(
               object_type, kCXXSpecialMemberDestructor) &&
           CXXDefaultedPostfixCopyIsUsable(parser, symbol, object_type) &&
           CXXDefaultedPostfixCanAccessSpecialMember(
               symbol, object_type, kCXXSpecialMemberDestructor))) &&
         CXXDefaultedPostfixPrefixIsUsable(symbol, object_type);
}

static bool AppendCXXDefaultedPostfixBody(TypeParser* parser, Symbol* symbol,
                                          Vector* body) {
  TypeRecord* object_type =
      ValidateCXXDefaultedPostfixOperator(parser, symbol);
  if (object_type == NULL) {
    return false;
  }
  bool awaiting_complete_class =
      TypeIsStructOrUnion(object_type) &&
      compiler->current_class_access_context == object_type->info.struct_info;
  if (!awaiting_complete_class &&
      !CXXDefaultedPostfixOperationsAreUsable(parser, symbol, object_type)) {
    symbol->type->info.function.is_deleted = true;
    symbol->type->info.function.is_implicitly_deleted = true;
    TypeRecordDelete(object_type);
    return false;
  }
  SourceLocation location = symbol->location;
  Symbol* temporary =
      SyntaxNewTemporary(parser->syntax, TypeRecordCopy(object_type));
  temporary->flags.is_local = true;
  temporary->flags.is_defined = true;
  temporary->location = location;

  ASTNode* copy_source =
      NewCXXDefaultedPostfixObject(symbol, object_type, location);
  ASTNode* initializer = NewCXXPostfixTemporaryInitializer(
      parser, temporary, copy_source, location);
  VectorAppend(body,
               NewVariableDeclarationASTNode(temporary, initializer, location));

  ASTOpcode prefix =
      StringEqual(&symbol->name, "operator++") ? AST_OP(preinc)
                                                : AST_OP(predec);
  ASTNode* operand =
      NewCXXDefaultedPostfixObject(symbol, object_type, location);
  VectorAppend(body,
               NewExpressionStatementASTNode(
                   NewUnaryASTNode(prefix, NULL, location, operand), location));
  VectorAppend(body,
               NewCombinedStatementASTNode(
                   AST_OP(return), NewIdentifierASTNode(temporary, location),
                   NULL, location));
  TypeRecordDelete(object_type);
  return true;
}

void CXXFinalizeDefaultedPostfixFriendFunctions(TypeParser* parser,
                                                Struct* owner) {
  if (parser == NULL || owner == NULL ||
      StructContainsTemplateParameter(owner)) {
    return;
  }
  for (size_t i = 0; i < owner->friend_functions.length; i++) {
    Symbol* declaration = owner->friend_functions.value.p[i];
    Symbol* definition =
        declaration != NULL && declaration->value.func_defn != NULL
            ? declaration->value.func_defn
            : declaration;
    if (!CXXFunctionIsDefaultedPostfixOperator(definition) ||
        definition->type->info.function.is_deleted) {
      continue;
    }
    TypeRecord* object_type =
        CXXDefaultedPostfixObjectType(definition);
    if (object_type == NULL ||
        (TypeIsStructOrUnion(object_type) &&
         object_type->info.struct_info != owner)) {
      TypeRecordDelete(object_type);
      continue;
    }
    if (!CXXDefaultedPostfixOperationsAreUsable(
            parser, definition, object_type)) {
      definition->type->info.function.is_deleted = true;
      definition->type->info.function.is_implicitly_deleted = true;
      // The hidden-friend body was provisionally built before the rest of the
      // class was parsed. Once complete-class lookup shows that the operator is
      // deleted, detach that body so deferred semantic analysis does not
      // diagnose the very operations whose unavailability causes deletion.
      definition->type->info.function.body = NULL;
      if (declaration != NULL && declaration != definition &&
          declaration->type != NULL) {
        declaration->type->info.function.is_deleted = true;
        declaration->type->info.function.is_implicitly_deleted = true;
      }
    }
    TypeRecordDelete(object_type);
  }
}

static TypeRecord* CXXDeduceComparisonCategory(Struct* owner) {
  bool has_floating = false;
  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* m = owner->members.value.p[i];
    if (m == NULL || m->symbol == NULL || m->is_static ||
        m->is_member_function) {
      continue;
    }
    if (TypeIsFloatingPoint(m->symbol->type)) {
      has_floating = true;
    }
  }
  return TypeFindCXXComparisonCategory(has_floating ? "partial_ordering"
                                                    : "strong_ordering");
}

static void AppendCXXThreeWayComparisons(TypeParser* parser,
                                         Symbol* member_symbol, Vector* body,
                                         SourceLocation location) {
  TypeRecord* func = member_symbol->type;
  Struct* owner = func->info.function.cxx_member_owner;
  Symbol* source = CXXSourceObjectParameter(func);
  if (owner == NULL || source == NULL) {
    return;
  }
  TypeRecord* category = func->next;
  if (category == NULL || (category->type & kTypeAuto) != 0) {
    TypeRecord* deduced = CXXDeduceComparisonCategory(owner);
    if (deduced == NULL) {
      SyntaxError(parser->syntax,
                  "Defaulted 'operator<=>' requires <compare> to be included");
      return;
    }
    category = TypeRecordCalculateSize(TypeRecordCopy(deduced));
    TypeRecordDelete(func->next);
    TypeRecordChain(func, category);
  }
  bool is_partial = CXXCategoryIsPartial(category);

  struct {
    ASTOpcode op;
    const char* constant;
  } arms[3] = {
      {AST_OP(less), "less"},
      {AST_OP(greater), "greater"},
      {AST_OP(noteq), "unordered"},
  };
  int arm_count = is_partial ? 3 : 2;

  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* member = owner->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    for (int a = 0; a < arm_count; a++) {
      ASTNode* ret =
          NewCXXReturnCategoryConstant(category, arms[a].constant, location);
      if (ret == NULL) {
        continue;
      }
      ASTNode* lhs = NewCXXMemberReceiver(func, member, location);
      ASTNode* rhs = NewCXXSourceMemberReceiver(source, member, location);
      ASTNode* cmp =
          NewBinaryASTNode(AST_OP(spaceship), NULL, location, lhs, rhs);
      ASTNode* zero = NewIntConstantASTNode(
          0, NewTypeRecordWithSize(kTypeInt, kQualPlain), location);
      ASTNode* cond = NewBinaryASTNode(arms[a].op, NULL, location, cmp, zero);
      VectorAppend(body,
                   NewIfStatementASTNode(cond, ret, NULL, false, location));
    }
  }
  ASTNode* equal = NewCXXReturnCategoryConstant(
      category, is_partial ? "equivalent" : "equal", location);
  if (equal == NULL) {
    equal = NewCXXReturnCategoryConstant(category, "equivalent", location);
  }
  if (equal != NULL) {
    VectorAppend(body, equal);
  }
}

void SynthesizeDefaultedMemberFunctionBody(TypeParser* parser,
                                                  Symbol* member_symbol) {
  if (parser == NULL || member_symbol == NULL || member_symbol->type == NULL ||
      !TypeIsFunction(member_symbol->type) ||
      member_symbol->type->info.function.is_deleted) {
    return;
  }
  member_symbol->flags.is_defined = true;
  member_symbol->flags.is_inline_defn = true;
  if (!StorageIs(member_symbol->storage, STO(static))) {
    member_symbol->flags.is_weak = true;
  }
  member_symbol->value.func_defn = member_symbol;
  member_symbol->type->info.function.is_inline = true;
  member_symbol->type->info.function.definition = true;
  // Explicitly defaulted special members and comparisons are implicitly
  // constexpr when their corresponding implicit declarations would be.
  // P3668 postfix operators have an ordinary function body and are constexpr
  // only when the declaration says so.
  if (!CXXFunctionIsDefaultedPostfixOperator(member_symbol)) {
    member_symbol->type->info.function.is_constexpr = true;
  }

  if (CXXFunctionIsDefaultedPostfixOperator(member_symbol)) {
    Vector* postfix_body = NewVector();
    if (!AppendCXXDefaultedPostfixBody(parser, member_symbol, postfix_body)) {
      VectorDeleteWithContents(
          postfix_body, (VectorElementDestructor)ASTNodeDelete,
          /*free_element=*/false);
      return;
    }
    member_symbol->type->info.function.body =
        NewCompoundStatementASTNode(postfix_body, member_symbol->location);
    VectorAppend(&compiler->declaration_asts,
                 member_symbol->type->info.function.body);
    if (member_symbol->type->info.function.cxx_member_owner != NULL &&
        !parser->syntax->parsing_template_declaration) {
      QueueInlineMemberFunctionDefinition(member_symbol);
    }
    return;
  }

  if (CXXFunctionIsThreeWayComparison(member_symbol->type) ||
      CXXFunctionIsEqualityComparison(member_symbol->type)) {
    Vector* comparison_body = NewVector();
    if (CXXFunctionIsThreeWayComparison(member_symbol->type)) {
      AppendCXXThreeWayComparisons(parser, member_symbol, comparison_body,
                                   member_symbol->location);
    } else {
      AppendCXXEqualityComparison(member_symbol, comparison_body,
                                  member_symbol->location);
    }
    member_symbol->type->info.function.body =
        NewCompoundStatementASTNode(comparison_body, member_symbol->location);
    VectorAppend(&compiler->declaration_asts,
                 member_symbol->type->info.function.body);
    if (!parser->syntax->parsing_template_declaration) {
      QueueInlineMemberFunctionDefinition(member_symbol);
    }
    return;
  }

  Vector* body = NewVector();
  CXXConstructorInitList cxx_initializers;
  SyntaxCXXConstructorInitListInit(&cxx_initializers);
  SyntaxInsertCXXConstructorPreamble(parser->syntax, member_symbol->type, body,
                                     &cxx_initializers,
                                     member_symbol->location);
  if (CXXFunctionNeedsMemberwiseCopy(member_symbol->type)) {
    if (CXXFunctionIsAssignmentOperator(member_symbol->type)) {
      // A defaulted copy/move constructor initializes its base subobjects in
      // the constructor preamble above; a defaulted assignment operator has no
      // preamble, so its base subobjects must be assigned explicitly here
      // before the class's own members.
      AppendCXXBaseAssignments(parser->syntax, member_symbol->type, body,
                               member_symbol->location);
    }
    AppendCXXMemberwiseAssignments(
        parser, member_symbol->type, body,
        member_symbol->type->info.function.cxx_member_owner,
        member_symbol->location);
    if (CXXFunctionIsAssignmentOperator(member_symbol->type)) {
      AppendCXXAssignmentReturnThis(member_symbol->type, body,
                                    member_symbol->location);
    }
  }
  AppendCXXMemberDestructorCalls(member_symbol->type, body,
                                 member_symbol->location);
  AppendCXXBaseDestructorCalls(parser->syntax, member_symbol->type, body,
                               member_symbol->location);
  SyntaxCXXConstructorInitListDestruct(&cxx_initializers);

  member_symbol->type->info.function.body =
      NewCompoundStatementASTNode(body, member_symbol->location);
  VectorAppend(&compiler->declaration_asts,
               member_symbol->type->info.function.body);
  if (!parser->syntax->parsing_template_declaration) {
    QueueInlineMemberFunctionDefinition(member_symbol);
  }
}

void SynthesizeExplicitlyDefaultedMemberFunctionBodies(TypeParser* parser,
                                                       Struct* str) {
  if (parser == NULL || str == NULL) {
    return;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    for (StructMember* candidate = member; candidate != NULL;
         candidate = candidate->overload_next) {
      Symbol* symbol = candidate->symbol;
      if (!candidate->is_member_function || symbol == NULL ||
          symbol->type == NULL || !TypeIsFunction(symbol->type) ||
          !symbol->type->info.function.is_defaulted ||
          !symbol->type->info.function.is_explicitly_defaulted ||
          symbol->type->info.function.body != NULL) {
        continue;
      }
      CXXSpecialMemberKind kind =
          symbol->type->info.function.cxx_special_member_kind;
      if (kind != kCXXSpecialMemberNone &&
          !symbol->type->info.function.is_user_provided) {
        symbol->type->info.function.is_trivial_special_member =
            !symbol->type->info.function.is_deleted &&
            CXXImplicitSpecialMemberIsTrivial(str, kind);
      }
      if (symbol->type->info.function.cxx_special_member_kind ==
          kCXXSpecialMemberDefaultConstructor) {
        bool has_dependent_member = false;
        for (size_t member_index = 0; member_index < str->members.length;
             member_index++) {
          StructMember* data_member = str->members.value.p[member_index];
          if (data_member != NULL && !data_member->is_member_function &&
              data_member->symbol != NULL &&
              !StorageIs(data_member->symbol->storage, STO(static)) &&
              TypeContainsTemplateParameter(data_member->symbol->type)) {
            has_dependent_member = true;
            break;
          }
        }
        if (has_dependent_member) {
          continue;
        }
      }
      if (CXXFunctionIsDefaultedPostfixOperator(symbol) &&
          StructContainsTemplateParameter(str)) {
        // The copy constructor and prefix operation are selected from the
        // concrete specialization. Leave the body absent so instantiation
        // performs P3668 deletion checks after substitution.
        TypeRecord* object_type =
            ValidateCXXDefaultedPostfixOperator(parser, symbol);
        TypeRecordDelete(object_type);
        continue;
      }
      SynthesizeDefaultedMemberFunctionBody(parser, symbol);
    }
  }
}

static Symbol* CXXSourceObjectParameter(TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func)) {
    return NULL;
  }
  size_t index = func->info.function.cxx_member_owner != NULL ? 1 : 0;
  if ((func->info.function.is_constructor ||
       func->info.function.is_destructor) &&
      func->info.function.cxx_member_owner != NULL &&
      StructHasVirtualBases(func->info.function.cxx_member_owner)) {
    index++;
  }
  return index < func->info.function.prototype.length
             ? func->info.function.prototype.value.p[index]
             : NULL;
}

static ASTNode* NewCXXSourceMemberReceiver(Symbol* source,
                                           StructMember* member,
                                           SourceLocation location) {
  if (source == NULL || member == NULL || member->symbol == NULL) {
    return NULL;
  }
  ASTNode* source_node = NewIdentifierASTNode(source, location);
  ASTNode* member_name =
      NewStringConstantASTNode(NewString(member->symbol->name.value), NULL,
                               location);
  return NewBinaryASTNode(AST_OP(dot), NULL, location, source_node, member_name);
}

static bool CXXFunctionIsAssignmentOperator(TypeRecord* func) {
  return func != NULL && TypeIsFunction(func) && func->info.function.symbol != NULL &&
         strcmp(func->info.function.symbol->name.value, "operator=") == 0;
}

static bool CXXFunctionNeedsMemberwiseCopy(TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func) ||
      func->info.function.cxx_member_owner == NULL ||
      func->info.function.is_destructor) {
    return false;
  }
  switch (func->info.function.cxx_special_member_kind) {
    case kCXXSpecialMemberCopyConstructor:
    case kCXXSpecialMemberMoveConstructor:
    case kCXXSpecialMemberCopyAssignment:
    case kCXXSpecialMemberMoveAssignment:
      return true;
    default:
      return false;
  }
}

static void AppendCXXAssignmentReturnThis(TypeRecord* func, Vector* body,
                                          SourceLocation location) {
  if (!CXXFunctionIsAssignmentOperator(func) || func->next == NULL ||
      TypeIsVoid(func->next) || func->info.function.prototype.length == 0) {
    return;
  }
  Symbol* this_symbol = func->info.function.prototype.value.p[0];
  ASTNode* this_node = NewIdentifierASTNode(this_symbol, location);
  TypeRecord* object_type =
      TypeIsPointer(this_symbol->type) ? this_symbol->type->next : NULL;
  ASTNode* object = NewUnaryASTNode(AST_OP(contents), object_type, location,
                                    this_node);
  VectorAppend(body, NewCombinedStatementASTNode(AST_OP(return), object, NULL,
                                                 location));
}

static bool CXXStructHasUserDeclaredConstructor(Struct* str) {
  if (str == NULL) {
    return false;
  }
  // Constructors of a union are not always indexed under the union's tag in
  // the member lookup table.  Inspect the actual member chains so aggregate
  // classification cannot overlook a converting constructor.
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* member = str->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      TypeRecord* func = member->symbol != NULL ? member->symbol->type : NULL;
      if (member->is_member_function && func != NULL &&
          func->info.function.is_constructor &&
          func->info.function.is_user_declared) {
        return true;
      }
    }
  }
  return false;
}

static bool CXXStructHasVirtualMemberFunction(Struct* str) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    TypeRecord* func = member != NULL && member->symbol != NULL
                           ? member->symbol->type
                           : NULL;
    if (member != NULL && member->is_member_function &&
        !member->is_using_declaration && func != NULL &&
        func->info.function.is_virtual) {
      return true;
    }
  }
  return false;
}

static bool CXXStructHasNonPublicDataMember(Struct* str) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    if (member->access != kAccessPublic) {
      return true;
    }
  }
  return false;
}

static bool CXXStructHasInheritedConstructor(Struct* str) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    TypeRecord* func = member != NULL && member->symbol != NULL
                           ? member->symbol->type
                           : NULL;
    if (member != NULL && member->is_using_declaration &&
        member->is_member_function && func != NULL && TypeIsFunction(func) &&
        func->info.function.is_constructor) {
      return true;
    }
  }
  for (size_t i = 0; i < str->member_using_declarations.length; i++) {
    CXXMemberUsingDeclaration* decl =
        str->member_using_declarations.value.p[i];
    if (decl == NULL || decl->base_type == NULL ||
        decl->member_name.value == NULL) {
      continue;
    }
    Symbol* origin = decl->base_type->template_origin;
    if (origin != NULL &&
        strcmp(decl->member_name.value, origin->name.value) == 0) {
      return true;
    }
    Struct* base = TypeIsStructOrUnion(decl->base_type)
                       ? decl->base_type->info.struct_info
                       : NULL;
    if (base != NULL && base->tag_name != NULL &&
        strcmp(decl->member_name.value, base->tag_name->value) == 0) {
      return true;
    }
  }
  return false;
}

void ComputeCXXAggregateStatus(Struct* str) {
  if (!CompilerIsCXX() || str == NULL) {
    return;
  }
  bool aggregate = !CXXStructHasUserDeclaredConstructor(str) &&
                   !CXXStructHasInheritedConstructor(str) &&
                   !CXXStructHasVirtualMemberFunction(str) &&
                   // A class that inherits virtual functions still "has virtual
                   // functions" and so is not an aggregate; virtual_members
                   // already includes slots copied from polymorphic bases.
                   str->virtual_members.length == 0 &&
                   !CXXStructHasNonPublicDataMember(str);
  for (size_t i = 0; aggregate && i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->access != kAccessPublic) {
      aggregate = false;
    }
  }
  if (aggregate && str->virtual_bases.length > 0) {
    aggregate = false;
  }
  str->is_aggregate = aggregate;
}

static bool StructHasDeclaredCXXDestructor(Struct* str) {
  if (!CompilerIsCXX() || str == NULL || str->tag_name == NULL) {
    return false;
  }
  if (CXXStructHasPendingSpecialMember(str, kCXXSpecialMemberDestructor)) {
    return true;
  }
  String destructor_name;
  StringInit(&destructor_name, "~");
  StringAppendString(&destructor_name, str->tag_name);
  StructMember* destructor = FindStructMember(str, &destructor_name);
  StringDestruct(&destructor_name);
  return destructor != NULL && destructor->is_member_function &&
         destructor->symbol != NULL && destructor->symbol->type != NULL &&
         destructor->symbol->type->info.function.is_destructor;
}

static bool CXXTypeHasNonTrivialDestructor(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeHasNonTrivialDestructor(type->next);
  }
  if (TypeIsStructOrUnion(type) &&
      CXXStructHasPendingSpecialMember(type->info.struct_info,
                                       kCXXSpecialMemberDestructor)) {
    return (type->info.struct_info->pending_special_members.trivial &
            CXXSpecialMemberBit(kCXXSpecialMemberDestructor)) == 0;
  }
  StructMember* destructor = FindCXXDestructorForObjectType(type);
  return destructor != NULL && destructor->symbol != NULL &&
         destructor->symbol->type != NULL &&
         !destructor->symbol->type->info.function.is_trivial_special_member;
}

static bool StructNeedsImplicitCXXDestructor(Struct* str) {
  if (!CompilerIsCXX() || str == NULL || str->is_union) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    if (CXXTypeHasNonTrivialDestructor(member->symbol->type)) {
      return true;
    }
  }
  // A base (or virtual base) class with a non-trivial destructor also requires
  // this class to have a destructor, so the base subobject gets destroyed.
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && base->type != NULL &&
        CXXTypeHasNonTrivialDestructor(base->type)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base != NULL && base->type != NULL &&
        CXXTypeHasNonTrivialDestructor(base->type)) {
      return true;
    }
  }
  return false;
}

void AddImplicitCXXDestructorIfNeeded(TypeParser* parser, Struct* str,
                                             Symbol* tag) {
  if (!CompilerIsCXX() || parser == NULL || str == NULL || tag == NULL ||
      str->tag_name == NULL || !tag->flags.is_defined ||
      StructHasDeclaredCXXDestructor(str) ||
      !StructNeedsImplicitCXXDestructor(str)) {
    return;
  }
  // While parsing a template *declaration* the primary's implicit special
  // members are intentionally deferred to instantiation time (see the matching
  // guard in AddImplicitCXXSpecialMembers).  Injecting a destructor into the
  // primary here would be cloned into every specialization and then collide
  // with the destructor the instantiation-time AddImplicitCXXSpecialMembers
  // synthesizes, leaving the class with two destructors.
  if (parser->syntax != NULL &&
      parser->syntax->parsing_template_declaration) {
    return;
  }

  SourceLocation location = tag->location;
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_destructor = true;
  func->info.function.is_constexpr = true;
  func->info.function.is_inline = true;
  func->info.function.definition = true;
  TypeRecordChain(func, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  TypeRecordAddCXXThisParameter(func, str, location);

  String destructor_name;
  StringInit(&destructor_name, "~");
  StringAppendString(&destructor_name, str->tag_name);
  Symbol* symbol = NewSymbol(destructor_name.value, func, STO(implicit));
  StringDestruct(&destructor_name);
  symbol->flags.invented = true;
  symbol->flags.is_defined = true;
  symbol->flags.is_inline_defn = true;
  if (!StorageIs(symbol->storage, STO(static))) {
    symbol->flags.is_weak = true;
  }
  symbol->location = location;
  symbol->value.func_defn = symbol;
  func->info.function.symbol = symbol;

  StructMember* member = NewStructMember(symbol);
  member->is_member_function = true;
  member->access = str->is_class ? kAccessPublic : kAccessPublic;
  AddStructMember(parser, str, member);

  Vector* body = NewVector();
  AppendCXXMemberDestructorCalls(func, body, location);
  AppendCXXBaseDestructorCalls(parser->syntax, func, body, location);
  func->info.function.body = NewCompoundStatementASTNode(body, location);
  VectorAppend(&compiler->declaration_asts, func->info.function.body);
  if (!parser->syntax->parsing_template_declaration) {
    QueueInlineMemberFunctionDefinition(symbol);
  }
}

static TypeRecord* NewCXXClassTypeForStruct(Struct* str, Qualifiers quals) {
  TypeRecord* type = NewTypeRecordWithSize(str->is_union ? kTypeUnion
                                                         : kTypeStruct,
                                           quals);
  TypeRecordSetStructInfo(type, str);
  TypeRecordCalculateSize(type);
  return type;
}

// Implicit members of a concrete class share canonical parameter and return
// types instead of allocating records for each member.
static TypeRecord* InternCXXSyntheticType(TypeRecord* type) {
  if (!TypeRecordCanIntern(type)) {
    return type;
  }
  TypeRecord* canonical = TypeRecordIntern(type);
  if (canonical != type) {
    TypeRecordDelete(type);
  }
  return canonical;
}

static TypeRecord* NewCXXClassReferenceType(Struct* str, bool is_const,
                                            bool rvalue) {
  TypeRecord* ref = NewReferenceTypeRecord(kQualPlain, rvalue);
  TypeRecordChain(ref, NewCXXClassTypeForStruct(str,
                                                is_const ? kQualConst
                                                         : kQualPlain));
  TypeRecordCalculateSize(ref);
  return InternCXXSyntheticType(ref);
}

static Symbol* NewCXXSyntheticFormal(const char* name, TypeRecord* type,
                                     SourceLocation location) {
  Symbol* formal = NewSymbol(name, type, STO(implicit));
  formal->flags.is_argument = true;
  formal->flags.invented = true;
  formal->flags.is_defined = true;
  formal->location = location;
  return formal;
}

static void AppendCXXSyntheticFormal(TypeRecord* func, Symbol* formal) {
  formal->value.arg_number = (int32_t)func->info.function.prototype.length;
  VectorAppend(&func->info.function.prototype, formal);
}

// The index of constructor `func`'s first parameter after `this` and the
// complete-object flag.
static size_t CXXConstructorFirstExplicitFormal(TypeRecord* func) {
  Vector* prototype = &func->info.function.prototype;
  if (prototype->length > 1) {
    Symbol* flag = prototype->value.p[1];
    if (flag != NULL && flag->flags.invented &&
        StringEqual(&flag->name, "__complete_object")) {
      return 2;
    }
  }
  return 1;
}

Symbol* NewCXXInheritingConstructor(Struct* owner, Symbol* base_constructor,
                                    SourceLocation location) {
  if (owner == NULL || owner->tag_name == NULL || base_constructor == NULL ||
      base_constructor->flags.is_template || base_constructor->type == NULL ||
      !TypeIsFunction(base_constructor->type)) {
    return NULL;
  }
  FunctionInfo* base_info = &base_constructor->type->info.function;
  if (!base_info->is_constructor || base_info->varargs ||
      base_info->cxx_member_owner == NULL ||
      base_info->has_explicit_object_parameter) {
    return NULL;
  }
  TypeRecord* func = NewFunctionTypeRecord();
  FunctionInfo* info = &func->info.function;
  info->is_constructor = true;
  info->is_inline = true;
  info->is_constexpr = base_info->is_constexpr;
  info->is_explicit = base_info->is_explicit;
  info->is_deleted = base_info->is_deleted;
  info->is_noexcept = base_info->is_noexcept;
  info->has_exception_specifier = base_info->has_exception_specifier;
  TypeRecordChain(func, InternCXXSyntheticType(
                            NewTypeRecordWithSize(kTypeVoid, kQualPlain)));
  bool callable_without_arguments = true;
  for (size_t i = CXXConstructorFirstExplicitFormal(base_constructor->type);
       i < base_info->prototype.length; i++) {
    Symbol* formal = base_info->prototype.value.p[i];
    if (SymbolExtraOf(formal)->default_argument == NULL) {
      callable_without_arguments = false;
    }
    AppendCXXSyntheticFormal(func, SymbolClone(formal));
  }
  // An inherited default constructor stands in for the implicit default
  // constructor of a class that declares none, which is not user-provided:
  // value-initialization zero-fills the object before running it.
  if (!callable_without_arguments) {
    info->is_user_declared = base_info->is_user_declared;
    info->is_user_provided = base_info->is_user_provided;
  }
  TypeRecordAddCXXThisParameter(func, owner, location);
  FunctionMutableExtra(info)->inherited_constructor = base_constructor;

  Symbol* symbol = NewSymbol(owner->tag_name->value, func, STO(implicit));
  symbol->location = location;
  symbol->namespace_ =
      owner->tag_symbol != NULL ? owner->tag_symbol->namespace_ : NULL;
  info->symbol = symbol;
  if (!info->is_deleted) {
    symbol->value.func_defn = symbol;
  }
  return symbol;
}

void SynthesizeInheritingConstructorBody(TypeParser* parser, Symbol* symbol) {
  if (parser == NULL || symbol == NULL || symbol->type == NULL ||
      !TypeIsFunction(symbol->type)) {
    return;
  }
  TypeRecord* func = symbol->type;
  Symbol* inherited =
      FunctionExtraOf(&func->info.function)->inherited_constructor;
  if (inherited == NULL || inherited->type == NULL ||
      func->info.function.cxx_member_owner == NULL ||
      func->info.function.is_deleted || func->info.function.body != NULL) {
    return;
  }
  Syntax* syntax = parser->syntax;
  SourceLocation location = symbol->location;
  symbol->flags.is_defined = true;
  symbol->flags.is_inline_defn = true;
  symbol->flags.is_weak = true;
  symbol->value.func_defn = symbol;
  func->info.function.definition = true;

  // Each parameter is forwarded as `static_cast<T&&>(param)`.
  Vector* actuals = NewVector();
  for (size_t i = CXXConstructorFirstExplicitFormal(func);
       i < func->info.function.prototype.length; i++) {
    Symbol* formal = func->info.function.prototype.value.p[i];
    VectorAppend(actuals, CXXMoveMemberwiseSource(
                              NewIdentifierASTNode(formal, location),
                              formal->type, location));
  }
  Vector* body = NewVector();
  SyntaxInsertCXXInheritingConstructorPreamble(
      syntax, func, inherited->type->info.function.cxx_member_owner, actuals,
      body, location);
  func->info.function.body = NewCompoundStatementASTNode(body, location);
  VectorAppend(&compiler->declaration_asts, func->info.function.body);
  if (!syntax->parsing_template_declaration) {
    QueueInlineMemberFunctionDefinition(symbol);
  }
}

static bool CXXStructHasAnyConstructor(Struct* str) {
  if (str == NULL || str->tag_name == NULL) {
    return false;
  }
  StructMember* first = FindStructMember(str, str->tag_name);
  for (StructMember* member = first; member != NULL;
       member = member->overload_next) {
    if (member->is_member_function && member->symbol != NULL &&
        member->symbol->type != NULL &&
        member->symbol->type->info.function.is_constructor) {
      return true;
    }
  }
  return false;
}

static bool CXXStructHasSpecialMemberKind(Struct* str,
                                          CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  if (CXXStructHasPendingSpecialMember(str, kind)) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    for (StructMember* overload = member; overload != NULL;
         overload = overload->overload_next) {
      TypeRecord* func = overload != NULL && overload->symbol != NULL
                             ? overload->symbol->type
                             : NULL;
      if (overload != NULL && overload->is_member_function && func != NULL &&
          func->info.function.cxx_special_member_kind == kind) {
        return true;
      }
    }
  }
  return false;
}

static bool CXXStructHasUserDeclaredSpecialMemberKind(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    for (StructMember* overload = member; overload != NULL;
         overload = overload->overload_next) {
      TypeRecord* func = overload != NULL && overload->symbol != NULL
                             ? overload->symbol->type
                             : NULL;
      if (overload != NULL && overload->is_member_function && func != NULL &&
          func->info.function.cxx_special_member_kind == kind &&
          func->info.function.is_user_declared) {
        return true;
      }
    }
  }
  return false;
}

static bool CXXStructHasUserDeclaredDestructor(Struct* str) {
  return CXXStructHasUserDeclaredSpecialMemberKind(
      str, kCXXSpecialMemberDestructor);
}

static bool CXXStructHasUserDeclaredCopyOrMove(Struct* str) {
  return CXXStructHasUserDeclaredSpecialMemberKind(
             str, kCXXSpecialMemberCopyConstructor) ||
         CXXStructHasUserDeclaredSpecialMemberKind(
             str, kCXXSpecialMemberMoveConstructor) ||
         CXXStructHasUserDeclaredSpecialMemberKind(
             str, kCXXSpecialMemberCopyAssignment) ||
         CXXStructHasUserDeclaredSpecialMemberKind(
             str, kCXXSpecialMemberMoveAssignment);
}

static bool CXXStructHasUnassignableMember(Struct* str) {
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    if (TypeIsReference(type) || TypeIsConst(type)) {
      return true;
    }
  }
  return false;
}

static bool CXXStructHasDeletedSpecialMemberKind(Struct* str,
                                                 CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  if (CXXStructHasPendingSpecialMember(str, kind)) {
    return (str->pending_special_members.deleted & CXXSpecialMemberBit(kind)) !=
           0;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    for (StructMember* overload = member; overload != NULL;
         overload = overload->overload_next) {
      TypeRecord* func = overload != NULL && overload->symbol != NULL
                             ? overload->symbol->type
                             : NULL;
      if (overload != NULL && overload->is_member_function && func != NULL &&
          func->info.function.cxx_special_member_kind == kind &&
          func->info.function.is_deleted) {
        return true;
      }
    }
  }
  return false;
}

// True if `type` (or its array element type) is a class whose declared
// constructors all need arguments, so it has no default constructor
// ([class.default.ctor]/2).  Constructor templates and C variadic constructors
// count as callable without arguments.
static bool CXXTypeLacksDefaultConstructor(TypeRecord* type) {
  while (TypeIsArray(type)) {
    type = type->next;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  size_t implicit_parameters = StructHasVirtualBases(str) ? 2 : 1;
  bool any_constructor = false;
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* overload = str->members.value.p[i]; overload != NULL;
         overload = overload->overload_next) {
      TypeRecord* func =
          overload->symbol != NULL ? overload->symbol->type : NULL;
      if (!overload->is_member_function || func == NULL ||
          !TypeIsFunction(func) || !func->info.function.is_constructor) {
        continue;
      }
      any_constructor = true;
      FunctionInfo* info = &func->info.function;
      if (info->varargs || info->unknown_args ||
          FunctionExtraOf(info)->template_parameter_count > 0 ||
          info->prototype.length < implicit_parameters) {
        return false;
      }
      bool callable_without_arguments = true;
      for (size_t j = implicit_parameters; j < info->prototype.length; j++) {
        Symbol* parameter = info->prototype.value.p[j];
        if (parameter == NULL ||
            SymbolExtraOf(parameter)->default_argument == NULL) {
          callable_without_arguments = false;
          break;
        }
      }
      if (callable_without_arguments) {
        return false;
      }
    }
  }
  return any_constructor;
}

// [special]/7, CWG 257: the virtual bases of an abstract class are not
// potentially constructed subobjects, so they cannot make its constructors
// deleted or potentially-throwing.  Assignment and destruction still use them.
static bool CXXSpecialMemberConsidersVirtualBases(Struct* str,
                                                  CXXSpecialMemberKind kind) {
  bool constructor = kind == kCXXSpecialMemberDefaultConstructor ||
                     kind == kCXXSpecialMemberCopyConstructor ||
                     kind == kCXXSpecialMemberMoveConstructor;
  return !constructor || !CXXStructHasPureVirtualMember(str);
}

// True if a direct or (unless `str` is abstract) virtual base of `str`, or a
// non-variant data member without a default member initializer, has a class
// type with no default constructor, so the implicit default constructor of
// `str` is deleted.
static bool CXXStructHasSubobjectWithoutDefaultConstructor(Struct* str) {
  if (str == NULL || str->is_union) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !base->is_virtual &&
        CXXTypeLacksDefaultConstructor(base->type)) {
      return true;
    }
  }
  size_t virtual_bases = CXXSpecialMemberConsidersVirtualBases(
                             str, kCXXSpecialMemberDefaultConstructor)
                             ? str->virtual_bases.length
                             : 0;
  for (size_t i = 0; i < virtual_bases; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base != NULL && CXXTypeLacksDefaultConstructor(base->type)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member) ||
        member->default_initializer != NULL) {
      continue;
    }
    if (CXXTypeLacksDefaultConstructor(member->symbol->type)) {
      return true;
    }
  }
  return false;
}

static bool CXXStructHasDeletedBaseSpecialMemberKind(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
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
    if (base_struct == str) {
      continue;
    }
    if (CXXStructHasDeletedSpecialMemberKind(base_struct, kind) ||
        CXXStructHasDeletedBaseSpecialMemberKind(base_struct, kind)) {
      return true;
    }
  }
  size_t virtual_bases = CXXSpecialMemberConsidersVirtualBases(str, kind)
                             ? str->virtual_bases.length
                             : 0;
  for (size_t i = 0; i < virtual_bases; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    if (base_struct == str) {
      continue;
    }
    if (CXXStructHasDeletedSpecialMemberKind(base_struct, kind) ||
        CXXStructHasDeletedBaseSpecialMemberKind(base_struct, kind)) {
      return true;
    }
  }
  return false;
}

static bool CXXStructHasDeletedMemberSpecialMemberKindImpl(
    Struct* str, CXXSpecialMemberKind kind, Vector* active) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  for (size_t i = 0; active != NULL && i < active->length; i++) {
    if (active->value.p[i] == str) {
      return false;
    }
  }
  if (active != NULL) {
    VectorAppend(active, str);
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    // A member with a default member initializer never uses its own default
    // constructor ([class.default.ctor]/2).
    if (kind == kCXXSpecialMemberDefaultConstructor &&
        member->default_initializer != NULL) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    // An implicit special member operates on every array element. Check
    // deletion before synthesizing calls to the element's operations.
    while (type != NULL && TypeIsFixedArray(type)) {
      type = type->next;
    }
    if (type == NULL || !TypeIsStructOrUnion(type) ||
        type->info.struct_info == NULL) {
      continue;
    }
    Struct* member_struct = type->info.struct_info;
    // A user-provided (or already finalized implicit) operation controls
    // whether this subobject can be copied/moved.  Do not look through a
    // non-deleted operation into implementation-detail members such as
    // variant's union storage, whose own implicit copy operation is deleted
    // but is handled by variant's explicit copy constructor.
    if (CXXStructHasSpecialMemberKind(member_struct, kind)) {
      if (CXXStructHasDeletedSpecialMemberKind(member_struct, kind)) {
        if (active != NULL) {
          active->length--;
        }
        return true;
      }
      continue;
    }
    if (CXXStructHasDeletedBaseSpecialMemberKind(member_struct, kind) ||
        CXXStructHasDeletedMemberSpecialMemberKindImpl(member_struct, kind,
                                                       active)) {
      if (active != NULL) {
        active->length--;
      }
      return true;
    }
  }
  if (active != NULL) {
    active->length--;
  }
  return false;
}

static bool CXXStructHasDeletedMemberSpecialMemberKind(
    Struct* str, CXXSpecialMemberKind kind) {
  Vector active;
  VectorInit(&active);
  bool result =
      CXXStructHasDeletedMemberSpecialMemberKindImpl(str, kind, &active);
  VectorDestruct(&active);
  return result;
}

// True if `accessor` is directly granted friendship by `owner`.  Friendship is
// neither inherited nor transitive, so a direct membership test on the friend
// list is sufficient for the subobject-accessibility checks below.
static bool CXXStructIsFriendOf(Struct* owner, Struct* accessor) {
  if (owner == NULL || accessor == NULL) {
    return false;
  }
  for (size_t i = 0; i < owner->friend_classes.length; i++) {
    if (owner->friend_classes.value.p[i] == accessor) {
      return true;
    }
  }
  return false;
}

// True if `accessor`'s defaulted special member may name the special member of
// `kind` on a subobject of type `subobj`.  A defaulted copy/move operation is
// defined as deleted when a potentially-constructed subobject's corresponding
// operation is inaccessible from the defaulted operation
// ([class.copy.ctor]/11, [class.copy.assign]/7).  For a base subobject
// `accessor` is a derived class, so a `protected` operation is accessible; for
// a member subobject only `public` (or friend) access works.  A subobject that
// declares no special member of `kind` has an implicit `public` one, so it is
// always accessible on that axis (its deleted-ness is handled separately).
static bool CXXSubobjectSpecialMemberAccessible(Struct* subobj,
                                                CXXSpecialMemberKind kind,
                                                Struct* accessor,
                                                bool subobj_is_base) {
  if (subobj == NULL || kind == kCXXSpecialMemberNone) {
    return true;
  }
  bool is_friend = accessor != NULL && CXXStructIsFriendOf(subobj, accessor);
  bool found_any = false;
  for (size_t i = 0; i < subobj->members.length; i++) {
    StructMember* member = subobj->members.value.p[i];
    for (StructMember* overload = member; overload != NULL;
         overload = overload->overload_next) {
      if (!overload->is_member_function || overload->symbol == NULL ||
          overload->symbol->type == NULL ||
          overload->symbol->type->info.function.cxx_special_member_kind !=
              kind) {
        continue;
      }
      found_any = true;
      CXXAccess access = overload->access;
      bool accessible;
      if (is_friend || access == kAccessPublic) {
        accessible = true;
      } else if (access == kAccessProtected) {
        accessible = subobj_is_base;
      } else {
        accessible = false;
      }
      if (accessible) {
        return true;
      }
    }
  }
  return !found_any;
}

// True if any direct or virtual base's special member of `kind` is inaccessible
// from `str` (so `str`'s defaulted operation of that kind is deleted).
static bool CXXStructHasInaccessibleBaseSpecialMemberKind(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (!CXXSubobjectSpecialMemberAccessible(base->type->info.struct_info, kind,
                                             str, /*subobj_is_base=*/true)) {
      return true;
    }
  }
  size_t virtual_bases = CXXSpecialMemberConsidersVirtualBases(str, kind)
                             ? str->virtual_bases.length
                             : 0;
  for (size_t i = 0; i < virtual_bases; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (!CXXSubobjectSpecialMemberAccessible(base->type->info.struct_info, kind,
                                             str, /*subobj_is_base=*/true)) {
      return true;
    }
  }
  return false;
}

// True if any non-static data member's special member of `kind` is inaccessible
// from `str` (so `str`'s defaulted operation of that kind is deleted).
static bool CXXStructHasInaccessibleMemberSpecialMemberKind(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    while (type != NULL && TypeIsFixedArray(type)) {
      type = type->next;
    }
    if (type == NULL || !TypeIsStructOrUnion(type) ||
        type->info.struct_info == NULL) {
      continue;
    }
    if (!CXXSubobjectSpecialMemberAccessible(type->info.struct_info, kind, str,
                                             /*subobj_is_base=*/false)) {
      return true;
    }
  }
  return false;
}

// A subobject participates in the enclosing class's defaulted move
// constructor / move assignment by move-constructing / move-assigning that
// subobject.  Overload resolution selects the subobject type's move operation
// when one is declared; otherwise the corresponding copy operation is selected
// (a `const&` copy operation binds an rvalue).  The enclosing defaulted move
// operation is defined as deleted when the selected operation is deleted
// ([class.copy.ctor]/11, [class.copy.assign]/7).  The dedicated "deleted move
// operation" checks alone miss the common case where a type has *no* move
// operation and its copy operation is deleted (e.g. a member with a
// user-declared move constructor has an implicitly deleted copy assignment and
// no move assignment at all).
static bool CXXStructSelectedMoveSpecialMemberIsDeleted(Struct* member_struct,
                                                        bool assignment) {
  if (member_struct == NULL) {
    return false;
  }
  CXXSpecialMemberKind move_kind = assignment
                                       ? kCXXSpecialMemberMoveAssignment
                                       : kCXXSpecialMemberMoveConstructor;
  CXXSpecialMemberKind copy_kind = assignment
                                       ? kCXXSpecialMemberCopyAssignment
                                       : kCXXSpecialMemberCopyConstructor;
  CXXSpecialMemberKind selected =
      CXXStructHasSpecialMemberKind(member_struct, move_kind) ? move_kind
                                                              : copy_kind;
  return CXXStructHasDeletedSpecialMemberKind(member_struct, selected) ||
         CXXStructHasDeletedBaseSpecialMemberKind(member_struct, selected);
}

static bool CXXStructMoveSpecialMemberDeletedByMembers(Struct* str,
                                                       bool assignment) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    while (type != NULL && TypeIsFixedArray(type)) {
      type = type->next;
    }
    if (type == NULL || !TypeIsStructOrUnion(type) ||
        type->info.struct_info == NULL) {
      continue;
    }
    if (CXXStructSelectedMoveSpecialMemberIsDeleted(type->info.struct_info,
                                                    assignment)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (CXXStructSelectedMoveSpecialMemberIsDeleted(base->type->info.struct_info,
                                                    assignment)) {
      return true;
    }
  }
  return false;
}

// The move-analogue of CXXStructHasInaccessible{Base,Member}SpecialMemberKind:
// a defaulted move operation is deleted when the *selected* subobject operation
// (its own move, or the copy operation that binds an rvalue when no move
// exists) is inaccessible from `str`.
static bool CXXStructMoveSpecialMemberInaccessible(Struct* str,
                                                   bool assignment) {
  if (str == NULL) {
    return false;
  }
  CXXSpecialMemberKind move_kind = assignment ? kCXXSpecialMemberMoveAssignment
                                              : kCXXSpecialMemberMoveConstructor;
  CXXSpecialMemberKind copy_kind = assignment ? kCXXSpecialMemberCopyAssignment
                                              : kCXXSpecialMemberCopyConstructor;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    while (type != NULL && TypeIsFixedArray(type)) {
      type = type->next;
    }
    if (type == NULL || !TypeIsStructOrUnion(type) ||
        type->info.struct_info == NULL) {
      continue;
    }
    Struct* sub = type->info.struct_info;
    CXXSpecialMemberKind selected =
        CXXStructHasSpecialMemberKind(sub, move_kind) ? move_kind : copy_kind;
    if (!CXXSubobjectSpecialMemberAccessible(sub, selected, str,
                                             /*subobj_is_base=*/false)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* sub = base->type->info.struct_info;
    CXXSpecialMemberKind selected =
        CXXStructHasSpecialMemberKind(sub, move_kind) ? move_kind : copy_kind;
    if (!CXXSubobjectSpecialMemberAccessible(sub, selected, str,
                                             /*subobj_is_base=*/true)) {
      return true;
    }
  }
  return false;
}

static TypeRecord* CXXFindSpecialMemberFunction(Struct* str,
                                                CXXSpecialMemberKind kind);

bool CXXFunctionIsUserProvided(const FunctionInfo* info) {
  return info->is_user_provided ||
         (info->is_user_declared && !info->is_defaulted && !info->is_deleted);
}

// What queries read from a class's special member of one kind.
typedef struct {
  bool found;
  bool is_user_declared;
  bool is_user_provided;
  bool is_defaulted;
  bool is_deleted;
  bool is_noexcept;
  bool is_trivial;
} CXXSpecialMemberInfo;

static CXXSpecialMemberInfo CXXFindSpecialMember(Struct* str,
                                                 CXXSpecialMemberKind kind) {
  CXXSpecialMemberInfo info = {0};
  if (CXXStructHasPendingSpecialMember(str, kind)) {
    const CXXPendingSpecialMembers* pending = &str->pending_special_members;
    uint8_t bit = CXXSpecialMemberBit(kind);
    info.found = true;
    info.is_defaulted = true;
    info.is_deleted = (pending->deleted & bit) != 0;
    info.is_noexcept = (pending->noexcept_ & bit) != 0;
    info.is_trivial = (pending->trivial & bit) != 0;
    return info;
  }
  TypeRecord* func = CXXFindSpecialMemberFunction(str, kind);
  if (func != NULL) {
    info.found = true;
    info.is_user_declared = func->info.function.is_user_declared;
    info.is_user_provided = CXXFunctionIsUserProvided(&func->info.function);
    info.is_defaulted = func->info.function.is_defaulted;
    info.is_deleted = func->info.function.is_deleted;
    info.is_noexcept = func->info.function.is_noexcept;
    info.is_trivial = func->info.function.is_trivial_special_member;
  }
  return info;
}

// A class without a move operation copies instead.
static CXXSpecialMemberInfo CXXFindSpecialMemberOrCopy(
    Struct* str, CXXSpecialMemberKind kind) {
  CXXSpecialMemberInfo info = CXXFindSpecialMember(str, kind);
  if (!info.found && kind == kCXXSpecialMemberMoveConstructor) {
    return CXXFindSpecialMember(str, kCXXSpecialMemberCopyConstructor);
  }
  if (!info.found && kind == kCXXSpecialMemberMoveAssignment) {
    return CXXFindSpecialMember(str, kCXXSpecialMemberCopyAssignment);
  }
  return info;
}

// [dcl.fct.def.default]: user-provided means user-declared and not explicitly
// defaulted or deleted on its first declaration.  `T();` qualifies even when
// the body is defined out of line.
static bool CXXClassHasUserProvidedDefaultConstructor(TypeRecord* type) {
  while (type != NULL && TypeIsFixedArray(type)) {
    type = type->next;
  }
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return false;
  }
  CXXSpecialMemberInfo ctor = CXXFindSpecialMember(
      type->info.struct_info, kCXXSpecialMemberDefaultConstructor);
  return ctor.found && ctor.is_user_declared && !ctor.is_defaulted &&
         !ctor.is_deleted;
}

static bool CXXTypeNeedsDefaultInitializer(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeNeedsDefaultInitializer(type->next);
  }
  if (TypeIsReference(type)) {
    return true;
  }
  if (!TypeIsConst(type)) {
    return false;
  }
  // [class.default.ctor]: a const member with no initializer deletes the
  // default constructor unless that member's class has a user-provided
  // default constructor (`const Randen impl_;` with `Randen();`).
  return !CXXClassHasUserProvidedDefaultConstructor(type);
}

static bool CXXStructHasMemberWithoutDefaultInitialization(Struct* str) {
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member) || member->default_initializer != NULL) {
      continue;
    }
    if (CXXTypeNeedsDefaultInitializer(member->symbol->type)) {
      return true;
    }
  }
  return false;
}

static bool CXXUnionAllVariantMembersAreConst(Struct* str) {
  if (str == NULL || !str->is_union) {
    return false;
  }
  bool has_variant_member = false;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    has_variant_member = true;
    TypeRecord* type = member->symbol->type;
    while (type != NULL && TypeIsFixedArray(type)) {
      type = type->next;
    }
    if (type == NULL || !TypeIsConst(type)) {
      return false;
    }
  }
  return has_variant_member;
}

static void AddCXXSyntheticMemberFunction(TypeParser* parser, Struct* str,
                                          Symbol* symbol) {
  StructMember* member = NewStructMember(symbol);
  member->is_member_function = true;
  member->access = kAccessPublic;
  StructMember* existing = MapFindPointerKey(&str->symbol_table,
                                             &symbol->name);
  if (existing != NULL) {
    AppendStructMemberOverload(parser, str, existing, member);
  } else {
    AddStructMember(parser, str, member);
  }
  // Keep the declaration available for overload resolution and type traits,
  // but synthesize its body only when an expression odr-uses it.  Eagerly
  // defining every implicit member emits copy/move functions for every class
  // mentioned by a header, including hundreds of type-trait helper classes.
  // A virtual table references its destructor without an expression use, so a
  // concrete polymorphic class still needs that one member immediately.
  bool dependent_owner =
      StructContainsTemplateParameter(str) ||
      (str->lexical_parent != NULL &&
       (str->lexical_parent->is_template ||
        StructContainsTemplateParameter(str->lexical_parent)));
  if (!dependent_owner && str->virtual_members.length > 0 &&
      symbol->type->info.function.cxx_special_member_kind ==
          kCXXSpecialMemberDestructor) {
    SynthesizeDefaultedMemberFunctionBody(parser, symbol);
  }
}

static bool CXXStructHasMemberFunctionNamed(Struct* str, const char* name,
                                            bool defaulted_only) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* m = str->members.value.p[i]; m != NULL;
         m = m->overload_next) {
      if (!m->is_member_function || m->symbol == NULL ||
          m->symbol->type == NULL ||
          strcmp(m->symbol->name.value, name) != 0) {
        continue;
      }
      if (!defaulted_only || m->symbol->type->info.function.is_defaulted) {
        return true;
      }
    }
  }
  return false;
}

static void AddImplicitCXXEqualityOperator(TypeParser* parser, Struct* str,
                                           Symbol* tag) {
  if (!CompilerIsCXX() || str == NULL || tag == NULL ||
      !CXXStructHasMemberFunctionNamed(str, "operator<=>", true) ||
      CXXStructHasMemberFunctionNamed(str, "operator==", false)) {
    return;
  }
  SourceLocation location = tag->location;
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_constexpr = true;
  func->info.function.is_inline = true;
  func->info.function.is_defaulted = true;
  func->info.function.is_implicitly_declared = true;
  func->info.function.is_const_member = true;
  func->info.function.is_constexpr_eligible = true;
  func->info.function.is_noexcept_eligible = true;
  TypeRecordChain(func, InternCXXSyntheticType(
                            NewTypeRecordWithSize(kTypeBool, kQualPlain)));
  TypeRecordAddCXXThisParameter(func, str, location);
  AppendCXXSyntheticFormal(
      func, NewCXXSyntheticFormal(
                "__other", NewCXXClassReferenceType(str, true, false),
                location));

  Symbol* symbol = NewSymbol("operator==", func, STO(implicit));
  symbol->flags.invented = true;
  symbol->location = location;
  symbol->namespace_ = tag->namespace_;
  func->info.function.symbol = symbol;
  symbol->flags.is_defined = true;
  symbol->flags.is_inline_defn = true;
  if (!StorageIs(symbol->storage, STO(static))) {
    symbol->flags.is_weak = true;
  }
  symbol->value.func_defn = symbol;
  AddCXXSyntheticMemberFunction(parser, str, symbol);
}

static TypeRecord* CXXFindSpecialMemberFunction(Struct* str,
                                                CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return NULL;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* member = str->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      TypeRecord* func =
          member->is_member_function && member->symbol != NULL
              ? member->symbol->type
              : NULL;
      if (func != NULL && TypeIsFunction(func) &&
          func->info.function.cxx_special_member_kind == kind) {
        return func;
      }
    }
  }
  return NULL;
}

static bool CXXTypeSpecialMemberIsNoexcept(TypeRecord* type,
                                          CXXSpecialMemberKind kind) {
  if (type == NULL) {
    return true;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeSpecialMemberIsNoexcept(type->next, kind);
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return true;
  }
  CXXSpecialMemberInfo func =
      CXXFindSpecialMemberOrCopy(type->info.struct_info, kind);
  return func.found && !func.is_deleted && func.is_noexcept;
}

static bool CXXImplicitSpecialMemberIsNoexcept(Struct* str,
                                              CXXSpecialMemberKind kind) {
  if (str == NULL) {
    return false;
  }
  if (str->is_union && CompilerCXXAtLeast(kLanguageStandardCXX26) &&
      kind == kCXXSpecialMemberDestructor) {
    return true;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        !CXXTypeSpecialMemberIsNoexcept(base->type, kind)) {
      return false;
    }
  }
  size_t virtual_bases = CXXSpecialMemberConsidersVirtualBases(str, kind)
                             ? str->virtual_bases.length
                             : 0;
  for (size_t i = 0; i < virtual_bases; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base != NULL &&
        !CXXTypeSpecialMemberIsNoexcept(base->type, kind)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    if (str->is_union && CompilerCXXAtLeast(kLanguageStandardCXX26) &&
        kind == kCXXSpecialMemberDefaultConstructor &&
        member->default_initializer == NULL) {
      continue;
    }
    if (!CXXTypeSpecialMemberIsNoexcept(member->symbol->type, kind)) {
      return false;
    }
  }
  return true;
}

static bool CXXImplicitSpecialMemberIsTrivial(Struct* str,
                                              CXXSpecialMemberKind kind);

bool CXXTypeSpecialMemberIsTrivial(TypeRecord* type,
                                   CXXSpecialMemberKind kind) {
  if (type == NULL) {
    return true;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeSpecialMemberIsTrivial(type->next, kind);
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return true;
  }
  CXXSpecialMemberInfo func =
      CXXFindSpecialMemberOrCopy(type->info.struct_info, kind);
  if (!func.found) {
    // Unnamed / invented class types skip special-member synthesis, so there
    // is no function to consult.  A struct of trivial members (e.g. the
    // anonymous `struct { void*; size_t; }` inside Abseil's TypeErasedState)
    // is still trivially copyable and assignable.
    return CXXImplicitSpecialMemberIsTrivial(type->info.struct_info, kind);
  }
  return !func.is_deleted && func.is_trivial;
}

bool CXXArrayNewNeedsCookie(TypeRecord* element_type) {
  return !CXXTypeSpecialMemberIsTrivial(element_type,
                                        kCXXSpecialMemberDestructor);
}

bool CXXTypeSpecialMemberIsDeleted(TypeRecord* type,
                                   CXXSpecialMemberKind kind) {
  if (type == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeSpecialMemberIsDeleted(type->next, kind);
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  CXXSpecialMemberInfo func =
      CXXFindSpecialMemberOrCopy(type->info.struct_info, kind);
  return (func.found && func.is_deleted) ||
         (type->info.struct_info->is_union &&
          CXXUnionDefaultedSpecialMemberIsDeleted(type->info.struct_info,
                                                  kind));
}

bool CXXTypeIsImplicitLifetime(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  if (type->declarator == kDeclArray) {
    return true;
  }
  if (TypeIsPointer(type) || TypeIsMemberPointer(type) ||
      TypeIsNullPointer(type) || TypeIsIntegral(type) ||
      TypeIsFloatingPoint(type) || TypeIsComplex(type)) {
    return true;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  CXXSpecialMemberInfo dtor =
      CXXFindSpecialMember(str, kCXXSpecialMemberDestructor);
  if (str->is_aggregate && (!dtor.found || !dtor.is_user_provided)) {
    return true;
  }
  if (!CXXTypeSpecialMemberIsTrivial(type, kCXXSpecialMemberDestructor)) {
    return false;
  }
  static const CXXSpecialMemberKind constructors[] = {
      kCXXSpecialMemberDefaultConstructor,
      kCXXSpecialMemberCopyConstructor,
      kCXXSpecialMemberMoveConstructor,
  };
  for (size_t i = 0; i < sizeof(constructors) / sizeof(constructors[0]);
       i++) {
    if (CXXTypeSpecialMemberIsTrivial(type, constructors[i])) {
      return true;
    }
  }
  return false;
}

bool CXXTypeIsImplicitLifetimeAggregate(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeIsImplicitLifetimeAggregate(type->next) ||
           (!TypeIsStructOrUnion(type->next) &&
            !TypeIsFixedArray(type->next));
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      !type->info.struct_info->is_aggregate) {
    return false;
  }
  Struct* str = type->info.struct_info;
  CXXSpecialMemberInfo dtor =
      CXXFindSpecialMember(str, kCXXSpecialMemberDestructor);
  if (!dtor.found || !dtor.is_user_provided) {
    return true;
  }
  static const CXXSpecialMemberKind constructors[] = {
      kCXXSpecialMemberDefaultConstructor,
      kCXXSpecialMemberCopyConstructor,
      kCXXSpecialMemberMoveConstructor,
  };
  for (size_t i = 0;
       i < sizeof(constructors) / sizeof(constructors[0]); i++) {
    if (CXXTypeSpecialMemberIsTrivial(type, constructors[i])) {
      return true;
    }
  }
  return false;
}

bool TypeIsEmptyClass(TypeRecord* type) {
  if (!CompilerIsCXX() || type == NULL || !TypeIsStructOrUnion(type) ||
      (type->type & kTypeUnion) != 0 || type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  if (str->is_union || str->vptr_member != NULL || str->vbptr_member != NULL ||
      str->virtual_bases.length > 0 || str->virtual_members.length > 0) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    bool zero_width_bit_field =
        member != NULL && member->is_bit_field && member->bit_size == 0;
    if (member != NULL && !member->is_static && !member->is_member_function &&
        !member->is_using_declaration && !zero_width_bit_field &&
        !StructMemberIsNestedType(member)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !TypeIsEmptyClass(base->type)) {
      return false;
    }
  }
  return true;
}

bool CXXTypeIsTriviallyCopyable(TypeRecord* type) {
  if (type == NULL || TypeIsReference(type) || TypeIsFunction(type) ||
      TypeIsVoid(type)) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeIsTriviallyCopyable(type->next);
  }
  if (TypeIsArray(type)) {
    return false;
  }
  if (!TypeIsStructOrUnion(type)) {
    return true;
  }
  Struct* str = type->info.struct_info;
  if (str == NULL) {
    return false;
  }

  CXXSpecialMemberInfo destructor =
      CXXFindSpecialMember(str, kCXXSpecialMemberDestructor);
  if (!destructor.found || destructor.is_deleted || !destructor.is_trivial) {
    return false;
  }

  bool has_eligible_copy_or_move = false;
  static const CXXSpecialMemberKind copy_or_move_kinds[] = {
      kCXXSpecialMemberCopyConstructor,
      kCXXSpecialMemberMoveConstructor,
      kCXXSpecialMemberCopyAssignment,
      kCXXSpecialMemberMoveAssignment,
  };
  for (size_t i = 0;
       i < sizeof(copy_or_move_kinds) / sizeof(copy_or_move_kinds[0]); i++) {
    if (!CXXStructHasPendingSpecialMember(str, copy_or_move_kinds[i])) {
      continue;
    }
    CXXSpecialMemberInfo info =
        CXXFindSpecialMember(str, copy_or_move_kinds[i]);
    if (info.is_deleted) {
      continue;
    }
    has_eligible_copy_or_move = true;
    if (!info.is_trivial) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* member = str->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      TypeRecord* function =
          member->symbol != NULL ? member->symbol->type : NULL;
      if (function == NULL || !TypeIsFunction(function)) {
        continue;
      }
      CXXSpecialMemberKind kind =
          function->info.function.cxx_special_member_kind;
      if (kind != kCXXSpecialMemberCopyConstructor &&
          kind != kCXXSpecialMemberMoveConstructor &&
          kind != kCXXSpecialMemberCopyAssignment &&
          kind != kCXXSpecialMemberMoveAssignment) {
        continue;
      }
      if (function->info.function.is_deleted) {
        continue;
      }
      has_eligible_copy_or_move = true;
      if (!function->info.function.is_trivial_special_member) {
        return false;
      }
    }
  }
  return has_eligible_copy_or_move;
}

// [bit.cast]/3: a bit_cast is not a constant expression when either type is
// or contains a union, pointer, pointer to member, reference or volatile
// subobject.
bool CXXTypeBitCastableInConstantExpression(TypeRecord* type) {
  if (type == NULL || TypeIsVolatile(type) || TypeIsReference(type) ||
      TypeIsPointer(type) || TypeIsMemberPointer(type)) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXTypeBitCastableInConstantExpression(type->next);
  }
  if (!TypeIsStructOrUnion(type)) {
    return true;
  }
  Struct* str = type->info.struct_info;
  if (str == NULL || str->is_union) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        !CXXTypeBitCastableInConstantExpression(base->type)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->is_static || member->is_member_function ||
        member->is_using_declaration || member->symbol == NULL ||
        member->symbol->type == NULL || TypeIsFunction(member->symbol->type)) {
      continue;
    }
    if (!CXXTypeBitCastableInConstantExpression(member->symbol->type)) {
      return false;
    }
  }
  return true;
}

// Classes currently being asked whether an implicit special member is trivial.
// A nested class of a class template, and the class whose special member is
// being synthesized, have no function to consult yet. Walking their members
// can reach the same class again (Inner's member is Outer, Outer's member is
// Inner). That edge does not add non-triviality; the outer call still checks
// every other subobject.
typedef struct CXXTrivialityCheck {
  Struct* str;
  CXXSpecialMemberKind kind;
  struct CXXTrivialityCheck* next;
} CXXTrivialityCheck;

static CXXTrivialityCheck* g_cxx_triviality_checks = NULL;

static bool CXXImplicitSpecialMemberIsTrivialUnchecked(
    Struct* str, CXXSpecialMemberKind kind) {
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        !CXXTypeSpecialMemberIsTrivial(base->type, kind)) {
      return false;
    }
  }
  if (str->is_union && CompilerCXXAtLeast(kLanguageStandardCXX26) &&
      kind == kCXXSpecialMemberDestructor) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    // A default constructor that evaluates a default member initializer is
    // non-trivial even when the member's own type is trivial.
    if (kind == kCXXSpecialMemberDefaultConstructor &&
        member->default_initializer != NULL) {
      return false;
    }
    if (str->is_union && CompilerCXXAtLeast(kLanguageStandardCXX26) &&
        kind == kCXXSpecialMemberDefaultConstructor) {
      continue;
    }
    if (!CXXTypeSpecialMemberIsTrivial(member->symbol->type, kind)) {
      return false;
    }
  }
  return true;
}

static bool CXXImplicitSpecialMemberIsTrivial(Struct* str,
                                              CXXSpecialMemberKind kind) {
  if (str == NULL || str->virtual_bases.length != 0) {
    return false;
  }
  for (CXXTrivialityCheck* check = g_cxx_triviality_checks; check != NULL;
       check = check->next) {
    if (check->str == str && check->kind == kind) {
      return true;
    }
  }
  CXXTrivialityCheck check = {str, kind, g_cxx_triviality_checks};
  g_cxx_triviality_checks = &check;
  bool trivial = CXXImplicitSpecialMemberIsTrivialUnchecked(str, kind);
  g_cxx_triviality_checks = check.next;
  return trivial;
}

static bool CXXStructHasNonTrivialMemberSpecialMemberKind(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    if (!CXXTypeSpecialMemberIsTrivial(member->symbol->type, kind)) {
      return true;
    }
  }
  return false;
}

static bool CXXUnionDefaultInitializedMemberHasUnusableDestructor(
    Struct* str, bool require_nontrivial) {
  if (str == NULL || !str->is_union) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member) ||
        member->default_initializer == NULL) {
      continue;
    }
    TypeRecord* type = member->symbol->type;
    while (type != NULL && TypeIsFixedArray(type)) {
      type = type->next;
    }
    if (type == NULL || !TypeIsStructOrUnion(type) ||
        type->info.struct_info == NULL) {
      continue;
    }
    if (require_nontrivial) {
      if (!CXXTypeSpecialMemberIsTrivial(
              member->symbol->type, kCXXSpecialMemberDestructor)) {
        return true;
      }
      continue;
    }
    CXXSpecialMemberInfo dtor = CXXFindSpecialMember(
        type->info.struct_info, kCXXSpecialMemberDestructor);
    if ((dtor.found && dtor.is_deleted) ||
        !CXXSubobjectSpecialMemberAccessible(type->info.struct_info,
                                             kCXXSpecialMemberDestructor, str,
                                             /*subobj_is_base=*/false)) {
      return true;
    }
  }
  return false;
}

// [class.dtor]/7 (P3074): a union's defaulted destructor is deleted when
// default-initialization fails or selects a deleted or non-trivial
// constructor.  The rule only matters when a variant member has a
// non-trivial destructor; `union U { U() {} int x; };` stays destructible.
static bool CXXUnionSelectedDefaultConstructorIsUnusable(Struct* str) {
  if (!CXXStructHasNonTrivialMemberSpecialMemberKind(
          str, kCXXSpecialMemberDestructor)) {
    return false;
  }
  CXXSpecialMemberInfo ctor =
      CXXFindSpecialMember(str, kCXXSpecialMemberDefaultConstructor);
  return !ctor.found || ctor.is_deleted || ctor.is_user_provided;
}

static bool CXXUnionDefaultedSpecialMemberIsDeleted(
    Struct* str, CXXSpecialMemberKind kind) {
  bool cxx26 = CompilerCXXAtLeast(kLanguageStandardCXX26);
  switch (kind) {
    case kCXXSpecialMemberDefaultConstructor:
      return cxx26
                 ? CXXUnionAllVariantMembersAreConst(str) ||
                       CXXUnionDefaultInitializedMemberHasUnusableDestructor(
                           str, /*require_nontrivial=*/false)
                 : CXXStructHasMemberWithoutDefaultInitialization(str) ||
                       CXXStructHasDeletedMemberSpecialMemberKind(
                           str, kind) ||
                       CXXStructHasNonTrivialMemberSpecialMemberKind(
                           str, kind);
    case kCXXSpecialMemberDestructor:
      return cxx26
                 ? CXXUnionSelectedDefaultConstructorIsUnusable(str) ||
                       CXXUnionDefaultInitializedMemberHasUnusableDestructor(
                           str, /*require_nontrivial=*/true)
                 : CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
                       CXXStructHasNonTrivialMemberSpecialMemberKind(
                           str, kind);
    case kCXXSpecialMemberCopyConstructor:
      return CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveConstructor) ||
             CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveAssignment) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructHasInaccessibleMemberSpecialMemberKind(str, kind) ||
             CXXStructHasNonTrivialMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberCopyAssignment:
      return CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveConstructor) ||
             CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveAssignment) ||
             CXXStructHasUnassignableMember(str) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructHasInaccessibleMemberSpecialMemberKind(str, kind) ||
             CXXStructHasNonTrivialMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberMoveConstructor:
      return CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructMoveSpecialMemberDeletedByMembers(
                 str, /*assignment=*/false) ||
             CXXStructMoveSpecialMemberInaccessible(
                 str, /*assignment=*/false) ||
             CXXStructHasNonTrivialMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberMoveAssignment:
      return CXXStructHasUnassignableMember(str) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructMoveSpecialMemberDeletedByMembers(
                 str, /*assignment=*/true) ||
             CXXStructMoveSpecialMemberInaccessible(
                 str, /*assignment=*/true) ||
             CXXStructHasNonTrivialMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberNone:
      return false;
  }
  return false;
}

// Re-evaluates whether an implicit special member is deleted after a dependent
// class has been instantiated.  The declaration cloned from the template
// pattern reflects only the pattern's dependent members; concrete bases and
// members can make that declaration deleted without making the class itself
// ill-formed.
static bool CXXInstantiatedImplicitSpecialMemberIsDeleted(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  if (str->is_union) {
    return CXXUnionDefaultedSpecialMemberIsDeleted(str, kind);
  }
  switch (kind) {
    case kCXXSpecialMemberDefaultConstructor:
      return CXXStructHasMemberWithoutDefaultInitialization(str) ||
             CXXStructHasSubobjectWithoutDefaultConstructor(str) ||
             CXXStructHasDeletedBaseSpecialMemberKind(str, kind) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberDestructor:
      return CXXStructHasDeletedBaseSpecialMemberKind(str, kind) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberCopyConstructor:
      return CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveConstructor) ||
             CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveAssignment) ||
             CXXStructHasDeletedBaseSpecialMemberKind(str, kind) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructHasInaccessibleBaseSpecialMemberKind(str, kind) ||
             CXXStructHasInaccessibleMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberCopyAssignment:
      return CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveConstructor) ||
             CXXStructHasUserDeclaredSpecialMemberKind(
                 str, kCXXSpecialMemberMoveAssignment) ||
             CXXStructHasUnassignableMember(str) ||
             CXXStructHasDeletedBaseSpecialMemberKind(str, kind) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructHasInaccessibleBaseSpecialMemberKind(str, kind) ||
             CXXStructHasInaccessibleMemberSpecialMemberKind(str, kind);
    case kCXXSpecialMemberMoveConstructor:
      return CXXStructHasDeletedBaseSpecialMemberKind(str, kind) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructMoveSpecialMemberDeletedByMembers(
                 str, /*assignment=*/false) ||
             CXXStructMoveSpecialMemberInaccessible(
                 str, /*assignment=*/false);
    case kCXXSpecialMemberMoveAssignment:
      return CXXStructHasUnassignableMember(str) ||
             CXXStructHasDeletedBaseSpecialMemberKind(str, kind) ||
             CXXStructHasDeletedMemberSpecialMemberKind(str, kind) ||
             CXXStructMoveSpecialMemberDeletedByMembers(
                 str, /*assignment=*/true) ||
             CXXStructMoveSpecialMemberInaccessible(
                 str, /*assignment=*/true);
    case kCXXSpecialMemberNone:
      return false;
  }
  return false;
}

// Implicit special members of a nested class are declared while the enclosing
// template is still dependent, then cloned into the instantiation.  Their
// deletion, noexcept, and triviality were decided against that dependent
// pattern, so recompute them once the concrete bases and members are in place.
// A member defaulted on its first declaration (`X(X&&) = default;` in a class
// template) is trivial exactly when the implicit one would be, which also
// depends on the concrete members.
static void CXXRefreshImplicitSpecialMembers(Struct* str) {
  if (str == NULL) {
    return;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* member = str->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      TypeRecord* func = member->is_member_function && member->symbol != NULL
                             ? member->symbol->type
                             : NULL;
      if (func == NULL || !TypeIsFunction(func) ||
          !func->info.function.is_defaulted ||
          func->info.function.is_user_provided ||
          func->info.function.is_explicitly_deleted) {
        continue;
      }
      CXXSpecialMemberKind kind = func->info.function.cxx_special_member_kind;
      if (kind == kCXXSpecialMemberNone) {
        continue;
      }
      if (!func->info.function.is_implicitly_declared) {
        func->info.function.is_trivial_special_member =
            !func->info.function.is_deleted &&
            CXXImplicitSpecialMemberIsTrivial(str, kind);
        continue;
      }
      bool deleted =
          CXXInstantiatedImplicitSpecialMemberIsDeleted(str, kind);
      func->info.function.is_deleted = deleted;
      func->info.function.is_implicitly_deleted = deleted;
      func->info.function.is_noexcept =
          !deleted && CXXImplicitSpecialMemberIsNoexcept(str, kind);
      func->info.function.is_trivial_special_member =
          !deleted && CXXImplicitSpecialMemberIsTrivial(str, kind);
    }
  }
}

// A destructor declared without a noexcept-specifier has the exception
// specification of the implicit destructor ([except.spec]/8), which depends on
// the bases and members, so it is decided once they are all known.
static void CXXResolveDestructorExceptionSpecification(Struct* str) {
  if (str == NULL) {
    return;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* member = str->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      TypeRecord* func = member->is_member_function && member->symbol != NULL
                             ? member->symbol->type
                             : NULL;
      if (func == NULL || !TypeIsFunction(func) ||
          !func->info.function.is_destructor ||
          func->info.function.is_implicitly_declared ||
          func->info.function.has_exception_specifier) {
        continue;
      }
      func->info.function.is_noexcept =
          !func->info.function.is_deleted &&
          CXXImplicitSpecialMemberIsNoexcept(str, kCXXSpecialMemberDestructor);
    }
  }
}

static void CXXRefreshUnionDefaultedSpecialMembers(Struct* str) {
  if (str == NULL || !str->is_union) {
    return;
  }
  static const CXXSpecialMemberKind kinds[] = {
      kCXXSpecialMemberDefaultConstructor,
      kCXXSpecialMemberDestructor,
      kCXXSpecialMemberCopyConstructor,
      kCXXSpecialMemberCopyAssignment,
      kCXXSpecialMemberMoveConstructor,
      kCXXSpecialMemberMoveAssignment,
  };
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    TypeRecord* func = CXXFindSpecialMemberFunction(str, kinds[i]);
    if (func == NULL || !func->info.function.is_defaulted ||
        func->info.function.is_user_provided) {
      continue;
    }
    bool deleted = func->info.function.is_explicitly_deleted ||
                   CXXUnionDefaultedSpecialMemberIsDeleted(str, kinds[i]);
    func->info.function.is_deleted = deleted;
    func->info.function.is_implicitly_deleted =
        deleted && func->info.function.is_implicitly_declared;
    func->info.function.is_trivial_special_member =
        !deleted && CXXImplicitSpecialMemberIsTrivial(str, kinds[i]);
    func->info.function.is_noexcept =
        !deleted && CXXImplicitSpecialMemberIsNoexcept(str, kinds[i]);
  }
}

typedef struct {
  // Deleted when the member was first decided; only a member that was not
  // has a definition.
  bool declared_deleted;
  bool deleted;
  bool is_noexcept;
  bool is_trivial;
} CXXImplicitSpecialMemberFlags;

static CXXImplicitSpecialMemberFlags CXXDecideImplicitSpecialMember(
    Struct* str, CXXSpecialMemberKind kind, bool deleted) {
  CXXImplicitSpecialMemberFlags flags = {
      .declared_deleted = deleted,
      .deleted = deleted,
      .is_noexcept = !deleted && CXXImplicitSpecialMemberIsNoexcept(str, kind),
      .is_trivial = !deleted && CXXImplicitSpecialMemberIsTrivial(str, kind),
  };
  return flags;
}

static Symbol* NewCXXSyntheticSpecialMemberWithFlags(
    TypeParser* parser, Struct* str, Symbol* tag, const char* name,
    TypeRecord* return_type, CXXSpecialMemberKind kind, bool is_constructor,
    bool is_destructor, bool source_is_const, bool source_is_rvalue,
    CXXImplicitSpecialMemberFlags flags) {
  SourceLocation location = tag->location;
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_constructor = is_constructor;
  func->info.function.is_destructor = is_destructor;
  func->info.function.is_constexpr = true;
  func->info.function.is_inline = true;
  func->info.function.is_defaulted = true;
  func->info.function.is_explicitly_defaulted = false;
  func->info.function.is_implicitly_declared = true;
  func->info.function.is_deleted = flags.deleted;
  func->info.function.is_implicitly_deleted = flags.deleted;
  func->info.function.cxx_special_member_kind = kind;
  func->info.function.is_constexpr_eligible = true;
  func->info.function.is_noexcept_eligible = true;
  func->info.function.is_noexcept = flags.is_noexcept;
  func->info.function.is_trivial_special_member = flags.is_trivial;
  TypeRecordChain(func, InternCXXSyntheticType(return_type));
  TypeRecordAddCXXThisParameter(func, str, location);
  if (!is_destructor && (source_is_const || source_is_rvalue)) {
    AppendCXXSyntheticFormal(
        func,
        NewCXXSyntheticFormal("__other",
                              NewCXXClassReferenceType(str, source_is_const,
                                                       source_is_rvalue),
                              location));
  }

  Symbol* symbol = NewSymbol(name, func, STO(implicit));
  symbol->flags.invented = true;
  symbol->location = location;
  symbol->namespace_ = tag->namespace_;
  func->info.function.symbol = symbol;
  if (!flags.declared_deleted) {
    symbol->value.func_defn = symbol;
  }
  (void)parser;
  return symbol;
}

static Symbol* NewCXXSyntheticSpecialMember(
    TypeParser* parser, Struct* str, Symbol* tag, const char* name,
    TypeRecord* return_type, CXXSpecialMemberKind kind, bool is_constructor,
    bool is_destructor, bool source_is_const, bool source_is_rvalue,
    bool deleted) {
  return NewCXXSyntheticSpecialMemberWithFlags(
      parser, str, tag, name, return_type, kind, is_constructor, is_destructor,
      source_is_const, source_is_rvalue,
      CXXDecideImplicitSpecialMember(str, kind, deleted));
}

// The implicit special member of `kind` that a class declares.
static Symbol* NewCXXImplicitSpecialMember(
    TypeParser* parser, Struct* str, Symbol* tag, CXXSpecialMemberKind kind,
    CXXImplicitSpecialMemberFlags flags) {
  const char* class_name = str->tag_name->value;
  switch (kind) {
    case kCXXSpecialMemberDefaultConstructor:
      return NewCXXSyntheticSpecialMemberWithFlags(
          parser, str, tag, class_name,
          NewTypeRecordWithSize(kTypeVoid, kQualPlain), kind, true, false,
          false, false, flags);
    case kCXXSpecialMemberDestructor: {
      String destructor_name;
      StringInit(&destructor_name, "~");
      StringAppendString(&destructor_name, str->tag_name);
      Symbol* dtor = NewCXXSyntheticSpecialMemberWithFlags(
          parser, str, tag, destructor_name.value,
          NewTypeRecordWithSize(kTypeVoid, kQualPlain), kind, false, true,
          false, false, flags);
      StringDestruct(&destructor_name);
      return dtor;
    }
    case kCXXSpecialMemberCopyConstructor:
      return NewCXXSyntheticSpecialMemberWithFlags(
          parser, str, tag, class_name,
          NewTypeRecordWithSize(kTypeVoid, kQualPlain), kind, true, false, true,
          false, flags);
    case kCXXSpecialMemberMoveConstructor:
      return NewCXXSyntheticSpecialMemberWithFlags(
          parser, str, tag, class_name,
          NewTypeRecordWithSize(kTypeVoid, kQualPlain), kind, true, false,
          false, true, flags);
    case kCXXSpecialMemberCopyAssignment:
      return NewCXXSyntheticSpecialMemberWithFlags(
          parser, str, tag,
          "operator=", NewCXXClassReferenceType(str, false, false), kind, false,
          false, true, false, flags);
    case kCXXSpecialMemberMoveAssignment:
      return NewCXXSyntheticSpecialMemberWithFlags(
          parser, str, tag,
          "operator=", NewCXXClassReferenceType(str, false, false), kind, false,
          false, false, true, flags);
    case kCXXSpecialMemberNone:
      break;
  }
  return NULL;
}

// Declares the implicit special member of `kind`, or leaves it pending.  A
// pending member's flags start as they would be declared; the caller
// refreshes them once every member is decided.
static void AddCXXImplicitSpecialMember(TypeParser* parser, Struct* str,
                                        Symbol* tag, CXXSpecialMemberKind kind,
                                        bool deleted, bool defer) {
  if (!defer) {
    AddCXXSyntheticMemberFunction(
        parser, str,
        NewCXXImplicitSpecialMember(
            parser, str, tag, kind,
            CXXDecideImplicitSpecialMember(str, kind, deleted)));
    return;
  }
  CXXPendingSpecialMembers* pending = &str->pending_special_members;
  uint8_t bit = CXXSpecialMemberBit(kind);
  pending->tag = tag;
  pending->kinds |= bit;
  if (deleted) {
    pending->declared_deleted |= bit;
    pending->deleted |= bit;
  }
}

// Same as CXXRefreshImplicitSpecialMembers for members still pending.
static void CXXRefreshPendingSpecialMembers(Struct* str) {
  CXXPendingSpecialMembers* pending = &str->pending_special_members;
  for (CXXSpecialMemberKind kind = kCXXSpecialMemberDefaultConstructor;
       kind <= kCXXSpecialMemberMoveAssignment; kind++) {
    uint8_t bit = CXXSpecialMemberBit(kind);
    if ((pending->kinds & bit) == 0) {
      continue;
    }
    bool deleted = CXXInstantiatedImplicitSpecialMemberIsDeleted(str, kind);
    bool is_noexcept =
        !deleted && CXXImplicitSpecialMemberIsNoexcept(str, kind);
    bool is_trivial = !deleted && CXXImplicitSpecialMemberIsTrivial(str, kind);
    pending->deleted =
        deleted ? pending->deleted | bit : pending->deleted & ~bit;
    pending->noexcept_ =
        is_noexcept ? pending->noexcept_ | bit : pending->noexcept_ & ~bit;
    pending->trivial =
        is_trivial ? pending->trivial | bit : pending->trivial & ~bit;
  }
}

// Classes whose completion reads their implicit members declare them at once:
// a polymorphic class defines its destructor for the vtable and fixes up
// triviality after layout, a union refreshes its variant rules, a dependent or
// local class is cloned per instantiation, and a lambda closure has its own
// rules.  Other classes declare them on first use.
static bool CXXCanDeferImplicitSpecialMembers(TypeParser* parser, Struct* str) {
  if (str->is_union || str->is_template || str->virtual_members.length != 0 ||
      str->virtual_bases.length != 0 || str->vptr_member != NULL ||
      str->vbptr_member != NULL || str->access_enclosing_function != NULL ||
      str->lambda_has_init_capture ||
      (parser->syntax != NULL &&
       parser->syntax->parsing_template_declaration)) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    Struct* base_struct = base != NULL && TypeIsStructOrUnion(base->type)
                              ? base->type->info.struct_info
                              : NULL;
    if (base_struct == NULL || base->is_virtual ||
        base_struct->virtual_members.length != 0 ||
        base_struct->virtual_bases.length != 0 ||
        base_struct->vptr_member != NULL) {
      return false;
    }
  }
  for (Struct* s = str; s != NULL; s = s->lexical_parent) {
    if (s->is_template || StructContainsTemplateParameter(s)) {
      return false;
    }
  }
  return true;
}

static const CXXSpecialMemberKind kCXXImplicitSpecialMemberOrder[] = {
    kCXXSpecialMemberDefaultConstructor, kCXXSpecialMemberDestructor,
    kCXXSpecialMemberCopyConstructor,    kCXXSpecialMemberCopyAssignment,
    kCXXSpecialMemberMoveConstructor,    kCXXSpecialMemberMoveAssignment,
};

void CXXDeclarePendingSpecialMembersSlow(Struct* str) {
  // Clear first: declaring a member looks its name up again.
  CXXPendingSpecialMembers pending = str->pending_special_members;
  str->pending_special_members = (CXXPendingSpecialMembers){0};
  TypeParser parser;
  TypeParserInit(&parser, compiler->syntax.lex, &compiler->syntax,
                 STO(implicit), compiler->syntax.context);
  for (size_t i = 0; i < sizeof(kCXXImplicitSpecialMemberOrder) /
                             sizeof(kCXXImplicitSpecialMemberOrder[0]);
       i++) {
    CXXSpecialMemberKind kind = kCXXImplicitSpecialMemberOrder[i];
    uint8_t bit = CXXSpecialMemberBit(kind);
    if ((pending.kinds & bit) == 0) {
      continue;
    }
    CXXImplicitSpecialMemberFlags flags = {
        .declared_deleted = (pending.declared_deleted & bit) != 0,
        .deleted = (pending.deleted & bit) != 0,
        .is_noexcept = (pending.noexcept_ & bit) != 0,
        .is_trivial = (pending.trivial & bit) != 0,
    };
    AddCXXSyntheticMemberFunction(
        &parser, str,
        NewCXXImplicitSpecialMember(&parser, str, pending.tag, kind, flags));
  }
  TypeParserDestruct(&parser);
}

bool CXXPendingSpecialMemberFlags(Struct* str, CXXSpecialMemberKind kind,
                                  bool* is_deleted, bool* is_noexcept) {
  if (!CXXStructHasPendingSpecialMember(str, kind)) {
    return false;
  }
  CXXSpecialMemberInfo info = CXXFindSpecialMember(str, kind);
  *is_deleted = info.is_deleted;
  *is_noexcept = info.is_noexcept;
  return true;
}

bool CXXNameIsPendingSpecialMember(Struct* str, const char* name) {
  const CXXPendingSpecialMembers* pending = &str->pending_special_members;
  if (pending->kinds == 0 || name == NULL || str->tag_name == NULL) {
    return false;
  }
  if (name[0] == '~') {
    return (pending->kinds &
            CXXSpecialMemberBit(kCXXSpecialMemberDestructor)) != 0 &&
           strcmp(name + 1, str->tag_name->value) == 0;
  }
  uint8_t assignments = CXXSpecialMemberBit(kCXXSpecialMemberCopyAssignment) |
                        CXXSpecialMemberBit(kCXXSpecialMemberMoveAssignment);
  if (strcmp(name, "operator=") == 0) {
    return (pending->kinds & assignments) != 0;
  }
  return (pending->kinds & ~assignments &
          ~CXXSpecialMemberBit(kCXXSpecialMemberDestructor)) != 0 &&
         strcmp(name, str->tag_name->value) == 0;
}

void AddImplicitCXXSpecialMembers(TypeParser* parser, Struct* str,
                                         Symbol* tag) {
  if (!CompilerIsCXX() || parser == NULL || str == NULL || tag == NULL ||
      str->tag_name == NULL || str->cxx_special_members_complete ||
      // A forward declaration has no member list yet.  Synthesizing the
      // implicit move constructor here makes the later user declaration
      // `Value(Value&&) noexcept` a duplicate.
      !tag->flags.is_defined ||
      tag->flags.invented ||
      strcmp(tag->name.value, "__va_list_tag") == 0 ||
      // A class template's own pattern stays unspecialized until instantiation.
      // A nested class of that template (set<T>::const_iterator) is a real
      // class and needs its implicit copy constructor even while the enclosing
      // template is still being parsed; otherwise optional<const_iterator>
      // cannot copy it.  Namespace-scope instantiations have a null lexical
      // parent but a template origin, and are covered by
      // synthesize_instantiated_special_members.
      (parser->syntax->parsing_template_declaration &&
       !parser->synthesize_instantiated_special_members &&
       (str->is_template || str->lexical_parent == NULL ||
        tag->type == NULL))) {
    return;
  }
  bool user_declared_move =
      CXXStructHasUserDeclaredSpecialMemberKind(
          str, kCXXSpecialMemberMoveConstructor) ||
      CXXStructHasUserDeclaredSpecialMemberKind(
          str, kCXXSpecialMemberMoveAssignment);
  bool user_declared_copy_or_move = CXXStructHasUserDeclaredCopyOrMove(str);
  bool user_declared_destructor = CXXStructHasUserDeclaredDestructor(str);
  bool cxx26_union =
      str->is_union && CompilerCXXAtLeast(kLanguageStandardCXX26);
  AddImplicitCXXEqualityOperator(parser, str, tag);
  bool defer = CXXCanDeferImplicitSpecialMembers(parser, str);
  if (!CXXStructHasAnyConstructor(str)) {
    bool deleted_default_constructor =
        cxx26_union ? CXXUnionAllVariantMembersAreConst(str) ||
                          CXXUnionDefaultInitializedMemberHasUnusableDestructor(
                              str, /*require_nontrivial=*/false)
                    : CXXStructHasMemberWithoutDefaultInitialization(str) ||
                          CXXStructHasSubobjectWithoutDefaultConstructor(str) ||
                          CXXStructHasDeletedBaseSpecialMemberKind(
                              str, kCXXSpecialMemberDefaultConstructor) ||
                          CXXStructHasDeletedMemberSpecialMemberKind(
                              str, kCXXSpecialMemberDefaultConstructor) ||
                          (str->is_union &&
                           CXXStructHasNonTrivialMemberSpecialMemberKind(
                               str, kCXXSpecialMemberDefaultConstructor));
    AddCXXImplicitSpecialMember(parser, str, tag,
                                kCXXSpecialMemberDefaultConstructor,
                                deleted_default_constructor, defer);
  }

  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberDestructor)) {
    bool deleted_destructor =
        cxx26_union
            ? CXXUnionSelectedDefaultConstructorIsUnusable(str) ||
                  CXXUnionDefaultInitializedMemberHasUnusableDestructor(
                      str, /*require_nontrivial=*/true)
            : CXXStructHasDeletedBaseSpecialMemberKind(
                  str, kCXXSpecialMemberDestructor) ||
                  CXXStructHasDeletedMemberSpecialMemberKind(
                      str, kCXXSpecialMemberDestructor) ||
                  (str->is_union &&
                   CXXStructHasNonTrivialMemberSpecialMemberKind(
                       str, kCXXSpecialMemberDestructor));
    AddCXXImplicitSpecialMember(parser, str, tag, kCXXSpecialMemberDestructor,
                                deleted_destructor, defer);
  }

  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberCopyConstructor)) {
    AddCXXImplicitSpecialMember(
        parser, str, tag, kCXXSpecialMemberCopyConstructor,
        user_declared_move ||
            CXXStructHasDeletedBaseSpecialMemberKind(
                str, kCXXSpecialMemberCopyConstructor) ||
            CXXStructHasDeletedMemberSpecialMemberKind(
                str, kCXXSpecialMemberCopyConstructor) ||
            CXXStructHasInaccessibleBaseSpecialMemberKind(
                str, kCXXSpecialMemberCopyConstructor) ||
            CXXStructHasInaccessibleMemberSpecialMemberKind(
                str, kCXXSpecialMemberCopyConstructor) ||
            (str->is_union && CXXStructHasNonTrivialMemberSpecialMemberKind(
                                  str, kCXXSpecialMemberCopyConstructor)),
        defer);
  }

  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberCopyAssignment)) {
    AddCXXImplicitSpecialMember(
        parser, str, tag, kCXXSpecialMemberCopyAssignment,
        user_declared_move || CXXStructHasUnassignableMember(str) ||
            CXXStructHasDeletedBaseSpecialMemberKind(
                str, kCXXSpecialMemberCopyAssignment) ||
            CXXStructHasDeletedMemberSpecialMemberKind(
                str, kCXXSpecialMemberCopyAssignment) ||
            CXXStructHasInaccessibleBaseSpecialMemberKind(
                str, kCXXSpecialMemberCopyAssignment) ||
            CXXStructHasInaccessibleMemberSpecialMemberKind(
                str, kCXXSpecialMemberCopyAssignment) ||
            (str->is_union && CXXStructHasNonTrivialMemberSpecialMemberKind(
                                  str, kCXXSpecialMemberCopyAssignment)),
        defer);
  }

  if (!user_declared_copy_or_move && !user_declared_destructor &&
      !CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberMoveConstructor)) {
    AddCXXImplicitSpecialMember(
        parser, str, tag, kCXXSpecialMemberMoveConstructor,
        CXXStructHasDeletedBaseSpecialMemberKind(
            str, kCXXSpecialMemberMoveConstructor) ||
            CXXStructHasDeletedMemberSpecialMemberKind(
                str, kCXXSpecialMemberMoveConstructor) ||
            CXXStructMoveSpecialMemberDeletedByMembers(str,
                                                       /*assignment=*/false) ||
            CXXStructMoveSpecialMemberInaccessible(str, /*assignment=*/false) ||
            (str->is_union && CXXStructHasNonTrivialMemberSpecialMemberKind(
                                  str, kCXXSpecialMemberMoveConstructor)),
        defer);
  }

  if (!user_declared_copy_or_move && !user_declared_destructor &&
      !CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberMoveAssignment)) {
    AddCXXImplicitSpecialMember(
        parser, str, tag, kCXXSpecialMemberMoveAssignment,
        CXXStructHasUnassignableMember(str) ||
            CXXStructHasDeletedBaseSpecialMemberKind(
                str, kCXXSpecialMemberMoveAssignment) ||
            CXXStructHasDeletedMemberSpecialMemberKind(
                str, kCXXSpecialMemberMoveAssignment) ||
            CXXStructMoveSpecialMemberDeletedByMembers(str,
                                                       /*assignment=*/true) ||
            CXXStructMoveSpecialMemberInaccessible(str, /*assignment=*/true) ||
            (str->is_union && CXXStructHasNonTrivialMemberSpecialMemberKind(
                                  str, kCXXSpecialMemberMoveAssignment)),
        defer);
  }
  CXXRefreshUnionDefaultedSpecialMembers(str);
  CXXRefreshImplicitSpecialMembers(str);
  CXXRefreshPendingSpecialMembers(str);
  CXXResolveDestructorExceptionSpecification(str);
  str->cxx_special_members_complete = true;
}

void CXXFixupSpecialMemberTrivialityAfterLayout(Struct* str) {
  if (!CompilerIsCXX() || str == NULL) {
    return;
  }
  CXXRefreshUnionDefaultedSpecialMembers(str);
  // A class with virtual base classes or virtual functions has non-trivial
  // special members: their constructors must initialize the virtual-base and
  // virtual-function pointers, and destructors likewise.  Triviality is
  // computed when the implicit members are synthesized, which is before the
  // vptr is added to the layout, so re-evaluate it now that the layout is
  // complete.
  if (str->virtual_bases.length == 0 && str->vptr_member == NULL) {
    return;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    for (StructMember* member = str->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      if (!member->is_member_function || member->symbol == NULL ||
          member->symbol->type == NULL ||
          !TypeIsFunction(member->symbol->type)) {
        continue;
      }
      TypeRecord* func = member->symbol->type;
      if (func->info.function.is_constructor ||
          func->info.function.cxx_special_member_kind !=
              kCXXSpecialMemberNone) {
        // Constructors and assignment of a polymorphic class write the vptr,
        // so they are non-trivial.  A non-virtual destructor can still be
        // trivial: HotSpot's Relocation is polymorphic and depends on that.
        if (func->info.function.is_destructor) {
          if (func->info.function.is_virtual) {
            func->info.function.is_trivial_special_member = false;
          }
          continue;
        }
        func->info.function.is_trivial_special_member = false;
      }
    }
  }
}

static bool CXXMemberTypePreventsSpecialMember(TypeRecord* type,
                                               CXXSpecialMemberKind kind) {
  if (type == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return CXXMemberTypePreventsSpecialMember(type->next, kind);
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* member_struct = type->info.struct_info;
  return CXXStructHasDeletedSpecialMemberKind(member_struct, kind) ||
         CXXStructHasDeletedBaseSpecialMemberKind(member_struct, kind) ||
         CXXStructHasDeletedMemberSpecialMemberKind(member_struct, kind);
}

static bool CXXLambdaClosureSpecialMemberIsTrivial(Struct* str,
                                                   CXXSpecialMemberKind kind) {
  if (str == NULL) {
    return true;
  }
  if (kind == kCXXSpecialMemberDestructor) {
    return !StructNeedsImplicitCXXDestructor(str);
  }
  if (kind != kCXXSpecialMemberCopyConstructor &&
      kind != kCXXSpecialMemberMoveConstructor &&
      kind != kCXXSpecialMemberDefaultConstructor) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    TypeRecord* member_type = member->symbol->type;
    if (kind == kCXXSpecialMemberMoveConstructor) {
      if (CXXMemberTypePreventsSpecialMember(member_type,
                                             kCXXSpecialMemberMoveConstructor)) {
        return false;
      }
    } else if (CXXMemberTypePreventsSpecialMember(
                   member_type, kCXXSpecialMemberCopyConstructor)) {
      return false;
    }
    if (CXXDestructibleElementType(member_type) != NULL) {
      return false;
    }
  }
  return true;
}

static void CXXFinalizeLambdaClosureSpecialMember(Symbol* symbol, Struct* str,
                                                  bool deleted) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type) ||
      deleted) {
    return;
  }
  CXXSpecialMemberKind kind =
      symbol->type->info.function.cxx_special_member_kind;
  symbol->type->info.function.is_trivial_special_member =
      CXXLambdaClosureSpecialMemberIsTrivial(str, kind);
}

static bool CXXLambdaCaptureMemberPreventsSpecialMember(
    Struct* str, CXXSpecialMemberKind kind) {
  if (str == NULL || kind == kCXXSpecialMemberNone) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    if (CXXMemberTypePreventsSpecialMember(member->symbol->type, kind)) {
      return true;
    }
  }
  return false;
}

void AddImplicitLambdaClosureSpecialMembers(Syntax* syntax, Struct* str,
                                            Symbol* tag, bool has_capture_fields,
                                            bool has_explicit_template_params) {
  if (!CompilerIsCXX() || syntax == NULL || str == NULL || tag == NULL ||
      !tag->flags.invented || str->tag_name == NULL ||
      str->cxx_special_members_complete) {
    return;
  }

  TypeParser parser;
  TypeParserInit(&parser, syntax->lex, syntax, STO(implicit), syntax->context);

  str->is_aggregate = false;
  ComputeCXXAggregateStatus(str);

  bool captureless = !has_capture_fields;
  bool allow_default_ctor = captureless && !has_explicit_template_params;

  if (allow_default_ctor && !CXXStructHasAnyConstructor(str)) {
    Symbol* ctor = NewCXXSyntheticSpecialMember(
        &parser, str, tag, str->tag_name->value,
        NewTypeRecordWithSize(kTypeVoid, kQualPlain),
        kCXXSpecialMemberDefaultConstructor, true, false, false, false,
        false);
    CXXFinalizeLambdaClosureSpecialMember(ctor, str, false);
    AddCXXSyntheticMemberFunction(&parser, str, ctor);
  }

  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberDestructor)) {
    String destructor_name;
    StringInit(&destructor_name, "~");
    StringAppendString(&destructor_name, str->tag_name);
    bool dtor_deleted =
        CXXStructHasDeletedBaseSpecialMemberKind(
            str, kCXXSpecialMemberDestructor) ||
        CXXStructHasDeletedMemberSpecialMemberKind(
            str, kCXXSpecialMemberDestructor);
    Symbol* dtor = NewCXXSyntheticSpecialMember(
        &parser, str, tag, destructor_name.value,
        NewTypeRecordWithSize(kTypeVoid, kQualPlain),
        kCXXSpecialMemberDestructor, false, true, false, false,
        dtor_deleted);
    StringDestruct(&destructor_name);
    CXXFinalizeLambdaClosureSpecialMember(dtor, str, dtor_deleted);
    AddCXXSyntheticMemberFunction(&parser, str, dtor);
  }

  bool copy_deleted =
      CXXStructHasDeletedBaseSpecialMemberKind(
          str, kCXXSpecialMemberCopyConstructor) ||
      CXXStructHasDeletedMemberSpecialMemberKind(
          str, kCXXSpecialMemberCopyConstructor) ||
      CXXLambdaCaptureMemberPreventsSpecialMember(
          str, kCXXSpecialMemberCopyConstructor);
  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberCopyConstructor)) {
    Symbol* copy = NewCXXSyntheticSpecialMember(
        &parser, str, tag, str->tag_name->value,
        NewTypeRecordWithSize(kTypeVoid, kQualPlain),
        kCXXSpecialMemberCopyConstructor, true, false, true, false,
        copy_deleted);
    CXXFinalizeLambdaClosureSpecialMember(copy, str, copy_deleted);
    AddCXXSyntheticMemberFunction(&parser, str, copy);
  }

  bool move_deleted =
      copy_deleted ||
      CXXStructHasDeletedBaseSpecialMemberKind(
          str, kCXXSpecialMemberMoveConstructor) ||
      CXXStructHasDeletedMemberSpecialMemberKind(
          str, kCXXSpecialMemberMoveConstructor) ||
      CXXLambdaCaptureMemberPreventsSpecialMember(
          str, kCXXSpecialMemberMoveConstructor);
  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberMoveConstructor)) {
    Symbol* move = NewCXXSyntheticSpecialMember(
        &parser, str, tag, str->tag_name->value,
        NewTypeRecordWithSize(kTypeVoid, kQualPlain),
        kCXXSpecialMemberMoveConstructor, true, false, false, true,
        move_deleted);
    CXXFinalizeLambdaClosureSpecialMember(move, str, move_deleted);
    AddCXXSyntheticMemberFunction(&parser, str, move);
  }

  bool assignment_deleted = !captureless;
  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberCopyAssignment)) {
    TypeRecord* assign_return = NewCXXClassReferenceType(str, false, false);
    Symbol* copy_assign = NewCXXSyntheticSpecialMember(
        &parser, str, tag, "operator=", assign_return,
        kCXXSpecialMemberCopyAssignment, false, false, true, false,
        assignment_deleted);
    AddCXXSyntheticMemberFunction(&parser, str, copy_assign);
  }

  if (!CXXStructHasSpecialMemberKind(str, kCXXSpecialMemberMoveAssignment)) {
    TypeRecord* move_return = NewCXXClassReferenceType(str, false, false);
    Symbol* move_assign = NewCXXSyntheticSpecialMember(
        &parser, str, tag, "operator=", move_return,
        kCXXSpecialMemberMoveAssignment, false, false, false, true,
        assignment_deleted);
    AddCXXSyntheticMemberFunction(&parser, str, move_assign);
  }

  str->cxx_special_members_complete = true;
  TypeParserDestruct(&parser);
}
