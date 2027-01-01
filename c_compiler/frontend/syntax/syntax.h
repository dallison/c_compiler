//
//  syntax.h
//  c_compiler
//
//  Created by David Allison on 10/28/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#ifndef syntax_h
#define syntax_h

#include <stdarg.h>
#include <setjmp.h>

#include "ast.h"
#include "dstring.h"
#include "lex.h"
#include "symbol_table.h"
#include "vector.h"
#include "parser_context.h"

struct ConstraintExpr;
struct Struct;

extern jmp_buf error_abort_state;       // Where to abort to.
extern bool abort_on_error;

// Sets abort_on_error for a speculative parse, returning the previous setting
// for AbortOnErrorEnd.  An error raised inside a diagnostic suppression or
// error trap region entered after Begin (a substitution probing for SFINAE, a
// nested tentative parse) is left to that region and does not abort.
typedef struct AbortOnErrorState {
  bool enabled;
  int suppression_depth;
  int trap_depth;
} AbortOnErrorState;
AbortOnErrorState AbortOnErrorBegin(void);
void AbortOnErrorEnd(AbortOnErrorState saved);
// True when an error reported now must longjmp to error_abort_state.
bool AbortsOnError(void);

// The syntax analyzer.
typedef struct Syntax {
  Lex* lex;                             // Lexical analyzer providing tokens.
  ASTNode* ast;                         // Output AST.
  LocalSymbolTable* local_symbol_stack; // Local symbol tables.
  LocalSymbolTable* local_tag_stack;    // Local tags.
  // Next id SyntaxOpenScope will hand out. Ids start at 1. Parent of each
  // id lives in lexical_scope_parent (index = id, value = parent id).
  // Kept for the whole translation unit: codegen reads it after the scope
  // stack has been popped, and a later declaration must not reuse an id a
  // live symbol still carries.
  int next_lexical_scope;
  Vector lexical_scope_parent;
  Namespace* current_namespace;         // Current C++ namespace scope.
  char fake_name_buffer[32];            // Buffer to generate fake names.
  int fake_name_index;                  // Next fake name index.
  bool found_open_paren;                // We've consumed an open paren.
  TypeRecord* compound_literal_type;            // Parsed compound literal type.
  int loop_count;                       // Number of nested loops.
  int switch_count;                     // Number of nested switch statements.
  Vector all_local_symbols;  // All symbols defined in a function (owned by this
                             // vector).
  Vector local_statics;      // All local statics defined in function.
  Vector inline_static_member_definitions;  // Inline static data member defs.
  Vector all_symbols;        // Local symbols of all prior declarations, moved
                             // here by SyntaxResetForNewDeclaration so they
                             // outlive the reset; owned by this vector and freed
                             // at SyntaxDestruct.
  Symbol* last_parsed_tag;   // Most recent struct/union tag parsed as a type.
  bool parsing_template_declaration;  // Parsing declaration after template<...>.
  bool parsing_template_specialization;  // Parsing declaration after template<>.
  bool parsing_explicit_instantiation;  // Parsing `template R f<A>(...);`.
  bool parsing_template_argument;  // Parsing expression inside template args.
  bool parsing_friend_type_specifier;  // Friend type names are type-only contexts.
  bool parsing_friend_declaration_specifier;  // Inside `friend <decl-spec>`.
  // The case label just parsed was directly followed by another label.
  bool case_label_chains_to_next_label;
  bool parsing_default_member_initializer;  // NSDMI; later members are in scope.
  int parsing_sizeof_operand;  // Unevaluated sizeof operand; class members OK.
  int parsing_lambda_body_depth;
  int parsing_consteval_block_depth;
  // Nesting depth of enum-specifiers whose enumerator-list is being parsed.
  // Used to reject (and recover from) nested type definitions in enumerator
  // initializers, which previously skipped the enclosing '}' and looped.
  int parsing_enum_specifier_depth;
  // Nesting depth of the expression parser: one level per operand that is
  // itself an expression, so a parenthesized subexpression, a call argument
  // list and a subscript each add one.  Recursive descent spends stack on every
  // level, so the depth is bounded (see ParsePrimaryExpression).
  int expression_nesting_depth;
  // Nesting depth of class, struct and union definitions whose member list is
  // being parsed.  Bounded for the same reason as expression_nesting_depth (see
  // ParseStructBody).
  int struct_definition_depth;
  // Number of enum bodies parsed so far.  A member declaration compares it
  // before and after its type to tell `enum E { A } e;` (A becomes a class
  // member) from `static const E a = ns::A;` (it does not).
  unsigned enum_bodies_parsed;
  int current_template_parameter_count;  // Type params for current template.
  Vector* current_template_parameters;  // TemplateParameter* for current template.
  struct ConstraintExpr* current_template_requires_clause;  // C++20 requires.
  struct ASTNode* pending_explicit_condition;  // Deferred value-dependent explicit(bool).
  struct ConstraintExpr* pending_placeholder_variable_constraint;  // `Concept auto x`.
  struct Struct* cxx_class_head;  // Class whose base-clause/body is being parsed;
                                  // lets self-template-ids resolve inside nested
                                  // template-argument parsing that spins up fresh
                                  // TypeParsers lacking cxx_member_owner.
  // Parsing a member function's return type: template-ids naming
  // cxx_class_head or a forward-declared class stay deferred until that class
  // is complete.
  bool defer_template_ids_naming_class_head;
  // Member function Symbol*s (not owned) whose deferred return type still
  // names a forward-declared class.
  Vector pending_member_return_types;
  // Active class-template substitution, mirrored from TypeParserPush so
  // TypeInstantiateClassTemplate (which builds a fresh TypeParser) can still
  // prepend enclosing-class arguments onto a member alias such as
  // `StorageT<I>` → `Storage<T, I>`.
  struct Struct* template_substitution_source;
  struct Struct* template_substitution_target;
  struct Struct* enclosing_template_substitution_source;
  struct Struct* enclosing_template_substitution_target;
  // Inline friend bodies captured while a class body is parsed, replayed once
  // that class is complete so later nested types are visible.
  Vector* deferred_friend_bodies;

  ParserContext context;     // Parser context.
  Storage init_storage;      // Current storage for symbol being initialized.
  bool c_linkage;            // Effective linkage is from `extern "C"`.
  bool explicit_cxx_linkage; // Effective linkage is explicit `extern "C++"`.
  // The next declaration is directly contained in a linkage specification
  // (`extern "C" T x;`), so it is treated as if it were declared `extern`.
  bool linkage_specification_declaration;
  // Unnamed struct/union/enum tag defined by the current decl-specifier-seq,
  // eligible to receive a typedef-name for linkage purposes ([dcl.typedef]p9).
  Symbol* defined_unnamed_tag;
  int export_depth;          // Nesting depth of C++20 `export` regions.
  // At end of input, each unclosed construct used to report its own
  // "Missing }" / "Expected semicolon".  Nested structs then produced one
  // pair per level.  Once a given closer has been diagnosed at EOF, further
  // copies of that diagnostic are dropped.
  Token eof_missing_bracket;
  bool eof_expected_semicolon;
} Syntax;

