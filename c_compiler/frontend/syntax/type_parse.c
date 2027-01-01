//
//  type_parse.c
//  c_compiler
//

#include "type_internal.h"
#include "type_template_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

#include <assert.h>
#include "ast.h"
#include "compiler.h"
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
#include "std_header_suggestion.h"
#include "typo_correction.h"
#include "semantics.h"
#include "errors.h"
#include "debug.h"
#include "rtti.h"
#include "set.h"
#include "type_traits_semantics.h"

static TemplateArgument* NewTemplateParameterTypeArgumentForType(int index,
                                                                 TypeRecord* type);
static bool ParseMemberPointerDeclarator(TypeParser* parser);

static bool TypeHasDependentMemberPath(TypeRecord* type) {
  return TypeDependentOf(type)->dependent_member_name != NULL &&
         TypeDependentOf(type)->dependent_member_name->length > 0;
}

// `A<M>` where `template <class T> using A = typename X<T>::type` names
// `X<M>::type`, and `typename A<M>::member` names `X<M>::type::member`
// (`member_name` may be NULL; `member_args`, if not NULL, holds the template
// arguments of each of its components).  An alias-id whose origin is the
// alias cannot carry a member path: expanding the alias substitutes its
// pattern and drops the path.  Returns NULL unless the alias is such a
// dependent member and its parameters map one-to-one onto `args` (no pack,
// not numbered after an enclosing class).
static TypeRecord* AliasTemplateIdMemberType(TypeParser* parser, Symbol* alias,
                                             Vector* args, String* member_name,
                                             Vector* member_args) {
  TypeRecord* pattern = alias != NULL ? alias->type : NULL;
  if (alias == NULL || SymbolExtraOf(alias)->alias_template == NULL ||
      pattern == NULL || args == NULL ||
      pattern->declarator != kDeclPrimitive ||
      TypeDependentOf(pattern)->dependent_decltype_expr != NULL ||
      pattern->template_origin == NULL ||
      SymbolExtraOf(pattern->template_origin)->alias_template != NULL ||
      pattern->template_arguments == NULL ||
      !TypeHasDependentMemberPath(pattern)) {
    return NULL;
  }
  Vector* params = &SymbolExtraOf(alias)->alias_template->parameters;
  if (params->length != args->length) {
    return NULL;
  }
  for (size_t i = 0; i < params->length; i++) {
    TemplateParameter* param = params->value.p[i];
    if (param->is_parameter_pack || param->index != (int)i) {
      return NULL;
    }
  }
  Vector* origin_args = SubstituteTemplateArgumentVectorForTypes(
      parser, pattern->template_arguments, args);
  if (origin_args == NULL) {
    return NULL;
  }
  TypeRecord* result =
      NewTypeRecord(kTypeInt | kTypeUnknown,
                    member_name != NULL ? kQualPlain : GetQualifiers(pattern));
  result->template_origin = pattern->template_origin;
  result->template_arguments = origin_args;
  TypeMutableDependent(result)->dependent_member_name =
      NewString(TypeDependentOf(pattern)->dependent_member_name->value);
  if (member_name != NULL) {
    StringAppend(TypeMutableDependent(result)->dependent_member_name, "::");
    StringAppendString(TypeMutableDependent(result)->dependent_member_name,
                       member_name);
  }
  Vector* pattern_member_args =
      TypeDependentOf(pattern)->dependent_member_template_arguments;
  if (pattern_member_args == NULL && member_args == NULL) {
    return result;
  }
  size_t pattern_components = 1;
  for (const char* c =
           strstr(TypeDependentOf(pattern)->dependent_member_name->value, "::");
       c != NULL; c = strstr(c + 2, "::")) {
    pattern_components++;
  }
  size_t member_components = member_name != NULL ? 1 : 0;
  for (const char* c = member_name != NULL ? strstr(member_name->value, "::")
                                           : NULL;
       c != NULL; c = strstr(c + 2, "::")) {
    member_components++;
  }
  TypeMutableDependent(result)->dependent_member_template_arguments =
      NewVector();
  for (size_t i = 0; i < pattern_components; i++) {
    Vector* component_args =
        pattern_member_args != NULL && i < pattern_member_args->length
            ? pattern_member_args->value.p[i]
            : NULL;
    VectorAppend(
        TypeMutableDependent(result)->dependent_member_template_arguments,
        component_args != NULL ? SubstituteTemplateArgumentVectorForTypes(
                                     parser, component_args, args)
                               : NULL);
  }
  for (size_t i = 0; i < member_components; i++) {
    Vector* component_args = member_args != NULL && i < member_args->length
                                 ? member_args->value.p[i]
                                 : NULL;
    VectorAppend(
        TypeMutableDependent(result)->dependent_member_template_arguments,
        component_args != NULL ? TemplateArgumentVectorCopy(component_args)
                               : NULL);
  }
  return result;
}

void TypeParserInit(TypeParser* parser, Lex* lex, struct Syntax* syntax,
                    Storage storage, ParserContext context) {
  parser->lex = lex;
  parser->syntax = syntax;
  parser->storage = storage;
  VectorInit(&parser->stack);
  VectorInit(&parser->pending_declaration_attributes);
  parser->symbol = NULL;
  parser->found_void = false;
  parser->dimension_count = 0;
  parser->is_inline = false;
  parser->is_constexpr = false;
  parser->is_consteval = false;
  parser->is_constinit = false;
  parser->allow_constexpr_decl_specifier = false;
  parser->declarator_is_parameter_pack = false;
  parser->declarator_ellipsis_count = 0;
  parser->context = context;
  parser->cxx_member_owner = NULL;
  parser->parsing_static_member = false;
  parser->saved_cxx_class_head = NULL;
  parser->replaced_cxx_class_head = false;
  parser->template_substitution_source = NULL;
  parser->template_substitution_target = NULL;
  parser->enclosing_template_substitution_source = NULL;
  parser->enclosing_template_substitution_target = NULL;
  parser->member_alias_pattern_source = NULL;
  parser->cxx_member_definition = NULL;
  parser->qualifier_consumed_template_parameters = false;
  parser->cxx_qualified_friend_function = NULL;
  parser->cxx_qualified_definition_namespace = NULL;
  parser->parsing_friend_declaration = false;
  parser->declarator_template_arguments = NULL;
  parser->parsing_direct_class_template = false;
  parser->template_substitution_failed = false;
  parser->synthesize_instantiated_special_members = false;
  parser->substituting_enclosing_template_arguments_only = false;
  parser->body_clone_source_function = NULL;
  parser->body_clone_target_function = NULL;
  parser->placeholder_variable_constraint = NULL;
  parser->typename_allows_unqualified = false;
  parser->parsing_type_id = false;
  parser->parsing_new_type_id = false;
  parser->deferred_inline_bodies = NULL;
  parser->deferred_noexcept_specifiers = NULL;
  parser->deferred_contracts = NULL;
  parser->deferred_static_asserts = NULL;
  parser->outer_pack_args = NULL;
  parser->outer_pack_element = -1;
  parser->outer_pack_length = 0;
}

static void TypeParserRestoreClassScope(TypeParser* parser) {
  if (parser == NULL || !parser->replaced_cxx_class_head) {
    return;
  }
  if (parser->syntax != NULL) {
    parser->syntax->cxx_class_head = parser->saved_cxx_class_head;
  }
  parser->replaced_cxx_class_head = false;
  parser->saved_cxx_class_head = NULL;
}

void TypeParserInstallClassScope(TypeParser* parser, Struct* owner) {
  if (parser == NULL || parser->syntax == NULL || owner == NULL) {
    return;
  }
  if (!parser->replaced_cxx_class_head) {
    parser->saved_cxx_class_head = parser->syntax->cxx_class_head;
    parser->replaced_cxx_class_head = true;
  }
  parser->syntax->cxx_class_head = owner;
}

void TypeParserReset(TypeParser* parser) {
  TypeParserRestoreClassScope(parser);
  parser->symbol = NULL;
  parser->storage = STO(implicit);
  parser->found_void = false;
  parser->dimension_count = 0;
  parser->is_consteval = false;
  parser->is_constinit = false;
  parser->declarator_is_parameter_pack = false;
  parser->declarator_ellipsis_count = 0;
  parser->cxx_member_owner = NULL;
  parser->parsing_static_member = false;
  parser->template_substitution_source = NULL;
  parser->template_substitution_target = NULL;
  parser->enclosing_template_substitution_source = NULL;
  parser->enclosing_template_substitution_target = NULL;
  parser->member_alias_pattern_source = NULL;
  parser->cxx_member_definition = NULL;
  parser->qualifier_consumed_template_parameters = false;
  parser->cxx_qualified_friend_function = NULL;
  parser->cxx_qualified_definition_namespace = NULL;
  parser->parsing_friend_declaration = false;
  parser->parsing_direct_class_template = false;
  parser->placeholder_variable_constraint = NULL;
  if (parser->declarator_template_arguments != NULL) {
    VectorDeleteWithContents(parser->declarator_template_arguments,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
    parser->declarator_template_arguments = NULL;
  }
  VectorDestruct(&parser->stack);
  VectorInit(&parser->stack);
  AttributeListDestruct(&parser->pending_declaration_attributes);
  VectorInit(&parser->pending_declaration_attributes);
}

void TypeParserDestruct(TypeParser* parser) {
  TypeParserRestoreClassScope(parser);
  // Only frees the stack's backing array.  Any TypeRecords still referenced by
  // the stack are owned elsewhere (the combined result type) and must not be
  // freed here.
  if (parser->declarator_template_arguments != NULL) {
    VectorDeleteWithContents(parser->declarator_template_arguments,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
    parser->declarator_template_arguments = NULL;
  }
  VectorDestruct(&parser->stack);
  AttributeListDestruct(&parser->pending_declaration_attributes);
}

static void TypeParserPublishSubstitutionToSyntax(TypeParser* parser) {
  if (parser == NULL || parser->syntax == NULL) {
    return;
  }
  parser->syntax->template_substitution_source =
      parser->template_substitution_source;
  parser->syntax->template_substitution_target =
      parser->template_substitution_target;
  parser->syntax->enclosing_template_substitution_source =
      parser->enclosing_template_substitution_source;
  parser->syntax->enclosing_template_substitution_target =
      parser->enclosing_template_substitution_target;
}

TypeSubstitutionScope TypeParserPushTemplateSubstitution(
    TypeParser* parser, Struct* source, Struct* target) {
  TypeSubstitutionScope scope = {
      parser,
      parser != NULL ? parser->template_substitution_source : NULL,
      parser != NULL ? parser->template_substitution_target : NULL,
  };
  if (parser != NULL) {
    parser->template_substitution_source = source;
    parser->template_substitution_target = target;
    TypeParserPublishSubstitutionToSyntax(parser);
  }
  return scope;
}

void TypeParserPopTemplateSubstitution(TypeSubstitutionScope* scope) {
  if (scope == NULL || scope->parser == NULL) {
    return;
  }
  scope->parser->template_substitution_source = scope->source;
  scope->parser->template_substitution_target = scope->target;
  TypeParserPublishSubstitutionToSyntax(scope->parser);
  scope->parser = NULL;
}

// Mapping for token vs type for parsing a type specifier.
static struct {
  Token token;
  Type type;
} type_map[] = {
    {TOK(char), kTypeChar},         {TOK(char8_t), kTypeChar8},
    {TOK(char16_t), kTypeChar16},   {TOK(char32_t), kTypeChar32},
    {TOK(int), kTypeInt},           {TOK(int128), kTypeInt128},
    {TOK(short), kTypeShort},       {TOK(long), kTypeLong},
    {TOK(float), kTypeFloat},       {TOK(double), kTypeDouble},
    {TOK(class), kTypeStruct},      {TOK(struct), kTypeStruct},
    {TOK(union), kTypeUnion},
    {TOK(enum), kTypeEnum},         {TOK(void), kTypeVoid},
    {TOK(bool), kTypeBool},         {TOK(signed), kTypeSigned},
    {TOK(unsigned), kTypeUnsigned}, {TOK(auto), kTypeAuto},
    // C++ `wchar_t` is a distinct fundamental type (C keeps the stddef typedef).
    {TOK(wchar_t), kTypeWchar},
    {TOK(bad), kTypeImplicit},
};

TypeRecord* NewDecltypeReference(TypeRecord* expr_type, bool rvalue) {
  TypeRecord* base = TypeIsReference(expr_type) ? expr_type->next : expr_type;
  TypeRecord* ref = NewReferenceTypeRecord(kQualPlain, rvalue);
  TypeRecordChain(ref, base);
  ref->type = base->type;
  TypeRecordCalculateSize(ref);
  return ref;
}

// [expr.type]/2: a prvalue of cv-qualified non-class, non-array type has the
// unqualified type (`decltype(f())` is `int` for `const int f()`).
TypeRecord* NewDecltypePrvalueType(TypeRecord* expr_type) {
  TypeRecord* type = TypeRecordCopy(expr_type);
  if (type != NULL && !TypeIsStructOrUnion(type) && !TypeIsArray(type)) {
    SetQualifiers(type, GetQualifiers(type) & ~(kQualConst | kQualVolatile));
  }
  return type;
}

static TypeRecord* UnparenthesizedDecltypeEntityType(ASTNode* expr) {
  if (expr == NULL || (expr->flags & kASTParenthesized) != 0) {
    return NULL;
  }
  if (expr->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)expr)->symbol;
    return symbol != NULL ? symbol->type : NULL;
  }
  if (expr->op == AST_OP(dot) || expr->op == AST_OP(arrow)) {
    ASTNode* right = ((BinaryASTNode*)expr)->right;
    if (right != NULL && right->op == AST_OP(structmember)) {
      StructMember* member = ((StructMemberASTNode*)right)->member;
      if (member != NULL && member->symbol != NULL &&
          !member->is_member_function) {
        return member->symbol->type;
      }
    }
  }
  return NULL;
}

TypeRecord* TypeDeduceDecltypeAuto(ASTNode* expr) {
  if (expr == NULL) {
    return NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  }
  TypeRecord* entity_type = UnparenthesizedDecltypeEntityType(expr);
  if (entity_type != NULL) {
    return TypeRecordCopy(entity_type);
  }
  if (expr->type == NULL) {
    return NULL;
  }
  if (expr->value_category == kValueCategoryLvalue) {
    return NewDecltypeReference(expr->type, false);
  }
  if (expr->value_category == kValueCategoryXvalue) {
    return NewDecltypeReference(expr->type, true);
  }
  return NewDecltypePrvalueType(expr->type);
}

static bool TypeVectorContainsTemplateParameter(Vector* types) {
  if (types == NULL) {
    return false;
  }
  for (size_t i = 0; i < types->length; i++) {
    if (TypeContainsTemplateParameter((TypeRecord*)types->value.p[i])) {
      return true;
    }
  }
  return false;
}

static TypeRecord* ParseDaveInvokeResultType(TypeParser* parser) {
  LexNextToken(parser->lex);
  SyntaxNeedBracket(parser->syntax, TOK(lparen), TC(type));
  Vector type_args;
  Vector pack_flags;
  VectorInit(&type_args);
  VectorInit(&pack_flags);
  while (!LexLookingAt(parser->lex, TOK(rparen))) {
    parser->declarator_is_parameter_pack = false;
    TypeRecord* arg_type = TypeParserParseType(parser, true);
    Symbol* sym = TypeParserParseDeclarator(parser, arg_type);
    bool is_pack = sym->flags.is_parameter_pack;
    if (CompilerIsCXX() && LexMatch(parser->lex, TOK(ellipsis))) {
      is_pack = true;
    }
    TypeRecordIncRef(sym->type);
    VectorAppend(&type_args, sym->type);
    VectorAppend(&pack_flags, (void*)(intptr_t)is_pack);
    SymbolDelete(sym);
    if (!LexMatch(parser->lex, TOK(comma))) {
      break;
    }
  }
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type));
  bool defer = TypeVectorContainsTemplateParameter(&type_args) ||
               parser->syntax->parsing_template_declaration;
  TypeRecord* result = NULL;
  if (!defer) {
    result = CXXTypeTraitInvokeResultType(parser->syntax, &type_args);
  }
  if (result == NULL) {
    TypeRecord* placeholder =
        TypeRecordNewInvokeResultPlaceholderWithFlags(&type_args, &pack_flags);
    VectorDestructWithContents(
        &type_args, (VectorElementDestructor)TypeRecordDelete,
        /*free_element=*/false);
    VectorDestruct(&pack_flags);
    if (placeholder == NULL) {
      SyntaxError(parser->syntax, "Invalid invoke_result type");
      return NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
    }
    return placeholder;
  }
  VectorDestructWithContents(
      &type_args, (VectorElementDestructor)TypeRecordDelete,
      /*free_element=*/false);
  VectorDestruct(&pack_flags);
  return result;
}

static TypeRecord* ParseDaveCommonTypeType(TypeParser* parser) {
  LexNextToken(parser->lex);
  SyntaxNeedBracket(parser->syntax, TOK(lparen), TC(type));
  Vector type_args;
  VectorInit(&type_args);
  while (!LexLookingAt(parser->lex, TOK(rparen))) {
    TypeRecord* arg_type = TypeParserParseType(parser, true);
    Symbol* sym = TypeParserParseDeclarator(parser, arg_type);
    TypeRecordIncRef(sym->type);
    VectorAppend(&type_args, sym->type);
    SymbolDelete(sym);
    if (!LexMatch(parser->lex, TOK(comma))) {
      break;
    }
  }
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type));
  if (type_args.length != 2) {
    SyntaxError(parser->syntax, "Invalid common_type type");
    VectorDestructWithContents(
        &type_args, (VectorElementDestructor)TypeRecordDelete,
        /*free_element=*/false);
    return NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  }
  bool defer = TypeVectorContainsTemplateParameter(&type_args) ||
               parser->syntax->parsing_template_declaration;
  TypeRecord* result = NULL;
  if (!defer) {
    result = CXXTypeTraitCommonType(parser->syntax, &type_args);
  }
  if (result == NULL) {
    TypeRecord* placeholder = TypeRecordNewCommonTypePlaceholder(&type_args);
    VectorDestructWithContents(
        &type_args, (VectorElementDestructor)TypeRecordDelete,
        /*free_element=*/false);
    if (placeholder == NULL) {
      SyntaxError(parser->syntax, "Invalid common_type type");
      return NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
    }
    return placeholder;
  }
  VectorDestructWithContents(
      &type_args, (VectorElementDestructor)TypeRecordDelete,
      /*free_element=*/false);
  return result;
}

static bool MemberNamesNonType(StructMember* member) {
  if (member == NULL || member->symbol == NULL) {
    return false;
  }
  if (StorageIs(member->symbol->storage, STO(typedef))) {
    return false;
  }
  if (member->symbol->type != NULL &&
      TypeIsStructOrUnion(member->symbol->type) &&
      !TypeIsFunction(member->symbol->type)) {
    return false;
  }
  return true;
}

static bool TypeHasNonTypeMember(TypeRecord* type, String* name) {
  if (type == NULL || name == NULL) {
    return false;
  }
  // A specialization inherits static members from its bases
  // (`BasicStringField<FieldSpec<...>>::kAtMessageStart`). The primary
  // template does not list those members, so look at the concrete class,
  // bases included, before the origin.
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    StructMember* member = FindStructMemberWithAccessAndOffsetByName(
        type->info.struct_info, name->value, NULL, NULL, NULL);
    if (MemberNamesNonType(member)) {
      return true;
    }
  }
  if (type->template_origin != NULL && type->template_origin->type != NULL &&
      TypeIsStructOrUnion(type->template_origin->type) &&
      type->template_origin->type->info.struct_info != NULL) {
    StructMember* member =
        FindStructMember(type->template_origin->type->info.struct_info, name);
    if (MemberNamesNonType(member)) {
      return true;
    }
  }
  return false;
}

// `struct D : P::type` names a type even without `typename` ([temp.res]).
// A template type parameter is a typedef of an unknown type, so the ordinary
// identifier path would consume only `P` and leave `::type` as a declarator.
static bool TryParseTemplateParameterQualifiedType(TypeParser* parser,
                                                   Symbol* symbol,
                                                   TypeRecord** out) {
  if (!CompilerIsCXX() || parser == NULL || symbol == NULL || out == NULL ||
      !symbol->flags.is_template_type_parameter ||
      symbol->template_parameter_index < 0 ||
      !LexLookingAt(parser->lex, TOK(identifier))) {
    return false;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  bool nested = LexLookingAt(parser->lex, TOK(coloncolon));
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  if (!nested) {
    return false;
  }
  symbol->flags.used = true;
  LexNextToken(parser->lex);
  LexMatch(parser->lex, TOK(coloncolon));
  LexMatch(parser->lex, TOK(template));
  FullyQualifiedIdentifier member;
  FullyQualifiedIdentifierInit(&member);
  if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
          parser->syntax, &member, TC(decl)) ||
      member.components.length == 0) {
    SyntaxError(parser->syntax, "Expected nested type name");
    FullyQualifiedIdentifierDestruct(&member);
    *out = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
    return true;
  }
  TypeRecord* type = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
  type->template_parameter_index = symbol->template_parameter_index;
  TypeMutableDependent(type)->dependent_member_name =
      NewString(member.spelling.value);
  if (member.template_arguments.length > 0) {
    TypeMutableDependent(type)->dependent_member_template_arguments =
        NewVector();
    for (size_t i = 0; i < member.template_arguments.length; i++) {
      VectorAppend(
          TypeMutableDependent(type)->dependent_member_template_arguments,
          TemplateArgumentVectorCopy(member.template_arguments.value.p[i]));
    }
  }
  FullyQualifiedIdentifierDestruct(&member);
  *out = type;
  return true;
}

static TypeRecord* ParseCXXNestedTypeSuffix(TypeParser* parser,
                                            TypeRecord* result) {
  if (result == NULL || !LexLookingAt(parser->lex, TOK(coloncolon))) {
    return result;
  }
  // `(std::numeric_limits<T>::max)()` and `decltype(f())::value` name a
  // static data member, not a nested type.  Leave the `::` for the
  // expression parser.  Dependent types used to be the only case that
  // reached this check; a concrete decltype result needs it too.
  {
    LexCheckpoint peek;
    LexCheckpointSave(parser->lex, &peek);
    LexMatch(parser->lex, TOK(coloncolon));
    LexMatch(parser->lex, TOK(template));
    bool non_type = LexLookingAt(parser->lex, TOK(identifier)) &&
                    TypeHasNonTypeMember(result, &parser->lex->spelling);
    LexCheckpointRestore(parser->lex, &peek);
    LexCheckpointDestruct(&peek);
    if (non_type) {
      return result;
    }
  }
  if (!LexMatch(parser->lex, TOK(coloncolon))) {
    return result;
  }
  FullyQualifiedIdentifier member;
  FullyQualifiedIdentifierInit(&member);
  if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
          parser->syntax, &member, TC(type))) {
    SyntaxError(parser->syntax, "Expected nested type name after decltype");
    FullyQualifiedIdentifierDestruct(&member);
    return result;
  }

  // A concrete specialization can still report a template parameter because a
  // member alias pattern names the primary's parameters.  `Layout<int,
  // double>::WithStaticSizes<1, 0>` must look the alias up on that
  // specialization rather than staying a dependent member.
  Vector* class_args = result->template_arguments;
  if (class_args == NULL && TypeIsStructOrUnion(result) &&
      result->info.struct_info != NULL &&
      result->info.struct_info->tag_symbol != NULL &&
      result->info.struct_info->tag_symbol->type != NULL) {
    class_args = result->info.struct_info->tag_symbol->type->template_arguments;
  }
  bool concrete_class =
      TypeIsStructOrUnion(result) && class_args != NULL &&
      !TemplateArgumentVectorContainsTemplateParameter(class_args);
  if (!concrete_class &&
      (TypeDependentOf(result)->dependent_decltype_expr != NULL ||
       TypeContainsTemplateParameter(result))) {
    if (TypeDependentOf(result)->dependent_member_name != NULL) {
      StringDelete(TypeMutableDependent(result)->dependent_member_name);
    }
    TypeMutableDependent(result)->dependent_member_name =
        NewString(member.spelling.value);
    if (TypeDependentOf(result)->dependent_member_template_arguments != NULL) {
      VectorDeleteWithContents(
          TypeMutableDependent(result)->dependent_member_template_arguments,
          (VectorElementDestructor)TemplateArgumentVectorDelete,
          /*free_element=*/false);
    }
    TypeMutableDependent(result)->dependent_member_template_arguments =
        NewVector();
    for (size_t i = 0; i < member.template_arguments.length; i++) {
      VectorAppend(
          TypeMutableDependent(result)->dependent_member_template_arguments,
          TemplateArgumentVectorCopy(member.template_arguments.value.p[i]));
    }
    FullyQualifiedIdentifierDestruct(&member);
    return result;
  }

  TypeRecord* current = result;
  for (size_t i = 0; i < member.components.length; i++) {
    if (!TypeIsStructOrUnion(current) ||
        current->info.struct_info == NULL) {
      SyntaxError(parser->syntax, "Nested type name requires a class type");
      break;
    }
    StructMember* nested =
        FindStructMember(current->info.struct_info, member.components.value.p[i]);
    if (nested == NULL || nested->symbol == NULL ||
        nested->symbol->type == NULL ||
        (!StorageIs(nested->symbol->storage, STO(typedef)) &&
         !TypeIsStructOrUnion(nested->symbol->type))) {
      SyntaxError(parser->syntax, "Unknown nested type %s",
                  ((String*)member.components.value.p[i])->value);
      break;
    }
    Vector* template_args = member.template_arguments.value.p[i];
    TypeRecord* next = NULL;
    if (template_args != NULL && nested->symbol->flags.is_template &&
        SymbolExtraOf(nested->symbol)->alias_template != NULL &&
        !TypeIsStructOrUnion(nested->symbol->type)) {
      // `Layout<Ts...>::WithStaticSizes<1, 0, 4>` names a member alias.
      // The pattern also mentions the enclosing class parameters.  Instantiate
      // it against this specialization so those parameters are not left open.
      Struct* saved_source = parser->template_substitution_source;
      Struct* saved_target = parser->template_substitution_target;
      parser->template_substitution_target = current->info.struct_info;
      parser->template_substitution_source = NULL;
      if (current->template_origin != NULL &&
          current->template_origin->type != NULL &&
          TypeIsStructOrUnion(current->template_origin->type)) {
        parser->template_substitution_source =
            current->template_origin->type->info.struct_info;
      }
      Vector* copied_args = TemplateArgumentVectorCopy(template_args);
      next = InstantiateSimpleClassTemplate(parser, nested->symbol,
                                            copied_args);
      VectorDeleteWithContents(
          copied_args, (VectorElementDestructor)TemplateArgumentDelete,
          /*free_element=*/false);
      parser->template_substitution_source = saved_source;
      parser->template_substitution_target = saved_target;
    } else if (template_args != NULL && nested->symbol->flags.is_template &&
               TypeIsStructOrUnion(nested->symbol->type)) {
      Vector* copied_args = TemplateArgumentVectorCopy(template_args);
      next = InstantiateSimpleClassTemplate(parser, nested->symbol,
                                            copied_args);
      VectorDeleteWithContents(
          copied_args, (VectorElementDestructor)TemplateArgumentDelete,
          /*free_element=*/false);
    } else {
      Vector* owner_args = current->template_arguments;
      if (owner_args == NULL &&
          current->info.struct_info->tag_symbol != NULL &&
          current->info.struct_info->tag_symbol->type != NULL) {
        owner_args =
            current->info.struct_info->tag_symbol->type->template_arguments;
      }
      next = owner_args != NULL
                 ? SubstituteTemplateParameters(parser, nested->symbol->type,
                                                owner_args)
                 : TypeRecordCopy(nested->symbol->type);
    }
    if (next == NULL) {
      SyntaxError(parser->syntax, "Could not instantiate nested type %s",
                  ((String*)member.components.value.p[i])->value);
      break;
    }
    TypeRecordDelete(current);
    current = next;
  }
  FullyQualifiedIdentifierDestruct(&member);
  return current;
}

