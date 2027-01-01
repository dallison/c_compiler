//
//  init_semantics.c
//  c_compiler
//
//  Created by David Allison on 12/2/17.
//  Copyright © 2017 David Allison. All rights reserved.
//
#include <assert.h>
#include <limits.h>

#include "init_semantics.h"
#include <stdlib.h>
#include "compiler.h"
#include "constexpr.h"
#include "expr_evaluator.h"
#include "expr_semantics.h"
#include "expr_semantics_internal.h"
#include "list.h"
#include "member_pointer.h"
#include "syntax.h"
#include "type_special_member.h"

// The semantic analysis of an initializer converts the tree
// of initializers into a single braced initializer containing
// designated initializers only.  This is to simplify both
// semantic analysis and code generation.

// INodes are lazy initialized because arrays might be huge and we don't
// want to allocate a ton of memory for the indexes if they are never
// initialized.
// For example, this is common:
// int array[1000000] = {0};
//
// We don't want to allocate 1000000 INodes for the elements when only one
// is initialized.  Sequential initializers double the number of children
// added to the array INode every time we run out of them.  A designated
// initializer that jumps to a high index materializes only that slot: the
// holes are zero at rest, and FlattenINode emits only nodes that have a
// value.  Filling 0..N for `{ [N] = x }` is what used to hang on a large
// but still representable designator.

typedef enum {
  kIScalar,      // Scalar with an initialization expression.
  kIArray,       // Array with inode for every element.
  kIStruct,      // Struct/union with inode for every member.
} IKind;

// Instance Node.
// These form an instance tree for all values that can be initialized.
typedef struct INode {
  IKind kind;
  TypeRecord* type;     // Not owned.
  ASTNode* expr;        // Not owned.
  struct INode* parent;
  struct INode* next;     // Not owned.
  struct INode* current;  // Not owned.
  Vector children;
  size_t index;             // Index into parent.
  size_t max_child_index;   // Highest child->index appended to children.
  bool is_base_subobject;
  int num_initializers;  // Number of initializers for this node.
} INode;

INode* BuildINode(TypeRecord* type, INode* parent);

static bool StructMemberIsObjectMember(StructMember* member) {
  return member != NULL && member->symbol != NULL && !member->is_static &&
         !member->is_member_function &&
         !StorageIs(member->symbol->storage, STO(typedef));
}

static bool StructInitializationTypesMatch(TypeRecord* expr_type,
                                           TypeRecord* target_type) {
  if (!TypeIsStructOrUnion(expr_type) || !TypeIsStructOrUnion(target_type) ||
      expr_type->info.struct_info == NULL ||
      target_type->info.struct_info == NULL) {
    return false;
  }
  if (TypeEqual(expr_type, target_type)) {
    return true;
  }
  TypeRecordQualifierOverlay expr_overlay;
  TypeRecordQualifierOverlay target_overlay;
  bool same_unqualified_type = TypeEqual(
      TypeRecordOverlayQualifiers(&expr_overlay, expr_type, kQualPlain),
      TypeRecordOverlayQualifiers(&target_overlay, target_type, kQualPlain));
  if (same_unqualified_type) {
    return true;
  }
  Struct* expr_struct = expr_type->info.struct_info;
  Struct* target_struct = target_type->info.struct_info;
  if (expr_struct == target_struct) {
    return true;
  }
  if (expr_struct->is_union != target_struct->is_union) {
    return false;
  }
  size_t expr_index = 0;
  size_t target_index = 0;
  bool matched_member = false;
  for (;;) {
    while (expr_index < expr_struct->members.length &&
           !StructMemberIsObjectMember(
               expr_struct->members.value.p[expr_index])) {
      expr_index++;
    }
    while (target_index < target_struct->members.length &&
           !StructMemberIsObjectMember(
               target_struct->members.value.p[target_index])) {
      target_index++;
    }
    if (expr_index == expr_struct->members.length ||
        target_index == target_struct->members.length) {
      return matched_member &&
             expr_index == expr_struct->members.length &&
             target_index == target_struct->members.length;
    }
    StructMember* expr_member = expr_struct->members.value.p[expr_index++];
    StructMember* target_member =
        target_struct->members.value.p[target_index++];
    if (!StringEqualString(&expr_member->symbol->name,
                           &target_member->symbol->name) ||
        (!TypeEqual(expr_member->symbol->type, target_member->symbol->type) &&
         !StructInitializationTypesMatch(expr_member->symbol->type,
                                         target_member->symbol->type))) {
      return false;
    }
    matched_member = true;
  }
}

static INode* NewINode(IKind kind, TypeRecord* type, INode* parent) {
  INode* inode = malloc(sizeof(INode));
  inode->kind = kind;
  inode->type = type;
  inode->expr = NULL;
  inode->parent = parent;
  inode->next = NULL;
  inode->current = NULL;
  inode->index = 0;
  inode->is_base_subobject = false;
  inode->num_initializers = 0;
  VectorInit(&inode->children);
  return inode;
}

// Append all struct members to INode.
static void AppendStructMembers(INode* inode) {
  if (inode->children.length > 0) {
    // Already done.
    return;
  }
  TypeRecord* type = inode->type;
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    // Recovery can leave a struct-or-union type without a definition.
    return;
  }
  INode* prev = NULL;
  // An aggregate has only public bases to initialize.  A class that is not an
  // aggregate is never initialized element by element from user braces, but
  // the image of a constant-initialized object (see ConstexprObjectInitializer)
  // names every non-virtual base, private and protected ones too.  Without a
  // child for such a base its initializer lands on the next subobject.
  bool aggregate = type->info.struct_info->is_aggregate;
  for (size_t i = 0; i < type->info.struct_info->bases.length; i++) {
    CXXBaseSpecifier* base = type->info.struct_info->bases.value.p[i];
    if (base == NULL || base->is_virtual ||
        (aggregate && base->access != kAccessPublic) || base->type == NULL) {
      continue;
    }
    INode* child = BuildINode(base->type, inode);
    child->index = i;
    child->is_base_subobject = true;
    VectorAppend(&inode->children, child);
    if (!type->info.struct_info->is_union) {
      if (prev != NULL) {
        prev->next = child;
      }
      prev = child;
    }
  }
  size_t num_children = type->info.struct_info->members.length;
  for (size_t i = 0; i < num_children; i++) {
    StructMember* member = type->info.struct_info->members.value.p[i];
    if (!StructMemberIsObjectMember(member)) {
      continue;
    }
    INode* child = BuildINode(member->symbol->type, inode);
    child->index = i;
    VectorAppend(&inode->children, child);
    if (type->info.struct_info->is_union) {
      // All members of union don't have a next pointer.
    } else {
      // Struct members are chained together.
      if (prev != NULL) {
        prev->next = child;
      }
      prev = child;
    }
  }
  if (inode->children.length > 0) {
    // Current node is first child.
    inode->current = (INode*)inode->children.value.p[0];
  }
}

// Append more elements into the array INode.
// Sequential growth (`min == 0`) doubles the number of children, assigning
// consecutive indices after the last child's index:
//   1 child -> 2, 2 -> 4, ... until a fixed bound is reached.
// A designated jump (`min > 0`) adds only the requested slot.  Children are
// looked up by `index`, not by vector position, so holes need not exist as
// INodes.
static void AppendArrayINodeChildren(INode* inode, size_t min) {
  size_t first = inode->children.length;
  INode* prev = VectorLast(&inode->children);
  bool flexible = inode->type->info.array.is_flexible;
  size_t fixed = (size_t)inode->type->info.array.size.fixed;

  if (min > 0) {
    if (first > 0 && min <= inode->max_child_index) {
      if (min < first) {
        INode* direct = inode->children.value.p[min];
        if (direct->index == min && !direct->is_base_subobject) {
          return;
        }
      }
      for (size_t i = 0; i < first; i++) {
        INode* child = inode->children.value.p[i];
        if (child->index == min && !child->is_base_subobject) {
          return;
        }
      }
    }
    if (!flexible && min >= fixed) {
      return;
    }
    INode* child = BuildINode(inode->type->next, inode);
    child->index = min;
    VectorAppend(&inode->children, child);
    if (first == 0 || min > inode->max_child_index) {
      inode->max_child_index = min;
    }
    if (prev != NULL) {
      prev->next = child;
    }
    if (first == 0) {
      inode->current = child;
    }
    return;
  }

  // Only append if we're out of sequential nodes.
  if (inode->current != prev || (!flexible && first == fixed)) {
    return;
  }
  size_t next_index = prev == NULL ? 0 : prev->index + 1;
  if (!flexible && next_index >= fixed) {
    return;
  }
  size_t to_add = first == 0 ? 1 : first;
  if (!flexible) {
    size_t remaining = fixed - next_index;
    if (to_add > remaining) {
      to_add = remaining;
    }
  }
  for (size_t i = 0; i < to_add; i++) {
    INode* child = BuildINode(inode->type->next, inode);
    child->index = next_index + i;
    VectorAppend(&inode->children, child);
    if (prev != NULL) {
      prev->next = child;
    }
    prev = child;
  }
  if (to_add > 0) {
    size_t last_idx = next_index + to_add - 1;
    if (first == 0 || last_idx > inode->max_child_index) {
      inode->max_child_index = last_idx;
    }
  }
  if (first == 0) {
    inode->current = (INode*)inode->children.value.p[0];
  }
}


INode* BuildINode(TypeRecord* type, INode* parent) {
  IKind kind = kIScalar;
  if (TypeIsStructOrUnion(type)) {
    kind = kIStruct;
  } else if (TypeIsArray(type) || TypeIsVector(type)) {
    kind = kIArray;
  }
  return NewINode(kind, type, parent);
}

void LazyInitINode(INode* inode) {
  switch (inode->kind) {
    case kIArray:
      AppendArrayINodeChildren(inode, 0);
      break;
    case kIStruct:
      AppendStructMembers(inode);
      break;
    case kIScalar:
      break;
  }
}

static void DeleteINodeChild(INode* child) {
  VectorDestructWithContents(&child->children,
                            (VectorElementDestructor)DeleteINodeChild, /*free_element=*/true);

}

