//
//  semantics.c
//  c_compiler
//
//  Created by David Allison on 11/7/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "semantics.h"
#include <string.h>
#include "compiler.h"
#include "symbol_table.h"
#include "contracts.h"
#include "coro_semantics.h"
#include "errors.h"
#include "expr_evaluator.h"
#include "macro_expansion.h"
#include "expr_semantics.h"
#include "init_semantics.h"
#include "member_pointer.h"
#include "lex.h"
#include "reflection_semantics.h"
#include "statement_semantics.h"
#include "type_special_member.h"
#include "var_analysis.h"

static int semantic_catch_depth = 0;

static bool SemanticExpressionRequiresASTConstexpr(ASTNode* node, void* data) {
  (void)data;
  return node != NULL &&
         (((node->flags & kASTRequiresASTConstexpr) != 0) ||
          (node->op == AST_OP(identifier) &&
           ((IdentifierASTNode*)node)->symbol != NULL &&
           ((IdentifierASTNode*)node)->symbol->requires_ast_constexpr));
}

void SemanticEnterCatchHandler(void) {
  semantic_catch_depth++;
}

void SemanticLeaveCatchHandler(void) {
  if (semantic_catch_depth > 0) {
    semantic_catch_depth--;
  }
}

bool SemanticInCatchHandler(void) {
  return semantic_catch_depth > 0;
}

static TypeRecord* DeduceCXXInitializerListAuto(ASTNode* initializer,
                                                ASTNode* diagnostic_node) {
  if (!CompilerIsCXX() || initializer == NULL) {
    return NULL;
  }
  if (initializer->op == AST_OP(expr_init)) {
    initializer = ((ExpressionInitializerASTNode*)initializer)->expr;
  }
  if (initializer == NULL || initializer->op != AST_OP(braced_init)) {
    return NULL;
  }
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
  if (braced->initializers->length == 0) {
    SemanticError(diagnostic_node,
                  "Cannot deduce auto type from empty braced initializer");
    return NULL;
  }

  // [temp.deduct.call]: each element is deduced as P, with array-to-pointer
  // and function-to-pointer decay, so string literals of different lengths
  // deduce `initializer_list<const char*>`.
  TypeRecord* element_type = NULL;
  for (size_t i = 0; i < braced->initializers->length; i++) {
    ASTNode* element = braced->initializers->value.p[i];
    if (element == NULL || element->op != AST_OP(expr_init)) {
      TypeRecordDelete(element_type);
      SemanticError(diagnostic_node,
                    "Cannot deduce auto type from braced initializer");
      return NULL;
    }
    ExpressionInitializerASTNode* expr_init =
        (ExpressionInitializerASTNode*)element;
    expr_init->expr = AnalyzeExpression(expr_init->expr);
    TypeRecord* decayed =
        expr_init->expr != NULL
            ? TypeDecayForByValueDeduction(expr_init->expr->type)
            : NULL;
    if (decayed == NULL) {
      TypeRecordDelete(element_type);
      SemanticError(diagnostic_node,
                    "Cannot deduce auto type from braced initializer");
      return NULL;
    }
    if (element_type == NULL) {
      element_type = decayed;
    } else if (!TypeEqual(element_type, decayed)) {
      TypeRecordDelete(decayed);
      TypeRecordDelete(element_type);
      SemanticError(diagnostic_node,
                    "Cannot deduce auto type from mixed braced initializer types");
      return NULL;
    } else {
      TypeRecordDelete(decayed);
    }
  }

  TypeRecord* deduced =
      TypeInstantiateCXXInitializerList(&compiler->syntax, element_type);
  TypeRecordDelete(element_type);
  if (deduced == NULL) {
    SemanticError(diagnostic_node,
                  "std::initializer_list must be declared before auto braced deduction");
  }
  return deduced;
}

void SemanticError(ASTNode* node, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  VSemanticError(node, format, ap);
  va_end(ap);
}

void VSemanticError(ASTNode* node, const char* format, va_list ap) {
  if (AbortsOnError()) {
    longjmp(error_abort_state, 1);
  }
  SourceLocation location =
      node != NULL ? node->location : SOURCE_LOCATION_MISSING;
  if (VReportErrorAtLocation(location, format, ap)) {
    ReportMacroExpansionNotes(location);
  }
}

bool SemanticWarning(ASTNode* node, const char* warn, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  bool emitted = VSemanticWarning(node, warn, format, ap);
  va_end(ap);
  return emitted;
}

void SemanticNote(ASTNode* node, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  VReportNoteAtLocation(node->location, format, ap);
  va_end(ap);
}

void SemanticNoteAtLocation(SourceLocation location, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  VReportNoteAtLocation(location, format, ap);
  va_end(ap);
}

static bool SymbolIsCompilerGenerated(Symbol* symbol) {
  if (symbol == NULL) {
    return false;
  }
  if (symbol->flags.is_temp || symbol->flags.invented) {
    return true;
  }
  if (strncmp(symbol->name.value, "__builtin_", 10) == 0 ||
      strncmp(symbol->name.value, "__invented__", 12) == 0) {
    return true;
  }
  const char* filename;
  int lineno;
  int start, end;
  DecodeSourceLocation(symbol->location, &filename, &lineno, &start, &end);
  return filename != NULL && strcmp(filename, "builtin") == 0;
}

void SemanticSymbolWarning(Symbol* symbol, const char* warn, const char* format, ...) {
  va_list ap;
  va_start(ap, format);
  if (SymbolIsCompilerGenerated(symbol)) {
    va_end(ap);
    return;
  }
  VReportWarningAtLocation(symbol->location, warn, format, ap);
  va_end(ap);
}

static bool NodeIsCompilerGenerated(ASTNode* node) {
  if (node == NULL) {
    return false;
  }
  switch (node->op) {
    case AST_OP(identifier): {
      Symbol* sym = ((IdentifierASTNode*)node)->symbol;
      return SymbolIsCompilerGenerated(sym);
    }
    case AST_OP(builtin_va_start):
    case AST_OP(builtin_va_arg):
    case AST_OP(builtin_va_end):
    case AST_OP(builtin_va_copy):
    case AST_OP(builtin_atomic_load):
    case AST_OP(builtin_atomic_store):
    case AST_OP(builtin_atomic_fetch_add):
    case AST_OP(builtin_atomic_fetch_sub):
    case AST_OP(builtin_atomic_fetch_and):
    case AST_OP(builtin_atomic_fetch_or):
    case AST_OP(builtin_atomic_fetch_xor):
    case AST_OP(builtin_atomic_add_fetch):
    case AST_OP(builtin_atomic_sub_fetch):
    case AST_OP(builtin_atomic_exchange):
    case AST_OP(builtin_atomic_compare_exchange_bool):
    case AST_OP(builtin_atomic_compare_exchange_val):
    case AST_OP(builtin_atomic_compare_exchange_n):
    case AST_OP(builtin_atomic_fence):
    case AST_OP(builtin_expect):
    case AST_OP(builtin_prefetch):
    case AST_OP(builtin_start_lifetime):
    case AST_OP(builtin_observable_checkpoint):
    case AST_OP(builtin_trap):
    case AST_OP(builtin_unreachable):
    case AST_OP(builtin_is_constant_evaluated):
    case AST_OP(builtin_alloca):
    case AST_OP(builtin_frame_address):
    case AST_OP(builtin_return_address):
    case AST_OP(builtin_types_compatible_p):
      return true;
    case AST_OP(label): {
      LabelASTNode* label = (LabelASTNode*)node;
      return label->named;
    }
    default:
      return false;
  }
}

static bool FindCompilerGeneratedNode(ASTNode* node, void* data, int child_id,
                                      VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return !*(bool*)data;
  }
  bool* found = data;
  if (*found) {
    return false;
  }
  *found = NodeIsCompilerGenerated(node);
  return !*(bool*)data;
}

bool SemanticNodeIsCompilerGenerated(ASTNode* node) {
  bool found = false;
  ASTNodeVisit(node, FindCompilerGeneratedNode, 0, &found);
  return found;
}

bool VSemanticWarning(ASTNode* node, const char* warn, const char* format,
                      va_list ap) {
  if (SemanticNodeIsCompilerGenerated(node)) {
    return false;
  }
  bool emitted =
      VReportWarningAtLocation(node->location, warn, format, ap);
  if (emitted) {
    ReportMacroExpansionNotes(node->location);
  }
  return emitted;
}

// True for the declared type `auto&&`, which is a forwarding reference rather
// than a plain rvalue reference ([dcl.type.auto.deduct]/[temp.deduct.call]).
static bool AutoTypeIsForwardingReference(TypeRecord* type) {
  return CompilerIsCXX() && type != NULL &&
         type->declarator == kDeclRValueReference && type->next != NULL &&
         type->next->declarator == kDeclPrimitive &&
         (type->next->type & kTypeAuto) != 0;
}

static bool LambdaInitializerHasConcreteClosureType(
    ASTNode* initializer, TypeRecord* initializer_type) {
  ASTNode* expr = initializer;
  if (expr != NULL && expr->op == AST_OP(expr_init)) {
    expr = ((ExpressionInitializerASTNode*)expr)->expr;
  }
  if (expr == NULL || (expr->flags & kASTLambdaExpression) == 0 ||
      !TypeIsStructOrUnion(initializer_type) ||
      initializer_type->info.struct_info == NULL) {
    return false;
  }
  Struct* closure = initializer_type->info.struct_info;
  for (size_t i = 0; i < closure->members.length; i++) {
    StructMember* member = closure->members.value.p[i];
    if (member == NULL || member->symbol == NULL ||
        TypeIsFunction(member->symbol->type)) {
      continue;
    }
    if (TypeContainsTemplateParameter(member->symbol->type)) {
      return false;
    }
  }
  return true;
}

ASTNode* SemanticAnalyzeDeducedInitializer(Symbol* sym, ASTNode* initializer) {
  ASTNode* saved_decltype_operand = compiler->decltype_operand;
  if (sym != NULL && sym->type != NULL && initializer != NULL &&
      sym->type->declarator == kDeclPrimitive &&
      (sym->type->type & kTypeDecltypeAuto) != 0) {
    compiler->decltype_operand =
        initializer->op == AST_OP(expr_init)
            ? ((ExpressionInitializerASTNode*)initializer)->expr
            : initializer;
  }
  initializer = AnalyzeExpression(initializer);
  compiler->decltype_operand = saved_decltype_operand;
  return initializer;
}

// True when an initializer still names another local whose placeholder type
// has not been deduced. Deducing from the recovery type attached to that use
// would permanently turn a dependent `auto it = result.first` into `int`.
static bool InitializerReferencesUndeducedAuto(ASTNode* node, void* data) {
  Symbol* self = data;
  if (node == NULL || node->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  return symbol != NULL && symbol != self && symbol->type != NULL &&
         TypeContainsAuto(symbol->type);
}

bool SemanticDeduceAutoType(Symbol* sym, ASTNode* initializer,
                            ASTNode* diagnostic_node) {
  if (sym == NULL || !TypeContainsAuto(sym->type)) {
    return true;
  }
  if (initializer == NULL) {
    SemanticError(diagnostic_node, "auto variable requires an initializer");
    return false;
  }
  ASTNode* value_initializer = initializer;
  if (value_initializer->op == AST_OP(init)) {
    value_initializer = ((BinaryASTNode*)value_initializer)->right;
  }
  if (!CompilerIsCXX()) {
    ASTNode* initializer_expr = value_initializer;
    if (initializer_expr != NULL &&
        initializer_expr->op == AST_OP(expr_init)) {
      initializer_expr =
          ((ExpressionInitializerASTNode*)initializer_expr)->expr;
    }
    if (initializer_expr == NULL || initializer_expr->type == NULL) {
      SemanticError(diagnostic_node, "Cannot deduce auto type for %s",
                    sym->name.value);
      return false;
    }
    TypeRecord* deduced =
        TypeDecayForByValueDeduction(initializer_expr->type);
    if (deduced == NULL) {
      SemanticError(diagnostic_node, "Cannot deduce auto type for %s",
                    sym->name.value);
      return false;
    }
    SetQualifiers(deduced, GetQualifiers(deduced) | GetQualifiers(sym->type));
    TypeRecordCalculateSize(deduced);
    SymbolSetType(sym, deduced);
    SemanticReanalyzeAfterAutoDeduction();
    return true;
  }
  if (ASTNodeAny(value_initializer, InitializerReferencesUndeducedAuto, sym)) {
    if (sym->type != NULL && !TypeIsUnknown(sym->type)) {
      TypeRecord* placeholder = TypeRecordCopy(sym->type);
      placeholder->type |= kTypeUnknown;
      SymbolSetType(sym, placeholder);
    }
    return true;
  }
  // A dependent initializer only has a placeholder type while its enclosing
  // template is parsed. Preserve the declared auto type so deduction runs
  // against the concrete initializer in each specialization. During that
  // specialization, nested generic lambdas can remain expression-dependent on
  // their own parameters even though their closure type is now concrete; in
  // that case auto deduction must proceed.
  TypeRecord* dependency_type = value_initializer->type;
  if (value_initializer->op == AST_OP(expr_init)) {
    ASTNode* expr = ((ExpressionInitializerASTNode*)value_initializer)->expr;
    dependency_type = expr != NULL ? expr->type : NULL;
  }
  bool concrete_lambda =
      LambdaInitializerHasConcreteClosureType(initializer, dependency_type);
  if (CompilerIsCXX() && ExpressionIsTemplateDependent(initializer) &&
      !concrete_lambda) {
    TypeRecord* concrete_init_type = dependency_type;
    if (concrete_init_type == NULL &&
        value_initializer->op == AST_OP(expr_init)) {
      ASTNode* expr = ((ExpressionInitializerASTNode*)value_initializer)->expr;
      if (expr != NULL && expr->op == AST_OP(identifier)) {
        Symbol* init_sym = ((IdentifierASTNode*)expr)->symbol;
        concrete_init_type = init_sym != NULL ? init_sym->type : NULL;
      }
    }
    if (concrete_init_type == NULL || TypeIsUnknown(concrete_init_type) ||
        TypeContainsAuto(concrete_init_type) ||
        TypeContainsTemplateParameter(concrete_init_type)) {
      // The placeholder must itself look dependent.  Otherwise `const auto p =
      // dependent_call(); p.second` type-checks `p` as a concrete `auto` and
      // rejects the member access before instantiation deduces `p`.
      if (sym->type != NULL && !TypeIsUnknown(sym->type)) {
        sym->type->type |= kTypeUnknown;
      }
      return true;
    }
  }

  bool decltype_auto =
      sym->type->declarator == kDeclPrimitive &&
      (sym->type->type & kTypeDecltypeAuto) != 0;
  ASTNode* deduction_initializer = value_initializer;
  if (deduction_initializer->op == AST_OP(braced_init) &&
      ((BracedInitializerASTNode*)deduction_initializer)
          ->is_direct_list_initializer) {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)deduction_initializer;
    // [dcl.spec.auto]: direct-list-initialization of auto must contain exactly
    // one assignment-expression and deduces from that expression.  In
    // contrast, copy-list-initialization (`auto x = {...}`) deduces
    // std::initializer_list from all elements.
    if (braced->initializers == NULL ||
        braced->initializers->length != 1 ||
        braced->initializers->value.p[0] == NULL ||
        ((ASTNode*)braced->initializers->value.p[0])->op != AST_OP(expr_init)) {
      SemanticError(
          diagnostic_node,
          "Direct-list-initialization of auto requires exactly one expression");
      return false;
    }
    ExpressionInitializerASTNode* only =
        braced->initializers->value.p[0];
    only->expr = AnalyzeExpression(only->expr);
    deduction_initializer = (ASTNode*)only;
  }
  if (deduction_initializer->op == AST_OP(braced_init)) {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)deduction_initializer;
    if (braced->initializers != NULL &&
        braced->initializers->length == 1) {
      ASTNode* only = braced->initializers->value.p[0];
      if (only != NULL && only->op == AST_OP(designated_init)) {
        DesignatedInitializerASTNode* designated =
            (DesignatedInitializerASTNode*)only;
        if (designated->designators == NULL ||
            designated->designators->length == 0) {
          deduction_initializer = designated->init;
        }
      }
    }
  }
  TypeRecord* initializer_type = deduction_initializer->type;
  TypeRecord* deduced =
      decltype_auto ? NULL
                    : DeduceCXXInitializerListAuto(deduction_initializer,
                                                   diagnostic_node);
  if (deduced != NULL) {
    SymbolSetType(sym, deduced);
    if (!TypeContainsAuto(sym->type)) {
      SemanticReanalyzeAfterAutoDeduction();
    }
    return true;
  }
  ASTNode* initializer_expr = deduction_initializer;
  if (deduction_initializer->op == AST_OP(expr_init)) {
    ExpressionInitializerASTNode* expr_init =
        (ExpressionInitializerASTNode*)deduction_initializer;
    initializer_expr = expr_init->expr;
    initializer_type = expr_init->expr->type;
  }
  if (decltype_auto) {
    if (initializer_expr == NULL ||
        initializer_expr->op == AST_OP(braced_init)) {
      SemanticError(diagnostic_node,
                    "Cannot deduce decltype(auto) from braced initializer");
      return false;
    }
    deduced = TypeDeduceDecltypeAuto(initializer_expr);
  } else if (sym->type->declarator == kDeclPrimitive &&
             initializer_type != NULL &&
             !sym->is_structured_binding_object) {
    // [dcl.type.auto.deduct]: plain `auto` deduces as a by-value parameter,
    // dropping top-level cv (`auto r = *this;` in a const member is not const).
    // [dcl.struct.bind] copies an array initializer instead of decaying it.
    TypeRecord* decayed = TypeDecayForByValueDeduction(initializer_type);
    deduced = decayed != NULL ? TypeDeduceAuto(sym->type, decayed) : NULL;
  } else {
    deduced = TypeDeduceAuto(sym->type, initializer_type);
  }
  bool forwarding_reference = AutoTypeIsForwardingReference(sym->type);
  if (deduced == NULL) {
    SemanticError(diagnostic_node, "Cannot deduce auto type for %s",
                  sym->name.value);
    return false;
  }
  // Collapse `T& &&` to `T&`: `auto&& x = lvalue;` declares an lvalue
  // reference.  Without this the idiomatic `for (auto&& x : range)` -- and the
  // `auto&&` hidden variables the range-for lowering itself introduces -- are
  // rejected for binding an rvalue reference to an lvalue.
  if (forwarding_reference && deduced->declarator == kDeclRValueReference &&
      initializer_expr != NULL &&
      initializer_expr->value_category == kValueCategoryLvalue) {
    deduced->declarator = kDeclReference;
    TypeRecordCalculateSize(deduced);
  }
  SymbolSetType(sym, deduced);
  if (!TypeContainsAuto(sym->type)) {
    SemanticReanalyzeAfterAutoDeduction();
  }
  return true;
}

