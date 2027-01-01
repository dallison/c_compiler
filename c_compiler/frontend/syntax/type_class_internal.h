//
//  type_class_internal.h
//  c_compiler
//
//  Shared implementation declarations among class/member modules.
//

#ifndef type_class_internal_h
#define type_class_internal_h

#include "type.h"
#include "type_template_internal.h"

struct Syntax;
struct CXXConstructorInitList;

bool StructMemberIsNestedType(StructMember* member);
bool StructHasMemberFunction(Struct* str);
void BindInjectedClassAlias(Symbol* alias, Symbol* tag);
bool TypeIsTemplateParameterPlaceholder(TypeRecord* type, int* index);
bool CurrentTemplateParameterIsPack(struct Syntax* syntax, int index);
bool TypeContainsParameterPack(struct Syntax* syntax, TypeRecord* type);
bool TypeContainsUnexpandedParameterPack(struct Syntax* syntax,
                                         TypeRecord* type);

void AlignNextOffset(Struct* str, TypeRecord* type);
void AlignNextOffsetForSymbol(Struct* str, Symbol* symbol);
void StructInsertMemberIntoTables(Struct* str, StructMember* member);
void AddStructMember(TypeParser* parser, Struct* str, StructMember* member);
void AppendStructMemberOverload(TypeParser* parser, Struct* str,
                                StructMember* first, StructMember* member);
void UpdateStructSize(Struct* str, TypeRecord* member_type, bool is_union);
// Places a non-static, non-bit-field data member at the next aligned offset
// and grows the struct, unless a [[no_unique_address]] empty member can share
// existing storage.
void StructLayoutDataMember(Struct* str, StructMember* member);
void FinalizeStructAlignment(Struct* str);
void StructApplyLayoutAttributes(Struct* str, const Vector* attrs);
void RelayoutNonVirtualMembers(Struct* str);
bool RelayoutStruct(Struct* str);
// Re-lays out class template specializations instantiated while one of their
// data members' class types was incomplete, once those types are complete.
void TypeRelayoutStructsAfterClassCompletion(void);
// A call needs the return type of `function` complete.  If it is a member
// function whose return type still waits on a forward-declared class (a pimpl
// `unique_ptr<Impl>`), instantiate it now.
void TypeMaterializePendingMemberReturnType(struct Syntax* syntax,
                                            TypeRecord* function);
void StructAddSyntheticMember(Struct* str, StructMember* member);
// Reports `format` (given the class's name) and returns true when an object
// of `type` has incomplete class type (see TypeIncompleteObjectClass).  Not
// checked inside templates: a class template is instantiated whenever its
// template-id is named, so completeness there is not decided where the
// standard decides it.  Outside template patterns it also reports, once, a
// class specialization that is complete but ill-formed
// (TypeUnreportedInvalidInstantiation); that returns false.
bool SyntaxRejectIncompleteObjectType(struct Syntax* syntax, TypeRecord* type,
                                      bool open_class_is_incomplete,
                                      const char* format);
// A function definition needs complete parameter and result types.
void SyntaxRejectIncompleteFunctionDefinitionTypes(struct Syntax* syntax,
                                                   TypeRecord* func);

void LayoutCXXBaseSpecifiers(Struct* str);
void CollectCXXVirtualBases(Struct* str);
void CopyCXXBaseVirtualMembers(Struct* str);
bool StructHasVirtualBases(Struct* str);
void ParseCXXBaseSpecifiers(TypeParser* parser, Vector* bases, bool is_union,
                            bool is_class);
void RegisterCXXVirtualMember(TypeParser* parser, Struct* str,
                              StructMember* member);
void RegisterCXXVTable(TypeParser* parser, Struct* str);
void RegisterCXXVBTables(TypeParser* parser, Struct* str);
int CXXBaseOffsetForMember(Struct* str, StructMember* member);
// True if `str` has a pure virtual function among its final overriders, even
// before UpdateCXXAbstractStatus has recorded it in `is_abstract`.
bool CXXStructHasPureVirtualMember(Struct* str);
void UpdateCXXAbstractStatus(Struct* str);
void AddCXXVPtrMember(TypeParser* parser, Struct* str);
void AddCXXVBPtrMember(TypeParser* parser, Struct* str);
void LayoutCXXVirtualBaseSpecifiers(Struct* str);
bool ParseCXXClassFinalSpecifier(TypeParser* parser);

void FinalizePendingInlineConstructorPreambles(TypeParser* parser,
                                               Struct* owner);

bool StructHasBaseStruct(Struct* str, Struct* target, int* offset);
bool StructHasBaseType(struct Syntax* syntax, Struct* str, TypeRecord* target,
                       int* offset);
void ParseBitField(TypeParser* parser, bool is_union, Struct* str,
                   Symbol* member_symbol, StructMember* member);

void AppendCXXMemberDestructorCalls(TypeRecord* func, Vector* body,
                                    SourceLocation location);
void AppendCXXSingleMemberDestructorCalls(TypeRecord* func,
                                          StructMember* member, Vector* body,
                                          SourceLocation location);
void SynthesizeDefaultedMemberFunctionBody(TypeParser* parser, Symbol* symbol);
void SynthesizeExplicitlyDefaultedMemberFunctionBodies(TypeParser* parser,
                                                       Struct* str);