// Resolves an unparenthesized qualified data-member chain in decltype, such as
// `decltype(Message::_impl_.field_)`.  Such an operand denotes the final
// member's declared type even though it has no object expression.
static TypeRecord* TryParseCXXDecltypeNestedMember(TypeParser* parser) {
  if (!LexLookingAt(parser->lex, TOK(identifier))) {
    return NULL;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  String owner_name;
  StringInit(&owner_name, parser->lex->spelling.value);
  LexNextToken(parser->lex);
  if (!LexMatch(parser->lex, TOK(coloncolon)) ||
      !LexLookingAt(parser->lex, TOK(identifier))) {
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    StringDestruct(&owner_name);
    return NULL;
  }
  Symbol* owner = SyntaxFindSymbol(parser->syntax, &owner_name);
  if (owner == NULL) {
    owner = SyntaxFindTag(parser->syntax, &owner_name);
  }
  StringDestruct(&owner_name);
  TypeRecord* current_type = owner != NULL ? owner->type : NULL;
  while (current_type != NULL && TypeIsStructOrUnion(current_type) &&
         current_type->info.struct_info != NULL) {
    StructMember* member = FindStructMemberByName(
        current_type->info.struct_info, parser->lex->spelling.value);
    if (member == NULL || member->symbol == NULL ||
        member->symbol->type == NULL) {
      current_type = NULL;
      break;
    }
    current_type = member->symbol->type;
    LexNextToken(parser->lex);
    if (!LexMatch(parser->lex, TOK(dot))) {
      break;
    }
    if (!LexLookingAt(parser->lex, TOK(identifier))) {
      current_type = NULL;
      break;
    }
  }
  if (current_type == NULL ||
      !LexLookingAt(parser->lex, TOK(rparen))) {
    LexCheckpointRestore(parser->lex, &checkpoint);
    LexCheckpointDestruct(&checkpoint);
    return NULL;
  }
  LexCheckpointDestruct(&checkpoint);
  return TypeRecordCopy(current_type);
}

// Declared type of a class member named by an unparenthesized decltype
// operand.  A static variable template may be specialized with a different
// type (`template<> Traits Impl::value<int>`), which is the type decltype
// reports, not the primary template's type.
static TypeRecord* DeclaredMemberTypeForDecltype(Syntax* syntax,
                                                StructMember* member,
                                                Vector* template_arguments) {
  if (member == NULL || member->symbol == NULL ||
      member->symbol->type == NULL) {
    return NULL;
  }
  if (member->is_static &&
      SymbolExtraOf(member->symbol)->variable_template != NULL &&
      template_arguments != NULL &&
      !TemplateArgumentVectorContainsTemplateParameter(template_arguments)) {
    TypeRecord* specialized = TypeInstantiateVariableTemplateType(
        syntax, member->symbol, template_arguments);
    if (specialized != NULL) {
      return specialized;
    }
  }
  return TypeRecordCopy(member->symbol->type);
}

static TypeRecord* ParseCXXDecltypeSpecifier(TypeParser* parser) {
  LexNextToken(parser->lex);
  SyntaxNeedBracket(parser->syntax, TOK(lparen), TC(type));

  // `decltype(auto)` is a placeholder type: its deduction follows decltype
  // (value-category preserving) rules rather than template-argument deduction.
  if (LexLookingAt(parser->lex, TOK(auto))) {
    LexCheckpoint checkpoint;
    LexCheckpointSave(parser->lex, &checkpoint);
    LexNextToken(parser->lex);
    if (LexLookingAt(parser->lex, TOK(rparen))) {
      SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type));
      return NewTypeRecord(kTypeDecltypeAuto | kTypeAuto, kQualPlain);
    }
    // In C++23, `decltype(auto(expr))` names the type of an auto cast rather
    // than the `decltype(auto)` placeholder.  Restore the `auto` token and
    // parse the complete operand as an expression below.
    LexCheckpointRestore(parser->lex, &checkpoint);
  }

  TypeRecord* nested_member_type =
      TryParseCXXDecltypeNestedMember(parser);
  if (nested_member_type != NULL) {
    SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type));
    return nested_member_type;
  }

  // A generic lambda's operator() has invented template parameters even
  // when no enclosing template is being parsed.
  TypeRecord* function = compiler->current_function;
  bool dependent_context =
      parser->syntax->current_template_parameters != NULL ||
      (function != NULL && TypeIsFunction(function) &&
       FunctionExtraOf(&function->info.function)->template_parameters.length >
           0);
  bool parenthesized_expression = LexLookingAt(parser->lex, TOK(lparen));
  bool unparenthesized_identifier =
      !parenthesized_expression &&
      (LexLookingAt(parser->lex, TOK(identifier)) ||
       LexLookingAt(parser->lex, TOK(coloncolon)));
  // `decltype` takes a full expression, including the comma operator
  // (`decltype(probe(), T{})`).
  ASTNode* expr = SyntaxParseExpression(parser->syntax, TC(closebra));
  Symbol* declared_symbol = NULL;
  bool defer_unparenthesized_entity = false;
  if (unparenthesized_identifier && expr != NULL &&
      expr->op == AST_OP(identifier)) {
    declared_symbol = ((IdentifierASTNode*)expr)->symbol;
    if (declared_symbol != NULL &&
        dependent_context &&
        (declared_symbol->flags.invented ||
         declared_symbol->type == NULL ||
         TypeIsUnknown(declared_symbol->type) ||
         TypeContainsTemplateParameter(declared_symbol->type) ||
         TypeContainsAuto(declared_symbol->type))) {
      // The declared type of a dependent unparenthesized id-expression cannot
      // be known until substitution.  An `auto` local is not deduced while its
      // initializer is dependent (`auto t = std::tie(a, b)`), so copying that
      // placeholder here would instantiate `Hash<decltype(t)>` as
      // `Hash<auto>`.  The name itself may not mention a template parameter,
      // so retain the operand even when the usual dependent-expression check
      // does not fire.
      expr->flags |= kASTUnparenthesizedDecltypeEntity;
      defer_unparenthesized_entity = true;
      declared_symbol = NULL;
    }
  }
  if (!parenthesized_expression && expr != NULL &&
      expr->op == AST_OP(pack_index)) {
    // [dcl.type.decltype]: an unparenthesized pack-index-expression names the
    // selected entity's declared type. Preserve that distinction while its
    // dependent operand is deferred and re-evaluated during instantiation.
    expr->flags |= kASTUnparenthesizedDecltypeEntity;
  }
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type));

  TypeRecord* result = NULL;
  if (declared_symbol != NULL) {
    Vector* id_template_arguments =
        expr->op == AST_OP(identifier)
            ? ((IdentifierASTNode*)expr)->template_arguments
            : NULL;
    if (SymbolExtraOf(declared_symbol)->variable_template != NULL &&
        id_template_arguments != NULL &&
        !TemplateArgumentVectorContainsTemplateParameter(
            id_template_arguments)) {
      result = TypeInstantiateVariableTemplateType(
          parser->syntax, declared_symbol, id_template_arguments);
    }
    if (result == NULL) {
      result = TypeRecordCopy(declared_symbol->type);
    }
  } else if (dependent_context &&
             expr != NULL &&
             (defer_unparenthesized_entity ||
              DependentExpressionContainsTemplateParameter(expr))) {
    // A pack expansion such as `decltype(Or({Trait<Ts>()()...}))` cannot be
    // overload-resolved until the pack is expanded against concrete
    // arguments.  Analyzing it now diagnoses a false "no matching overload"
    // and mutates the operand so later substitution cannot recover.
    result = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
    TypeMutableDependent(result)->dependent_decltype_expr = expr;
    expr = NULL;
  } else {
    // decltype's operand is unevaluated: declaration-only function templates
    // such as std::declval / SFINAE probes must not require a function body.
    compiler->speculative_template_instantiation_depth++;
    ASTNode* saved_operand = compiler->decltype_operand;
    compiler->decltype_operand = expr;
    expr = AnalyzeExpression(expr);
    compiler->decltype_operand = saved_operand;
    compiler->speculative_template_instantiation_depth--;
    if (expr == NULL || expr->type == NULL) {
      SyntaxError(parser->syntax, "Invalid expression in decltype");
      result = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
    } else if (!parenthesized_expression &&
               (expr->op == AST_OP(structmember) ||
                ((expr->op == AST_OP(dot) || expr->op == AST_OP(arrow)) &&
                 ((BinaryASTNode*)expr)->right != NULL &&
                 ((BinaryASTNode*)expr)->right->op == AST_OP(structmember)))) {
      // [dcl.type.decltype]: an unparenthesized class member access names the
      // member's declared type, not an lvalue reference and not the cv the
      // object expression added.  `decltype(tm.tm_gmtoff)` is `long` even when
      // `tm` is `const tm&`.
      StructMemberASTNode* member_node =
          expr->op == AST_OP(structmember)
              ? (StructMemberASTNode*)expr
              : (StructMemberASTNode*)((BinaryASTNode*)expr)->right;
      if (member_node->member != NULL && member_node->member->symbol != NULL &&
          member_node->member->symbol->type != NULL) {
        result = DeclaredMemberTypeForDecltype(parser->syntax,
                                               member_node->member,
                                               member_node->template_arguments);
      } else if (expr->value_category == kValueCategoryLvalue) {
        result = NewDecltypeReference(expr->type, false);
      } else if (expr->value_category == kValueCategoryXvalue) {
        result = NewDecltypeReference(expr->type, true);
      } else {
        result = NewDecltypePrvalueType(expr->type);
      }
    } else if (!parenthesized_expression && expr->op == AST_OP(identifier) &&
               ((IdentifierASTNode*)expr)->symbol != NULL &&
               SymbolExtraOf(((IdentifierASTNode*)expr)->symbol)
                       ->variable_template != NULL &&
               ((IdentifierASTNode*)expr)->template_arguments != NULL &&
               !TemplateArgumentVectorContainsTemplateParameter(
                   ((IdentifierASTNode*)expr)->template_arguments)) {
      result = TypeInstantiateVariableTemplateType(
          parser->syntax, ((IdentifierASTNode*)expr)->symbol,
          ((IdentifierASTNode*)expr)->template_arguments);
      if (result == NULL) {
        result = TypeRecordCopy(((IdentifierASTNode*)expr)->symbol->type);
      }
    } else if (expr->value_category == kValueCategoryLvalue) {
      result = NewDecltypeReference(expr->type, false);
    } else if (expr->value_category == kValueCategoryXvalue) {
      result = NewDecltypeReference(expr->type, true);
    } else {
      result = NewDecltypePrvalueType(expr->type);
    }
    if (result != NULL &&
        dependent_context &&
        (TypeIsUnknown(expr->type) ||
         TypeContainsTemplateParameter(expr->type) ||
         DependentExpressionContainsTemplateParameter(expr))) {
      if (TypeDependentOf(result)->dependent_member_name != NULL) {
        StringDelete(TypeMutableDependent(result)->dependent_member_name);
        TypeMutableDependent(result)->dependent_member_name = NULL;
      }
      if (TypeDependentOf(result)->dependent_member_template_arguments !=
          NULL) {
        VectorDeleteWithContents(
            TypeMutableDependent(result)->dependent_member_template_arguments,
            (VectorElementDestructor)TemplateArgumentVectorDelete,
            /*free_element=*/false);
        TypeMutableDependent(result)->dependent_member_template_arguments =
            NULL;
      }
      TypeMutableDependent(result)->dependent_decltype_expr = expr;
      expr = NULL;
    }
  }
  if (expr != NULL) {
    ASTNodeDelete(expr);
  }
  if (result == NULL) {
    SyntaxError(parser->syntax, "Invalid decltype specifier");
    result = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  }
  return ParseCXXNestedTypeSuffix(parser, result);
}

// A class template pattern's dependent base can name the pattern itself
// (`__make_index_sequence<N - 1, ...>`), so the base graph may be cyclic.
static TypeRecord* FindInheritedInjectedClassTypeVisit(Struct* owner,
                                                       String* name,
                                                       Vector* visited) {
  if (owner == NULL || name == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < visited->length; i++) {
    if (visited->value.p[i] == owner) {
      return NULL;
    }
  }
  VectorAppend(visited, owner);
  for (size_t i = 0; i < owner->bases.length; i++) {
    CXXBaseSpecifier* base = owner->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (CurrentClassNameMatchesTypeName(base->type->info.struct_info, name)) {
      return base->type;
    }
    TypeRecord* found = FindInheritedInjectedClassTypeVisit(
        base->type->info.struct_info, name, visited);
    if (found != NULL) {
      return found;
    }
  }
  if (CurrentClassNameMatchesTypeName(owner, name) &&
      owner->tag_symbol != NULL) {
    return owner->tag_symbol->type;
  }
  return NULL;
}

TypeRecord* FindInheritedInjectedClassType(Struct* owner, String* name) {
  Vector visited;
  VectorInit(&visited);
  TypeRecord* found = FindInheritedInjectedClassTypeVisit(owner, name, &visited);
  VectorDestruct(&visited);
  return found;
}

Symbol* FindInheritedInjectedClassName(Struct* owner, String* name) {
  TypeRecord* type = FindInheritedInjectedClassType(owner, name);
  if (type != NULL && TypeIsStructOrUnion(type) &&
      type->info.struct_info != NULL &&
      type->info.struct_info->tag_symbol != NULL) {
    return type->info.struct_info->tag_symbol;
  }
  return NULL;
}

bool CurrentClassNameMatchesTypeName(Struct* owner, String* name) {
  if (!CompilerIsCXX() || owner == NULL || owner->tag_name == NULL ||
      name == NULL) {
    return false;
  }
  return CXXClassNameMatchesUnqualifiedTemplateName(owner->tag_name, name);
}

// The class whose members are currently being parsed.  While a class body is
// parsed the owner lives on the TypeParser, but a member function *body* parses
// its local declarations through freshly-initialized TypeParsers that do not
// carry it; recover it from the member function then in flight (which does, via
// cxx_member_owner) so a self-type reference inside the body still resolves.
Struct* CurrentClassBeingParsed(TypeParser* parser) {
  if (parser != NULL && parser->cxx_member_owner != NULL) {
    return parser->cxx_member_owner;
  }
  // Only consult the current function while genuinely parsing statements inside
  // a function body (block scope): `compiler->current_function` is not cleared
  // between top-level declarations, so at file scope it may still point at the
  // last member function parsed, which would spuriously match a namespace-scope
  // use of that class's name (e.g. in an alias `using A = ThatClass<...>;`).
  if (parser != NULL && parser->context == kParsingBlockScope &&
      compiler->current_function != NULL &&
      TypeIsFunction(compiler->current_function)) {
    Struct* owner =
        compiler->current_function->info.function.cxx_member_owner;
    // A lambda call operator is a member of the invented closure class.
    // Names such as `Impl` in `const_cast<Impl*>(this)` inside `[this]()
    // {...}` must resolve to the enclosing class, which is still recorded
    // on cxx_class_head while that class's inline member body is parsed.
    if (owner != NULL && owner->tag_symbol != NULL &&
        owner->tag_symbol->flags.invented && parser->syntax != NULL &&
        parser->syntax->cxx_class_head != NULL) {
      return parser->syntax->cxx_class_head;
    }
    if (owner != NULL) {
      return owner;
    }
  }
  // Fall back to the class whose base-clause/body is currently being parsed.
  // Nested template-argument parsing (e.g. a self-template-id inside a base
  // specifier like `base<subrange<I, S> >`) spins up fresh TypeParsers that do
  // not carry cxx_member_owner, so recover the enclosing class from the syntax
  // state instead.
  if (parser != NULL && parser->syntax != NULL &&
      parser->syntax->cxx_class_head != NULL) {
    return parser->syntax->cxx_class_head;
  }
  return NULL;
}

// A class template named without arguments is a placeholder for class template
// argument deduction in a declaration (`Box b(a);`).  Inside a template
// declaration the name is left alone except in a block-scope declaration of a
// function body, where deduction runs when the body is instantiated.  The
// injected-class-name of an enclosing class names that specialization instead.
static bool CXXBareTemplateNameIsPlaceholder(TypeParser* parser,
                                             Symbol* symbol) {
  if (!parser->syntax->parsing_template_declaration) {
    return true;
  }
  if (parser->context != kParsingBlockScope || symbol == NULL) {
    return false;
  }
  for (Struct* owner = CurrentClassBeingParsed(parser); owner != NULL;
       owner = StructScopeParent(owner)) {
    if (owner->tag_symbol == symbol ||
        (owner->tag_symbol != NULL && owner->tag_symbol->type != NULL &&
         owner->tag_symbol->type->template_origin == symbol)) {
      return false;
    }
  }
  return true;
}

// Nested types of the class currently being declared or whose out-of-line
// member is being defined (`ElementwiseSwapPolicy` in
// `void Storage<T>::SwapN(ElementwiseSwapPolicy, ...)`).  Ordinary lookup
// does not see those members once the class body is closed.
static Symbol* FindCurrentClassNestedType(TypeParser* parser, String* name) {
  if (!CompilerIsCXX() || parser == NULL || name == NULL) {
    return NULL;
  }
  for (Struct* owner = CurrentClassBeingParsed(parser); owner != NULL;
       owner = StructScopeParent(owner)) {
    StructMember* member = FindStructMember(owner, name);
    if (member != NULL && member->symbol != NULL &&
        member->symbol->type != NULL &&
        (StorageIs(member->symbol->storage, STO(typedef)) ||
         SymbolIsTagSymbol(member->symbol))) {
      return member->symbol;
    }
    // A data member may hide a nested type of the same name
    // (`union U { ... } U;`).  Type lookup still finds the nested type.
    if (member != NULL && !StructMemberIsNestedType(member)) {
      for (size_t i = 0; i < owner->members.length; i++) {
        StructMember* candidate = owner->members.value.p[i];
        if (StructMemberIsNestedType(candidate) &&
            candidate->symbol != NULL &&
            StringEqual(&candidate->symbol->name, name->value)) {
          return candidate->symbol;
        }
      }
    }
    if (member != NULL && member->symbol != NULL &&
        (!member->is_member_function ||
         !TypeIsFunction(member->symbol->type) ||
         !member->symbol->type->info.function.is_constructor)) {
      return NULL;
    }
    Symbol* injected = FindInheritedInjectedClassName(owner, name);
    if (injected != NULL) {
      return injected;
    }
  }
  return NULL;
}

// In `struct D : Base<int> { Base& f(); }`, ordinary symbol lookup can
// find the namespace template. Its bare name instead denotes the inherited
// specialization. Keep the base's type, including its template arguments.
static TypeRecord* InheritedTemplateType(TypeParser* parser, Symbol* symbol,
                                         String* name, Vector* args) {
  if (args != NULL || !symbol->flags.is_template ||
      symbol->flags.is_template_parameter || !TypeIsStructOrUnion(symbol->type)) {
    return NULL;
  }
  for (Struct* owner = CurrentClassBeingParsed(parser); owner != NULL;
       owner = StructScopeParent(owner)) {
    TypeRecord* base = FindInheritedInjectedClassType(owner, name);
    if (base != NULL && !TypeContainsTemplateParameter(base)) {
      return base;
    }
  }
  return NULL;
}

static bool StructIsWithinClassTemplatePattern(Struct* str);
static bool ClassTemplateIdIsConcrete(TypeParser* parser, Symbol* symbol,
                                      Vector* args);