static bool ConvertClassOperandToScalar(ASTNode* from);

void SemanticCheckScalarType(ASTNode* node) {
  if (node == NULL) {
    return;
  }
  if (TypeIsVoid(node->type)) {
    SemanticError(node, "Illegal use of void type");
    return;
  }
  if (!TypeIsScalar(node->type) && !ConvertClassOperandToScalar(node)) {
    SemanticError(node, "Illegal use of composite type (struct or union)");
  }
}

// Check that we've used all local variables and parameters and emit a warning
// for each unused one.  Unused locals generally point to a programming error
// where an inner scope variable hides an outer scope of the same name; unused
// parameters (-Wunused-parameter, part of -Wextra) are off by default because
// it is common for parameters to be unused deliberately.
static void CheckForUnusedLocalSymbols(const Vector* locals, ASTNode* node) {
  String function_name;
  StringInit(&function_name, NULL);
  if (node != NULL && node->type != NULL && TypeIsFunction(node->type)) {
    SymbolFunctionDiagnosticName(node->type->info.function.symbol,
                                 &function_name);
  }
  for (size_t i = 0; i < locals->length; i++) {
    Symbol* symbol = locals->value.p[i];
    if (symbol->flags.is_temp || symbol->flags.invented ||
        symbol->flags.is_name_independent || symbol->name.length == 0 ||
        SymbolHasAttribute(symbol, "unused")) {
      continue;
    }
    // A typedef/alias declared in a function body is diagnosed separately and
    // is never reported as an "unused variable".  Typedef names are marked used
    // when they are resolved as a type (see type_parse.c).
    if (StorageIs(symbol->storage, STO(typedef))) {
      if (!symbol->flags.used) {
        SemanticSymbolWarning(symbol, "unused-local-typedef",
                              "typedef '%s' is not used in function '%s'",
                              symbol->name.value, function_name.value);
      }
      continue;
    }
    if (!symbol->flags.used) {
      SemanticSymbolWarning(symbol, "unused-variable",
                            "Local variable '%s' is not used in function '%s'",
                            symbol->name.value, function_name.value);
      continue;
    }
    // Referenced, but only ever assigned to: its value is never observed.
    // Restricted to scalar objects (matching clang): assigning a whole struct
    // or union can be a meaningful operation even if the result is not read.
    if (!symbol->is_read && TypeIsScalar(symbol->type)) {
      SemanticSymbolWarning(
          symbol, "unused-but-set-variable",
          "Variable '%s' is set but never used in function '%s'",
          symbol->name.value, function_name.value);
    }
  }
  // Parameters live in the function type's prototype rather than in
  // all_local_symbols, so they are checked separately here.  This mirrors the
  // per-function-definition treatment of locals above (template patterns never
  // reach SemanticAnalyzeFunction, so this only fires for concrete functions).
  if (node != NULL && node->type != NULL && TypeIsFunction(node->type)) {
    Vector* prototype = &node->type->info.function.prototype;
    for (size_t i = 0; i < prototype->length; i++) {
      Symbol* param = prototype->value.p[i];
      if (param == NULL) {
        continue;
      }
      // Skip the implicit 'this' parameter of C++ member functions.
      if (StringEqual(&param->name, "this")) {
        continue;
      }
      // Skip unnamed parameters: an unnamed parameter cannot be used, so it is
      // clearly intentional (common in C prototypes and C++ overloads/interface
      // conformance).
      if (param->name.length == 0) {
        continue;
      }
      if (param->flags.used || param->flags.is_temp || param->flags.invented ||
          SymbolHasAttribute(param, "unused")) {
        continue;
      }
      SemanticSymbolWarning(param, "unused-parameter",
                            "Parameter '%s' is not used in function '%s'",
                            param->name.value, function_name.value);
    }
  }
  StringDestruct(&function_name);
}

static void CheckVLAArgs(Syntax* syntax, ASTNode* node) {
  Vector* prototype = &node->type->info.function.prototype;
  for (size_t i = 0; i < prototype->length; i++) {
    Symbol* arg = prototype->value.p[i];
    if (TypeIsVLA(arg->type)) {
      // Variable length array, check that all the dimensions are
      // bound to variables.
      if (arg->type->info.array.is_placeholder_vla) {
        SemanticError(node,
                      "Variable length array '%s' dimensions must be bound "
                      "to a variable in function definition", arg->name.value);
      }
    }
  }
}

static bool NodeIsZero(ASTNode* node) {
  switch (node->op) {
    case AST_OP(number): {
      ConstantASTNode* c = (ConstantASTNode*)node;
      return c->value.ivalue == 0;
      }
    case AST_OP(question): {      // Conditional expression:
      node = ((BinaryASTNode*)node)->right;     // Colon.
      if (node == NULL || node->op != AST_OP(colon)) {
        return false;
      }
      ASTNode* left = ((BinaryASTNode*)node)->left;
      ASTNode* right = ((BinaryASTNode*)node)->right;
      return left != NULL && right != NULL &&
             NodeIsZero(left) && NodeIsZero(right);
    }
    case AST_OP(cast): {      // cast
      CastASTNode* c = (CastASTNode*)node;
      return c->expr != NULL && NodeIsZero(c->expr);
    }
    case AST_OP(expr_init): {
      ASTNode* expr = ((ExpressionInitializerASTNode*)node)->expr;
      return expr != NULL && NodeIsZero(expr);
    }
    default:
    return false;
  }
}

// [conv.ptr]: since C++11 (CWG 903) only an integer literal with value zero is
// a null pointer constant, so an explicit cast of zero is not.  C and C++98
// take any integer constant expression equal to zero.
static bool NodeIsNullPointerConstant(ASTNode* node) {
  if (!CompilerCXXAtLeast(kLanguageStandardCXX11)) {
    return NodeIsZero(node);
  }
  if (node->op == AST_OP(expr_init)) {
    ASTNode* expr = ((ExpressionInitializerASTNode*)node)->expr;
    return expr != NULL && NodeIsNullPointerConstant(expr);
  }
  return node->op == AST_OP(number) &&
         ((ConstantASTNode*)node)->value.ivalue == 0 &&
         ZeroConstantIsNullPointerLiteral(node);
}

// An integer literal zero converted to a pointer is the null pointer value and
// must take the pointer's width; backends size stack arguments from the value
// type, so a 32-bit literal would leave the pointer's upper half undefined.
static void RetypeNullPointerLiteral(ASTNode* from, TypeRecord* to) {
  if (from->op == AST_OP(expr_init)) {
    ASTNode* expr = ((ExpressionInitializerASTNode*)from)->expr;
    if (expr != NULL) {
      RetypeNullPointerLiteral(expr, to);
    }
    return;
  }
  if (from->op == AST_OP(number) && from->type != NULL &&
      TypeIsIntegral(from->type)) {
    ASTNodeSetType(from, to);
  }
}

typedef struct {
  TypeRecord* function;
  Vector* locals;
} LambdaCaptureDiag;

static bool FunctionIsLambdaCallOperator(TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func)) {
    return false;
  }
  FunctionInfo* info = &func->info.function;
  Symbol* symbol = info->symbol;
  Struct* owner = info->cxx_member_owner;
  return owner != NULL && owner->tag_symbol != NULL &&
         owner->tag_symbol->flags.invented && symbol != NULL &&
         symbol->name.value != NULL &&
         strcmp(symbol->name.value, "operator()") == 0;
}

static bool FunctionPrototypeContainsSymbol(TypeRecord* func, Symbol* symbol) {
  if (func == NULL || symbol == NULL || !TypeIsFunction(func)) {
    return false;
  }
  Vector* prototype = &func->info.function.prototype;
  for (size_t i = 0; i < prototype->length; i++) {
    if (prototype->value.p[i] == symbol) {
      return true;
    }
  }
  return false;
}

static bool LambdaBodyDeclaresSymbol(Vector* locals, Symbol* symbol) {
  if (locals == NULL || symbol == NULL) {
    return false;
  }
  for (size_t i = 0; i < locals->length; i++) {
    if (locals->value.p[i] == symbol) {
      return true;
    }
  }
  return false;
}

// A local automatic of an enclosing function.  The lambda's own parameters and
// body locals are excluded by the caller.  Constants, globals, and functions
// are not objects that need a capture.
static bool SymbolRequiresLambdaCapture(Symbol* symbol) {
  if (symbol == NULL || symbol->name.value == NULL) {
    return false;
  }
  if (symbol->flags.is_template_parameter || symbol->flags.is_template ||
      symbol->flags.is_concept ||
      (symbol->type != NULL && TypeIsFunction(symbol->type))) {
    return false;
  }
  if (StorageIs(symbol->storage, STO(static) | STO(extern) | STO(typedef))) {
    return false;
  }
  bool is_this = symbol->flags.is_argument &&
                 strcmp(symbol->name.value, "this") == 0;
  if (symbol->flags.invented && !is_this) {
    return false;
  }
  if (symbol->flags.value_set && symbol->storage == STO(implicit) &&
      !(symbol->flags.is_constexpr && symbol->type != NULL &&
        (TypeIsArray(symbol->type) || TypeIsStructOrUnion(symbol->type)))) {
    return false;
  }
  if (!symbol->flags.is_argument && !symbol->flags.is_local &&
      !symbol->flags.is_block_scope) {
    return false;
  }
  Symbol* global = FindGlobalSymbol(&symbol->name);
  return global != symbol;
}

static bool CollectFunctionBodyLocal(ASTNode* node, void* data, int child_id,
                                     VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  Vector* locals = data;
  if (node->op == AST_OP(vardecl)) {
    Symbol* symbol = ((VariableDeclarationASTNode*)node)->symbol;
    if (symbol != NULL) {
      VectorAppend(locals, symbol);
    }
    return true;
  }
  if (node->op == AST_OP(catch)) {
    Symbol* symbol = ((CatchASTNode*)node)->symbol;
    if (symbol != NULL) {
      VectorAppend(locals, symbol);
    }
    return true;
  }
  if (node->op == AST_OP(structured_binding)) {
    StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
    if (binding->symbols != NULL) {
      for (size_t i = 0; i < binding->symbols->length; i++) {
        Symbol* symbol = binding->symbols->value.p[i];
        if (symbol != NULL) {
          VectorAppend(locals, symbol);
        }
      }
    }
    if (binding->condition_symbol != NULL) {
      VectorAppend(locals, binding->condition_symbol);
    }
  }
  return true;
}

static bool ConstexprIfConditionIsDependent(ASTNode* cond) {
  if (cond == NULL) {
    return true;
  }
  if (ExpressionIsTemplateDependent(cond)) {
    return true;
  }
  return cond->type != NULL &&
         (TypeIsUnknown(cond->type) ||
          TypeContainsTemplateParameter(cond->type));
}

// `selected` is set only when the condition is already a constant.  A
// dependent condition has not chosen a branch, so neither branch is an
// odr-use yet.
static bool ConstexprIfSelectedBranch(IfStatementASTNode* if_node,
                                      ASTNode** selected) {
  *selected = NULL;
  ASTNode* cond = if_node->cond;
  if (cond == NULL || ConstexprIfConditionIsDependent(cond)) {
    return false;
  }
  int64_t value = 0;
  bool folded = false;
  if (cond->op == AST_OP(number)) {
    value = ((ConstantASTNode*)cond)->value.ivalue;
    folded = true;
  } else if (EvaluateIntegerExpression(cond, &value)) {
    folded = true;
  }
  if (!folded) {
    return false;
  }
  *selected = value != 0 ? if_node->if_part : if_node->else_part;
  return true;
}

static bool ConstexprScalarType(TypeRecord* type) {
  return type != NULL && !TypeIsReference(type) && !TypeIsArray(type) &&
         !TypeIsStructOrUnion(type) &&
         (TypeIsIntegral(type) || TypeIsEnum(type) ||
          TypeIsFloatingPoint(type));
}

// `constexpr int kSize = T::kFixed; [&]{ out += kSize; }` inside a function
// template reads a value, it does not odr-use the automatic. The pattern is
// checked before T is known, so the local has no value yet.
static bool ConstexprScalarAwaitingTemplateValue(TypeRecord* lambda,
                                                 Symbol* symbol) {
  if (lambda == NULL || !TypeIsFunction(lambda) || symbol == NULL ||
      !symbol->flags.is_constexpr || symbol->flags.value_set ||
      !ConstexprScalarType(symbol->type)) {
    return false;
  }
  // Checked while instantiating, before the local's initializer is folded.
  if (compiler->template_instantiation_depth > 0 ||
      lambda->info.function.template_origin != NULL) {
    return true;
  }
  Struct* owner = lambda->info.function.cxx_member_owner;
  Symbol* enclosing = owner != NULL ? owner->access_enclosing_function : NULL;
  if (enclosing == NULL || enclosing->type == NULL ||
      !TypeIsFunction(enclosing->type)) {
    return false;
  }
  if (enclosing->type->info.function.template_origin != NULL) {
    return true;
  }
  if (enclosing->flags.is_template ||
      TypeContainsTemplateParameter(enclosing->type) ||
      FunctionExtraOf(&enclosing->type->info.function)->template_parameter_count >
          0) {
    return true;
  }
  return false;
}

static ASTNode* DiagnoseUncapturedLambdaNode(ASTNode* node, void* data,
                                            ASTNodeTransformAction* action) {
  if (node == NULL) {
    return node;
  }
  // Operands of these operators are not potentially evaluated, so naming an
  // automatic there does not require a capture.
  if (node->op == AST_OP(sizeof) || node->op == AST_OP(alignof) ||
      node->op == AST_OP(noexcept_expr) || node->op == AST_OP(typeid) ||
      node->op == AST_OP(requires_expr)) {
    *action = kASTTransformSkipChildren;
    return node;
  }
  if (node->op == AST_OP(if)) {
    IfStatementASTNode* if_node = (IfStatementASTNode*)node;
    if (if_node->is_constexpr) {
      ASTNodeVisitAndTransform(if_node->cond, DiagnoseUncapturedLambdaNode,
                              data);
      ASTNode* selected = NULL;
      if (ConstexprIfSelectedBranch(if_node, &selected)) {
        ASTNodeVisitAndTransform(selected, DiagnoseUncapturedLambdaNode, data);
      }
      *action = kASTTransformSkipChildren;
      return node;
    }
  }
  if (node->op != AST_OP(identifier)) {
    return node;
  }
  LambdaCaptureDiag* diag = data;
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  Symbol* symbol = id->symbol;
  if (symbol == NULL ||
      FunctionPrototypeContainsSymbol(diag->function, symbol) ||
      LambdaBodyDeclaresSymbol(diag->locals, symbol) ||
      !SymbolRequiresLambdaCapture(symbol) ||
      ConstexprScalarAwaitingTemplateValue(diag->function, symbol)) {
    return node;
  }
  SemanticError(node, "'%s' is not captured", symbol->name.value);
  return node;
}