typedef struct FullyQualifiedIdentifier {
  bool absolute;       // Starts with ::.
  bool is_qualified;   // Contains :: or starts with ::.
  Vector components;   // String* components, owned by this object.
  Vector template_arguments;  // Vector* template args per component, owned.
  String spelling;     // Full spelling for diagnostics.
} FullyQualifiedIdentifier;

typedef struct CXXDeferredConstructorInitializer {
  String name;
  Vector* actuals;
  SourceLocation location;
  bool is_pack_expansion;
} CXXDeferredConstructorInitializer;

typedef struct CXXConstructorInitList {
  Vector virtual_base_specs;  // CXXVirtualBaseInfo*; not owned.
  Vector virtual_base_statements;  // ASTNode*; transferred into function body.
  Vector base_specs;         // CXXBaseSpecifier*; not owned.
  Vector base_statements;    // ASTNode*; transferred into function body.
  Vector member_specs;       // StructMember*; not owned.
  Vector member_statements;  // ASTNode*; transferred into function body.
  ASTNode* delegating_statement;  // Delegating constructor call, if any.
  Vector raw_initializers;  // CXXDeferredConstructorInitializer*; owned.
  Vector deferred_initializers;  // CXXDeferredConstructorInitializer*; owned.
  int last_initializer_order;
} CXXConstructorInitList;

