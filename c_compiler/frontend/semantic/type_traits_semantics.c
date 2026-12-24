//
//  type_traits_semantics.c
//  c_compiler
//
//  Compile-time type trait evaluation for DaveCC builtins.
//

#include "type_traits_semantics.h"

#include <string.h>

#include "compiler.h"
#include "concepts.h"
#include "errors.h"
#include "expr_evaluator.h"
#include "expr_parser.h"
#include "expr_semantics.h"
#include "init_semantics.h"
#include "type_compare.h"
#include "type_inheritance.h"
#include "type_template.h"
#include "type_member.h"
#include "type_special_member.h"
#include "type_template_internal.h"
#include "type_class_internal.h"
#include "syntax.h"

extern bool (*type_ranks[])(TypeRecord*);

static Symbol* g_invoke_result_placeholder_origin;
static Symbol* g_common_type_placeholder_origin;

static bool TypeVectorHasDependentTemplateParameter(Vector* types);

static Symbol* InvokeResultPlaceholderOrigin(void) {
  if (g_invoke_result_placeholder_origin == NULL) {
    g_invoke_result_placeholder_origin =
        NewSymbol("__davecc_invoke_result_t", NULL, STO(typedef));
    g_invoke_result_placeholder_origin->flags.invented = true;
  }
  return g_invoke_result_placeholder_origin;
}

static Symbol* CommonTypePlaceholderOrigin(void) {
  if (g_common_type_placeholder_origin == NULL) {
    g_common_type_placeholder_origin =
        NewSymbol("__davecc_common_type_t", NULL, STO(typedef));
    g_common_type_placeholder_origin->flags.invented = true;
  }
  return g_common_type_placeholder_origin;
}

bool TypeRecordIsInvokeResultPlaceholder(TypeRecord* type) {
  if (type == NULL || type->template_origin == NULL ||
      type->template_arguments == NULL) {
    return false;
  }
  Symbol* origin = type->template_origin;
  return origin == InvokeResultPlaceholderOrigin() ||
         (origin->flags.invented && origin->name.value != NULL &&
          strcmp(origin->name.value, "__davecc_invoke_result_t") == 0);
}

static Vector* TypeVectorFromTemplateArguments(Vector* template_args) {
  Vector* types = NewVector();
  if (template_args == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < template_args->length; i++) {
    TemplateArgument* arg = template_args->value.p[i];
    if (arg == NULL || arg->kind != kTemplateParameterType || arg->type == NULL) {
      VectorDelete(types);
      return NULL;
    }
    VectorAppend(types, arg->type);
  }
  return types;
}

static Vector* TemplateArgumentsFromTypeVector(Vector* types,
                                                    Vector* pack_flags) {
  Vector* args = NewVector();
  if (types == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < types->length; i++) {
    TemplateArgument* arg = TemplateArgumentAlloc();
    arg->kind = kTemplateParameterType;
    arg->is_pack_expansion =
        pack_flags != NULL && i < pack_flags->length &&
        pack_flags->value.p[i] != NULL;
    arg->type = TypeRecordCopy((TypeRecord*)types->value.p[i]);
    arg->int_value = 0;
    arg->template_parameter_index = arg->type->template_parameter_index;
    arg->pack_arguments = NULL;
    arg->dependent_expr = NULL;
    arg->location = SOURCE_LOCATION_MISSING;
    VectorAppend(args, arg);
  }
  return args;
}

TypeRecord* TypeRecordSubstituteInvokeResultPlaceholder(TypeParser* parser,
                                                        TypeRecord* type,
                                                        Vector* args) {
  if (!TypeRecordIsInvokeResultPlaceholder(type) ||
      parser->template_substitution_failed) {
    return NULL;
  }
  Vector* substituted =
      SubstituteTemplateArgumentVector(parser, type->template_arguments, args,
                                       0);
  if (substituted == NULL || parser->template_substitution_failed) {
    if (substituted != NULL) {
      VectorDeleteWithContents(
          substituted, (VectorElementDestructor)TemplateArgumentDelete,
          /*free_element=*/false);
    }
    return NULL;
  }
  Vector* types = TypeVectorFromTemplateArguments(substituted);
  if (types != NULL && TypeVectorHasDependentTemplateParameter(types)) {
    TypeRecord* dependent =
        NewTypeRecordWithSize(kTypeInt | kTypeUnknown, GetQualifiers(type));
    dependent->template_origin = InvokeResultPlaceholderOrigin();
    dependent->template_arguments = substituted;
    VectorDelete(types);
    return dependent;
  }
  // `types` borrows the substituted arguments' types.
  TypeRecord* result =
      types != NULL ? CXXTypeTraitInvokeResultType(parser->syntax, types)
                    : NULL;
  VectorDelete(types);
  VectorDeleteWithContents(substituted,
                           (VectorElementDestructor)TemplateArgumentDelete,
                           /*free_element=*/false);
  if (result == NULL) {
    return NULL;
  }
  SetQualifiers(result, GetQualifiers(result) | GetQualifiers(type));
  return TypeRecordCalculateSize(result);
}

TypeRecord* TypeRecordNewInvokeResultPlaceholderWithFlags(Vector* type_args,
                                                          Vector* pack_flags) {
  if (type_args == NULL) {
    return NULL;
  }
  Vector* template_args = TemplateArgumentsFromTypeVector(type_args, pack_flags);
  if (template_args == NULL) {
    return NULL;
  }
  TypeRecord* placeholder =
      NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  placeholder->template_origin = InvokeResultPlaceholderOrigin();
  placeholder->template_arguments = template_args;
  return placeholder;
}

TypeRecord* TypeRecordNewInvokeResultPlaceholder(Vector* type_args) {
  return TypeRecordNewInvokeResultPlaceholderWithFlags(type_args, NULL);
}

bool TypeRecordIsCommonTypePlaceholder(TypeRecord* type) {
  if (type == NULL || type->template_origin == NULL ||
      type->template_arguments == NULL) {
    return false;
  }
  Symbol* origin = type->template_origin;
  return origin == CommonTypePlaceholderOrigin() ||
         (origin->flags.invented && origin->name.value != NULL &&
          strcmp(origin->name.value, "__davecc_common_type_t") == 0);
}

TypeRecord* TypeRecordSubstituteCommonTypePlaceholder(TypeParser* parser,
                                                      TypeRecord* type,
                                                      Vector* args) {
  if (!TypeRecordIsCommonTypePlaceholder(type) ||
      parser->template_substitution_failed) {
    return NULL;
  }
  Vector* substituted =
      SubstituteTemplateArgumentVector(parser, type->template_arguments, args,
                                       0);
  if (substituted == NULL || parser->template_substitution_failed) {
    if (substituted != NULL) {
      VectorDeleteWithContents(
          substituted, (VectorElementDestructor)TemplateArgumentDelete,
          /*free_element=*/false);
    }
    return NULL;
  }
  Vector* types = TypeVectorFromTemplateArguments(substituted);
  VectorDeleteWithContents(substituted,
                           (VectorElementDestructor)TemplateArgumentDelete,
                           /*free_element=*/false);
  if (types == NULL) {
    return NULL;
  }
  bool concrete = !TypeVectorHasDependentTemplateParameter(types);
  TypeRecord* result = CXXTypeTraitCommonType(parser->syntax, types);
  VectorDelete(types);
  if (result == NULL) {
    // `common_type<const C&, const S&>::type` with no common type is a
    // substitution failure, so `requires { typename common_type_t<...>; }`
    // and the constraints built on it are false.
    if (concrete) {
      parser->template_substitution_failed = true;
    }
    return NULL;
  }
  SetQualifiers(result, GetQualifiers(result) | GetQualifiers(type));
  return TypeRecordCalculateSize(result);
}

TypeRecord* TypeRecordNewCommonTypePlaceholder(Vector* type_args) {
  if (type_args == NULL) {
    return NULL;
  }
  Vector* template_args = TemplateArgumentsFromTypeVector(type_args, NULL);
  if (template_args == NULL) {
    return NULL;
  }
  TypeRecord* placeholder =
      NewTypeRecordWithSize(kTypeInt | kTypeUnknown, kQualPlain);
  placeholder->template_origin = CommonTypePlaceholderOrigin();
  placeholder->template_arguments = template_args;
  return placeholder;
}

static bool TypeVectorHasDependentTemplateParameter(Vector* types) {
  if (types == NULL) {
    return true;
  }
  for (size_t i = 0; i < types->length; i++) {
    TypeRecord* type = (TypeRecord*)types->value.p[i];
    if (type == NULL || TypeContainsTemplateParameter(type) ||
        (type->type & kTypeUnknown) != 0) {
      return true;
    }
  }
  return false;
}

static void TypeTraitStripAllQualifiers(TypeRecord* type) {
  for (TypeRecord* cur = type; cur != NULL; cur = cur->next) {
    SetQualifiers(cur, kQualPlain);
  }
}

static COMPILER_UNUSED TypeRecord* TypeRecordStripCvRefForTraitPlaceholder(
    TypeRecord* type) {
  TypeRecord* owned =
      TypeRecordCalculateSize(TypeRecordCloneSpine(type));
  if (owned == NULL) {
    return NULL;
  }
  TypeRecord* cur = owned;
  while (cur != NULL) {
    TypeTraitStripAllQualifiers(cur);
    if (TypeIsReference(cur) || TypeIsArray(cur)) {
      cur = cur->next;
      continue;
    }
    break;
  }
  return owned;
}

TypeRecord* TypeRecordTryResolveTraitPlaceholder(Syntax* syntax,
                                                 TypeRecord* type) {
  if (syntax == NULL || type == NULL) {
    return NULL;
  }
  for (TypeRecord* cur = type; cur != NULL; cur = cur->next) {
    if (TypeRecordIsCommonTypePlaceholder(cur)) {
      Vector* types = TypeVectorFromTemplateArguments(cur->template_arguments);
      TypeRecord* resolved = NULL;
      if (types != NULL && !TypeVectorHasDependentTemplateParameter(types)) {
        TypeRecord* common = CXXTypeTraitCommonType(syntax, types);
        if (common != NULL) {
          resolved =
              TypeRecordCalculateSize(TypeRecordCloneSpine(common));
          if (resolved != NULL) {
            TypeTraitStripAllQualifiers(resolved);
          }
        }
      }
      VectorDelete(types);
      return resolved;
    }
    if (TypeRecordIsInvokeResultPlaceholder(cur)) {
      Vector* types = TypeVectorFromTemplateArguments(cur->template_arguments);
      TypeRecord* resolved = NULL;
      if (types != NULL && !TypeVectorHasDependentTemplateParameter(types)) {
        resolved = CXXTypeTraitInvokeResultType(syntax, types);
        if (resolved != NULL) {
          resolved = TypeRecordCalculateSize(resolved);
        }
      }
      VectorDelete(types);
      return resolved;
    }
  }
  return NULL;
}

static SourceLocation kTypeTraitLocation;

static ASTNode* TypeTraitIdentityCloneNode(ASTNode* node, void* data) {
  (void)data;
  return node;
}

static bool TypeEqualIgnoringQualifiers(TypeRecord* left, TypeRecord* right) {
  if (left == NULL || right == NULL) {
    return false;
  }
  TypeRecord* plain_left =
      TypeRecordCalculateSize(TypeRecordCloneSpine(left));
  TypeRecord* plain_right =
      TypeRecordCalculateSize(TypeRecordCloneSpine(right));
  if (plain_left == NULL || plain_right == NULL) {
    TypeRecordDelete(plain_left);
    TypeRecordDelete(plain_right);
    return false;
  }
  TypeTraitStripAllQualifiers(plain_left);
  TypeTraitStripAllQualifiers(plain_right);
  bool equal = TypeEqual(plain_left, plain_right);
  TypeRecordDelete(plain_left);
  TypeRecordDelete(plain_right);
  return equal;
}