// An automatic variable from an enclosing function that is odr-used in this
// lambda and was not rewritten to a capture access.  Code generation would
// otherwise look the enclosing parameter up in this function's prototype and
// abort.  Uses in a discarded `if constexpr` branch, or in an unevaluated
// operand, are not odr-uses.
static void DiagnoseUncapturedLambdaAutomatics(TypeRecord* func) {
  if (!CompilerIsCXX() || !FunctionIsLambdaCallOperator(func) ||
      func->info.function.body == NULL) {
    return;
  }
  Vector locals;
  VectorInit(&locals);
  ASTNodeVisit(func->info.function.body, CollectFunctionBodyLocal, 0, &locals);
  LambdaCaptureDiag diag = {func, &locals};
  ASTNodeVisitAndTransform(func->info.function.body,
                           DiagnoseUncapturedLambdaNode, &diag);
  VectorDestruct(&locals);
}

void SemanticAnalyzeFunction(Syntax* syntax, ASTNode* node) {
  (void)syntax;
  TypeRecord* saved_current_function = compiler->current_function;
  Struct* saved_class_access_context =
      compiler->current_class_access_context;
  int saved_immediate_context_depth =
      compiler->immediate_function_context_depth;
  int saved_constant_evaluation_depth =
      compiler->constant_evaluation_required_depth;
  int saved_loop_depth = compiler->loop_analysis_depth;
  compiler->current_function = node->type;
  Symbol* function_symbol = node->type->info.function.symbol;
  compiler->current_class_access_context =
      node->type->info.function.cxx_member_owner != NULL
          ? node->type->info.function.cxx_member_owner
          : function_symbol != NULL ? function_symbol->member_lookup_class
                                    : NULL;
  compiler->immediate_function_context_depth = 0;
  compiler->constant_evaluation_required_depth = 0;
  compiler->loop_analysis_depth = 0;
  int saved_instantiation_depth = compiler->template_instantiation_depth;
  if (function_symbol != NULL &&
      function_symbol->instantiation_depth > saved_instantiation_depth) {
    compiler->template_instantiation_depth =
        function_symbol->instantiation_depth;
  }
  if (TypeIsConstevalOnly(node->type) &&
      !node->type->info.function.is_consteval &&
      !node->type->info.function.is_constexpr) {
    SemanticError(node,
                  "A function with a consteval-only reflection signature "
                  "must be declared constexpr or consteval");
  }
  // Check Variable Langth Array arguments.
  CheckVLAArgs(syntax, node);
  SemanticAnalyzeCoroutineFunction(node);
  Vector* prototype = &node->type->info.function.prototype;
  for (size_t i = 0; i < prototype->length; i++) {
    Symbol* param = prototype->value.p[i];
    if (param == NULL) {
      continue;
    }
    SemanticAttachAnnotationAttributes(SymbolAttributes(param), param);
    if (param->type != NULL) {
      param->type =
          SemanticResolveDependentSpliceType(param->type, (ASTNode*)node);
    }
  }
  if (node->type->info.function.cxx_member_owner != NULL) {
    Struct* owner = node->type->info.function.cxx_member_owner;
    SemanticResolveStructDependentSplices(owner, (ASTNode*)node);
    if (owner->tag_symbol != NULL) {
      SemanticAttachAnnotationAttributes(SymbolAttributes(owner->tag_symbol),
                                         owner->tag_symbol);
    }
  }
  
  // Mark this function's body as in-flight so speculative constant folding
  // reached during its own analysis (e.g. a recursive constexpr call) does not
  // try to lower the still-incomplete body to pcode and crash code generation.
  VectorAppend(&compiler->functions_being_analyzed, node->type);

  int errors_before = NumErrors();
  // Perform semantic analysis on all the statements in the function body.
  if (node->type->info.function.has_constexpr_if &&
      node->type->info.function.body != NULL) {
    node->type->info.function.body =
        StatementPruneConstexprIfTree(node->type->info.function.body);
  }
  // The parser's local-symbol arena also owns symbols from other functions and
  // class scopes. Collect declarations from this body before analysis can
  // inline other bodies or introduce temporaries.
  Vector locals;
  VectorInit(&locals);
  ASTNodeVisit(node->type->info.function.body, CollectFunctionBodyLocal, 0,
               &locals);
  DiagnoseUncapturedLambdaAutomatics(node->type);
  AnalyzeStatement(node->type->info.function.body);
  StatementFinishAutoReturnDeduction(node->type, node);
  StatementValidateNamedReturnObjects(node->type);
  SemanticDiagnoseConstexprFunctionBody(node);
  SemanticAnalyzeFunctionContracts(node->type, node);
  CheckUnusedLabels(node->type->info.function.body);
  // AnalyzeVariables(node->type->info.function.body);
  CheckForUnusedLocalSymbols(&locals, node);
  VectorDestruct(&locals);

  // With the body fully typed, inject destructor calls for automatic objects at
  // each return/break/continue (the parser only appends them on fall-through).
  // Errors elsewhere in the translation unit leave this body intact.
  if (!node->type->info.function.body_had_parse_errors &&
      NumErrors() == errors_before) {
    CXXInsertScopeExitDestructors(node->type);
  }

  // Analysis is complete: the body is now fully typed and safe to lower.
  Vector* analyzing = &compiler->functions_being_analyzed;
  for (size_t i = analyzing->length; i-- > 0;) {
    if (analyzing->value.p[i] == node->type) {
      VectorDeleteElement(analyzing, i);
      break;
    }
  }
  compiler->immediate_function_context_depth = saved_immediate_context_depth;
  compiler->constant_evaluation_required_depth =
      saved_constant_evaluation_depth;
  compiler->loop_analysis_depth = saved_loop_depth;
  compiler->template_instantiation_depth = saved_instantiation_depth;
  compiler->current_function = saved_current_function;
  compiler->current_class_access_context = saved_class_access_context;
}

static bool TypeHasDoubleRepresentationAndRank(TypeRecord* type) {
  return TypeIsDouble(type) || TypeIsFloat64(type);
}

// This table contains mappings from one type to another.  The 'from'
// and 'to' are pointers to functions that return true if the passed
// type is of the type specified by the function.  The 'op' is a new
// operation to give to a new AST node that will be inserted between
// the parent and the 'from' node.
struct {
  bool (*from)(TypeRecord*);  // Function to determine type of from.
  bool (*to)(TypeRecord*);    // Function to determine type of to.
  ASTOpcode op;               // New opcode for the conversion node.
  bool warning;
} type_conversions[] = {
    // Any pointer can be converted to/from a void*.
    {TypeIsPointer, TypeIsVoidPointer, AST_OP(bad)},
    {TypeIsVoidPointer, TypeIsPointer, AST_OP(bad)},
    // Test the full pointer for nonzero before storing or returning a bool.
    {TypeIsPointer, TypeIsBool, AST_OP(ll2b)},

    {TypeIsInt, TypeIsShort, AST_OP(i2s)},
    {TypeIsInt, TypeIsLong, AST_OP(i2l)},
    {TypeIsInt, TypeIsLongLong, AST_OP(i2ll)},
    {TypeIsInt, TypeIsCharFamily, AST_OP(i2c)},
    {TypeIsInt, TypeUsesFloat32Representation, AST_OP(i2f)},
    {TypeIsInt, TypeHasDoubleRepresentationAndRank, AST_OP(i2d)},
    {TypeIsInt, TypeIsLongDouble, AST_OP(i2ld)},
    {TypeIsInt, TypeIsBool, AST_OP(i2b)},

    {TypeIsCharFamily, TypeIsCharFamily, AST_OP(i2c)},
    {TypeIsCharFamily, TypeIsShort, AST_OP(c2s)},
    {TypeIsCharFamily, TypeIsLong, AST_OP(c2l)},
    {TypeIsCharFamily, TypeIsLongLong, AST_OP(c2ll)},
    {TypeIsCharFamily, TypeIsInt, AST_OP(c2i)},
    {TypeIsCharFamily, TypeUsesFloat32Representation, AST_OP(c2f)},
    {TypeIsCharFamily, TypeHasDoubleRepresentationAndRank, AST_OP(c2d)},
    {TypeIsCharFamily, TypeIsLongDouble, AST_OP(c2ld)},
    {TypeIsCharFamily, TypeIsBool, AST_OP(c2b)},

    {TypeIsShort, TypeIsCharFamily, AST_OP(s2c)},
    {TypeIsShort, TypeIsLong, AST_OP(s2l)},
    {TypeIsShort, TypeIsLongLong, AST_OP(s2ll)},
    {TypeIsShort, TypeIsInt, AST_OP(s2i)},
    {TypeIsShort, TypeUsesFloat32Representation, AST_OP(s2f)},
    {TypeIsShort, TypeHasDoubleRepresentationAndRank, AST_OP(s2d)},
    {TypeIsShort, TypeIsLongDouble, AST_OP(s2ld)},
    {TypeIsShort, TypeIsBool, AST_OP(s2b)},

    {TypeIsLong, TypeIsCharFamily, AST_OP(l2c)},
    {TypeIsLong, TypeIsShort, AST_OP(l2s)},
    {TypeIsLong, TypeIsLongLong, AST_OP(l2ll)},
    {TypeIsLong, TypeIsInt, AST_OP(l2i)},
    {TypeIsLong, TypeUsesFloat32Representation, AST_OP(l2f)},
    {TypeIsLong, TypeHasDoubleRepresentationAndRank, AST_OP(l2d)},
    {TypeIsLong, TypeIsLongDouble, AST_OP(l2ld)},
    {TypeIsLong, TypeIsBool, AST_OP(l2b)},

    {TypeIsLongLong, TypeIsCharFamily, AST_OP(ll2c)},
    {TypeIsLongLong, TypeIsShort, AST_OP(ll2s)},
    {TypeIsLongLong, TypeIsLong, AST_OP(ll2l)},
    {TypeIsLongLong, TypeIsInt, AST_OP(ll2i)},
    {TypeIsLongLong, TypeUsesFloat32Representation, AST_OP(ll2f)},
    {TypeIsLongLong, TypeHasDoubleRepresentationAndRank, AST_OP(ll2d)},
    {TypeIsLongLong, TypeIsLongDouble, AST_OP(ll2ld)},
    {TypeIsLongLong, TypeIsBool, AST_OP(ll2b)},

    {TypeIsBitInt, TypeUsesFloat32Representation, AST_OP(ll2f)},
    {TypeIsBitInt, TypeHasDoubleRepresentationAndRank, AST_OP(ll2d)},
    {TypeIsBitInt, TypeIsLongDouble, AST_OP(ll2ld)},
    {TypeIsBitInt, TypeIsBool, AST_OP(ll2b)},

    {TypeUsesFloat32Representation, TypeIsCharFamily, AST_OP(f2c)},
    {TypeUsesFloat32Representation, TypeIsShort, AST_OP(f2s)},
    {TypeUsesFloat32Representation, TypeIsLongLong, AST_OP(f2ll)},
    {TypeUsesFloat32Representation, TypeIsInt, AST_OP(f2i)},
    {TypeUsesFloat32Representation, TypeIsLong, AST_OP(f2l)},
    {TypeUsesFloat32Representation, TypeHasDoubleRepresentationAndRank,
     AST_OP(f2d)},
    {TypeUsesFloat32Representation, TypeIsLongDouble, AST_OP(f2ld)},
    {TypeUsesFloat32Representation, TypeIsBool, AST_OP(f2b)},
    {TypeUsesFloat32Representation, TypeIsBitInt, AST_OP(f2ll)},

    {TypeHasDoubleRepresentationAndRank, TypeIsCharFamily, AST_OP(d2c)},
    {TypeHasDoubleRepresentationAndRank, TypeIsLong, AST_OP(d2l)},
    {TypeHasDoubleRepresentationAndRank, TypeIsLongLong, AST_OP(d2ll)},
    {TypeHasDoubleRepresentationAndRank, TypeIsInt, AST_OP(d2i)},
    {TypeHasDoubleRepresentationAndRank, TypeUsesFloat32Representation,
     AST_OP(d2f)},
    {TypeHasDoubleRepresentationAndRank, TypeIsShort, AST_OP(d2s)},
    {TypeHasDoubleRepresentationAndRank, TypeIsLongDouble, AST_OP(d2ld)},
    {TypeHasDoubleRepresentationAndRank, TypeIsBool, AST_OP(d2b)},
    {TypeHasDoubleRepresentationAndRank, TypeIsBitInt, AST_OP(d2ll)},

    {TypeIsLongDouble, TypeIsCharFamily, AST_OP(ld2c)},
    {TypeIsLongDouble, TypeIsLong, AST_OP(ld2l)},
    {TypeIsLongDouble, TypeIsLongLong, AST_OP(ld2ll)},
    {TypeIsLongDouble, TypeIsInt, AST_OP(ld2i)},
    {TypeIsLongDouble, TypeUsesFloat32Representation, AST_OP(ld2f)},
    {TypeIsLongDouble, TypeIsShort, AST_OP(ld2s)},
    {TypeIsLongDouble, TypeHasDoubleRepresentationAndRank, AST_OP(ld2d)},
    {TypeIsLongDouble, TypeIsBool, AST_OP(ld2b)},
    {TypeIsLongDouble, TypeIsBitInt, AST_OP(ld2ll)},

    {TypeIsBool, TypeIsCharFamily, AST_OP(b2c)},
    {TypeIsBool, TypeIsShort, AST_OP(b2s)},
    {TypeIsBool, TypeIsLongLong, AST_OP(b2ll)},
    {TypeIsBool, TypeIsInt, AST_OP(b2i)},
    {TypeIsBool, TypeIsLong, AST_OP(b2l)},
    {TypeIsBool, TypeHasDoubleRepresentationAndRank, AST_OP(b2d)},
    {TypeIsBool, TypeIsLongDouble, AST_OP(b2ld)},
    {TypeIsBool, TypeUsesFloat32Representation, AST_OP(b2f)},

    {TypeIsInt128, TypeUsesFloat32Representation, AST_OP(ll2f)},
    {TypeIsInt128, TypeHasDoubleRepresentationAndRank, AST_OP(ll2d)},
    {TypeIsInt128, TypeIsLongDouble, AST_OP(ll2ld)},
    {TypeIsInt128, TypeIsBool, AST_OP(ll2b)},
    {TypeUsesFloat32Representation, TypeIsInt128, AST_OP(f2ll)},
    {TypeHasDoubleRepresentationAndRank, TypeIsInt128, AST_OP(d2ll)},
    {TypeIsLongDouble, TypeIsInt128, AST_OP(ld2ll)},
    {TypeIsBool, TypeIsInt128, AST_OP(b2ll)},

    {TypeIsWchar, TypeUsesFloat32Representation, AST_OP(i2f)},
    {TypeIsWchar, TypeHasDoubleRepresentationAndRank, AST_OP(i2d)},
    {TypeIsWchar, TypeIsLongDouble, AST_OP(i2ld)},
    {TypeIsWchar, TypeIsBool, AST_OP(i2b)},
    {TypeUsesFloat32Representation, TypeIsWchar, AST_OP(f2i)},
    {TypeHasDoubleRepresentationAndRank, TypeIsWchar, AST_OP(d2i)},
    {TypeIsLongDouble, TypeIsWchar, AST_OP(ld2i)},
    {TypeIsBool, TypeIsWchar, AST_OP(b2i)},
};

#define NUM_TYPE_CONVERSIONS (sizeof(type_conversions) / sizeof(type_conversions[0]))

static bool CXXForbidsImplicitVoidPointerConversion(TypeRecord* from,
                                                    TypeRecord* to,
                                                    ConversionContext ctx) {
  return CompilerIsCXX() && ctx != kConvertCast && TypeIsVoidPointer(from) &&
         TypeIsPointer(to) && !TypeIsVoidPointer(to);
}

void SemanticTypeConversionError(ASTNode* from, TypeRecord* to,
                                 const char* format) {
  String from_string = {0};
  String to_string = {0};
  TypeRecordToString(from->type, &from_string);
  TypeRecordToString(to, &to_string);
  SemanticError(from, format, from_string.value, to_string.value);
  StringDestruct(&from_string);
  StringDestruct(&to_string);
}

void SemanticTypeConversionWarning(ASTNode* from, TypeRecord* to,
                                   const char* warn, const char* format) {
  String from_string = {0};
  String to_string = {0};
  TypeRecordToString(from->type, &from_string);
  TypeRecordToString(to, &to_string);
  SemanticWarning(from, warn, format, from_string.value, to_string.value);
  StringDestruct(&from_string);
  StringDestruct(&to_string);
}

static bool FunctionBelongsToTemplate(TypeRecord* function, int depth,
                                      bool patterns_only);

