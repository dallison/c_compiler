//
//  expr_semantics_inline.c
//  c_compiler
//
//  Function-call inlining and caller contract lowering.
//

#include "expr_semantics.h"
#include "expr_semantics_internal.h"
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "concepts.h"
#include "contracts.h"
#include "constexpr.h"
#include "expr_evaluator.h"
#include "init_semantics.h"
#include "statement_semantics.h"
#include "compiler.h"
#include "errors.h"
#include "symbol_table.h"
#include "typo_correction.h"
#include "rtti.h"
#include "reflection.h"
#include "reflection_meta_synthesis.h"
#include "reflection_meta_traits.h"
#include "reflection_semantics.h"
#include "type_traits_semantics.h"
#include "type_compare.h"
#include "member_pointer.h"
#include "statement_parser.h"
#include "type_parse.h"
#include "type_core.h"
#include "type_class_internal.h"
#include "type_inheritance.h"
#include "type_special_member.h"
#include "type_template.h"

// State used while cloning a callee body into its caller.
typedef struct {
  Map argument_map;     // Map of callee symbols to caller-local clones.
  ASTNode* end_label;   // End label for return conversion.
  Symbol* return_value; // Return value symbol.
  ASTNode* top_stmt;    // Top level compound statement.
  bool return_is_reference;
} Inliner;

static void AddInlineLocalSymbol(Inliner* inliner, Symbol* symbol);
static bool CollectInlineLocalSymbols(ASTNode* node, void* data, int child_id, VisitorMode mode);
static ASTNode* InlineFunctionBodyStatement(ASTNode* node, void* data);
static void CopyArguments(FunctionInfo* info, VectorASTNode* call,
                          Inliner* inliner, Vector* statements,
                          bool reuse_parameter_objects);
static Symbol* CallThisReceiverSymbol(VectorASTNode* call);
static Symbol* InlineMappedSymbol(Inliner* inliner, Symbol* original);
static ASTNode* NewCallerContractStatement(ContractAssertion* assertion, Inliner* inliner, VectorASTNode* call, TypeRecord* caller_func);
static void AppendCallerContractStatements(Vector* statements, TypeRecord* func, ContractAssertionKind kind, Inliner* inliner, VectorASTNode* call);
static bool VirtualCallerContractsRequireNontrivialCopy(TypeRecord* func);
static bool ExamineBody(ASTNode* node, void* data, int child_id, VisitorMode mode);
static bool FindNRVOLocal(ASTNode* node, void* data, int child_id, VisitorMode mode);
static bool FindUnresolvedMemberAccess(ASTNode* node, void* data, int child_id, VisitorMode mode);
static bool FunctionTypeIsBeingAnalyzed(TypeRecord* func_type);
static bool IsStdCoroutineHandleControlMethod(FunctionInfo* func);
static bool MemberBodyCallsMemberFunction(FunctionInfo* func);
static bool InliningBlockedByCalleeOrCompilerFlags(FunctionInfo* func);
static bool InliningBlockedByCallerTemplateParameters(void);
static bool InliningBlockedByCallerSharingTemplateBody(void);
static bool EnsureInlinedCalleeBodyIsAnalyzed(FunctionInfo* func);
static bool InliningBlockedByCalleeContractRules(FunctionInfo* func);
static bool InliningBlockedByLazyTemplateBodySharing(FunctionInfo* func);
static bool InliningBlockedByVirtualBaseMemberOwner(FunctionInfo* func);
static bool InliningBlockedByDefinitionAndLinkage(
    FunctionInfo* func, bool* force_inline_out, bool* unmarked_small_out);
static bool InliningBlockedByCalleeFormals(FunctionInfo* func);
static bool CalleeBodyEligibleByStructureAndSize(FunctionInfo* func,
                                                 bool force_inline,
                                                 bool unmarked_small,
                                                 int64_t static_uses);

// Contract: Clones local symbols into `inliner->argument_map` and global local list.
static void AddInlineLocalSymbol(Inliner* inliner, Symbol* symbol) {
  if (symbol == NULL || !symbol->flags.is_local ||
      StorageIs(symbol->storage, STO(static))) {
    return;
  }
  MapKeyType key = {.p = symbol};
  if (MapFind(&inliner->argument_map, key) != NULL) {
    return;
  }
  Symbol* clone = SymbolClone(symbol);
  clone->is_nrvo = false;
  // The callee's scope id is not a scope of this function. Leaving it set
  // would let the clone share a slot with a caller local whose id differs.
  clone->lexical_scope = 0;
  VectorAppend(&compiler->syntax.all_local_symbols, clone);
  MapKeyValue kv = {.key.p = symbol, .value.p = clone};
  MapInsert(&inliner->argument_map, kv);
}

// Contract: Visitor; registers locals/catches/temps needing remap during clone.
static bool CollectInlineLocalSymbols(ASTNode* node, void* data, int child_id,
                                      VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return true;
  }
  Inliner* inliner = data;
  if (node->op == AST_OP(vardecl)) {
    AddInlineLocalSymbol(
        inliner, ((VariableDeclarationASTNode*)node)->symbol);
  } else if (node->op == AST_OP(identifier)) {
    // Lowered expressions can contain compiler-generated locals without a
    // VariableDeclarationASTNode (for example the temporary that carries a
    // placement-new result). They still need a caller-local clone when the
    // containing function is inlined.
    AddInlineLocalSymbol(inliner, ((IdentifierASTNode*)node)->symbol);
  } else if (node->op == AST_OP(catch)) {
    AddInlineLocalSymbol(inliner, ((CatchASTNode*)node)->symbol);
  }
  return true;
}

// This is called while cloning the function body for inlining.  The
// data is a pointer to an Inliner.  The node is a cloned node.
// There are two conversion that need to happen:
// 1. A reference to an identifier that is a formal argument of the function
//    being inlined needs to refer to a new symbol that has been assigned
//    the actual value.
// 2. A return statement needs to be converted to a goto, after first
//    assigning the return value (if any) to the temporary symbol allocated
//    to hold the result.
//
// In addiiton, a cloned switch statement no longer has any case label
// or default information.  We perform a new semantic analysis on that
// after the clone of that node.
//
// Returns either the node passed or a new node (in the case of return
// converted to assignment and goto).
// Contract: Clone callback; may replace returns with compound+goto, remap symbols,
// and re-analyze synthesized statements/switches.
static ASTNode* InlineFunctionBodyStatement(ASTNode* node, void* data) {
  Inliner* inliner = data;
  // For an identifier
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id_node = (IdentifierASTNode*)node;
    MapKeyType key;
    key.p = id_node->symbol;
    void* new_sym = MapFind(&inliner->argument_map, key);
    if (new_sym != NULL) {
      id_node->symbol = new_sym;
      id_node->base.flags &= ~kASTNrvoMarker;
    }
    return node;
  }
  if (node->op == AST_OP(vardecl)) {
    VariableDeclarationASTNode* declaration =
        (VariableDeclarationASTNode*)node;
    MapKeyType key = {.p = declaration->symbol};
    Symbol* new_sym = MapFind(&inliner->argument_map, key);
    if (new_sym != NULL) {
      declaration->symbol = new_sym;
    }
    return node;
  }
  if (node->op == AST_OP(catch)) {
    CatchASTNode* catch_node = (CatchASTNode*)node;
    MapKeyType key = {.p = catch_node->symbol};
    Symbol* new_sym = MapFind(&inliner->argument_map, key);
    if (new_sym != NULL) {
      catch_node->symbol = new_sym;
    }
    return node;
  }
  if (node->op == AST_OP(return)) {
    CombinedStatementASTNode* ret_node = (CombinedStatementASTNode*)node;
    SourceLocation return_location = ret_node->base.location;
    Vector* new_ret = NewVector();
    if (ret_node->cond != NULL) {
      ASTNode* value = ASTNodeMove(ret_node->cond);
      // The cloned expression is no longer a return from the original
      // function: it initializes the inliner's local result temporary. An RVO
      // marker copied from the original return would incorrectly route a
      // nested aggregate-returning call to the caller's hidden struct-return
      // slot, which may not exist (for example when inlining into main).
      value->flags &= ~kASTRvoCall;
      ASTNode* statement;
      if (inliner->return_value != NULL) {
        if (inliner->return_is_reference) {
          value = NewUnaryASTNode(AST_OP(address), inliner->return_value->type,
                                  value->location, value);
        }
        ASTNode* ret_value =
            NewIdentifierASTNode(inliner->return_value, return_location);
        ASTNode* ret_assign = NewBinaryASTNode(AST_OP(assign),
                                               value->type,
                                               value->location,
                                               ret_value,
                                               value);
        statement =
            NewExpressionStatementASTNode(ret_assign, ret_assign->location);
      } else {
        // `return expression;` in a function returning void -- which a wrapper
        // forwarding to another void call is written as -- has no result to
        // store, but the expression is still evaluated for its side effects.
        statement = NewExpressionStatementASTNode(value, value->location);
      }
      AnalyzeStatement(statement);
      VectorAppend(new_ret, statement);
    }
    // Now make a goto node to the end_label.
    LabelASTNode* end_label = (LabelASTNode*)inliner->end_label;
    GotoStatementASTNode* goto_node = (GotoStatementASTNode*)
                    NewGotoStatementASTNode(
                                  NewString(end_label->name.value),
                                  return_location);
    goto_node->label = inliner->end_label;
    goto_node->lca = inliner->top_stmt;
    VectorAppend(new_ret, goto_node);

    // Don't need the return now.
    ASTNodeDelete(node);

    // Build a new Compound statement containing the assignment to the
    // return value (if necessary) and the goto.
    return NewCompoundStatementASTNode(new_ret, return_location);
  }

  // After cloning a switch statement we have lost the analysis of
  // case and default labels.  Need to do it again now.
  if (node->op == AST_OP(switch)) {
    AnalyzeStatement(node);
  }

  return node;
}

