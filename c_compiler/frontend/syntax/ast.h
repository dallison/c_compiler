//
//  ast.h
//  c_compiler
//
//  Created by David Allison on 10/28/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

// Abstract Syntax Tree (AST) declarations.

#ifndef ast_h
#define ast_h

#include <stdint.h>

#include "symbol.h"
#include "tokens.h"
#include "type.h"

#define AST_OP(op) kASTOpcode_##op
typedef enum {
  AST_OP(bad),
  AST_OP(number),
  AST_OP(identifier),
  AST_OP(string),
  AST_OP(string_wide),
  AST_OP(charconst),
  AST_OP(fnumber),
  AST_OP(postinc),
  AST_OP(postdec),
  AST_OP(uminus),
  AST_OP(uplus),
  AST_OP(contents),
  AST_OP(address),
  AST_OP(rshiftl),
  AST_OP(rshifta),
  AST_OP(rshifteql),
  AST_OP(rshifteqa),
  AST_OP(and),
  AST_OP(andeq),
  AST_OP(arrow),
  AST_OP(assign),
  AST_OP(not),
  AST_OP(bitor),
  AST_OP(break),
  AST_OP(exor),
  AST_OP(exoreq),
  AST_OP(case),
  AST_OP(charwide),
  AST_OP(colon),
  AST_OP(comma),
  AST_OP(complex),
  AST_OP(continue),
  AST_OP(do),
  AST_OP(dot),
  AST_OP(dotstar),
  AST_OP(arrowstar),
  AST_OP(equal),
  AST_OP(for),
  // C++26 P1306 expansion statement: `template for (item : init) stmt`.
  AST_OP(expansion_for),
  AST_OP(goto),
  AST_OP(label_address),
  AST_OP(greater),
  AST_OP(greatereq),
  AST_OP(if),
  AST_OP(imaginary),
  AST_OP(compound),
  AST_OP(try),
  AST_OP(catch),
  AST_OP(less),
  AST_OP(lesseq),
  AST_OP(spaceship),
  AST_OP(logand),
  AST_OP(logor),
  AST_OP(call),
  AST_OP(inline_call),
  AST_OP(lshift),
  AST_OP(lshifteq),
  AST_OP(subscript),
  AST_OP(minus),
  AST_OP(minuseq),
  AST_OP(predec),
  AST_OP(noteq),
  AST_OP(oreq),
  AST_OP(mod),
  AST_OP(percenteq),
  AST_OP(plus),
  AST_OP(pluseq),
  AST_OP(preinc),
  AST_OP(question),
  AST_OP(return),
  AST_OP(co_return),
  AST_OP(throw),
  AST_OP(co_await),
  AST_OP(co_yield),
  AST_OP(rshift),
  AST_OP(rshifteq),
  AST_OP(sizeof),
  AST_OP(alignof),
  AST_OP(typeid),
  AST_OP(reflect),
  AST_OP(reflection_constant),
  AST_OP(token_sequence_literal),
  AST_OP(token_sequence_id_args),
  AST_OP(splice),
  AST_OP(splice_qualified),
  AST_OP(consteval_block),
  AST_OP(div),
  AST_OP(diveq),
  AST_OP(mult),
  AST_OP(multeq),
  AST_OP(switch),
  AST_OP(onescomp),
  AST_OP(while),
  AST_OP(structmember),
  AST_OP(member_ptr),
  
  AST_OP(asm),
  AST_OP(attribute),
  
  // stdarg builtins.
  AST_OP(builtin_va_start),
  AST_OP(builtin_va_arg),
  AST_OP(builtin_va_end),
  AST_OP(builtin_va_copy),
  AST_OP(builtin_atomic_load),
  AST_OP(builtin_atomic_store),
  AST_OP(builtin_atomic_fetch_add),
  AST_OP(builtin_atomic_fetch_sub),
  AST_OP(builtin_atomic_fetch_and),
  AST_OP(builtin_atomic_fetch_or),
  AST_OP(builtin_atomic_fetch_xor),
  AST_OP(builtin_atomic_add_fetch),
  AST_OP(builtin_atomic_sub_fetch),
  AST_OP(builtin_atomic_exchange),
  AST_OP(builtin_atomic_compare_exchange_bool),
  AST_OP(builtin_atomic_compare_exchange_val),
  AST_OP(builtin_atomic_compare_exchange_n),
  AST_OP(builtin_atomic_fence),
  AST_OP(builtin_source_file),
  AST_OP(builtin_source_line),
  AST_OP(builtin_source_column),
  AST_OP(builtin_source_function),
  AST_OP(builtin_source_pretty_function),
  AST_OP(builtin_type_trait),
  AST_OP(noexcept_expr),
  AST_OP(builtin_clz),
  AST_OP(builtin_ctz),
  AST_OP(builtin_popcount),
  AST_OP(builtin_rotl),
  AST_OP(builtin_rotr),
  AST_OP(builtin_bswap),
  AST_OP(builtin_expect),
  AST_OP(builtin_prefetch),
  AST_OP(builtin_start_lifetime),
  AST_OP(builtin_observable_checkpoint),
  AST_OP(builtin_trap),
  AST_OP(builtin_unreachable),
  AST_OP(builtin_constant_p),
  AST_OP(builtin_is_constant_evaluated),
  AST_OP(builtin_alloca),
  AST_OP(builtin_frame_address),
  AST_OP(builtin_return_address),
  AST_OP(builtin_types_compatible_p),

  AST_OP(cast),   // Cast AST node token.
  AST_OP(label),  // Label AST node.
  AST_OP(vardecl),  // Variable declaration.
  AST_OP(structured_binding),  // C++ structured binding declaration.
  AST_OP(decl_list),  // Declaration list
  AST_OP(macro),      // Macro in processor mode expressions.
  AST_OP(expr),       // Expression statement.
  AST_OP(init),       // Initialization.
  AST_OP(expr_init),
  AST_OP(braced_init),
  AST_OP(designated_init),
  AST_OP(ptr_scale),
  AST_OP(compound_literal),
  AST_OP(stmt_expr),  // GCC statement expression ({ ... }).
  AST_OP(requires_expr),  // C++20 requires-expression.
  AST_OP(static_assert),  // C++11 static_assert declaration.
  AST_OP(contract_assert),  // C++26 contract assertion statement.

  // Type conversions.
  // Integer to...
  AST_OP(i2s),
  AST_OP(i2c),
  AST_OP(i2l),
  AST_OP(i2ll),
  AST_OP(i2f),
  AST_OP(i2d),
  AST_OP(i2ld),
  AST_OP(i2b),
  
  // Character to...
  AST_OP(c2i),
  AST_OP(c2s),
  AST_OP(c2l),
  AST_OP(c2ll),
  AST_OP(c2f),
  AST_OP(c2d),
  AST_OP(c2ld),
  AST_OP(c2b),
  
  // Short to...
  AST_OP(s2i),
  AST_OP(s2c),
  AST_OP(s2l),
  AST_OP(s2ll),
  AST_OP(s2f),
  AST_OP(s2d),
  AST_OP(s2ld),
  AST_OP(s2b),
  
  // Long to...
  AST_OP(l2i),
  AST_OP(l2c),
  AST_OP(l2s),
  AST_OP(l2ll),
  AST_OP(l2f),
  AST_OP(l2d),
  AST_OP(l2ld),
  AST_OP(l2b),
  
  // Long long to...
  AST_OP(ll2i),
  AST_OP(ll2c),
  AST_OP(ll2s),
  AST_OP(ll2l),
  AST_OP(ll2f),
  AST_OP(ll2d),
  AST_OP(ll2ld),
  AST_OP(ll2b),
  
  // Float to...
  AST_OP(f2i),
  AST_OP(f2c),
  AST_OP(f2s),
  AST_OP(f2l),
  AST_OP(f2ll),
  AST_OP(f2d),
  AST_OP(f2ld),
  AST_OP(f2b),
  
  // Double to...
  AST_OP(d2i),
  AST_OP(d2c),
  AST_OP(d2s),
  AST_OP(d2l),
  AST_OP(d2ll),
  AST_OP(d2f),
  AST_OP(d2ld),
  AST_OP(d2b),
  
  // Long double to...
  AST_OP(ld2i),
  AST_OP(ld2c),
  AST_OP(ld2s),
  AST_OP(ld2l),
  AST_OP(ld2ll),
  AST_OP(ld2f),
  AST_OP(ld2d),
  AST_OP(ld2b),
  
  // Bool to...
  AST_OP(b2i),
  AST_OP(b2c),
  AST_OP(b2s),
  AST_OP(b2l),
  AST_OP(b2ll),
  AST_OP(b2f),
  AST_OP(b2d),
  AST_OP(b2ld),

  // The begin-expr / end-expr of a range-based for whose range type was
  // dependent when the loop was parsed.  Resolved to the array, member-begin or
  // ADL form once the concrete range type is known.  See
  // SyntaxResolveRangeForIterator.
  AST_OP(range_begin),
  AST_OP(range_end),
  // C++26 pack-indexing expression: `pack...[constant-expression]`.
  // Stored as a BinaryASTNode (left = pack id, right = index).
  AST_OP(pack_index),
} ASTOpcode;