static void DeleteINode(INode* inode) {
  VectorDestructWithContents(&inode->children,
                           (VectorElementDestructor)DeleteINodeChild, /*free_element=*/true);
  free(inode);
}

static bool AdvanceCurrent(INode* inode) {
  if (inode == NULL) {
    return true;
  }
  if (inode->kind == kIArray) {
    // Append some of remaining children.
    AppendArrayINodeChildren(inode, 0);
  }
  if (inode->kind == kIScalar || inode->current == NULL ||
      inode->current->next == NULL) {
    AdvanceCurrent(inode->parent);
    return true;
  }
  inode->current = inode->current->next;
  return true;
}

static bool InitCurrentAndAdvance(INode* inode, ASTNode* expr, bool constants_only);
static bool InitializeINode(INode* inode, ASTNode* init_expr, bool constants_only);

static ASTNode* IdentityCloneNodeForInitializer(ASTNode* node, void* data) {
  (void)data;
  return node;
}

static ASTNode* CloneInitializer(ASTNode* init) {
  if (init == NULL) {
    return NULL;
  }
  if (init->op == AST_OP(expr_init)) {
    ExpressionInitializerASTNode* expr_init =
        (ExpressionInitializerASTNode*)init;
    return NewExpressionInitializerASTNode(
        ASTNodeClone(expr_init->expr, IdentityCloneNodeForInitializer, NULL,
                     NULL),
        init->location);
  }
  return ASTNodeClone(init, IdentityCloneNodeForInitializer, NULL, NULL);
}

static bool INodeWasInitialized(INode* inode);

// True for a non-aggregate class subobject, which `{}` initializes by calling
// its default constructor rather than by zeroing it.
static bool CXXINodeNeedsConstructor(INode* inode) {
  if (inode->kind != kIStruct || inode->type->info.struct_info == NULL) {
    return false;
  }
  Struct* info = inode->type->info.struct_info;
  return !info->is_union && !info->is_aggregate &&
         (info->tag_symbol == NULL || !info->tag_symbol->flags.invented);
}

// True if `{}` initialization of a `type` object does more than zero it: some
// subobject has a constructor or a default member initializer.
static bool CXXTypeNeedsMemberInitialization(TypeRecord* type) {
  while (TypeIsArray(type)) {
    if (type->info.array.is_flexible || type->info.array.size.fixed <= 0) {
      return false;
    }
    type = type->next;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* info = type->info.struct_info;
  if (info->is_union) {
    return false;
  }
  if (!info->is_aggregate) {
    return info->tag_symbol == NULL || !info->tag_symbol->flags.invented;
  }
  for (size_t i = 0; i < info->bases.length; i++) {
    CXXBaseSpecifier* base = info->bases.value.p[i];
    if (base != NULL && CXXTypeNeedsMemberInitialization(base->type)) {
      return true;
    }
  }
  for (size_t i = 0; i < info->members.length; i++) {
    StructMember* member = info->members.value.p[i];
    if (StructMemberIsObjectMember(member) &&
        (member->default_initializer != NULL ||
         CXXTypeNeedsMemberInitialization(member->symbol->type))) {
      return true;
    }
  }
  return false;
}

// Gives every element of a fixed-size array an INode, so the elements no
// initializer reached can still be value-initialized.
static void MaterializeArrayINodeChildren(INode* inode) {
  size_t fixed = (size_t)inode->type->info.array.size.fixed;
  for (size_t index = 0; index < fixed; index++) {
    bool present = false;
    for (size_t i = 0; i < inode->children.length && !present; i++) {
      present = ((INode*)inode->children.value.p[i])->index == index;
    }
    if (!present) {
      INode* child = BuildINode(inode->type->next, inode);
      child->index = index;
      VectorAppend(&inode->children, child);
    }
  }
}

// [dcl.init.aggr]/5: a subobject no initializer reached is copy-initialized
// from `{}`, which runs a class's default constructor.
static void ValueInitializeOmittedClass(INode* inode, bool constants_only,
                                        SourceLocation location) {
  if (!constants_only && CXXINodeNeedsConstructor(inode) &&
      !INodeWasInitialized(inode)) {
    InitializeINode(inode,
                    NewBracedInitializerASTNode(NewVector(), inode->type,
                                                location),
                    constants_only);
  }
}

// The vptr value of class subobject `inode` when no constructor initializes
// it: the address point of its complete object's vtable for the slot at
// `vptr_offset` within `inode`.  A base class subobject belongs to its parent's
// object.  NULL while the vtables do not exist yet.
static ASTNode* CXXINodeVPtrInitializer(INode* inode, int vptr_offset,
                                        SourceLocation location) {
  while (inode->is_base_subobject && inode->parent != NULL) {
    Struct* derived = inode->parent->type->info.struct_info;
    CXXBaseSpecifier* base = derived->bases.value.p[inode->index];
    vptr_offset += base->byte_offset;
    inode = inode->parent;
  }
  Symbol* vtable = SyntaxCXXVTableForVPtrOffset(inode->type->info.struct_info,
                                                vptr_offset);
  if (vtable == NULL) {
    return NULL;
  }
  // The address point follows the offset-to-top and type_info entries.
  ASTNode* address = NewBinaryASTNode(
      AST_OP(plus), NULL, location, NewIdentifierASTNode(vtable, location),
      NewIntConstantASTNode(2, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                            location));
  return NewExpressionInitializerASTNode(address, location);
}

static void ApplyCXXDefaultMemberInitializers(INode* inode,
                                              bool constants_only,
                                              SourceLocation location) {
  if (!CompilerIsCXX() || inode == NULL) {
    return;
  }
  // The whole (sub)object is initialized by a single expression, e.g. copy-
  // initialization from another object of the same class, or a call whose
  // return value is constructed directly into this storage.  That expression
  // supplies every member, so applying the class's default member initializers
  // here would emit them *after* the initializing expression and overwrite it.
  if (inode->expr != NULL) {
    return;
  }
  if (inode->kind != kIStruct) {
    if (inode->kind == kIArray && TypeIsArray(inode->type) &&
        CXXTypeNeedsMemberInitialization(inode->type)) {
      MaterializeArrayINodeChildren(inode);
    }
    for (size_t i = 0; i < inode->children.length; i++) {
      INode* child = inode->children.value.p[i];
      // Lazy child creation can run past the bound an unsized array was
      // given from its initializers.
      if (inode->kind == kIArray && TypeIsArray(inode->type) &&
          !inode->type->info.array.is_flexible &&
          child->index >= (size_t)inode->type->info.array.size.fixed) {
        continue;
      }
      ValueInitializeOmittedClass(child, constants_only, location);
      ApplyCXXDefaultMemberInitializers(child, constants_only, location);
    }
    return;
  }
  LazyInitINode(inode);
  for (size_t i = 0; i < inode->children.length; i++) {
    INode* child = inode->children.value.p[i];
    if (child == NULL) {
      continue;
    }
    StructMember* member =
        child->is_base_subobject
            ? NULL
            : inode->type->info.struct_info->members.value.p[child->index];
    if (member != NULL && member == inode->type->info.struct_info->vptr_member &&
        child->expr == NULL) {
      // A class value-initialized member by member still gets the vptr its
      // implicit default constructor would store.
      ASTNode* vptr =
          CXXINodeVPtrInitializer(inode, member->byte_offset, location);
      if (vptr != NULL) {
        InitializeINode(child, vptr, constants_only);
      }
    } else if (member != NULL && member->default_initializer != NULL &&
               child->expr == NULL && child->children.length == 0) {
      ASTNode* default_init = CloneInitializer(member->default_initializer);
      if (default_init != NULL) {
        InitializeINode(child, default_init, constants_only);
      }
    } else if (!inode->type->info.struct_info->is_union) {
      ValueInitializeOmittedClass(child, constants_only, location);
    }
    ApplyCXXDefaultMemberInitializers(child, constants_only, location);
  }
}

// True if zero-initializing a `type` object stores a data member pointer,
// whose null value is not all-zero bits.
static bool TypeZeroInitStoresDataMemberPointer(TypeRecord* type) {
  if (type == NULL) {
    return false;
  }
  while (TypeIsArray(type)) {
    if (type->info.array.is_flexible || type->info.array.size.fixed <= 0) {
      return false;
    }
    type = type->next;
  }
  if (TypeIsMemberPointer(type)) {
    return !TypeIsMemberFunctionPointer(type);
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* info = type->info.struct_info;
  for (size_t i = 0; i < info->bases.length; i++) {
    CXXBaseSpecifier* base = info->bases.value.p[i];
    if (base != NULL && TypeZeroInitStoresDataMemberPointer(base->type)) {
      return true;
    }
  }
  for (size_t i = 0; i < info->members.length; i++) {
    StructMember* member = info->members.value.p[i];
    if (!StructMemberIsObjectMember(member)) {
      continue;
    }
    if (TypeZeroInitStoresDataMemberPointer(member->symbol->type)) {
      return true;
    }
    if (info->is_union) {
      // Zero-initializing a union initializes its first member only.
      return false;
    }
  }
  return false;
}

ASTNode* NewNullMemberPointerConstant(TypeRecord* type,
                                      SourceLocation location) {
  MemberPointerValue null_value;
  MemberPointerEncodeNull(type, &null_value);
  return NewIntConstantASTNode(null_value.ptr, TypeRecordCopy(type), location);
}

// [dcl.init]/6: subobjects that no initializer reached are zero-initialized,
// which makes a data member pointer null.  Give each such pointer its null
// value; the rest of the object is zero-filled.  Unless `through_constructors`,
// a class subobject that a constructor initializes is left to it.
static void ApplyNullDataMemberPointers(INode* inode, bool through_constructors,
                                        SourceLocation location) {
  if (inode == NULL || inode->expr != NULL ||
      !TypeZeroInitStoresDataMemberPointer(inode->type)) {
    return;
  }
  switch (inode->kind) {
    case kIScalar:
      inode->expr = NewNullMemberPointerConstant(inode->type, location);
      return;
    case kIArray:
      if (!TypeIsArray(inode->type)) {
        return;
      }
      MaterializeArrayINodeChildren(inode);
      break;
    case kIStruct:
      if (!through_constructors && CXXINodeNeedsConstructor(inode)) {
        return;
      }
      LazyInitINode(inode);
      if (inode->type->info.struct_info->is_union) {
        if (!INodeWasInitialized(inode) && inode->children.length > 0) {
          ApplyNullDataMemberPointers(inode->children.value.p[0],
                                      through_constructors, location);
        }
        return;
      }
      break;
  }
  for (size_t i = 0; i < inode->children.length; i++) {
    INode* child = inode->children.value.p[i];
    if (inode->kind == kIArray && !inode->type->info.array.is_flexible &&
        child->index >= (size_t)inode->type->info.array.size.fixed) {
      continue;
    }
    ApplyNullDataMemberPointers(child, through_constructors, location);
  }
}

static bool StringLiteralMatchesCharacterArray(TypeRecord* array_element,
                                               TypeRecord* literal_element) {
  if (array_element == NULL || literal_element == NULL) {
    return false;
  }
  TypeRecordCalculateSize(array_element);
  TypeRecordCalculateSize(literal_element);
  if (array_element->size != literal_element->size) {
    return false;
  }
  // Unicode encodings (char8/16/32) must match.  Ordinary and wide string
  // literals may initialize any character type of the same width: C allows
  // char / signed char / unsigned char, and wchar_t is often a typedef to
  // int or unsigned short.
  if (TypeChar8IdentityDiffers(array_element, literal_element)) {
    return false;
  }
  // C++ `wchar_t` is its own type: only `L"..."` initializes a `wchar_t[]`,
  // and `L"..."` initializes nothing else ([dcl.init.string]).
  if (TypeIsWchar(array_element) || TypeIsWchar(literal_element)) {
    return TypeIsWchar(array_element) && TypeIsWchar(literal_element);
  }
  return TypeIsCharFamily(array_element) || TypeIsInt(array_element);
}

static bool InitArrayAndAdvance(INode* inode, ASTNode* expr, bool constants_only) {
  // A string literal initializes an array of characters as a whole.  Any other
  // array (`std::string s[][2] = {"a", "b"}`, `const char* p[] = {"a"}`, or an
  // array of character arrays) is brace-elided, and the literal initializes its
  // first element.
  TypeRecord* array_element = inode->type->next;
  bool elements_take_literal =
      array_element != NULL && !TypeIsArray(array_element) &&
      !TypeIsStructOrUnion(array_element) && !TypeIsPointer(array_element) &&
      !TypeIsMemberPointer(array_element);
  if ((expr->op == AST_OP(string) || expr->op == AST_OP(string_wide)) &&
      !elements_take_literal) {
    AppendArrayINodeChildren(inode, 0);
    return InitCurrentAndAdvance(inode->current, expr, constants_only);
  }
  if (expr->op == AST_OP(string) || expr->op == AST_OP(string_wide)) {
    TypeRecord* literal_element =
        TypeIsArray(expr->type) ? expr->type->next : NULL;
    if (!StringLiteralMatchesCharacterArray(inode->type->next,
                                            literal_element)) {
      SemanticError(expr,
                    "String literal encoding does not match character array "
                    "element type");
    } else {
      ConstantASTNode* literal = (ConstantASTNode*)expr;
      TypeRecordCalculateSize(literal_element);
      size_t element_size = (size_t)literal_element->size;
      size_t string_length = literal->value.string->length / element_size + 1;
      if (!inode->type->info.array.is_flexible) {
        if (string_length > inode->type->info.array.size.fixed + 1) {
          SemanticError(expr, "Too many initializers for character array");
        }
      } else {
        inode->type->info.array.is_flexible = false;
        inode->type->info.array.size.fixed = (int)string_length;
        TypeRecordCalculateSize(inode->type);
      }
      inode->expr = ASTNodeMove(expr);
      expr->type->size = inode->type->size;
      return AdvanceCurrent(inode->parent);
    }
  }
  // Lazy init of half of remaining array members.
  AppendArrayINodeChildren(inode, 0);
  return InitCurrentAndAdvance(inode->current, expr, constants_only);
}

static bool HasStaticAddress(ASTNode* expr) {
  if (expr == NULL) {
    return false;
  }
  if (TypeIsArray(expr->type) || TypeIsFunction(expr->type)) {
    return true;
  }
  if (expr->op == AST_OP(address) || expr->op == AST_OP(label_address)) {
    return true;
  }
  if (expr->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)expr)->symbol;
    if (symbol != NULL && CompilerSymbolIsMetaPromotedStatic(symbol)) {
      return true;
    }
    if (symbol != NULL &&
        CompilerMetaPromotedPointerTarget(symbol) != NULL) {
      return true;
    }
  }
  // An address stays an address through a cast between pointer types, and
  // through adding a constant to it or subtracting one from it.  The encoding of
  // such an initializer (see NewSymbolInitializer) is what decides whether the
  // result really is a link-time constant; this only has to avoid rejecting the
  // expression before it gets that far.
  if (expr->op == AST_OP(cast) && TypeIsPointer(expr->type)) {
    return HasStaticAddress(((CastASTNode*)expr)->expr);
  }
  if ((expr->op == AST_OP(plus) || expr->op == AST_OP(minus)) &&
      ASTNodeGetShape(expr) == kASTShapeBinary && TypeIsPointer(expr->type)) {
    BinaryASTNode* arithmetic = (BinaryASTNode*)expr;
    return HasStaticAddress(arithmetic->left) ||
           (expr->op == AST_OP(plus) && HasStaticAddress(arithmetic->right));
  }
  return false;
}

