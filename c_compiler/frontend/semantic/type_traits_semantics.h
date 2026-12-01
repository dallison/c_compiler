//
//  type_traits_semantics.h
//  c_compiler
//
//  Compile-time type trait evaluation for DaveCC builtins.
//

#ifndef type_traits_semantics_h
#define type_traits_semantics_h

#include "syntax.h"
#include "type.h"

typedef enum {
  kCXXTypeTraitIsConstructible,
  kCXXTypeTraitIsNothrowConstructible,
  kCXXTypeTraitIsConvertible,
  kCXXTypeTraitIsAssignable,
  kCXXTypeTraitIsNothrowAssignable,
  kCXXTypeTraitIsDestructible,
  kCXXTypeTraitIsNothrowDestructible,
  kCXXTypeTraitIsTriviallyAssignable,
  kCXXTypeTraitIsTriviallyConstructible,
  kCXXTypeTraitIsTriviallyCopyable,
  kCXXTypeTraitIsTriviallyDestructible,
  kCXXTypeTraitIsBaseOf,
  kCXXTypeTraitIsSwappable,
  kCXXTypeTraitIsSwappableWith,
  kCXXTypeTraitIsInvocable,
  kCXXTypeTraitIsNothrowInvocable,
  kCXXTypeTraitIsClass,
  kCXXTypeTraitIsUnion,
  kCXXTypeTraitIsEnum,
  kCXXTypeTraitIsMemberPointer,
  kCXXTypeTraitIsMemberObjectPointer,
  kCXXTypeTraitIsMemberFunctionPointer,
  kCXXTypeTraitMemberPointerDirectObject,
  kCXXTypeTraitIsPolymorphic,
  kCXXTypeTraitIsEmpty,
  kCXXTypeTraitIsFinal,
  kCXXTypeTraitIsStandardLayout,
  kCXXTypeTraitIsInvocableR,
  kCXXTypeTraitIsImplicitLifetime,
  // Internal, with no source spelling: whether an array new-expression of the
  // operand type stores an element-count cookie (CXXArrayNewNeedsCookie).
  kCXXTypeTraitArrayNewNeedsCookie,
} CXXTypeTraitKind;

bool CXXTypeTraitEvaluateBool(Syntax* syntax, CXXTypeTraitKind kind,
                              Vector* type_args);

TypeRecord* CXXTypeTraitInvokeResultType(Syntax* syntax, Vector* type_args);

TypeRecord* CXXTypeTraitCommonType(Syntax* syntax, Vector* type_args);

bool TypeRecordIsInvokeResultPlaceholder(TypeRecord* type);

TypeRecord* TypeRecordSubstituteInvokeResultPlaceholder(TypeParser* parser,
                                                        TypeRecord* type,
                                                        Vector* args);

TypeRecord* TypeRecordNewInvokeResultPlaceholder(Vector* type_args);

TypeRecord* TypeRecordNewInvokeResultPlaceholderWithFlags(Vector* type_args,
                                                          Vector* pack_flags);

bool TypeRecordIsCommonTypePlaceholder(TypeRecord* type);

TypeRecord* TypeRecordSubstituteCommonTypePlaceholder(TypeParser* parser,
                                                      TypeRecord* type,
                                                      Vector* args);

TypeRecord* TypeRecordNewCommonTypePlaceholder(Vector* type_args);

TypeRecord* TypeRecordTryResolveTraitPlaceholder(Syntax* syntax,
                                                 TypeRecord* type);

// `type` with class-template primaries materialized (see
// TypeMaterializeClassTemplateSpecialization).  The caller owns the result
// and releases it with TypeRecordDelete.
TypeRecord* CXXTypeTraitMaterializeType(Syntax* syntax, TypeRecord* type);

bool CXXTypeTraitIsConvertible(Syntax* syntax, Vector* type_args);

bool CXXTypeTraitIsInvocableR(Syntax* syntax, TypeRecord* result_type,
                              Vector* type_args, bool check_nothrow);

TypeRecord* CXXTypeTraitCommonTypeFold(Syntax* syntax, Vector* type_args);

TypeRecord* CXXTypeTraitCommonReference(Syntax* syntax, Vector* type_args);

bool CXXTypeTraitIsTriviallyConstructible(Syntax* syntax, Vector* type_args);

bool CXXTypeTraitIsTriviallyAssignable(Syntax* syntax, Vector* type_args);

bool CXXTypeTraitIsTriviallyDestructible(Syntax* syntax, TypeRecord* type);

bool CXXTypeTraitIsNothrowConvertible(Syntax* syntax, Vector* type_args);

bool CXXTypeTraitReferenceConstructsFromTemporary(Syntax* syntax,
                                                  Vector* type_args);

bool CXXTypeTraitReferenceConvertsFromTemporary(Syntax* syntax,
                                                Vector* type_args);

bool CXXTypeTraitIsNothrowSwappable(Syntax* syntax, TypeRecord* type);

bool CXXTypeTraitIsNothrowSwappableWith(Syntax* syntax, TypeRecord* left,
                                        TypeRecord* right);

#endif /* type_traits_semantics_h */