// The caller's argument conversion has already materialized a by-value class
// parameter as a temporary (`P(__tmp, actual), __tmp` or a compound literal).
// That temporary is the parameter object: the caller destroys it at the end of
// the full expression.  Cloning a second local and copying into it runs the
// destructor twice on one construction.
// Contract: Read-only peel of `actual` to that temporary, or NULL.
static Symbol* ByValueClassParameterObject(TypeRecord* formal_type,
                                           ASTNode* actual) {
  if (!CompilerIsCXX() || formal_type == NULL || actual == NULL ||
      TypeIsReference(formal_type) || !TypeIsStructOrUnion(formal_type)) {
    return NULL;
  }
  ASTNode* node = actual;
  for (;;) {
    if (node->op == AST_OP(comma)) {
      node = ((BinaryASTNode*)node)->right;
      continue;
    }
    if (node->op == AST_OP(cast)) {
      node = ((CastASTNode*)node)->expr;
      continue;
    }
    break;
  }
  Symbol* sym = NULL;
  if (node->op == AST_OP(compound_literal)) {
    ASTNode* sym_node = ((CompoundLiteralASTNode*)node)->sym;
    if (sym_node != NULL && sym_node->op == AST_OP(identifier)) {
      sym = ((IdentifierASTNode*)sym_node)->symbol;
    }
  } else if (node->op == AST_OP(identifier)) {
    sym = ((IdentifierASTNode*)node)->symbol;
  }
  if (sym == NULL || !sym->flags.is_temp || sym->type == NULL ||
      !TypeEqualIgnoringQualifiers(sym->type, formal_type)) {
    return NULL;
  }
  return sym;
}

// Build initializers for all formal args.  Scalar and reference parameters
// become locals.  A by-value class parameter reuses the temporary the caller
// already built.  The inliner's argument_map maps each original formal to the
// symbol the cloned body should name.
// Contract: Moves call actuals into the caller's statement list; fills
// `argument_map`; may allocate a return temporary symbol.
static void CopyArguments(FunctionInfo* info, VectorASTNode* call,
                          Inliner* inliner, Vector* statements,
                          bool reuse_parameter_objects) {
  SourceLocation location = call->base.location;
  Vector* decls = NewVector();
  for (size_t i = 0; i < info->prototype.length; i++) {
    Symbol* original_formal = info->prototype.value.p[i];
    ASTNode* actual = ASTNodeMove(call->children->value.p[i]);
    Symbol* existing = reuse_parameter_objects
                           ? ByValueClassParameterObject(original_formal->type,
                                                         actual)
                           : NULL;
    if (existing != NULL) {
      if (decls->length > 0) {
        VectorAppend(statements,
                     NewDeclarationListASTNode(decls, location));
        decls = NewVector();
      }
      MapKeyValue kv;
      kv.key.p = original_formal;
      kv.value.p = existing;
      MapInsert(&inliner->argument_map, kv);
      // Evaluating the actual constructs the temporary.  Its destructor stays
      // with the caller's full expression; this statement must not add another.
      ASTNode* statement =
          NewExpressionStatementASTNode(actual, actual->location);
      statement->flags |= kASTAnalyzed;
      VectorAppend(statements, statement);
      continue;
    }
    Symbol* formal = SymbolClone(original_formal);
    formal->flags.is_argument = false;
    formal->flags.is_local = true;
    VectorAppend(&compiler->syntax.all_local_symbols, formal);

    // Insert old and new into inliner's argument map so we can translate
    // the argument references to the local variables.
    MapKeyValue kv;
    kv.key.p = original_formal;
    kv.value.p = formal;
    MapInsert(&inliner->argument_map, kv);

    // Initialize the local parameter object directly. Assignment would be
    // ill-formed for const parameters, would assign through references instead
    // of binding them, and would give class parameters the wrong copy semantics.
    ASTNode* formal_id = NewIdentifierASTNode(formal, location);
    formal_id->flags |= kASTNeedAddress | kASTIsDeclaration;
    ASTNode* initializer = NewBinaryASTNode(
        AST_OP(init), formal->type, actual->location, formal_id,
        NewExpressionInitializerASTNode(actual, actual->location));
    initializer = AnalyzeExpression(initializer);
    VectorAppend(
        decls,
        NewVariableDeclarationASTNode(formal, initializer, location));
  }

  // Allocate a temporary for the return value if it's not void.
  if (!TypeIsVoid(call->base.type)) {
    TypeRecord* temp_type =
        inliner->return_is_reference
            ? NewPointerTo(kQualPlain, call->base.type)
            : call->base.type;
    Symbol* temp = SyntaxNewTemporary(&compiler->syntax, temp_type);
    inliner->return_value = temp;
    VectorAppend(decls, NewVariableDeclarationASTNode(temp, NULL, location));
  } else {
    inliner->return_value = NULL;
  }
  if (decls->length > 0) {
    VectorAppend(statements, NewDeclarationListASTNode(decls, location));
  } else {
    VectorDelete(decls);
  }
}

// Contract: Read-only peel to `this`/object identifier for ctor/dtor inlining.
static Symbol* CallThisReceiverSymbol(VectorASTNode* call) {
  if (call == NULL || call->children == NULL || call->children->length == 0) {
    return NULL;
  }
  ASTNode* receiver = call->children->value.p[0];
  while (receiver != NULL) {
    if (receiver->op == AST_OP(address) || receiver->op == AST_OP(contents)) {
      receiver = ((UnaryASTNode*)receiver)->sub;
      continue;
    }
    if (receiver->op == AST_OP(subscript)) {
      receiver = ((BinaryASTNode*)receiver)->left;
      continue;
    }
    if (receiver->op == AST_OP(cast)) {
      receiver = ((CastASTNode*)receiver)->expr;
      continue;
    }
    break;
  }
  if (receiver != NULL && receiver->op == AST_OP(identifier)) {
    return ((IdentifierASTNode*)receiver)->symbol;
  }
  return NULL;
}

// Contract: Read-only shape check for mem-init prvalue elision (comma/inline ctor).
// A constructor mem-initializer call whose argument is a materialized prvalue
// `(ctor(&tmp, ...), tmp)` must stay a call so that
// ElideCXXMemberInitializerPrvalue can construct the member in place.
bool CXXMemberInitializerMayElidePrvalue(VectorASTNode* call) {
  if ((call->base.flags & kASTCXXMemberInitializer) == 0 ||
      call->children == NULL || call->children->length < 2 ||
      !TypeIsFunction(call->left->type) ||
      !call->left->type->info.function.is_constructor) {
    return false;
  }
  ASTNode* actual = call->children->value.p[call->children->length - 1];
  if (actual == NULL || actual->op != AST_OP(comma)) {
    return false;
  }
  ASTNode* inner = ((BinaryASTNode*)actual)->left;
  if (ASTIsInlinedConstructor(inner)) {
    return true;
  }
  if (inner == NULL || inner->op != AST_OP(call)) {
    return false;
  }
  ASTNode* callee = ((VectorASTNode*)inner)->left;
  return callee != NULL && callee->type != NULL &&
         TypeIsFunction(callee->type) &&
         callee->type->info.function.is_constructor;
}

// A copy/move constructor whose source is a materialized prvalue of the same
// class, `T(&dst, (T){prvalue})`, is elided by the backend
// (CXXElidableStructReturnInitializer), which needs to see the call.
// Contract: Read-only IR elision hint from compound-literal ctor actual shape.
bool CXXConstructorCallElidesPrvalueSource(VectorASTNode* call) {
  if (!CompilerIsCXX() || call->children == NULL ||
      !TypeIsFunction(call->left->type) ||
      !call->left->type->info.function.is_constructor) {
    return false;
  }
  for (size_t i = 0; i < call->children->length; i++) {
    ASTNode* actual = call->children->value.p[i];
    if (actual == NULL || actual->op != AST_OP(compound_literal)) {
      continue;
    }
    ASTNode* init = ((CompoundLiteralASTNode*)actual)->initializer;
    if (init == NULL || init->op != AST_OP(braced_init) ||
        ((BracedInitializerASTNode*)init)->initializers->length != 1) {
      continue;
    }
    ASTNode* only = ((BracedInitializerASTNode*)init)->initializers->value.p[0];
    if (only == NULL || only->op != AST_OP(designated_init)) {
      continue;
    }
    ASTNode* source = ((DesignatedInitializerASTNode*)only)->init;
    if (source != NULL && source->op == AST_OP(expr_init)) {
      source = ((ExpressionInitializerASTNode*)source)->expr;
    }
    if (source != NULL && source->type != NULL &&
        TypeIsStructOrUnion(source->type) &&
        TypeEqual(source->type, actual->type)) {
      return true;
    }
  }
  return false;
}

// Contract: Builds a new `inline_call` subtree owning cloned callee body;
// moves actuals into param init decls (`CopyArguments`). Temporarily sets
// `current_function` to the callee for access checks during clone callback.
// Caller replaces `call` with the returned node.
// A VLA bound lives on the type, not in the statement tree. Cloning the body
// remaps identifiers in statements but leaves the bound naming the callee's
// original formal. Codegen then reads that formal as an argument of the
// caller (x0), so `char x[inlen + 1]` allocates `(uintptr_t)first_arg` bytes.
static bool RemapInlinedIdentifier(ASTNode* node, void* data, int child_id,
                                   VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(identifier)) {
    return true;
  }
  Inliner* inliner = data;
  IdentifierASTNode* id_node = (IdentifierASTNode*)node;
  MapKeyType key;
  key.p = id_node->symbol;
  void* new_sym = MapFind(&inliner->argument_map, key);
  if (new_sym != NULL) {
    id_node->symbol = new_sym;
  }
  return true;
}

// A private copy of a type that contains a VLA, with the bound expression
// rewritten onto the caller's symbols. The callee keeps its own type.
static TypeRecord* CopyInlinedVLAType(TypeRecord* type, Inliner* inliner) {
  TypeRecord* copy = TypeRecordCopy(type);
  if (TypeIsVLA(copy) && copy->info.array.size.vla.size != NULL) {
    // TypeRecordCopy aliases the bound (CloneVLAExpr). A private clone can be
    // remapped without changing the callee's type.
    ASTNode* bound = ASTNodeClone(copy->info.array.size.vla.size,
                                  IdentityCloneNode, NULL, NULL);
    ASTNodeVisit(bound, RemapInlinedIdentifier, 0, inliner);
    copy->info.array.size.vla.size = bound;
  }
  if (copy->next != NULL && TypeIsVLA(copy->next)) {
    TypeRecord* shared_next = copy->next;
    TypeRecord* private_next = CopyInlinedVLAType(shared_next, inliner);
    // Undo the ref TypeRecordCopy took on the callee's element type.
    TypeRecordDecRef(shared_next);
    copy->next = TypeRecordAdopt(private_next);
  }
  return copy;
}