// The lvalue a constant reference initializer binds to: an object or function
// with static storage duration, or a subobject of one.
static bool DesignatesStaticObject(ASTNode* expr) {
  if (expr == NULL) {
    return false;
  }
  switch (expr->op) {
    case AST_OP(identifier): {
      Symbol* symbol = ((IdentifierASTNode*)expr)->symbol;
      return symbol != NULL && !symbol->flags.is_argument &&
             !symbol->flags.is_temp && !TypeIsReference(symbol->type) &&
             !StorageIs(symbol->storage, STO(thread)) &&
             (TypeIsFunction(symbol->type) || !symbol->flags.is_local ||
              StorageIs(symbol->storage, STO(static)));
    }
    case AST_OP(dot):
      return ASTNodeGetShape(expr) == kASTShapeBinary &&
             DesignatesStaticObject(((BinaryASTNode*)expr)->left);
    case AST_OP(arrow):
      return ASTNodeGetShape(expr) == kASTShapeBinary &&
             HasStaticAddress(((BinaryASTNode*)expr)->left);
    case AST_OP(subscript): {
      if (ASTNodeGetShape(expr) != kASTShapeBinary) {
        return false;
      }
      ASTNode* base = ((BinaryASTNode*)expr)->left;
      return base != NULL && (TypeIsArray(base->type)
                                  ? DesignatesStaticObject(base)
                                  : HasStaticAddress(base));
    }
    case AST_OP(contents):
      return ASTNodeGetShape(expr) == kASTShapeUnary &&
             HasStaticAddress(((UnaryASTNode*)expr)->sub);
    case AST_OP(call):
    case AST_OP(inline_call):
      // A call that returns a reference is an lvalue.  Static emission
      // resolves `&Mapping::tagset()` to the referred-to static object.
      return expr->value_category == kValueCategoryLvalue;
    case AST_OP(cast):
      return DesignatesStaticObject(((CastASTNode*)expr)->expr);
    default:
      return false;
  }
}

bool CXXNamesConstexprPointerConstant(ASTNode* expr) {
  if (!CompilerIsCXX() || expr == NULL || expr->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)expr)->symbol;
  return symbol != NULL && symbol->type != NULL &&
         symbol->flags.is_constexpr && symbol->flags.value_set &&
         !StorageIs(symbol->storage, STO(thread)) &&
         (TypeIsPointer(symbol->type) || TypeIsNullPointer(symbol->type));
}

bool InitializerIsLinkTimeConstant(ASTNode* init) {
  if (init == NULL) {
    return true;
  }
  switch (init->op) {
    case AST_OP(braced_init): {
      BracedInitializerASTNode* braced = (BracedInitializerASTNode*)init;
      for (size_t i = 0; i < braced->initializers->length; i++) {
        if (!InitializerIsLinkTimeConstant(
                (ASTNode*)VectorGet(braced->initializers, i))) {
          return false;
        }
      }
      return true;
    }
    case AST_OP(designated_init):
      return InitializerIsLinkTimeConstant(
          ((DesignatedInitializerASTNode*)init)->init);
    case AST_OP(expr_init):
      return InitializerIsLinkTimeConstant(
          ((ExpressionInitializerASTNode*)init)->expr);
    default:
      if (IsConstantExpression(init) || HasStaticAddress(init) ||
          CXXNamesConstexprPointerConstant(init)) {
        return true;
      }
      // Constexpr calls that fold to a relocatable pointer are link-time
      // constants.  Protobuf TcParse tables need both:
      //   SingularVarintNoZag1() → &FastV8S1   (function pointer)
      //   class_data_.base()     → &header     (object pointer)
      // Without this, the table is emitted as COMMON (zero BSS) until
      // init_array runs, so TagDispatch calls a null function pointer.
      //
      // Only probe call expressions (evaluating `new (nothrow)` emits
      // diagnostics).  Accept the fold only when it names a static object or
      // function — string_view::data() can fold but is not a valid emitter
      // reloc ("need address of variable").
      if (CompilerIsCXX() && init->type != NULL &&
          (TypeIsPointer(init->type) || TypeIsNullPointer(init->type))) {
        ASTNode* operand = init;
        while (operand->op == AST_OP(cast) &&
               ((CastASTNode*)operand)->expr != NULL) {
          operand = ((CastASTNode*)operand)->expr;
        }
        if (operand->op == AST_OP(call)) {
          ASTNode* folded = ConstexprFoldPointerExpression(init);
          if (folded != NULL) {
            ASTNode* folded_value = folded;
            while (folded_value->op == AST_OP(cast) &&
                   ((CastASTNode*)folded_value)->expr != NULL) {
              folded_value = ((CastASTNode*)folded_value)->expr;
            }
            bool ok = false;
            if (CXXNamesConstexprPointerConstant(folded_value)) {
              ok = true;
            } else if (folded_value->op == AST_OP(address) &&
                       ASTNodeGetShape(folded_value) == kASTShapeUnary) {
              ok = DesignatesStaticObject(((UnaryASTNode*)folded_value)->sub);
            } else if (TypeIsFunctionPointer(init->type)) {
              ok = HasStaticAddress(folded_value);
            }
            ASTNodeDelete(folded);
            return ok;
          }
        }
      }
      return false;
  }
}

