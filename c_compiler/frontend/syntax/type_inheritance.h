//
//  type_inheritance.h
//  c_compiler
//

#ifndef type_inheritance_h
#define type_inheritance_h

#include "type_core.h"

bool StructHasVirtualBases(Struct* str);

// Whether `func` is a destructor of a class with virtual bases, which takes the
// hidden complete-object flag after `this`.  Virtual calls do not pass it:
// a vtable slot always destroys the complete object.
bool CXXDestructorTakesCompleteObjectFlag(TypeRecord* func);

// Whether destroying an object of `type` (a class, or array of class objects)
// runs any non-trivial destructor.  Computed structurally so it is correct for
// template instantiations whose cached triviality flag is stale.
bool TypeHasNonTrivialDestructor(TypeRecord* type);
Symbol* StructFindVBTableSymbol(Struct* complete, Struct* source,
                                int source_offset);
Symbol* StructFindVTableSymbol(Struct* complete, Struct* source,
                               int source_offset);

#endif /* type_inheritance_h */