TypeRecord* ParseCurrentClassTemplateType(TypeParser* parser,
                                                 String* name) {
  Struct* owner = CurrentClassBeingParsed(parser);
  while (owner != NULL) {
    if (CurrentClassNameMatchesTypeName(owner, name) &&
        owner->tag_symbol != NULL && owner->tag_symbol->type != NULL &&
        TypeIsStructOrUnion(owner->tag_symbol->type)) {
      break;
    }
    owner = StructScopeParent(owner);
  }
  if (owner == NULL) {
    return NULL;
  }
  LexNextToken(parser->lex);
  Vector* args = NULL;
  if (LexLookingAt(parser->lex, TOK(less))) {
    args = SyntaxParseTemplateArgumentList(parser->syntax, TC(decl));
  }
  TypeRecord* type_record = TypeRecordCopy(owner->tag_symbol->type);
  if (args != NULL) {
    // Inside a partial specialization, the owner's tag is the specialization
    // itself (whose struct is not marked is_template), so using it as the
    // template origin would prevent InstantiateSimpleClassTemplate from
    // choosing the right specialization for a *different* argument list (e.g.
    // the recursive member `storage<I + 1, Rest...>` inside
    // `storage<I, T, Rest...>`). Resolve the primary class template by name and
    // use it as the origin so such references instantiate correctly.
    Symbol* template_origin = owner->tag_symbol;
    Symbol* primary = SyntaxFindSymbol(parser->syntax, name);
    // In an explicit specialization the name finds the injected-class-name
    // alias, whose target is the primary.
    if (primary != NULL && !primary->flags.is_template &&
        SymbolExtraOf(primary)->alias_target != NULL) {
      primary = SymbolExtraOf(primary)->alias_target;
    }
    if (primary != NULL && primary->flags.is_template &&
        primary->type != NULL && TypeIsStructOrUnion(primary->type) &&
        primary->type->info.struct_info != NULL &&
        primary->type->info.struct_info->is_template) {
      template_origin = primary;
      // Inside an explicit specialization (`template <> struct H<N>`),
      // `H<void>` names another specialization of the primary, not the class
      // being defined.
      if (!StructIsWithinClassTemplatePattern(owner) &&
          ClassTemplateIdIsConcrete(parser, primary, args) &&
          !TemplateArgumentVectorEqual(
              owner->tag_symbol->type->template_arguments, args)) {
        TypeRecordDelete(type_record);
        type_record = InstantiateSimpleClassTemplate(parser, primary, args);
        VectorDeleteWithContents(
            args, (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
        return type_record;
      }
    }
    type_record->template_origin = template_origin;
    type_record->template_arguments = args;
    args = NULL;
  }
  if (args != NULL) {
    VectorDeleteWithContents(args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  return type_record;
}

static bool CurrentClassTemplateNameStartsType(TypeParser* parser) {
  if (!CompilerIsCXX() || parser == NULL ||
      !LexLookingAt(parser->lex, TOK(identifier))) {
    return false;
  }
  String name;
  StringInit(&name, parser->lex->spelling.value);
  Struct* owner = CurrentClassBeingParsed(parser);
  while (owner != NULL) {
    if (CurrentClassNameMatchesTypeName(owner, &name) &&
        owner->tag_symbol != NULL && owner->tag_symbol->type != NULL &&
        TypeIsStructOrUnion(owner->tag_symbol->type)) {
      StringDestruct(&name);
      return true;
    }
    owner = StructScopeParent(owner);
  }
  StringDestruct(&name);
  return false;
}

// Returns true if `type` (recursively, including template arguments, array
// bounds, and dependent-member paths) references a template parameter whose
// index is at or beyond `threshold`.  Used to detect a self-qualified type such
// as `EnclosingClass<..., MemberTemplateParam, ...>::member` inside a member
// function template: a parameter introduced by the *member* template has an
// index past the enclosing class's own parameters, which proves the prefix is a
// *different* specialization (a member of an unknown specialization) rather than
// the current instantiation.
static bool TypeReferencesTemplateParameterAtLeast(TypeRecord* type,
                                                   int threshold);

static bool TemplateArgumentReferencesTemplateParameterAtLeast(
    TemplateArgument* arg, int threshold) {
  if (arg == NULL) {
    return false;
  }
  if (arg->template_parameter_index >= threshold) {
    return true;
  }
  if (arg->type != NULL &&
      TypeReferencesTemplateParameterAtLeast(arg->type, threshold)) {
    return true;
  }
  if (arg->pack_arguments != NULL) {
    for (size_t i = 0; i < arg->pack_arguments->length; i++) {
      if (TemplateArgumentReferencesTemplateParameterAtLeast(
              arg->pack_arguments->value.p[i], threshold)) {
        return true;
      }
    }
  }
  return false;
}

static bool TypeReferencesTemplateParameterAtLeast(TypeRecord* type,
                                                   int threshold) {
  if (type == NULL) {
    return false;
  }
  if (type->template_parameter_index >= threshold) {
    return true;
  }
  if (type->template_origin != NULL &&
      type->template_origin->flags.is_template_template_parameter &&
      type->template_origin->template_parameter_index >= threshold) {
    return true;
  }
  if (TypeIsArray(type) &&
      type->info.array.template_parameter_index >= threshold) {
    return true;
  }
  if (type->template_arguments != NULL) {
    for (size_t i = 0; i < type->template_arguments->length; i++) {
      if (TemplateArgumentReferencesTemplateParameterAtLeast(
              type->template_arguments->value.p[i], threshold)) {
        return true;
      }
    }
  }
  if (TypeDependentOf(type)->dependent_member_template_arguments != NULL) {
    for (size_t i = 0;
         i < TypeDependentOf(type)->dependent_member_template_arguments->length;
         i++) {
      Vector* component_args =
          TypeDependentOf(type)
              ->dependent_member_template_arguments->value.p[i];
      if (component_args == NULL) {
        continue;
      }
      for (size_t j = 0; j < component_args->length; j++) {
        if (TemplateArgumentReferencesTemplateParameterAtLeast(
                component_args->value.p[j], threshold)) {
          return true;
        }
      }
    }
  }
  return TypeReferencesTemplateParameterAtLeast(type->next, threshold);
}

static TypeRecord* BuildDependentMemberTemplateTypename(
    TypeParser* parser, FullyQualifiedIdentifier* name,
    bool require_member_template_id) {
  if (parser == NULL || name == NULL ||
      parser->syntax->current_template_parameters == NULL ||
      name->components.length < 2 ||
      name->template_arguments.length != name->components.length) {
    return NULL;
  }

  String* base_name = name->components.value.p[0];
  Symbol* base = SyntaxFindSymbol(parser->syntax, base_name);
  TypeRecord* base_type = NULL;
  int base_template_parameter_index = -1;
  if (base != NULL && base->flags.is_template_parameter &&
      base->flags.is_template_type_parameter &&
      base->template_parameter_index >= 0) {
    base_template_parameter_index = base->template_parameter_index;
  } else if (base != NULL && StorageIs(base->storage, STO(typedef)) &&
             base->type != NULL && TypeContainsTemplateParameter(base->type)) {
    base_type = base->type;
  } else {
    return NULL;
  }

  bool has_member_template_id = false;
  for (size_t i = 1; i < name->components.length; i++) {
    if (name->template_arguments.value.p[i] != NULL) {
      has_member_template_id = true;
      break;
    }
  }
  if (require_member_template_id && !has_member_template_id) {
    return NULL;
  }

  String encoded_name;
  StringInit(&encoded_name, NULL);
  Vector* component_args = NewVector();
  if (base_type != NULL &&
      TypeDependentOf(base_type)->dependent_member_name != NULL) {
    StringAppendString(&encoded_name,
                       TypeDependentOf(base_type)->dependent_member_name);
    size_t old_component_count = 1;
    for (const char* cursor =
             TypeDependentOf(base_type)->dependent_member_name->value;
         cursor[0] != '\0'; cursor++) {
      if (cursor[0] == ':' && cursor[1] == ':') {
        old_component_count++;
        cursor++;
      }
    }
    if (TypeDependentOf(base_type)->dependent_member_template_arguments !=
        NULL) {
      for (size_t i = 0; i < TypeDependentOf(base_type)
                                 ->dependent_member_template_arguments->length;
           i++) {
        Vector* old_args =
            TypeDependentOf(base_type)
                ->dependent_member_template_arguments->value.p[i];
        VectorAppend(component_args, TemplateArgumentVectorCopy(old_args));
      }
    }
    while (component_args->length < old_component_count) {
      VectorAppend(component_args, NULL);
    }
  }
  for (size_t i = 1; i < name->components.length; i++) {
    if (encoded_name.length != 0) {
      StringAppend(&encoded_name, "::");
    }
    StringAppendString(&encoded_name, name->components.value.p[i]);
    VectorAppend(component_args, TemplateArgumentVectorCopy(
                                     name->template_arguments.value.p[i]));
  }

  TypeRecord* type = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
  if (base_type != NULL) {
    TypeRecordDelete(type);
    type = TypeRecordCopy(base_type);
  } else {
    type->template_parameter_index = base_template_parameter_index;
  }
  if (TypeDependentOf(type)->dependent_member_name != NULL) {
    StringDelete(TypeMutableDependent(type)->dependent_member_name);
  }
  TypeMutableDependent(type)->dependent_member_name =
      NewString(encoded_name.value);
  if (TypeDependentOf(type)->dependent_member_template_arguments != NULL) {
    VectorDeleteWithContents(
        TypeMutableDependent(type)->dependent_member_template_arguments,
        (VectorElementDestructor)TemplateArgumentVectorDelete,
        /*free_element=*/false);
  }
  TypeMutableDependent(type)->dependent_member_template_arguments =
      component_args;
  StringDestruct(&encoded_name);
  return type;
}

// `typename Class<T>::member` in an out-of-line member of `Class` names the
// current instantiation.  The arguments are the class's own parameters, so the
// member typedef can be copied from the class template instead of left as an
// unknown type that will not match the in-class declaration.
static bool TemplateArgumentIsIdentityParameter(TemplateArgument* arg,
                                               TemplateParameter* param) {
  if (arg == NULL || param == NULL || arg->kind != param->kind) {
    return false;
  }
  if (param->kind == kTemplateParameterType) {
    return arg->type != NULL &&
           arg->type->template_parameter_index == param->index &&
           TypeDependentOf(arg->type)->dependent_member_name == NULL;
  }
  return arg->template_parameter_index == param->index &&
         arg->dependent_expr == NULL;
}

bool TemplateArgumentsAreIdentity(Vector* args, Symbol* templ) {
  if (args == NULL || templ == NULL || templ->type == NULL ||
      !TypeIsStructOrUnion(templ->type) ||
      templ->type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = templ->type->info.struct_info;
  if (str->template_parameters.length != args->length) {
    return false;
  }
  for (size_t i = 0; i < args->length; i++) {
    if (!TemplateArgumentIsIdentityParameter(
            args->value.p[i], str->template_parameters.value.p[i])) {
      return false;
    }
  }
  return true;
}

static bool TemplateArgumentIsParameterAt(TemplateArgument* arg, int index) {
  if (arg == NULL) {
    return false;
  }
  if (arg->kind == kTemplateParameterType) {
    return arg->type != NULL && arg->type->template_parameter_index == index &&
           TypeDependentOf(arg->type)->dependent_member_name == NULL;
  }
  return arg->template_parameter_index == index && arg->dependent_expr == NULL;
}

Symbol* EnclosingClassTemplateForOtherSpecialization(Struct* owner,
                                                     Vector* args) {
  if (owner == NULL || owner->tag_symbol == NULL || args == NULL) {
    return NULL;
  }
  // A partial specialization's parameters are not its template's arguments:
  // inside `S<T*>`, `S<T>` is another specialization, and even `S<T*>` is
  // chosen among the primary's specializations at instantiation.
  if (owner->partial_specialization_primary != NULL) {
    return owner->partial_specialization_primary;
  }
  bool defined = owner->is_template && owner->template_parameters.length > 0;
  if (defined) {
    if (TemplateArgumentsAreIdentity(args, owner->tag_symbol)) {
      return NULL;
    }
  } else {
    // The body is still being parsed: the class's own parameters are the last
    // ones in scope.
    int first = owner->defining_template_scope_count - (int)args->length;
    if (owner->defining_template_scope_count <= 0 || first < 0) {
      return NULL;
    }
    bool identity = true;
    for (size_t i = 0; i < args->length && identity; i++) {
      identity = TemplateArgumentIsParameterAt(args->value.p[i],
                                               first + (int)i);
    }
    if (identity) {
      return NULL;
    }
  }
  Symbol* templ = owner->tag_symbol;
  if (templ->type != NULL && templ->type->template_origin != NULL) {
    templ = templ->type->template_origin;
  }
  return templ;
}

/* `Class<Args>::template alias<More>::member` looks up `alias` as a primary
 * alias template.  That alias's pattern is a class (`allocator_traits<...>`),
 * so identity-checking `More` against the pattern class's parameters can
 * succeed by index and return the pattern's `member` (`Alloc::pointer`)
 * instead of `alias<More>::member`.  Rewind to the real class template and
 * keep the alias tail (`rebind_traits::pointer`). */
static bool QualifiedNameClassBeforeAlias(Syntax* syntax,
                                          FullyQualifiedIdentifier* name,
                                          size_t alias_index,
                                          size_t* class_index,
                                          Symbol** class_symbol) {
  if (syntax == NULL || name == NULL || alias_index == 0 ||
      class_index == NULL || class_symbol == NULL) {
    return false;
  }
  for (size_t i = alias_index; i > 0;) {
    i--;
    FullyQualifiedIdentifier prefix;
    FullyQualifiedIdentifierInit(&prefix);
    prefix.absolute = name->absolute;
    prefix.is_qualified = name->absolute || i > 0;
    for (size_t j = 0; j <= i; j++) {
      String* component = name->components.value.p[j];
      if (prefix.spelling.length != 0 || prefix.absolute) {
        StringAppend(&prefix.spelling, "::");
      }
      StringAppendString(&prefix.spelling, component);
      VectorAppend(&prefix.components, NewString(component->value));
      if (j < name->template_arguments.length) {
        VectorAppend(&prefix.template_arguments,
                     TemplateArgumentVectorCopy(
                         name->template_arguments.value.p[j]));
      } else {
        VectorAppend(&prefix.template_arguments, NULL);
      }
    }
    Symbol* found = SyntaxFindQualifiedSymbol(syntax, &prefix);
    FullyQualifiedIdentifierDestruct(&prefix);
    // Class templates are stored as typedef symbols.  An alias template also
    // has alias_template set; stop on the class that owns the alias.
    if (found != NULL && found->flags.is_template &&
        SymbolExtraOf(found)->alias_template == NULL) {
      *class_index = i;
      *class_symbol = found;
      return true;
    }
  }
  return false;
}

static bool ParsingWithinClass(TypeParser* parser, Struct* str) {
  for (Struct* owner = CurrentClassBeingParsed(parser); owner != NULL;
       owner = StructScopeParent(owner)) {
    if (owner == str) {
      return true;
    }
  }
  return false;
}

static TypeRecord* CurrentInstantiationMemberType(TypeParser* parser,
                                                  Symbol* origin, Vector* args,
                                                  String* member_name) {
  if (!TemplateArgumentsAreIdentity(args, origin) || member_name == NULL) {
    return NULL;
  }
  // Identity arguments name the primary (`DefaultValue<T>::ValueProducer`).
  // Only a member whose type does not mention a template parameter is safe
  // to copy.  Dependent members stay as `Class<Args>::member`.
  Struct* primary = origin->type->info.struct_info;
  // Identity is checked by parameter index, so outside the class template
  // `Pick<T>::type` in `template <class T> f()` also matches.  There the
  // arguments are f's parameters and a partial or explicit specialization of
  // Pick may supply a different member, so only the primary's own definition
  // is the current instantiation.
  if (!ParsingWithinClass(parser, primary)) {
    return NULL;
  }
  StructMember* member = FindStructMember(primary, member_name);
  if (member == NULL || member->symbol == NULL ||
      member->symbol->type == NULL) {
    return NULL;
  }
  if (!StorageIs(member->symbol->storage, STO(typedef)) &&
      !SymbolIsTagSymbol(member->symbol)) {
    return NULL;
  }
  // `typedef T type` inside `type_identity<T>` still names a template
  // parameter.  Copying it turns `type_identity<T>::type*` into `T*` and
  // makes that constructor indistinguishable from `f(T*, T*)`.
  if (TypeContainsTemplateParameter(member->symbol->type)) {
    return NULL;
  }
  return TypeRecordCopy(member->symbol->type);
}

/* `ClassTemplate<Args>::member` used as a type (a base-specifier, alias, or
 * other type-id) without a leading `typename`.  C++ treats a base-specifier as
 * a type context, so Abseil's
 * `struct is_detected : is_detected_impl<void, Op, Args...>::type` is valid.
 * Represent it as a deferred `origin + arguments + member` type so instantiation
 * can look up `::member` once the arguments are concrete. */
static TypeRecord* TryBuildDependentTemplateIdMemberType(
    TypeParser* parser, FullyQualifiedIdentifier* name) {
  if (parser == NULL || name == NULL || !CompilerIsCXX() ||
      name->components.length < 2 ||
      name->template_arguments.length < name->components.length - 1) {
    return NULL;
  }
  size_t base_index = name->components.length - 2;
  if (base_index >= name->template_arguments.length) {
    return NULL;
  }
  Vector* parsed_args = name->template_arguments.value.p[base_index];
  if (parsed_args == NULL) {
    return NULL;
  }
  FullyQualifiedIdentifier prefix;
  FullyQualifiedIdentifierInit(&prefix);
  prefix.absolute = name->absolute;
  prefix.is_qualified = prefix.absolute || base_index > 0;
  for (size_t i = 0; i <= base_index; i++) {
    String* component = name->components.value.p[i];
    if (prefix.spelling.length != 0 || prefix.absolute) {
      StringAppend(&prefix.spelling, "::");
    }
    StringAppendString(&prefix.spelling, component);
    VectorAppend(&prefix.components, NewString(component->value));
    VectorAppend(&prefix.template_arguments,
                 TemplateArgumentVectorCopy(
                     name->template_arguments.value.p[i]));
  }
  Symbol* base = SyntaxFindQualifiedSymbol(parser->syntax, &prefix);
  FullyQualifiedIdentifierDestruct(&prefix);
  if ((base == NULL || !base->flags.is_template) && base_index == 0 &&
      !name->absolute) {
    // `W<char>::type` inside `W<T>`, whose name is not yet a template.
    String* prefix_name = name->components.value.p[0];
    for (Struct* owner = CurrentClassBeingParsed(parser); owner != NULL;
         owner = StructScopeParent(owner)) {
      if (CurrentClassNameMatchesTypeName(owner, prefix_name)) {
        base = EnclosingClassTemplateForOtherSpecialization(owner,
                                                            parsed_args);
        break;
      }
    }
    if (base == NULL) {
      return NULL;
    }
  } else if (base == NULL || !base->flags.is_template) {
    return NULL;
  }
  String* member_name = name->components.value.p[name->components.length - 1];
  TypeRecord* type = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
  type->template_origin = base;
  type->template_arguments = TemplateArgumentVectorCopy(parsed_args);
  TypeMutableDependent(type)->dependent_member_name =
      NewString(member_name->value);
  TypeMutableDependent(type)->dependent_member_template_arguments = NewVector();
  for (size_t i = base_index + 1; i < name->template_arguments.length; i++) {
    VectorAppend(
        TypeMutableDependent(type)->dependent_member_template_arguments,
        TemplateArgumentVectorCopy(name->template_arguments.value.p[i]));
  }
  return type;
}

static bool LookingAtCXXPackIndexedTypename(TypeParser* parser) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX26) ||
      !LexLookingAt(parser->lex, TOK(typename))) {
    return false;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  bool result = LexLookingAt(parser->lex, TOK(identifier));
  if (result) {
    LexNextToken(parser->lex);
    result = LexLookingAt(parser->lex, TOK(ellipsis));
  }
  if (result) {
    LexNextToken(parser->lex);
    result = LexLookingAt(parser->lex, TOK(lsquare));
  }
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return result;
}

/* Parse `typename Ts...[I]::member` (including a qualified member tail). */
static TypeRecord* ParseCXXPackIndexedTypename(TypeParser* parser) {
  LexMatch(parser->lex, TOK(typename));
  String pack_name;
  StringInit(&pack_name, parser->lex->spelling.value);
  Symbol* pack_symbol = SyntaxFindSymbol(parser->syntax, &pack_name);
  StringDestruct(&pack_name);
  LexNextToken(parser->lex);

  TypeRecord* type =
      pack_symbol != NULL && pack_symbol->type != NULL
          ? TypeRecordCopy(pack_symbol->type)
          : NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
  int parameter_index = -1;
  bool is_type_parameter =
      TypeIsTemplateParameterPlaceholder(type, &parameter_index);
  if (!is_type_parameter ||
      !CurrentTemplateParameterIsPack(parser->syntax, parameter_index)) {
    SyntaxError(parser->syntax,
                "pack indexing requires a type template parameter pack");
  }

  LexMatch(parser->lex, TOK(ellipsis));
  LexMatch(parser->lex, TOK(lsquare));
  type->is_pack_index = is_type_parameter;
  TypeMutableDependent(type)->pack_index_expr =
      SyntaxParseSingleExpression(parser->syntax, TC(closebra));
  SyntaxNeedBracket(parser->syntax, TOK(rsquare), TC(decl));
  if (!LexMatch(parser->lex, TOK(coloncolon))) {
    SyntaxError(parser->syntax,
                "expected '::' after pack indexing specifier");
    return type;
  }

  FullyQualifiedIdentifier member;
  FullyQualifiedIdentifierInit(&member);
  if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
          parser->syntax, &member, TC(decl))) {
    SyntaxError(parser->syntax,
                "expected member type after pack indexing specifier");
    FullyQualifiedIdentifierDestruct(&member);
    return type;
  }
  TypeMutableDependent(type)->dependent_member_name =
      NewString(member.spelling.value);
  TypeMutableDependent(type)->dependent_member_template_arguments = NewVector();
  for (size_t i = 0; i < member.template_arguments.length; i++) {
    VectorAppend(
        TypeMutableDependent(type)->dependent_member_template_arguments,
        TemplateArgumentVectorCopy(member.template_arguments.value.p[i]));
  }
  FullyQualifiedIdentifierDestruct(&member);
  return type;
}

static bool LookingAtCXXSplicedType(TypeParser* parser) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX26) ||
      !LexLookingAt(parser->lex, TOK(typename))) {
    return false;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  bool result = LexLookingAt(parser->lex, TOK(splice_open));
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return result;
}

static TypeRecord* ParseCXXSplicedType(TypeParser* parser) {
  SourceLocation location = parser->lex->current_token_location;
  LexMatch(parser->lex, TOK(typename));
  SyntaxNeedBracket(parser->syntax, TOK(splice_open), TC(type));
  ASTNode* reflection =
      SyntaxParseExpression(parser->syntax, TC(spliceclose));
  SyntaxNeedBracket(parser->syntax, TOK(splice_close), TC(type));

  if (reflection != NULL && reflection->op == AST_OP(reflect)) {
    ReflectionASTNode* reflected = (ReflectionASTNode*)reflection;
    if (reflected->operand_kind == kReflectionOperandType &&
        reflected->operand_type != NULL) {
      TypeRecord* result = TypeRecordCopy(reflected->operand_type);
      ASTNodeDelete(reflection);
      return result;
    }
  }

  TypeRecord* dependent =
      NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  TypeMutableDependent(dependent)->dependent_splice_expr =
      NewSpliceASTNode(reflection, kSpliceType, location);
  return dependent;
}

static bool CAtomicTypeIsSupported(TypeRecord* type) {
  return type != NULL &&
         (TypeIsIntegral(type) || TypeIsFloatingPoint(type) ||
          TypeIsPointer(type));
}

// Parse the atomic-type-specifier form `_Atomic(type-name)`.  The qualifier
// form (`_Atomic int`) is handled by ParseTypeSpecifier's qualifier path.
static TypeRecord* ParseCAtomicTypeSpecifier(TypeParser* parser) {
  TypeParser nested;
  TypeParserInit(&nested, parser->lex, parser->syntax, STO(implicit),
                 parser->context);
  TypeRecord* base = TypeParserParseType(&nested, true);
  Symbol* abstract = TypeParserParseDeclarator(&nested, base);
  TypeRecord* result =
      abstract != NULL ? TypeRecordCopy(abstract->type) : TypeRecordCopy(base);
  if (abstract != NULL) {
    SymbolDelete(abstract);
  }
  TypeParserDestruct(&nested);
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type) | TC(decl));

  if (result == NULL) {
    return NewTypeRecordWithSize(kTypeInt, kQualAtomic);
  }
  if (TypeIsAtomic(result)) {
    SyntaxError(parser->syntax, "_Atomic cannot be applied to an atomic type");
  }
  if ((GetQualifiers(result) & (kQualConst | kQualVolatile | kQualRestrict)) !=
      0) {
    SyntaxError(parser->syntax,
                "_Atomic(type-name) requires an unqualified type");
  }
  if (!CAtomicTypeIsSupported(result)) {
    SyntaxError(parser->syntax,
                "_Atomic currently supports only scalar and pointer types");
  }
  SetQualifiers(result, GetQualifiers(result) | kQualAtomic);
  return result;
}

static TypeRecord* ParseCBitIntTypeSpecifier(TypeParser* parser) {
  Lex* lex = parser->lex;
  LexNextToken(lex);
  if (!LexMatch(lex, TOK(lparen))) {
    SyntaxError(parser->syntax, "Expected '(' after _BitInt");
    return NewBitIntTypeRecord(2, false, kQualPlain);
  }

  ASTNode* width_expr =
      SyntaxParseSingleExpression(parser->syntax, TC(closebra));
  width_expr = AnalyzeExpression(width_expr);
  int64_t width = 0;
  if (!EvaluateIntegerExpression(width_expr, &width)) {
    SyntaxError(parser->syntax,
                "_BitInt width must be an integer constant expression");
    width = 2;
  } else if (width < 1 || width > DAVECC_BITINT_MAXWIDTH) {
    SyntaxError(parser->syntax,
                "_BitInt width must be between 1 and BITINT_MAXWIDTH (%d)",
                DAVECC_BITINT_MAXWIDTH);
    width = width < 1 ? 1 : DAVECC_BITINT_MAXWIDTH;
  }
  ASTNodeDelete(width_expr);
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type) | TC(decl));
  return NewBitIntTypeRecord((int)width, false, kQualPlain);
}

static bool CTypeofOperandIsBitField(ASTNode* expr) {
  if (expr == NULL || (expr->op != AST_OP(dot) && expr->op != AST_OP(arrow))) {
    return false;
  }
  ASTNode* right = ((BinaryASTNode*)expr)->right;
  if (right == NULL || right->op != AST_OP(structmember)) {
    return false;
  }
  StructMember* member = ((StructMemberASTNode*)right)->member;
  return member != NULL && member->bit_size != 0;
}

// `typeof` names a type, not a definition.  Copying a defined function's
// type would otherwise keep that function's body, and a later declarator
// with a different name would emit the original function a second time.
static void DropCopiedFunctionDefinition(TypeRecord* type) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    if (!TypeIsFunction(t)) {
      continue;
    }
    t->info.function.body = NULL;
    t->info.function.symbol = NULL;
    t->info.function.definition = false;
    t->info.function.body_analyzed = false;
    t->info.function.native_code_emitted = false;
    t->info.function.body_had_parse_errors = false;
    t->info.function.has_been_inlined = false;
    t->info.function.references_marked = false;
  }
}

static TypeRecord* ParseCTypeofSpecifier(TypeParser* parser, bool unqualified) {
  Lex* lex = parser->lex;
  LexNextToken(lex);
  if (!LexMatch(lex, TOK(lparen))) {
    SyntaxError(parser->syntax, "Expected '(' after %s",
                unqualified ? "typeof_unqual" : "typeof");
    return NewTypeRecordWithSize(kTypeInt, kQualPlain);
  }

  TypeRecord* result = NULL;
  if (SyntaxLookingAtType(parser->syntax)) {
    TypeParser nested;
    TypeParserInit(&nested, lex, parser->syntax, STO(implicit),
                   parser->context);
    TypeRecord* base = TypeParserParseType(&nested, true);
    Symbol* abstract = TypeParserParseDeclarator(&nested, base);
    result = abstract != NULL ? TypeRecordCopy(abstract->type)
                              : TypeRecordCopy(base);
    if (abstract != NULL) {
      SymbolDelete(abstract);
    }
    TypeParserDestruct(&nested);
  } else {
    ASTNode* expr =
        SyntaxParseSingleExpression(parser->syntax, TC(closebra));
    expr = AnalyzeExpression(expr);
    if (CTypeofOperandIsBitField(expr)) {
      SyntaxError(parser->syntax,
                  "typeof cannot be applied to a bit-field");
    }
    if (expr != NULL && expr->type != NULL) {
      result = TypeRecordCopy(expr->type);
    }
    ASTNodeDelete(expr);
  }
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(type) | TC(decl));

  if (result == NULL) {
    result = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  }
  DropCopiedFunctionDefinition(result);
  if (unqualified) {
    SetQualifiers(result,
                  GetQualifiers(result) & ~(kQualConst | kQualVolatile |
                                            kQualRestrict | kQualAtomic));
  }
  return result;
}

static bool StructIsWithinClassTemplatePattern(Struct* str) {
  for (Struct* s = str; s != NULL; s = s->lexical_parent) {
    if (s->is_template || s->defining_template_scope_count > 0) {
      return true;
    }
  }
  return false;
}


// The injected-class-name of a class template being defined
// (`__flat_map_iterator<__flat_map_base, false>` in `__flat_map_base`'s body)
// is a struct type with no template-parameter placeholder, yet it stands for
// the dependent `__flat_map_base<Key, …>`.
static bool TypeNamesClassTemplatePattern(TypeRecord* type) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    if (TypeIsStructOrUnion(t) && t->info.struct_info != NULL) {
      // A template-id deferred because an argument class is incomplete
      // (`unique_ptr<Fwd>`) carries the primary's struct with its own
      // arguments.  It names a specialization, not the pattern.
      Struct* str = t->info.struct_info;
      if (StructIsWithinClassTemplatePattern(
              t->template_arguments != NULL ? str->lexical_parent : str)) {
        return true;
      }
    }
    if (TemplateArgumentsNameClassTemplatePattern(t->template_arguments)) {
      return true;
    }
    if (TypeIsFunction(t)) {
      for (size_t i = 0; i < t->info.function.prototype.length; i++) {
        Symbol* param = t->info.function.prototype.value.p[i];
        if (param != NULL && TypeNamesClassTemplatePattern(param->type)) {
          return true;
        }
      }
    }
  }
  return false;
}

bool TemplateArgumentsNameClassTemplatePattern(Vector* args) {
  for (size_t i = 0; args != NULL && i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if (arg->kind == kTemplateParameterType &&
        TypeNamesClassTemplatePattern(arg->type)) {
      return true;
    }
    if (TemplateArgumentsNameClassTemplatePattern(arg->pack_arguments)) {
      return true;
    }
  }
  return false;
}

// True when class template-id `symbol<args>` names a concrete specialization
// that can be instantiated now.  Non-dependent arguments (`W<void(int)>` inside
// `template <class H> void f(H)`) qualify even while another template is being
// parsed, but a template nested in a class template still being defined
// (`Outer<X>::ErrorMaker<true>`) depends on the enclosing parameters.
static bool ClassTemplateIdIsConcrete(TypeParser* parser, Symbol* symbol,
                                      Vector* args) {
  if (args == NULL || TemplateArgumentVectorContainsTemplateParameter(args)) {
    return false;
  }
  if (!parser->syntax->parsing_template_declaration) {
    return true;
  }
  Struct* str = symbol->type != NULL && TypeIsStructOrUnion(symbol->type)
                    ? symbol->type->info.struct_info
                    : NULL;
  if (str != NULL && StructIsWithinClassTemplatePattern(str->lexical_parent)) {
    return false;
  }
  return !TemplateArgumentsNameClassTemplatePattern(args);
}

/* `Alias<Ts...>` cannot be substituted while `Ts` is unknown.  A pack in the
 * alias's own pattern (`index_sequence<Is...>`) is no reason to defer. */
static bool AliasArgumentsExpandPack(Vector* args) {
  for (size_t i = 0; args != NULL && i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg != NULL &&
        (arg->is_pack_expansion || arg->references_parameter_pack)) {
      return true;
    }
  }
  return false;
}

// Parse a type-specifier.  This might also be a typedef reference which
// contains a full TypeRecord.
// A dependent use of `template <class K> using key_arg =
// typename Base::template key_arg<K>`: the alias names a member *template* of
// a dependent class.  Its pattern must not be copied onto the template-id,
// because the pattern's type nodes are shared with every other use.  Plain
// dependent members (`typename type_identity<T>::type`) keep the usual path so
// they stay non-deduced contexts.
static bool AliasIdForwardsDependentMemberTemplate(TypeParser* parser,
                                                   Symbol* symbol,
                                                   Vector* args) {
  if (!symbol->flags.is_template ||
      SymbolExtraOf(symbol)->alias_template == NULL || args == NULL ||
      symbol->type == NULL ||
      TypeDependentOf(symbol->type)->dependent_member_name == NULL) {
    return false;
  }
  Vector* member_args =
      TypeDependentOf(symbol->type)->dependent_member_template_arguments;
  if (member_args == NULL || member_args->length == 0 ||
      VectorLast(member_args) == NULL) {
    return false;
  }
  return parser->syntax->current_template_parameters != NULL ||
         TemplateArgumentVectorContainsTemplateParameter(args);
}

// A class instantiation leaves a member alias without a type when its
// substitution failed (`using type = decltype(T::nope())` with T = int).
// Deduction treats that as a substitution failure, but naming it in source
// is an error.
static TypeRecord* InvalidInstantiatedMemberType(TypeParser* parser,
                                                 Symbol* symbol) {
  SyntaxError(parser->syntax, "Invalid type for member '%s' in this instantiation",
              symbol->name.value);
  return NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
}

static bool TemplateArgumentListsContainTemplateParameter(Vector* lists) {
  for (size_t i = 0; lists != NULL && i < lists->length; i++) {
    if (TemplateArgumentVectorContainsTemplateParameter(lists->value.p[i])) {
      return true;
    }
  }
  return false;
}

// `Origin<args>::member` with concrete arguments, named from non-template
// code, must resolve.  `using type = typename P<I - 1>::type` instantiated for
// `I = 1` keeps `P<0>::type` unresolved when P<0> has no `type`: inside a
// template that is a substitution failure, here it names no type.  Takes
// ownership of TYPE; returns it when not applicable, its resolution, or NULL.
static TypeRecord* ResolveConcreteDependentMemberType(TypeParser* parser,
                                                      TypeRecord* type) {
  if (type == NULL || TypeDependentOf(type)->dependent_member_name == NULL ||
      type->template_origin == NULL || type->template_parameter_index >= 0 ||
      parser->syntax->parsing_template_declaration ||
      parser->syntax->current_template_parameters != NULL ||
      TemplateArgumentVectorContainsTemplateParameter(
          type->template_arguments) ||
      TemplateArgumentListsContainTemplateParameter(
          TypeDependentOf(type)->dependent_member_template_arguments)) {
    return type;
  }
  bool saved_failed = parser->template_substitution_failed;
  parser->template_substitution_failed = false;
  Vector no_args;
  VectorInit(&no_args);
  TypeRecord* resolved = SubstituteTemplateParameters(parser, type, &no_args);
  VectorDestruct(&no_args);
  bool failed = parser->template_substitution_failed;
  parser->template_substitution_failed = saved_failed;
  TypeRecordDelete(type);
  if (failed || resolved == NULL ||
      TypeDependentOf(resolved)->dependent_member_name != NULL) {
    TypeRecordDelete(resolved);
    return NULL;
  }
  return resolved;
}

// The type a member typedef names here, or NULL when it names none.
static TypeRecord* NamedMemberTypedefType(TypeParser* parser, Symbol* symbol) {
  TypeRecord* type = TypeRecordCopy(symbol->type);
  if (type == NULL || symbol->flags.is_template ||
      !StorageIs(symbol->storage, STO(typedef))) {
    return type;
  }
  return ResolveConcreteDependentMemberType(parser, type);
}