TypeRecord* CXXTypeTraitMaterializeType(Syntax* syntax, TypeRecord* type) {
  if (type == NULL) {
    return NULL;
  }
  TypeRecord* materialized =
      TypeMaterializeClassTemplateSpecialization(syntax, type);
  return materialized == type ? TypeRecordRetain(type) : materialized;
}

// `type` itself when nothing changes, else a new record the caller owns.
static TypeRecord* MaterializeTraitType(Syntax* syntax, TypeRecord* type) {
  if (type == NULL) {
    return NULL;
  }
  return TypeMaterializeClassTemplateSpecialization(syntax, type);
}

static ASTNode* NewSyntheticValue(Syntax* syntax, TypeRecord* type) {
  type = MaterializeTraitType(syntax, type);
  if (type == NULL) {
    return NULL;
  }
  type = TypeRecordCopy(type);
  Symbol* temp = SyntaxNewTemporary(syntax, type);
  temp->location = kTypeTraitLocation;
  ASTNode* id = NewIdentifierASTNode(temp, kTypeTraitLocation);
  id->value_category = kValueCategoryPrvalue;
  return id;
}

static ASTNode* NewSyntheticLvalue(Syntax* syntax, TypeRecord* type) {
  type = MaterializeTraitType(syntax, type);
  if (type == NULL) {
    return NULL;
  }
  type = TypeRecordCopy(type);
  Symbol* temp = SyntaxNewTemporary(syntax, type);
  temp->location = kTypeTraitLocation;
  ASTNode* id = NewIdentifierASTNode(temp, kTypeTraitLocation);
  id->flags |= kASTNeedAddress;
  id->value_category = kValueCategoryLvalue;
  return id;
}

// Builds the expression a trait's type operand stands for: `declval<T>()`,
// which is an lvalue for `T&` and an xvalue otherwise -- including for a
// non-reference `T`, since `declval<T>()` is declared to return `T&&`
// ([declval]).  Modelling a non-reference operand as a prvalue instead would
// stop it binding to an rvalue-reference parameter.
static ASTNode* TypeTraitSyntheticExpressionFromType(Syntax* syntax,
                                                     TypeRecord* type) {
  type = MaterializeTraitType(syntax, type);
  if (type == NULL) {
    return NULL;
  }
  TypeRecord* object_type = NULL;
  bool is_lvalue = false;
  if (TypeIsReference(type)) {
    object_type =
        TypeRecordCalculateSize(TypeRecordCloneSpine(type->next));
    if (object_type == NULL) {
      return NULL;
    }
    SetQualifiers(object_type,
                  GetQualifiers(object_type) |
                      (GetQualifiers(type) & (kQualConst | kQualVolatile)));
    is_lvalue = type->declarator != kDeclRValueReference;
  } else {
    object_type = TypeRecordCopy(type);
  }
  ASTNode* expr = NULL;
  if (is_lvalue) {
    expr = NewSyntheticLvalue(syntax, object_type);
  } else {
    expr = NewSyntheticValue(syntax, object_type);
    if (expr != NULL) {
      expr->value_category = kValueCategoryXvalue;
    }
  }
  // The node already carries the type and value category `declval` would give
  // it.  Analyzing it again would recategorize the underlying temporary as a
  // plain lvalue, so an rvalue operand would stop binding to an
  // rvalue-reference parameter.
  if (expr != NULL) {
    expr->flags |= kASTAnalyzed;
  }
  TypeRecordDelete(object_type);
  return expr;
}

static ASTNode* NewSyntheticTypeCallee(Syntax* syntax, TypeRecord* type) {
  type = MaterializeTraitType(syntax, type);
  if (type == NULL) {
    return NULL;
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
      type->info.struct_info->tag_name != NULL) {
    Symbol* tag = SyntaxFindSymbol(syntax, type->info.struct_info->tag_name);
    if (tag != NULL) {
      ASTNode* id = NewIdentifierASTNode(tag, kTypeTraitLocation);
      id->type = TypeRecordCopy(type);
      return id;
    }
  }
  Symbol* invented = NewSymbol("", TypeRecordCopy(type), STO(typedef));
  invented->flags.invented = true;
  invented->location = kTypeTraitLocation;
  return NewIdentifierASTNode(invented, kTypeTraitLocation);
}

static bool TryAnalyzeExpression(ASTNode* expr) {
  if (expr == NULL) {
    return false;
  }
  SyntaxOpenScope(&compiler->syntax);
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  ASTNode* analyzed = AnalyzeExpression(expr);
  bool ok = analyzed != NULL && !DiagnosticErrorTrapped();
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  SyntaxCloseScope(&compiler->syntax);
  if (analyzed != NULL) {
    ASTNodeDelete(analyzed);
  }
  return ok;
}

static bool TryConvertImplicit(ASTNode* from, TypeRecord* to);

static bool TypeTraitCanBindToReference(ASTNode* from, TypeRecord* to) {
  if (from == NULL || from->type == NULL || !TypeIsReference(to) ||
      to->next == NULL) {
    return false;
  }
  TypeRecord* source = from->type;
  if (TypeIsReference(source)) {
    source = source->next;
  }
  TypeRecord* target = to->next;
  // A class source reaches a non-class reference through a conversion
  // function, whose result binds directly when reference-related to the
  // target (so `operator int&` never binds `int&&`).
  if (TypeIsStructOrUnion(source) && !TypeIsStructOrUnion(target)) {
    return SemanticConversionFunctionRank(from, to) >= 0;
  }
  if (TypeIsConst(from->type) && !TypeIsConst(to->next)) {
    return false;
  }
  if (to->declarator == kDeclRValueReference) {
    if (from->value_category != kValueCategoryXvalue &&
        from->value_category != kValueCategoryPrvalue) {
      return false;
    }
  } else if (from->value_category != kValueCategoryLvalue &&
             from->value_category != kValueCategoryXvalue) {
    if (!TypeIsConst(target)) {
      return false;
    }
  }
  if (TypeEqualIgnoringQualifiers(source, target)) {
    return true;
  }
  if (TypeIsStructOrUnion(source) && TypeIsStructOrUnion(target)) {
    if (TypeIsDerivedFrom(source, target)) {
      return true;
    }
  }
  // A const lvalue reference or an rvalue reference can bind to a materialized
  // temporary of the referenced type, so binding also succeeds when the source
  // is implicitly convertible to that (cv-unqualified) referenced type
  // (e.g. `const long& r = intValue;` converts the int to a long temporary).
  bool binds_to_temporary =
      to->declarator == kDeclRValueReference ||
      (to->declarator == kDeclReference && TypeIsConst(target));
  if (binds_to_temporary) {
    TypeRecord* value_target = TypeRecordCopy(target);
    SetQualifiers(value_target, kQualPlain);
    ASTNode* prvalue = NewSyntheticValue(&compiler->syntax, source);
    bool ok = false;
    if (prvalue != NULL) {
      ok = TryConvertImplicit(prvalue, value_target);
      ASTNodeDelete(prvalue);
    }
    TypeRecordDelete(value_target);
    return ok;
  }
  return false;
}

static bool TryConvertImplicit(ASTNode* from, TypeRecord* to) {
  if (from == NULL || to == NULL) {
    return false;
  }
  if (TypeEqual(from->type, to) || TypeTraitCanBindToReference(from, to)) {
    return true;
  }
  from = ASTNodeClone(from, TypeTraitIdentityCloneNode, NULL, NULL);
  SyntaxOpenScope(&compiler->syntax);
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  SemanticConvertType(from, TypeRecordCopy(to), kConvertNormal);
  bool ok = !DiagnosticErrorTrapped();
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  SyntaxCloseScope(&compiler->syntax);
  ASTNodeDelete(from);
  return ok;
}

static bool TypeIsVoidLike(TypeRecord* type) {
  return type != NULL && TypeIsPrimitive(type) && (type->type & kTypeVoid) != 0;
}

static bool TypeIsAbstractArray(TypeRecord* type) {
  return type != NULL && TypeIsArray(type) && type->info.array.is_vla;
}

static bool TypeIsReferenceConstructibleFrom(Syntax* syntax, TypeRecord* target,
                                             Vector* arg_types) {
  if (!TypeIsReference(target) || arg_types->length != 1) {
    return false;
  }
  TypeRecord* arg_type =
      MaterializeTraitType(syntax, (TypeRecord*)arg_types->value.p[0]);
  if (arg_type == NULL) {
    return false;
  }
  ASTNode* arg = TypeTraitSyntheticExpressionFromType(syntax, arg_type);
  if (arg == NULL) {
    return false;
  }
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  bool ok = TypeTraitCanBindToReference(arg, target);
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  ASTNodeDelete(arg);
  return ok && !DiagnosticErrorTrapped();
}

// What the traits read from a class's special member of one kind.
typedef struct {
  bool found;
  bool is_public;
  bool is_deleted;
  bool is_noexcept;
  // The parameter naming the class is a reference to const.
  bool source_is_const;
} TypeTraitSpecialMember;

static bool TypeTraitSpecialMemberSourceIsConst(FunctionInfo* info,
                                                Struct* str) {
  for (size_t i = 0; i < info->prototype.length; i++) {
    Symbol* formal = info->prototype.value.p[i];
    TypeRecord* formal_object = formal != NULL && TypeIsReference(formal->type)
                                    ? formal->type->next
                                    : NULL;
    if (formal_object != NULL && TypeIsStructOrUnion(formal_object) &&
        formal_object->info.struct_info == str) {
      return TypeIsConst(formal_object);
    }
  }
  return false;
}

static TypeTraitSpecialMember TypeTraitFindSpecialMember(
    Struct* str, CXXSpecialMemberKind kind) {
  TypeTraitSpecialMember result = {0};
  if (str == NULL) {
    return result;
  }
  if (CXXPendingSpecialMemberFlags(str, kind, &result.is_deleted,
                                   &result.is_noexcept)) {
    result.found = true;
    result.is_public = true;
    result.source_is_const = kind == kCXXSpecialMemberCopyConstructor ||
                             kind == kCXXSpecialMemberCopyAssignment;
    return result;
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
        result.found = true;
        result.is_public = member->access == kAccessPublic;
        result.is_deleted = func->info.function.is_deleted;
        result.is_noexcept = func->info.function.is_noexcept;
        result.source_is_const =
            TypeTraitSpecialMemberSourceIsConst(&func->info.function, str);
        return result;
      }
    }
  }
  return result;
}