static bool RebindInlinedVLABounds(ASTNode* node, void* data, int child_id,
                                   VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(vardecl)) {
    return true;
  }
  VariableDeclarationASTNode* decl = (VariableDeclarationASTNode*)node;
  Symbol* sym = decl->symbol;
  if (sym == NULL || sym->type == NULL) {
    return true;
  }
  bool has_vla = false;
  for (TypeRecord* t = sym->type; t != NULL; t = t->next) {
    if (TypeIsVLA(t)) {
      has_vla = true;
      break;
    }
  }
  if (!has_vla) {
    return true;
  }
  // The symbol is a counted owner (refs 1). A later pointer to the array
  // takes a second ref. Leaving the copy at refs 0 makes that pointer's
  // destructor free the array the symbol still holds.
  sym->type = TypeRecordAdopt(CopyInlinedVLAType(sym->type, data));
  return true;
}

// Inline a function call.
// 1. Create new symbols for all formal args.
// 2. Assign all actual values to new symbols.
// 3. Allocate (but don't emit) end_label.
// 4. Clone body, replacing all returns by a goto to end_label and references
//    to the arguments with references to the new symbols.
// 5. Emit end_label.
ASTNode* InlineFunctionCall(FunctionInfo* info, VectorASTNode* call) {
  info->has_been_inlined = true;
  Vector* statements = NewVector();
  SourceLocation location = call->base.location;
  Inliner inliner;
  MapInitForPointerKeys(&inliner.argument_map);
  inliner.return_is_reference =
      info->symbol != NULL && info->symbol->type != NULL &&
      TypeIsReference(info->symbol->type->next);
  Symbol* cxx_receiver =
      (info->is_constructor || info->is_destructor) ? CallThisReceiverSymbol(call)
                                                    : NULL;

  CopyArguments(info, call, &inliner, statements,
                /*reuse_parameter_objects=*/true);
  ASTNode* inlined = NewCompoundStatementASTNode(statements, info->body->location);
  inliner.top_stmt = inlined;

  inliner.end_label = NewLabelASTNode(SyntaxFakeName(&compiler->syntax),
                                      NULL,
                                      false,
                                      location);

  // Clone function body replacing:
  // 1. Variable references to arguments with new symbols.
  // 2. return statements with goto statements to end_label.
  // Replacement statements analyzed by the clone callback are semantically
  // part of the inlined function's definition. Without this context, member
  // and friend access checks run as the caller and wrongly reject private or
  // protected members used by the inlined body.
  TypeRecord* saved_function = compiler->current_function;
  Struct* saved_access_context = compiler->current_class_access_context;
  compiler->current_function = info->symbol->type;
  compiler->current_class_access_context =
      info->symbol->type->info.function.cxx_member_owner;
  ASTNodeVisit(info->body, CollectInlineLocalSymbols, 0, &inliner);
  ASTNode* new_body = ASTNodeClone(info->body,
                                   InlineFunctionBodyStatement,
                                   &inliner, NULL);
  ASTNodeVisit(new_body, RebindInlinedVLABounds, 0, &inliner);
  VectorAppend(statements, new_body);
  VectorAppend(statements, inliner.end_label);

  // Attach the new statements to the compound statement.
  for (size_t i = 0; i < statements->length; i++) {
    ASTNode* stmt = statements->value.p[i];
    stmt->parent = inlined;
    stmt->child_id = (int)i;
  }
  compiler->current_function = saved_function;
  compiler->current_class_access_context = saved_access_context;
  ASTNode* ret_node = NULL;
  if (inliner.return_value != NULL) {
    // Void function, no return value;
    ret_node = NewIdentifierASTNode(inliner.return_value, location);
  }
  MapDestruct(&inliner.argument_map);
  ASTNode* result =
      NewInlineCallASTNode(call->base.type, location, inlined, ret_node);
  result->value_category = call->base.value_category;
  if (info->is_constructor) {
    result->flags |= kASTInlinedConstructor;
  }
  if (info->is_destructor) {
    result->flags |= kASTInlinedDestructor;
  }
  ((InlineCallASTNode*)result)->cxx_receiver = cxx_receiver;
  return result;
}

// Contract: Looks up callee formal in inliner's map; read-only.
static Symbol* InlineMappedSymbol(Inliner* inliner, Symbol* original) {
  if (inliner == NULL || original == NULL) {
    return NULL;
  }
  MapKeyType key = {.p = original};
  return MapFind(&inliner->argument_map, key);
}

// Contract: Builds analyzed contract assert with cloned/mapped predicate; caller owns.
static ASTNode* NewCallerContractStatement(ContractAssertion* assertion,
                                           Inliner* inliner,
                                           VectorASTNode* call,
                                           TypeRecord* caller_func) {
  if (assertion == NULL || assertion->predicate == NULL) {
    return NULL;
  }
  ASTNode* predicate =
      ASTNodeClone(assertion->predicate, InlineFunctionBodyStatement,
                   inliner, NULL);
  FunctionInfo* info = &caller_func->info.function;
  bool has_runtime_dedup_guard = false;
  if (!info->is_pure_virtual && info->symbol != NULL &&
      call->left != NULL) {
    ASTNode* selected =
        ASTNodeClone(call->left, IdentityCloneNode, NULL, NULL);
    ASTNode* statically_chosen =
        AnalyzeExpression(NewIdentifierASTNode(info->symbol,
                                               assertion->location));
    ASTNode* same_function = NewBinaryASTNode(
        AST_OP(equal), NULL, assertion->location, selected, statically_chosen);
    same_function = AnalyzeExpression(same_function);
    predicate = AnalyzeExpression(NewBinaryASTNode(
        AST_OP(logor), NULL, assertion->location, same_function, predicate));
    has_runtime_dedup_guard = true;
  }
  Vector attributes = {0};
  AttributeListClone(&attributes, &assertion->attributes);
  ASTNode* statement = NewContractAssertASTNode(
      predicate, &attributes, assertion->location);
  ((ContractAssertASTNode*)statement)->kind = assertion->kind;
  statement->flags |= kASTAnalyzed;
  if (has_runtime_dedup_guard) {
    statement->flags |= kASTVirtualCallerContract;
  }
  return statement;
}

// Contract: Appends pre/post caller contract statements in kind order.
static void AppendCallerContractStatements(Vector* statements,
                                           TypeRecord* func,
                                           ContractAssertionKind kind,
                                           Inliner* inliner,
                                           VectorASTNode* call) {
  const Vector* assertions =
      &FunctionExtraOf(&func->info.function)->contract_assertions;
  for (size_t i = 0; i < assertions->length; i++) {
    ContractAssertion* assertion = assertions->value.p[i];
    if (assertion == NULL || assertion->kind != kind) {
      continue;
    }
    ASTNode* statement =
        NewCallerContractStatement(assertion, inliner, call, func);
    if (statement != NULL) {
      VectorAppend(statements, statement);
    }
  }
}

// Contract: Read-only; rejects virtual caller-contract lowering when by-value types
// are not trivially copyable.
static bool VirtualCallerContractsRequireNontrivialCopy(TypeRecord* func) {
  if (func == NULL || !TypeIsFunction(func)) {
    return false;
  }
  TypeRecord* return_type = func->next;
  if (return_type != NULL && !TypeIsReference(return_type) &&
      TypeIsStructOrUnion(return_type) &&
      !CXXTypeIsTriviallyCopyable(return_type)) {
    return true;
  }
  Vector* prototype = &func->info.function.prototype;
  for (size_t i = 0; i < prototype->length; i++) {
    Symbol* formal = prototype->value.p[i];
    if (formal != NULL && !TypeIsReference(formal->type) &&
        TypeIsStructOrUnion(formal->type) &&
        !CXXTypeIsTriviallyCopyable(formal->type)) {
      return true;
    }
  }
  return false;
}