// Token classes allow us to recover from syntax errors by
// skipping tokens until the current token matches a certain
// class.
#define TC(x) kTokenClass##x
typedef enum TokenClass {
  TC(stmt) = 1 << 0,            // A statement.
  TC(type) = 1 << 1,            // A type.
  TC(expr) = 1 << 2,            // An expression.
  TC(closebra) = 1 << 3,        // A closing bracket.
  TC(closebrace) = 1 << 4,      // A closing brace.
  TC(openbra) = 1 << 5,         // An opening bracket.
  TC(exprsep) = 1 << 6,         // An expression separator.
  TC(decl) = 1 << 7,            // A declaration.
  TC(semicolon) = 1 << 8,       // A semicolon
  TC(spliceclose) = 1 << 9,     // C++26 `:]`.
} TokenClass;

// Given a token, what class does it belong to?
TokenClass ClassifyToken(Token tok);

// True when an analyzed expression is value-dependent on a template parameter
// (e.g. `sizeof(T) > 4`), i.e. it cannot be constant-folded until instantiation.
bool ExpressionIsTemplateDependent(struct ASTNode* expr);
bool ExpressionReferencesDeferredConstexprFunction(struct ASTNode* node,
                                                   void* data);

void SyntaxInit(Syntax* syntax, Lex* lex);
void SyntaxDestruct(Syntax* syntax);
void SyntaxResetForNewDeclaration(Syntax* syntax);

bool SyntaxAddSymbol(Syntax* syntax, Symbol* symbol);
// Adds a symbol to the current lookup scope without taking ownership. The
// caller must keep the symbol alive until the scope closes.
bool SyntaxAddBorrowedSymbol(Syntax* syntax, Symbol* symbol);
Symbol* SyntaxFindSymbol(Syntax* syntax, String* name);
Symbol* SyntaxFindTopScopeSymbol(Syntax* syntax, String* name);
void FullyQualifiedIdentifierInit(FullyQualifiedIdentifier* name);
void FullyQualifiedIdentifierDestruct(FullyQualifiedIdentifier* name);
bool SyntaxParseFullyQualifiedIdentifier(Syntax* syntax,
                                         FullyQualifiedIdentifier* name);
bool SyntaxParseFullyQualifiedIdentifierWithTemplateIds(
    Syntax* syntax, FullyQualifiedIdentifier* name, TokenClass followers);
// True when the `<` at the current token opens a balanced list followed by
// `(`.  Does not consume tokens.
bool SyntaxAngleBracketsPrecedeCall(Syntax* syntax);
// True when the `<` at the current token opens a balanced `<...>`.
bool SyntaxAngleBracketsAreBalanced(Syntax* syntax);
bool SyntaxParseOperatorFunctionName(Syntax* syntax, String* name);
bool SyntaxIsCXXNumericLiteralOperatorTemplate(Symbol* symbol);
// Parses an operator-function-id (operator+, operator(), operator[], ...) or a
// conversion-function-id (operator <type-id>) used as the member name in an
// explicit member access such as `x.operator+` or `p->operator int`.  The lexer
// must be positioned at the `operator` keyword.  On success `name` (which the
// function initializes) holds the registered member name, matching the names
// produced at declaration time.  Returns false (leaving `name` untouched) if not
// positioned at `operator`.  When the conversion type depends on a template
// parameter and `dependent_conversion_type` is non-NULL, it receives that type
// (owned by the caller) so the name can be respelled after substitution.
bool SyntaxParseMemberOperatorName(Syntax* syntax, String* name,
                                   TypeRecord** dependent_conversion_type);