static void ParseTypeSpecifier(TypeParser* parser, bool allow_typedef,
                                 PartialTypeSpecifier* result) {
  *result = (PartialTypeSpecifier){0};
  
  Type type = kTypeImplicit;
  Qualifiers quals = kQualPlain;
  Lex* lex = parser->lex;
  TypeRecord* type_record = NULL;

  Token tok = lex->current_token;
  bool found = false;

  if (tok == TOK(complex)) {
    type |= kTypeComplex;
    LexNextToken(lex);
    tok = lex->current_token;
    found = true;
  } else if (tok == TOK(imaginary)) {
    // C's imaginary types are optional.  Keep rejecting them explicitly while
    // supporting the required complex domain.
    SyntaxError(parser->syntax, "'%s' types are not supported",
                TokenName(tok));
    LexNextToken(lex);
    tok = lex->current_token;
  }

  if (tok == TOK(bitint)) {
    type_record = ParseCBitIntTypeSpecifier(parser);
    type |= type_record->type;
    found = true;
  }

  if (!found && tok == TOK(atomic)) {
    LexNextToken(lex);
    if (LexMatch(lex, TOK(lparen))) {
      type_record = ParseCAtomicTypeSpecifier(parser);
      type |= type_record->type;
    } else {
      quals |= kQualAtomic;
    }
    found = true;
  }

  if (CompilerIsCXX() && allow_typedef && tok == TOK(identifier) &&
      strcmp(lex->spelling.value, "__davecc_invoke_result_t") == 0) {
    LexCheckpoint checkpoint;
    LexCheckpointSave(lex, &checkpoint);
    LexNextToken(lex);
    if (LexLookingAt(lex, TOK(lparen))) {
      LexCheckpointRestore(lex, &checkpoint);
      type_record = ParseDaveInvokeResultType(parser);
      type |= type_record->type;
      found = true;
    } else {
      LexCheckpointRestore(lex, &checkpoint);
    }
    LexCheckpointDestruct(&checkpoint);
  }

  if (!found && CompilerIsCXX() && allow_typedef && tok == TOK(identifier) &&
      strcmp(lex->spelling.value, "__davecc_common_type_t") == 0) {
    LexCheckpoint checkpoint;
    LexCheckpointSave(lex, &checkpoint);
    LexNextToken(lex);
    if (LexLookingAt(lex, TOK(lparen))) {
      LexCheckpointRestore(lex, &checkpoint);
      type_record = ParseDaveCommonTypeType(parser);
      type |= type_record->type;
      found = true;
    } else {
      LexCheckpointRestore(lex, &checkpoint);
    }
    LexCheckpointDestruct(&checkpoint);
  }
  
  if (parser->found_void) {
    // Special handling for already-consumed void type.  This can
    // happen inside a function prototype.
    type |= kTypeVoid;
    parser->found_void = false;
    found = true;
  } else {
    // Check for known type.
    for (int i = 0; type_map[i].token != TOK(bad); i++) {
      if (type_map[i].token == tok) {
        if (tok == TOK(auto) && !CompilerIsCXX()) {
          break;
        }
        // First check for a typedef name reference.
        LexNextToken(lex);
        
        type |= type_map[i].type;
        found = true;
        break;
      }
    }
  }

  // If we didn't find a known type, look for qualifiers and typedef
  // name.
  if (!found) {
    if (CompilerCXXAtLeast(kLanguageStandardCXX20) && allow_typedef &&
        LexLookingAt(lex, TOK(identifier))) {
      String concept_name;
      StringInit(&concept_name, lex->spelling.value);
      Symbol* concept_symbol = SyntaxFindSymbol(parser->syntax, &concept_name);
      if (concept_symbol != NULL && concept_symbol->flags.is_concept) {
        LexCheckpoint checkpoint;
        LexCheckpointSave(lex, &checkpoint);
        SourceLocation constraint_location = lex->current_token_location;
        LexNextToken(lex);
        Vector* concept_arguments = NULL;
        if (LexLookingAt(lex, TOK(less))) {
          concept_arguments =
              SyntaxParseTemplateArgumentList(parser->syntax, TC(decl));
        } else {
          concept_arguments = NewVector();
        }
        if (concept_arguments == NULL) {
          concept_arguments = NewVector();
        }
        if (LexLookingAt(lex, TOK(auto))) {
          LexNextToken(lex);
          TypeRecord* placeholder =
              NewTypeRecordWithSize(kTypeAuto, kQualPlain);
          TemplateArgument* constrained_arg =
              NewTemplateParameterTypeArgumentForType(0, placeholder);
          if (concept_arguments->length == 0) {
            VectorAppend(concept_arguments, constrained_arg);
          } else {
            VectorInsertBefore(concept_arguments, 0, constrained_arg);
          }
          parser->placeholder_variable_constraint =
              NewConceptIdConstraint(concept_symbol, concept_arguments,
                                     constraint_location);
          type_record = placeholder;
          type |= kTypeAuto;
          found = true;
          StringDestruct(&concept_name);
          LexCheckpointDestruct(&checkpoint);
        } else {
          if (concept_arguments != NULL) {
            VectorDeleteWithContents(
                concept_arguments,
                (VectorElementDestructor)TemplateArgumentDelete,
                /*free_element=*/false);
          }
          LexCheckpointRestore(lex, &checkpoint);
          LexCheckpointDestruct(&checkpoint);
        }
      }
      StringDestruct(&concept_name);
    }
    if (!found && LexMatch(lex, TOK(const))) {
      quals |= kQualConst;
    } else if (LexMatch(lex, TOK(volatile))) {
      quals |= kQualVolatile;
    } else if (LexMatch(lex, TOK(restrict))) {
      quals |= kQualRestrict;
    } else if (LexLookingAt(lex, TOK(typeof)) ||
               LexLookingAt(lex, TOK(typeof_unqual))) {
      bool unqualified = LexLookingAt(lex, TOK(typeof_unqual));
      type_record = ParseCTypeofSpecifier(parser, unqualified);
      type |= type_record->type;
    } else if (CompilerIsCXX() && LexLookingAt(lex, TOK(decltype))) {
      type_record = ParseCXXDecltypeSpecifier(parser);
      type |= type_record->type;
    } else if (CompilerIsCXX() && allow_typedef &&
               LookingAtCXXPackIndexedTypename(parser)) {
      type_record = ParseCXXPackIndexedTypename(parser);
      type |= type_record->type;
    } else if (CompilerIsCXX() && allow_typedef &&
               LookingAtCXXSplicedType(parser)) {
      type_record = ParseCXXSplicedType(parser);
      type |= type_record->type;
    } else if (CompilerIsCXX() && allow_typedef &&
               LexLookingAt(lex, TOK(typename))) {
      LexMatch(lex, TOK(typename));
      if (LexLookingAt(lex, TOK(decltype))) {
        type_record = ParseCXXDecltypeSpecifier(parser);
        type_record = ParseCXXNestedTypeSuffix(parser, type_record);
        type |= type_record->type;
      } else {
      LexCheckpoint typename_name_start;
      LexCheckpointSave(lex, &typename_name_start);
      FullyQualifiedIdentifier typename_name;
      FullyQualifiedIdentifierInit(&typename_name);
      if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
              parser->syntax, &typename_name, TC(decl))) {
        SyntaxError(parser->syntax, "Expected qualified type name after typename");
      } else if (!typename_name.is_qualified &&
                 parser->typename_allows_unqualified) {
        // In a type-requirement the type-name after `typename` may be an
        // unqualified simple-template-id or type-name.  Reparse it through the
        // ordinary type-name path, which already resolves aliases, class
        // templates, and type parameters.
        LexCheckpointRestore(lex, &typename_name_start);
        LexCheckpointDestruct(&typename_name_start);
        FullyQualifiedIdentifierDestruct(&typename_name);
        ParseTypeSpecifier(parser, allow_typedef, result);
        return;
      } else if (!typename_name.is_qualified) {
        SyntaxError(parser->syntax, "typename requires a qualified type name");
      } else {
        bool handled_dependent_template_member = false;
        if (parser->syntax->current_template_parameters != NULL &&
            typename_name.components.length >= 2 &&
            typename_name.template_arguments.length ==
                typename_name.components.length) {
          type_record =
              BuildDependentMemberTemplateTypename(
                  parser, &typename_name,
                  /*require_member_template_id=*/true);
          if (type_record != NULL) {
            type |= type_record->type;
            handled_dependent_template_member = true;
          }
          if (!handled_dependent_template_member) {
            size_t base_index = typename_name.components.length - 2;
            Vector* parsed_args =
                typename_name.template_arguments.value.p[base_index];
            if (parsed_args != NULL) {
            FullyQualifiedIdentifier prefix;
            FullyQualifiedIdentifierInit(&prefix);
            prefix.absolute = typename_name.absolute;
            prefix.is_qualified = prefix.absolute || base_index > 0;
            for (size_t i = 0; i <= base_index; i++) {
              String* component = typename_name.components.value.p[i];
              if (prefix.spelling.length != 0 || prefix.absolute) {
                StringAppend(&prefix.spelling, "::");
              }
              StringAppendString(&prefix.spelling, component);
              VectorAppend(&prefix.components, NewString(component->value));
              Vector* component_args = typename_name.template_arguments.value.p[i];
              VectorAppend(&prefix.template_arguments,
                           TemplateArgumentVectorCopy(component_args));
            }
            Symbol* base = SyntaxFindQualifiedSymbol(parser->syntax, &prefix);
            Symbol* dependent_member_origin = NULL;
            if (base != NULL && base->flags.is_template) {
              dependent_member_origin = base;
            } else if (base_index == 0) {
              // The prefix may name an enclosing class template by its
              // injected-class-name, which is not yet flagged is_template while
              // that class's own body is being parsed.  Unless the arguments
              // are the class's own parameters (`Prefix<T>`), `Prefix<...>` is
              // a different specialization (`Prefix<T*>`, `Prefix<U>` with a
              // member template's `U`, `Prefix<char>`), so `Prefix<...>::member`
              // must stay dependent (resolved per specialization at
              // instantiation) rather than collapse to the current
              // instantiation's member and silently drop the arguments.
              String* prefix_name = typename_name.components.value.p[0];
              for (Struct* owner = CurrentClassBeingParsed(parser);
                   owner != NULL; owner = StructScopeParent(owner)) {
                bool owner_is_template =
                    owner->is_template || owner->template_parameter_count > 0 ||
                    owner->defining_template_scope_count > 0;
                if (!owner_is_template || owner->tag_symbol == NULL ||
                    !CurrentClassNameMatchesTypeName(owner, prefix_name)) {
                  continue;
                }
                Symbol* other = EnclosingClassTemplateForOtherSpecialization(
                    owner, parsed_args);
                if (other != NULL) {
                  Symbol* primary =
                      SyntaxFindSymbol(parser->syntax, prefix_name);
                  dependent_member_origin =
                      (primary != NULL && primary->flags.is_template)
                          ? primary
                          : other;
                }
                break;
              }
            }
            if (dependent_member_origin != NULL) {
              String tail_name;
              StringInit(&tail_name, NULL);
              bool rewound_alias = false;
              if (SymbolExtraOf(dependent_member_origin)->alias_template !=
                  NULL) {
                size_t class_index = 0;
                Symbol* class_symbol = NULL;
                if (QualifiedNameClassBeforeAlias(
                        parser->syntax, &typename_name, base_index,
                        &class_index, &class_symbol)) {
                  dependent_member_origin = class_symbol;
                  parsed_args =
                      typename_name.template_arguments.value.p[class_index];
                  for (size_t i = class_index + 1;
                       i < typename_name.components.length; i++) {
                    if (tail_name.length != 0) {
                      StringAppend(&tail_name, "::");
                    }
                    StringAppendString(&tail_name,
                                       typename_name.components.value.p[i]);
                  }
                  base_index = class_index;
                  rewound_alias = true;
                }
              }
              String* member_name =
                  rewound_alias
                      ? &tail_name
                      : typename_name.components.value.p[
                            typename_name.components.length - 1];
              bool origin_is_alias =
                  SymbolExtraOf(dependent_member_origin)->alias_template !=
                  NULL;
              // A member template-id (`outer<T>::template inner<long>`) needs
              // its own arguments applied, not the member's primary type.
              bool member_template_id =
                  typename_name.template_arguments.length ==
                      typename_name.components.length &&
                  typename_name.template_arguments.value
                          .p[typename_name.components.length - 1] != NULL;
              type_record =
                  rewound_alias || origin_is_alias || member_template_id
                      ? NULL
                      : CurrentInstantiationMemberType(
                            parser, dependent_member_origin, parsed_args,
                            member_name);
              if (type_record == NULL && origin_is_alias && !rewound_alias &&
                  !member_template_id) {
                type_record =
                    AliasTemplateIdMemberType(parser, dependent_member_origin,
                                              parsed_args, member_name, NULL);
              }
            if (type_record == NULL) {
              type_record = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
              type_record->template_origin = dependent_member_origin;
              type_record->template_arguments =
                  TemplateArgumentVectorCopy(parsed_args);
              TypeMutableDependent(type_record)->dependent_member_name =
                  NewString(member_name->value);
              TypeMutableDependent(type_record)
                  ->dependent_member_template_arguments = NewVector();
              for (size_t i = base_index + 1;
                   i < typename_name.template_arguments.length; i++) {
                VectorAppend(TypeMutableDependent(type_record)
                                 ->dependent_member_template_arguments,
                             TemplateArgumentVectorCopy(
                                 typename_name.template_arguments.value.p[i]));
              }
            }
            type |= type_record->type;
            handled_dependent_template_member = true;
            StringDestruct(&tail_name);
            }
            FullyQualifiedIdentifierDestruct(&prefix);
            }
          }
        }
        if (handled_dependent_template_member) {
          // Keep the dependent member lookup for template instantiation.
        } else {
        Symbol* symbol =
            SyntaxFindQualifiedSymbol(parser->syntax, &typename_name);
        // If the qualifier names a local alias whose type is a *dependent*
        // class-template specialization (e.g. `using tbl = HT<P<Key>, Key>;`
        // followed by `typename tbl::iterator`), resolving the member eagerly
        // against the qualified symbol would follow the alias to the primary
        // template `HT` and copy its member's type verbatim, dropping the
        // specialization's arguments `[P<Key>, Key]`.  The primary's member
        // type still references `HT`'s own parameters by index (e.g. `Value`
        // at index 0), which then aliases the enclosing template's parameter
        // at the same index (e.g. `Key`) once substituted.  Keep such a member
        // deferred as `HT<Args>::iterator` so it resolves against the correct
        // specialization at instantiation time.
        bool base_is_dependent_alias = false;
        if (typename_name.components.length == 2) {
          String* base_name0 = typename_name.components.value.p[0];
          Symbol* base0 = SyntaxFindSymbol(parser->syntax, base_name0);
          if (base0 != NULL && StorageIs(base0->storage, STO(typedef)) &&
              base0->type != NULL &&
              TypeIsStructOrUnion(base0->type) &&
              base0->type->template_origin != NULL &&
              TypeContainsTemplateParameter(base0->type)) {
            base_is_dependent_alias = true;
          }
        }
        if (symbol != NULL && StorageIs(symbol->storage, STO(typedef)) &&
            !base_is_dependent_alias) {
          TypeRecord* deferred_typename = NULL;
          bool member_alias_args_concrete = false;
          if (SymbolExtraOf(symbol)->alias_template != NULL &&
              !parser->syntax->parsing_template_declaration &&
              typename_name.components.length >= 2 &&
              typename_name.template_arguments.length >=
                  typename_name.components.length) {
            member_alias_args_concrete = true;
            for (size_t i = 0; i < typename_name.template_arguments.length;
                 i++) {
              Vector* component_args =
                  typename_name.template_arguments.value.p[i];
              if (component_args != NULL &&
                  TemplateArgumentVectorContainsTemplateParameter(
                      component_args)) {
                member_alias_args_concrete = false;
                break;
              }
            }
          }
          if (symbol->type != NULL &&
              TypeContainsTemplateParameter(symbol->type) &&
              !member_alias_args_concrete) {
            deferred_typename =
                TryBuildDependentTemplateIdMemberType(parser, &typename_name);
            if (deferred_typename != NULL) {
              deferred_typename =
                  ResolveConcreteDependentMemberType(parser, deferred_typename);
              if (deferred_typename == NULL) {
                deferred_typename = InvalidInstantiatedMemberType(parser, symbol);
              }
            }
          }
          if (deferred_typename != NULL) {
            type_record = deferred_typename;
            type |= type_record->type;
          } else {
          symbol->flags.used = true;
          Vector* args = NULL;
          if (symbol->flags.is_template &&
              typename_name.template_arguments.length > 0) {
            Vector* parsed_args =
                typename_name.template_arguments.value.p[
                    typename_name.template_arguments.length - 1];
            args = TemplateArgumentVectorCopy(parsed_args);
          }
          if (member_alias_args_concrete &&
              SymbolExtraOf(symbol)->alias_template != NULL && args != NULL &&
              typename_name.components.length >= 2) {
            size_t base_index = typename_name.components.length - 2;
            FullyQualifiedIdentifier prefix;
            FullyQualifiedIdentifierInit(&prefix);
            prefix.absolute = typename_name.absolute;
            prefix.is_qualified = prefix.absolute || base_index > 0;
            for (size_t i = 0; i <= base_index; i++) {
              String* component = typename_name.components.value.p[i];
              if (prefix.spelling.length != 0 || prefix.absolute) {
                StringAppend(&prefix.spelling, "::");
              }
              StringAppendString(&prefix.spelling, component);
              VectorAppend(&prefix.components, NewString(component->value));
              VectorAppend(&prefix.template_arguments,
                           TemplateArgumentVectorCopy(
                               typename_name.template_arguments.value.p[i]));
            }
            Symbol* base_symbol =
                SyntaxFindQualifiedSymbol(parser->syntax, &prefix);
            Vector* base_args =
                typename_name.template_arguments.value.p[base_index];
            FullyQualifiedIdentifierDestruct(&prefix);
            TypeRecord* base_type = NULL;
            if (base_symbol != NULL && base_symbol->flags.is_template &&
                base_args != NULL && TypeIsStructOrUnion(base_symbol->type)) {
              Vector* copied_base = TemplateArgumentVectorCopy(base_args);
              base_type = InstantiateClassTemplateForMemberLookup(
                  parser, base_symbol, copied_base);
              VectorDeleteWithContents(
                  copied_base, (VectorElementDestructor)TemplateArgumentDelete,
                  /*free_element=*/false);
            }
            Struct* saved_source = parser->template_substitution_source;
            Struct* saved_target = parser->template_substitution_target;
            if (base_type != NULL && TypeIsStructOrUnion(base_type) &&
                base_type->info.struct_info != NULL) {
              parser->template_substitution_target = base_type->info.struct_info;
              if (base_type->template_origin != NULL &&
                  base_type->template_origin->type != NULL &&
                  TypeIsStructOrUnion(base_type->template_origin->type)) {
                parser->template_substitution_source =
                    base_type->template_origin->type->info.struct_info;
              }
            }
            type_record =
                InstantiateSimpleClassTemplate(parser, symbol, args);
            parser->template_substitution_source = saved_source;
            parser->template_substitution_target = saved_target;
            TypeRecordDelete(base_type);
          } else if (symbol->flags.is_template &&
                     TypeIsStructOrUnion(symbol->type) &&
                     ClassTemplateIdIsConcrete(parser, symbol, args)) {
            type_record = InstantiateSimpleClassTemplate(parser, symbol, args);
          } else {
            type_record = NamedMemberTypedefType(parser, symbol);
            if (type_record != NULL && symbol->flags.is_template &&
                args != NULL) {
              if (type_record->template_arguments != NULL) {
                VectorDeleteWithContents(
                    type_record->template_arguments,
                    (VectorElementDestructor)TemplateArgumentDelete,
                    /*free_element=*/false);
              }
              type_record->template_origin = symbol;
              type_record->template_arguments = args;
              args = NULL;
            }
          }
          if (args != NULL) {
            VectorDeleteWithContents(
                args, (VectorElementDestructor)TemplateArgumentDelete,
                /*free_element=*/false);
          }
          if (type_record == NULL) {
            type_record = InvalidInstantiatedMemberType(parser, symbol);
          }
          type |= type_record->type;
          }
        } else if (typename_name.components.length == 2) {
          String* base_name = typename_name.components.value.p[0];
          Symbol* base = SyntaxFindSymbol(parser->syntax, base_name);
          if (base != NULL && base->flags.is_template_parameter &&
              base->flags.is_template_type_parameter &&
              base->template_parameter_index >= 0) {
            String* member_name = typename_name.components.value.p[1];
            type_record =
                NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
            type_record->template_parameter_index =
                base->template_parameter_index;
            TypeMutableDependent(type_record)->dependent_member_name =
                NewString(member_name->value);
            type |= type_record->type;
          } else if (base != NULL && StorageIs(base->storage, STO(typedef)) &&
                     base->type != NULL &&
                     TypeContainsTemplateParameter(base->type)) {
            String* member_name = typename_name.components.value.p[1];
            // `typename alias::member` where `alias` names a dependent
            // class-template specialization (e.g. `using tbl = HT<P<Key>,Key>;
            // typename tbl::iterator`).  Copying the alias's struct spine would
            // make `member` masquerade as the base class itself: a variable of
            // this type would be treated as an `HT` object and its constructor
            // baked under the base tag name (`found.HT(...)`), which then fails
            // once `member` resolves to a *different* nested type (e.g.
            // `__hash_iterator`) at instantiation.  Represent it instead as a
            // clean dependent-member placeholder that carries the base's
            // template-id (origin + arguments) plus the member name, so it
            // resolves against the correct specialization's member later
            // without dropping the specialization's arguments.  An alias that
            // is itself a member of a specialization (`using proxy = typename
            // cond<B, T, U>::type`) keeps its member path below instead.
            if (base->type->template_origin != NULL &&
                base->type->template_arguments != NULL &&
                !TypeHasDependentMemberPath(base->type)) {
              type_record = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
              type_record->template_origin = base->type->template_origin;
              type_record->template_arguments =
                  TemplateArgumentVectorCopy(base->type->template_arguments);
              TypeMutableDependent(type_record)->dependent_member_name =
                  NewString(member_name->value);
            } else {
              // `using mid = typename T::a; typename mid::b` is `T::a::b`.
              // Replacing the stored member drops `a`, so a later `mid::b::value`
              // is looked up on `T` and never reaches `a`.
              type_record = TypeRecordCopy(base->type);
              if (TypeDependentOf(type_record)->dependent_member_name != NULL &&
                  TypeDependentOf(type_record)->dependent_member_name->length >
                      0) {
                StringAppend(
                    TypeMutableDependent(type_record)->dependent_member_name,
                    "::");
                StringAppendString(
                    TypeMutableDependent(type_record)->dependent_member_name,
                    member_name);
              } else {
                if (TypeDependentOf(type_record)->dependent_member_name !=
                    NULL) {
                  StringDelete(
                      TypeMutableDependent(type_record)->dependent_member_name);
                }
                TypeMutableDependent(type_record)->dependent_member_name =
                    NewString(member_name->value);
              }
            }
            type |= type_record->type;
          } else {
            // `typename Derived::Base` where Base is the injected-class-name
            // of a base.  Copy that base (including a dependent template-id).
            // If the base is not a class type yet, record the name as a member
            // of the current instantiation and resolve it once the class is
            // instantiated.
            Struct* current = CurrentClassBeingParsed(parser);
            String* member_name = typename_name.components.value.p[1];
            bool names_current_class =
                current != NULL && current->tag_name != NULL &&
                StringEqualString(current->tag_name, base_name);
            // Name the current instantiation's base, not the primary template.
            // `FindInheritedInjectedClassName` returns the base's tag symbol,
            // whose type is the primary and therefore carries no template
            // arguments.  Copying that drops a dependent base such as
            // `common_params<Key, ..., map_slot_policy<Key, Data>>`, so
            // `using super_type = typename Derived::common_params` becomes the
            // primary and `super_type::slot_type` copies `SlotPolicy::slot_type`
            // at the primary's parameter index.
            TypeRecord* inherited_base =
                names_current_class
                    ? FindInheritedInjectedClassType(current, member_name)
                    : NULL;
            if (inherited_base != NULL) {
              type_record = TypeRecordCopy(inherited_base);
              type |= type_record->type;
            } else if (names_current_class && current->tag_symbol != NULL &&
                       parser->syntax->current_template_parameters != NULL) {
              Vector* identity = NewVector();
              Vector* params = parser->syntax->current_template_parameters;
              for (size_t i = 0; i < params->length; i++) {
                TemplateParameter* param = params->value.p[i];
                if (param->kind == kTemplateParameterType) {
                  TypeRecord* param_type =
                      NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
                  param_type->template_parameter_index = param->index;
                  VectorAppend(identity, NewTypeTemplateArgument(param_type));
                  TypeRecordDelete(param_type);
                } else if (param->kind == kTemplateParameterTemplate) {
                  VectorAppend(identity, NewTemplateTemplateArgument(
                                             NULL, param->index));
                } else {
                  TemplateArgument* arg = NewIntegralTemplateArgument(0);
                  arg->kind = param->kind;
                  arg->template_parameter_index = param->index;
                  VectorAppend(identity, arg);
                }
              }
              type_record = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
              type_record->template_origin = current->tag_symbol;
              type_record->template_arguments = identity;
              TypeMutableDependent(type_record)->dependent_member_name =
                  NewString(member_name->value);
              type |= type_record->type;
            } else {
              SyntaxError(parser->syntax, "Unknown type name %s",
                          typename_name.spelling.value);
              ReportStdHeaderSuggestion(parser->syntax, &typename_name);
            }
          }
        } else if (typename_name.components.length >= 2) {
          // `typename ContainerView::type::const_iterator` where ContainerView
          // is a typedef for a still-dependent specialization.  There is no
          // template-id in the name itself; the arguments live on the typedef.
          String* alias_name = typename_name.components.value.p[0];
          Symbol* alias = SyntaxFindSymbol(parser->syntax, alias_name);
          bool built_alias_member = false;
          if (alias != NULL && StorageIs(alias->storage, STO(typedef)) &&
              alias->type != NULL &&
              TypeContainsTemplateParameter(alias->type)) {
            String tail;
            StringInit(&tail, "");
            for (size_t i = 1; i < typename_name.components.length; i++) {
              if (tail.length != 0) {
                StringAppend(&tail, "::");
              }
              StringAppendString(&tail,
                                 typename_name.components.value.p[i]);
            }
            if (alias->type->template_origin != NULL &&
                alias->type->template_arguments != NULL &&
                !TypeHasDependentMemberPath(alias->type)) {
              type_record = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
              type_record->template_origin = alias->type->template_origin;
              type_record->template_arguments =
                  TemplateArgumentVectorCopy(alias->type->template_arguments);
              TypeMutableDependent(type_record)->dependent_member_name =
                  NewString(tail.value);
            } else {
              type_record = TypeRecordCopy(alias->type);
              if (TypeHasDependentMemberPath(type_record)) {
                StringAppend(
                    TypeMutableDependent(type_record)->dependent_member_name,
                    "::");
                StringAppendString(
                    TypeMutableDependent(type_record)->dependent_member_name,
                    &tail);
              } else {
                if (TypeDependentOf(type_record)->dependent_member_name !=
                    NULL) {
                  StringDelete(
                      TypeMutableDependent(type_record)->dependent_member_name);
                }
                TypeMutableDependent(type_record)->dependent_member_name =
                    NewString(tail.value);
              }
            }
            type |= type_record->type;
            StringDestruct(&tail);
            built_alias_member = true;
          }
          if (built_alias_member) {
            // Member path is recorded on the dependent typedef.
          } else {
          // `typename std::remove_reference<M>::type::is_gtest_matcher`: the
          // nested name is a member of a still-dependent specialization, so
          // it cannot be looked up until M is known.  Keep the template-id
          // and the member path (`type::is_gtest_matcher`).
          size_t template_index = 0;
          Vector* parsed_args = NULL;
          for (size_t i = 0; i < typename_name.template_arguments.length &&
                             i < typename_name.components.length; i++) {
            Vector* component_args =
                typename_name.template_arguments.value.p[i];
            if (component_args != NULL) {
              template_index = i;
              parsed_args = component_args;
            }
          }
          Symbol* base = NULL;
          if (parsed_args != NULL &&
              TemplateArgumentVectorContainsTemplateParameter(parsed_args)) {
            base = template_index == 0
                       ? SyntaxFindSymbol(
                             parser->syntax,
                             typename_name.components.value.p[0])
                       : SyntaxFindQualifiedPrefixSymbol(
                             parser->syntax, &typename_name,
                             template_index + 1);
            if (base != NULL && !base->flags.is_template) {
              base = NULL;
            }
          }
          if (base != NULL &&
              template_index + 1 < typename_name.components.length) {
            String tail;
            StringInit(&tail, "");
            for (size_t i = template_index + 1;
                 i < typename_name.components.length; i++) {
              if (tail.length != 0) {
                StringAppend(&tail, "::");
              }
              StringAppendString(&tail,
                                 typename_name.components.value.p[i]);
            }
            Vector tail_args;
            VectorInit(&tail_args);
            for (size_t i = template_index + 1;
                 i < typename_name.template_arguments.length; i++) {
              VectorAppend(&tail_args,
                           typename_name.template_arguments.value.p[i]);
            }
            type_record = AliasTemplateIdMemberType(parser, base, parsed_args,
                                                    &tail, &tail_args);
            VectorDestruct(&tail_args);
            if (type_record == NULL) {
              type_record = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
              type_record->template_origin = base;
              type_record->template_arguments =
                  TemplateArgumentVectorCopy(parsed_args);
              TypeMutableDependent(type_record)->dependent_member_name =
                  NewString(tail.value);
              TypeMutableDependent(type_record)
                  ->dependent_member_template_arguments = NewVector();
              for (size_t i = template_index + 1;
                   i < typename_name.template_arguments.length; i++) {
                Vector* component_args =
                    typename_name.template_arguments.value.p[i];
                VectorAppend(TypeMutableDependent(type_record)
                                 ->dependent_member_template_arguments,
                             component_args != NULL
                                 ? TemplateArgumentVectorCopy(component_args)
                                 : NULL);
              }
            }
            type |= type_record->type;
            StringDestruct(&tail);
          } else {
            SyntaxError(parser->syntax, "Unknown type name %s",
                        typename_name.spelling.value);
            ReportStdHeaderSuggestion(parser->syntax, &typename_name);
          }
          }
        } else {
          SyntaxError(parser->syntax, "Unknown type name %s",
                      typename_name.spelling.value);
          ReportStdHeaderSuggestion(parser->syntax, &typename_name);
        }
        }
      }
      LexCheckpointDestruct(&typename_name_start);
      FullyQualifiedIdentifierDestruct(&typename_name);
      }
    } else if (allow_typedef &&
               (SyntaxCurrentTokenStartsQualifiedName(parser->syntax) ||
                (parser->syntax->parsing_friend_type_specifier &&
                 SyntaxCurrentIdentifierFollowedByScopeOperator(
                     parser->syntax)))) {
      FullyQualifiedIdentifier typedef_name;
      FullyQualifiedIdentifierInit(&typedef_name);
      SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
          parser->syntax, &typedef_name, TC(decl));
      Symbol* symbol = SyntaxFindQualifiedSymbol(parser->syntax, &typedef_name);
      // `absl::InlinedVector<T, N, A>` written inside `InlinedVector` itself
      // (a friend parameter, a return type) names the class being defined.
      // Namespace lookup misses that tag until the class-head is published.
      if (symbol == NULL && CompilerIsCXX() &&
          typedef_name.components.length > 0) {
        Struct* owner = CurrentClassBeingParsed(parser);
        String* last = typedef_name.components.value.p[
            typedef_name.components.length - 1];
        if (owner != NULL && owner->tag_symbol != NULL &&
            CurrentClassNameMatchesTypeName(owner, last)) {
          symbol = owner->tag_symbol;
        }
      }
      // A namespace-scope class that has only been forward-declared is a tag.
      // Its injected-class-name is added when the class is defined, so
      // `namespace::Forward` is invisible to ordinary qualified lookup until
      // then.  Unqualified lookup already falls back to the tag table.
      if (symbol == NULL && CompilerIsCXX()) {
        Symbol* tag = SyntaxFindQualifiedTag(parser->syntax, &typedef_name);
        if (tag != NULL && tag->type != NULL &&
            (TypeIsStructOrUnion(tag->type) || TypeIsEnum(tag->type))) {
          symbol = tag;
        }
      }
      if (symbol != NULL &&
          (StorageIs(symbol->storage, STO(typedef)) ||
           SymbolIsTagSymbol(symbol))) {
        // `ClassTemplate<Args>::nested_typedef` whose typedef still names a
        // parameter of ClassTemplate (`using type = T`) must stay deferred.
        // Copying the primary's typedef makes T collide with the enclosing
        // template's parameter 0 (`Spec<int... Xs> : MD<Base, Xs...>::type`).
        bool member_alias_args_concrete = false;
        if (SymbolExtraOf(symbol)->alias_template != NULL &&
            !parser->syntax->parsing_template_declaration &&
            typedef_name.components.length >= 2 &&
            typedef_name.template_arguments.length >=
                typedef_name.components.length) {
          member_alias_args_concrete = true;
          for (size_t i = 0; i < typedef_name.template_arguments.length; i++) {
            Vector* component_args =
                typedef_name.template_arguments.value.p[i];
            if (component_args != NULL &&
                TemplateArgumentVectorContainsTemplateParameter(
                    component_args)) {
              member_alias_args_concrete = false;
              break;
            }
          }
        }
        TypeRecord* deferred_member = NULL;
        if (StorageIs(symbol->storage, STO(typedef)) &&
            symbol->type != NULL &&
            TypeContainsTemplateParameter(symbol->type) &&
            !member_alias_args_concrete) {
          deferred_member =
              TryBuildDependentTemplateIdMemberType(parser, &typedef_name);
          if (deferred_member != NULL) {
            deferred_member =
                ResolveConcreteDependentMemberType(parser, deferred_member);
            if (deferred_member == NULL) {
              deferred_member = InvalidInstantiatedMemberType(parser, symbol);
            }
          }
        }
        if (deferred_member != NULL) {
          type_record = deferred_member;
          type |= type_record->type;
        } else {
        symbol->flags.used = true;
        Vector* args = NULL;
        if (symbol->flags.is_template) {
          if (typedef_name.template_arguments.length > 0) {
            Vector* parsed_args =
                typedef_name.template_arguments.value.p[
                    typedef_name.template_arguments.length - 1];
            args = TemplateArgumentVectorCopy(parsed_args);
          } else if (LexLookingAt(lex, TOK(less))) {
            args = SyntaxParseTemplateArgumentList(parser->syntax, TC(decl));
          }
        }
        if (symbol->flags.is_template &&
            !symbol->flags.is_template_template_parameter && args != NULL &&
            (SymbolExtraOf(symbol)->alias_template != NULL ||
             !TypeIsStructOrUnion(symbol->type)) &&
            !CXXAliasTemplatePatternNamesClassTemplate(symbol) &&
            !TemplateArgumentVectorContainsTemplateParameter(args) &&
            !(parser->syntax->parsing_template_declaration &&
              AliasArgumentsExpandPack(args))) {
          Vector* completed_args = CompleteAliasTemplateArguments(parser, symbol, args);
          if (completed_args != NULL) {
            if (!ConceptsConstraintSatisfied(
                    SymbolExtraOf(symbol)->associated_constraint,
                    completed_args)) {
              SyntaxError(parser->syntax,
                          "constraints not satisfied for alias template %s",
                          symbol->name.value);
              ConceptsReportAssociatedConstraintFailure(
                  SymbolExtraOf(symbol)->associated_constraint, completed_args,
                  symbol->location, NULL);
              type_record = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
            } else {
              // A member alias is written with only its own arguments
              // (`ElementType<1>`), while its pattern also names the enclosing
              // class parameters (`tuple_element<N, tuple<T, U>>`).  Substituting
              // the short list would bind `1` to `T`.  Place the alias
              // arguments at their parameter indices and leave the class
              // parameters as holes.  A concrete
              // `Layout<Ts...>::WithStaticSizes<1, 0, 4>` also needs that
              // specialization as the substitution target so `Ts...` is the
              // class argument pack, not a hole.
              Struct* saved_source = parser->template_substitution_source;
              Struct* saved_target = parser->template_substitution_target;
              TypeRecord* base_type = NULL;
              if (member_alias_args_concrete &&
                  typedef_name.components.length >= 2) {
                size_t base_index = typedef_name.components.length - 2;
                FullyQualifiedIdentifier prefix;
                FullyQualifiedIdentifierInit(&prefix);
                prefix.absolute = typedef_name.absolute;
                prefix.is_qualified = prefix.absolute || base_index > 0;
                for (size_t i = 0; i <= base_index; i++) {
                  String* component = typedef_name.components.value.p[i];
                  if (prefix.spelling.length != 0 || prefix.absolute) {
                    StringAppend(&prefix.spelling, "::");
                  }
                  StringAppendString(&prefix.spelling, component);
                  VectorAppend(&prefix.components,
                               NewString(component->value));
                  VectorAppend(
                      &prefix.template_arguments,
                      TemplateArgumentVectorCopy(
                          typedef_name.template_arguments.value.p[i]));
                }
                Symbol* base_symbol =
                    SyntaxFindQualifiedSymbol(parser->syntax, &prefix);
                Vector* base_args =
                    typedef_name.template_arguments.value.p[base_index];
                FullyQualifiedIdentifierDestruct(&prefix);
                if (base_symbol != NULL && base_symbol->flags.is_template &&
                    base_args != NULL &&
                    TypeIsStructOrUnion(base_symbol->type)) {
                  Vector* copied_base = TemplateArgumentVectorCopy(base_args);
                  base_type = InstantiateClassTemplateForMemberLookup(
                      parser, base_symbol, copied_base);
                  VectorDeleteWithContents(
                      copied_base,
                      (VectorElementDestructor)TemplateArgumentDelete,
                      /*free_element=*/false);
                }
                if (base_type != NULL && TypeIsStructOrUnion(base_type) &&
                    base_type->info.struct_info != NULL) {
                  parser->template_substitution_target =
                      base_type->info.struct_info;
                  if (base_type->template_origin != NULL &&
                      base_type->template_origin->type != NULL &&
                      TypeIsStructOrUnion(base_type->template_origin->type)) {
                    parser->template_substitution_source =
                        base_type->template_origin->type->info.struct_info;
                  }
                }
              }
              Vector* pattern_args =
                  MemberAliasPatternArguments(parser, symbol, completed_args);
              Vector* subst_args =
                  pattern_args != NULL ? pattern_args : completed_args;
              type_record =
                  SubstituteTemplateParameters(parser, symbol->type,
                                               subst_args);
              if (pattern_args != NULL) {
                VectorDeleteWithContents(
                    pattern_args,
                    (VectorElementDestructor)TemplateArgumentDelete,
                    /*free_element=*/false);
              }
              type_record = TypeMaterializeClassTemplateSpecialization(
                  parser->syntax, type_record);
              parser->template_substitution_source = saved_source;
              parser->template_substitution_target = saved_target;
              TypeRecordDelete(base_type);
            }
            VectorDeleteWithContents(
                completed_args, (VectorElementDestructor)TemplateArgumentDelete,
                /*free_element=*/false);
          } else {
            type_record = TypeRecordCopy(symbol->type);
          }
        } else if (symbol->flags.is_template && args != NULL &&
                   CXXAliasTemplatePatternNamesClassTemplate(symbol) &&
                   (!parser->syntax->parsing_template_declaration ||
                    ClassTemplateIdIsConcrete(parser, symbol, args))) {
          // `absl::Flag<int>` is a qualified forwarding alias
          // (`using Flag = flags_internal::Flag<T>`).  The generic alias
          // path above skips those, and the class-template path requires
          // `alias_template == NULL`, so the name was copied as the primary
          // template.  Instantiate it the same way an unqualified `Flag<int>`
          // is instantiated.
          type_record = InstantiateSimpleClassTemplate(parser, symbol, args);
        } else if (symbol->flags.is_template && args != NULL &&
                   SymbolExtraOf(symbol)->alias_template == NULL &&
                   TypeIsStructOrUnion(symbol->type) &&
                   (!parser->syntax->parsing_template_declaration ||
                    ClassTemplateIdIsConcrete(parser, symbol, args))) {
          type_record = InstantiateSimpleClassTemplate(parser, symbol, args);
        } else {
          bool forwarding_member_alias_id =
              AliasIdForwardsDependentMemberTemplate(parser, symbol, args);
          TypeRecord* alias_member =
              !forwarding_member_alias_id && symbol->flags.is_template &&
                      TemplateArgumentVectorContainsTemplateParameter(args)
                  ? AliasTemplateIdMemberType(parser, symbol, args, NULL, NULL)
                  : NULL;
          if (alias_member != NULL) {
            type_record = alias_member;
          } else if (forwarding_member_alias_id) {
            // Do not copy the alias pattern (`typename super_type::key_arg<K>`)
            // onto this template-id.  The pattern shares type nodes with other
            // uses; partial substitution later collapses parameters to a base
            // class in every signature that referenced the same nodes.
            type_record =
                NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
            type_record->template_origin = symbol;
            type_record->template_arguments = args;
            args = NULL;
          } else {
            type_record = NamedMemberTypedefType(parser, symbol);
          }
          if (type_record != NULL && !forwarding_member_alias_id &&
              alias_member == NULL) {
            if (symbol->flags.is_template_template_parameter) {
              type_record->template_origin = symbol;
            }
            if (symbol->flags.is_template && args == NULL &&
                !parser->syntax->parsing_template_declaration &&
                SymbolExtraOf(symbol)->alias_template != NULL &&
                !CXXAliasTemplateIsDeducible(symbol)) {
              SyntaxError(parser->syntax,
                          "Alias template %s does not name a deducible class "
                          "template",
                          symbol->name.value);
            }
            if (symbol->flags.is_template && args == NULL &&
                CXXBareTemplateNameIsPlaceholder(parser, symbol) &&
                TypeIsStructOrUnion(symbol->type)) {
              if (CXXAliasTemplateIsDeducible(symbol)) {
                SetCXXAliasTemplatePlaceholderOrigin(symbol, type_record);
              } else {
                type_record->template_origin = symbol;
              }
            }
            if (symbol->flags.is_template && args != NULL &&
                (parser->syntax->current_template_parameters != NULL ||
                 TemplateArgumentVectorContainsTemplateParameter(args))) {
              if (SymbolExtraOf(symbol)->alias_template == NULL &&
                  TypeIsStructOrUnion(symbol->type) &&
                  symbol->type->info.struct_info != NULL) {
                Vector* completed = CompleteClassTemplateArguments(
                    parser, symbol->type->info.struct_info, args);
                if (completed != NULL) {
                  VectorDeleteWithContents(
                      completed,
                      (VectorElementDestructor)TemplateArgumentDelete,
                      /*free_element=*/false);
                }
              }
              type_record->template_origin = symbol;
              type_record->template_arguments = args;
              args = NULL;
            }
          }
        }
        if (type_record == NULL) {
          type_record = InvalidInstantiatedMemberType(parser, symbol);
        }
        type |= type_record->type;
        if (args != NULL) {
          VectorDeleteWithContents(
              args, (VectorElementDestructor)TemplateArgumentDelete,
              /*free_element=*/false);
        }
        }
      } else if (parser->syntax->parsing_friend_type_specifier) {
        type_record = BuildDependentMemberTemplateTypename(
            parser, &typedef_name,
            /*require_member_template_id=*/false);
        if (type_record == NULL) {
          type_record =
              TryBuildDependentTemplateIdMemberType(parser, &typedef_name);
        }
        if (type_record != NULL) {
          type |= type_record->type;
        } else {
          SyntaxError(parser->syntax, "Unknown type name %s",
                      typedef_name.spelling.value);
          ReportStdHeaderSuggestion(parser->syntax, &typedef_name);
        }
      } else {
        type_record =
            TryBuildDependentTemplateIdMemberType(parser, &typedef_name);
        if (type_record != NULL) {
          type |= type_record->type;
        } else {
          SyntaxError(parser->syntax, "Unknown type name %s",
                      typedef_name.spelling.value);
          ReportStdHeaderSuggestion(parser->syntax, &typedef_name);
        }
      }
      FullyQualifiedIdentifierDestruct(&typedef_name);
    } else if (allow_typedef && tok == TOK(identifier)) {
      // Identifier.  If this is a known typedef name consume it
      // and keep the type.
      String typedef_name;
      StringInit(&typedef_name, lex->spelling.value);
      Symbol* symbol = SyntaxFindSymbol(parser->syntax, &typedef_name);
      if (symbol != NULL && !symbol->flags.is_template &&
          LexLookingAt(lex, TOK(less))) {
        Symbol* tag_symbol = SyntaxFindTag(parser->syntax, &typedef_name);
        if (tag_symbol != NULL && tag_symbol->flags.is_template &&
            tag_symbol->type != NULL && TypeIsStructOrUnion(tag_symbol->type)) {
          symbol = tag_symbol;
        }
      }
      if (symbol == NULL) {
        Symbol* tag_symbol = SyntaxFindTag(parser->syntax, &typedef_name);
        if (tag_symbol != NULL && tag_symbol->flags.is_template &&
            tag_symbol->type != NULL && TypeIsStructOrUnion(tag_symbol->type)) {
          symbol = tag_symbol;
        }
      }
      if (symbol == NULL) {
        symbol = FindCurrentClassNestedType(parser, &typedef_name);
      }
      TypeRecord* dependent_qualified = NULL;
      if (TryParseTemplateParameterQualifiedType(parser, symbol,
                                                 &dependent_qualified)) {
        type_record = dependent_qualified;
        type |= type_record->type;
        goto simple_typedef_done;
      }
      TypeRecord* current_class_type =
          ParseCurrentClassTemplateType(parser, &typedef_name);
      if (current_class_type != NULL) {
        type_record = current_class_type;
        type |= type_record->type;
      } else if (symbol != NULL) {
        // Reference to a typedef?
        if (StorageIs(symbol->storage, STO(typedef))) {
          // Naming a typedef as a type counts as a use of it
          // (-Wunused-local-typedef).
          symbol->flags.used = true;
          LexNextToken(lex);
          Vector* args = NULL;
          if (symbol->flags.is_template && LexLookingAt(lex, TOK(less))) {
            args = SyntaxParseTemplateArgumentList(parser->syntax, TC(decl));
          }
          TypeRecord* inherited =
              InheritedTemplateType(parser, symbol, &typedef_name, args);
          if (inherited != NULL) {
            type_record = TypeRecordCopy(inherited);
          } else if (symbol->flags.is_template &&
              !symbol->flags.is_template_template_parameter && args != NULL &&
              !TypeIsStructOrUnion(symbol->type) &&
              !CXXAliasTemplatePatternNamesClassTemplate(symbol) &&
              !TemplateArgumentVectorContainsTemplateParameter(args) &&
              !(parser->syntax->parsing_template_declaration &&
                AliasArgumentsExpandPack(args))) {
            Vector* completed_args = CompleteAliasTemplateArguments(parser, symbol, args);
            if (completed_args != NULL) {
              if (!ConceptsConstraintSatisfied(
                      SymbolExtraOf(symbol)->associated_constraint,
                      completed_args)) {
                SyntaxError(parser->syntax,
                            "constraints not satisfied for alias template %s",
                            symbol->name.value);
                ConceptsReportAssociatedConstraintFailure(
                    SymbolExtraOf(symbol)->associated_constraint,
                    completed_args, symbol->location, NULL);
                type_record =
                    NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
              } else {
                // Member alias arguments are only the alias's own parameters.
                // Align them onto those indices so a concrete `ElementType<1>`
                // does not bind `1` to the enclosing class's first parameter.
                Vector* pattern_args = MemberAliasPatternArguments(
                    parser, symbol, completed_args);
                Vector* subst_args =
                    pattern_args != NULL ? pattern_args : completed_args;
                type_record = SubstituteTemplateParameters(
                    parser, symbol->type, subst_args);
                if (pattern_args != NULL) {
                  VectorDeleteWithContents(
                      pattern_args,
                      (VectorElementDestructor)TemplateArgumentDelete,
                      /*free_element=*/false);
                }
                type_record = TypeMaterializeClassTemplateSpecialization(
                    parser->syntax, type_record);
              }
              VectorDeleteWithContents(
                  completed_args,
                  (VectorElementDestructor)TemplateArgumentDelete,
                  /*free_element=*/false);
            } else {
              type_record = TypeRecordCopy(symbol->type);
            }
          } else if (symbol->flags.is_template && args != NULL &&
              TypeIsStructOrUnion(symbol->type) &&
              (!parser->syntax->parsing_template_declaration ||
               ClassTemplateIdIsConcrete(parser, symbol, args))) {
            type_record = InstantiateSimpleClassTemplate(parser, symbol, args);
          } else {
            bool forwarding_member_alias_id =
                AliasIdForwardsDependentMemberTemplate(parser, symbol, args);
            TypeRecord* alias_member =
                !forwarding_member_alias_id && symbol->flags.is_template &&
                        TemplateArgumentVectorContainsTemplateParameter(args)
                    ? AliasTemplateIdMemberType(parser, symbol, args, NULL,
                                                NULL)
                    : NULL;
            if (alias_member != NULL) {
              type_record = alias_member;
            } else if (forwarding_member_alias_id) {
              type_record =
                  NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
              type_record->template_origin = symbol;
              type_record->template_arguments = args;
              args = NULL;
            } else {
              type_record = NamedMemberTypedefType(parser, symbol);
              if (type_record == NULL) {
                type_record = InvalidInstantiatedMemberType(parser, symbol);
              }
              if (symbol->flags.is_template_template_parameter) {
                type_record->template_origin = symbol;
              }
              if (symbol->flags.is_template && args == NULL &&
                  !parser->syntax->parsing_template_declaration &&
                  SymbolExtraOf(symbol)->alias_template != NULL &&
                  !CXXAliasTemplateIsDeducible(symbol)) {
                SyntaxError(parser->syntax,
                            "Alias template %s does not name a deducible class "
                            "template",
                            symbol->name.value);
              }
              if (symbol->flags.is_template && args == NULL &&
                  CXXBareTemplateNameIsPlaceholder(parser, symbol) &&
                  TypeIsStructOrUnion(symbol->type)) {
                if (CXXAliasTemplateIsDeducible(symbol)) {
                  SetCXXAliasTemplatePlaceholderOrigin(symbol, type_record);
                } else {
                  type_record->template_origin = symbol;
                }
              }
              // A template alias used with arguments inside another template
              // declaration is a dependent alias template-id: record the alias as
              // origin and keep the supplied arguments so it is expanded (by
              // substituting the alias pattern) once they become concrete.  This
              // must also apply when the alias's pattern is not itself a
              // class/union (e.g. `using alt_t = typename alt<I, V>::type;`),
              // otherwise the arguments would be dropped and the alias pattern's
              // own parameters would leak into the enclosing template.
              if (symbol->flags.is_template && args != NULL &&
                  parser->syntax->current_template_parameters != NULL) {
                type_record->template_origin = symbol;
                if (type_record->template_arguments != NULL) {
                  VectorDeleteWithContents(
                      type_record->template_arguments,
                      (VectorElementDestructor)TemplateArgumentDelete,
                      /*free_element=*/false);
                }
                type_record->template_arguments = args;
                args = NULL;
              }
            }
          }
          type |= type_record->type;
          if (args != NULL) {
            VectorDeleteWithContents(
                args, (VectorElementDestructor)TemplateArgumentDelete,
                /*free_element=*/false);
          }
        } else if (CompilerIsCXX() && SymbolIsTagSymbol(symbol) &&
                   !(symbol->flags.is_template &&
                     TypeIsStructOrUnion(symbol->type))) {
          // A class-template tag used without arguments (`Box x = Box<T>{}`)
          // must keep `template_origin` so CTAD can run.  The plain tag copy
          // below would drop that and leave `operator->` on the primary.
          symbol->flags.used = true;
          LexNextToken(lex);
          type_record = TypeRecordCopy(symbol->type);
          type |= type_record->type;
        } else if (symbol->flags.is_template && symbol->type != NULL &&
                   TypeIsStructOrUnion(symbol->type)) {
          symbol->flags.used = true;
          LexNextToken(lex);
          Vector* args = NULL;
          if (LexLookingAt(lex, TOK(less))) {
            args = SyntaxParseTemplateArgumentList(parser->syntax, TC(decl));
          }
          TypeRecord* inherited =
              InheritedTemplateType(parser, symbol, &typedef_name, args);
          if (inherited != NULL) {
            type_record = TypeRecordCopy(inherited);
          } else if (ClassTemplateIdIsConcrete(parser, symbol, args)) {
            type_record = InstantiateSimpleClassTemplate(parser, symbol, args);
          } else {
            type_record = TypeRecordCopy(symbol->type);
            type_record->template_origin = symbol;
            if (args != NULL) {
              type_record->template_arguments = args;
              args = NULL;
            }
          }
          type |= type_record->type;
          if (args != NULL) {
            VectorDeleteWithContents(
                args, (VectorElementDestructor)TemplateArgumentDelete,
                /*free_element=*/false);
          }
        }
      } else if (CompilerIsCXX()) {
        Symbol* tag = SyntaxFindTag(parser->syntax, &typedef_name);
        if (tag != NULL && tag->type != NULL &&
            TypeIsStructOrUnion(tag->type)) {
          LexNextToken(lex);
          type_record = TypeRecordCopy(tag->type);
          type |= type_record->type;
        }
      }
    simple_typedef_done:
      StringDestruct(&typedef_name);
    }
  }

  // Check for struct, union or enum and parse it if necessary.
  if (type_record == NULL &&
      (type & (kTypeStruct | kTypeUnion | kTypeEnum)) != 0) {
    
    Symbol* tag;
    TypeParser composite_parser;
    TypeParserInit(&composite_parser, parser->lex, parser->syntax,
                   STO(implicit), kParsingStructOrUnion);
    composite_parser.cxx_member_owner = parser->cxx_member_owner;
    composite_parser.parsing_direct_class_template =
        parser->parsing_direct_class_template;
    composite_parser.parsing_type_id = parser->parsing_type_id;
    // A nested class is parsed by a fresh TypeParser.  Share the enclosing
    // class's deferred-body list so the nested class's inline bodies stay
    // deferred until the enclosing class is complete.
    composite_parser.deferred_inline_bodies = parser->deferred_inline_bodies;
    composite_parser.deferred_noexcept_specifiers =
        parser->deferred_noexcept_specifiers;
    composite_parser.deferred_contracts = parser->deferred_contracts;
    composite_parser.deferred_static_asserts = parser->deferred_static_asserts;
    
    if ((type & (kTypeStruct | kTypeUnion)) != 0) {
      bool is_union = (type & kTypeUnion) != 0;
      bool is_class = tok == TOK(class);
      tag = TypeParserParseStruct(&composite_parser, is_union, is_class);
    } else {
      tag = TypeParserParseEnum(&composite_parser);
    }
    if (tag != NULL) {
      // We need to copy the type record because it is held in the
      // struct tag and we need to apply our qualifiers to it for this
      // type definition.  For example, this might be:
      //   const struct Foo;
      // and the type record will be the one inside the symbol for 'Foo'
      type_record = TypeRecordCopy(tag->type);
      type |= type_record->type;
      
      if (LexMatch(lex, TOK(const))) {
        quals |= kQualConst;
      } else if (LexMatch(lex, TOK(volatile))) {
        quals |= kQualVolatile;
      } else if (LexMatch(lex, TOK(restrict))) {
        quals |= kQualRestrict;
      }
      SetQualifiers(type_record, GetQualifiers(type_record) | quals);
    }
    TypeParserDestruct(&composite_parser);
  }

  result->type = type;
  result->quals = quals;
  result->type_record = type_record;
}