// Contract: Replaces `call` with an `inline_call` compound wrapping pre/post
// caller contracts; detaches from parent during build. Mutates `call` children
// to mapped formals and deletes `caller_contract_function` type record.
ASTNode* LowerVirtualCallerContracts(VectorASTNode* call) {
  TypeRecord* caller_func = call->caller_contract_function;
  if (caller_func == NULL || !TypeIsFunction(caller_func) ||
      FunctionExtraOf(&caller_func->info.function)
              ->contract_assertions.length == 0 ||
      call->children == NULL ||
      call->children->length != caller_func->info.function.prototype.length) {
    return (ASTNode*)call;
  }
  if (VirtualCallerContractsRequireNontrivialCopy(caller_func)) {
    SemanticError(
        (ASTNode*)call,
        "caller-facing virtual contracts with non-trivially-copyable "
        "by-value parameters or results are not supported");
    TypeRecordDelete(call->caller_contract_function);
    call->caller_contract_function = NULL;
    return (ASTNode*)call;
  }

  ASTNode* outer_parent = call->base.parent;
  int outer_child_id = call->base.child_id;
  if (outer_parent != NULL) {
    ASTNodeReplaceChild(outer_parent, outer_child_id, NULL, false);
    call->base.parent = NULL;
  }

  call->caller_contract_function = NULL;
  SourceLocation location = call->base.location;
  Inliner inliner = {0};
  MapInitForPointerKeys(&inliner.argument_map);
  inliner.return_is_reference = TypeIsReference(caller_func->next);

  Vector* statements = NewVector();
  CopyArguments(&caller_func->info.function, call, &inliner, statements,
                /*reuse_parameter_objects=*/false);

  Symbol* this_formal =
      caller_func->info.function.prototype.length != 0
          ? caller_func->info.function.prototype.value.p[0]
          : NULL;
  Symbol* local_this = InlineMappedSymbol(&inliner, this_formal);
  if (local_this != NULL) {
    ASTNode* receiver = NewIdentifierASTNode(local_this, location);
    receiver = AnalyzeExpression(receiver);
    ASTNode* virtual_callee = NewVirtualCalleeFromFunction(
        receiver, caller_func, true, location);
    if (virtual_callee != NULL) {
      ASTNodeDelete(call->left);
      call->left = virtual_callee;
      call->left->parent = &call->base;
      call->left->child_id = 0;
    }
  }

  for (size_t i = 0;
       i < caller_func->info.function.prototype.length; i++) {
    Symbol* formal =
        caller_func->info.function.prototype.value.p[i];
    Symbol* local = InlineMappedSymbol(&inliner, formal);
    ASTNode* actual = NewIdentifierASTNode(local, location);
    actual = AnalyzeExpression(actual);
    VectorSet(call->children, i, actual);
    actual->parent = &call->base;
    actual->child_id = (int)i;
  }

  AppendCallerContractStatements(statements, caller_func,
                                 kContractPrecondition, &inliner, call);

  ASTNode* call_statement = NULL;
  if (inliner.return_value == NULL) {
    call_statement = NewExpressionStatementASTNode((ASTNode*)call, location);
  } else {
    ASTNode* value = (ASTNode*)call;
    if (inliner.return_is_reference) {
      value = NewUnaryASTNode(AST_OP(address), inliner.return_value->type,
                              location, value);
    }
    ASTNode* assignment = NewBinaryASTNode(
        AST_OP(assign), value->type, location,
        NewIdentifierASTNode(inliner.return_value, location), value);
    assignment = AnalyzeExpression(assignment);
    call_statement = NewExpressionStatementASTNode(assignment, location);
  }
  VectorAppend(statements, call_statement);

  const Vector* assertions =
      &FunctionExtraOf(&caller_func->info.function)->contract_assertions;
  for (size_t i = 0; i < assertions->length; i++) {
    ContractAssertion* assertion = assertions->value.p[i];
    if (assertion != NULL &&
        assertion->kind == kContractPostcondition &&
        assertion->result_binding != NULL &&
        inliner.return_value != NULL) {
      Symbol* mapped_result = inliner.return_value;
      if (inliner.return_is_reference) {
        mapped_result = SymbolClone(assertion->result_binding);
        mapped_result->flags.is_argument = false;
        mapped_result->flags.is_local = true;
        VectorAppend(&compiler->syntax.all_local_symbols, mapped_result);

        ASTNode* returned_pointer =
            NewIdentifierASTNode(inliner.return_value, location);
        ASTNode* returned_reference = NewUnaryASTNode(
            AST_OP(contents), call->base.type, location, returned_pointer);
        returned_reference = AnalyzeExpression(returned_reference);
        ASTNode* result_id =
            NewIdentifierASTNode(mapped_result, assertion->location);
        result_id->flags |= kASTNeedAddress | kASTIsDeclaration;
        ASTNode* initializer = NewBinaryASTNode(
            AST_OP(init), mapped_result->type, assertion->location, result_id,
            NewExpressionInitializerASTNode(returned_reference,
                                            assertion->location));
        initializer = AnalyzeExpression(initializer);
        VectorAppend(
            statements,
            NewVariableDeclarationASTNode(
                mapped_result, initializer, assertion->location));
      }
      MapKeyValue mapping = {
          .key.p = assertion->result_binding,
          .value.p = mapped_result,
      };
      MapInsert(&inliner.argument_map, mapping);
    }
  }
  AppendCallerContractStatements(statements, caller_func,
                                 kContractPostcondition, &inliner, call);

  ASTNode* compound = NewCompoundStatementASTNode(statements, location);
  for (size_t i = 0; i < statements->length; i++) {
    ASTNode* statement = statements->value.p[i];
    statement->parent = compound;
    statement->child_id = (int)i;
  }
  ASTNode* result = NULL;
  if (inliner.return_value != NULL) {
    result = NewIdentifierASTNode(inliner.return_value, location);
  }
  ASTNode* lowered =
      NewInlineCallASTNode(call->base.type, location, compound, result);
  lowered->value_category = call->base.value_category;
  MapDestruct(&inliner.argument_map);
  TypeRecordDelete(caller_func);

  if (outer_parent != NULL) {
    ASTNodeReplaceChild(outer_parent, outer_child_id, lowered, false);
  }
  return lowered;
}

typedef struct {
  int node_count;
  bool found_goto;
  bool found_call_or_loop;
  bool found_loop;
  // When true, charge nested inline_call expansions to node_count.  Marked
  // `inline` keeps the cheap "call-sized" accounting so a helper is not
  // rejected merely because its own callees were inlined into it.  Unmarked
  // auto-inline must see the real duplicated size (BBC WriteByte absorbed
  // into TestAndChangeBits then re-inlined into every TRB/TSB was the case).
  bool count_expanded;
} GotoFinder;

// Contract: Visitor; counts nodes and detects goto/inline_call/stmt_expr for inline eligibility.
static bool InlineCallNodeIsInside(ASTNode* node) {
  for (ASTNode* parent = node->parent; parent != NULL;
       parent = parent->parent) {
    if (parent->op == AST_OP(inline_call)) {
      return true;
    }
  }
  return false;
}

static bool ExamineBody(ASTNode* node, void* data, int child_id, VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return true;
  }
  GotoFinder* finder = data;
  if (finder->count_expanded || !InlineCallNodeIsInside(node)) {
    finder->node_count++;
  }
  // Gotos produced by an inlined call are re-resolved when the inline_call is
  // cloned, so only user gotos block inlining.
  if ((node->op == AST_OP(goto) &&
       !InlineCallNodeIsInside(node)) ||
      node->op == AST_OP(label_address) ||
      node->op == AST_OP(stmt_expr)) {
    finder->found_goto = true;
  }
  if (node->op == AST_OP(for) || node->op == AST_OP(while) ||
      node->op == AST_OP(do)) {
    finder->found_loop = true;
    finder->found_call_or_loop = true;
  } else if (node->op == AST_OP(call)) {
    finder->found_call_or_loop = true;
  }
  return true;
}

typedef struct {
  bool found_unresolved;
} UnresolvedMemberFinder;

typedef struct {
  bool found_nrvo;
} NRVOFinder;

// Contract: Visitor; sets flag when NRVO marker/local would break inlining.
static bool FindNRVOLocal(ASTNode* node, void* data, int child_id,
                          VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return !((NRVOFinder*)data)->found_nrvo;
  }
  NRVOFinder* finder = data;
  if ((node->flags & kASTNrvoMarker) != 0 ||
      (node->op == AST_OP(vardecl) &&
       ((VariableDeclarationASTNode*)node)->symbol != NULL &&
       ((VariableDeclarationASTNode*)node)->symbol->is_nrvo)) {
    finder->found_nrvo = true;
  }
  return !((NRVOFinder*)data)->found_nrvo;
}

// Contract: Visitor; detects unlowered init/member access/template callees in body.
static bool FindUnresolvedMemberAccess(ASTNode* node, void* data, int child_id,
                                       VisitorMode mode) {
  if (mode != kVisitPreChildren) {
    return !((UnresolvedMemberFinder*)data)->found_unresolved;
  }
  UnresolvedMemberFinder* finder = data;
  if ((node->op == AST_OP(dot) || node->op == AST_OP(arrow)) &&
      ((BinaryASTNode*)node)->right != NULL &&
      ((BinaryASTNode*)node)->right->op != AST_OP(structmember)) {
    finder->found_unresolved = true;
  }
  if (node->op == AST_OP(init) &&
      ((BinaryASTNode*)node)->right != NULL &&
      ((BinaryASTNode*)node)->right->op != AST_OP(braced_init)) {
    finder->found_unresolved = true;
  }
  // An analyzed braced initializer carries the type it initializes and holds a
  // designator per entry.  One with no type at all has not been analyzed, which
  // happens to a body reached from a caller that is analyzed first, and its
  // entries are still the plain expressions the parser left: code generation
  // has nowhere to place them.  The analysis that follows lowers the body the
  // function keeps and never sees a copy taken now.
  if (node->op == AST_OP(braced_init) && node->type == NULL) {
    finder->found_unresolved = true;
  }
  if (node->op == AST_OP(call)) {
    ASTNode* callee = ((VectorASTNode*)node)->left;
    if (callee != NULL && callee->op == AST_OP(identifier)) {
      Symbol* symbol = ((IdentifierASTNode*)callee)->symbol;
      // A callee still naming the template itself has not been resolved to the
      // specialization the call reaches.  Copying it emits a call to the
      // template's own name, which nothing defines.
      if (symbol != NULL && (symbol->flags.is_template_type_parameter ||
                             symbol->flags.is_template)) {
        finder->found_unresolved = true;
      }
    }
  }
  return !((UnresolvedMemberFinder*)data)->found_unresolved;
}

// Does the callee expression name the function it is typed as, rather than hold
// a value that merely has that function type?  A function type record carries
// the body of the function it was declared for, and the lowering of a
// pointer-to-member-function call dereferences the loaded pointer using the
// member function's own type record.  What that call reaches is whatever the
// pointer holds, so inlining the body found on the type would call the wrong
// member.  Calls through a plain function pointer or a vtable slot never get
// here: their callee expression has pointer type.
// Contract: Read-only; distinguishes function designators from pointer values.
bool CalleeNamesItsFunction(ASTNode* callee) {
  if (callee == NULL || callee->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)callee)->symbol;
  return symbol != NULL && symbol->type != NULL && TypeIsFunction(symbol->type);
}

static bool NodeNamesFormalOf(ASTNode* node, void* data) {
  FunctionInfo* info = data;
  if (node == NULL || node->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  for (size_t i = 0; symbol != NULL && i < info->prototype.length; i++) {
    if (info->prototype.value.p[i] == symbol) {
      return true;
    }
  }
  return false;
}

// Contract: Returns body-bearing FunctionInfo (definition symbol if needed); read-only.
FunctionInfo* FunctionInfoForCallInlining(FunctionInfo* func) {
  if (func == NULL) {
    return NULL;
  }
  if (func->body != NULL) {
    // A TypeRecordCopy (e.g. an inherited special-member constructor) shares
    // the body but owns fresh prototype symbols the body does not reference.
    TypeRecord* canonical = func->symbol != NULL ? func->symbol->type : NULL;
    if (canonical != NULL && TypeIsFunction(canonical) &&
        &canonical->info.function != func &&
        canonical->info.function.body == func->body &&
        canonical->info.function.prototype.length == func->prototype.length &&
        !ASTNodeAny(func->body, NodeNamesFormalOf, func) &&
        ASTNodeAny(func->body, NodeNamesFormalOf, &canonical->info.function)) {
      return &canonical->info.function;
    }
    return func;
  }
  if (func->symbol != NULL && func->symbol->value.func_defn != NULL &&
      func->symbol->value.func_defn->type != NULL &&
      TypeIsFunction(func->symbol->value.func_defn->type) &&
      func->symbol->value.func_defn->type->info.function.body != NULL) {
    return &func->symbol->value.func_defn->type->info.function;
  }
  return func;
}

// Contract: Read-only re-entrancy guard against analyzing same function type twice.
static bool FunctionTypeIsBeingAnalyzed(TypeRecord* func_type) {
  if (func_type == NULL) {
    return false;
  }
  for (size_t i = 0; i < compiler->functions_being_analyzed.length; i++) {
    if (compiler->functions_being_analyzed.value.p[i] == func_type) {
      return true;
    }
  }
  return false;
}

// A static or thread_local local has one definition tied to the callee.
// Cloning the body would reference that object from the caller without
// emitting it.  A template parameter named in the body is a constant only
// while the callee is compiled; copied into the caller it is an undefined
// symbol (`RoundUpTo<R>`'s `R`).
static bool FindInlineUnsafeLocal(ASTNode* node, void* data, int child_id,
                                  VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return !*(bool*)data;
  }
  bool* found = data;
  if (node->op == AST_OP(vardecl)) {
    Symbol* symbol = ((VariableDeclarationASTNode*)node)->symbol;
    if (symbol != NULL &&
        ((StorageIs(symbol->storage, STO(static)) && CompilerIsCXX()) ||
         StorageIs(symbol->storage, STO(thread)))) {
      *found = true;
    }
  }
  if (node->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
    if (symbol != NULL && symbol->flags.is_template_parameter) {
      *found = true;
    }
  }
  return !*(bool*)data;
}