ASTNode* SyntaxParseStaticAssert(Syntax* syntax);
bool SyntaxEvaluateStaticAssertMessage(ASTNode* message_expr, String* message);
// Re-evaluate a static_assert once its class is complete.  Returns 1 if the
// assertion holds, 0 if it fails (the message is diagnosed), and -1 if the
// operand is not a constant.  *dependent is set when -1 is because the operand
// still depends on a template parameter.
int SyntaxEvaluateDeferredStaticAssert(ASTNode* node, bool* dependent);
// Parses a C++ 'friend' declaration appearing inside the body of class
// 'befriending'.  Handles friend class declarations ('friend class X;' and
// 'friend X;') as well as friend function declarations and inline friend
// function definitions, recording the granted friendships on 'befriending'.
void SyntaxParseFriendDeclaration(Syntax* syntax, Struct* befriending);
void SyntaxFlushDeferredFriendBodies(Syntax* syntax);
// Parses the optional C++26 reason following an already-consumed `delete`
// function-body token.
void SyntaxParseCXXDeletedFunctionReason(Syntax* syntax, TypeRecord* func);
// Registers a fully-substituted instantiated friend function in namespace 'ns'
// (merging overloads), returning the symbol that persists in scope.  Used when
// instantiating a class template's deferred friend functions.
Symbol* SyntaxRegisterInstantiatedFriendFunction(Syntax* syntax, Namespace* ns,
                                                 Symbol* sym);
Vector* SyntaxParseTemplateArgumentList(Syntax* syntax, TokenClass followers);
Vector* SyntaxParseTemplateParameterList(Syntax* syntax);
Vector* SyntaxParseTemplateParameterListWithBase(Syntax* syntax, int base);
Symbol* SyntaxFindQualifiedSymbol(Syntax* syntax,
                                  FullyQualifiedIdentifier* name);
Symbol* SyntaxFindQualifiedPrefixSymbol(Syntax* syntax,
                                        FullyQualifiedIdentifier* name,
                                        size_t component_count);
Symbol* SyntaxFindQualifiedTag(Syntax* syntax,
                               FullyQualifiedIdentifier* name);
Namespace* SyntaxFindQualifiedNamespace(Syntax* syntax,
                                        FullyQualifiedIdentifier* name);
const char* FullyQualifiedIdentifierLast(FullyQualifiedIdentifier* name);
bool SyntaxCurrentTokenStartsQualifiedName(Syntax* syntax);
bool SyntaxCurrentIdentifierFollowedByScopeOperator(Syntax* syntax);
bool SyntaxCurrentIdentifierFollowedByMemberPointerDeclarator(Syntax* syntax);

bool SyntaxAddTag(Syntax* syntax, Symbol* symbol);
Symbol* SyntaxFindTag(Syntax* syntax, String* name);
Symbol* SyntaxFindTopScopeTag(Syntax* syntax, String* name);
Symbol* SyntaxFindOpaqueEnumTag(Syntax* syntax, String* name);

void SyntaxOpenScope(Syntax* syntax);
void SyntaxCloseScope(Syntax* syntax);

// Make the non-static data members (and member typedefs) of `owner` visible as
// unqualified names in the current (already-open) scope.  Used so a member
// function's trailing requires-clause can name earlier-declared members (which
// are accessible there via the implicit object parameter), e.g.
// `bool empty() const requires requires { ranges::empty(*__r_); }`.
void SyntaxInsertClassMembersForConstraint(Syntax* syntax, struct Struct* owner);

const char* SyntaxFakeName(Syntax* syntax);
void SyntaxFakeTagName(Syntax* syntax, String* tag_name);

void SyntaxError(Syntax* syntax, const char* format, ...);
void SyntaxErrorAtLocation(Syntax* syntax, SourceLocation location,
                           const char* format, ...);
void SyntaxWarning(Syntax* syntax, const char* warn, const char* format, ...);
Storage SyntaxParseStorage(Syntax* syntax);

ASTNode* SyntaxParseExternalDeclaration(Syntax* syntax);
// `extern template` / `template` explicit instantiation of a function or
// variable.  `template` has already been consumed.
ASTNode* SyntaxParseExplicitInstantiationDeclaration(Syntax* syntax,
                                                     SourceLocation location);