static bool TypeTraitSameClassSpecialMemberConstruction(
    TypeRecord* target, Vector* arg_types, bool check_nothrow, bool* handled) {
  *handled = false;
  if (!TypeIsStructOrUnion(target) || target->info.struct_info == NULL ||
      arg_types == NULL || arg_types->length != 1) {
    return false;
  }
  TypeRecord* arg = arg_types->value.p[0];
  bool rvalue = !TypeIsReference(arg) ||
                arg->declarator == kDeclRValueReference;
  TypeRecord* object = TypeIsReference(arg) ? arg->next : arg;
  if (object == NULL || !TypeIsStructOrUnion(object) ||
      (object->info.struct_info != target->info.struct_info &&
       !TypeEqualIgnoringQualifiers(object, target))) {
    return false;
  }
  *handled = true;
  // A const source cannot bind to a move constructor's `T&&` parameter, so a
  // const rvalue (e.g. `const T`) selects the copy constructor (`const T&`)
  // just like a const lvalue does.  Only a non-const rvalue uses the move ctor.
  bool use_move = rvalue && !TypeIsConst(object);
  CXXSpecialMemberKind kind =
      use_move ? kCXXSpecialMemberMoveConstructor
               : kCXXSpecialMemberCopyConstructor;
  TypeTraitSpecialMember member =
      TypeTraitFindSpecialMember(target->info.struct_info, kind);
  if (!member.found && use_move) {
    member = TypeTraitFindSpecialMember(target->info.struct_info,
                                        kCXXSpecialMemberCopyConstructor);
  }
  if (!member.found || !member.is_public || member.is_deleted ||
      CXXTypeSpecialMemberIsDeleted(target, kind)) {
    return false;
  }
  if (TypeIsConst(object) && !member.source_is_const) {
    return false;
  }
  return !check_nothrow || member.is_noexcept;
}

static bool TypeTraitSameClassSpecialMemberAssignment(
    TypeRecord* lhs, TypeRecord* rhs, bool check_nothrow, bool* handled) {
  *handled = false;
  if (!TypeIsReference(lhs) || lhs->declarator != kDeclReference) {
    return false;
  }
  TypeRecord* target = lhs->next;
  TypeRecord* source = TypeIsReference(rhs) ? rhs->next : rhs;
  if (target == NULL || source == NULL || !TypeIsStructOrUnion(target) ||
      !TypeIsStructOrUnion(source) || TypeIsConst(target) ||
      (source->info.struct_info != target->info.struct_info &&
       !TypeEqualIgnoringQualifiers(source, target))) {
    return false;
  }

  *handled = true;
  bool use_move =
      (!TypeIsReference(rhs) || rhs->declarator == kDeclRValueReference) &&
      !TypeIsConst(source);
  TypeTraitSpecialMember member = TypeTraitFindSpecialMember(
      target->info.struct_info, use_move ? kCXXSpecialMemberMoveAssignment
                                         : kCXXSpecialMemberCopyAssignment);
  if (!member.found && use_move) {
    member = TypeTraitFindSpecialMember(target->info.struct_info,
                                        kCXXSpecialMemberCopyAssignment);
  }
  if (!member.found || !member.is_public || member.is_deleted ||
      CXXTypeSpecialMemberIsDeleted(
          target, use_move ? kCXXSpecialMemberMoveAssignment
                           : kCXXSpecialMemberCopyAssignment)) {
    return false;
  }
  return !check_nothrow || member.is_noexcept;
}

static bool TypeTraitIsConvertibleMaterialized(Syntax* syntax, TypeRecord* from,
                                               TypeRecord* to);

static bool TypeTraitIsConstructible(Syntax* syntax, Vector* type_args,
                                     bool check_nothrow) {
  if (type_args == NULL || type_args->length == 0) {
    return false;
  }
  TypeRecord* target =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  if (target == NULL || TypeIsVoidLike(target) || TypeIsAbstractArray(target) ||
      TypeIsFunction(target)) {
    return false;
  }
  Vector arg_types;
  VectorInit(&arg_types);
  for (size_t i = 1; i < type_args->length; i++) {
    VectorAppend(&arg_types, type_args->value.p[i]);
  }

  // nullptr_t is a scalar, but its direct-initialization rules are narrower
  // than the permissive explicit-cast path used by the synthetic expression
  // below.  In particular, a pointer cannot construct nullptr_t; only another
  // nullptr_t value (or value-initialization with no argument) can do so.
  if (TypeIsNullPointer(target)) {
    bool constructible = arg_types.length == 0;
    if (arg_types.length == 1) {
      TypeRecord* source = (TypeRecord*)arg_types.value.p[0];
      if (TypeIsReference(source)) {
        source = source->next;
      }
      constructible = TypeIsNullPointer(source);
    }
    VectorDestruct(&arg_types);
    return constructible;
  }

  // A scalar direct-initialized from one argument takes only the implicit
  // conversions ([dcl.init]).  The functional-cast synthesis below is a C-style
  // cast, which also accepts a pointer-to-integer reinterpretation that
  // `int(p)` rejects, so `is_constructible<int, const char(&)[7]>` would be
  // true.  `std::optional<int>` then becomes a candidate for a string literal.
  // A class argument is excluded: direct-initialization may also use an
  // explicit conversion function of that class.
  if (arg_types.length == 1 &&
      (TypeIsIntegral(target) || TypeIsFloatingPoint(target) ||
       TypeIsBool(target) || TypeIsPointer(target))) {
    TypeRecord* source = (TypeRecord*)arg_types.value.p[0];
    TypeRecord* source_object =
        TypeIsReference(source) ? source->next : source;
    if (source_object != NULL && !TypeIsStructOrUnion(source_object)) {
      bool constructible =
          TypeTraitIsConvertibleMaterialized(syntax, source, target);
      VectorDestruct(&arg_types);
      return constructible;
    }
  }

  bool result = false;
  bool handled_special_member = false;
  if (arg_types.length == 0 && TypeIsStructOrUnion(target) &&
      target->info.struct_info != NULL &&
      target->info.struct_info->is_union) {
    TypeTraitSpecialMember constructor = TypeTraitFindSpecialMember(
        target->info.struct_info, kCXXSpecialMemberDefaultConstructor);
    result = constructor.found && constructor.is_public &&
             !CXXTypeSpecialMemberIsDeleted(
                 target, kCXXSpecialMemberDefaultConstructor) &&
             (!check_nothrow || constructor.is_noexcept);
    VectorDestruct(&arg_types);
    return result;
  }
  result = TypeTraitSameClassSpecialMemberConstruction(
      target, &arg_types, check_nothrow, &handled_special_member);
  if (handled_special_member) {
    VectorDestruct(&arg_types);
    return result;
  }
  if (TypeIsReference(target)) {
    result = TypeIsReferenceConstructibleFrom(syntax, target, &arg_types);
    VectorDestruct(&arg_types);
    return result;
  }

  ASTNode* callee = NewSyntheticTypeCallee(syntax, target);
  Vector* actuals = NewVector();
  for (size_t i = 0; i < arg_types.length; i++) {
    ASTNode* arg = TypeTraitSyntheticExpressionFromType(
        syntax, (TypeRecord*)arg_types.value.p[i]);
    if (arg == NULL) {
      VectorDestruct(&arg_types);
      VectorDelete(actuals);
      ASTNodeDelete(callee);
      return false;
    }
    VectorAppend(actuals, arg);
  }
  VectorDestruct(&arg_types);

  ASTNode* call = NewVectorASTNode(AST_OP(call), NULL, kTypeTraitLocation,
                                   callee, actuals);
  SyntaxOpenScope(&compiler->syntax);
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  ASTNode* analyzed = AnalyzeExpression(call);
  result = analyzed != NULL && !DiagnosticErrorTrapped();
  if (result && check_nothrow) {
    // is_nothrow_constructible is `noexcept(T(args...))`: nothrow iff no
    // potentially-evaluated call in the whole construction expression can
    // throw.  Class construction analyzes to a comma expression wrapping the
    // constructor call (and any argument/subobject initialization), not a bare
    // call node, so scan the analyzed expression rather than special-casing a
    // top-level call.
    result = !ExpressionPotentiallyThrows(analyzed);
  }
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  SyntaxCloseScope(&compiler->syntax);
  ASTNodeDelete(analyzed);
  return result;
}

static TypeRecord* TypeTraitPointerBase(TypeRecord* type) {
  while (type != NULL && TypeIsPointer(type)) {
    type = type->next;
  }
  return type;
}

static bool TypeTraitIsConvertibleMaterialized(Syntax* syntax, TypeRecord* from,
                                               TypeRecord* to) {
  if (from == NULL || to == NULL) {
    return false;
  }
  if (TypeIsVoidLike(from) || TypeIsVoidLike(to)) {
    return TypeEqualIgnoringQualifiers(from, to);
  }
  if (TypeIsAbstractArray(from) || TypeIsAbstractArray(to) ||
      TypeIsFunction(from) || TypeIsFunction(to)) {
    return false;
  }
  if (TypeIsPointer(from) && TypeIsPointer(to)) {
    TypeRecord* from_base = TypeTraitPointerBase(from);
    TypeRecord* to_base = TypeTraitPointerBase(to);
    if (from_base != NULL && to_base != NULL &&
        TypeIsStructOrUnion(from_base) && TypeIsStructOrUnion(to_base) &&
        from_base->info.struct_info != NULL &&
        to_base->info.struct_info != NULL &&
        !TypeEqualIgnoringQualifiers(from_base, to_base) &&
        StructCountPublicDerivationPaths(from_base->info.struct_info,
                                         to_base->info.struct_info) != 1) {
      return false;
    }
  }
  ASTNode* value = TypeTraitSyntheticExpressionFromType(syntax, from);
  return value != NULL && TryConvertImplicit(value, to);
}

static bool TypeTraitIsConvertible(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  TypeRecord* from =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* to =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[1]);
  bool ok = TypeTraitIsConvertibleMaterialized(syntax, from, to);
  TypeRecordDelete(from);
  TypeRecordDelete(to);
  return ok;
}

static bool TypeTraitIsAssignable(Syntax* syntax, Vector* type_args,
                                  bool check_nothrow) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  TypeRecord* lhs =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* rhs =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[1]);
  if (lhs == NULL || rhs == NULL || TypeIsVoidLike(lhs) || TypeIsConst(lhs) ||
      TypeIsFunction(lhs) || TypeIsArray(lhs)) {
    return false;
  }
  bool handled_special_member = false;
  bool special_member_result = TypeTraitSameClassSpecialMemberAssignment(
      lhs, rhs, check_nothrow, &handled_special_member);
  if (handled_special_member) {
    return special_member_result;
  }
  ASTNode* left = TypeTraitSyntheticExpressionFromType(syntax, lhs);
  ASTNode* right = TypeTraitSyntheticExpressionFromType(syntax, rhs);
  if (left == NULL || right == NULL) {
    ASTNodeDelete(left);
    ASTNodeDelete(right);
    return false;
  }
  ASTNode* assign =
      NewBinaryASTNode(AST_OP(assign), NULL, kTypeTraitLocation, left, right);
  bool ok = TryAnalyzeExpression(assign);
  if (ok && check_nothrow && TypeIsStructOrUnion(lhs) &&
      lhs->info.struct_info != NULL) {
    StructMember* assign_op =
        FindStructMemberByName(lhs->info.struct_info, "operator=");
    if (assign_op != NULL && assign_op->symbol != NULL &&
        assign_op->symbol->type != NULL &&
        TypeIsFunction(assign_op->symbol->type) &&
        !assign_op->symbol->type->info.function.is_noexcept) {
      return false;
    }
  }
  return ok;
}

static StructMember* TypeTraitFindDestructor(Struct* str) {
  if (str == NULL || str->tag_name == NULL) {
    return NULL;
  }
  String destructor_name;
  StringInit(&destructor_name, "~");
  StringAppendString(&destructor_name, str->tag_name);
  StructMember* dtor = FindStructMember(str, &destructor_name);
  StringDestruct(&destructor_name);
  return dtor;
}