static bool InliningBlockedByUnsafeBody(FunctionInfo* func) {
  if (func->body == NULL) {
    return false;
  }
  bool found = false;
  ASTNodeVisit(func->body, FindInlineUnsafeLocal, 0, &found);
  return found;
}

// Inlining a noexcept function into its caller drops the terminate boundary.
// A body with no throw and no call cannot violate the specification.
static bool FindNoexceptEscape(ASTNode* node, void* data, int child_id,
                               VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren) {
    return !*(bool*)data;
  }
  if (node->op == AST_OP(throw) || node->op == AST_OP(call) ||
      node->op == AST_OP(inline_call)) {
    *(bool*)data = true;
  }
  return !*(bool*)data;
}

static bool IsPartialGuardInlineCall(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(inline_call)) {
    return false;
  }
  ASTNode* body = ((InlineCallASTNode*)node)->inlined;
  if (body == NULL || body->op != AST_OP(compound)) {
    return false;
  }
  CompoundStatementASTNode* comp = (CompoundStatementASTNode*)body;
  if (comp->statements == NULL || comp->statements->length == 0) {
    return false;
  }
  ASTNode* last = comp->statements->value.p[comp->statements->length - 1];
  return last != NULL && last->op == AST_OP(if);
}

static bool CountInlineCalls(ASTNode* node, void* data, int child_id,
                             VisitorMode mode) {
  (void)child_id;
  if (mode == kVisitPreChildren && node->op == AST_OP(inline_call) &&
      !InlineCallNodeIsInside(node) &&
      (CompilerIsCXX() || !IsPartialGuardInlineCall(node))) {
    *(int*)data += 1;
  }
  return true;
}

static bool InliningBlockedByNoexceptBoundary(FunctionInfo* func) {
  if (func == NULL || !func->is_noexcept || func->body == NULL) {
    return false;
  }
  bool escapes = false;
  ASTNodeVisit(func->body, FindNoexceptEscape, 0, &escapes);
  return escapes;
}

// `std::coroutine_handle<Promise>::{done,resume,destroy}`.  These only load
// the frame prefix and, for resume and destroy, indirect-call the function
// pointer stored there.  They do not call other member functions, which is
// the case the member-inlining ban exists for.
static bool IsStdCoroutineHandleControlMethod(FunctionInfo* func) {
  if (func == NULL || func->symbol == NULL || func->cxx_member_owner == NULL) {
    return false;
  }
  if (!StringEqual(&func->symbol->name, "done") &&
      !StringEqual(&func->symbol->name, "resume") &&
      !StringEqual(&func->symbol->name, "destroy")) {
    return false;
  }
  Struct* owner = func->cxx_member_owner;
  // A specialization's tag is `coroutine_handle<Promise>`, not the template
  // name alone.
  const char* tag = owner->tag_name != NULL ? owner->tag_name->value : NULL;
  static const char kHandle[] = "coroutine_handle";
  const size_t kHandleLen = sizeof(kHandle) - 1;
  if (tag == NULL || strncmp(tag, kHandle, kHandleLen) != 0 ||
      (tag[kHandleLen] != '\0' && tag[kHandleLen] != '<')) {
    return false;
  }
  Symbol* tag_symbol = owner->tag_symbol;
  Namespace* ns = tag_symbol != NULL ? tag_symbol->namespace_ : NULL;
  return ns != NULL && StringEqual(&ns->name, "std");
}

// True when an analyzed body calls another member function.  Cloning that
// call takes the address of a member access that is already an address.
static bool FindMemberFunctionCall(ASTNode* node, void* data, int child_id,
                                   VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node->op != AST_OP(call)) {
    return !*(bool*)data;
  }
  ASTNode* callee = ((VectorASTNode*)node)->left;
  if (callee == NULL || callee->op != AST_OP(identifier)) {
    return !*(bool*)data;
  }
  Symbol* symbol = ((IdentifierASTNode*)callee)->symbol;
  if (symbol != NULL && symbol->type != NULL && TypeIsFunction(symbol->type) &&
      symbol->type->info.function.cxx_member_owner != NULL) {
    *(bool*)data = true;
  }
  return !*(bool*)data;
}

static bool MemberBodyCallsMemberFunction(FunctionInfo* func) {
  if (func->body == NULL) {
    return false;
  }
  bool found = false;
  ASTNodeVisit(func->body, FindMemberFunctionCall, 0, &found);
  return found;
}

// The instantiation owns this body.  Analyzing the primary template's body
// would rewrite every later specialization.
static bool CoroutineHandleControlBodyIsPrivate(FunctionInfo* func) {
  if (func->template_origin == NULL || func->template_origin->type == NULL ||
      !TypeIsFunction(func->template_origin->type)) {
    return true;
  }
  return func->body != func->template_origin->type->info.function.body;
}

// Returns true when inlining must not proceed (caller should return false).
static bool InliningBlockedByCalleeOrCompilerFlags(FunctionInfo* func) {
  if (func == NULL || !OptLevel2()) {
    return true;
  }
  if (compiler->constant_evaluation_required_depth > 0) {
    return true;
  }
  // decltype needs the call's type.  Inlining a member template here binds
  // the nested class from the primary template instead of the specialization.
  if (compiler->decltype_operand != NULL) {
    return true;
  }
  if (func->is_consteval || func->is_constexpr) {
    return true;
  }
  // Inlining a scoped-enum return into a function template turns the result
  // into a plain int, so the caller can no longer convert it back.
  if (func->symbol != NULL && func->symbol->type != NULL &&
      func->symbol->type->next != NULL &&
      TypeIsScopedEnum(func->symbol->type->next)) {
    return true;
  }
  // Constructor and destructor bodies are tied to the object's lifetime.
  // Cloning them drops or repeats the body relative to the initializer and
  // the caller's cleanup, except a trivial special member whose body is only
  // the memberwise copy.  Other member functions are inlined only when the
  // analyzed body does not call another member: a cloned member access is an
  // address (`adda`) that argument lowering then takes the address of again
  // (`path::compare`, `map` node lookup).
  if ((func->is_constructor || func->is_destructor) &&
      !func->is_trivial_special_member) {
    return true;
  }
  if (func->symbol != NULL && func->symbol->type != NULL &&
      func->symbol->type->next != NULL &&
      (TypeIsStructOrUnion(func->symbol->type->next) ||
       TypeIsReference(func->symbol->type->next))) {
    return true;
  }
  if (func->symbol != NULL && func->symbol->flags.noinline) {
    return true;
  }
  // A coroutine body is tied to its frame.  Cloning it into the caller drops
  // the frame and the suspend points.
  if (func->is_coroutine) {
    return true;
  }
  // A new-expression's exception cleanup identifies the allocation by the
  // call to operator new.  Inlining that call also lets the constructed-element
  // count be folded as if every element finished.
  if (func->symbol != NULL &&
      (StringEqual(&func->symbol->name, "operator new") ||
       StringEqual(&func->symbol->name, "operator new[]"))) {
    return true;
  }
  return false;
}

// Contract: Read-only; true when the caller's function type still carries unbound
// template parameters (inlining would substitute the wrong argument list).
static bool InliningBlockedByCallerTemplateParameters(void) {
  return compiler->current_function != NULL &&
         TypeIsFunction(compiler->current_function) &&
         TypeContainsTemplateParameter(compiler->current_function);
}

// Instantiations that still share the primary template's body must not be
// rewritten: inlining replaces call nodes in that body, so later
// instantiations see the first specialization's result.
static bool InliningBlockedByCallerSharingTemplateBody(void) {
  if (compiler->current_function == NULL ||
      !TypeIsFunction(compiler->current_function)) {
    return false;
  }
  FunctionInfo* info = &compiler->current_function->info.function;
  if (info->body == NULL || info->template_origin == NULL ||
      info->template_origin->type == NULL ||
      !TypeIsFunction(info->template_origin->type)) {
    return false;
  }
  return info->body ==
         info->template_origin->type->info.function.body;
}