// With `patterns_only`, instantiations and specializations do not count.
static bool ClassBelongsToTemplate(Struct* str, int depth, bool patterns_only) {
  for (Struct* s = str; s != NULL; s = s->lexical_parent) {
    if (s->is_template || s->defining_template_scope_count > 0 ||
        s->in_namespace_template) {
      return true;
    }
    if (!patterns_only &&
        (s->local_class_arguments != NULL ||
         (s->tag_symbol != NULL && s->tag_symbol->type != NULL &&
          s->tag_symbol->type->template_origin != NULL))) {
      return true;
    }
    // A closure or local class belongs to the function that defines it.
    Symbol* enclosing = s->access_enclosing_function;
    if (enclosing != NULL && depth < 8 &&
        FunctionBelongsToTemplate(enclosing->type, depth + 1, patterns_only)) {
      return true;
    }
  }
  return false;
}

static bool FunctionBelongsToTemplate(TypeRecord* function, int depth,
                                      bool patterns_only) {
  if (function == NULL || !TypeIsFunction(function)) {
    return false;
  }
  FunctionInfo* info = &function->info.function;
  return (!patterns_only && info->template_origin != NULL) ||
         (info->symbol != NULL && info->symbol->flags.is_template) ||
         TypeContainsTemplateParameter(function) ||
         ClassBelongsToTemplate(info->cxx_member_owner, depth, patterns_only);
}

bool SemanticAnalyzingNonTemplateCode(void) {
  return compiler->template_instantiation_depth == 0 &&
         !FunctionBelongsToTemplate(compiler->current_function, 0, false) &&
         !ClassBelongsToTemplate(compiler->current_class_access_context, 0,
                                 false);
}

static bool SemanticAnalyzingTemplatePattern(void) {
  return FunctionBelongsToTemplate(compiler->current_function, 0, true) ||
         ClassBelongsToTemplate(compiler->current_class_access_context, 0,
                                true);
}

bool SemanticRejectIncompleteObjectType(ASTNode* node, TypeRecord* type,
                                        const char* format) {
  TypeRecord* incomplete = TypeIncompleteObjectClass(type, false);
  TypeRecord* invalid =
      incomplete == NULL ? TypeUnreportedInvalidInstantiation(type) : NULL;
  if ((incomplete != NULL && !SemanticAnalyzingNonTemplateCode()) ||
      (invalid != NULL && SemanticAnalyzingTemplatePattern()) ||
      (incomplete == NULL && invalid == NULL)) {
    return false;
  }
  String message = {0};
  if (incomplete != NULL) {
    TypeRecordToString(incomplete, &message);
    SemanticError(node, format, message.value);
  } else {
    TypeInvalidInstantiationMessage(invalid, &message);
    SemanticError(node, "%s", message.value);
    TypeNoteInvalidInstantiation(invalid);
  }
  StringDestruct(&message);
  return incomplete != NULL;
}

// Fold an integer-to-integer constant conversion to type `to`.  The stored
// 64-bit value is reduced to the destination width (a no-op when widening) and
// then re-extended: sign-extended for a signed destination, zero-extended for
// an unsigned one.  Consulting the destination signedness (rather than always
// sign-extending) is required so that, e.g., converting an unsigned int such as
// 0xabcd0000 to (unsigned) long long zero-extends to 0xabcd0000 instead of
// becoming 0xffffffffabcd0000.
static ASTNode* ConvertIntConstantToType(ConstantASTNode* c, TypeRecord* to) {
  // Normalize the source value to a full 64-bit representation according to the
  // source type's width and signedness (char/short constants are stored in
  // their raw low bits, not pre-extended).
  int src_bits = TypeIsBitInt(c->base.type)
                     ? c->base.type->bit_width
                     : (int)c->base.type->size * 8;
  uint64_t v = (uint64_t)c->value.ivalue;
  if (src_bits > 0 && src_bits < 64) {
    uint64_t smask = (1ULL << src_bits) - 1ULL;
    v &= smask;
    if (!TypeIsUnsigned(c->base.type) && (v & (1ULL << (src_bits - 1))) != 0) {
      v |= ~smask;
    }
  }
  // Reduce to the destination width and re-extend per destination signedness.
  int dst_bits =
      TypeIsBitInt(to) ? to->bit_width : (int)to->size * 8;
  if (dst_bits > 0 && dst_bits < 64) {
    uint64_t dmask = (1ULL << dst_bits) - 1ULL;
    v &= dmask;
    if (!TypeIsUnsigned(to) && (v & (1ULL << (dst_bits - 1))) != 0) {
      v |= ~dmask;
    }
  }
  // An __int128 keeps its high word in `ihi`; a narrower source fills it by
  // its own signedness.
  if (TypeIsInt128(to) && !TypeIsInt128(c->base.type)) {
    c->ihi = !TypeIsUnsigned(c->base.type) && (int64_t)v < 0 ? -1 : 0;
  }
  c->value.ivalue = (int64_t)v;
  return (ASTNode*)c;
}

static ASTNode* ConvertIntToDouble(ConstantASTNode* c, int bits) {
  uint64_t v = (uint64_t)c->value.ivalue;
  double d;
  if (TypeIsUnsigned(c->base.type)) {
    if (bits < 64) {
      v &= (1ULL << bits) - 1ULL;
    }
    d = (double)v;
  } else {
    d = (double)((int64_t)(v << (64 - bits)) >> (64 - bits));
  }
  c->value.fvalue = d;
  c->base.op = AST_OP(fnumber);
  return (ASTNode*)c;
}

static ASTNode* ConvertDoubleToInt(ConstantASTNode* c, TypeRecord* to,
                                   int bits) {
  double f = c->value.fvalue;
  bool is_unsigned = TypeIsUnsigned(to);
  uint64_t v;
  if (is_unsigned && f >= 9223372036854775808.0) {
    v = f < 18446744073709551616.0 ? (uint64_t)f : UINT64_MAX;
  } else {
    v = (uint64_t)(int64_t)f;
  }
  if (bits < 64) {
    uint64_t mask = (1ULL << bits) - 1ULL;
    v &= mask;
    if (!is_unsigned && (v & (1ULL << (bits - 1))) != 0) {
      v |= ~mask;
    }
  }
  c->value.ivalue = (int64_t)v;
  c->base.op = AST_OP(number);
  return (ASTNode*)c;
}

static ASTNode* ConvertPotentialConstant(ASTNode* from, TypeRecord* to,
                                         ASTOpcode opcode) {
  ConstantASTNode* c = (ConstantASTNode*)from;
  switch (from->op) {
    case AST_OP(number):
      switch (opcode) {
        default:
          break;
        case AST_OP(i2s):
        case AST_OP(i2c):
        case AST_OP(i2l):
        case AST_OP(i2ll):
          return ConvertIntConstantToType(c, to);
        case AST_OP(i2f):
        case AST_OP(i2d):
        case AST_OP(i2ld):
          return ConvertIntToDouble(c, 32);
        case AST_OP(i2b):
        case AST_OP(c2b):
        case AST_OP(s2b):
        case AST_OP(ll2b):
        case AST_OP(l2b):
          c->value.ivalue = c->value.ivalue != 0;
          return from;
        case AST_OP(c2i):
        case AST_OP(c2s):
        case AST_OP(c2l):
        case AST_OP(c2ll):
          return ConvertIntConstantToType(c, to);
        case AST_OP(c2f):
        case AST_OP(c2d):
        case AST_OP(c2ld):
          return ConvertIntToDouble(c, 8);
        case AST_OP(s2i):
        case AST_OP(s2c):
        case AST_OP(s2l):
        case AST_OP(s2ll):
          return ConvertIntConstantToType(c, to);
        case AST_OP(s2f):
        case AST_OP(s2d):
        case AST_OP(s2ld):
          return ConvertIntToDouble(c, 16);
        case AST_OP(l2i):
        case AST_OP(ll2i):
        case AST_OP(l2c):
        case AST_OP(ll2c):
        case AST_OP(l2s):
        case AST_OP(ll2s):
        case AST_OP(ll2l):   // long is narrower than long long on ILP32.
        case AST_OP(l2ll):
          return ConvertIntConstantToType(c, to);
        case AST_OP(l2f):
        case AST_OP(ll2f):
        case AST_OP(ll2d):
        case AST_OP(l2d):
        case AST_OP(ll2ld):
        case AST_OP(l2ld):
          return ConvertIntToDouble(c, (int)c->base.type->size * 8);
        case AST_OP(b2i):
        case AST_OP(b2c):
        case AST_OP(b2s):
        case AST_OP(b2l):
        case AST_OP(b2ll):
          return from;
        case AST_OP(b2f):
        case AST_OP(b2d):
        case AST_OP(b2ld):
          c->value.fvalue = (double)c->value.ivalue;
          return from;
      }
      break;
    case AST_OP(fnumber):
      switch (opcode) {
        default:
          break;
        case AST_OP(f2i):
        case AST_OP(d2i):
        case AST_OP(ld2i):
          return ConvertDoubleToInt(c, to, 32);
        case AST_OP(f2c):
        case AST_OP(d2c):
        case AST_OP(ld2c):
          return ConvertDoubleToInt(c, to, 8);
        case AST_OP(f2s):
        case AST_OP(d2s):
        case AST_OP(ld2s):
          return ConvertDoubleToInt(c, to, 16);
        case AST_OP(f2l):
        case AST_OP(f2ll):
        case AST_OP(d2l):
        case AST_OP(d2ll):
        case AST_OP(ld2l):
        case AST_OP(ld2ll):
          return ConvertDoubleToInt(c, to, (int)to->size * 8);
        case AST_OP(f2d):
        case AST_OP(f2ld):
        case AST_OP(d2f):
        case AST_OP(d2ld):
        case AST_OP(ld2f):
        case AST_OP(ld2d):
          return from;
        case AST_OP(f2b):
        case AST_OP(d2b):
        case AST_OP(ld2b):
          c->value.ivalue = c->value.fvalue != 0;
          return from;
      }
      break;
    default:
      return NULL;
  }
  return NULL;
}

void NormalConversion(ASTNode* from, TypeRecord* to) {
  SemanticConvertType(from, to, kConvertNormal);
}

void SemanticConvertToNewType(ASTNode* from, TypeRecord* to,
                              ConversionContext ctx) {
  to = TypeRecordAdopt(to);
  SemanticConvertType(from, to, ctx);
  TypeRecordDelete(to);
}

static bool CXXSameClassTypeIgnoringQualifiers(TypeRecord* from,
                                               TypeRecord* to) {
  if (from == NULL || to == NULL || !TypeIsStructOrUnion(from) ||
      !TypeIsStructOrUnion(to)) {
    return false;
  }
  TypeRecordQualifierOverlay from_overlay;
  TypeRecordQualifierOverlay to_overlay;
  return TypeEqual(
      TypeRecordOverlayQualifiers(&from_overlay, from, kQualPlain),
      TypeRecordOverlayQualifiers(&to_overlay, to, kQualPlain));
}

static bool CXXStructLayoutCompatibleShortcut(TypeRecord* from,
                                              TypeRecord* to) {
  if (!TypeEqualIgnoringSign(from, to)) {
    return false;
  }
  if (!TypeIsStructOrUnion(from) || !TypeIsStructOrUnion(to)) {
    return true;
  }
  if (CXXSameClassTypeIgnoringQualifiers(from, to)) {
    return true;
  }
  // Preserve the existing derived-to-base value conversion without treating
  // arbitrary, layout-similar class types as interchangeable. Distinct class
  // template specializations such as duration<..., ratio<1>> and
  // duration<..., milli> must go through their converting constructor.
  return CompilerIsCXX() &&
         TypeBaseOffset(from, to, /*public_only=*/true, NULL);
}

static bool TypeDiscardsQualifiers(TypeRecord* from, TypeRecord* to) {
  if (from == NULL || to == NULL) {
    return false;
  }
  return (GetQualifiers(from) & ~GetQualifiers(to)) != 0;
}

static bool PointerSignednessDiffers(TypeRecord* from, TypeRecord* to) {
  if (from == NULL || to == NULL || from->next == NULL || to->next == NULL) {
    return false;
  }
  TypeRecord* from_pointee = from->next;
  TypeRecord* to_pointee = to->next;
  return TypeIsIntegral(from_pointee) && TypeIsIntegral(to_pointee) &&
         TypeEqualIgnoringSign(from_pointee, to_pointee) &&
         TypeIsUnsigned(from_pointee) != TypeIsUnsigned(to_pointee);
}

static ASTNode* IdentityCloneNode(ASTNode* node, void* data) {
  (void)data;
  return node;
}

static ASTNode* NewVirtualBaseOffsetLoad(ASTNode* receiver, int vbtable_index) {
  SourceLocation location = receiver->location;
  ASTNode* receiver_clone = ASTNodeClone(receiver, IdentityCloneNode, NULL,
                                        NULL);
  ASTNode* vbptr_name =
      NewStringConstantASTNode(NewString("__vbptr"), NULL, location);
  ASTNode* vbptr =
      NewBinaryASTNode(AST_OP(arrow), NULL, location, receiver_clone,
                       vbptr_name);
  ASTNode* index =
      NewIntConstantASTNode(vbtable_index,
                            NewTypeRecordWithSize(kTypeInt, kQualPlain),
                            location);
  ASTNode* load = NewBinaryASTNode(AST_OP(subscript), NULL, location, vbptr,
                                   index);
  return AnalyzeExpression(load);
}

static ASTNode* AddStaticOffsetToRuntimeOffset(ASTNode* offset, int byte_offset,
                                               SourceLocation location) {
  if (byte_offset == 0) {
    return offset;
  }
  TypeRecord* int_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  ASTNode* tail = NewIntConstantASTNode(byte_offset, int_type, location);
  ASTNode* combined =
      NewBinaryASTNode(AST_OP(plus), int_type, location, offset, tail);
  combined->flags |= kASTAnalyzed;
  return combined;
}

static ASTNode* NewRawPointerAdjustment(ASTNode* from, TypeRecord* to,
                                        ASTNode* offset) {
  TypeRecordIncRef(to);
  ASTNode* converted_node =
      NewBinaryASTNode(AST_OP(plus), to, from->location, from, offset);
  converted_node->flags |= kASTAnalyzed;
  return converted_node;
}

static Struct* CurrentConversionAccessClass(void) {
  if (compiler->current_class_access_context != NULL) {
    return compiler->current_class_access_context;
  }
  TypeRecord* current = compiler->current_function;
  if (current == NULL || !TypeIsFunction(current)) {
    return NULL;
  }
  if (current->info.function.cxx_member_owner != NULL) {
    return current->info.function.cxx_member_owner;
  }
  if (current->info.function.prototype.length == 0) {
    return NULL;
  }
  Symbol* this_sym = current->info.function.prototype.value.p[0];
  if (this_sym == NULL || this_sym->type == NULL ||
      !StringEqual(&this_sym->name, "this") || this_sym->type->next == NULL ||
      !TypeIsStructOrUnion(this_sym->type->next)) {
    return NULL;
  }
  return this_sym->type->next->info.struct_info;
}

static bool CurrentClassCanConvertToInaccessibleBase(TypeRecord* from_class) {
  if (from_class == NULL || !TypeIsStructOrUnion(from_class) ||
      from_class->info.struct_info == NULL) {
    return false;
  }
  Struct* current = CurrentConversionAccessClass();
  if (current == NULL) {
    return false;
  }
  Struct* from_struct = from_class->info.struct_info;
  if (current == from_struct) {
    return true;
  }
  for (Struct* enclosing = current->lexical_parent; enclosing != NULL;
       enclosing = enclosing->lexical_parent) {
    if (enclosing == from_struct) {
      return true;
    }
  }
  // A friend of the derived class may convert to its private base
  // (`friend const_iterator` initializing `generation_info` from `iterator`).
  for (size_t i = 0; i < from_struct->friend_classes.length; i++) {
    if (from_struct->friend_classes.value.p[i] == current) {
      return true;
    }
  }
  return false;
}

// The address of an lvalue, or `this` (possibly already adjusted to a base
// subobject), points at an object and so is never null.
static bool PointerOperandIsNonNull(ASTNode* pointer) {
  while (pointer != NULL && pointer->op == AST_OP(plus) &&
         (pointer->flags & kASTForcedTypeAdjustment) != 0) {
    pointer = ((BinaryASTNode*)pointer)->left;
  }
  if (pointer == NULL) {
    return false;
  }
  if (pointer->op == AST_OP(address)) {
    return true;
  }
  if (pointer->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)pointer)->symbol;
  return symbol != NULL && StringEqual(&symbol->name, "this");
}

static ASTNode* NewBasePointerOffset(ASTNode* pointer,
                                     const CXXBaseAdjustment* adjustment,
                                     int sign) {
  if (adjustment->kind == kCXXBaseAdjustmentVirtual) {
    ASTNode* offset =
        NewVirtualBaseOffsetLoad(pointer, adjustment->vbtable_index);
    return AddStaticOffsetToRuntimeOffset(offset, adjustment->byte_offset,
                                          pointer->location);
  }
  return NewIntConstantASTNode(sign * adjustment->byte_offset,
                               NewTypeRecordWithSize(kTypeInt, kQualPlain),
                               pointer->location);
}