static bool TypeTraitIsDestructible(Syntax* syntax, Vector* type_args,
                                    bool check_nothrow) {
  if (type_args == NULL || type_args->length != 1) {
    return false;
  }
  TypeRecord* target =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  if (target == NULL || TypeIsVoidLike(target) || TypeIsFunction(target) ||
      TypeIsReference(target) || TypeIsAbstractArray(target)) {
    return false;
  }
  if (TypeIsArray(target)) {
    Vector element_args;
    VectorInit(&element_args);
    VectorAppend(&element_args, target->next);
    bool element_ok =
        TypeTraitIsDestructible(syntax, &element_args, check_nothrow);
    VectorDestruct(&element_args);
    return element_ok;
  }
  if (!TypeIsStructOrUnion(target)) {
    return true;
  }
  Struct* str = target->info.struct_info;
  if (str == NULL || str->tag_name == NULL) {
    return false;
  }
  if (CXXTypeSpecialMemberIsDeleted(
          target, kCXXSpecialMemberDestructor)) {
    return false;
  }
  StructMember* dtor = TypeTraitFindDestructor(str);
  if (dtor != NULL && dtor->symbol != NULL &&
      dtor->symbol->type != NULL &&
      dtor->symbol->type->info.function.is_deleted) {
    return false;
  }
  if (check_nothrow && dtor != NULL && dtor->symbol != NULL &&
      dtor->symbol->type != NULL &&
      TypeIsFunction(dtor->symbol->type)) {
    if (dtor->symbol->type->info.function.is_deleted) {
      return false;
    }
    if (!dtor->symbol->type->info.function.is_noexcept &&
        !dtor->symbol->type->info.function.is_implicitly_declared) {
      return false;
    }
  }
  return true;
}

static bool TypeTraitIsBaseOf(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  TypeRecord* base =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* derived =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[1]);
  if (base == NULL || derived == NULL) {
    return false;
  }
  if (!TypeIsStructOrUnion(base) || !TypeIsStructOrUnion(derived) ||
      base->info.struct_info == NULL || derived->info.struct_info == NULL) {
    return false;
  }
  if (TypeEqualIgnoringQualifiers(base, derived)) {
    return base->size > 0 && derived->size > 0;
  }
  if (base->size == 0) {
    return false;
  }
  return StructIsDerivedFrom(derived->info.struct_info, base->info.struct_info,
                             /*public_only=*/false);
}

static TypeRecord* TypeTraitReferenceType(TypeRecord* type, bool rvalue) {
  TypeRecord* ref = NewReferenceTypeRecord(kQualPlain, rvalue);
  TypeRecordChain(ref, TypeRecordCopy(type));
  ref->type = type->type;
  TypeRecordCalculateSize(ref);
  return ref;
}

static bool TypeTraitStdSwapWorks(Syntax* syntax, TypeRecord* left_type,
                                  TypeRecord* right_type) {
  TypeRecord* left_lref = TypeTraitReferenceType(left_type, false);
  TypeRecord* right_lref = TypeTraitReferenceType(right_type, false);
  TypeRecord* left_rref = TypeTraitReferenceType(left_type, true);
  TypeRecord* right_rref = TypeTraitReferenceType(right_type, true);

  Vector left_ctor_args;
  Vector right_ctor_args;
  Vector left_assign_args;
  Vector right_assign_args;
  VectorInit(&left_ctor_args);
  VectorInit(&right_ctor_args);
  VectorInit(&left_assign_args);
  VectorInit(&right_assign_args);
  VectorAppend(&left_ctor_args, left_type);
  VectorAppend(&left_ctor_args, left_rref);
  VectorAppend(&right_ctor_args, right_type);
  VectorAppend(&right_ctor_args, right_rref);
  VectorAppend(&left_assign_args, left_lref);
  VectorAppend(&left_assign_args, left_rref);
  VectorAppend(&right_assign_args, right_lref);
  VectorAppend(&right_assign_args, right_rref);

  bool move_constructible =
      TypeTraitIsConstructible(syntax, &left_ctor_args, false) &&
      TypeTraitIsConstructible(syntax, &right_ctor_args, false);
  bool move_assignable =
      TypeTraitIsAssignable(syntax, &left_assign_args, false) &&
      TypeTraitIsAssignable(syntax, &right_assign_args, false);

  TypeRecordDelete(left_lref);
  TypeRecordDelete(right_lref);
  TypeRecordDelete(left_rref);
  TypeRecordDelete(right_rref);
  VectorDestruct(&left_ctor_args);
  VectorDestruct(&right_ctor_args);
  VectorDestruct(&left_assign_args);
  VectorDestruct(&right_assign_args);
  return move_constructible && move_assignable;
}

static bool TypeTraitFindSwap(Syntax* syntax, TypeRecord* left_type,
                              TypeRecord* right_type) {
  left_type = MaterializeTraitType(syntax, left_type);
  right_type = MaterializeTraitType(syntax, right_type);
  if (left_type == NULL || right_type == NULL) {
    return false;
  }
  ASTNode* left = NewSyntheticLvalue(syntax, left_type);
  ASTNode* right = NewSyntheticLvalue(syntax, right_type);
  if (left == NULL || right == NULL) {
    ASTNodeDelete(left);
    ASTNodeDelete(right);
    return false;
  }
  String swap_name;
  StringInit(&swap_name, "swap");
  Symbol* swap_symbol = SyntaxFindSymbol(syntax, &swap_name);
  StringDestruct(&swap_name);
  if (swap_symbol != NULL) {
    Vector* actuals = NewVector();
    VectorAppend(actuals, left);
    VectorAppend(actuals, right);
    ASTNode* callee = NewIdentifierASTNode(swap_symbol, kTypeTraitLocation);
    ASTNode* call = NewVectorASTNode(AST_OP(call), NULL, kTypeTraitLocation,
                                     callee, actuals);
    if (TryAnalyzeExpression(call)) {
      return true;
    }
  }
  ASTNodeDelete(left);
  ASTNodeDelete(right);
  return TypeTraitStdSwapWorks(syntax, left_type, right_type);
}

static bool TypeTraitIsSwappable(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length != 1) {
    return false;
  }
  TypeRecord* type = (TypeRecord*)type_args->value.p[0];
  return TypeTraitFindSwap(syntax, type, type);
}

static bool TypeTraitIsSwappableWith(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  return TypeTraitFindSwap(syntax, (TypeRecord*)type_args->value.p[0],
                           (TypeRecord*)type_args->value.p[1]);
}

static bool TypeTraitIsMemberFunctionPointer(TypeRecord* type);
static bool TypeTraitIsMemberPointer(TypeRecord* type);
static bool TypeTraitMemberPointerInvoke(Syntax* syntax, Vector* type_args,
                                         bool check_nothrow,
                                         TypeRecord** result_out);

static COMPILER_UNUSED size_t TypeTraitCallableFormalArgCount(
    Syntax* syntax, TypeRecord* callable) {
  callable = MaterializeTraitType(syntax, callable);
  if (callable == NULL) {
    return (size_t)-1;
  }
  TypeRecord* fn = NULL;
  bool implicit_object_param = false;
  TypeRecord* canonical = callable;
  while (canonical != NULL &&
         (TypeIsReference(canonical) || TypeIsPointer(canonical))) {
    canonical = canonical->next;
  }
  if (canonical != NULL && TypeIsStructOrUnion(canonical) &&
      canonical->info.struct_info != NULL) {
    StructMember* call_op =
        FindStructMemberByName(canonical->info.struct_info, "operator()");
    if (call_op != NULL && call_op->symbol != NULL &&
        call_op->symbol->type != NULL) {
      fn = call_op->symbol->type;
      implicit_object_param =
          call_op->is_member_function && !call_op->is_static;
    }
  } else {
    fn = callable;
    while (fn != NULL && !TypeIsFunction(fn)) {
      fn = fn->next;
    }
  }
  if (fn == NULL) {
    return (size_t)-1;
  }
  while (fn != NULL && !TypeIsFunction(fn)) {
    fn = fn->next;
  }
  if (fn == NULL) {
    return (size_t)-1;
  }
  size_t formal_count = fn->info.function.prototype.length;
  if (implicit_object_param && formal_count > 0) {
    formal_count -= 1;
  }
  return formal_count;
}

static COMPILER_UNUSED ASTNode* TypeTraitSynthesizeFunctorInvoke(
    Syntax* syntax, TypeRecord* callable, Vector* type_args) {
  if (callable == NULL || type_args == NULL || type_args->length < 2) {
    return NULL;
  }
  TypeRecord* canonical = callable;
  while (canonical != NULL &&
         (TypeIsReference(canonical) || TypeIsPointer(canonical))) {
    canonical = canonical->next;
  }
  if (canonical == NULL || !TypeIsStructOrUnion(canonical) ||
      canonical->info.struct_info == NULL) {
    return NULL;
  }
  StructMember* member =
      FindStructMemberByName(canonical->info.struct_info, "operator()");
  if (member == NULL || !member->is_member_function) {
    return NULL;
  }
  ASTNode* receiver = NewSyntheticLvalue(syntax, callable);
  if (receiver == NULL) {
    return NULL;
  }
  ASTNode* member_access =
      NewBinaryASTNode(AST_OP(dot), NULL, kTypeTraitLocation, receiver,
                       NewStructMemberASTNode(member, kTypeTraitLocation));
  Vector* actuals = NewVector();
  for (size_t i = 1; i < type_args->length; i++) {
    ASTNode* arg =
        NewSyntheticValue(syntax, (TypeRecord*)type_args->value.p[i]);
    if (arg == NULL) {
      ASTNodeDelete(member_access);
      VectorDelete(actuals);
      return NULL;
    }
    VectorAppend(actuals, arg);
  }
  return NewVectorASTNode(AST_OP(call), NULL, kTypeTraitLocation, member_access,
                          actuals);
}

static bool TypeTraitIsInvocable(Syntax* syntax, Vector* type_args,
                                 bool check_nothrow) {
  if (type_args == NULL || type_args->length == 0) {
    return false;
  }
  TypeRecord* callable =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  if (callable == NULL) {
    return false;
  }
  callable = TypeRecordCopy(callable);
  if (callable == NULL) {
    return false;
  }
  // A class object is invocable only through operator().  Reject an ordinary
  // class before building the synthetic call; otherwise the generic call
  // analyzer can reinterpret the invented class-typed callee as a functional
  // construction and make `is_invocable<string>` spuriously true.
  if (TypeTraitCallableFormalArgCount(syntax, callable) == (size_t)-1 &&
      !TypeTraitIsMemberPointer(callable)) {
    TypeRecordDelete(callable);
    return false;
  }
  if (TypeTraitIsMemberPointer(callable) && type_args->length >= 2) {
    bool ok =
        TypeTraitMemberPointerInvoke(syntax, type_args, check_nothrow, NULL);
    TypeRecordDelete(callable);
    return ok;
  }
  ASTNode* call = NULL;
  {
    ASTNode* callee =
        TypeTraitSyntheticExpressionFromType(syntax, callable);
    Vector* actuals = NewVector();
    for (size_t i = 1; i < type_args->length; i++) {
      ASTNode* arg = TypeTraitSyntheticExpressionFromType(
          syntax, (TypeRecord*)type_args->value.p[i]);
      if (arg == NULL) {
        ASTNodeDelete(callee);
        VectorDelete(actuals);
        TypeRecordDelete(callable);
        return false;
      }
      VectorAppend(actuals, arg);
    }
    call = NewVectorASTNode(AST_OP(call), NULL, kTypeTraitLocation, callee,
                            actuals);
  }
  if (call == NULL) {
    TypeRecordDelete(callable);
    return false;
  }
  SyntaxOpenScope(&compiler->syntax);
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  compiler->speculative_template_instantiation_depth++;
  ASTNode* analyzed = AnalyzeExpression(call);
  compiler->speculative_template_instantiation_depth--;
  bool ok = analyzed != NULL && !DiagnosticErrorTrapped();
  if (ok && check_nothrow && analyzed != NULL && analyzed->op == AST_OP(call)) {
    VectorASTNode* call_node = (VectorASTNode*)analyzed;
    TypeRecord* callee_type =
        call_node->left != NULL ? call_node->left->type : NULL;
    while (callee_type != NULL && !TypeIsFunction(callee_type)) {
      callee_type = callee_type->next;
    }
    if (callee_type != NULL && TypeIsFunction(callee_type) &&
        !callee_type->info.function.is_noexcept) {
      ok = false;
    }
  }
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  SyntaxCloseScope(&compiler->syntax);
  if (analyzed != NULL) {
    ASTNodeDelete(analyzed);
  }
  TypeRecordDelete(callable);
  return ok;
}