// This is a list of all the valid type combinations.
// These come from the C99 spec, section 6.7.2.
static Type valid_types[] = {
  kTypeVoid,
  
  kTypeChar,
  kTypeChar | kTypeSigned,
  kTypeChar | kTypeUnsigned,
  
  kTypeChar8,
  kTypeChar16,
  kTypeChar32,

  kTypeShort,
  kTypeShort | kTypeSigned,
  kTypeShort | kTypeInt,
  kTypeShort | kTypeSigned | kTypeInt,
  kTypeShort | kTypeUnsigned,
  kTypeShort | kTypeUnsigned | kTypeInt,
  
  kTypeInt,
  kTypeInt | kTypeSigned,
  kTypeSigned,
  kTypeUnsigned,
  kTypeUnsigned | kTypeInt,
  
  kTypeLong,
  kTypeLong | kTypeInt,
  kTypeLong | kTypeSigned,
  kTypeLong | kTypeSigned | kTypeInt,
  kTypeLong | kTypeUnsigned,
  kTypeLong | kTypeUnsigned | kTypeInt,
  
  kTypeLongLong,
  kTypeLongLong | kTypeSigned,
  kTypeLongLong | kTypeInt,
  kTypeLongLong | kTypeSigned | kTypeInt,
  kTypeLongLong | kTypeUnsigned,
  kTypeLongLong | kTypeUnsigned | kTypeInt,

  kTypeInt128,
  kTypeInt128 | kTypeSigned,
  kTypeInt128 | kTypeUnsigned,

  kTypeWchar,
  
  kTypeFloat,
  kTypeFloat | kTypeComplex,
  
  kTypeDouble,
  kTypeDouble | kTypeLong,
  kTypeComplex,
  kTypeComplex | kTypeLong,
  kTypeComplex | kTypeLongDouble,
  kTypeDouble | kTypeComplex,
  kTypeDouble | kTypeLong | kTypeComplex,
  
  kTypeBool,

  kTypeAuto,
  
  kTypeStruct,
  
  kTypeUnion,
  
  kTypeEnum,
};