// [conv.ptr]/3, [expr.static.cast]/11: the null pointer converts to the null
// pointer, so only a pointer to an object moves to the base (sign 1) or
// derived (sign -1) object.  Replaces `from` in its parent.
static void ReplaceWithBasePointerAdjustment(
    ASTNode* from, TypeRecord* to, const CXXBaseAdjustment* adjustment,
    int sign) {
  ASTNode* parent = from->parent;
  int child_id = from->child_id;
  SourceLocation location = from->location;
  if (parent == NULL || PointerOperandIsNonNull(from)) {
    ASTNode* offset = NewBasePointerOffset(from, adjustment, sign);
    ASTNodeReplaceChild(parent, child_id,
                        NewRawPointerAdjustment(from, to, offset), false);
    return;
  }
  // The operand is tested and then offset, so it is read twice.  Anything
  // but a plain variable is evaluated once into a temporary first.
  ASTNode* init = NULL;
  ASTNode* tested = from;
  ASTNode* offset_base = NULL;
  bool variable = from->op == AST_OP(identifier) &&
                  (GetQualifiers(from->type) & kQualVolatile) == 0;
  if (variable) {
    offset_base = ASTNodeClone(from, IdentityCloneNode, NULL, NULL);
  } else {
    TypeRecord* temporary_type = TypeRecordCopy(from->type);
    SetQualifiers(temporary_type, kQualPlain);
    Symbol* temporary = SyntaxNewTemporary(&compiler->syntax, temporary_type);
    ASTNode* destination =
        AnalyzeExpression(NewIdentifierASTNode(temporary, location));
    init = NewBinaryASTNode(AST_OP(assign), temporary->type, location,
                            destination, from);
    init = AnalyzeExpression(init);
    tested = AnalyzeExpression(NewIdentifierASTNode(temporary, location));
    offset_base = AnalyzeExpression(NewIdentifierASTNode(temporary, location));
  }
  ASTNode* is_null = NewBinaryASTNode(
      AST_OP(equal), NULL, location, tested,
      NewIntConstantASTNode(0, TypeRecordCopy(tested->type), location));
  is_null = AnalyzeExpression(is_null);
  ASTNode* offset = NewBasePointerOffset(offset_base, adjustment, sign);
  ASTNode* adjusted = NewRawPointerAdjustment(offset_base, to, offset);
  ASTNode* null_pointer =
      NewIntConstantASTNode(0, TypeRecordCopy(to), location);
  ASTNode* alternatives = NewBinaryASTNode(AST_OP(colon), to, location,
                                           null_pointer, adjusted);
  ASTNode* converted = NewBinaryASTNode(AST_OP(question), to, location,
                                        is_null, alternatives);
  converted = AnalyzeExpression(converted);
  ASTNodeSetType(converted, to);
  if (init != NULL) {
    converted =
        NewBinaryASTNode(AST_OP(comma), to, location, init, converted);
    converted = AnalyzeExpression(converted);
    ASTNodeSetType(converted, to);
  }
  ASTNodeReplaceChild(parent, child_id, converted, false);
}

// [expr.static.cast]/11: `static_cast<D*>(b)` (or `(D*)b`) where b points to a
// non-virtual base of D yields the enclosing D object.
static bool TryConvertBasePointerToDerived(ASTNode* from, TypeRecord* to) {
  if (!CompilerIsCXX() || from == NULL || to == NULL ||
      !TypeIsPointer(from->type) || !TypeIsPointer(to) ||
      from->type->next == NULL || to->next == NULL ||
      !TypeIsStructOrUnion(from->type->next) ||
      !TypeIsStructOrUnion(to->next) ||
      from->type->next->info.struct_info == to->next->info.struct_info) {
    return false;
  }
  CXXBaseAdjustment adjustment;
  if (!TypeBaseAdjustment(to->next, from->type->next, /*public_only=*/false,
                          &adjustment) ||
      adjustment.kind != kCXXBaseAdjustmentStatic ||
      adjustment.byte_offset == 0) {
    return false;
  }
  if (NodeIsNullPointerConstant(from)) {
    RetypeNullPointerLiteral(from, to);
    return true;
  }
  ReplaceWithBasePointerAdjustment(from, to, &adjustment, -1);
  return true;
}

static bool TryConvertDerivedPointer(ASTNode* from, TypeRecord* to,
                                     ConversionContext ctx) {
  if (from == NULL || to == NULL || !TypeIsPointer(from->type) || !TypeIsPointer(to) ||
      from->type->next == NULL || to->next == NULL) {
    return false;
  }

  CXXBaseAdjustment adjustment;
  if (!TypeBaseAdjustment(from->type->next, to->next, /*public_only=*/true,
                          &adjustment)) {
    // A member of `from` (or a nested class of `from`) may convert `from*` to
    // a private or protected base.  Constructor mem-inits of
    // `class D : private B` rely on this after template-body re-analysis
    // re-types the receiver as `D*`.  An explicit cast reaches the base
    // subobject regardless ([expr.cast]/4), and must agree with the
    // static_cast back to `from*`.
    if ((ctx != kConvertCast &&
         !CurrentClassCanConvertToInaccessibleBase(from->type->next)) ||
        !TypeBaseAdjustment(from->type->next, to->next, /*public_only=*/false,
                            &adjustment)) {
      return false;
    }
  }
  if (from->type->next->info.struct_info == to->next->info.struct_info) {
    return false;
  }
  if (adjustment.kind == kCXXBaseAdjustmentNone ||
      (adjustment.kind == kCXXBaseAdjustmentStatic &&
       adjustment.byte_offset == 0)) {
    ASTNodeSetType(from, to);
    return true;
  }
  if (NodeIsNullPointerConstant(from)) {
    RetypeNullPointerLiteral(from, to);
    return true;
  }
  ReplaceWithBasePointerAdjustment(from, to, &adjustment, 1);
  return true;
}

static bool ConversionOperatorAllowedInContext(TypeRecord* func,
                                               TypeRecord* to,
                                               ConversionContext ctx) {
  if (!func->info.function.is_explicit_conversion) {
    return true;
  }
  // [over.match.conv] An explicit operator T* cannot supply the extra
  // pointer-to-bool conversion, even in a condition or static_cast<bool>.
  TypeRecord* result = func->next;
  if (result != NULL && TypeIsReference(result)) {
    result = result->next;
  }
  if (TypeIsBool(to) && TypeIsPointer(result)) {
    return false;
  }
  if (ctx == kConvertDirectInit) {
    TypeRecord* target = to != NULL && TypeIsReference(to) ? to->next : to;
    if (result == NULL || target == NULL) {
      return false;
    }
    TypeRecordQualifierOverlay result_overlay;
    TypeRecordQualifierOverlay target_overlay;
    return TypeEqual(
        TypeRecordOverlayQualifiers(&result_overlay, result, kQualPlain),
        TypeRecordOverlayQualifiers(&target_overlay, target, kQualPlain));
  }
  return ctx == kConvertCast ||
         (ctx == kConvertContextualBool && TypeIsBool(to));
}

// Rank of the standard conversion needed to turn a conversion operator's
// result type into the requested target `to`.  Lower is better; -1 means no
// implicit standard conversion exists.  The tiers mirror [over.ics.scs]
// (exact < promotion < conversion) so the best conversion operator can be
// selected and genuine ambiguities detected.
// Adding cv-qualifiers to a pointer target (`T*` -> `const T*`) is a
// qualification conversion, part of the exact-match rank but worse than an
// identity conversion so `operator const T*()` beats `operator T*()`.
static bool PointerQualificationConversion(TypeRecord* from, TypeRecord* to) {
  if (!TypeIsPointer(from) || !TypeIsPointer(to) || from->next == NULL ||
      to->next == NULL) {
    return false;
  }
  if ((GetQualifiers(from->next) & ~GetQualifiers(to->next)) != 0) {
    return false;
  }
  TypeRecordQualifierOverlay from_overlay;
  TypeRecordQualifierOverlay to_overlay;
  return TypeEqual(
      TypeRecordOverlayQualifiers(&from_overlay, from->next, kQualPlain),
      TypeRecordOverlayQualifiers(&to_overlay, to->next, kQualPlain));
}

static int ConversionOperatorTrailingRank(TypeRecord* result, TypeRecord* to) {
  if (result == NULL || to == NULL) {
    return -1;
  }
  if (TypeEqual(result, to)) {
    return 0;  // Exact match: no trailing conversion required.
  }
  // A conversion operator yields a prvalue of its result type, which binds to a
  // more-cv-qualified target of the same class (e.g. `operator string_view`'s
  // prvalue binds to `const string_view&`).  Adding top-level qualifiers is a
  // zero-cost qualification adjustment, so treat class results that match the
  // target up to top-level cv as an exact match.  (Restricted to class types;
  // TypeEqualIgnoringQualifiers is a real structural comparison here, not the
  // sign hack guarded against below.)
  if (TypeIsStructOrUnion(result) && TypeIsStructOrUnion(to) &&
      GetQualifiers(result) != GetQualifiers(to)) {
    TypeRecordQualifierOverlay result_overlay;
    TypeRecordQualifierOverlay to_overlay;
    bool equal = TypeEqual(
        TypeRecordOverlayQualifiers(&result_overlay, result, kQualPlain),
        TypeRecordOverlayQualifiers(&to_overlay, to, kQualPlain));
    if (equal) {
      return 0;
    }
  }
  if (PointerQualificationConversion(result, to)) {
    return 1;
  }
  // [conv.bool], [over.ics.rank]: a pointer converts to bool, but loses
  // to an otherwise indistinguishable conversion that does not test a pointer.
  if (TypeIsPointer(result) && TypeIsBool(to)) {
    return 4;
  }
  // The remaining trailing conversions are only for arithmetic scalars.
  // Class, pointer and reference targets require an exact match: notably, any
  // two distinct struct/union types compare equal-ignoring-sign (their sign
  // bits are meaningless), which would otherwise make an unrelated
  // class-returning operator look like a viable candidate; and a reference
  // target must bind an exact `operator T&` rather than a value-returning one.
  if (TypeIsStructOrUnion(result) || TypeIsStructOrUnion(to) ||
      TypeIsPointerOrArray(result) || TypeIsPointerOrArray(to) ||
      TypeIsReference(result) || TypeIsReference(to) ||
      (CompilerIsCXX() && TypeIsEnum(to))) {
    return -1;
  }
  if (TypeEqualIgnoringSign(result, to)) {
    return 1;  // Differs only in signedness.
  }
  // Integral and floating-point promotions rank above ordinary conversions.
  if (TypeIsInt(to) &&
      (TypeIsCharFamily(result) || TypeIsShort(result) || TypeIsBool(result) ||
       TypeIsWchar(result) ||
       (TypeIsEnum(result) && !TypeIsScopedEnum(result)))) {
    return 2;
  }
  if (TypeIsDouble(to) && TypeIsFloat(result)) {
    return 2;
  }
  if (TypeIsIntegral(result) && TypeIsIntegral(to)) {
    return 3;
  }
  // Any other standard scalar conversion the codegen table supports (integral
  // conversions, floating-integral conversions, contextual bool, etc.).
  for (int i = 0; i < NUM_TYPE_CONVERSIONS; i++) {
    if (type_conversions[i].from(result) && type_conversions[i].to(to)) {
      return 3;
    }
  }
  return -1;
}

// Rank of turning a conversion function's result `result` into `to` when either
// is a reference ([dcl.init.ref], [over.match.ref]).  A reference-compatible
// lvalue result binds an lvalue reference directly; a prvalue or xvalue result
// binds only a const lvalue or an rvalue reference; an unrelated scalar result
// initializes a temporary that such a reference binds.  A reference result used
// as a value undergoes the lvalue-to-rvalue conversion first.
static int ConversionFunctionRank(TypeRecord* result, TypeRecord* to) {
  if (result == NULL || to == NULL) {
    return -1;
  }
  if (!TypeIsReference(result) && !TypeIsReference(to)) {
    return ConversionOperatorTrailingRank(result, to);
  }
  if (TypeEqual(result, to)) {
    return 0;
  }
  TypeRecord* referent = TypeIsReference(result) ? result->next : result;
  if (referent == NULL) {
    return -1;
  }
  TypeRecordQualifierOverlay referent_overlay;
  if (!TypeIsReference(to)) {
    return ConversionOperatorTrailingRank(
        TypeRecordOverlayQualifiers(&referent_overlay, referent,
                                    GetQualifiers(to)),
        to);
  }
  TypeRecord* target = to->next;
  if (target == NULL) {
    return -1;
  }
  bool lvalue_result = TypeIsReference(result) &&
                       result->declarator != kDeclRValueReference;
  bool rvalue_target = to->declarator == kDeclRValueReference;
  bool const_target =
      (GetQualifiers(target) & (kQualConst | kQualVolatile)) == kQualConst;
  TypeRecordQualifierOverlay target_overlay;
  TypeRecord* plain_referent =
      TypeRecordOverlayQualifiers(&referent_overlay, referent, kQualPlain);
  TypeRecord* plain_target =
      TypeRecordOverlayQualifiers(&target_overlay, target, kQualPlain);
  if (TypeEqual(plain_referent, plain_target)) {
    Qualifiers cv = kQualConst | kQualVolatile;
    if ((GetQualifiers(referent) & cv & ~GetQualifiers(target)) != 0) {
      return -1;
    }
    if (lvalue_result ? rvalue_target : (!rvalue_target && !const_target)) {
      return -1;
    }
    return (GetQualifiers(referent) & cv) == (GetQualifiers(target) & cv) ? 0
                                                                          : 1;
  }
  if ((!rvalue_target && !const_target) ||
      TypeIsStructOrUnion(plain_referent) ||
      TypeIsStructOrUnion(plain_target)) {
    return -1;
  }
  return ConversionOperatorTrailingRank(plain_referent, plain_target);
}

// How the object `from` binds the implicit object parameter of conversion
// function `function` ([over.match.funcs]): -1 when it cannot (`() &&` on an
// lvalue, non-const on a const object), 0 for the best binding, 1 for a worse
// one (`() const&` on an rvalue that `() &&` also accepts).  A NULL `from`
// accepts every candidate equally.
static int ConversionObjectBindingRank(TypeRecord* function, ASTNode* from) {
  if (from == NULL || from->type == NULL || function == NULL ||
      !TypeIsFunction(function)) {
    return 0;
  }
  FunctionInfo* info = &function->info.function;
  bool lvalue = from->value_category == kValueCategoryLvalue &&
                from->op != AST_OP(compound_literal);
  bool is_const = TypeIsConst(from->type);
  if (is_const && !info->is_const_member) {
    return -1;
  }
  int cv_rank = info->is_const_member && !is_const ? 1 : 0;
  switch (info->ref_qualifier) {
    case kCXXRefQualifierRValue:
      return lvalue ? -1 : 0;
    case kCXXRefQualifierLValue:
      if (lvalue) {
        return cv_rank;
      }
      return info->is_const_member && !info->is_volatile_member ? 1 : -1;
    case kCXXRefQualifierNone:
      break;
  }
  return cv_rank;
}

// Select the best conversion operator of `str` that can reach `to` from the
// object `from`, allowing a trailing standard conversion on the operator's
// result (a user-defined conversion sequence is [conversion operator]
// [standard conversion]).  The better implicit object binding wins first
// ([over.match.best]: `operator int&()` over `operator int() const` for a
// non-const object); then the better result conversion.  Two candidates tied
// on both with distinct result types are ambiguous (which we report by
// returning NULL so the caller emits a conversion error).
static StructMember* FindConversionOperator(Struct* str, TypeRecord* to,
                                            ConversionContext ctx,
                                            ASTNode* from, int* out_rank) {
  if (str == NULL) {
    return NULL;
  }
  Vector candidates;
  VectorInit(&candidates);
  CollectConversionOperators(str, &candidates);

  StructMember* best = NULL;
  TypeRecord* best_result = NULL;
  int best_rank = -1;
  int best_binding = 0;
  bool ambiguous = false;
  Vector materialized_results;
  VectorInit(&materialized_results);
  for (size_t i = 0; i < candidates.length; i++) {
    StructMember* member = candidates.value.p[i];
    TypeRecord* func = member->symbol->type;
    TypeRecord* result = func->next;
    // Conversion operator templates have a dependent result type that cannot be
    // ranked directly; they are handled separately by deducing their arguments
    // from the target type (see SelectConversionOperatorTemplate).
    if (member->symbol->flags.is_template) {
      continue;
    }
    if (!ConversionOperatorAllowedInContext(func, to, ctx)) {
      continue;
    }
    int binding = ConversionObjectBindingRank(func, from);
    if (binding < 0) {
      continue;
    }
    // The recorded result type can still be a deferred template-id when it
    // names a class template completed later in the TU (e.g.
    // basic_string::operator basic_string_view).  Materialize it here, where
    // `to` is necessarily complete, so ranking compares the real
    // specialization rather than the bare primary.
    TypeRecord* ranked_result =
        TypeMaterializeClassTemplateSpecialization(&compiler->syntax, result);
    if (ranked_result != result) {
      VectorAppend(&materialized_results, ranked_result);
    }
    int rank = ConversionFunctionRank(ranked_result, to);
    if (rank < 0) {
      continue;
    }
    if (best == NULL || binding < best_binding ||
        (binding == best_binding && rank < best_rank)) {
      best = member;
      best_result = ranked_result;
      best_rank = rank;
      best_binding = binding;
      ambiguous = false;
    } else if (binding == best_binding && rank == best_rank &&
               !TypeEqual(ranked_result, best_result)) {
      ambiguous = true;
    }
  }
  VectorDestruct(&candidates);
  for (size_t i = 0; i < materialized_results.length; i++) {
    TypeRecordDelete(materialized_results.value.p[i]);
  }
  VectorDestruct(&materialized_results);
  if (ambiguous) {
    return NULL;
  }
  if (out_rank != NULL) {
    *out_rank = best_rank;
  }
  return best;
}