ASTNode* SyntaxParseLocalDeclaration(Syntax* syntax);
ASTNode* SyntaxParseConditionDeclaration(Syntax* syntax);
void SyntaxPrepareCXXLocalStatics(Syntax* syntax, TypeRecord* function);
ASTNode* SyntaxNewCXXGlobalAtexitStatement(Symbol* sym, SourceLocation location);
// Destructor calls for every element of a fixed array of class type, last
// element first.  NULL when the element type has no non-trivial destructor.
ASTNode* SyntaxNewCXXArrayDestructorCalls(Symbol* sym);
void SyntaxRegisterFunctionInitFiniAttributes(Syntax* syntax, Symbol* sym);

void SyntaxNeedSemicolon(Syntax* syntax, TokenClass followers);
void SyntaxNeedBracket(Syntax* syntax, Token bracket, TokenClass followers);

// Closes a template-argument or template-parameter list, splitting a merged
// `>>` / `>>=` / `>=` token so nested template-ids like `vector<vector<int>>`
// parse correctly (C++11 CWG N1757).  Emits a diagnostic and recovers if the
// current token does not close the list.
void SyntaxNeedTemplateClose(Syntax* syntax, TokenClass followers);
void SyntaxRecover(Syntax* syntax, TokenClass tc);
// If a diagnostic was issued and the lexer has not moved, consume one token so
// a surrounding parse loop cannot report the same error forever.  Tokens whose
// class intersects `leave` (typically TC(closebrace) inside a brace-delimited
// list) are left for the construct that opened them.
void SyntaxEnsureProgress(Syntax* syntax, Token token_before,
                          SourceLocation location_before, int errors_before,
                          TokenClass leave);
void SyntaxCheckThreadLocal(Syntax* syntax, Symbol* symbol,
                            ParserContext context, bool is_static_member,
                            bool is_nonstatic_member);
bool SyntaxLookingAtType(Syntax* syntax);
bool SyntaxCurrentClassNameStartsType(Syntax* syntax);
bool SyntaxLookingAtDeclaration(Syntax* syntax);

Symbol* SyntaxNewTemporary(Syntax* syntax, struct TypeRecord* type);
ASTNode* SyntaxNewCXXConstructorCall(Syntax* syntax, Symbol* sym,
                                     Vector* actuals,
                                     SourceLocation location);
ASTNode* SyntaxNewCXXDefaultConstructorCallIfNeeded(Syntax* syntax,
                                                    Symbol* sym);
// The vtable whose address point a constructor of `complete` stores in the
// __vptr at byte `vptr_offset` of a complete object, or NULL if none does
// (its vtables are not registered yet).  The first table for an offset wins,
// as in the constructor.
Symbol* SyntaxCXXVTableForVPtrOffset(Struct* complete, int vptr_offset);
// The initializer default-initializing a constexpr/constinit `sym`, or NULL if
// default initialization runs no constructor.  `local` selects the
// block-scope form.
ASTNode* SyntaxNewCXXConstexprDefaultInitializer(Syntax* syntax, Symbol* sym,
                                                 bool local);
ASTNode* SyntaxRewriteCXXCopyInitConstructorIfNeeded(Syntax* syntax,
                                                     Symbol* sym,
                                                     ASTNode* initializer);
ASTNode* SyntaxParseBracedInitializer(Syntax* syntax);
ASTNode* SyntaxParseInitializer(Syntax* syntax, Symbol* sym, Storage storage);
ASTNode* SyntaxParseCXXDefaultMemberInitializer(Syntax* syntax);
void SyntaxParseAttribute(Syntax* syntax, Vector* attrs);
bool SyntaxLookingAtAnyAttribute(Syntax* syntax);
bool SyntaxParseAnyAttribute(Syntax* syntax, Vector* attrs);
bool SyntaxAttributeIsSupported(const char* name);
bool SyntaxAttributeIsReflectable(const Attribute* attr);
bool SyntaxLookingAtCXXAttribute(Syntax* syntax);
bool SyntaxParseCXXAttributes(Syntax* syntax, Vector* attrs);
bool SyntaxParseCXXAlignas(Syntax* syntax, Vector* attrs);
void SyntaxParseFunctionContracts(Syntax* syntax, TypeRecord* func,
                                  Struct* member_owner,
                                  bool add_implicit_this);