static bool TypeTraitIsEnum(TypeRecord* type) {
  return type != NULL && TypeIsPrimitive(type) &&
         (type->type & kTypeEnum) != 0;
}

static bool TypeTraitIsUnion(TypeRecord* type) {
  return type != NULL && TypeIsStructOrUnion(type) &&
         (type->type & kTypeUnion) != 0;
}

static bool TypeTraitIsClass(TypeRecord* type) {
  return type != NULL && TypeIsStructOrUnion(type) &&
         (type->type & kTypeUnion) == 0 && type->info.struct_info != NULL;
}

static bool TypeTraitMemberFunctionIsVirtual(StructMember* member) {
  if (member == NULL || !member->is_member_function || member->symbol == NULL ||
      member->symbol->type == NULL) {
    return false;
  }
  TypeRecord* fn = member->symbol->type;
  while (fn != NULL && !TypeIsFunction(fn)) {
    fn = fn->next;
  }
  return fn != NULL && fn->info.function.is_virtual;
}

static bool TypeTraitIsPolymorphic(TypeRecord* type) {
  if (!TypeTraitIsClass(type)) {
    return false;
  }
  Struct* str = type->info.struct_info;
  if (str->vptr_member != NULL || str->vtable_symbol != NULL ||
      str->virtual_members.length > 0) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = (StructMember*)str->members.value.p[i];
    for (StructMember* cur = member; cur != NULL; cur = cur->overload_next) {
      if (TypeTraitMemberFunctionIsVirtual(cur)) {
        return true;
      }
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = (CXXBaseSpecifier*)str->bases.value.p[i];
    if (base != NULL && TypeTraitIsPolymorphic(base->type)) {
      return true;
    }
  }
  return false;
}

static bool TypeTraitIsEmpty(TypeRecord* type) {
  return TypeTraitIsClass(type) && !TypeTraitIsPolymorphic(type) &&
         TypeIsEmptyClass(type);
}

static bool TypeTraitIsFinal(TypeRecord* type) {
  return TypeTraitIsClass(type) && type->info.struct_info->is_final;
}

static bool TypeTraitStructHasNonStaticDataMembers(Struct* str) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member != NULL && !member->is_static && !member->is_member_function &&
        !StructMemberIsNestedType(member)) {
      return true;
    }
  }
  return false;
}

static bool TypeTraitIsStandardLayout(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    return TypeTraitIsStandardLayout(type->next);
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return true;
  }
  Struct* str = type->info.struct_info;
  if (str->vptr_member != NULL || str->virtual_members.length > 0 ||
      str->virtual_bases.length > 0) {
    return false;
  }
  bool seen_data_member = false;
  CXXAccess member_access = kAccessPublic;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->is_static || member->is_member_function ||
        StructMemberIsNestedType(member)) {
      continue;
    }
    if (member->symbol == NULL || member->symbol->type == NULL) {
      return false;
    }
    if (!TypeTraitIsStandardLayout(member->symbol->type)) {
      return false;
    }
    if (!seen_data_member) {
      member_access = member->access;
      seen_data_member = true;
    } else if (member->access != member_access) {
      return false;
    }
  }
  size_t bases_with_members = 0;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      return false;
    }
    if (base->is_virtual) {
      return false;
    }
    if (!TypeTraitIsStandardLayout(base->type)) {
      return false;
    }
    if (TypeTraitStructHasNonStaticDataMembers(base->type->info.struct_info)) {
      bases_with_members++;
    }
  }
  return bases_with_members <= 1;
}

static TypeRecord* TypeTraitStripQualifiers(TypeRecord* type) {
  type = TypeRecordCopy(type);
  while (type != NULL && (GetQualifiers(type) & kQualConst) != 0) {
    SetQualifiers(type, GetQualifiers(type) & ~kQualConst);
  }
  while (type != NULL && (GetQualifiers(type) & kQualVolatile) != 0) {
    SetQualifiers(type, GetQualifiers(type) & ~kQualVolatile);
  }
  return type;
}

static bool TypeTraitHasMemberPointerDeclarator(TypeRecord* type) {
  for (TypeRecord* cur = type; cur != NULL; cur = cur->next) {
    if (cur->declarator == kDeclMemberPointer) {
      return true;
    }
  }
  return false;
}

static TypeRecord* TypeTraitMemberPointerPointee(TypeRecord* type,
                                                 Struct** class_info) {
  type = TypeTraitStripQualifiers(type);
  if (type == NULL) {
    return NULL;
  }
  for (TypeRecord* cur = type; cur != NULL; cur = cur->next) {
    if (cur->declarator == kDeclMemberPointer) {
      if (class_info != NULL) {
        *class_info = cur->info.struct_info;
      }
      TypeRecord* pointee =
          cur->next != NULL ? TypeRecordCopy(cur->next) : NULL;
      TypeRecordDelete(type);
      return pointee;
    }
  }
  TypeRecordDelete(type);
  return NULL;
}

static bool TypeTraitIsMemberPointer(TypeRecord* type) {
  type = TypeTraitStripQualifiers(type);
  bool result = TypeTraitHasMemberPointerDeclarator(type);
  TypeRecordDelete(type);
  return result;
}

static bool TypeTraitIsMemberFunctionPointer(TypeRecord* type) {
  TypeRecord* pointee = TypeTraitMemberPointerPointee(type, NULL);
  bool result = pointee != NULL && TypeIsFunction(pointee);
  TypeRecordDelete(pointee);
  return result;
}

static bool TypeTraitIsMemberObjectPointer(TypeRecord* type) {
  return TypeTraitIsMemberPointer(type) &&
         !TypeTraitIsMemberFunctionPointer(type);
}

static COMPILER_UNUSED bool TypeTraitObjectCompatibleWithClass(
    Syntax* syntax, TypeRecord* object, Struct* class_info) {
  object = MaterializeTraitType(syntax, object);
  if (object == NULL || class_info == NULL) {
    return false;
  }
  while (object != NULL && TypeIsReference(object)) {
    object = object->next;
  }
  if (TypeIsPointer(object)) {
    object = object->next;
  }
  return object != NULL && TypeIsStructOrUnion(object) &&
         object->info.struct_info == class_info;
}

static bool TypeTraitMemberPointerUsesDirectObject(Syntax* syntax,
                                                   Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  TypeRecord* member_pointer =
      MaterializeTraitType(syntax, type_args->value.p[0]);
  Struct* owner = NULL;
  TypeRecord* pointee =
      TypeTraitMemberPointerPointee(member_pointer, &owner);
  TypeRecordDelete(pointee);
  if (owner == NULL) {
    return false;
  }
  TypeRecord* object =
      MaterializeTraitType(syntax, type_args->value.p[1]);
  while (object != NULL && TypeIsReference(object)) {
    object = object->next;
  }
  if (object == NULL || !TypeIsStructOrUnion(object) ||
      object->info.struct_info == NULL) {
    return false;
  }
  if (object->info.struct_info == owner) {
    return true;
  }
  if (owner->tag_symbol == NULL || owner->tag_symbol->type == NULL) {
    return false;
  }
  CXXBaseAdjustment adjustment;
  return TypeBaseAdjustment(object, owner->tag_symbol->type,
                            /*public_only=*/true, &adjustment);
}

static bool TypeTraitObjectCanAccessMemberClass(TypeRecord* object,
                                                Struct* owner) {
  if (object == NULL || owner == NULL || !TypeIsStructOrUnion(object) ||
      object->info.struct_info == NULL) {
    return false;
  }
  if (object->info.struct_info == owner) {
    return true;
  }
  if (owner->tag_symbol == NULL || owner->tag_symbol->type == NULL) {
    return false;
  }
  CXXBaseAdjustment adjustment;
  return TypeBaseAdjustment(object, owner->tag_symbol->type,
                            /*public_only=*/true, &adjustment);
}