const char* ASTOpcodeName(ASTOpcode op);

struct ASTNode;

typedef void (*ASTNodeDeleter)(struct ASTNode* node);
typedef void (*ASTNodePrinter)(struct ASTNode* node, int indents, FILE* fp);
typedef void (*ASTNodeChildReplacer)(struct ASTNode* parent, int child_id,
                                     struct ASTNode* child,
                                     bool delete_old_child);
typedef struct ASTNode* (*ASTNodeCloner)(
    const struct ASTNode* node, struct ASTNode* (*func)(struct ASTNode*, void*),
    void* data);

// Mode passed to an AST visitor callback.  The callback runs once before a
// node's children, including when there are none.  When the node has children
// and the callback returns true, it runs again after the children.
typedef enum {
  kVisitPreChildren,   // Called before any children (also if no children)
  kVisitPostChildren,  // Called after children.
} VisitorMode;

// Return true to keep walking.  Return false to stop: a false pre-order
// result skips that node's children and its post-order call, and every node
// the walk has not reached yet is skipped.
typedef bool (*ASTNodeVisitFunc)(struct ASTNode* node, void* data, int child_id,
                                 VisitorMode mode);

typedef bool (*ASTNodeVisitor)(struct ASTNode* node, ASTNodeVisitFunc func,
                               int child_id, void* data);
typedef bool (*ASTNodeUsesValueChecker)(struct ASTNode* node, struct ASTNode* value);

typedef enum {
  kASTTransformContinue,
  kASTTransformSkipChildren,
} ASTNodeTransformAction;

typedef struct ASTNode* (*ASTNodeTransformer)(
    struct ASTNode* node, void* data, ASTNodeTransformAction* action);
typedef void (*ASTNodeTransformVisitor)(struct ASTNode* node,
                                        ASTNodeTransformer func,
                                        void* data);
typedef bool (*ASTNodeUpwardVisitor)(struct ASTNode* node, void* data);

// This is a table of pointers to functions that are provided at runtime
// to implement late-bound functions (a.k.a virtual functions) for an
// AST node.
typedef struct {
  ASTNodeDeleter deleter;  // Function to delete the node.
  ASTNodePrinter printer;  // Function to print the node.
  ASTNodeChildReplacer replacer;
  ASTNodeCloner cloner;
  ASTNodeVisitor visitor;
  ASTNodeUsesValueChecker uses_value;
  ASTNodeTransformVisitor transformer;
} ASTNodeVirtuals;

// Abstract Syntax Tree (AST) node.
// This is an object-oriented struct that meant to be embedded as a
// base in other structs that extend the type.  In C++ this would
// be a base class.  It contains the common members for an AST node
// and a pointer to a table of function pointers.  This function pointers
// are the equivalent of a C++ virtual function in that it is set at runtime
// base on the type of the node being created.
//
// Each AST node has an identifiying field called 'op'.

typedef enum {
  kValueCategoryPrvalue,
  kValueCategoryLvalue,
  kValueCategoryXvalue,
} ASTValueCategory;

// Module-serialization field numbers (see c_compiler/serialize/ast_serialize.c):
// base ASTNode fields occupy the reserved range 1..15 (field 2 is a synthetic
// ASTNodeShape discriminator with no struct member); subtype fields start at 16.
typedef struct ASTNode {
  ASTOpcode op;             // Opcode.                          // @wire 1
  int id;                   // Node id (for debugging).         // @wire 3
  uint64_t flags;           // Flags                            // @wire 4
  TypeRecord* type;         // Node type (set by semantics)     // @wire 5
  ASTValueCategory value_category;  // C++ value category.      // @wire 6
  struct ASTNode* parent;   // Parent node (if any).            // @wire 7
  int child_id;             // Which child am I in the parent?  // @wire 8
  SourceLocation location;  // Location in input.               // @wire 9
  ASTNodeVirtuals*
      virtuals;  // Virtual table (statically allocated, do not free). @wire -
} ASTNode;

struct ConstraintExpr;

