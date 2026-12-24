//
//  expr_semantics.h
//  c_compiler
//
//  Created by David Allison on 11/7/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#ifndef expr_semantics_h
#define expr_semantics_h

#include "semantics.h"
#include "syntax.h"

__attribute__((warn_unused_result)) ASTNode* AnalyzeExpression(ASTNode* node);
// Fold `std::is_same_v<T, U>` when variable-template instantiation does not.
ASTNode* CXXFoldIsSameVExpression(ASTNode* expr);
// Instantiate a variable template-id used as a value (`foo<T>`, `C::foo<T>`).
ASTNode* CXXMaterializeVariableTemplateExpression(ASTNode* expr);
// Expressions analyzed while a local was still `auto` can retain placeholder
// member accesses or built-in operators. Re-run them once deduction makes the
// operands concrete.
void SemanticReanalyzeAfterAutoDeduction(void);
bool IsConstantExpression(ASTNode* node);
// Whether a zero-valued number node may be a C++11 null pointer constant.
bool ZeroConstantIsNullPointerLiteral(ASTNode* node);
bool SemanticEvaluatePointerConstantForSymbol(Symbol* symbol,
                                              ASTNode* initializer);
int CompareFunctionTemplateSpecificity(Symbol* left, Symbol* right);

// Analyzes `func`'s body so that a placeholder (`auto` / `decltype(auto)`)
// return type is replaced by the deduced one.  A no-op for anything else.
// Call before a use that bakes the function's signature into another type.
void SemanticEnsureAutoReturnTypeDeduced(TypeRecord* func);

// A function definition is its own full-expression context.  Implicit
// conversion ranking sets a flag that allows only one user-defined conversion;
// analyzing a constructor body under that flag rejects a mem-initializer such
// as `Base(s)` when `Base` takes `string_view` and `s` is `const char*`.
// Suspend the flag for the definition, then resume the caller's rank.
bool SemanticSuspendUserDefinedConversionRank(void);
void SemanticResumeUserDefinedConversionRank(bool saved);

// Resolve a call whose callee names an overloaded function template, once its
// arguments are concrete (used when instantiating a cloned template body).
// Returns the best concrete instantiation, or NULL if none is viable.
Symbol* CXXResolveOverloadedFunctionTemplateCall(Symbol* callee,
                                                 Vector* explicit_args,
                                                 Vector* actuals);

// [over.over]/[temp.deduct.funcaddr]: resolve a (possibly overloaded) function
// name -- overload chain head `head`, optional explicit template arguments
// `explicit_args` -- used where a specific function type `target_fn` is required
// (the pointee of a destination function-pointer type).  Returns the unique
// matching concrete function (a non-template overload, or an instantiated
// function-template specialization), or NULL if there is no unique match.
Symbol* CXXResolveFunctionAddressForTargetType(Symbol* head,
                                               Vector* explicit_args,
                                               TypeRecord* target_fn);

// Node-level [over.over] helper: if `from` names a function template or
// overload set and `to` is a pointer-to-function (or reference/function type in
// a binding context), rewrite `from` in place to the unique matching concrete
// function.  Returns true on a successful rewrite, false otherwise.
bool CXXNamesStaticMemberFunctionForTarget(ASTNode* from,
                                           TypeRecord* target_fn);
bool CXXTryResolveFunctionAddressNode(ASTNode* from, TypeRecord* to);

// A non-capturing lambda converts to a pointer to a function with the same
// signature as its call operator.  Replaces `from` when `to` is that pointer
// type.  Returns true when the conversion was applied.
bool CXXConvertNonCapturingLambdaToFunctionPointer(ASTNode* from,
                                                   TypeRecord* to);

// Attempts to convert `from` to the class type `to` by constructing a temporary
// through a viable converting constructor, splicing the result in place of
// `from`.  Returns true if the conversion was performed.
bool TryConvertWithConvertingConstructor(ASTNode* from, TypeRecord* to,
                                         ConversionContext ctx);

// Finds a viable converting constructor for overload/constexpr conversion.
StructMember* CXXFindConvertingConstructorCandidate(TypeRecord* to, ASTNode* from,
                                                    bool allow_explicit);

// True when the class type of `from` has a conversion function yielding
// `to`, deducing a conversion function template's result where needed.
bool CXXClassHasConversionOperatorTo(ASTNode* from, TypeRecord* to);

// Validate class copy-initialization of a named return operand, including the
// constructor that must remain viable when NRVO later elides the call.
void CXXValidateReturnInitialization(TypeRecord* to, ASTNode* from);

// True when `from` is a class derived from `to` through a base that is
// accessible here.
bool TypeIsDerivedFromInCurrentClass(TypeRecord* from, TypeRecord* to);

// Return the `referent` base subobject of the class expression `expr`, taking
// ownership of `expr`, or NULL (leaving `expr` alone) when it is not one.
ASTNode* TryBindReferenceToBaseSubobject(ASTNode* expr, TypeRecord* referent);

// Bind `expr` to a reference of type `reference_type` (a variable's
// parenthesized initializer, not a function parameter).  Returns the
// expression that should be stored as the initializer; it may be a
// materialized temporary.
ASTNode* SemanticBindReferenceInitializer(ASTNode* expr,
                                         TypeRecord* reference_type);

// A class prvalue whose value is discarded (or passed by value) still creates
// an object that must be destroyed at the end of the full-expression.
// Returns `expr` materialized into a temporary when it needs a destructor and
// has no object yet, otherwise `expr` itself.
ASTNode* SemanticMaterializeClassPrvalue(ASTNode* expr);
ASTNode* MaterializeTemporary(ASTNode* expr, TypeRecord* type);
ASTNode* NewAnalyzedBuiltinAddressOf(ASTNode* sub, SourceLocation location);

// Lower a bare braced-init-list used as an expression (function argument,
// return value or assignment right-hand side) into a temporary of `target`
// type initialized by the braces.  Returns the analyzed compound-literal
// expression, or `braced` unchanged if it is not a braced-init-list.  The
// braced node is re-parented into the result, so splice it in with
// delete_old_child = false.
ASTNode* LowerCXXBracedInitToTarget(ASTNode* braced, TypeRecord* target);
ASTNode* LowerCXXBracedClassInitToConstructor(ASTNode* braced,
                                              TypeRecord* target);
// Value-initializing a class ([dcl.init.general]/9) zero-fills it first when
// its default constructor is usable but not user-provided: implicit, or
// defaulted on its first declaration.
bool CXXValueInitializationZeroFills(TypeRecord* type);

// List-initialization and aggregate member initialization sometimes need
// `std::vector<T>` to become `T*` (via `.data()`) when the target is still a
// raw pointer, or into `absl::Span` via its container constructor.
bool CXXTryConvertStdVectorToPointeePointer(ASTNode* from, TypeRecord* to);
bool CXXTryConvertStdVectorToSpan(ASTNode* from, TypeRecord* to);

#endif /* expr_semantics_h */