#define NUM_VALID_TYPES (sizeof(valid_types)/sizeof(valid_types[0]))

static bool IsValidType(Type t) {
  for (size_t i = 0; i < NUM_VALID_TYPES; i++) {
    if (t == valid_types[i]) {
      return true;
    }
  }
  return false;
}

static bool IsValidQualiferCombo(Qualifiers q1, Qualifiers q2) {
  return (q1 & q2) == 0;
}

static void TypeComboError1(Syntax* syntax, Type t1, Type t2) {
  String error;
  StringInit(&error, "");
  TypeToString(t1, &error);
  if (t2 != kTypeImplicit) {
    StringAppend(&error, " and ");
    TypeToString(t2, &error);
  }
  SyntaxError(syntax, "Invalid type combination; can't combine %s",
              error.value);
  StringDestruct(&error);
}

static void TypeComboError2(Syntax* syntax, TypeRecord* t1, Type t2) {
  String error;
  StringInit(&error, "defined type ");
  TypeRecordToString(t1, &error);
  StringAppend(&error, " and ");
  TypeToString(t2, &error);
  SyntaxError(syntax, "Invalid type combination; can't combine %s",
              error.value);
  StringDestruct(&error);
}

static void TypeComboError3(Syntax* syntax, TypeRecord* t1, TypeRecord* t2) {
  String error;
  StringInit(&error, "defined type ");
  TypeRecordToString(t1, &error);
  StringAppend(&error, " and defined type ");
  TypeRecordToString(t2, &error);
  SyntaxError(syntax, "Invalid type combination; can't combine %s",
              error.value);
  StringDestruct(&error);
}

static void QualifierComboError(Syntax* syntax, Qualifiers q1, Qualifiers q2) {
  String error;
  StringInit(&error, "");
  QualifiersToString(q1, &error);
  StringAppend(&error, " and ");
  QualifiersToString(q2, &error);
  SyntaxError(syntax, "Invalid type combination; can't combine %s",
              error.value);
  StringDestruct(&error);
}

// Type specifiers can be split into pieces.  For example you could
// have:
//
// int extern unsigned foo;
//
// Where the 'int' and 'unsigned' are split by a storage specifier.
// This function combines two type specifiers if it can and issues
// errors and warnings as necessary.
static void CombineTypeSpecifiers(Syntax* syntax,
                                  PartialTypeSpecifier* t1,
                                  PartialTypeSpecifier* t2,
                                  PartialTypeSpecifier* result) {
  *result = (PartialTypeSpecifier){0};
  // Check for a valid type.  You can't combine types that contain the
  // same bits:
  // e.g. short short
  // However, we need to handle 'long long'.
  if ((t1->type & kTypeLong) != 0 && (t2->type & kTypeLong) != 0) {
    t1->type &= ~kTypeLong;
    t1->type |= kTypeLongLong;
    t2->type = kTypeImplicit;
  }
  if (t1->type_record != NULL || t2->type_record != NULL) {
    // Either t1->type_record or t2->type_record is non-NULL. Put the non-NULL
    // one in t1 so qualifier-only combinations like `const T` and `T const`
    // can be handled before the primitive valid-type check sees T's internal
    // unknown marker.
    if (t1->type_record == NULL) {
      PartialTypeSpecifier* tmp = t1;
      t1 = t2;
      t2 = tmp;
    }
    if (TypeIsBitInt(t1->type_record) && t2->type_record == NULL &&
        (t2->type == kTypeSigned || t2->type == kTypeUnsigned)) {
      bool conflicting_sign =
          (t2->type == kTypeSigned && TypeIsUnsigned(t1->type_record));
      if (conflicting_sign) {
        TypeComboError2(syntax, t1->type_record, t2->type);
        PartialTypeSetError(result);
      } else if (t2->type == kTypeUnsigned) {
        t1->type_record->type &= ~kTypeSigned;
        t1->type_record->type |= kTypeUnsigned;
      }
      if (!IsValidQualiferCombo(t1->quals, t2->quals)) {
        QualifierComboError(syntax, t1->quals, t2->quals);
        PartialTypeSetError(result);
      }
      result->type = t1->type_record->type;
      result->quals = t1->quals | t2->quals;
      result->type_record = t1->type_record;
      return;
    }
    if (t2->type_record != NULL) {
      TypeComboError3(syntax, t1->type_record, t2->type_record);
      PartialTypeSetError(result);
    } else if (t2->type != kTypeImplicit) {
      TypeComboError2(syntax, t1->type_record, t2->type);
      PartialTypeSetError(result);
    }
    if (!IsValidQualiferCombo(t1->quals, t2->quals)) {
      QualifierComboError(syntax, t1->quals, t2->quals);
      PartialTypeSetError(result);
    }
    result->type = t1->type;
    result->quals = t1->quals | t2->quals;
    result->type_record = t1->type_record;
    return;
  }
  result->type = t1->type | t2->type;
  
  bool type_ok = result->type == kTypeImplicit ||
                 (t1->type & t2->type) == 0;
  if (type_ok && PartialTypeBits(result) != kTypeImplicit) {
    type_ok = IsValidType(PartialTypeBits(result));
  }
  if (!type_ok) {
    TypeComboError1(syntax, t1->type, t2->type);
    PartialTypeSetError(result);
  }
  
  // Convert 'long double' to kTypeLongDouble.
  if ((result->type & (kTypeLong | kTypeDouble)) == (kTypeLong | kTypeDouble)) {
    result->type &= ~(kTypeLong | kTypeDouble);
    result->type |= kTypeLongDouble;
  }
  
  // Can't combine qualifiers if they are the same.
  // e.g. const const
  if (!IsValidQualiferCombo(t1->quals, t2->quals)) {
    QualifierComboError(syntax, t1->quals, t2->quals);
    PartialTypeSetError(result);
  }
  result->quals = t1->quals | t2->quals;
  result->type_record = NULL;

  if (PartialTypeHasError(result)) {
    return;
  }
  return;
}

void TypeParserParseAndCombineTypes(TypeParser* parser,
                                    PartialTypeSpecifier* prev,
                                    PartialTypeSpecifier* out) {
  PartialTypeSpecifier curr;
  ParseTypeSpecifier(parser, prev->type == kTypeImplicit, &curr);
  if (prev->type == kTypeImplicit && prev->quals == kQualPlain) {
    *out = curr;
    return;
  }
  CombineTypeSpecifiers(parser->syntax, prev, &curr, out);
}

// Given a ParseTypeSpecifier, build a TypeRecord.
TypeRecord* TypeParserBuildTypeRecord(TypeParser* parser, PartialTypeSpecifier* type) {
  if (PartialTypeHasError(type)) {
    return NewTypeRecordWithSize(kTypeInt, kQualPlain);
  }
  if (type->type_record == NULL) {
    if (type->type == kTypeImplicit) {
      return NULL;
    }
    if ((type->type & kTypeComplex) != 0) {
      Type element_type = kTypeDouble;
      if ((type->type & (kTypeLong | kTypeLongDouble)) != 0) {
        element_type = kTypeLongDouble;
      } else if ((type->type & kTypeFloat) != 0) {
        element_type = kTypeFloat;
      }
      return NewComplexTypeRecord(element_type, type->quals);
    }
    return NewTypeRecordWithSize(PartialTypeBits(type), type->quals);
  } else {
    // Add qualifiers to typedef copy.
    type->type_record =
        TypeRecordAddQualifiers(type->type_record, type->quals);
    if (TypeIsBitInt(type->type_record) &&
        type->type_record->bit_width == 1 &&
        !TypeIsUnsigned(type->type_record)) {
      SyntaxError(parser->syntax, "signed _BitInt width must be at least 2");
    }
    return type->type_record;
  }
}

static bool LookingAtCXXTypePackIndex(TypeParser* parser);
static void ParseCXXTypePackIndex(TypeParser* parser, TypeRecord* base_type);

TypeRecord* TypeParserParseType(TypeParser* parser, bool needed) {
  Syntax* syntax = parser->syntax;
  if (syntax != NULL) {
    syntax->defined_unnamed_tag = NULL;
  }
  
  PartialTypeSpecifier type_specifier = {
    .type = kTypeImplicit,
    .quals = kQualPlain,
    .type_record = NULL,
  };

  // Leading __attribute__((...)) specifiers (GCC extension) before the type.
  TypeParserSkipAttributes(parser);

  while (parser->found_void || SyntaxLookingAtType(syntax) ||
         CurrentClassTemplateNameStartsType(parser)) {
    if (parser->allow_constexpr_decl_specifier &&
        LexMatch(parser->lex, TOK(constexpr))) {
      if (parser->is_constexpr) {
        SyntaxError(parser->syntax, "Duplicate 'constexpr' specifier");
      }
      parser->is_constexpr = true;
      continue;
    }
    if (type_specifier.type != kTypeImplicit &&
        (SyntaxCurrentIdentifierFollowedByScopeOperator(syntax) ||
         SyntaxCurrentIdentifierFollowedByMemberPointerDeclarator(syntax))) {
      // `int S::*` is a member-pointer declarator, not a second type specifier.
      break;
    }
    PartialTypeSpecifier new_type_specifier;
    ParseTypeSpecifier(parser, type_specifier.type == kTypeImplicit,
                       &new_type_specifier);
    if (new_type_specifier.type == kTypeImplicit &&
        new_type_specifier.quals == kQualPlain &&
        new_type_specifier.type_record == NULL) {
      break;
    }
    if (type_specifier.type == kTypeImplicit && type_specifier.quals == kQualPlain) {
      type_specifier = new_type_specifier;
    } else {
      PartialTypeSpecifier combined;
      CombineTypeSpecifiers(parser->syntax, &type_specifier, &new_type_specifier,
                            &combined);
      type_specifier = combined;
    }
  }
  // No type?
  if (type_specifier.type == kTypeImplicit &&
      type_specifier.type_record == NULL) {
    if (needed) {
      SyntaxError(parser->syntax, "Type expected");
      SyntaxRecover(parser->syntax, TC(semicolon) | TC(type));
      return NewTypeRecordWithSize(kTypeInt, kQualPlain);
    }
    return NULL;
  }
  TypeRecord* built = TypeParserBuildTypeRecord(parser, &type_specifier);
  if (LookingAtCXXTypePackIndex(parser)) {
    ParseCXXTypePackIndex(parser, built);
    while (LexLookingAt(parser->lex, TOK(const)) ||
           LexLookingAt(parser->lex, TOK(volatile)) ||
           LexLookingAt(parser->lex, TOK(restrict))) {
      if (LexMatch(parser->lex, TOK(const))) {
        SetQualifiers(built, GetQualifiers(built) | kQualConst);
      } else if (LexMatch(parser->lex, TOK(volatile))) {
        SetQualifiers(built, GetQualifiers(built) | kQualVolatile);
      } else {
        LexMatch(parser->lex, TOK(restrict));
        SetQualifiers(built, GetQualifiers(built) | kQualRestrict);
      }
    }
  }
  return built;
}

static bool LookingAtCXXTypePackIndex(TypeParser* parser) {
  if (!CompilerIsCXX() ||
      !CompilerCXXAtLeast(kLanguageStandardCXX26) ||
      !LexLookingAt(parser->lex, TOK(ellipsis))) {
    return false;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  bool result = LexLookingAt(parser->lex, TOK(lsquare));
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return result;
}

static void ParseCXXTypePackIndex(TypeParser* parser, TypeRecord* base_type) {
  LexMatch(parser->lex, TOK(ellipsis));
  LexMatch(parser->lex, TOK(lsquare));
  ASTNode* index =
      SyntaxParseSingleExpression(parser->syntax, TC(closebra));
  SyntaxNeedBracket(parser->syntax, TOK(rsquare), TC(decl) | TC(exprsep));

  int parameter_index = -1;
  bool is_type_parameter =
      TypeIsTemplateParameterPlaceholder(base_type, &parameter_index);
  Symbol* template_parameter =
      base_type != NULL && base_type->template_origin != NULL &&
              base_type->template_origin->flags.is_template_template_parameter
          ? base_type->template_origin
          : NULL;
  bool is_template_parameter = template_parameter != NULL;
  if (is_template_parameter) {
    parameter_index = template_parameter->template_parameter_index;
    if (!CompilerCXXAtLeast(kLanguageStandardCXX29)) {
      SyntaxError(parser->syntax,
                  "Template-name pack indexing requires C++29");
    }
  }
  bool is_parameter_pack =
      is_template_parameter
          ? template_parameter->flags.is_parameter_pack
          : CurrentTemplateParameterIsPack(parser->syntax, parameter_index);
  if ((!is_type_parameter && !is_template_parameter) || !is_parameter_pack) {
    SyntaxError(
        parser->syntax,
        "pack indexing requires a type or template template parameter pack");
  }
  if (is_type_parameter || is_template_parameter) {
    base_type->is_pack_index = true;
    TypeMutableDependent(base_type)->pack_index_expr = index;
    base_type->template_parameter_index = parameter_index;
    if (is_template_parameter &&
        LexLookingAt(parser->lex, TOK(less))) {
      Vector* arguments =
          SyntaxParseTemplateArgumentList(parser->syntax, TC(decl));
      if (base_type->template_arguments != NULL) {
        VectorDeleteWithContents(
            base_type->template_arguments,
            (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
      }
      base_type->template_arguments = arguments;
    }
  } else {
    ASTNodeDelete(index);
  }
}

static void ValidateCAtomicDeclarator(TypeParser* parser, TypeRecord* type) {
  if (CompilerIsCXX()) {
    return;
  }
  bool target_supported = CompilerTargetSupportsC11Atomics();
  bool target_error_reported = false;
  for (TypeRecord* record = type; record != NULL; record = record->next) {
    if (!TypeIsAtomic(record)) {
      continue;
    }
    if (TypeIsArray(record) || TypeIsFunction(record)) {
      SyntaxError(parser->syntax,
                  "_Atomic cannot qualify an array or function type");
    } else if (!CAtomicTypeIsSupported(record)) {
      SyntaxError(parser->syntax,
                  "_Atomic currently supports only scalar and pointer types");
    } else if (target_supported &&
               !CompilerTargetSupportsAtomicSize(record->size)) {
      SyntaxError(parser->syntax,
                  "atomic object size is not supported on this target");
    }
    if (!target_error_reported && !target_supported) {
      SyntaxError(parser->syntax,
                  "atomic types are unavailable on this target");
      target_error_reported = true;
    }
  }
}

// True when `owner` is `cls` or a class nested inside `cls`.  An out-of-line
// definition of `Table<T>::Node::next` names `typename Table<T>::Node`, whose
// origin is `Table`, while the member owner is the nested `Node`.
static bool StructIsOrNestedIn(Struct* owner, Struct* cls) {
  for (Struct* scope = owner; scope != NULL; scope = scope->lexical_parent) {
    if (scope == cls) {
      return true;
    }
  }
  return false;
}

// `typename Class<T>::alias` as the return type of `Class<T>::member` is the
// current instantiation.  The in-class declaration already used the alias's
// real type, including when that type still names a template parameter.
// Leaving the qualified name as an unknown `int` makes the definition look
// like a different function.  Only the class being defined is resolved here;
// `typename Other<T>::type` stays dependent so it does not collapse into `T`.
// A member of a partial specialization (`typename P<T*>::size_type
// P<T*>::npos`) names that specialization by its pattern arguments.
// Nested members of the current instantiation (`Table<T>::Node::next`) are
// included: the nested class is in the enclosing template's scope.
static bool NamesMemberOwner(TypeRecord* type, Struct* owner) {
  Struct* origin = type->template_origin->type->info.struct_info;
  if (origin == NULL) {
    return false;
  }
  if (StructIsOrNestedIn(owner, origin)) {
    return TemplateArgumentsAreIdentity(type->template_arguments,
                                        type->template_origin);
  }
  for (size_t i = 0; i < origin->partial_specializations.length; i++) {
    ClassTemplatePartialSpecialization* partial =
        origin->partial_specializations.value.p[i];
    if (partial != NULL && partial->tag_symbol != NULL &&
        partial->tag_symbol->type != NULL &&
        TypeIsStructOrUnion(partial->tag_symbol->type) &&
        StructIsOrNestedIn(owner,
                           partial->tag_symbol->type->info.struct_info)) {
      return TemplateArgumentPatternVectorEqual(type->template_arguments,
                                                &partial->pattern_arguments);
    }
  }
  return false;
}

// Class whose members `typename Origin<Args>::name` should be looked up on
// for an out-of-line definition owned by `owner`.  Nested definitions look
// on the enclosing origin (or partial specialization), not on the nested
// class, because `Node` is a member of `Table`, not of `Node`.
static Struct* OutOfLineDependentMemberLookupClass(TypeRecord* type,
                                                   Struct* owner) {
  if (type == NULL || owner == NULL || type->template_origin == NULL ||
      type->template_origin->type == NULL ||
      !TypeIsStructOrUnion(type->template_origin->type)) {
    return owner;
  }
  Struct* origin = type->template_origin->type->info.struct_info;
  if (origin != NULL && StructIsOrNestedIn(owner, origin) &&
      TemplateArgumentsAreIdentity(type->template_arguments,
                                   type->template_origin)) {
    return origin;
  }
  if (origin != NULL) {
    for (size_t i = 0; i < origin->partial_specializations.length; i++) {
      ClassTemplatePartialSpecialization* partial =
          origin->partial_specializations.value.p[i];
      if (partial != NULL && partial->tag_symbol != NULL &&
          partial->tag_symbol->type != NULL &&
          TypeIsStructOrUnion(partial->tag_symbol->type) &&
          StructIsOrNestedIn(owner,
                             partial->tag_symbol->type->info.struct_info) &&
          TemplateArgumentPatternVectorEqual(type->template_arguments,
                                             &partial->pattern_arguments)) {
        return partial->tag_symbol->type->info.struct_info;
      }
    }
  }
  return owner;
}

static bool OutOfLineDependentMemberIsType(StructMember* member) {
  return member != NULL && member->symbol != NULL &&
         member->symbol->type != NULL &&
         (StorageIs(member->symbol->storage, STO(typedef)) ||
          SymbolIsTagSymbol(member->symbol));
}

static void ResolveOutOfLineDependentReturnType(TypeParser* parser) {
  TypeRecord* type = parser->base_type;
  if (type == NULL || parser->cxx_member_owner == NULL ||
      TypeDependentOf(type)->dependent_member_name == NULL ||
      type->template_origin == NULL || type->template_origin->type == NULL ||
      !TypeIsStructOrUnion(type->template_origin->type) ||
      !NamesMemberOwner(type, parser->cxx_member_owner)) {
    return;
  }
  Struct* lookup = OutOfLineDependentMemberLookupClass(
      type, parser->cxx_member_owner);
  StructMember* member = FindStructMember(
      lookup, TypeDependentOf(type)->dependent_member_name);
  if (!OutOfLineDependentMemberIsType(member)) {
    return;
  }
  Qualifiers preserved = GetQualifiers(parser->base_type) &
                         (kQualConst | kQualVolatile | kQualRestrict);
  TypeRecord* resolved = TypeRecordCopy(member->symbol->type);
  SetQualifiers(resolved, GetQualifiers(resolved) | GetQualifiers(type));
  parser->base_type = resolved;
  SetQualifiers(parser->base_type,
                GetQualifiers(parser->base_type) | preserved);
}

Symbol* TypeParserParseDeclarator(TypeParser* parser, TypeRecord* base_type) {
  if (base_type == NULL) {
    return NULL;
  }
  if (parser->context == kParsingPrototype) {
    parser->syntax->found_open_paren = false;
  }
  
  VectorClear(&parser->stack);
  parser->symbol = NULL;
  parser->base_type = base_type;
  // Each declarator starts its own array-bound count.  A later static member
  // (`static const T a[]; static const T b[];`) must not inherit the previous
  // declarator's dimension.
  parser->dimension_count = 0;
  parser->declarator_is_parameter_pack = false;
  parser->declarator_ellipsis_count = 0;
  if (LookingAtCXXTypePackIndex(parser)) {
    ParseCXXTypePackIndex(parser, base_type);
  } else {
    parser->declarator_is_parameter_pack =
        CompilerIsCXX() && LexMatch(parser->lex, TOK(ellipsis));
    if (parser->declarator_is_parameter_pack) {
      parser->declarator_ellipsis_count++;
    }
  }
  if (ParseMemberPointerDeclarator(parser)) {
    // Handled `T C::*` without going through the generic pointer path.
  } else {
    TypeParserParsePointer(parser);
  }
  if (CompilerIsCXX() && LexMatch(parser->lex, TOK(ellipsis))) {
    parser->declarator_is_parameter_pack = true;
    parser->declarator_ellipsis_count++;
  }

  // Join all the type records together in reverse order.
  ResolveOutOfLineDependentReturnType(parser);
  size_t i = parser->stack.length;
  TypeRecord* t = parser->base_type;
  while (i > 0) {
    TypeRecord* record = (TypeRecord*)parser->stack.value.p[i - 1];
    if (TypeIsFunction(record) && record->next != NULL) {
      record->type = record->next->type;
    } else {
      TypeRecordChain(record, t);
      record->type = t->type;
    }
    t = record;
    i--;
  }

  // Calculate the size of t, now that we have the complete chain.
  TypeRecordCalculateSize(t);
  ValidateCAtomicDeclarator(parser, t);

  if (parser->symbol != NULL) {
    SymbolSetType(parser->symbol, t);
  } else {
    // Invent a fake symbol.
    parser->symbol = NewSymbol(SyntaxFakeName(parser->syntax), t, STO(auto));
    parser->symbol->flags.invented = true;
  }
  parser->symbol->flags.is_parameter_pack =
      parser->declarator_is_parameter_pack;
  for (size_t attr_index = 0;
       attr_index < parser->pending_declaration_attributes.length;
       attr_index++) {
    SymbolAddAttribute(
        parser->symbol,
        parser->pending_declaration_attributes.value.p[attr_index]);
  }
  VectorClear(&parser->pending_declaration_attributes);
  if (TypeIsFunction(parser->symbol->type) &&
      parser->declarator_template_arguments != NULL) {
    parser->symbol->type->template_arguments =
        parser->declarator_template_arguments;
    parser->declarator_template_arguments = NULL;
  }
  return parser->symbol;
}

// Skip any __attribute__((...)) specifiers (a GCC extension) that can appear
// in declarator positions (pointers, parenthesized declarators, type names).
// The attributes are parsed and discarded.  Returns true if at least one was
// seen.
bool TypeParserSkipAttributes(TypeParser* parser) {
  bool any = false;
  while (SyntaxLookingAtAnyAttribute(parser->syntax)) {
    Vector attrs = {0};
    VectorInit(&attrs);
    SyntaxParseAnyAttribute(parser->syntax, &attrs);
    for (size_t i = 0; i < attrs.length; i++) {
      VectorAppend(&parser->pending_declaration_attributes, attrs.value.p[i]);
    }
    VectorClear(&attrs);
    VectorDestruct(&attrs);
    any = true;
  }
  return any;
}

static Qualifiers ParseQualifiers(TypeParser* parser) {
  Qualifiers quals = kQualPlain;
  int num_consts = 0;
  int num_volatiles = 0;
  int num_restricts = 0;
  int num_atomics = 0;
  while (!LexEof(parser->lex)) {
    if (LexMatch(parser->lex, TOK(const))) {
      quals |= kQualConst;
      num_consts++;
    } else if (LexMatch(parser->lex, TOK(volatile))) {
      num_volatiles++;
      quals |= kQualVolatile;
    } else if (LexMatch(parser->lex, TOK(restrict))) {
      num_restricts++;
      quals |= kQualRestrict;
    } else if (LexMatch(parser->lex, TOK(atomic))) {
      num_atomics++;
      quals |= kQualAtomic;
    } else if (SyntaxLookingAtAnyAttribute(parser->syntax)) {
      TypeParserSkipAttributes(parser);
    } else {
      break;
    }
  }
  if (num_consts > 1 || num_volatiles > 1 || num_restricts > 1 ||
      num_atomics > 1) {
    SyntaxError(parser->syntax, "Invalid pointer qualifier declaration");
  }
  return quals;
}

void TypeParserParsePointer(TypeParser* parser) {
  TypeParserSkipAttributes(parser);
  if (CompilerIsCXX() && LexMatch(parser->lex, TOK(ellipsis))) {
    parser->declarator_is_parameter_pack = true;
    parser->declarator_ellipsis_count++;
    TypeParserParsePointer(parser);
  } else if (LexMatch(parser->lex, TOK(star))) {
    Qualifiers quals = ParseQualifiers(parser);
    TypeParserParsePointer(parser);
    TypeRecord* p = NewPointerTypeRecord(quals);
    VectorAppend(&parser->stack, p);
  } else if (CompilerIsCXX() &&
             (LexLookingAt(parser->lex, TOK(amp)) ||
              LexLookingAt(parser->lex, TOK(ampamp)))) {
    bool rvalue = LexMatch(parser->lex, TOK(ampamp));
    if (!rvalue) {
      LexMatch(parser->lex, TOK(amp));
    }
    // GCC allows `__restrict` on a reference parameter
    // (`const T& __restrict policy`).  The qualifier belongs to the
    // reference, not to a following declarator.
    Qualifiers quals = ParseQualifiers(parser);
    TypeParserParsePointer(parser);
    TypeRecord* p = NewReferenceTypeRecord(quals, rvalue);
    VectorAppend(&parser->stack, p);
  } else {
    TypeParserParseFuncOrArray(parser);
  }
}

// Check that a formal argument name is not already in the list
// of formals.  Returns true if name is OK.
static bool CheckFormalName(Vector* formals, String* name) {
  if (name->length == 0) {
    // Empty name is OK.
    return true;
  }
  for (size_t i = 0; i < formals->length; i++) {
    Symbol* formal = (Symbol*)formals->value.p[i];
    if (StringEqualString(&formal->name, name)) {
      return false;
    }
  }
  return true;
}

static bool TemplateArgumentContainsCurrentParameterPack(TypeParser* parser,
                                                         TemplateArgument* arg);
typedef struct {
  TypeParser* parser;
  ASTNode* root;
} CurrentParameterPackSearch;

/* An identifier naming a pack of the current template, outside any
 * `sizeof...` or nested `...` that already expands it. */
static bool NodeIsUnexpandedCurrentParameterPack(ASTNode* node, void* data) {
  CurrentParameterPackSearch* search = data;
  if (node->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  if (symbol == NULL || !symbol->flags.is_parameter_pack ||
      !CurrentTemplateParameterIsPack(search->parser->syntax,
                                      symbol->template_parameter_index)) {
    return false;
  }
  for (ASTNode* up = node; up != NULL; up = up->parent) {
    if ((up->flags & kASTPackExpansion) != 0 ||
        (up->op == AST_OP(sizeof) && ((SizeofASTNode*)up)->is_pack_size)) {
      return false;
    }
    if (up == search->root) {
      break;
    }
  }
  return true;
}

static bool ExpressionContainsCurrentParameterPack(TypeParser* parser,
                                                   ASTNode* expr) {
  CurrentParameterPackSearch search = {parser, expr};
  return expr != NULL &&
         ASTNodeAny(expr, NodeIsUnexpandedCurrentParameterPack, &search);
}

/* True if `type` references the parameter pack of the template currently being
 * parsed. Used to decide whether a `pattern...` is a valid pack expansion in
 * the enclosing template declaration. */
static bool TypeContainsCurrentParameterPack(TypeParser* parser,
                                             TypeRecord* type) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    int index = -1;
    if (TypeIsTemplateParameterPlaceholder(t, &index) &&
        CurrentTemplateParameterIsPack(parser->syntax, index)) {
      return true;
    }
    if (t->declarator == kDeclArray &&
        CurrentTemplateParameterIsPack(
            parser->syntax, t->info.array.template_parameter_index)) {
      return true;
    }
    if (t->template_arguments != NULL) {
      for (size_t i = 0; i < t->template_arguments->length; i++) {
        if (TemplateArgumentContainsCurrentParameterPack(
                parser, t->template_arguments->value.p[i])) {
          return true;
        }
      }
    }
    if (TypeIsFunction(t)) {
      for (size_t i = 0; i < t->info.function.prototype.length; i++) {
        Symbol* formal = t->info.function.prototype.value.p[i];
        if (formal != NULL &&
            TypeContainsCurrentParameterPack(parser, formal->type)) {
          return true;
        }
      }
    }
    if (ExpressionContainsCurrentParameterPack(
            parser, TypeDependentOf(t)->dependent_decltype_expr)) {
      return true;
    }
  }
  return false;
}

/* True if a template argument references the parameter pack of the template
 * currently being parsed (see TypeContainsCurrentParameterPack). */
static bool TemplateArgumentContainsCurrentParameterPack(TypeParser* parser,
                                                         TemplateArgument* arg) {
  if (arg == NULL) {
    return false;
  }
  if (arg->kind == kTemplateParameterNonType &&
      CurrentTemplateParameterIsPack(parser->syntax,
                                     arg->template_parameter_index)) {
    return true;
  }
  if (arg->pack_arguments != NULL) {
    for (size_t i = 0; i < arg->pack_arguments->length; i++) {
      if (TemplateArgumentContainsCurrentParameterPack(
              parser, arg->pack_arguments->value.p[i])) {
        return true;
      }
    }
  }
  return TypeContainsCurrentParameterPack(parser, arg->type) ||
         ExpressionContainsCurrentParameterPack(parser, arg->dependent_expr);
}

static void MarkNonCommaVariadicEllipsis(TypeParser* parser,
                                         TypeRecord* func) {
  func->info.function.varargs = true;
  if (CompilerCXXAtLeast(kLanguageStandardCXX26)) {
    SyntaxWarning(parser->syntax, "deprecated-declarations",
                  "non-comma-separated ellipsis parameters are deprecated "
                  "in C++26");
  }
}

// Parse a formal argument declaration.  Takes ownership of
// formal.
static void ParseFormalArgument(TypeParser* proto_parser,
                                TypeRecord* func,
                                Symbol* formal,
                                int arg_number,
                                bool abbreviated_parameter) {
  if (formal->flags.is_parameter_pack) {
    bool expands_template_pack =
        abbreviated_parameter ||
        TypeContainsCurrentParameterPack(proto_parser, formal->type);
    bool has_noncomma_ellipsis =
        (!expands_template_pack && formal->flags.invented) ||
        proto_parser->declarator_ellipsis_count > 1;
    if (has_noncomma_ellipsis && CompilerIsCXX()) {
      MarkNonCommaVariadicEllipsis(proto_parser, func);
      // With one ellipsis and no template pack this is an ordinary named
      // parameter followed by a C-style ellipsis parameter, not a function
      // parameter pack.  With two ellipses the first expands the template pack
      // and the second is the variadic ellipsis.
      if (!expands_template_pack) {
        formal->flags.is_parameter_pack = false;
      }
    } else if (!expands_template_pack) {
      SyntaxError(proto_parser->syntax,
                  "function parameter pack requires a template parameter pack");
    }
  }
  if (CheckFormalName(&func->info.function.prototype, &formal->name)) {
    if (formal->type != NULL) {
      SymbolSetType(formal, TypeRecordCloneSpine(formal->type));
    }
    // Function arguments are pointer to functions.
    if (TypeIsFunction(formal->type)) {
      TypeRecord* func_ptr = NewPointerTypeRecord(kQualPlain);
      TypeRecordChain(func_ptr, formal->type);
      SymbolSetType(formal, func_ptr);
    } else if (TypeIsArray(formal->type)) {
      // For an array, convert the type record to a pointer.
      TypeRecord* ptr = TypeRecordCopy(formal->type);
      ptr->declarator = kDeclPointer;
      ptr->size = compiler->pointer_size;
      SymbolSetType(formal, ptr);
    }
    VectorAppend(&func->info.function.prototype, formal);
    formal->flags.is_defined = true;
    formal->flags.is_argument = true;
    formal->value.arg_number = arg_number;
    SyntaxApplyDeclarationAttributes(proto_parser->syntax, formal);
    if (proto_parser->syntax->local_symbol_stack != NULL) {
      InsertLocalSymbol(proto_parser->syntax->local_symbol_stack,
                      formal);
    }

  } else {
    SyntaxError(proto_parser->syntax, "Duplicate function argument '%s'",
                formal->name.value);
    SymbolDelete(formal);
  }
}

static TemplateArgument* NewTemplateParameterTypeArgumentForType(int index,
                                                                 TypeRecord* type) {
  TemplateArgument* arg = TemplateArgumentAlloc();
  arg->kind = kTemplateParameterType;
  arg->type = type != NULL ? TypeRecordCopy(type) : NULL;
  arg->template_parameter_index = index;
  arg->location = SOURCE_LOCATION_MISSING;
  return arg;
}

static TemplateParameter* NewAbbreviatedTypeTemplateParameter(TypeParser* parser,
                                                             int index) {
  TemplateParameter* param = malloc(sizeof(TemplateParameter));
  memset(param, 0, sizeof(*param));
  StringInit(&param->name, SyntaxFakeName(parser->syntax));
  param->kind = kTemplateParameterType;
  param->index = index;
  return param;
}

static void AddFunctionAssociatedConstraint(TypeRecord* func,
                                            ConstraintExpr* constraint) {
  if (func == NULL || !TypeIsFunction(func) || constraint == NULL) {
    return;
  }
  ConstraintExpr* current =
      FunctionExtraOf(&func->info.function)->associated_constraint;
  if (current == NULL) {
    FunctionMutableExtra(&func->info.function)->associated_constraint =
        constraint;
    return;
  }
  FunctionMutableExtra(&func->info.function)->associated_constraint =
      NewConjunctionConstraint(current, constraint, constraint->location);
}

static void ParseCXXTrailingRequiresClause(TypeParser* parser,
                                           TypeRecord* func) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX20) ||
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
  AddFunctionAssociatedConstraint(func, constraint);
}