bool SemanticConvertCXXSwitchCondition(ASTNode* from) {
  if (!CompilerIsCXX() || from == NULL || from->type == NULL ||
      !TypeIsStructOrUnion(from->type) ||
      from->type->info.struct_info == NULL) {
    return false;
  }

  Vector candidates;
  VectorInit(&candidates);
  CollectConversionOperators(from->type->info.struct_info, &candidates);
  TypeRecord* target = NULL;
  size_t viable_count = 0;
  for (size_t i = 0; i < candidates.length; i++) {
    StructMember* member = candidates.value.p[i];
    if (member == NULL || member->symbol == NULL ||
        member->symbol->type == NULL || member->symbol->flags.is_template) {
      continue;
    }
    TypeRecord* function = member->symbol->type;
    if (!ConversionOperatorAllowedInContext(function, function->next,
                                            kConvertNormal)) {
      continue;
    }
    TypeRecord* result = function->next;
    if (TypeIsReference(result)) {
      result = result->next;
    }
    if (result == NULL ||
        (!TypeIsIntegral(result) && !TypeIsEnum(result))) {
      continue;
    }
    viable_count++;
    target = result;
  }
  VectorDestruct(&candidates);
  if (viable_count != 1 || target == NULL) {
    return false;
  }
  SemanticConvertType(from, TypeRecordCopy(target), kConvertNormal);
  return true;
}

static bool CXXScalarTargetViableForParentOperator(ASTNode* from,
                                                   TypeRecord* result) {
  if (from == NULL || from->parent == NULL || result == NULL) {
    return true;
  }
  bool result_integral_or_unscoped_enum =
      TypeIsIntegral(result) ||
      (TypeIsEnum(result) && result->info.enum_info != NULL &&
       !result->info.enum_info->is_scoped);
  bool result_arithmetic =
      result_integral_or_unscoped_enum || TypeIsFloatingPoint(result);
  ASTNode* parent = from->parent;
  ASTOpcode op = parent->op;
  if (op == AST_OP(onescomp)) {
    return result_integral_or_unscoped_enum;
  }
  if (op == AST_OP(uminus)) {
    return result_arithmetic;
  }
  if (op == AST_OP(and) || op == AST_OP(bitor) || op == AST_OP(exor) ||
      op == AST_OP(lshift) || op == AST_OP(rshift) || op == AST_OP(rshiftl) ||
      op == AST_OP(rshifta) || op == AST_OP(mod)) {
    return result_integral_or_unscoped_enum;
  }
  if (op == AST_OP(mult) || op == AST_OP(div)) {
    return result_arithmetic;
  }
  if (op == AST_OP(less) || op == AST_OP(lesseq) || op == AST_OP(greater) ||
      op == AST_OP(greatereq) || op == AST_OP(spaceship) ||
      op == AST_OP(equal) || op == AST_OP(noteq) ||
      op == AST_OP(plus) || op == AST_OP(minus) || op == AST_OP(colon)) {
    BinaryASTNode* bin = (BinaryASTNode*)parent;
    ASTNode* peer = bin->left == from ? bin->right
                                      : (bin->right == from ? bin->left : NULL);
    if (peer == NULL || peer->type == NULL) {
      return true;
    }
    bool peer_arithmetic =
        TypeIsIntegral(peer->type) || TypeIsFloatingPoint(peer->type) ||
        (TypeIsEnum(peer->type) && peer->type->info.enum_info != NULL &&
         !peer->type->info.enum_info->is_scoped);
    if (op == AST_OP(less) || op == AST_OP(lesseq) || op == AST_OP(greater) ||
        op == AST_OP(greatereq) || op == AST_OP(spaceship)) {
      if (peer_arithmetic) {
        return result_arithmetic;
      }
      if (TypeIsPointer(peer->type)) {
        return TypeIsPointer(result);
      }
    } else if (op == AST_OP(equal) || op == AST_OP(noteq) ||
               op == AST_OP(colon)) {
      if (peer_arithmetic && !NodeIsNullPointerConstant(peer)) {
        return result_arithmetic;
      }
      if (TypeIsPointer(peer->type)) {
        return TypeIsPointer(result) || TypeIsNullPointer(result);
      }
    } else if (op == AST_OP(plus)) {
      if (TypeIsPointer(peer->type)) {
        return result_integral_or_unscoped_enum;
      }
      if (TypeIsFloatingPoint(peer->type)) {
        return result_arithmetic;
      }
    } else if (op == AST_OP(minus)) {
      if (TypeIsFloatingPoint(peer->type)) {
        return result_arithmetic;
      }
      if (from == bin->right && peer_arithmetic) {
        return result_arithmetic;
      }
    }
  }
  return true;
}

// [over.match.oper]/7: with no user-declared operator viable, a class operand
// of a built-in operator reaches the built-in candidates through a conversion
// function (`atomic<int> n; n - 1`).  Only a unique scalar target is chosen;
// several conversion functions to different types are left as an error.
static TypeRecord* UniqueClassScalarConversionTarget(ASTNode* from) {
  if (!CompilerIsCXX() || from == NULL ||
      from->type == NULL || !TypeIsStructOrUnion(from->type) ||
      from->type->info.struct_info == NULL ||
      TypeContainsTemplateParameter(from->type)) {
    return NULL;
  }
  bool receiver_const = TypeIsConst(from->type);
  bool receiver_volatile = TypeIsVolatile(from->type);
  Vector candidates;
  VectorInit(&candidates);
  CollectConversionOperators(from->type->info.struct_info, &candidates);
  TypeRecord* target = NULL;
  bool ambiguous = false;
  bool has_template = false;
  for (size_t i = 0; i < candidates.length && !ambiguous; i++) {
    StructMember* member = candidates.value.p[i];
    if (member == NULL || member->symbol == NULL ||
        member->symbol->type == NULL) {
      continue;
    }
    if (member->symbol->flags.is_template) {
      has_template = true;
      continue;
    }
    TypeRecord* function = member->symbol->type;
    if ((receiver_const && !function->info.function.is_const_member) ||
        (receiver_volatile && !function->info.function.is_volatile_member)) {
      continue;
    }
    if (!ConversionOperatorAllowedInContext(function, function->next,
                                            kConvertNormal)) {
      continue;
    }
    TypeRecord* result = function->next;
    if (result != NULL && TypeIsReference(result)) {
      result = result->next;
    }
    if (result == NULL || !TypeIsScalar(result) ||
        TypeContainsTemplateParameter(result) ||
        !CXXScalarTargetViableForParentOperator(from, result)) {
      continue;
    }
    if (target == NULL) {
      target = result;
      continue;
    }
    TypeRecordQualifierOverlay target_overlay;
    TypeRecordQualifierOverlay result_overlay;
    ambiguous = !TypeEqual(
        TypeRecordOverlayQualifiers(&target_overlay, target, kQualPlain),
        TypeRecordOverlayQualifiers(&result_overlay, result, kQualPlain));
  }
  VectorDestruct(&candidates);
  // A conversion template such as `operator T*()` has no concrete result
  // to collect above. For a built-in pointer comparison the other operand
  // supplies the target for deduction, even when probing whether a nonviable
  // member comparison can fall back to the built-in operator.
  if (target == NULL && has_template && from->parent != NULL) {
    ASTOpcode op = from->parent->op;
    if (op == AST_OP(equal) || op == AST_OP(noteq) || op == AST_OP(less) ||
        op == AST_OP(lesseq) || op == AST_OP(greater) ||
        op == AST_OP(greatereq) || op == AST_OP(spaceship)) {
      BinaryASTNode* comparison = (BinaryASTNode*)from->parent;
      ASTNode* peer = comparison->left == from ? comparison->right
                                               : comparison->left;
      if (peer != NULL && TypeIsPointer(peer->type) &&
          !TypeContainsTemplateParameter(peer->type) &&
          SemanticConversionFunctionRank(from, peer->type) >= 0) {
        return peer->type;
      }
    }
  }
  return ambiguous ? NULL : target;
}

bool CXXOperandCanConvertToScalar(ASTNode* node) {
  if (node == NULL || node->type == NULL) {
    return false;
  }
  if (TypeIsScalar(node->type) || TypeIsArray(node->type) ||
      TypeIsFunction(node->type)) {
    return true;
  }
  return UniqueClassScalarConversionTarget(node) != NULL;
}

static bool ConvertClassOperandToScalar(ASTNode* from) {
  if (from == NULL || from->parent == NULL) {
    return false;
  }
  TypeRecord* target = UniqueClassScalarConversionTarget(from);
  if (target == NULL) {
    return false;
  }
  TypeRecord* to = TypeRecordCopy(target);
  SetQualifiers(to, kQualPlain);
  SemanticConvertType(from, to, kConvertNormal);
  return true;
}

// Select a conversion operator template of `str` (or a base) whose target-type
// deduction against `to` succeeds, returning its member symbol via *out_templ
// and the deduced template arguments via *out_args (caller owns).  The
// specialization itself is left to be built by the ordinary member-template
// instantiation path (fed the deduced arguments as explicit template
// arguments), which owns the resulting symbol; this avoids double-freeing an
// instantiation that the template subsystem already tracks.  Returns false when
// no template conversion operator deduces to `to`.
static bool SelectConversionOperatorTemplate(Struct* str, TypeRecord* to,
                                             ConversionContext ctx,
                                             ASTNode* from,
                                             Symbol** out_templ,
                                             Vector** out_args) {
  if (str == NULL) {
    return false;
  }
  Vector candidates;
  VectorInit(&candidates);
  CollectConversionOperators(str, &candidates);

  Symbol* chosen = NULL;
  Vector* chosen_args = NULL;
  int chosen_binding = 0;
  bool ambiguous = false;
  for (size_t i = 0; i < candidates.length; i++) {
    StructMember* member = candidates.value.p[i];
    Symbol* templ = member->symbol;
    if (!templ->flags.is_template ||
        !ConversionOperatorAllowedInContext(templ->type, to, ctx)) {
      continue;
    }
    int binding = ConversionObjectBindingRank(templ->type, from);
    if (binding < 0) {
      continue;
    }
    Vector* args = TypeDeduceConversionOperatorTemplateArguments(
        &compiler->syntax, templ, to);
    if (args == NULL) {
      continue;
    }
    if (chosen == NULL) {
      chosen = templ;
      chosen_args = args;
      chosen_binding = binding;
      continue;
    }
    // A second viable template conversion operator: prefer the more specialized
    // one by partial ordering ([temp.func.order]); if neither is more
    // specialized, the better implicit object binding wins (`() &&` over
    // `() const&` for an rvalue); otherwise the conversion is ambiguous.
    int order = TypeConversionOperatorTemplateMoreSpecialized(&compiler->syntax,
                                                              templ, chosen);
    if (order == 0 && binding != chosen_binding) {
      order = binding < chosen_binding ? 1 : -1;
    }
    VectorDeleteWithContents(
        order > 0 ? chosen_args : args,
        (VectorElementDestructor)TemplateArgumentDelete, /*free_element=*/false);
    if (order > 0) {
      chosen = templ;
      chosen_args = args;
      chosen_binding = binding;
      ambiguous = false;
    } else if (order == 0) {
      ambiguous = true;
    }
  }
  VectorDestruct(&candidates);
  if (chosen == NULL || ambiguous) {
    if (chosen_args != NULL) {
      VectorDeleteWithContents(chosen_args,
                               (VectorElementDestructor)TemplateArgumentDelete,
                               /*free_element=*/false);
    }
    return false;
  }
  // The arguments become an explicit template argument list, where a pack
  // absorbs everything after it.  Parameters after a pack can only come from
  // their defaults (`template <class U, class... Args, class = enable_if_t<..>>
  // operator OnceAction<U(Args...)>()`), so pass the list only through the
  // last pack; otherwise the default's `void` joins `Args`.
  const Vector* params =
      &FunctionExtraOf(&chosen->type->info.function)->template_parameters;
  for (size_t i = params->length; i-- > 0;) {
    TemplateParameter* param = params->value.p[i];
    if (param != NULL && param->is_parameter_pack) {
      while (chosen_args->length > i + 1) {
        TemplateArgumentDelete(VectorLast(chosen_args));
        VectorPop(chosen_args);
      }
      break;
    }
  }
  *out_templ = chosen;
  *out_args = chosen_args;
  return true;
}

// [class.conv.fct]/1: a conversion function is never used to convert a
// (possibly cv-qualified) object to the (possibly cv-qualified) same object
// type (or a reference to it), to a (possibly cv-qualified) base class of that
// type (or a reference to it), or to cv void.
static bool ConversionOperatorDisallowedForTarget(TypeRecord* source_class,
                                                  TypeRecord* to) {
  if (source_class == NULL || to == NULL || !TypeIsStructOrUnion(source_class)) {
    return false;
  }
  TypeRecord* target = TypeIsReference(to) ? to->next : to;
  if (target == NULL) {
    return false;
  }
  if (TypeIsVoid(target)) {
    return true;
  }
  if (!TypeIsStructOrUnion(target)) {
    return false;
  }
  TypeRecordQualifierOverlay source_overlay;
  TypeRecordQualifierOverlay target_overlay;
  TypeRecord* plain_source =
      TypeRecordOverlayQualifiers(&source_overlay, source_class, kQualPlain);
  TypeRecord* plain_target =
      TypeRecordOverlayQualifiers(&target_overlay, target, kQualPlain);
  return TypeEqual(plain_source, plain_target) ||
         TypeIsDerivedFrom(plain_source, plain_target);
}

int SemanticConversionFunctionRank(ASTNode* from, TypeRecord* to) {
  if (!CompilerIsCXX() || from == NULL || from->type == NULL || to == NULL ||
      !TypeIsStructOrUnion(from->type) ||
      from->type->info.struct_info == NULL ||
      ConversionOperatorDisallowedForTarget(from->type, to)) {
    return -1;
  }
  int rank = -1;
  if (FindConversionOperator(from->type->info.struct_info, to, kConvertNormal,
                             from, &rank) != NULL) {
    return rank;
  }
  Symbol* templ = NULL;
  Vector* args = NULL;
  if (!SelectConversionOperatorTemplate(from->type->info.struct_info, to,
                                        kConvertNormal, from, &templ, &args)) {
    return -1;
  }
  VectorDeleteWithContents(args, (VectorElementDestructor)TemplateArgumentDelete,
                           /*free_element=*/false);
  return 0;
}

