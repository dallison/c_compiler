//
//  type_member.h
//  c_compiler
//

#ifndef type_member_h
#define type_member_h

#include "type_core.h"

void StructAddSyntheticMember(Struct* str, StructMember* member);
StructMember* FindStructMember(Struct* str, String* name);
// A member `str` itself declares, not one inherited from a base.
StructMember* FindOwnStructMember(Struct* str, String* name);
// Type-only lookup within a class, including a tag hidden by a value.
StructMember* FindOwnNestedTypeMember(Struct* str, String* name);
StructMember* FindStructMemberByName(Struct* str, const char* name);
StructMember* FindStructMemberWithAccess(Struct* str, String* name,
                                         CXXAccess* access,
                                         Struct** owner);
StructMember* FindStructMemberWithAccessByName(Struct* str, const char* name,
                                               CXXAccess* access,
                                               Struct** owner);
StructMember* FindStructMemberWithAccessAndOffset(Struct* str, String* name,
                                                  CXXAccess* access,
                                                  Struct** owner,
                                                  int* byte_offset);
StructMember* FindStructMemberWithAccessAndOffsetByName(
    Struct* str, const char* name, CXXAccess* access, Struct** owner,
    int* byte_offset);
StructMember* FindStructMemberOverload(StructMember* first, TypeRecord* type);
int CXXBaseOffsetForMember(Struct* str, StructMember* member);
void CollectConversionOperators(Struct* str, Vector* out);

void StructRebuildMemberLookupTables(Struct* str);
void InjectCXXAnonymousMembers(TypeParser* parser, Struct* dest, Struct* src,
                               int base_offset);

/* Drop cross-TU constructor initializer caches before the AST arena dies. */
void TypeReleaseConstructorCaches(void);

#endif /* type_member_h */