static bool ParseAbbreviatedFunctionParameter(TypeParser* proto_parser,
                                              TypeRecord* func,
                                              int arg_number) {
  Syntax* syntax = proto_parser->syntax;
  Lex* lex = proto_parser->lex;
  if (!CompilerCXXAtLeast(kLanguageStandardCXX20)) {
    return false;
  }

  // A parameter-type-specifier of the form `const auto&` / `volatile auto`
  // begins with cv-qualifiers before the `auto` (or `Concept auto`) placeholder.
  // Consume them speculatively; if no placeholder follows, rewind so the normal
  // (non-abbreviated) parameter path re-parses from the qualifier.
  LexCheckpoint cv_checkpoint;
  LexCheckpointSave(lex, &cv_checkpoint);
  int placeholder_qualifiers = kQualPlain;
  while (true) {
    if (LexLookingAt(lex, TOK(const))) {
      placeholder_qualifiers |= kQualConst;
      LexNextToken(lex);
    } else if (LexLookingAt(lex, TOK(volatile))) {
      placeholder_qualifiers |= kQualVolatile;
      LexNextToken(lex);
    } else {
      break;
    }
  }

  Symbol* concept_symbol = NULL;
  SourceLocation constraint_location = lex->current_token_location;
  Vector* concept_arguments = NULL;
  if (LexLookingAt(lex, TOK(identifier))) {
    String concept_name;
    StringInit(&concept_name, lex->spelling.value);
    Symbol* found = SyntaxFindSymbol(syntax, &concept_name);
    StringDestruct(&concept_name);
    if (found != NULL && found->flags.is_concept) {
      LexCheckpoint checkpoint;
      LexCheckpointSave(lex, &checkpoint);
      LexNextToken(lex);
      if (LexLookingAt(lex, TOK(less))) {
        concept_arguments =
            SyntaxParseTemplateArgumentList(syntax, TC(closebra));
      } else {
        concept_arguments = NewVector();
      }
      if (LexLookingAt(lex, TOK(auto))) {
        concept_symbol = found;
      } else {
        if (concept_arguments != NULL) {
          VectorDeleteWithContents(
              concept_arguments, (VectorElementDestructor)TemplateArgumentDelete,
              /*free_element=*/false);
          concept_arguments = NULL;
        }
        LexCheckpointRestore(lex, &checkpoint);
      }
      LexCheckpointDestruct(&checkpoint);
    }
  }

  if (concept_symbol == NULL && !LexLookingAt(lex, TOK(auto))) {
    LexCheckpointRestore(lex, &cv_checkpoint);
    LexCheckpointDestruct(&cv_checkpoint);
    return false;
  }
  LexCheckpointDestruct(&cv_checkpoint);
  LexNextToken(lex);  // auto

  int index =
      syntax->current_template_parameter_count +
      (int)FunctionExtraOf(&func->info.function)->template_parameters.length;
  TypeRecord* placeholder = TypeRecordAdopt(
      NewTypeRecordWithSize(kTypeInt | kTypeUnknown, placeholder_qualifiers));
  placeholder->template_parameter_index = index;
  TypeMutableDependent(placeholder)->template_parameter_name =
      NewString("auto");
  Symbol* formal = TypeParserParseDeclarator(proto_parser, placeholder);
  assert(formal != NULL);
  if (formal->name.length != 0) {
    StringSet(TypeMutableDependent(placeholder)->template_parameter_name,
              formal->name.value);
  }
  ParseFormalArgument(proto_parser, func, formal, arg_number,
                      /*abbreviated_parameter=*/true);

  VectorAppend(&FunctionMutableExtra(&func->info.function)->template_parameters,
               NewAbbreviatedTypeTemplateParameter(proto_parser, index));
  if (concept_symbol != NULL) {
    if (concept_arguments == NULL) {
      concept_arguments = NewVector();
    }
    TemplateArgument* constrained_arg =
        NewTemplateParameterTypeArgumentForType(index, placeholder);
    if (concept_arguments->length == 0) {
      VectorAppend(concept_arguments, constrained_arg);
    } else {
      VectorInsertBefore(concept_arguments, 0, constrained_arg);
    }
    AddFunctionAssociatedConstraint(
        func, NewConceptIdConstraint(concept_symbol, concept_arguments,
                                     constraint_location));
  }
  TypeRecordDelete(placeholder);
  FunctionMutableExtra(&func->info.function)->template_parameter_count =
      (int)FunctionExtraOf(&func->info.function)->template_parameters.length;
  return true;
}


// Prototype style.  C still allows old-style K&R code.
typedef enum  {
  kStyleUnknown,
  kStyleOld,
  kStyleNew
} PrototypeStyle;

static PrototypeStyle ParseFunctionParameter(TypeParser* proto_parser,
                                             TypeRecord* func,
                                             PrototypeStyle style,
                                             int arg_number,
                                             bool* seen_default_argument) {
  TypeParserSkipAttributes(proto_parser);
  if (LexLookingAt(proto_parser->lex, TOK(thread)) ||
      LexLookingAt(proto_parser->lex, TOK(thread_local))) {
    const char* keyword =
        LexLookingAt(proto_parser->lex, TOK(thread_local)) ? "thread_local"
                                                           : "__thread";
    SyntaxError(proto_parser->syntax, "Illegal use of %s", keyword);
    LexNextToken(proto_parser->lex);
  }
  bool explicit_object_parameter =
      CompilerIsCXX() && LexMatch(proto_parser->lex, TOK(this));
  if (explicit_object_parameter) {
    if (!CompilerCXXAtLeast(kLanguageStandardCXX23)) {
      SyntaxError(proto_parser->syntax,
                  "explicit object parameters require C++23");
    }
    if (arg_number != 0) {
      SyntaxError(proto_parser->syntax,
                  "explicit object parameter must be the first parameter");
    }
    if (proto_parser->cxx_member_owner == NULL) {
      SyntaxError(proto_parser->syntax,
                  "explicit object parameter is only allowed in a member function");
    }
    func->info.function.has_explicit_object_parameter = true;
  }
  if (ParseAbbreviatedFunctionParameter(proto_parser, func, arg_number)) {
    if (style == kStyleUnknown) {
      style = kStyleNew;
    }
    if (style == kStyleOld) {
      SyntaxError(proto_parser->syntax,
                  "Cannot mix function prototype with old-style function args");
    }
    Symbol* formal = func->info.function.prototype.value.p[
        func->info.function.prototype.length - 1];
    if (explicit_object_parameter && formal->flags.is_parameter_pack) {
      SyntaxError(proto_parser->syntax,
                  "explicit object parameter cannot be a parameter pack");
    }
    if (CompilerIsCXX() && LexMatch(proto_parser->lex, TOK(equal))) {
      if (explicit_object_parameter) {
        SyntaxError(proto_parser->syntax,
                    "explicit object parameter cannot have a default argument");
      }
      if (LexMatch(proto_parser->lex, TOK(lbrace))) {
        SymbolMutableExtra(formal)->default_argument =
            SyntaxParseBracedInitializer(proto_parser->syntax);
      } else {
        SymbolMutableExtra(formal)->default_argument =
            SyntaxParseSingleExpression(proto_parser->syntax,
                                        TC(closebra) | TC(exprsep));
      }
      *seen_default_argument = true;
    }
  } else if (proto_parser->found_void ||
        SyntaxLookingAtType(proto_parser->syntax)) {
    TypeRecord* type = TypeParserParseType(proto_parser, true);
    if (style == kStyleUnknown) {
      style = kStyleNew;
    }
    if (style == kStyleOld) {
      SyntaxError(proto_parser->syntax,
                  "Cannot mix function prototype with old-style function args");
    }

    Symbol* formal = TypeParserParseDeclarator(proto_parser, type);
    assert(formal != NULL);
    TypeParserSkipAttributes(proto_parser);
    for (size_t attr_index = 0;
         attr_index < proto_parser->pending_declaration_attributes.length;
         attr_index++) {
      SymbolAddAttribute(
          formal,
          proto_parser->pending_declaration_attributes.value.p[attr_index]);
    }
    VectorClear(&proto_parser->pending_declaration_attributes);
    ParseFormalArgument(proto_parser, func, formal, arg_number,
                        /*abbreviated_parameter=*/false);
    if (explicit_object_parameter && formal->flags.is_parameter_pack) {
      SyntaxError(proto_parser->syntax,
                  "explicit object parameter cannot be a parameter pack");
    }
    if (CompilerIsCXX() && LexMatch(proto_parser->lex, TOK(equal))) {
      if (explicit_object_parameter) {
        SyntaxError(proto_parser->syntax,
                    "explicit object parameter cannot have a default argument");
      }
      if (formal->flags.is_parameter_pack) {
        SyntaxError(proto_parser->syntax,
                    "function parameter pack cannot have a default argument");
      }
      if (LexMatch(proto_parser->lex, TOK(lbrace))) {
        SymbolMutableExtra(formal)->default_argument =
            SyntaxParseBracedInitializer(proto_parser->syntax);
      } else {
        SymbolMutableExtra(formal)->default_argument =
            SyntaxParseSingleExpression(proto_parser->syntax,
                                        TC(closebra) | TC(exprsep));
      }
      *seen_default_argument = true;
    } else if (*seen_default_argument && !formal->flags.is_parameter_pack) {
      // C++ allows splitting defaults across the in-class declaration and the
      // out-of-line definition (`f(int a, int b = 1);` / `f(int a = 0, int b)`).
      // If this parameter already has a default on the prior declaration, the
      // combined signature still has trailing defaults.
      bool prior_declares_default = false;
      if (CompilerIsCXX() && proto_parser->cxx_member_definition != NULL &&
          proto_parser->cxx_member_definition->symbol != NULL &&
          TypeIsFunction(
              proto_parser->cxx_member_definition->symbol->type)) {
        Vector* prior_formals =
            &proto_parser->cxx_member_definition->symbol->type->info.function
                 .prototype;
        size_t prior_index = (size_t)arg_number;
        // In-class non-static members already have an implicit `this` at
        // index 0; the out-of-line declarator's parameter list does not
        // include it yet (it is added after the prototype is parsed).
        if (FunctionHasImplicitThisParameter(
                proto_parser->cxx_member_definition->symbol->type) &&
            !FunctionHasImplicitThisParameter(func)) {
          prior_index += 1;
        }
        if (prior_index < prior_formals->length) {
          Symbol* prior_formal = prior_formals->value.p[prior_index];
          prior_declares_default =
              prior_formal != NULL &&
              SymbolExtraOf(prior_formal)->default_argument != NULL;
        }
      }
      if (!prior_declares_default) {
        SyntaxError(
            proto_parser->syntax,
            "parameter after default argument must have a default argument");
      }
    }
  } else {
    // Possible old-style function decl, identifiers only.
    if (LexLookingAt(proto_parser->lex, TOK(identifier))) {
      if (CompilerCAtLeast(kLanguageStandardC23)) {
        SyntaxError(proto_parser->syntax,
                    "identifier-list function declarators are not allowed "
                    "in C23");
      }
      if (style == kStyleUnknown) {
        style = kStyleOld;
      }
      if (style == kStyleNew) {
        SyntaxError(proto_parser->syntax, "Type expected for function arg");
        SyntaxRecover(proto_parser->syntax, TC(closebra));
      } else {
        TypeRecord* unknown = NewTypeRecordWithSize(kTypeInt, kQualPlain);
        Symbol* formal = NewSymbol(proto_parser->lex->spelling.value,
                                   unknown, STO(auto));
        LexNextToken(proto_parser->lex);
        ParseFormalArgument(proto_parser, func, formal, arg_number,
                            /*abbreviated_parameter=*/false);
      }
    } else {
      SyntaxError(proto_parser->syntax,
                  "Expected type or identifier in function prototype");
      SyntaxRecover(proto_parser->syntax, TC(closebra));
    }
  }
  return style;
}

// Parse a function prototype, old or new style.
void ParseFunctionPrototype(TypeParser* proto_parser, TypeRecord* func) {
  bool void_args = false;
  FunctionInfo* info = &func->info.function;
  PrototypeStyle style = kStyleUnknown;
  int arg_number = 0;
  bool seen_default_argument = false;
  
  info->old_style = false;

  while (!LexLookingAt(proto_parser->lex, TOK(rparen)) &&
         !LexEof(proto_parser->lex)) {
    Token token_before = proto_parser->lex->current_token;
    SourceLocation location_before = proto_parser->lex->current_token_location;
    int errors_before = NumErrors();
    if (LexMatch(proto_parser->lex, TOK(ellipsis))) {
      if (arg_number == 0 && !CompilerIsCXX() &&
          !CompilerCAtLeast(kLanguageStandardC23)) {
        SyntaxError(proto_parser->syntax,
                    "a parameter list consisting only of ... requires C23");
      }
      // ... must be the last argument in the prototype.
      info->varargs = true;
      if (!LexLookingAt(proto_parser->lex, TOK(rparen))) {
        SyntaxError(proto_parser->syntax,
                    "... must be at the end of a function prototype");
        SyntaxRecover(proto_parser->syntax, TC(closebra));
      }
      break;
    }
    // Check for (void).
    if (arg_number == 0 && LexMatch(proto_parser->lex, TOK(void))) {
      proto_parser->found_void = true;
      // Look for close paren; meaning (void).
      if (LexLookingAt(proto_parser->lex, TOK(rparen))) {
        // "void" means that there are no arguments.
        void_args = true;
        break;
      }
    }
    
    // The keyword 'register' is allowed here but we ignore it, except
    // to set the type as new style.
    if (LexMatch(proto_parser->lex, TOK(register))) {
      style = kStyleNew;
    }
    
    // Parse the formal argument's type, if it has one.
    // Otherwise it's a possible old-style function.
    style = ParseFunctionParameter(proto_parser, func, style, arg_number,
                                   &seen_default_argument);
    arg_number++;
    if (CompilerIsCXX() && LexMatch(proto_parser->lex, TOK(ellipsis))) {
      MarkNonCommaVariadicEllipsis(proto_parser, func);
      if (!LexLookingAt(proto_parser->lex, TOK(rparen))) {
        SyntaxError(proto_parser->syntax,
                    "... must be at the end of a function prototype");
        SyntaxRecover(proto_parser->syntax, TC(closebra));
      }
      break;
    }
    SyntaxEnsureProgress(proto_parser->syntax, token_before, location_before,
                         errors_before, TC(closebra));
    if (!LexMatch(proto_parser->lex, TOK(comma))) {
      break;
    }
  }
  if (style == kStyleOld) {
    info->old_style = true;
  }

  // If we were not told (void) and there are no formal args then the C
  // language says that this is a variable arguments function.
  if (!CompilerIsCXX() && !CompilerCAtLeast(kLanguageStandardC23) &&
      info->prototype.length == 0 && !void_args) {
    info->unknown_args = true;
    SyntaxWarning(proto_parser->syntax, "strict-prototypes",
                  "function declaration without a prototype");
  }
}

// Parse an optional C++ exception specification (`noexcept`, `noexcept(expr)`,
// `throw()` or `throw(types)`) and record whether the function is guaranteed
// non-throwing on `func`.  `noexcept` with no operand and the deprecated empty
// `throw()` mean non-throwing; `noexcept(expr)` evaluates `expr` as a constant
// boolean; a dynamic `throw(types)` specification is treated as throwing.
void ParseCXXExceptionSpecifier(TypeParser* parser, TypeRecord* func) {
  if (!CompilerIsCXX()) {
    return;
  }
  if (LexMatch(parser->lex, TOK(noexcept))) {
    if (func != NULL) {
      func->info.function.has_exception_specifier = true;
    }
    bool is_noexcept = true;
    if (LexMatch(parser->lex, TOK(lparen))) {
      if (parser->deferred_noexcept_specifiers != NULL) {
        DeferredNoexceptSpecifier* deferred =
            malloc(sizeof(DeferredNoexceptSpecifier));
        deferred->member_symbol = parser->symbol;
        deferred->function_type = func;
        LexCheckpointSave(parser->lex, &deferred->expression_checkpoint);
        VectorAppend(parser->deferred_noexcept_specifiers, deferred);
        int depth = 0;
        while (!LexEof(parser->lex)) {
          if (LexLookingAt(parser->lex, TOK(rparen)) && depth == 0) {
            break;
          }
          if (LexLookingAt(parser->lex, TOK(lparen))) {
            depth++;
          } else if (LexLookingAt(parser->lex, TOK(rparen))) {
            depth--;
          }
          LexNextToken(parser->lex);
        }
        SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(exprsep));
        if (func != NULL) {
          func->info.function.is_noexcept = false;
        }
        return;
      }
      ASTNode* expr =
          SyntaxParseSingleExpression(parser->syntax, TC(exprsep));
      expr = AnalyzeExpression(expr);
      int64_t value = 1;
      if (!EvaluateIntegerExpression(expr, &value)) {
        // A dependent noexcept(expr) in a template can only be resolved at
        // instantiation time; conservatively treat it as possibly-throwing
        // rather than erroring or enforcing here.
        if (parser->syntax->parsing_template_declaration) {
          value = 0;
        } else {
          SyntaxError(parser->syntax,
                      "noexcept specifier is not a constant expression");
        }
      }
      ASTNodeDelete(expr);
      SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(exprsep));
      is_noexcept = value != 0;
    }
    if (func != NULL) {
      func->info.function.is_noexcept = is_noexcept;
    }
    return;
  }
  if (LexMatch(parser->lex, TOK(throw))) {
    if (LexLookingAt(parser->lex, TOK(lparen))) {
      if (func != NULL) {
        func->info.function.has_exception_specifier = true;
      }
      // `throw()` is the deprecated non-throwing spec; `throw(types)` is a
      // dynamic specification that permits throwing the listed types.
      LexNextToken(parser->lex);  // Consume '('.
      bool is_empty = LexLookingAt(parser->lex, TOK(rparen));
      int depth = 1;
      while (depth > 0 && !LexEof(parser->lex)) {
        if (LexMatch(parser->lex, TOK(lparen))) {
          depth++;
        } else if (LexMatch(parser->lex, TOK(rparen))) {
          depth--;
        } else {
          LexNextToken(parser->lex);
        }
      }
      if (func != NULL) {
        func->info.function.is_noexcept = is_empty;
      }
    } else {
      SyntaxError(parser->syntax, "Expected exception specification");
    }
  }
}

static TypeRecord* ParseCXXTrailingReturnType(TypeParser* parser) {
  TypeParser return_parser;
  TypeParserInit(&return_parser, parser->lex, parser->syntax, STO(auto),
                 kParsingPrototype);
  TypeRecord* return_type = TypeParserParseType(&return_parser, true);
  Symbol* parsed = return_type != NULL
                       ? TypeParserParseDeclarator(&return_parser, return_type)
                       : NULL;
  TypeParserDestruct(&return_parser);
  if (parsed != NULL) {
    TypeRecord* result = TypeRecordCopy(parsed->type);
    SymbolDelete(parsed);
    return result;
  }
  if (return_type == NULL) {
    return NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  }
  return return_type;
}

CXXRefQualifier ParseCXXRefQualifier(TypeParser* parser) {
  if (!CompilerIsCXX()) {
    return kCXXRefQualifierNone;
  }
  if (LexMatch(parser->lex, TOK(ampamp))) {
    return kCXXRefQualifierRValue;
  }
  if (LexMatch(parser->lex, TOK(amp))) {
    return kCXXRefQualifierLValue;
  }
  return kCXXRefQualifierNone;
}