// Flags for ASTNode.
#define kASTNeedAddress (1 << 0)     // Need address, not value.
#define kASTStaticInit (1 << 1)      // Static variable init.
#define kASTStatementStart (1 << 2)  // Start of a statement.
#define kASTAnalyzed (1 << 3)        // ASTNode has been analyzed.
#define kASTIsDeclaration (1 << 4)   // This is a declaration.
#define kASTRvoCall (1 << 5)         // Return Value Optimization call.
#define kASTNrvoMarker (1 << 6)      // Named Return Value Optimization symbol.
#define kASTDestructed (1 << 7)      // Node has been destructed (see ASTNodeDelete).
#define kASTLabelUsed (1 << 8)       // Named label has a resolved goto.
#define kASTCoroutineLoweredReturn (1 << 9)  // Return generated by coroutine lowering.
#define kASTCoroutineFrameStore (1 << 10)  // Starter-only coroutine frame store.
#define kASTQualifiedName (1 << 11)  // Identifier was written with :: qualification.
#define kASTCompilerGeneratedGoto (1 << 12)  // Goto synthesized by lowering.
#define kASTBuiltinAddress kASTCompilerGeneratedGoto  // On address nodes: implicit builtin &, not a user-written & that may call operator&.
#define kASTPackExpansion (1 << 13)  // Expression is followed by `...`.
#define kASTFoldExpression (1 << 14)  // C++ fold expression placeholder.
#define kASTFoldPackOnLeft (1 << 15)  // Fold pack operand is the left child.
#define kASTDefaultArgument (1 << 16)  // Expression cloned from a default arg.
#define kASTDependentDelete (1 << 17)  // Delete expression parsed before type substitution.
#define kASTDependentArrayDelete (1 << 18)  // Dependent delete[] expression.
#define kASTUnresolvedImplicitMember kASTDependentArrayDelete  // On arrow nodes: `this->name` invented for an unqualified name that was not a member when parsed.
#define kASTDependentFunctorCall (1 << 19)  // Dependent object call expression.
#define kASTDependentNewInitializer (1 << 20)  // new T(expr) parsed before T substitution.
#define kASTOverloadDiagnosed (1 << 21)  // Overload-failure diagnostics already emitted for this call.
#define kASTDependentQualifiedName (1 << 22)  // Qualified value name through a dependent (template-parameter) scope.
#define kASTDependentNewValueInit (1 << 23)  // new T() value-init parsed before T substitution.
#define kASTReversedComparison (1 << 24)  // C++20 reversed comparison candidate; do not reverse again.
#define kASTLambdaExpression (1 << 25)  // Compound literal that represents a C++ lambda expression (prvalue).
#define kASTCXXMemberInitializer (1 << 26)  // Synthetic assignment that lowers a ctor mem-initializer.
#define kASTDeferredDependentAssign (1 << 27)  // Assignment whose operand conversion was deferred because an operand was still type-dependent (re-analyzed at final instantiation).
#define kASTDependentCast (1 << 28)  // Cast target depended on template substitution.
#define kASTDependentNewAllocation (1 << 29)  // operator new size must be recomputed after type substitution.
#define kASTScopeExitCleanup (1 << 30)  // Jump statement already had scope-exit destructors inserted.
#define kASTEHCleanupOnly (1ULL << 31)  // Synthetic destructor statement emitted only in an exception cleanup pad (e.g. a constructor's already-constructed subobjects); never run on the normal path.
#define kASTForcedTypeAdjustment (1ULL << 32)  // Compiler-synthesized pointer adjustment carrying a forced (already-analyzed) type that must survive template-instantiation re-analysis; re-analysis of `this + byteoffset` would otherwise recompute the type as the receiver's own (element-scaled) pointer type and bind subobject members (e.g. __vbptr) to the wrong offset.
#define kASTCXXBracedTemporary (1ULL << 33)  // C++ braced-init-list temporary, including a dependent construction call that must preserve its outer braces.
#define kASTFallthroughDestructor (1ULL << 34)  // Normal-path local destructor; rebuilt after template instantiation and semantic analysis.
#define kASTParenthesized (1ULL << 35)  // Expression was explicitly parenthesized; significant for decltype(auto) deduction.
#define kASTRangeForInitializer (1ULL << 36)  // Synthetic range-for compound with a hidden range initializer.
#define kASTFunctionParameterTemporary (1ULL << 37)  // Materialization of a by-value function parameter object.
#define kASTTemporaryCleanupCall (1ULL << 38)  // Compiler-generated end-of-lifetime destructor call.
#define kASTReferencesParameterPack (1ULL << 39)  // Parsed expression names a pack, even if semantic analysis consumes its template arguments.
#define kASTCXXFunctionalConstruction (1ULL << 40)  // Identifier was parsed as a class type followed by a functional-construction argument list.
#define kASTDeferredRangeContents (1ULL << 41)  // `*begin` in a dependent range-for before iterator auto deduction.
#define kASTADLOnlyCall kASTDeferredRangeContents  // On range-for begin/end calls: [stmt.ranged] lookup stays ADL-only after the callee is bound.
#define kASTDeletedFunctionDiagnosed (1ULL << 42)  // Deleted-use diagnostic already emitted for this expression.
#define kASTNameIndependentLookupAmbiguous (1ULL << 43)  // Lookup saw multiple C++26 name-independent declarations.
#define kASTExpansionLoopBreak (1ULL << 44)  // break targeting an enclosing expansion statement.
#define kASTExpansionLoopContinue (1ULL << 45)  // continue targeting an enclosing expansion statement.
#define kASTExpansionInitializer (1ULL << 46)  // Materialized expansion compound carrying a hidden initializer.
#define kASTExpansionJumpsMarked (1ULL << 47)  // break/continue in body already marked for this expansion.
#define kASTCalleeExpression kASTExpansionJumpsMarked  // On expression nodes: direct callee of a call expression.
#define kASTConstexprExceptionDiagnosed (1ULL << 48)  // An uncaught constexpr exception diagnostic was emitted for this throw.
#define kASTCXXNewExpression (1ULL << 49)  // Cast directly lowering a C++ new-expression.
#define kASTCXXPlacementNew (1ULL << 50)  // New-expression selected the standard non-allocating placement form.
#define kASTCXXArrayNew (1ULL << 51)  // New-expression allocated an array type.
#define kASTConstexprPlacementDiagnosed (1ULL << 52)  // Constexpr placement/provenance diagnostic already emitted.
#define kASTSourceEmptyCompound (1ULL << 53)  // Source spelling was exactly an empty compound-statement.
#define kASTFoldedConstant kASTSourceEmptyCompound  // On number nodes: folded from a non-literal expression (not a C++11 null pointer constant).
#define kASTTrivialInfiniteLoop (1ULL << 54)  // P2809 trivial infinite loop; runtime iterations yield.
#define kASTValueInitConstructorCall kASTTrivialInfiniteLoop  // On constructor calls: value-initialization zero-fills the object, wherever it is constructed, before the constructor runs.
#define kASTRequiresASTConstexpr (1ULL << 55)  // Result contains evaluator-only semantic state (for example a materialized reflection query).
#define kASTConstexprLifetimeInitializer (1ULL << 56)  // Synthesized sparse initializer preserves inactive constexpr subobjects.
#define kASTUnparenthesizedDecltypeEntity (1ULL << 57)  // Deferred decltype operand uses the declared type, not its value category.
#define kASTDependentConstCastTarget kASTUnparenthesizedDecltypeEntity  // On const_cast nodes, target must be rebuilt after enclosing-template substitution.
#define kASTSourceDesignatedInitializer (1ULL << 58)  // Designated-initializer-clause written in source, not synthesized by lowering.
#define kASTVirtualCallerContract (1ULL << 59)  // P3097 caller check with a runtime dedup guard.
#define kASTInlinedConstructor (1ULL << 60)  // inline_call that replaced a constructor call.
#define kASTInlinedDestructor (1ULL << 61)  // inline_call that replaced a destructor call.
#define kASTValueInitMemzero (1ULL << 62)  // Empty braced init that only zero-fills placement storage; do not reanalyze.
#define kASTConditionalTemporaryCleanup (1ULL << 63)  // kASTTemporaryCleanupCall whose temporary is constructed only on some paths (a ?: arm, the right of && or ||); run it only if the construction ran.