// [class.inhctor.init] The constructor of `owner` that `using Base::Base`
// declares for the non-template, non-variadic base constructor
// `base_constructor`: it takes the same parameters, and its body (synthesized
// on first use) initializes the base from them.
Symbol* NewCXXInheritingConstructor(Struct* owner, Symbol* base_constructor,
                                    SourceLocation location);
// Defines inheriting constructor `symbol` like the implicit default
// constructor, except that its base is constructed from the forwarded
// parameters.
void SynthesizeInheritingConstructorBody(TypeParser* parser, Symbol* symbol);
Symbol* NewCXXConversionOperatorSymbol(TypeParser* parser, Struct* owner,
                                       TypeRecord* return_type,
                                       SourceLocation location, bool is_virtual);
bool SymbolIsCXXAllocationFunction(Symbol* symbol);
// A member class template's specialization is tagged
// `$nested<id>$Name<args>#index`; returns `tag` from `Name` on.
const char* CXXClassTagWithoutNestedPrefix(const char* tag);
bool CXXClassNameMatchesUnqualifiedTemplateName(String* class_name,
                                                String* spelling);

void ComputeCXXAggregateStatus(Struct* str);
void AddImplicitCXXSpecialMembers(TypeParser* parser, Struct* str, Symbol* tag);
// After a class's layout is finalized (vptr and virtual-base pointers added),
// mark its special members non-trivial if the class is polymorphic or has
// virtual bases.  Such special members must run construction/destruction code
// (vptr/vbptr setup), so they must not be treated as trivial (which would let
// global static-init skip them, leaving those pointers uninitialized).
void CXXFixupSpecialMemberTrivialityAfterLayout(Struct* str);
void AddImplicitLambdaClosureSpecialMembers(struct Syntax* syntax, Struct* str,
                                            Symbol* tag, bool has_capture_fields,
                                            bool has_explicit_template_params);
void AddImplicitCXXDestructorIfNeeded(TypeParser* parser, Struct* str,
                                      Symbol* tag);
void AddImplicitCXXDeductionGuides(Struct* str, Symbol* tag);

bool ReplaceHiddenUsingMember(TypeParser* parser, Struct* str,
                              StructMember* first, StructMember* member);
void ApplyCXXMemberUsingDeclarations(TypeParser* parser, Struct* owner,
                                     Struct* template_struct, Vector* args);
struct CXXConstructorInitList* FindTemplateConstructorInitializers(Symbol* symbol);
// The class the stored initializers were parsed in, or NULL when that is
// `symbol`'s own owner.
Struct* FindTemplateConstructorInitializersSourceOwner(Symbol* symbol);
// The primary constructor whose parameters `symbol`'s initializers still name,
// and the enclosing class arguments to substitute ahead of `symbol`'s own;
// NULL when the initializers were already re-keyed onto `symbol`.
Symbol* FindTemplateConstructorInitializersEnclosing(Symbol* symbol,
                                                     Vector** enclosing_args);
// Restores a deserialized entry's provenance; takes ownership of
// `enclosing_args`.
void SetTemplateConstructorInitializersOrigin(Symbol* symbol,
                                              Struct* source_owner,
                                              Symbol* enclosing_origin,
                                              Vector* enclosing_args);
void RegisterTemplateConstructorInitializers(
    Symbol* symbol, struct CXXConstructorInitList* initializers);
void CopyTemplateConstructorInitializersKey(Symbol* from, Symbol* to,
                                            Vector* enclosing_args);

// Insert and analyze the constructor member-initializer preamble for a freshly
// cloned constructor instantiation `symbol` (whose body was cloned from
// `template_definition` with template arguments `args`).  Shared by the
// class-instantiation queuing path and the per-call function-template
// instantiation path; the latter is required for member function *template*
// constructors, whose preamble is intentionally deferred from class
// instantiation until their own arguments are known.  No-op if `symbol` is not
// a constructor or has no cloned compound body.
void SyntaxInsertClonedTemplateConstructorPreamble(TypeParser* parser,
                                                    Symbol* template_definition,
                                                    Symbol* symbol,
                                                    Vector* args);

StructMember* FindStructMember(Struct* str, String* name);
StructMember* FindStructMemberByName(Struct* str, const char* name);
StructMember* FindStructMemberWithAccess(Struct* str, String* name,
                                         CXXAccess* access, Struct** owner);
StructMember* FindStructMemberOverload(StructMember* first, TypeRecord* type);
void CollectConversionOperators(Struct* str, Vector* out);

void CheckFlexibleArrays(TypeParser* parser, Struct* str, bool is_union);

void ParseStructMembers(TypeParser* parser, Struct* str, bool is_union,
                        String* tag_name);

bool ParseInjectedClassMember(TypeParser* parser, Struct* str, CXXAccess access,
                              SourceLocation location);
void CXXFinalizeSpecialMemberMetadata(Symbol* symbol, Struct* owner,
                                      bool user_declared);
void ParseCXXPureSpecifier(TypeParser* parser, TypeRecord* func);
// Parses the contract specifiers of a member of `owner`.  Inside a class body
// they are skipped, and parsed once every member has been declared.
void ParseMemberFunctionContracts(TypeParser* parser, TypeRecord* func,
                                  Struct* owner, bool add_implicit_this);
void QueueInlineMemberFunctionDefinition(Symbol* symbol);

#endif /* type_class_internal_h */