static void ParseFunctionDecl(TypeParser* parser) {
  TypeParser proto_parser;
  TypeParserInit(&proto_parser, parser->lex, parser->syntax, STO(auto), kParsingPrototype);
  // Propagate the enclosing class so a parameter type can name the class
  // currently being defined, including via its own template-id (e.g. a member
  // or friend declared as 'f(const Box<T>&)' inside 'template<class T> Box').
  proto_parser.cxx_member_owner = parser->cxx_member_owner;
  // Out-of-line `T Class::f(...)` resolves the in-class member before the
  // parameter list is parsed.  Propagate it so default-argument checks can
  // see defaults already declared on that member ([dcl.fct.default]/
  // defaults may be added across declarations).
  proto_parser.cxx_member_definition = parser->cxx_member_definition;
  TypeRecord* func = NewFunctionTypeRecord();
  func->info.function.is_inline =
      parser->is_inline ||
      (CompilerIsCXX() && (parser->is_constexpr || parser->is_consteval));
  func->info.function.is_constexpr = parser->is_constexpr;
  func->info.function.is_consteval = parser->is_consteval;
  if (parser->symbol != NULL) {
    func->info.function.symbol = parser->symbol;
  }

  // A function's parameters have function-prototype scope ([basic.scope.param]):
  // they are visible to later parameters' default arguments, a trailing return
  // type, and a trailing requires-clause, but must NOT leak into the enclosing
  // scope once the declarator is parsed.  Open a dedicated scope around the
  // prototype so the parameter names are torn down here.  Without it, a member
  // function's parameters stay visible in the surrounding class (or, for a
  // class template, the template-parameter) scope and can be found by unqualified
  // lookup inside a sibling member's body -- wrongly shadowing a data member of
  // the same name.  The definition body re-introduces the parameters through its
  // own scope (AddFunctionScopeSymbols / AddInlineFunctionScopeSymbols).
  SyntaxOpenScope(parser->syntax);
  ParseFunctionPrototype(&proto_parser, func);
  SyntaxNeedBracket(parser->syntax, TOK(rparen), TC(exprsep));
  while (LexLookingAt(parser->lex, TOK(const)) ||
         LexLookingAt(parser->lex, TOK(volatile))) {
    if (LexMatch(parser->lex, TOK(const))) {
      func->info.function.is_const_member = true;
    } else if (LexMatch(parser->lex, TOK(volatile))) {
      func->info.function.is_volatile_member = true;
    }
  }
  func->info.function.ref_qualifier = ParseCXXRefQualifier(parser);
  if (func->info.function.has_explicit_object_parameter &&
      (func->info.function.is_const_member ||
       func->info.function.is_volatile_member ||
       func->info.function.ref_qualifier != kCXXRefQualifierNone)) {
    SyntaxError(parser->syntax,
                "explicit object member function cannot have cv or ref qualifiers");
  }
  ParseCXXExceptionSpecifier(parser, func);
  if (CompilerIsCXX() && TypeContainsAuto(parser->base_type) &&
      LexMatch(parser->lex, TOK(arrow))) {
    // [expr.prim.this]: `this` is in scope in the trailing return type of a
    // non-static member function, even though the parameter is not installed
    // on the member until the declarator is finished.  A nested function type
    // (a parameter, or `auto (*p)() -> T`) has either prototype context or a
    // pointer/reference already on the declarator stack.
    bool member_trailing_this =
        parser->context != kParsingPrototype &&
        parser->cxx_member_owner != NULL &&
        !parser->parsing_friend_declaration &&
        !StorageIs(parser->storage, STO(static)) &&
        !StorageIs(parser->storage, STO(typedef)) &&
        parser->stack.length == 0 &&
        !func->info.function.has_explicit_object_parameter &&
        (parser->cxx_member_definition == NULL ||
         !parser->cxx_member_definition->is_static);
    if (member_trailing_this && !FunctionHasImplicitThisParameter(func)) {
      SourceLocation this_location =
          parser->symbol != NULL ? parser->symbol->location
                                 : parser->lex->current_token_location;
      TypeRecordAddCXXThisParameter(func, parser->cxx_member_owner,
                                   this_location);
    }
    if (member_trailing_this && FunctionHasImplicitThisParameter(func) &&
        parser->syntax->local_symbol_stack != NULL) {
      Symbol* this_symbol = func->info.function.prototype.value.p[0];
      InsertLocalSymbol(parser->syntax->local_symbol_stack, this_symbol);
    }
    TypeRecord* trailing_return = ParseCXXTrailingReturnType(parser);
    TypeRecordChain(func, trailing_return);
  }
  ParseCXXTrailingRequiresClause(parser, func);
  bool contract_this = parser->cxx_member_owner != NULL &&
                       !StorageIs(parser->storage, STO(static));
  // Only the member's own declarator has its contracts deferred.  Those of a
  // friend, or of a function type that cannot have any, are parsed here.
  if (parser->cxx_member_owner != NULL && parser->stack.length == 0 &&
      parser->context != kParsingPrototype &&
      !parser->parsing_friend_declaration &&
      !StorageIs(parser->storage, STO(typedef))) {
    ParseMemberFunctionContracts(parser, func, parser->cxx_member_owner,
                                 contract_this);
  } else {
    SyntaxParseFunctionContracts(parser->syntax, func,
                                 parser->cxx_member_owner, contract_this);
  }
  if (FunctionExtraOf(&func->info.function)->contract_assertions.length != 0 &&
      (parser->stack.length != 0 || StorageIs(parser->storage, STO(typedef)))) {
    SyntaxError(parser->syntax,
                "function contract specifiers cannot be associated with a "
                "function pointer or function type alias");
  }
  // A function type nested in the member's parameter list (`void (*d)(void*)`
  // on an out-of-line definition) shares the member's parser state.  Only the
  // member function itself takes an implicit object parameter.
  bool nested_function_type = parser->context == kParsingPrototype ||
                              parser->stack.length != 0;
  if (!nested_function_type && parser->cxx_member_definition != NULL &&
      !parser->cxx_member_definition->is_static &&
      !func->info.function.has_explicit_object_parameter &&
      !FunctionHasImplicitThisParameter(func)) {
    TypeRecordAddCXXThisParameter(
        func, parser->cxx_member_owner, parser->symbol->location);
  } else if (!nested_function_type && parser->cxx_member_definition != NULL) {
    func->info.function.cxx_member_owner = parser->cxx_member_owner;
  }
  SyntaxCloseScope(parser->syntax);

  VectorAppend(&parser->stack, func);
  TypeParserDestruct(&proto_parser);
}
 
static bool ArrayBoundNamesValueDependentConstexpr(ASTNode* expression) {
  if (expression == NULL || expression->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)expression)->symbol;
  // A class template's `static const int k;` is initialized by its
  // out-of-class definition, which may depend on the class's parameters.
  Struct* owner =
      symbol != NULL ? SymbolExtraOf(symbol)->static_data_member_class : NULL;
  return symbol != NULL &&
         (symbol->flags.is_constexpr ||
          (owner != NULL && TypeIsConst(symbol->type) &&
           (owner->is_template || owner->defining_template_scope_count > 0))) &&
         !symbol->flags.value_set &&
         (TypeIsIntegral(symbol->type) || TypeIsEnum(symbol->type));
}

static void ParseArrayDecl(TypeParser* parser) {
  bool is_static = false;
  Qualifiers quals = kQualPlain;
  // An array decl can have:
  // [static quals ...]
  // [quals static ...];
  if (LexMatch(parser->lex, TOK(static))) {
    is_static = true;
    quals = ParseQualifiers(parser);
  } else {
    quals = ParseQualifiers(parser);
    is_static = LexMatch(parser->lex, TOK(static));
  }

  // These are only allowed inside a function prototype.
  if (parser->context != kParsingPrototype) {
    if (is_static || quals != kQualPlain) {
      SyntaxError(parser->syntax, "static or qualifiers used in array declarator outside function prototype");
    }
  }
  
  parser->dimension_count++;
  TypeRecord* p = NewArrayTypeRecord(quals, is_static);
  VectorAppend(&parser->stack, p);

  bool is_vla = false;
  bool found_star = false;
  SourceLocation location = parser->lex->current_token_location;
  if (LexMatch(parser->lex, TOK(rsquare))) {
    if (parser->dimension_count != 1) {
      SyntaxError(parser->syntax,
             "Array dimension required after first dimension");
    }
    // No size expression present.
    // A static data member may be declared with an unknown bound
    // (`static const IntType kVmaxOverBase[]`).  That is an incomplete array
    // type completed by the out-of-line definition, not a flexible array member.
    if (parser->context != kParsingPrototype && !parser->parsing_static_member) {
      p->info.array.is_flexible = true;
    }
    return;
  }
  
  // There is something in the [...]
  if (LexMatch(parser->lex, TOK(star))) {
    // Unfortunately * can be a unary operator and part of an expression
    // so we need to look at the next token to see if it's a close square
    // bracket.  We've already consumed the *.
    found_star = true;
  }
  if (found_star && LexLookingAt(parser->lex, TOK(rsquare))) {
    if (parser->context != kParsingPrototype) {
      SyntaxError(parser->syntax, "VLA placeholder '*' is only valid in a function prototype");
    } else {
      is_vla = true;
      p->info.array.is_placeholder_vla = true;
    }
  } else {
    // Size expression is present.  If it's constant we have a
    // regular fixed size array, otherwise it's a VLA.
    ASTNode* size_expr =
        SyntaxParseSingleExpression(parser->syntax, TC(closebra));
    if (found_star) {
      // There was a * before the expression, this means contents.
      size_expr = NewUnaryASTNode(AST_OP(contents), NULL, location, size_expr);
    }
    int sizeof_pack_index = -1;
    if (CompilerIsCXX() && ASTNodeGetShape(size_expr) == kASTShapeSizeof &&
        ((SizeofASTNode*)size_expr)->is_pack_size) {
      ASTNode* pack_expr = ((SizeofASTNode*)size_expr)->expr;
      if (pack_expr != NULL && pack_expr->op == AST_OP(identifier)) {
        Symbol* pack_symbol = ((IdentifierASTNode*)pack_expr)->symbol;
        if (pack_symbol != NULL && pack_symbol->flags.is_parameter_pack) {
          sizeof_pack_index = pack_symbol->template_parameter_index;
        }
      }
    }
    size_expr = AnalyzeExpression(size_expr);
    bool delete_expr = true;
    int64_t size;
    if (sizeof_pack_index >= 0) {
      p->info.array.template_parameter_index = sizeof_pack_index;
      // Keep one placeholder slot so the unexpanded pack initializer is
      // accepted while parsing the template definition. Substitution replaces
      // this with the concrete pack length before layout/code generation.
      p->info.array.size.fixed = 1;
      goto parsed_bound;
    }
    if (parser->syntax->parsing_template_declaration &&
        (ExpressionIsTemplateDependent(size_expr) ||
         ArrayBoundNamesValueDependentConstexpr(size_expr))) {
      if (size_expr->op == AST_OP(identifier)) {
        IdentifierASTNode* id = (IdentifierASTNode*)size_expr;
        if (id->symbol != NULL && id->symbol->flags.is_template_parameter &&
            !id->symbol->flags.is_template_type_parameter) {
          p->info.array.template_parameter_index =
              id->symbol->template_parameter_index;
          p->info.array.size.fixed = 0;
          goto parsed_bound;
        }
      }
      // A dependent expression can carry a placeholder constant value after
      // semantic analysis (for example, sizeof(T) uses the template
      // parameter's provisional size).  Preserve the expression before
      // constant evaluation so instantiation can compute the real bound.
      p->info.array.size.vla.size = size_expr;
      p->info.array.is_dependent_bound = true;
      delete_expr = false;
      goto parsed_bound;
    }
    bool ok = EvaluateIntegerExpression(size_expr, &size);
    if (!ok) {
      // VLA.
      if (!TypeIsIntegral(size_expr->type)) {
        SyntaxError(parser->syntax, "Variable length array size must be integral");
      }
      if (parser->context != kParsingBlockScope && parser->context != kParsingPrototype) {
        SyntaxError(parser->syntax, "Variable length array is only allowed inside a function");
      } else if (StorageIs(parser->storage, STO(extern)|STO(static))) {
        SyntaxError(parser->syntax, "Variable length array cannot be static or extern");
      } else {
        p->info.array.size.vla.size = size_expr;
        delete_expr = false;      // Hold on to expression.
        is_vla = true;
      }
    } else {
      if (size < 0) {
        SyntaxError(parser->syntax, "Array with negative size");
        size = 1;
      }
      // A zero-length array (int r[0]) is a GCC extension, commonly used at
      // the end of a struct like a flexible array member.
      p->info.array.size.fixed = (int)size;
    }
parsed_bound:
    if (delete_expr) {
      ASTNodeDelete(size_expr);
    }
  }
  p->info.array.is_vla = is_vla;
  
  if (!LexMatch(parser->lex, TOK(rsquare))) {
    LexError(parser->lex, "Missing ]");
  }
}

// `Count{7}`, `ns::Count{7}` or `int{7}`: a type name followed by `{` is an
// explicit type conversion, never the start of a parameter declaration.
static bool LookingAtBracedFunctionalCast(TypeParser* parser) {
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  while (LexLookingAt(parser->lex, TOK(identifier)) ||
         LexLookingAt(parser->lex, TOK(coloncolon))) {
    LexNextToken(parser->lex);
  }
  bool braced = LexLookingAt(parser->lex, TOK(lbrace));
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  return braced;
}

static bool CXXDirectInitializerAfterDeclarator(TypeParser* parser) {
  if (!CompilerIsCXX() || parser->symbol == NULL ||
      parser->stack.length != 0 ||
      !LexLookingAt(parser->lex, TOK(lparen))) {
    return false;
  }
  // `T Class<U>::member(expr);` for an already-declared static data member
  // is a parenthesized initializer, even when `expr` begins with a type
  // name (`Str::value` after a type parameter `Str`).
  if (parser->cxx_member_definition != NULL &&
      parser->cxx_member_definition->is_static &&
      !parser->cxx_member_definition->is_member_function) {
    return true;
  }
  LexCheckpoint checkpoint;
  LexCheckpointSave(parser->lex, &checkpoint);
  LexNextToken(parser->lex);
  bool starts_with_expression =
      !LexLookingAt(parser->lex, TOK(rparen)) &&
      !LexLookingAt(parser->lex, TOK(ellipsis)) &&
      !LexLookingAt(parser->lex, TOK(this)) &&
      !LexLookingAt(parser->lex, TOK(thread_local)) &&
      !SyntaxLookingAtAnyAttribute(parser->syntax) &&
      (!SyntaxLookingAtType(parser->syntax) ||
       LookingAtBracedFunctionalCast(parser));
  LexCheckpointRestore(parser->lex, &checkpoint);
  LexCheckpointDestruct(&checkpoint);
  if (starts_with_expression) {
    return true;
  }
  if (!TypeIsStructOrUnion(parser->base_type)) {
    return false;
  }
  if (parser->context == kParsingBlockScope) {
    return true;
  }
  if (parser->context != kParsingFileScope) {
    return false;
  }
  LexCheckpoint file_checkpoint;
  LexCheckpointSave(parser->lex, &file_checkpoint);
  LexNextToken(parser->lex);
  bool parameter_attribute =
      SyntaxLookingAtAnyAttribute(parser->syntax);
  bool direct_initializer =
      !LexLookingAt(parser->lex, TOK(rparen)) &&
      !LexLookingAt(parser->lex, TOK(ellipsis)) &&
      !LexLookingAt(parser->lex, TOK(this)) &&
      !SyntaxLookingAtType(parser->syntax) && !parameter_attribute;
  LexCheckpointRestore(parser->lex, &file_checkpoint);
  LexCheckpointDestruct(&file_checkpoint);
  return direct_initializer;
}

void TypeParserParseFuncOrArray(TypeParser* parser) {
  if (parser->parsing_new_type_id) {
    return;
  }
  TypeParserParseBase(parser);
  // In `T ns::f(U)`, lookup for T is lexical, but U and the rest of the
  // declarator are in ns. Switch before the direct-initializer lookahead,
  // which must already recognize U as a type.
  Namespace* saved_namespace = parser->syntax->current_namespace;
  if (parser->cxx_qualified_definition_namespace != NULL) {
    parser->syntax->current_namespace = parser->cxx_qualified_definition_namespace;
  }
  while (parser->syntax->found_open_paren ||
         LexLookingAt(parser->lex, TOK(lparen)) ||
         LexLookingAt(parser->lex, TOK(lsquare))) {
    if (SyntaxLookingAtCXXAttribute(parser->syntax)) {
      break;
    }
    if (CXXDirectInitializerAfterDeclarator(parser)) {
      // In `T obj(args);`, the parens are direct initialization of `obj`,
      // not a function declarator. At namespace scope this is limited to
      // constexpr/constinit objects so ordinary declarations keep the old path.
      break;
    }
    // Check for function prototype declaration.
    if (parser->syntax->found_open_paren || LexMatch(parser->lex, TOK(lparen))) {
      parser->syntax->found_open_paren = false;
      ParseFunctionDecl(parser);
    } else if (LexMatch(parser->lex, TOK(lsquare))) {
      ParseArrayDecl(parser);
    }
  }
  parser->syntax->current_namespace = saved_namespace;
}


static void ResolveQualifiedMemberDeclarator(TypeParser* parser,
                                             FullyQualifiedIdentifier* name) {
  if (!name->is_qualified || name->components.length < 2) {
    return;
  }

  // A qualified friend declarator may name a previously declared namespace
  // function as well as a class member. Friend parsing supplies the
  // befriending class as cxx_member_owner even though the declarator itself is
  // parsed in file scope.
  if (parser->parsing_friend_declaration) {
    Symbol* function = SyntaxFindQualifiedPrefixSymbol(
        parser->syntax, name, name->components.length);
    if (function != NULL && function->type != NULL &&
        TypeIsFunction(function->type) &&
        function->type->info.function.cxx_member_owner == NULL) {
      parser->cxx_qualified_friend_function = function;
      return;
    }
  }

  Symbol* owner = SyntaxFindQualifiedPrefixSymbol(
      parser->syntax, name, name->components.length - 1);
  if (owner == NULL || owner->type == NULL ||
      !TypeIsStructOrUnion(owner->type) ||
      owner->type->info.struct_info == NULL) {
    // `void ns::f() { ... }` defines a function previously declared in that
    // namespace (including its inline namespaces), not a class member.
    Namespace* ns = name->absolute || parser->syntax->current_namespace == NULL
                        ? compiler->global_namespace
                        : parser->syntax->current_namespace;
    for (size_t i = 0; i + 1 < name->components.length && ns != NULL; i++) {
      ns = NamespaceFindChildForQualifiedLookup(
          ns, name->components.value.p[i]);
    }
    if (ns != NULL) {
      String member_name;
      StringInit(&member_name, FullyQualifiedIdentifierLast(name));
      NamespaceInlineSymbolLookup found =
          NamespaceResolveSymbolInInlineSet(ns, &member_name);
      StringDestruct(&member_name);
      if (found.status == kInlineLookupUnique && found.symbol != NULL) {
        parser->cxx_qualified_definition_namespace = ns;
        return;
      }
    }
    SyntaxError(parser->syntax, "Qualified declarator %s does not name a class member",
                name->spelling.value);
    return;
  }

  parser->cxx_member_owner = owner->type->info.struct_info;
  TypeParserInstallClassScope(parser, parser->cxx_member_owner);
  String member_name;
  StringInit(&member_name, FullyQualifiedIdentifierLast(name));
  parser->cxx_member_definition =
      FindStructMember(parser->cxx_member_owner, &member_name);
  if (parser->cxx_member_definition == NULL) {
    const char* suggestion = TypoCorrectionFindMemberName(
        parser->cxx_member_owner, member_name.value);
    if (suggestion != NULL) {
      SyntaxError(parser->syntax, "No class member named %s; did you mean \"%s\"?",
                  name->spelling.value, suggestion);
    } else {
      SyntaxError(parser->syntax, "No class member named %s",
                  name->spelling.value);
    }
  }
  StringDestruct(&member_name);
}

void ConversionOperatorName(TypeRecord* type, String* name);
TypeRecord* ParseCXXConversionType(TypeParser* parser);

static void ValidateCXXLiteralOperatorDeclaration(TypeParser* parser,
                                                  Symbol* symbol,
                                                  bool in_system_header) {
  static const char prefix[] = "operator\"\"";
  size_t prefix_length = sizeof(prefix) - 1;
  if (symbol == NULL || symbol->name.length <= prefix_length ||
      !StringStartsWith(&symbol->name, prefix) ||
      symbol->name.value[prefix_length] == '_' || in_system_header) {
    return;
  }
  SyntaxError(parser->syntax,
              "Literal operator suffix \"%s\" must begin with '_' outside a "
              "system header",
              symbol->name.value + prefix_length);
}

static bool LookingAtMemberPointerDeclaratorSuffix(TypeParser* parser) {
  return SyntaxCurrentIdentifierFollowedByMemberPointerDeclarator(parser->syntax);
}

static TypeRecord* MemberPointerTypeForClassName(TypeParser* parser,
                                                 String* class_name) {
  Symbol* class_sym = SyntaxFindSymbol(parser->syntax, class_name);
  if (class_sym == NULL) {
    class_sym = SyntaxFindTag(parser->syntax, class_name);
  }
  if (class_sym != NULL && class_sym->type != NULL &&
      TypeIsStructOrUnion(class_sym->type) &&
      class_sym->type->info.struct_info != NULL) {
    return NewMemberPointerTypeRecord(class_sym->type->info.struct_info,
                                      kQualPlain);
  }
  if (class_sym != NULL && class_sym->flags.is_template_type_parameter &&
      class_sym->template_parameter_index >= 0) {
    TypeRecord* type =
        NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
    type->declarator = kDeclMemberPointer;
    type->template_parameter_index = class_sym->template_parameter_index;
    type->size = 0;
    return type;
  }
  return NULL;
}

// The class of `int (Q<int>::*)()`: a concrete template-id names its
// specialization, not the primary template.
static TypeRecord* NewMemberPointerClassType(TypeParser* parser,
                                             FullyQualifiedIdentifier* name,
                                             Symbol* class_sym) {
  if (class_sym == NULL || class_sym->type == NULL) {
    return NULL;
  }
  Vector* args = name->template_arguments.length == name->components.length
                     ? VectorLast(&name->template_arguments)
                     : NULL;
  if (args != NULL && class_sym->flags.is_template &&
      TypeIsStructOrUnion(class_sym->type) &&
      !TemplateArgumentVectorContainsTemplateParameter(args)) {
    TypeRecord* specialization =
        TypeInstantiateClassTemplate(parser->syntax, class_sym, args);
    if (specialization != NULL && TypeIsStructOrUnion(specialization) &&
        specialization->info.struct_info != NULL) {
      return specialization;
    }
    TypeRecordDelete(specialization);
  }
  return TypeRecordCopy(class_sym->type);
}

// After `C::*`: cv-qualifiers apply to the member pointer itself
// (`int (C::* const p)(int)`), and the rest is an ordinary declarator that
// binds tighter (`int C::*p[3]` is an array of member pointers).
static void FinishMemberPointerDeclarator(TypeParser* parser,
                                          TypeRecord* mptr) {
  SetQualifiers(mptr, GetQualifiers(mptr) | ParseQualifiers(parser));
  TypeParserParsePointer(parser);
  VectorAppend(&parser->stack, mptr);
}

static bool ParseMemberPointerDeclarator(TypeParser* parser) {
  if (!CompilerIsCXX()) {
    return false;
  }
  if (!LookingAtMemberPointerDeclaratorSuffix(parser)) {
    return false;
  }
  FullyQualifiedIdentifier name;
  FullyQualifiedIdentifierInit(&name);
  if (!SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
          parser->syntax, &name, TC(decl))) {
    FullyQualifiedIdentifierDestruct(&name);
    return true;
  }
  if (!LexMatch(parser->lex, TOK(coloncolon)) ||
      !LexMatch(parser->lex, TOK(star))) {
    SyntaxError(parser->syntax, "Pointer-to-member requires a class type");
    FullyQualifiedIdentifierDestruct(&name);
    return true;
  }
  Symbol* class_sym = SyntaxFindQualifiedSymbol(parser->syntax, &name);
  TypeRecord* class_type = NewMemberPointerClassType(parser, &name, class_sym);
  int placeholder_index = -1;
  TypeRecord* mptr = NULL;
  if (class_type != NULL &&
      TypeIsTemplateParameterPlaceholder(class_type, &placeholder_index)) {
    mptr = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
    mptr->declarator = kDeclMemberPointer;
    mptr->template_parameter_index = placeholder_index;
    mptr->size = 0;
  } else if (class_type != NULL && TypeIsStructOrUnion(class_type) &&
             class_type->info.struct_info != NULL) {
    mptr = NewMemberPointerTypeRecord(class_type->info.struct_info, kQualPlain);
  } else if (name.components.length == 1) {
    mptr = MemberPointerTypeForClassName(
        parser, name.components.value.p[0]);
  }
  TypeRecordDelete(class_type);
  FullyQualifiedIdentifierDestruct(&name);
  if (mptr == NULL) {
    SyntaxError(parser->syntax, "Pointer-to-member requires a class type");
    return true;
  }
  FinishMemberPointerDeclarator(parser, mptr);
  return true;
}

void TypeParserParseBase(TypeParser* parser) {
  if (LexMatch(parser->lex, TOK(lparen))) {
    if (LookingAtMemberPointerDeclaratorSuffix(parser)) {
      if (ParseMemberPointerDeclarator(parser) &&
          !LexMatch(parser->lex, TOK(rparen))) {
        LexError(parser->lex, "Missing close parenthesis in declaration");
      }
      return;
    }
    if (!LookingAtMemberPointerDeclaratorSuffix(parser) &&
        (SyntaxLookingAtType(parser->syntax) ||
         LexLookingAt(parser->lex, TOK(rparen)))) {
      // Open paren followed by a type isn't a parenthesized decl, it's
      // a function prototype.
      parser->syntax->found_open_paren = true;
      return;
    }
    TypeParserParsePointer(parser);
    if (!LexMatch(parser->lex, TOK(rparen))) {
      LexError(parser->lex, "Missing close parenthesis in declaration");
    }
  } else {
    if (ParseMemberPointerDeclarator(parser)) {
      return;
    }
    if (LexLookingAt(parser->lex, TOK(identifier)) ||
        LexLookingAt(parser->lex, TOK(operator)) ||
        LexLookingAt(parser->lex, TOK(coloncolon))) {
      SourceLocation location = parser->lex->current_token_location;
      bool in_system_header = SourceIsSystemHeader(parser->lex->source);
      FullyQualifiedIdentifier name;
      FullyQualifiedIdentifierInit(&name);
      bool parsed = CompilerIsCXX()
          ? SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
                parser->syntax, &name, TC(decl))
          : SyntaxParseFullyQualifiedIdentifier(parser->syntax, &name);
      if (!parsed) {
        FullyQualifiedIdentifierDestruct(&name);
        return;
      }
      if (CompilerIsCXX() && LexMatch(parser->lex, TOK(coloncolon)) &&
          LexMatch(parser->lex, TOK(star))) {
        Symbol* class_sym = SyntaxFindQualifiedSymbol(parser->syntax, &name);
        TypeRecord* class_type =
            NewMemberPointerClassType(parser, &name, class_sym);
        int placeholder_index = -1;
        TypeRecord* mptr = NULL;
        if (class_type != NULL &&
            TypeIsTemplateParameterPlaceholder(class_type,
                                               &placeholder_index)) {
          mptr = NewTypeRecord(kTypeInt | kTypeUnknown, kQualPlain);
          mptr->declarator = kDeclMemberPointer;
          mptr->template_parameter_index = placeholder_index;
          mptr->size = 0;
        } else if (class_type != NULL && TypeIsStructOrUnion(class_type) &&
                   class_type->info.struct_info != NULL) {
          mptr = NewMemberPointerTypeRecord(class_type->info.struct_info,
                                            kQualPlain);
        }
        TypeRecordDelete(class_type);
        if (mptr == NULL) {
          SyntaxError(parser->syntax,
                      "Pointer-to-member requires a class type");
        } else {
          FinishMemberPointerDeclarator(parser, mptr);
        }
        FullyQualifiedIdentifierDestruct(&name);
        return;
      }
      ResolveQualifiedMemberDeclarator(parser, &name);
      parser->symbol =
          NewSymbol(FullyQualifiedIdentifierLast(&name), parser->base_type,
                    parser->storage);
      parser->symbol->location = location;
      ValidateCXXLiteralOperatorDeclaration(parser, parser->symbol,
                                            in_system_header);
      if (name.template_arguments.length > 0) {
        Vector* args =
            name.template_arguments.value.p[name.template_arguments.length - 1];
        parser->declarator_template_arguments = TemplateArgumentVectorCopy(args);
      }
      FullyQualifiedIdentifierDestruct(&name);
    }
  }
}

void ConversionOperatorName(TypeRecord* type, String* name) {
  String type_name;
  StringInit(&type_name, "");
  TypeRecordToString(type, &type_name);
  StringInit(name, "operator ");
  for (size_t i = 0; i < type_name.length; i++) {
    char ch = type_name.value[i];
    if (ch == '*') {
      StringAppend(name, " pointer");
    } else if (ch == '&') {
      if (i + 1 < type_name.length && type_name.value[i + 1] == '&') {
        StringAppend(name, " rvalue_reference");
        i++;
      } else {
        StringAppend(name, " reference");
      }
    } else {
      StringAppendChar(name, ch);
    }
  }
  while (name->length > 0 && name->value[name->length - 1] == ' ') {
    name->value[name->length - 1] = '\0';
    name->length--;
  }
  StringDestruct(&type_name);
}

TypeRecord* ParseCXXConversionType(TypeParser* parser) {
  TypeParser return_parser;
  TypeParserInit(&return_parser, parser->lex, parser->syntax, STO(auto),
                 kParsingPrototype);
  TypeRecord* return_type = TypeParserParseType(&return_parser, true);
  TypeParserDestruct(&return_parser);
  if (return_type == NULL) {
    return_type = NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  }

  Vector wrappers;
  VectorInit(&wrappers);
  while (!LexEof(parser->lex)) {
    if (LexMatch(parser->lex, TOK(star))) {
      VectorAppend(&wrappers, NewPointerTypeRecord(ParseQualifiers(parser)));
    } else if (LexLookingAt(parser->lex, TOK(amp)) ||
               LexLookingAt(parser->lex, TOK(ampamp))) {
      bool rvalue = LexMatch(parser->lex, TOK(ampamp));
      if (!rvalue) {
        LexMatch(parser->lex, TOK(amp));
      }
      VectorAppend(&wrappers, NewReferenceTypeRecord(kQualPlain, rvalue));
    } else {
      break;
    }
  }

  TypeRecord* result = return_type;
  for (size_t i = wrappers.length; i > 0; i--) {
    TypeRecord* wrapper = wrappers.value.p[i - 1];
    TypeRecordChain(wrapper, result);
    wrapper->type = result->type;
    result = wrapper;
  }
  VectorDestruct(&wrappers);
  TypeRecordCalculateSize(result);
  return result;
}