// Initialize the current node and advance to the next.  Returns true
// if the initialization is valid.
static ASTNode* FoldRequiredScalarConstant(ASTNode* expr) {
  ASTNode* is_same_folded = CXXFoldIsSameVExpression(expr);
  if (is_same_folded != expr) {
    return is_same_folded;
  }
  ASTNode* folded = NULL;
  if (TypeIsInt128(expr->type)) {
    int64_t lo = 0;
    int64_t hi = 0;
    if (EvaluateInt128Constant(expr, &lo, &hi)) {
      folded = NewInt128ConstantASTNode(lo, hi, expr->type, expr->location);
    }
  } else if (TypeIsIntegral(expr->type)) {
    int64_t value;
    if (EvaluateIntegerExpression(expr, &value)) {
      folded =
          NewIntConstantASTNode(value, expr->type, expr->location);
    }
  } else if (TypeUsesLongDoubleRepresentation(expr->type)) {
    // A constant node holds a host double; folding a value it cannot represent
    // exactly would drop the extra precision.
    FPBits bits;
    if (EvaluateLongDoubleExpression(expr, &bits)) {
      int format = compiler->long_double_format;
      double value = FPBitsToF64(bits, format);
      if (FPCompare(bits, FPBitsFromF64(value, format), format) == 0) {
        folded = NewRealConstantASTNode(value, expr->type, expr->location);
      }
    }
  } else if (TypeIsFloatingPoint(expr->type)) {
    double value;
    if (EvaluateFloatingPointExpression(expr, &value)) {
      folded =
          NewRealConstantASTNode(value, expr->type, expr->location);
    }
  } else if (expr->type != NULL &&
             (TypeIsPointer(expr->type) || TypeIsNullPointer(expr->type))) {
    // Every `std::nullptr_t` value is the null pointer, so a named one
    // (`P::shared_destroy` declared `static constexpr auto ... = nullptr`)
    // converts to a null pointer constant.
    ASTNode* operand = expr;
    while (operand->op == AST_OP(cast) && ((CastASTNode*)operand)->expr != NULL) {
      operand = ((CastASTNode*)operand)->expr;
    }
    if (operand->op == AST_OP(identifier) && TypeIsNullPointer(operand->type)) {
      folded = NewIntConstantASTNode(0, expr->type, expr->location);
    } else if (TypeIsPointer(expr->type)) {
      // A pointer constant may be a conditional or a constexpr call
      // (`cond ? &a : &b`, `get_hash_slot_fn()`).  Those are not integer
      // constants; fold them to the selected function or object address.
      folded = ConstexprFoldPointerExpression(expr);
    }
  } else if (expr->type != NULL && TypeIsMemberPointer(expr->type)) {
    expr = CXXFoldIsSameVExpression(expr);
    MemberPointerValue pm_value;
    if (MemberPointerTryEvaluateConstant(expr, expr->type, &pm_value)) {
      folded = NewIntConstantASTNode(pm_value.ptr, expr->type, expr->location);
    }
  }
  if (folded == NULL) {
    return expr;
  }
  if (TypeIsIntegral(expr->type)) {
    // A literal stays a literal; a named constant (`const int z = 0`) is not
    // one.
    folded->flags |= expr->op == AST_OP(number)
                         ? expr->flags & kASTFoldedConstant
                         : kASTFoldedConstant;
  }
  ASTNode* parent = expr->parent;
  int child_id = expr->child_id;
  if (parent != NULL) {
    ASTNodeReplaceChild(parent, child_id, folded, true);
  } else {
    ASTNodeDelete(expr);
  }
  folded->flags |= kASTAnalyzed;
  return folded;
}

// An element is copy-initialized ([dcl.init.aggr]/4): from a glvalue of a class
// whose copy is not trivial, that runs the copy or move constructor; copying
// the bytes would alias what the source owns (a string's buffer).  So does an
// aggregate initialized from a single glvalue of its own class
// ([dcl.init.list]/3.2).
static bool CXXCopiesThroughConstructor(TypeRecord* type, ASTNode* expr) {
  return CompilerIsCXX() && type->info.struct_info != NULL &&
         !CXXTypeIsTriviallyCopyable(type) && ASTNodeIsGLValue(expr);
}

static bool InitCurrentAndAdvance(INode* inode, ASTNode* expr, bool constants_only) {
  if (inode == NULL) {
    return false;
  }
  if (inode->expr != NULL) {
    return false;
  }
  // A compound literal initializing an aggregate is treated as if its
  // brace-enclosed initializer appeared directly here.  Its anonymous object is
  // not separately materialized, which also lets a compound literal serve as a
  // constant initializer for a static aggregate.  A non-aggregate class
  // literal (`(P){P(5)}`) is initialized by its constructor, not member-wise,
  // so it initializes the target as an expression of the same type.  A literal
  // of a different aggregate type is also an expression: `variant<..., N>`
  // initialized from `N{...}` must pass one `N`, not flatten N's members into
  // the variant constructor.
  bool compound_literal_matches_target =
      expr->op == AST_OP(compound_literal) &&
      ((TypeIsStructOrUnion(expr->type) && TypeIsStructOrUnion(inode->type) &&
        StructInitializationTypesMatch(expr->type, inode->type)) ||
       (TypeIsArray(expr->type) && TypeIsArray(inode->type) &&
        TypeEqual(expr->type, inode->type)));
  if (expr->op == AST_OP(compound_literal) &&
      (inode->kind == kIStruct || inode->kind == kIArray) &&
      (TypeIsStructOrUnion(expr->type) || TypeIsArray(expr->type)) &&
      compound_literal_matches_target &&
      !(CompilerIsCXX() && TypeIsStructOrUnion(expr->type) &&
        expr->type->info.struct_info != NULL &&
        !expr->type->info.struct_info->is_aggregate &&
        (expr->type->info.struct_info->tag_symbol == NULL ||
         !expr->type->info.struct_info->tag_symbol->flags.invented))) {
    CompoundLiteralASTNode* cl = (CompoundLiteralASTNode*)expr;
    return InitializeINode(inode, cl->initializer, constants_only);
  }
  bool dependent_initializer =
      constants_only && CompilerIsCXX() &&
      ExpressionIsTemplateDependent(expr);
  bool required_depth_incremented =
      constants_only && !dependent_initializer;
  if (required_depth_incremented) {
    compiler->constant_evaluation_required_depth++;
  }
  expr = AnalyzeExpression(expr);
  if (required_depth_incremented) {
    compiler->constant_evaluation_required_depth--;
  }
  dependent_initializer =
      constants_only && CompilerIsCXX() &&
      ExpressionIsTemplateDependent(expr);
  if (constants_only && !dependent_initializer &&
      !TypeIsReference(inode->type)) {
    expr = FoldRequiredScalarConstant(expr);
  }
  switch (inode->kind) {
    case kIScalar:
      if (constants_only && !dependent_initializer) {
        // Complile-time constants are constant expressions of anything
        // that can be done using a single relocation (something that
        // has a static address).
        FPBits long_double_bits;
        bool constant = TypeIsReference(inode->type)
                            ? DesignatesStaticObject(expr)
                            : IsConstantExpression(expr) ||
                                  HasStaticAddress(expr) ||
                                  (TypeUsesLongDoubleRepresentation(
                                       expr->type) &&
                                   EvaluateLongDoubleExpression(
                                       expr, &long_double_bits));
        if (!constant) {
          SemanticError(expr, "Expression is not a compile-time constant");
        }
      }
      inode->expr = ASTNodeMove(expr);
      assert(inode->expr->op != AST_OP(braced_init));
      return AdvanceCurrent(inode);
      
    case kIArray:
      if (TypeIsVector(inode->type) &&
          TypeEqual(expr->type, inode->type)) {
        if (constants_only && !dependent_initializer) {
          SemanticError(expr,
                        "vector expression is not a compile-time constant");
        }
        inode->expr = ASTNodeMove(expr);
        return AdvanceCurrent(inode->parent);
      }
      return InitArrayAndAdvance(inode, expr, constants_only);
 
    case kIStruct:
      if (StructInitializationTypesMatch(expr->type, inode->type) &&
          CXXCopiesThroughConstructor(inode->type, expr)) {
        SourceLocation location = expr->location;
        expr = AnalyzeExpression(NewCastASTNode(
            TypeRecordCopy(inode->type), location, ASTNodeMove(expr)));
      } else if (CompilerIsCXX() && TypeIsStructOrUnion(expr->type) &&
                 !StructInitializationTypesMatch(expr->type, inode->type) &&
                 CXXFindConvertingConstructorCandidate(
                     inode->type, expr, /*allow_explicit=*/false) == NULL &&
                 SemanticConversionFunctionRank(expr, inode->type) >= 0) {
        // [over.match.copy]: the source's conversion function yields the
        // element itself; a constructor call from its result would copy it.
        SourceLocation location = expr->location;
        expr = AnalyzeExpression(NewCastASTNode(
            TypeRecordCopy(inode->type), location, ASTNodeMove(expr)));
      }
      if (StructInitializationTypesMatch(expr->type, inode->type)) {
        // A struct/union can be initialized by an expression of the same
        // struct/union type (ignoring top-level qualifiers on the source).
        if (constants_only && !dependent_initializer) {
          ASTNode* constant = ConstexprObjectInitializerForExpression(
              inode->type, expr);
          if (constant == NULL) {
            SemanticError(expr, "Expression is not a compile-time constant");
            return true;
          }
          return InitializeINode(inode, constant, true);
        }
        inode->expr = ASTNodeMove(expr);
        return AdvanceCurrent(inode->parent);
      }
      if (TypeIsComplex(inode->type) && !TypeIsComplex(expr->type)) {
        // A complex object is a scalar even though its internal layout is a
        // two-member aggregate.  One scalar initializer initializes the real
        // component and zero-initializes the imaginary component, then moves
        // to the next enclosing subobject.
        AppendStructMembers(inode);
        if (!InitCurrentAndAdvance(inode->current, expr, constants_only)) {
          return false;
        }
        return inode->current != NULL && AdvanceCurrent(inode->current);
      }
      // A non-aggregate class is copy-initialized through a constructor, not
      // by initializing members positionally.  `T arr[] = { src }` with a
      // converting constructor `T(U)` must call that constructor.
      if (CompilerIsCXX() && inode->type->info.struct_info != NULL &&
          !inode->type->info.struct_info->is_aggregate) {
        SourceLocation location = expr->location;
        Vector* elements = NewVector();
        VectorAppend(elements,
                     NewExpressionInitializerASTNode(ASTNodeMove(expr),
                                                     location));
        ASTNode* braced =
            NewBracedInitializerASTNode(elements, inode->type, location);
        ASTNode* constructed =
            LowerCXXBracedClassInitToConstructor(braced, inode->type);
        if (constructed == NULL) {
          SemanticError(braced, "no matching constructor for initialization");
          return true;
        }
        if (constants_only && !dependent_initializer) {
          ASTNode* constant = ConstexprObjectInitializerForExpression(
              inode->type, constructed);
          if (constant == NULL) {
            SemanticError(constructed,
                          "Expression is not a compile-time constant");
            return true;
          }
          return InitializeINode(inode, constant, true);
        }
        inode->expr = ASTNodeMove(constructed);
        return AdvanceCurrent(inode->parent);
      }
      // Lazy append of all struct members.
      AppendStructMembers(inode);
      return InitCurrentAndAdvance(inode->current, expr, constants_only);
  }
}