// Initialize an AST node.
void ASTNodeInit(ASTNode* node, ASTOpcode op, TypeRecord* type,
                 SourceLocation location, ASTNodeVirtuals* virtuals);

// AST nodes are allocated from a bump allocator (see ast.c).  ASTArenaAlloc
// returns zeroed, 16-byte aligned memory.  ASTArenaRelease frees every block at
// once and must only be called after all nodes have been destructed (via
// ASTNodeDelete) so their owned (non-arena) resources are released first.
void* ASTArenaAlloc(size_t size);
// Bytes retained by the bump allocator, and the number of nodes handed out.
// Used by DAVECC_PROFILE.
size_t ASTArenaBytes(void);
size_t ASTArenaNodeCount(void);
void ASTArenaRelease(void);

// Creates a new AST node.  The deleter for this will be ASTNodeBaseDelete
// which simply frees the memory passed.
ASTNode* NewASTNode(ASTOpcode op, TypeRecord* type, SourceLocation location);

// The concrete struct "shape" of an AST node.  Determined by its virtual table
// (not solely by its opcode, since e.g. a folded sizeof shares the constant
// vtable).  Used by the module serializer to (de)allocate the correct concrete
// node type; see ASTNodeGetShape / ASTNodeAllocForShape.
typedef enum {
  kASTShapeBase,
  kASTShapeUnary,
  kASTShapeBinary,
  kASTShapeInlineCall,
  kASTShapeVector,
  kASTShapeIdentifier,
  kASTShapeStructMember,
  kASTShapeConstant,
  kASTShapeCast,
  kASTShapeSizeof,
  kASTShapeTypeid,
  kASTShapeReflection,
  kASTShapeSplice,
  kASTShapeSpliceQualified,
  kASTShapeConstevalBlock,
  kASTShapeMacro,
  kASTShapeExprStmt,
  kASTShapeIf,
  kASTShapeCombined,
  kASTShapeThrow,
  kASTShapeCompound,
  kASTShapeCatch,
  kASTShapeTry,
  kASTShapeFor,
  kASTShapeExpansionFor,
  kASTShapeVarDecl,
  kASTShapeDeclList,
  kASTShapeCaseLabel,
  kASTShapeSwitch,
  kASTShapeLabel,
  kASTShapeAsm,
  kASTShapeGoto,
  kASTShapeLabelAddress,
  kASTShapePtrScale,
  kASTShapeExprInit,
  kASTShapeBracedInit,
  kASTShapeDesignatedInit,
  kASTShapeCompoundLiteral,
  kASTShapeStaticAssert,
  kASTShapeContractAssert,
  kASTShapeRequiresExpr,
} ASTNodeShape;

// Returns the concrete shape of a node by inspecting its virtual table.
ASTNodeShape ASTNodeGetShape(const ASTNode* node);

// Allocates a zeroed node of the given shape from the AST arena, installs the
// matching virtual table and opcode, and returns it with a NULL type and zero
// location.  Remaining fields are filled in by the caller (the module loader).
ASTNode* ASTNodeAllocForShape(ASTNodeShape shape, ASTOpcode op);

// Deletes an AST node based on its runtime type.  It calls the deleter
// function pointer in the node.
void ASTNodeDelete(ASTNode* node);
// Replaces a node's type with a non-NULL type, retaining the new type and
// releasing the old one. Use ASTNodeClearType when invalidating semantic state.
void ASTNodeSetType(ASTNode* node, TypeRecord* type);
void ASTNodeClearType(ASTNode* node);
// Like ASTNodeSetType, but keeps a live function-template primary type alive
// when replacing a call callee that still shares the template declaration type.
void ASTNodeSetInstantiatedCalleeType(ASTNode* node, TypeRecord* type);
void ASTNodeReplaceChild(ASTNode* parent, int child_id, ASTNode* child,
                         bool delete_old_child);
void ASTNodePrint(ASTNode* node, int indents, FILE* fp);
void ASTNodePrintTree(ASTNode* node, int indents, FILE* fp);
// The node in `parent`'s child_id slot, as ASTNodeReplaceChild addresses it,
// or NULL.
ASTNode* ASTNodeChildAt(const ASTNode* parent, int child_id);
// Puts `replacement` in `node`'s parent slot and returns true, only when the
// parent still holds `node` there.  A clone keeps its source's parent until it
// is linked, so an unchecked splice could rewrite the template pattern.
bool ASTNodeReplaceInParent(ASTNode* node, ASTNode* replacement,
                            bool delete_node);
// Detaches `node` from its parent's slot, if the parent still holds it there.
ASTNode* ASTNodeMove(ASTNode* node);
bool ASTNodeUsesValue(ASTNode* node, ASTNode* value);

// Clone the node and call func with data for every node cloned.
ASTNode* ASTNodeClone(const ASTNode* node, ASTNode* (*func)(ASTNode*, void*),
                      void* data, ASTNode* new_parent);
// Returns false when `func` stops the walk.  A NULL node does not stop it.
bool ASTNodeVisit(ASTNode* node, ASTNodeVisitFunc func, int child_id,
                  void* data);
// Returns true as soon as predicate matches a node, without descending into
// any remaining subtrees.
bool ASTNodeAny(ASTNode* node, ASTNodeUpwardVisitor predicate, void* data);
void ASTNodeVisitUpwards(ASTNode* node, ASTNodeUpwardVisitor func,
                         void* data);
ASTNode* ASTNodeVisitAndTransform(ASTNode* node, ASTNodeTransformer func,
                                  void* data);