// Contract: Ensures `func->body` is analyzed when policy allows synchronous analysis
// (ctors/dtors/LTO). May mutate compiler analysis state and `func->body` flags.
// Returns false when the body cannot be inlined afterward.
static bool EnsureInlinedCalleeBodyIsAnalyzed(FunctionInfo* func) {
  if (func->body == NULL || (func->body->flags & kASTAnalyzed) != 0) {
    return true;
  }
  if ((func->symbol != NULL && func->symbol->flags.is_template &&
       func->template_origin == NULL) ||
      InliningBlockedByCalleeFormals(func)) {
    return false;
  }
  // A small member instantiation owns its body, so analyzing it here does not
  // rewrite the primary template.  Shared template bodies stay deferred.
  bool private_body = CoroutineHandleControlBodyIsPrivate(func);
  bool small_body = false;
  if (private_body && func->body != NULL && func->body->op == AST_OP(compound)) {
    CompoundStatementASTNode* compound = (CompoundStatementASTNode*)func->body;
    small_body = compound->statements == NULL ||
                 compound->statements->length <= 12;
  }
  bool early_member =
      small_body && func->cxx_member_owner != NULL &&
      !func->is_constructor && !func->is_destructor;
  bool early_trivial = small_body && func->is_trivial_special_member;
  bool handle_method = IsStdCoroutineHandleControlMethod(func) && private_body;
  bool analyze_now = func->is_constructor || func->is_destructor ||
                     compiler->lto || early_member || early_trivial ||
                     handle_method;
  if (func->template_origin != NULL && !early_member && !early_trivial &&
      !handle_method) {
    analyze_now = false;
  }
  if (!analyze_now) {
    return false;
  }
  TypeRecord* func_type = func->symbol != NULL ? func->symbol->type : NULL;
  if (func_type != NULL && TypeContainsTemplateParameter(func_type)) {
    return false;
  }
  // Analyzing the body before its member initializers are inserted would
  // mark it analyzed and leave those initializers unanalyzed for codegen.
  if (FunctionTypeIsBeingAnalyzed(func_type) ||
      ConstructorPreambleIsPending(func_type)) {
    return false;
  }
  TypeRecord* saved_function = compiler->current_function;
  Struct* saved_access = compiler->current_class_access_context;
  int saved_loop_depth = compiler->loop_analysis_depth;
  compiler->current_function = func_type;
  compiler->current_class_access_context = func->cxx_member_owner;
  compiler->loop_analysis_depth = 0;
  if (func_type != NULL) {
    VectorAppend(&compiler->functions_being_analyzed, func_type);
  }
  bool saved_udc = SemanticSuspendUserDefinedConversionRank();
  AnalyzeStatement(func->body);
  SemanticResumeUserDefinedConversionRank(saved_udc);
  if (func_type != NULL) {
    for (size_t i = compiler->functions_being_analyzed.length; i-- > 0;) {
      if (compiler->functions_being_analyzed.value.p[i] == func_type) {
        VectorDeleteElement(&compiler->functions_being_analyzed, i);
        break;
      }
    }
  }
  compiler->loop_analysis_depth = saved_loop_depth;
  compiler->current_function = saved_function;
  compiler->current_class_access_context = saved_access;
  return (func->body->flags & kASTAnalyzed) != 0;
}

// Contract: Read-only; true when callee or caller contract context forbids inlining.
static bool InliningBlockedByCalleeContractRules(FunctionInfo* func) {
  if (FunctionExtraOf(func)->contract_assertions.length != 0) {
    return true;
  }
  return compiler->contract_assertion_depth > 0;
}

// Contract: Read-only; true when the callee still shares its primary template's body AST.
static bool InliningBlockedByLazyTemplateBodySharing(FunctionInfo* func) {
  return func->template_origin != NULL &&
         func->template_origin->type != NULL &&
         TypeIsFunction(func->template_origin->type) &&
         func->body == func->template_origin->type->info.function.body;
}

// Contract: Read-only; true when inlining a member of a class with virtual bases is unsafe.
static bool InliningBlockedByVirtualBaseMemberOwner(FunctionInfo* func) {
  return func->cxx_member_owner != NULL &&
         func->cxx_member_owner->virtual_bases.length != 0;
}

// 6502/65c02 pay dearly for code growth (16 KiB sideways banks).  Auto-inlining
// unmarked helpers at -O2 roughly doubles libm bodies like sincos and pushes
// the paged image past 0xC000.  -Os also uses opt_level 2, so exclude it too.
static bool TargetAvoidsUnmarkedAutoInline(void) {
  if (compiler->optimize_for_size) {
    return true;
  }
  if (compiler->target_name == NULL) {
    return false;
  }
  return StringEqual(compiler->target_name, "6502") ||
         StringEqual(compiler->target_name, "65c02");
}

// Contract: Read-only except for output flags; true when symbol/linkage/inline keyword
// rules reject inlining. Sets `*force_inline_out` and `*unmarked_small_out` when false
// would not be returned solely due to those checks (always set before returning true).
static bool InliningBlockedByDefinitionAndLinkage(
    FunctionInfo* func, bool* force_inline_out, bool* unmarked_small_out) {
  bool force_inline =
      func->symbol != NULL && func->symbol->flags.always_inline;
  bool unmarked_small = (OptLevel2() || compiler->lto) && !func->is_inline &&
                        !force_inline && !TargetAvoidsUnmarkedAutoInline();
  *force_inline_out = force_inline;
  *unmarked_small_out = unmarked_small;
  if (func->symbol == NULL ||
      (!func->is_inline && !force_inline && !unmarked_small) ||
      !func->symbol->flags.is_defined || func->body == NULL ||
      compiler->current_function == NULL ||
      compiler->current_function->info.function.is_constexpr ||
      func->symbol == compiler->current_function->info.function.symbol ||
      func->unknown_args || func->varargs) {
    return true;
  }
  return false;
}

// Contract: Read-only scan of formals; true when parameter packs or initializer_list
// parameters forbid inlining.
static bool InliningBlockedByCalleeFormals(FunctionInfo* func) {
  for (size_t i = 0; i < func->prototype.length; i++) {
    Symbol* formal = func->prototype.value.p[i];
    if (formal == NULL) {
      continue;
    }
    if (formal->flags.is_parameter_pack) {
      return true;
    }
    if (TypeIsCXXInitializerList(formal->type) ||
        (formal->type != NULL && TypeIsReference(formal->type) &&
         TypeIsCXXInitializerList(formal->type->next))) {
      return true;
    }
  }
  return false;
}

enum { kManyUses = 1 << 20 };

static bool IsIdentifierChar(char c) {
  return isalnum((unsigned char)c) || c == '_' || c == '$';
}

// Counts the references to each identifier in `file`.  An identifier at file
// scope preceded by a name or `*` is taken to be a declaration; any other
// occurrence is a use.  A name in a macro body may expand any number of times.
static void CountFileIdentifierUses(File* file, Map* counts) {
  int depth = 0;
  bool in_comment = false;
  bool in_define = false;
  char previous = 0;
  char word[256];
  for (int lineno = 1;; lineno++) {
    const char* line = SourceFileLineText(file, lineno);
    if (line == NULL) {
      break;
    }
    const char* p = line;
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    bool directive = in_define;
    if (!in_comment && !in_define && *p == '#') {
      directive = true;
      const char* d = p + 1;
      while (*d == ' ' || *d == '\t') {
        d++;
      }
      in_define = strncmp(d, "define", 6) == 0 && !IsIdentifierChar(d[6]);
    }
    for (; *p != '\0'; p++) {
      if (in_comment) {
        if (p[0] == '*' && p[1] == '/') {
          in_comment = false;
          p++;
        }
        continue;
      }
      if (p[0] == '/' && p[1] == '*') {
        in_comment = true;
        p++;
        continue;
      }
      if (p[0] == '/' && p[1] == '/') {
        break;
      }
      if (*p == '"' || *p == '\'') {
        char quote = *p;
        for (p++; *p != '\0' && *p != quote; p++) {
          if (*p == '\\' && p[1] != '\0') {
            p++;
          }
        }
        if (*p == '\0') {
          break;
        }
        continue;
      }
      if (IsIdentifierChar(*p) && !isdigit((unsigned char)*p)) {
        const char* start = p;
        while (IsIdentifierChar(p[1])) {
          p++;
        }
        size_t length = (size_t)(p - start + 1);
        if ((!directive || in_define) && length < sizeof(word)) {
          memcpy(word, start, length);
          word[length] = 0;
          int64_t uses = 0;
          if (in_define) {
            uses = kManyUses;
          } else if (depth > 0 ||
                     !(IsIdentifierChar(previous) || previous == '*')) {
            uses = 1;
          }
          MapKeyType key = {.p = word};
          MapValueType* found = MapSearch(counts, key);
          if (found != NULL) {
            found->w += uses;
          } else {
            MapKeyValue kv = {.key.p = strdup(word), .value.w = uses};
            MapInsert(counts, kv);
          }
        }
        previous = *p;
        continue;
      }
      if (directive) {
        continue;
      }
      if (*p == '{') {
        depth++;
      } else if (*p == '}' && depth > 0) {
        depth--;
      }
      if (*p != ' ' && *p != '\t') {
        previous = *p;
      }
    }
    if (in_define) {
      size_t length = strlen(line);
      in_define = length > 0 && line[length - 1] == '\\';
    }
  }
}

// The number of references to an intra-TU function in the file defining it;
// kManyUses when it cannot be counted or may be interposed.
static int64_t StaticFunctionUseCount(FunctionInfo* func) {
  static Map file_counts;  // File* -> Map* of name -> uses.
  static bool file_counts_ready = false;
  Symbol* symbol = func->symbol;
  if (symbol == NULL || func->body == NULL || func->template_origin != NULL ||
      symbol->flags.is_local) {
    return kManyUses;
  }
  bool is_static = StorageIs(symbol->storage, STO(static));
  if (!is_static) {
    if (CompilerIsCXX() || SymbolHasWeakBinding(symbol)) {
      return kManyUses;
    }
  }
  int fileno = 0, lineno = 0, colno = 0;
  SourceLocationNumbers(func->body->location, &fileno, &lineno, &colno);
  if (lineno == 0 || (size_t)fileno >= SourceFileCount()) {
    return kManyUses;
  }
  File* file = SourceFileAt((size_t)fileno);
  if (file == NULL || file->is_system_header) {
    return kManyUses;
  }
  if (!file_counts_ready) {
    MapInitForPointerKeys(&file_counts);
    file_counts_ready = true;
  }
  MapKeyType file_key = {.p = file};
  Map* counts = MapFind(&file_counts, file_key);
  if (counts == NULL) {
    counts = NewMapForCharPointerKeys();
    CountFileIdentifierUses(file, counts);
    MapKeyValue kv = {.key.p = file, .value.p = counts};
    MapInsert(&file_counts, kv);
  }
  MapKeyType name_key = {.p = symbol->name.value};
  MapValueType* uses = MapSearch(counts, name_key);
  if (!is_static) {
    return uses != NULL && uses->w > 1 ? uses->w : 2;
  }
  return uses != NULL && uses->w > 0 ? uses->w : kManyUses;
}

static bool SumLocalStackBytes(ASTNode* node, void* data, int child_id,
                               VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node->op != AST_OP(vardecl)) {
    return true;
  }
  Symbol* sym = ((VariableDeclarationASTNode*)node)->symbol;
  if (sym == NULL || !sym->flags.is_local ||
      StorageIs(sym->storage, STO(static) | STO(extern) | STO(thread)) ||
      sym->type == NULL) {
    return true;
  }
  if (TypeIsArray(sym->type) || TypeIsStructOrUnion(sym->type) ||
      sym->flags.address_taken) {
    TypeRecordCalculateSize(sym->type);
    if (sym->type->size > 0) {
      *(int64_t*)data += sym->type->size;
    }
  }
  return true;
}