// True at a `pre` or `post` contract specifier.
bool SyntaxLookingAtFunctionContract(Syntax* syntax);
// Skips consecutive contract specifiers without parsing their predicates.
void SyntaxSkipFunctionContracts(Syntax* syntax);
void SyntaxDiagnoseInvalidFunctionContracts(Syntax* syntax, TypeRecord* func);
void SyntaxApplyDeclarationAttributes(Syntax* syntax, Symbol* sym);
void SyntaxCXXConstructorInitListInit(CXXConstructorInitList* init_list);
void SyntaxCXXConstructorInitListDestruct(CXXConstructorInitList* init_list);
CXXConstructorInitList* SyntaxCXXConstructorInitListCloneRaw(
    CXXConstructorInitList* init_list);
CXXConstructorInitList* SyntaxCXXConstructorInitListCloneDeferred(
    CXXConstructorInitList* init_list);
void SyntaxCXXConstructorInitListRemapFormals(CXXConstructorInitList* init_list,
                                              TypeRecord* from_func,
                                              TypeRecord* to_func,
                                              int rebase_base,
                                              Vector* enclosing_args);
void SyntaxParseCXXConstructorInitializerList(
    Syntax* syntax, TypeRecord* func, CXXConstructorInitList* init_list);
void SyntaxResolveCXXConstructorInitializerList(
    Syntax* syntax, TypeRecord* func, CXXConstructorInitList* init_list);
void SyntaxInsertCXXConstructorPreamble(
    Syntax* syntax, TypeRecord* func, Vector* body,
    CXXConstructorInitList* init_list, SourceLocation location);
// Inserts into `body` the preamble of inheriting constructor `func`: that of
// the implicit default constructor, except that the base `base_struct` it was
// inherited from is constructed from `actuals` (consumed).
void SyntaxInsertCXXInheritingConstructorPreamble(
    Syntax* syntax, TypeRecord* func, Struct* base_struct, Vector* actuals,
    Vector* body, SourceLocation location);
// True while an inline constructor's member initializers are still waiting
// for its class to be completed before being inserted into its body.
bool ConstructorPreambleIsPending(TypeRecord* func);
ASTNode* SyntaxNewCXXMemberInitializerStatement(
    Syntax* syntax, TypeRecord* func, StructMember* member, Vector* actuals,
    SourceLocation location);
// Appends the base-class subobject destructor calls that must run at the end of
// a destructor body (after the class's own members are destroyed).  Shared with
// the inline / implicitly-defined destructor paths in the type subsystem so
// those bodies destroy their base subobjects too.
void AppendCXXBaseDestructorCalls(Syntax* syntax, TypeRecord* func,
                                  Vector* body, SourceLocation location);
// Appends the base-subobject copy/move assignments for a defaulted copy/move
// assignment operator, forwarding to each direct base's operator=.  The
// memberwise-copy helper only assigns the class's own members, so a derived
// class needs this to assign its inherited base subobjects too.
void AppendCXXBaseAssignments(Syntax* syntax, TypeRecord* func, Vector* body,
                              SourceLocation location);
// Emits the __vptr initializers that were deferred (see the preamble) for
// constructors of `owner`, now that its vtables have been registered.
void SyntaxFlushPendingVPtrInitializers(struct Struct* owner);
// Frees any remaining deferred __vptr/__vbptr queue entries.  Call from
// CompilerDestruct so dangling owner/func pointers cannot leak into the next
// translation unit in a multi-file davecc process.
void SyntaxReleasePendingVPtrInitializers(void);
// Replaces the top-level __vptr stores in a constructor body with stores of
// the vtables of `func`'s own class, inserted where the first old store was.
// Returns how many stores were inserted (at `*first_out`); 0 if the body had
// none or the class's vtables are not registered yet.
size_t SyntaxReplaceCXXVPtrInitializers(TypeRecord* func, Vector* body,
                                        size_t* first_out);

#endif /* syntax_h */