ASTNode* ASTNodeVisitAndTransformUpwards(ASTNode* node,
                                         ASTNodeTransformer func,
                                         void* data);
bool ASTNodeIsStatement(ASTNode* node);
bool ASTNodeChildIsStatement(ASTNode* parent, int child_id);

bool ASTNodeIsIntConstant(ASTNode* node);
int64_t ASTNodeConstantValue(ASTNode* node);

// True for call-like nodes (ordinary/inline calls and the variadic/atomic
// builtins) whose arguments live in a child vector starting at child_id 1.
bool ASTIsCallNode(ASTNode* node);
bool ASTIsInlinedConstructor(ASTNode* node);
bool ASTIsInlinedDestructor(ASTNode* node);
// For a copy or move constructor call `T(&dst, (T){prvalue})` or
// `T(&dst, (temp.T(args), temp))`, where dst is a complete object, the prvalue
// that initializes dst directly ([dcl.init.general]): a call returning T,
// whose compound literal is never materialized; the compound literal itself
// when it is constructed rather than copied (member by member, or by a
// constructor call); or the temporary construction, whose temporary is never
// materialized.  NULL for any other node.
ASTNode* ASTCXXElidedCopyConstructorSource(ASTNode* node);

// A unary AST node with a single child.
typedef struct {
  ASTNode base;
  struct ASTNode* sub;   // @wire 16
} UnaryASTNode;

ASTNode* NewUnaryASTNode(ASTOpcode op, TypeRecord* type,
                         SourceLocation location, ASTNode* sub);

// A binary AST node with left and right children.
typedef struct {
  ASTNode base;
  struct ASTNode* left;    // @wire 16
  struct ASTNode* right;   // @wire 17
} BinaryASTNode;

ASTNode* NewBinaryASTNode(ASTOpcode op, TypeRecord* type,
                          SourceLocation location, ASTNode* left,
                          ASTNode* right);

typedef struct {
  ASTNode base;
  struct ASTNode* inlined;     // @wire 16
  struct ASTNode* ret_value;   // @wire 17
  // Object a constructor/destructor call acted on, captured before inlining
  // copies `this` into a local.  Used to pair inlined destructor statements
  // with the declaration they destroy.
  struct Symbol* cxx_receiver;  // @wire 18
} InlineCallASTNode;

ASTNode* NewInlineCallASTNode(TypeRecord* type, SourceLocation location,
                              ASTNode* inlined, ASTNode* ret_value);

// An AST node with a left node and vector of children.
typedef struct {
  ASTNode base;
  ASTNode* left;       // @wire 16
  Vector* children;    // @wire 17
  // P3097 caller-facing contracts for a lowered virtual member call.
  TypeRecord* caller_contract_function;  // @wire 18
} VectorASTNode;

ASTNode* NewVectorASTNode(ASTOpcode op, TypeRecord* type,
                          SourceLocation location, ASTNode* left,
                          Vector* children);

typedef struct {
  ASTNode base;
  struct ConstraintExpr* constraint;
} RequiresExpressionASTNode;

ASTNode* NewRequiresExpressionASTNode(struct ConstraintExpr* constraint,
                                      SourceLocation location);

// An identifier node containing a symbol pointer.  The symbol is not deleted
// when the node is deleted.
typedef struct {
  ASTNode base;
  Symbol* symbol;              // @wire 16
  Vector* template_arguments;  // @wire 17
} IdentifierASTNode;

ASTNode* NewIdentifierASTNode(Symbol* symbol, SourceLocation location);
ASTNode* NewRawIdentifierASTNode(void* symbol, SourceLocation location);

typedef struct {
  ASTNode base;
  StructMember* member;        // @wire 16
  CXXAccess access;            // @wire 17
  int byte_offset;             // @wire 18
  Vector* template_arguments;  // @wire 19
  TypeRecord* owner_type;      // @wire - (keeps instantiated member storage alive)
} StructMemberASTNode;

ASTNode* NewStructMemberASTNode(StructMember* member, SourceLocation location);
void StructMemberASTNodeSetMember(StructMemberASTNode* node,
                                  StructMember* member);
bool IsBitfieldReference(ASTNode* node);

// A constant node.  This contains a constant that can be either an integer,
// floating point number or a string.  The type in the base discriminates
// the union (says which member is valid).
typedef struct {
  ASTNode base;
  union {                      // Discriminated by base.op:
    int64_t ivalue;            // @wire 16 (number, charconst)
    double fvalue;             // @wire 17 (fnumber)
    String* string;            // @wire 18 (string, string_wide)
  } value;
  int64_t ihi;                 // @wire 20 high word of __int128 constants
  Vector* template_arguments;  // @wire 19
  // The dependent type of a conversion-function-id member name
  // (`u.operator Box<T>()`); the name is respelled once it is substituted.
  TypeRecord* conversion_type;  // @wire - (template bodies are re-parsed)
} ConstantASTNode;

ASTNode* NewIntConstantASTNode(int64_t value, TypeRecord* type,
                               SourceLocation location);
ASTNode* NewInt128ConstantASTNode(int64_t lo, int64_t hi, TypeRecord* type,
                                  SourceLocation location);
ASTNode* NewRealConstantASTNode(double value, TypeRecord* type,
                                SourceLocation location);
ASTNode* NewStringConstantASTNode(String* value, TypeRecord* type,
                                  SourceLocation location);
ASTNode* NewWideStringConstantASTNode(String* value, TypeRecord* type,
                                      SourceLocation location);
ASTNode* NewCharConstantASTNode(int value, TypeRecord* type,
                                SourceLocation location);

void IntConstantASTNodeInit(ConstantASTNode* node, int64_t value,
                            TypeRecord* type, SourceLocation location);

// AST node holding a type cast of an expression to a particular type.
typedef enum {
  kCastCStyle,
  kCastStatic,
  kCastReinterpret,
  kCastConst,
  kCastDynamic,
  // C++23 placeholder conversions retain their spelling through template
  // cloning so semantic analysis can re-deduce the decayed target type.
  kCastAutoParen,
  kCastAutoBrace,
  // __builtin_bit_cast(T, e): T's value is e's object representation.  The
  // operand is a glvalue whose address is taken; it is never converted.
  kCastBit,
} CastKind;

typedef struct {
  ASTNode base;
  TypeRecord* cast_type;   // @wire 16
  ASTNode* expr;           // @wire 17
  CastKind kind;           // @wire 18
  // dynamic_cast that needs a run-time check (polymorphic downcast/sidecast),
  // lowered to a __davecc_dynamic_cast[_ref] call during codegen.
  bool dynamic_runtime;    // @wire 19
  // A new-expression written `::new`: template instantiation must not pick
  // the allocated class's own allocation functions.
  bool global_scope_new;   // @wire 20
} CastASTNode;