// Contract: Read-only body inspection and size heuristic; false when goto/unresolved/NRVO
// or node count exceeds limits (unless `force_inline` bypasses size only).
// A static callee with few call sites gets a larger budget: most of its body
// is not duplicated.
static bool CalleeBodyEligibleByStructureAndSize(FunctionInfo* func,
                                                 bool force_inline,
                                                 bool unmarked_small,
                                                 int64_t static_uses) {
  const int kMaxInlineNodeCount = OptLevel3() ? 250 : 100;
  const int kMaxUnmarkedInlineNodeCount = 40;
  const int kMaxLeafInlineNodeCount = 90;
  const int kMaxSingleUseInlineNodeCount = 300;
  const int kMaxSingleUseInLoopNodeCount = 1000;
  const int kMaxTwoUseInlineNodeCount = 200;
  const int kMaxFewUseInlineNodeCount = CompilerIsCXX() ? 80 : 120;
  GotoFinder finder = {0, false, false, false, false};
  ASTNodeVisit(func->body, ExamineBody, 0, &finder);
  if (finder.found_goto) {
    return false;
  }
  UnresolvedMemberFinder unresolved = {false};
  ASTNodeVisit(func->body, FindUnresolvedMemberAccess, 0, &unresolved);
  if (unresolved.found_unresolved) {
    return false;
  }
  NRVOFinder nrvo = {false};
  ASTNodeVisit(func->body, FindNRVOLocal, 0, &nrvo);
  if (nrvo.found_nrvo) {
    return false;
  }
  if (force_inline) {
    return true;
  }
  // Do not auto-inline an unmarked callee whose own stack buffers/aggregates
  // exceed 64 bytes: pulling a cold stack buffer (e.g. a 256B or 2KB packet
  // buffer) into a hot caller inflates the caller's stack frame on every
  // invocation.
  if (unmarked_small && !CompilerIsCXX()) {
    int64_t stack_bytes = 0;
    ASTNodeVisit(func->body, SumLocalStackBytes, 0, &stack_bytes);
    if (stack_bytes > 64) {
      return false;
    }
  }
  int max_nodes =
      unmarked_small ? kMaxUnmarkedInlineNodeCount : kMaxInlineNodeCount;
  bool is_static =
      func->symbol != NULL && StorageIs(func->symbol->storage, STO(static));
  if (static_uses == 1) {
    max_nodes = (!CompilerIsCXX() && compiler->loop_analysis_depth > 0)
                    ? kMaxSingleUseInLoopNodeCount
                    : kMaxSingleUseInlineNodeCount;
  } else if (static_uses == 2 && (CompilerIsCXX() || is_static)) {
    int two_use_cap =
        (!CompilerIsCXX() && is_static && !func->has_been_inlined)
            ? kMaxSingleUseInlineNodeCount
            : kMaxTwoUseInlineNodeCount;
    if (max_nodes < two_use_cap) {
      max_nodes = two_use_cap;
    }
  } else if (static_uses <= (CompilerIsCXX() ? 4 : 6) &&
             max_nodes < kMaxFewUseInlineNodeCount) {
    max_nodes = kMaxFewUseInlineNodeCount;
  } else if (!CompilerIsCXX() && is_static && !finder.found_call_or_loop &&
             max_nodes < kMaxLeafInlineNodeCount) {
    max_nodes = kMaxLeafInlineNodeCount;
  }
  int node_count = finder.node_count;
  // Unmarked multi-use auto-inline: if the body already absorbed a large
  // inlined callee, charge the expanded size so we do not re-duplicate it
  // into every caller (TestAndChangeBits+WriteByte).  Single-use callees
  // with huge nested expansions (> 2 * max_nodes) are also charged so a cold
  // gated helper (e.g. EconetAdvance) does not pull hundreds of nodes and
  // spills into a hot caller, while marked `inline` keeps call-sized count.
  if (unmarked_small) {
    GotoFinder expanded = {0, false, false, false, true};
    ASTNodeVisit(func->body, ExamineBody, 0, &expanded);
    if (static_uses > 1) {
      bool first_inline_of_two_use =
          !CompilerIsCXX() && is_static && static_uses == 2 &&
          !func->has_been_inlined && expanded.node_count <= 2500;
      if (!first_inline_of_two_use) {
        int mult = CompilerIsCXX() ? 2 : 3;
        int min_cap = CompilerIsCXX() ? kMaxUnmarkedInlineNodeCount
                                      : kMaxFewUseInlineNodeCount;
        if (expanded.node_count > node_count * mult &&
            expanded.node_count >= min_cap) {
          node_count = expanded.node_count;
        }
      }
    } else if (!CompilerIsCXX() && compiler->loop_analysis_depth == 0 &&
               expanded.node_count > max_nodes * 2) {
      node_count = expanded.node_count;
    }
  }
  return node_count < max_nodes;
}

// We can only inline a function if:
// 1. It is defined and has a body
// 2. It is not the current function.
// 3. It's not a varargs function or has unknown args.
// 4. It has no goto statements.
// 5. The number of AST nodes is reasonably small.
// 6. It has no unresolved member accesses or unlowered initializers. Template
//    bodies can retain either until their concrete instantiation is analyzed;
//    cloning such a body would leave nodes that code generation cannot handle.
// 7. It has no named-return-value object. NRVO binds that local directly to the
//    callee's hidden aggregate-result slot, which does not exist after inlining.
//
// Constructors and destructors may be inlined.  A constructor call that
// constructs a temporary is retargeted onto the enclosing object during
// codegen via current_struct_address.  Inlined destructor statements keep
// kASTInlinedDestructor so exception cleanup can still pair them with the
// object they destroy.
//
// Why the goto prohibition.  Well, the GotoStatementASTNode contains
// a resolved reference to its label.  We clone the body to
// inline it, so this reference is no longer valid after the
// copy.  It's really hard to find the new resolved label without
// traversing the whole function looking for the label.  Goto statements
// are pretty rare anyway so this isn't a big deal really.
//
// NOTE: a tail-recursive inline function will not be inlined because
// the tail recursion is converted into a goto statement.
// Contract: Read-only eligibility predicate; defers inlining for template-dependent bodies.
bool FunctionCanBeInlined(FunctionInfo* func) {
  if (InliningBlockedByCalleeOrCompilerFlags(func)) {
    return false;
  }
  if (InliningBlockedByCallerTemplateParameters() ||
      InliningBlockedByCallerSharingTemplateBody()) {
    return false;
  }
  // Member-function inlining stays limited to coroutine_handle::{done,resume,
  // destroy}.  A cloned member access is already an address, and argument
  // lowering takes that address again (path::compare, map node lookup).
  // Inlining the rest of a class also duplicates bodies into every caller.
  if (func->cxx_member_owner != NULL &&
      !IsStdCoroutineHandleControlMethod(func)) {
    return false;
  }
  if (!EnsureInlinedCalleeBodyIsAnalyzed(func)) {
    return false;
  }
  if (func->cxx_member_owner != NULL && MemberBodyCallsMemberFunction(func)) {
    return false;
  }
  // Analyzing the body can mark it noinline (`__builtin_alloca`).
  if (func->symbol != NULL && func->symbol->flags.noinline) {
    return false;
  }
  if (InliningBlockedByCalleeContractRules(func)) {
    return false;
  }
  if (InliningBlockedByLazyTemplateBodySharing(func)) {
    return false;
  }
  if (InliningBlockedByVirtualBaseMemberOwner(func)) {
    return false;
  }
  bool force_inline = false;
  bool unmarked_small = false;
  if (InliningBlockedByDefinitionAndLinkage(func, &force_inline,
                                            &unmarked_small)) {
    return false;
  }
  if (InliningBlockedByCalleeFormals(func)) {
    return false;
  }
  if (InliningBlockedByUnsafeBody(func)) {
    return false;
  }
  if (InliningBlockedByNoexceptBoundary(func)) {
    return false;
  }
  // Unmarked inlines have no source-level bound.  A large caller (the
  // coroutine suite's main) that absorbs every 40-node helper spends tens of
  // seconds in the backend.  Marked `inline` functions are unaffected.
  int64_t static_uses = StaticFunctionUseCount(func);
  if (unmarked_small && static_uses != 1 &&
      compiler->current_function->info.function.body != NULL) {
    int already = 0;
    ASTNodeVisit(compiler->current_function->info.function.body,
                 CountInlineCalls, 0, &already);
    const int kMaxUnmarkedInlinesPerCaller = 16;
    if (already >= kMaxUnmarkedInlinesPerCaller) {
      return false;
    }
  }
  return CalleeBodyEligibleByStructureAndSize(func, force_inline,
                                              unmarked_small, static_uses);
}

typedef struct {
  FunctionInfo* func;
  int nodes;
  bool bad;
  bool has_deref_or_member;
} GuardCondCheck;