// An array whose bound comes from its initializer gets one element for every
// index up to the largest designated one, so a designator sets the size of the
// object as well as the amount of work to build it.  The size is held in an
// int, so an index whose array would not fit is rejected before its elements
// are materialized.
static bool ArrayDesignatorBoundFits(INode* inode, int index) {
  if (!inode->type->info.array.is_flexible) {
    // The bound is already known; an index outside it is reported as out of
    // bounds by the caller, and no elements beyond it are built.
    return true;
  }
  TypeRecord* element = inode->type->next;
  TypeRecordCalculateSize(element);
  int element_size = element != NULL && element->size > 0 ? element->size : 1;
  return (int64_t)index + 1 <= (int64_t)INT_MAX / element_size;
}

// Get an inode child given its index, or NULL if index is invalid.
static INode* GetChildAtIndex(INode* inode, size_t index, bool is_base) {
  size_t len = inode->children.length;
  if (index < len) {
    INode* direct = inode->children.value.p[index];
    if (direct->index == index && direct->is_base_subobject == is_base) {
      return direct;
    }
  }
  if (len > 0) {
    INode* last = inode->children.value.p[len - 1];
    if (last->index == index && last->is_base_subobject == is_base) {
      return last;
    }
  }
  for (size_t i = 0; i < len; i++) {
    INode* child = inode->children.value.p[i];
    if (child->index == index && child->is_base_subobject == is_base) {
      return child;
    }
  }
  return NULL;
}

// Given a designator and an inode, find the child inode corresponding
// to the designator.
static INode* FindDesignator(INode* inode,
                             ASTNode* ast_node,
                             Designator* designator) {
  switch (designator->designator_type) {
    case kDesignatorArray: {
      if (inode->kind != kIArray) {
        SemanticError(ast_node, "Use of array designator on a non-array");
        return NULL;
      }
      if (designator->value.array_index < 0) {
        // The index is used unsigned below, where a negative one would ask for
        // an array of nearly the whole address space.
        SemanticError(ast_node,
                      "Array designator [%d] is outside bounds of the array",
                      designator->value.array_index);
        return NULL;
      }
      if (!ArrayDesignatorBoundFits(inode, designator->value.array_index)) {
        SemanticError(ast_node,
                      "Array designator [%d] needs an array larger than this "
                      "compiler can lay out",
                      designator->value.array_index);
        return NULL;
      }
      AppendArrayINodeChildren(inode, (size_t)designator->value.array_index);
      INode* element = GetChildAtIndex(inode,
                                       designator->value.array_index, false);
      if (element == NULL) {
        // Too few elements in array.
        SemanticError(ast_node,
                      "Array designator [%d] is outside bounds of the array",
                      designator->value.array_index);
        return NULL;
      }
      return element;
    }
      
    case kDesignatorStruct: {
      if (inode->kind != kIStruct) {
        SemanticError(ast_node, "Use of struct designator on a non-struct");
        return NULL;
      }
      AppendStructMembers(inode);
      if (inode->type == NULL || inode->type->info.struct_info == NULL) {
        SemanticError(ast_node, "Use of struct designator on a non-struct");
        return NULL;
      }
      Struct* info = inode->type->info.struct_info;
      String* name = NULL;
      if (designator->is_resolved_member) {
        if (designator->value.struct_member != NULL &&
            designator->value.struct_member->symbol != NULL) {
          name = &designator->value.struct_member->symbol->name;
        }
      } else {
        name = designator->value.struct_member_name;
      }
      StructMember* member = NULL;
      // A resolved designator may name an anonymous member itself, which has
      // no name to look up (a constant object image of a union whose active
      // member is an anonymous struct).
      for (size_t i = 0; designator->is_resolved_member &&
                         designator->value.struct_member != NULL &&
                         i < info->members.length;
           i++) {
        if (info->members.value.p[i] == designator->value.struct_member) {
          member = designator->value.struct_member;
          break;
        }
      }
      if (name != NULL && member == NULL) {
        for (size_t i = 0; i < info->members.length; i++) {
          StructMember* candidate = info->members.value.p[i];
          if (!StructMemberIsObjectMember(candidate) || candidate->is_anon) {
            continue;
          }
          if (StringEqualString(&candidate->symbol->name, name)) {
            member = candidate;
            break;
          }
        }
        if (member == NULL) {
          // Injected anonymous-struct names live in this scope's lookup
          // tables but the layout slot is the anonymous member.  Recurse so
          // `{.b = 8, .a = 7}` keeps updating that one union member.
          for (size_t i = 0; i < info->members.length; i++) {
            StructMember* candidate = info->members.value.p[i];
            if (candidate == NULL || !candidate->is_anon ||
                candidate->symbol == NULL ||
                !TypeIsStructOrUnion(candidate->symbol->type) ||
                candidate->symbol->type->info.struct_info == NULL) {
              continue;
            }
            if (FindStructMember(candidate->symbol->type->info.struct_info,
                                 name) != NULL) {
              INode* child = GetChildAtIndex(inode, candidate->index, false);
              if (child == NULL) {
                return NULL;
              }
              return FindDesignator(child, ast_node, designator);
            }
          }
        }
      }
      if (member == NULL) {
        member = name != NULL ? FindStructMember(info, name) : NULL;
      }
      if (member == NULL) {
        const char* shown = name != NULL ? name->value : "<resolved>";
        SemanticError(ast_node, "Unknown struct member %s used in designator",
                      shown);
        return NULL;
      }
      if (TypeIsArray(member->symbol->type) &&
          member->symbol->type->info.array.is_flexible &&
          !designator->is_resolved_member) {
        SemanticError(ast_node, "Use of flexible array member in designator");
        return NULL;
      }
      designator->value.struct_member = member;
      designator->is_resolved_member = true;
      return GetChildAtIndex(inode, member->index, false);
    }

    case kDesignatorBase: {
      if (inode->kind != kIStruct) {
        SemanticError(ast_node, "Use of base designator on a non-struct");
        return NULL;
      }
      AppendStructMembers(inode);
      for (size_t i = 0; i < inode->type->info.struct_info->bases.length; i++) {
        CXXBaseSpecifier* base = inode->type->info.struct_info->bases.value.p[i];
        if (base == designator->value.base ||
            (designator->value.base == NULL && base != NULL &&
             designator->type != NULL &&
             TypeEqual(base->type, designator->type))) {
          designator->value.base = base;
          designator->base_byte_offset = base->byte_offset;
          return GetChildAtIndex(inode, i, true);
        }
      }
      SemanticError(ast_node, "Unknown base class used in designator");
      return NULL;
    }
  }
  return NULL;
}

static StructMember* CXXDirectAssociatedMember(Struct* owner, String* name,
                                               size_t* declaration_order) {
  if (owner == NULL || name == NULL) {
    return NULL;
  }
  StructMember* member = FindStructMember(owner, name);
  if (!StructMemberIsObjectMember(member)) {
    return NULL;
  }

  // A member injected by an anonymous aggregate has the declaration position
  // of that aggregate. FindStructMember also searches base classes, so failure
  // to associate the result with a direct element means it is inherited.
  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* direct = owner->members.value.p[i];
    if (direct == member) {
      if (declaration_order != NULL) {
        *declaration_order = i;
      }
      return member;
    }
    if (direct != NULL && direct->is_anon && direct->symbol != NULL &&
        TypeIsStructOrUnion(direct->symbol->type) &&
        FindStructMember(direct->symbol->type->info.struct_info,
                         &member->symbol->name) != NULL) {
      if (declaration_order != NULL) {
        *declaration_order = i;
      }
      return member;
    }
  }
  return NULL;
}

typedef enum {
  kCXXDesignatedMemberNotFound,
  kCXXDesignatedMemberUnique,
  kCXXDesignatedMemberAmbiguous,
  kCXXDesignatedMemberNonAggregateBase,
} CXXDesignatedMemberStatus;