ASTNode* NewCastASTNode(TypeRecord* type, SourceLocation location,
                        ASTNode* expr);

// Sizeof operation.
typedef struct {
  ConstantASTNode base;  // base.value.ivalue serialized at @wire 16
  ASTNode* expr;           // @wire 20
  // For `sizeof(type-id)` where the type is dependent on a template parameter,
  // the (refcounted) operand type is retained so its size can be recomputed
  // once the template is instantiated.  NULL for the expression form and for
  // non-dependent type operands (whose size is baked into base.value).
  TypeRecord* type_operand;  // @wire 21
  bool is_pack_size;         // @wire 22
} SizeofASTNode;

ASTNode* NewSizeofASTNodeWithKnownSize(int size, SourceLocation location);
ASTNode* NewSizeofASTNodeWithExpression(ASTNode* expr, SourceLocation location);
ASTNode* NewSizeofASTNodeWithType(TypeRecord* type, SourceLocation location);
ASTNode* NewSizeofPackASTNode(ASTNode* expr, SourceLocation location);
ASTNode* NewAlignofASTNodeWithKnownAlignment(int alignment,
                                             SourceLocation location);
ASTNode* NewAlignofASTNodeWithExpression(ASTNode* expr,
                                         SourceLocation location);
ASTNode* NewAlignofASTNodeWithType(TypeRecord* type, SourceLocation location);

// typeid operator.  Carries either a type operand (typeid(type-id)) or an
// expression operand (typeid(expr)).  Semantic analysis rewrites this node into
// the underlying type_info access, so it never reaches codegen.
typedef struct {
  ASTNode base;
  ASTNode* expr;            // Expression operand, else NULL.   // @wire 16
  TypeRecord* operand_type; // Type operand form, else NULL.    // @wire 17
} TypeidASTNode;

ASTNode* NewTypeidASTNodeWithType(TypeRecord* type, SourceLocation location);
ASTNode* NewTypeidASTNodeWithExpression(ASTNode* expr, SourceLocation location);

struct ReflectionValue;
struct Namespace;

typedef enum {
  kReflectionOperandGlobalNamespace,
  kReflectionOperandNamespace,
  kReflectionOperandType,
  kReflectionOperandExpression,
  kReflectionOperandValue,
  kReflectionOperandNamespaceAlias,
} ReflectionOperandKind;

typedef struct {
  ASTNode base;
  ReflectionOperandKind operand_kind;  // @wire 16
  ASTNode* operand;                    // @wire 17
  TypeRecord* operand_type;            // @wire 18
  struct Namespace* namespace_;        // @wire 19
  struct ReflectionValue* value;       // Serialized inline at @wire 20+
} ReflectionASTNode;

ASTNode* NewReflectionASTNode(ReflectionOperandKind operand_kind,
                              ASTNode* operand, TypeRecord* operand_type,
                              struct Namespace* namespace_,
                              SourceLocation location);
ASTNode* NewReflectionConstantASTNode(struct ReflectionValue* value,
                                      SourceLocation location);
ASTNode* NewTokenSequenceLiteralASTNode(struct ReflectionValue* value,
                                        SourceLocation location);

typedef enum {
  kSpliceExpression,
  kSpliceType,
  kSpliceMember,
  kSpliceAddressed,
  kSpliceNamespace,
  kSpliceTemplate,
  kSpliceBase,
} SpliceContext;

typedef struct {
  ASTNode base;
  ASTNode* reflection;       // @wire 16
  SpliceContext context;     // @wire 17
} SpliceASTNode;

ASTNode* NewSpliceASTNode(ASTNode* reflection, SpliceContext context,
                          SourceLocation location);

typedef struct {
  ASTNode base;
  ASTNode* reflection;
  ASTNode* suffix;
} SpliceQualifiedASTNode;

ASTNode* NewSpliceQualifiedASTNode(ASTNode* reflection, ASTNode* suffix,
                                   SourceLocation location);

typedef struct {
  ASTNode base;
  ASTNode* body;
  bool had_parse_errors;
} ConstevalBlockASTNode;

ASTNode* NewConstevalBlockASTNode(ASTNode* body, SourceLocation location);

// Macro name.
typedef struct {
  ASTNode base;
  String macro_name;   // @wire 16
} MacroNameASTNode;

ASTNode* NewMacroNameASTNode(String* macro_name, SourceLocation location);

// Expression statement.
typedef struct {
  ASTNode base;
  ASTNode* expr;   // @wire 16
} ExpressionStatementASTNode;

ASTNode* NewExpressionStatementASTNode(ASTNode* expr, SourceLocation location);

typedef struct {
  ASTNode base;
  ASTNode* expr;
  String message;
  ASTNode* message_expr;  // C++26 user-generated message, or NULL.
} StaticAssertASTNode;

ASTNode* NewStaticAssertASTNode(ASTNode* expr, String* message,
                                ASTNode* message_expr,
                                SourceLocation location);

typedef struct {
  ASTNode base;
  ASTNode* predicate;  // @wire 16
  Vector attributes;   // Attribute*
  ContractAssertionKind kind;  // @wire 18
} ContractAssertASTNode;

ASTNode* NewContractAssertASTNode(ASTNode* predicate, Vector* attributes,
                                  SourceLocation location);

// If statement with condition, if and else parts.  The else part is optional.
typedef struct {
  ASTNode base;
  ASTNode* cond;        // @wire 16
  ASTNode* if_part;     // @wire 17
  ASTNode* else_part;   // @wire 18
  bool is_constexpr;    // @wire 19
  bool is_consteval;    // @wire 20
  bool consteval_negated;  // @wire 21
} IfStatementASTNode;

ASTNode* NewIfStatementASTNode(ASTNode* cond, ASTNode* if_part,
                               ASTNode* else_part, bool is_constexpr,
                               SourceLocation location);

// While and do statements.
// These all contain a condition and a statement.
typedef struct {
  ASTNode base;
  ASTNode* cond;   // @wire 16
  ASTNode* stmt;   // @wire 17
} CombinedStatementASTNode;

ASTNode* NewCombinedStatementASTNode(ASTOpcode tok, ASTNode* cond,
                                     ASTNode* stmt, SourceLocation location);

typedef struct {
  ASTNode base;
  ASTNode* expr;   // @wire 16
} ThrowASTNode;

ASTNode* NewThrowASTNode(ASTNode* expr, SourceLocation location);

// Compound statment, containing a vector of statements.
typedef struct {
  ASTNode base;
  Vector* statements;            // @wire 16
  // Owned PC labels emitted around the statements under -g, or both NULL.
  struct LabelASTNode* low_pc;   // @wire 17
  struct LabelASTNode* high_pc;  // @wire 18
} CompoundStatementASTNode;