static bool TryConvertWithConversionOperator(ASTNode* from, TypeRecord* to,
                                             ConversionContext ctx,
                                             bool apply_trailing_conversion) {
  if (!CompilerIsCXX() || from == NULL || from->type == NULL ||
      !TypeIsStructOrUnion(from->type) ||
      ConversionOperatorDisallowedForTarget(from->type, to)) {
    return false;
  }
  StructMember* member =
      FindConversionOperator(from->type->info.struct_info, to, ctx, from, NULL);
  // Explicit template arguments to attach to the member-access name when the
  // selected operator is a conversion operator template; NULL otherwise.
  Vector* template_args = NULL;
  String member_lookup_name;
  StringInit(&member_lookup_name, NULL);
  if (member != NULL) {
    StringSet(&member_lookup_name, member->symbol->name.value);
  } else {
    Symbol* templ = NULL;
    if (!SelectConversionOperatorTemplate(from->type->info.struct_info, to, ctx,
                                          from, &templ, &template_args)) {
      StringDestruct(&member_lookup_name);
      return false;
    }
    StringSet(&member_lookup_name, templ->name.value);
  }
  ASTNode* parent = from->parent;
  int child_id = from->child_id;
  ASTNode* receiver = ASTNodeMove(from);
  ASTNode* member_name =
      NewStringConstantASTNode(NewString(member_lookup_name.value), NULL,
                               from->location);
  StringDestruct(&member_lookup_name);
  // The member-access analysis moves these explicit template arguments onto the
  // resolved member node, where overload resolution uses them to instantiate
  // the conversion operator template (it cannot deduce them from a zero-argument
  // call).  Ownership transfers to the name node, which frees them on deletion.
  ((ConstantASTNode*)member_name)->template_arguments = template_args;
  ASTNode* member_access =
      NewBinaryASTNode(AST_OP(dot), NULL, from->location, receiver,
                       member_name);
  ASTNode* call = NewVectorASTNode(AST_OP(call), NULL, from->location,
                                   member_access, NewVector());
  if (parent != NULL) {
    ASTNodeReplaceChild(parent, child_id, call, true);
  }
  call = AnalyzeExpression(call);
  if (parent != NULL) {
    ASTNodeReplaceChild(parent, child_id, call, false);
    if (!apply_trailing_conversion) {
      return true;
    }
    // The selected operator may yield a type that only reaches `to` through a
    // trailing standard conversion (e.g. `operator long` used where an `int`
    // is wanted, or `operator int` in a contextual-bool position).  Apply it
    // now; the result is a scalar, so this cannot recurse back into the
    // conversion-operator search.  A reference target binds the result
    // directly when it has the referred-to type up to cv (the expression type
    // is the referent, not the reference itself); otherwise the result is a
    // scalar that initializes the temporary the reference binds.
    if (call != NULL && call->type != NULL && !TypeIsReference(to) &&
        !TypeEqual(call->type, to)) {
      if (!TypeIsStructOrUnion(call->type) && !TypeIsStructOrUnion(to)) {
        SemanticConvertType(call, to, ctx);
      } else if (TypeIsStructOrUnion(call->type) && TypeIsStructOrUnion(to)) {
        TypeRecordQualifierOverlay result_overlay;
        TypeRecordQualifierOverlay target_overlay;
        if (TypeEqual(TypeRecordOverlayQualifiers(&result_overlay, call->type,
                                                  kQualPlain),
                      TypeRecordOverlayQualifiers(&target_overlay, to,
                                                  kQualPlain))) {
          ASTNodeSetType(call, to);
        }
      }
    } else if (call != NULL && call->type != NULL && TypeIsReference(to) &&
               to->next != NULL && !TypeIsStructOrUnion(call->type)) {
      TypeRecordQualifierOverlay result_overlay;
      TypeRecordQualifierOverlay target_overlay;
      if (!TypeEqual(TypeRecordOverlayQualifiers(&result_overlay, call->type,
                                                 kQualPlain),
                     TypeRecordOverlayQualifiers(&target_overlay, to->next,
                                                 kQualPlain))) {
        TypeRecord* temporary_type = TypeRecordCopy(to->next);
        SetQualifiers(temporary_type, kQualPlain);
        SemanticConvertType(call, temporary_type, ctx);
      }
    }
  }
  return true;
}

bool SemanticConvertCXXBuiltinOperand(ASTNode* from, TypeRecord* parameter) {
  // [over.match.oper] The second standard conversion sequence is used
  // for ranking but not applied to an operand of a built-in candidate.
  return TryConvertWithConversionOperator(from, parameter, kConvertNormal,
                                          /*apply_trailing_conversion=*/false);
}

void SemanticConvertType(ASTNode* from, TypeRecord* to, ConversionContext ctx) {
  // [over.over]/[temp.deduct.funcaddr]: a function-template name or overload set
  // used where a specific function pointer is required resolves to the unique
  // matching specialization.  Do this first so the rewritten (concrete) operand
  // then flows through the normal function-to-pointer conversion below.
  if (CXXTryResolveFunctionAddressNode(from, to)) {
    if (TypeEqual(from->type, to)) {
      return;
    }
  }
  if (CXXConvertNonCapturingLambdaToFunctionPointer(from, to)) {
    return;
  }

  if (TryConvertDerivedPointer(from, to, ctx)) {
    return;
  }
  if (ctx == kConvertCast && TryConvertBasePointerToDerived(from, to)) {
    return;
  }

  if (TypeIsMemberPointer(from->type) && TypeIsMemberPointer(to)) {
    bool rejects_virtual = false;
    bool is_cast = ctx == kConvertCast;
    if (!MemberPointerCanConvert(from->type, to, is_cast, &rejects_virtual)) {
      if (rejects_virtual) {
        SemanticTypeConversionError(
            from, to,
            "Pointer-to-member conversion through virtual base is not allowed");
      } else {
        SemanticTypeConversionError(
            from, to, "Illegal conversion; cannot convert from '%s' to '%s'");
      }
      return;
    }
    if (TypeEqual(from->type, to)) {
      return;
    }
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    ASTNode* converted =
        MemberPointerBuildConversion(from, from->type, to, is_cast);
    if (parent != NULL) {
      ASTNodeReplaceChild(parent, child_id, converted, false);
    }
    return;
  }

  // If the types are already equal we do nothing.
  if (TypeEqual(from->type, to)) {
    return;
  }

  // A conversion involving a still-dependent class/reference or undeduced
  // `auto` is checked
  // when the surrounding template is instantiated.  Diagnosing it while only
  // the enclosing class arguments are being substituted rejects valid member
  // templates whose nested lambda captures one of the member's own parameters.
  bool in_template =
      compiler->current_function != NULL &&
      TypeIsFunction(compiler->current_function) &&
      (TypeContainsTemplateParameter(compiler->current_function) ||
       (compiler->current_function->info.function.symbol != NULL &&
        compiler->current_function->info.function.symbol->flags.is_template) ||
       (compiler->current_function->info.function.cxx_member_owner != NULL &&
        compiler->current_function->info.function.cxx_member_owner
            ->is_template));
  if (CompilerIsCXX() &&
      (TypeContainsTemplateParameter(from->type) ||
       TypeContainsTemplateParameter(to) ||
       (in_template &&
        (TypeContainsAuto(from->type) || TypeContainsAuto(to))))) {
    return;
  }

  if (ctx == kConvertCast && TypeIsVoid(to)) {
    return;
  }

  if (TypeIsComplex(from->type) || TypeIsComplex(to)) {
    bool from_arithmetic = TypeIsComplex(from->type) ||
                           TypeIsIntegral(from->type) ||
                           TypeIsFloatingPoint(from->type);
    bool to_arithmetic = TypeIsComplex(to) || TypeIsIntegral(to) ||
                         TypeIsFloatingPoint(to);
    if (!from_arithmetic || !to_arithmetic) {
      SemanticTypeConversionError(
          from, to, "Illegal conversion; cannot convert from '%s' to '%s'");
      return;
    }

    ASTNode* parent = from->parent;
    if (parent == NULL) {
      // Conversion nodes normally replace an operand in its parent.  Preserve
      // a useful type during recovery for a detached expression.
      ASTNodeSetType(from, to);
      return;
    }
    int child_id = from->child_id;
    ASTNode* converted = NewCastASTNode(to, from->location, from);
    ASTNodeSetType(converted, to);
    converted->value_category = kValueCategoryPrvalue;
    converted->flags |= kASTAnalyzed;
    ASTNodeReplaceChild(parent, child_id, converted, false);
    return;
  }

  // The C++23 fixed-width extended types are distinct types, but conversions
  // to and from the standard type with the same IEC 60559 representation do
  // not require an IR operation.
  if ((TypeUsesFloat32Representation(from->type) &&
       TypeUsesFloat32Representation(to)) ||
      (TypeHasDoubleRepresentationAndRank(from->type) &&
       TypeHasDoubleRepresentationAndRank(to))) {
    ASTNodeSetType(from, to);
    return;
  }

  if (TypeIsIntegral(from->type) && TypeIsIntegral(to) &&
      (TypeIsBitInt(from->type) || TypeIsBitInt(to) ||
       TypeIsInt128(from->type) || TypeIsInt128(to) ||
       TypeIsWchar(from->type) || TypeIsWchar(to))) {
    // Same extended integer, differing only in top-level cv: a qualification
    // adjustment.  Inserting a conversion node would make the operand a
    // prvalue and reject `const wchar_t& f() { return member; }`.
    bool same_extended =
        (TypeIsWchar(from->type) && TypeIsWchar(to)) ||
        (TypeIsInt128(from->type) && TypeIsInt128(to)) ||
        (TypeIsBitInt(from->type) && TypeIsBitInt(to) &&
         from->type->bit_width == to->bit_width);
    if (same_extended &&
        TypeIsUnsigned(from->type) == TypeIsUnsigned(to) &&
        from->type->size == to->size) {
      ASTNodeSetType(from, to);
      return;
    }
    if (from->op == AST_OP(number)) {
      ConvertIntConstantToType((ConstantASTNode*)from, to);
      ASTNodeSetType(from, to);
      return;
    }
    ASTOpcode op = TypeIsBool(to)
                       ? AST_OP(ll2b)
                       : (from->type->size <= to->size ? AST_OP(c2ll)
                                                       : AST_OP(i2c));
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    if (parent == NULL) {
      ASTNodeSetType(from, to);
      return;
    }
    TypeRecordIncRef(to);
    ASTNode* converted = NewUnaryASTNode(op, to, from->location, from);
    ASTNodeReplaceChild(parent, child_id, converted, false);
    return;
  }

  // A user-defined conversion operator must be honored before any "compatible
  // layout" shortcut: two distinct class types can be equal-ignoring-sign (the
  // sign bits are meaningless for aggregates, so any two structs/unions compare
  // equal there), and reinterpreting one as the other would silently bypass a
  // value-changing conversion operator (e.g. Celsius -> Fahrenheit).  Only fall
  // back to the reinterpret when no conversion operator applies, which keeps the
  // existing behavior for derived-to-base value conversions and for distinct
  // re-instantiations of the same class template.
  if (TryConvertWithConversionOperator(from, to, ctx,
                                       /*apply_trailing_conversion=*/true)) {
    return;
  }

  // A class target may also be reached by an implicit user-defined conversion
  // through a converting constructor (e.g. `S s = 5;` or passing `5` where an
  // `S` is expected).  Try this before the layout-compatible reinterpret below
  // so a real constructor is honored.
  if (TryConvertWithConvertingConstructor(from, to, ctx)) {
    return;
  }

  if (CXXTryConvertStdVectorToSpan(from, to)) {
    return;
  }
  if (CXXTryConvertStdVectorToPointeePointer(from, to)) {
    return;
  }

  // `Base b = derived;` converts from the base subobject, which is not at the
  // derived object's address unless it is the first one.
  if (CompilerIsCXX() && from->parent != NULL &&
      TypeIsStructOrUnion(from->type) && TypeIsStructOrUnion(to) &&
      !CXXSameClassTypeIgnoringQualifiers(from->type, to)) {
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    ASTNode* base_bound = TryBindReferenceToBaseSubobject(from, to);
    if (base_bound != NULL) {
      ASTNodeReplaceChild(parent, child_id, base_bound, false);
      return;
    }
  }

  if (CXXStructLayoutCompatibleShortcut(from->type, to)) {
    // Use the 'to' type as the node type.
    ASTNodeSetType(from, to);
    return;
  }

  if (TypeIsNullPointer(from->type) && TypeIsPointer(to)) {
    ASTNodeSetType(from, to);
    return;
  }
  // [conv.ptr]: std::nullptr_t also converts to a pointer-to-member.  The null
  // member pointer is not all-zero bits, so this cannot just retype the node.
  if (TypeIsNullPointer(from->type) && TypeIsMemberPointer(to)) {
    MemberPointerValue null_value;
    MemberPointerEncodeNull(to, &null_value);
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    ASTNode* converted =
        NewIntConstantASTNode(null_value.ptr, to, from->location);
    ASTNodeReplaceChild(parent, child_id, converted, false);
    return;
  }
  if (TypeIsNullPointer(from->type) && TypeIsBool(to)) {
    ASTNodeSetType(from, to);
    return;
  }
  // A function designator tested for truth (`if (f)`, `!f`) decays to a
  // function pointer first.
  if (TypeIsFunction(from->type) && TypeIsBool(to) && from->parent != NULL) {
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    ASTNodeMove(from);
    TypeRecord* pointer_type = NewPointerTo(kQualPlain, from->type);
    ASTNode* address =
        NewUnaryASTNode(AST_OP(address), pointer_type, from->location, from);
    ASTNodeSetType(address, pointer_type);
    from->flags |= kASTNeedAddress;
    address->flags |= kASTAnalyzed | kASTBuiltinAddress;
    ASTNodeReplaceChild(parent, child_id, address, false);
    SemanticConvertType(address, to, ctx);
    return;
  }

  if (CXXForbidsImplicitVoidPointerConversion(from->type, to, ctx)) {
    SemanticTypeConversionError(
        from, to, "Illegal conversion; cannot convert from '%s' to '%s'");
    return;
  }

  // Search the type conversion table for matching types.
  for (int i = 0; i < NUM_TYPE_CONVERSIONS; i++) {
    if (type_conversions[i].from(from->type) && type_conversions[i].to(to)) {
      if (type_conversions[i].op == AST_OP(bad)) {
        // Nothing to do.
        return;
      }
      if (type_conversions[i].warning) {
        SemanticTypeConversionWarning(from, to, "conversion",
                                      "Dangerous type conversion "
                                      "from '%s' to '%s'");
      }
      // Convert constants at compile time if possible.
      ASTNode* converted_node =
          ConvertPotentialConstant(from, to, type_conversions[i].op);
      if (converted_node != NULL) {
        ASTNodeSetType(converted_node, to);
        return;
      }
      ASTNode* parent = from->parent;
      int child_id = from->child_id;
      TypeRecordIncRef(to);
      converted_node =
          NewUnaryASTNode(type_conversions[i].op, to, from->location, from);
      ASTNodeReplaceChild(parent, child_id, converted_node, false);
      return;
    }
  }

  // A null pointer constant, implicitly or in a cast, becomes the null member
  // pointer, which is not all-zero bits for data members.  Value-initializing
  // a member pointer casts a synthesized zero.
  if ((ctx == kConvertCast ? NodeIsZero(from)
                           : NodeIsNullPointerConstant(from)) &&
      TypeIsMemberPointer(to)) {
    MemberPointerValue null_value;
    MemberPointerEncodeNull(to, &null_value);
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    ASTNode* converted =
        NewIntConstantASTNode(null_value.ptr, to, from->location);
    ASTNodeReplaceChild(parent, child_id, converted, false);
    return;
  }

  // [conv.bool]: a null member pointer converts to false, any other to true.
  MemberPointerValue null_member;
  if (CompilerIsCXX() && TypeIsMemberPointer(from->type) && TypeIsBool(to) &&
      !ExpressionIsTemplateDependent(from) &&
      MemberPointerEncodeNull(from->type, &null_member)) {
    ASTNode* parent = from->parent;
    int child_id = from->child_id;
    MemberPointerValue value;
    ASTNode* converted;
    if (MemberPointerTryEvaluateConstant(from, from->type, &value)) {
      converted = NewIntConstantASTNode(
          MemberPointerValuesEqual(from->type, &value, &null_member) ? 0 : 1,
          TypeRecordCopy(to), from->location);
      ASTNodeReplaceChild(parent, child_id, converted, false);
      return;
    }
    TypeRecordIncRef(to);
    converted = NewBinaryASTNode(
        AST_OP(noteq), to, from->location, from,
        NewIntConstantASTNode(null_member.ptr, TypeRecordCopy(from->type),
                              from->location));
    converted->flags |= kASTAnalyzed;
    ASTNodeReplaceChild(parent, child_id, converted, false);
    return;
  }

  switch (ctx) {
    case kConvertCast:
      if (!CompilerIsCXX() && TypeIsNullPointer(from->type) &&
          TypeIsVoid(to)) {
        SemanticTypeConversionError(from, to,
                                    "Illegal cast from '%s' to '%s'");
      } else if (TypeIsVoid(to)) {
         // Casting to void is always allowed.
       } else {
         // Convert the expression to the given type.
         // This is different from a normal conversion in that there are
         // very few illegal casts.
         // Illegal casts:
         // 1. struct/union to/from anything
         // 2. void to anything but void
         bool bad_cast = false;
         if (!CompilerIsCXX() && TypeIsNullPointer(from->type) &&
             !TypeIsPointer(to) && !TypeIsBool(to) &&
             !TypeIsNullPointer(to)) {
           bad_cast = true;
         } else if (TypeIsStructOrUnion(from->type) ||
             TypeIsStructOrUnion(to)) {
           bad_cast = true;
         } else if (TypeIsVoid(from->type)) {
           bad_cast = true;
         }
         if (bad_cast) {
           SemanticTypeConversionError(from, to,
                                       "Illegal cast from '%s' to '%s'");
         }
       }
      break;
      
    case kConvertContextualBool:
    case kConvertNormal:
    case kConvertDirectInit:
      if (TypeIsVoidPointer(to)) {
        // Can convert any pointer, array or function to void*.
        if (TypeIsFunction(from->type) || TypeIsPointerOrArray(from->type)) {
          return;
        }
        // The only integer we can convert to void* is NULL.
        if (NodeIsNullPointerConstant(from)) {
          RetypeNullPointerLiteral(from, to);
          return;
        }
      }
      if (TypeIsPointerOrArray(from->type) && TypeIsPointerOrArray(to)) {
        if (CompilerIsCXX() &&
            TypeChar8IdentityDiffers(from->type, to)) {
          SemanticTypeConversionError(from, to,
                                      "Illegal pointer conversion; "
                                      "from '%s' to '%s'");
          return;
        }
        if (TypeDiscardsQualifiers(from->type->next, to->next)) {
          SemanticTypeConversionWarning(from, to, "discarded-qualifiers",
                                        "Pointer conversion discards qualifiers; "
                                        "from '%s' to '%s'");
        }
        if (PointerSignednessDiffers(from->type, to)) {
          SemanticTypeConversionWarning(from, to, "pointer-sign",
                                        "Pointer targets differ in signedness; "
                                        "from '%s' to '%s'");
        }
        if (!TypeAssignmentCompatible(from->type, to)) {
          if (CompilerIsCXX()) {
            SemanticTypeConversionError(from, to,
                                        "Illegal pointer conversion; "
                                        "from '%s' to '%s'");
            // Recover with the target type: an initializer is converted again
            // when it is flattened, and must not be diagnosed twice.
            ASTNodeSetType(from, to);
            return;
          }
          SemanticTypeConversionWarning(from, to, "incompatible-pointer-types",
                                        "Illegal pointer conversion; "
                                        "from '%s' to '%s'");
        }
        return;
      }
      
      // Pointers to int or bool is fine.  Only the integer conversion loses
      // information; testing a pointer for truth is ordinary.
      if (TypeIsPointerOrArray(from->type) && (TypeIsInt(to) || TypeIsBool(to))) {
        if (CompilerIsCXX() && !TypeIsBool(to) && !TypeIsReference(from->type)) {
          SemanticTypeConversionError(
              from, to,
              "Illegal conversion; cannot convert from '%s' to '%s'");
          return;
        }
        if (!TypeIsBool(to)) {
          SemanticTypeConversionWarning(from, to, "int-conversion",
                                        "Pointer to integer conversion "
                                        "from '%s' to '%s'");
        }
        return;
      }
      
      // Unscoped enums behave like integers. C++ scoped enums require an
      // explicit cast.
      if ((TypeIsEnum(from->type) && !TypeIsScopedEnum(from->type) &&
           TypeIsInt(to)) ||
          (TypeIsInt(from->type) && TypeIsEnum(to) &&
           !TypeIsScopedEnum(to))) {
        return;
      }

      // Allow the number 0 (explicitly) to be converted to a pointer.
      // [conv.ptr]: a null pointer constant also converts to std::nullptr_t,
      // so `unique_ptr == NULL` selects `operator==(unique_ptr, nullptr_t)`.
      if (NodeIsNullPointerConstant(from) &&
          (TypeIsPointer(to) || TypeIsNullPointer(to))) {
        RetypeNullPointerLiteral(from, to);
        return;
      }

      if (TypeIsMemberPointer(from->type) && TypeIsMemberPointer(to) &&
          MemberPointerCanConvert(from->type, to, false, NULL)) {
        return;
      }

      if (TypeIsFunction(from->type) && TypeIsFunctionPointer(to)) {
        // Functions can be converted to function pointers to the same type.
        if (TypeEqual(from->type, to->next)) {
          return;
        }
        // C: a prototyped function converts to an unprototyped function
        // pointer (`void (*)()`), which is how AWT registers typed loops.
        if (!CompilerIsCXX() && to->next != NULL &&
            TypeIsFunction(to->next) &&
            TypeEqual(from->type->next, to->next->next) &&
            (from->type->info.function.unknown_args ||
             to->next->info.function.unknown_args)) {
          return;
        }
      }

      if (TypeIsUnknown(to) || TypeIsUnknown(from->type)) {
        // Unknown types don't cause errors.
        return;
      }

      if (TypeIsScopedEnum(to) || TypeIsScopedEnum(from->type)) {
        if (TypeIsScopedEnum(to) && TypeIsScopedEnum(from->type) &&
            to->info.enum_info == from->type->info.enum_info) {
          return;
        }
        SemanticTypeConversionError(
            from, to, "Illegal conversion; cannot convert from '%s' to '%s'");
        return;
      }
      
      if (TypeIsIntegral(to) && TypeIsIntegral(from->type)) {
        return;
      }
      
      SemanticTypeConversionError(
          from, to, "Illegal conversion; cannot convert from '%s' to '%s'");
      break;
  }
}