// Find the path of direct base classes from `owner` to the class that directly
// contains `name`. P2287 only permits that path when every traversed base is an
// aggregate. Multiple matching base subobjects make member lookup ambiguous.
static CXXDesignatedMemberStatus CXXFindDesignatedMemberBasePath(
    Struct* owner, String* name, Vector* path, StructMember** member) {
  StructMember* direct = CXXDirectAssociatedMember(owner, name, NULL);
  if (direct != NULL) {
    if (member != NULL) {
      *member = direct;
    }
    return kCXXDesignatedMemberUnique;
  }

  size_t matches = 0;
  CXXDesignatedMemberStatus selected = kCXXDesignatedMemberNotFound;
  StructMember* selected_member = NULL;
  for (size_t i = 0; owner != NULL && i < owner->bases.length; i++) {
    CXXBaseSpecifier* base = owner->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Vector nested;
    VectorInit(&nested);
    StructMember* nested_member = NULL;
    CXXDesignatedMemberStatus status = CXXFindDesignatedMemberBasePath(
        base->type->info.struct_info, name, &nested, &nested_member);
    if (status == kCXXDesignatedMemberNotFound) {
      VectorDestruct(&nested);
      continue;
    }
    if (status == kCXXDesignatedMemberAmbiguous) {
      VectorDestruct(&nested);
      return kCXXDesignatedMemberAmbiguous;
    }
    matches++;
    if (matches > 1) {
      VectorDestruct(&nested);
      return kCXXDesignatedMemberAmbiguous;
    }
    VectorAppend(path, base);
    for (size_t j = 0; j < nested.length; j++) {
      VectorAppend(path, nested.value.p[j]);
    }
    VectorDestruct(&nested);
    selected =
        status == kCXXDesignatedMemberNonAggregateBase ||
                !base->type->info.struct_info->is_aggregate
            ? kCXXDesignatedMemberNonAggregateBase
            : kCXXDesignatedMemberUnique;
    selected_member = nested_member;
  }
  if (matches == 1 && member != NULL) {
    *member = selected_member;
  }
  return selected;
}

// Resolve a source `.member` designator. For an inherited member in C++29,
// prepend internal base-class designators so the existing initializer tree,
// constexpr evaluator, and code generators initialize the correct subobject.
static CXXDesignatedMemberStatus CXXResolveDesignatedMemberPath(
    INode* inode, ASTNode* initializer, StructMember** member) {
  if (inode == NULL || inode->kind != kIStruct || initializer == NULL ||
      initializer->op != AST_OP(designated_init)) {
    return kCXXDesignatedMemberNotFound;
  }
  DesignatedInitializerASTNode* designated =
      (DesignatedInitializerASTNode*)initializer;
  if (designated->designators == NULL ||
      designated->designators->length == 0) {
    return kCXXDesignatedMemberNotFound;
  }
  Designator* first = designated->designators->value.p[0];
  if (first == NULL || first->designator_type != kDesignatorStruct) {
    return kCXXDesignatedMemberNotFound;
  }
  String* name = first->is_resolved_member
                     ? &first->value.struct_member->symbol->name
                     : first->value.struct_member_name;
  Struct* owner = inode->type->info.struct_info;
  StructMember* direct = CXXDirectAssociatedMember(owner, name, NULL);
  if (direct != NULL) {
    if (member != NULL) {
      *member = direct;
    }
    return kCXXDesignatedMemberUnique;
  }

  Vector bases;
  VectorInit(&bases);
  StructMember* inherited = NULL;
  CXXDesignatedMemberStatus status =
      CXXFindDesignatedMemberBasePath(owner, name, &bases, &inherited);
  if ((status == kCXXDesignatedMemberUnique ||
       status == kCXXDesignatedMemberNonAggregateBase) &&
      bases.length > 0) {
    Vector* resolved = NewVector();
    for (size_t i = 0; i < bases.length; i++) {
      VectorAppend(resolved, NewCXXBaseDesignator(bases.value.p[i]));
    }
    for (size_t i = 0; i < designated->designators->length; i++) {
      VectorAppend(resolved, designated->designators->value.p[i]);
    }
    VectorDelete(designated->designators);
    designated->designators = resolved;
  }
  VectorDestruct(&bases);
  if (member != NULL) {
    *member = inherited;
  }
  return status;
}

static Designator* CXXSingleStructDesignator(ASTNode* initializer) {
  if (initializer == NULL || initializer->op != AST_OP(designated_init)) {
    return NULL;
  }
  DesignatedInitializerASTNode* designated =
      (DesignatedInitializerASTNode*)initializer;
  if (designated->designators == NULL ||
      designated->designators->length != 1) {
    return NULL;
  }
  Designator* designator = designated->designators->value.p[0];
  if (designator == NULL ||
      designator->designator_type != kDesignatorStruct) {
    return NULL;
  }
  return designator;
}

static String* CXXSingleDesignatorName(ASTNode* initializer) {
  Designator* designator = CXXSingleStructDesignator(initializer);
  if (designator == NULL) {
    return NULL;
  }
  if (designator->is_resolved_member &&
      (designator->value.struct_member == NULL ||
       designator->value.struct_member->symbol == NULL)) {
    return NULL;
  }
  return designator->is_resolved_member
             ? &designator->value.struct_member->symbol->name
             : designator->value.struct_member_name;
}

typedef struct {
  Vector* designators;
  size_t index;
  TypeRecord* type;
  bool done;
} CXXDesignatorOrderCursor;

static bool CXXNextDesignatorOrder(CXXDesignatorOrderCursor* cursor,
                                   size_t* order) {
  if (cursor == NULL || cursor->done || cursor->designators == NULL ||
      cursor->index >= cursor->designators->length ||
      cursor->type == NULL || !TypeIsStructOrUnion(cursor->type) ||
      cursor->type->info.struct_info == NULL) {
    return false;
  }
  Designator* designator = cursor->designators->value.p[cursor->index++];
  Struct* owner = cursor->type->info.struct_info;
  if (designator->designator_type == kDesignatorBase) {
    for (size_t i = 0; i < owner->bases.length; i++) {
      CXXBaseSpecifier* base = owner->bases.value.p[i];
      if (base == designator->value.base ||
          (designator->value.base == NULL && base != NULL &&
           designator->type != NULL &&
           TypeEqual(base->type, designator->type))) {
        designator->value.base = base;
        designator->base_byte_offset = base->byte_offset;
        *order = i;
        cursor->type = base->type;
        return true;
      }
    }
    return false;
  }
  if (designator->designator_type != kDesignatorStruct) {
    return false;
  }
  String* name =
      designator->is_resolved_member
          ? &designator->value.struct_member->symbol->name
          : designator->value.struct_member_name;
  size_t member_order = 0;
  StructMember* member =
      CXXDirectAssociatedMember(owner, name, &member_order);
  if (member == NULL) {
    return false;
  }
  *order = owner->bases.length + member_order;
  cursor->type = member->symbol->type;
  // DaveCC accepts nested C-style designators as an extension. Their ordering
  // remains based on the first named field, while P2287-inserted base
  // designators participate recursively.
  cursor->done = true;
  return true;
}

static int CXXCompareDesignatorOrder(TypeRecord* type, ASTNode* left,
                                     ASTNode* right) {
  if (left == NULL || right == NULL ||
      left->op != AST_OP(designated_init) ||
      right->op != AST_OP(designated_init)) {
    return 0;
  }
  CXXDesignatorOrderCursor l = {
      .designators = ((DesignatedInitializerASTNode*)left)->designators,
      .type = type,
  };
  CXXDesignatorOrderCursor r = {
      .designators = ((DesignatedInitializerASTNode*)right)->designators,
      .type = type,
  };
  for (;;) {
    size_t left_order = 0;
    size_t right_order = 0;
    bool has_left = CXXNextDesignatorOrder(&l, &left_order);
    bool has_right = CXXNextDesignatorOrder(&r, &right_order);
    if (!has_left || !has_right) {
      return 0;
    }
    if (left_order < right_order) {
      return -1;
    }
    if (left_order > right_order) {
      return 1;
    }
    if (l.done && r.done) {
      return 0;
    }
  }
}

static size_t CXXDirectBaseIndex(Struct* owner, CXXBaseSpecifier* target) {
  for (size_t i = 0; owner != NULL && i < owner->bases.length; i++) {
    if (owner->bases.value.p[i] == target) {
      return i;
    }
  }
  return SIZE_MAX;
}