ASTNode* NewCompoundStatementASTNode(Vector* statements,
                                     SourceLocation location);
// Restore parent links and child indices after a bulk edit of `statements`.
void CompoundASTNodeRelinkStatements(CompoundStatementASTNode* node);
// Gives `node` a debug-info address range bounded by two new PC labels.
void CompoundStatementAddDebugRange(CompoundStatementASTNode* node,
                                    SourceLocation begin, SourceLocation end);
void CompoundASTNodeInsertStatement(CompoundStatementASTNode* node,
                                    ASTNode* stmt, size_t at_index);

typedef struct {
  ASTNode base;
  Symbol* symbol;      // NULL for catch (...).   // @wire 16
  ASTNode* stmt;       // @wire 17
  bool is_catch_all;   // @wire 18
} CatchASTNode;

ASTNode* NewCatchASTNode(Symbol* symbol, bool is_catch_all, ASTNode* stmt,
                         SourceLocation location);

typedef struct {
  ASTNode base;
  ASTNode* try_stmt;   // @wire 16
  Vector* catches;     // CatchASTNode*   // @wire 17
} TryASTNode;

ASTNode* NewTryASTNode(ASTNode* try_stmt, Vector* catches,
                       SourceLocation location);

// For statement.  All expressions (e1, e2 and e3) are optional.
typedef struct {
  ASTNode base;
  ASTNode* c1;     // @wire 16
  ASTNode* c2;     // @wire 17
  ASTNode* c3;     // @wire 18
  ASTNode* stmt;   // @wire 19
} ForStatementASTNode;

ASTNode* NewForStatementASTNode(ASTNode* c1, ASTNode* c2, ASTNode* c3,
                                ASTNode* stmt, SourceLocation location);

typedef enum {
  kExpansionItemSimple,
  kExpansionItemStructuredBinding,
} ExpansionItemKind;

typedef enum {
  kExpansionInitializerExpression,
  kExpansionInitializerInitList,
} ExpansionInitializerKind;

// C++26 expansion statement (`template for`).  Item-declaration metadata is
// retained inline so module serialization preserves structured-binding packs
// and simple-declaration symbols without lowering.
typedef struct {
  ASTNode base;
  ASTNode* init_stmt;                    // Optional init-statement.  // @wire 16
  ExpansionItemKind item_kind;           // @wire 17
  Symbol* item_symbol;                   // Simple item declaration.   // @wire 18
  TypeRecord* binding_type;              // Structured-binding type.   // @wire 19
  Vector* binding_names;                 // String* binding names.     // @wire 20
  Vector* binding_symbols;               // Symbol* binding symbols.   // @wire 21
  int binding_pack_index;                // @wire 22
  ExpansionInitializerKind init_kind;    // @wire 23
  ASTNode* initializer;                  // Expression or braced-init. // @wire 24
  ASTNode* stmt;                         // Loop body.                 // @wire 25
} ExpansionStatementASTNode;

ASTNode* NewExpansionStatementASTNode(
    ASTNode* init_stmt, ExpansionItemKind item_kind, Symbol* item_symbol,
    TypeRecord* binding_type, Vector* binding_names, Vector* binding_symbols,
    int binding_pack_index, ExpansionInitializerKind init_kind,
    ASTNode* initializer, ASTNode* stmt, SourceLocation location);

typedef enum {
  kLocalStaticInitNone,
  kLocalStaticInitUnclassified,
  kLocalStaticInitConstant,
  kLocalStaticInitDynamic,
} LocalStaticInitKind;

// Variable declaration, optionally initializing the symbol.
typedef struct {
  ASTNode base;
  Symbol* symbol;        // @wire 16
  ASTNode* initializer;  // Assignment expression to init variable.  // @wire 17
  Symbol* local_static_guard;  // C++ dynamic-init guard.              // @wire 18
  LocalStaticInitKind local_static_init_kind;                         // @wire 19
  void* saved_sp;        // Codegen SP for VLA.   // @wire - (not serialized)
} VariableDeclarationASTNode;

ASTNode* NewVariableDeclarationASTNode(Symbol* symbol, ASTNode* initializer,
                                       SourceLocation location);

// C++ structured binding declaration.  This is lowered during semantic analysis
// into ordinary variable declarations once the initializer type is known.
typedef struct {
  ASTNode base;
  TypeRecord* declared_type;  // Type pattern before the [x, y] binding list.
  Storage storage;            // Storage duration of the hidden binding object.
  Vector* names;              // String* binding names.
  Vector* symbols;            // Symbol* binding symbols; owned by symbol table.
  int pack_index;              // Slot introduced by `...name`, or -1.
  Symbol* condition_symbol;    // Hidden object when used as a condition.
  ASTNode* initializer;
} StructuredBindingASTNode;

ASTNode* NewStructuredBindingASTNode(TypeRecord* declared_type, Storage storage,
                                     Vector* names, Vector* symbols, int pack_index,
                                     ASTNode* initializer,
                                     SourceLocation location);

// Declaration list, containing a vector of variable declarations.
typedef struct {
  ASTNode base;
  Vector* declarations;   // @wire 16
} DeclarationListASTNode;

ASTNode* NewDeclarationListASTNode(Vector* declarations,
                                   SourceLocation location);

// A case label.
// If the 'expr' is NULL this is used as a default label.
typedef struct {
  ASTNode base;
  ASTNode* expr;         // @wire 16
  ASTNode* stmt;         // @wire 17
  int64_t value;         // @wire 18
  struct IRNode* label;  // @wire - (codegen only, not serialized)
} CaseLabelASTNode;

ASTNode* NewCaseLabelASTNode(ASTNode* expr, ASTNode* stmt, SourceLocation location);

// Switch statement.  Fields below default_node are codegen analytics, not
// serialized (they are recomputed).
typedef struct {
  ASTNode base;
  ASTNode* expr;                  // @wire 16
  ASTNode* stmt;                  // @wire 17
  Vector cases;                   // @wire 18
  CaseLabelASTNode* default_node; // @wire 19
  float density;            // @wire - (not serialized)
  int64_t min_case_value;   // @wire - (not serialized)
  int64_t max_case_value;   // @wire - (not serialized)
  bool all_cases_covered;   // @wire - (not serialized)
  int max_case_width;       // @wire - (not serialized)
  bool all_cases_positive;  // @wire - (not serialized)
} SwitchStatementASTNode;

ASTNode* NewSwitchStatementASTNode(ASTNode* expr, ASTNode* stmt,
                                   SourceLocation location);