// `T x{e}` / `T x(e)` with `e` a T initializes x from e ([dcl.init.list]/3.2,
// [dcl.init.general]/16.6.2), not T's first member.  For a trivially copyable
// T that is the plain copy `T x = e`, which constant evaluation understands.
static ASTNode* SingleSameClassCopyInitializer(TypeRecord* type,
                                               ASTNode* initializer) {
  if (!CompilerIsCXX() || type == NULL || initializer == NULL ||
      initializer->op != AST_OP(braced_init) || !TypeIsStructOrUnion(type) ||
      !CXXTypeIsTriviallyCopyable(type)) {
    return NULL;
  }
  Vector* entries = ((BracedInitializerASTNode*)initializer)->initializers;
  if (entries == NULL || entries->length != 1) {
    return NULL;
  }
  ASTNode* entry = entries->value.p[0];
  if (entry == NULL || entry->op != AST_OP(expr_init)) {
    return NULL;
  }
  ASTNode* expr = ((ExpressionInitializerASTNode*)entry)->expr;
  TypeRecord* source = expr != NULL ? expr->type : NULL;
  while (source != NULL && TypeIsReference(source)) {
    source = source->next;
  }
  if (source == NULL || !TypeIsStructOrUnion(source) ||
      !TypeEqualIgnoringTopLevelQualifierMask(source, type,
                                             kQualConst | kQualVolatile)) {
    return NULL;
  }
  return entry;
}

void SemanticAnalyzeVariableDefinition(Syntax* syntax,
                                       VariableDeclarationASTNode* node) {
  if (TypeIsVoid(node->symbol->type)) {
    SemanticError((ASTNode*)node, "Cannot define a variable with void type");
  }
  if (node->initializer == NULL) {
    return;
  }
  bool must_be_constant = node->symbol->flags.is_constexpr ||
                          node->symbol->flags.is_constinit;
  // Pointer constants are evaluated after the initializer is analyzed, so the
  // core-constant context has to cover both.
  bool cxx_core_constant = must_be_constant && CompilerIsCXX();
  if (cxx_core_constant) {
    compiler->cxx_core_constant_depth++;
  }
  if (must_be_constant) {
    ASTNode* copy =
        SingleSameClassCopyInitializer(node->symbol->type, node->initializer);
    if (copy != NULL) {
      ASTNodeMove(copy);
      ASTNodeReplaceChild((ASTNode*)node, 1, copy, true);
    }
  }
  // `T a[] = {...}` gets its bound from the initializer. Later constant
  // expressions in the same scope, including `sizeof(a)`, need that bound.
  // A block-scope declaration stores `a = {...}`; analyze the initializer
  // value and leave that `init` wrapper in place for later body analysis.
  if (TypeIsArray(node->symbol->type) &&
      node->symbol->type->info.array.is_flexible &&
      node->initializer != NULL) {
    ASTNode* value = node->initializer;
    bool wrapped = value->op == AST_OP(init);
    if (wrapped) {
      value = ((BinaryASTNode*)value)->right;
    }
    if (value != NULL) {
      ASTNode* analyzed =
          AnalyzeInitializer(node->symbol->type, value, must_be_constant);
      if (wrapped) {
        ASTNodeReplaceChild(node->initializer, 1, analyzed, true);
      } else {
        node->initializer = analyzed;
      }
    }
  }
  bool object_initializer =
      (TypeIsFixedArray(node->symbol->type) ||
       TypeIsStructOrUnion(node->symbol->type)) &&
      (node->initializer->op == AST_OP(braced_init) ||
       node->initializer->op == AST_OP(call) ||
       (node->initializer->op == AST_OP(expr_init) &&
        (!TypeIsStructOrUnion(node->symbol->type) ||
         node->symbol->type->info.struct_info !=
             compiler->current_class_access_context) &&
        ((ExpressionInitializerASTNode*)node->initializer)->expr != NULL &&
        ((ExpressionInitializerASTNode*)node->initializer)->expr->op ==
            AST_OP(call)));
  if (object_initializer && must_be_constant && node->initializer != NULL &&
      (node->initializer->op == AST_OP(call) ||
       (node->initializer->op == AST_OP(expr_init) &&
        ((ExpressionInitializerASTNode*)node->initializer)->expr != NULL &&
        ((ExpressionInitializerASTNode*)node->initializer)->expr->op ==
            AST_OP(call)))) {
    // A class or array initialized from a call is left as a call so the
    // constant interpreter can evaluate it.  The call still has to be
    // semantically analyzed (template instantiation, functional casts such as
    // `make_index_sequence<N>()`).  Hold inlining off so that analysis does
    // not replace the call with a body the interpreter rejects.
    compiler->constant_evaluation_required_depth++;
    node->initializer = AnalyzeExpression(node->initializer);
    compiler->constant_evaluation_required_depth--;
  }
  if (!object_initializer) {
    // A constexpr or constinit variable's initializer is interpreted from its
    // semantic AST, and inlining a call replaces the call with a body the
    // interpreter does not accept, so hold inlining off over the analysis.
    if (must_be_constant) {
      compiler->constant_evaluation_required_depth++;
    }
    if (must_be_constant && TypeIsReference(node->symbol->type) &&
        node->initializer->op == AST_OP(expr_init) &&
        ((ExpressionInitializerASTNode*)node->initializer)->expr != NULL) {
      ((ExpressionInitializerASTNode*)node->initializer)->expr->flags |=
          kASTNeedAddress;
    }
    node->initializer =
        SemanticAnalyzeDeducedInitializer(node->symbol, node->initializer);
    if (must_be_constant) {
      compiler->constant_evaluation_required_depth--;
    }
    if (node->initializer != NULL &&
        node->initializer->op == AST_OP(call)) {
      VectorASTNode* call = (VectorASTNode*)node->initializer;
      if (call->left != NULL && call->left->op == AST_OP(identifier)) {
        Symbol* callee = ((IdentifierASTNode*)call->left)->symbol;
        object_initializer =
            callee != NULL && callee->type != NULL &&
            TypeIsFunction(callee->type) &&
            callee->type->info.function.is_constructor;
      }
    } else if (ASTIsInlinedConstructor(node->initializer) &&
               TypeIsStructOrUnion(node->symbol->type)) {
      object_initializer = true;
    }
  }
  if (!object_initializer) {
    if (!SemanticDeduceAutoType(node->symbol, node->initializer,
                                (ASTNode*)node)) {
      if (cxx_core_constant) {
        compiler->cxx_core_constant_depth--;
      }
      return;
    }
    if (TypeContainsAuto(node->symbol->type)) {
      if (cxx_core_constant) {
        compiler->cxx_core_constant_depth--;
      }
      return;
    }
    if (must_be_constant && TypeIsReference(node->symbol->type) &&
        node->initializer->op == AST_OP(expr_init) &&
        ((ExpressionInitializerASTNode*)node->initializer)->expr != NULL) {
      ExpressionInitializerASTNode* init =
          (ExpressionInitializerASTNode*)node->initializer;
      SemanticBindReferenceInitializer(init->expr, node->symbol->type);
    } else if (!TypeIsReflection(node->symbol->type)) {
      ASTNode* init_expr = node->initializer;
      if (init_expr != NULL && init_expr->op == AST_OP(init)) {
        init_expr = ((BinaryASTNode*)init_expr)->right;
      }
      if (init_expr != NULL && init_expr->op == AST_OP(expr_init)) {
        init_expr = ((ExpressionInitializerASTNode*)init_expr)->expr;
      }
      ASTNode* materialized =
          CXXMaterializeVariableTemplateExpression(init_expr);
      if (materialized != NULL && init_expr != NULL) {
        if (node->initializer->op == AST_OP(init)) {
          ASTNodeReplaceChild(node->initializer, 1, materialized, true);
          ((BinaryASTNode*)node->initializer)->right = materialized;
        } else if (node->initializer->op == AST_OP(expr_init)) {
          ASTNodeReplaceChild(node->initializer, 0, materialized, true);
          ((ExpressionInitializerASTNode*)node->initializer)->expr =
              materialized;
        } else {
          node->initializer = materialized;
        }
        init_expr = materialized;
      }
      NormalConversion(init_expr != NULL ? init_expr : node->initializer,
                       node->symbol->type);
    }
  }
  if (TypeIsConstevalOnly(node->symbol->type) &&
      !TypeContainsTemplateParameter(node->symbol->type) &&
      !node->symbol->flags.is_constexpr) {
    SemanticError((ASTNode*)node,
                  "A variable of consteval-only reflection type must be "
                  "declared constexpr");
  }
  if (TypeIsReflection(node->symbol->type)) {
    ASTNode* reflection_expr =
        ConstexprInitializerExpression(node->initializer);
    reflection_expr = AnalyzeExpression(reflection_expr);
    ReflectionValue* reflection =
        SemanticEvaluateReflection(reflection_expr);
    if (reflection != NULL) {
      node->symbol->value.other = reflection;
      node->symbol->flags.value_set = true;
    }
  }
  bool reference_constant = false;
  if (TypeIsConst(node->symbol->type) || node->symbol->flags.is_constexpr ||
      node->symbol->flags.is_constinit) {
    reference_constant = ConstexprEvaluateReferenceConstantForSymbol(
        node->symbol, node->initializer);
    bool scalar = reference_constant ||
                  (TypeIsReflection(node->symbol->type) &&
                           node->symbol->flags.value_set
                       ? true
                       : EvaluateScalarConstantForSymbol(node->symbol,
                                                         node->initializer));
    bool ordinary_automatic_const =
        node->symbol->flags.is_local &&
        !StorageIs(node->symbol->storage, STO(static) | STO(thread)) &&
        !node->symbol->flags.is_constexpr &&
        !node->symbol->flags.is_constinit;
    // Speculative pointer folding of an ordinary automatic `T* const` is
    // optional.  The initializer is a runtime expression, so a failed fold
    // must not diagnose: `Header* const h = ::new (base) Header(n);` is not
    // a constant-evaluation context.
    if (!scalar && TypeIsPointer(node->symbol->type) &&
        !ordinary_automatic_const) {
      scalar = SemanticEvaluatePointerConstantForSymbol(node->symbol,
                                                        node->initializer);
    }
    if (!scalar && !ordinary_automatic_const) {
      if (ASTNodeAny(node->initializer,
                     SemanticExpressionRequiresASTConstexpr, NULL)) {
        node->symbol->requires_ast_constexpr = true;
      }
      ConstexprEvaluateObjectConstantForSymbol(node->symbol,
                                               node->initializer);
    }
  }
  if (TypeIsMemberPointer(node->symbol->type)) {
    MemberPointerValue value;
    if (MemberPointerTryEvaluateConstant(node->initializer, node->symbol->type,
                                         &value)) {
      StructMember* member =
          MemberPointerReferencedMember(node->initializer);
      if (member != NULL) {
        node->symbol->value.other = member;
      } else {
        node->symbol->value.ivalue = value.ptr;
      }
      node->symbol->flags.value_is_pointed_member = member != NULL;
      node->symbol->flags.value_set = true;
    }
  }
  if ((node->symbol->flags.is_constexpr || node->symbol->flags.is_constinit) &&
      !node->symbol->flags.value_set && !reference_constant &&
      !node->symbol->is_constexpr_representable &&
      !ExpressionIsTemplateDependent(node->initializer)) {
    // constinit is still incomplete for some protobuf/absl aggregates (Cord,
    // maps).  Clear the flag so emission can fall back to dynamic init;
    // constexpr stays a hard error.
    if (node->symbol->flags.is_constinit &&
        !node->symbol->flags.is_constexpr) {
      node->symbol->flags.is_constinit = false;
    } else {
      SemanticError(
          node->initializer,
          "constexpr variable initializer is not a constant expression");
    }
  }
  ASTNodeSetType((ASTNode*)node, node->symbol->type);
  if (cxx_core_constant) {
    compiler->cxx_core_constant_depth--;
  }
}