static void CheckCXXDesignatedInitializers(
    INode* inode, BracedInitializerASTNode* braced_init) {
  if (!CompilerIsCXX() || inode == NULL || inode->kind != kIStruct ||
      braced_init == NULL || braced_init->initializers == NULL) {
    return;
  }

  Struct* owner = inode->type->info.struct_info;
  bool saw_designated = false;
  bool saw_source_designated = false;
  bool saw_nondesignated = false;
  bool nondesignated_after_designated = false;
  ASTNode* first_nondesignated_after_designated = NULL;
  size_t positional_prefix = 0;
  for (size_t i = 0; i < braced_init->initializers->length; i++) {
    ASTNode* initializer = braced_init->initializers->value.p[i];
    if (initializer != NULL &&
        initializer->op == AST_OP(designated_init)) {
      saw_designated = true;
      if ((initializer->flags & kASTSourceDesignatedInitializer) != 0) {
        saw_source_designated = true;
      }
    } else {
      saw_nondesignated = true;
      if (saw_designated) {
        nondesignated_after_designated = true;
        if (first_nondesignated_after_designated == NULL) {
          first_nondesignated_after_designated = initializer;
        }
      } else {
        positional_prefix++;
      }
    }
  }
  if (saw_source_designated && nondesignated_after_designated) {
    SemanticError(
        first_nondesignated_after_designated,
        "non-designated initializer cannot follow a designated initializer");
  }
  if (saw_source_designated && (owner == NULL || !owner->is_aggregate)) {
    SemanticError((ASTNode*)braced_init,
                  "designated initialization requires an aggregate class");
  }
  if (saw_source_designated && saw_nondesignated &&
      !CompilerCXXAtLeast(kLanguageStandardCXX29)) {
    SemanticError(
        (ASTNode*)braced_init,
        "mixing designated and non-designated initializers requires C++29");
  } else if (saw_source_designated && saw_nondesignated &&
             !nondesignated_after_designated && owner != NULL &&
             positional_prefix > owner->bases.length) {
    SemanticError(
        braced_init->initializers->value.p[owner->bases.length],
        "non-designated initializer in a mixed list must initialize a direct "
        "base class");
  }

  ASTNode* previous = NULL;
  for (size_t i = 0; i < braced_init->initializers->length; i++) {
    ASTNode* initializer = braced_init->initializers->value.p[i];
    if (initializer == NULL ||
        initializer->op != AST_OP(designated_init)) {
      continue;
    }
    if ((initializer->flags & kASTSourceDesignatedInitializer) == 0) {
      continue;
    }
    String* designator_name = CXXSingleDesignatorName(initializer);
    Designator* designator = CXXSingleStructDesignator(initializer);
    // Only source-level `.member =` designators are constrained to use a name
    // once.  Positional aggregate initialization is internally flattened to
    // resolved member designators and may legitimately initialize multiple
    // C++26 name-independent members that are all spelled `_`.
    if (designator_name != NULL && designator != NULL &&
        !designator->is_resolved_member) {
      for (size_t j = 0; j < i; j++) {
        Designator* prior_designator = CXXSingleStructDesignator(
            braced_init->initializers->value.p[j]);
        String* prior_name = CXXSingleDesignatorName(
            braced_init->initializers->value.p[j]);
        if (prior_name != NULL && prior_designator != NULL &&
            !prior_designator->is_resolved_member &&
            StringEqualString(designator_name, prior_name)) {
          SemanticError(
              initializer,
              "'.%s' designator used multiple times in the same initializer "
              "list",
              designator_name->value);
          break;
        }
      }
    }

    StructMember* member = NULL;
    CXXDesignatedMemberStatus status =
        CXXResolveDesignatedMemberPath(inode, initializer, &member);
    DesignatedInitializerASTNode* designated =
        (DesignatedInitializerASTNode*)initializer;
    bool inherited =
        designated->designators != NULL &&
        designated->designators->length > 0 &&
        ((Designator*)designated->designators->value.p[0])->designator_type ==
            kDesignatorBase;
    if (status == kCXXDesignatedMemberAmbiguous) {
      SemanticError(initializer, "designated member lookup is ambiguous");
      continue;
    }
    if (status == kCXXDesignatedMemberNonAggregateBase) {
      SemanticError(
          initializer,
          "designated member is inherited through a non-aggregate base class");
    }
    if (inherited && !CompilerCXXAtLeast(kLanguageStandardCXX29)) {
      SemanticError(initializer,
                    "designating an inherited member requires C++29");
    }
    if (member == NULL) {
      continue;
    }
    if (designator != NULL && !designator->is_resolved_member &&
        member->symbol != NULL &&
        member->symbol->flags.name_independent_lookup_ambiguous) {
      SemanticError(
          initializer,
          "reference to name-independent declaration '%s' is ambiguous",
          member->symbol->name.value);
      continue;
    }
    if (positional_prefix > 0 && inherited) {
      CXXBaseSpecifier* base =
          ((Designator*)designated->designators->value.p[0])->value.base;
      if (CXXDirectBaseIndex(owner, base) < positional_prefix) {
        SemanticError(initializer,
                      "base class is initialized by both positional and "
                      "designated initializers");
      }
    }
    if (previous != NULL &&
        CXXCompareDesignatorOrder(inode->type, previous, initializer) > 0) {
      SemanticError(
          initializer,
          "designator order for field '%s' does not match declaration order "
          "in '%s'",
          member->symbol->name.value,
          owner->tag_name != NULL ? owner->tag_name->value : "<anonymous>");
    }
    previous = initializer;
  }
}

// If a flexible array (without a size) is initialized with a braced
// initalizer we calculate its size from the number of initializers
// inside the braces.  If there are designated initializers in there
// we need to use the maximum value of the array index to set the
// current size and keep going.
static COMPILER_UNUSED int GetArraySizeFromInitializer(BracedInitializerASTNode* braced_init) {
  int size = 0;
  for (size_t i = 0; i < braced_init->initializers->length; i++) {
    ASTNode* init = braced_init->initializers->value.p[i];
    if (init->op == AST_OP(designated_init)) {
      DesignatedInitializerASTNode* d = (DesignatedInitializerASTNode*)init;
      // First designator.
      Designator* designator = d->designators->value.p[0];
      if (designator->designator_type == kDesignatorArray) {
        int size_from_designator = designator->value.array_index + 1;
        if (size < size_from_designator) {
          size = size_from_designator;
        }
      }
    } else {
      size++;
    }
  }
  return size;
}


// True if this INode (or, for an aggregate element, any of its descendants)
// received at least one initializer.  A scalar element records initializers on
// itself, but a struct/array element records them on its members/elements, so
// its own `num_initializers` stays zero even when fully initialized.  The
// flexible-array length deduction must recurse to count such elements or a
// `T x[] = {{...},{...}}` would deduce a length (and thus size) of zero.
static bool INodeWasInitialized(INode* inode) {
  if (inode->num_initializers > 0 || inode->expr != NULL) {
    return true;
  }
  for (size_t i = 0; i < inode->children.length; i++) {
    if (INodeWasInitialized((INode*)inode->children.value.p[i])) {
      return true;
    }
  }
  return false;
}

// [dcl.init.list]/3.2: a braced list holding a single element whose type is the
// aggregate class itself, or a class derived from it, initializes the object
// from that element rather than its first member.  Returns the element,
// converted to the aggregate's type, or NULL when the rule does not apply.
static ASTNode* CXXSingleSameClassElement(INode* inode,
                                          BracedInitializerASTNode* braced,
                                          bool constants_only) {
  if (!CompilerIsCXX() || inode->kind != kIStruct ||
      TypeIsComplex(inode->type) || inode->type->info.struct_info == NULL ||
      braced->initializers->length != 1) {
    return NULL;
  }
  ASTNode* element = braced->initializers->value.p[0];
  if (element == NULL || element->op != AST_OP(expr_init)) {
    return NULL;
  }
  ExpressionInitializerASTNode* expr_init =
      (ExpressionInitializerASTNode*)element;
  if (expr_init->expr == NULL) {
    return NULL;
  }
  if (expr_init->expr->op == AST_OP(compound_literal)) {
    // InitCurrentAndAdvance initializes the object from the literal's own
    // braces.
    ASTNode* literal = expr_init->expr;
    return literal->type != NULL &&
                   StructInitializationTypesMatch(literal->type, inode->type)
               ? literal
               : NULL;
  }
  bool required = constants_only && !ExpressionIsTemplateDependent(
                                        expr_init->expr);
  if (required) {
    compiler->constant_evaluation_required_depth++;
  }
  ASTNode* expr = AnalyzeExpression(expr_init->expr);
  if (required) {
    compiler->constant_evaluation_required_depth--;
  }
  ASTNodeReplaceChild((ASTNode*)expr_init, 0, expr, false);
  if (expr->type == NULL || !TypeIsStructOrUnion(expr->type)) {
    return NULL;
  }
  if (StructInitializationTypesMatch(expr->type, inode->type)) {
    return expr;
  }
  if (!TypeIsDerivedFrom(expr->type, inode->type)) {
    return NULL;
  }
  ASTNode* converted = NewCastASTNode(TypeRecordCopy(inode->type),
                                      expr->location, ASTNodeMove(expr));
  return AnalyzeExpression(converted);
}