// Label.
typedef struct LabelASTNode {
  ASTNode base;
  ASTNode* stmt;         // @wire 16
  String name;           // @wire 17
  struct IRNode* label;  // @wire - (codegen only, not serialized)
  bool named;            // Use label name in asm output.   // @wire 18
  // Codegen emitted the label; debug info only names emitted labels.
  bool emitted;  // @wire -
  // Address taken by GNU `&&label` extension.
  bool address_taken;             // @wire -
  Symbol* address_symbol;         // @wire - (unique local code label symbol)
} LabelASTNode;

ASTNode* NewLabelASTNode(const char* name, ASTNode* stmt, bool named, SourceLocation location);
// A named label that marks a debug-info address range (".PC.<n>").
ASTNode* NewPCLabelASTNode(SourceLocation location);
// Gives an imported PC label a name not used elsewhere.
void AssignFreshPCLabelName(LabelASTNode* label);
// `node` as a PC label, or NULL.
LabelASTNode* ASTNodeAsPCLabel(ASTNode* node);

// Serialized as an inline sub-message (see WriteAsmOperandVector); the field
// numbers below are local to that sub-message.
typedef struct {
  String constraint;      // @wire 1
  String name;            // @wire 2
  ASTNode* expr;          // @wire 3
  bool is_output;         // @wire 4
  bool is_readwrite;      // @wire 5
  bool is_early_clobber;  // @wire 6
} AsmOperand;

AsmOperand* NewAsmOperand(const char* constraint, const char* name,
                          ASTNode* expr, bool is_output);
void AsmOperandDelete(AsmOperand* operand);
AsmOperand* AsmOperandClone(AsmOperand* operand,
                            ASTNode* (*func)(ASTNode* node, void*),
                            void* data, ASTNode* new_parent);

typedef struct {
  ASTNode base;
  String* text;        // @wire 16
  bool is_volatile;    // @wire 17
  bool is_goto;        // @wire 18
  Vector outputs;      // AsmOperand*   // @wire 19
  Vector inputs;       // AsmOperand*   // @wire 20
  Vector clobbers;     // String*       // @wire 21
  Vector labels;       // String*       // @wire 22
  Vector label_nodes;  // LabelASTNode*, non-owning.   // @wire 23
} AsmASTNode;

ASTNode* NewAsmASTNode(String* text, bool is_volatile, SourceLocation location);
bool AsmASTNodeClobbersMemory(const AsmASTNode* node);
// True when the constraint names memory and no register class, so the
// operand is passed as an address rather than a value.
bool AsmOperandUsesMemory(const AsmOperand* operand);

// Goto.
typedef struct {
  ASTNode base;
  String* label_name;    // NULL for computed goto (`goto *expr`). // @wire 16
  ASTNode* label;        // Not owned, set by semantics.           // @wire 17
  ASTNode* lca;          // Not owned, LCA with label.             // @wire 18
  ASTNode* target_expr;  // Non-NULL for computed goto (`goto *expr`). // @wire 19
} GotoStatementASTNode;

ASTNode* NewGotoStatementASTNode(String* label_name, SourceLocation location);
ASTNode* NewComputedGotoStatementASTNode(ASTNode* target_expr,
                                         SourceLocation location);

// GNU address-of-label expression (`&&label`).
typedef struct {
  ASTNode base;
  String* label_name;  // @wire 16
  ASTNode* label;      // Not owned, set by semantics.   // @wire 17
} LabelAddressASTNode;

ASTNode* NewLabelAddressASTNode(String* label_name, SourceLocation location);

// AST node for scaling a pointer by the size of its type.
typedef struct {
  ASTNode base;
  TypeRecord* ref_type;   // @wire 16
  ASTOpcode scale_op;     // AST_OP(mult) or AST_OP(div)   // @wire 17
  ASTNode* expr;          // @wire 18
} PtrScaleASTNode;

ASTNode* NewPtrScaleASTNode(TypeRecord* type, ASTOpcode scale_op, ASTNode* expr,
                            SourceLocation location);


//
// Initialization
//

// Initialization of a single expression.
typedef struct {
  ASTNode base;
  ASTNode* expr;   // @wire 16
  // True for a parenthesized direct-initializer (`bool b(lease)`), which may
  // use an explicit conversion function; false after `=`.
  bool is_direct_initializer;  // @wire 17
} ExpressionInitializerASTNode;

ASTNode* NewExpressionInitializerASTNode(ASTNode* expr,
                                         SourceLocation location);

// Initialization using a braced enclosed list of expressions.
typedef struct {
  ASTNode base;
  Vector* initializers;   // @wire 16
  // True when the braces directly followed the declarator (`auto x{1}`),
  // rather than following `=` (`auto x = {1}`).  C++ auto deduction treats a
  // single direct-list element as that element's type, while copy-list
  // initialization deduces std::initializer_list.
  bool is_direct_list_initializer;  // @wire 17
} BracedInitializerASTNode;

ASTNode* NewBracedInitializerASTNode(Vector* initializers,
                                     TypeRecord* type,
                                     SourceLocation location);

// Designated initializer, specifying a struct member or array index and an
// initailizer for it.
typedef enum {
  kDesignatorArray,
  kDesignatorStruct,
  kDesignatorBase,
} DesignatorType;

// Serialized as an inline sub-message (see WriteDesignatorVector); field
// numbers below are local to that sub-message.
typedef struct {
  DesignatorType designator_type;  // @wire 1
  TypeRecord* type;                // @wire 2
  int array_index_end;  // GCC range [start ... end]; == index // @wire 3
                        // when not a range.
  bool is_resolved_member;         // @wire 4
  union {                          // Discriminated by designator_type:
    int array_index;              // @wire 5 (kDesignatorArray)
    String* struct_member_name;   // @wire 6 (kDesignatorStruct, unresolved)
    StructMember* struct_member;  // @wire 7 (kDesignatorStruct, resolved)
    CXXBaseSpecifier* base;       // Non-owning, restored from type when needed.
  } value;
  int base_byte_offset;           // @wire 8 (kDesignatorBase)
} Designator;

Designator* NewArrayDesignator(TypeRecord* type, int index);
Designator* NewStructDesignator(String* member);
Designator* NewStructMemberDesignator(StructMember* member);
Designator* NewCXXBaseDesignator(CXXBaseSpecifier* base);

typedef struct {
  ASTNode base;
  Vector* designators;   // @wire 16
  ASTNode* init;         // @wire 17
} DesignatedInitializerASTNode;

ASTNode* NewDesignatedInitializerASTNode(Vector* designators, ASTNode* init,
                                         SourceLocation location);

// Compound literal.
typedef struct {
  ASTNode base;       // base.type is the literal type.
  ASTNode* sym;          // @wire 16
  ASTNode* initializer;  // @wire 17
} CompoundLiteralASTNode;

ASTNode* NewCompoundLiteralASTNode(ASTNode* sym, SourceLocation location,
                                   ASTNode* initializer);
#endif /* ast_h */