static bool CheckGuardConditionVisitor(ASTNode* node, void* data, int child_id,
                                       VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  GuardCondCheck* chk = data;
  if (chk->bad) {
    return false;
  }
  if (++chk->nodes > 24 || (node->type != NULL && TypeIsVolatile(node->type))) {
    chk->bad = true;
    return false;
  }
  switch (node->op) {
    case AST_OP(number):
    case AST_OP(charconst):
    case AST_OP(charwide):
    case AST_OP(structmember):
      return !chk->bad;
    case AST_OP(identifier): {
      Symbol* sym = ((IdentifierASTNode*)node)->symbol;
      if (sym == NULL || sym->type == NULL || TypeIsVolatile(sym->type)) {
        chk->bad = true;
        return false;
      }
      bool is_formal = false;
      for (size_t i = 0; i < chk->func->prototype.length; i++) {
        if (chk->func->prototype.value.p[i] == sym) {
          is_formal = true;
          break;
        }
      }
      if (!is_formal) {
        chk->bad = true;
      }
      return !chk->bad;
    }
    case AST_OP(arrow):
    case AST_OP(dot):
    case AST_OP(contents):
    case AST_OP(subscript):
      chk->has_deref_or_member = true;
      return !chk->bad;
    case AST_OP(not):
    case AST_OP(onescomp):
    case AST_OP(uminus):
    case AST_OP(uplus):
    case AST_OP(ptr_scale):
    case AST_OP(c2i):
    case AST_OP(c2s):
    case AST_OP(c2l):
    case AST_OP(c2ll):
    case AST_OP(c2b):
    case AST_OP(s2i):
    case AST_OP(s2c):
    case AST_OP(s2l):
    case AST_OP(s2ll):
    case AST_OP(s2b):
    case AST_OP(i2c):
    case AST_OP(i2s):
    case AST_OP(i2l):
    case AST_OP(i2ll):
    case AST_OP(i2b):
    case AST_OP(l2c):
    case AST_OP(l2s):
    case AST_OP(l2i):
    case AST_OP(l2ll):
    case AST_OP(l2b):
    case AST_OP(ll2c):
    case AST_OP(ll2s):
    case AST_OP(ll2i):
    case AST_OP(ll2l):
    case AST_OP(ll2b):
    case AST_OP(b2c):
    case AST_OP(b2s):
    case AST_OP(b2i):
    case AST_OP(b2l):
    case AST_OP(b2ll):
      return !chk->bad;
    case AST_OP(cast): {
      CastASTNode* cn = (CastASTNode*)node;
      if (cn->kind == kCastDynamic || cn->kind == kCastBit ||
          TypeIsReference(cn->cast_type)) {
        chk->bad = true;
      }
      return !chk->bad;
    }
    case AST_OP(and):
    case AST_OP(bitor):
    case AST_OP(exor):
    case AST_OP(logand):
    case AST_OP(logor):
    case AST_OP(equal):
    case AST_OP(noteq):
    case AST_OP(less):
    case AST_OP(lesseq):
    case AST_OP(greater):
    case AST_OP(greatereq):
    case AST_OP(plus):
    case AST_OP(minus):
    case AST_OP(mult):
    case AST_OP(lshift):
    case AST_OP(rshiftl):
    case AST_OP(rshifta):
      return !chk->bad;
    default:
      chk->bad = true;
      return false;
  }
  return !chk->bad;
}

static bool StatementIsVoidBareReturn(ASTNode* stmt) {
  if (stmt == NULL) {
    return false;
  }
  if (stmt->op == AST_OP(return)) {
    return ((CombinedStatementASTNode*)stmt)->cond == NULL;
  }
  if (stmt->op == AST_OP(compound)) {
    CompoundStatementASTNode* comp = (CompoundStatementASTNode*)stmt;
    if (comp->statements != NULL && comp->statements->length == 1) {
      ASTNode* inner = comp->statements->value.p[0];
      return inner != NULL && inner->op == AST_OP(return) &&
             ((CombinedStatementASTNode*)inner)->cond == NULL;
    }
  }
  return false;
}

static bool IsTrivialUninitVarDecl(ASTNode* decl) {
  if (decl == NULL || decl->op != AST_OP(vardecl)) {
    return false;
  }
  VariableDeclarationASTNode* vd = (VariableDeclarationASTNode*)decl;
  if (vd->initializer != NULL || vd->symbol == NULL ||
      vd->symbol->type == NULL || !vd->symbol->flags.is_local ||
      StorageIs(vd->symbol->storage, STO(static)) ||
      TypeIsVLA(vd->symbol->type) || TypeIsStructOrUnion(vd->symbol->type)) {
    return false;
  }
  return true;
}

// Partially inlines leading `if (cond) return;` fast-path guards of a void
// callee that is too large (or has too much local stack) to inline in full,
// leaving the cold remainder as an out-of-line call in the `else` arm.
ASTNode* MaybePartialInlineLeadingGuards(FunctionInfo* info,
                                         VectorASTNode* call) {
  if (!OptLevel2() || CompilerIsCXX() || info == NULL || call == NULL ||
      !TypeIsVoid(call->base.type) || info->cxx_member_owner != NULL ||
      info->is_constructor || info->is_destructor ||
      call->caller_contract_function != NULL) {
    return NULL;
  }
  if (InliningBlockedByCalleeOrCompilerFlags(info) ||
      InliningBlockedByCallerTemplateParameters() ||
      InliningBlockedByCallerSharingTemplateBody() ||
      !EnsureInlinedCalleeBodyIsAnalyzed(info)) {
    return NULL;
  }
  if (info->symbol == NULL || info->symbol->flags.noinline ||
      InliningBlockedByCalleeContractRules(info) ||
      InliningBlockedByLazyTemplateBodySharing(info) ||
      InliningBlockedByVirtualBaseMemberOwner(info)) {
    return NULL;
  }
  bool force_inline = false;
  bool unmarked_small = false;
  if (InliningBlockedByDefinitionAndLinkage(info, &force_inline,
                                            &unmarked_small) ||
      InliningBlockedByCalleeFormals(info) ||
      InliningBlockedByUnsafeBody(info) ||
      InliningBlockedByNoexceptBoundary(info)) {
    return NULL;
  }
  if (call->children == NULL ||
      call->children->length != info->prototype.length) {
    return NULL;
  }
  for (size_t i = 0; i < info->prototype.length; i++) {
    Symbol* formal = info->prototype.value.p[i];
    if (formal == NULL || formal->type == NULL ||
        TypeIsStructOrUnion(formal->type) || TypeIsArray(formal->type) ||
        TypeIsReference(formal->type) || TypeIsComplex(formal->type) ||
        TypeIsInt128(formal->type) || TypeIsVector(formal->type)) {
      return NULL;
    }
  }
  if (info->body == NULL || info->body->op != AST_OP(compound)) {
    return NULL;
  }
  UnresolvedMemberFinder unresolved = {false};
  ASTNodeVisit(info->body, FindUnresolvedMemberAccess, 0, &unresolved);
  if (unresolved.found_unresolved) {
    return NULL;
  }
  if (compiler->current_function != NULL &&
      compiler->current_function->info.function.body != NULL) {
    int already = 0;
    ASTNodeVisit(compiler->current_function->info.function.body,
                 CountInlineCalls, 0, &already);
    if (already >= 16) {
      return NULL;
    }
  }

  CompoundStatementASTNode* body = (CompoundStatementASTNode*)info->body;
  IfStatementASTNode* guards[2] = {NULL, NULL};
  int num_guards = 0;
  bool any_deref_or_member = false;
  if (body->statements == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < body->statements->length; i++) {
    ASTNode* stmt = body->statements->value.p[i];
    if (stmt == NULL) {
      continue;
    }
    if (num_guards == 0) {
      if (IsTrivialUninitVarDecl(stmt)) {
        continue;
      }
      if (stmt->op == AST_OP(decl_list)) {
        DeclarationListASTNode* dl = (DeclarationListASTNode*)stmt;
        bool all_trivial = dl->declarations != NULL;
        for (size_t d = 0; all_trivial && d < dl->declarations->length; d++) {
          if (!IsTrivialUninitVarDecl(dl->declarations->value.p[d])) {
            all_trivial = false;
          }
        }
        if (all_trivial) {
          continue;
        }
      }
    }
    if (stmt->op != AST_OP(if) || num_guards >= 2) {
      break;
    }
    IfStatementASTNode* ifs = (IfStatementASTNode*)stmt;
    if (ifs->is_constexpr || ifs->is_consteval || ifs->else_part != NULL ||
        ifs->cond == NULL || !StatementIsVoidBareReturn(ifs->if_part)) {
      break;
    }
    GuardCondCheck chk = {info, 0, false, false};
    ASTNodeVisit(ifs->cond, CheckGuardConditionVisitor, 0, &chk);
    if (chk.bad || chk.nodes == 0) {
      break;
    }
    any_deref_or_member |= chk.has_deref_or_member;
    guards[num_guards++] = ifs;
  }
  if (num_guards == 0 || !any_deref_or_member) {
    return NULL;
  }

  ASTNode* outer_parent = call->base.parent;
  int outer_child_id = call->base.child_id;
  if (outer_parent != NULL) {
    ASTNodeReplaceChild(outer_parent, outer_child_id, NULL, false);
    call->base.parent = NULL;
  }

  SourceLocation location = call->base.location;
  Inliner inliner = {0};
  MapInitForPointerKeys(&inliner.argument_map);
  Vector* statements = NewVector();
  CopyArguments(info, call, &inliner, statements,
                /*reuse_parameter_objects=*/false);

  for (size_t i = 0; i < info->prototype.length; i++) {
    Symbol* formal = info->prototype.value.p[i];
    Symbol* local = InlineMappedSymbol(&inliner, formal);
    ASTNode* actual = AnalyzeExpression(NewIdentifierASTNode(local, location));
    VectorSet(call->children, i, actual);
    actual->parent = &call->base;
    actual->child_id = (int)i;
  }

  ASTNode* nested = NewExpressionStatementASTNode((ASTNode*)call, location);
  nested->flags |= kASTAnalyzed;

  TypeRecord* saved_function = compiler->current_function;
  Struct* saved_access_context = compiler->current_class_access_context;
  compiler->current_function = info->symbol->type;
  compiler->current_class_access_context =
      info->symbol->type->info.function.cxx_member_owner;
  TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
  for (int g = num_guards - 1; g >= 0; g--) {
    ASTNode* cloned_cond = ASTNodeClone(
        guards[g]->cond, InlineFunctionBodyStatement, &inliner, NULL);
    ASTNode* inv_cond =
        NewUnaryASTNode(AST_OP(not), bool_type, location, cloned_cond);
    inv_cond->flags |= kASTAnalyzed;
    ASTNode* guard_if =
        NewIfStatementASTNode(inv_cond, nested, NULL, false, location);
    guard_if->flags |= kASTAnalyzed;
    nested = guard_if;
  }
  compiler->current_function = saved_function;
  compiler->current_class_access_context = saved_access_context;

  VectorAppend(statements, nested);
  ASTNode* compound = NewCompoundStatementASTNode(statements, location);
  for (size_t i = 0; i < statements->length; i++) {
    ASTNode* st = statements->value.p[i];
    st->parent = compound;
    st->child_id = (int)i;
  }
  MapDestruct(&inliner.argument_map);

  ASTNode* lowered =
      NewInlineCallASTNode(call->base.type, location, compound, NULL);
  lowered->value_category = call->base.value_category;
  if (outer_parent != NULL) {
    ASTNodeReplaceChild(outer_parent, outer_child_id, lowered, false);
  }
  return lowered;
}