static bool InitializeINode(INode* inode, ASTNode* init_expr, bool constants_only) {
  switch (init_expr->op) {
    case AST_OP(init): {
      // A block-scope declaration stores `name = initializer`. Initialize the
      // object from the initializer value, not from the declaration wrapper.
      ASTNode* value = ((BinaryASTNode*)init_expr)->right;
      if (value == NULL) {
        return false;
      }
      return InitializeINode(inode, value, constants_only);
    }
    case AST_OP(expr_init): {
      inode->num_initializers++;
      ExpressionInitializerASTNode* expr_init = (ExpressionInitializerASTNode*)init_expr;
      return InitCurrentAndAdvance(inode, expr_init->expr, constants_only);
    }
    case AST_OP(braced_init): {
      BracedInitializerASTNode* braced_init = (BracedInitializerASTNode*)init_expr;
      if (CompilerIsCXX() && inode->kind == kIStruct &&
          (init_expr->flags & kASTConstexprLifetimeInitializer) == 0 &&
          inode->type->info.struct_info != NULL &&
          (inode->type->info.struct_info->tag_symbol == NULL ||
           !inode->type->info.struct_info->tag_symbol->flags.invented) &&
          !inode->type->info.struct_info->is_aggregate) {
        ASTNode* constructed =
            LowerCXXBracedClassInitToConstructor(init_expr, inode->type);
        if (constructed != NULL) {
          if (constants_only) {
            ASTNode* constant = ConstexprObjectInitializerForExpression(
                inode->type, constructed);
            if (constant != NULL) {
              return InitializeINode(inode, constant, true);
            }
          }
          inode->num_initializers++;
          inode->expr = ASTNodeMove(constructed);
          return AdvanceCurrent(inode->parent);
        }
      }
      ASTNode* same_class_element =
          CXXSingleSameClassElement(inode, braced_init, constants_only);
      if (same_class_element != NULL) {
        inode->num_initializers++;
        return InitCurrentAndAdvance(inode, same_class_element,
                                     constants_only);
      }
      if (braced_init->initializers->length == 0 && !CompilerIsCXX() &&
          !CompilerCAtLeast(kLanguageStandardC23)) {
        // Empty structs are a GNU extension and `{}` is the only brace list
        // they can take.  Pre-C23 empty initializers of scalars and non-empty
        // aggregates remain a constraint violation (see c23_core_mode_test).
        Struct* info = TypeIsStructOrUnion(inode->type)
                           ? inode->type->info.struct_info
                           : NULL;
        if (info == NULL || info->members.length != 0) {
          SemanticError(init_expr, "empty initializer requires C23");
        }
      }
      LazyInitINode(inode);
      CheckCXXDesignatedInitializers(inode, braced_init);
      size_t cxx_positional_prefix = 0;
      bool cxx_has_designated = false;
      if (CompilerIsCXX() &&
          CompilerCXXAtLeast(kLanguageStandardCXX29) &&
          inode->kind == kIStruct) {
        for (size_t i = 0; i < braced_init->initializers->length; i++) {
          ASTNode* initializer = braced_init->initializers->value.p[i];
          if (initializer != NULL &&
              initializer->op == AST_OP(designated_init)) {
            cxx_has_designated = true;
            break;
          }
          cxx_positional_prefix++;
        }
      }
      INode* parent = inode->parent;
      inode->parent = NULL;
      if (braced_init->initializers->length == 0 &&
          inode->kind == kIScalar &&
          (CompilerIsCXX() || CompilerCAtLeast(kLanguageStandardC23))) {
        inode->num_initializers++;
        inode->expr =
            TypeIsFloatingPoint(inode->type)
                ? NewRealConstantASTNode(0.0, TypeRecordCopy(inode->type),
                                         init_expr->location)
            : TypeIsMemberPointer(inode->type)
                ? NewNullMemberPointerConstant(inode->type, init_expr->location)
                : NewIntConstantASTNode(0, TypeRecordCopy(inode->type),
                                        init_expr->location);
      }
      for (size_t i = 0; i < braced_init->initializers->length; i++) {
        INode* current = inode->current == NULL ? inode : inode->current;
        ASTNode* initializer = braced_init->initializers->value.p[i];
        if (inode->kind == kIArray && inode->type->next != NULL &&
            TypeIsCharFamily(inode->type->next) &&
            !TypeIsArray(inode->type->next) &&
            initializer->op == AST_OP(expr_init)) {
          ASTNode* expression =
              ((ExpressionInitializerASTNode*)initializer)->expr;
          if (expression != NULL &&
              (expression->op == AST_OP(string) ||
               expression->op == AST_OP(string_wide))) {
            if (!InitCurrentAndAdvance(inode, expression, constants_only)) {
              SemanticError(initializer, "Too many initializers");
              break;
            }
            continue;
          }
        }
        bool mixed_positional_base =
            cxx_has_designated && i < cxx_positional_prefix &&
            current != NULL && current->is_base_subobject;
        bool directly_targets_base =
            mixed_positional_base &&
            initializer->op == AST_OP(braced_init);
        if (mixed_positional_base &&
            initializer->op == AST_OP(expr_init)) {
          ASTNode* expression =
              ((ExpressionInitializerASTNode*)initializer)->expr;
          directly_targets_base =
              expression != NULL &&
              (expression->op == AST_OP(compound_literal) ||
               (expression->type != NULL &&
                StructInitializationTypesMatch(expression->type,
                                                current->type)));
        }
        if (!InitializeINode(current, initializer, constants_only)) {
          SemanticError(initializer,
                        "Too many initializers");
          break;
        }
        if (mixed_positional_base &&
            initializer->op == AST_OP(expr_init) &&
            current->expr == NULL && !directly_targets_base) {
          ASTNode* analyzed_expression =
              ((ExpressionInitializerASTNode*)initializer)->expr;
          if (analyzed_expression == NULL ||
              analyzed_expression->type == NULL ||
              !StructInitializationTypesMatch(analyzed_expression->type,
                                              current->type)) {
            SemanticError(
                initializer,
                "non-designated initializer in a mixed list must initialize a "
                "direct base class");
          }
        }
      }
      if (inode->kind == kIArray && inode->type->info.array.is_flexible) {
        // "Flexible" array (without size).  We can set it now that we know
        // the size.  This only occurs at the top level and never inside a
        // struct.  Designators can leave holes, and those holes are not
        // stored as INodes, so the bound is the highest initialized index
        // plus one rather than the number of children.
        int bound = 0;
        for (size_t i = 0; i < inode->children.length; i++) {
          INode* child = inode->children.value.p[i];
          if (INodeWasInitialized(child) && (int)child->index + 1 > bound) {
            bound = (int)child->index + 1;
          }
        }
        if (bound > 0) {
          inode->num_initializers = bound;
        }
        if (parent == NULL) {
          inode->type->info.array.size.fixed = inode->num_initializers;
          inode->type->info.array.is_flexible = false;
          TypeRecordCalculateSize(inode->type);
        }
      }
      inode->parent = parent;
      return AdvanceCurrent(parent);
    }
      
    case AST_OP(designated_init): {
      DesignatedInitializerASTNode* designated_init = (DesignatedInitializerASTNode*)init_expr;
      INode* designated_node = inode->parent != NULL ? inode->parent : inode;
      LazyInitINode(inode);
      for (size_t i = 0; i < designated_init->designators->length; i++) {
        designated_node = FindDesignator(designated_node, init_expr, designated_init->designators->value.p[i]);
        if (designated_node == NULL) {
          return false;
        }
      }
      // Set designated node as parent's current.
      if (designated_node->parent != NULL) {
        designated_node->parent->current = designated_node;
      }
      // A designated initializer may overwrite a value set by an earlier
      // initializer (the last assignment wins), e.g. with overlapping
      // [start ... end] range designators.  Clear any existing value so the
      // re-initialization is not rejected as "too many initializers".
      designated_node->expr = NULL;
      switch (designated_init->init->op) {
        case AST_OP(expr_init):
        case AST_OP(braced_init):
        case AST_OP(designated_init):
          return InitializeINode(designated_node, designated_init->init,
                                 constants_only);
        default:
          return InitCurrentAndAdvance(designated_node, designated_init->init,
                                       constants_only);
      }
    }
    default:
      // Some scalar expressions, including pointer-to-member constants, are
      // stored directly in a braced initializer rather than wrapped in an
      // expr_init node.  They still initialize the current scalar subobject.
      return InitCurrentAndAdvance(inode, init_expr, constants_only);
  }
}

static void BuildSingleDesignator(INode* inode, IKind kind,
                                  TypeRecord* type,
                                  Vector* designators) {
  switch (kind) {
    case kIArray:
      VectorAppend(designators,
                   NewArrayDesignator(inode->type, (int)inode->index));
      break;
    case kIStruct:
      {
        if (inode->is_base_subobject) {
          CXXBaseSpecifier* base =
              type->info.struct_info->bases.value.p[inode->index];
          VectorAppend(designators, NewCXXBaseDesignator(base));
        } else if (type->info.struct_info != NULL &&
                   inode->index < type->info.struct_info->members.length) {
          StructMember* member =
              type->info.struct_info->members.value.p[inode->index];
          VectorAppend(designators,
                       NewStructMemberDesignator(member));
        }
        // Otherwise there is no member to designate (e.g. a whole-object copy
        // into an empty struct); leave the designator list empty so the object
        // is initialized directly rather than dereferencing a missing member.
      }
      break;

    case kIScalar:
      break;
  }
}

static void BuildDesignator(INode* inode, Vector* designators) {
  if (inode->parent == NULL) {
    return;
  }
  BuildDesignator(inode->parent, designators);
  BuildSingleDesignator(inode,
                        inode->parent->kind,
                        inode->parent->type,
                        designators);
}

// `direct` is set for the scalar a direct-list-initializer (`bool b{lease}`)
// initializes, which may use an explicit conversion function.
static ASTNode* BuildDesignatedInitializer(INode* inode, bool direct) {
  Vector* designators = NewVector();
  if (inode->parent == NULL) {
    // Top level: this INode *is* the object being initialized, so the
    // designator path from the object root to it is empty.  (A whole-object
    // struct copy lands here; emitting `members[0]`'s designator would offset
    // the destination by that member's byte offset -- harmless when it is 0 but
    // wrong for a class with a base, whose first declared member sits after the
    // base subobject.)  BuildSingleDesignator is only meaningful for describing
    // a subobject's position *within its parent*, which the recursive
    // BuildDesignator handles for non-top-level nodes below.
  } else {
    BuildDesignator(inode, designators);
  }
  inode->expr = AnalyzeExpression(inode->expr);
  ASTNode* designated_init = NewDesignatedInitializerASTNode(designators,
                                                inode->expr,
                                                inode->expr->location);
  if (TypeIsReference(inode->type)) {
    NormalConversion(inode->expr, inode->type->next);
    inode->expr->flags |= kASTNeedAddress;
  } else {
    SemanticConvertType(inode->expr, inode->type,
                        direct ? kConvertDirectInit : kConvertNormal);
  }
  ASTNodeSetType(designated_init, inode->type);
  return designated_init;
}

static void FlattenINode(INode* inode, BracedInitializerASTNode* braced_init,
                         bool direct) {
  if (inode->expr != NULL) {
    ASTNode* designated = BuildDesignatedInitializer(inode, direct);
    designated->parent = &braced_init->base;
    designated->child_id = (int)braced_init->initializers->length;
    VectorAppend(braced_init->initializers, designated);
  }
  for (size_t i = 0; i < inode->children.length; i++) {
    FlattenINode(inode->children.value.p[i], braced_init, false);
  }
}

ASTNode* AnalyzeInitializer(TypeRecord* type, ASTNode* ast_node, bool constants_only) {
  INode* inode = BuildINode(type, NULL);
  InitializeINode(inode, ast_node, constants_only);
  ApplyCXXDefaultMemberInitializers(inode, constants_only, ast_node->location);
  if (CompilerIsCXX()) {
    ApplyNullDataMemberPointers(inode, /*through_constructors=*/false,
                                ast_node->location);
  }
  // PrintINode(inode, 0);
  bool direct = CompilerIsCXX() && inode->kind == kIScalar &&
                ast_node->op == AST_OP(braced_init) &&
                ((BracedInitializerASTNode*)ast_node)->is_direct_list_initializer;
  ASTNode* braced_init = NewBracedInitializerASTNode(NewVector(), type, ast_node->location);
  FlattenINode(inode, (BracedInitializerASTNode*)braced_init, direct);
  DeleteINode(inode);
  return braced_init;
}

ASTNode* CXXStaticZeroImage(TypeRecord* type, SourceLocation location) {
  if (!CompilerIsCXX() || type == NULL ||
      !TypeZeroInitStoresDataMemberPointer(type)) {
    return NULL;
  }
  INode* inode = BuildINode(type, NULL);
  ApplyNullDataMemberPointers(inode, /*through_constructors=*/true, location);
  ASTNode* braced_init =
      NewBracedInitializerASTNode(NewVector(), type, location);
  FlattenINode(inode, (BracedInitializerASTNode*)braced_init, false);
  DeleteINode(inode);
  return braced_init;
}