// Models INVOKE(pm, t1, ...tN) for a pointer to member, per [func.require].
// The real `.*` analysis path requires a *constant* member pointer whose target
// member (and thus its offset/prototype) is statically known, but a type trait
// only has the member-pointer *type*.  We therefore reason structurally about
// the types instead of synthesizing a real member-access expression.  On
// success returns true; when `result_out` is non-NULL an owned result type is
// stored there.  For member functions, `check_nothrow` additionally requires
// the pointed-to function to be non-throwing.
static bool TypeTraitMemberPointerInvoke(Syntax* syntax, Vector* type_args,
                                         bool check_nothrow,
                                         TypeRecord** result_out) {
  if (result_out != NULL) {
    *result_out = NULL;
  }
  if (type_args == NULL || type_args->length < 2) {
    return false;
  }
  TypeRecord* callable =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  Struct* class_info = NULL;
  TypeRecord* pointee = TypeTraitMemberPointerPointee(callable, &class_info);
  if (pointee == NULL || class_info == NULL) {
    TypeRecordDelete(pointee);
    return false;
  }

  // Classify the object argument according to INVOKE: reference_wrapper uses
  // get(), an object of the member's class (or a derived class) uses .*, and
  // every other type uses *t1 before applying .*.
  TypeRecord* object_type =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[1]);
  TypeRecord* obj = object_type;
  bool object_is_lvalue = false;
  while (obj != NULL && TypeIsReference(obj)) {
    object_is_lvalue =
        object_is_lvalue || obj->declarator == kDeclReference;
    obj = obj->next;
  }
  if (obj != NULL && TypeIsStructOrUnion(obj) &&
      obj->template_arguments != NULL &&
      obj->template_arguments->length == 1) {
    Symbol* origin = obj->template_origin;
    if (origin == NULL && obj->info.struct_info != NULL &&
        obj->info.struct_info->tag_symbol != NULL &&
        obj->info.struct_info->tag_symbol->type != NULL) {
      origin = obj->info.struct_info->tag_symbol->type->template_origin;
    }
    if (origin != NULL &&
        strcmp(origin->name.value, "reference_wrapper") == 0) {
      TemplateArgument* wrapped = obj->template_arguments->value.p[0];
      if (wrapped != NULL && wrapped->kind == kTemplateParameterType) {
        obj = wrapped->type;
        while (obj != NULL && TypeIsReference(obj)) {
          obj = obj->next;
        }
        object_is_lvalue = true;
      }
    }
  }
  bool object_ok = TypeTraitObjectCanAccessMemberClass(obj, class_info);
  TypeRecord* dereferenced_type = NULL;
  if (!object_ok) {
    ASTNode* operand = NewSyntheticValue(syntax, object_type);
    ASTNode* dereference =
        operand != NULL
            ? NewUnaryASTNode(AST_OP(contents), NULL, kTypeTraitLocation,
                              operand)
            : NULL;
    SyntaxOpenScope(syntax);
    bool saved_trap = DiagnosticErrorTrapBegin();
    DiagnosticSuppressBegin();
    ASTNode* analyzed =
        dereference != NULL ? AnalyzeExpression(dereference) : NULL;
    bool dereference_ok = analyzed != NULL && !DiagnosticErrorTrapped();
    DiagnosticSuppressEnd();
    DiagnosticErrorTrapEnd(saved_trap);
    SyntaxCloseScope(syntax);
    if (dereference_ok && analyzed->type != NULL) {
      dereferenced_type = TypeRecordCopy(analyzed->type);
      object_is_lvalue = analyzed->value_category == kValueCategoryLvalue;
      obj = dereferenced_type;
      while (obj != NULL && TypeIsReference(obj)) {
        object_is_lvalue =
            object_is_lvalue || obj->declarator == kDeclReference;
        obj = obj->next;
      }
      object_ok = TypeTraitObjectCanAccessMemberClass(obj, class_info);
    }
    ASTNodeDelete(analyzed);
  }
  if (!object_ok) {
    TypeRecordDelete(dereferenced_type);
    TypeRecordDelete(pointee);
    return false;
  }

  if (!TypeIsFunction(pointee)) {
    // Pointer to data member: INVOKE(pm, t1) == t1.*pm, well-formed only with
    // the single object argument.  The result is a reference to the member
    // whose value category follows the object's.
    if (type_args->length != 2) {
      TypeRecordDelete(pointee);
      return false;
    }
    if (result_out != NULL) {
      TypeRecord* ref = NewTypeRecord(kTypeImplicit, kQualPlain);
      ref->declarator = object_is_lvalue ? kDeclReference
                                         : kDeclRValueReference;
      TypeRecordChain(ref, TypeRecordCopy(pointee));
      if (obj != NULL) {
        SetQualifiers(ref->next,
                      GetQualifiers(ref->next) |
                          (GetQualifiers(obj) & (kQualConst | kQualVolatile)));
      }
      *result_out = ref;
    }
    TypeRecordDelete(dereferenced_type);
    TypeRecordDelete(pointee);
    return true;
  }

  // Pointer to member function: the remaining call arguments (t2..tN) must be
  // implicitly convertible to the (this-stripped) parameter types.
  FunctionInfo* info = &pointee->info.function;
  if ((!info->is_const_member && obj != NULL && TypeIsConst(obj)) ||
      (!info->is_volatile_member && obj != NULL && TypeIsVolatile(obj)) ||
      (info->ref_qualifier == kCXXRefQualifierLValue &&
       !object_is_lvalue) ||
      (info->ref_qualifier == kCXXRefQualifierRValue &&
       object_is_lvalue)) {
    TypeRecordDelete(dereferenced_type);
    TypeRecordDelete(pointee);
    return false;
  }
  size_t formal_count = info->prototype.length;
  size_t call_args = type_args->length - 2;
  if (call_args != formal_count &&
      !(info->varargs && call_args >= formal_count)) {
    TypeRecordDelete(dereferenced_type);
    TypeRecordDelete(pointee);
    return false;
  }
  bool args_ok = true;
  for (size_t i = 0; i < formal_count && args_ok; i++) {
    Symbol* param = (Symbol*)info->prototype.value.p[i];
    TypeRecord* param_type = param != NULL ? param->type : NULL;
    ASTNode* arg =
        NewSyntheticValue(syntax, (TypeRecord*)type_args->value.p[i + 2]);
    if (param_type == NULL || arg == NULL ||
        !TryConvertImplicit(arg, param_type)) {
      args_ok = false;
    }
    ASTNodeDelete(arg);
  }
  if (!args_ok || (check_nothrow && !info->is_noexcept)) {
    TypeRecordDelete(dereferenced_type);
    TypeRecordDelete(pointee);
    return false;
  }
  if (result_out != NULL) {
    *result_out = pointee->next != NULL
                      ? TypeRecordCopy(pointee->next)
                      : NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  }
  TypeRecordDelete(dereferenced_type);
  TypeRecordDelete(pointee);
  return true;
}

