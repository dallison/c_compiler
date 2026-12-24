//
//  type_template_clone.c
//  c_compiler
//

#include "type_template_internal.h"
#include "type_internal.h"
#include "type_class_internal.h"
#include "type_special_member.h"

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
#include "expansion_semantics.h"
#include "statement_semantics.h"
#include "statement_parser.h"
#include "symbol_table.h"
#include "syntax.h"
#include "syntax_internal.h"
#include "semantics.h"
#include "errors.h"
#include "debug.h"
#include "member_pointer.h"
#include "rtti.h"
#include "set.h"

ASTNode* CloneTemplateFunctionBodyNode(ASTNode* node, void* data);
static void RetargetClonedThreadLocalIfNeeded(
    TemplateFunctionBodyClone* clone, VariableDeclarationASTNode* decl,
    Symbol* old_symbol, Symbol* replacement);
static void InstantiateClonedFunctionTemplateCall(TemplateFunctionBodyClone* clone,
                                                  ASTNode* node);
static bool TypeHasDependentDecltype(TypeRecord* type);
static bool ASTNodeWithinPackExpansion(ASTNode* node);
static bool ClonePatternExpandsMemberTemplateOwnPack(
    TemplateFunctionBodyClone* clone, ASTNode* node);
static bool ASTNodeWithinUnresolvedPackExpansion(TemplateFunctionBodyClone* clone,
                                                 ASTNode* node);
static ASTNode* ReanalyzeClonedDependentFunctorCall(
    ASTNode* node, void* data, ASTNodeTransformAction* action);
static ASTNode* ReanalyzeClonedConcreteMemberCall(
    ASTNode* node, void* data, ASTNodeTransformAction* action);

// Cloning a member template into an instantiated class binds only the class
// arguments; the cloned body renumbers the member's own parameters from zero.
// A pack left in that body is one of the member's own packs
// (`Fn<R(Args...)>` in `Two<Init, Others...>::f<R, Args...>`) and must not be
// resolved against the class arguments.
static bool CloneProducesMemberTemplate(TemplateFunctionBodyClone* clone) {
  TypeRecord* to = clone != NULL ? clone->to_func : NULL;
  return to != NULL && TypeIsFunction(to) &&
         FunctionExtraOf(&to->info.function)->template_parameters.length > 0 &&
         to->info.function.symbol != NULL &&
         to->info.function.symbol->flags.is_template;
}
static ASTNode* ReanalyzeClonedUntypedExpression(
    ASTNode* node, void* data, ASTNodeTransformAction* action);
static ASTNode* RebuildClonedCallResultConversion(
    ASTNode* node, void* data, ASTNodeTransformAction* action);
static bool RebindClonedConstructorCall(VectorASTNode* call,
                                        Vector* overload_snapshots);
static void RestoreSymbolOverloadLinks(Vector* snapshots);
static bool DeduceClonedAutoLocalVisitor(ASTNode* node, void* data,
                                         int child_id, VisitorMode mode);
static bool RefreshClonedIdentifierTypeVisitor(ASTNode* node, void* data,
                                                int child_id,
                                                VisitorMode mode);
static bool RefreshClonedCXXNewMetadataVisitor(ASTNode* node, void* data,
                                                int child_id,
                                                VisitorMode mode);
static void RestoreSymbolOverloadLinks(Vector* snapshots);
static bool RebindClonedConstructorCall(VectorASTNode* call, Vector* snapshots);
static StructMember* FindStructMemberOverloadHead(Struct* owner, String* name);
static bool ClearAnalyzedFlagVisitor(ASTNode* node, void* data, int child_id,
                                     VisitorMode mode);
static bool AnalyzeFunctionTemplateCallActualsVisitor(ASTNode* node, void* data,
                                                      int child_id,
                                                      VisitorMode mode);
static void AnalyzeInsertedConstructorPreamble(TypeParser* parser,
                                               TypeRecord* from_func,
                                               Struct* source_owner,
                                               TypeRecord* func, Vector* body,
                                               size_t inserted_count,
                                               Vector* args,
                                               bool args_include_enclosing);
static void ExpandClonedLocalDirectInitializerPack(
    TemplateFunctionBodyClone* clone, VariableDeclarationASTNode* decl,
    Symbol* replacement);
static void RewriteDeferredConstructorMemberName(VectorASTNode* call);
static bool InstantiateClonedFunctionTemplateCallVisitor(ASTNode* node,
                                                           void* data,
                                                           int child_id,
                                                           VisitorMode mode);
static int MaxTemplateParameterIndexInFunctionBody(ASTNode* body);

ASTNode* CloneCXXDefaultMemberInitializer(ASTNode* initializer) {
  return ASTNodeClone(initializer, IdentityCloneNode, NULL, NULL);
}

void DeleteMappedVector(MapKeyValue* kv) {
  VectorDelete(kv->value.p);
}

static StructMember* FindStructMemberOverloadHead(Struct* owner, String* name) {
  StructMember* fallback = FindStructMember(owner, name);
  if (owner == NULL || name == NULL) {
    return fallback;
  }
  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* member = owner->members.value.p[i];
    if (member == NULL || member->symbol == NULL ||
        !StringEqual(&member->symbol->name, name->value)) {
      continue;
    }
    if (fallback == NULL) {
      fallback = member;
    }
    if (member->overload_next != NULL) {
      return member;
    }
  }
  return fallback;
}

static bool ClearAnalyzedFlagVisitor(ASTNode* node, void* data,
                                     int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode == kVisitPreChildren && node != NULL) {
    // A compiler-synthesized pointer adjustment with a forced type (e.g. the
    // `(Base*)(this + byteoffset)` receiver of a __vbptr initializer) must keep
    // its analyzed state: re-analysis would recompute `this + offset` as the
    // receiver's own (element-scaled) pointer type and bind subobject members to
    // the wrong offset.  AnalyzeExpression short-circuits on the still-analyzed
    // node, so its (now-cleared) children are never re-analyzed either.
    // kASTValueInitMemzero marks a placement-new zero-init that must stay an
    // empty braced init.  Re-analysis would fill in default member
    // initializers and then the following default constructor would build
    // those members a second time.
    if ((node->flags & (kASTForcedTypeAdjustment | kASTValueInitMemzero)) !=
        0) {
      return true;
    }
    node->flags &= ~kASTAnalyzed;
  }
  return true;
}

static bool ClearClonedCastSubtreeFlagVisitor(ASTNode* node, void* data,
                                               int child_id,
                                               VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode == kVisitPreChildren && node != NULL &&
      node->op != AST_OP(call)) {
    node->flags &= ~kASTAnalyzed;
  }
  return true;
}

static bool TypeSpineHasDeferredAlias(TypeRecord* type) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (current->template_origin != NULL &&
        TypeDependentOf(current)->dependent_member_name != NULL) {
      return true;
    }
  }
  return false;
}

static bool MarkClonedCastForReanalysis(ASTNode* node, void* data,
                                        int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPostChildren || node == NULL ||
      node->op != AST_OP(cast) || (node->flags & kASTDependentCast) == 0) {
    return true;
  }
  CastASTNode* cast = (CastASTNode*)node;
  TypeRecord* target = cast->cast_type;
  if (TypeIsReference(target)) {
    target = target->next;
  }
  if (target == NULL || cast->expr == NULL || cast->expr->type == NULL) {
    node->flags &= ~kASTDependentCast;
    return true;
  }
  // A dependent cast was initially analyzed without converting its operand.
  // Once both sides are concrete, every target category (not just class types)
  // must be re-analyzed so arithmetic conversions such as int-to-double are
  // materialized in the cloned tree.  The operand expression can still name a
  // member template's own parameter after its result type was given a concrete
  // fallback, so dependence is not only a property of that result type.
  if (TypeContainsTemplateParameter(target) ||
      TypeContainsTemplateParameter(cast->expr->type) ||
      ExpressionIsTemplateDependent(cast->expr)) {
    return true;
  }
  // Cast lowering depends on its now-concrete target type. Clear the cast and
  // the dependent arithmetic below it, plus its enclosing expression/statement
  // path, so semantic analysis recomputes the concrete operand widths. Preserve
  // already-lowered calls to avoid repeating overload/template resolution.
  ASTNodeVisit(node, ClearClonedCastSubtreeFlagVisitor, 0, NULL);
  for (ASTNode* current = node; current != NULL; current = current->parent) {
    current->flags &= ~kASTAnalyzed;
  }
  node->flags &= ~kASTDependentCast;
  return true;
}

static bool AnalyzeFunctionTemplateCallActualsVisitor(ASTNode* node, void* data,
                                                      int child_id,
                                                      VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL || node->op != AST_OP(call)) {
    return true;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL || call->left->op != AST_OP(identifier)) {
    return true;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)call->left;
  if (id->symbol == NULL || !id->symbol->flags.is_template ||
      !TypeIsFunction(id->symbol->type) ||
      CallActualsStillContainPackExpansion((ASTNode*)call)) {
    return true;
  }
  for (size_t i = 0; call->children != NULL && i < call->children->length; i++) {
    ASTNode* actual = call->children->value.p[i];
    if (actual != NULL && (actual->flags & kASTAnalyzed) == 0) {
      call->children->value.p[i] = AnalyzeExpression(actual);
    }
  }
  return true;
}

static ASTNode* ResolveDependentQualifiedValueName(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id, ASTNode* node);

ASTNode* CloneDependentDecltypeNode(ASTNode* node, void* data) {
  bool was_dependent_call =
      node != NULL && (node->flags & kASTDependentFunctorCall) != 0;
  // The qualified-id and its symbol share this type with the template
  // pattern.  Detaching the decltype operand before lookup makes
  // `decltype(Test<Hash>(0))::value` look non-dependent, so the member is
  // never resolved, and writing the operand back onto whatever type the
  // clone substituted leaves the pattern's type cleared.
  TypeRecord* decltype_type = node != NULL ? node->type : NULL;
  ASTNode* deferred =
      decltype_type != NULL
          ? TypeDependentOf(decltype_type)->dependent_decltype_expr
          : NULL;
  if (deferred != NULL && node->op == AST_OP(identifier) &&
      (node->flags & kASTDependentQualifiedName) != 0) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    ASTNode* resolved =
        ResolveDependentQualifiedValueName(data, id, node);
    if (resolved != NULL) {
      return resolved;
    }
  }
  if (deferred != NULL) {
    TypeRecordInvalidateTemplateParameterSummary(decltype_type);
    TypeNoteDetachedDependentDecltype(decltype_type);
    if (decltype_type->dependent != NULL) {
      TypeMutableDependent(decltype_type)->dependent_decltype_expr = NULL;
    }
  }
  ASTNode* result = CloneTemplateFunctionBodyNode(node, data);
  if (result != NULL &&
      (was_dependent_call ||
       (result->flags & kASTDependentFunctorCall) != 0)) {
    result->flags &= ~(kASTDependentFunctorCall | kASTAnalyzed);
    ASTNodeClearType(result);
    if (result->op == AST_OP(call)) {
      VectorASTNode* call = (VectorASTNode*)result;
      if (call->left != NULL) {
        call->left->flags &= ~kASTAnalyzed;
      }
    }
  }
  if (deferred != NULL) {
    TypeForgetDetachedDependentDecltype(decltype_type);
    TypeMutableDependent(decltype_type)->dependent_decltype_expr = deferred;
    TypeRecordInvalidateTemplateParameterSummary(decltype_type);
  }
  return result;
}

/* Re-evaluate a value-dependent non-type template-argument expression (stored
 * unevaluated at parse time, e.g. `!is_integral<It>::value`) against the concrete
 * template arguments `args`.  The expression is cloned with template-parameter
 * substitution (which resolves dependent qualified names like `X<T>::value`
 * against the substituted scope) and then constant-folded.  On success writes the
 * folded value to *out and returns true; returns false when the expression is
 * still value-dependent (some referenced parameter is not yet concrete). */
/* Clone a value-dependent template-argument expression, substituting the
 * concrete actuals `args` into any template parameters they supply.  Parameters
 * not covered by `args` (e.g. a member function template's own parameter while
 * only its enclosing class's arguments are known) are left symbolic so a later,
 * more-concrete substitution can finish them.  The returned node is a fresh,
 * unanalyzed AST (arena-owned identifiers); the caller owns it. */
static ASTNode* FoldDependentStaticMemberReference(TemplateFunctionBodyClone* clone,
                                                   Symbol* symbol,
                                                   ASTNode* node) {
  if (clone == NULL || clone->parser == NULL || clone->args == NULL ||
      symbol == NULL || !CompilerIsCXX()) {
    return NULL;
  }
  // Concrete constants and template parameters are handled by other clone
  // paths; only value-dependent compile-time scalars are re-folded here.
  if (symbol->flags.value_set || symbol->flags.is_template_parameter) {
    return NULL;
  }
  TypeRecord* mtype = symbol->type;
  if (mtype == NULL ||
      (!symbol->flags.is_constexpr && !TypeIsConst(mtype)) ||
      (!TypeIsIntegral(mtype) && !TypeIsFloatingPoint(mtype))) {
    return NULL;
  }
  Struct* sources[2] = {
      clone->parser->template_substitution_source,
      clone->parser->enclosing_template_substitution_source,
  };
  StructMember* member = NULL;
  // A block-scope name hides a same-named member: folding a local's own
  // declarator to the member's value leaves the local without storage.
  for (int i = 0; i < 2 && member == NULL && !symbol->flags.is_block_scope;
       i++) {
    if (sources[i] == NULL) {
      continue;
    }
    StructMember* m = FindStructMember(sources[i], &symbol->name);
    if (m != NULL && m->is_static && !m->is_member_function &&
        (m->default_initializer != NULL ||
         (m->symbol != NULL &&
          SymbolExtraOf(m->symbol)->constexpr_initializer != NULL))) {
      member = m;
    }
  }
  // `enum { N = sizeof...(Ts) }; T a_[N > 0 ? N : 1]` stores the dependent
  // value on the enumerator, not as a static-member initializer.  Fold that
  // expression so the array bound becomes a fixed size.
  ASTNode* init = NULL;
  if (member != NULL && member->default_initializer != NULL) {
    init = ConstexprInitializerExpression(member->default_initializer);
  }
  if (init == NULL && member != NULL && member->symbol != NULL &&
      SymbolExtraOf(member->symbol)->constexpr_initializer != NULL) {
    init = ConstexprInitializerExpression(
        SymbolExtraOf(member->symbol)->constexpr_initializer);
  }
  if (init == NULL && SymbolExtraOf(symbol)->constexpr_initializer != NULL) {
    init = ConstexprInitializerExpression(
        SymbolExtraOf(symbol)->constexpr_initializer);
  }
  if (init == NULL) {
    return NULL;
  }
  if (TypeIsIntegral(mtype)) {
    int64_t value = 0;
    if (TryFoldDependentTemplateArgument(clone->parser, init, clone->args,
                                         &value)) {
      return NewIntConstantASTNode(value, TypeRecordCopy(mtype), node->location);
    }
    return NULL;
  }
  ASTNode* cloned =
      CloneDependentExpressionWithArgs(clone->parser, init, clone->args);
  if (cloned == NULL) {
    return NULL;
  }
  DiagnosticSuppressBegin();
  cloned = AnalyzeExpression(cloned);
  double dvalue = 0;
  bool ok = EvaluateFloatingPointExpression(cloned, &dvalue);
  DiagnosticSuppressEnd();
  ASTNodeDelete(cloned);
  if (ok) {
    return NewRealConstantASTNode(dvalue, TypeRecordCopy(mtype), node->location);
  }
  return NULL;
}

/* Instantiate a C++ variable template's initializer against concrete template
 * arguments `args` (a Vector of TemplateArgument*, positional by parameter
 * index) and constant-fold it to an integer.  Returns true and writes the value
 * to *out on success.  Used for constant-valued variable templates such as
 * `variant_size_v<T>`. */
static bool CXXRecordHasDefaultConstructorMember(TypeRecord* type) {
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      type->info.struct_info->tag_name == NULL ||
      type->info.struct_info->is_aggregate) {
    return false;
  }
  StructMember* ctor = FindStructMember(type->info.struct_info,
                                        type->info.struct_info->tag_name);
  for (StructMember* overload = ctor; overload != NULL;
       overload = overload->overload_next) {
    if (!overload->is_member_function || overload->symbol == NULL ||
        overload->symbol->type == NULL ||
        !TypeIsFunction(overload->symbol->type) ||
        !overload->symbol->type->info.function.is_constructor ||
        overload->symbol->type->info.function.is_deleted) {
      continue;
    }
    size_t required_parameters = 0;
    for (size_t i = 0;
         i < overload->symbol->type->info.function.prototype.length; i++) {
      Symbol* formal =
          overload->symbol->type->info.function.prototype.value.p[i];
      if (formal == NULL || StringEqual(&formal->name, "this") ||
          StringEqual(&formal->name, "__complete_object") ||
          SymbolExtraOf(formal)->default_argument != NULL ||
          formal->flags.is_parameter_pack) {
        continue;
      }
      required_parameters++;
    }
    if (required_parameters == 0) {
      return true;
    }
  }
  return false;
}

/* Like CXXRecordHasDefaultConstructorMember, but aggregates and deleted
 * default constructors count.  Placement new of an aggregate still has to
 * call that constructor; a deleted one is the diagnostic, not a reason to
 * assign into raw storage. */
static bool CXXRecordHasDefaultConstructor(TypeRecord* type) {
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      type->info.struct_info->tag_name == NULL) {
    return false;
  }
  StructMember* ctor = FindStructMember(type->info.struct_info,
                                        type->info.struct_info->tag_name);
  for (StructMember* overload = ctor; overload != NULL;
       overload = overload->overload_next) {
    if (!overload->is_member_function || overload->symbol == NULL ||
        overload->symbol->type == NULL ||
        !TypeIsFunction(overload->symbol->type) ||
        !overload->symbol->type->info.function.is_constructor) {
      continue;
    }
    size_t required_parameters = 0;
    for (size_t i = 0;
         i < overload->symbol->type->info.function.prototype.length; i++) {
      Symbol* formal =
          overload->symbol->type->info.function.prototype.value.p[i];
      if (formal == NULL || StringEqual(&formal->name, "this") ||
          StringEqual(&formal->name, "__complete_object") ||
          SymbolExtraOf(formal)->default_argument != NULL ||
          formal->flags.is_parameter_pack) {
        continue;
      }
      required_parameters++;
    }
    if (required_parameters == 0) {
      return true;
    }
  }
  return false;
}

/* When a cloned member access (`obj.field`/`obj->field`) has no resolved type
 * yet, infer the member's type by looking the field name up in the enclosing
 * instantiated class (the function's member owner). */
static TypeRecord* InferClonedMemberReceiverType(TemplateFunctionBodyClone* clone,
                                                ASTNode* receiver) {
  if (clone == NULL || clone->to_func == NULL ||
      clone->to_func->info.function.cxx_member_owner == NULL ||
      receiver == NULL ||
      (receiver->op != AST_OP(dot) && receiver->op != AST_OP(arrow))) {
    return NULL;
  }
  BinaryASTNode* member_access = (BinaryASTNode*)receiver;
  if (member_access->right == NULL ||
      member_access->right->op != AST_OP(string)) {
    return NULL;
  }
  ConstantASTNode* member_name = (ConstantASTNode*)member_access->right;
  if (member_name->value.string == NULL) {
    return NULL;
  }
  StructMember* member = FindStructMember(
      clone->to_func->info.function.cxx_member_owner, member_name->value.string);
  if (member == NULL || member->symbol == NULL) {
    return NULL;
  }
  return member->symbol->type;
}

/* Fix up a cloned `receiver.member(...)` call where `member` still carries the
 * generic template's constructor name. After substitution the receiver's class
 * is concrete, so rewrite the member name to that class's constructor name and
 * rebind it to the instantiated member. */
static void RewriteClonedConstructorMemberCall(TemplateFunctionBodyClone* clone,
                                               ASTNode* node) {
  if (node->op != AST_OP(call)) {
    return;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL ||
      (call->left->op != AST_OP(dot) && call->left->op != AST_OP(arrow))) {
    return;
  }
  BinaryASTNode* member_access = (BinaryASTNode*)call->left;
  if (member_access->left == NULL || member_access->right == NULL ||
      member_access->right->op != AST_OP(string)) {
    return;
  }
  TypeRecord* receiver_type = member_access->left->type;
  if (receiver_type == NULL) {
    receiver_type = InferClonedMemberReceiverType(clone, member_access->left);
  }
  const char* constructor_name = CXXConstructorNameForRecord(receiver_type);
  if (constructor_name == NULL) {
    return;
  }
  ConstantASTNode* member_name = (ConstantASTNode*)member_access->right;
  if (member_name->value.string == NULL ||
      StringEqual(member_name->value.string, constructor_name)) {
    return;
  }
  if (TypeIsStructOrUnion(receiver_type) &&
      receiver_type->info.struct_info != NULL) {
    StructMember* existing = FindStructMember(receiver_type->info.struct_info,
                                              member_name->value.string);
    if (existing != NULL) {
      return;
    }
  }
  const char* source_name = member_name->value.string->value;
  const char* origin_name =
      receiver_type->template_origin != NULL
          ? receiver_type->template_origin->name.value
          : NULL;
  size_t origin_length = origin_name != NULL ? strlen(origin_name) : 0;
  if (origin_name == NULL || strncmp(source_name, origin_name, origin_length) != 0 ||
      (source_name[origin_length] != '\0' &&
       source_name[origin_length] != '<' &&
       source_name[origin_length] != '#')) {
    return;
  }
  StringSet(member_name->value.string, constructor_name);
}

/* Visitor: rewrite an identifier referencing an original symbol to point at
 * its cloned replacement (from `symbol_map`) and refresh its node type. */
static bool RewriteTemplateBodyIdentifierVisitor(ASTNode* node, void* data,
                                                 int child_id,
                                                 VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node->op != AST_OP(identifier)) {
    return true;
  }
  Map* symbol_map = data;
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  Symbol* replacement = MapFindPointerKey(symbol_map, id->symbol);
  if (replacement != NULL) {
    id->symbol = replacement;
    // A base mem-initializer forces `this` to the base type
    // (`(Data<int>*)this->Data(...)`).  Remapping the symbol must not put the
    // derived type back, or the constructor name is looked up on the derived
    // class.
    if ((node->flags & kASTForcedTypeAdjustment) == 0) {
      ASTNodeSetType(node, replacement->type);
    }
  }
  return true;
}

/* Rewrite all identifiers in `node` to their cloned symbols via `symbol_map`. */
void RewriteTemplateBodyIdentifiers(ASTNode* node, Map* symbol_map) {
  ASTNodeVisit(node, RewriteTemplateBodyIdentifierVisitor, 0, symbol_map);
}

/* Clone the symbol declared by a local `vardecl` in a template body: substitute
 * its type against the instantiation args, create a replacement symbol, record
 * the original->clone mapping, and point the declaration (and its initializer's
 * identifiers) at the new symbol. */
/* The owning C++ class of a member function type, whether static (recorded in
 * cxx_member_owner) or non-static (reached through the implicit `this`
 * parameter's pointee).  Returns NULL for non-member functions. */
static struct Struct* CloneFunctionMemberOwner(TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func)) {
    return NULL;
  }
  FunctionInfo* info = &func->info.function;
  if (info->cxx_member_owner != NULL) {
    return info->cxx_member_owner;
  }
  if (info->prototype.length > 0) {
    Symbol* this_sym = info->prototype.value.p[0];
    if (this_sym != NULL && this_sym->type != NULL &&
        StringEqual(&this_sym->name, "this") && this_sym->type->next != NULL &&
        TypeIsStructOrUnion(this_sym->type->next) &&
        this_sym->type->next->info.struct_info != NULL) {
      return this_sym->type->next->info.struct_info;
    }
  }
  return NULL;
}

static Symbol* NestedTypeTagSymbol(TypeRecord* type) {
  if (type == NULL) {
    return NULL;
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    return type->info.struct_info->tag_symbol;
  }
  if (TypeIsEnum(type) && type->info.enum_info != NULL) {
    return type->info.enum_info->tag_symbol;
  }
  return NULL;
}

static void MapClonedSymbol(Map* map, Symbol* from, Symbol* to) {
  if (from == NULL || to == NULL || from == to ||
      MapFindPointerKey(map, from) != NULL) {
    return;
  }
  MapKeyValue kv;
  kv.key.p = from;
  kv.value.p = to;
  MapInsert(map, kv);
}

/* A nested class is a typedef member, but `Rcvr(42)` in a constructor
 * initializer names the tag.  Map the tag (and the same tag on earlier
 * patterns this class was cloned from) onto the specialization's tag so the
 * initializer constructs the current instantiation. */
static void MapNestedTypeTags(TemplateFunctionBodyClone* clone,
                              StructMember* from_member,
                              StructMember* to_member) {
  Symbol* replacement = NestedTypeTagSymbol(to_member->symbol->type);
  if (replacement == NULL) {
    replacement = to_member->symbol;
  }
  MapClonedSymbol(&clone->symbol_map,
                  NestedTypeTagSymbol(from_member->symbol->type), replacement);
  Struct* cursor = clone->from_owner;
  for (int depth = 0; cursor != NULL && depth < 4; depth++) {
    Symbol* origin_symbol =
        cursor->tag_symbol != NULL && cursor->tag_symbol->type != NULL
            ? cursor->tag_symbol->type->template_origin
            : NULL;
    Struct* origin =
        origin_symbol != NULL && origin_symbol->type != NULL &&
                TypeIsStructOrUnion(origin_symbol->type)
            ? origin_symbol->type->info.struct_info
            : NULL;
    if (origin == NULL || origin == cursor) {
      break;
    }
    StructMember* pattern_member = FindStructMemberByName(
        origin, from_member->symbol->name.value);
    if (pattern_member != NULL && pattern_member->symbol != NULL) {
      MapClonedSymbol(&clone->symbol_map, pattern_member->symbol, replacement);
      MapClonedSymbol(&clone->symbol_map,
                      NestedTypeTagSymbol(pattern_member->symbol->type),
                      replacement);
    }
    cursor = origin;
  }
}

static void AddOwnerMemberSymbolMappings(TemplateFunctionBodyClone* clone) {
  if (clone == NULL || clone->from_owner == NULL || clone->to_owner == NULL ||
      clone->from_owner == clone->to_owner) {
    return;
  }
  for (size_t i = 0; i < clone->from_owner->members.length; i++) {
    StructMember* from_member = clone->from_owner->members.value.p[i];
    if (from_member == NULL || from_member->symbol == NULL ||
        from_member->is_member_function) {
      continue;
    }
    StructMember* to_member =
        FindStructMemberByName(clone->to_owner, from_member->symbol->name.value);
    if (to_member == NULL || to_member->symbol == NULL) {
      continue;
    }
    MapClonedSymbol(&clone->symbol_map, from_member->symbol, to_member->symbol);
    MapNestedTypeTags(clone, from_member, to_member);
  }
}

// True if any node in `type`'s declarator chain (the type itself, or a
// pointed-to / referenced / element type) is the class `str`.  Used to detect
// uses of the injected-class-name -- e.g. `static_cast<ClassName&&>(...)` or a
// local `ClassName tmp(...)` -- whose type names the *generic* primary-template
// struct directly and so contains no template *parameter*; such types must
// still be remapped to the current instantiation during member-body cloning,
// otherwise a cast to the generic self-type forces a spurious temporary built
// with the generic (unemitted) copy constructor.
static bool TypeChainReferencesStruct(TypeRecord* type, struct Struct* str) {
  if (str == NULL) {
    return false;
  }
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    // A class nested in `str` (`F f;` in a sibling `E` of `O<T>`) is replaced
    // with the instantiation's nested class too.
    if (TypeIsStructOrUnion(t) && t->info.struct_info != NULL &&
        (t->info.struct_info == str ||
         t->info.struct_info->lexical_parent == str)) {
      return true;
    }
  }
  return false;
}

// Checks whether a type names the current class or one of its lexical owners.
// Lambda bodies nested in a class-template specialization use this to recognize
// injected-class names from the enclosing class, not just the closure itself.
static bool TypeChainReferencesEnclosingStruct(TypeRecord* type, Struct* str) {
  for (Struct* current = str; current != NULL;
       current = current->lexical_parent) {
    if (TypeChainReferencesStruct(type, current)) {
      return true;
    }
  }
  return false;
}

static bool FindPackIndexExpressionVisitor(ASTNode* node, void* data,
                                           int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode == kVisitPreChildren && node != NULL &&
      node->op == AST_OP(pack_index)) {
    *(bool*)data = true;
  }
  return !*(bool*)data;
}

static bool ExpressionContainsPackIndex(ASTNode* expression) {
  bool found = false;
  ASTNodeVisit(expression, FindPackIndexExpressionVisitor, 0, &found);
  return found;
}

static bool TemplateArgumentContainsDeferredDecltypePackIndex(
    TemplateArgument* argument);

static bool TypeContainsDeferredDecltypePackIndex(TypeRecord* type) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (TypeDependentOf(current)->dependent_decltype_expr != NULL &&
        ExpressionContainsPackIndex(
            TypeDependentOf(current)->dependent_decltype_expr)) {
      return true;
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      if (TemplateArgumentContainsDeferredDecltypePackIndex(
              current->template_arguments->value.p[i])) {
        return true;
      }
    }
  }
  return false;
}

static bool TemplateArgumentContainsDeferredDecltypePackIndex(
    TemplateArgument* argument) {
  if (argument == NULL) {
    return false;
  }
  if (TypeContainsDeferredDecltypePackIndex(argument->type)) {
    return true;
  }
  if (argument->pack_arguments != NULL) {
    for (size_t i = 0; i < argument->pack_arguments->length; i++) {
      if (TemplateArgumentContainsDeferredDecltypePackIndex(
              argument->pack_arguments->value.p[i])) {
        return true;
      }
    }
  }
  return false;
}

static void RewriteTemplateBodyDecltypePackIndices(
    TemplateFunctionBodyClone* clone, TypeRecord* type);

static void RewriteTemplateArgumentDecltypePackIndices(
    TemplateFunctionBodyClone* clone, TemplateArgument* argument) {
  if (argument == NULL) {
    return;
  }
  // The operand is replaced below.  The caller detaches a shared argument;
  // a private argument can still point at a type another owner holds.
  if (argument->shares == 0 && argument->type != NULL &&
      (argument->type->refs > 0 || argument->type->shared_immutable)) {
    // The argument does not own a counted reference, so the shared record
    // stays with its other owners.
    argument->type = TypeRecordCopy(argument->type);
  }
  RewriteTemplateBodyDecltypePackIndices(clone, argument->type);
  if (argument->pack_arguments != NULL) {
    for (size_t i = 0; i < argument->pack_arguments->length; i++) {
      TemplateArgument* element = TemplateArgumentVectorMutableAt(
          argument->pack_arguments, i);
      RewriteTemplateArgumentDecltypePackIndices(clone, element);
    }
  }
}

static void RewriteTemplateBodyDecltypePackIndices(
    TemplateFunctionBodyClone* clone, TypeRecord* type) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (TypeDependentOf(current)->dependent_decltype_expr != NULL &&
        ExpressionContainsPackIndex(
            TypeDependentOf(current)->dependent_decltype_expr)) {
      ASTNode* old = TypeDependentOf(current)->dependent_decltype_expr;
      TypeMutableDependent(current)->dependent_decltype_expr =
          ASTNodeClone(old, CloneTemplateFunctionBodyNode, clone, NULL);
      ASTNodeDelete(old);
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      // Copying the class type shares its arguments.  Rewriting a pack
      // index inside one of them has to detach that argument first.
      TemplateArgument* argument = TemplateArgumentVectorMutableAt(
          current->template_arguments, i);
      RewriteTemplateArgumentDecltypePackIndices(clone, argument);
    }
  }
}

/* The decltype operands, non-type arguments and array bounds a body-clone
 * substitution rebinds to this instantiation's symbols (`decltype(tag)`
 * naming a generic lambda's own parameter, `char[n]` naming a constexpr local)
 * for the duration of one substitution. */
typedef struct {
  Vector visited_types;
  Vector rebound_types;
  Vector original_expressions;
  Vector rebound_arguments;
  Vector original_argument_expressions;
  Vector rebound_bounds;
  Vector original_bounds;
  // Arguments on the way to a rebound operand, pinned so that copies taken
  // during the substitution keep the rebound state.
  Vector pinned_arguments;
} BodyCloneDecltypeBinding;

static void RebindBodyCloneDecltypeExpressions(
    TemplateFunctionBodyClone* clone, TypeRecord* type,
    BodyCloneDecltypeBinding* binding);
static void RebindBodyCloneNonTypeArgument(
    TemplateFunctionBodyClone* clone, TemplateArgument* arg,
    Vector* rebound_arguments, Vector* original_argument_expressions);
static TemplateArgument* BodyClonePinRebindableArgument(
    Vector* args, size_t index, BodyCloneDecltypeBinding* binding);

static void BodyCloneDecltypeBindingInit(BodyCloneDecltypeBinding* binding) {
  VectorInit(&binding->visited_types);
  VectorInit(&binding->rebound_types);
  VectorInit(&binding->original_expressions);
  VectorInit(&binding->rebound_arguments);
  VectorInit(&binding->original_argument_expressions);
  VectorInit(&binding->rebound_bounds);
  VectorInit(&binding->original_bounds);
  VectorInit(&binding->pinned_arguments);
}

/* A clone that binds only the enclosing arguments renumbers the remaining
 * parameters from 0, while the substitution that follows still reads the
 * pattern's numbering: an operand rebound to a still-dependent symbol
 * (`decltype(value)` for a generic lambda's `auto&& value`,
 * `decltype(declval<Range&>())` in a member template's constraint) would take
 * an enclosing argument.  Such operands stay on the pattern until the
 * member's own instantiation; operands that became concrete are kept. */
static void BodyCloneDecltypeBindingRebindType(
    TemplateFunctionBodyClone* clone, BodyCloneDecltypeBinding* binding,
    TypeRecord* type) {
  size_t first = binding->rebound_types.length;
  RebindBodyCloneDecltypeExpressions(clone, type, binding);
  if (clone->rebase_template_parameter_base <= 0) {
    return;
  }
  size_t kept = first;
  for (size_t i = first; i < binding->rebound_types.length; i++) {
    TypeRecord* rebound = binding->rebound_types.value.p[i];
    ASTNode* original = binding->original_expressions.value.p[i];
    if (ExpressionIsTemplateDependent(
            TypeDependentOf(rebound)->dependent_decltype_expr)) {
      TypeMutableDependent(rebound)->dependent_decltype_expr = original;
      continue;
    }
    binding->rebound_types.value.p[kept] = rebound;
    binding->original_expressions.value.p[kept] = original;
    kept++;
  }
  binding->rebound_types.length = kept;
  binding->original_expressions.length = kept;
}

/* A substitution that stays dependent may share a rebound operand or
 * argument expression, so those are left to the AST arena. */
static void BodyCloneDecltypeBindingRestore(BodyCloneDecltypeBinding* binding) {
  for (size_t i = 0; i < binding->rebound_types.length; i++) {
    TypeRecord* type = binding->rebound_types.value.p[i];
    TypeMutableDependent(type)->dependent_decltype_expr =
        binding->original_expressions.value.p[i];
  }
  for (size_t i = 0; i < binding->rebound_arguments.length; i++) {
    TemplateArgument* arg = binding->rebound_arguments.value.p[i];
    arg->dependent_expr = binding->original_argument_expressions.value.p[i];
  }
  for (size_t i = 0; i < binding->rebound_bounds.length; i++) {
    TypeRecord* array = binding->rebound_bounds.value.p[i];
    array->info.array.size.vla.size = binding->original_bounds.value.p[i];
  }
  for (size_t i = 0; i < binding->pinned_arguments.length; i++) {
    TemplateArgumentUnpin(binding->pinned_arguments.value.p[i]);
  }
  VectorDestruct(&binding->pinned_arguments);
  VectorDestruct(&binding->original_bounds);
  VectorDestruct(&binding->rebound_bounds);
  VectorDestruct(&binding->original_argument_expressions);
  VectorDestruct(&binding->rebound_arguments);
  VectorDestruct(&binding->original_expressions);
  VectorDestruct(&binding->rebound_types);
  VectorDestruct(&binding->visited_types);
}

static TypeRecord* SubstituteBodyCloneTypeParameters(
    TemplateFunctionBodyClone* clone, TypeRecord* type) {
  BodyCloneDecltypeBinding binding;
  BodyCloneDecltypeBindingInit(&binding);
  BodyCloneDecltypeBindingRebindType(clone, &binding, type);
  TypeRecord* substituted =
      SubstituteTemplateParameters(clone->parser, type, clone->args);
  BodyCloneDecltypeBindingRestore(&binding);
  return substituted;
}

/* Explicit template arguments in the body (`m.template Get<Use>()` with
 * `using Use = conditional_t<trivial, char, U>` and a constexpr local
 * `trivial`) read this instantiation's constant locals, as body types do. */
static Vector* SubstituteBodyCloneTemplateArguments(
    TemplateFunctionBodyClone* clone, Vector* template_args,
    int rebase_base) {
  BodyCloneDecltypeBinding binding;
  BodyCloneDecltypeBindingInit(&binding);
  for (size_t i = 0; template_args != NULL && i < template_args->length;
       i++) {
    TemplateArgument* arg =
        BodyClonePinRebindableArgument(template_args, i, &binding);
    if (arg != NULL && arg->kind == kTemplateParameterType &&
        arg->type != NULL) {
      BodyCloneDecltypeBindingRebindType(clone, &binding, arg->type);
    } else {
      RebindBodyCloneNonTypeArgument(clone, arg, &binding.rebound_arguments,
                                     &binding.original_argument_expressions);
    }
  }
  Vector* substituted = SubstituteTemplateArgumentVector(
      clone->parser, template_args, clone->args, rebase_base);
  BodyCloneDecltypeBindingRestore(&binding);
  return substituted;
}

/* Substitute a type in a nested class-template member body.  Besides the
 * nested class itself, such a body can name the injected class name of its
 * enclosing specialization (for example `outer result;` inside
 * `outer<T>::promise_type`).  The normal source/target mapping covers the
 * nested class; temporarily use its lexical-parent mapping when this exact
 * type chain names the enclosing class. */
static TypeRecord* SubstituteTemplateBodyType(TemplateFunctionBodyClone* clone,
                                              TypeRecord* type) {
  TypeRecord* prepared = type;
  if (TypeContainsDeferredDecltypePackIndex(type)) {
    prepared = TypeRecordCopy(type);
    RewriteTemplateBodyDecltypePackIndices(clone, prepared);
  }
  Struct* source =
      clone->from_owner != NULL ? clone->from_owner->lexical_parent : NULL;
  Struct* target =
      clone->to_owner != NULL ? clone->to_owner->lexical_parent : NULL;
  // The nested class's own injected-class-name (`It r;` inside
  // `O<T>::It<C>`) maps through the normal source/target to the
  // specialization; the enclosing mapping would name `O<int>::It`'s pattern.
  bool names_own_class = false;
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    if (TypeIsStructOrUnion(t) && t->info.struct_info != NULL &&
        t->info.struct_info == clone->substitution_source) {
      names_own_class = true;
      break;
    }
  }
  if (source == NULL || target == NULL || source == target ||
      names_own_class || !TypeChainReferencesStruct(type, source)) {
    TypeSubstitutionScope substitution = TypeParserPushTemplateSubstitution(
        clone->parser, clone->substitution_source,
        clone->substitution_target);
    TypeRecord* substituted =
        SubstituteBodyCloneTypeParameters(clone, prepared);
    TypeParserPopTemplateSubstitution(&substitution);
    if (prepared != type) {
      TypeRecordDelete(prepared);
    }
    return substituted;
  }

  TypeSubstitutionScope substitution =
      TypeParserPushTemplateSubstitution(clone->parser, source, target);
  TypeRecord* substituted = SubstituteBodyCloneTypeParameters(clone, prepared);
  TypeParserPopTemplateSubstitution(&substitution);
  if (prepared != type) {
    TypeRecordDelete(prepared);
  }
  return substituted;
}

// The `init` node of `Box b = e;` was created with the placeholder type; give
// it, and the declared object it initializes, the deduced type.
static void FixClonedLocalInitNodeType(VariableDeclarationASTNode* decl,
                                       Symbol* replacement) {
  if (decl == NULL || decl->initializer == NULL ||
      decl->initializer->op != AST_OP(init) || replacement == NULL ||
      replacement->type == NULL ||
      TypeIsClassTemplatePlaceholder(replacement->type)) {
    return;
  }
  BinaryASTNode* init = (BinaryASTNode*)decl->initializer;
  ASTNodeSetType((ASTNode*)init, replacement->type);
  if (init->left != NULL) {
    ASTNodeSetType(init->left, replacement->type);
  }
}

// Resolves a class-template placeholder local of a cloned template body: the
// primary template's body kept `Box b(a);` or `Box b = f(a);` undeduced because
// its arguments were dependent.  Deduces from the substituted initializer.
static bool ResolveClonedTemplateTemplateParameterCTAD(
    TemplateFunctionBodyClone* clone, VariableDeclarationASTNode* decl,
    Symbol* original, Symbol* replacement) {
  if (clone == NULL || decl == NULL || replacement == NULL ||
      replacement->type == NULL ||
      !TypeIsClassTemplatePlaceholder(replacement->type)) {
    return true;
  }
  // `Box b = e;` is copy-initialization from `e`; the declaration's initializer
  // is an `init` node whose right operand is `e`.  Explicit deduction guides and
  // constructors take part only in direct-initialization.
  BinaryASTNode* copy_init =
      decl->initializer != NULL && decl->initializer->op == AST_OP(init)
          ? (BinaryASTNode*)decl->initializer
          : NULL;
  bool direct_init = decl->initializer != NULL &&
                     decl->initializer->op == AST_OP(braced_init);
  if (!direct_init && copy_init == NULL) {
    SyntaxError(clone->parser->syntax,
                "Could not deduce template arguments for %s",
                replacement->name.value);
    return false;
  }

  Vector actuals;
  VectorInit(&actuals);
  if (copy_init != NULL) {
    ASTNode* right = copy_init->right;
    if (right != NULL && right->op == AST_OP(braced_init)) {
      // `Box b = {x, y};` deduces from the elements as `Box b{x, y}` does.
      BracedInitializerASTNode* list = (BracedInitializerASTNode*)right;
      for (size_t i = 0; i < list->initializers->length; i++) {
        ASTNode* element = list->initializers->value.p[i];
        if (element != NULL && element->op == AST_OP(expr_init)) {
          ExpressionInitializerASTNode* expr_init =
              (ExpressionInitializerASTNode*)element;
          ASTNodeVisit(expr_init->expr, ClearAnalyzedFlagVisitor, 0, NULL);
          expr_init->expr = AnalyzeExpression(expr_init->expr);
          VectorAppend(&actuals, expr_init->expr);
        } else if (element != NULL) {
          ASTNodeVisit(element, ClearAnalyzedFlagVisitor, 0, NULL);
          element = AnalyzeExpression(element);
          VectorSet(list->initializers, i, element);
          VectorAppend(&actuals, element);
        }
      }
    } else if (right != NULL && right->op == AST_OP(expr_init)) {
      ExpressionInitializerASTNode* expr_init =
          (ExpressionInitializerASTNode*)right;
      ASTNodeVisit(expr_init->expr, ClearAnalyzedFlagVisitor, 0, NULL);
      expr_init->expr = AnalyzeExpression(expr_init->expr);
      VectorAppend(&actuals, expr_init->expr);
    } else if (right != NULL) {
      ASTNodeVisit(right, ClearAnalyzedFlagVisitor, 0, NULL);
      copy_init->right = AnalyzeExpression(right);
      VectorAppend(&actuals, copy_init->right);
    }
  } else {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)decl->initializer;
    for (size_t i = 0; i < braced->initializers->length; i++) {
      ASTNode* initializer = braced->initializers->value.p[i];
      ASTNode* expression = initializer;
      if (initializer != NULL && initializer->op == AST_OP(expr_init)) {
        ExpressionInitializerASTNode* expr_init =
            (ExpressionInitializerASTNode*)initializer;
        expr_init->expr = AnalyzeExpression(expr_init->expr);
        expression = expr_init->expr;
      } else if (initializer != NULL) {
        expression = AnalyzeExpression(initializer);
        VectorSet(braced->initializers, i, expression);
      }
      if (expression != NULL) {
        VectorAppend(&actuals, expression);
      }
    }
  }

  bool alias_rejected = false;
  TypeRecord* deduced = TypeDeduceClassTemplateFromPlaceholder(
      clone->parser->syntax, replacement->type, &actuals,
      /*allow_explicit=*/direct_init, &alias_rejected);
  VectorDestruct(&actuals);
  Symbol* template_parameter =
      original != NULL && original->type != NULL
              && original->type->template_origin != NULL
              && original->type->template_origin->flags
                     .is_template_template_parameter
          ? original->type->template_origin
          : NULL;
  if (deduced != NULL && template_parameter != NULL &&
      !TypeTemplateTemplateParameterAcceptsDeduced(template_parameter,
                                                   deduced)) {
    Symbol* argument_template =
        TypeClassTemplatePlaceholderOrigin(replacement->type);
    TypeRecord* adjusted = TypeTemplateTemplateParameterApplyDefaults(
        clone->parser, template_parameter, argument_template, deduced);
    TypeRecordDelete(deduced);
    deduced = adjusted;
  }
  bool accepted =
      deduced != NULL &&
      TypeClassTemplatePlaceholderAcceptsDeduced(replacement->type, deduced) &&
      (template_parameter == NULL ||
       TypeTemplateTemplateParameterAcceptsDeduced(template_parameter, deduced));
  if (!accepted) {
    if (deduced != NULL || alias_rejected) {
      SyntaxError(clone->parser->syntax,
                  "Deduced template arguments do not match template template "
                  "parameter");
    } else {
      SyntaxError(clone->parser->syntax,
                  "Could not deduce template arguments for %s",
                  replacement->name.value);
    }
    TypeRecordDelete(deduced);
    return false;
  }
  SymbolSetType(replacement, deduced);
  FixClonedLocalInitNodeType(decl, replacement);
  return true;
}

/* A direct initializer parsed while a local's type was dependent cannot be
 * classified as scalar initialization or a constructor call. Keep its
 * parenthesized arguments in a braced-initializer container until substitution,
 * then rebuild the concrete form before semantic analysis/code generation. */
static bool RewriteClonedConcreteLocalDirectInitializer(
    TemplateFunctionBodyClone* clone, VariableDeclarationASTNode* decl,
    Symbol* original, Symbol* replacement) {
  if (clone == NULL || decl == NULL || original == NULL ||
      replacement == NULL || original->type == NULL ||
      replacement->type == NULL ||
      !(TypeContainsTemplateParameter(original->type) ||
        TypeIsClassTemplatePlaceholder(original->type)) ||
      TypeIsClassTemplatePlaceholder(replacement->type) ||
      decl->initializer == NULL ||
      decl->initializer->op != AST_OP(braced_init)) {
    return false;
  }

  ASTNode* root = decl->initializer;
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)root;
  if (!TypeIsStructOrUnion(replacement->type)) {
    if (braced->initializers->length != 1) {
      return false;
    }
    ASTNode* initializer = braced->initializers->value.p[0];
    ASTNode* expression = initializer;
    if (initializer != NULL && initializer->op == AST_OP(expr_init)) {
      ExpressionInitializerASTNode* expr_init =
          (ExpressionInitializerASTNode*)initializer;
      expression = expr_init->expr;
      expr_init->expr = NULL;
    }
    braced->initializers->value.p[0] = NULL;
    ASTNode* parent = root->parent;
    int child_id = root->child_id;
    SourceLocation location = root->location;
    if (expression != NULL) {
      expression->parent = NULL;
    }
    if (initializer != expression) {
      ASTNodeDelete(initializer);
    }
    ASTNodeDelete(root);
    if (TypeIsReference(replacement->type) && expression != NULL) {
      expression->parent = parent;
      expression->child_id = child_id;
      decl->initializer = expression;
      return true;
    }
    ASTNode* target = NewIdentifierASTNode(replacement, location);
    target->flags |= kASTNeedAddress | kASTIsDeclaration;
    decl->initializer =
        NewBinaryASTNode(AST_OP(init), TypeRecordCopy(replacement->type),
                         location, target, expression);
    decl->initializer->parent = parent;
    decl->initializer->child_id = child_id;
    return true;
  }

  // A class deduced from a placeholder is initialized as the primary parse
  // would have: aggregate initialization keeps the braces, a class with
  // constructors gets a constructor call.
  if (TypeIsClassTemplatePlaceholder(original->type)) {
    Struct* deduced = replacement->type->info.struct_info;
    bool user_constructor = false;
    for (StructMember* c = FindCXXConstructor(replacement->type); c != NULL;
         c = c->overload_next) {
      if (c->is_member_function && c->symbol != NULL &&
          !c->symbol->flags.invented) {
        user_constructor = true;
        break;
      }
    }
    bool aggregate = deduced != NULL && deduced->is_aggregate &&
                     !user_constructor;
    if (FindCXXConstructor(replacement->type) == NULL || aggregate) {
      ASTNode* parent = root->parent;
      int child_id = root->child_id;
      SourceLocation location = root->location;
      ASTNode* target = NewIdentifierASTNode(replacement, location);
      target->flags |= kASTNeedAddress | kASTIsDeclaration;
      decl->initializer =
          NewBinaryASTNode(AST_OP(init), TypeRecordCopy(replacement->type),
                           location, target, root);
      decl->initializer->parent = parent;
      decl->initializer->child_id = child_id;
      root->parent = decl->initializer;
      root->child_id = 1;
      return true;
    }
  }

  Vector* actuals = NewVector();
  for (size_t i = 0; i < braced->initializers->length; i++) {
    ASTNode* initializer = braced->initializers->value.p[i];
    ASTNode* actual = initializer;
    if (initializer != NULL && initializer->op == AST_OP(expr_init)) {
      ExpressionInitializerASTNode* expr_init =
          (ExpressionInitializerASTNode*)initializer;
      actual = expr_init->expr;
      expr_init->expr = NULL;
    }
    braced->initializers->value.p[i] = NULL;
    if (actual != NULL) {
      actual->parent = NULL;
      VectorAppend(actuals, actual);
    }
    if (initializer != actual) {
      ASTNodeDelete(initializer);
    }
  }

  ASTNode* parent = root->parent;
  int child_id = root->child_id;
  SourceLocation location = root->location;
  ASTNodeDelete(root);
  decl->initializer = SyntaxNewCXXConstructorCall(
      clone->parser->syntax, replacement, actuals, location);
  if (decl->initializer != NULL) {
    decl->initializer->parent = parent;
    decl->initializer->child_id = child_id;
  }
  return true;
}

static void FinishClonedConstexprDefaultInitializer(
    TemplateFunctionBodyClone* clone, ASTNode* node, Symbol* symbol) {
  VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)node;
  if (decl->initializer != NULL || symbol == NULL) {
    return;
  }
  decl->initializer =
      symbol->flags.is_constexpr || symbol->flags.is_constinit
          ? SyntaxNewCXXConstexprDefaultInitializer(clone->parser->syntax,
                                                    symbol, /*local=*/true)
          : SyntaxNewCXXDefaultConstructorCallIfNeeded(clone->parser->syntax,
                                                       symbol);
  if (decl->initializer != NULL) {
    decl->initializer->parent = node;
    decl->initializer->child_id = 0;
    node->flags &= ~kASTAnalyzed;
    return;
  }
  if (!symbol->flags.is_constexpr) {
    return;
  }
  if (symbol->type != NULL &&
      (TypeIsUnknown(symbol->type) ||
       TypeContainsTemplateParameter(symbol->type))) {
    return;
  }
  SyntaxError(clone->parser->syntax,
              "constexpr variable requires an initializer");
}

static bool RewriteClonedBodySymbolVisitor(ASTNode* node, void* data,
                                           int child_id, VisitorMode mode);
static bool NodeNamesClonedBodySymbol(ASTNode* node, void* data);

// A variable length array's bound (`char buf[n]`) is evaluated when the
// declaration runs, so it has to read this instantiation's locals, not the
// pattern's, which are never initialized.  Substitution leaves a declarator
// without template parameters shared with the pattern, so the bounds are
// rebound on a private copy of the type.
static TypeRecord* RebindClonedLocalVLABounds(TemplateFunctionBodyClone* clone,
                                              TypeRecord* type) {
  bool names_cloned_local = false;
  for (TypeRecord* t = type; t != NULL && !names_cloned_local; t = t->next) {
    names_cloned_local =
        TypeIsVLA(t) && ASTNodeAny(t->info.array.size.vla.size,
                                   NodeNamesClonedBodySymbol, clone);
  }
  if (!names_cloned_local) {
    return type;
  }
  TypeRecord* copy = TypeRecordCloneSpine(type);
  TypeRecordDelete(type);
  for (TypeRecord* t = copy; t != NULL; t = t->next) {
    if (TypeIsVLA(t)) {
      ASTNodeVisit(t->info.array.size.vla.size, RewriteClonedBodySymbolVisitor,
                   0, clone);
    }
  }
  return copy;
}

// A local array bound that names an earlier constexpr local or a static member
// of the class (`char buf[kN]`) stays an expression in the pattern, where kN
// has no value yet.  Fold it against this instantiation's copy.  Declarators
// still shared with the pattern are left alone.
static void FoldClonedLocalArrayBounds(TemplateFunctionBodyClone* clone,
                                       TypeRecord* type, TypeRecord* pattern) {
  bool folded_any = false;
  for (TypeRecord *t = type, *p = pattern; t != NULL && t != p;
       t = t->next, p = p != NULL ? p->next : NULL) {
    if (t->declarator != kDeclArray || !t->info.array.is_dependent_bound ||
        t->info.array.size.vla.size == NULL) {
      continue;
    }
    ASTNode* bound = ASTNodeClone(t->info.array.size.vla.size,
                                  IdentityCloneNode, NULL, NULL);
    ASTNodeVisit(bound, RewriteClonedBodySymbolVisitor, 0, clone);
    ASTNodeVisit(bound, ClearAnalyzedFlagVisitor, 0, NULL);
    bound = AnalyzeExpression(bound);
    int64_t value = 0;
    if (bound != NULL && !DependentExpressionContainsTemplateParameter(bound) &&
        EvaluateIntegerExpression(bound, &value) && value >= 0) {
      t->info.array.size.fixed = (int)value;
      t->info.array.is_dependent_bound = false;
      folded_any = true;
    }
    ASTNodeDelete(bound);
  }
  if (!folded_any) {
    return;
  }
  for (TypeRecord* t = type; t != NULL && t != pattern; t = t->next) {
    t->size = 0;
  }
  TypeRecordCalculateSize(type);
}

static void RetargetClonedThreadLocalIfNeeded(
    TemplateFunctionBodyClone* clone, VariableDeclarationASTNode* decl,
    Symbol* old_symbol, Symbol* replacement) {
  if (clone == NULL || decl == NULL || replacement == NULL ||
      old_symbol == NULL || !replacement->flags.is_local ||
      !StorageIs(replacement->storage, STO(thread)) ||
      decl->initializer == NULL) {
    return;
  }
  RetargetClonedBlockThreadLocal(clone->parser->syntax, decl->initializer,
                                 old_symbol, replacement, &clone->symbol_map);
}

static void CloneTemplateLocalDeclarationSymbol(TemplateFunctionBodyClone* clone,
                                                ASTNode* node) {
  if (node->op != AST_OP(vardecl)) {
    return;
  }
  VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)node;
  Symbol* old_symbol = decl->symbol;
  if (old_symbol == NULL || old_symbol->flags.is_argument) {
    return;
  }
  Symbol* existing = MapFindPointerKey(&clone->symbol_map, old_symbol);
  if (existing != NULL) {
    decl->symbol = existing;
    RewriteTemplateBodyIdentifiers(decl->initializer, &clone->symbol_map);
    ExpandClonedLocalDirectInitializerPack(clone, decl, existing);
    if (RewriteClonedConcreteLocalDirectInitializer(
            clone, decl, old_symbol, existing)) {
      node->flags &= ~kASTAnalyzed;
    }
    if (TypeIsClassTemplatePlaceholder(old_symbol->type)) {
      FixClonedLocalInitNodeType(decl, existing);
    }
    ASTNode* rewritten_initializer =
        SyntaxRewriteCXXCopyInitConstructorIfNeeded(
            clone->parser->syntax, existing, decl->initializer);
    if (rewritten_initializer != decl->initializer) {
      decl->initializer = rewritten_initializer;
      if (decl->initializer != NULL) {
        decl->initializer->parent = node;
        decl->initializer->child_id = 0;
      }
      node->flags &= ~kASTAnalyzed;
    }
    FinishClonedConstexprDefaultInitializer(clone, node, existing);
    if (TypeContainsAuto(existing->type) && decl->initializer != NULL) {
      ASTNodeVisit(decl->initializer, ClearAnalyzedFlagVisitor, 0, NULL);
      node->flags &= ~kASTAnalyzed;
    }
    RetargetClonedThreadLocalIfNeeded(clone, decl, old_symbol, existing);
    return;
  }

  TypeRecord* type =
      SubstituteTemplateBodyType(clone, old_symbol->type);
  RebaseTemplateParameterIndices(type, clone->rebase_template_parameter_base);
  FoldClonedLocalArrayBounds(clone, type, old_symbol->type);
  type = RebindClonedLocalVLABounds(clone, type);
  Symbol* replacement =
      NewSymbol(old_symbol->name.value, type, old_symbol->storage);
  replacement->flags = old_symbol->flags;
  replacement->location = old_symbol->location;
  SymbolSetAlignment(replacement, SymbolAlignment(old_symbol));
  replacement->namespace_ = old_symbol->namespace_;
  replacement->value = old_symbol->value;
  SymbolSetStructuredBindingPackSize(
      replacement, SymbolStructuredBindingPackSize(old_symbol));
  SymbolSetAttributeCopies(replacement, SymbolAttributes(old_symbol));
  SubstituteDependentSymbolAlignment(clone->parser, replacement, clone->args,
                                     clone->rebase_template_parameter_base);

  MapKeyValue kv;
  kv.key.p = old_symbol;
  kv.value.p = replacement;
  MapInsert(&clone->symbol_map, kv);
  decl->symbol = replacement;
  RewriteTemplateBodyIdentifiers(decl->initializer, &clone->symbol_map);
  if (old_symbol->is_constexpr_representable) {
    replacement->is_constexpr_representable = true;
    SymbolMutableExtra(replacement)->constexpr_reference_scope = clone->to_func;
    ASTNodeDelete(SymbolExtraOf(replacement)->constexpr_initializer);
    SymbolMutableExtra(replacement)->constexpr_initializer =
        ASTNodeClone(decl->initializer, IdentityCloneNode, NULL, NULL);
  }
  if ((replacement->flags.is_constexpr ||
       (TypeIsConst(replacement->type) &&
        TypeIsIntegral(replacement->type))) &&
      !TypeIsReference(replacement->type) &&
      !TypeIsPointer(replacement->type) && decl->initializer != NULL) {
    int64_t value = 0;
    ASTNode* expression =
        ConstexprInitializerExpression(decl->initializer);
    // While only the class arguments are bound, `Ov<U, char, short>()` still
    // calls whichever overload the pattern named; evaluating it records that
    // unrelated result as the value of every instantiation's constant.
    bool member_parameters_unbound =
        CloneProducesMemberTemplate(clone) && expression != NULL &&
        DependentExpressionContainsTemplateParameter(expression);
    if (expression != NULL && !member_parameters_unbound &&
        EvaluateIntegerExpression(expression, &value)) {
      replacement->value.ivalue = value;
      replacement->flags.value_set = true;
    } else if (expression != NULL && replacement->flags.is_constexpr &&
               TypeIsIntegral(replacement->type) &&
               !DependentExpressionContainsTemplateParameter(expression) &&
               TryFoldDependentTemplateArgument(clone->parser, expression,
                                                clone->args, &value)) {
      // `constexpr bool trivial = is_trivially_destructible<U>::value;`
      // needs analysis to fold.  Later statements' template arguments
      // (`conditional_t<trivial, char, U>`) are substituted while cloning,
      // before the body is analyzed, and read this value.
      replacement->value.ivalue = value;
      replacement->flags.value_set = true;
    }
    // `constexpr auto element_size = sizeof(typename T::value_type);` is read
    // as a template argument (`WriteRawLittleEndian<element_size>`) before
    // the body is analyzed, so its `auto` must already be the folded type.
    if (replacement->flags.value_set && replacement->flags.is_constexpr &&
        replacement->type != NULL && TypeIsAuto(replacement->type) &&
        expression != NULL && expression->type != NULL &&
        TypeIsIntegral(expression->type) &&
        !TypeContainsTemplateParameter(expression->type) &&
        !TypeContainsAuto(expression->type)) {
      TypeRecord* deduced = TypeRecordCopy(expression->type);
      SetQualifiers(deduced, GetQualifiers(deduced) | kQualConst);
      SymbolSetType(replacement, deduced);
    }
  }
  bool ctad_ok = ResolveClonedTemplateTemplateParameterCTAD(
      clone, decl, old_symbol, replacement);
  ASTNodeSetType(node, replacement->type);
  if (!ctad_ok) {
    node->flags &= ~kASTAnalyzed;
    RetargetClonedThreadLocalIfNeeded(clone, decl, old_symbol, replacement);
    return;
  }
  ExpandClonedLocalDirectInitializerPack(clone, decl, replacement);
  if (RewriteClonedConcreteLocalDirectInitializer(
          clone, decl, old_symbol, replacement)) {
    node->flags &= ~kASTAnalyzed;
  }
  ASTNode* rewritten_initializer =
      SyntaxRewriteCXXCopyInitConstructorIfNeeded(
          clone->parser->syntax, replacement, decl->initializer);
  if (rewritten_initializer != decl->initializer) {
    decl->initializer = rewritten_initializer;
    if (decl->initializer != NULL) {
      decl->initializer->parent = node;
      decl->initializer->child_id = 0;
    }
    node->flags &= ~kASTAnalyzed;
  }
  FinishClonedConstexprDefaultInitializer(clone, node, replacement);
  if (TypeContainsAuto(replacement->type) && decl->initializer != NULL) {
    // The primary template could not deduce this local while its initializer
    // was dependent. Re-analyze the concrete cloned initializer so ordinary
    // auto deduction runs for the instantiated function body.
    ASTNodeVisit(decl->initializer, ClearAnalyzedFlagVisitor, 0, NULL);
    node->flags &= ~kASTAnalyzed;
  }
  RetargetClonedThreadLocalIfNeeded(clone, decl, old_symbol, replacement);
}

/* Clone a compiler temporary whose type was template-dependent: substitute its
 * type and register the original->clone mapping (memoized in symbol_map). */
static Symbol* CloneTemplateDependentTemporarySymbol(
    TemplateFunctionBodyClone* clone, Symbol* old_symbol) {
  if (old_symbol == NULL || !old_symbol->flags.is_temp ||
      old_symbol->type == NULL) {
    return NULL;
  }
  Symbol* existing = MapFindPointerKey(&clone->symbol_map, old_symbol);
  if (existing != NULL) {
    return existing;
  }
  TypeRecord* type =
      SubstituteTemplateBodyType(clone, old_symbol->type);
  RebaseTemplateParameterIndices(type, clone->rebase_template_parameter_base);
  Symbol* replacement =
      NewSymbol(old_symbol->name.value, type, old_symbol->storage);
  replacement->flags = old_symbol->flags;
  replacement->location = old_symbol->location;
  SymbolSetAlignment(replacement, SymbolAlignment(old_symbol));
  replacement->namespace_ = old_symbol->namespace_;
  replacement->value = old_symbol->value;
  SymbolSetStructuredBindingPackSize(
      replacement, SymbolStructuredBindingPackSize(old_symbol));

  MapKeyValue kv;
  kv.key.p = old_symbol;
  kv.value.p = replacement;
  MapInsert(&clone->symbol_map, kv);
  return replacement;
}

static bool StructIsOrIsNestedInClassTemplate(Struct* str) {
  for (; str != NULL; str = str->lexical_parent) {
    if (str->is_template) {
      return true;
    }
  }
  return false;
}

/* The specialization that contains `source_nested`.  A member of the class
 * template constructs that nested class directly.  A member of a sibling
 * nested class does too (`iterator` converting to `const_iterator`): both
 * live in the same primary template, so the lookup owner is the enclosing
 * specialization rather than the sibling being cloned.  The enclosing class
 * may itself be a non-template member of a class template
 * (`Forward<S>::State::Rcvr`). */
static Struct* ClonedNestedConstructorEnclosingTarget(
    TemplateFunctionBodyClone* clone, Struct* source_nested) {
  if (clone == NULL || source_nested == NULL ||
      !StructIsOrIsNestedInClassTemplate(source_nested->lexical_parent) ||
      clone->substitution_source == NULL ||
      clone->substitution_target == NULL) {
    return NULL;
  }
  if (source_nested->lexical_parent == clone->substitution_source) {
    return clone->substitution_target;
  }
  // Walk enclosing classes so `Outer::Inner` can name `Table::InternalTable`.
  Struct* source = clone->substitution_source;
  Struct* target = clone->substitution_target;
  while (source != NULL && target != NULL) {
    if (source->lexical_parent == source_nested->lexical_parent &&
        target->lexical_parent != NULL) {
      return target->lexical_parent;
    }
    source = source->lexical_parent;
    target = target->lexical_parent;
  }
  return NULL;
}

/* `const_iterator(p)` in a member of the primary template names the primary
 * nested class.  Point the callee at the nested class of this specialization
 * so constructor overload resolution builds that specialization's constructor. */
static bool RetargetClonedNestedClassCallee(TemplateFunctionBodyClone* clone,
                                            IdentifierASTNode* callee) {
  if (callee == NULL || callee->symbol == NULL || callee->symbol->type == NULL ||
      !TypeIsStructOrUnion(callee->symbol->type)) {
    return false;
  }
  Struct* nested = callee->symbol->type->info.struct_info;
  // A parameter or local of that class type is not the class name
  // (`SpecifierCount(i)` calls a functor parameter).  Only the class name
  // itself (`const_iterator(p)`) should be retargeted.  The injected class
  // name is not always `tag_symbol`.
  if (nested == NULL || nested->tag_name == NULL ||
      callee->symbol->flags.is_argument || callee->symbol->flags.is_local ||
      callee->symbol->flags.is_temp ||
      !StringEqual(&callee->symbol->name, nested->tag_name->value)) {
    return false;
  }
  Struct* lookup_owner =
      ClonedNestedConstructorEnclosingTarget(clone, nested);
  if (lookup_owner == NULL || nested == NULL || nested->tag_name == NULL) {
    return false;
  }
  StructMember* member = FindStructMember(lookup_owner, nested->tag_name);
  if (member == NULL || member->symbol == NULL || member->symbol->type == NULL ||
      !TypeIsStructOrUnion(member->symbol->type) ||
      member->symbol == callee->symbol) {
    return false;
  }
  callee->symbol = member->symbol;
  ASTNodeSetType((ASTNode*)callee, member->symbol->type);
  return true;
}

static void RetargetClonedNestedConstructorReceiver(
    TemplateFunctionBodyClone* clone, VectorASTNode* call,
    Struct* source_nested_owner) {
  Struct* lookup_owner =
      ClonedNestedConstructorEnclosingTarget(clone, source_nested_owner);
  if (lookup_owner == NULL || source_nested_owner->tag_name == NULL ||
      call == NULL || call->children == NULL || call->children->length == 0) {
    return;
  }
  StructMember* nested_member = FindStructMember(
      lookup_owner, source_nested_owner->tag_name);
  if (nested_member == NULL || nested_member->symbol == NULL ||
      nested_member->symbol->type == NULL ||
      !TypeIsStructOrUnion(nested_member->symbol->type)) {
    return;
  }
  ASTNode* receiver = call->children->value.p[0];
  if (receiver == NULL || receiver->op != AST_OP(address)) {
    return;
  }
  ASTNode* object = ((UnaryASTNode*)receiver)->sub;
  if (object == NULL || object->op != AST_OP(identifier)) {
    return;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)object;
  if (id->symbol == NULL) {
    return;
  }

  Struct* target_nested_owner =
      nested_member->symbol->type->info.struct_info;
  if (id->symbol->flags.is_temp) {
    TypeSubstitutionScope substitution = TypeParserPushTemplateSubstitution(
        clone->parser, source_nested_owner, target_nested_owner);
    Symbol* replacement =
        CloneTemplateDependentTemporarySymbol(clone, id->symbol);
    TypeParserPopTemplateSubstitution(&substitution);
    if (replacement != NULL) {
      id->symbol = replacement;
    }
  }
  ASTNodeSetType(object, nested_member->symbol->type);
  TypeRecord* pointer =
      NewPointerTo(kQualPlain, TypeRecordCopy(nested_member->symbol->type));
  ASTNodeSetType(receiver, pointer);
}

/* Like SubstituteTemplateArgumentVectorForTypes but additionally rebases the
 * parameter indices of the produced arguments by `rebase_base` (for nested /
 * member template instantiations). */
static bool IsIdentifierPackExpansion(ASTNode* node) {
  if (node == NULL || (node->flags & kASTPackExpansion) == 0 ||
      node->op != AST_OP(identifier)) {
    return false;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  return id->symbol != NULL && id->symbol->flags.is_parameter_pack;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  Symbol* symbol;
  bool multiple_packs;
} PackExpansionExpressionSearch;

static bool FindPackExpansionExpressionSymbol(ASTNode* node, void* data,
                                              int child_id,
                                              VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  PackExpansionExpressionSearch* search = data;
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol == NULL || !id->symbol->flags.is_parameter_pack ||
      (MapFindPointerKey(&search->clone->pack_symbol_map, id->symbol) == NULL &&
       MapFindPointerKey(&search->clone->symbol_map, id->symbol) == NULL)) {
    return true;
  }
  if (search->symbol != NULL && search->symbol != id->symbol) {
    Vector* first = MapFindPointerKey(&search->clone->pack_symbol_map,
                                      search->symbol);
    Vector* next =
        MapFindPointerKey(&search->clone->pack_symbol_map, id->symbol);
    if (first == NULL || next == NULL || first->length != next->length) {
      search->multiple_packs = true;
    }
    return true;
  }
  search->symbol = id->symbol;
  return true;
}

/* Find a parameter-pack symbol referenced inside a pack-expansion pattern.
 * Multiple function packs are supported when their concrete lengths match;
 * `multiple_packs` reports a length mismatch. */
static Symbol* PackExpansionExpressionSymbol(TemplateFunctionBodyClone* clone,
                                             ASTNode* node,
                                             bool* multiple_packs) {
  PackExpansionExpressionSearch search = {0};
  search.clone = clone;
  ASTNodeVisit(node, FindPackExpansionExpressionSymbol, 0, &search);
  if (multiple_packs != NULL) {
    *multiple_packs = search.multiple_packs;
  }
  return search.symbol;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  Vector symbols;
} PackExpansionFunctionPacks;

static bool CollectPackExpansionFunctionPacks(ASTNode* node, void* data,
                                              int child_id,
                                              VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  PackExpansionFunctionPacks* packs = data;
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  if (symbol == NULL || !symbol->flags.is_parameter_pack ||
      MapFindPointerKey(&packs->clone->pack_symbol_map, symbol) == NULL) {
    return true;
  }
  for (size_t i = 0; i < packs->symbols.length; i++) {
    if (packs->symbols.value.p[i] == symbol) {
      return true;
    }
  }
  VectorAppend(&packs->symbols, symbol);
  return true;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  int pack_index;
  size_t pack_length;
  bool multiple_packs;
} TemplateArgumentPackExpressionSearch;

// Explicit arguments sit on the identifier or on the member name, which
// can still be a string before member lookup.
static Vector* ExplicitTemplateArgumentsOf(ASTNode* node) {
  if (node->op == AST_OP(identifier)) {
    return ((IdentifierASTNode*)node)->template_arguments;
  }
  if (node->op == AST_OP(structmember)) {
    return ((StructMemberASTNode*)node)->template_arguments;
  }
  return node->op == AST_OP(string)
             ? ((ConstantASTNode*)node)->template_arguments
             : NULL;
}

static bool FindTemplateArgumentPackExpression(ASTNode* node, void* data,
                                               int child_id,
                                               VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  Vector* template_arguments = ExplicitTemplateArgumentsOf(node);
  TemplateArgumentPackExpressionSearch* search = data;
  for (size_t i = 0; template_arguments != NULL &&
                     i < template_arguments->length; i++) {
    int pack_index = -1;
    size_t pack_length = 0;
    if (!FindPackExpansionInTemplateArgument(
            template_arguments->value.p[i], search->clone->args,
            &pack_index, &pack_length)) {
      continue;
    }
    if (search->pack_index >= 0 && search->pack_index != pack_index) {
      if (search->pack_length != pack_length) {
        search->multiple_packs = true;
      }
      continue;
    }
    search->pack_index = pack_index;
    search->pack_length = pack_length;
  }
  return true;
}

static bool PackExpansionTemplateArgumentInfo(
    TemplateFunctionBodyClone* clone, ASTNode* node, size_t* pack_length,
    bool* multiple_packs) {
  TemplateArgumentPackExpressionSearch search = {
      .clone = clone,
      .pack_index = -1,
      .pack_length = 0,
      .multiple_packs = false,
  };
  ASTNodeVisit(node, FindTemplateArgumentPackExpression, 0, &search);
  if (pack_length != NULL) {
    *pack_length = search.pack_length;
  }
  if (multiple_packs != NULL) {
    *multiple_packs = search.multiple_packs;
  }
  return search.pack_index >= 0;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  bool found;
} UnresolvedPackSearch;

static bool FindUnresolvedPackIdentifier(ASTNode* node, void* data,
                                         int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return !((UnresolvedPackSearch*)data)->found;
  }
  UnresolvedPackSearch* search = data;
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol != NULL && id->symbol->flags.is_parameter_pack &&
      MapFindPointerKey(&search->clone->pack_symbol_map, id->symbol) == NULL) {
    search->found = true;
  }
  // `std::declval<Args>()...` in a member function template's signature
  // names the member's own type pack, which is not among the enclosing class
  // arguments being substituted.
  for (size_t i = 0;
       id->template_arguments != NULL && i < id->template_arguments->length;
       i++) {
    TemplateArgument* arg = id->template_arguments->value.p[i];
    int pack_index = -1;
    size_t pack_length = 0;
    if (arg != NULL && arg->references_parameter_pack &&
        !arg->is_pack_expansion &&
        !FindPackExpansionInTemplateArgument(arg, search->clone->args,
                                             &pack_index, &pack_length)) {
      search->found = true;
    }
  }
  return !((UnresolvedPackSearch*)data)->found;
}

/* True if `node` (a pack-expansion pattern) still references a parameter pack
 * that this clone does not resolve: its pack symbol is not in the clone's
 * pack_symbol_map, so it belongs to a not-yet-instantiated nested/member
 * template (e.g. a variadic member template's pack while its enclosing class
 * template is being instantiated). Such a pattern must retain its
 * kASTPackExpansion marker for the later member-template instantiation. */
static bool ClonePatternReferencesUnresolvedPack(TemplateFunctionBodyClone* clone,
                                                 ASTNode* node) {
  UnresolvedPackSearch search;
  search.clone = clone;
  search.found = false;
  ASTNodeVisit(node, FindUnresolvedPackIdentifier, 0, &search);
  // The member's own packs are renumbered onto the class's indices, so the
  // search above can mistake `get<I>` for the class pack at index 0.
  return search.found || ClonePatternExpandsMemberTemplateOwnPack(clone, node);
}

/* The clone that substitutes only the enclosing class arguments into a member
 * function template renumbers the member's own parameters from zero, so they
 * collide with the enclosing ones: Abseil's `raw_hash_set<Policy, Params...>`
 * has the `Params` pack at index 1, where `template <class K, class... Args>`
 * has `Args`.  Those indices must not be resolved against `clone->args`. */
static bool CloneSubstitutesEnclosingArgumentsOnly(
    TemplateFunctionBodyClone* clone) {
  return clone != NULL && clone->parser != NULL &&
         clone->parser->substituting_enclosing_template_arguments_only &&
         clone->rebase_template_parameter_base > 0 &&
         clone->from_func != NULL && TypeIsFunction(clone->from_func) &&
         FunctionExtraOf(&clone->from_func->info.function)
                 ->template_parameters.length > 0;
}

/* Template parameter names cannot be redeclared in a nested scope, so a
 * parameter named like one of the member template's own parameters is that
 * parameter. */
static bool CloneMemberTemplateOwnsParameterName(
    TemplateFunctionBodyClone* clone, const char* name, bool packs_only) {
  if (name == NULL || !CloneSubstitutesEnclosingArgumentsOnly(clone)) {
    return false;
  }
  const Vector* params =
      &FunctionExtraOf(&clone->from_func->info.function)->template_parameters;
  for (size_t i = 0; i < params->length; i++) {
    TemplateParameter* param = params->value.p[i];
    if (param != NULL && (param->is_parameter_pack || !packs_only) &&
        param->name.value != NULL && strcmp(param->name.value, name) == 0) {
      return true;
    }
  }
  return false;
}

/* `index` has been rebased: the enclosing class's parameters are substituted,
 * so a parameter index left in a cloned node is the member template's own. */
static bool CloneMemberTemplateOwnsRebasedPackIndex(
    TemplateFunctionBodyClone* clone, int index) {
  if (index < 0 || !CloneSubstitutesEnclosingArgumentsOnly(clone)) {
    return false;
  }
  const Vector* params =
      &FunctionExtraOf(&clone->from_func->info.function)->template_parameters;
  for (size_t i = 0; i < params->length; i++) {
    TemplateParameter* param = params->value.p[i];
    if (param != NULL &&
        param->index - clone->rebase_template_parameter_base == index) {
      return param->is_parameter_pack;
    }
  }
  return false;
}

static bool TypeNamesMemberTemplateOwnParameter(
    TemplateFunctionBodyClone* clone, TypeRecord* type, bool packs_only) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    int index = -1;
    if (TypeIsTemplateParameterPlaceholder(t, &index) &&
        TypeDependentOf(t)->template_parameter_name != NULL &&
        CloneMemberTemplateOwnsParameterName(
            clone, TypeDependentOf(t)->template_parameter_name->value,
            packs_only)) {
      return true;
    }
    for (size_t i = 0;
         t->template_arguments != NULL && i < t->template_arguments->length;
         i++) {
      TemplateArgument* arg = t->template_arguments->value.p[i];
      if (arg != NULL &&
          TypeNamesMemberTemplateOwnParameter(clone, arg->type, packs_only)) {
        return true;
      }
    }
  }
  return false;
}

static bool FindMemberTemplateOwnPack(ASTNode* node, void* data, int child_id,
                                      VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return !((UnresolvedPackSearch*)data)->found;
  }
  UnresolvedPackSearch* search = data;
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol != NULL && id->symbol->flags.is_parameter_pack &&
      (id->symbol->flags.is_template_parameter
           ? CloneMemberTemplateOwnsParameterName(
                 search->clone, id->symbol->name.value, true)
           : MapFindPointerKey(&search->clone->pack_symbol_map,
                               id->symbol) == NULL)) {
    search->found = true;
    return false;
  }
  for (size_t i = 0;
       id->template_arguments != NULL && i < id->template_arguments->length;
       i++) {
    TemplateArgument* arg = id->template_arguments->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if (arg->kind == kTemplateParameterNonType) {
      // `std::get<I>(t)...`: `type` is the value's type; the parameter is
      // named by its index, already rebased by the clone.
      if (CloneMemberTemplateOwnsRebasedPackIndex(
              search->clone, arg->template_parameter_index)) {
        search->found = true;
      }
    } else if (TypeNamesMemberTemplateOwnParameter(search->clone, arg->type,
                                                   true)) {
      search->found = true;
    }
    if (search->found) {
      return false;
    }
    if (arg->dependent_expr != NULL &&
        !ASTNodeVisit(arg->dependent_expr, FindMemberTemplateOwnPack, 0,
                      search)) {
      return false;
    }
  }
  return !((UnresolvedPackSearch*)data)->found;
}

/* True if `node`, a pack-expansion pattern in a member function template body
 * being cloned with only the enclosing class arguments, expands one of the
 * member template's own packs.  It stays a pattern until the member template
 * itself is instantiated. */
static bool ClonePatternExpandsMemberTemplateOwnPack(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (!CloneSubstitutesEnclosingArgumentsOnly(clone)) {
    return false;
  }
  UnresolvedPackSearch search;
  search.clone = clone;
  search.found = false;
  ASTNodeVisit(node, FindMemberTemplateOwnPack, 0, &search);
  return search.found;
}

/* If `node` is (optionally cast/unary-wrapped) member access
 * `recv.name`/`recv->name` naming a captured field, return that access node;
 * otherwise NULL. Used to expand lambda capture packs stored as synthetic
 * struct members.  Patterns like `static_cast<T&&>(xs)...` must peel the cast
 * so the captured pack field can still be found and expanded. */
static ASTNode* LambdaCapturePackMemberAccess(ASTNode* node) {
  while (node != NULL) {
    if (node->op == AST_OP(cast)) {
      node = ((CastASTNode*)node)->expr;
      continue;
    }
    if (node->op == AST_OP(contents) || node->op == AST_OP(address) ||
        node->op == AST_OP(plus) || node->op == AST_OP(minus) ||
        node->op == AST_OP(not)) {
      node = ((UnaryASTNode*)node)->sub;
      continue;
    }
    break;
  }
  if (node == NULL || (node->op != AST_OP(arrow) &&
                       node->op != AST_OP(dot))) {
    return NULL;
  }
  BinaryASTNode* access = (BinaryASTNode*)node;
  if (access->right == NULL ||
      (access->right->op != AST_OP(string) &&
       access->right->op != AST_OP(structmember))) {
    return NULL;
  }
  return node;
}

/* Return the field name of a lambda-capture-pack member access, or NULL. */
static const char* LambdaCapturePackMemberName(ASTNode* node) {
  ASTNode* access_node = LambdaCapturePackMemberAccess(node);
  if (access_node == NULL) {
    return NULL;
  }
  BinaryASTNode* access = (BinaryASTNode*)access_node;
  if (access->right->op == AST_OP(string)) {
    ConstantASTNode* name = (ConstantASTNode*)access->right;
    return name->value.string != NULL ? name->value.string->value : NULL;
  }
  StructMemberASTNode* member = (StructMemberASTNode*)access->right;
  return member->member != NULL && member->member->symbol != NULL
             ? member->member->symbol->name.value
             : NULL;
}

/* Return the closure struct on the receiver side of a lambda-capture-pack
 * member access (looking through a pointer), or NULL.  When the access has not
 * yet been typed (common while cloning a body before re-analysis), fall back to
 * `fallback_owner` -- typically the call operator's cxx_member_owner, i.e. the
 * closure whose pack field was expanded into synthetic `$packN` elements. */
static Struct* LambdaCapturePackReceiverStruct(ASTNode* node,
                                               Struct* fallback_owner) {
  ASTNode* access_node = LambdaCapturePackMemberAccess(node);
  if (access_node == NULL) {
    return NULL;
  }
  BinaryASTNode* access = (BinaryASTNode*)access_node;
  TypeRecord* receiver_type = access->left != NULL ? access->left->type : NULL;
  if (receiver_type != NULL && TypeIsPointer(receiver_type)) {
    receiver_type = receiver_type->next;
  }
  if (receiver_type != NULL && TypeIsStructOrUnion(receiver_type)) {
    return receiver_type->info.struct_info;
  }
  if (access->left != NULL && access->left->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)access->left;
    if (id->symbol != NULL && id->symbol->type != NULL) {
      TypeRecord* sym_type = id->symbol->type;
      if (TypeIsPointer(sym_type)) {
        sym_type = sym_type->next;
      }
      if (sym_type != NULL && TypeIsStructOrUnion(sym_type)) {
        return sym_type->info.struct_info;
      }
    }
  }
  return fallback_owner;
}

/* Return the synthetic per-element fields (`base$pack0`, `base$pack1`, ...) of
 * a captured pack member, in declaration order, for expanding `field...`. */
static Vector* LambdaCapturePackFieldReplacements(ASTNode* node,
                                                  Struct* fallback_owner) {
  const char* base_name = LambdaCapturePackMemberName(node);
  Struct* receiver = LambdaCapturePackReceiverStruct(node, fallback_owner);
  if (base_name == NULL || receiver == NULL) {
    return NULL;
  }
  Vector* replacements = NewVector();
  for (size_t i = 0; i < receiver->members.length; i++) {
    StructMember* member = receiver->members.value.p[i];
    if (member == NULL || member->symbol == NULL) {
      continue;
    }
    if (LambdaCapturePackElementMatches(member->symbol->name.value,
                                        base_name)) {
      VectorAppend(replacements, member);
    }
  }
  return replacements;
}

typedef struct {
  Struct* owner;
  ASTNode* found;
} LambdaCapturePackAccessSearch;

static bool FindLambdaCapturePackAccessVisitor(ASTNode* node, void* data,
                                               int child_id, VisitorMode mode) {
  (void)child_id;
  LambdaCapturePackAccessSearch* search = data;
  if (mode != kVisitPreChildren || search->found != NULL ||
      LambdaCapturePackMemberAccess(node) != node) {
    return ((LambdaCapturePackAccessSearch*)data)->found == NULL;
  }
  Vector* fields = LambdaCapturePackFieldReplacements(node, search->owner);
  if (fields != NULL && fields->length > 0) {
    search->found = node;
  }
  if (fields != NULL) {
    VectorDelete(fields);
  }
  return ((LambdaCapturePackAccessSearch*)data)->found == NULL;
}

/* The captured-pack member access a pack-expansion pattern expands over.  It
 * is usually the pattern itself (`xs...`, `static_cast<T&&>(xs)...`), but may
 * be an argument of a call in the pattern (`std::forward<Args>(args)...`). */
static ASTNode* LambdaCapturePackPatternAccess(ASTNode* pattern,
                                               Struct* owner) {
  if (pattern == NULL || LambdaCapturePackMemberAccess(pattern) != NULL ||
      (pattern->flags & kASTPackExpansion) == 0) {
    return pattern;
  }
  LambdaCapturePackAccessSearch search = {owner, NULL};
  ASTNodeVisit(pattern, FindLambdaCapturePackAccessVisitor, 0, &search);
  return search.found != NULL ? search.found : pattern;
}

/* Determine how many elements a captured pack field expands to, from the
 * length of the corresponding template argument pack. */
static bool LambdaCapturePackFieldArgumentLength(ASTNode* node, Vector* args,
                                                 size_t* length,
                                                 Struct* fallback_owner) {
  const char* base_name = LambdaCapturePackMemberName(node);
  Struct* receiver = LambdaCapturePackReceiverStruct(node, fallback_owner);
  if (base_name == NULL || receiver == NULL || length == NULL) {
    return false;
  }
  String name;
  StringInit(&name, base_name);
  StructMember* member = FindStructMember(receiver, &name);
  StringDestruct(&name);
  if (member == NULL || member->symbol == NULL ||
      !member->symbol->flags.is_parameter_pack) {
    return false;
  }
  int pack_index = FirstTemplateParameterIndexInType(member->symbol->type);
  if (pack_index < 0 || args == NULL || (size_t)pack_index >= args->length) {
    return false;
  }
  TemplateArgument* pack = args->value.p[pack_index];
  if (pack == NULL || pack->pack_arguments == NULL) {
    return false;
  }
  *length = pack->pack_arguments->length;
  return true;
}

/* Parameters for replacing, within one expanded pack element, references to a
 * pack symbol `from` with the element-specific symbol `to` (or pack-mapped
 * symbol at `element_index`). */
typedef struct {
  TemplateFunctionBodyClone* clone;
  Symbol* from;
  Symbol* to;
  size_t element_index;
} ReplacePackIdentifierData;

static Symbol* PackSourceForReplacement(TemplateFunctionBodyClone* clone,
                                        Symbol* replacement);

static bool InstantiateClonedFunctionTemplateCallVisitor(ASTNode* node,
                                                        void* data,
                                                        int child_id,
                                                        VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPostChildren || node == NULL) {
    return true;
  }
  InstantiateClonedFunctionTemplateCall(data, node);
  return true;
}

/* Substitute explicit template arguments for one element of a pack
 * expansion.  An argument naming the expanded pack takes element
 * `replace->element_index`; others take the clone's arguments.  Returns true
 * when a pack element was substituted. */
static bool SubstitutePackElementTemplateArguments(
    ReplacePackIdentifierData* replace, Vector** template_arguments) {
  Vector* original = *template_arguments;
  TemplateFunctionBodyClone* clone = replace->clone;
  int pack_index = -1;
  size_t pack_length = 0;
  Vector* template_args_for_substitution = original;
  Vector* rebased_template_args = NULL;
  int substitution_rebase_base = clone->rebase_template_parameter_base;
  for (size_t i = 0; i < original->length; i++) {
    if (FindPackExpansionInTemplateArgument(original->value.p[i], clone->args,
                                            &pack_index, &pack_length)) {
      break;
    }
  }
  if (pack_index < 0 && clone->rebase_template_parameter_base > 0) {
    rebased_template_args = TemplateArgumentVectorCopy(original);
    RebaseTemplateArgumentVectorParameterIndices(
        rebased_template_args, clone->rebase_template_parameter_base);
    for (size_t i = 0; i < rebased_template_args->length; i++) {
      if (FindPackExpansionInTemplateArgument(
              rebased_template_args->value.p[i], clone->args, &pack_index,
              &pack_length)) {
        template_args_for_substitution = rebased_template_args;
        substitution_rebase_base = 0;
        break;
      }
    }
  }
  Vector* concrete_args = NULL;
  bool substituted_pack_element = false;
  if (pack_index >= 0 && (size_t)pack_index < clone->args->length) {
    TemplateArgument* pack = clone->args->value.p[pack_index];
    if (pack != NULL && pack->pack_arguments != NULL &&
        replace->element_index < pack->pack_arguments->length) {
      Vector* element_args = TemplateArgumentVectorCopyWithPackElement(
          clone->args, pack_index,
          pack->pack_arguments->value.p[replace->element_index]);
      concrete_args = SubstituteTemplateArgumentVector(
          clone->parser, template_args_for_substitution, element_args,
          substitution_rebase_base);
      VectorDeleteWithContents(element_args,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
      substituted_pack_element = true;
    }
  }
  if (rebased_template_args != NULL) {
    VectorDeleteWithContents(rebased_template_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  if (!substituted_pack_element) {
    concrete_args = SubstituteTemplateArgumentVector(
        clone->parser, original, clone->args,
        clone->rebase_template_parameter_base);
  }
  VectorDeleteWithContents(original,
                           (VectorElementDestructor)TemplateArgumentDelete,
                           /*free_element=*/false);
  *template_arguments = concrete_args;
  return substituted_pack_element;
}

/* Visitor that materializes one element of a pack expansion in a cloned body:
 * clears the pack-expansion flag, substitutes explicit template arguments (on
 * identifiers and accessed member templates) for this element, rewrites
 * pack-symbol references to the element's symbol, and substitutes
 * pack-dependent cast types. Invoked once per element index while expanding
 * `pattern...`. */
static bool ReplacePackIdentifierVisitor(ASTNode* node, void* data,
                                         int child_id, VisitorMode mode) {
  (void)child_id;
  if (node != NULL) {
    node->flags &= ~kASTPackExpansion;
  }
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  ReplacePackIdentifierData* replace = data;
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    bool repaired_direct_pack_template_argument = false;
    if (replace->clone != NULL && id->template_arguments != NULL &&
        id->template_arguments->length == 1 && node->parent != NULL &&
        node->parent->op == AST_OP(call) &&
        ((VectorASTNode*)node->parent)->left == node) {
      VectorASTNode* parent_call = (VectorASTNode*)node->parent;
      ASTNode* first_actual =
          parent_call->children != NULL && parent_call->children->length > 0
              ? parent_call->children->value.p[0]
              : NULL;
      Symbol* actual_pack =
          first_actual != NULL && first_actual->op == AST_OP(identifier)
              ? ((IdentifierASTNode*)first_actual)->symbol
              : NULL;
      Symbol* actual_pack_source =
          PackSourceForReplacement(replace->clone, actual_pack);
      int pack_index =
          replace->from != NULL
              ? FirstTemplateParameterIndexInType(replace->from->type)
              : -1;
      if (pack_index >= (int)replace->clone->args->length &&
          replace->clone->rebase_template_parameter_base > 0) {
        pack_index -= replace->clone->rebase_template_parameter_base;
      }
      TemplateArgument* pack =
          (actual_pack == replace->from ||
           actual_pack_source == replace->from) &&
                  pack_index >= 0 &&
                  (size_t)pack_index < replace->clone->args->length
              ? replace->clone->args->value.p[pack_index]
              : NULL;
      TemplateArgument* element =
          pack != NULL && pack->pack_arguments != NULL &&
                  replace->element_index < pack->pack_arguments->length
              ? pack->pack_arguments->value.p[replace->element_index]
              : NULL;
      if (element != NULL) {
        VectorDeleteWithContents(
            id->template_arguments,
            (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
        id->template_arguments = NewVector();
        VectorAppend(id->template_arguments, TemplateArgumentCopy(element));
        repaired_direct_pack_template_argument = true;
      }
    }
    if (replace->clone != NULL && id->template_arguments != NULL &&
        !repaired_direct_pack_template_argument &&
        SubstitutePackElementTemplateArguments(replace,
                                               &id->template_arguments) &&
        id->symbol != NULL && TypeIsFunction(id->symbol->type) &&
        id->symbol->type->info.function.template_origin != NULL) {
      id->symbol = id->symbol->type->info.function.template_origin;
    }
    if (id->symbol != NULL && TypeIsFunction(id->symbol->type) &&
        id->symbol->type->info.function.template_origin != NULL &&
        node->parent != NULL && node->parent->op == AST_OP(call) &&
        ((VectorASTNode*)node->parent)->left == node) {
      id->symbol = id->symbol->type->info.function.template_origin;
      ASTNodeSetType(node, id->symbol->type);
      node->flags &= ~kASTAnalyzed;
      node->parent->flags &= ~kASTAnalyzed;
    }
    if (replace->from != NULL && id->symbol == replace->from) {
      id->symbol = replace->to;
      ASTNodeSetType(node, TypeIsReference(replace->to->type)
                               ? replace->to->type->next
                               : replace->to->type);
      node->value_category = kValueCategoryLvalue;
    } else if (replace->clone != NULL && id->symbol != NULL) {
      Vector* replacements = MapFindPointerKey(&replace->clone->pack_symbol_map,
                                               id->symbol);
      if (replacements != NULL &&
          replace->element_index < replacements->length) {
        Symbol* replacement = replacements->value.p[replace->element_index];
        if (replacement != NULL) {
          id->symbol = replacement;
          ASTNodeSetType(node, TypeIsReference(replacement->type)
                                   ? replacement->type->next
                                   : replacement->type);
          node->value_category = kValueCategoryLvalue;
        }
      }
    }
  }
  // `this->template Check<T>()...`: the member template's arguments wait on
  // the StructMember (or unresolved name) node for this per-element slice.
  if (replace->clone != NULL) {
    Vector** member_template_args = NULL;
    if (node->op == AST_OP(structmember)) {
      member_template_args = &((StructMemberASTNode*)node)->template_arguments;
    } else if (node->op == AST_OP(string)) {
      member_template_args = &((ConstantASTNode*)node)->template_arguments;
    }
    if (member_template_args != NULL && *member_template_args != NULL) {
      SubstitutePackElementTemplateArguments(replace, member_template_args);
    }
  }
  // `sizeof(T)` in `(f<T>() * sizeof(T))...` measures this slice's element.
  if ((node->op == AST_OP(sizeof) || node->op == AST_OP(alignof)) &&
      replace->clone != NULL) {
    SizeofASTNode* size = (SizeofASTNode*)node;
    int pack_index = -1;
    size_t pack_length = 0;
    if (size->is_pack_size || size->type_operand == NULL ||
        !FindPackExpansionInType(size->type_operand, replace->clone->args,
                                 &pack_index, &pack_length)) {
      return true;
    }
    if (pack_length > 0 && replace->element_index >= pack_length) {
      SyntaxError(replace->clone->parser->syntax,
                  "pack expansion argument packs have different lengths");
      return true;
    }
    TypeRecord* operand = SubstituteTemplateParametersForPackElement(
        replace->clone->parser, size->type_operand, replace->clone->args,
        pack_index, replace->element_index);
    RebaseTemplateParameterIndices(
        operand, replace->clone->rebase_template_parameter_base);
    TypeRecordIncRef(operand);
    TypeRecordDelete(size->type_operand);
    size->type_operand = operand;
    TypeRecord* measured = operand;
    if (CompilerIsCXX() && TypeIsReference(measured)) {
      measured = measured->next;
    }
    TypeRecordCalculateSize(measured);
    size->base.value.ivalue = node->op == AST_OP(alignof)
                                  ? TypeRecordAlignment(measured)
                                  : measured->size;
    return true;
  }
  if (node->op != AST_OP(cast) || replace->clone == NULL) {
    return true;
  }
  CastASTNode* cast = (CastASTNode*)node;
  if (!TypeContainsTemplateParameter(cast->cast_type) &&
      !(replace->clone->from_owner != NULL &&
        replace->clone->to_owner != NULL &&
        replace->clone->from_owner != replace->clone->to_owner &&
        TypeChainReferencesStruct(cast->cast_type,
                                  replace->clone->from_owner))) {
    return true;
  }
  int pack_index = -1;
  size_t pack_length = 0;
  TypeRecord* cast_type = NULL;
  if (FindPackExpansionInType(cast->cast_type, replace->clone->args,
                              &pack_index, &pack_length)) {
    if (pack_length > 0 && replace->element_index >= pack_length) {
      SyntaxError(replace->clone->parser->syntax,
                  "pack expansion argument packs have different lengths");
      return true;
    }
    cast_type = SubstituteTemplateParametersForPackElement(
        replace->clone->parser, cast->cast_type, replace->clone->args,
        pack_index, replace->element_index);
  } else {
    cast_type = SubstituteTemplateParameters(replace->clone->parser,
                                             cast->cast_type,
                                             replace->clone->args);
  }
  RebaseTemplateParameterIndices(
      cast_type, replace->clone->rebase_template_parameter_base);
  TypeRecordCalculateSize(cast_type);
  TypeRecordDelete(cast->cast_type);
  cast->cast_type = cast_type;
  TypeRecordIncRef(cast->cast_type);
  if (TypeIsReference(cast_type)) {
    ASTNodeSetType(node, cast_type->next);
    node->value_category =
        cast_type->declarator == kDeclRValueReference
            ? kValueCategoryXvalue
            : kValueCategoryLvalue;
  } else {
    ASTNodeSetType(node, cast_type);
  }
  return true;
}

typedef struct {
  Symbol* replacement;
  Symbol* source_pack;
} PackReplacementSearch;

static void FindPackSourceForReplacement(MapKeyValue* kv, void* data) {
  PackReplacementSearch* search = data;
  Vector* replacements = kv != NULL ? kv->value.p : NULL;
  for (size_t i = 0;
       search->source_pack == NULL && replacements != NULL &&
       i < replacements->length; i++) {
    Symbol* candidate = replacements->value.p[i];
    if (candidate == search->replacement ||
        (candidate != NULL && search->replacement != NULL &&
         strcmp(candidate->name.value, search->replacement->name.value) == 0)) {
      search->source_pack = kv->key.p;
    }
  }
}

static Symbol* PackSourceForReplacement(TemplateFunctionBodyClone* clone,
                                        Symbol* replacement) {
  if (clone == NULL || replacement == NULL) {
    return NULL;
  }
  PackReplacementSearch search = {
      .replacement = replacement,
      .source_pack = NULL,
  };
  MapTraverse(&clone->pack_symbol_map, FindPackSourceForReplacement, &search);
  return search.source_pack;
}

/* Visitor for the special case of a pack used in a non-expansion context where
 * exactly one element is expected (e.g. a single-element pack): substitute the
 * identifier's template arguments and bind to the concrete instantiation. */
static bool ReplaceSingleElementPackIdentifierVisitor(ASTNode* node, void* data,
                                                      int child_id,
                                                      VisitorMode mode) {
  (void)child_id;
  TemplateFunctionBodyClone* clone = data;
  if (mode == kVisitPostChildren && node != NULL) {
    // Drop the pack-expansion marker only once the pack is resolved in this
    // clone.  A pattern still referencing a pack that this clone does not
    // resolve belongs to a not-yet-instantiated nested/member template (e.g. a
    // variadic member template of a class template during class instantiation)
    // and must keep its marker so the later member-template instantiation can
    // expand it.
    if ((node->flags & kASTPackExpansion) == 0 ||
        !ClonePatternReferencesUnresolvedPack(clone, node)) {
      node->flags &= ~kASTPackExpansion;
    }
    return true;
  }
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->template_arguments != NULL &&
      !ASTNodeWithinUnresolvedPackExpansion(clone, node) &&
      !CloneProducesMemberTemplate(clone)) {
    int pack_index = -1;
    size_t pack_length = 0;
    Vector* template_args_for_substitution = id->template_arguments;
    Vector* rebased_template_args = NULL;
    int substitution_rebase_base =
        clone->rebase_template_parameter_base;
    for (size_t i = 0; i < id->template_arguments->length; i++) {
      if (FindPackExpansionInTemplateArgument(
              id->template_arguments->value.p[i], clone->args, &pack_index,
              &pack_length)) {
        break;
      }
    }
    VectorASTNode* parent_call =
        node->parent != NULL && node->parent->op == AST_OP(call)
            ? (VectorASTNode*)node->parent
            : NULL;
    ASTNode* first_actual =
        parent_call != NULL && parent_call->children != NULL &&
                parent_call->children->length > 0
            ? parent_call->children->value.p[0]
            : NULL;
    Symbol* actual_replacement =
        first_actual != NULL && first_actual->op == AST_OP(identifier)
            ? ((IdentifierASTNode*)first_actual)->symbol
            : NULL;
    Symbol* actual_source_pack =
        PackSourceForReplacement(clone, actual_replacement);
    if (pack_index < 0 && id->template_arguments->length == 1 &&
        id->symbol != NULL && TypeIsFunction(id->symbol->type) &&
        actual_source_pack != NULL &&
        (id->symbol->flags.is_template ||
         id->symbol->type->info.function.template_origin != NULL)) {
      // The actual's pack names its own parameter (`Args... args`); another
      // single-element pack (`Acts...`) must not supply `forward<Args>`.
      int source_index = FirstTemplateParameterIndexInType(actual_source_pack->type);
      if (source_index >= (int)clone->args->length &&
          clone->rebase_template_parameter_base > 0) {
        source_index -= clone->rebase_template_parameter_base;
      }
      if (source_index >= 0 && (size_t)source_index < clone->args->length) {
        TemplateArgument* pack = clone->args->value.p[source_index];
        if (pack != NULL && pack->pack_arguments != NULL &&
            pack->pack_arguments->length == 1) {
          pack_index = source_index;
        }
      }
      for (size_t i = 0; source_index < 0 && i < clone->args->length; i++) {
        TemplateArgument* pack = clone->args->value.p[i];
        if (pack != NULL && pack->pack_arguments != NULL &&
            pack->pack_arguments->length == 1) {
          pack_index = (int)i;
          break;
        }
      }
    }
    if (pack_index < 0 && clone->rebase_template_parameter_base > 0) {
      rebased_template_args =
          TemplateArgumentVectorCopy(id->template_arguments);
      RebaseTemplateArgumentVectorParameterIndices(
          rebased_template_args, clone->rebase_template_parameter_base);
      for (size_t i = 0; i < rebased_template_args->length; i++) {
        if (FindPackExpansionInTemplateArgument(
                rebased_template_args->value.p[i], clone->args, &pack_index,
                &pack_length)) {
          template_args_for_substitution = rebased_template_args;
          substitution_rebase_base = 0;
          break;
        }
      }
    }
    if (pack_index >= 0 && (size_t)pack_index < clone->args->length) {
      Vector* element_args = NULL;
      TemplateArgument* pack = clone->args->value.p[pack_index];
      if (pack != NULL && pack->pack_arguments != NULL &&
          pack->pack_arguments->length == 1) {
        element_args = TemplateArgumentVectorCopyWithPackElement(
            clone->args, pack_index, pack->pack_arguments->value.p[0]);
      }
      Vector* concrete_args = NULL;
      bool use_single_pack_element =
          actual_source_pack != NULL &&
          id->template_arguments->length == 1 && pack != NULL &&
          pack->pack_arguments != NULL && pack->pack_arguments->length == 1 &&
          id->symbol != NULL && TypeIsFunction(id->symbol->type) &&
          (id->symbol->flags.is_template ||
           id->symbol->type->info.function.template_origin != NULL);
      if (use_single_pack_element) {
        concrete_args = NewVector();
        TemplateArgument* element = pack->pack_arguments->value.p[0];
        if (element != NULL && element->pack_arguments != NULL &&
            element->pack_arguments->length == 1) {
          element = element->pack_arguments->value.p[0];
        }
        VectorAppend(concrete_args, TemplateArgumentCopy(element));
      } else {
        Vector* substitution_args =
            actual_source_pack != NULL && element_args != NULL
                ? element_args
                : clone->args;
        concrete_args = SubstituteTemplateArgumentVector(
            clone->parser, template_args_for_substitution, substitution_args,
            substitution_rebase_base);
      }
      VectorDeleteWithContents(id->template_arguments,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
      id->template_arguments = concrete_args;
      if (id->symbol != NULL && TypeIsFunction(id->symbol->type) &&
          id->symbol->type->info.function.template_origin != NULL) {
        id->symbol = id->symbol->type->info.function.template_origin;
      }
      if (node->parent != NULL && node->parent->op == AST_OP(call)) {
        VectorASTNode* parent_call = (VectorASTNode*)node->parent;
        if (parent_call->left == node) {
          node->parent->flags |= kASTDependentFunctorCall;
          node->parent->flags &= ~kASTAnalyzed;
        }
      }
      if (element_args != NULL) {
        VectorDeleteWithContents(
            element_args, (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
      }
    }
    if (rebased_template_args != NULL) {
      VectorDeleteWithContents(
          rebased_template_args,
          (VectorElementDestructor)TemplateArgumentDelete,
          /*free_element=*/false);
    }
  }
  Vector* replacements =
      id->symbol != NULL ? MapFindPointerKey(&clone->pack_symbol_map,
                                             id->symbol)
                         : NULL;
  if (replacements != NULL && replacements->length == 1) {
    Symbol* replacement = replacements->value.p[0];
    if (replacement != NULL) {
      id->symbol = replacement;
      ASTNodeSetType(node, TypeIsReference(replacement->type)
                               ? replacement->type->next
                               : replacement->type);
      if (TypeIsReference(replacement->type) &&
          replacement->type->declarator == kDeclReference) {
        node->value_category = kValueCategoryLvalue;
      } else if (node->value_category != kValueCategoryXvalue) {
        node->value_category = kValueCategoryLvalue;
      }
    }
  }
  return true;
}

/* Produce one expanded copy of a pack-expansion `pattern` for element
 * `element_index`: clone the pattern, rewrite pack references to this element,
 * instantiate any nested function-template calls, then reanalyze dependent
 * functor calls. */
/* Deep-copy cast_type on every cast in a pack-expansion pattern clone so each
 * element can substitute its own pack-dependent cast type without mutating the
 * shared TypeRecord that ASTNodeClone only IncRefs. */
static bool DetachClonedPackExpansionCastTypes(ASTNode* node, void* data,
                                               int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL || node->op != AST_OP(cast)) {
    return true;
  }
  CastASTNode* cast = (CastASTNode*)node;
  if (cast->cast_type == NULL) {
    return true;
  }
  TypeRecord* copy = TypeRecordCopy(cast->cast_type);
  TypeRecordDelete(cast->cast_type);
  cast->cast_type = copy;
  TypeRecordIncRef(cast->cast_type);
  return true;
}

static ASTNode* ClonePackExpansionPattern(TemplateFunctionBodyClone* clone,
                                          ASTNode* pattern, Symbol* from,
                                          Symbol* to, size_t element_index) {
  PackExpansionFunctionPacks packs = {.clone = clone};
  VectorInit(&packs.symbols);
  ASTNodeVisit(pattern, CollectPackExpansionFunctionPacks, 0, &packs);
  ASTNode* pattern_clone = ASTNodeClone(pattern, IdentityCloneNode, NULL, NULL);
  ASTNodeVisit(pattern_clone, DetachClonedPackExpansionCastTypes, 0, NULL);
  ReplacePackIdentifierData replace = {0};
  replace.clone = clone;
  replace.from = from;
  replace.to = to;
  replace.element_index = element_index;
  ASTNodeVisit(pattern_clone, ReplacePackIdentifierVisitor, 0, &replace);
  for (size_t i = 0; i < packs.symbols.length; i++) {
    Symbol* symbol = packs.symbols.value.p[i];
    if (symbol == from) {
      continue;
    }
    Vector* replacements =
        MapFindPointerKey(&clone->pack_symbol_map, symbol);
    if (replacements == NULL || element_index >= replacements->length) {
      continue;
    }
    ReplacePackIdentifierData additional = {
        .clone = clone,
        .from = symbol,
        .to = replacements->value.p[element_index],
        .element_index = element_index,
    };
    ASTNodeVisit(pattern_clone, ReplacePackIdentifierVisitor, 0, &additional);
  }
  VectorDestruct(&packs.symbols);
  ASTNodeVisit(pattern_clone, InstantiateClonedFunctionTemplateCallVisitor, 0,
               clone);
  pattern_clone = ASTNodeVisitAndTransform(
      pattern_clone, ReanalyzeClonedDependentFunctorCall, NULL);
  return pattern_clone;
}

/* Expand a parameter pack used as the complete direct-initializer of a local
 * variable.  Dependent parsing represents `T value(args...)` as one scalar
 * initializer pattern because T is not known yet.  Once the enclosing function
 * template is instantiated, rebuild that pattern as either value-initialization
 * (empty pack), one scalar initializer, or a constructor call with all expanded
 * arguments. */
static void ExpandClonedLocalDirectInitializerPack(
    TemplateFunctionBodyClone* clone, VariableDeclarationASTNode* decl,
    Symbol* replacement) {
  if (clone == NULL || decl == NULL || replacement == NULL ||
      replacement->type == NULL || decl->initializer == NULL) {
    return;
  }

  ASTNode* root = decl->initializer;
  ASTNode** pattern_slot = &decl->initializer;
  if (root->op == AST_OP(init)) {
    pattern_slot = &((BinaryASTNode*)root)->right;
  } else if (root->op == AST_OP(expr_init)) {
    pattern_slot = &((ExpressionInitializerASTNode*)root)->expr;
  }
  ASTNode* pattern = *pattern_slot;
  if (pattern == NULL || (pattern->flags & kASTPackExpansion) == 0) {
    return;
  }

  bool multiple_packs = false;
  Symbol* pack_symbol =
      PackExpansionExpressionSymbol(clone, pattern, &multiple_packs);
  if (multiple_packs) {
    SyntaxError(clone->parser->syntax,
                "pack expansion argument packs have different lengths");
    return;
  }
  Vector* replacements =
      pack_symbol != NULL
          ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
          : NULL;
  if (replacements == NULL) {
    return;
  }

  if (!TypeIsStructOrUnion(replacement->type)) {
    if (replacements->length > 1) {
      SyntaxError(clone->parser->syntax,
                  "too many initializers for scalar object");
      return;
    }
    ASTNode* expanded =
        replacements->length == 1
            ? ClonePackExpansionPattern(clone, pattern, pack_symbol,
                                        replacements->value.p[0], 0)
            : NewIntConstantASTNode(0, TypeRecordCopy(replacement->type),
                                    pattern->location);
    ASTNode* parent = pattern->parent;
    int child_id = pattern->child_id;
    ASTNodeDelete(pattern);
    if (root == pattern) {
      ASTNode* decl_id =
          NewIdentifierASTNode(replacement, expanded->location);
      decl_id->flags |= kASTNeedAddress | kASTIsDeclaration;
      ASTNode* init = NewBinaryASTNode(
          AST_OP(init), TypeRecordCopy(replacement->type), expanded->location,
          decl_id, expanded);
      init->parent = parent;
      init->child_id = child_id;
      decl->initializer = init;
    } else {
      *pattern_slot = expanded;
      expanded->parent = parent;
      expanded->child_id = child_id;
    }
    return;
  }

  Vector* actuals = NewVector();
  for (size_t i = 0; i < replacements->length; i++) {
    VectorAppend(actuals,
                 ClonePackExpansionPattern(clone, pattern, pack_symbol,
                                           replacements->value.p[i], i));
  }
  SourceLocation location = root->location;
  ASTNode* parent = root->parent;
  int child_id = root->child_id;
  ASTNodeDelete(root);
  decl->initializer = SyntaxNewCXXConstructorCall(
      clone->parser->syntax, replacement, actuals, location);
  if (decl->initializer != NULL) {
    decl->initializer->parent = parent;
    decl->initializer->child_id = child_id;
  }
}

/* Parameters for rewriting, in one expanded element, a captured-pack member
 * access named `from_name` to the synthetic element field `to`. */
typedef struct {
  TemplateFunctionBodyClone* clone;
  const char* from_name;
  StructMember* to;
  size_t element_index;
} ReplaceLambdaCapturePackFieldData;

/* Visitor: rewrite a `closure.field`/`closure->field` access naming a captured
 * pack to the synthetic per-element field, fixing the member, offset, and node
 * type (and the parent dereference's type). */
static bool ReplaceLambdaCapturePackFieldVisitor(ASTNode* node, void* data,
                                                 int child_id,
                                                 VisitorMode mode) {
  (void)child_id;
  if (node != NULL) {
    node->flags &= ~kASTPackExpansion;
  }
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  ReplaceLambdaCapturePackFieldData* replace = data;
  // `std::forward<Args>(args)...` also takes this element of `Args`.
  if ((node->op == AST_OP(cast) ||
       (node->op == AST_OP(identifier) &&
        ((IdentifierASTNode*)node)->template_arguments != NULL)) &&
      replace->clone != NULL) {
    ReplacePackIdentifierData cast_replace = {0};
    cast_replace.clone = replace->clone;
    cast_replace.element_index = replace->element_index;
    ReplacePackIdentifierVisitor(node, &cast_replace, child_id, mode);
  }
  ASTNode* access_node = LambdaCapturePackMemberAccess(node);
  if (access_node != node) {
    return true;
  }
  BinaryASTNode* access = (BinaryASTNode*)access_node;
  if (access->right->op == AST_OP(string)) {
    ConstantASTNode* name = (ConstantASTNode*)access->right;
    if (name->value.string == NULL ||
        strcmp(name->value.string->value, replace->from_name) != 0) {
      return true;
    }
    StringSet(name->value.string, replace->to->symbol->name.value);
  } else if (access->right->op == AST_OP(structmember)) {
    StructMemberASTNode* member = (StructMemberASTNode*)access->right;
    if (member->member == NULL || member->member->symbol == NULL ||
        strcmp(member->member->symbol->name.value, replace->from_name) != 0) {
      return true;
    }
    member->member = replace->to;
    member->access = replace->to->access;
    member->byte_offset = replace->to->byte_offset;
    ASTNodeSetType(access->right, replace->to->symbol->type);
  } else {
    return true;
  }
  ASTNodeSetType(node, replace->to->symbol->type);
  if (node->parent != NULL && node->parent->op == AST_OP(contents) &&
      TypeIsPointer(replace->to->symbol->type)) {
    ASTNodeSetType(node->parent, replace->to->symbol->type->next);
  }
  return true;
}

/* Produce one expanded copy of a pattern that references a captured pack field,
 * rewriting `from_name` to the synthetic element field `to`. */
static ASTNode* CloneLambdaCapturePackPattern(TemplateFunctionBodyClone* clone,
                                              ASTNode* pattern,
                                              const char* from_name,
                                              StructMember* to,
                                              size_t element_index) {
  ASTNode* pattern_clone = ASTNodeClone(pattern, IdentityCloneNode, NULL, NULL);
  ASTNodeVisit(pattern_clone, DetachClonedPackExpansionCastTypes, 0, NULL);
  ReplaceLambdaCapturePackFieldData replace = {0};
  replace.clone = clone;
  replace.from_name = from_name;
  replace.to = to;
  replace.element_index = element_index;
  ASTNodeVisit(pattern_clone, ReplaceLambdaCapturePackFieldVisitor, 0, &replace);
  return pattern_clone;
}

/* Expand pack-expansion arguments (`f(args...)` or `value[args...]`) in a
 * cloned call-like vector node into the concrete sequence of per-element
 * arguments. Handles three forms of pack actuals: a bare pack identifier, an
 * arbitrary pattern containing a pack, and a captured-pack member access.
 * Returns true if the argument list was rewritten. */

static Struct* CloneLambdaClosureOwner(TemplateFunctionBodyClone* clone) {
  if (clone == NULL || clone->to_func == NULL ||
      !TypeIsFunction(clone->to_func)) {
    return NULL;
  }
  return clone->to_func->info.function.cxx_member_owner;
}

/* Expand `pack...[Indices]...` in a call argument list.  The outer expansion
 * is driven by the index pack, while the indexed pack must remain whole until
 * each concrete index has been folded. */
static bool ExpandClonedPackIndexActual(TemplateFunctionBodyClone* clone,
                                        ASTNode* parent, ASTNode* actual,
                                        Vector* expanded) {
  if (actual == NULL || actual->op != AST_OP(pack_index) ||
      (actual->flags & kASTPackExpansion) == 0) {
    return false;
  }
  BinaryASTNode* indexed = (BinaryASTNode*)actual;
  if (indexed->left == NULL || indexed->left->op != AST_OP(identifier) ||
      indexed->right == NULL) {
    return false;
  }

  int index_pack_parameter = -1;
  size_t index_pack_length = 0;
  if (!FindPackExpansionInExpression(indexed->right, clone->args,
                                     &index_pack_parameter,
                                     &index_pack_length) ||
      index_pack_parameter < 0 ||
      (size_t)index_pack_parameter >= clone->args->length) {
    return false;
  }
  TemplateArgument* index_pack =
      clone->args->value.p[index_pack_parameter];
  if (index_pack == NULL || index_pack->pack_arguments == NULL) {
    return false;
  }

  Symbol* indexed_symbol = ((IdentifierASTNode*)indexed->left)->symbol;
  Vector* function_elements =
      MapFindPointerKey(&clone->pack_symbol_map, indexed_symbol);
  int value_pack_parameter =
      indexed_symbol != NULL ? indexed_symbol->template_parameter_index : -1;
  TemplateArgument* value_pack =
      function_elements == NULL && value_pack_parameter >= 0 &&
              (size_t)value_pack_parameter < clone->args->length
          ? clone->args->value.p[value_pack_parameter]
          : NULL;
  if (function_elements == NULL &&
      (value_pack == NULL || value_pack->pack_arguments == NULL)) {
    return false;
  }

  for (size_t i = 0; i < index_pack_length; i++) {
    Vector* element_args = TemplateArgumentVectorCopyWithPackElement(
        clone->args, index_pack_parameter,
        index_pack->pack_arguments->value.p[i]);
    int64_t selected = 0;
    bool folded = TryFoldDependentTemplateArgument(
        clone->parser, indexed->right, element_args, &selected);
    VectorDeleteWithContents(
        element_args, (VectorElementDestructor)TemplateArgumentDelete,
        /*free_element=*/false);

    size_t indexed_length = function_elements != NULL
                                ? function_elements->length
                                : value_pack->pack_arguments->length;
    ASTNode* replacement = NULL;
    if (!folded) {
      SemanticError(indexed->right,
                    "pack index must be a constant expression");
    } else if (selected < 0 || (uint64_t)selected >= indexed_length) {
      SemanticError(indexed->right,
                    "pack index %" PRId64
                    " is out of bounds for a pack of length %zu",
                    selected, indexed_length);
    } else if (function_elements != NULL) {
      replacement = NewIdentifierASTNode(
          function_elements->value.p[(size_t)selected], actual->location);
    } else {
      replacement = TemplateArgumentMaterializeExpression(
          value_pack->pack_arguments->value.p[(size_t)selected],
          actual->location);
    }
    if (replacement == NULL) {
      replacement = NewIntConstantASTNode(
          0, NewTypeRecordWithSize(kTypeInt, kQualPlain), actual->location);
    }
    replacement->flags &= ~kASTPackExpansion;
    replacement->parent = parent;
    replacement->child_id = (int)expanded->length;
    VectorAppend(expanded, replacement);
  }
  return true;
}

static TypeRecord* ConstructorCallReceiverType(ASTNode* call) {
  if (call == NULL || call->op != AST_OP(call)) {
    return NULL;
  }
  VectorASTNode* vnode = (VectorASTNode*)call;
  if (vnode->left == NULL) {
    return NULL;
  }
  ASTNode* access = vnode->left;
  ASTNode* receiver = NULL;
  if (access->op == AST_OP(arrow) || access->op == AST_OP(dot)) {
    receiver = ((BinaryASTNode*)access)->left;
  }
  if (receiver == NULL || receiver->type == NULL) {
    return NULL;
  }
  TypeRecord* type = receiver->type;
  if (TypeIsPointer(type) || TypeIsStructOrUnionPointer(type)) {
    type = type->next;
  }
  return type;
}

static String* ClonedCallPrimaryTemplateName(TypeRecord* type) {
  if (type == NULL || !TypeIsStructOrUnion(type)) {
    return NULL;
  }
  Symbol* origin = type->template_origin;
  if (origin == NULL && type->info.struct_info != NULL &&
      type->info.struct_info->tag_symbol != NULL &&
      type->info.struct_info->tag_symbol->type != NULL) {
    origin = type->info.struct_info->tag_symbol->type->template_origin;
  }
  return origin != NULL ? &origin->name : NULL;
}

static size_t ConstructorInitPackElementIndex(TemplateFunctionBodyClone* clone,
                                             ASTNode* call) {
  TypeRecord* recv = ConstructorCallReceiverType(call);
  Struct* owner = clone->to_owner;
  if (owner == NULL && clone->to_func != NULL &&
      TypeIsFunction(clone->to_func)) {
    owner = clone->to_func->info.function.cxx_member_owner;
  }
  if (owner == NULL || recv == NULL || !TypeIsStructOrUnion(recv) ||
      recv->info.struct_info == NULL) {
    return 0;
  }
  String* primary = ClonedCallPrimaryTemplateName(recv);
  const char* tag = recv->info.struct_info->tag_name != NULL
                        ? recv->info.struct_info->tag_name->value
                        : NULL;
  size_t pack_index = 0;
  for (size_t i = 0; i < owner->bases.length; i++) {
    CXXBaseSpecifier* base = owner->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (TypeEqual(base->type, recv) ||
        base->type->info.struct_info == recv->info.struct_info) {
      return pack_index;
    }
    if (tag != NULL && base->type->info.struct_info->tag_name != NULL &&
        StringEqual(base->type->info.struct_info->tag_name, tag)) {
      return pack_index;
    }
    // Every concrete base produced by one base-pack expansion retains that
    // provenance.  Count it even when adjacent pack elements are unrelated
    // closure types and therefore have neither a shared tag nor a template
    // origin (`Overload<T...> : T...`).
    if (base->is_pack_expansion) {
      pack_index++;
      continue;
    }
    String* base_primary = ClonedCallPrimaryTemplateName(base->type);
    if (primary != NULL && base_primary != NULL &&
        StringEqual(base_primary, primary->value)) {
      if (TypeEqual(base->type, recv)) {
        return pack_index;
      }
      pack_index++;
      continue;
    }
  }
  return 0;
}

static bool CallIsConstructorInitPackExpansion(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(call) || node->parent == NULL ||
      ASTNodeGetShape(node->parent) != kASTShapeExprStmt) {
    return false;
  }
  // A mem-initializer pack (`Storage<Ts, I>(args)...`) is one call per base.
  // An argument pack such as `std::forward<Args>(args)...` inside a call or
  // a new-expression is a single pattern; its parent expands it.
  if ((node->flags & kASTPackExpansion) != 0) {
    return true;
  }
  return (node->parent->flags & kASTPackExpansion) != 0;
}

/* A mem-initializer pack expansion (`Storage<Ts, I>(args)...`) is one call
 * per concrete base.  Slice each pack-dependent actual to that base's pack
 * index instead of expanding every element into a single call. */
static bool ExpandClonedConstructorInitPackCall(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->children == NULL) {
    node->flags &= ~kASTPackExpansion;
    return false;
  }
  size_t pack_length = 0;
  bool multiple_packs = false;
  for (size_t i = 0; i < call->children->length; i++) {
    ASTNode* actual = call->children->value.p[i];
    if (actual == NULL) {
      continue;
    }
    bool actual_multiple = false;
    Symbol* pack =
        PackExpansionExpressionSymbol(clone, actual, &actual_multiple);
    multiple_packs = multiple_packs || actual_multiple;
    if (pack != NULL) {
      Vector* replacements = MapFindPointerKey(&clone->pack_symbol_map, pack);
      if (replacements != NULL && replacements->length > pack_length) {
        pack_length = replacements->length;
      }
    }
    size_t template_length = 0;
    bool template_multiple = false;
    if (PackExpansionTemplateArgumentInfo(clone, actual, &template_length,
                                          &template_multiple)) {
      multiple_packs = multiple_packs || template_multiple;
      if (template_length > pack_length) {
        pack_length = template_length;
      }
    }
  }
  if (multiple_packs) {
    SyntaxError(clone->parser->syntax,
                "pack expansion argument packs have different lengths");
    node->flags &= ~kASTPackExpansion;
    return false;
  }
  if (pack_length == 0) {
    node->flags &= ~kASTPackExpansion;
    if (node->parent != NULL) {
      node->parent->flags &= ~kASTPackExpansion;
    }
    return false;
  }
  size_t index = ConstructorInitPackElementIndex(clone, node);
  if (index >= pack_length) {
    SyntaxError(clone->parser->syntax,
                "pack expansion initializer count mismatch");
    node->flags &= ~kASTPackExpansion;
    return false;
  }

  Vector* expanded = NewVector();
  bool changed = false;
  for (size_t i = 0; i < call->children->length; i++) {
    ASTNode* actual = call->children->value.p[i];
    if (actual == NULL) {
      continue;
    }
    Symbol* pack = PackExpansionExpressionSymbol(clone, actual, NULL);
    size_t template_length = 0;
    bool has_template = PackExpansionTemplateArgumentInfo(
        clone, actual, &template_length, NULL);
    if (pack != NULL || has_template ||
        (actual->flags & kASTPackExpansion) != 0) {
      Symbol* to = NULL;
      if (pack != NULL) {
        Vector* replacements = MapFindPointerKey(&clone->pack_symbol_map, pack);
        if (replacements != NULL && index < replacements->length) {
          to = replacements->value.p[index];
        }
      }
      ASTNode* sliced =
          ClonePackExpansionPattern(clone, actual, pack, to, index);
      sliced->flags &= ~kASTPackExpansion;
      sliced->parent = node;
      sliced->child_id = (int)expanded->length;
      VectorAppend(expanded, sliced);
      ASTNodeDelete(actual);
      changed = true;
    } else {
      actual->parent = node;
      actual->child_id = (int)expanded->length;
      VectorAppend(expanded, actual);
    }
  }
  VectorDelete(call->children);
  call->children = expanded;
  node->flags &= ~kASTPackExpansion;
  if (node->parent != NULL) {
    node->parent->flags &= ~kASTPackExpansion;
  }
  return changed;
}

static bool ExpandClonedCallPackActuals(TemplateFunctionBodyClone* clone,
                                        ASTNode* node) {
  if (node->op != AST_OP(call) &&
      !(node->op == AST_OP(subscript) &&
        ASTNodeGetShape(node) == kASTShapeVector)) {
    return false;
  }
  // `std::forward<Vs>(rest)...` is one argument of the enclosing call.  The
  // pattern is cloned while its parent is still that call, before the parent
  // expands it into one argument per element.  Treating it as a
  // mem-initializer pack (`Storage<Ts, I>(args)...`) slices it to a single
  // element and leaves `forward`'s explicit argument bound to the whole pack.
  if ((node->flags & kASTPackExpansion) != 0 && node->parent != NULL &&
      node->parent->op == AST_OP(call)) {
    return false;
  }
  if (CallIsConstructorInitPackExpansion(node)) {
    return ExpandClonedConstructorInitPackCall(clone, node);
  }
  VectorASTNode* call = (VectorASTNode*)node;
  Vector* expanded = NewVector();
  bool changed = false;
  for (size_t i = 0; i < call->children->length; i++) {
    ASTNode* actual = call->children->value.p[i];
    if (ExpandClonedPackIndexActual(clone, node, actual, expanded)) {
      ASTNodeDelete(actual);
      changed = true;
      continue;
    }
    if (IsIdentifierPackExpansion(actual)) {
      IdentifierASTNode* id = (IdentifierASTNode*)actual;
      Vector* replacements = MapFindPointerKey(&clone->pack_symbol_map,
                                               id->symbol);
      if (replacements != NULL) {
        for (size_t j = 0; j < replacements->length; j++) {
          Symbol* replacement = replacements->value.p[j];
          ASTNode* replacement_id =
              NewIdentifierASTNode(replacement, actual->location);
          replacement_id->parent = node;
          replacement_id->child_id = (int)expanded->length;
          VectorAppend(expanded, replacement_id);
        }
        ASTNodeDelete(actual);
        changed = true;
        continue;
      }
    }
    // `std::forward<Args>(args)...` in a lambda reads a captured pack field.
    // The closure already has one field per element, and `Args` is expanded
    // in step with it.
    ASTNode* inner_capture =
        (actual->flags & kASTPackExpansion) != 0
            ? LambdaCapturePackPatternAccess(actual,
                                             CloneLambdaClosureOwner(clone))
            : actual;
    if (inner_capture != actual) {
      Vector* fields = LambdaCapturePackFieldReplacements(
          inner_capture, CloneLambdaClosureOwner(clone));
      const char* capture_name = LambdaCapturePackMemberName(inner_capture);
      for (size_t j = 0; fields != NULL && capture_name != NULL &&
                         j < fields->length;
           j++) {
        ASTNode* expanded_actual = CloneLambdaCapturePackPattern(
            clone, actual, capture_name, fields->value.p[j], j);
        expanded_actual->parent = node;
        expanded_actual->child_id = (int)expanded->length;
        VectorAppend(expanded, expanded_actual);
      }
      if (fields != NULL) {
        VectorDelete(fields);
      }
      ASTNodeDelete(actual);
      changed = true;
      continue;
    }
    if ((actual->flags & kASTPackExpansion) != 0 &&
        ClonePatternExpandsMemberTemplateOwnPack(clone, actual)) {
      actual->parent = node;
      actual->child_id = (int)expanded->length;
      VectorAppend(expanded, actual);
      continue;
    }
    if ((actual->flags & kASTPackExpansion) != 0) {
      bool multiple_packs = false;
      Symbol* pack_symbol =
          PackExpansionExpressionSymbol(clone, actual, &multiple_packs);
      size_t template_argument_pack_length = 0;
      bool template_argument_multiple_packs = false;
      bool has_template_argument_pack = PackExpansionTemplateArgumentInfo(
          clone, actual, &template_argument_pack_length,
          &template_argument_multiple_packs);
      multiple_packs =
          multiple_packs || template_argument_multiple_packs;
      if (multiple_packs) {
        SyntaxError(clone->parser->syntax,
                    "pack expansion argument packs have different lengths");
      }
      int type_pack_index = -1;
      size_t type_pack_length = 0;
      bool found_type_pack =
          pack_symbol == NULL && !has_template_argument_pack &&
          clone->args != NULL && clone->parser != NULL &&
          FindPackExpansionInExpression(actual, clone->args, &type_pack_index,
                                       &type_pack_length);
      if (pack_symbol == NULL &&
          !has_template_argument_pack &&
          !found_type_pack &&
          !ClonePatternReferencesUnresolvedPack(clone, actual)) {
        actual->flags &= ~kASTPackExpansion;
      }
      if (found_type_pack && type_pack_index >= 0) {
        TemplateArgument* type_pack = clone->args->value.p[type_pack_index];
        if (type_pack != NULL && type_pack->pack_arguments != NULL) {
          for (size_t j = 0; j < type_pack->pack_arguments->length; j++) {
            Vector* element_args = TemplateArgumentVectorCopyWithPackElement(
                clone->args, type_pack_index,
                type_pack->pack_arguments->value.p[j]);
            ASTNode* piece = CloneDependentExpressionWithArgs(
                clone->parser, actual, element_args);
            VectorDeleteWithContents(
                element_args, (VectorElementDestructor)TemplateArgumentDelete,
                /*free_element=*/false);
            if (piece == NULL) {
              continue;
            }
            piece->flags &= ~kASTPackExpansion;
            piece->parent = node;
            piece->child_id = (int)expanded->length;
            VectorAppend(expanded, piece);
          }
          ASTNodeDelete(actual);
          changed = true;
          continue;
        }
      }
      if (pack_symbol == NULL && has_template_argument_pack) {
        for (size_t j = 0; j < template_argument_pack_length; j++) {
          ASTNode* expanded_actual =
              ClonePackExpansionPattern(clone, actual, NULL, NULL, j);
          expanded_actual->parent = node;
          expanded_actual->child_id = (int)expanded->length;
          VectorAppend(expanded, expanded_actual);
        }
        ASTNodeDelete(actual);
        changed = true;
        continue;
      }
      Vector* replacements =
          pack_symbol != NULL
              ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
              : NULL;
      bool replacements_belong_to_function = replacements != NULL;
      for (size_t replacement_index = 0;
           replacements_belong_to_function &&
           replacement_index < replacements->length;
           replacement_index++) {
        Symbol* replacement = replacements->value.p[replacement_index];
        bool found = false;
        for (size_t formal_index = 0;
             clone->to_func != NULL && TypeIsFunction(clone->to_func) &&
             formal_index <
                 clone->to_func->info.function.prototype.length;
             formal_index++) {
          if (clone->to_func->info.function.prototype.value.p[formal_index] ==
              replacement) {
            found = true;
            break;
          }
        }
        replacements_belong_to_function = found;
      }
      Vector* matched_formals = NULL;
      if (pack_symbol != NULL &&
          (replacements == NULL || replacements->length == 0 ||
           !replacements_belong_to_function) &&
          clone->to_func != NULL && TypeIsFunction(clone->to_func)) {
        matched_formals = NewVector();
        for (size_t formal_index = 0;
             formal_index <
             clone->to_func->info.function.prototype.length;
             formal_index++) {
          Symbol* formal =
              clone->to_func->info.function.prototype.value.p[formal_index];
          if (formal != NULL && !formal->flags.is_parameter_pack &&
              StringEqualString(&formal->name, &pack_symbol->name)) {
            VectorAppend(matched_formals, formal);
          }
        }
        if (matched_formals->length != 0) {
          replacements = matched_formals;
        } else {
          VectorDelete(matched_formals);
          matched_formals = NULL;
        }
      }
      if (replacements == NULL && pack_symbol != NULL) {
        Symbol* replacement =
            MapFindPointerKey(&clone->symbol_map, pack_symbol);
        if (replacement != NULL) {
          ASTNode* expanded_actual =
              ClonePackExpansionPattern(clone, actual, pack_symbol,
                                        replacement, 0);
          expanded_actual->parent = node;
          expanded_actual->child_id = (int)expanded->length;
          VectorAppend(expanded, expanded_actual);
          ASTNodeDelete(actual);
          changed = true;
          continue;
        }
      }
      if (replacements != NULL) {
        for (size_t j = 0; j < replacements->length; j++) {
          Symbol* replacement = replacements->value.p[j];
          ASTNode* expanded_actual =
              ClonePackExpansionPattern(clone, actual, pack_symbol,
                                        replacement, j);
          expanded_actual->parent = node;
          expanded_actual->child_id = (int)expanded->length;
          VectorAppend(expanded, expanded_actual);
        }
        if (matched_formals != NULL) {
          VectorDelete(matched_formals);
        }
        ASTNodeDelete(actual);
        changed = true;
        continue;
      }
      Vector* capture_replacements = LambdaCapturePackFieldReplacements(actual, CloneLambdaClosureOwner(clone));
      const char* capture_name = LambdaCapturePackMemberName(actual);
      if (capture_replacements != NULL && capture_name != NULL) {
        for (size_t j = 0; j < capture_replacements->length; j++) {
          StructMember* replacement = capture_replacements->value.p[j];
          ASTNode* expanded_actual =
              CloneLambdaCapturePackPattern(clone, actual, capture_name,
                                            replacement, j);
          expanded_actual->parent = node;
          expanded_actual->child_id = (int)expanded->length;
          VectorAppend(expanded, expanded_actual);
        }
        VectorDelete(capture_replacements);
        ASTNodeDelete(actual);
        changed = true;
        continue;
      }
    }
    Vector* capture_replacements = LambdaCapturePackFieldReplacements(actual, CloneLambdaClosureOwner(clone));
    const char* capture_name = LambdaCapturePackMemberName(actual);
    if (capture_replacements != NULL && capture_name != NULL &&
        capture_replacements->length > 0) {
      for (size_t j = 0; j < capture_replacements->length; j++) {
        StructMember* replacement = capture_replacements->value.p[j];
        ASTNode* expanded_actual =
            CloneLambdaCapturePackPattern(clone, actual, capture_name,
                                          replacement, j);
        expanded_actual->parent = node;
        expanded_actual->child_id = (int)expanded->length;
        VectorAppend(expanded, expanded_actual);
      }
      VectorDelete(capture_replacements);
      ASTNodeDelete(actual);
      changed = true;
      continue;
    }
    if (capture_replacements != NULL) {
      VectorDelete(capture_replacements);
    }
    actual->parent = node;
    actual->child_id = (int)expanded->length;
    VectorAppend(expanded, actual);
  }
  if (changed) {
    VectorDelete(call->children);
    call->children = expanded;
  } else {
    VectorDelete(expanded);
  }
  return changed;
}

static bool ASTNodeIsPackExpansion(ASTNode* node, void* data) {
  (void)data;
  return node != NULL && (node->flags & kASTPackExpansion) != 0;
}

/* True if any node anywhere in `node`'s subtree is still an unexpanded pack
 * expansion.  A call cannot be resolved to a concrete overload while a pack
 * expansion survives *anywhere* beneath it -- not just among its direct actuals
 * -- because the surviving pack makes the effective argument count (and types)
 * unknown.  For example `value_type(key, mapped_type(static_cast<Args&&>(args)
 * ...))` inside `unordered_map::try_emplace` has no direct pack actual (its
 * arguments are `key` and the inner `mapped_type(...)` call), yet resolving the
 * outer construction while the member's own pack `Args` is still unbound picks a
 * spurious 0-or-N-argument constructor overload (a phantom `pair<const K,V>()`
 * ambiguity).  Such a construction must stay deferred until the member template
 * is instantiated per call, when the pack length is known. */
static bool ASTNodeSubtreeContainsPackExpansion(ASTNode* node) {
  return ASTNodeAny(node, ASTNodeIsPackExpansion, NULL);
}

/* True if any actual argument of `call` is still an unexpanded pack expansion
 * (so the call cannot yet be resolved to a concrete overload). */
bool CallActualsStillContainPackExpansion(struct ASTNode* call_node) {
  VectorASTNode* call = (VectorASTNode*)call_node;
  for (size_t i = 0; call != NULL && call->children != NULL &&
                    i < call->children->length;
       i++) {
    ASTNode* actual = call->children->value.p[i];
    if (actual != NULL && (actual->flags & kASTPackExpansion) != 0) {
      return true;
    }
    Vector* replacements = LambdaCapturePackFieldReplacements(actual, NULL);
    if (replacements != NULL) {
      bool still_contains_pack = replacements->length > 0;
      VectorDelete(replacements);
      if (still_contains_pack) {
        return true;
      }
    }
  }
  return false;
}

/* Set a cloned call node's result type and value category from the resolved
 * function type `func`. A reference return yields an lvalue/xvalue of the
 * referenced type; otherwise a prvalue of the return type. */
static void SetClonedCallReturnType(VectorASTNode* call, TypeRecord* func) {
  if (call == NULL || func == NULL) {
    return;
  }
  if (TypeIsPointer(func)) {
    func = func->next;
  }
  if (!TypeIsFunction(func)) {
    return;
  }
  TypeRecord* return_type = func->next;
  if (return_type == NULL) {
    return;
  }
  if (TypeIsReference(return_type)) {
    ASTNodeSetType((ASTNode*)call, return_type->next);
    call->base.value_category =
        return_type->declarator == kDeclRValueReference
            ? kValueCategoryXvalue
            : kValueCategoryLvalue;
  } else {
    ASTNodeSetType((ASTNode*)call, return_type);
  }
}

static void RebindClonedLoweredDependentMemberCall(VectorASTNode* call) {
  if (call == NULL || call->left == NULL ||
      call->left->op != AST_OP(identifier) || call->children == NULL ||
      call->children->length == 0) {
    return;
  }
  IdentifierASTNode* callee = (IdentifierASTNode*)call->left;
  if (callee->symbol == NULL || callee->symbol->type == NULL ||
      !TypeIsFunction(callee->symbol->type) ||
      callee->symbol->type->info.function.cxx_member_owner == NULL) {
    return;
  }
  Struct* original_owner =
      callee->symbol->type->info.function.cxx_member_owner;
  StructMember* original_member =
      FindStructMember(original_owner, &callee->symbol->name);
  bool has_nonstatic_overload = false;
  for (StructMember* overload = original_member; overload != NULL;
       overload = overload->overload_next) {
    if (!overload->is_member_function) {
      continue;
    }
    if (!overload->is_static) {
      has_nonstatic_overload = true;
    }
    if (overload->symbol == callee->symbol && overload->is_static) {
      // Static member calls already carry their first declared argument in
      // slot zero. Treating that argument as an object receiver can
      // accidentally rebind `allocator_traits<A>::construct(a, ...)` to
      // `A::construct(...)`, dropping the required address-of lowering.
      return;
    }
  }
  if (!has_nonstatic_overload) {
    return;
  }
  ASTNode* receiver = call->children->value.p[0];
  TypeRecord* receiver_type = receiver != NULL ? receiver->type : NULL;
  if (receiver_type == NULL) {
    return;
  }
  if (TypeIsReference(receiver_type)) {
    receiver_type = receiver_type->next;
  }
  if (TypeIsPointer(receiver_type)) {
    receiver_type = receiver_type->next;
  }
  if (!TypeIsStructOrUnion(receiver_type) ||
      receiver_type->info.struct_info == NULL) {
    return;
  }
  StructMember* member = FindStructMember(receiver_type->info.struct_info,
                                          &callee->symbol->name);
  if (member == NULL || !member->is_member_function || member->is_static ||
      member->overload_next != NULL || member->symbol == NULL ||
      !TypeIsFunction(member->symbol->type)) {
    return;
  }
  callee->symbol = member->symbol;
  ASTNodeSetType(call->left, member->symbol->type);
  SetClonedCallReturnType(call, member->symbol->type);
  TypeEnsureTemplateMemberFunctionDefinition(&compiler->syntax,
                                             member->symbol);
}

static bool RebindClonedLoweredDependentMemberCallVisitor(
    ASTNode* node, void* data, int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode == kVisitPostChildren && node != NULL &&
      node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->left != NULL && call->left->op == AST_OP(identifier) &&
        call->left->type != NULL && TypeIsStructOrUnion(call->left->type)) {
      node->flags &= ~kASTAnalyzed;
      call->left->flags &= ~kASTAnalyzed;
    }
    RebindClonedLoweredDependentMemberCall((VectorASTNode*)node);
  }
  return true;
}

static void RestoreClonedInlineReferenceActualTypes(VectorASTNode* call) {
  for (size_t i = 0; call != NULL && call->children != NULL &&
                     i < call->children->length;
       i++) {
    ASTNode* actual = call->children->value.p[i];
    if (actual == NULL || actual->op != AST_OP(inline_call) ||
        actual->value_category == kValueCategoryPrvalue) {
      continue;
    }
    InlineCallASTNode* inline_call = (InlineCallASTNode*)actual;
    TypeRecord* stored_result =
        inline_call->ret_value != NULL ? inline_call->ret_value->type : NULL;
    if (TypeIsPointer(stored_result)) {
      ASTNodeSetType(actual, stored_result->next);
    }
  }
}

/* In a cloned body, resolve a call whose callee is a function template to the
 * concrete instantiation deduced from the (now concrete) explicit template
 * arguments and actual arguments, updating the callee symbol and result type.
 * Skips calls whose actuals still contain pack expansions. */
static void InstantiateClonedFunctionTemplateCall(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op != AST_OP(call) || ASTNodeWithinPackExpansion(node) ||
      PackExpansionExpressionSymbol(clone, node, NULL) != NULL) {
    return;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL || call->left->op != AST_OP(identifier) ||
      CallActualsStillContainPackExpansion((ASTNode*)call)) {
    return;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)call->left;
  if (id->symbol == NULL || !TypeIsFunction(id->symbol->type)) {
    return;
  }
  if (id->symbol->namespace_ != NULL) {
    Symbol* overload_head =
        NamespaceFindSymbol(id->symbol->namespace_, &id->symbol->name);
    if (overload_head != NULL && overload_head->flags.is_template &&
        overload_head->type != NULL && TypeIsFunction(overload_head->type)) {
      id->symbol = overload_head;
      ASTNodeSetType(call->left, overload_head->type);
    }
  }
  if (!id->symbol->flags.is_template) {
    Symbol* origin = id->symbol->type->info.function.template_origin;
    bool mentions_pattern =
        clone != NULL && clone->parser != NULL &&
        TypeMentionsSubstitutionPattern(clone->parser, id->symbol->type);
    if (origin == NULL ||
        (id->symbol->type->info.function.body != NULL && !mentions_pattern) ||
        !origin->flags.is_template || !TypeIsFunction(origin->type)) {
      return;
    }
    // A dependent pass can attach a speculative specialization before the
    // enclosing template's arguments are concrete.  If that specialization
    // has no body (or was instantiated against the template pattern itself,
    // such as a nested `Map::item_t`), rebind it to its primary template;
    // completed concrete specializations must remain intact (notably for
    // overload sets such as variant's converting constructors).
    id->symbol = origin;
    ASTNodeSetType(call->left, origin->type);
  }
  if (TemplateArgumentVectorContainsTemplateParameter(id->template_arguments)) {
    return;
  }
  // A deleted function template reached by ordinary unqualified lookup is the
  // standard-library "poison pill" idiom (e.g. `template <class T> void
  // swap(T&, T&) = delete;` inside `std::ranges::__swap`): it exists only so
  // that a real, non-template `swap` found by argument-dependent lookup wins
  // overload resolution.  Eagerly deducing and instantiating it here would fail
  // ("use of deleted"/"definition required") during substitution, before the
  // full, ADL-aware re-analysis of the cloned expression runs.  Leave such a
  // call unresolved so later overload resolution (which combines ordinary
  // lookup with ADL) selects the correct function.
  if (id->symbol->type->info.function.is_deleted &&
      id->symbol->overload_next == NULL &&
      (call->left->flags & kASTQualifiedName) == 0) {
    return;
  }
  // An actual argument whose type still contains `auto` has not been re-deduced
  // yet in this instantiation (its declaration is re-analyzed later, at compile
  // time).  A classic case is a local closure variable, `auto l = [..]{..};`,
  // passed to a function template: at this early post-clone pass `l` is still an
  // undeduced placeholder, so deducing the callee now would bind it against the
  // wrong (placeholder) argument type.  Leave the call for the full re-analysis
  // that runs once `auto` is resolved.
  //
  // The same deferral applies to a temporary lambda-expression passed directly
  // (`f([&]{ ... })`): its closure type may already look concrete after nested
  // struct substitution, but its `operator()` body is only fully re-analyzed
  // later.  Instantiating the callee against that temporary now binds a
  // specialization to a half-lowered call operator (e.g. an indirect call of a
  // captured functor) and never recovers.
  if (call->children != NULL) {
    for (size_t i = 0; i < call->children->length; i++) {
      ASTNode* actual = call->children->value.p[i];
      if (actual == NULL) {
        continue;
      }
      if (actual->type != NULL && TypeContainsAuto(actual->type)) {
        return;
      }
      // The call is still type-dependent: this clone only substituted the
      // enclosing template's arguments, so a member function template's own
      // parameters (and any type built from them) survive here.  Deduction
      // against such an argument would bind the callee to the placeholder type
      // itself, producing a specialization whose parameters are unusable -- and
      // that bogus specialization is cached, so the later, concrete
      // instantiation never gets a chance to replace it.
      //
      // An unknown type is the same kind of placeholder.  Dependent member
      // access and by-reference lambda captures (`*this->hash_state` while
      // `hash_state` is still `H`) are typed as unknown int until a later
      // pass substitutes the real type.  Deduce against that unknown type and
      // `std::move` is cached as `move<int>`, which then rejects the concrete
      // lvalue.  A missing type means the expression has not been analyzed
      // yet (the capture rewrite is untyped until semantic analysis); braced
      // initializers legitimately have no type of their own.
      if (actual->type != NULL &&
          (TypeContainsTemplateParameter(actual->type) ||
           TypeIsUnknown(actual->type))) {
        return;
      }
      if (actual->type == NULL && actual->op != AST_OP(braced_init) &&
          actual->op != AST_OP(designated_init)) {
        return;
      }
      if ((actual->flags & kASTLambdaExpression) != 0) {
        return;
      }
    }
  }
  RestoreClonedInlineReferenceActualTypes(call);
  Symbol* instantiated = NULL;
  // Static member function templates keep sibling overloads on the
  // StructMember chain.  The symbol's own overload_next stays null, so a
  // call cloned from a non-template class (`ToInt<T>(..., is_integral<T>(),
  // is_enum<T>())`) would otherwise deduce only the overload the identifier
  // was first bound to.
  bool static_member_overloads = false;
  if (id->symbol->overload_next == NULL && id->symbol->type != NULL &&
      TypeIsFunction(id->symbol->type) &&
      id->symbol->type->info.function.cxx_member_owner != NULL) {
    StructMember* head = FindStructMember(
        id->symbol->type->info.function.cxx_member_owner, &id->symbol->name);
    static_member_overloads = head != NULL && head->overload_next != NULL;
  }
  if (id->symbol->overload_next != NULL || static_member_overloads) {
    instantiated = CXXResolveOverloadedFunctionTemplateCall(
        id->symbol, id->template_arguments, call->children);
  }
  if (instantiated == NULL) {
    instantiated = TypeDeduceFunctionTemplateFromCallWithExplicitArgs(
        clone->parser->syntax, id->symbol, id->template_arguments,
        call->children);
  }
  if (instantiated != NULL && instantiated != id->symbol) {
    id->symbol = instantiated;
    ASTNodeSetInstantiatedCalleeType(call->left, instantiated->type);
    SetClonedCallReturnType(call, instantiated->type);
  }
}

/* True if `node` is an expression-initializer wrapping a bare pack-identifier
 * expansion (`xs...`); reports the pack symbol and source location. */
static bool ExpressionInitializerIsIdentifierPackExpansion(ASTNode* node,
                                                           Symbol** symbol,
                                                           SourceLocation* loc) {
  if (node == NULL || node->op != AST_OP(expr_init)) {
    return false;
  }
  ExpressionInitializerASTNode* init = (ExpressionInitializerASTNode*)node;
  if (!IsIdentifierPackExpansion(init->expr)) {
    return false;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)init->expr;
  if (symbol != NULL) {
    *symbol = id->symbol;
  }
  if (loc != NULL) {
    *loc = init->expr->location;
  }
  return true;
}

/* `{f(indexes)...}` names a non-type template parameter pack, not a function
 * parameter pack. Defined below, next to the fold-expression expander that
 * already knows how to slice that pack. */
static bool ExpandBracedInitFromTemplatePack(TemplateFunctionBodyClone* clone,
                                             ASTNode* pattern, Vector* expanded,
                                             SourceLocation location,
                                             ASTNode* parent);

/* Expand pack expansions appearing as elements of a braced initializer
 * (`{xs...}`), including designated-initializer member packs, into the concrete
 * per-element initializers. */
static void ExpandClonedBracedInitializerPackElements(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op != AST_OP(braced_init)) {
    return;
  }
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)node;
  Vector* expanded = NewVector();
  bool changed = false;
  for (size_t i = 0; i < braced->initializers->length; i++) {
    ASTNode* initializer = braced->initializers->value.p[i];
    Symbol* pack_symbol = NULL;
    SourceLocation location = initializer != NULL ? initializer->location
                                                  : node->location;
    if (initializer != NULL &&
        ClonePatternExpandsMemberTemplateOwnPack(clone, initializer)) {
      initializer->parent = node;
      initializer->child_id = (int)expanded->length;
      VectorAppend(expanded, initializer);
      continue;
    }
    if (ExpressionInitializerIsIdentifierPackExpansion(initializer,
                                                       &pack_symbol,
                                                       &location)) {
      Vector* replacements = MapFindPointerKey(&clone->pack_symbol_map,
                                               pack_symbol);
      if (replacements != NULL) {
        for (size_t j = 0; j < replacements->length; j++) {
          ASTNode* replacement =
              NewIdentifierASTNode(replacements->value.p[j], location);
          ASTNode* expr_init =
              NewExpressionInitializerASTNode(replacement, location);
          expr_init->parent = node;
          expr_init->child_id = (int)expanded->length;
          VectorAppend(expanded, expr_init);
        }
        ASTNodeDelete(initializer);
        changed = true;
        continue;
      }
      int pack_index =
          pack_symbol != NULL ? pack_symbol->template_parameter_index : -1;
      if (pack_index < 0 && pack_symbol != NULL) {
        TypeIsTemplateParameterPlaceholder(pack_symbol->type, &pack_index);
      }
      TemplateArgument* value_pack =
          pack_index >= 0 && (size_t)pack_index < clone->args->length
              ? clone->args->value.p[(size_t)pack_index]
              : NULL;
      if (value_pack != NULL && value_pack->pack_arguments != NULL) {
        size_t expanded_start = expanded->length;
        bool materialized = true;
        for (size_t j = 0; j < value_pack->pack_arguments->length; j++) {
          ASTNode* replacement = TemplateArgumentMaterializeExpression(
              value_pack->pack_arguments->value.p[j], location);
          if (replacement == NULL) {
            materialized = false;
            break;
          }
          replacement->flags &= ~kASTPackExpansion;
          ASTNode* expr_init =
              NewExpressionInitializerASTNode(replacement, location);
          expr_init->parent = node;
          expr_init->child_id = (int)expanded->length;
          VectorAppend(expanded, expr_init);
        }
        if (materialized) {
          ASTNodeDelete(initializer);
          changed = true;
          continue;
        }
        while (expanded->length > expanded_start) {
          ASTNodeDelete(VectorLast(expanded));
          VectorPop(expanded);
        }
      }
    }
    if (initializer != NULL && initializer->op == AST_OP(designated_init)) {
      DesignatedInitializerASTNode* designated =
          (DesignatedInitializerASTNode*)initializer;
      ASTNode* init = designated->init;
      if (init != NULL && init->op == AST_OP(expr_init)) {
        ExpressionInitializerASTNode* expr_init =
            (ExpressionInitializerASTNode*)init;
        if (expr_init->expr != NULL &&
            (expr_init->expr->flags & kASTPackExpansion) != 0 &&
            designated->designators != NULL &&
            designated->designators->length == 1) {
          Designator* designator = designated->designators->value.p[0];
          const char* member_name =
              designator != NULL &&
                      designator->designator_type == kDesignatorStruct &&
                      !designator->is_resolved_member &&
                      designator->value.struct_member_name != NULL
                  ? designator->value.struct_member_name->value
                  : NULL;
          bool multiple_packs = false;
          pack_symbol = PackExpansionExpressionSymbol(clone, expr_init->expr,
                                                      &multiple_packs);
          if (multiple_packs) {
            SyntaxError(clone->parser->syntax,
                        "pack expansion argument packs have different lengths");
          }
          Vector* replacements =
              pack_symbol != NULL
                  ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
                  : NULL;
          if (member_name != NULL && replacements != NULL) {
            for (size_t j = 0; j < replacements->length; j++) {
              ASTNode* replacement = ClonePackExpansionPattern(
                  clone, expr_init->expr, pack_symbol,
                  replacements->value.p[j], j);
              ASTNode* expanded_init =
                  NewExpressionInitializerASTNode(replacement, location);
              Vector* designators = NewVector();
              String field_name;
              StringInit(&field_name, NULL);
              LambdaCapturePackElementName(&field_name, member_name, j);
              VectorAppend(designators,
                           NewStructDesignator(NewString(field_name.value)));
              StringDestruct(&field_name);
              ASTNode* expanded_designated =
                  NewDesignatedInitializerASTNode(designators, expanded_init,
                                                  location);
              expanded_designated->parent = node;
              expanded_designated->child_id = (int)expanded->length;
              VectorAppend(expanded, expanded_designated);
            }
            ASTNodeDelete(initializer);
            changed = true;
            continue;
          }
        }
      }
    }
    if (initializer != NULL && initializer->op == AST_OP(expr_init)) {
      ExpressionInitializerASTNode* expr_init_node =
          (ExpressionInitializerASTNode*)initializer;
      if (expr_init_node->expr != NULL &&
          (expr_init_node->expr->flags & kASTPackExpansion) != 0) {
        bool multiple_packs = false;
        pack_symbol = PackExpansionExpressionSymbol(clone, expr_init_node->expr,
                                                    &multiple_packs);
        if (multiple_packs) {
          SyntaxError(clone->parser->syntax,
                      "pack expansion argument packs have different lengths");
        }
        Vector* replacements =
            pack_symbol != NULL
                ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
                : NULL;
        size_t template_argument_pack_length = 0;
        bool template_argument_multiple_packs = false;
        bool has_template_argument_pack = PackExpansionTemplateArgumentInfo(
            clone, expr_init_node->expr, &template_argument_pack_length,
            &template_argument_multiple_packs);
        if (template_argument_multiple_packs) {
          SyntaxError(clone->parser->syntax,
                      "pack expansion argument packs have different lengths");
        }
        if (replacements != NULL) {
          for (size_t j = 0; j < replacements->length; j++) {
            ASTNode* replacement = ClonePackExpansionPattern(
                clone, expr_init_node->expr, pack_symbol,
                replacements->value.p[j], j);
            ASTNode* expanded_init =
                NewExpressionInitializerASTNode(replacement, location);
            expanded_init->parent = node;
            expanded_init->child_id = (int)expanded->length;
            VectorAppend(expanded, expanded_init);
          }
          ASTNodeDelete(initializer);
          changed = true;
          continue;
        }
        // A type-pack pattern such as `integral_constant<bool, Trait<Ts>()>()...`
        // names no function parameter pack; expand it the same way call
        // actuals are expanded (`f(Trait<Ts>()...)`).
        if (has_template_argument_pack) {
          for (size_t j = 0; j < template_argument_pack_length; j++) {
            ASTNode* replacement = ClonePackExpansionPattern(
                clone, expr_init_node->expr, NULL, NULL, j);
            ASTNode* expanded_init =
                NewExpressionInitializerASTNode(replacement, location);
            expanded_init->parent = node;
            expanded_init->child_id = (int)expanded->length;
            VectorAppend(expanded, expanded_init);
          }
          ASTNodeDelete(initializer);
          changed = true;
          continue;
        }
        if (ExpandBracedInitFromTemplatePack(clone, expr_init_node->expr,
                                             expanded, location, node)) {
          ASTNodeDelete(initializer);
          changed = true;
          continue;
        }
        if (pack_symbol == NULL &&
            !ClonePatternReferencesUnresolvedPack(clone,
                                                  expr_init_node->expr)) {
          expr_init_node->expr->flags &= ~kASTPackExpansion;
        }
        Vector* capture_replacements =
            LambdaCapturePackFieldReplacements(expr_init_node->expr, CloneLambdaClosureOwner(clone));
        const char* capture_name =
            LambdaCapturePackMemberName(expr_init_node->expr);
        if (capture_replacements != NULL && capture_name != NULL) {
          for (size_t j = 0; j < capture_replacements->length; j++) {
            ASTNode* replacement = CloneLambdaCapturePackPattern(
                clone, expr_init_node->expr, capture_name,
                capture_replacements->value.p[j], j);
            ASTNode* expanded_init =
                NewExpressionInitializerASTNode(replacement, location);
            expanded_init->parent = node;
            expanded_init->child_id = (int)expanded->length;
            VectorAppend(expanded, expanded_init);
          }
          VectorDelete(capture_replacements);
          ASTNodeDelete(initializer);
          changed = true;
          continue;
        }
      }
    }
    if (initializer != NULL) {
      initializer->parent = node;
      initializer->child_id = (int)expanded->length;
    }
    VectorAppend(expanded, initializer);
  }
  if (changed) {
    VectorDelete(braced->initializers);
    braced->initializers = expanded;
  } else {
    VectorDelete(expanded);
  }
}

/* The identity value for an empty unary fold expression: `&&` folds to true,
 * `||` to false, and `,` to void(). Any other operator is ill-formed. */
static ASTNode* NewFoldIdentity(ASTOpcode op, SourceLocation location,
                                TypeParser* parser) {
  if (op == AST_OP(logand)) {
    return NewIntConstantASTNode(1, NewTypeRecordWithSize(kTypeBool, kQualPlain),
                                 location);
  }
  if (op == AST_OP(logor)) {
    return NewIntConstantASTNode(0, NewTypeRecordWithSize(kTypeBool, kQualPlain),
                                 location);
  }
  if (op == AST_OP(comma)) {
    ASTNode* zero = NewIntConstantASTNode(
        0, NewTypeRecordWithSize(kTypeInt, kQualPlain), location);
    ASTNode* result = NewCastASTNode(
        NewTypeRecordWithSize(kTypeVoid, kQualPlain), location, zero);
    ((CastASTNode*)result)->kind = kCastStatic;
    return result;
  }
  SyntaxError(parser->syntax, "Empty fold expression is not supported for this operator");
  return NewIntConstantASTNode(0, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                               location);
}

static bool IsFoldOperatorOpcode(ASTOpcode op) {
  switch (op) {
    case AST_OP(mult):
    case AST_OP(div):
    case AST_OP(mod):
    case AST_OP(plus):
    case AST_OP(minus):
    case AST_OP(lshift):
    case AST_OP(rshift):
    case AST_OP(and):
    case AST_OP(exor):
    case AST_OP(bitor):
    case AST_OP(logand):
    case AST_OP(logor):
    case AST_OP(equal):
    case AST_OP(noteq):
    case AST_OP(less):
    case AST_OP(greater):
    case AST_OP(lesseq):
    case AST_OP(greatereq):
    case AST_OP(assign):
    case AST_OP(pluseq):
    case AST_OP(minuseq):
    case AST_OP(multeq):
    case AST_OP(diveq):
    case AST_OP(percenteq):
    case AST_OP(lshifteq):
    case AST_OP(rshifteq):
    case AST_OP(rshifteql):
    case AST_OP(rshifteqa):
    case AST_OP(andeq):
    case AST_OP(oreq):
    case AST_OP(exoreq):
    case AST_OP(comma):
    case AST_OP(dotstar):
    case AST_OP(arrowstar):
      return true;
    default:
      return false;
  }
}

typedef enum {
  kFoldPackFunction,
  kFoldPackTemplateArgument,
  kFoldPackLambdaCapture,
} FoldPackKind;

typedef struct {
  FoldPackKind kind;
  Symbol* symbol;
  int template_parameter_index;
  const char* capture_name;
  Vector* replacements;
  bool owns_replacements;
} FoldPackBinding;

typedef struct {
  TemplateFunctionBodyClone* clone;
  Vector bindings;
  size_t length;
  bool has_length;
  bool mismatched_lengths;
  bool unresolved_pack;
} FoldPackSearch;

static void DeleteFoldPackBindings(FoldPackSearch* search) {
  for (size_t i = 0; i < search->bindings.length; i++) {
    FoldPackBinding* binding = search->bindings.value.p[i];
    if (binding->owns_replacements) {
      VectorDelete(binding->replacements);
    }
    free(binding);
  }
  VectorDestruct(&search->bindings);
}

static bool FoldPackBindingMatches(FoldPackBinding* binding, FoldPackKind kind,
                                   Symbol* symbol,
                                   int template_parameter_index,
                                   const char* capture_name) {
  if (binding->kind != kind) {
    return false;
  }
  if (kind == kFoldPackTemplateArgument) {
    return binding->template_parameter_index == template_parameter_index;
  }
  if (kind != kFoldPackLambdaCapture) {
    return binding->symbol == symbol;
  }
  return binding->capture_name != NULL && capture_name != NULL &&
         strcmp(binding->capture_name, capture_name) == 0;
}

static void AddFoldPackBinding(FoldPackSearch* search, FoldPackKind kind,
                               Symbol* symbol, int template_parameter_index,
                               const char* capture_name,
                               Vector* replacements, size_t length,
                               bool owns_replacements) {
  for (size_t i = 0; i < search->bindings.length; i++) {
    FoldPackBinding* existing = search->bindings.value.p[i];
    if (FoldPackBindingMatches(existing, kind, symbol,
                               template_parameter_index, capture_name)) {
      if (owns_replacements) {
        VectorDelete(replacements);
      }
      return;
    }
  }
  FoldPackBinding* binding = calloc(1, sizeof(FoldPackBinding));
  binding->kind = kind;
  binding->symbol = symbol;
  binding->template_parameter_index = template_parameter_index;
  binding->capture_name = capture_name;
  binding->replacements = replacements;
  binding->owns_replacements = owns_replacements;
  VectorAppend(&search->bindings, binding);
  if (!search->has_length) {
    search->length = length;
    search->has_length = true;
  } else if (search->length != length) {
    search->mismatched_lengths = true;
  }
}

static TemplateArgument* ConcreteTemplateArgumentPack(
    TemplateFunctionBodyClone* clone, Symbol* symbol) {
  if (clone == NULL || symbol == NULL || clone->args == NULL) {
    return NULL;
  }
  int pack_index = symbol->template_parameter_index;
  if (pack_index < 0) {
    TypeIsTemplateParameterPlaceholder(symbol->type, &pack_index);
  }
  if (pack_index < 0 || (size_t)pack_index >= clone->args->length) {
    return NULL;
  }
  TemplateArgument* argument = clone->args->value.p[pack_index];
  return argument != NULL && argument->pack_arguments != NULL
             ? argument
             : NULL;
}

static void AddFoldTemplateArgumentPack(FoldPackSearch* search, int pack_index,
                                        size_t pack_length) {
  if (pack_index < 0 || search->clone->args == NULL ||
      (size_t)pack_index >= search->clone->args->length) {
    search->unresolved_pack = true;
    return;
  }
  TemplateArgument* argument = search->clone->args->value.p[pack_index];
  if (argument == NULL || argument->pack_arguments == NULL) {
    search->unresolved_pack = true;
    return;
  }
  AddFoldPackBinding(search, kFoldPackTemplateArgument, NULL, pack_index, NULL,
                     argument->pack_arguments, pack_length, false);
}

static bool FindFoldPacks(ASTNode* node, void* data, int child_id,
                          VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  FoldPackSearch* search = data;
  // `(f<N>(sizeof(T)), 0)...` names the type pack only through the operand.
  if ((node->op == AST_OP(sizeof) || node->op == AST_OP(alignof)) &&
      !((SizeofASTNode*)node)->is_pack_size &&
      ((SizeofASTNode*)node)->type_operand != NULL) {
    int pack_index = -1;
    size_t pack_length = 0;
    if (FindPackExpansionInType(((SizeofASTNode*)node)->type_operand,
                                search->clone->args, &pack_index,
                                &pack_length)) {
      AddFoldTemplateArgumentPack(search, pack_index, pack_length);
    }
  }
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    if (id->symbol != NULL && id->symbol->flags.is_parameter_pack) {
      Vector* replacements =
          MapFindPointerKey(&search->clone->pack_symbol_map, id->symbol);
      if (replacements != NULL) {
        AddFoldPackBinding(search, kFoldPackFunction, id->symbol, -1, NULL,
                           replacements, replacements->length, false);
        return true;
      }
      TemplateArgument* argument =
          ConcreteTemplateArgumentPack(search->clone, id->symbol);
      if (argument != NULL) {
        AddFoldPackBinding(search, kFoldPackTemplateArgument, id->symbol,
                           id->symbol->template_parameter_index, NULL,
                           argument->pack_arguments,
                           argument->pack_arguments->length, false);
        return true;
      }
      search->unresolved_pack = true;
      return true;
    }
  }
  Vector* template_arguments = NULL;
  ASTNodeShape shape = ASTNodeGetShape(node);
  if (shape == kASTShapeIdentifier) {
    template_arguments = ((IdentifierASTNode*)node)->template_arguments;
  } else if (shape == kASTShapeStructMember) {
    template_arguments = ((StructMemberASTNode*)node)->template_arguments;
  } else if (shape == kASTShapeConstant) {
    template_arguments = ((ConstantASTNode*)node)->template_arguments;
  }
  for (size_t i = 0;
       template_arguments != NULL && i < template_arguments->length; i++) {
    int pack_index = -1;
    size_t pack_length = 0;
    if (FindPackExpansionInTemplateArgument(
            template_arguments->value.p[i], search->clone->args, &pack_index,
            &pack_length)) {
      AddFoldTemplateArgumentPack(search, pack_index, pack_length);
    }
  }
  return true;
}

static void CollectFoldPacks(TemplateFunctionBodyClone* clone, ASTNode* pattern,
                             FoldPackSearch* search) {
  memset(search, 0, sizeof(*search));
  search->clone = clone;
  VectorInit(&search->bindings);
  ASTNodeVisit(pattern, FindFoldPacks, 0, search);
}

static ASTNode* CloneFoldPackElement(TemplateFunctionBodyClone* clone,
                                    ASTNode* pattern, FoldPackSearch* packs,
                                    size_t index) {
  Vector* element_args = TemplateArgumentVectorCopy(clone->args);
  for (size_t i = 0; i < packs->bindings.length; i++) {
    FoldPackBinding* binding = packs->bindings.value.p[i];
    if (binding->kind != kFoldPackTemplateArgument ||
        binding->template_parameter_index < 0 ||
        (size_t)binding->template_parameter_index >= element_args->length) {
      continue;
    }
    TemplateArgumentDelete(
        element_args->value.p[binding->template_parameter_index]);
    VectorSet(element_args, (size_t)binding->template_parameter_index,
              TemplateArgumentCopy(binding->replacements->value.p[index]));
  }
  ASTNode* pattern_clone =
      CloneDependentExpressionWithArgs(clone->parser, pattern, element_args);
  VectorDeleteWithContents(
      element_args, (VectorElementDestructor)TemplateArgumentDelete,
      /*free_element=*/false);
  if (pattern_clone == NULL) {
    pattern_clone = ASTNodeClone(pattern, IdentityCloneNode, NULL, NULL);
  }
  ASTNodeVisit(pattern_clone, DetachClonedPackExpansionCastTypes, 0, NULL);

  bool only_capture_packs = true;
  bool replaced_identifiers = false;
  for (size_t i = 0; i < packs->bindings.length; i++) {
    FoldPackBinding* binding = packs->bindings.value.p[i];
    if (binding->kind == kFoldPackFunction) {
      only_capture_packs = false;
      replaced_identifiers = true;
      ReplacePackIdentifierData replace = {
          .clone = clone,
          .from = binding->symbol,
          .to = binding->replacements->value.p[index],
          .element_index = index,
      };
      ASTNodeVisit(pattern_clone, ReplacePackIdentifierVisitor, 0, &replace);
    } else if (binding->kind == kFoldPackTemplateArgument) {
      only_capture_packs = false;
    } else if (binding->kind == kFoldPackLambdaCapture) {
      ReplaceLambdaCapturePackFieldData replace = {
          .clone = clone,
          .from_name = binding->capture_name,
          .to = binding->replacements->value.p[index],
          .element_index = index,
      };
      ASTNodeVisit(pattern_clone, ReplaceLambdaCapturePackFieldVisitor, 0,
                   &replace);
    }
  }
  if (only_capture_packs) {
    return pattern_clone;
  }
  if (!replaced_identifiers) {
    // The expression clone leaves explicit template arguments such as
    // `RoundUpTo<N>(sizeof(T))` dependent.
    ReplacePackIdentifierData replace = {
        .clone = clone,
        .element_index = index,
    };
    ASTNodeVisit(pattern_clone, ReplacePackIdentifierVisitor, 0, &replace);
  }
  ASTNodeVisit(pattern_clone, InstantiateClonedFunctionTemplateCallVisitor, 0,
               clone);
  return ASTNodeVisitAndTransform(
      pattern_clone, ReanalyzeClonedDependentFunctorCall, NULL);
}

static bool ExpandBracedInitFromTemplatePack(TemplateFunctionBodyClone* clone,
                                             ASTNode* pattern, Vector* expanded,
                                             SourceLocation location,
                                             ASTNode* parent) {
  FoldPackSearch packs;
  CollectFoldPacks(clone, pattern, &packs);
  if (packs.bindings.length == 0 || packs.unresolved_pack) {
    DeleteFoldPackBindings(&packs);
    return false;
  }
  if (packs.mismatched_lengths) {
    SyntaxError(clone->parser->syntax,
                "pack expansion argument packs have different lengths");
    DeleteFoldPackBindings(&packs);
    return false;
  }
  for (size_t j = 0; j < packs.length; j++) {
    ASTNode* replacement = CloneFoldPackElement(clone, pattern, &packs, j);
    if (replacement != NULL) {
      replacement->flags &= ~kASTPackExpansion;
    }
    ASTNode* expanded_init =
        NewExpressionInitializerASTNode(replacement, location);
    expanded_init->parent = parent;
    expanded_init->child_id = (int)expanded->length;
    VectorAppend(expanded, expanded_init);
  }
  DeleteFoldPackBindings(&packs);
  return true;
}

/* Expand a fold expression (`(... op pack)` / `(pack op ...)` / binary folds)
 * in a cloned body into a left- or right-associated chain of the operator over
 * the concrete pack elements, using NewFoldIdentity for the empty case. */
static ASTNode* ExpandClonedFoldExpression(TemplateFunctionBodyClone* clone,
                                           ASTNode* node) {
  if (node == NULL || (node->flags & kASTFoldExpression) == 0 ||
      !IsFoldOperatorOpcode(node->op)) {
    return node;
  }

  BinaryASTNode* fold = (BinaryASTNode*)node;
  ASTOpcode fold_op =
      node->op == AST_OP(rshifteql) || node->op == AST_OP(rshifteqa)
          ? AST_OP(rshifteq)
          : node->op;
  bool pack_on_left = (node->flags & kASTFoldPackOnLeft) != 0;
  ASTNode* pack_node = pack_on_left ? fold->left : fold->right;
  ASTNode* seed = pack_on_left ? fold->right : fold->left;
  if (ClonePatternExpandsMemberTemplateOwnPack(clone, pack_node)) {
    return node;
  }
  FoldPackSearch packs;
  CollectFoldPacks(clone, pack_node, &packs);
  if (packs.bindings.length == 0) {
    const char* capture_name = LambdaCapturePackMemberName(pack_node);
    Vector* replacements = LambdaCapturePackFieldReplacements(
        pack_node, CloneLambdaClosureOwner(clone));
    if (capture_name != NULL && replacements != NULL) {
      AddFoldPackBinding(&packs, kFoldPackLambdaCapture, NULL, -1,
                         capture_name, replacements, replacements->length,
                         true);
      packs.unresolved_pack = false;
    } else if (replacements != NULL) {
      VectorDelete(replacements);
    }
  }
  if (packs.bindings.length == 0 || packs.unresolved_pack) {
    DeleteFoldPackBindings(&packs);
    return node;
  }
  if (packs.mismatched_lengths) {
    SyntaxError(clone->parser->syntax,
                "pack expansion argument packs have different lengths");
    DeleteFoldPackBindings(&packs);
    return NewIntConstantASTNode(
        0, NewTypeRecordWithSize(kTypeInt, kQualPlain), node->location);
  }
  if (packs.length == 0) {
    DeleteFoldPackBindings(&packs);
    if (seed != NULL) {
      return seed;
    }
    return NewFoldIdentity(fold_op, node->location, clone->parser);
  }

  if (pack_on_left) {
    ASTNode* result = seed != NULL
                          ? seed
                          : CloneFoldPackElement(clone, pack_node, &packs,
                                                 packs.length - 1);
    size_t start = seed != NULL ? packs.length : packs.length - 1;
    for (size_t i = start; i > 0; i--) {
      ASTNode* left =
          CloneFoldPackElement(clone, pack_node, &packs, i - 1);
      result = NewBinaryASTNode(fold_op, NULL, node->location, left, result);
    }
    DeleteFoldPackBindings(&packs);
    return result;
  }

  ASTNode* result = seed != NULL
                        ? seed
                        : CloneFoldPackElement(clone, pack_node, &packs, 0);
  size_t start = seed != NULL ? 0 : 1;
  for (size_t i = start; i < packs.length; i++) {
    ASTNode* right = CloneFoldPackElement(clone, pack_node, &packs, i);
    result = NewBinaryASTNode(fold_op, NULL, node->location, result, right);
  }
  DeleteFoldPackBindings(&packs);
  return result;
}

/* Expand a scalar member-initializer whose initializer is a parameter-pack
 * expansion into a concrete assignment.  A variadic constructor initializing a
 * scalar member -- e.g. `__node(Args&&... args) : __value(forward<Args>(args)...)`
 * with `__value` an `int` -- is lowered by the constructor-preamble builder to a
 * plain assignment `this->__value = forward<Args>(args)...` rather than a
 * constructor call, so it never passes through RewriteClonedDependentNewInitializer.
 * Its pack must still be expanded against this instantiation: an empty pack
 * value-initializes the scalar, a single element supplies the value, and more
 * than one element is ill-formed.  Without this the unexpanded pattern (with
 * `args` still of pack type) survives, leaving the instantiated constructor body
 * with an unexpanded pack -- which code generation then silently skips, yielding
 * an undefined constructor symbol at link/run time. */
static void ExpandClonedScalarMemberInitPack(TemplateFunctionBodyClone* clone,
                                              ASTNode* node) {
  if (node == NULL || node->op != AST_OP(assign) ||
      (node->flags & kASTDependentNewInitializer) != 0) {
    return;
  }
  BinaryASTNode* assign = (BinaryASTNode*)node;
  if (assign->right == NULL ||
      (assign->right->flags & kASTPackExpansion) == 0) {
    return;
  }
  bool multiple_packs = false;
  Symbol* pack_symbol =
      PackExpansionExpressionSymbol(clone, assign->right, &multiple_packs);
  size_t template_argument_pack_length = 0;
  bool template_argument_multiple_packs = false;
  // `first(std::get<I>(args)...)` expands a template parameter pack.
  bool has_template_argument_pack =
      pack_symbol == NULL &&
      PackExpansionTemplateArgumentInfo(clone, assign->right,
                                        &template_argument_pack_length,
                                        &template_argument_multiple_packs);
  if (multiple_packs || template_argument_multiple_packs) {
    SyntaxError(clone->parser->syntax,
                "pack expansion argument packs have different lengths");
  }
  Vector* replacements =
      pack_symbol != NULL
          ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
          : NULL;
  size_t length = replacements != NULL ? replacements->length
                                       : template_argument_pack_length;
  if (replacements == NULL && !has_template_argument_pack) {
    // The pack belongs to an enclosing, not-yet-instantiated template: leave the
    // pattern intact for the later (member-template) clone to expand.
    return;
  }
  if (length > 1) {
    SyntaxError(clone->parser->syntax,
                "too many initializers for scalar member");
    return;
  }
  TypeRecord* scalar_type =
      node->type != NULL
          ? node->type
          : (assign->left != NULL ? assign->left->type : NULL);
  ASTNode* pattern = ASTNodeMove(assign->right);
  ASTNode* expanded =
      length == 1
          ? ClonePackExpansionPattern(
                clone, pattern, pack_symbol,
                replacements != NULL ? replacements->value.p[0] : NULL, 0)
          : NewIntConstantASTNode(0, TypeRecordCopy(scalar_type),
                                  node->location);
  ASTNodeDelete(pattern);
  expanded->parent = node;
  expanded->child_id = 1;
  assign->right = expanded;
  node->flags &= ~kASTPackExpansion;
}

/* Build the member-access constructor call `receiver.Tag(actuals)` for a
 * dependent `new` initializer whose type resolved to the class `record`. */
static ASTNode* NewClonedDependentConstructorCall(TypeRecord* record,
                                                  ASTNode* receiver,
                                                  Vector* actuals,
                                                  SourceLocation location) {
  ASTNode* member = NewStringConstantASTNode(
      NewString(record->info.struct_info->tag_name->value), NULL, location);
  ASTNode* member_access =
      NewBinaryASTNode(AST_OP(dot), NULL, location, receiver, member);
  // A new-expression creates a complete object.
  CXXPrependCompleteObjectArgument(record, actuals, /*complete_object=*/true,
                                   location);
  ASTNode* call =
      NewVectorASTNode(AST_OP(call), NULL, location, member_access, actuals);
  call->flags |= kASTDependentFunctorCall;
  return call;
}

static StructMember* FindStaticNonTemplateCopyConstruct(Struct* str) {
  StructMember* head = FindStructMemberByName(str, "CopyConstruct");
  for (StructMember* member = head; member != NULL;
       member = member->overload_next) {
    if (!member->is_static || member->symbol == NULL ||
        member->symbol->flags.is_template || member->symbol->type == NULL ||
        !TypeIsFunction(member->symbol->type)) {
      continue;
    }
    if (member->symbol->type->info.function.prototype.length == 2) {
      return member;
    }
  }
  return NULL;
}

static ASTNode* NewClonedMessageLiteArenaCopyCall(TypeRecord* type,
                                                  Vector* actuals,
                                                  SourceLocation location) {
  if (type == NULL || type->info.struct_info == NULL ||
      type->info.struct_info->tag_name == NULL ||
      type->info.struct_info->tag_name->value == NULL ||
      strcmp(type->info.struct_info->tag_name->value, "MessageLite") != 0 ||
      actuals == NULL || actuals->length != 2) {
    return NULL;
  }
  StructMember* copy =
      FindStaticNonTemplateCopyConstruct(type->info.struct_info);
  if (copy == NULL || copy->symbol == NULL ||
      copy->symbol->type == NULL) {
    return NULL;
  }
  TypeRecord* return_type = copy->symbol->type->next;
  ASTNode* callee = NewStructMemberASTNode(copy, location);
  return NewVectorASTNode(AST_OP(call), return_type, location, callee, actuals);
}

/* `*receiver = (T){}` copy-assigns into storage that placement new has not
 * constructed.  That is a byte copy only when T is trivially copyable; a
 * member's assignment would release what the garbage storage seems to own (a
 * hash set's table), and is ill-formed when deleted (`std::atomic` deletes
 * `RefcountedRep::operator=`).
 * Value-initialization instead zero-fills the storage and default-constructs
 * in place.  The zero-fill is an empty braced init marked analyzed so later
 * passes do not also apply default member initializers; the constructor does
 * that. */
static ASTNode* NewClonedInPlaceAggregateValueInit(
    TypeRecord* type, ASTNode* receiver, SourceLocation location) {
  TypeRecordCalculateSize(type);
  ASTNode* zero_target = ASTNodeClone(receiver, IdentityCloneNode, NULL, NULL);
  ASTNode* zero = NewBinaryASTNode(
      AST_OP(init), type, location, zero_target,
      NewBracedInitializerASTNode(NewVector(), NULL, location));
  zero->flags |= kASTAnalyzed | kASTValueInitMemzero;
  ASTNode* ctor =
      NewClonedDependentConstructorCall(type, receiver, NewVector(), location);
  Vector* statements = NewVector();
  VectorAppend(statements, NewExpressionStatementASTNode(zero, location));
  VectorAppend(statements, NewExpressionStatementASTNode(ctor, location));
  return NewUnaryASTNode(
      AST_OP(stmt_expr), NewTypeRecordWithSize(kTypeVoid, kQualPlain), location,
      NewCompoundStatementASTNode(statements, location));
}

static ASTNode* NewClonedAggregateValueInitialization(
    TemplateFunctionBodyClone* clone, TypeRecord* type, ASTNode* receiver,
    SourceLocation location) {
  Struct* str = type->info.struct_info;
  if (str != NULL && !str->cxx_special_members_complete &&
      clone->parser != NULL && str->tag_symbol != NULL) {
    AddImplicitCXXSpecialMembers(clone->parser, str, str->tag_symbol);
  }
  if ((CXXTypeSpecialMemberIsDeleted(type, kCXXSpecialMemberMoveAssignment) ||
       !CXXTypeIsTriviallyCopyable(type)) &&
      CXXRecordHasDefaultConstructor(type)) {
    return NewClonedInPlaceAggregateValueInit(type, receiver, location);
  }
  Symbol* storage = SyntaxNewTemporary(clone->parser->syntax, type);
  ASTNode* literal = NewCompoundLiteralASTNode(
      NewIdentifierASTNode(storage, location), location,
      NewBracedInitializerASTNode(NewVector(), NULL, location));
  return NewBinaryASTNode(AST_OP(assign), type, location, receiver, literal);
}

// The values a braced `new` initializer's pack expansion `init` expands to in
// this instantiation, or NULL while the pack is unresolved.  A pack already
// bound to the instantiated function's (non-pack) formals, or to a single
// mapped symbol, is returned in a new vector the caller deletes through
// `*owned`.
static Vector* ClonedNewInitializerPackReplacements(
    TemplateFunctionBodyClone* clone, ASTNode* init, Symbol** pack_symbol_out,
    Vector** owned) {
  *owned = NULL;
  bool multiple_packs = false;
  Symbol* pack_symbol =
      PackExpansionExpressionSymbol(clone, init, &multiple_packs);
  *pack_symbol_out = pack_symbol;
  if (pack_symbol == NULL) {
    return NULL;
  }
  Vector* replacements = MapFindPointerKey(&clone->pack_symbol_map, pack_symbol);
  if ((replacements == NULL || replacements->length == 0) &&
      clone->to_func != NULL && TypeIsFunction(clone->to_func)) {
    Vector* matched = NewVector();
    for (size_t fi = 0; fi < clone->to_func->info.function.prototype.length;
         fi++) {
      Symbol* formal = clone->to_func->info.function.prototype.value.p[fi];
      if (formal != NULL && !formal->flags.is_parameter_pack &&
          StringEqualString(&formal->name, &pack_symbol->name)) {
        VectorAppend(matched, formal);
      }
    }
    if (matched->length != 0) {
      *owned = matched;
      return matched;
    }
    VectorDelete(matched);
  }
  if (replacements == NULL) {
    Symbol* single = MapFindPointerKey(&clone->symbol_map, pack_symbol);
    if (single != NULL && !single->flags.is_parameter_pack) {
      Vector* matched = NewVector();
      VectorAppend(matched, single);
      *owned = matched;
      return matched;
    }
  }
  return replacements;
}

/* Rewrite a deferred `new` initializer (parsed as an assignment while T was
 * dependent) now that T has resolved to a concrete type.
 *
 *   * `new T(expr)` copy/direct-init becomes a constructor call
 *     `receiver.T(expr)` when T is a class, and stays a scalar assignment
 *     otherwise.
 *   * `new T()` value-init (flagged kASTDependentNewValueInit) becomes a
 *     default constructor call `receiver.T()` when T is a class with a
 *     constructor, preceded by a zero-fill unless that constructor is
 *     user-provided.  An aggregate is zero-initialized in place and then
 *     default-constructed unless it is trivially copyable, which keeps
 *     `*receiver = (T){}`.  A scalar keeps `*receiver = 0`. */
static ASTNode* RewriteClonedDependentNewInitializer(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node == NULL || node->op != AST_OP(assign) ||
      (node->flags & kASTDependentNewInitializer) == 0 || node->type == NULL) {
    return node;
  }
  BinaryASTNode* assign = (BinaryASTNode*)node;
  if (assign->left == NULL || assign->right == NULL) {
    return node;
  }
  // If the allocated type is still dependent (e.g. a `typename X<Target,T>::type`
  // whose member-template parameter `Target` is not yet concrete during the
  // enclosing class-template instantiation), leave the deferred initializer
  // intact.  Rewriting it now against the unresolved placeholder would bake in a
  // wrong scalar zero-init and lose the dependent-type information the later
  // member-template instantiation needs to resolve the real class type.
  if (CloneProducesMemberTemplate(clone) ||
      TypeContainsTemplateParameter(node->type) ||
      TypeDependentOf(node->type)->dependent_member_name != NULL ||
      (node->type->type & kTypeUnknown) != 0) {
    return node;
  }
  bool is_class = TypeIsStructOrUnion(node->type) &&
                  node->type->info.struct_info != NULL &&
                  node->type->info.struct_info->tag_name != NULL;

  if ((node->flags & kASTDependentNewValueInit) != 0) {
    if (is_class && CXXRecordHasDefaultConstructorMember(node->type)) {
      // Class with a constructor: value-init runs the default constructor,
      // after zero-filling the object unless that constructor is
      // user-provided.
      Struct* str = node->type->info.struct_info;
      if (!CXXConstructorSetHasUserProvidedDefault(
              node->type, FindStructMember(str, str->tag_name))) {
        return NewClonedInPlaceAggregateValueInit(
            node->type, ASTNodeMove(assign->left), node->location);
      }
      return NewClonedDependentConstructorCall(node->type,
                                               ASTNodeMove(assign->left),
                                               NewVector(), node->location);
    }
    if (is_class) {
      return NewClonedAggregateValueInitialization(
          clone, node->type, ASTNodeMove(assign->left), node->location);
    }
    // Scalar: the placeholder `*receiver = 0` already zero-initializes it.
    node->flags &= ~(kASTDependentNewInitializer | kASTDependentNewValueInit);
    return node;
  }

  if (!is_class) {
    if (assign->right != NULL && assign->right->op == AST_OP(braced_init)) {
      BracedInitializerASTNode* braced =
          (BracedInitializerASTNode*)assign->right;
      bool dependent_initializer = false;
      for (size_t i = 0; i < braced->initializers->length; i++) {
        ASTNode* init = braced->initializers->value.p[i];
        if (init != NULL &&
            ((init->flags & kASTPackExpansion) != 0 ||
             DependentExpressionContainsTemplateParameter(init))) {
          dependent_initializer = true;
          break;
        }
      }
      if (dependent_initializer) {
        return node;
      }
      if (braced->initializers->length > 1) {
        SyntaxError(clone->parser->syntax,
                    "too many initializers for scalar new-expression");
        return node;
      }
      ASTNode* replacement = braced->initializers->length == 1
          ? ASTNodeMove(braced->initializers->value.p[0])
          : NewIntConstantASTNode(0, TypeRecordCopy(node->type),
                                  node->location);
      replacement->parent = node;
      replacement->child_id = 1;
      ASTNodeDelete(assign->right);
      assign->right = replacement;
      return node;
    }
    // `new T(expr)` where T resolved to a scalar keeps its scalar assignment.
    // When the initializer is a parameter-pack expansion (e.g. the allocator's
    // `new (ptr) U(std::forward<Args>(args)...)` with U deduced to a scalar),
    // expand it here against this instantiation's pack: an empty pack
    // value-initializes the scalar (`*receiver = 0`), a single-element pack
    // supplies the value, and more than one element is ill-formed.  Otherwise
    // the unexpanded pack would survive as a stray `*receiver = forward(args)`
    // whose callee template arguments are never substituted.
    if (assign->right != NULL &&
        (assign->right->flags & kASTPackExpansion) != 0) {
      bool multiple_packs = false;
      Symbol* pack_symbol =
          PackExpansionExpressionSymbol(clone, assign->right, &multiple_packs);
      if (multiple_packs) {
        SyntaxError(clone->parser->syntax,
                    "pack expansion argument packs have different lengths");
      }
      Vector* replacements =
          pack_symbol != NULL
              ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
              : NULL;
      if (replacements != NULL) {
        if (replacements->length > 1) {
          SyntaxError(clone->parser->syntax,
                      "too many initializers for scalar new-expression");
          return node;
        }
        ASTNode* pattern = ASTNodeMove(assign->right);
        ASTNode* expanded =
            replacements->length == 1
                ? ClonePackExpansionPattern(clone, pattern, pack_symbol,
                                            replacements->value.p[0], 0)
                : NewIntConstantASTNode(0, TypeRecordCopy(node->type),
                                        node->location);
        ASTNodeDelete(pattern);
        expanded->parent = node;
        expanded->child_id = 1;
        assign->right = expanded;
        node->flags &= ~kASTPackExpansion;
      }
    }
    return node;
  }
  Vector* actuals = NewVector();
  if (assign->right != NULL && assign->right->op == AST_OP(braced_init)) {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)assign->right;
    // Every pack must be expandable before any entry is consumed: leaving
    // the list half-moved makes the next clone of this node read NULLs.
    for (size_t i = 0; i < braced->initializers->length; i++) {
      ASTNode* init = braced->initializers->value.p[i];
      if (init != NULL && (init->flags & kASTPackExpansion) != 0) {
        Symbol* pack_symbol = NULL;
        Vector* matched_formals = NULL;
        Vector* replacements = ClonedNewInitializerPackReplacements(
            clone, init, &pack_symbol, &matched_formals);
        if (matched_formals != NULL) {
          VectorDelete(matched_formals);
        }
        if (replacements == NULL) {
          VectorDelete(actuals);
          return node;
        }
      }
    }
    for (size_t i = 0; i < braced->initializers->length; i++) {
      ASTNode* init = braced->initializers->value.p[i];
      if (init != NULL && (init->flags & kASTPackExpansion) != 0) {
        Symbol* pack_symbol = NULL;
        Vector* matched_formals = NULL;
        Vector* replacements = ClonedNewInitializerPackReplacements(
            clone, init, &pack_symbol, &matched_formals);
        for (size_t j = 0; j < replacements->length; j++) {
          VectorAppend(actuals,
                       ClonePackExpansionPattern(clone, init, pack_symbol,
                                                 replacements->value.p[j], j));
        }
        if (matched_formals != NULL) {
          VectorDelete(matched_formals);
        }
        ASTNodeDelete(init);
        braced->initializers->value.p[i] = NULL;
      } else {
        VectorAppend(actuals, ASTNodeMove(braced->initializers->value.p[i]));
      }
    }
    ASTNodeDelete(assign->right);
  } else if (assign->right != NULL &&
             (assign->right->flags & kASTPackExpansion) != 0) {
    // `new (ptr) T(std::forward<Args>(args)...)`: expand the initializer pack
    // against this instantiation before it becomes constructor arguments.  An
    // empty pack value-initializes T (handled below for an aggregate); a
    // non-empty pack supplies one actual per element.  Without this the raw
    // pack-expansion pattern would survive as a single bogus argument whose
    // callee template arguments are never substituted.
    bool multiple_packs = false;
    Symbol* pack_symbol =
        PackExpansionExpressionSymbol(clone, assign->right, &multiple_packs);
    if (multiple_packs) {
      SyntaxError(clone->parser->syntax,
                  "pack expansion argument packs have different lengths");
    }
    Vector* replacements =
        pack_symbol != NULL
            ? MapFindPointerKey(&clone->pack_symbol_map, pack_symbol)
            : NULL;
    if (replacements == NULL) {
      // The pack is not resolvable at this level (e.g. it belongs to an
      // enclosing template): leave the deferred initializer for a later clone.
      VectorDelete(actuals);
      return node;
    }
    ASTNode* pattern = ASTNodeMove(assign->right);
    for (size_t i = 0; i < replacements->length; i++) {
      VectorAppend(actuals,
                   ClonePackExpansionPattern(clone, pattern, pack_symbol,
                                             replacements->value.p[i], i));
    }
    ASTNodeDelete(pattern);
  } else {
    VectorAppend(actuals, ASTNodeMove(assign->right));
  }

  ASTNode* receiver = ASTNodeMove(assign->left);
  if (actuals->length == 0 &&
      !CXXRecordHasDefaultConstructorMember(node->type)) {
    // Empty pack: `new (p) T(forward<Args>(args)...)` with no arguments
    // value-initializes T.
    VectorDelete(actuals);
    return NewClonedAggregateValueInitialization(clone, node->type, receiver,
                                                node->location);
  }
  ASTNode* message_lite_copy =
      NewClonedMessageLiteArenaCopyCall(node->type, actuals, node->location);
  if (message_lite_copy != NULL) {
    return message_lite_copy;
  }
  return NewClonedDependentConstructorCall(node->type, receiver, actuals,
                                           node->location);
}

/* True if `node` or any ancestor is itself a pack expansion (so it will be
 * materialized per-element by the surrounding expansion, not here). */
static bool ASTNodeWithinPackExpansion(ASTNode* node) {
  for (ASTNode* current = node; current != NULL; current = current->parent) {
    if ((current->flags & kASTPackExpansion) != 0) {
      return true;
    }
  }
  return false;
}

/* True if `node` sits inside a pack-expansion pattern (`pattern...`) whose pack
 * is NOT resolved by this clone -- i.e. it belongs to a not-yet-instantiated
 * nested/member template (e.g. `std::forward<Args>(args)...` in a variadic
 * member template while its enclosing class template is being instantiated).
 * Sub-expressions of such a pattern must be left untouched: their per-element
 * expansion happens later, at the member template's own instantiation, so
 * concretizing their template arguments now (against the enclosing class's
 * arguments) would bind the wrong pack. */
static bool ASTNodeWithinUnresolvedPackExpansion(TemplateFunctionBodyClone* clone,
                                                 ASTNode* node) {
  for (ASTNode* current = node; current != NULL; current = current->parent) {
    if ((current->flags & kASTPackExpansion) != 0 &&
        ClonePatternReferencesUnresolvedPack(clone, current)) {
      return true;
    }
  }
  return false;
}

static StructMember* FindClonedConcreteMember(Struct* receiver,
                                               StructMember* source) {
  if (receiver == NULL || source == NULL || source->symbol == NULL) {
    return NULL;
  }
  TypeRecord* source_type = source->symbol->type;
  String* lookup_name = &source->symbol->name;
  if (source_type != NULL && TypeIsFunction(source_type) &&
      source_type->info.function.is_constructor &&
      receiver->tag_name != NULL) {
    lookup_name = receiver->tag_name;
  }
  StructMember* head = FindStructMember(receiver, lookup_name);
  if (head == NULL || source_type == NULL || !TypeIsFunction(source_type)) {
    return head;
  }

  StructMember* match = NULL;
  for (StructMember* candidate = head; candidate != NULL;
       candidate = candidate->overload_next) {
    TypeRecord* candidate_type =
        candidate->symbol != NULL ? candidate->symbol->type : NULL;
    if (candidate_type == NULL || !TypeIsFunction(candidate_type) ||
        candidate_type->info.function.prototype.length !=
            source_type->info.function.prototype.length) {
      continue;
    }
    CXXSpecialMemberKind source_kind =
        source_type->info.function.cxx_special_member_kind;
    if (source_kind != kCXXSpecialMemberNone &&
        candidate_type->info.function.cxx_special_member_kind != source_kind) {
      continue;
    }
    bool parameter_match = true;
    for (size_t i = 1; i < source_type->info.function.prototype.length; i++) {
      Symbol* source_parameter =
          source_type->info.function.prototype.value.p[i];
      Symbol* candidate_parameter =
          candidate_type->info.function.prototype.value.p[i];
      if (source_parameter == NULL || candidate_parameter == NULL) {
        parameter_match = source_parameter == candidate_parameter;
      } else if (!TypeContainsTemplateParameter(source_parameter->type) &&
                 !TypeEqual(source_parameter->type,
                            candidate_parameter->type)) {
        parameter_match = false;
      }
      if (!parameter_match) {
        break;
      }
    }
    if (parameter_match) {
      if (match != NULL) {
        return NULL;
      }
      match = candidate;
    }
  }
  return match;
}

static Symbol* FindClonedOwnerMemberSymbol(TemplateFunctionBodyClone* clone,
                                           Symbol* source) {
  if (clone == NULL || source == NULL || clone->from_owner == NULL ||
      clone->to_owner == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < clone->from_owner->members.length; i++) {
    StructMember* original = clone->from_owner->members.value.p[i];
    if (original == NULL || original->symbol != source) {
      continue;
    }
    // Implicit members may be declared later in the instantiation, so their
    // positions differ from the pattern's.
    bool implicit = original->is_member_function && source->type != NULL &&
                    TypeIsFunction(source->type) &&
                    source->type->info.function.is_implicitly_declared;
    StructMember* concrete = !implicit && i < clone->to_owner->members.length
                                 ? clone->to_owner->members.value.p[i]
                                 : NULL;
    if (concrete != NULL && concrete->symbol != NULL &&
        concrete->is_static == original->is_static &&
        concrete->is_member_function == original->is_member_function &&
        StringEqualString(&concrete->symbol->name, &source->name)) {
      return concrete->symbol;
    }
    concrete = FindClonedConcreteMember(clone->to_owner, original);
    return concrete != NULL ? concrete->symbol : NULL;
  }
  // An in-class static data member is also injected into the class scope as a
  // clone, and member-function bodies name that clone.  Pointer identity does
  // not find it.  Match the class member by name and declaration location, then
  // use the instantiated member (whose initializer has been substituted).
  StructMember* named = FindStructMember(clone->from_owner, &source->name);
  if (named != NULL && named->is_static && !named->is_member_function &&
      named->symbol != NULL && named->symbol->location == source->location &&
      named->symbol->storage == source->storage) {
    StructMember* concrete =
        FindStructMember(clone->to_owner, &source->name);
    if (concrete != NULL && concrete->is_static &&
        !concrete->is_member_function && concrete->symbol != NULL) {
      return concrete->symbol;
    }
  }
  return NULL;
}

static Struct* ClonedNestedConstructorEnclosingTarget(
    TemplateFunctionBodyClone* clone, Struct* source_nested);

/* A member of another class nested in the template (`F::~F` called from
 * `D::~D` for `struct D : F`).  A body that does not depend on the template's
 * parameters is resolved when the template is parsed and names the member of
 * the pattern's `F`; the instantiation calls its own `F`.  Returns the
 * instantiation's class type through `target_type`. */
static StructMember* FindClonedNestedClassMember(
    TemplateFunctionBodyClone* clone, Struct* source_nested, Symbol* source,
    TypeRecord** target_type) {
  if (clone == NULL || source_nested == NULL || source == NULL ||
      source_nested == clone->from_owner || source_nested->tag_name == NULL) {
    return NULL;
  }
  Struct* lookup_owner =
      ClonedNestedConstructorEnclosingTarget(clone, source_nested);
  if (lookup_owner == NULL) {
    return NULL;
  }
  StructMember* nested_member =
      FindStructMember(lookup_owner, source_nested->tag_name);
  if (nested_member == NULL || nested_member->symbol == NULL ||
      nested_member->symbol->type == NULL ||
      !TypeIsStructOrUnion(nested_member->symbol->type) ||
      nested_member->symbol->type->info.struct_info == source_nested) {
    return NULL;
  }
  Struct* target = nested_member->symbol->type->info.struct_info;
  for (size_t i = 0; i < source_nested->members.length; i++) {
    StructMember* original = source_nested->members.value.p[i];
    for (StructMember* overload = original; overload != NULL;
         overload = overload->overload_next) {
      if (overload->symbol != source) {
        continue;
      }
      StructMember* concrete = FindClonedConcreteMember(target, overload);
      if (concrete != NULL && target_type != NULL) {
        *target_type = nested_member->symbol->type;
      }
      return concrete;
    }
  }
  return NULL;
}

static Symbol* FindClonedNestedClassMemberSymbol(
    TemplateFunctionBodyClone* clone, Symbol* source) {
  if (source == NULL || source->type == NULL) {
    return NULL;
  }
  // `Item::flag` in an enclosing class template can already name the
  // pattern's static member. Its value belongs to the instantiated Item,
  // even when its declared type (e.g. bool) is non-dependent.
  Struct* owner = TypeIsFunction(source->type)
                      ? source->type->info.function.cxx_member_owner
                      : SymbolExtraOf(source)->static_data_member_class;
  StructMember* concrete =
      FindClonedNestedClassMember(clone, owner, source, NULL);
  return concrete != NULL ? concrete->symbol : NULL;
}

static Symbol* FindClonedLocalSymbolByDeclarationIdentity(
    TemplateFunctionBodyClone* clone, Symbol* source) {
  if (clone == NULL || source == NULL || !source->flags.is_local ||
      !source->is_constexpr_representable) {
    return NULL;
  }
  for (size_t i = 0; i < clone->symbol_map.length; i++) {
    Symbol* original = clone->symbol_map.values[i].key.p;
    Symbol* replacement = clone->symbol_map.values[i].value.p;
    if (original != NULL && replacement != NULL &&
        original->flags.is_local &&
        original->location == source->location &&
        StringEqualString(&original->name, &source->name)) {
      return replacement;
    }
  }
  return NULL;
}

static void SubstituteForcedIdentifierType(TemplateFunctionBodyClone* clone,
                                           ASTNode* node);

static bool RebindClonedLocalIdentifierVisitor(ASTNode* node, void* data,
                                                int child_id,
                                                VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  TemplateFunctionBodyClone* clone = data;
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  Symbol* replacement = MapFindPointerKey(&clone->symbol_map, id->symbol);
  if (replacement == NULL) {
    replacement =
        FindClonedLocalSymbolByDeclarationIdentity(clone, id->symbol);
  }
  // A friend defined inside a class template can have its prototype rebuilt
  // after the body is parsed, so the identifier still names the original
  // parameter object.  The instantiated parameter keeps that declaration's
  // source location; bind by name and location so `a + n` sees
  // `civil_time<year_tag>` rather than the unspecialized injected class name.
  if (replacement == NULL && id->symbol != NULL &&
      id->symbol->flags.is_argument && clone->to_func != NULL &&
      TypeIsFunction(clone->to_func)) {
    Vector* to_formals = &clone->to_func->info.function.prototype;
    // Expanded parameter-pack elements share the original pack's name and
    // source location.  An identifier that already names one of those
    // elements must keep it; the first formal with that name would otherwise
    // replace every element (`tie(a, b, c)` would pass `a` for each).
    bool already_formal = false;
    for (size_t i = 0; i < to_formals->length; i++) {
      if (to_formals->value.p[i] == id->symbol) {
        already_formal = true;
        break;
      }
    }
    if (!already_formal) {
      for (size_t i = 0; i < to_formals->length; i++) {
        Symbol* formal = to_formals->value.p[i];
        if (formal != NULL && formal->location == id->symbol->location &&
            StringEqualString(&formal->name, &id->symbol->name)) {
          replacement = formal;
          break;
        }
      }
    }
  }
  if (replacement != NULL) {
    id->symbol = replacement;
    // Base mem-initializers force `this` to the base type.  Rebinding the
    // symbol onto this specialization must not restore the derived type.
    if ((node->flags & kASTForcedTypeAdjustment) == 0) {
      ASTNodeSetType(node, TypeIsReference(replacement->type)
                               ? replacement->type->next
                               : replacement->type);
      node->value_category = kValueCategoryLvalue;
    } else {
      SubstituteForcedIdentifierType(clone, node);
    }
  }
  return true;
}

/* True when a cloned `this->Base::member` names a member of some other
 * class (typically a base).  Index-based rebinding would map
 * `Storage::get` at slot 0 onto the derived class's user constructor at
 * slot 0, and name lookup on the derived class would pick `Tuple::get`
 * instead of the already-resolved base member. */
static bool ClonedMemberAccessBelongsToForeignOwner(
    TemplateFunctionBodyClone* clone, StructMemberASTNode* member_node) {
  if (clone == NULL || member_node == NULL || member_node->member == NULL) {
    return false;
  }
  if (member_node->owner_type != NULL &&
      TypeIsStructOrUnion(member_node->owner_type) &&
      member_node->owner_type->info.struct_info != NULL) {
    Struct* owner = member_node->owner_type->info.struct_info;
    if (owner != clone->from_owner && owner != clone->to_owner) {
      return true;
    }
  }
  if (member_node->member->symbol != NULL &&
      member_node->member->symbol->type != NULL &&
      TypeIsFunction(member_node->member->symbol->type)) {
    Struct* fn_owner =
        member_node->member->symbol->type->info.function.cxx_member_owner;
    if (fn_owner != NULL && fn_owner != clone->from_owner &&
        fn_owner != clone->to_owner) {
      return true;
    }
  }
  return false;
}

/* The specialization's member list need not follow the pattern's order
 * (`using Base::empty;` in protobuf's Map), so a slot holding another name
 * than the specialization's member of the source's spelling is not it.
 * Constructors and conversion functions are spelled differently in each
 * class, and only the slot identifies them. */
static bool IndexedMemberNamesSameMember(Struct* to_owner,
                                         StructMember* indexed,
                                         StructMember* source) {
  return source->symbol == NULL ||
         StringEqualString(&indexed->symbol->name, &source->symbol->name) ||
         FindStructMember(to_owner, &source->symbol->name) == NULL;
}

/* A local class of a member function template is rebuilt by the class
 * instantiation and again by the member's instantiation.  A body analyzed in
 * between names the members of the first copy; the receiver now has the
 * second.  A base of the receiver is a genuinely different owner. */
static bool ClonedLocalClassRebuilt(Struct* receiver, Struct* source) {
  return receiver != NULL && source != NULL && receiver != source &&
         receiver->access_enclosing_function != NULL &&
         source->access_enclosing_function != NULL &&
         receiver->tag_name != NULL && source->tag_name != NULL &&
         StringEqualString(receiver->tag_name, source->tag_name) &&
         !StructIsDerivedFrom(receiver, source, /*public_only=*/false);
}

/* A reference data member designates its referent ([expr.ref]); only a
 * mem-initializer target keeps the reference type.  The cloned access still
 * carries the type its analysis chose, so keep that choice when retyping it
 * for the rebound member. */
static void SetReboundMemberAccessType(ASTNode* node, StructMember* member) {
  TypeRecord* type = member->symbol->type;
  if (!member->is_static && !member->is_member_function &&
      TypeIsReference(type) && node->type != NULL &&
      !TypeIsReference(node->type)) {
    type = type->next;
  }
  ASTNodeSetType(node, type);
  if (!member->is_member_function) {
    node->value_category = kValueCategoryLvalue;
  }
}

static void RebindClonedConcreteMemberAccess(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node == NULL ||
      (node->op != AST_OP(dot) && node->op != AST_OP(arrow))) {
    return;
  }
  BinaryASTNode* access = (BinaryASTNode*)node;
  if (access->right == NULL ||
      access->right->op != AST_OP(structmember)) {
    return;
  }
  StructMemberASTNode* member_node =
      (StructMemberASTNode*)access->right;
  TypeRecord* receiver_type =
      access->left != NULL ? access->left->type : NULL;
  if (receiver_type != NULL && node->op == AST_OP(arrow) &&
      TypeIsPointer(receiver_type)) {
    receiver_type = receiver_type->next;
  }
  Struct* receiver_owner =
      receiver_type != NULL && TypeIsStructOrUnion(receiver_type)
          ? receiver_type->info.struct_info
          : NULL;
  if (ClonedMemberAccessBelongsToForeignOwner(clone, member_node)) {
    Struct* source_nested =
        member_node->owner_type != NULL &&
                TypeIsStructOrUnion(member_node->owner_type)
            ? member_node->owner_type->info.struct_info
            : NULL;
    if (source_nested == NULL && member_node->member->symbol != NULL &&
        member_node->member->symbol->type != NULL &&
        TypeIsFunction(member_node->member->symbol->type)) {
      source_nested =
          member_node->member->symbol->type->info.function.cxx_member_owner;
    }
    TypeRecord* target_type = NULL;
    StructMember* nested = FindClonedNestedClassMember(
        clone, source_nested, member_node->member->symbol, &target_type);
    if (nested == NULL && ClonedLocalClassRebuilt(receiver_owner, source_nested)) {
      nested = FindClonedConcreteMember(receiver_owner, member_node->member);
      target_type = receiver_type;
    }
    if (nested != NULL && nested->symbol != NULL) {
      StructMemberASTNodeSetMember(member_node, nested);
      if (member_node->owner_type != NULL &&
          TypeIsStructOrUnion(member_node->owner_type) &&
          member_node->owner_type->info.struct_info == source_nested) {
        TypeRecordDelete(member_node->owner_type);
        member_node->owner_type = TypeRecordCopy(target_type);
        TypeRecordIncRef(member_node->owner_type);
      }
      node->flags &= ~kASTAnalyzed;
    }
    if (member_node->member->symbol != NULL) {
      SetReboundMemberAccessType(node, member_node->member);
    }
    return;
  }
  bool rebind_owner_by_clone =
      clone != NULL && clone->from_owner != NULL &&
      clone->from_owner->tag_symbol != NULL &&
      !clone->from_owner->tag_symbol->flags.invented &&
      clone->to_owner != NULL;
  if (member_node->member != NULL && clone != NULL &&
      rebind_owner_by_clone &&
      receiver_owner == clone->from_owner &&
      member_node->member->index < clone->to_owner->members.length) {
    StructMember* indexed =
        clone->to_owner->members.value.p[member_node->member->index];
    if (indexed != NULL && indexed->symbol != NULL &&
        indexed->is_member_function == member_node->member->is_member_function &&
        indexed->is_static == member_node->member->is_static &&
        IndexedMemberNamesSameMember(clone->to_owner, indexed,
                                     member_node->member)) {
      StructMemberASTNodeSetMember(member_node, indexed);
      node->flags &= ~kASTAnalyzed;
    }
  }
  if (rebind_owner_by_clone &&
      receiver_owner == clone->from_owner) {
    receiver_owner = clone->to_owner;
  }
  // `this->RA::value` is looked up again in its qualifier during analysis;
  // left naming the pattern, it would find the pattern's member.
  if (rebind_owner_by_clone && member_node->owner_type != NULL &&
      TypeIsStructOrUnion(member_node->owner_type) &&
      member_node->owner_type->info.struct_info == clone->from_owner &&
      clone->to_owner->tag_symbol != NULL &&
      clone->to_owner->tag_symbol->type != NULL &&
      TypeIsStructOrUnion(clone->to_owner->tag_symbol->type)) {
    TypeRecord* target = TypeRecordCopy(clone->to_owner->tag_symbol->type);
    SetQualifiers(target, GetQualifiers(member_node->owner_type));
    TypeRecordDelete(member_node->owner_type);
    member_node->owner_type = target;
    TypeRecordIncRef(target);
    node->flags &= ~kASTAnalyzed;
  }
  if (receiver_owner != NULL &&
      member_node->member != NULL && member_node->member->symbol != NULL) {
    StructMember* concrete = FindClonedConcreteMember(
        receiver_owner, member_node->member);
    if (concrete != NULL && concrete->symbol != NULL) {
      StructMemberASTNodeSetMember(member_node, concrete);
      node->flags &= ~kASTAnalyzed;
    }
  }
  if (member_node->member != NULL && member_node->member->symbol != NULL) {
    SetReboundMemberAccessType(node, member_node->member);
  }
}

static bool RebindClonedConcreteMemberAccessVisitor(
    ASTNode* node, void* data, int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode == kVisitPostChildren) {
    RebindClonedConcreteMemberAccess(data, node);
  }
  return true;
}

static bool TemplateArgumentsHaveDependentExpression(Vector* args) {
  for (size_t i = 0; args != NULL && i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg != NULL && arg->kind == kTemplateParameterNonType &&
        arg->dependent_expr != NULL) {
      return true;
    }
  }
  return false;
}

static bool DependentMemberPathStartsWith(const String* path,
                                          const String* prefix) {
  return path != NULL && prefix != NULL &&
         path->length >= prefix->length + 2 &&
         strncmp(path->value, prefix->value, prefix->length) == 0 &&
         path->value[prefix->length] == ':' &&
         path->value[prefix->length + 1] == ':';
}

/* Match the source spelling of a class-valued member alias without the
 * permissive canonical type equality used by overload resolution.  Distinct
 * aliases of the same primary template (allocator_traits<allocator_type> and
 * allocator_traits<node_allocator>) must not collapse here.  A template-id
 * whose arguments are still value-dependent (`conditional_t<ie == 0, E, NE>`)
 * has no class yet and is matched by origin and arguments alone.
 * `left_path` is the member path the qualified name continues with once
 * `left` has been stripped of it; an alias that names a member of the same
 * template-id (`conditional_t<...>` is `conditional<...>::type`) matches when
 * that path starts with its member. */
static bool TypeRecordHasSameAliasTemplateId(TypeRecord* left,
                                             TypeRecord* right,
                                             const String* left_path) {
  if (left == NULL || right == NULL || left->declarator != right->declarator ||
      left->type != right->type ||
      left->template_origin != right->template_origin) {
    return false;
  }
  /* `Traits<T>` is not `typename Traits<T>::iterator`. */
  if (TypeDependentOf(left)->dependent_member_name == NULL &&
      TypeDependentOf(right)->dependent_member_name != NULL) {
    if (!DependentMemberPathStartsWith(
            left_path, TypeDependentOf(right)->dependent_member_name)) {
      return false;
    }
  } else if ((TypeDependentOf(left)->dependent_member_name == NULL) !=
                 (TypeDependentOf(right)->dependent_member_name == NULL) ||
             (TypeDependentOf(left)->dependent_member_name != NULL &&
              !StringEqualString(
                  TypeDependentOf(left)->dependent_member_name,
                  TypeDependentOf(right)->dependent_member_name))) {
    return false;
  }
  if (TypeIsStructOrUnion(left) != TypeIsStructOrUnion(right)) {
    return false;
  }
  if (TypeIsStructOrUnion(left)) {
    if (left->info.struct_info != right->info.struct_info) {
      return false;
    }
  } else if (left->template_origin == NULL ||
             (!TypeContainsTemplateParameter(left) &&
              !TemplateArgumentsHaveDependentExpression(
                  left->template_arguments))) {
    return false;
  }
  return TemplateArgumentVectorEqual(left->template_arguments,
                                     right->template_arguments);
}

/* Per-node transform applied while cloning a template function body for one
 * instantiation. It turns the dependent generic AST into a concrete AST by:
 *   - evaluating `sizeof...(pack)` to the concrete pack length;
 *   - expanding fold expressions and dependent `delete`;
 *   - substituting identifier template arguments and rebinding symbols;
 *   - substituting cast/declaration types against the instantiation args;
 *   - rewriting deferred dependent `new` initializers and member calls.
 * Returns the (possibly replacement) node for this position. */
static ASTNode* RewriteClonedDependentMemberAddress(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(address)) {
    return node;
  }
  UnaryASTNode* address = (UnaryASTNode*)node;
  if (address->sub == NULL || address->sub->op != AST_OP(identifier) ||
      (address->sub->flags & kASTDependentQualifiedName) == 0) {
    return node;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)address->sub;
  if (id->symbol == NULL || id->symbol->type == NULL ||
      !TypeIsFunction(id->symbol->type)) {
    return node;
  }
  Struct* owner = id->symbol->type->info.function.cxx_member_owner;
  StructMember* member =
      owner != NULL ? FindStructMember(owner, &id->symbol->name) : NULL;
  if (member == NULL || member->symbol != id->symbol || member->is_static ||
      !member->is_member_function) {
    return node;
  }

  TypeRecord* member_type = TypeMemberPointerPointeeFromMember(member);
  TypeRecord* member_pointer =
      NewMemberPointerTypeRecord(owner, kQualPlain);
  TypeRecordChain(member_pointer, member_type);
  TypeRecordCalculateSize(member_pointer);
  StructMemberASTNode* member_node =
      (StructMemberASTNode*)NewStructMemberASTNode(member, node->location);
  ASTNode* result = NewUnaryASTNode(
      AST_OP(member_ptr), member_pointer, node->location,
      (ASTNode*)member_node);
  result->value_category = kValueCategoryPrvalue;
  ASTNodeDelete(node);
  return result;
}

static void QueueODRUsedStaticDataMember(StructMember* member) {
  if (member == NULL || member->symbol == NULL || !member->is_static ||
      member->is_member_function || member->default_initializer == NULL) {
    return;
  }
  Symbol* symbol = member->symbol;
  if (!SymbolHasAsmName(symbol)) {
    SymbolSetCXXMangledAsmName(symbol);
  }
  if (PendingTemplateInstantiationHasAsmName(SymbolAsmName(symbol))) {
    return;
  }

  symbol->flags.address_taken = true;
  symbol->flags.is_defined = true;
  symbol->flags.is_template = false;
  symbol->flags.is_weak = true;
  Vector* declarations = NewVector();
  VectorAppend(
      declarations,
      NewVariableDeclarationASTNode(
          symbol, CloneCXXDefaultMemberInitializer(member->default_initializer),
          symbol->location));
  CompilerQueuePendingTemplateInstantiation(
      NewDeclarationListASTNode(declarations, symbol->location));
}

static Struct* FindOwnerBaseStructMatchingType(TemplateFunctionBodyClone* clone,
                                               Struct* str,
                                               TypeRecord* target);

/* Smallest remaining parameter index on `type`, including non-type arguments
 * such as `StorageT<I>` (`I` is stored on the argument, not the type spine). */
static int FirstUnboundTemplateParameterIndex(TypeRecord* type) {
  if (type == NULL) {
    return -1;
  }
  int first = FirstTemplateParameterIndexInType(type);
  if (first >= 0) {
    return first;
  }
  if (type->template_arguments == NULL) {
    return -1;
  }
  int min_index = -1;
  for (size_t i = 0; i < type->template_arguments->length; i++) {
    TemplateArgument* arg = type->template_arguments->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if ((arg->kind == kTemplateParameterNonType ||
         arg->kind == kTemplateParameterTemplate) &&
        arg->template_parameter_index >= 0 &&
        (min_index < 0 || arg->template_parameter_index < min_index)) {
      min_index = arg->template_parameter_index;
    }
    int nested = FirstUnboundTemplateParameterIndex(arg->type);
    if (nested >= 0 && (min_index < 0 || nested < min_index)) {
      min_index = nested;
    }
  }
  return min_index;
}

/* Member-function-template bodies are cloned first against the enclosing
 * class arguments (`[T]`) and later against a member-local vector (`[I]`).
 * Names parsed in the class parameter space still use absolute indices
 * (`I` at 1).  After the usual rebase, any leftover parameter whose index
 * is still past `clone->args` belongs to the member template: slide it
 * down so `StorageT<I>` binds `I` rather than the class argument. */
static void RebaseClonedDependentTypeForArgs(TemplateFunctionBodyClone* clone,
                                             TypeRecord* type) {
  if (clone == NULL || type == NULL) {
    return;
  }
  if (clone->rebase_template_parameter_base > 0) {
    RebaseTemplateParameterIndices(type,
                                   clone->rebase_template_parameter_base);
  }
  if (clone->args == NULL || clone->args->length == 0) {
    return;
  }
  int first = FirstUnboundTemplateParameterIndex(type);
  if (first >= (int)clone->args->length) {
    RebaseTemplateParameterIndices(type, first);
  }
}

static bool TypeIsConcreteClassSpecialization(TypeRecord* type) {
  return type != NULL && TypeIsStructOrUnion(type) &&
         type->info.struct_info != NULL &&
         !type->info.struct_info->is_template;
}

static bool CloneArgsAreConcreteNonTypeArgs(Vector* args) {
  if (args == NULL || args->length == 0) {
    return false;
  }
  for (size_t i = 0; i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL || arg->kind != kTemplateParameterNonType ||
        TemplateArgumentContainsTemplateParameter(arg)) {
      return false;
    }
  }
  return true;
}

/* Expand a now-concrete alias template-id (`StorageT<0>`) through the
 * clone parser so member-alias arguments are completed against the
 * enclosing class (`Tuple<int>` → `Storage<int, 0>`).  Reject a result
 * that is still the primary class template: binding `get` there keeps
 * the uninstantiated `Storage::get()` symbol.  When the owner-type
 * argument list was dropped (a later clone of `StorageT` with no args),
 * fall back to the member-local clone arguments. */
static TypeRecord* InstantiateClonedQualifiedOwnerType(
    TemplateFunctionBodyClone* clone, TypeRecord* type) {
  if (type == NULL || clone == NULL || clone->parser == NULL) {
    return type;
  }
  if (TypeIsConcreteClassSpecialization(type)) {
    return type;
  }
  Vector* alias_args = NULL;
  if (type->template_origin != NULL && type->template_arguments != NULL &&
      type->template_arguments->length > 0 &&
      !TemplateArgumentVectorContainsTemplateParameter(
          type->template_arguments)) {
    alias_args = type->template_arguments;
  } else if (type->template_origin != NULL &&
             CloneArgsAreConcreteNonTypeArgs(clone->args) &&
             (type->template_arguments == NULL ||
              type->template_arguments->length == 0 ||
              TemplateArgumentVectorContainsTemplateParameter(
                  type->template_arguments))) {
    alias_args = clone->args;
  }
  if (alias_args != NULL) {
    TypeRecord* instantiated = InstantiateSimpleClassTemplate(
        clone->parser, type->template_origin, alias_args);
    if (TypeIsConcreteClassSpecialization(instantiated)) {
      if (instantiated != type) {
        TypeRecordDelete(type);
      }
      return instantiated;
    }
    TypeRecordDelete(instantiated);
  }
  TypeRecord* materialized = TypeMaterializeClassTemplateSpecialization(
      clone->parser->syntax, type);
  if (materialized != type && TypeIsConcreteClassSpecialization(materialized)) {
    TypeRecordDelete(type);
    return materialized;
  }
  if (materialized != type) {
    TypeRecordDelete(materialized);
  }
  return type;
}

static StructMember* FindRefQualifiedStructMember(
    TemplateFunctionBodyClone* clone, Struct* lookup, StructMember* pattern) {
  if (lookup == NULL || pattern == NULL || pattern->symbol == NULL ||
      pattern->symbol->name.value == NULL) {
    return NULL;
  }
  StructMember* first =
      FindStructMemberByName(lookup, pattern->symbol->name.value);
  if (first == NULL || pattern->symbol->type == NULL ||
      !TypeIsFunction(pattern->symbol->type)) {
    return first;
  }
  CXXRefQualifier want = pattern->symbol->type->info.function.ref_qualifier;
  if (clone != NULL && clone->to_func != NULL &&
      TypeIsFunction(clone->to_func) &&
      clone->to_func->info.function.ref_qualifier != kCXXRefQualifierNone) {
    want = clone->to_func->info.function.ref_qualifier;
  }
  if (want == kCXXRefQualifierNone) {
    return first;
  }
  for (StructMember* member = first; member != NULL;
       member = member->overload_next) {
    if (member->symbol != NULL && member->symbol->type != NULL &&
        TypeIsFunction(member->symbol->type) &&
        member->symbol->type->info.function.ref_qualifier == want) {
      return member;
    }
  }
  return first;
}

static void KeepPartialQualifiedOwnerType(StructMemberASTNode* member_node,
                                          TypeRecord* concrete) {
  if (concrete == NULL || concrete == member_node->owner_type) {
    TypeRecordDelete(concrete);
    return;
  }
  TypeRecordDelete(member_node->owner_type);
  member_node->owner_type = TypeRecordAdopt(concrete);
}

static void MaterializeClonedQualifiedBaseStructMember(
    TemplateFunctionBodyClone* clone, StructMemberASTNode* member_node,
    ASTNode* node) {
  if (clone == NULL || member_node == NULL ||
      member_node->owner_type == NULL || member_node->member == NULL ||
      member_node->member->symbol == NULL) {
    return;
  }
  TypeRecord* owner_type = member_node->owner_type;
  if (!TypeContainsTemplateParameter(owner_type) &&
      owner_type->template_origin == NULL) {
    return;
  }
  TypeRecord* scope = TypeRecordCopy(owner_type);
  RebaseClonedDependentTypeForArgs(clone, scope);
  TypeRecord* concrete =
      SubstituteTemplateParameters(clone->parser, scope, clone->args);
  TypeRecordDelete(scope);
  concrete = InstantiateClonedQualifiedOwnerType(clone, concrete);
  if (concrete == NULL) {
    return;
  }
  if (!TypeIsConcreteClassSpecialization(concrete)) {
    KeepPartialQualifiedOwnerType(member_node, concrete);
    return;
  }
  Struct* lookup_struct = concrete->info.struct_info;
  if (clone->to_owner != NULL) {
    Struct* owner_base = FindOwnerBaseStructMatchingType(clone, clone->to_owner,
                                                         concrete);
    if (owner_base != NULL) {
      lookup_struct = owner_base;
    }
  }
  StructMember* resolved =
      FindRefQualifiedStructMember(clone, lookup_struct, member_node->member);
  if (resolved == NULL || resolved->symbol == NULL) {
    KeepPartialQualifiedOwnerType(member_node, concrete);
    return;
  }
  member_node->member = resolved;
  TypeRecordDelete(member_node->owner_type);
  member_node->owner_type = TypeRecordAdopt(concrete);
  ASTNodeSetType(node, resolved->symbol->type);
  if (resolved->symbol->type != NULL &&
      TypeIsFunction(resolved->symbol->type)) {
    TypeEnsureTemplateMemberFunctionDefinition(clone->parser->syntax,
                                               resolved->symbol);
  }
}

static Struct* FindOwnerBaseStructMatchingType(TemplateFunctionBodyClone* clone,
                                               Struct* str,
                                               TypeRecord* target) {
  if (clone == NULL || str == NULL || target == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    TypeRecord* materialized = TypeMaterializeClassTemplateSpecialization(
        clone->parser->syntax, base->type);
    TypeRecord* compare_type =
        materialized != NULL ? materialized : base->type;
    if (TypeEqual(compare_type, target)) {
      Struct* result = compare_type->info.struct_info;
      if (materialized != NULL && materialized != base->type) {
        TypeRecordDelete(materialized);
      }
      return result;
    }
    if (materialized != NULL && materialized != base->type) {
      TypeRecordDelete(materialized);
    }
    Struct* nested = FindOwnerBaseStructMatchingType(
        clone, base->type->info.struct_info, target);
    if (nested != NULL) {
      return nested;
    }
  }
  return NULL;
}

static ASTNode* FoldClonedPackIndex(TemplateFunctionBodyClone* clone,
                                    ASTNode* node) {
  if (node == NULL || node->op != AST_OP(pack_index)) {
    return node;
  }
  BinaryASTNode* pack_index = (BinaryASTNode*)node;
  if (pack_index->left == NULL ||
      pack_index->left->op != AST_OP(identifier) ||
      pack_index->right == NULL) {
    return node;
  }

  int64_t index = 0;
  if (!EvaluateIntegerExpression(pack_index->right, &index)) {
    if (DependentExpressionContainsTemplateParameter(pack_index->right)) {
      return node;
    }
    SemanticError(pack_index->right,
                  "pack index must be a constant expression");
    return NewIntConstantASTNode(
        0, NewTypeRecordWithSize(kTypeInt, kQualPlain), node->location);
  }
  IdentifierASTNode* id = (IdentifierASTNode*)pack_index->left;
  Symbol* pack_symbol = id->symbol;

  Vector* replacements =
      MapFindPointerKey(&clone->pack_symbol_map, pack_symbol);
  if (replacements != NULL) {
    if (index < 0 || (uint64_t)index >= replacements->length) {
      SemanticError(pack_index->right,
                    "pack index %" PRId64
                    " is out of bounds for a pack of length %zu",
                    index, replacements->length);
      return NewIntConstantASTNode(
          0, NewTypeRecordWithSize(kTypeInt, kQualPlain), node->location);
    }
    Symbol* replacement = replacements->value.p[(size_t)index];
    ASTNode* result =
        NewIdentifierASTNode(replacement, node->location);
    result->flags = node->flags & ~kASTAnalyzed;
    return result;
  }

  int parameter_index =
      pack_symbol != NULL ? pack_symbol->template_parameter_index : -1;
  if (parameter_index < 0 || clone->args == NULL ||
      (size_t)parameter_index >= clone->args->length) {
    return node;
  }
  TemplateArgument* pack = clone->args->value.p[parameter_index];
  if (pack == NULL || pack->pack_arguments == NULL) {
    return node;
  }
  if (index < 0 || (uint64_t)index >= pack->pack_arguments->length) {
    SemanticError(pack_index->right,
                  "pack index %" PRId64
                  " is out of bounds for a pack of length %zu",
                  index, pack->pack_arguments->length);
    return NewIntConstantASTNode(
        0, NewTypeRecordWithSize(kTypeInt, kQualPlain), node->location);
  }
  TemplateArgument* selected =
      pack->pack_arguments->value.p[(size_t)index];
  if (selected != NULL && selected->kind == kTemplateParameterTemplate &&
      TemplateArgumentExtraOf(selected)->template_symbol != NULL) {
    ASTNode* result = NewIdentifierASTNode(
        TemplateArgumentExtraOf(selected)->template_symbol, node->location);
    ((IdentifierASTNode*)result)->template_arguments =
        TemplateArgumentVectorCopy(id->template_arguments);
    result->flags = node->flags & ~kASTAnalyzed;
    return result;
  }
  ASTNode* result =
      TemplateArgumentMaterializeExpression(selected, node->location);
  return result != NULL ? result : node;
}

static TypeRecord* StructuredBindingInitializerType(
    StructuredBindingASTNode* binding) {
  if (binding == NULL || binding->initializer == NULL) {
    return NULL;
  }
  ASTNode* initializer = binding->initializer;
  if (initializer->op == AST_OP(expr_init)) {
    ASTNode* expr = ((ExpressionInitializerASTNode*)initializer)->expr;
    return expr != NULL ? expr->type : NULL;
  }
  return initializer->type;
}

static bool ClonedStructuredBindingStillDependent(
    StructuredBindingASTNode* binding) {
  TypeRecord* type = StructuredBindingInitializerType(binding);
  return type == NULL || TypeIsUnknown(type) || TypeContainsAuto(type) ||
         TypeContainsTemplateParameter(type) ||
         ExpressionIsTemplateDependent(binding->initializer);
}

static bool BodyCloneTypeWasVisited(Vector* visited_types, TypeRecord* type) {
  for (size_t i = 0; i < visited_types->length; i++) {
    if (visited_types->value.p[i] == type) {
      return true;
    }
  }
  return false;
}

/* A body local cloned for this instantiation, or a static member of the
 * class template that the instantiated owner provides. */
static Symbol* ClonedBodySymbolFor(ASTNode* node,
                                   TemplateFunctionBodyClone* clone) {
  if (node == NULL || node->op != AST_OP(identifier)) {
    return NULL;
  }
  Symbol* source = ((IdentifierASTNode*)node)->symbol;
  Symbol* replacement = MapFindPointerKey(&clone->symbol_map, source);
  bool owner_member =
      source != NULL &&
      (SymbolExtraOf(source)->static_data_member_class != NULL ||
       (source->type != NULL && TypeIsFunction(source->type) &&
        source->type->info.function.cxx_member_owner != NULL));
  if (replacement == NULL && owner_member) {
    replacement = FindClonedOwnerMemberSymbol(clone, source);
    if (replacement == source) {
      replacement = NULL;
    }
  }
  return replacement;
}

static bool NodeNamesClonedBodySymbol(ASTNode* node, void* data) {
  return ClonedBodySymbolFor(node, data) != NULL;
}

static bool NodeNamesUnvaluedClonedBodySymbol(ASTNode* node, void* data) {
  Symbol* replacement = ClonedBodySymbolFor(node, data);
  return replacement != NULL &&
         (replacement->type == NULL || !TypeIsFunction(replacement->type)) &&
         !replacement->flags.value_set;
}

static bool RewriteClonedBodySymbolVisitor(ASTNode* node, void* data,
                                           int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return true;
  }
  Symbol* replacement = ClonedBodySymbolFor(node, data);
  if (replacement != NULL) {
    ((IdentifierASTNode*)node)->symbol = replacement;
    ASTNodeSetType(node, replacement->type);
  }
  return true;
}

// `Arr<n>::size` where `n` is a constant local of this body, or a static
// member of the class: the argument must read this instantiation's `n`, which
// has a value.  A still-dependent clone keeps naming the pattern's `n` so a
// later, concrete clone can map it.  A member template body cloned with only
// the enclosing arguments is itself what the member's instantiation clones, so
// it names its own `n`, which that clone maps.
// The same holds for an array bound (`char[n]`).  Returns a copy of `value`
// naming this instantiation's symbols, or NULL when it keeps the pattern's.
static ASTNode* RebindBodyCloneValueExpression(TemplateFunctionBodyClone* clone,
                                               ASTNode* value) {
  if (value == NULL ||
      !ASTNodeAny(value, NodeNamesClonedBodySymbol, clone) ||
      (!CloneSubstitutesEnclosingArgumentsOnly(clone) &&
       ASTNodeAny(value, NodeNamesUnvaluedClonedBodySymbol, clone))) {
    return NULL;
  }
  ASTNode* rebound = ASTNodeClone(value, IdentityCloneNode, NULL, NULL);
  ASTNodeVisit(rebound, RewriteClonedBodySymbolVisitor, 0, clone);
  return rebound;
}

static void RebindBodyCloneNonTypeArgument(
    TemplateFunctionBodyClone* clone, TemplateArgument* arg,
    Vector* rebound_arguments, Vector* original_argument_expressions) {
  if (arg == NULL || arg->kind != kTemplateParameterNonType) {
    return;
  }
  ASTNode* rebound = RebindBodyCloneValueExpression(clone, arg->dependent_expr);
  if (rebound == NULL) {
    return;
  }
  VectorAppend(rebound_arguments, arg);
  VectorAppend(original_argument_expressions, arg->dependent_expr);
  arg->dependent_expr = rebound;
}

/* The instantiated parameter of an enclosing function that `formal` names.
 * A local class or lambda body may name an enclosing function's parameter in
 * an unevaluated operand without capturing it (`decltype(key_type)` in a
 * lambda nested in a generic lambda).  That parameter belongs to the
 * enclosing instantiation, which this clone's symbol map does not cover. */
static Symbol* EnclosingInstantiatedFormal(Struct* owner, Symbol* formal) {
  if (owner == NULL || formal == NULL || !formal->flags.is_argument) {
    return NULL;
  }
  Symbol* enclosing = owner->access_enclosing_function;
  for (int depth = 0; enclosing != NULL && depth < 32; depth++) {
    TypeRecord* function = enclosing->type;
    if (function == NULL || !TypeIsFunction(function)) {
      return NULL;
    }
    for (size_t i = 0; i < function->info.function.prototype.length; i++) {
      Symbol* candidate = function->info.function.prototype.value.p[i];
      if (candidate == NULL || candidate == formal) {
        continue;
      }
      if (candidate->flags.is_argument &&
          candidate->value.arg_number == formal->value.arg_number &&
          StringEqualString(&candidate->name, &formal->name)) {
        return TypeContainsTemplateParameter(candidate->type) ? NULL
                                                              : candidate;
      }
    }
    Struct* enclosing_owner = function->info.function.cxx_member_owner;
    enclosing = enclosing_owner != NULL
                    ? enclosing_owner->access_enclosing_function
                    : NULL;
  }
  return NULL;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  Struct* owner;
  Vector* seeded;
} SeedEnclosingFormalsData;

static bool SeedEnclosingFormalVisitor(ASTNode* node, void* data,
                                       int child_id, VisitorMode mode) {
  (void)child_id;
  SeedEnclosingFormalsData* seed = data;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  if (symbol == NULL || !symbol->flags.is_argument ||
      MapFindPointerKey(&seed->clone->symbol_map, symbol) != NULL) {
    return true;
  }
  Symbol* instantiated = EnclosingInstantiatedFormal(seed->owner, symbol);
  if (instantiated == NULL) {
    return true;
  }
  MapKeyValue kv;
  kv.key.p = symbol;
  kv.value.p = instantiated;
  MapInsert(&seed->clone->symbol_map, kv);
  VectorAppend(seed->seeded, symbol);
  return true;
}

/* Map the enclosing functions' parameters that the unevaluated `operand`
 * names onto their instantiations for the duration of one operand clone.
 * Only an unevaluated operand may name them: an evaluated use is a capture. */
static void SeedEnclosingFormalsForUnevaluatedOperand(
    TemplateFunctionBodyClone* clone, ASTNode* operand, Vector* seeded) {
  Struct* owner = clone->to_func != NULL && TypeIsFunction(clone->to_func)
                      ? clone->to_func->info.function.cxx_member_owner
                      : NULL;
  if (owner == NULL || owner->access_enclosing_function == NULL) {
    return;
  }
  SeedEnclosingFormalsData seed = {clone, owner, seeded};
  ASTNodeVisit(operand, SeedEnclosingFormalVisitor, 0, &seed);
}

static void UnseedEnclosingFormals(TemplateFunctionBodyClone* clone,
                                   Vector* seeded) {
  for (size_t i = 0; i < seeded->length; i++) {
    MapKeyType key;
    key.p = seeded->value.p[i];
    MapRemove(&clone->symbol_map, key);
  }
  VectorDestruct(seeded);
}

static bool BodyCloneArgumentMayRebind(const TemplateArgument* arg);

// Whether RebindBodyCloneDecltypeExpressions could modify `type`.
static bool BodyCloneTypeMayRebind(TypeRecord* type) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if ((current->declarator == kDeclArray &&
         current->info.array.is_dependent_bound) ||
        (TypeDependentOf(current)->dependent_decltype_expr != NULL &&
         !TypeIsDecltypeAliasTemplateId(current))) {
      return true;
    }
    for (size_t i = 0; current->template_arguments != NULL &&
                       i < current->template_arguments->length;
         i++) {
      if (BodyCloneArgumentMayRebind(current->template_arguments->value.p[i])) {
        return true;
      }
    }
  }
  return false;
}

static bool BodyCloneArgumentMayRebind(const TemplateArgument* arg) {
  if (arg == NULL) {
    return false;
  }
  if (arg->kind == kTemplateParameterType && arg->type != NULL) {
    return BodyCloneTypeMayRebind(arg->type);
  }
  return arg->kind == kTemplateParameterNonType && arg->dependent_expr != NULL;
}

// `args[index]`, made private and pinned until the binding is restored if the
// rebinding could modify it.
static TemplateArgument* BodyClonePinRebindableArgument(
    Vector* args, size_t index, BodyCloneDecltypeBinding* binding) {
  TemplateArgument* arg = args->value.p[index];
  if (arg != NULL && BodyCloneArgumentMayRebind(arg)) {
    arg = TemplateArgumentVectorMutableAt(args, index);
    TemplateArgumentPin(arg);
    VectorAppend(&binding->pinned_arguments, arg);
  }
  return arg;
}

static void RebindBodyCloneDecltypeExpressions(
    TemplateFunctionBodyClone* clone, TypeRecord* type,
    BodyCloneDecltypeBinding* binding) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (BodyCloneTypeWasVisited(&binding->visited_types, current)) {
      continue;
    }
    VectorAppend(&binding->visited_types, current);
    if (current->declarator == kDeclArray &&
        current->info.array.is_dependent_bound) {
      ASTNode* bound = RebindBodyCloneValueExpression(
          clone, current->info.array.size.vla.size);
      if (bound != NULL) {
        VectorAppend(&binding->rebound_bounds, current);
        VectorAppend(&binding->original_bounds,
                     current->info.array.size.vla.size);
        current->info.array.size.vla.size = bound;
      }
    }
    // An alias use site's operand names the alias's parameters, not this
    // body's; substitution maps it through the recorded alias arguments.
    if (TypeDependentOf(current)->dependent_decltype_expr != NULL &&
        !TypeIsDecltypeAliasTemplateId(current)) {
      // `decltype` is unevaluated: cloning `*declval<T&>()` must not demand a
      // function body from declaration-only templates such as `std::declval`.
      // With only the enclosing arguments bound, the operand is substituted
      // against them by the caller.  Rebasing the member's own parameters
      // here first would number `Alloc` into the enclosing slots, binding
      // `decltype(IDT<Alloc>())` to the class argument; the caller rebases
      // what is still dependent afterwards.
      int saved_rebase_base = clone->rebase_template_parameter_base;
      if (CloneSubstitutesEnclosingArgumentsOnly(clone)) {
        clone->rebase_template_parameter_base = 0;
      }
      Vector seeded;
      VectorInit(&seeded);
      SeedEnclosingFormalsForUnevaluatedOperand(
          clone, TypeDependentOf(current)->dependent_decltype_expr, &seeded);
      compiler->speculative_template_instantiation_depth++;
      ASTNode* rebound =
          ASTNodeClone(TypeDependentOf(current)->dependent_decltype_expr,
                       CloneTemplateFunctionBodyNode, clone, NULL);
      compiler->speculative_template_instantiation_depth--;
      UnseedEnclosingFormals(clone, &seeded);
      clone->rebase_template_parameter_base = saved_rebase_base;
      if (rebound != NULL) {
        VectorAppend(&binding->rebound_types, current);
        VectorAppend(&binding->original_expressions,
                     TypeDependentOf(current)->dependent_decltype_expr);
        TypeMutableDependent(current)->dependent_decltype_expr = rebound;
      }
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      TemplateArgument* arg = BodyClonePinRebindableArgument(
          current->template_arguments, i, binding);
      if (arg != NULL && arg->kind == kTemplateParameterType &&
          arg->type != NULL) {
        RebindBodyCloneDecltypeExpressions(clone, arg->type, binding);
      } else {
        RebindBodyCloneNonTypeArgument(
            clone, arg, &binding->rebound_arguments,
            &binding->original_argument_expressions);
      }
    }
  }
}

/* Substitute a cloned structured binding's declared type against this
 * instantiation.  If the initializer is still dependent, leave the node for a
 * later clone; otherwise rematerialize the binding against the concrete type. */
static ASTNode* CloneStructuredBindingInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(structured_binding)) {
    StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
    TypeRecord* declared =
        SubstituteTemplateBodyType(clone, binding->declared_type);
    RebaseTemplateParameterIndices(
        declared, clone->rebase_template_parameter_base);
    TypeRecordDelete(binding->declared_type);
    binding->declared_type = TypeRecordAdopt(declared);
    ASTNodeSetType(node, declared);
    node->flags &= ~kASTAnalyzed;
    if (ClonedStructuredBindingStillDependent(binding)) {
      return node;
    }
    ASTNodeVisit(binding->initializer, ClearAnalyzedFlagVisitor, 0, NULL);
    return SemanticMaterializeClonedStructuredBinding(
        node, &clone->symbol_map, &clone->pack_symbol_map);
  }
  return NULL;
}

/* Substitute an `expansion_for` binding type and remap its item / binding
 * symbols through the clone maps.  The statement stays un-analyzed so the
 * later expansion pass can rebuild it from the concrete range. */
static ASTNode* CloneExpansionForInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(expansion_for)) {
    ExpansionStatementASTNode* expansion = (ExpansionStatementASTNode*)node;
    if (expansion->binding_type != NULL) {
      TypeRecord* declared =
          SubstituteTemplateBodyType(clone, expansion->binding_type);
      RebaseTemplateParameterIndices(
          declared, clone->rebase_template_parameter_base);
      TypeRecordDelete(expansion->binding_type);
      expansion->binding_type = declared;
    }
    if (expansion->item_symbol != NULL) {
      Symbol* mapped =
          MapFindPointerKey(&clone->symbol_map, expansion->item_symbol);
      if (mapped != NULL) {
        expansion->item_symbol = mapped;
      }
    }
    if (expansion->binding_symbols != NULL) {
      for (size_t i = 0; i < expansion->binding_symbols->length; i++) {
        Symbol* source = expansion->binding_symbols->value.p[i];
        Symbol* mapped = MapFindPointerKey(&clone->symbol_map, source);
        if (mapped != NULL) {
          expansion->binding_symbols->value.p[i] = mapped;
        }
      }
    }
    node->flags &= ~kASTAnalyzed;
    return node;
  }
  return NULL;
}

/* Substitute the element type of a cloned pointer scale (`p + n` / `p - q`
 * lowered to byte arithmetic) so the scale factor matches this
 * instantiation. */
static void ClonePtrScaleInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(ptr_scale)) {
    PtrScaleASTNode* scale = (PtrScaleASTNode*)node;
    TypeRecord* ref_type =
        SubstituteTemplateBodyType(clone, scale->ref_type);
    RebaseTemplateParameterIndices(ref_type,
                                   clone->rebase_template_parameter_base);
    TypeRecordCalculateSize(ref_type);
    TypeRecordDelete(scale->ref_type);
    scale->ref_type = ref_type;
  }
}

/* Evaluate a `requires` expression against this instantiation's arguments
 * and replace it with a bool constant.  `if constexpr (requires { ... })`
 * then folds in the post-clone prune pass. */
static ASTNode* CloneRequiresExprInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(requires_expr)) {
    RequiresExpressionASTNode* requires_node =
        (RequiresExpressionASTNode*)node;
    SourceLocation location = node->location;
    int64_t value = 0;
    bool ok = ConceptsEvaluateConstraintWithArguments(
        requires_node->constraint, clone->args, &value);
    ConstraintExprDelete(requires_node->constraint);
    requires_node->constraint = NULL;
    ASTNodeDelete(node);
    return NewIntConstantASTNode(ok && value != 0 ? 1 : 0,
                                 NewTypeRecordWithSize(kTypeBool, kQualPlain),
                                 location);
  }
  return NULL;
}

/* Expand pack-expansion operands of a builtin type trait (`__is_*`,
 * `__is_constructible`, ...) to one concrete type per pack element, and
 * substitute any remaining type operands. */
static void ExpandBuiltinTypeTraitPackArgs(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(builtin_type_trait)) {
    VectorASTNode* trait = (VectorASTNode*)node;
    for (size_t i = 1; trait->children != NULL && i < trait->children->length;
         i++) {
      ASTNode* arg = trait->children->value.p[i];
      if (arg != NULL &&
          TypeNamesMemberTemplateOwnParameter(clone, arg->type, false)) {
        return;
      }
    }
    if (trait->children != NULL && trait->children->length > 1) {
      Vector* new_children = NewVector();
      VectorAppend(new_children, trait->children->value.p[0]);
      bool expanded_pack = false;
      for (size_t i = 1; i < trait->children->length; i++) {
        ASTNode* arg = trait->children->value.p[i];
        if (arg != NULL && (arg->flags & kASTPackExpansion) != 0 &&
            arg->type != NULL) {
          int pack_index = arg->type->template_parameter_index;
          if (pack_index < 0) {
            TypeIsTemplateParameterPlaceholder(arg->type, &pack_index);
          }
          if (pack_index >= 0 && (size_t)pack_index < clone->args->length) {
            TemplateArgument* pack = clone->args->value.p[pack_index];
            if (pack != NULL && pack->pack_arguments != NULL &&
                pack->pack_arguments->length > 0) {
              expanded_pack = true;
              for (size_t j = 0; j < pack->pack_arguments->length; j++) {
                TemplateArgument* element = pack->pack_arguments->value.p[j];
                if (element != NULL && element->type != NULL) {
                  TypeRecord* concrete = TypeRecordCopy(element->type);
                  concrete = TypeMaterializeClassTemplateSpecialization(
                      clone->parser->syntax, concrete);
                  VectorAppend(
                      new_children,
                      (ASTNode*)NewIntConstantASTNode(0, concrete, arg->location));
                }
              }
              continue;
            }
          }
          size_t param_index = i - 1;
          if (param_index < clone->args->length) {
            expanded_pack = true;
            for (size_t j = param_index; j < clone->args->length; j++) {
              TemplateArgument* element = clone->args->value.p[j];
              if (element != NULL && element->type != NULL) {
                TypeRecord* concrete = TypeRecordCopy(element->type);
                concrete = TypeMaterializeClassTemplateSpecialization(
                    clone->parser->syntax, concrete);
                VectorAppend(
                    new_children,
                    (ASTNode*)NewIntConstantASTNode(0, concrete, arg->location));
              }
            }
            continue;
          }
          expanded_pack = true;
          continue;
        }
        if (arg != NULL && arg->type != NULL) {
          TypeRecord* subst = SubstituteTemplateParameters(
              clone->parser, arg->type, clone->args);
          if (subst != NULL) {
            subst = TypeMaterializeClassTemplateSpecialization(
                clone->parser->syntax, subst);
            ASTNodeSetType(arg, subst);
          }
          arg->flags &= ~kASTPackExpansion;
        }
        if (arg != NULL) {
          VectorAppend(new_children, arg);
        }
      }
      if (expanded_pack) {
        VectorDelete(trait->children);
        trait->children = new_children;
      }
      node->flags &= ~kASTAnalyzed;
    }
  }
}

/* Remap a cloned `structmember` onto this specialization: materialize a
 * qualified-name access through a base, and rewrite an unqualified member
 * pointer from the generic class to the corresponding member of `to_owner`. */
static void RemapClonedStructMember(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(structmember) &&
      (node->flags & kASTQualifiedName) != 0) {
    MaterializeClonedQualifiedBaseStructMember(
        clone, (StructMemberASTNode*)node, node);
  }
  if (node->op == AST_OP(structmember) && clone->from_owner != NULL &&
      clone->to_owner != NULL && clone->from_owner != clone->to_owner &&
      (node->flags & kASTQualifiedName) == 0) {
    StructMemberASTNode* member_node = (StructMemberASTNode*)node;
    if (member_node->member != NULL && member_node->member->symbol != NULL) {
      StructMember* concrete =
          FindStructMemberByName(clone->to_owner,
                                 member_node->member->symbol->name.value);
      if (concrete != NULL && concrete->symbol != NULL) {
        member_node->member = concrete;
        member_node->access = concrete->access;
        member_node->byte_offset = concrete->byte_offset;
        ASTNodeSetType(node, concrete->symbol->type);
      }
    }
  }
}

/* Substitute explicit template arguments on an accessed member function
 * template (`obj.template mfn<I>()`).  Those arguments live on the
 * StructMember or unresolved string-name node, not on an identifier.  As for
 * an identifier, an argument that is itself a pack expansion
 * (`mfn<R, tuple_element_t<I, T>...>`) is expanded by the substitution; only
 * a name inside an enclosing `expr...` pattern waits to be sliced per element.
 * Member-template arguments are still rebased when this body is an
 * enclosing-class bake. */
static void SubstituteClonedMemberTemplateArguments(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  {
    Vector** member_template_args = NULL;
    if (node->op == AST_OP(structmember)) {
      member_template_args = &((StructMemberASTNode*)node)->template_arguments;
    } else if (node->op == AST_OP(string)) {
      member_template_args = &((ConstantASTNode*)node)->template_arguments;
    }
    if (member_template_args != NULL && *member_template_args != NULL) {
      Vector* member_args = *member_template_args;
      if (!ASTNodeWithinPackExpansion(node)) {
        Vector* concrete_args = SubstituteBodyCloneTemplateArguments(
            clone, member_args, clone->rebase_template_parameter_base);
        VectorDeleteWithContents(
            member_args, (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
        *member_template_args = concrete_args;
      } else if (clone->rebase_template_parameter_base > 0) {
        RebaseTemplateArgumentVectorParameterIndices(
            member_args, clone->rebase_template_parameter_base);
      }
    }
  }
}

/* `u.operator Box<T>()` was registered under the dependent spelling of its
 * conversion type; respell it from the substituted type so lookup finds the
 * specialization's `operator Box<int>`. */
static void RespellClonedConversionMemberName(TemplateFunctionBodyClone* clone,
                                              ASTNode* node) {
  if (node->op != AST_OP(string)) {
    return;
  }
  ConstantASTNode* name = (ConstantASTNode*)node;
  if (name->conversion_type == NULL || name->value.string == NULL) {
    return;
  }
  TypeRecord* substituted =
      SubstituteTemplateBodyType(clone, name->conversion_type);
  if (substituted == NULL || substituted == name->conversion_type) {
    return;
  }
  if (TypeContainsTemplateParameter(substituted)) {
    TypeRecordIncRef(substituted);
    TypeRecordDelete(name->conversion_type);
    name->conversion_type = substituted;
    return;
  }
  String spelling;
  ConversionOperatorName(substituted, &spelling);
  StringSet(name->value.string, spelling.value);
  StringDestruct(&spelling);
  TypeRecordDelete(name->conversion_type);
  name->conversion_type = NULL;
}

/* A dependent member access `recv.name` / `recv->name` whose member is still
 * an unresolved string (the receiver was dependent at definition time) must
 * be rebound after substitution.  Clear analyzed state and the placeholder
 * type so semantic analysis re-resolves `name` against the now-concrete
 * receiver.  Without this, a member-initializer such as `p(o.p)` in a
 * member-template constructor -- whose preamble is baked while the member's
 * own parameters are still unbound -- keeps its placeholder type and yields
 * a bogus "cannot convert from <receiver>" error.  A member access already
 * resolved to a concrete `structmember` is left alone. */
static void ClearDependentUnresolvedMemberAccess(ASTNode* node) {
  if ((node->op == AST_OP(dot) || node->op == AST_OP(arrow)) &&
      ((BinaryASTNode*)node)->right != NULL &&
      ((BinaryASTNode*)node)->right->op == AST_OP(string)) {
    node->flags &= ~kASTAnalyzed;
    ASTNodeClearType(node);
  }
}

/* Fold `sizeof...` of a now-concrete pack (function, template, or lambda
 * capture), and recompute `sizeof` / `alignof` once the operand type has
 * been substituted. */
static ASTNode* CloneSizeofAlignofInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(sizeof) || node->op == AST_OP(alignof)) {
    SizeofASTNode* sizeof_node = (SizeofASTNode*)node;
    if (node->op == AST_OP(sizeof) && sizeof_node->is_pack_size &&
        sizeof_node->expr != NULL) {
      if (sizeof_node->expr->op == AST_OP(identifier)) {
        IdentifierASTNode* id = (IdentifierASTNode*)sizeof_node->expr;
        Vector* replacements = MapFindPointerKey(&clone->pack_symbol_map,
                                                 id->symbol);
        if (replacements != NULL) {
          return NewIntConstantASTNode(
              (int64_t)replacements->length, NewSizeTypeRecord(),
              node->location);
        }
        int pack_index =
            id->symbol != NULL ? id->symbol->template_parameter_index : -1;
        if ((pack_index < 0) && id->symbol != NULL) {
          TypeIsTemplateParameterPlaceholder(id->symbol->type, &pack_index);
        }
        if (id->symbol != NULL && pack_index >= 0 &&
            (size_t)pack_index < clone->args->length &&
            !ClonePatternExpandsMemberTemplateOwnPack(clone, &id->base)) {
          TemplateArgument* arg = clone->args->value.p[pack_index];
          // A member template of a class template instantiated with the
          // class's arguments ahead of its own (`Map::try_emplace`) still
          // names its pack by the member's own parameter index.
          size_t rebased_index =
              (size_t)pack_index +
              (size_t)clone->rebase_template_parameter_base;
          if ((arg == NULL || arg->pack_arguments == NULL) &&
              clone->rebase_template_parameter_base > 0 &&
              rebased_index < clone->args->length) {
            arg = clone->args->value.p[rebased_index];
          }
          if (arg != NULL && arg->pack_arguments != NULL) {
            return NewIntConstantASTNode(
                (int64_t)arg->pack_arguments->length, NewSizeTypeRecord(),
                node->location);
          }
        }
      }
      Vector* capture_replacements =
          LambdaCapturePackFieldReplacements(sizeof_node->expr, CloneLambdaClosureOwner(clone));
      if (capture_replacements != NULL) {
        size_t length = capture_replacements->length;
        VectorDelete(capture_replacements);
        size_t argument_length = 0;
        if (LambdaCapturePackFieldArgumentLength(sizeof_node->expr,
                                                 clone->args,
                                                 &argument_length,
                                                 CloneLambdaClosureOwner(clone))) {
          length = argument_length;
        }
        return NewIntConstantASTNode((int64_t)length, NewSizeTypeRecord(),
                                     node->location);
      }
    }
    if (sizeof_node->expr != NULL && !sizeof_node->is_pack_size &&
        sizeof_node->expr->type != NULL &&
        !TypeContainsTemplateParameter(sizeof_node->expr->type)) {
      TypeRecord* concrete = sizeof_node->expr->type;
      if (CompilerIsCXX() && TypeIsReference(concrete)) {
        concrete = concrete->next;
      }
      TypeRecordCalculateSize(concrete);
      if (!TypeIsVLA(concrete)) {
        sizeof_node->base.value.ivalue =
            node->op == AST_OP(alignof) ? TypeRecordAlignment(concrete)
                                       : concrete->size;
      }
    }
    // `sizeof(Ts)...` is one operand per pack element.  Folding it here would
    // measure the whole pack as a single size and the call would keep one
    // argument.  The call expander slices the pattern afterwards.
    if (sizeof_node->type_operand != NULL &&
        (node->flags & kASTPackExpansion) != 0 && clone->args != NULL) {
      int pack_index = -1;
      size_t pack_length = 0;
      if (FindPackExpansionInType(sizeof_node->type_operand, clone->args,
                                  &pack_index, &pack_length)) {
        return NULL;
      }
    }
    // `sizeof(dependent-type)`: substitute the retained operand type and
    // recompute the size for this instantiation.
    if (sizeof_node->type_operand != NULL) {
      TypeRecord* concrete = sizeof_node->type_operand;
      if (TypeLayoutDependsOnTemplate(concrete)) {
        concrete = SubstituteTemplateBodyType(clone, concrete);
        RebaseTemplateParameterIndices(
            concrete, clone->rebase_template_parameter_base);
        TypeRecordIncRef(concrete);
        TypeRecordDelete(sizeof_node->type_operand);
        sizeof_node->type_operand = concrete;
      }
      TypeRecord* measured = concrete;
      if (CompilerIsCXX() && TypeIsReference(measured)) {
        measured = measured->next;
      }
      TypeRecordCalculateSize(measured);
      sizeof_node->base.value.ivalue =
          node->op == AST_OP(alignof) ? TypeRecordAlignment(measured)
                                     : measured->size;
    }
  }
  return NULL;
}

/* Substitute a `typeid` type operand that still names template
 * parameters. */
static void CloneTypeidInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(typeid)) {
    TypeidASTNode* typeid_node = (TypeidASTNode*)node;
    if (typeid_node->operand_type != NULL &&
        TypeContainsTemplateParameter(typeid_node->operand_type)) {
      TypeRecord* concrete = SubstituteTemplateParameters(
          clone->parser, typeid_node->operand_type, clone->args);
      RebaseTemplateParameterIndices(
          concrete, clone->rebase_template_parameter_base);
      TypeRecordCalculateSize(concrete);
      TypeRecordIncRef(concrete);
      TypeRecordDelete(typeid_node->operand_type);
      typeid_node->operand_type = concrete;
    }
  }
}

/* Substitute a reflection operand type and force re-analysis so the
 * reflection result is rebuilt from the concrete type. */
static void CloneReflectInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(reflect)) {
    ReflectionASTNode* reflection = (ReflectionASTNode*)node;
    node->flags &= ~kASTAnalyzed;
    if (reflection->operand_type != NULL &&
        TypeContainsTemplateParameter(reflection->operand_type)) {
      TypeRecord* concrete = SubstituteTemplateParameters(
          clone->parser, reflection->operand_type, clone->args);
      RebaseTemplateParameterIndices(
          concrete, clone->rebase_template_parameter_base);
      TypeRecordCalculateSize(concrete);
      TypeRecordIncRef(concrete);
      TypeRecordDelete(reflection->operand_type);
      reflection->operand_type = concrete;
    }
  }
}

/* Lower a deferred `delete` / `delete[]` whose pointer type was dependent
 * at definition time.  The operand is transferred into a fresh delete
 * expression; the old call is freed by the clone transform. */
static ASTNode* RewriteClonedDependentDelete(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if ((node->flags & kASTDependentDelete) != 0 &&
      node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->children != NULL && call->children->length == 1) {
      ASTNode* expr = call->children->value.p[0];
      // The deferred call passes `(void*)p`; deleting that would skip the
      // pointee's destructor, so rebuild the delete from `p` itself.
      CastASTNode* deallocation = NULL;
      if (expr != NULL && expr->op == AST_OP(cast) &&
          ((CastASTNode*)expr)->expr != NULL) {
        deallocation = (CastASTNode*)expr;
        expr = deallocation->expr;
      }
      ASTNode* analyzed_expr = AnalyzeExpression(expr);
      if (analyzed_expr != expr) {
        if (deallocation != NULL) {
          deallocation->expr = analyzed_expr;
        } else {
          VectorSet(call->children, 0, analyzed_expr);
        }
        expr = analyzed_expr;
      }
      if (expr->type != NULL && TypeContainsTemplateParameter(expr->type)) {
        TypeRecord* concrete =
            SubstituteTemplateBodyType(clone, expr->type);
        RebaseTemplateParameterIndices(
            concrete, clone->rebase_template_parameter_base);
        TypeRecordCalculateSize(concrete);
        ASTNodeSetType(expr, concrete);
      }
      bool is_array_delete = (node->flags & kASTDependentArrayDelete) != 0;
      // Transfer the operand into the replacement tree. The old deferred call
      // is deleted by the clone transform after this callback returns.
      if (deallocation != NULL) {
        deallocation->expr = NULL;
      } else {
        VectorSet(call->children, 0, NULL);
      }
      ASTNode* rewritten = NewCXXDeleteExpressionForPointer(
          clone->parser->syntax, expr, is_array_delete, node->location,
          /*global_scope=*/false);
      return rewritten;
    }
  }
  return NULL;
}

/* Injected-class-name as a functional-cast callee: `ClassName(args)` inside
 * a member body of the primary template must construct a temporary of *this*
 * instantiation, not the generic template.  Only the call's callee
 * identifier is rewritten (other uses of the name stay type references).
 * Children are already cloned when this runs, so `call->left` is the cloned
 * callee. */
static void RewriteInjectedClassNameFunctionalCast(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  // A hidden friend's body has no member owner; the befriending class and its
  // specialization arrive as the substitution source and target.
  Struct* from_owner = clone->from_owner;
  Struct* to_owner = clone->to_owner;
  if (from_owner == NULL && to_owner == NULL) {
    from_owner = clone->substitution_source;
    to_owner = clone->substitution_target;
  }
  if (node->op == AST_OP(call) && from_owner != NULL && to_owner != NULL &&
      from_owner != to_owner && to_owner->tag_symbol != NULL &&
      to_owner->tag_symbol->type != NULL) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->left != NULL && call->left->op == AST_OP(identifier)) {
      IdentifierASTNode* callee = (IdentifierASTNode*)call->left;
      if (callee->symbol != NULL && callee->symbol->type != NULL &&
          TypeIsStructOrUnion(callee->symbol->type) &&
          callee->symbol->type->info.struct_info == from_owner) {
        callee->symbol = to_owner->tag_symbol;
        ASTNodeSetType(call->left, to_owner->tag_symbol->type);
      }
    }
  }
}

// The overload of `to_head`'s chain at the position `symbol` occupies in
// `from_head`'s.  Both classes are instantiated from one pattern, so their
// overloads are declared in the same order; the first overload would turn
// `operator*() &` into `operator*() const&`.
static StructMember* CorrespondingMemberOverload(StructMember* from_head,
                                                 Symbol* symbol,
                                                 StructMember* to_head) {
  StructMember* to = to_head;
  for (StructMember* from = from_head; from != NULL && to != NULL;
       from = from->overload_next, to = to->overload_next) {
    if (from->symbol == symbol) {
      return to;
    }
  }
  return to_head;
}

/* Remap a cloned identifier that names a member function or typedef of the
 * generic class onto the corresponding member of this specialization.
 * Member functions that are odr-used as addresses are queued for
 * instantiation.  A still-dependent typedef is substituted against this
 * instantiation's arguments and given a fresh symbol so the shared member
 * is not mutated. */
static void RemapIdentifierToInstantiatedClassMember(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
    if (clone->from_owner != NULL && clone->to_owner != NULL &&
        clone->from_owner != clone->to_owner && id->symbol != NULL &&
        id->symbol->type != NULL && TypeIsFunction(id->symbol->type)) {
      StructMember* from_member =
          FindStructMember(clone->from_owner, &id->symbol->name);
      bool belongs_to_source =
          id->symbol->type->info.function.cxx_member_owner ==
              clone->from_owner ||
          (from_member != NULL && from_member->symbol == id->symbol);
      if (belongs_to_source) {
        StructMember* to_member = CorrespondingMemberOverload(
            from_member, id->symbol,
            FindStructMember(clone->to_owner, &id->symbol->name));
        if (to_member != NULL && to_member->symbol != NULL &&
            TypeIsFunction(to_member->symbol->type)) {
          id->symbol = to_member->symbol;
          ASTNodeSetType(node, to_member->symbol->type);
          if ((node->flags & kASTNeedAddress) != 0 ||
              to_member->symbol->flags.address_taken) {
            TypeEnsureTemplateMemberFunctionDefinition(
                clone->parser->syntax, to_member->symbol);
          }
        }
      }
    }
    // `Box::id` inside a nested class of a partial specialization names a
    // member of the pattern (`Box<$T0*>#0`), not of this instantiation.
    // Overload resolution otherwise sees the unsubstituted `const T*`.  A
    // lambda nested in a lambda reaches the class two parents up.
    Struct* source_parent =
        clone->from_owner != NULL ? clone->from_owner->lexical_parent : NULL;
    Struct* target_parent =
        clone->to_owner != NULL ? clone->to_owner->lexical_parent : NULL;
    while (source_parent != NULL && target_parent != NULL &&
           source_parent != target_parent && id->symbol != NULL &&
           id->symbol->type != NULL && TypeIsFunction(id->symbol->type) &&
           id->symbol->type->info.function.cxx_member_owner != source_parent) {
      source_parent = source_parent->lexical_parent;
      target_parent = target_parent->lexical_parent;
    }
    if (source_parent != NULL && target_parent != NULL &&
        source_parent != target_parent && id->symbol != NULL &&
        id->symbol->type != NULL && TypeIsFunction(id->symbol->type) &&
        id->symbol->type->info.function.cxx_member_owner == source_parent) {
      StructMember* to_member = CorrespondingMemberOverload(
          FindStructMember(source_parent, &id->symbol->name), id->symbol,
          FindStructMember(target_parent, &id->symbol->name));
      if (to_member != NULL && to_member->symbol != NULL &&
          TypeIsFunction(to_member->symbol->type)) {
        id->symbol = to_member->symbol;
        ASTNodeSetType(node, to_member->symbol->type);
        if ((node->flags & kASTNeedAddress) != 0 ||
            to_member->symbol->flags.address_taken) {
          TypeEnsureTemplateMemberFunctionDefinition(
              clone->parser->syntax, to_member->symbol);
        }
      }
    }
    if (clone->from_owner != NULL && clone->to_owner != NULL &&
        clone->from_owner != clone->to_owner && id->symbol != NULL &&
        StorageIs(id->symbol->storage, STO(typedef))) {
      StructMember* from_member =
          FindStructMember(clone->from_owner, &id->symbol->name);
      // The class-scope name the body was parsed against can be a separate
      // symbol sharing the member's type.  `using const_iterator =
      // It<Splitter>` names the injected class, which holds no template
      // parameter, so the substitution fallback below never rewrites it.  An
      // alias template is applied to its own arguments at the use, so its
      // class-instantiated member type is not the use's type.
      if (from_member != NULL && from_member->symbol != NULL &&
          (from_member->symbol == id->symbol ||
           (id->symbol->type != NULL && !id->symbol->flags.is_template &&
            !from_member->symbol->flags.is_template &&
            from_member->symbol->type == id->symbol->type))) {
        StructMember* to_member =
            FindStructMember(clone->to_owner, &id->symbol->name);
        if (to_member != NULL && to_member->symbol != NULL &&
            StorageIs(to_member->symbol->storage, STO(typedef))) {
          if (to_member->symbol->type != NULL &&
              TypeContainsTemplateParameter(to_member->symbol->type)) {
            TypeRecord* concrete_type = SubstituteTemplateParameters(
                clone->parser, to_member->symbol->type, clone->args);
            RebaseTemplateParameterIndices(
                concrete_type, clone->rebase_template_parameter_base);
            Symbol* concrete_symbol =
                NewSymbol(to_member->symbol->name.value, concrete_type,
                          to_member->symbol->storage);
            concrete_symbol->namespace_ = to_member->symbol->namespace_;
            concrete_symbol->flags = to_member->symbol->flags;
            concrete_symbol->location = to_member->symbol->location;
            MapKeyValue kv;
            kv.key.p = concrete_symbol;
            kv.value.p = concrete_symbol;
            MapInsert(&clone->symbol_map, kv);
            id->symbol = concrete_symbol;
            ASTNodeSetType(node, concrete_type);
          } else {
            id->symbol = to_member->symbol;
            ASTNodeSetType(node, to_member->symbol->type);
          }
        }
      }
    }
    // An alias template-id (`HashAlias<const T*>`) must keep the alias
    // template and its written arguments.  Substituting the pattern
    // `Hash<X>` with the enclosing class's arguments binds `X` to that
    // class's parameter and drops the written argument.
    if (id->template_arguments == NULL && id->symbol != NULL &&
        StorageIs(id->symbol->storage, STO(typedef)) &&
        id->symbol->type != NULL &&
        TypeContainsTemplateParameter(id->symbol->type)) {
      TypeRecord* concrete_type = SubstituteTemplateParameters(
          clone->parser, id->symbol->type, clone->args);
      RebaseTemplateParameterIndices(concrete_type,
                                     clone->rebase_template_parameter_base);
      // Cloning a member template for its enclosing class leaves the member's
      // own parameters in the type, renumbered.  The clone for a call only
      // supplies arguments for the new numbers, so the type is kept then too.
      if (concrete_type != NULL &&
          (clone->rebase_template_parameter_base > 0 ||
           !TypeContainsTemplateParameter(concrete_type))) {
        Symbol* concrete_symbol =
            NewSymbol(id->symbol->name.value, concrete_type,
                      id->symbol->storage);
        concrete_symbol->namespace_ = id->symbol->namespace_;
        concrete_symbol->flags = id->symbol->flags;
        concrete_symbol->location = id->symbol->location;
        id->symbol = concrete_symbol;
        ASTNodeSetType(node, concrete_type);
      } else {
        TypeRecordDelete(concrete_type);
      }
    }
}

/* Walk a `::`-joined dependent-member path (e.g. `W::period::num`),
 * instantiating each intermediate member alias or member class template so
 * the final component is looked up in the right class.  Consumes `concrete`
 * and returns the type of the last walked segment. */
/* The base class of `str` (searching bases of bases) whose injected-class-name
 * is `name`: `Spy<int>::HashStateBase` is `HashStateBase<Spy<int>>`. */
static TypeRecord* InjectedBaseClassType(Struct* str, String* name) {
  for (size_t i = 0; str != NULL && i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (CurrentClassNameMatchesTypeName(base->type->info.struct_info, name)) {
      return base->type;
    }
    TypeRecord* found =
        InjectedBaseClassType(base->type->info.struct_info, name);
    if (found != NULL) {
      return found;
    }
  }
  return NULL;
}

static TypeRecord* WalkDependentMemberTypePath(
    TemplateFunctionBodyClone* clone, TypeRecord* concrete,
    Vector* path, Vector* path_template_args) {
  bool path_ok = concrete != NULL && TypeIsStructOrUnion(concrete) &&
                 concrete->info.struct_info != NULL;
  for (size_t pi = 0; path_ok && pi + 1 < path->length; pi++) {
    StructMember* seg =
        FindStructMember(concrete->info.struct_info, path->value.p[pi]);
    if (seg == NULL || seg->symbol == NULL ||
        !StorageIs(seg->symbol->storage, STO(typedef))) {
      TypeRecord* base =
          InjectedBaseClassType(concrete->info.struct_info, path->value.p[pi]);
      if (base == NULL) {
        break;
      }
      TypeRecord* base_copy = TypeRecordCopy(base);
      TypeRecord* next = TypeMaterializeClassTemplateSpecialization(
          clone->parser->syntax, base_copy);
      if (next != base_copy) {
        TypeRecordDelete(base_copy);
      }
      TypeRecordDelete(concrete);
      concrete = next;
      if (concrete == NULL || !TypeIsStructOrUnion(concrete) ||
          concrete->info.struct_info == NULL) {
        break;
      }
      continue;
    }
    Vector* member_args =
        path_template_args != NULL && pi < path_template_args->length
            ? path_template_args->value.p[pi]
            : NULL;
    TypeRecord* next = NULL;
    if (member_args != NULL && seg->symbol->flags.is_template) {
      Vector* concrete_member_args =
          SubstituteTemplateArgumentVectorForTypes(
              clone->parser, member_args, clone->args);
      // A member alias template whose pattern is a class type
      // (`using rebind_traits = allocator_traits<rebind_alloc<T>>`) is still
      // an alias.  Instantiating the alias symbol as a class template copies
      // the primary pattern and drops `T`.  Substitute the pattern with the
      // enclosing class arguments plus this alias's own arguments.
      bool member_alias = StorageIs(seg->symbol->storage, STO(typedef));
      if (!member_alias && TypeIsStructOrUnion(seg->symbol->type)) {
        next = InstantiateClassTemplateForMemberLookup(
            clone->parser, seg->symbol, concrete_member_args);
      } else {
        Vector* owner_args = concrete->template_arguments;
        if (owner_args == NULL && concrete->info.struct_info != NULL &&
            concrete->info.struct_info->tag_symbol != NULL &&
            concrete->info.struct_info->tag_symbol->type != NULL) {
          owner_args = concrete->info.struct_info->tag_symbol->type
                           ->template_arguments;
        }
        Vector* combined = TemplateArgumentVectorCopy(owner_args);
        if (combined == NULL) {
          combined = NewVector();
        }
        if (concrete_member_args != NULL) {
          for (size_t ai = 0; ai < concrete_member_args->length; ai++) {
            VectorAppend(combined, TemplateArgumentCopy(
                                       concrete_member_args->value.p[ai]));
          }
        }
        // Nested member aliases (`rebind_alloc<T>` inside `rebind_traits`)
        // number their parameters after the enclosing class.  Expanding them
        // from a free function has no active class instantiation, so the
        // class parameter is left as a hole.  Publish this owner so those
        // aliases are prefixed with its concrete arguments.
        Struct* saved_source = clone->parser->template_substitution_source;
        Struct* saved_target = clone->parser->template_substitution_target;
        if (member_alias && concrete->info.struct_info != NULL &&
            !concrete->info.struct_info->is_template) {
          clone->parser->template_substitution_target =
              concrete->info.struct_info;
          TypeRecord* owner_type =
              concrete->info.struct_info->tag_symbol != NULL
                  ? concrete->info.struct_info->tag_symbol->type
                  : NULL;
          if (owner_type != NULL && owner_type->template_origin != NULL &&
              owner_type->template_origin->type != NULL &&
              TypeIsStructOrUnion(owner_type->template_origin->type)) {
            clone->parser->template_substitution_source =
                owner_type->template_origin->type->info.struct_info;
          }
        }
        next = SubstituteTemplateParameters(
            clone->parser, seg->symbol->type, combined);
        clone->parser->template_substitution_source = saved_source;
        clone->parser->template_substitution_target = saved_target;
        VectorDeleteWithContents(
            combined, (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
      }
      if (concrete_member_args != NULL) {
        VectorDeleteWithContents(
            concrete_member_args,
            (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
      }
    }
    if (next == NULL) {
      next = TypeRecordCopy(seg->symbol->type);
    }
    next = TypeMaterializeClassTemplateSpecialization(
        clone->parser->syntax, next);
    TypeRecordDelete(concrete);
    concrete = next;
    if (concrete == NULL || !TypeIsStructOrUnion(concrete) ||
        concrete->info.struct_info == NULL) {
      break;
    }
  }
  return concrete;
}

/* Prefer the already-instantiated member alias on `to_owner` when the
 * qualified-name scope is itself a member alias of the class being
 * instantiated.  Those aliases were expanded in declaration order; reusing
 * the canonical result avoids independently re-expanding a nested alias
 * template (which can retain a rebased parameter index). */
static TypeRecord* FindInstantiatedOwnerAliasType(
    TemplateFunctionBodyClone* clone, TypeRecord* scope,
    const String* member_path) {
  // A nested class's member may name an alias of an enclosing class template
  // (`InlinedStorage::data()` in FixedArray<T, N>::Storage).
  for (Struct *from = clone->from_owner, *to = clone->to_owner;
       from != NULL && to != NULL && from != to;
       from = from->lexical_parent, to = to->lexical_parent) {
    for (size_t i = 0; i < from->members.length; i++) {
      StructMember* from_member = from->members.value.p[i];
      if (!StructMemberIsNestedType(from_member) ||
          from_member->symbol == NULL ||
          !TypeRecordHasSameAliasTemplateId(scope, from_member->symbol->type,
                                            member_path)) {
        continue;
      }
      StructMember* to_member =
          FindStructMember(to, &from_member->symbol->name);
      if (StructMemberIsNestedType(to_member) &&
          to_member->symbol != NULL && to_member->symbol->type != NULL) {
        return TypeRecordCopy(to_member->symbol->type);
      }
      return NULL;
    }
  }
  return NULL;
}

/* Substitute a qualified-name scope type, temporarily rebinding any nested
 * `decltype` expressions so they clone against this instantiation. */
static TypeRecord* SubstituteQualifiedNameScope(
    TemplateFunctionBodyClone* clone, TypeRecord* scope) {
  BodyCloneDecltypeBinding binding;
  BodyCloneDecltypeBindingInit(&binding);
  BodyCloneDecltypeBindingRebindType(clone, &binding, scope);
  TypeRecord* concrete = SubstituteTemplateParameters(clone->parser, scope,
                                                      clone->args);
  BodyCloneDecltypeBindingRestore(&binding);
  return concrete;
}

/* Bake a (possibly still-dependent) substituted scope back onto the
 * identifier, re-attaching the member name.  A later, more-concrete
 * instantiation can then finish resolving the qualified name instead of
 * dropping the enclosing class's arguments. */
static ASTNode* BakePartialDependentQualifiedName(
    IdentifierASTNode* id, ASTNode* node, TypeRecord* concrete) {
  concrete = TypeRecordForWrite(concrete);
  TypeMutableDependent(concrete)->dependent_member_name = NewString(
      TypeDependentOf(id->symbol->type)->dependent_member_name->value);
  if (TypeDependentOf(concrete)->dependent_member_template_arguments == NULL) {
    TypeMutableDependent(concrete)
        ->dependent_member_template_arguments = TemplateArgumentVectorListCopy(
        TypeDependentOf(id->symbol->type)->dependent_member_template_arguments);
  }
  Symbol* copy = NewSymbol(id->symbol->name.value, concrete,
                           id->symbol->storage);
  copy->namespace_ = id->symbol->namespace_;
  copy->flags = id->symbol->flags;
  copy->template_parameter_index = id->symbol->template_parameter_index;
  SymbolSetDependentValueTemplateParameterIndex(
      copy, SymbolDependentValueTemplateParameterIndex(id->symbol));
  id->symbol = copy;
  ASTNodeSetType(node, concrete);
  return node;
}

/* Look up the final component of a dependent qualified value name
 * (`T::member` / `Trait<T>::member`) on the now-concrete scope and rewrite
 * the identifier into an access, a folded constant, or a rebound symbol. */
static ASTNode* ApplyResolvedDependentMember(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node, TypeRecord* concrete,
    const char* effective_member_name) {
  // `using PopResult = typename TaskQueueSuper<N>::PopResult` then
  // `PopResult::Empty`.  Walking the alias lands on the nested enum class;
  // the enumerator is not a struct member.
  if (concrete != NULL && !TypeContainsTemplateParameter(concrete) &&
      TypeIsEnum(concrete) && concrete->info.enum_info != NULL &&
      effective_member_name != NULL) {
    String enumerator_name;
    StringInit(&enumerator_name, effective_member_name);
    Symbol* enumerator =
        EnumFindConstant(concrete->info.enum_info, &enumerator_name);
    StringDestruct(&enumerator_name);
    if (enumerator != NULL) {
      id->symbol = enumerator;
      ASTNodeSetType(node, enumerator->type != NULL ? enumerator->type
                                                    : concrete);
      node->flags &= ~kASTDependentQualifiedName;
      node->value_category = kValueCategoryPrvalue;
      TypeRecordDelete(concrete);
      return node;
    }
  }
  if (concrete != NULL && !TypeContainsTemplateParameter(concrete) &&
      TypeIsStructOrUnion(concrete) &&
      concrete->info.struct_info != NULL) {
    Struct* lookup_struct = concrete->info.struct_info;
    if (clone->to_owner != NULL) {
      Struct* owner_base = FindOwnerBaseStructMatchingType(
          clone, clone->to_owner, concrete);
      if (owner_base != NULL) {
        lookup_struct = owner_base;
      }
    }
    StructMember* member =
        FindStructMemberByName(lookup_struct, effective_member_name);
    if (member != NULL && member->symbol != NULL && !member->is_static &&
        clone->to_owner != NULL) {
      Symbol* this_symbol = NULL;
      if (clone->to_func != NULL && TypeIsFunction(clone->to_func)) {
        for (size_t pi = 0;
             pi < clone->to_func->info.function.prototype.length; pi++) {
          Symbol* formal =
              clone->to_func->info.function.prototype.value.p[pi];
          if (formal != NULL && strcmp(formal->name.value, "this") == 0) {
            this_symbol = formal;
            break;
          }
        }
      }
      if (this_symbol != NULL) {
        ASTNode* left = NewIdentifierASTNode(this_symbol, node->location);
        ASTNode* right =
            NewStructMemberASTNode(member, node->location);
        right->flags |= kASTQualifiedName;
        StructMemberASTNode* member_node = (StructMemberASTNode*)right;
        member_node->owner_type = TypeRecordAdopt(concrete);
        // `View<E>::template find_sorted<E, compare>` is rewritten to
        // `this->find_sorted`.  Explicit arguments live on the identifier;
        // deduction can recover a type argument from the call, but not a
        // non-type argument, so they have to move onto the member.
        if (id->template_arguments != NULL) {
          member_node->template_arguments =
              TemplateArgumentVectorCopy(id->template_arguments);
        }
        ASTNode* access = NewBinaryASTNode(AST_OP(arrow), NULL,
                                           node->location, left, right);
        return access;
      }
    }
    // `decltype(T::member)` names a non-static data member with no object.
    // The declared type is what decltype reports, including a member found
    // only on a base.  Leaving this unresolved baked the enclosing class, so
    // `T::_internal_metadata_` had type `T`.
    if (member != NULL && member->symbol != NULL &&
        member->symbol->type != NULL && !member->is_static &&
        !member->is_member_function &&
        !StorageIs(member->symbol->storage, STO(typedef))) {
      id->symbol = member->symbol;
      ASTNodeSetType(node, member->symbol->type);
      node->flags &= ~kASTDependentQualifiedName;
      node->flags |= kASTUnparenthesizedDecltypeEntity;
      node->value_category = kValueCategoryLvalue;
      TypeRecordDelete(concrete);
      return node;
    }
    if (member != NULL && member->symbol != NULL && !member->is_static &&
        member->is_member_function &&
        ((node->flags & kASTNeedAddress) != 0 ||
         (node->parent != NULL && node->parent->op == AST_OP(address)))) {
      id->symbol = member->symbol;
      if (!CXXRetargetDropsDeclaringTemplateArguments(
              id->symbol->type->info.function.cxx_member_owner,
              concrete->info.struct_info)) {
        id->symbol->type->info.function.cxx_member_owner =
            concrete->info.struct_info;
      }
      ASTNodeSetType(node, member->symbol->type);
      node->value_category = kValueCategoryLvalue;
      TypeRecordDelete(concrete);
      // Retain kASTDependentQualifiedName until the enclosing address node
      // rewrites `&T::member` to the dedicated pointer-to-member AST.
      return node;
    }
    if (member != NULL && member->symbol != NULL &&
        (member->is_static ||
         StorageIs(member->symbol->storage, STO(typedef)) ||
         member->symbol->flags.value_set)) {
      bool address_operand =
          (node->flags & kASTNeedAddress) != 0 ||
          (node->parent != NULL &&
           node->parent->op == AST_OP(address));
      if (address_operand && member->is_static) {
        QueueODRUsedStaticDataMember(member);
      }
      if (member->symbol->flags.value_set && !address_operand &&
          TypeIsIntegral(member->symbol->type)) {
        TypeRecord* value_type = TypeRecordCopy(member->symbol->type);
        TypeRecordDelete(concrete);
        return NewIntConstantASTNode(member->symbol->value.ivalue,
                                     value_type, node->location);
      }
      if (member->symbol->flags.value_set && !address_operand &&
          TypeIsFloatingPoint(member->symbol->type)) {
        TypeRecord* value_type = TypeRecordCopy(member->symbol->type);
        double value = member->symbol->value.fvalue;
        TypeRecordDelete(concrete);
        return NewRealConstantASTNode(value, value_type, node->location);
      }
      id->symbol = member->symbol;
      if (TypeIsFunction(id->symbol->type) &&
          !CXXRetargetDropsDeclaringTemplateArguments(
              id->symbol->type->info.function.cxx_member_owner,
              concrete->info.struct_info)) {
        id->symbol->type->info.function.cxx_member_owner =
            concrete->info.struct_info;
        SymbolClearAsmName(id->symbol);
        SymbolSetCXXMangledAsmName(id->symbol);
      }
      if (TypeIsFunction(id->symbol->type) &&
          ((node->flags & kASTNeedAddress) != 0 ||
           id->symbol->flags.address_taken)) {
        TypeEnsureTemplateMemberFunctionDefinition(
            clone->parser->syntax, id->symbol);
      }
      ASTNodeSetType(node, member->symbol->type);
      node->flags &= ~kASTDependentQualifiedName;
      node->value_category = kValueCategoryLvalue;
      TypeRecordDelete(concrete);
      return node;
    }
  }
  return NULL;
}

/* Resolve a dependent qualified value name (`T::member` or
 * `Trait<T>::member`): substitute the scope placeholder to its concrete
 * class, walk any intermediate member-alias path, then look up the named
 * static / enum / member.  If the scope is only partially substituted,
 * bake that result back so a later instantiation can finish the lookup. */
/* `Class::member` parsed inside `Class` when `member` is only in a dependent
 * base.  The placeholder's origin is the class template and it has no
 * template arguments of its own; resolve it on the concrete instantiation. */
static bool StructIsConcreteInstantiationOf(Struct* candidate, Symbol* origin) {
  if (candidate == NULL || origin == NULL || origin->type == NULL ||
      !TypeIsStructOrUnion(origin->type) ||
      origin->type->info.struct_info == NULL ||
      candidate->tag_symbol == NULL || candidate->tag_symbol->type == NULL) {
    return false;
  }
  TypeRecord* type = candidate->tag_symbol->type;
  Symbol* inst_origin = type->template_origin;
  if (inst_origin == NULL || inst_origin->type == NULL ||
      !TypeIsStructOrUnion(inst_origin->type) ||
      inst_origin->type->info.struct_info != origin->type->info.struct_info) {
    return false;
  }
  if (type->template_arguments == NULL ||
      TemplateArgumentVectorContainsTemplateParameter(type->template_arguments) ||
      TypeContainsTemplateParameter(type)) {
    return false;
  }
  return true;
}

static Struct* ConcreteCurrentInstantiation(TemplateFunctionBodyClone* clone,
                                            Symbol* origin) {
  if (clone == NULL) {
    return NULL;
  }
  Struct* candidates[4];
  candidates[0] = clone->to_owner;
  candidates[1] = clone->substitution_target;
  candidates[2] = clone->parser != NULL
                      ? clone->parser->template_substitution_target
                      : NULL;
  candidates[3] = clone->parser != NULL
                      ? clone->parser->enclosing_template_substitution_target
                      : NULL;
  for (int i = 0; i < 4; i++) {
    if (StructIsConcreteInstantiationOf(candidates[i], origin)) {
      return candidates[i];
    }
  }
  return NULL;
}

static bool TypeIsCurrentInstantiationMember(TypeRecord* type) {
  return type != NULL && type->template_arguments == NULL &&
         type->template_origin != NULL &&
         TypeDependentOf(type)->dependent_member_name != NULL &&
         type->template_origin->type != NULL &&
         TypeIsStructOrUnion(type->template_origin->type);
}

static ASTNode* ResolveCurrentInstantiationMember(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id, ASTNode* node) {
  if (!TypeIsCurrentInstantiationMember(id->symbol->type)) {
    return NULL;
  }
  Struct* lookup =
      ConcreteCurrentInstantiation(clone, id->symbol->type->template_origin);
  if (lookup == NULL || lookup->tag_symbol == NULL ||
      lookup->tag_symbol->type == NULL) {
    return node;
  }
  const char* effective_member_name =
      TypeDependentOf(id->symbol->type)->dependent_member_name->value;
  for (const char* c = effective_member_name; c != NULL && *c != '\0'; c++) {
    if (c[0] == ':' && c[1] == ':') {
      effective_member_name = c + 2;
    }
  }
  // `Class::alias::value` is a member of `alias`, not of `Class`.  Looking up
  // only the last component misses the intermediate typedef.
  TypeRecord* concrete = TypeRecordCopy(lookup->tag_symbol->type);
  Vector* path = SplitDependentMemberPath(
      TypeDependentOf(id->symbol->type)->dependent_member_name);
  concrete = WalkDependentMemberTypePath(
      clone, concrete, path,
      TypeDependentOf(id->symbol->type)->dependent_member_template_arguments);
  DeleteStringVector(path);
  ASTNode* resolved = ApplyResolvedDependentMember(
      clone, id, node, concrete, effective_member_name);
  if (resolved != NULL) {
    return resolved;
  }
  TypeRecordDelete(concrete);
  return node;
}

static ASTNode* ResolveDependentQualifiedValueName(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
  // A baked `Trait<Args>::value` can already name a concrete class (a
  // typedef such as `false_type`, with no template parameter left) while the
  // member is still pending.  Resolving only while the scope looks dependent
  // left the identifier `value` typed as that class.
  if (id->symbol == NULL || id->symbol->type == NULL ||
      TypeDependentOf(id->symbol->type)->dependent_member_name == NULL) {
    return NULL;
  }
  // Without the qualified-name flag, only the pending member itself
  // qualifies; a variable whose type is `Traits<A>::rebind_alloc<T*>` is
  // not a reference to `rebind_alloc`.
  if ((node->flags & kASTDependentQualifiedName) == 0 &&
      (!TypeIsStructOrUnion(id->symbol->type) ||
       id->symbol->flags.is_local || id->symbol->flags.is_argument ||
       !StringEqualString(
           &id->symbol->name,
           TypeDependentOf(id->symbol->type)->dependent_member_name))) {
    return NULL;
  }
  if (TypeIsCurrentInstantiationMember(id->symbol->type)) {
    return ResolveCurrentInstantiationMember(clone, id, node);
  }
  TypeRecord* scope = TypeRecordCopy(id->symbol->type);
  StringDelete(TypeMutableDependent(scope)->dependent_member_name);
  TypeMutableDependent(scope)->dependent_member_name = NULL;
  // Member-function-template bodies are cloned against a member-local argument
  // vector (`[I]`), while names parsed in the class template's parameter space
  // still use absolute indices (`I` at 1 after class parameter `T`).  Rebase
  // before substituting so `StorageT<I>` binds `I` rather than leaving it
  // unbound and then instantiating the alias with a fresh parser that has no
  // enclosing-class arguments.
  // The first clone of that body, while the class is instantiated, has only
  // the enclosing arguments.  Rebasing first would number the member's own
  // parameter into that vector (`Allocator` becomes `T`).  Substitute the
  // enclosing parameters, then rebase whatever is still dependent.
  bool enclosing_only =
      clone->parser != NULL &&
      clone->parser->substituting_enclosing_template_arguments_only;
  // FunctionTemplateBodyArguments prepends the enclosing class arguments when
  // the body still uses absolute indices (`H` at 0, `T` at 1).  Rebasing those
  // indices and then reading the absolute vector binds `T` to the class
  // argument (`Apply<T>` becomes `Apply<Mix>`).
  bool args_are_absolute = false;
  if (!enclosing_only && clone->rebase_template_parameter_base > 0 &&
      clone->args != NULL && clone->from_func != NULL &&
      TypeIsFunction(clone->from_func)) {
    size_t own = FunctionExtraOf(&clone->from_func->info.function)
                     ->template_parameters.length;
    args_are_absolute =
        clone->args->length >=
        (size_t)clone->rebase_template_parameter_base + own;
  }
  if (!enclosing_only && clone->rebase_template_parameter_base > 0 &&
      !args_are_absolute) {
    RebaseTemplateParameterIndices(scope,
                                   clone->rebase_template_parameter_base);
  }
  TypeRecord* concrete = FindInstantiatedOwnerAliasType(
      clone, scope, TypeDependentOf(id->symbol->type)->dependent_member_name);
  if (concrete == NULL) {
    concrete = SubstituteQualifiedNameScope(clone, scope);
  }
  if (enclosing_only && concrete != NULL &&
      clone->rebase_template_parameter_base > 0) {
    RebaseTemplateParameterIndices(concrete,
                                   clone->rebase_template_parameter_base);
  }
  // `Trait<R, F, A>::value` inside a member template: enclosing arguments may
  // be concrete while `F` is still one of this member template's parameters.
  // Instantiating the trait now would bind `::value` on the primary and the
  // later deduction of `F` could not revisit it.
  if (concrete != NULL &&
      (TypeContainsTemplateParameter(concrete) ||
       TemplateArgumentVectorContainsTemplateParameter(
           concrete->template_arguments))) {
    TypeRecordDelete(scope);
    return BakePartialDependentQualifiedName(id, node, concrete);
  }
  concrete = TypeMaterializeClassTemplateSpecialization(
      clone->parser->syntax, concrete);
  TypeRecordDelete(scope);
  const char* effective_member_name =
      TypeDependentOf(id->symbol->type)->dependent_member_name->value;
  for (const char* c =
           TypeDependentOf(id->symbol->type)->dependent_member_name->value;
       c != NULL && *c != '\0'; c++) {
    if (c[0] == ':' && c[1] == ':') {
      effective_member_name = c + 2;
    }
  }
  Vector* path = SplitDependentMemberPath(
      TypeDependentOf(id->symbol->type)->dependent_member_name);
  Vector* path_template_args =
      TypeDependentOf(id->symbol->type)->dependent_member_template_arguments;
  concrete = WalkDependentMemberTypePath(clone, concrete, path,
                                         path_template_args);
  DeleteStringVector(path);
  ASTNode* resolved = ApplyResolvedDependentMember(
      clone, id, node, concrete, effective_member_name);
  if (resolved != NULL) {
    return resolved;
  }
  // A complete class with no such member must stay unresolved.  Baking the
  // scope type under the member's name makes `P::soo_enabled()` a use of `P`,
  // so `decltype(P::soo_enabled())` is well-formed and the SFINAE overload is
  // selected.
  if (concrete != NULL && !TypeContainsTemplateParameter(concrete) &&
      TypeIsStructOrUnion(concrete) && concrete->info.struct_info != NULL &&
      FindStructMemberByName(concrete->info.struct_info,
                             effective_member_name) == NULL) {
    concrete = TypeRecordForWrite(concrete);
    TypeMutableDependent(concrete)->dependent_member_name = NewString(
        TypeDependentOf(id->symbol->type)->dependent_member_name->value);
    Symbol* copy = NewSymbol(id->symbol->name.value, concrete,
                             id->symbol->storage);
    copy->flags = id->symbol->flags;
    id->symbol = copy;
    node->flags |= kASTDependentQualifiedName;
    node->flags &= ~kASTAnalyzed;
    ASTNodeClearType(node);
    return node;
  }
  if (concrete != NULL) {
    return BakePartialDependentQualifiedName(id, node, concrete);
  }
  TypeRecordDelete(concrete);
  return NULL;
}

/* Replace a template-template-parameter identifier with the actual
 * template supplied for this instantiation. */
static void BindTemplateTemplateParameterIdentifier(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id) {
    if (id->symbol != NULL &&
        id->symbol->flags.is_template_template_parameter &&
        id->symbol->template_parameter_index >= 0 && clone->args != NULL &&
        (size_t)id->symbol->template_parameter_index < clone->args->length) {
      TemplateArgument* actual =
          clone->args->value.p[id->symbol->template_parameter_index];
      if (actual != NULL && actual->kind == kTemplateParameterTemplate &&
          TemplateArgumentExtraOf(actual)->template_symbol != NULL) {
        id->symbol = TemplateArgumentExtraOf(actual)->template_symbol;
      }
    }
}

/* `get_hash_slot_fn<hasher, kIsDefaultHash>` passes a static member of the
 * class being instantiated as a non-type argument.  The argument's own fold
 * clones that name without this body's owner mapping, so it stays dependent
 * and a later `if constexpr (kIsDefault)` keeps both branches.  Use the
 * instantiated member's value. */
static bool IdentifierHasClonedReplacement(ASTNode* node, void* data) {
  return node->op == AST_OP(identifier) &&
         MapFindPointerKey((Map*)data, ((IdentifierASTNode*)node)->symbol) !=
             NULL;
}

static void FoldClonedOwnerMemberTemplateArguments(
    TemplateFunctionBodyClone* clone, Vector* args) {
  for (size_t i = 0; args != NULL && i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL || arg->kind != kTemplateParameterNonType ||
        arg->dependent_expr == NULL) {
      continue;
    }
    if (arg->dependent_expr->op != AST_OP(identifier)) {
      // `kUseMemcpy ? Size(sizeof(slot_type)) : 0` reads body locals that
      // only the clone has values for.  The expression is shared with the
      // pattern's argument, so rewrite a copy.
      if (ASTNodeAny(arg->dependent_expr, IdentifierHasClonedReplacement,
                     &clone->symbol_map)) {
        arg = TemplateArgumentVectorMutableAt(args, i);
        arg->dependent_expr = ASTNodeClone(arg->dependent_expr,
                                           IdentityCloneNode, NULL, NULL);
        RewriteTemplateBodyIdentifiers(arg->dependent_expr,
                                       &clone->symbol_map);
      }
      continue;
    }
    Symbol* source = ((IdentifierASTNode*)arg->dependent_expr)->symbol;
    // A constexpr variable declared in the template body (`Get<kAlign, T>`,
    // including a static local) is cloned before its uses.
    Symbol* concrete = MapFindPointerKey(&clone->symbol_map, source);
    if (concrete == NULL) {
      concrete = FindClonedOwnerMemberSymbol(clone, source);
    }
    // A lambda in a member function (`HashKey<hasher, K, kIsDefaultHash>` in
    // find_or_prepare_insert_large) is cloned with its closure as the owner.
    // The member belongs to the class the closure is nested in.
    TemplateFunctionBodyClone enclosing = *clone;
    while (concrete == NULL && enclosing.from_owner != NULL &&
           enclosing.to_owner != NULL &&
           enclosing.from_owner->tag_symbol != NULL &&
           enclosing.from_owner->tag_symbol->flags.invented &&
           enclosing.from_owner->lexical_parent != NULL &&
           enclosing.to_owner->lexical_parent != NULL &&
           enclosing.to_owner->lexical_parent !=
               enclosing.from_owner->lexical_parent) {
      enclosing.from_owner = enclosing.from_owner->lexical_parent;
      enclosing.to_owner = enclosing.to_owner->lexical_parent;
      concrete = FindClonedOwnerMemberSymbol(&enclosing, source);
    }
    if (concrete == NULL || !concrete->flags.value_set ||
        concrete->type == NULL || !TypeIsIntegral(concrete->type)) {
      continue;
    }
    arg = TemplateArgumentVectorMutableAt(args, i);
    arg->int_value = concrete->value.ivalue;
    arg->value_kind = kTemplateValueIntegral;
    arg->template_parameter_index = -1;
    arg->dependent_expr = NULL;
  }
}

// FunctionTemplateBodyArguments prepends the enclosing class arguments when a
// member template is cloned from the class pattern, whose own parameters keep
// their absolute indices.
static bool CloneArgumentsIncludeEnclosingPrefix(
    TemplateFunctionBodyClone* clone) {
  size_t own_parameter_count =
      clone->from_func != NULL && TypeIsFunction(clone->from_func)
          ? FunctionExtraOf(&clone->from_func->info.function)
                ->template_parameters.length
          : 0;
  return clone->args != NULL &&
         clone->args->length >=
             (size_t)clone->rebase_template_parameter_base +
                 own_parameter_count;
}

/* Substitute (or, inside a pack expansion, rebase) explicit template
 * arguments on an identifier.  A now-concrete variable template is folded
 * to a constant when possible. */
static ASTNode* SubstituteIdentifierExplicitTemplateArguments(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
    // Substitute even when a template argument is itself a pack expansion
    // (`conjunction<Trait<Ts>...>`).  SubstituteTemplateArgumentVector
    // expands those arguments.  Skip only when this identifier is a pattern
    // inside an enclosing `expr...` that will be sliced per element later.
    if (id->template_arguments != NULL &&
        !ASTNodeWithinPackExpansion(node)) {
      FoldClonedOwnerMemberTemplateArguments(clone, id->template_arguments);
      Vector* arguments_for_substitution = id->template_arguments;
      Vector* rebased_arguments = NULL;
      bool enclosing_only =
          clone->parser != NULL &&
          clone->parser->substituting_enclosing_template_arguments_only;
      bool args_are_absolute = CloneArgumentsIncludeEnclosingPrefix(clone);
      // With absolute arguments only a pack awaiting a fold's per-element
      // expansion is left dependent, and that expansion reads it at its
      // absolute index too.
      int substitution_rebase_base =
          !enclosing_only && args_are_absolute
              ? 0
              : clone->rebase_template_parameter_base;
      if (!enclosing_only && clone->rebase_template_parameter_base > 0 &&
          !args_are_absolute) {
        rebased_arguments =
            TemplateArgumentVectorCopy(id->template_arguments);
        RebaseTemplateArgumentVectorParameterIndices(
            rebased_arguments, clone->rebase_template_parameter_base);
        arguments_for_substitution = rebased_arguments;
        substitution_rebase_base = 0;
      }
      Vector* concrete_args = SubstituteBodyCloneTemplateArguments(
          clone, arguments_for_substitution, substitution_rebase_base);
      if (rebased_arguments != NULL) {
        VectorDeleteWithContents(
            rebased_arguments,
            (VectorElementDestructor)TemplateArgumentDelete,
            /*free_element=*/false);
      }
      VectorDeleteWithContents(id->template_arguments,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
      id->template_arguments = concrete_args;
      if (id->symbol != NULL && StringEqual(&id->symbol->name, "is_same_v") &&
          !TemplateArgumentVectorContainsTemplateParameter(concrete_args)) {
        node->flags &= ~kASTAnalyzed;
        ASTNode* is_same_folded = CXXFoldIsSameVExpression(node);
        if (is_same_folded != NULL && is_same_folded != node) {
          return is_same_folded;
        }
      }
      if (id->symbol != NULL &&
          SymbolExtraOf(id->symbol)->variable_template != NULL &&
          !TemplateArgumentVectorContainsTemplateParameter(concrete_args)) {
        node->flags &= ~kASTAnalyzed;
      }
      if (id->symbol != NULL &&
          SymbolExtraOf(id->symbol)->variable_template != NULL &&
          !TemplateArgumentVectorContainsTemplateParameter(concrete_args) &&
          (node->flags & kASTNeedAddress) == 0 &&
          (node->parent == NULL || node->parent->op != AST_OP(address))) {
        TypeRecord* concrete_type = TypeInstantiateVariableTemplateDeducedType(
            clone->parser->syntax, id->symbol, concrete_args);
        int64_t value = 0;
        if (concrete_type != NULL && TypeIsIntegral(concrete_type) &&
            TypeInstantiateVariableTemplateConstant(
                clone->parser->syntax, id->symbol, concrete_args, &value)) {
          ASTNode* folded =
              NewIntConstantASTNode(value, concrete_type, node->location);
          return folded;
        }
        double floating_value = 0;
        if (concrete_type != NULL && TypeIsFloatingPoint(concrete_type) &&
            TypeInstantiateVariableTemplateFloatingConstant(
                clone->parser->syntax, id->symbol, concrete_args,
                &floating_value)) {
          ASTNode* folded = NewRealConstantASTNode(floating_value, concrete_type,
                                                   node->location);
          return folded;
        }
        if (concrete_type != NULL && TypeIsMemberPointer(concrete_type)) {
          ASTNode* initializer = TypeInstantiateVariableTemplateInitializer(
              clone->parser->syntax, id->symbol, concrete_args);
          TypeRecordDelete(concrete_type);
          if (initializer != NULL) {
            if (initializer->op == AST_OP(expr_init)) {
              initializer =
                  ((ExpressionInitializerASTNode*)initializer)->expr;
            }
            initializer = AnalyzeExpression(initializer);
            if (initializer != NULL && initializer->type != NULL) {
              initializer->value_category = kValueCategoryLvalue;
              return initializer;
            }
          }
        } else {
          TypeRecordDelete(concrete_type);
          node->flags &= ~kASTAnalyzed;
        }
      }
      if (id->symbol != NULL && TypeIsFunction(id->symbol->type) &&
          id->symbol->type->info.function.template_origin != NULL) {
        id->symbol = id->symbol->type->info.function.template_origin;
      }
    } else if (id->template_arguments != NULL &&
               clone->rebase_template_parameter_base > 0 &&
               !CloneArgumentsIncludeEnclosingPrefix(clone)) {
      // The full substitution above is deferred when this template-id is inside
      // a pack expansion (e.g. `std::forward<Args>(args)...`), because the pack
      // elements are not known until the pattern is expanded later. However, if
      // this body belongs to a member template of an enclosing template (so the
      // member's own parameters are numbered after the enclosing ones), we must
      // still renumber those explicit template arguments down by the enclosing
      // parameter count now. Otherwise the deferred per-element expansion, which
      // runs against the member's own zero-based arguments, would look the pack
      // up at the wrong (enclosing-offset) index and fail to substitute it.
      // Arguments that still carry the enclosing prefix are read at the
      // absolute index instead.
      RebaseTemplateArgumentVectorParameterIndices(
          id->template_arguments, clone->rebase_template_parameter_base);
    }
  return NULL;
}

/* A forced receiver type (`this` as `F*` for a base destructor call) keeps
 * its pattern type through the clone.  A base nested in the class template
 * is not dependent, so only this substitution maps it to the instantiation's
 * class. */
static void SubstituteForcedIdentifierType(TemplateFunctionBodyClone* clone,
                                           ASTNode* node) {
  if (node->type == NULL) {
    return;
  }
  bool is_pointer = TypeIsPointer(node->type);
  TypeRecord* pointee = is_pointer ? node->type->next : node->type;
  Struct* source_nested = pointee != NULL && TypeIsStructOrUnion(pointee)
                              ? pointee->info.struct_info
                              : NULL;
  Struct* lookup_owner =
      ClonedNestedConstructorEnclosingTarget(clone, source_nested);
  StructMember* nested_member =
      lookup_owner != NULL && source_nested->tag_name != NULL
          ? FindStructMember(lookup_owner, source_nested->tag_name)
          : NULL;
  if (nested_member != NULL && nested_member->symbol != NULL &&
      nested_member->symbol->type != NULL &&
      TypeIsStructOrUnion(nested_member->symbol->type) &&
      nested_member->symbol->type->info.struct_info != source_nested) {
    TypeRecord* retargeted =
        is_pointer ? NewPointerTo(GetQualifiers(node->type),
                                  TypeRecordCopy(nested_member->symbol->type))
                   : TypeRecordCopy(nested_member->symbol->type);
    ASTNodeSetType(node, retargeted);
    return;
  }
  TypeRecord* type = SubstituteTemplateBodyType(clone, node->type);
  RebaseTemplateParameterIndices(type, clone->rebase_template_parameter_base);
  ASTNodeSetType(node, type);
}

/* Remap a cloned identifier onto its local, owner-member, or dependent-
 * temporary replacement recorded in the clone maps. */
static ASTNode* RemapClonedIdentifierSymbol(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
    if ((node->flags & kASTPackExpansion) != 0 &&
        id->symbol != NULL && id->symbol->flags.is_parameter_pack &&
        MapFindPointerKey(&clone->pack_symbol_map, id->symbol) != NULL) {
      return node;
    }
    Symbol* replacement = MapFindPointerKey(&clone->symbol_map, id->symbol);
    if (replacement == NULL && id->symbol != NULL &&
        id->symbol->flags.is_argument && clone->from_func != NULL &&
        TypeIsFunction(clone->from_func)) {
      // A preserved template-pattern body can contain a cloned formal symbol
      // rather than the exact symbol stored in `from_func->prototype`.
      // Recover the authoritative mapping by argument slot and name.
      for (size_t i = 0;
           i < clone->from_func->info.function.prototype.length; i++) {
        Symbol* formal =
            clone->from_func->info.function.prototype.value.p[i];
        if (formal != NULL && formal->flags.is_argument &&
            formal->value.arg_number == id->symbol->value.arg_number &&
            StringEqualString(&formal->name, &id->symbol->name)) {
          replacement = MapFindPointerKey(&clone->symbol_map, formal);
          if (replacement != NULL) {
            break;
          }
        }
      }
    }
    if (replacement == NULL) {
      replacement =
          FindClonedLocalSymbolByDeclarationIdentity(clone, id->symbol);
    }
    if (replacement != NULL) {
      id->symbol = replacement;
      if ((node->flags & kASTForcedTypeAdjustment) == 0) {
        ASTNodeSetType(node, TypeIsReference(replacement->type)
                                 ? replacement->type->next
                                 : replacement->type);
        node->value_category = kValueCategoryLvalue;
      } else {
        SubstituteForcedIdentifierType(clone, node);
      }
      return node;
    }
    replacement = FindClonedOwnerMemberSymbol(clone, id->symbol);
    if (replacement == NULL) {
      replacement = FindClonedNestedClassMemberSymbol(clone, id->symbol);
    }
    // A nested class's member names a static data member of an enclosing
    // class template (`n <= inline_elements` in FixedArray<T, N>::Storage);
    // use the enclosing specialization's member.
    TemplateFunctionBodyClone enclosing = *clone;
    while (replacement == NULL && id->symbol != NULL &&
           id->symbol->type != NULL && !TypeIsFunction(id->symbol->type) &&
           enclosing.from_owner != NULL && enclosing.to_owner != NULL &&
           enclosing.from_owner->lexical_parent != NULL &&
           enclosing.to_owner->lexical_parent != NULL &&
           enclosing.from_owner->lexical_parent !=
               enclosing.to_owner->lexical_parent) {
      enclosing.from_owner = enclosing.from_owner->lexical_parent;
      enclosing.to_owner = enclosing.to_owner->lexical_parent;
      Symbol* candidate = FindClonedOwnerMemberSymbol(&enclosing, id->symbol);
      if (candidate != NULL && candidate->type != NULL &&
          !TypeIsFunction(candidate->type)) {
        replacement = candidate;
      }
    }
    if (replacement != NULL) {
      id->symbol = replacement;
      if ((node->flags & kASTForcedTypeAdjustment) == 0) {
        ASTNodeSetType(node, replacement->type);
        node->value_category = kValueCategoryLvalue;
      }
    }
    replacement = CloneTemplateDependentTemporarySymbol(clone, id->symbol);
    if (replacement != NULL) {
      id->symbol = replacement;
      if ((node->flags & kASTForcedTypeAdjustment) == 0) {
        ASTNodeSetType(node, TypeIsReference(replacement->type)
                                 ? replacement->type->next
                                 : replacement->type);
        node->value_category = kValueCategoryLvalue;
      }
      return node;
    }
  return NULL;
}

/* Materialize a non-type template parameter identifier to the constant
 * (or expression) supplied for this instantiation. */
static ASTNode* MaterializeNonTypeParameterIdentifier(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
    if (id->symbol != NULL && id->symbol->flags.is_template_parameter &&
        !id->symbol->flags.is_template_type_parameter &&
        id->symbol->template_parameter_index >= 0 &&
        (size_t)id->symbol->template_parameter_index < clone->args->length) {
      TemplateArgument* arg =
          clone->args->value.p[id->symbol->template_parameter_index];
      if (arg != NULL && arg->kind == kTemplateParameterNonType &&
          arg->pack_arguments == NULL && arg->template_parameter_index < 0) {
        ASTNode* value =
            TemplateArgumentMaterializeExpression(arg, node->location);
        if (value != NULL) {
          return value;
        }
      }
    }
  return NULL;
}

/* Renumber a reference to a member template's own parameter.  During the
 * lazy first-pass clone that bakes enclosing-class arguments, such a
 * parameter is numbered after the enclosing ones and is not among
 * `clone->args`.  Copy the symbol (so the shared definition is not
 * mutated) and subtract the enclosing parameter count so the later
 * per-call instantiation can substitute it. */
static ASTNode* RebaseDeferredMemberTemplateParameterIdentifier(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
    // Deferred reference to a member template's own template parameter (e.g.
    // `Target` inside a member function template of a class template): during
    // the lazy first-pass clone that bakes in the enclosing class arguments,
    // such a parameter is numbered after the enclosing ones and is not among
    // `clone->args`. It must be renumbered down by the enclosing parameter
    // count so the subsequent per-call instantiation (which supplies the
    // member's own zero-based arguments) can substitute it. Copy the symbol so
    // the shared template definition is not mutated.
    if (clone->rebase_template_parameter_base > 0 && id->symbol != NULL &&
        id->symbol->flags.is_template_parameter &&
        (id->symbol->template_parameter_index >=
             clone->rebase_template_parameter_base ||
         SymbolDependentValueTemplateParameterIndex(id->symbol) >=
             clone->rebase_template_parameter_base)) {
      Symbol* old = id->symbol;
      TypeRecord* type = old->type != NULL ? TypeRecordCopy(old->type) : NULL;
      RebaseTemplateParameterIndices(type,
                                     clone->rebase_template_parameter_base);
      Symbol* copy = NewSymbol(old->name.value, type, old->storage);
      copy->namespace_ = old->namespace_;
      copy->flags = old->flags;
      SymbolSetAlignment(copy, SymbolAlignment(old));
      copy->template_parameter_index = old->template_parameter_index;
      if (copy->template_parameter_index >=
          clone->rebase_template_parameter_base) {
        copy->template_parameter_index -=
            clone->rebase_template_parameter_base;
      }
      SymbolSetDependentValueTemplateParameterIndex(
          copy, SymbolDependentValueTemplateParameterIndex(old));
      if (SymbolDependentValueTemplateParameterIndex(copy) >=
          clone->rebase_template_parameter_base) {
        SymbolSetDependentValueTemplateParameterIndex(
            copy, SymbolDependentValueTemplateParameterIndex(copy) -
                      clone->rebase_template_parameter_base);
      }
      copy->location = old->location;
      copy->value = old->value;
      copy->stack_offset = old->stack_offset;
      SymbolCopyAliasTarget(copy, old);
      SymbolCopyLambdaCaptureSource(copy, old);
      copy->lambda_capture_by_reference =
          old->lambda_capture_by_reference;
      id->symbol = copy;
      ASTNodeSetType(node, copy->type);
      return node;
    }
  return NULL;
}

/* An identifier naming a member function whose owner is still a class
 * template: substitute the owner and rebind the identifier to the member
 * on the resulting concrete class. */
static ASTNode* RemapMemberFunctionOnSubstitutedOwner(
    TemplateFunctionBodyClone* clone, IdentifierASTNode* id,
    ASTNode* node) {
    if (id->symbol != NULL && id->symbol->type != NULL &&
        TypeIsFunction(id->symbol->type) &&
        id->symbol->type->info.function.cxx_member_owner != NULL) {
      Struct* owner = id->symbol->type->info.function.cxx_member_owner;
      TypeRecord* owner_type =
          owner->tag_symbol != NULL ? owner->tag_symbol->type : NULL;
      // A nested class of the template being instantiated (`Map<K>::item_t`)
      // can look concrete: the nested struct is not itself a template, and
      // its dependence lives on the enclosing class.  `hb_iter_t<Map::item_t>`
      // therefore fails TypeContainsTemplateParameter, but substituting the
      // owner still rewrites it to `hb_iter_t<Map<unsigned>::item_t>`.
      if (owner_type != NULL && clone->args != NULL) {
        TypeRecord* concrete_owner =
            SubstituteTemplateParameters(clone->parser, owner_type,
                                         clone->args);
        RebaseTemplateParameterIndices(concrete_owner,
                                       clone->rebase_template_parameter_base);
        if (concrete_owner != NULL && TypeIsStructOrUnion(concrete_owner) &&
            concrete_owner->info.struct_info != NULL &&
            !concrete_owner->info.struct_info->is_template &&
            concrete_owner->info.struct_info != owner) {
          StructMember* member = CorrespondingMemberOverload(
              FindStructMember(owner, &id->symbol->name), id->symbol,
              FindStructMember(concrete_owner->info.struct_info,
                               &id->symbol->name));
          if (member != NULL && member->is_member_function &&
              member->symbol != NULL) {
            id->symbol = member->symbol;
            ASTNodeSetType(node, member->symbol->type);
            TypeRecordDelete(concrete_owner);
            return node;
          }
        }
        TypeRecordDelete(concrete_owner);
      }
    }
  return NULL;
}

/* Substitute, remap, and fold a cloned identifier.  Returns a replacement
 * node when this identifier is fully handled; NULL means the dispatcher
 * should continue with generic type substitution. */
static ASTNode* CloneIdentifierInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op != AST_OP(identifier)) {
    return NULL;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  RemapIdentifierToInstantiatedClassMember(clone, id, node);
  ASTNode* rewritten = ResolveDependentQualifiedValueName(clone, id, node);
  if (rewritten != NULL) {
    // Resolution used to return before explicit template arguments
    // (`T::template f<U>`) were substituted, so the call stayed a template.
    if (rewritten->op == AST_OP(identifier)) {
      IdentifierASTNode* resolved = (IdentifierASTNode*)rewritten;
      ASTNode* folded = SubstituteIdentifierExplicitTemplateArguments(
          clone, resolved, rewritten);
      if (folded != NULL) {
        return folded;
      }
    } else if (rewritten->op == AST_OP(dot) ||
               rewritten->op == AST_OP(arrow)) {
      ASTNode* right = ((BinaryASTNode*)rewritten)->right;
      if (right != NULL && right->op == AST_OP(structmember)) {
        SubstituteClonedMemberTemplateArguments(clone, right);
      }
    }
    return rewritten;
  }
  BindTemplateTemplateParameterIdentifier(clone, id);
  rewritten = SubstituteIdentifierExplicitTemplateArguments(clone, id, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  // In EnableIf<Trait<K>>() the alias pattern's Cond::value belongs to
  // EnableIf, not to the enclosing class. Only the written arguments above
  // use the caller's parameter indices. Construction expands the alias with
  // those arguments once K has been deduced.
  if (id->template_arguments != NULL && id->symbol != NULL &&
      id->symbol->type == node->type &&
      SymbolExtraOf(id->symbol)->alias_template != NULL) {
    return node;
  }
  rewritten = RemapClonedIdentifierSymbol(clone, id, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  rewritten = MaterializeNonTypeParameterIdentifier(clone, id, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  rewritten = FoldDependentStaticMemberReference(clone, id->symbol, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  rewritten = RebaseDeferredMemberTemplateParameterIdentifier(clone, id, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  rewritten = RemapMemberFunctionOnSubstitutedOwner(clone, id, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  if (id->symbol != NULL && StringEqual(&id->symbol->name, "is_same_v") &&
      id->template_arguments != NULL &&
      !TemplateArgumentVectorContainsTemplateParameter(id->template_arguments)) {
    node->flags &= ~kASTAnalyzed;
    ASTNode* folded = CXXFoldIsSameVExpression(node);
    if (folded != NULL && folded != node) {
      return folded;
    }
  }
  return NULL;
}

/* A named function template that is not being instantiated here (a callee
 * such as `ranges::partition(first, last, ...)`).  Its type mentions *its
 * own* template parameters, which have nothing to do with the enclosing
 * template's, so substituting them positionally against `clone->args` would
 * silently bind the callee's `I` to the caller's `R`.  Point the identifier
 * at the overload-set head and skip generic type substitution; overload
 * resolution will deduce the callee's arguments from the cloned actuals. */
static bool RetargetUnownedFunctionTemplateIdentifier(ASTNode* node) {
  if (node->op != AST_OP(identifier)) {
    return false;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol != NULL && id->symbol->type != NULL &&
      TypeIsFunction(id->symbol->type) &&
      id->symbol->type->info.function.cxx_member_owner == NULL &&
      (id->symbol->flags.is_template ||
       id->symbol->type->info.function.template_origin != NULL)) {
    Symbol* pattern = id->symbol->flags.is_template
                          ? id->symbol
                          : id->symbol->type->info.function.template_origin;
    if (pattern != NULL && pattern->namespace_ != NULL) {
      Symbol* overload_head =
          NamespaceFindSymbol(pattern->namespace_, &pattern->name);
      if (overload_head != NULL && overload_head->flags.is_template &&
          overload_head->type != NULL &&
          TypeIsFunction(overload_head->type)) {
        id->symbol = overload_head;
        ASTNodeSetType(node, overload_head->type);
      }
    }
    return true;
  }
  return false;
}

static String* SpineTemplateParameterName(TypeRecord* type) {
  for (TypeRecord* t = type; t != NULL; t = t->next) {
    if (t->template_parameter_index >= 0) {
      return TypeDependentOf(t)->template_parameter_name;
    }
  }
  return NULL;
}

/* Repair and substitute a cloned cast:
 *  - fix a mismatched template-parameter index inherited from a formal;
 *  - restore a truncated imported reference-cast from the function return
 *    type;
 *  - leave pack-dependent casts (`static_cast<Ts&&>(args)...`) untouched
 *    until per-element expansion;
 *  - otherwise substitute the cast type (resolving a leftover
 *    dependent-member type from the concrete owner's arguments first).
 * Returns true when `node->type` is already authoritative and must not be
 * re-substituted. */
// `(FactoryImpl*)operator new(...)` from a new-expression of a local class:
// each instantiation of the function has its own copy of the class.
static bool TypeSpineNamesFunctionTemplateLocalClass(TypeRecord* type) {
  while (type != NULL && type->declarator != kDeclPrimitive) {
    type = type->next;
  }
  return TypeIsStructOrUnion(type) &&
         StructIsFunctionTemplateLocalClass(type->info.struct_info);
}

static bool CloneCastInTemplateBody(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  bool node_type_substituted = false;
  if (node->op == AST_OP(cast)) {
    CastASTNode* cast = (CastASTNode*)node;
    if (cast->kind == kCastConst &&
        (TypeHasDependentDecltype(cast->cast_type) ||
         TypeSpineHasDeferredAlias(cast->cast_type) ||
         (clone->from_owner != NULL && clone->to_owner != NULL &&
          clone->from_owner != clone->to_owner &&
          TypeChainReferencesEnclosingStruct(cast->cast_type,
                                             clone->from_owner)))) {
      node->flags |= kASTDependentConstCastTarget;
    }
    // `const_cast<key_type*>(addressof(k))` has a concrete target once the
    // enclosing class is instantiated, but `k` is still the member template's
    // own parameter.  Mark the cast so the per-call instantiation rechecks it
    // instead of trusting a fallback operand type.
    if (cast->expr != NULL && ExpressionIsTemplateDependent(cast->expr)) {
      node->flags |= kASTDependentCast;
    }
    bool cast_matches_declared_return =
        clone->from_func != NULL && TypeIsFunction(clone->from_func) &&
        clone->from_func->next != NULL &&
        TypeEqual(cast->cast_type, clone->from_func->next);
    if (cast->kind != kCastBit && cast->expr != NULL &&
        cast->expr->op == AST_OP(identifier) && clone->from_func != NULL) {
      IdentifierASTNode* operand = (IdentifierASTNode*)cast->expr;
      int arg_number =
          operand->symbol != NULL && operand->symbol->flags.is_argument
              ? operand->symbol->value.arg_number : -1;
      if (arg_number >= 0 &&
          (size_t)arg_number <
              clone->from_func->info.function.prototype.length) {
        Symbol* formal =
            clone->from_func->info.function.prototype.value.p[arg_number];
        int formal_index =
            formal != NULL
                ? FirstTemplateParameterIndexInType(formal->type) : -1;
        int cast_index = FirstTemplateParameterIndexInType(cast->cast_type);
        // Only a stale index for the formal's own parameter is repaired;
        // `static_cast<const U*>(p)` with `O* p` names a different one.
        String* formal_name =
            formal != NULL ? SpineTemplateParameterName(formal->type) : NULL;
        String* cast_name = SpineTemplateParameterName(cast->cast_type);
        bool same_parameter =
            formal_name == NULL || cast_name == NULL ||
            strcmp(formal_name->value, cast_name->value) == 0;
        if (!cast_matches_declared_return && formal_index >= 0 &&
            cast_index >= 0 && same_parameter &&
            formal_index != cast_index) {
          TypeRecord* repaired = TypeRecordCloneSpine(cast->cast_type);
          TypeRecordDelete(cast->cast_type);
          cast->cast_type = repaired;
          for (TypeRecord* t = cast->cast_type; t != NULL; t = t->next) {
            if (t->template_parameter_index == cast_index) {
              t->template_parameter_index = formal_index;
            }
          }
        }
      }
    }
    // A dependent reference cast in an imported template can share its
    // referent with the function return type.  If that referent was released
    // before the module graph was archived, the imported cast retains only the
    // reference head.  A return statement still has an authoritative concrete
    // target on the instantiated function type, so restore the cast from it
    // before deciding whether template substitution is needed.
    bool invalid_return_reference =
        TypeIsReference(cast->cast_type) && cast->cast_type->next == NULL &&
        node->parent != NULL && node->parent->op == AST_OP(return) &&
        clone->to_func != NULL && TypeIsFunction(clone->to_func) &&
        TypeIsReference(clone->to_func->next) &&
        clone->to_func->next->next != NULL &&
        clone->to_func->next->declarator == cast->cast_type->declarator;
    bool cast_is_declared_return =
        node->parent != NULL && node->parent->op == AST_OP(return) &&
        cast_matches_declared_return;
    bool authoritative_return_reference =
        clone->to_func != NULL && TypeIsFunction(clone->to_func) &&
        TypeIsReference(clone->to_func->next) &&
        clone->to_func->next->next != NULL &&
        (invalid_return_reference || cast_is_declared_return);
    if (authoritative_return_reference) {
      TypeRecordDelete(cast->cast_type);
      cast->cast_type = TypeRecordCopy(clone->to_func->next);
      TypeRecordIncRef(cast->cast_type);
      ASTNodeSetType(node, cast->cast_type->next);
      node->value_category =
          cast->cast_type->declarator == kDeclRValueReference
              ? kValueCategoryXvalue
              : kValueCategoryLvalue;
      node_type_substituted = true;
    }
    // A cast whose type still names a pack (e.g. `static_cast<Ts&&>(args)...`)
    // must keep the pack-dependent cast type until ExpandClonedCallPackActuals
    // clones the pattern per element.  Substituting the whole pack here would
    // collapse `Ts` to a single element (or leave a broken type) and poison
    // every expanded copy that shares the cast_type pointer.
    int pack_index = -1;
    size_t pack_length = 0;
    bool pack_dependent_cast =
        FindPackExpansionInType(cast->cast_type, clone->args, &pack_index,
                                &pack_length) &&
        ASTNodeWithinPackExpansion(node);
    if (authoritative_return_reference) {
      // The concrete function return type above is authoritative.
    } else if (pack_dependent_cast) {
      // Leave cast_type / node->type pack-dependent for per-element expansion.
      node_type_substituted = true;
    } else if (TypeContainsTemplateParameter(cast->cast_type) ||
               TypeSpineNamesFunctionTemplateLocalClass(cast->cast_type) ||
               (clone->from_owner != NULL && clone->to_owner != NULL &&
                clone->from_owner != clone->to_owner &&
                TypeChainReferencesEnclosingStruct(cast->cast_type,
                                                   clone->from_owner))) {
      node->flags |= kASTDependentCast;
      TypeRecord* cast_pattern = TypeRecordCloneSpine(cast->cast_type);
      TypeRecord* cast_type =
          SubstituteTemplateBodyType(clone, cast_pattern);
      TypeRecordDelete(cast_pattern);
      TypeRecord* independent_cast_type = TypeRecordCloneSpine(cast_type);
      TypeRecordDelete(cast_type);
      cast_type = independent_cast_type;
      // A member-function template can clone its saved constructor
      // initializer after the enclosing class has already been specialized.
      // Any surviving dependent-member type at that point is indexed against
      // the class template, not the member function's own argument vector.
      // Resolve it from the concrete owner's template arguments before
      // rebasing the member-template parameters.
      if (cast_type != NULL && cast_type->declarator == kDeclPrimitive &&
          cast_type->template_parameter_index >= 0 &&
          TypeDependentOf(cast_type)->dependent_member_name != NULL &&
          clone->to_owner != NULL && clone->to_owner->tag_symbol != NULL &&
          clone->to_owner->tag_symbol->type != NULL &&
          clone->to_owner->tag_symbol->type->template_arguments != NULL &&
          (size_t)cast_type->template_parameter_index <
              clone->to_owner->tag_symbol->type->template_arguments->length) {
        TypeRecord* owner_resolved = SubstituteTemplateParameters(
            clone->parser, cast_type,
            clone->to_owner->tag_symbol->type->template_arguments);
        if (owner_resolved != NULL) {
          TypeRecordDelete(cast_type);
          cast_type = owner_resolved;
        }
      }
      RebaseTemplateParameterIndices(cast_type,
                                     clone->rebase_template_parameter_base);
      TypeRecordCalculateSize(cast_type);
      TypeRecordDelete(cast->cast_type);
      cast->cast_type = cast_type;
      TypeRecordIncRef(cast->cast_type);
      if (TypeIsReference(cast_type)) {
        ASTNodeSetType(node, cast_type->next);
        node->value_category =
            cast_type->declarator == kDeclRValueReference
                ? kValueCategoryXvalue
                : kValueCategoryLvalue;
      } else {
        ASTNodeSetType(node, cast_type);
      }
      /* The cast block produced the authoritative result type and kept it in
       * sync with cast->cast_type. Re-substituting node->type below would both
       * be redundant and desync node->type from cast->cast_type (yielding a
       * separate, dangling pointee after later type-record churn). */
      node_type_substituted = true;
    }
  }
  return node_type_substituted;
}

/* A dependent `new T` allocation: fill in the concrete size operand, mark
 * placement-new when the allocator takes `void*`, and wrap a class-type
 * allocation in a default-constructor call when the original new-expression
 * had no initializer. */
static ASTNode* RewriteDependentNewAllocation(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  if (node->op == AST_OP(cast) &&
      (node->flags & kASTDependentNewAllocation) != 0) {
    CastASTNode* cast = (CastASTNode*)node;
    TypeRecord* allocated_type =
        TypeIsPointer(cast->cast_type) ? cast->cast_type->next : NULL;
    if (allocated_type != NULL &&
        !TypeContainsTemplateParameter(allocated_type) &&
        cast->expr != NULL && cast->expr->op == AST_OP(call)) {
      VectorASTNode* allocation = (VectorASTNode*)cast->expr;
      if (allocation->children != NULL && allocation->children->length > 0) {
        ASTNode* old_size = allocation->children->value.p[0];
        // Only scalar new has a single sizeof operand. Array new keeps its
        // count * sizeof(element), whether or not a cookie is added.
        if (old_size != NULL && (node->flags & kASTCXXArrayNew) == 0) {
          TypeRecordCalculateSize(allocated_type);
          ASTNode* concrete_size = NewSizeofASTNodeWithKnownSize(
              allocated_type->size, old_size->location);
          ASTNodeReplaceChild((ASTNode*)allocation, old_size->child_id,
                              concrete_size, true);
          allocation->base.flags &= ~kASTAnalyzed;
        }
      }
      if (allocation->children != NULL &&
          allocation->children->length == 2 &&
          allocation->left != NULL &&
          allocation->left->op == AST_OP(identifier)) {
        Symbol* allocation_symbol =
            ((IdentifierASTNode*)allocation->left)->symbol;
        TypeRecord* allocation_type =
            allocation_symbol != NULL ? allocation_symbol->type : NULL;
        Symbol* placement_formal =
            allocation_type != NULL && TypeIsFunction(allocation_type) &&
                    allocation_type->info.function.prototype.length >= 2
                ? allocation_type->info.function.prototype.value.p[1] : NULL;
        TypeRecord* placement_type =
            placement_formal != NULL ? placement_formal->type : NULL;
        if (placement_type != NULL && TypeIsPointer(placement_type) &&
            placement_type->next != NULL &&
            TypeIsVoid(placement_type->next)) {
          node->flags |= kASTCXXPlacementNew;
        }
      }
      // The parser may have selected the primary template's operator new.
      // Placement overloads need the concrete owner just as ordinary new does.
      if (!cast->global_scope_new && allocation->children != NULL &&
          allocation->children->length != 0 && allocation->left != NULL &&
          allocation->left->op == AST_OP(identifier)) {
        IdentifierASTNode* callee = (IdentifierASTNode*)allocation->left;
        Symbol* selected = GetCXXOperatorNewForType(
            allocated_type, (node->flags & kASTCXXArrayNew) != 0,
            allocation->children->length, node->location, false,
            (node->flags & kASTCXXPlacementNew) != 0);
        if (selected != NULL && selected != callee->symbol) {
          callee->symbol = selected;
          callee->base.flags &= ~kASTAnalyzed;
          ASTNodeClearType(&callee->base);
          allocation->base.flags &= ~kASTAnalyzed;
        }
      }
      node->flags &= ~kASTDependentNewAllocation;
      bool already_has_deferred_initializer =
          node->parent != NULL && node->parent->op == AST_OP(assign);
      if (!already_has_deferred_initializer &&
          (node->flags & kASTCXXArrayNew) == 0 &&
          TypeIsStructOrUnion(allocated_type) &&
          CXXRecordHasDefaultConstructorMember(allocated_type)) {
        TypeRecord* pointer_type = TypeRecordCopy(node->type);
        Symbol* temp = SyntaxNewTemporary(clone->parser->syntax, pointer_type);
        temp->flags.address_taken = true;
        ASTNode* temp_lhs = NewIdentifierASTNode(temp, node->location);
        temp_lhs->flags |= kASTNeedAddress;
        ASTNode* assign =
            NewBinaryASTNode(AST_OP(assign), pointer_type, node->location,
                             temp_lhs, node);
        ASTNode* receiver = NewUnaryASTNode(
            AST_OP(contents), allocated_type, node->location,
            NewIdentifierASTNode(temp, node->location));
        ASTNode* init = NewClonedDependentConstructorCall(
            allocated_type, receiver, NewVector(), node->location);
        Vector* statements = NewVector();
        VectorAppend(statements,
                     NewVariableDeclarationASTNode(temp, NULL, node->location));
        VectorAppend(statements,
                     NewExpressionStatementASTNode(assign, node->location));
        ASTNode* init_statement =
            NewExpressionStatementASTNode(init, node->location);
        if (CompilerExceptionsEnabled() &&
            (node->flags & kASTCXXPlacementNew) == 0) {
          // Free the storage if the constructor throws, with the
          // deallocation function matching the allocation function.
          Vector* init_statements = NewVector();
          VectorAppend(init_statements,
                       NewCXXNewDeallocationCleanup(temp, allocated_type,
                                                    cast->global_scope_new,
                                                    node->location));
          VectorAppend(init_statements, init_statement);
          init_statement =
              NewCompoundStatementASTNode(init_statements, node->location);
        }
        VectorAppend(statements, init_statement);
        VectorAppend(
            statements,
            NewExpressionStatementASTNode(
                NewIdentifierASTNode(temp, node->location), node->location));
        return NewUnaryASTNode(
            AST_OP(stmt_expr), pointer_type, node->location,
            NewCompoundStatementASTNode(statements, node->location));
      }
    }
  }
  return NULL;
}

static bool ExpressionContainsUndeducedAuto(ASTNode* node);
static bool CallActualsContainUndeducedAuto(VectorASTNode* call);

/* After pack-expanding a cloned call's actuals, either re-analyze the call
 * now or mark a member-access call dependent so the post-clone pass (which
 * runs after declaration types are substituted) can resolve it. */
static ASTNode* ReanalyzeExpandedClonedCall(
    TemplateFunctionBodyClone* clone, ASTNode* node) {
  ASTNodeVisit(node, ReplaceSingleElementPackIdentifierVisitor, 0, clone);
  node->flags &= ~(kASTDependentFunctorCall | kASTAnalyzed);
  ASTNodeClearType(node);
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left != NULL) {
    call->left->flags &= ~kASTAnalyzed;
  }
  /* This clone callback runs bottom-up, so an enclosing declaration's symbol
   * type may not yet be substituted to its instantiated class. Re-analyzing a
   * member-access call here (e.g. a constructor call whose receiver is the
   * declared object) would resolve overloads against the not-yet-instantiated
   * generic class. Defer such calls to the post-clone reanalysis passes, which
   * run after all declaration types have been substituted. */
  bool is_member_access_call =
      call->left != NULL && (call->left->op == AST_OP(dot) ||
                             call->left->op == AST_OP(arrow));
  if (is_member_access_call) {
    BinaryASTNode* access = (BinaryASTNode*)call->left;
    TypeRecord* receiver_type =
        access->left != NULL ? access->left->type : NULL;
    if (receiver_type != NULL && TypeIsPointer(receiver_type)) {
      receiver_type = receiver_type->next;
    }
    /* A pack-expanded base mem-initializer is cloned after the enclosing
     * class is already instantiated, so the receiver is a concrete base
     * subobject.  Analyze it now: deferring leaves the call bound to
     * Storage() and later re-analysis reports "need 1, got N". */
    if (receiver_type != NULL && TypeIsStructOrUnion(receiver_type) &&
        receiver_type->info.struct_info != NULL &&
        !receiver_type->info.struct_info->is_template) {
      RewriteDeferredConstructorMemberName(call);
      node->parent = NULL;
      ASTNode* analyzed = AnalyzeExpression(node);
      return analyzed != NULL ? analyzed : node;
    }
    node->flags |= kASTDependentFunctorCall;
    return node;
  }
  // This callback runs before ASTNodeClone installs the cloned parent.
  // ASTNodeBaseCopy therefore still leaves `node->parent` pointing into the
  // source template. AnalyzeExpression may replace the call in its parent;
  // detach it first so expanding one specialization cannot mutate the
  // template body used by later specializations.
  // A constructor argument can mention a range-for variable that is still
  // `auto` (`string_view((base + item.text_end) - end)`).  Resolving it now
  // type-checks that member as auto.  Retry after deduction.
  if (CallActualsContainUndeducedAuto((VectorASTNode*)node) ||
      (call->left != NULL && ExpressionContainsUndeducedAuto(call->left))) {
    node->flags |= kASTDependentFunctorCall;
    return node;
  }
  node->parent = NULL;
  return AnalyzeExpression(node);
}

/* Rebind a cloned call onto this specialization: force re-resolution of a
 * member-template / auto-return call, retarget a nested-class constructor
 * whose symbol still names the primary template, then instantiate any
 * function-template callee. */
static ASTNode* RebindAndInstantiateClonedCall(
    TemplateFunctionBodyClone* clone, ASTNode* node,
    bool expanded_call_actuals) {
  Vector nested_constructor_overload_snapshots;
  bool nested_constructor_rebound = false;
  if (node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->left != NULL &&
        (call->left->op == AST_OP(dot) ||
         call->left->op == AST_OP(arrow))) {
      BinaryASTNode* access = (BinaryASTNode*)call->left;
      if (access->right != NULL &&
          access->right->op == AST_OP(structmember)) {
        StructMember* member =
            ((StructMemberASTNode*)access->right)->member;
        if (member != NULL && member->symbol != NULL &&
            member->symbol->type != NULL &&
            TypeIsFunction(member->symbol->type) &&
            (member->symbol->flags.is_template ||
             TypeFunctionReturnContainsAuto(member->symbol->type))) {
          // A dependent pass may have resolved this member-template call
          // against placeholder arguments and marked the whole expression
          // analyzed.  Its cloned actuals are concrete now, so force normal
          // member overload resolution and return-type deduction to run again.
          node->flags &= ~kASTAnalyzed;
          call->left->flags &= ~kASTAnalyzed;
          access->right->flags &= ~kASTAnalyzed;
          ASTNodeClearType(node);
        }
      } else if (access->right != NULL &&
                 access->right->op == AST_OP(string)) {
        // The pattern could not resolve this member call while an argument or
        // receiver was dependent (for example `map.insert({key, value})`).
        // The child member access was cleared during cloning; clear the call
        // as well so ordinary overload resolution runs for the specialization.
        node->flags &= ~kASTAnalyzed;
        call->left->flags &= ~kASTAnalyzed;
        ASTNodeClearType(node);
      }
    }
    RebindClonedLoweredDependentMemberCall(call);
    if (call->left != NULL && call->left->op == AST_OP(identifier)) {
      IdentifierASTNode* callee = (IdentifierASTNode*)call->left;
      if (RetargetClonedNestedClassCallee(clone, callee)) {
        node->flags &= ~kASTAnalyzed;
        call->left->flags &= ~kASTAnalyzed;
        ASTNodeClearType(node);
      }
      TypeRecord* callee_type =
          callee->symbol != NULL ? callee->symbol->type : NULL;
      Struct* constructor_owner =
          callee_type != NULL && TypeIsFunction(callee_type) &&
                  callee_type->info.function.is_constructor
              ? callee_type->info.function.cxx_member_owner
              : NULL;
      if (ClonedNestedConstructorEnclosingTarget(clone, constructor_owner) !=
          NULL) {
        // A nested class can be non-dependent in layout while still belonging
        // to an enclosing class-template specialization. Its parsed
        // constructor symbol names the primary nested class. The cloned
        // temporary receiver has already been substituted, so rebind through
        // that concrete receiver before member-template deduction.
        RetargetClonedNestedConstructorReceiver(
            clone, call, constructor_owner);
        VectorInit(&nested_constructor_overload_snapshots);
        RebindClonedConstructorCall(
            call, &nested_constructor_overload_snapshots);
        nested_constructor_rebound = true;
        node->flags &= ~kASTAnalyzed;
        call->left->flags &= ~kASTAnalyzed;
        ASTNodeClearType(node);
      }
    }
  }
  InstantiateClonedFunctionTemplateCall(clone, node);
  if (nested_constructor_rebound) {
    RestoreSymbolOverloadLinks(&nested_constructor_overload_snapshots);
  }
  if (expanded_call_actuals && node->op == AST_OP(call)) {
    return ReanalyzeExpandedClonedCall(clone, node);
  }
  return NULL;
}

/* Per-node callback for ASTNodeClone of a template function body.
 * Children have already been cloned.  Substitute this node's types, remap
 * symbols onto the instantiation, expand packs, and fold now-concrete
 * constants.  Returning a different node replaces the clone. */
ASTNode* CloneTemplateFunctionBodyNode(ASTNode* node, void* data) {
  TemplateFunctionBodyClone* clone = data;
  ASTNode* rewritten = CloneStructuredBindingInTemplateBody(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  rewritten = CloneExpansionForInTemplateBody(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  rewritten = FoldClonedPackIndex(clone, node);
  if (rewritten != node) {
    return rewritten;
  }
  ClonePtrScaleInTemplateBody(clone, node);
  rewritten = CloneRequiresExprInTemplateBody(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  ExpandBuiltinTypeTraitPackArgs(clone, node);
  RemapClonedStructMember(clone, node);
  SubstituteClonedMemberTemplateArguments(clone, node);
  RespellClonedConversionMemberName(clone, node);
  RebindClonedConcreteMemberAccess(clone, node);
  ClearDependentUnresolvedMemberAccess(node);
  rewritten = CloneSizeofAlignofInTemplateBody(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  CloneTypeidInTemplateBody(clone, node);
  CloneReflectInTemplateBody(clone, node);
  bool was_member_ptr = node->op == AST_OP(member_ptr);
  node = RewriteClonedDependentMemberAddress(node);
  if (node->op == AST_OP(member_ptr)) {
    if (was_member_ptr && node->type != NULL) {
      Struct* old_class = TypeMemberPointerClass(node->type);
      TypeRecord* type = SubstituteTemplateBodyType(clone, node->type);
      RebaseTemplateParameterIndices(type, clone->rebase_template_parameter_base);
      ASTNodeSetType(node, type);
      Struct* new_class = TypeMemberPointerClass(type);
      UnaryASTNode* unary = (UnaryASTNode*)node;
      if (new_class != NULL && new_class != old_class &&
          unary->sub != NULL && unary->sub->op == AST_OP(structmember)) {
        StructMemberASTNode* member_node = (StructMemberASTNode*)unary->sub;
        if (member_node->member != NULL &&
            member_node->member->symbol != NULL) {
          String* member_name = &member_node->member->symbol->name;
          StructMember* resolved =
              member_node->member->is_member_function
                  ? CorrespondingMemberOverload(
                        old_class != NULL
                            ? FindStructMember(old_class, member_name)
                            : NULL,
                        member_node->member->symbol,
                        FindStructMember(new_class, member_name))
                  : FindStructMember(new_class, member_name);
          if (resolved != NULL && resolved->symbol != NULL) {
            member_node->member = resolved;
            member_node->access = resolved->access;
            member_node->byte_offset = resolved->byte_offset;
            ASTNodeSetType(unary->sub, resolved->symbol->type);
            if (resolved->is_member_function) {
              resolved->symbol->flags.address_taken = true;
              TypeEnsureTemplateMemberFunctionDefinition(
                  clone->parser->syntax, resolved->symbol);
            }
          }
        }
      }
    }
    return node;
  }
  if ((node->flags & kASTFoldExpression) != 0) {
    return ExpandClonedFoldExpression(clone, node);
  }
  rewritten = RewriteClonedDependentDelete(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  RewriteInjectedClassNameFunctionalCast(clone, node);
  rewritten = CloneIdentifierInTemplateBody(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  bool node_type_substituted = RetargetUnownedFunctionTemplateIdentifier(node);
  if (CloneCastInTemplateBody(clone, node)) {
    node_type_substituted = true;
  }
  // The call's type is taken from its callee below.  A function template
  // callee left its result in terms of its own parameters
  // (`back_insert_iterator<Container>` from `back_inserter(v)`); substituting
  // that against this clone's arguments would instantiate the wrong class.
  if (node->op == AST_OP(call) && ((VectorASTNode*)node)->left != NULL) {
    TypeRecord* callee = ((VectorASTNode*)node)->left->type;
    if (TypeIsPointer(callee)) {
      callee = callee->next;
    }
    if (TypeIsFunction(callee) && callee->next != NULL) {
      node_type_substituted = true;
    }
  }
  if (node->type != NULL && !node_type_substituted) {
    TypeRecord* type = SubstituteTemplateBodyType(clone, node->type);
    RebaseTemplateParameterIndices(type, clone->rebase_template_parameter_base);
    ASTNodeSetType(node, type);
  }
  rewritten = RewriteDependentNewAllocation(clone, node);
  if (rewritten != NULL) {
    return rewritten;
  }
  if (node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->left != NULL && call->left->type != NULL) {
      SetClonedCallReturnType(call, call->left->type);
    }
  }
  rewritten = RewriteClonedDependentNewInitializer(clone, node);
  if (rewritten != node) {
    /* A dependent `new T(args)` initializer is rewritten into a constructor
     * call here.  When the initializer is a pack expansion, e.g.
     * `new T(std::forward<Args>(args)...)`, the freshly built call still holds
     * the unexpanded pack argument.  Route it through the ordinary call
     * pack-expansion + instantiation path rather than returning immediately. */
    if (rewritten->op == AST_OP(call) &&
        CallActualsStillContainPackExpansion(rewritten)) {
      node = rewritten;
    } else {
      return rewritten;
    }
  }
  ExpandClonedScalarMemberInitPack(clone, node);
  bool expanded_call_actuals = ExpandClonedCallPackActuals(clone, node);
  rewritten = RebindAndInstantiateClonedCall(clone, node, expanded_call_actuals);
  if (rewritten != NULL) {
    return rewritten;
  }
  // A dependent qualified static call is bound to the overload head before
  // the arguments are concrete (`H::combine(...)` hits the member template,
  // not `combine(H)`).  Re-resolve it in the post-clone pass.
  if (node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->left != NULL && call->left->op == AST_OP(identifier)) {
      IdentifierASTNode* id = (IdentifierASTNode*)call->left;
      if (id->symbol != NULL && id->symbol->flags.is_template &&
          id->symbol->type != NULL && TypeIsFunction(id->symbol->type) &&
          id->symbol->type->info.function.cxx_member_owner != NULL &&
          id->symbol->overload_next == NULL) {
        StructMember* head = FindStructMember(
            id->symbol->type->info.function.cxx_member_owner, &id->symbol->name);
        if (head != NULL && head->overload_next != NULL) {
          node->flags |= kASTDependentFunctorCall;
          node->flags &= ~kASTAnalyzed;
        }
      }
    }
  }
  ExpandClonedBracedInitializerPackElements(clone, node);
  CloneTemplateLocalDeclarationSymbol(clone, node);
  RewriteClonedConstructorMemberCall(clone, node);
  return node;
}

/* A deferred member-access constructor call may still name the generic class
 * template's constructor (e.g. "Foo") even though its receiver is now the
 * instantiated class ("Foo<int>"), whose constructor member is named after the
 * instantiated tag. Rewrite the member-name string to the instantiated
 * constructor name so the member lookup succeeds during re-analysis. */
static void RewriteDeferredConstructorMemberName(VectorASTNode* call) {
  if (call->left == NULL ||
      (call->left->op != AST_OP(dot) && call->left->op != AST_OP(arrow))) {
    return;
  }
  BinaryASTNode* member_access = (BinaryASTNode*)call->left;
  if (member_access->left == NULL || member_access->right == NULL ||
      member_access->right->op != AST_OP(string)) {
    return;
  }
  TypeRecord* receiver_type = member_access->left->type;
  if (receiver_type != NULL && TypeIsStructOrUnionPointer(receiver_type)) {
    receiver_type = receiver_type->next;
  }
  const char* constructor_name = CXXConstructorNameForRecord(receiver_type);
  if (constructor_name == NULL || receiver_type->info.struct_info == NULL) {
    return;
  }
  ConstantASTNode* member_name = (ConstantASTNode*)member_access->right;
  if (member_name->value.string == NULL ||
      StringEqual(member_name->value.string, constructor_name)) {
    return;
  }
  if (FindStructMember(receiver_type->info.struct_info,
                       member_name->value.string) != NULL) {
    return;
  }
  if ((call->base.flags & kASTCXXMemberInitializer) != 0) {
    StringSet(member_name->value.string, constructor_name);
    return;
  }
  const char* source_name = member_name->value.string->value;
  const char* origin_name =
      receiver_type->template_origin != NULL
          ? receiver_type->template_origin->name.value
          : NULL;
  size_t origin_length = origin_name != NULL ? strlen(origin_name) : 0;
  if (origin_name == NULL || strncmp(source_name, origin_name, origin_length) != 0 ||
      (source_name[origin_length] != '\0' &&
       source_name[origin_length] != '<' &&
       source_name[origin_length] != '#')) {
    return;
  }
  StringSet(member_name->value.string, constructor_name);
}

static bool UndeducedAutoVisitor(ASTNode* node, void* data, int child_id,
                                 VisitorMode mode) {
  bool* found = data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL || found == NULL || *found) {
    return data == NULL || !*(bool*)data;
  }
  if (node->op == AST_OP(structmember)) {
    return data == NULL || !*(bool*)data;
  }
  bool unspecialized_function =
      node->type != NULL && TypeIsFunction(node->type) &&
      node->op == AST_OP(identifier) &&
      ((IdentifierASTNode*)node)->symbol != NULL &&
      ((IdentifierASTNode*)node)->symbol->flags.is_template;
  if (!unspecialized_function && node->type != NULL &&
      TypeContainsAuto(node->type)) {
    *found = true;
    return data == NULL || !*(bool*)data;
  }
  if (node->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
    if (symbol != NULL && !symbol->flags.is_template && symbol->type != NULL &&
        TypeContainsAuto(symbol->type)) {
      *found = true;
    }
  }
  return data == NULL || !*(bool*)data;
}

static bool ExpressionContainsUndeducedAuto(ASTNode* node) {
  bool found = false;
  ASTNodeVisit(node, UndeducedAutoVisitor, 0, &found);
  return found;
}

static bool CallActualsContainUndeducedAuto(VectorASTNode* call) {
  if (call == NULL || call->children == NULL) {
    return false;
  }
  for (size_t i = 0; i < call->children->length; i++) {
    if (ExpressionContainsUndeducedAuto(call->children->value.p[i])) {
      return true;
    }
  }
  return false;
}

static ASTNode* ReanalyzeClonedDependentFunctorCall(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  if ((node->flags & kASTDependentFunctorCall) == 0 ||
      node->op != AST_OP(call)) {
    return node;
  }
  // Keep a construction/call deferred while any pack expansion survives beneath
  // it: a nested member-template pack (e.g. the `args...` of
  // `value_type(key, mapped_type(static_cast<Args&&>(args)...))`) is still
  // unbound during the enclosing class instantiation, so resolving the outer
  // construction now mis-selects an overload against the (empty-expanded) pack.
  // The per-call instantiation, which binds the member's own pack, re-runs this
  // pass with the pack expanded and resolves it correctly.
  if (ASTNodeSubtreeContainsPackExpansion(node)) {
    return node;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  // `NumBits<URBG>()` inside a member function template is cloned while only
  // the enclosing class arguments exist.  The explicit argument is still that
  // member parameter.  Resolving the call now decays the placeholder to int
  // and instantiates `NumBits<int>`.
  if (call->left != NULL && call->left->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)call->left;
    if (TemplateArgumentVectorContainsTemplateParameter(
            id->template_arguments)) {
      return node;
    }
    if ((call->left->flags & kASTDependentQualifiedName) != 0 &&
        id->symbol != NULL && id->symbol->type != NULL &&
        TypeDependentOf(id->symbol->type)->dependent_member_name != NULL &&
        TypeContainsTemplateParameter(id->symbol->type)) {
      return node;
    }
  } else if (call->left != NULL &&
             (call->left->op == AST_OP(dot) ||
              call->left->op == AST_OP(arrow))) {
    ASTNode* right = ((BinaryASTNode*)call->left)->right;
    if (right != NULL && right->op == AST_OP(structmember) &&
        TemplateArgumentVectorContainsTemplateParameter(
            ((StructMemberASTNode*)right)->template_arguments)) {
      return node;
    }
  }
  // `auto* rep = ...; Buf(rep)` is cloned before `rep` is deduced.  Resolving
  // the constructor now diagnoses a conversion from `auto*` and sticks.  Leave
  // the call until DeduceClonedAutoLocalVisitor has replaced the placeholder.
  if (CallActualsContainUndeducedAuto(call) ||
      (call->left != NULL && ExpressionContainsUndeducedAuto(call->left))) {
    return node;
  }
  if (call->children != NULL) {
    for (size_t i = 0; i < call->children->length; i++) {
      ASTNode* actual = call->children->value.p[i];
      // `T(args)` is lowered to `(T::T(&tmp, args), tmp)`.  The constructor
      // call is the comma's left child, not a direct argument of the
      // enclosing call, so it has to be resolved before overload resolution
      // sees the temporary.
      if (actual != NULL && actual->op == AST_OP(comma)) {
        BinaryASTNode* comma = (BinaryASTNode*)actual;
        if (comma->left != NULL && comma->left->op == AST_OP(call) &&
            (comma->left->flags & kASTDependentFunctorCall) != 0) {
          int left_child_id = comma->left->child_id;
          ASTNodeTransformAction child_action = kASTTransformContinue;
          ASTNode* analyzed_left = ReanalyzeClonedDependentFunctorCall(
              comma->left, data, &child_action);
          if (analyzed_left != NULL) {
            comma->left = analyzed_left;
            analyzed_left->parent = actual;
            analyzed_left->child_id = left_child_id;
          }
        }
        if ((actual->type == NULL || TypeIsUnknown(actual->type)) &&
            comma->right != NULL && comma->right->type != NULL &&
            !TypeIsUnknown(comma->right->type) &&
            !TypeContainsTemplateParameter(comma->right->type)) {
          ASTNodeSetType(actual, comma->right->type);
        }
      }
      if (actual != NULL && actual->op == AST_OP(call) &&
          (actual->flags & kASTDependentFunctorCall) != 0) {
        int actual_child_id = actual->child_id;
        ASTNodeTransformAction child_action = kASTTransformContinue;
        ASTNode* analyzed_actual = ReanalyzeClonedDependentFunctorCall(
            actual, data, &child_action);
        VectorSet(call->children, i, analyzed_actual);
        if (analyzed_actual != NULL) {
          analyzed_actual->parent = node;
          analyzed_actual->child_id = actual_child_id;
        }
      }
    }
  }
  /* The cloned body may still reference the generic template's constructor
   * symbol. Rebind it to the instantiated class's constructor (derived from
   * the receiver) before re-analysis, while the receiver type is still intact.
   */
  RewriteDeferredConstructorMemberName(call);
  Vector overload_snapshots;
  VectorInit(&overload_snapshots);
  RebindClonedConstructorCall(call, &overload_snapshots);
  node->flags &= ~(kASTDependentFunctorCall | kASTAnalyzed);
  ASTNodeClearType(node);
  if (call->left != NULL) {
    call->left->flags &= ~kASTAnalyzed;
    if ((call->left->op == AST_OP(dot) ||
         call->left->op == AST_OP(arrow)) &&
        ((BinaryASTNode*)call->left)->right != NULL &&
        ((BinaryASTNode*)call->left)->right->op == AST_OP(string)) {
      ASTNodeClearType(call->left);
    }
  }
  if (call->children != NULL) {
    for (size_t i = 0; i < call->children->length; i++) {
      ASTNode* actual = call->children->value.p[i];
      if (actual != NULL) {
        if (actual->op == AST_OP(inline_call) &&
            actual->value_category != kValueCategoryPrvalue) {
          continue;
        }
        // A folded literal already carries its type (an unscoped enumerator is
        // the enumeration, not a plain int).  Re-analysis of a number node
        // does not recover that type: a missing type is filled in as int,
        // so compare_exchange_strong rejects memory_order_acq_rel.
        if (actual->op == AST_OP(number) || actual->op == AST_OP(charconst) ||
            actual->op == AST_OP(charwide) || actual->op == AST_OP(fnumber) ||
            actual->op == AST_OP(string) || actual->op == AST_OP(string_wide)) {
          continue;
        }
        actual->flags &= ~kASTAnalyzed;
        ASTNodeClearType(actual);
      }
    }
  }
  ASTNode* parent = node->parent;
  int child_id = node->child_id;
  *action = kASTTransformSkipChildren;
  node->parent = NULL;
  ASTNode* analyzed = AnalyzeExpression(node);
  if (analyzed != NULL) {
    analyzed->parent = parent;
    analyzed->child_id = child_id;
  }
  RestoreSymbolOverloadLinks(&overload_snapshots);
  if (parent != NULL && parent->op == AST_OP(call)) {
    parent->flags |= kASTDependentFunctorCall;
    parent->flags &= ~kASTAnalyzed;
  }
  return analyzed;
}

// Constructor preambles can acquire a fresh concrete member-call subtree while
// a formerly dependent functional construction is being re-analyzed.  Such a
// call was not present when the surrounding statement was first analyzed, so
// resolve and lower it explicitly before handing the statement to codegen.
static ASTNode* ReanalyzeClonedConcreteMemberCall(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  if (node == NULL || node->op != AST_OP(call)) {
    return node;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL ||
      (call->left->op != AST_OP(dot) &&
       call->left->op != AST_OP(arrow))) {
    return node;
  }
  BinaryASTNode* access = (BinaryASTNode*)call->left;
  if (access->right == NULL || access->right->op != AST_OP(structmember) ||
      access->left == NULL || access->left->type == NULL ||
      TypeContainsTemplateParameter(access->left->type) ||
      ASTNodeSubtreeContainsPackExpansion(node)) {
    return node;
  }
  StructMember* member = ((StructMemberASTNode*)access->right)->member;
  if (member == NULL || member->symbol == NULL ||
      member->symbol->type == NULL ||
      !TypeIsFunction(member->symbol->type) ||
      !member->symbol->type->info.function.is_constructor) {
    return node;
  }
  ASTNode* receiver = ASTNodeMove(access->left);
  ASTNode* old_callee = call->left;
  call->left = NewIdentifierASTNode(member->symbol, old_callee->location);
  call->left->parent = (ASTNode*)call;
  call->left->child_id = 0;
  ASTNodeDelete(old_callee);
  VectorInsertBefore(call->children, 0, receiver);
  for (size_t i = 0; i < call->children->length; i++) {
    ASTNode* child = call->children->value.p[i];
    child->parent = (ASTNode*)call;
    child->child_id = i;
  }

  ASTNode* parent = node->parent;
  int child_id = node->child_id;
  Vector overload_snapshots;
  VectorInit(&overload_snapshots);
  RebindClonedConstructorCall(call, &overload_snapshots);
  ASTNodeVisit(node, ClearAnalyzedFlagVisitor, 0, NULL);
  node->flags &= ~kASTDependentFunctorCall;
  node->parent = NULL;
  ASTNode* analyzed = AnalyzeExpression(node);
  RestoreSymbolOverloadLinks(&overload_snapshots);
  if (analyzed != NULL) {
    analyzed->parent = parent;
    analyzed->child_id = child_id;
  }
  *action = kASTTransformSkipChildren;
  return analyzed;
}

/* Saved overload-link state for one symbol so it can be restored after a
 * temporary rewiring (see SaveAndLinkStructMemberOverloadSymbols). */
typedef struct {
  Symbol* symbol;
  Symbol* overload_next;
  bool is_overloaded;
} SymbolOverloadLinkSnapshot;

/* Temporarily rebuild the symbol-level overload chain from a struct member's
 * overload list (member overloads link via StructMember, but overload
 * resolution walks Symbol->overload_next). Each touched symbol's prior link is
 * snapshotted into `snapshots` for later restoration. */
static void SaveAndLinkStructMemberOverloadSymbols(StructMember* first,
                                                   Vector* snapshots) {
  bool overloaded = first != NULL && first->overload_next != NULL;
  for (StructMember* member = first; member != NULL;
       member = member->overload_next) {
    if (member->symbol == NULL) {
      continue;
    }
    SymbolOverloadLinkSnapshot* snapshot = malloc(sizeof(*snapshot));
    snapshot->symbol = member->symbol;
    snapshot->overload_next = member->symbol->overload_next;
    snapshot->is_overloaded = member->symbol->flags.is_overloaded;
    VectorAppend(snapshots, snapshot);
    member->symbol->flags.is_overloaded = overloaded;
    StructMember* next = member->overload_next;
    while (next != NULL && next->symbol == NULL) {
      next = next->overload_next;
    }
    member->symbol->overload_next = next != NULL ? next->symbol : NULL;
  }
}

/* Restore the symbol overload links saved by SaveAndLinkStructMemberOverloadSymbols
 * and free the snapshot vector's contents. */
static void RestoreSymbolOverloadLinks(Vector* snapshots) {
  if (snapshots == NULL) {
    return;
  }
  for (size_t i = 0; i < snapshots->length; i++) {
    SymbolOverloadLinkSnapshot* snapshot = snapshots->value.p[i];
    if (snapshot == NULL || snapshot->symbol == NULL) {
      continue;
    }
    snapshot->symbol->overload_next = snapshot->overload_next;
    snapshot->symbol->flags.is_overloaded = snapshot->is_overloaded;
  }
  VectorDestructWithContents(snapshots, free, /*free_element=*/false);
}

/* True if `actual` initializes the already-selected constructor's `formal`
 * as is.  An actual of type U binds a U& or U&& formal directly (a
 * forwarding constructor template deduced for an lvalue `int`).  References
 * to the constructor's own class are excluded so a same-class copy still
 * recovers the copy or move constructor. */
static bool ClonedConstructorActualMatchesFormal(ASTNode* actual,
                                                 TypeRecord* formal_type,
                                                 Struct* ctor_owner) {
  if (TypeAssignmentCompatible(actual->type, formal_type)) {
    return true;
  }
  if (!TypeIsReference(formal_type) || formal_type->next == NULL) {
    return false;
  }
  TypeRecord* referenced = formal_type->next;
  if (TypeIsStructOrUnion(referenced) &&
      referenced->info.struct_info == ctor_owner) {
    return false;
  }
  return TypeEqualIgnoringTopLevelQualifierMask(actual->type, referenced,
                                                kQualConst | kQualVolatile);
}

static bool TemplateArgumentsNameLocalClass(Vector* args, int depth);

static bool TypeNamesLocalClass(TypeRecord* type, int depth) {
  for (TypeRecord* t = type; t != NULL && depth < 16; t = t->next) {
    if (TypeIsStructOrUnion(t) && t->info.struct_info != NULL &&
        t->info.struct_info->access_enclosing_function != NULL) {
      return true;
    }
    if (TemplateArgumentsNameLocalClass(t->template_arguments, depth + 1)) {
      return true;
    }
  }
  return false;
}

static bool TemplateArgumentsNameLocalClass(Vector* args, int depth) {
  for (size_t i = 0; args != NULL && i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if (arg->kind == kTemplateParameterType &&
        TypeNamesLocalClass(arg->type, depth)) {
      return true;
    }
    if (TemplateArgumentsNameLocalClass(arg->pack_arguments, depth + 1)) {
      return true;
    }
  }
  return false;
}

/* `W<decltype(l)>{l}` for a closure `l` in a generic lambda resolves, when the
 * pattern is parsed, to the constructor of `W<closure>`.  The instantiation
 * rebuilds the closure, so its receiver is a `W` over the rebuilt closure and
 * the constructor has to be found again there. */
static bool ConstructorOwnerNamesStaleLocalClass(Struct* current_owner,
                                                 Struct* receiver_owner) {
  TypeRecord* current = current_owner != NULL && current_owner->tag_symbol
                            ? current_owner->tag_symbol->type
                            : NULL;
  TypeRecord* receiver = receiver_owner != NULL && receiver_owner->tag_symbol
                             ? receiver_owner->tag_symbol->type
                             : NULL;
  return current != NULL && receiver != NULL &&
         current->template_origin != NULL &&
         current->template_origin == receiver->template_origin &&
         TemplateArgumentsNameLocalClass(current->template_arguments, 0);
}

/* The constructor `ctor` of `pattern`, counted among its same-named members in
 * declaration order (overload chains included), is declared at the same
 * position in `specialization`, which was instantiated from that pattern.
 * NULL when `ctor` is not found there or the counterpart does not have the
 * same shape. */
static Symbol* CorrespondingConstructorOverload(Struct* pattern, Symbol* ctor,
                                                Struct* specialization) {
  if (ctor->flags.is_template ||
      ctor->type->info.function.template_origin != NULL) {
    return NULL;
  }
  size_t position = 0;
  bool found = false;
  for (size_t i = 0; i < pattern->members.length && !found; i++) {
    for (StructMember* member = pattern->members.value.p[i]; member != NULL;
         member = member->overload_next) {
      if (member->symbol == NULL ||
          !StringEqual(&member->symbol->name, ctor->name.value)) {
        break;
      }
      if (member->symbol == ctor) {
        found = true;
        break;
      }
      position++;
    }
  }
  if (!found) {
    return NULL;
  }
  CXXDeclarePendingSpecialMembers(specialization);
  for (size_t i = 0; i < specialization->members.length; i++) {
    for (StructMember* member = specialization->members.value.p[i];
         member != NULL; member = member->overload_next) {
      if (member->symbol == NULL ||
          !StringEqual(&member->symbol->name, ctor->name.value)) {
        break;
      }
      if (position > 0) {
        position--;
        continue;
      }
      Symbol* candidate = member->symbol;
      if (candidate->type == NULL || !TypeIsFunction(candidate->type) ||
          !candidate->type->info.function.is_constructor ||
          candidate->flags.is_template ||
          candidate->type->info.function.template_origin != NULL ||
          candidate->type->info.function.prototype.length !=
              ctor->type->info.function.prototype.length ||
          candidate->type->info.function.is_implicitly_declared !=
              ctor->type->info.function.is_implicitly_declared) {
        return NULL;
      }
      return candidate;
    }
  }
  return NULL;
}

/* Find the head of the overload chain for member `name` in `owner`, preferring
 * a member that actually has overloads linked; falls back to any match. */
static bool RebindClonedConstructorCall(VectorASTNode* call,
                                        Vector* overload_snapshots) {
  if (call == NULL || call->left == NULL ||
      call->left->op != AST_OP(identifier)) {
    return false;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)call->left;
  if (id->symbol == NULL || id->symbol->type == NULL ||
      !TypeIsFunction(id->symbol->type) ||
      !id->symbol->type->info.function.is_constructor) {
    return false;
  }
  Struct* ctor_owner = NULL;
  String* ctor_name = NULL;
  bool stale_owner = false;
  if (call->children != NULL && call->children->length > 0) {
    ASTNode* receiver = call->children->value.p[0];
    TypeRecord* receiver_type = receiver != NULL ? receiver->type : NULL;
    /* Look through an address-of so this still works if the top-level
     * receiver type has already been cleared for re-analysis. */
    if (receiver_type == NULL && receiver != NULL &&
        receiver->op == AST_OP(address)) {
      UnaryASTNode* addr = (UnaryASTNode*)receiver;
      if (addr->sub != NULL && TypeIsStructOrUnion(addr->sub->type)) {
        ctor_owner = addr->sub->type->info.struct_info;
      }
    } else if (receiver_type != NULL &&
               TypeIsStructOrUnionPointer(receiver_type) &&
               receiver_type->next != NULL &&
               TypeIsStructOrUnion(receiver_type->next)) {
      ctor_owner = receiver_type->next->info.struct_info;
    }
    if (ctor_owner != NULL && ctor_owner->tag_name != NULL) {
      ctor_name = ctor_owner->tag_name;
    } else {
      ctor_owner = NULL;
    }
    /* A base- or member-subobject initializer inside a cloned constructor body
     * has the *derived* (enclosing) object as its receiver, yet the call
     * actually targets the subobject's own, already-concrete constructor. The
     * receiver-based detection above would hijack the owner to the derived
     * class in that case. When the call already resolves to a constructor of a
     * concrete (non-dependent) class that differs from the receiver's class,
     * trust that binding rather than the receiver: only a still-generic owner
     * needs rebinding from the receiver. */
    Struct* current_owner = id->symbol->type->info.function.cxx_member_owner;
    bool current_owner_is_template_pattern =
        current_owner != NULL &&
        (StructContainsTemplateParameter(current_owner) ||
         (current_owner->lexical_parent != NULL &&
          current_owner->lexical_parent->is_template));
    stale_owner = ctor_owner != NULL && current_owner != ctor_owner &&
                  ConstructorOwnerNamesStaleLocalClass(current_owner,
                                                       ctor_owner);
    if (ctor_owner != NULL && current_owner != NULL &&
        current_owner != ctor_owner &&
        !current_owner_is_template_pattern && !stale_owner) {
      ctor_owner = NULL;
      ctor_name = NULL;
    }
    /* `Rcvr(this)` in `Forward<S>::State<R>` names the pattern's nested
     * class's constructor while the receiver is the specialization's.  Bind
     * the specialization's constructor declared at the same position. */
    if (ctor_owner != NULL && current_owner != NULL &&
        current_owner != ctor_owner && current_owner_is_template_pattern &&
        !stale_owner && current_owner->tag_name != NULL &&
        StringEqual(current_owner->tag_name, ctor_owner->tag_name->value)) {
      Symbol* specialized = CorrespondingConstructorOverload(
          current_owner, id->symbol, ctor_owner);
      if (specialized != NULL) {
        id->symbol = specialized;
        ASTNodeSetType(call->left, specialized->type);
        return true;
      }
    }
  }
  if (ctor_owner == NULL &&
      id->symbol->type->info.function.cxx_member_owner != NULL) {
    ctor_owner = id->symbol->type->info.function.cxx_member_owner;
    ctor_name = &id->symbol->name;
  }
  if (ctor_owner == NULL &&
      id->symbol->type->info.function.prototype.length > 0) {
    Symbol* this_formal = id->symbol->type->info.function.prototype.value.p[0];
    TypeRecord* this_type = this_formal != NULL ? this_formal->type : NULL;
    if (TypeIsPointer(this_type) && TypeIsStructOrUnion(this_type->next) &&
        this_type->next->info.struct_info != NULL &&
        this_type->next->info.struct_info->tag_name != NULL) {
      ctor_owner = this_type->next->info.struct_info;
      ctor_name = ctor_owner->tag_name;
    }
  }
  if (ctor_owner == NULL || ctor_name == NULL) {
    return false;
  }
  size_t original_arity =
      id->symbol->type->info.function.prototype.length;
  bool provisional_function_template =
      id->symbol->flags.is_template ||
      id->symbol->type->info.function.template_origin != NULL;
  if (original_arity == call->children->length && !stale_owner) {
    if (!provisional_function_template &&
        !TypeContainsTemplateParameter(id->symbol->type)) {
      ASTNodeSetType(call->left, id->symbol->type);
      return true;
    }
    bool compatible = true;
    for (size_t i = 0; i < call->children->length; i++) {
      ASTNode* actual = call->children->value.p[i];
      Symbol* formal =
          id->symbol->type->info.function.prototype.value.p[i];
      if (actual == NULL || actual->type == NULL || formal == NULL ||
          formal->type == NULL ||
          !ClonedConstructorActualMatchesFormal(actual, formal->type,
                                                ctor_owner)) {
        compatible = false;
        break;
      }
    }
    if (compatible) {
      ASTNodeSetType(call->left, id->symbol->type);
      return true;
    }
    if (!provisional_function_template) {
      // Overload resolution already selected this constructor.  Keep it when
      // the mismatch is only a receiver whose type was cleared for
      // re-analysis, or a parameter that still names the class template's own
      // type parameter.  A concrete argument that does not convert still falls
      // through so a different same-arity constructor can be chosen.  Replacing
      // the symbol with the overload head unconditionally binds the default
      // constructor and then rejects the original arguments
      // (`uniform_int_distribution<T>(0, n)` where `n` is size_t).
      bool only_untyped_or_dependent = true;
      for (size_t i = 0; i < call->children->length; i++) {
        ASTNode* actual = call->children->value.p[i];
        Symbol* formal =
            id->symbol->type->info.function.prototype.value.p[i];
        if (actual == NULL || formal == NULL || formal->type == NULL) {
          only_untyped_or_dependent = false;
          break;
        }
        if (actual->type == NULL ||
            TypeContainsTemplateParameter(formal->type) ||
            TypeContainsTemplateParameter(actual->type)) {
          continue;
        }
        if (!TypeAssignmentCompatible(actual->type, formal->type)) {
          only_untyped_or_dependent = false;
          break;
        }
      }
      if (only_untyped_or_dependent) {
        ASTNodeSetType(call->left, id->symbol->type);
        return true;
      }
    }
  }
  StructMember* member = FindStructMemberOverloadHead(ctor_owner, ctor_name);
  if (member == NULL || member->symbol == NULL) {
    return false;
  }
  if (provisional_function_template) {
    // A dependent first pass may choose a converting constructor template for
    // same-type copy initialization. Implicit copy/move constructors can be
    // stored as separate same-named members rather than in that template's
    // overload chain, so recover an exact concrete candidate from the owner.
    StructMember* concrete_candidate = NULL;
    for (size_t member_index = 0;
         member_index < ctor_owner->members.length; member_index++) {
      for (StructMember* candidate = ctor_owner->members.value.p[member_index];
           candidate != NULL; candidate = candidate->overload_next) {
        if (candidate->symbol == NULL ||
            candidate->symbol->flags.is_template ||
            !StringEqual(&candidate->symbol->name, ctor_name->value) ||
            candidate->symbol->type == NULL ||
            !TypeIsFunction(candidate->symbol->type) ||
            candidate->symbol->type->info.function.template_origin != NULL ||
            candidate->symbol->type->info.function.prototype.length !=
                call->children->length) {
          continue;
        }
        bool compatible = true;
        for (size_t i = 1; i < call->children->length; i++) {
          ASTNode* actual = call->children->value.p[i];
          Symbol* formal =
              candidate->symbol->type->info.function.prototype.value.p[i];
          if (actual == NULL || actual->type == NULL || formal == NULL ||
              formal->type == NULL ||
              !TypeAssignmentCompatible(actual->type, formal->type)) {
            compatible = false;
            break;
          }
        }
        if (compatible) {
          concrete_candidate = candidate;
          break;
        }
      }
      if (concrete_candidate != NULL) {
        break;
      }
    }
    if (concrete_candidate != NULL) {
      member = concrete_candidate;
    }
  }
  if (original_arity != call->children->length) {
    StructMember* arity_fallback = NULL;
    for (StructMember* candidate = member; candidate != NULL;
         candidate = candidate->overload_next) {
      if (candidate->symbol != NULL &&
          !candidate->symbol->flags.is_template &&
          candidate->symbol->type != NULL &&
          TypeIsFunction(candidate->symbol->type) &&
          candidate->symbol->type->info.function.prototype.length ==
              call->children->length) {
        if (arity_fallback == NULL) {
          arity_fallback = candidate;
        }
        bool compatible = true;
        for (size_t i = 1; i < call->children->length; i++) {
          ASTNode* actual = call->children->value.p[i];
          Symbol* formal =
              candidate->symbol->type->info.function.prototype.value.p[i];
          if (actual == NULL || actual->type == NULL || formal == NULL ||
              formal->type == NULL ||
              !TypeAssignmentCompatible(actual->type, formal->type)) {
            compatible = false;
            break;
          }
        }
        if (compatible) {
          member = candidate;
          arity_fallback = NULL;
          break;
        }
      }
    }
    if (arity_fallback != NULL) {
      member = arity_fallback;
    }
    if (member->symbol->type->info.function.prototype.length !=
        call->children->length) {
      StructMember* owner_fallback = NULL;
      for (size_t member_index = 0;
           member_index < ctor_owner->members.length; member_index++) {
        StructMember* candidate = ctor_owner->members.value.p[member_index];
        if (candidate == NULL || candidate->symbol == NULL ||
            candidate->symbol->flags.is_template ||
            !StringEqual(&candidate->symbol->name, ctor_name->value) ||
            candidate->symbol->type == NULL ||
            !TypeIsFunction(candidate->symbol->type) ||
            candidate->symbol->type->info.function.prototype.length !=
                call->children->length) {
          continue;
        }
        if (owner_fallback == NULL) {
          owner_fallback = candidate;
        }
        bool compatible = true;
        for (size_t i = 1; i < call->children->length; i++) {
          ASTNode* actual = call->children->value.p[i];
          Symbol* formal =
              candidate->symbol->type->info.function.prototype.value.p[i];
          if (actual == NULL || actual->type == NULL || formal == NULL ||
              formal->type == NULL ||
              !TypeAssignmentCompatible(actual->type, formal->type)) {
            compatible = false;
            break;
          }
        }
        if (compatible) {
          member = candidate;
          owner_fallback = NULL;
          break;
        }
      }
      if (owner_fallback != NULL) {
        member = owner_fallback;
      }
    }
  }
  SaveAndLinkStructMemberOverloadSymbols(member, overload_snapshots);
  id->symbol = member->symbol;
  if (id->symbol != NULL && id->symbol->type != NULL &&
      TypeIsFunction(id->symbol->type) &&
      id->symbol->type->info.function.is_constructor) {
    id->symbol->type->info.function.cxx_member_owner = ctor_owner;
    SymbolClearAsmName(id->symbol);
    SymbolSetCXXMangledAsmName(id->symbol);
  }
  ASTNodeSetType(call->left, id->symbol->type);
  return true;
}

// Normalize pointer differences after all cloned-expression reanalysis has
// finished, when parent links reliably show whether a scale already exists.
// Dependent iterator subtraction can otherwise retain a raw byte difference;
// conversely, reanalysis can add a second division around a retained scale.
static ASTNode* NormalizeClonedPointerDifferenceScale(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  (void)action;
  if (node == NULL) {
    return NULL;
  }
  if (node->op == AST_OP(ptr_scale)) {
    PtrScaleASTNode* scale = (PtrScaleASTNode*)node;
    if (scale->scale_op == AST_OP(div) && scale->expr != NULL &&
        scale->expr->op == AST_OP(ptr_scale) &&
        ((PtrScaleASTNode*)scale->expr)->scale_op == AST_OP(div)) {
      ASTNode* replacement = ASTNodeMove(scale->expr);
      ASTNodeDelete(node);
      return replacement;
    }
    return node;
  }
  if (node->op != AST_OP(minus) || node->parent == NULL ||
      node->parent->op != AST_OP(cast)) {
    return node;
  }
  BinaryASTNode* minus = (BinaryASTNode*)node;
  if (minus->left == NULL || minus->right == NULL ||
      minus->left->type == NULL || minus->right->type == NULL ||
      !TypeIsPointerOrArray(minus->left->type) ||
      !TypeIsPointerOrArray(minus->right->type) ||
      TypeContainsTemplateParameter(minus->left->type) ||
      TypeContainsTemplateParameter(minus->right->type) ||
      minus->right->type->next == NULL) {
    return node;
  }
  // The transform installs the returned node and deletes this subtraction.
  // A scale whose expression is this same node would be freed with it
  // (`end - begin` inside a cloned function template).
  TypeRecord* element_type = minus->right->type->next;
  ASTNode* left = ASTNodeMove(minus->left);
  ASTNode* right = ASTNodeMove(minus->right);
  ASTNode* difference =
      NewBinaryASTNode(AST_OP(minus), NULL, node->location, left, right);
  if (node->type != NULL) {
    ASTNodeSetType(difference, node->type);
  }
  difference->flags = node->flags & ~kASTDestructed;
  ASTNode* scale = NewPtrScaleASTNode(element_type, AST_OP(div), difference,
                                      node->location);
  ASTNodeSetType(scale, NewTypeRecordWithSize(kTypeLong, kQualPlain));
  return scale;
}

static bool IsConstexprIfNode(ASTNode* node, void* data) {
  (void)data;
  return node != NULL && node->op == AST_OP(if) &&
         ((IfStatementASTNode*)node)->is_constexpr;
}

static bool StatementUnconditionallyReturns(ASTNode* stmt) {
  if (stmt == NULL) {
    return false;
  }
  if (stmt->op == AST_OP(return)) {
    return true;
  }
  if (stmt->op == AST_OP(compound)) {
    Vector* inner = ((CompoundStatementASTNode*)stmt)->statements;
    if (inner == NULL || inner->length == 0) {
      return false;
    }
    return StatementUnconditionallyReturns(inner->value.p[inner->length - 1]);
  }
  return false;
}

// `data` is the statement being searched.  A case or default label inside a
// switch nested in it belongs to that switch, not to one around the return.
static bool IsLabelStatement(ASTNode* node, void* data) {
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(label)) {
    return true;
  }
  if (node->op != AST_OP(case)) {
    return false;
  }
  for (ASTNode* up = node; up != NULL; up = up->parent) {
    if (up->op == AST_OP(switch)) {
      return false;
    }
    if (up == data) {
      break;
    }
  }
  return true;
}

// After `if constexpr` is folded to a branch that returns, later statements in
// the same compound are not instantiated ([temp.inst] discarded statements).
// A label after that return is still reachable by `goto` (`parse_loop:` in
// protobuf's tail-call parsers), and a case or default label by its switch
// (abseil's FlagOps), so keep the label and everything after it.
static ASTNode* PruneStatementsAfterUnconditionalReturn(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  (void)action;
  if (node == NULL || node->op != AST_OP(compound)) {
    return node;
  }
  Vector* stmts = ((CompoundStatementASTNode*)node)->statements;
  if (stmts == NULL) {
    return node;
  }
  for (size_t i = 0; i < stmts->length; i++) {
    if (!StatementUnconditionallyReturns(stmts->value.p[i])) {
      continue;
    }
    size_t keep_from = stmts->length;
    for (size_t j = i + 1; j < stmts->length; j++) {
      if (ASTNodeAny(stmts->value.p[j], IsLabelStatement, stmts->value.p[j])) {
        keep_from = j;
        break;
      }
    }
    for (size_t j = keep_from; j-- > i + 1;) {
      ASTNode* dead = stmts->value.p[j];
      VectorDeleteElement(stmts, j);
      ASTNodeDelete(dead);
    }
    break;
  }
  return node;
}

static ASTNode* PruneConstexprIfBeforeBodyClone(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)action;
  if (node == NULL || node->op != AST_OP(if)) {
    return node;
  }
  IfStatementASTNode* if_node = (IfStatementASTNode*)node;
  if (!if_node->is_constexpr || if_node->cond == NULL) {
    return node;
  }
  TemplateFunctionBodyClone* clone = data;
  ASTNode* condition = ASTNodeClone(if_node->cond,
                                    CloneTemplateFunctionBodyNode, clone, NULL);
  if (condition == NULL) {
    return node;
  }
  int64_t value = 0;
  if (EvaluateIntegerExpression(condition, &value)) {
    ASTNodeDelete(condition);
  } else {
    ASTNode* is_same_folded = CXXFoldIsSameVExpression(condition);
    if (is_same_folded != NULL && is_same_folded != condition) {
      ASTNodeDelete(condition);
      condition = is_same_folded;
    }
    if (EvaluateIntegerExpression(condition, &value)) {
      ASTNodeDelete(condition);
    } else {
      ASTNodeVisit(condition, ClearAnalyzedFlagVisitor, 0, NULL);
      bool saved_trap = DiagnosticErrorTrapBegin();
      DiagnosticSuppressBegin();
      ASTNode* analyzed = AnalyzeExpression(condition);
      bool trapped = analyzed == NULL || DiagnosticErrorTrapped();
      DiagnosticSuppressEnd();
      DiagnosticErrorTrapEnd(saved_trap);
      if (trapped || !EvaluateIntegerExpression(analyzed, &value)) {
        ASTNodeDelete(analyzed != NULL ? analyzed : condition);
        return node;
      }
      ASTNodeDelete(analyzed);
    }
  }
  ASTNode** taken_slot = value != 0 ? &if_node->if_part : &if_node->else_part;
  ASTNode* taken = *taken_slot;
  SourceLocation location = node->location;
  *taken_slot = NULL;
  ASTNodeDelete(node);
  if (taken == NULL) {
    return NewCompoundStatementASTNode(NewVector(), location);
  }
  taken->parent = NULL;
  return ASTNodeVisitAndTransform(
      taken, PruneConstexprIfBeforeBodyClone, data);
}

static TypeRecord* ResolveClonedDependentTypedef(
    TemplateFunctionBodyClone* clone, TypeRecord* type) {
  if (clone == NULL || type == NULL ||
      TypeDependentOf(type)->dependent_member_name == NULL) {
    return NULL;
  }
  TypeRecord* scope = TypeRecordCopy(type);
  StringDelete(TypeMutableDependent(scope)->dependent_member_name);
  TypeMutableDependent(scope)->dependent_member_name = NULL;
  TypeRecord* owner =
      SubstituteTemplateParameters(clone->parser, scope, clone->args);
  RebaseTemplateParameterIndices(owner,
                                 clone->rebase_template_parameter_base);
  owner = TypeMaterializeClassTemplateSpecialization(
      clone->parser->syntax, owner);
  TypeRecordDelete(scope);

  TypeRecord* result = NULL;
  if (owner != NULL && TypeIsStructOrUnion(owner) &&
      owner->info.struct_info != NULL) {
    StructMember* member = FindStructMember(
        owner->info.struct_info, TypeDependentOf(type)->dependent_member_name);
    if (member != NULL && member->symbol != NULL &&
        member->symbol->type != NULL &&
        StorageIs(member->symbol->storage, STO(typedef))) {
      result = TypeRecordCopy(member->symbol->type);
      SetQualifiers(result, GetQualifiers(result) | GetQualifiers(type));
      result = TypeMaterializeClassTemplateSpecialization(
          clone->parser->syntax, result);
    }
  }
  TypeRecordDelete(owner);
  return result;
}

static bool NodeHasTemplateDependentType(ASTNode* node, void* data) {
  (void)data;
  return node != NULL && node->type != NULL &&
         TypeContainsTemplateParameter(node->type);
}

// A member function template cloned for its class instantiation is still
// dependent on its own parameters.  Analyzing a lambda whose captures name
// them lowers it to a plain braced initializer with `auto` capture fields,
// which the per-call clone can no longer deduce.
static bool NodeIsLambdaWithDependentCapture(ASTNode* node, void* data) {
  (void)data;
  if (node == NULL || (node->flags & kASTLambdaExpression) == 0 ||
      node->op != AST_OP(compound_literal)) {
    return false;
  }
  ASTNode* captures = ((CompoundLiteralASTNode*)node)->initializer;
  return captures != NULL &&
         ASTNodeAny(captures, NodeHasTemplateDependentType, NULL);
}

/* Post-clone pass: re-resolve already-typed construction calls in the cloned
 * body. Constructor calls may still reference the generic template's overload
 * set, and typedef class functional casts (e.g. `alias(args)`) may still carry
 * a dependent alias type even after the enclosing class is concrete. Keep this
 * narrow so ordinary resolved calls are not disturbed. */
static ASTNode* ReanalyzeClonedResolvedCall(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  TemplateFunctionBodyClone* clone = data;
  if (node == NULL || node->op != AST_OP(call)) {
    return node;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL || call->left->op != AST_OP(identifier)) {
    return node;
  }
  if (CallActualsStillContainPackExpansion((ASTNode*)call) ||
      ASTNodeSubtreeContainsPackExpansion((ASTNode*)call)) {
    return node;
  }
  if (CallActualsContainUndeducedAuto(call) ||
      (call->left != NULL && ExpressionContainsUndeducedAuto(call->left))) {
    return node;
  }
  // Member-function-template bodies are cloned when the enclosing class is
  // instantiated, before the member template's own parameters exist as
  // concrete types.  `string_view(src)` in `Cord::operator=(T&& src)` is
  // still a use of that `T`.  Resolving it here is a hard error, and the
  // error is observed by whatever instantiation triggered the clone
  // (`std::move` of a `Cord`), which then drops a viable candidate.
  if (call->children != NULL) {
    for (size_t i = 0; i < call->children->length; i++) {
      ASTNode* actual = call->children->value.p[i];
      if (actual == NULL || actual->op == AST_OP(braced_init) ||
          actual->op == AST_OP(designated_init)) {
        continue;
      }
      TypeRecord* actual_type = actual->type;
      if (actual_type == NULL && actual->op == AST_OP(identifier)) {
        Symbol* symbol = ((IdentifierASTNode*)actual)->symbol;
        if (symbol != NULL) {
          actual_type = symbol->type;
        }
      }
      if (actual_type != NULL &&
          (TypeIsUnknown(actual_type) ||
           TypeContainsTemplateParameter(actual_type) ||
           FirstTemplateParameterIndexInType(actual_type) >= 0)) {
        return node;
      }
      if (ASTNodeAny(actual, NodeIsLambdaWithDependentCapture, NULL)) {
        return node;
      }
    }
  }
  IdentifierASTNode* id = (IdentifierASTNode*)call->left;
  // Class instantiation clones a member function template with only the
  // enclosing arguments, then rebases the member's own parameters to 0.
  // Once a local alias such as `using tag = conditional_t<RangeSize<URBG>()>`
  // has been substituted and rebased below, resolving `tag{}` again folds
  // `URBG` (now index 0) onto the class argument.  The pattern's own alias
  // must still be substituted once, or the per-call clone reads its absolute
  // indices against the member-only arguments.  A bare template parameter
  // (`First(key)` in a member of a nested partial specialization) is not an
  // alias and is not among the enclosing arguments, so it is left alone too.
  if (clone != NULL && clone->parser != NULL &&
      clone->parser->substituting_enclosing_template_arguments_only &&
      id->symbol != NULL &&
      StorageIs(id->symbol->storage, STO(typedef)) &&
      (MapFindPointerKey(&clone->symbol_map, id->symbol) == id->symbol ||
       TypeIsTemplateParameterPlaceholder(id->symbol->type, NULL))) {
    return node;
  }
  // Only template parameters and typedefs this clone already substituted carry
  // the clone's rebased indices.  An alias still from the pattern (a local
  // `using D = typename Pick<T, U>::type`) uses the pattern's numbering and
  // always needs substituting.
  if (clone != NULL && clone->to_func != NULL &&
      TypeIsFunction(clone->to_func) && id->symbol != NULL &&
      StorageIs(id->symbol->storage, STO(typedef)) &&
      id->symbol->type != NULL &&
      (id->symbol->flags.is_template_parameter ||
       MapFindPointerKey(&clone->symbol_map, id->symbol) == id->symbol)) {
    int parameter_index =
        FirstTemplateParameterIndexInType(id->symbol->type);
    int parameter_base = FunctionExtraOf(&clone->to_func->info.function)
                             ->template_parameter_base;
    int parameter_count = FunctionExtraOf(&clone->to_func->info.function)
                              ->template_parameter_count;
    if (parameter_index >= parameter_base &&
        parameter_index < parameter_base + parameter_count) {
      // This functional construction still names one of the cloned function
      // template's own type parameters. Its index has already been rebased for
      // the standalone function template, so substituting it again with the
      // enclosing class's argument vector would bind it to an unrelated class
      // parameter. Leave it dependent until the per-call instantiation.
      return node;
    }
  }
  if (clone != NULL && clone->to_owner != NULL && id->symbol != NULL &&
      StorageIs(id->symbol->storage, STO(typedef)) &&
      TypeContainsTemplateParameter(id->symbol->type)) {
    StructMember* concrete_member =
        FindStructMember(clone->to_owner, &id->symbol->name);
    if (concrete_member != NULL && concrete_member->symbol != NULL &&
        StorageIs(concrete_member->symbol->storage, STO(typedef)) &&
        concrete_member->symbol->type != NULL &&
        !TypeContainsTemplateParameter(concrete_member->symbol->type)) {
      id->symbol = concrete_member->symbol;
      ASTNodeSetType(call->left, concrete_member->symbol->type);
    }
  }
  bool is_typedef_class_construction =
      clone != NULL && id->template_arguments == NULL &&
      id->symbol != NULL && id->symbol->type != NULL &&
      StorageIs(id->symbol->storage, STO(typedef)) &&
      (TypeIsStructOrUnion(id->symbol->type) ||
       TypeContainsTemplateParameter(id->symbol->type));
  if (is_typedef_class_construction) {
    TypeRecord* concrete_type = TypeRecordCopy(id->symbol->type);
    if (TypeContainsTemplateParameter(concrete_type) ||
        (TypeIsStructOrUnion(concrete_type) &&
         (StructContainsTemplateParameter(concrete_type->info.struct_info) ||
          (clone->substitution_source != NULL &&
           concrete_type->info.struct_info->lexical_parent ==
               clone->substitution_source)))) {
      TypeRecordDelete(concrete_type);
      concrete_type = SubstituteTemplateBodyType(clone, id->symbol->type);
      RebaseTemplateParameterIndices(concrete_type,
                                     clone->rebase_template_parameter_base);
      concrete_type = TypeMaterializeClassTemplateSpecialization(
          clone->parser->syntax, concrete_type);
    }
    if (concrete_type != NULL &&
        TypeContainsTemplateParameter(concrete_type)) {
      TypeRecord* resolved =
          ResolveClonedDependentTypedef(clone, id->symbol->type);
      if (resolved != NULL) {
        TypeRecordDelete(concrete_type);
        concrete_type = resolved;
      }
    }
    if (!TypeIsStructOrUnion(concrete_type) &&
        !TypeContainsTemplateParameter(concrete_type) &&
        call->children != NULL && call->children->length == 0) {
      ASTNode* zero = NewIntConstantASTNode(0, concrete_type, node->location);
      return AnalyzeExpression(zero);
    }
    if (TypeIsStructOrUnion(concrete_type) &&
        !TypeContainsTemplateParameter(concrete_type)) {
      Symbol* concrete = NewSymbol(id->symbol->name.value, concrete_type,
                                   id->symbol->storage);
      concrete->flags = id->symbol->flags;
      concrete->location = id->symbol->location;
      SymbolSetAlignment(concrete, SymbolAlignment(id->symbol));
      concrete->namespace_ = id->symbol->namespace_;
      concrete->value = id->symbol->value;
      concrete->stack_offset = id->symbol->stack_offset;
      MapKeyValue kv;
      kv.key.p = concrete;
      kv.value.p = concrete;
      MapInsert(&clone->symbol_map, kv);
      id->symbol = concrete;
      ASTNodeSetType(call->left, concrete->type);
      node->flags &= ~(kASTDependentFunctorCall | kASTAnalyzed);
      ASTNodeClearType(node);
      call->left->flags &= ~kASTAnalyzed;
      if (call->children != NULL) {
        for (size_t i = 0; i < call->children->length; i++) {
          ASTNode* actual = call->children->value.p[i];
          if (actual != NULL) {
            actual->flags &= ~kASTAnalyzed;
          }
        }
      }
      if (action != NULL) {
        *action = kASTTransformSkipChildren;
      }
      ASTNode* parent = node->parent;
      int child_id = node->child_id;
      node->parent = NULL;
      ASTNode* analyzed = AnalyzeExpression(node);
      if (analyzed == node) {
        node->parent = parent;
        node->child_id = child_id;
      }
      return analyzed;
    }
    if (TypeContainsTemplateParameter(concrete_type)) {
      Symbol* partial = NewSymbol(id->symbol->name.value, concrete_type,
                                  id->symbol->storage);
      partial->flags = id->symbol->flags;
      partial->location = id->symbol->location;
      SymbolSetAlignment(partial, SymbolAlignment(id->symbol));
      partial->namespace_ = id->symbol->namespace_;
      MapKeyValue kv;
      kv.key.p = partial;
      kv.value.p = partial;
      MapInsert(&clone->symbol_map, kv);
      id->symbol = partial;
      ASTNodeSetType(call->left, partial->type);
      return node;
    }
    TypeRecordDelete(concrete_type);
  }
  bool is_constructor =
      id->symbol != NULL && id->symbol->type != NULL &&
      TypeIsFunction(id->symbol->type) &&
      id->symbol->type->info.function.is_constructor;
  if (!is_constructor) {
    return node;
  }
  if (call->children != NULL && call->children->length > 0) {
    ASTNode* receiver = call->children->value.p[0];
    if (receiver != NULL && receiver->op == AST_OP(address)) {
      ASTNode* object = ((UnaryASTNode*)receiver)->sub;
      if (object != NULL && object->type != NULL &&
          !TypeContainsTemplateParameter(object->type) &&
          (receiver->type == NULL || !TypeIsPointer(receiver->type) ||
           receiver->type->next == NULL ||
           !TypeEqual(receiver->type->next, object->type))) {
        TypeRecord* pointer =
            NewPointerTo(kQualPlain, TypeRecordCopy(object->type));
        ASTNodeSetType(receiver, pointer);
        receiver->flags &= ~kASTAnalyzed;
      }
    }
  }
  Struct* constructor_owner =
      id->symbol->type->info.function.cxx_member_owner;
  if (ClonedNestedConstructorEnclosingTarget(clone, constructor_owner) !=
      NULL) {
    RetargetClonedNestedConstructorReceiver(
        clone, call, constructor_owner);
  }
  Vector overload_snapshots;
  VectorInit(&overload_snapshots);
  RebindClonedConstructorCall(call, &overload_snapshots);
  if (call->children != NULL && call->children->length > 0 &&
      id->symbol != NULL && id->symbol->type != NULL &&
      TypeIsFunction(id->symbol->type) &&
      id->symbol->type->info.function.prototype.length ==
          call->children->length) {
    ASTNode* receiver = call->children->value.p[0];
    Symbol* this_formal =
        id->symbol->type->info.function.prototype.value.p[0];
    if (receiver != NULL && receiver->op == AST_OP(address) &&
        this_formal != NULL && TypeIsPointer(this_formal->type) &&
        this_formal->type->next != NULL &&
        (receiver->type == NULL || !TypeIsPointer(receiver->type) ||
         receiver->type->next == NULL)) {
      ASTNodeSetType(receiver, this_formal->type);
      ASTNode* object = ((UnaryASTNode*)receiver)->sub;
      if (object != NULL) {
        ASTNodeSetType(object, this_formal->type->next);
      }
      receiver->flags &= ~kASTAnalyzed;
    }
  }
  node->flags &= ~(kASTDependentFunctorCall | kASTAnalyzed);
  ASTNodeClearType(node);
  if (call->left != NULL) {
    call->left->flags &= ~kASTAnalyzed;
  }
  if (action != NULL) {
    *action = kASTTransformSkipChildren;
  }
  ASTNode* parent = node->parent;
  int child_id = node->child_id;
  node->parent = NULL;
  ASTNode* analyzed = AnalyzeExpression(node);
  if (analyzed == node) {
    node->parent = parent;
    node->child_id = child_id;
  }
  RestoreSymbolOverloadLinks(&overload_snapshots);
  return analyzed;
}

/* A template-dependent expression can initially have a placeholder type,
 * causing semantic analysis to wrap it in the wrong scalar conversion. Once
 * cloning resolves concrete types, rebuild stale conversions whose source and
 * target now have the same scalar kind, as well as conversions around calls. */
static ASTNode* RebuildClonedCallResultConversion(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  if (node == NULL || node->op < AST_OP(i2s) ||
      node->op > AST_OP(b2ld)) {
    return node;
  }
  UnaryASTNode* conversion = (UnaryASTNode*)node;
  if (conversion->sub == NULL || conversion->sub->type == NULL ||
      node->type == NULL ||
      TypeContainsTemplateParameter(conversion->sub->type) ||
      TypeContainsTemplateParameter(node->type)) {
    return node;
  }
  TypeRecord* source = conversion->sub->type;
  TypeRecord* target_type = node->type;
  bool same_scalar_kind =
      (TypeIsInt(source) && TypeIsInt(target_type)) ||
      (TypeIsCharFamily(source) && TypeIsCharFamily(target_type)) ||
      (TypeIsShort(source) && TypeIsShort(target_type)) ||
      (TypeIsLong(source) && TypeIsLong(target_type)) ||
      (TypeIsLongLong(source) && TypeIsLongLong(target_type)) ||
      (TypeIsInt128(source) && TypeIsInt128(target_type)) ||
      (TypeIsWchar(source) && TypeIsWchar(target_type)) ||
      (TypeIsFloat(source) && TypeIsFloat(target_type)) ||
      (TypeIsFloat32(source) && TypeIsFloat32(target_type)) ||
      (TypeIsDouble(source) && TypeIsDouble(target_type)) ||
      (TypeIsFloat64(source) && TypeIsFloat64(target_type)) ||
      (TypeIsLongDouble(source) && TypeIsLongDouble(target_type)) ||
      (TypeIsBool(source) && TypeIsBool(target_type));
  if (conversion->sub->op != AST_OP(call) && !same_scalar_kind) {
    return node;
  }

  ASTNode* expression = conversion->sub;
  conversion->sub = NULL;
  expression->parent = NULL;
  TypeRecord* target = node->type;
  TypeRecordIncRef(target);
  SourceLocation location = node->location;
  ASTNodeDelete(node);

  ASTNode* holder =
      NewUnaryASTNode(AST_OP(uplus), NULL, location, expression);
  SemanticConvertType(expression, target, kConvertNormal);
  ASTNode* rebuilt = ((UnaryASTNode*)holder)->sub;
  ((UnaryASTNode*)holder)->sub = NULL;
  if (rebuilt != NULL) {
    rebuilt->parent = NULL;
  }
  ASTNodeDelete(holder);
  TypeRecordDelete(target);
  if (action != NULL) {
    *action = kASTTransformSkipChildren;
  }
  return rebuilt;
}

static bool IsReanalyzableClonedExpressionOpcode(ASTOpcode op) {
  switch (op) {
    case AST_OP(postinc):
    case AST_OP(postdec):
    case AST_OP(uminus):
    case AST_OP(uplus):
    case AST_OP(contents):
    case AST_OP(address):
    case AST_OP(not):
    case AST_OP(onescomp):
    case AST_OP(preinc):
    case AST_OP(predec):
    case AST_OP(plus):
    case AST_OP(minus):
    case AST_OP(mult):
    case AST_OP(div):
    case AST_OP(mod):
    case AST_OP(lshift):
    case AST_OP(rshift):
    case AST_OP(rshiftl):
    case AST_OP(rshifta):
    case AST_OP(and):
    case AST_OP(bitor):
    case AST_OP(exor):
    case AST_OP(less):
    case AST_OP(lesseq):
    case AST_OP(greater):
    case AST_OP(greatereq):
    case AST_OP(equal):
    case AST_OP(noteq):
    case AST_OP(spaceship):
    case AST_OP(question):
    case AST_OP(assign):
    case AST_OP(pluseq):
    case AST_OP(minuseq):
    case AST_OP(multeq):
    case AST_OP(diveq):
    case AST_OP(percenteq):
    case AST_OP(lshifteq):
    case AST_OP(rshifteq):
    case AST_OP(rshifteql):
    case AST_OP(rshifteqa):
    case AST_OP(andeq):
    case AST_OP(oreq):
    case AST_OP(exoreq):
    case AST_OP(comma):
    case AST_OP(logand):
    case AST_OP(logor):
    case AST_OP(dotstar):
    case AST_OP(arrowstar):
    case AST_OP(dot):
    case AST_OP(arrow):
      return true;
    default:
      return false;
  }
}

/* Built-in `~`, `+`, `<<`, and the other overloadable operators are not valid
 * on a class type.  A function template analyzes them while the operand is
 * still dependent, then substitution fills in the class and leaves the
 * original opcode in place (`const Int ones = ~Int{0}`).  Reanalyze so
 * `operator~` can replace it.  Plain assignment, address-of, comma, and
 * member access stay as they are: those forms are valid on a class without
 * an overload. */
static bool ClonedOperatorOperandIsClass(TypeRecord* type) {
  while (type != NULL && TypeIsReference(type)) {
    type = type->next;
  }
  return TypeIsStructOrUnion(type);
}

static bool ClonedOperatorNeedsClassOverload(ASTNode* node) {
  if (node == NULL || !IsReanalyzableClonedExpressionOpcode(node->op) ||
      node->op == AST_OP(assign) || node->op == AST_OP(address) ||
      node->op == AST_OP(comma) || node->op == AST_OP(dot) ||
      node->op == AST_OP(arrow)) {
    return false;
  }
  ASTNodeShape shape = ASTNodeGetShape(node);
  if (shape == kASTShapeUnary) {
    ASTNode* sub = ((UnaryASTNode*)node)->sub;
    return sub != NULL && sub->type != NULL &&
           !TypeContainsTemplateParameter(sub->type) &&
           ClonedOperatorOperandIsClass(sub->type);
  }
  if (shape == kASTShapeBinary) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    if (binary->left == NULL || binary->right == NULL ||
        binary->left->type == NULL || binary->right->type == NULL ||
        TypeContainsTemplateParameter(binary->left->type) ||
        TypeContainsTemplateParameter(binary->right->type)) {
      return false;
    }
    return ClonedOperatorOperandIsClass(binary->left->type) ||
           ClonedOperatorOperandIsClass(binary->right->type);
  }
  return false;
}

/* `sizeof(oa.first.v)` keeps the value measured from a placeholder member type
 * while the node itself stays typed `size_t`, so nothing above it notices that
 * the operand was left untyped. */
static bool ClonedSizeofOperandIsUntyped(ASTNode* node) {
  return node != NULL &&
         (node->op == AST_OP(sizeof) || node->op == AST_OP(alignof)) &&
         !((SizeofASTNode*)node)->is_pack_size &&
         ((SizeofASTNode*)node)->expr != NULL &&
         ((SizeofASTNode*)node)->expr->type == NULL;
}

/* Type the operand, then measure again once it is concrete. */
static ASTNode* RemeasureClonedSizeof(ASTNode* node, void* data) {
  SizeofASTNode* sizeof_node = (SizeofASTNode*)node;
  ASTNode* typed = ASTNodeVisitAndTransform(
      sizeof_node->expr, ReanalyzeClonedUntypedExpression, data);
  if (typed != sizeof_node->expr) {
    sizeof_node->expr = typed;
    if (typed != NULL) {
      typed->parent = node;
      typed->child_id = 0;
    }
  }
  if (typed == NULL || typed->type == NULL ||
      ExpressionIsTemplateDependent(typed)) {
    return node;
  }
  ASTNode* parent = node->parent;
  int child_id = node->child_id;
  node->parent = NULL;
  node->flags &= ~kASTAnalyzed;
  ASTNode* analyzed = AnalyzeExpression(node);
  if (analyzed != NULL) {
    analyzed->parent = parent;
    analyzed->child_id = child_id;
  }
  return analyzed;
}

/* An expression reanalyzed as a whole skips its already-analyzed operands;
 * a stale `sizeof` among them would be folded with its placeholder value. */
static ASTNode* RemeasureClonedSizeofOperands(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  if (!ClonedSizeofOperandIsUntyped(node)) {
    return node;
  }
  *action = kASTTransformSkipChildren;
  return RemeasureClonedSizeof(node, data);
}

/* A class-template body may contain a non-dependent expression nested in an
 * otherwise dependent statement.  The template parse deliberately leaves that
 * expression untyped, but after cloning both operands can be concrete.  Analyze
 * the expression itself at that point so code generation never has to infer a
 * missing semantic type. */
static ASTNode* ReanalyzeClonedUntypedExpression(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  if (node != NULL && node->op == AST_OP(expansion_for)) {
    // The item declaration's type is deduced separately for every materialized
    // iteration.  Expressions in the retained pattern cannot be reanalyzed
    // until that declaration has been instantiated.
    *action = kASTTransformSkipChildren;
    return node;
  }
  bool stale_floating_arithmetic = false;
  if (node != NULL &&
      (node->op == AST_OP(plus) || node->op == AST_OP(minus) ||
       node->op == AST_OP(mult) || node->op == AST_OP(div)) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    stale_floating_arithmetic =
        binary->left != NULL && binary->right != NULL &&
        binary->left->type != NULL && binary->right->type != NULL &&
        (TypeIsFloatingPoint(binary->left->type) ||
         TypeIsFloatingPoint(binary->right->type)) &&
        (node->type == NULL || !TypeIsFloatingPoint(node->type));
  }
  // `const auto p = ...; p.second` is dependent only while `p` is still auto.
  // Once the receiver is a concrete class, resolve the member even if the
  // access node itself was left untyped.
  bool receiver_is_concrete = false;
  if (node != NULL &&
      (node->op == AST_OP(dot) || node->op == AST_OP(arrow)) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* access = (BinaryASTNode*)node;
    // The walk is pre-order: in `oa.initial.tag` the receiver `oa.initial`
    // still has its placeholder type until it is reanalyzed below this node.
    if (access->left != NULL && TypeIsUnknown(access->left->type) &&
        (access->left->op == AST_OP(dot) || access->left->op == AST_OP(arrow))) {
      ASTNode* typed = ASTNodeVisitAndTransform(
          access->left, ReanalyzeClonedUntypedExpression, data);
      if (typed != access->left) {
        access->left = typed;
        if (typed != NULL) {
          typed->parent = node;
          typed->child_id = 0;
        }
      }
    }
    TypeRecord* receiver = access->left != NULL ? access->left->type : NULL;
    receiver_is_concrete =
        receiver != NULL && !TypeContainsTemplateParameter(receiver) &&
        !TypeContainsAuto(receiver) && !TypeIsUnknown(receiver) &&
        (node->op == AST_OP(arrow) ? TypeIsStructOrUnionPointer(receiver)
                                   : TypeIsStructOrUnion(receiver));
    // A CRTP base's member template is rebased while the derived class that
    // is its argument (`state.n` with `H = Spy<void>`) is still being
    // instantiated.  Its members are not declared yet; the per-call clone
    // resolves the access once the class is complete.
    TypeRecord* receiver_class =
        receiver_is_concrete && node->op == AST_OP(arrow) ? receiver->next
                                                          : receiver;
    if (receiver_is_concrete && receiver_class->info.struct_info != NULL &&
        receiver_class->info.struct_info->instantiation_in_progress) {
      receiver_is_concrete = false;
    }
    // `ptr->~U()` is an explicit destructor call.  The spelled name is not a
    // member; TryAnalyzeCXXExplicitDestructorCall rewrites it once the call
    // is analyzed.
    if (receiver_is_concrete && access->right != NULL &&
        access->right->op == AST_OP(string)) {
      String* spelled = ((ConstantASTNode*)access->right)->value.string;
      if (spelled != NULL && spelled->length > 0 && spelled->value[0] == '~') {
        receiver_is_concrete = false;
      }
    }
    // A callee (`this->InitializeStorage<QualTRef>(args...)`) is resolved
    // together with its call, which holds the explicit template arguments and
    // the argument list; reanalyzing the access alone loses both.
    if (receiver_is_concrete && node->parent != NULL &&
        node->parent->op == AST_OP(call) &&
        ASTNodeGetShape(node->parent) == kASTShapeVector &&
        ((VectorASTNode*)node->parent)->left == node) {
      receiver_is_concrete = false;
    }
  }
  if (ClonedSizeofOperandIsUntyped(node)) {
    *action = kASTTransformSkipChildren;
    return RemeasureClonedSizeof(node, data);
  }
  // `(object->*pointer)(args...)`: a function member can only be named by its
  // call, which also supplies the receiver.  Leave it for that call.
  if (node != NULL &&
      (node->op == AST_OP(dotstar) || node->op == AST_OP(arrowstar)) &&
      node->parent != NULL && node->parent->op == AST_OP(call) &&
      ASTNodeGetShape(node->parent) == kASTShapeVector &&
      ((VectorASTNode*)node->parent)->left == node) {
    return node;
  }
  bool class_operator = ClonedOperatorNeedsClassOverload(node);
  // This walk is pre-order, so a dereference is seen before its operand is
  // typed.  Type the operand first.  `*(this->field)` inside a closure nested
  // in a class template still looks dependent (`this`'s type names the
  // enclosing template) after the operand is a concrete pointer; reanalyze
  // that dereference anyway, or code generation loads an untyped node.
  bool unary_operand_concrete = false;
  if (node != NULL && node->type == NULL &&
      ASTNodeGetShape(node) == kASTShapeUnary &&
      IsReanalyzableClonedExpressionOpcode(node->op)) {
    UnaryASTNode* unary = (UnaryASTNode*)node;
    if (unary->sub != NULL && unary->sub->type == NULL) {
      ASTNode* typed = ASTNodeVisitAndTransform(
          unary->sub, ReanalyzeClonedUntypedExpression, data);
      if (typed != unary->sub) {
        unary->sub = typed;
        if (typed != NULL) {
          typed->parent = node;
          typed->child_id = 0;
        }
      }
    }
    TypeRecord* sub_type = unary->sub != NULL ? unary->sub->type : NULL;
    unary_operand_concrete =
        sub_type != NULL && !TypeContainsTemplateParameter(sub_type) &&
        !TypeContainsAuto(sub_type) && !TypeIsUnknown(sub_type);
    // `*(this->field)` in a nested closure is dependent only because `this`
    // still names the enclosing class template; the operand type is a concrete
    // pointer and must be reanalyzed.  A cast or call wrapped around a member
    // template's own parameter (`*const_cast<T*>(addressof(k))`) is a different
    // kind of dependence: the operand is not instantiable yet, and forcing
    // analysis rejects the cast.
    if (unary_operand_concrete && unary->sub != NULL &&
        unary->sub->op != AST_OP(arrow) && unary->sub->op != AST_OP(dot) &&
        unary->sub->op != AST_OP(contents) &&
        ExpressionIsTemplateDependent(unary->sub)) {
      unary_operand_concrete = false;
    }
  }
  // The dependence test walks the subtree, so it goes last.
  if (node == NULL || !IsReanalyzableClonedExpressionOpcode(node->op) ||
      (!stale_floating_arithmetic && !receiver_is_concrete && !class_operator &&
       node->type != NULL && !TypeContainsAuto(node->type)) ||
      (!receiver_is_concrete && !class_operator && !unary_operand_concrete &&
       ExpressionIsTemplateDependent(node))) {
    return node;
  }
  ASTNodeShape shape = ASTNodeGetShape(node);
  if (shape == kASTShapeUnary) {
    ASTNode* sub = ((UnaryASTNode*)node)->sub;
    if (sub == NULL || sub->type == NULL ||
        TypeContainsTemplateParameter(sub->type) ||
        (sub->op != AST_OP(arrow) && sub->op != AST_OP(dot) &&
         sub->op != AST_OP(contents) &&
         ExpressionIsTemplateDependent(sub))) {
      return node;
    }
  } else if (shape == kASTShapeBinary) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    if (node->op == AST_OP(dot) || node->op == AST_OP(arrow)) {
      if (!receiver_is_concrete) {
        return node;
      }
    } else if (binary->left == NULL || binary->right == NULL ||
               binary->left->type == NULL || binary->right->type == NULL ||
               TypeContainsTemplateParameter(binary->left->type) ||
               TypeContainsTemplateParameter(binary->right->type)) {
      return node;
    }
  } else {
    return node;
  }
  *action = kASTTransformSkipChildren;
  ASTNodeVisitAndTransform(node, RemeasureClonedSizeofOperands, data);
  node->flags &= ~kASTAnalyzed;
  if (stale_floating_arithmetic || receiver_is_concrete || class_operator) {
    // A placeholder type (undeduced `auto`, or unknown) makes member lookup
    // return immediately.  Drop it so `.second` is resolved against the
    // concrete receiver.
    ASTNodeClearType(node);
  }
  ASTNode* parent = node->parent;
  int child_id = node->child_id;
  node->parent = NULL;
  ASTNode* analyzed = AnalyzeExpression(node);
  if (analyzed != NULL) {
    analyzed->parent = parent;
    analyzed->child_id = child_id;
  }
  return analyzed;
}

// True for a deferred range-for `begin`/`end` whose range variable is still
// `auto`.
static bool NodeIsRangeBoundOfUndeducedRange(ASTNode* node, void* data) {
  (void)data;
  if (node == NULL ||
      (node->op != AST_OP(range_begin) && node->op != AST_OP(range_end))) {
    return false;
  }
  ASTNode* range = ((BinaryASTNode*)node)->left;
  return range != NULL && range->op == AST_OP(identifier) &&
         ((IdentifierASTNode*)range)->symbol != NULL &&
         TypeContainsAuto(((IdentifierASTNode*)range)->symbol->type);
}

static bool DeduceClonedAutoLocalVisitor(ASTNode* node, void* data,
                                         int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(vardecl)) {
    return true;
  }
  VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)node;
  if (decl->symbol == NULL || !TypeContainsAuto(decl->symbol->type) ||
      decl->initializer == NULL) {
    return true;
  }
  if (ASTNodeAny(decl->initializer, NodeIsLambdaWithDependentCapture, NULL)) {
    return true;
  }
  // The deferred `begin`/`end` of a range-for whose range is still undeduced
  // (a generic lambda body cloned with its own `auto` formals still dependent)
  // cannot choose between the array/member/ADL forms yet; the instantiation of
  // the lambda's call operator will deduce the range first.
  if (ASTNodeAny(decl->initializer, NodeIsRangeBoundOfUndeducedRange, NULL)) {
    return true;
  }
  // Earlier clone passes re-analyze the initializer (for example a call whose
  // pack has just been expanded) and mark it analyzed while the variable is
  // still `auto`.  AnalyzeStatement would then keep the placeholder, so a later
  // use such as `Buf(rep)` still has type `auto*` (printed as `*`).
  ASTNodeVisit(decl->initializer, ClearAnalyzedFlagVisitor, 0, NULL);
  node->flags &= ~kASTAnalyzed;
  AnalyzeStatement(node);
  return true;
}

/* `decltype(auto_var)` stays opaque while `auto_var` is undeduced.  After
 * deduction, point that decltype at the instantiated symbol and substitute
 * again so `Hash<decltype(auto_var)>` is the concrete class. */
static bool SeenTypeRecord(Vector* seen, TypeRecord* type) {
  if (seen == NULL || type == NULL) {
    return false;
  }
  for (size_t i = 0; i < seen->length; i++) {
    if (seen->value.p[i] == type) {
      return true;
    }
  }
  return false;
}

static bool TypeContainsDependentDecltype(TypeRecord* type, Vector* seen);

static bool TemplateArgumentContainsDependentDecltype(TemplateArgument* argument,
                                                      Vector* seen) {
  if (argument == NULL) {
    return false;
  }
  if (TypeContainsDependentDecltype(argument->type, seen)) {
    return true;
  }
  if (argument->pack_arguments == NULL) {
    return false;
  }
  for (size_t i = 0; i < argument->pack_arguments->length; i++) {
    if (TemplateArgumentContainsDependentDecltype(
            argument->pack_arguments->value.p[i], seen)) {
      return true;
    }
  }
  return false;
}

static bool TypeContainsDependentDecltype(TypeRecord* type, Vector* seen) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (SeenTypeRecord(seen, current)) {
      return false;
    }
    VectorAppend(seen, current);
    if (TypeDependentOf(current)->dependent_decltype_expr != NULL) {
      return true;
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      if (TemplateArgumentContainsDependentDecltype(
              current->template_arguments->value.p[i], seen)) {
        return true;
      }
    }
  }
  return false;
}

static bool RemapAutoDecltypeIdentifier(ASTNode* node, void* data,
                                        int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol == NULL) {
    return true;
  }
  Symbol* replacement = MapFindPointerKey((Map*)data, id->symbol);
  if (replacement == NULL || replacement->type == NULL ||
      TypeContainsAuto(replacement->type)) {
    return true;
  }
  id->symbol = replacement;
  return true;
}

static void RemapAutoDecltypeSymbols(TypeRecord* type, Map* symbol_map,
                                     Vector* seen);

static void RemapAutoDecltypeArgument(TemplateArgument* argument,
                                      Map* symbol_map, Vector* seen) {
  if (argument == NULL) {
    return;
  }
  RemapAutoDecltypeSymbols(argument->type, symbol_map, seen);
  if (argument->pack_arguments == NULL) {
    return;
  }
  for (size_t i = 0; i < argument->pack_arguments->length; i++) {
    RemapAutoDecltypeArgument(argument->pack_arguments->value.p[i], symbol_map,
                              seen);
  }
}

static void RemapAutoDecltypeSymbols(TypeRecord* type, Map* symbol_map,
                                     Vector* seen) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (SeenTypeRecord(seen, current)) {
      return;
    }
    VectorAppend(seen, current);
    if (TypeDependentOf(current)->dependent_decltype_expr != NULL) {
      ASTNodeVisit(TypeDependentOf(current)->dependent_decltype_expr,
                   RemapAutoDecltypeIdentifier, 0, symbol_map);
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      RemapAutoDecltypeArgument(current->template_arguments->value.p[i],
                                symbol_map, seen);
    }
  }
}

static bool TypeHasDependentDecltype(TypeRecord* type) {
  Vector seen;
  VectorInit(&seen);
  bool found = TypeContainsDependentDecltype(type, &seen);
  VectorDestruct(&seen);
  return found;
}

static bool TypeDecltypeNamesTemplateParameter(TypeRecord* type, Vector* seen);

static bool TemplateArgumentDecltypeNamesTemplateParameter(
    TemplateArgument* argument, Vector* seen) {
  if (argument == NULL) {
    return false;
  }
  if (TypeDecltypeNamesTemplateParameter(argument->type, seen)) {
    return true;
  }
  if (argument->pack_arguments == NULL) {
    return false;
  }
  for (size_t i = 0; i < argument->pack_arguments->length; i++) {
    if (TemplateArgumentDecltypeNamesTemplateParameter(
            argument->pack_arguments->value.p[i], seen)) {
      return true;
    }
  }
  return false;
}

// An alias-id's operand is the alias's own pattern; its recorded arguments
// carry the dependence and are checked instead.
static bool TypeDecltypeNamesTemplateParameter(TypeRecord* type, Vector* seen) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (SeenTypeRecord(seen, current)) {
      return false;
    }
    VectorAppend(seen, current);
    if (TypeDependentOf(current)->dependent_decltype_expr != NULL &&
        !TypeIsDecltypeAliasTemplateId(current) &&
        DependentExpressionContainsTemplateParameter(
            TypeDependentOf(current)->dependent_decltype_expr)) {
      return true;
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      if (TemplateArgumentDecltypeNamesTemplateParameter(
              current->template_arguments->value.p[i], seen)) {
        return true;
      }
    }
  }
  return false;
}

static void InstallResolvedAutoDecltype(TemplateFunctionBodyClone* clone,
                                        TypeRecord** type_slot) {
  if (clone == NULL || type_slot == NULL || *type_slot == NULL ||
      !TypeHasDependentDecltype(*type_slot)) {
    return;
  }
  if (clone->rebase_template_parameter_base > 0) {
    // The cloned body is already in the member template's own parameter
    // space; substituting the class arguments again would bind the member's
    // parameters (renumbered from 0) to the class arguments.
    Vector seen;
    VectorInit(&seen);
    bool dependent = TypeContainsTemplateParameter(*type_slot) ||
                     TypeDecltypeNamesTemplateParameter(*type_slot, &seen);
    VectorDestruct(&seen);
    if (dependent) {
      return;
    }
  }
  Vector seen;
  VectorInit(&seen);
  RemapAutoDecltypeSymbols(*type_slot, &clone->symbol_map, &seen);
  VectorDestruct(&seen);
  TypeRecord* resolved = SubstituteTemplateBodyType(clone, *type_slot);
  if (resolved == NULL || TypeContainsAuto(resolved) ||
      TypeHasDependentDecltype(resolved)) {
    TypeRecordDelete(resolved);
    return;
  }
  TypeRecordDelete(*type_slot);
  *type_slot = resolved;
  TypeRecordIncRef(resolved);
}

static bool ResolveClonedAutoDecltypeVisitor(ASTNode* node, void* data,
                                             int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  TemplateFunctionBodyClone* clone = data;
  // An explicit argument such as f<decltype(local.field)>() is stored on
  // the callee, not in its expression type. Retry it once the local's auto
  // initializer has supplied the receiver type.
  Vector* arguments = ExplicitTemplateArgumentsOf(node);
  for (size_t i = 0; arguments != NULL && i < arguments->length; i++) {
    TemplateArgument* arg = arguments->value.p[i];
    if (arg != NULL && arg->kind == kTemplateParameterType &&
        TypeHasDependentDecltype(arg->type)) {
      arg = TemplateArgumentVectorMutableAt(arguments, i);
      InstallResolvedAutoDecltype(clone, &arg->type);
      node->flags &= ~kASTAnalyzed;
    }
  }
  if (node->op == AST_OP(vardecl)) {
    VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)node;
    if (decl->symbol != NULL && decl->symbol->type != NULL &&
        TypeHasDependentDecltype(decl->symbol->type)) {
      InstallResolvedAutoDecltype(clone, &decl->symbol->type);
      if (decl->symbol->type != NULL) {
        ASTNodeSetType(node, decl->symbol->type);
      }
      node->flags &= ~kASTAnalyzed;
    }
  }
  if (node->type != NULL && TypeHasDependentDecltype(node->type)) {
    InstallResolvedAutoDecltype(clone, &node->type);
    node->flags &= ~kASTAnalyzed;
  }
  return true;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  bool materialized;
  Vector condition_symbols;  // Hidden objects for deferred binding conditions.
} DeferredStructuredBindingContext;

static ASTNode* MaterializeDeferredStructuredBinding(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  if (node == NULL || node->op != AST_OP(structured_binding)) {
    return node;
  }
  DeferredStructuredBindingContext* context = data;
  TemplateFunctionBodyClone* clone = context->clone;
  StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
  if (ClonedStructuredBindingStillDependent(binding)) {
    return node;
  }
  ASTNodeVisit(binding->initializer, ClearAnalyzedFlagVisitor, 0, NULL);
  Symbol* source_condition = binding->condition_symbol;
  context->materialized = true;
  *action = kASTTransformSkipChildren;
  ASTNode* result = SemanticMaterializeClonedStructuredBinding(
      node, &clone->symbol_map, &clone->pack_symbol_map);
  if (source_condition != NULL) {
    Symbol* replacement =
        MapFindPointerKey(&clone->symbol_map, source_condition);
    if (replacement != NULL) {
      VectorAppend(&context->condition_symbols, replacement);
    }
  }
  return result;
}

static ASTNode* ExpandDeferredStructuredBindingPackUse(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)action;
  if (node == NULL) {
    return NULL;
  }
  DeferredStructuredBindingContext* context = data;
  TemplateFunctionBodyClone* clone = context->clone;
  if (node->op == AST_OP(pack_index)) {
    return FoldClonedPackIndex(clone, node);
  }
  if ((node->flags & kASTFoldExpression) != 0) {
    return ExpandClonedFoldExpression(clone, node);
  }
  if (node->op == AST_OP(sizeof)) {
    SizeofASTNode* sizeof_node = (SizeofASTNode*)node;
    if (sizeof_node->is_pack_size && sizeof_node->expr != NULL &&
        sizeof_node->expr->op == AST_OP(identifier)) {
      Symbol* pack = ((IdentifierASTNode*)sizeof_node->expr)->symbol;
      Vector* replacements =
          MapFindPointerKey(&clone->pack_symbol_map, pack);
      if (replacements != NULL) {
        return NewIntConstantASTNode((int64_t)replacements->length,
                                     NewSizeTypeRecord(), node->location);
      }
    }
  }
  bool expanded_call = ExpandClonedCallPackActuals(clone, node);
  ExpandClonedBracedInitializerPackElements(clone, node);
  if (expanded_call) {
    ASTNodeVisit(node, ClearAnalyzedFlagVisitor, 0, NULL);
  }
  return node;
}

static bool NodeNamesDeferredBindingCondition(ASTNode* node, void* data) {
  if (node == NULL || node->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  Vector* condition_symbols = data;
  for (size_t i = 0; i < condition_symbols->length; i++) {
    if (condition_symbols->value.p[i] == symbol) {
      return true;
    }
  }
  return false;
}

typedef struct {
  TemplateFunctionBodyClone* clone;
  bool materialized;
} DeferredExpansionContext;

static ASTNode* MaterializeDeferredExpansionStatement(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  if (node == NULL || node->op != AST_OP(expansion_for)) {
    return node;
  }
  DeferredExpansionContext* context = data;
  TemplateFunctionBodyClone* clone = context->clone;
  ExpansionStatementASTNode* expansion = (ExpansionStatementASTNode*)node;
  if (ExpansionStatementIsDependent(expansion, &clone->symbol_map,
                                      &clone->pack_symbol_map)) {
    return node;
  }
  if (expansion->init_stmt != NULL) {
    ASTNodeVisit(expansion->init_stmt, ClearAnalyzedFlagVisitor, 0, NULL);
  }
  if (expansion->initializer != NULL) {
    ASTNodeVisit(expansion->initializer, ClearAnalyzedFlagVisitor, 0, NULL);
  }
  if (expansion->stmt != NULL) {
    ASTNodeVisit(expansion->stmt, ClearAnalyzedFlagVisitor, 0, NULL);
  }
  context->materialized = true;
  *action = kASTTransformSkipChildren;
  return SemanticMaterializeExpansionStatement(
      expansion, &clone->symbol_map, &clone->pack_symbol_map);
}

static ASTNode* ReanalyzeDeferredStructuredBindingCondition(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  DeferredStructuredBindingContext* context = data;
  ASTNode* condition = NULL;
  if (node != NULL && node->op == AST_OP(if)) {
    condition = ((IfStatementASTNode*)node)->cond;
  } else if (node != NULL && node->op == AST_OP(while)) {
    condition = ((CombinedStatementASTNode*)node)->cond;
  } else if (node != NULL && node->op == AST_OP(switch)) {
    condition = ((SwitchStatementASTNode*)node)->expr;
  }
  if (condition == NULL ||
      !ASTNodeAny(condition, NodeNamesDeferredBindingCondition,
                  &context->condition_symbols)) {
    return node;
  }
  ASTNodeVisit(node, ClearAnalyzedFlagVisitor, 0, NULL);
  if (node->op == AST_OP(switch)) {
    SwitchStatementASTNode* switch_node = (SwitchStatementASTNode*)node;
    VectorClear(&switch_node->cases);
    switch_node->default_node = NULL;
  }
  *action = kASTTransformSkipChildren;
  AnalyzeStatement(node);
  return node;
}

static bool RefreshClonedIdentifierTypeVisitor(ASTNode* node, void* data,
                                                int child_id,
                                                VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  if (symbol != NULL && symbol->type != NULL &&
      !TypeContainsAuto(symbol->type) &&
      (node->type == NULL || TypeContainsAuto(node->type))) {
    ASTNodeSetType(node, symbol->type);
    node->flags &= ~kASTAnalyzed;
    if (node->parent != NULL && node->parent->op == AST_OP(call) &&
        ((VectorASTNode*)node->parent)->left == node) {
      node->parent->flags |= kASTDependentFunctorCall;
      node->parent->flags &= ~kASTAnalyzed;
    }
  }
  return true;
}

static bool RefreshClonedCXXNewMetadataVisitor(ASTNode* node, void* data,
                                                int child_id,
                                                VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPostChildren || node == NULL ||
      node->op != AST_OP(cast) ||
      (node->flags & kASTCXXNewExpression) == 0) {
    return true;
  }
  CastASTNode* cast = (CastASTNode*)node;
  if (cast->expr == NULL || cast->expr->op != AST_OP(call)) {
    return true;
  }
  VectorASTNode* allocation = (VectorASTNode*)cast->expr;
  if (allocation->children == NULL || allocation->children->length != 2 ||
      allocation->children->value.p[1] == NULL) {
    node->flags &= ~kASTCXXPlacementNew;
    return true;
  }
  ASTNode* placement = allocation->children->value.p[1];
  if (TypeIsPointer(placement->type)) {
    node->flags |= kASTCXXPlacementNew;
  } else {
    node->flags &= ~kASTCXXPlacementNew;
  }
  return true;
}

typedef struct {
  ASTNode* root;          // The new-expression's stmt_expr.
  CastASTNode* new_cast;  // Its allocation, once found.
} ClonedNewDeallocationRebind;

static bool NodeIsDirectlyInStmtExpr(ASTNode* node, ASTNode* root) {
  for (ASTNode* p = node->parent; p != NULL; p = p->parent) {
    if (p == root) return true;
    if (p->op == AST_OP(stmt_expr)) return false;
  }
  return false;
}

static bool FindClonedNewCastVisitor(ASTNode* node, void* data, int child_id,
                                     VisitorMode mode) {
  (void)child_id;
  ClonedNewDeallocationRebind* rebind = data;
  if (mode != kVisitPreChildren || rebind->new_cast != NULL ||
      node->op != AST_OP(cast) ||
      (node->flags & kASTCXXNewExpression) == 0 ||
      !NodeIsDirectlyInStmtExpr(node, rebind->root)) {
    return true;
  }
  rebind->new_cast = (CastASTNode*)node;
  return true;
}

static bool NodeIsInCleanupOnlyStatement(ASTNode* node, ASTNode* root) {
  for (ASTNode* p = node; p != NULL && p != root; p = p->parent) {
    if ((p->flags & kASTEHCleanupOnly) != 0) return true;
  }
  return false;
}

static bool RebindClonedCleanupDeallocationVisitor(ASTNode* node, void* data,
                                                   int child_id,
                                                   VisitorMode mode) {
  (void)child_id;
  ClonedNewDeallocationRebind* rebind = data;
  if (mode != kVisitPreChildren || node->op != AST_OP(call) ||
      !NodeIsDirectlyInStmtExpr(node, rebind->root) ||
      !NodeIsInCleanupOnlyStatement(node, rebind->root)) {
    return true;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL || call->left->op != AST_OP(identifier)) {
    return true;
  }
  IdentifierASTNode* callee = (IdentifierASTNode*)call->left;
  if (callee->symbol == NULL || callee->symbol->name.value == NULL) {
    return true;
  }
  const char* name = callee->symbol->name.value;
  if (strcmp(name, "operator delete") != 0 &&
      strcmp(name, "operator delete[]") != 0) {
    return true;
  }
  Symbol* member = CXXClassUsualAllocationFunction(
      rebind->new_cast->cast_type->next, name);
  if (member != NULL) {
    callee->symbol = member;
  }
  return true;
}

// A new-expression whose allocated type was dependent frees its storage on
// throw with a deallocation function chosen before T was known.  Once the
// allocation resolved to the class's own operator new, use the class's
// operator delete to match.
static bool RebindClonedNewDeallocationVisitor(ASTNode* node, void* data,
                                               int child_id,
                                               VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPostChildren || node->op != AST_OP(stmt_expr)) {
    return true;
  }
  ClonedNewDeallocationRebind rebind = {node, NULL};
  ASTNodeVisit(node, FindClonedNewCastVisitor, 0, &rebind);
  if (rebind.new_cast == NULL || rebind.new_cast->global_scope_new ||
      rebind.new_cast->cast_type == NULL ||
      !TypeIsPointer(rebind.new_cast->cast_type) ||
      rebind.new_cast->expr == NULL ||
      rebind.new_cast->expr->op != AST_OP(call)) {
    return true;
  }
  VectorASTNode* allocation = (VectorASTNode*)rebind.new_cast->expr;
  if (allocation->left == NULL || allocation->left->op != AST_OP(identifier)) {
    return true;
  }
  Symbol* allocator = ((IdentifierASTNode*)allocation->left)->symbol;
  bool is_array = (rebind.new_cast->base.flags & kASTCXXArrayNew) != 0;
  if (allocator == NULL ||
      allocator != CXXClassUsualAllocationFunction(
                       rebind.new_cast->cast_type->next,
                       is_array ? "operator new[]" : "operator new")) {
    return true;
  }
  ASTNodeVisit(node, RebindClonedCleanupDeallocationVisitor, 0, &rebind);
  return true;
}

static bool RebindClonedDesignatorMemberVisitor(ASTNode* node, void* data,
                                                int child_id,
                                                VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(designated_init) || node->parent == NULL ||
      node->parent->op != AST_OP(braced_init) ||
      !TypeIsStructOrUnion(node->parent->type)) {
    return true;
  }
  DesignatedInitializerASTNode* initializer =
      (DesignatedInitializerASTNode*)node;
  TypeRecord* aggregate_type = node->parent->type;
  for (size_t i = 0; initializer->designators != NULL &&
                     i < initializer->designators->length; i++) {
    Designator* designator = initializer->designators->value.p[i];
    if (designator == NULL || !TypeIsStructOrUnion(aggregate_type) ||
        aggregate_type->info.struct_info == NULL) {
      break;
    }
    if (designator->designator_type == kDesignatorBase) {
      CXXBaseSpecifier* concrete_base = NULL;
      for (size_t j = 0;
           j < aggregate_type->info.struct_info->bases.length; j++) {
        CXXBaseSpecifier* candidate =
            aggregate_type->info.struct_info->bases.value.p[j];
        if (candidate != NULL && candidate->type != NULL &&
            designator->type != NULL &&
            TypeEqual(candidate->type, designator->type)) {
          concrete_base = candidate;
          break;
        }
      }
      if (concrete_base == NULL) {
        break;
      }
      designator->value.base = concrete_base;
      designator->base_byte_offset = concrete_base->byte_offset;
      aggregate_type = concrete_base->type;
      continue;
    }
    if (designator->designator_type != kDesignatorStruct ||
        !designator->is_resolved_member ||
        designator->value.struct_member == NULL ||
        designator->value.struct_member->symbol == NULL) {
      break;
    }
    const char* name =
        designator->value.struct_member->symbol->name.value;
    StructMember* concrete =
        FindStructMemberByName(aggregate_type->info.struct_info, name);
    if (concrete == NULL || concrete->symbol == NULL) {
      break;
    }
    designator->value.struct_member = concrete;
    aggregate_type = concrete->symbol->type;
  }
  return true;
}

/* Clone the body of function template `from` into the concrete instantiation
 * `to`, substituting template arguments `args`. First builds the original->
 * clone symbol map (mapping each generic formal to its instantiated formal, and
 * each parameter pack to the vector of its expanded formals), then clones the
 * AST via CloneTemplateFunctionBodyNode and runs the post-clone reanalysis
 * passes (pack-element rewrites, nested template-call instantiation, and
 * dependent/constructor call re-resolution). Returns the new body. */
/* The primary member template still numbers enclosing parameters first
 * (`H` at 0, `T` at 1).  Some callers pass only the member arguments.  Prepend
 * the specialization's class arguments so `H::combine` resolves on `H` rather
 * than on the first function argument. */
static Vector* AbsoluteMemberTemplateBodyArguments(TypeParser* parser,
                                                   TypeRecord* from,
                                                   TypeRecord* to,
                                                   Vector* args) {
  if (from == NULL || to == NULL || args == NULL || !TypeIsFunction(from) ||
      !TypeIsFunction(to) ||
      FunctionExtraOf(&from->info.function)->template_parameter_base <= 0) {
    return NULL;
  }
  int base = FunctionExtraOf(&from->info.function)->template_parameter_base;
  bool names_enclosing = false;
  for (size_t i = 0; i < from->info.function.prototype.length; i++) {
    Symbol* formal = from->info.function.prototype.value.p[i];
    int index =
        formal != NULL ? FirstTemplateParameterIndexInType(formal->type) : -1;
    if (index >= 0 && index < base) {
      names_enclosing = true;
      break;
    }
  }
  // The signature can omit every class parameter while the body still uses a
  // member-template parameter whose absolute index follows them.  This occurs
  // for a nested lambda capture in `Outer<T>::f<U>`: passing only `[U]` would
  // substitute U's index with nothing (or with the wrong argument).  A body
  // index beyond the supplied own-argument vector proves that its enclosing
  // prefix is still required.
  if (!names_enclosing &&
      MaxTemplateParameterIndexInFunctionBody(
          FunctionTemplateCloneSourceBody(from)) >= (int)args->length) {
    names_enclosing = true;
  }
  if (!names_enclosing) {
    return NULL;
  }
  return PrependMemberFunctionEnclosingArguments(
      parser != NULL ? parser->syntax : NULL, to->info.function.symbol, args,
      /*keep_existing_prefix=*/true);
}

static ASTNode* CloneTemplateFunctionBodyImpl(TypeParser* parser,
                                              TypeRecord* from,
                                              TypeRecord* to,
                                              Vector* args);

ASTNode* CloneTemplateFunctionBody(TypeParser* parser,
                                          TypeRecord* from,
                                          TypeRecord* to,
                                          Vector* args) {
  if (parser == NULL) {
    return CloneTemplateFunctionBodyImpl(parser, from, to, args);
  }
  Symbol* saved_source = parser->body_clone_source_function;
  Symbol* saved_target = parser->body_clone_target_function;
  parser->body_clone_source_function =
      from != NULL ? from->info.function.symbol : NULL;
  parser->body_clone_target_function =
      to != NULL ? to->info.function.symbol : NULL;
  ASTNode* body = CloneTemplateFunctionBodyImpl(parser, from, to, args);
  parser->body_clone_source_function = saved_source;
  parser->body_clone_target_function = saved_target;
  return body;
}

static ASTNode* CloneTemplateFunctionBodyImpl(TypeParser* parser,
                                              TypeRecord* from,
                                              TypeRecord* to,
                                              Vector* args) {
  ASTNode* from_body = FunctionTemplateCloneSourceBody(from);
  if (from == NULL || to == NULL || from_body == NULL) {
    return NULL;
  }
  to->info.function.body_had_parse_errors =
      from->info.function.body_had_parse_errors;
  Vector* owned_args =
      AbsoluteMemberTemplateBodyArguments(parser, from, to, args);
  if (owned_args != NULL) {
    args = owned_args;
  }
  TemplateFunctionBodyClone clone;
  MapInitForPointerKeys(&clone.symbol_map);
  MapInitForPointerKeys(&clone.pack_symbol_map);
  clone.parser = parser;
  clone.args = args;
  clone.from_func = from;
  clone.to_func = to;
  clone.rebase_template_parameter_base =
      FunctionExtraOf(&from->info.function)->template_parameter_base;
  clone.from_owner = CloneFunctionMemberOwner(from);
  clone.to_owner = CloneFunctionMemberOwner(to);
  // `Init<Arg>` in `MB<T>::VP<M, B>` numbers `[T, M, B, Arg]`.  Cloned into
  // `MB<int>::VP`, still a template, it numbers `[M, B, Arg]`: only `T` is
  // bound, so `M` and `B` move down with `Arg` rather than `Arg` alone.  The
  // same holds when a generic lambda inside `C<U>::f<T, Args...>` is rebased
  // onto `[U]` while `f` is still a template: `to_base` holds `[T, Args...]`.
  int to_base = FunctionExtraOf(&to->info.function)->template_parameter_base;
  if (to_base > 0 && to_base < clone.rebase_template_parameter_base &&
      ((clone.to_owner != NULL && clone.to_owner->is_template) ||
       (clone.to_owner != NULL && clone.to_owner->tag_symbol != NULL &&
        clone.to_owner->tag_symbol->flags.invented))) {
    clone.rebase_template_parameter_base -= to_base;
  }
  clone.substitution_source =
      clone.from_owner != NULL && clone.to_owner != NULL
          ? clone.from_owner
          : parser->template_substitution_source;
  clone.substitution_target =
      clone.from_owner != NULL && clone.to_owner != NULL
          ? clone.to_owner
          : parser->template_substitution_target;
  size_t to_index = 0;
  for (size_t i = 0; i < from->info.function.prototype.length; i++) {
    Symbol* from_formal = from->info.function.prototype.value.p[i];
    if (from_formal == NULL) {
      continue;
    }
    if (from_formal->flags.is_parameter_pack) {
      int pack_index = -1;
      size_t pack_length = 0;
      bool found_pack = FindPackExpansionInType(from_formal->type, args,
                                                &pack_index, &pack_length);
      TemplateArgument* pack =
          found_pack && pack_index >= 0 && (size_t)pack_index < args->length
              ? args->value.p[pack_index]
              : NULL;
      bool expandable = pack != NULL && pack->pack_arguments != NULL;
      if (!expandable) {
        // The pack's argument is not part of this clone's `args`, so it belongs
        // to an outer/nested template that is not being instantiated here (e.g.
        // a member function template's own pack while its enclosing class
        // template is instantiated).  Map it 1:1 to the corresponding still-pack
        // formal in `to` so the pack expansion in the body is preserved verbatim
        // for the later member-template instantiation instead of being expanded
        // to an empty sequence.
        if (to_index < to->info.function.prototype.length) {
          Symbol* replacement =
              to->info.function.prototype.value.p[to_index++];
          if (replacement != NULL &&
              !TypeContainsTemplateParameter(replacement->type)) {
            replacement->flags.is_parameter_pack = false;
            Vector* replacements = NewVector();
            VectorAppend(replacements, replacement);
            MapKeyValue kv;
            kv.key.p = from_formal;
            kv.value.p = replacements;
            MapInsert(&clone.pack_symbol_map, kv);
            continue;
          }
          MapKeyValue kv;
          kv.key.p = from_formal;
          kv.value.p = replacement;
          MapInsert(&clone.symbol_map, kv);
        }
        continue;
      }
      if (pack_length == 0) {
        pack_length = pack->pack_arguments->length;
      }
      Vector* replacements = NewVector();
      for (size_t j = 0;
           j < pack_length && to_index < to->info.function.prototype.length;
           j++) {
        Symbol* replacement =
            to->info.function.prototype.value.p[to_index++];
        VectorAppend(replacements, replacement);
      }
      MapKeyValue kv;
      kv.key.p = from_formal;
      kv.value.p = replacements;
      MapInsert(&clone.pack_symbol_map, kv);
      continue;
    }
    if (to_index >= to->info.function.prototype.length) {
      break;
    }
    MapKeyValue kv;
    kv.key.p = from_formal;
    kv.value.p = to->info.function.prototype.value.p[to_index++];
    MapInsert(&clone.symbol_map, kv);
  }
  // Make self-type references inside the body (the injected-class-name used as a
  // local variable's type, a `static_cast<T&&>` target, etc.) resolve to *this*
  // instantiation rather than the generic primary template.  The deferred body
  // clone runs long after InstantiateTemplateMemberFunction restored these, so
  // re-establish the source->target struct mapping that
  // SubstituteTemplateParameters consults; otherwise such types stay generic and
  // member calls (e.g. the move ctor/assignment used by `swap`) target an
  // unemitted, generic-mangled symbol.
  Struct* saved_access_context = compiler->current_class_access_context;
  TypeRecord* saved_function = compiler->current_function;
  compiler->current_function = to;
  TypeSubstitutionScope substitution = TypeParserPushTemplateSubstitution(
      parser, clone.substitution_source, clone.substitution_target);
  if (clone.from_owner != NULL && clone.to_owner != NULL) {
    compiler->current_class_access_context = clone.to_owner;
  }
  AddOwnerMemberSymbolMappings(&clone);
  // Default arguments live on the function prototype rather than in the body,
  // but they can contain the same dependent member aliases as the body (for
  // example `key_compare()` and `allocator_type()` on a class-template
  // constructor).  Re-clone them with the owner/source mappings instead of
  // retaining the identity clone made while the prototype was built.
  //
  // This clone also runs for every member function template while the
  // enclosing class is instantiated, before any call.  The expression still
  // has to be rewritten onto that specialization (`allocator_type()` must name
  // the concrete allocator, not a default template argument of the member
  // template).  It must not be type-checked yet: [temp.inst] instantiates a
  // default argument only when a call uses it, and checking `allocator_type()`
  // here rejects a specialization whose allocator is not default-constructible
  // even when every call supplies an allocator.
  bool defer_default_argument_analysis =
      parser != NULL && parser->substituting_enclosing_template_arguments_only;
  for (size_t i = 0; i < from->info.function.prototype.length; i++) {
    Symbol* from_formal = from->info.function.prototype.value.p[i];
    if (from_formal == NULL ||
        SymbolExtraOf(from_formal)->default_argument == NULL ||
        from_formal->flags.is_parameter_pack) {
      continue;
    }
    Symbol* to_formal = MapFindPointerKey(&clone.symbol_map, from_formal);
    if (to_formal == NULL) {
      continue;
    }
    ASTNode* default_argument =
        ASTNodeClone(SymbolExtraOf(from_formal)->default_argument,
                     CloneTemplateFunctionBodyNode, &clone, NULL);
    default_argument = ASTNodeVisitAndTransform(
        default_argument, ReanalyzeClonedDependentFunctorCall, NULL);
    if (!defer_default_argument_analysis) {
      default_argument = ASTNodeVisitAndTransform(
          default_argument, ReanalyzeClonedResolvedCall, &clone);
    }
    ASTNodeDelete(SymbolExtraOf(to_formal)->default_argument);
    SymbolMutableExtra(to_formal)->default_argument = default_argument;
  }
  if (to->info.function.extra != NULL) {
    VectorDestructWithContents(&to->info.function.extra->contract_assertions,
                               (VectorElementDestructor)ContractAssertionDelete,
                               /*free_element=*/false);
    VectorInit(&to->info.function.extra->contract_assertions);
  }
  for (size_t i = 0;
       i < FunctionExtraOf(&from->info.function)->contract_assertions.length;
       i++) {
    ContractAssertion* source =
        FunctionExtraOf(&from->info.function)->contract_assertions.value.p[i];
    Symbol* result_binding = NULL;
    if (source->result_binding != NULL) {
      result_binding =
          NewSymbol(source->result_binding->name.value,
                    source->result_binding->type,
                    source->result_binding->storage);
      result_binding->flags = source->result_binding->flags;
      result_binding->location = source->result_binding->location;
      MapKeyValue kv;
      kv.key.p = source->result_binding;
      kv.value.p = result_binding;
      MapInsert(&clone.symbol_map, kv);
    }
    ASTNode* predicate =
        ASTNodeClone(source->predicate, CloneTemplateFunctionBodyNode,
                     &clone, NULL);
    predicate = ASTNodeVisitAndTransform(
        predicate, ReanalyzeClonedDependentFunctorCall, NULL);
    predicate = ASTNodeVisitAndTransform(
        predicate, ReanalyzeClonedResolvedCall, &clone);
    Vector attrs = {0};
    AttributeListClone(&attrs, &source->attributes);
    VectorAppend(&FunctionMutableExtra(&to->info.function)->contract_assertions,
                 NewContractAssertion(source->kind, predicate, result_binding,
                                      &attrs, source->location));
  }
  if (!from->info.function.has_constexpr_if &&
      !from->info.function.constexpr_if_checked) {
    from->info.function.has_constexpr_if =
        ASTNodeAny(from_body, IsConstexprIfNode, NULL);
    from->info.function.constexpr_if_checked = true;
  }
  ASTNode* body;
  if (from->info.function.has_constexpr_if) {
    ASTNode* clone_source =
        ASTNodeClone(from_body, IdentityCloneNode, NULL, NULL);
    clone_source = ASTNodeVisitAndTransform(
        clone_source, PruneConstexprIfBeforeBodyClone, &clone);
    clone_source = ASTNodeVisitAndTransform(
        clone_source, PruneStatementsAfterUnconditionalReturn, NULL);
    body = ASTNodeClone(clone_source, CloneTemplateFunctionBodyNode,
                        &clone, NULL);
    ASTNodeDelete(clone_source);
  } else {
    body = ASTNodeClone(from_body, CloneTemplateFunctionBodyNode, &clone, NULL);
  }
  ASTNodeVisit(body, RebindClonedLocalIdentifierVisitor, 0, &clone);
  ASTNodeVisit(body, RebindClonedConcreteMemberAccessVisitor, 0, &clone);
  ASTNodeVisit(body, RebindClonedLoweredDependentMemberCallVisitor, 0, NULL);
  ASTNodeVisit(body, RebindClonedDesignatorMemberVisitor, 0, NULL);
  // Drop discarded `if constexpr` branches (whose condition the clone above has
  // already folded to a constant) before the re-analysis passes can walk them.
  body = StatementPruneConstexprIfTree(body);
  body = ASTNodeVisitAndTransform(body, PruneStatementsAfterUnconditionalReturn,
                                  NULL);
  if (CloneProducesMemberTemplate(&clone)) {
    // When rebasing a member function template onto an enclosing class
    // specialization, the member template itself has not been called or passed
    // SFINAE yet (`copy_array<T>` enabled only for copy-constructible `Type`).
    // Defer semantic re-analysis until a concrete specialization of the member
    // template is instantiated.
    ASTNodeVisit(body, RefreshClonedIdentifierTypeVisitor, 0, NULL);
    compiler->current_function = saved_function;
    TypeParserPopTemplateSubstitution(&substitution);
    compiler->current_class_access_context = saved_access_context;
    MapDestructWithContents(&clone.pack_symbol_map, DeleteMappedVector);
    MapDestruct(&clone.symbol_map);
    if (owned_args != NULL) {
      VectorDeleteWithContents(owned_args,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
    }
    return body;
  }
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedDependentFunctorCall,
                                  NULL);
  ASTNodeVisit(body, ReplaceSingleElementPackIdentifierVisitor, 0, &clone);
  ASTNodeVisit(body, InstantiateClonedFunctionTemplateCallVisitor, 0, &clone);
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedDependentFunctorCall,
                                  NULL);
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedDependentFunctorCall,
                                  NULL);
  ASTNodeVisit(body, RefreshClonedIdentifierTypeVisitor, 0, NULL);
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedResolvedCall, &clone);
  body = ASTNodeVisitAndTransform(body, RebuildClonedCallResultConversion,
                                  NULL);
  ASTNodeVisit(body, MarkClonedCastForReanalysis, 0, NULL);
  ASTNodeVisit(body, DeduceClonedAutoLocalVisitor, 0, NULL);
  ASTNodeVisit(body, ResolveClonedAutoDecltypeVisitor, 0, &clone);
  ASTNodeVisit(body, RefreshClonedIdentifierTypeVisitor, 0, NULL);
  // Constructor calls whose arguments were still `auto` were left unresolved
  // above.  The placeholders are concrete now.
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedDependentFunctorCall,
                                  NULL);
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedResolvedCall, &clone);
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedUntypedExpression, NULL);
  // Member access on a just-deduced `auto` (`p.second`) is concrete only after
  // the untyped-expression pass.  Calls that used that access (`duration_cast`)
  // were left dependent and can resolve now.
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedDependentFunctorCall,
                                  NULL);
  body = ASTNodeVisitAndTransform(body, ReanalyzeClonedResolvedCall, &clone);
  // `const auto n = duration_cast<D>(p.second)` could not be deduced until
  // `p.second` and the call were concrete.  Re-run deduction so the class
  // initializer is lowered to a braced constructor call.
  ASTNodeVisit(body, DeduceClonedAutoLocalVisitor, 0, NULL);
  ASTNodeVisit(body, ResolveClonedAutoDecltypeVisitor, 0, &clone);
  ASTNodeVisit(body, RefreshClonedIdentifierTypeVisitor, 0, NULL);
  DeferredStructuredBindingContext deferred_binding = {
      .clone = &clone, .materialized = false};
  VectorInit(&deferred_binding.condition_symbols);
  body = ASTNodeVisitAndTransform(
      body, MaterializeDeferredStructuredBinding, &deferred_binding);
  if (deferred_binding.materialized) {
    RewriteTemplateBodyIdentifiers(body, &clone.symbol_map);
    body = ASTNodeVisitAndTransform(
        body, ExpandDeferredStructuredBindingPackUse, &deferred_binding);
    ASTNodeVisit(body, DeduceClonedAutoLocalVisitor, 0, NULL);
  ASTNodeVisit(body, ResolveClonedAutoDecltypeVisitor, 0, &clone);
    ASTNodeVisit(body, RefreshClonedIdentifierTypeVisitor, 0, NULL);
    body =
        ASTNodeVisitAndTransform(body, ReanalyzeClonedUntypedExpression, NULL);
    body = ASTNodeVisitAndTransform(
        body, ReanalyzeDeferredStructuredBindingCondition, &deferred_binding);
  }
  DeferredExpansionContext deferred_expansion = {.clone = &clone,
                                                 .materialized = false};
  body = ASTNodeVisitAndTransform(
      body, MaterializeDeferredExpansionStatement, &deferred_expansion);
  if (deferred_expansion.materialized) {
    ASTNodeVisit(body, ClearAnalyzedFlagVisitor, 0, NULL);
    ASTNodeVisit(body, DeduceClonedAutoLocalVisitor, 0, NULL);
  ASTNodeVisit(body, ResolveClonedAutoDecltypeVisitor, 0, &clone);
    ASTNodeVisit(body, RefreshClonedIdentifierTypeVisitor, 0, NULL);
    body =
        ASTNodeVisitAndTransform(body, ReanalyzeClonedUntypedExpression, NULL);
    to->info.function.body = body;
    AnalyzeStatement(body);
  }
  VectorDestruct(&deferred_binding.condition_symbols);
  body = ASTNodeVisitAndTransform(body, RebuildClonedCallResultConversion,
                                  NULL);
  body = ASTNodeVisitAndTransform(
      body, NormalizeClonedPointerDifferenceScale, NULL);
  ASTNodeVisit(body, RefreshClonedCXXNewMetadataVisitor, 0, NULL);
  ASTNodeVisit(body, RebindClonedNewDeallocationVisitor, 0, NULL);
  compiler->current_function = saved_function;
  TypeParserPopTemplateSubstitution(&substitution);
  compiler->current_class_access_context = saved_access_context;
  MapDestructWithContents(&clone.pack_symbol_map, DeleteMappedVector);
  MapDestruct(&clone.symbol_map);
  if (owned_args != NULL) {
    VectorDeleteWithContents(owned_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  return body;
}

/* True if a template instantiation with the given mangled asm name is already
 * queued for emission, so it is not instantiated/emitted twice. */
bool PendingTemplateInstantiationHasAsmName(const char* asm_name) {
  return CompilerPendingTemplateInstantiationHasAsmName(asm_name);
}

static void PrepareConstructorPreambleClone(TemplateFunctionBodyClone* clone,
                                            TypeParser* parser,
                                            TypeRecord* from_func,
                                            Struct* source_owner,
                                            TypeRecord* func, Vector* args,
                                            bool args_include_enclosing) {
  MapInitForPointerKeys(&clone->symbol_map);
  MapInitForPointerKeys(&clone->pack_symbol_map);
  clone->parser = parser;
  clone->args = args;
  clone->from_func = from_func;
  clone->to_func = func;
  clone->rebase_template_parameter_base =
      !args_include_enclosing && from_func != NULL && TypeIsFunction(from_func)
          ? FunctionExtraOf(&from_func->info.function)->template_parameter_base
          : 0;
  clone->from_owner = source_owner != NULL ? source_owner
                                           : CloneFunctionMemberOwner(from_func);
  clone->to_owner = TypeIsFunction(func) ? func->info.function.cxx_member_owner
                                        : NULL;
  clone->substitution_source =
      clone->from_owner != NULL && clone->to_owner != NULL
          ? clone->from_owner
          : parser->template_substitution_source;
  clone->substitution_target =
      clone->from_owner != NULL && clone->to_owner != NULL
          ? clone->to_owner
          : parser->template_substitution_target;
  if (from_func != NULL && TypeIsFunction(from_func) && TypeIsFunction(func)) {
    size_t to_index = 0;
    for (size_t i = 0; i < from_func->info.function.prototype.length; i++) {
      Symbol* from_formal = from_func->info.function.prototype.value.p[i];
      if (from_formal == NULL) {
        continue;
      }
      if (from_formal->flags.is_parameter_pack) {
        int pack_index = -1;
        size_t pack_length = 0;
        bool found_pack = FindPackExpansionInType(from_formal->type, args,
                                                  &pack_index, &pack_length);
        TemplateArgument* pack =
            found_pack && pack_index >= 0 && (size_t)pack_index < args->length
                ? args->value.p[pack_index]
                : NULL;
        bool expandable = pack != NULL && pack->pack_arguments != NULL;
        if (!expandable) {
          if (to_index < func->info.function.prototype.length) {
            MapKeyValue kv;
            kv.key.p = from_formal;
            kv.value.p = func->info.function.prototype.value.p[to_index++];
            MapInsert(&clone->symbol_map, kv);
          }
          continue;
        }
        if (pack_length == 0) {
          pack_length = pack->pack_arguments->length;
        }
        Vector* replacements = NewVector();
        for (size_t j = 0; j < pack_length &&
                           to_index < func->info.function.prototype.length;
             j++) {
          VectorAppend(replacements,
                       func->info.function.prototype.value.p[to_index++]);
        }
        MapKeyValue kv;
        kv.key.p = from_formal;
        kv.value.p = replacements;
        MapInsert(&clone->pack_symbol_map, kv);
        continue;
      }
      if (to_index >= func->info.function.prototype.length) {
        break;
      }
      Symbol* to_formal = func->info.function.prototype.value.p[to_index++];
      MapKeyValue kv;
      kv.key.p = from_formal;
      kv.value.p = to_formal;
      MapInsert(&clone->symbol_map, kv);
    }
  }
  AddOwnerMemberSymbolMappings(clone);
}

/* `: array{pack...}` is parsed as one actual.  The array member initializer
 * then assigns that pattern to element 0.  Expand it into one actual per
 * concrete element before that lowering. */
static void ExpandConstructorInitializerActualPacks(
    TemplateFunctionBodyClone* clone, Vector* actuals,
    bool mem_initializer_is_pack_expansion) {
  if (clone == NULL || actuals == NULL) {
    return;
  }
  if (mem_initializer_is_pack_expansion) {
    return;
  }
  Vector* expanded = NewVector();
  for (size_t i = 0; i < actuals->length; i++) {
    ASTNode* actual = actuals->value.p[i];
    if (actual != NULL && actual->op == AST_OP(braced_init)) {
      ExpandClonedBracedInitializerPackElements(clone, actual);
    }
    if (actual == NULL || (actual->flags & kASTPackExpansion) == 0) {
      if (actual != NULL) {
        VectorAppend(expanded, actual);
      }
      continue;
    }
    bool multiple_packs = false;
    Symbol* pack =
        PackExpansionExpressionSymbol(clone, actual, &multiple_packs);
    if (multiple_packs) {
      SyntaxError(clone->parser->syntax,
                  "pack expansion argument packs have different lengths");
    }
    Vector* replacements =
        pack != NULL ? MapFindPointerKey(&clone->pack_symbol_map, pack)
                     : NULL;
    if (replacements == NULL) {
      VectorAppend(expanded, actual);
      continue;
    }
    for (size_t j = 0; j < replacements->length; j++) {
      ASTNode* piece = ClonePackExpansionPattern(
          clone, actual, pack, replacements->value.p[j], j);
      piece->flags &= ~kASTPackExpansion;
      piece->parent = NULL;
      VectorAppend(expanded, piece);
    }
    ASTNodeDelete(actual);
  }
  actuals->length = 0;
  for (size_t i = 0; i < expanded->length; i++) {
    VectorAppend(actuals, expanded->value.p[i]);
  }
  VectorDelete(expanded);
}

static void ReplaceClonedConstructorVPtrStores(TypeRecord* func) {
  CompoundStatementASTNode* body =
      (CompoundStatementASTNode*)func->info.function.body;
  size_t first = 0;
  size_t count =
      SyntaxReplaceCXXVPtrInitializers(func, body->statements, &first);
  if (count == 0) {
    return;
  }
  TypeRecord* saved_function = compiler->current_function;
  compiler->current_function = func;
  for (size_t i = first; i < first + count; i++) {
    ASTNode* stmt = body->statements->value.p[i];
    stmt->parent = &body->base;
    AnalyzeStatement(stmt);
  }
  compiler->current_function = saved_function;
}

void SyntaxInsertClonedTemplateConstructorPreamble(TypeParser* parser,
                                                    Symbol* template_definition,
                                                    Symbol* symbol,
                                                    Vector* args) {
  if (symbol == NULL || symbol->type == NULL ||
      !symbol->type->info.function.is_constructor ||
      symbol->type->info.function.body == NULL ||
      symbol->type->info.function.body->op != AST_OP(compound)) {
    return;
  }
  CXXConstructorInitList* stored =
      FindTemplateConstructorInitializers(template_definition);
  if (stored == NULL) {
    // An out-of-class definition was parsed with its whole preamble, so the
    // clone's __vptr stores still name the pattern's vtables.
    ReplaceClonedConstructorVPtrStores(symbol->type);
    return;
  }
  CXXConstructorInitList* initializers =
      SyntaxCXXConstructorInitListCloneDeferred(stored);
  if (initializers == NULL) {
    return;
  }
  Struct* source_owner =
      FindTemplateConstructorInitializersSourceOwner(template_definition);
  TypeRecord* from_func = template_definition->type;
  Vector* enclosing_args = NULL;
  Symbol* enclosing_origin = FindTemplateConstructorInitializersEnclosing(
      template_definition, &enclosing_args);
  Vector* combined_args = NULL;
  if (enclosing_origin != NULL) {
    from_func = enclosing_origin->type;
    combined_args = NewVector();
    for (size_t i = 0; i < enclosing_args->length; i++) {
      VectorAppend(combined_args,
                   TemplateArgumentCopy(enclosing_args->value.p[i]));
    }
    for (size_t i = 0; args != NULL && i < args->length; i++) {
      VectorAppend(combined_args, TemplateArgumentCopy(args->value.p[i]));
    }
    args = combined_args;
  }
  TemplateFunctionBodyClone preamble_clone;
  PrepareConstructorPreambleClone(&preamble_clone, parser, from_func,
                                  source_owner, symbol->type, args,
                                  combined_args != NULL);
  for (size_t i = 0; i < initializers->deferred_initializers.length; i++) {
    CXXDeferredConstructorInitializer* init =
        initializers->deferred_initializers.value.p[i];
    if (init != NULL) {
      ExpandConstructorInitializerActualPacks(&preamble_clone, init->actuals,
                                              init->is_pack_expansion);
    }
  }
  MapDestruct(&preamble_clone.symbol_map);
  MapDestructWithContents(&preamble_clone.pack_symbol_map, DeleteMappedVector);
  CompoundStatementASTNode* body = FunctionTryBodyCompound(symbol->type);
  if (body == NULL || body->statements == NULL) {
    SyntaxCXXConstructorInitListDestruct(initializers);
    free(initializers);
    if (combined_args != NULL) {
      VectorDeleteWithContents(combined_args,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
    }
    return;
  }
  Vector* statements = body->statements;
  size_t first_new_statement = statements->length;
  Struct* saved_access_context = compiler->current_class_access_context;
  compiler->current_class_access_context =
      symbol->type->info.function.cxx_member_owner;
  SyntaxInsertCXXConstructorPreamble(parser->syntax, symbol->type,
                                     statements, initializers,
                                     symbol->location);
  AnalyzeInsertedConstructorPreamble(
      parser, from_func, source_owner, symbol->type, statements,
      statements->length - first_new_statement, args,
      combined_args != NULL);
  // Substitution replaces preamble nodes; the original statements moved too.
  CompoundASTNodeRelinkStatements(body);
  compiler->current_class_access_context = saved_access_context;
  SyntaxCXXConstructorInitListDestruct(initializers);
  free(initializers);
  if (combined_args != NULL) {
    VectorDeleteWithContents(combined_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
}

static void NoteTemplateParameterIndex(int index, int* max_index) {
  if (max_index != NULL && index > *max_index) {
    *max_index = index;
  }
}

static void NoteTypeTemplateParameterIndices(TypeRecord* type, int* max_index,
                                             int depth) {
  if (type == NULL || max_index == NULL || depth > 32) {
    return;
  }
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    NoteTemplateParameterIndex(current->template_parameter_index, max_index);
    if (current->declarator == kDeclArray) {
      NoteTemplateParameterIndex(current->info.array.template_parameter_index,
                                 max_index);
    }
    if (current->template_arguments == NULL) {
      continue;
    }
    for (size_t i = 0; i < current->template_arguments->length; i++) {
      TemplateArgument* arg = current->template_arguments->value.p[i];
      if (arg == NULL) {
        continue;
      }
      NoteTemplateParameterIndex(arg->template_parameter_index, max_index);
      NoteTypeTemplateParameterIndices(arg->type, max_index, depth + 1);
    }
  }
}

/* Highest template-parameter index named by a function body, or -1.  A lambda
 * inside a member function template is numbered after the enclosing class
 * (`T` at 0, the member's `K` at 1).  Cloning it with only the class arguments
 * leaves `K` unsubstituted. */
static bool NoteBodyTemplateParameterIndex(ASTNode* node, void* data,
                                           int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  int* max_index = data;
  // A function template named by a call in the body (`Get(c)`) is typed with
  // its own signature, whose parameters are not the enclosing template's.
  bool names_function_template =
      node->op == AST_OP(identifier) &&
      ((IdentifierASTNode*)node)->symbol != NULL &&
      ((IdentifierASTNode*)node)->symbol->flags.is_template &&
      ((IdentifierASTNode*)node)->symbol->type != NULL &&
      TypeIsFunction(((IdentifierASTNode*)node)->symbol->type);
  if (!names_function_template) {
    NoteTypeTemplateParameterIndices(node->type, max_index, 0);
  }
  // Cast targets are stored separately from the expression's result type.
  // Include them so a lambda body such as reinterpret_cast<const F*>(p)
  // requests the enclosing function template's argument for F.
  if (node->op == AST_OP(cast)) {
    NoteTypeTemplateParameterIndices(((CastASTNode*)node)->cast_type, max_index,
                                     0);
  }
  // `sizeof(T)` / `alignof(T)` keep the operand type beside the expression.
  // The node's own type is `size_t`, so without this a member template whose
  // body mentions T only there looks like it has no enclosing parameter and
  // is cloned with the wrong argument vector.
  if (node->op == AST_OP(sizeof) || node->op == AST_OP(alignof)) {
    NoteTypeTemplateParameterIndices(
        ((SizeofASTNode*)node)->type_operand, max_index, 0);
  }
  if (node->op != AST_OP(identifier)) {
    return true;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol != NULL) {
    if (id->symbol->flags.is_template_parameter) {
      NoteTemplateParameterIndex(id->symbol->template_parameter_index,
                                 max_index);
    }
    NoteTemplateParameterIndex(
        SymbolDependentValueTemplateParameterIndex(id->symbol), max_index);
    if (!names_function_template) {
      NoteTypeTemplateParameterIndices(id->symbol->type, max_index, 0);
    }
  }
  if (id->template_arguments == NULL) {
    return true;
  }
  for (size_t i = 0; i < id->template_arguments->length; i++) {
    TemplateArgument* arg = id->template_arguments->value.p[i];
    if (arg == NULL) {
      continue;
    }
    NoteTemplateParameterIndex(arg->template_parameter_index, max_index);
    NoteTypeTemplateParameterIndices(arg->type, max_index, 0);
  }
  return true;
}

static int MaxTemplateParameterIndexInFunctionBody(ASTNode* body) {
  int max_index = -1;
  ASTNodeVisit(body, NoteBodyTemplateParameterIndex, 0, &max_index);
  return max_index;
}

static bool IsLambdaCallOperator(Symbol* symbol) {
  return symbol != NULL && symbol->name.value != NULL &&
         strcmp(symbol->name.value, "operator()") == 0 &&
         symbol->type != NULL && TypeIsFunction(symbol->type) &&
         symbol->type->info.function.cxx_member_owner != NULL &&
         symbol->type->info.function.cxx_member_owner->tag_symbol != NULL &&
         symbol->type->info.function.cxx_member_owner->tag_symbol->flags
             .invented;
}

/* Return the concrete arguments of the function that originally declared a
 * captured parameter. Nested generic lambdas have their own argument index
 * space, so substituting a grandparent capture with the immediate lambda's
 * arguments can turn `CallbackFn` into that lambda's `auto` parameter. */
static Vector* LambdaCaptureDefiningFunctionArguments(
    Struct* closure, Symbol* captured) {
  if (closure == NULL || captured == NULL ||
      !captured->flags.is_argument) {
    return NULL;
  }
  Symbol* enclosing = closure->access_enclosing_function;
  for (int depth = 0; enclosing != NULL && depth < 32; depth++) {
    TypeRecord* function = enclosing->type;
    if (function == NULL || !TypeIsFunction(function)) {
      return NULL;
    }
    for (size_t i = 0; i < function->info.function.prototype.length; i++) {
      Symbol* formal = function->info.function.prototype.value.p[i];
      if (formal == NULL) {
        continue;
      }
      if (formal == captured ||
          (formal->flags.is_argument &&
           formal->value.arg_number == captured->value.arg_number &&
           StringEqualString(&formal->name, &captured->name))) {
        Vector* args = function->template_arguments;
        return args != NULL &&
                       !TemplateArgumentVectorContainsTemplateParameter(args)
                   ? args
                   : NULL;
      }
    }
    Struct* owner = function->info.function.cxx_member_owner;
    enclosing = owner != NULL ? owner->access_enclosing_function : NULL;
  }
  return NULL;
}

/* Instantiate the body of a member function template into `symbol` by cloning
 * `template_definition`'s body with `args`, mark it defined, set inline/weak
 * linkage as appropriate, and queue the instantiation for code emission (unless
 * it is still dependent or already queued). */
/* Record the pattern and arguments that TypeEnsureTemplateMemberFunctionDefinition
 * clones the body from when the member is first used. */
static void DeferTemplateMemberFunctionDefinition(TypeParser* parser,
                                                  Symbol* symbol,
                                                  Symbol* template_definition,
                                                  Vector* args) {
  symbol->value.func_defn = template_definition;
  if (symbol->type->template_arguments != NULL) {
    return;
  }
  // The arguments recorded here are the ones the deferred body clone will
  // substitute, so they have to be the arguments of the class this
  // function is a member of -- not whatever template is being
  // instantiated at the point the member happened to be named.  Those
  // differ for a nested class template first used inside a member
  // function template of the enclosing class: `Outer<int>::Inner<false>
  // ::deref` reached from `Outer<int>::total<Compare>` would record
  // `[Compare]`, and the body's `T` -- parameter 0 of `Outer` -- would
  // later resolve to `Compare`'s argument.
  // Only for a nested class: that is the shape where the two lists can
  // differ.  For a namespace-scope class template the ambient list *is*
  // the owner's, and it is the one grouped the way the body clone
  // expects -- a variadic owner records its pack as one argument, so
  // preferring the recorded list there would feed a pack expansion a
  // single argument where it wants each element.
  // A partial specialization's members (`VP<const I<U>*, B>::Get`) are
  // numbered by `[U, B]`, not by the primary's `[const I<int>*, true]` on
  // the owner's type.
  Struct* member_owner = symbol->type->info.function.cxx_member_owner;
  Vector* owner_args =
      member_owner != NULL && member_owner->lexical_parent != NULL &&
              member_owner->tag_symbol != NULL &&
              member_owner->tag_symbol->type != NULL &&
              member_owner->tag_symbol->type->template_arguments != NULL &&
              !TemplateArgumentVectorContainsTemplateParameter(
                  member_owner->tag_symbol->type->template_arguments) &&
              (parser == NULL ||
               StructPartialSpecializationParameterCount(parser->syntax,
                                                         member_owner) < 0)
          ? member_owner->tag_symbol->type->template_arguments
          : NULL;
  symbol->type->template_arguments = TemplateArgumentVectorCopy(
      owner_args != NULL ? owner_args : args);
}

void QueueTemplateMemberFunctionDefinitionImpl(Symbol* symbol,
                                                      Symbol* template_definition,
                                                      TypeParser* parser,
                                                      Vector* args,
                                                      bool allow_lazy) {
  if (symbol == NULL || symbol->type == NULL ||
      template_definition == NULL || template_definition->type == NULL ||
      template_definition->type->info.function.body == NULL ||
      FunctionTemplateInstantiationInProgress(symbol)) {
    return;
  }
  if (allow_lazy && !symbol->flags.is_template && args != NULL) {
    // A nested non-generic lambda inside a generic lambda / function template
    // still needs its body cloned against the rebuilt closure: capture field
    // types and dependent functor calls (e.g. `vis(x)` on a captured template
    // parameter) are only concrete after this substitution.  The plain lazy
    // path would keep the template-level body and mis-lower those calls.
    bool nested_lambda_operator = IsLambdaCallOperator(symbol);
    // The closure is rebuilt while the enclosing member function template is
    // only rebased onto the class arguments.  Parameters of that member
    // function are not in `args` yet; cloning the body now freezes calls such
    // as `HashKey<hasher, K>` against the primary template.  Leave the body
    // for the member-function instantiation, which has those arguments.
    bool lambda_awaits_enclosing_function = false;
    if (nested_lambda_operator &&
        template_definition->type->info.function.body != NULL &&
        args != NULL) {
      int max_index = MaxTemplateParameterIndexInFunctionBody(
          template_definition->type->info.function.body);
      lambda_awaits_enclosing_function = max_index >= (int)args->length;
    }
    // Capture fields of undeduced `auto` locals are still `auto` while the
    // enclosing function template is being cloned.  Cloning operator() now
    // type-checks `data_ptr + old_size` against that placeholder.  Leave the
    // body until the call, which is after those locals have been deduced and
    // the capture fields rewritten.
    bool lambda_capture_still_auto = false;
    if (nested_lambda_operator && symbol->type != NULL &&
        TypeIsFunction(symbol->type)) {
      Struct* closure = symbol->type->info.function.cxx_member_owner;
      if (closure != NULL) {
        for (size_t i = 0; i < closure->members.length; i++) {
          StructMember* member = closure->members.value.p[i];
          if (member == NULL || member->symbol == NULL ||
              member->is_member_function || member->is_static) {
            continue;
          }
          if (TypeContainsAuto(member->symbol->type)) {
            lambda_capture_still_auto = true;
            break;
          }
        }
      }
    }
    if (!nested_lambda_operator || lambda_awaits_enclosing_function ||
        lambda_capture_still_auto) {
      DeferTemplateMemberFunctionDefinition(parser, symbol, template_definition,
                                            args);
      return;
    }
  }
  if (PendingTemplateInstantiationHasAsmName(SymbolAsmName(symbol))) {
    symbol->type->info.function.definition = true;
    symbol->flags.is_defined = true;
    symbol->value.func_defn = symbol;
    return;
  }
  if (allow_lazy && symbol->flags.is_template && args != NULL) {
    FunctionInstantiationInProgress in_progress;
    PushFunctionInstantiationInProgress(&in_progress, symbol);
    // This clone only rebases the body onto the enclosing class arguments.
    // The member template's own parameters are still unbound, so a failure
    // while substituting that body (for example a pointer collapsing to a
    // reference) is not a substitution failure of the template whose
    // signature is currently being instantiated.  Leaving the flag set
    // discards an unrelated candidate such as std::move.
    bool saved_substitution_failed =
        parser != NULL && parser->template_substitution_failed;
    bool saved_enclosing_only =
        parser != NULL &&
        parser->substituting_enclosing_template_arguments_only;
    if (parser != NULL) {
      parser->substituting_enclosing_template_arguments_only = true;
    }
    symbol->type->info.function.body =
        CloneTemplateFunctionBody(parser, template_definition->type,
                                  symbol->type, args);
    if (parser != NULL) {
      parser->template_substitution_failed = saved_substitution_failed;
      parser->substituting_enclosing_template_arguments_only =
          saved_enclosing_only;
    }
    PopFunctionInstantiationInProgress(&in_progress);
    // A member function TEMPLATE constructor must not have its initializer
    // list inserted and analyzed now: its own parameters are still unbound.
    // Analyzing a delegating init such as `Span(v.begin(), v.size())` would
    // pick the wrong overload and emit errors for a specialization that
    // SFINAE (e.g. `EnableIfValueIsConst<LazyT>`) would exclude.  Pack
    // member-inits (`v(static_cast<Args&&>(args)...)`) similarly mis-expand
    // to `v()`.  A constructor of a nested class template has no function
    // template parameters of its own, but the class is still a template:
    // analyzing `connect(source, Rcvr(this))` now instantiates the call for
    // the unspecialized nested class and the later specialization keeps that
    // callee.  Defer the preamble to per-call instantiation; re-key the
    // init-list onto this class-level symbol so the per-call clone can find
    // it.
    Struct* ctor_owner = symbol->type->info.function.cxx_member_owner;
    bool owner_still_template =
        ctor_owner != NULL && ctor_owner->is_template;
    if (symbol->type->info.function.is_constructor &&
        FunctionExtraOf(&symbol->type->info.function)
                ->template_parameter_count == 0 &&
        !owner_still_template) {
      SyntaxInsertClonedTemplateConstructorPreamble(parser, template_definition,
                                                    symbol, args);
    } else if (symbol->type->info.function.is_constructor) {
      CopyTemplateConstructorInitializersKey(template_definition, symbol, args);
    }
    symbol->type->info.function.definition = true;
    symbol->flags.is_defined = true;
    symbol->value.func_defn = symbol;
    return;
  }
  // A decltype or other signature probe instantiates the declaration only.
  // Queuing the body here compiles it later as a real function, which
  // rejects a hash-state friend (`AbslHashValue`) whose parameter was only
  // substituted to name the return type.  A later real use ensures the body
  // from what is recorded here.
  if (compiler->speculative_template_instantiation_depth > 0) {
    if (!symbol->flags.is_template && args != NULL) {
      DeferTemplateMemberFunctionDefinition(parser, symbol, template_definition,
                                            args);
    }
    return;
  }
  FunctionInstantiationInProgress in_progress;
  PushFunctionInstantiationInProgress(&in_progress, symbol);
  symbol->type->info.function.body =
      CloneTemplateFunctionBody(parser, template_definition->type,
                                symbol->type, args);
  PopFunctionInstantiationInProgress(&in_progress);
  SyntaxInsertClonedTemplateConstructorPreamble(parser, template_definition,
                                                symbol, args);
  symbol->type->info.function.definition = true;
  symbol->flags.is_defined = true;
  symbol->value.func_defn = symbol;
  if (symbol->type->info.function.is_inline) {
    symbol->flags.is_inline_defn = true;
  }
  // Every translation unit that uses a class template specialization defines
  // the members it uses, including ones defined outside the class.
  if (!StorageIs(symbol->storage, STO(static)) &&
      !symbol->flags.is_explicit_specialization) {
    symbol->flags.is_weak = true;
  }
  if (TypeContainsTemplateParameter(symbol->type)) {
    return;
  }
  if (symbol->flags.is_template) {
    VectorAppend(&compiler->declaration_asts, symbol->type->info.function.body);
    return;
  }
  CompilerQueuePendingFunctionDefinition(symbol);
  VectorAppend(&compiler->declaration_asts, symbol->type->info.function.body);
}

// Members of a nested class template (`Outer<X>::ErrorMaker<res>::operator()`)
// still number enclosing parameters first.  The specialization's own
// `template_arguments` are only `[res]`; prepend `Outer`'s arguments so
// `return res` substitutes instead of staying a placeholder.
static Vector* PrefixEnclosingClassTemplateArguments(Syntax* syntax,
                                                     Struct* owner,
                                                     Vector* own_args) {
  if (owner == NULL || owner->lexical_parent == NULL) {
    return NULL;
  }
  Vector* prefix = NewVector();
  Vector parents;
  VectorInit(&parents);
  for (Struct* parent = owner->lexical_parent; parent != NULL;
       parent = parent->lexical_parent) {
    VectorAppend(&parents, parent);
  }
  for (size_t i = parents.length; i > 0; i--) {
    Struct* parent = parents.value.p[i - 1];
    if (parent == NULL || parent->tag_symbol == NULL ||
        parent->tag_symbol->type == NULL ||
        parent->tag_symbol->type->template_arguments == NULL) {
      continue;
    }
    // A partial specialization's members (and the closures of lambdas in
    // them) number its parameters by the partial's own bindings: `C` in
    // `F<E, C>` is `$T0`, not the primary's `[E, char]`.
    Vector* bindings =
        StructPartialSpecializationPatternArguments(syntax, parent);
    if (bindings != NULL) {
      for (size_t j = 0; j < bindings->length; j++) {
        VectorAppend(prefix, bindings->value.p[j]);
      }
      VectorDelete(bindings);
      continue;
    }
    Vector* parent_args = parent->tag_symbol->type->template_arguments;
    for (size_t j = 0; j < parent_args->length; j++) {
      VectorAppend(prefix, TemplateArgumentCopy(parent_args->value.p[j]));
    }
  }
  VectorDestruct(&parents);
  if (prefix->length == 0) {
    VectorDelete(prefix);
    return NULL;
  }
  bool already_prefixed = own_args != NULL && own_args->length >= prefix->length;
  // Comparing values cannot tell `Outer<1>::ErrorMaker<true>` apart from an
  // already-prefixed `[1, …]`.  An argument list no longer than the nested
  // template's own parameter list carries no enclosing prefix.  A partial
  // specialization's members are numbered by its own parameters, not the
  // primary's.
  Symbol* origin = owner->tag_symbol != NULL && owner->tag_symbol->type != NULL
                       ? owner->tag_symbol->type->template_origin
                       : NULL;
  if (already_prefixed && origin != NULL && origin->type != NULL &&
      TypeIsStructOrUnion(origin->type) &&
      origin->type->info.struct_info != NULL) {
    int partial_count = StructPartialSpecializationParameterCount(syntax, owner);
    size_t own_count =
        partial_count >= 0
            ? (size_t)partial_count
            : origin->type->info.struct_info->template_parameters.length;
    if (own_count > 0 && own_args->length <= own_count) {
      already_prefixed = false;
    }
  }
  if (already_prefixed) {
    for (size_t i = 0; i < prefix->length; i++) {
      if (!TemplateArgumentEqual(own_args->value.p[i], prefix->value.p[i])) {
        already_prefixed = false;
        break;
      }
    }
  }
  if (already_prefixed) {
    VectorDeleteWithContents(prefix,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
    return NULL;
  }
  if (own_args != NULL) {
    for (size_t i = 0; i < own_args->length; i++) {
      VectorAppend(prefix, TemplateArgumentCopy(own_args->value.p[i]));
    }
  }
  return prefix;
}

static Symbol* FunctionDefinitionWithBody(Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL ||
      !TypeIsFunction(symbol->type)) {
    return NULL;
  }
  if (symbol->type->info.function.body != NULL) {
    return symbol;
  }
  Symbol* definition = symbol->value.func_defn;
  return definition != NULL && definition->type != NULL &&
                 definition->type->info.function.body != NULL
             ? definition
             : NULL;
}

// The definition a member function template specialization is cloned from.
// A static member template's in-class body (`Merge`) binds a sibling
// (`Add<e>(x)`) to a copy of its declaration, which the later out-of-class
// definition of `Add` is not linked to; the class's own member is.
static Symbol* MemberTemplateDefinitionWithBody(Symbol* templ) {
  Symbol* definition = FunctionDefinitionWithBody(templ);
  if (definition != NULL || templ == NULL || templ->type == NULL ||
      !TypeIsFunction(templ->type) || !templ->flags.is_template) {
    return definition != NULL ? definition : templ;
  }
  Struct* owner = templ->type->info.function.cxx_member_owner;
  Symbol* found = NULL;
  for (StructMember* member = FindStructMemberOverloadHead(owner, &templ->name);
       member != NULL; member = member->overload_next) {
    Symbol* candidate = member->symbol;
    if (candidate == NULL || candidate == templ ||
        !candidate->flags.is_template || candidate->type == NULL ||
        !TypeIsFunction(candidate->type) ||
        !StringEqualString(&candidate->name, &templ->name) ||
        FunctionExtraOf(&candidate->type->info.function)
                ->template_parameter_count !=
            FunctionExtraOf(&templ->type->info.function)
                ->template_parameter_count ||
        candidate->type->info.function.prototype.length !=
            templ->type->info.function.prototype.length ||
        !TypeEqual(candidate->type, templ->type)) {
      continue;
    }
    Symbol* candidate_definition = FunctionDefinitionWithBody(candidate);
    if (candidate_definition == NULL) {
      continue;
    }
    if (found != NULL) {
      return templ;
    }
    found = candidate_definition;
  }
  return found != NULL ? found : templ;
}

static Vector g_bodies_blocked_on_incomplete_class;
static bool g_bodies_blocked_on_incomplete_class_ready;

static void RememberMemberBodyBlockedOnIncompleteClass(Symbol* symbol) {
  if (!g_bodies_blocked_on_incomplete_class_ready) {
    VectorInit(&g_bodies_blocked_on_incomplete_class);
    g_bodies_blocked_on_incomplete_class_ready = true;
  }
  for (size_t i = 0; i < g_bodies_blocked_on_incomplete_class.length; i++) {
    if (g_bodies_blocked_on_incomplete_class.value.p[i] == symbol) {
      return;
    }
  }
  VectorAppend(&g_bodies_blocked_on_incomplete_class, symbol);
}

// Set once the translation unit is parsed: a class still incomplete then
// (a pimpl `Ptr<Impl>`) never will be, so its members are not held back.
static bool g_incomplete_class_wait_over;

// A member function template's own argument list excludes the enclosing
// class arguments. Handle<Fwd>::apply<Visitor> can still need Fwd's members.
static bool MemberOwnerHasIncompleteArguments(TypeRecord* function) {
  Struct* owner = function->info.function.cxx_member_owner;
  return owner != NULL && owner->tag_symbol != NULL &&
         owner->tag_symbol->type != NULL &&
         TypeTemplateArgumentsNameIncompleteClass(
             owner->tag_symbol->type->template_arguments);
}

// A function template can deduce a forward-declared class from a reference
// argument even when its enclosing class is not a template. Keep the signature
// for overload resolution, but defer dependent member lookup unless return
// type deduction or constant evaluation may need the body immediately.
bool DeferFunctionBodyForIncompleteArguments(Symbol* symbol) {
  TypeRecord* type = symbol->type;
  if (g_incomplete_class_wait_over ||
      type->info.function.template_origin == NULL ||
      symbol->flags.is_template || symbol->flags.is_explicit_specialization ||
      type->info.function.body != NULL ||
      (!TypeTemplateArgumentsNameIncompleteClass(type->template_arguments) &&
       !MemberOwnerHasIncompleteArguments(type)) ||
      TypeFunctionReturnContainsAuto(type) || type->info.function.is_constexpr ||
      type->info.function.is_consteval) {
    return false;
  }
  // Signature probes must not queue a definition for an unused candidate.
  if (compiler->speculative_template_instantiation_depth == 0) {
    RememberMemberBodyBlockedOnIncompleteClass(symbol);
  }
  return true;
}

static bool DeferMemberBodyForIncompleteClass(Symbol* symbol) {
  if (g_incomplete_class_wait_over || symbol == NULL || symbol->type == NULL ||
      !TypeIsFunction(symbol->type)) {
    return false;
  }
  if (MemberOwnerHasIncompleteArguments(symbol->type)) {
    RememberMemberBodyBlockedOnIncompleteClass(symbol);
    return true;
  }
  return DeferFunctionBodyForIncompleteArguments(symbol);
}

bool TypeRetryMemberBodiesAfterIncompleteClasses(Syntax* syntax) {
  if (!g_bodies_blocked_on_incomplete_class_ready) {
    g_incomplete_class_wait_over = true;
    return false;
  }
  bool any = false;
  while (g_bodies_blocked_on_incomplete_class.length > 0) {
    Vector batch = g_bodies_blocked_on_incomplete_class;
    VectorInit(&g_bodies_blocked_on_incomplete_class);
    bool instantiated = false;
    for (size_t i = 0; i < batch.length; i++) {
      Symbol* symbol = batch.value.p[i];
      if (DeferMemberBodyForIncompleteClass(symbol)) {
        continue;
      }
      instantiated = true;
      TypeEnsureTemplateMemberFunctionDefinition(syntax, symbol);
    }
    VectorDestruct(&batch);
    any = any || instantiated;
    if (!instantiated) {
      g_incomplete_class_wait_over = true;
    }
  }
  // Code generation still references members; nothing is left to wait for.
  g_incomplete_class_wait_over = true;
  return any;
}

void TypeBeginIncompleteClassWait(void) {
  g_incomplete_class_wait_over = false;
}

void TypeEnsureTemplateMemberFunctionDefinition(Syntax* syntax, Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL ||
      !TypeIsFunction(symbol->type)) {
    return;
  }
  // `MapField<Entry, ..., Value>::GetPrototypeImpl` is referenced from the
  // specialization's vtable while `Entry` is still forward-declared.
  // Instantiating the body now cannot see `Entry::internal_default_instance`.
  // The end of the translation unit retries once the class is defined.
  if (DeferMemberBodyForIncompleteClass(symbol)) {
    return;
  }
  // A declaration-only explicit specialization is supplied by another
  // translation unit. Do not satisfy it by cloning the primary template when
  // call checking asks whether the selected member is deleted.
  if (symbol->flags.is_explicit_specialization &&
      symbol->type->info.function.body == NULL) {
    return;
  }
  if (symbol->type->info.function.body != NULL) {
    // A constexpr or auto-returning specialization first named inside a
    // decltype probe only has a body cloned for deduction.  Code analyzed in
    // that probe (a lambda's deduced body) never names it again outside the
    // probe, so the reference that reaches codegen must queue the definition.
    // A member function template specialization (`expected<long, int>(v)`
    // in a lambda that `and_then` probed) is in the same position.
    Symbol* origin = symbol->type->info.function.template_origin;
    bool deduction_only_body =
        !symbol->type->info.function.definition &&
        !symbol->flags.is_template &&
        (symbol->type->info.function.cxx_member_owner == NULL ||
         (origin != NULL && origin->flags.is_template)) &&
        origin != NULL &&
        symbol->type->template_arguments != NULL &&
        compiler->speculative_template_instantiation_depth == 0;
    if (deduction_only_body) {
      TypeInstantiateFunctionTemplateWithCompletedArguments(
          syntax, symbol->type->info.function.template_origin,
          symbol->type->template_arguments);
    }
    return;
  }
  if (!symbol->flags.is_template &&
      symbol->type->info.function.template_origin != NULL &&
      symbol->type->template_arguments != NULL) {
    Symbol* template_definition =
        symbol->type->info.function.template_origin;
    if (symbol->type->info.function.cxx_member_owner != NULL) {
      template_definition =
          MemberTemplateDefinitionWithBody(template_definition);
      TypeParser parser;
      TypeParserInit(&parser, syntax->lex, syntax, STO(implicit),
                     syntax->context);
      QueueTemplateMemberFunctionDefinitionImpl(
          symbol, template_definition, &parser,
          symbol->type->template_arguments, /*allow_lazy=*/false);
      TypeParserDestruct(&parser);
    } else {
      TypeInstantiateFunctionTemplateWithCompletedArguments(
          syntax, template_definition, symbol->type->template_arguments);
    }
    return;
  }
  if (symbol->flags.is_template ||
      symbol->type->info.function.cxx_member_owner == NULL) {
    // An inline friend deferred during a signature probe has no member
    // owner. Its pattern is `func_defn` and the class arguments are already
    // recorded, so the body clone below still applies.
    bool deferred_friend =
        !symbol->flags.is_template &&
        symbol->type->info.function.body == NULL &&
        symbol->value.func_defn != NULL &&
        symbol->type->template_arguments != NULL;
    if (!deferred_friend) {
      return;
    }
  }
  if (FunctionExtraOf(&symbol->type->info.function)->inherited_constructor !=
      NULL) {
    TypeParser parser;
    TypeParserInit(&parser, syntax->lex, syntax, STO(implicit),
                   syntax->context);
    SynthesizeInheritingConstructorBody(&parser, symbol);
    TypeParserDestruct(&parser);
    if (syntax->parsing_template_declaration &&
        symbol->type->info.function.body != NULL) {
      CompilerQueuePendingFunctionDefinition(symbol);
    }
    return;
  }
  if (symbol->type->info.function.is_defaulted &&
      (symbol->type->info.function.is_implicitly_declared ||
       symbol->type->info.function.is_explicitly_defaulted)) {
    if (symbol->type->info.function.is_deleted) {
      return;
    }
    TypeParser parser;
    TypeParserInit(&parser, syntax->lex, syntax, STO(implicit),
                   syntax->context);
    SynthesizeDefaultedMemberFunctionBody(&parser, symbol);
    TypeParserDestruct(&parser);
    Struct* owner = symbol->type->info.function.cxx_member_owner;
    bool dependent_owner =
        owner == NULL || StructContainsTemplateParameter(owner) ||
        (owner->lexical_parent != NULL &&
         (owner->lexical_parent->is_template ||
          StructContainsTemplateParameter(owner->lexical_parent)));
    if (syntax->parsing_template_declaration && !dependent_owner &&
        symbol->type->info.function.body != NULL) {
      CompilerQueuePendingFunctionDefinition(symbol);
    }
    return;
  }
  if (symbol->value.func_defn == NULL) {
    return;
  }
  Vector* template_arguments = symbol->type->template_arguments;
  Struct* owner = symbol->type->info.function.cxx_member_owner;
  Vector* partial_owner_args = NULL;
  if (template_arguments == NULL && owner != NULL &&
      owner->tag_symbol != NULL && owner->tag_symbol->type != NULL) {
    // Partial-specialization members are numbered by the partial's bindings,
    // not by the primary argument list stored on the instantiated class.
    partial_owner_args =
        StructPartialSpecializationPatternArguments(syntax, owner);
    template_arguments =
        partial_owner_args != NULL
            ? partial_owner_args
            : owner->tag_symbol->type->template_arguments;
  }
  // A captureless lambda (`[] { assert(...); }()` inside a function template)
  // is rebuilt with the surrounding instantiation but has no template
  // argument list of its own.  Its operator() still needs the parsed body so
  // `auto` return deduction can see that the body does not return a value.
  Vector empty_template_arguments;
  bool own_empty_template_arguments = false;
  if (template_arguments == NULL) {
    if (!IsLambdaCallOperator(symbol)) {
      return;
    }
    VectorInit(&empty_template_arguments);
    template_arguments = &empty_template_arguments;
    own_empty_template_arguments = true;
  }
  Vector* combined_args =
      PrefixEnclosingClassTemplateArguments(syntax, owner, template_arguments);
  if (combined_args != NULL) {
    template_arguments = combined_args;
  }
  // A non-generic lambda inside a member function template still names that
  // function's parameters.  The closure was rebuilt with the class arguments
  // only; append the enclosing specialization's own arguments when this ensure
  // runs from that specialization.
  Vector* extended_args = NULL;
  Vector* enclosing_function_args = NULL;
  Symbol* pattern = symbol->value.func_defn;
  TypeRecord* enclosing_function = NULL;
  if (IsLambdaCallOperator(symbol) && owner != NULL &&
      owner->access_enclosing_function != NULL &&
      !owner->access_enclosing_function->flags.is_template &&
      owner->access_enclosing_function->type != NULL &&
      TypeIsFunction(owner->access_enclosing_function->type) &&
      owner->access_enclosing_function->type->template_arguments != NULL &&
      !TemplateArgumentVectorContainsTemplateParameter(
          owner->access_enclosing_function->type->template_arguments)) {
    enclosing_function = owner->access_enclosing_function->type;
  } else if (IsLambdaCallOperator(symbol) &&
             compiler->current_function != NULL &&
             TypeIsFunction(compiler->current_function) &&
             compiler->current_function->template_arguments != NULL &&
             !TemplateArgumentVectorContainsTemplateParameter(
                 compiler->current_function->template_arguments) &&
             compiler->current_function->info.function.symbol != NULL &&
             !compiler->current_function->info.function.symbol->flags
                  .is_template &&
             owner != NULL &&
             compiler->current_function->info.function.cxx_member_owner ==
                 owner->lexical_parent) {
    enclosing_function = compiler->current_function;
  }
  if (IsLambdaCallOperator(symbol) && pattern != NULL && pattern->type != NULL &&
      pattern->type->info.function.body != NULL &&
      enclosing_function != NULL) {
    int max_index = MaxTemplateParameterIndexInFunctionBody(
        pattern->type->info.function.body);
    Vector* fn_args = enclosing_function->template_arguments;
    // The body may not mention every parameter (`min` is index 1, and a
    // reference to index 0 makes max_index 0 while the function has two
    // arguments).  The combined list has to cover the highest index, not
    // match it exactly.
    if (max_index >= (int)template_arguments->length && fn_args->length > 0 &&
        template_arguments->length + fn_args->length > (size_t)max_index) {
      extended_args = NewVector();
      for (size_t i = 0; i < template_arguments->length; i++) {
        VectorAppend(extended_args,
                     TemplateArgumentCopy(template_arguments->value.p[i]));
      }
      for (size_t i = 0; i < fn_args->length; i++) {
        VectorAppend(extended_args, TemplateArgumentCopy(fn_args->value.p[i]));
      }
      template_arguments = extended_args;
      enclosing_function_args = fn_args;
    }
  }
  if (IsLambdaCallOperator(symbol) && pattern != NULL &&
      pattern->type != NULL && pattern->type->info.function.body != NULL) {
    int max_index = MaxTemplateParameterIndexInFunctionBody(
        pattern->type->info.function.body);
    if (max_index >= (int)template_arguments->length) {
      if (extended_args != NULL) {
        VectorDeleteWithContents(extended_args,
                                 (VectorElementDestructor)TemplateArgumentDelete,
                                 /*free_element=*/false);
      }
      if (combined_args != NULL) {
        VectorDeleteWithContents(combined_args,
                                 (VectorElementDestructor)TemplateArgumentDelete,
                                 /*free_element=*/false);
      }
      if (partial_owner_args != NULL) {
        VectorDeleteWithContents(partial_owner_args,
                                 (VectorElementDestructor)TemplateArgumentDelete,
                                 /*free_element=*/false);
      }
      if (own_empty_template_arguments) {
        VectorDestruct(&empty_template_arguments);
      }
      return;
    }
  }
  TypeParser parser;
  TypeParserInit(&parser, syntax->lex, syntax, STO(implicit), syntax->context);
  if (IsLambdaCallOperator(symbol) && owner != NULL) {
    for (size_t i = 0; i < owner->members.length; i++) {
      StructMember* member = owner->members.value.p[i];
      if (member == NULL || member->symbol == NULL || member->is_member_function ||
          member->is_static || member->symbol->type == NULL ||
          !TypeContainsTemplateParameter(member->symbol->type)) {
        continue;
      }
      // Rebasing the enclosing member function template onto its class
      // arguments also renumbers the closure's capture fields relative to
      // that member (`const K*` is `$T0`), while the body keeps the class
      // prefix.  Substituting the extended list would read the class's
      // argument for the member's parameter.
      TypeRecord* substituted = NULL;
      Vector* capture_args = LambdaCaptureDefiningFunctionArguments(
          owner, SymbolExtraOf(member->symbol)->lambda_capture_source);
      if (capture_args != NULL) {
        substituted = SubstituteTemplateParameters(
            &parser, member->symbol->type, capture_args);
        if (substituted != NULL && TypeContainsTemplateParameter(substituted)) {
          TypeRecordDelete(substituted);
          substituted = NULL;
        }
      }
      if (enclosing_function_args != NULL) {
        if (substituted == NULL) {
          substituted = SubstituteTemplateParameters(
              &parser, member->symbol->type, enclosing_function_args);
        }
        if (substituted != NULL && TypeContainsTemplateParameter(substituted)) {
          TypeRecordDelete(substituted);
          substituted = NULL;
        }
      }
      if (substituted == NULL) {
        substituted = SubstituteTemplateParameters(
            &parser, member->symbol->type, template_arguments);
      }
      if (substituted != NULL &&
          !TypeContainsTemplateParameter(substituted)) {
        TypeRecordDelete(member->symbol->type);
        member->symbol->type = TypeRecordAdopt(substituted);
      } else {
        TypeRecordDelete(substituted);
      }
    }
  }
  Symbol* template_definition = symbol->value.func_defn;
  TypeRecord* source_owner =
      template_definition->type != NULL &&
              template_definition->type->info.function.cxx_member_owner != NULL &&
              template_definition->type->info.function.cxx_member_owner
                      ->tag_symbol != NULL
          ? template_definition->type->info.function.cxx_member_owner
                ->tag_symbol->type
          : NULL;
  Struct* substitution_source =
      source_owner != NULL && TypeIsStructOrUnion(source_owner)
          ? source_owner->info.struct_info
          : NULL;
  Struct* substitution_target = symbol->type->info.function.cxx_member_owner;
  // A hidden friend is a namespace-scope function; the class whose
  // injected-class-name its body uses (`return civil_time(step(...))`) is the
  // specialization that befriended it, instantiated from its template origin.
  Struct* befriending = symbol->member_lookup_class;
  if (substitution_source == NULL && substitution_target == NULL &&
      befriending != NULL && befriending->tag_symbol != NULL &&
      befriending->tag_symbol->type != NULL &&
      befriending->tag_symbol->type->template_origin != NULL &&
      befriending->tag_symbol->type->template_origin->type != NULL &&
      TypeIsStructOrUnion(befriending->tag_symbol->type->template_origin->type)) {
    substitution_source =
        befriending->tag_symbol->type->template_origin->type->info.struct_info;
    substitution_target = befriending;
  }
  TypeSubstitutionScope substitution = TypeParserPushTemplateSubstitution(
      &parser, substitution_source, substitution_target);
  size_t deferred_nested_body_mark = TypeDeferredNestedMemberBodyMark();
  QueueTemplateMemberFunctionDefinitionImpl(
      symbol, template_definition, &parser, template_arguments,
      /*allow_lazy=*/false);
  TypeFlushDeferredNestedMemberBodiesOutsideClass(&parser,
                                                  deferred_nested_body_mark);
  TypeParserPopTemplateSubstitution(&substitution);
  TypeParserDestruct(&parser);
  if (extended_args != NULL) {
    VectorDeleteWithContents(extended_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  if (combined_args != NULL) {
    VectorDeleteWithContents(combined_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  if (partial_owner_args != NULL) {
    VectorDeleteWithContents(partial_owner_args,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  if (own_empty_template_arguments) {
    VectorDestruct(&empty_template_arguments);
  }
}

/* Build the concrete function type for a function-template instantiation:
 * copy all function attributes from the template type `from`, substitute the
 * return type and each parameter (expanding parameter packs) against `args`,
 * and renumber argument slots. (The body is cloned separately.) */
static bool TemplateArgumentListMentionsUnspecializedNestedClass(Vector* args,
                                                                  int depth);

/* A nested class of a class that is still a template (`Outer<int>::State::Rcvr`
 * before `State<R>` is instantiated) is not the nested class of the
 * specialization.  A call instantiated on that type must be deduced again. */
static bool TypeMentionsUnspecializedNestedClass(TypeRecord* type, int depth) {
  if (type == NULL || depth > 8) {
    return false;
  }
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (TypeIsStructOrUnion(current) && current->info.struct_info != NULL) {
      Struct* parent = current->info.struct_info->lexical_parent;
      if (parent != NULL && parent->is_template) {
        return true;
      }
    }
    if (TemplateArgumentListMentionsUnspecializedNestedClass(
            current->template_arguments, depth + 1)) {
      return true;
    }
  }
  return false;
}

static bool TemplateArgumentListMentionsUnspecializedNestedClass(Vector* args,
                                                                  int depth) {
  if (args == NULL || depth > 8) {
    return false;
  }
  for (size_t i = 0; i < args->length; i++) {
    TemplateArgument* arg = args->value.p[i];
    if (arg == NULL) {
      continue;
    }
    if (TypeMentionsUnspecializedNestedClass(arg->type, depth + 1) ||
        TemplateArgumentListMentionsUnspecializedNestedClass(
            arg->pack_arguments, depth + 1)) {
      return true;
    }
  }
  return false;
}

/* `Rcvr(this)` in a constructor initializer can still name the nested class of
 * the class template (`Outer<int>::State::Rcvr`) after `State<R>` has been
 * instantiated.  The specialization's nested class is a different type, so
 * point the name at that class before the initializer is analyzed again. */
static bool RetargetConstructorNestedClassIdentifier(ASTNode* node, void* data,
                                                     int child_id,
                                                     VisitorMode mode) {
  (void)child_id;
  TemplateFunctionBodyClone* clone = data;
  if (mode != kVisitPreChildren || node == NULL || clone == NULL ||
      clone->to_owner == NULL || node->op != AST_OP(identifier)) {
    return true;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol == NULL || id->symbol->type == NULL ||
      !TypeIsStructOrUnion(id->symbol->type) ||
      id->symbol->type->info.struct_info == NULL ||
      id->symbol->type->info.struct_info->tag_name == NULL) {
    return true;
  }
  Struct* nested = id->symbol->type->info.struct_info;
  StructMember* member = FindStructMemberByName(clone->to_owner,
                                                 nested->tag_name->value);
  if (member == NULL || member->symbol == NULL ||
      member->symbol->type == NULL ||
      !TypeIsStructOrUnion(member->symbol->type) ||
      member->symbol->type->info.struct_info == NULL) {
    return true;
  }
  Struct* target = member->symbol->type->info.struct_info;
  if (nested == target) {
    if (node->type == NULL || !TypeIsStructOrUnion(node->type) ||
        node->type->info.struct_info != target) {
      Symbol* refreshed =
          target->tag_symbol != NULL ? target->tag_symbol : member->symbol;
      id->symbol = refreshed;
      ASTNodeSetType(node, refreshed->type);
      node->flags &= ~kASTAnalyzed;
    }
    return true;
  }
  // Only a nested class of this instantiation's pattern. A same-named class
  // nested in a sibling template is a different type.
  Struct* parent = nested->lexical_parent;
  bool same_pattern = parent == clone->to_owner ||
                      (clone->from_owner != NULL && parent == clone->from_owner);
  if (!same_pattern && parent != NULL && parent->is_template) {
    Struct* cursor = clone->to_owner;
    for (int depth = 0; cursor != NULL && depth < 4; depth++) {
      Symbol* origin_symbol =
          cursor->tag_symbol != NULL && cursor->tag_symbol->type != NULL
              ? cursor->tag_symbol->type->template_origin
              : NULL;
      Struct* origin =
          origin_symbol != NULL && origin_symbol->type != NULL &&
                  TypeIsStructOrUnion(origin_symbol->type)
              ? origin_symbol->type->info.struct_info
              : NULL;
      if (origin == NULL || origin == cursor) {
        break;
      }
      if (parent == origin) {
        same_pattern = true;
        break;
      }
      cursor = origin;
    }
  }
  if (!same_pattern) {
    return true;
  }
  Symbol* replacement =
      target->tag_symbol != NULL ? target->tag_symbol : member->symbol;
  id->symbol = replacement;
  ASTNodeSetType(node, replacement->type);
  node->flags &= ~kASTAnalyzed;
  return true;
}

static bool RebindMemberCallInstantiatedOnUnspecializedNestedClass(
    ASTNode* node, void* data, int child_id, VisitorMode mode) {
  (void)data;
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(structmember) || node->parent == NULL) {
    return true;
  }
  ASTNode* owner_expr = node->parent;
  ASTNode* call = owner_expr;
  if (owner_expr->op == AST_OP(dot) || owner_expr->op == AST_OP(arrow)) {
    call = owner_expr->parent;
  }
  if (call == NULL || call->op != AST_OP(call) ||
      ((VectorASTNode*)call)->left != owner_expr) {
    return true;
  }
  StructMemberASTNode* member_node = (StructMemberASTNode*)node;
  Symbol* symbol =
      member_node->member != NULL ? member_node->member->symbol : NULL;
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    return true;
  }
  Symbol* origin = symbol->type->info.function.template_origin;
  if (origin == NULL || origin->type == NULL || !TypeIsFunction(origin->type) ||
      !origin->flags.is_template) {
    return true;
  }
  if (!TemplateArgumentListMentionsUnspecializedNestedClass(
          symbol->type->template_arguments, 0)) {
    return true;
  }
  Struct* owner = origin->type->info.function.cxx_member_owner;
  if (owner == NULL) {
    return true;
  }
  StructMember* found = NULL;
  for (StructMember* candidate = FindStructMember(owner, &origin->name);
       candidate != NULL; candidate = candidate->overload_next) {
    if (candidate->symbol == origin) {
      found = candidate;
      break;
    }
  }
  if (found == NULL) {
    return true;
  }
  StructMemberASTNodeSetMember(member_node, found);
  if (member_node->template_arguments != NULL) {
    VectorDeleteWithContents(
        member_node->template_arguments,
        (VectorElementDestructor)TemplateArgumentDelete,
        /*free_element=*/false);
    member_node->template_arguments = NULL;
  }
  ASTNodeClearType(node);
  node->flags &= ~kASTAnalyzed;
  if (owner_expr != node) {
    ASTNodeClearType(owner_expr);
    owner_expr->flags &= ~kASTAnalyzed;
  }
  ASTNodeClearType(call);
  call->flags &= ~(kASTAnalyzed | kASTDependentFunctorCall);
  return true;
}

static void AnalyzeInsertedConstructorPreamble(TypeParser* parser,
                                               TypeRecord* from_func,
                                               Struct* source_owner,
                                               TypeRecord* func, Vector* body,
                                               size_t inserted_count,
                                               Vector* args,
                                               bool args_include_enclosing) {
  if (func == NULL || body == NULL) {
    return;
  }
  TemplateFunctionBodyClone clone;
  // Match CloneTemplateFunctionBody: for a member function *template* the
  // member's own template parameters are numbered after the enclosing class
  // parameters, so any explicit template arguments in the member-initializer
  // list (e.g. `value(std::forward<Arg>(arg))`) reference the member's own
  // parameters at their absolute index.  Rebasing by the template-parameter
  // base renumbers those remaining references down to the member's zero-based
  // arguments, exactly as the body clone does; without it the reference keeps
  // its enclosing-offset index and the later substitution silently drops the
  // explicit template argument (turning `forward<Arg>` into an un-deducible
  // `forward`).  For a non-member template constructor the base is 0, so this
  // is a no-op there.
  PrepareConstructorPreambleClone(&clone, parser, from_func, source_owner,
                                  func, args, args_include_enclosing);
  TypeRecord* saved_function = compiler->current_function;
  Struct* saved_access_context = compiler->current_class_access_context;
  compiler->current_function = func;
  TypeSubstitutionScope substitution = TypeParserPushTemplateSubstitution(
      parser,
      clone.from_owner != NULL && clone.to_owner != NULL
          ? clone.from_owner
          : parser->template_substitution_source,
      clone.from_owner != NULL && clone.to_owner != NULL
          ? clone.to_owner
          : parser->template_substitution_target);
  if (clone.from_owner != NULL && clone.to_owner != NULL) {
    compiler->current_class_access_context = clone.to_owner;
  }
  // Mem-initializers are analyzed here, sometimes while the caller is still
  // ranking an implicit conversion into this constructor.  That rank forbids a
  // second user-defined conversion; the mem-initializer is a separate
  // full-expression and must be allowed its own (`const char*` to
  // `string_view` for `UntypedFormatSpec`).
  bool saved_udc = SemanticSuspendUserDefinedConversionRank();
  if (inserted_count > body->length) {
    inserted_count = body->length;
  }
  for (size_t i = 0; i < inserted_count; i++) {
    ASTNode* stmt = body->value.p[i];
    ASTNode* substituted =
        ASTNodeClone(stmt, CloneTemplateFunctionBodyNode, &clone, NULL);
    if (substituted != NULL) {
      ASTNodeDelete(stmt);
      stmt = substituted;
      body->value.p[i] = stmt;
    }
    ASTNodeVisit(stmt, ClearAnalyzedFlagVisitor, 0, NULL);
    RewriteTemplateBodyIdentifiers(stmt, &clone.symbol_map);
    ASTNodeVisit(stmt, RetargetConstructorNestedClassIdentifier, 0, &clone);
    ASTNodeVisit(stmt, RebindMemberCallInstantiatedOnUnspecializedNestedClass,
                 0, NULL);
    stmt = ASTNodeVisitAndTransform(
        stmt, ReanalyzeClonedDependentFunctorCall, NULL);
    stmt = ASTNodeVisitAndTransform(
        stmt, ReanalyzeClonedResolvedCall, &clone);
    body->value.p[i] = stmt;
    ASTNodeVisit(stmt, AnalyzeFunctionTemplateCallActualsVisitor, 0, NULL);
    ASTNodeVisit(stmt, InstantiateClonedFunctionTemplateCallVisitor, 0, &clone);
    AnalyzeStatement(stmt);
    ASTNodeVisit(stmt, RefreshClonedCXXNewMetadataVisitor, 0, NULL);
    ASTNodeVisit(stmt, RebindClonedNewDeallocationVisitor, 0, NULL);
    stmt = ASTNodeVisitAndTransform(
        stmt, ReanalyzeClonedConcreteMemberCall, NULL);
    body->value.p[i] = stmt;
  }
  SemanticResumeUserDefinedConversionRank(saved_udc);
  compiler->current_function = saved_function;
  TypeParserPopTemplateSubstitution(&substitution);
  compiler->current_class_access_context = saved_access_context;
  MapDestruct(&clone.symbol_map);
  MapDestructWithContents(&clone.pack_symbol_map, DeleteMappedVector);
}

/* True if a template argument is still dependent and therefore the
 * instantiation it belongs to cannot be fully realized yet. Differs from
 * TemplateArgumentContainsTemplateParameter in that it inspects every pack
 * element regardless of kind. */
static ASTNode* ReanalyzeDeferredDependentAssignNode(
    ASTNode* node, void* data, ASTNodeTransformAction* action) {
  (void)data;
  if (node == NULL || (node->flags & kASTDeferredDependentAssign) == 0) {
    return node;
  }
  *action = kASTTransformSkipChildren;
  ASTNodeVisit(node, ClearAnalyzedFlagVisitor, 0, NULL);
  node->flags &= ~(kASTDeferredDependentAssign | kASTAnalyzed);
  ASTNodeClearType(node);
  ASTNode* parent = node->parent;
  int child_id = node->child_id;
  node->parent = NULL;
  ASTNode* analyzed = AnalyzeExpression(node);
  if (analyzed != NULL) {
    analyzed->parent = parent;
    analyzed->child_id = child_id;
  }
  return analyzed;
}

/* Walk an instantiated function body and re-analyze any deferred dependent
 * assignments (constructor mem-initializers whose right-hand side was still
 * dependent at the first instantiation stage).  Establishes the concrete
 * function as the current function so `this`/member references resolve. */
void ReanalyzeDeferredDependentAssignments(TypeParser* parser,
                                                  TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func) ||
      func->info.function.body == NULL) {
    return;
  }
  TypeRecord* saved_function = compiler->current_function;
  Struct* saved_access_context = compiler->current_class_access_context;
  compiler->current_function = func;
  if (func->info.function.cxx_member_owner != NULL) {
    compiler->current_class_access_context =
        func->info.function.cxx_member_owner;
  }
  func->info.function.body = ASTNodeVisitAndTransform(
      func->info.function.body, ReanalyzeDeferredDependentAssignNode, parser);
  compiler->current_function = saved_function;
  compiler->current_class_access_context = saved_access_context;
}

/* Instantiate a function template `templ` with explicit/deduced arguments
 * `args`. Completes defaulted/deduced arguments, builds the concrete function
 * type and body (caching to avoid duplicate instantiations), queues it for
 * emission, and returns the instantiation symbol. Returns `templ` unchanged if
 * arguments are still dependent or the definition is unavailable. */
void CloneInstantiatedMemberFunctionBody(TypeParser* parser,
                                                Struct* owner, Symbol* symbol,
                                                Symbol* template_definition,
                                                Struct* substitution_source,
                                                Vector* args) {
  TypeSubstitutionScope substitution = TypeParserPushTemplateSubstitution(
      parser, substitution_source, owner);
  // A virtual member function is referenced from the class's vtable, not (only)
  // from direct call sites, so the lazy "define on first direct call" scheme
  // would leave it undefined and the vtable slot pointing at a missing symbol.
  // Emit its body eagerly, matching how a normal class always defines its
  // virtuals.  (A pure virtual has no body and is filtered out inside the queue
  // helper.)
  bool is_virtual = symbol != NULL && symbol->type != NULL &&
                    TypeIsFunction(symbol->type) &&
                    (symbol->type->info.function.is_virtual ||
                     symbol->type->info.function.is_pure_virtual);
  QueueTemplateMemberFunctionDefinitionImpl(symbol, template_definition, parser,
                                            args, /*allow_lazy=*/!is_virtual);
  TypeParserPopTemplateSubstitution(&substitution);
}

/* Instantiate a member function of a class template into the concrete `owner`.
 * Sets up the source->target struct substitution (so self-type references in
 * the signature/body resolve to the instantiation), builds the concrete
 * function type, names constructors/destructors after the instantiated tag,
 * and mangles the symbol.  The body clone is deferred: the information needed
 * to clone it is appended to `pending` and run after all member signatures are
 * in place (so a body may reference later-declared members).  Returns the new
 * member. */