bool CXXTypeTraitEvaluateBool(Syntax* syntax, CXXTypeTraitKind kind,
                              Vector* type_args) {
  SyntaxOpenScope(syntax);
  bool result = false;
  switch (kind) {
    case kCXXTypeTraitIsConstructible:
      result = TypeTraitIsConstructible(syntax, type_args, false);
      break;
    case kCXXTypeTraitIsNothrowConstructible:
      result = TypeTraitIsConstructible(syntax, type_args, true);
      break;
    case kCXXTypeTraitIsConvertible:
      result = TypeTraitIsConvertible(syntax, type_args);
      break;
    case kCXXTypeTraitIsAssignable:
      result = TypeTraitIsAssignable(syntax, type_args, false);
      break;
    case kCXXTypeTraitIsNothrowAssignable:
      result = TypeTraitIsAssignable(syntax, type_args, true);
      break;
    case kCXXTypeTraitIsDestructible:
      result = TypeTraitIsDestructible(syntax, type_args, false);
      break;
    case kCXXTypeTraitIsNothrowDestructible:
      result = TypeTraitIsDestructible(syntax, type_args, true);
      break;
    case kCXXTypeTraitIsTriviallyAssignable:
      result = CXXTypeTraitIsTriviallyAssignable(syntax, type_args);
      break;
    case kCXXTypeTraitIsTriviallyConstructible:
      result = CXXTypeTraitIsTriviallyConstructible(syntax, type_args);
      break;
    case kCXXTypeTraitIsTriviallyCopyable:
      result = type_args != NULL && type_args->length == 1 &&
               CXXTypeIsTriviallyCopyable(
                   (TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsTriviallyDestructible:
      result = type_args != NULL && type_args->length == 1 &&
               CXXTypeTraitIsTriviallyDestructible(
                   syntax, (TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsBaseOf:
      result = TypeTraitIsBaseOf(syntax, type_args);
      break;
    case kCXXTypeTraitIsSwappable:
      result = TypeTraitIsSwappable(syntax, type_args);
      break;
    case kCXXTypeTraitIsSwappableWith:
      result = TypeTraitIsSwappableWith(syntax, type_args);
      break;
    case kCXXTypeTraitIsInvocable:
      result = TypeTraitIsInvocable(syntax, type_args, false);
      break;
    case kCXXTypeTraitIsInvocableR: {
      Vector rest;
      VectorInit(&rest);
      if (type_args != NULL) {
        for (size_t i = 1; i < type_args->length; i++) {
          VectorAppend(&rest, type_args->value.p[i]);
        }
      }
      result = type_args != NULL && type_args->length >= 2 &&
               CXXTypeTraitIsInvocableR(syntax,
                                        (TypeRecord*)type_args->value.p[0],
                                        &rest, false);
      VectorDestruct(&rest);
      break;
    }
    case kCXXTypeTraitIsNothrowInvocable:
      result = TypeTraitIsInvocable(syntax, type_args, true);
      break;
    case kCXXTypeTraitIsClass:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsClass((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsUnion:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsUnion((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsEnum:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsEnum((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsMemberPointer:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsMemberPointer((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsMemberObjectPointer:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsMemberObjectPointer(
                   (TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsMemberFunctionPointer:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsMemberFunctionPointer(
                   (TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitMemberPointerDirectObject:
      result = TypeTraitMemberPointerUsesDirectObject(syntax, type_args);
      break;
    case kCXXTypeTraitIsPolymorphic:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsPolymorphic((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsEmpty:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsEmpty((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsFinal:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsFinal((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsStandardLayout:
      result = type_args != NULL && type_args->length == 1 &&
               TypeTraitIsStandardLayout((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitIsImplicitLifetime:
      result = type_args != NULL && type_args->length == 1 &&
               CXXTypeIsImplicitLifetime((TypeRecord*)type_args->value.p[0]);
      break;
    case kCXXTypeTraitArrayNewNeedsCookie:
      if (type_args != NULL && type_args->length == 1) {
        TypeRecord* type = CXXTypeTraitMaterializeType(
            syntax, (TypeRecord*)type_args->value.p[0]);
        result = type != NULL && CXXArrayNewNeedsCookie(type);
        TypeRecordDelete(type);
      }
      break;
  }
  SyntaxCloseScope(syntax);
  return result;
}

static TypeRecord* CXXTypeTraitInvokeResultTypeImpl(Syntax* syntax,
                                                    Vector* type_args) {
  if (type_args == NULL || type_args->length == 0) {
    return NULL;
  }
  TypeRecord* callable =
      MaterializeTraitType(syntax, (TypeRecord*)type_args->value.p[0]);
  if (callable == NULL) {
    return NULL;
  }
  if (TypeTraitIsMemberPointer(callable) && type_args->length >= 2) {
    TypeRecord* member_result = NULL;
    TypeTraitMemberPointerInvoke(syntax, type_args, false, &member_result);
    return member_result;
  }
  ASTNode* call = NULL;
  {
    ASTNode* callee =
        TypeTraitSyntheticExpressionFromType(syntax, callable);
    Vector* actuals = NewVector();
    for (size_t i = 1; i < type_args->length; i++) {
      // An argument type `Ai` stands for an expression `declval<Ai>()`, whose
      // value category follows from the reference kind ([meta.trans.other]).
      // Modelling `Ai&&` as a prvalue instead would make it fail to bind to an
      // rvalue-reference parameter, and disagree with is_invocable.
      ASTNode* arg = TypeTraitSyntheticExpressionFromType(
          syntax, (TypeRecord*)type_args->value.p[i]);
      if (arg == NULL) {
        ASTNodeDelete(callee);
        VectorDelete(actuals);
        return NULL;
      }
      VectorAppend(actuals, arg);
    }
    call = NewVectorASTNode(AST_OP(call), NULL, kTypeTraitLocation, callee,
                            actuals);
  }
  if (call == NULL) {
    return NULL;
  }
  SyntaxOpenScope(&compiler->syntax);
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  compiler->speculative_template_instantiation_depth++;
  ASTNode* analyzed = AnalyzeExpression(call);
  compiler->speculative_template_instantiation_depth--;
  TypeRecord* result = NULL;
  if (analyzed != NULL && analyzed->type != NULL && !DiagnosticErrorTrapped()) {
    // [meta.trans.other]: the result is decltype(INVOKE(...)), so an lvalue
    // call yields `R&` and an xvalue `R&&`.
    result = TypeDeduceDecltypeAuto(analyzed);
  }
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  SyntaxCloseScope(&compiler->syntax);
  if (analyzed != NULL) {
    ASTNodeDelete(analyzed);
  }
  return result;
}

TypeRecord* CXXTypeTraitInvokeResultType(Syntax* syntax, Vector* type_args) {
  SyntaxOpenScope(syntax);
  TypeRecord* result = CXXTypeTraitInvokeResultTypeImpl(syntax, type_args);
  SyntaxCloseScope(syntax);
  return result;
}

static TypeRecord* TypeTraitPlainArithmeticType(TypeRecord* type) {
  TypeRecord* head = TypeRecordCopy(type);
  TypeRecord* plain = head;
  while (plain != NULL && (TypeIsReference(plain) || TypeIsArray(plain))) {
    plain = plain->next;
  }
  if (plain == NULL || !TypeIsPrimitive(plain) || TypeIsVoid(plain) ||
      TypeIsBool(plain)) {
    TypeRecordDelete(head);
    return NULL;
  }
  TypeRecord* result =
      NewTypeRecordWithSize(plain->type & ~kTypeUnknown, kQualPlain);
  TypeRecordDelete(head);
  return result;
}

static int TypeTraitArithmeticRank(TypeRecord* type) {
  for (int i = 0; type_ranks[i] != NULL; i++) {
    if (type_ranks[i](type)) {
      return i + 1;
    }
  }
  return -1;
}

static TypeRecord* TypeTraitArithmeticCommonType(TypeRecord* left,
                                                 TypeRecord* right) {
  TypeRecord* plain_left = TypeTraitPlainArithmeticType(left);
  TypeRecord* plain_right = TypeTraitPlainArithmeticType(right);
  if (plain_left == NULL || plain_right == NULL) {
    TypeRecordDelete(plain_left);
    TypeRecordDelete(plain_right);
    return NULL;
  }
  int left_rank = TypeTraitArithmeticRank(plain_left);
  int right_rank = TypeTraitArithmeticRank(plain_right);
  TypeRecord* result = NULL;
  if (left_rank >= 0 && right_rank >= 0) {
    TypeRecord* preferred = NULL;
    if (left_rank > right_rank) {
      preferred = left;
    } else if (right_rank > left_rank) {
      preferred = right;
    } else if (TypeIsUnsigned(plain_left) != TypeIsUnsigned(plain_right)) {
      preferred = TypeIsUnsigned(plain_left) ? left : right;
    } else {
      preferred = left;
    }
    while (preferred != NULL &&
           (TypeIsReference(preferred) || TypeIsArray(preferred))) {
      preferred = preferred->next;
    }
    if (preferred != NULL) {
      TypeRecord* end = preferred;
      while (end != NULL && (TypeIsReference(end) || TypeIsArray(end))) {
        end = end->next;
      }
      if (end != NULL) {
        result = NewTypeRecordWithSize(end->type & ~kTypeUnknown, kQualPlain);
        result = TypeRecordCalculateSize(result);
      }
    }
  }
  TypeRecordDelete(plain_left);
  TypeRecordDelete(plain_right);
  return result;
}

static TypeRecord* TypeTraitConditionalCommonType(Syntax* syntax,
                                                  TypeRecord* left,
                                                  TypeRecord* right) {
  ASTNode* left_expr = NewSyntheticValue(syntax, left);
  ASTNode* right_expr = NewSyntheticValue(syntax, right);
  if (left_expr == NULL || right_expr == NULL) {
    ASTNodeDelete(left_expr);
    ASTNodeDelete(right_expr);
    return NULL;
  }
  ASTNode* condition = (ASTNode*)NewIntConstantASTNode(
      0, NewTypeRecordWithSize(kTypeBool, kQualPlain), kTypeTraitLocation);
  BinaryASTNode* colon = (BinaryASTNode*)NewBinaryASTNode(
      AST_OP(colon), NULL, kTypeTraitLocation, left_expr, right_expr);
  BinaryASTNode* conditional = (BinaryASTNode*)NewBinaryASTNode(
      AST_OP(question), NULL, kTypeTraitLocation, condition, (ASTNode*)colon);
  SyntaxOpenScope(&compiler->syntax);
  bool saved_trap = DiagnosticErrorTrapBegin();
  DiagnosticSuppressBegin();
  int saved_speculative_depth =
      compiler->speculative_template_instantiation_depth;
  ASTNode* analyzed = AnalyzeExpression((ASTNode*)conditional);
  compiler->speculative_template_instantiation_depth = saved_speculative_depth;
  TypeRecord* result = NULL;
  if (analyzed != NULL && analyzed->type != NULL && !DiagnosticErrorTrapped()) {
    result = TypeRecordCopy(analyzed->type);
  }
  DiagnosticSuppressEnd();
  DiagnosticErrorTrapEnd(saved_trap);
  SyntaxCloseScope(&compiler->syntax);
  if (analyzed != NULL) {
    ASTNodeDelete(analyzed);
  }
  return result;
}

static TypeRecord* CXXTypeTraitCommonTypeImpl(Syntax* syntax,
                                              Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return NULL;
  }
  TypeRecord* left =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* right =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[1]);
  if (left == NULL || right == NULL) {
    TypeRecordDelete(left);
    TypeRecordDelete(right);
    return NULL;
  }
  TypeRecord* result = TypeTraitArithmeticCommonType(left, right);
  if (result == NULL) {
    result = TypeTraitConditionalCommonType(syntax, left, right);
  }
  TypeRecordDelete(left);
  TypeRecordDelete(right);
  return result;
}

TypeRecord* CXXTypeTraitCommonType(Syntax* syntax, Vector* type_args) {
  SyntaxOpenScope(syntax);
  TypeRecord* result = CXXTypeTraitCommonTypeImpl(syntax, type_args);
  SyntaxCloseScope(syntax);
  return result;
}

TypeRecord* CXXTypeTraitCommonTypeFold(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length == 0) {
    return NULL;
  }
  SyntaxOpenScope(syntax);
  TypeRecord* result =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  for (size_t i = 1; i < type_args->length && result != NULL; i++) {
    Vector pair;
    VectorInit(&pair);
    VectorAppend(&pair, result);
    VectorAppend(&pair, type_args->value.p[i]);
    TypeRecord* next = CXXTypeTraitCommonTypeImpl(syntax, &pair);
    TypeRecordDelete(result);
    result = next;
  }
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitIsConvertible(Syntax* syntax, Vector* type_args) {
  SyntaxOpenScope(syntax);
  bool result = TypeTraitIsConvertible(syntax, type_args);
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitIsInvocableR(Syntax* syntax, TypeRecord* result_type,
                              Vector* type_args, bool check_nothrow) {
  if (result_type == NULL || type_args == NULL || type_args->length == 0) {
    return false;
  }
  SyntaxOpenScope(syntax);
  bool invocable = TypeTraitIsInvocable(syntax, type_args, check_nothrow);
  if (!invocable) {
    SyntaxCloseScope(syntax);
    return false;
  }
  TypeRecord* invoke_result = CXXTypeTraitInvokeResultTypeImpl(syntax, type_args);
  if (invoke_result == NULL) {
    SyntaxCloseScope(syntax);
    return false;
  }
  Vector conv_args;
  VectorInit(&conv_args);
  VectorAppend(&conv_args, invoke_result);
  VectorAppend(&conv_args, result_type);
  bool convertible = TypeTraitIsConvertible(syntax, &conv_args);
  VectorDestruct(&conv_args);
  TypeRecordDelete(invoke_result);
  SyntaxCloseScope(syntax);
  return convertible;
}

static TypeRecord* TypeTraitCopyCv(TypeRecord* left, TypeRecord* right) {
  TypeRecord* left_inner = left;
  while (left_inner != NULL &&
         (TypeIsReference(left_inner) || TypeIsArray(left_inner))) {
    left_inner = left_inner->next;
  }
  TypeRecord* right_inner = right;
  while (right_inner != NULL &&
         (TypeIsReference(right_inner) || TypeIsArray(right_inner))) {
    right_inner = right_inner->next;
  }
  TypeRecord* base = TypeRecordCalculateSize(
      TypeRecordCloneSpine(left_inner != NULL ? left_inner : right_inner));
  if (base == NULL) {
    return NULL;
  }
  SetQualifiers(base, kQualPlain);
  if ((left_inner != NULL && TypeIsConst(left_inner)) ||
      (right_inner != NULL && TypeIsConst(right_inner))) {
    SetQualifiers(base, GetQualifiers(base) | kQualConst);
  }
  if ((left_inner != NULL && TypeIsVolatile(left_inner)) ||
      (right_inner != NULL && TypeIsVolatile(right_inner))) {
    SetQualifiers(base, GetQualifiers(base) | kQualVolatile);
  }
  return base;
}

static TypeRecord* TypeTraitAddLvalueReference(TypeRecord* type) {
  TypeRecord* ref = NewReferenceTypeRecord(kQualPlain, false);
  TypeRecordChain(ref, TypeRecordCopy(type));
  ref->type = type->type;
  return TypeRecordCalculateSize(ref);
}

static TypeRecord* CXXTypeTraitCommonReferencePair(Syntax* syntax,
                                                   TypeRecord* left,
                                                   TypeRecord* right) {
  left = CXXTypeTraitMaterializeType(syntax, left);
  right = CXXTypeTraitMaterializeType(syntax, right);
  if (left == NULL || right == NULL) {
    TypeRecordDelete(left);
    TypeRecordDelete(right);
    return NULL;
  }
  left = TypeRecordCopy(left);
  right = TypeRecordCopy(right);
  if (left == NULL || right == NULL) {
    TypeRecordDelete(left);
    TypeRecordDelete(right);
    return NULL;
  }
  TypeRecord* result = NULL;
  if (TypeIsReference(left) && TypeIsReference(right)) {
    TypeRecord* left_base = left;
    TypeRecord* right_base = right;
    while (left_base != NULL && TypeIsReference(left_base)) {
      left_base = left_base->next;
    }
    while (right_base != NULL && TypeIsReference(right_base)) {
      right_base = right_base->next;
    }
    TypeRecord* merged = TypeTraitCopyCv(left_base, right_base);
    if (merged != NULL) {
      result = TypeTraitAddLvalueReference(merged);
      TypeRecordDelete(merged);
    }
  } else if (TypeIsReference(left)) {
    TypeRecord* right_plain = right;
    while (right_plain != NULL &&
           (TypeIsReference(right_plain) || TypeIsArray(right_plain))) {
      right_plain = right_plain->next;
    }
    TypeRecord* left_base = left;
    while (left_base != NULL && TypeIsReference(left_base)) {
      left_base = left_base->next;
    }
    TypeRecord* merged = TypeTraitCopyCv(left_base, right_plain);
    if (merged != NULL) {
      result = TypeTraitAddLvalueReference(merged);
      TypeRecordDelete(merged);
    }
  } else if (TypeIsReference(right)) {
    TypeRecord* left_plain = left;
    while (left_plain != NULL &&
           (TypeIsReference(left_plain) || TypeIsArray(left_plain))) {
      left_plain = left_plain->next;
    }
    TypeRecord* right_base = right;
    while (right_base != NULL && TypeIsReference(right_base)) {
      right_base = right_base->next;
    }
    TypeRecord* merged = TypeTraitCopyCv(right_base, left_plain);
    if (merged != NULL) {
      result = TypeTraitAddLvalueReference(merged);
      TypeRecordDelete(merged);
    }
  } else {
    Vector pair;
    VectorInit(&pair);
    VectorAppend(&pair, left);
    VectorAppend(&pair, right);
    result = CXXTypeTraitCommonTypeImpl(syntax, &pair);
    VectorDestruct(&pair);
  }
  TypeRecordDelete(left);
  TypeRecordDelete(right);
  return result;
}

TypeRecord* CXXTypeTraitCommonReference(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length == 0) {
    return NULL;
  }
  SyntaxOpenScope(syntax);
  TypeRecord* result = NULL;
  if (type_args->length == 1) {
    result = CXXTypeTraitMaterializeType(syntax,
                                         (TypeRecord*)type_args->value.p[0]);
  } else {
    result = CXXTypeTraitCommonReferencePair(
        syntax, (TypeRecord*)type_args->value.p[0],
        (TypeRecord*)type_args->value.p[1]);
    for (size_t i = 2; i < type_args->length && result != NULL; i++) {
      TypeRecord* next = CXXTypeTraitCommonReferencePair(
          syntax, result, (TypeRecord*)type_args->value.p[i]);
      TypeRecordDelete(result);
      result = next;
    }
  }
  SyntaxCloseScope(syntax);
  return result;
}

static CXXSpecialMemberKind TypeTraitConstructionSpecialMemberKind(
    TypeRecord* target, TypeRecord* arg) {
  if (target == NULL || arg == NULL) {
    return kCXXSpecialMemberNone;
  }
  TypeRecord* object = TypeIsReference(arg) ? arg->next : arg;
  if (object == NULL || !TypeIsStructOrUnion(object) ||
      !TypeIsStructOrUnion(target) ||
      (object->info.struct_info != target->info.struct_info &&
       !TypeEqualIgnoringQualifiers(object, target))) {
    return kCXXSpecialMemberNone;
  }
  bool rvalue = !TypeIsReference(arg) || arg->declarator == kDeclRValueReference;
  bool use_move = rvalue && !TypeIsConst(object);
  return use_move ? kCXXSpecialMemberMoveConstructor
                  : kCXXSpecialMemberCopyConstructor;
}

static CXXSpecialMemberKind TypeTraitAssignmentSpecialMemberKind(
    TypeRecord* lhs, TypeRecord* rhs) {
  if (lhs == NULL || rhs == NULL || !TypeIsReference(lhs) ||
      lhs->declarator != kDeclReference) {
    return kCXXSpecialMemberNone;
  }
  TypeRecord* target = lhs->next;
  TypeRecord* source = TypeIsReference(rhs) ? rhs->next : rhs;
  if (target == NULL || source == NULL || !TypeIsStructOrUnion(target) ||
      !TypeIsStructOrUnion(source) || TypeIsConst(target) ||
      (source->info.struct_info != target->info.struct_info &&
       !TypeEqualIgnoringQualifiers(source, target))) {
    return kCXXSpecialMemberNone;
  }
  bool use_move =
      (!TypeIsReference(rhs) || rhs->declarator == kDeclRValueReference) &&
      !TypeIsConst(source);
  return use_move ? kCXXSpecialMemberMoveAssignment
                  : kCXXSpecialMemberCopyAssignment;
}

bool CXXTypeTraitIsTriviallyDestructible(Syntax* syntax, TypeRecord* type) {
  if (syntax == NULL) {
    return false;
  }
  SyntaxOpenScope(syntax);
  type = CXXTypeTraitMaterializeType(syntax, type);
  if (type == NULL) {
    SyntaxCloseScope(syntax);
    return false;
  }
  bool result = true;
  if (TypeIsStructOrUnion(type)) {
    result = CXXTypeSpecialMemberIsTrivial(type, kCXXSpecialMemberDestructor);
  }
  TypeRecordDelete(type);
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitIsTriviallyConstructible(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length == 0) {
    return false;
  }
  SyntaxOpenScope(syntax);
  if (!TypeTraitIsConstructible(syntax, type_args, false)) {
    SyntaxCloseScope(syntax);
    return false;
  }
  TypeRecord* target =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  if (target == NULL) {
    SyntaxCloseScope(syntax);
    return false;
  }
  bool result = false;
  if (!TypeIsStructOrUnion(target)) {
    result = true;
  } else if (type_args->length == 1) {
    result = CXXTypeSpecialMemberIsTrivial(target,
                                           kCXXSpecialMemberDefaultConstructor);
  } else if (type_args->length == 2) {
    CXXSpecialMemberKind kind = TypeTraitConstructionSpecialMemberKind(
        target, (TypeRecord*)type_args->value.p[1]);
    if (kind != kCXXSpecialMemberNone) {
      result = CXXTypeSpecialMemberIsTrivial(target, kind);
    }
  }
  TypeRecordDelete(target);
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitIsTriviallyAssignable(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  SyntaxOpenScope(syntax);
  if (!TypeTraitIsAssignable(syntax, type_args, false)) {
    SyntaxCloseScope(syntax);
    return false;
  }
  TypeRecord* lhs =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* rhs =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[1]);
  // A valid built-in assignment is trivial unless converting the source
  // requires a user-defined conversion. Scalars have no special members.
  TypeRecord* source = rhs != NULL && TypeIsReference(rhs) ? rhs->next : rhs;
  bool result = lhs != NULL && lhs->declarator == kDeclReference &&
                lhs->next != NULL && !TypeIsConst(lhs->next) &&
                TypeIsScalar(lhs->next) && source != NULL &&
                !TypeIsStructOrUnion(source);
  if (!result) {
    CXXSpecialMemberKind kind = TypeTraitAssignmentSpecialMemberKind(lhs, rhs);
    result = kind != kCXXSpecialMemberNone &&
             CXXTypeSpecialMemberIsTrivial(lhs->next, kind);
  }
  TypeRecordDelete(lhs);
  TypeRecordDelete(rhs);
  SyntaxCloseScope(syntax);
  return result;
}

static bool TypeTraitConversionSelectedOperationIsNoexcept(TypeRecord* from,
                                                         TypeRecord* to) {
  if (from == NULL || to == NULL) {
    return false;
  }
  if (TypeIsIntegral(from) || TypeIsFloatingPoint(from) || TypeIsEnum(from) ||
      TypeIsNullPointer(from) || TypeIsPointer(from) || TypeIsBool(from)) {
    return true;
  }
  if (TypeIsReference(to)) {
    to = to->next;
  }
  while (from != NULL && TypeIsReference(from)) {
    from = from->next;
  }
  if (from == NULL || to == NULL) {
    return false;
  }
  if (TypeEqualIgnoringQualifiers(from, to)) {
    return true;
  }
  if (TypeIsStructOrUnion(from) && TypeIsStructOrUnion(to) &&
      from->info.struct_info != NULL && to->info.struct_info != NULL) {
    if (from->info.struct_info == to->info.struct_info ||
        TypeIsDerivedFrom(from, to)) {
      return true;
    }
    TypeTraitSpecialMember ctor = TypeTraitFindSpecialMember(
        from->info.struct_info, kCXXSpecialMemberCopyConstructor);
    return ctor.found && ctor.is_noexcept;
  }
  return true;
}

bool CXXTypeTraitIsNothrowConvertible(Syntax* syntax, Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  SyntaxOpenScope(syntax);
  if (!TypeTraitIsConvertible(syntax, type_args)) {
    SyntaxCloseScope(syntax);
    return false;
  }
  TypeRecord* from =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* to =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[1]);
  bool result = TypeTraitConversionSelectedOperationIsNoexcept(from, to);
  TypeRecordDelete(from);
  TypeRecordDelete(to);
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitReferenceConstructsFromTemporary(Syntax* syntax,
                                                  Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  SyntaxOpenScope(syntax);
  TypeRecord* dst =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  TypeRecord* src =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[1]);
  if (dst == NULL || src == NULL || !TypeIsReference(dst)) {
    TypeRecordDelete(dst);
    TypeRecordDelete(src);
    SyntaxCloseScope(syntax);
    return false;
  }
  Vector args;
  VectorInit(&args);
  VectorAppend(&args, src);
  bool result = TypeIsReferenceConstructibleFrom(syntax, dst, &args);
  if (result) {
    TypeRecord* referenced = dst->next;
    TypeRecord* source = src;
    while (source != NULL && TypeIsReference(source)) {
      source = source->next;
    }
    if (referenced != NULL && source != NULL &&
        !TypeEqualIgnoringQualifiers(source, referenced) &&
        !(TypeIsStructOrUnion(source) && TypeIsStructOrUnion(referenced) &&
          TypeIsDerivedFrom(source, referenced))) {
      result = false;
    }
  }
  VectorDestruct(&args);
  TypeRecordDelete(dst);
  TypeRecordDelete(src);
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitReferenceConvertsFromTemporary(Syntax* syntax,
                                                Vector* type_args) {
  if (type_args == NULL || type_args->length != 2) {
    return false;
  }
  SyntaxOpenScope(syntax);
  TypeRecord* dst =
      CXXTypeTraitMaterializeType(syntax, (TypeRecord*)type_args->value.p[0]);
  if (dst == NULL || !TypeIsReference(dst)) {
    TypeRecordDelete(dst);
    SyntaxCloseScope(syntax);
    return false;
  }
  bool result = CXXTypeTraitReferenceConstructsFromTemporary(syntax, type_args);
  if (!result) {
    result = TypeTraitIsConvertible(syntax, type_args);
  }
  TypeRecordDelete(dst);
  SyntaxCloseScope(syntax);
  return result;
}

static bool TypeTraitTypeIsNothrowMoveSwappable(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  Vector ctor_args;
  Vector assign_args;
  VectorInit(&ctor_args);
  VectorInit(&assign_args);
  VectorAppend(&ctor_args, type);
  TypeRecord* rref = NewReferenceTypeRecord(kQualPlain, true);
  TypeRecordChain(rref, TypeRecordCopy(type));
  rref->type = type->type;
  TypeRecordCalculateSize(rref);
  VectorAppend(&ctor_args, rref);
  TypeRecord* lref = NewReferenceTypeRecord(kQualPlain, false);
  TypeRecordChain(lref, TypeRecordCopy(type));
  lref->type = type->type;
  TypeRecordCalculateSize(lref);
  VectorAppend(&assign_args, lref);
  VectorAppend(&assign_args, rref);
  bool result = TypeTraitIsConstructible(&compiler->syntax, &ctor_args, true) &&
                TypeTraitIsAssignable(&compiler->syntax, &assign_args, true);
  TypeRecordDelete(rref);
  TypeRecordDelete(lref);
  VectorDestruct(&ctor_args);
  VectorDestruct(&assign_args);
  return result;
}

bool CXXTypeTraitIsNothrowSwappable(Syntax* syntax, TypeRecord* type) {
  if (syntax == NULL || type == NULL) {
    return false;
  }
  SyntaxOpenScope(syntax);
  type = CXXTypeTraitMaterializeType(syntax, type);
  if (type == NULL) {
    SyntaxCloseScope(syntax);
    return false;
  }
  Vector args;
  VectorInit(&args);
  VectorAppend(&args, type);
  bool result = TypeTraitIsSwappable(syntax, &args) &&
                TypeTraitTypeIsNothrowMoveSwappable(type);
  VectorDestruct(&args);
  TypeRecordDelete(type);
  SyntaxCloseScope(syntax);
  return result;
}

bool CXXTypeTraitIsNothrowSwappableWith(Syntax* syntax, TypeRecord* left,
                                        TypeRecord* right) {
  if (syntax == NULL || left == NULL || right == NULL) {
    return false;
  }
  SyntaxOpenScope(syntax);
  left = CXXTypeTraitMaterializeType(syntax, left);
  right = CXXTypeTraitMaterializeType(syntax, right);
  if (left == NULL || right == NULL) {
    TypeRecordDelete(left);
    TypeRecordDelete(right);
    SyntaxCloseScope(syntax);
    return false;
  }
  Vector args;
  VectorInit(&args);
  VectorAppend(&args, left);
  VectorAppend(&args, right);
  bool result = TypeTraitIsSwappableWith(syntax, &args) &&
                TypeTraitTypeIsNothrowMoveSwappable(left) &&
                TypeTraitTypeIsNothrowMoveSwappable(right);
  VectorDestruct(&args);
  TypeRecordDelete(left);
  TypeRecordDelete(right);
  SyntaxCloseScope(syntax);
  return result;
}
