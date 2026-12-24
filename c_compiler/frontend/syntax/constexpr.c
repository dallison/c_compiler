//
//  constexpr.c
//  c_compiler
//
//  Created by David Allison on 11/3/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "constexpr.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "bitset.h"
#include "member_pointer.h"
#include "compiler.h"
#include "constexpr_pcode.h"
#include "errors.h"
#include "expr_evaluator.h"
#include "expr_semantics.h"
#include "reflection.h"
#include "reflection_meta_synthesis.h"
#include "reflection_semantics.h"
#include "semantics.h"
#include "type.h"
#include "type_internal.h"
#include "type_member.h"
#include "type_special_member.h"
#include "type_template.h"

typedef struct ConstexprBinding ConstexprBinding;

static void ReportConstexprPCodeFailure(ConstEvalContext* ctx, ASTNode* node,
                                        bool always) {
  if (always ||
      (compiler->current_function == NULL &&
       compiler->constant_evaluation_required_depth > 0)) {
    SemanticError(node, "constexpr pcode evaluation failed: %s",
                  ConstexprPCodeFailureReason(ctx));
  }
}

struct ConstexprHeapBlock {
  unsigned char* memory;
  unsigned char* states;  // ValueState for each byte.
  size_t size;
  size_t allocation_size;
  bool live;
  TypeRecord* object_type;
  // The objects allocated here, as an array of object_type; such storage is
  // not accessed bytewise.
  ConstexprObject* object;
  // The byte offset of |object| in the block: an array new-expression keeps
  // its element count in a header ahead of the elements, which stays bytewise.
  size_t object_offset;
};

struct ConstexprValue {
  bool is_object;
  bool is_address;
  bool is_floating;
  bool lifetime_ended;
  ValueState state;
  int64_t ivalue;
  int64_t ihi;
  double fvalue;
  ConstexprObject* object;
  ConstexprBinding* address_binding;
  ConstexprValue* address_slot;
  ConstexprObject* address_object;
  size_t address_index;
  ConstexprHeapBlock* heap_block;
  size_t heap_index;
  // Storage of a static object whose value is not a constant: its address is
  // usable, its value is neither readable nor writable.
  bool external;
};

struct ConstexprBinding {
  Symbol* symbol;
  bool is_address;
  bool is_floating;
  ValueState state;
  int64_t ivalue;
  int64_t ihi;
  double fvalue;
  ConstexprObject* object;
  ConstexprBinding* address_binding;
  ConstexprValue* address_slot;
  ConstexprObject* address_object;
  size_t address_index;
  ConstexprHeapBlock* heap_block;
  size_t heap_index;
  TypeRecord* address_type;
  bool address_storage_began;
  // Owned by the compilation rather than an evaluation context.
  bool durable;
  bool external;
  // For a temporary, the call depth that materialized it.
  int temporary_call_depth;
};

// Must match the definition in constexpr_pcode.c: objects pass between the two.
struct ConstexprObject {
  TypeRecord* type;
  Vector slots;  // ConstexprValue*
  StructMember* active_union_member;
  bool lifetime_ended;
  // A destructor call in the body (a scope's cleanup) has already run, so
  // unwinding the scope must not destroy the object again.
  bool destroyed;
  ConstexprObject* complete_object;
  size_t complete_offset;
};

struct ConstexprException {
  TypeRecord* type;
  ConstexprValue value;
  ASTNode* throw_node;
  SourceLocation throw_location;
  bool handling;
  bool reported;
  bool active;
  bool destroyed;
  size_t references;
  // Handlers currently executing for this exception: a handler that rethrows
  // and catches it again nests inside the one already handling it.
  int handlers;
  void* token;
  ConstexprException* previous;
};

typedef enum {
  kConstexprStmtInvalid,
  kConstexprStmtNormal,
  kConstexprStmtReturn,
  kConstexprStmtBreak,
  kConstexprStmtContinue,
  kConstexprStmtThrow,
} ConstexprStatementResult;

#define CONSTEXPR_MAX_CALL_DEPTH 512
#define CONSTEXPR_MAX_STEPS 10000000

static int template_argument_object_evaluation_depth;
static int symbolic_constexpr_reference_depth;
#define CONSTEXPR_HEAP_SIZE (256 * 1024)

static ConstexprObject* CloneConstexprObject(ConstEvalContext* ctx,
                                             ConstexprObject* object);
void ConstexprCanonicalizeAddressValue(ConstexprValue* value);
static ConstexprObject* ConstexprAddressTargetObject(ConstEvalContext* ctx,
                                                     ConstexprValue value);
static ConstexprValue ConstexprResolveForwardedAddress(ConstexprValue value);
static bool ConstexprBindingForwards(ConstexprBinding* binding);
static ConstexprObject* NewConstexprObject(ConstEvalContext* ctx,
                                           TypeRecord* type,
                                           size_t slot_count);
static ConstexprValue* ConstexprObjectSlot(ConstexprObject* object,
                                           size_t index);
static void PushConstexprBinding(ConstEvalContext* ctx, Symbol* symbol,
                                 ConstexprValue value);
static void PopConstexprBindings(ConstEvalContext* ctx, size_t mark);
bool ConstexprValueAsInteger(ConstexprValue value, int64_t* result);
static bool EvaluateConstexprValue(ConstEvalContext* ctx, ASTNode* node,
                                   TypeRecord* type, ConstexprValue* result);
static unsigned __int128 ConstexprPackU128(int64_t lo, int64_t hi);
static bool ConstexprEvaluateBitCast(ConstEvalContext* ctx, ASTNode* node,
                                     ConstexprValue* result);
static bool EvaluateConstexprVoidExpression(ConstEvalContext* ctx,
                                            ASTNode* expr);
static bool EvaluateConstexprAddressValue(ConstEvalContext* ctx, ASTNode* node,
                                          ConstexprValue* result);
static bool EvaluateConstexprSubscriptLocation(ConstEvalContext* ctx,
                                               ASTNode* node,
                                               bool allow_object,
                                               ConstexprValue* result);
static bool ConstexprCopyObjectFrom(ConstEvalContext* ctx, ASTNode* source,
                                    ConstexprObject* destination);
static bool ConstexprBindPointerReference(ConstEvalContext* ctx,
                                          ASTNode* node,
                                          TypeRecord* pointer_type,
                                          ConstexprValue* result);
static bool ConstexprReferenceLocation(ConstEvalContext* ctx, ASTNode* node,
                                       ConstexprValue* result);
static bool EvaluateConstexprReferenceInitializer(ConstEvalContext* ctx,
                                                  ASTNode* node,
                                                  TypeRecord* formal_object_type,
                                                  ConstexprValue* result);
bool ConstexprEvaluateReferenceBinding(ConstEvalContext* ctx, ASTNode* node,
                                       TypeRecord* reference_type,
                                       ConstexprValue* result);
static bool ConstexprAccessesReferenceMember(ASTNode* node);
static bool EvaluateConstexprObjectLValueImpl(ConstEvalContext* ctx,
                                              ASTNode* node,
                                              ConstexprValue** slot,
                                              bool allow_object);
static bool ConstexprStaticReferenceTarget(ConstEvalContext* ctx,
                                           Symbol* symbol,
                                           ConstexprValue* result);
static bool EvaluateConstexprCondition(ConstEvalContext* ctx, ASTNode* cond,
                                       bool* result);
static Symbol* ConstexprCallSymbol(ASTNode* node);
static TypeRecord* ConstexprPlainObjectType(TypeRecord* type);
static void ConstexprReleasePlainObjectType(TypeRecord* requested,
                                            TypeRecord* plain);
static bool EvaluateConstexprFunctionContracts(ConstEvalContext* ctx,
                                               TypeRecord* func,
                                               ContractAssertionKind kind,
                                               ConstexprValue* result);
static ConstexprStatementResult EvaluateConstexprStatement(
    ConstEvalContext* ctx, ASTNode* stmt, TypeRecord* return_type,
    ConstexprValue* result);
static bool ConstexprNullAddress(ConstexprValue* result);
static Symbol* ConstexprVirtualCallSymbol(ConstEvalContext* ctx, ASTNode* node,
                                          ASTNode** receiver);
static bool ConstexprObjectsTemplateArgumentEquivalent(ConstexprObject* left,
                                                       ConstexprObject* right);
// The two complete objects an audit compares.  Each evaluator builds its own,
// so a `this` stored in either names that evaluator's object.
static ConstexprObject* equivalence_left_root;
static ConstexprObject* equivalence_right_root;
// The static both roots are values of: a pointer into either root and one to
// that static's storage name the same object.
static Symbol* equivalence_symbol;

static void ReportConstexprPlacementFailure(ASTNode* node,
                                            const char* message) {
  if (node != NULL && !DiagnosticsSuppressed() &&
      (node->flags & kASTConstexprPlacementDiagnosed) == 0) {
    SemanticError(node, "%s", message);
    node->flags |= kASTConstexprPlacementDiagnosed;
  }
}

static size_t ConstexprAlignHeapSize(size_t size) {
  return (size + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1);
}

static ConstexprHeapBlock* ConstexprFindHeapBlock(ConstEvalContext* ctx,
                                                  void* memory) {
  if (ctx == NULL || memory == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < ctx->heap_blocks.length; i++) {
    ConstexprHeapBlock* block = ctx->heap_blocks.value.p[i];
    if (block != NULL && block->live && block->memory == memory) {
      return block;
    }
  }
  return NULL;
}

bool ConstEvalContextHasLiveAllocation(ConstEvalContext* ctx) {
  for (size_t i = 0; ctx != NULL && i < ctx->heap_blocks.length; i++) {
    ConstexprHeapBlock* block = ctx->heap_blocks.value.p[i];
    if (block != NULL && block->live) {
      return true;
    }
  }
  return false;
}

static bool ConstexprHasHeapBlock(ConstEvalContext* ctx,
                                  ConstexprHeapBlock* requested) {
  if (requested == NULL) {
    return false;
  }
  for (size_t i = 0; i < ctx->heap_blocks.length; i++) {
    if (ctx->heap_blocks.value.p[i] == requested) {
      return true;
    }
  }
  return false;
}

static bool ConstexprContextOwnsObject(ConstEvalContext* ctx,
                                       ConstexprObject* requested) {
  if (ctx == NULL || requested == NULL) {
    return false;
  }
  for (size_t i = 0; i < ctx->objects.length; ++i) {
    if (ctx->objects.value.p[i] == requested) {
      return true;
    }
  }
  return false;
}

// Owner to allocate a subobject materialized into one of `parent`'s slots with.
// The slot keeps the pointer, so the subobject has to live at least as long as
// the object holding it: the value of a constexpr symbol outlives every
// evaluation context, and allocating in `ctx` would leave that slot dangling
// once the context is destroyed.  An object owned by neither is treated as
// long-lived, which leaks rather than dangles.
static ConstEvalContext* ConstexprSubobjectOwner(ConstEvalContext* ctx,
                                                 ConstexprObject* parent) {
  return ConstexprContextOwnsObject(ctx, parent) ? ctx : NULL;
}

static bool ConstexprContextOwnsSlot(ConstEvalContext* ctx,
                                     ConstexprValue* requested) {
  if (ctx == NULL || requested == NULL) {
    return false;
  }
  for (size_t i = 0; i < ctx->objects.length; ++i) {
    ConstexprObject* object = ctx->objects.value.p[i];
    if (object == NULL) {
      continue;
    }
    for (size_t j = 0; j < object->slots.length; ++j) {
      if (object->slots.value.p[j] == requested) {
        return true;
      }
    }
  }
  return false;
}

// ConstexprSubobjectOwner for a slot whose containing object is not at hand.
static ConstEvalContext* ConstexprSubobjectOwnerForSlot(ConstEvalContext* ctx,
                                                       ConstexprValue* slot) {
  return ConstexprContextOwnsSlot(ctx, slot) ? ctx : NULL;
}

static ConstexprValue* ConstexprSlotOwningObject(ConstEvalContext* ctx,
                                                ConstexprObject* requested) {
  if (ctx == NULL || requested == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < ctx->objects.length; i++) {
    ConstexprObject* object = ctx->objects.value.p[i];
    if (object == NULL) {
      continue;
    }
    for (size_t j = 0; j < object->slots.length; j++) {
      ConstexprValue* slot = object->slots.value.p[j];
      if (slot != NULL && slot->is_object && slot->object == requested) {
        return slot;
      }
    }
  }
  return NULL;
}

static bool ConstexprContextOwnsBinding(ConstEvalContext* ctx,
                                        ConstexprBinding* requested) {
  if (ctx == NULL || requested == NULL) {
    return false;
  }
  for (size_t i = 0; i < ctx->bindings.length; ++i) {
    if (ctx->bindings.value.p[i] == requested) {
      return true;
    }
  }
  return false;
}

static TypeRecord* ConstexprAddressPointeeType(ConstEvalContext* ctx,
                                               ConstexprValue value) {
  if (value.heap_block != NULL && value.heap_block->object_type != NULL) {
    return value.heap_block->object_type;
  }
  if (ConstexprContextOwnsBinding(ctx, value.address_binding)) {
    ConstexprBinding* binding = value.address_binding;
    if (binding->address_type != NULL) {
      return binding->address_type;
    }
    if (binding->symbol != NULL && binding->symbol->type != NULL) {
      TypeRecord* type = binding->symbol->type;
      return (TypeIsPointer(type) || TypeIsReference(type)) && type->next != NULL
                 ? type->next : type;
    }
  }
  if (ConstexprContextOwnsObject(ctx, value.address_object) &&
      value.address_object->type != NULL) {
    TypeRecord* type = value.address_object->type;
    return TypeIsFixedArray(type) && type->next != NULL ? type->next : type;
  }
  if (ConstexprContextOwnsSlot(ctx, value.address_slot) &&
      value.address_slot->is_object &&
      value.address_slot->object != NULL) {
    return value.address_slot->object->type;
  }
  return NULL;
}

static bool ConstexprAddressStorageBegan(ConstEvalContext* ctx,
                                         ConstexprValue value) {
  if (value.heap_block != NULL ||
      ConstexprContextOwnsObject(ctx, value.address_object) ||
      ConstexprContextOwnsSlot(ctx, value.address_slot)) {
    return true;
  }
  if (ConstexprContextOwnsBinding(ctx, value.address_binding)) {
    ConstexprBinding* binding = value.address_binding;
    return binding->address_storage_began ||
           (binding->symbol != NULL && !binding->symbol->flags.is_argument);
  }
  return false;
}

static bool ConstexprHasLiveExceptionHandles(ConstEvalContext* ctx) {
  for (size_t i = 0; i < ctx->exception_handles.length; i++) {
    ConstexprException* exception = ctx->exception_handles.value.p[i];
    if (exception != NULL && exception->references != 0) {
      return true;
    }
  }
  return false;
}

static bool ConstexprObjectHasInvalidAddress(ConstEvalContext* ctx,
                                             ConstexprObject* object) {
  if (object == NULL) {
    return false;
  }
  if (object->type != NULL && TypeIsStructOrUnion(object->type) &&
      object->type->info.struct_info != NULL &&
      object->type->info.struct_info->tag_name != NULL &&
      object->type->info.struct_info->tag_name->value != NULL &&
      strcmp(object->type->info.struct_info->tag_name->value,
             "exception_ptr") == 0) {
    ConstexprValue* pointer = ConstexprObjectSlot(object, 0);
    if (pointer != NULL &&
        (pointer->ivalue != 0 || pointer->heap_block != NULL ||
         pointer->address_binding != NULL || pointer->address_slot != NULL ||
         pointer->address_object != NULL)) {
      return true;
    }
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL) {
      continue;
    }
    if (slot->is_address && slot->heap_block != NULL &&
        (!ConstexprHasHeapBlock(ctx, slot->heap_block) ||
         !slot->heap_block->live)) {
      return true;
    }
    if (slot->is_object &&
        ConstexprObjectHasInvalidAddress(ctx, slot->object)) {
      return true;
    }
  }
  return false;
}

static void* ConstexprHeapMalloc(ConstEvalContext* ctx, size_t size,
                                 size_t* allocated_size) {
  if (ctx == NULL) {
    return NULL;
  }
  size_t object_size = size == 0 ? 1 : size;
  size_t allocation_size = ConstexprAlignHeapSize(object_size);
  unsigned char* memory = calloc(1, allocation_size);
  if (memory == NULL) {
    return NULL;
  }
  unsigned char* states = malloc(allocation_size);
  if (states == NULL) {
    free(memory);
    return NULL;
  }
  memset(states, kValueStateIndeterminate, allocation_size);
  ConstexprHeapBlock* block = malloc(sizeof(*block));
  if (block == NULL) {
    free(states);
    free(memory);
    return NULL;
  }
  *block = (ConstexprHeapBlock){
      .memory = memory,
      .states = states,
      .size = object_size,
      .allocation_size = allocation_size,
      .live = true,
  };
  VectorAppend(&ctx->heap_blocks, block);
  if (allocated_size != NULL) {
    *allocated_size = allocation_size;
  }
  return memory;
}

// Every subobject of freed storage, as a read checks only the slot it reads.
static void ConstexprEndObjectLifetime(ConstexprObject* object, size_t depth) {
  if (object == NULL || depth > 64) {
    return;
  }
  object->lifetime_ended = true;
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL) {
      continue;
    }
    slot->lifetime_ended = true;
    if (slot->is_object) {
      ConstexprEndObjectLifetime(slot->object, depth + 1);
    }
  }
}

static void ConstexprHeapFree(ConstEvalContext* ctx, void* memory) {
  ConstexprHeapBlock* block = ConstexprFindHeapBlock(ctx, memory);
  if (block != NULL) {
    block->live = false;
    ConstexprEndObjectLifetime(block->object, 0);
  }
}

static ConstexprHeapBlock* ConstexprHeapBlockForObject(
    ConstEvalContext* ctx, ConstexprObject* object) {
  for (size_t i = 0; object != NULL && i < ctx->heap_blocks.length; i++) {
    ConstexprHeapBlock* block = ctx->heap_blocks.value.p[i];
    if (block != NULL && block->object == object) {
      return block;
    }
  }
  return NULL;
}

static bool ConstexprHeapAddress(ConstEvalContext* ctx, void* memory,
                                 size_t index, ConstexprValue* result) {
  ConstexprHeapBlock* block = ConstexprFindHeapBlock(ctx, memory);
  if (block == NULL || index >= block->size) {
    return false;
  }
  *result = (ConstexprValue){
      .is_address = true,
      .heap_block = block,
      .heap_index = index,
  };
  return true;
}

static bool ConstexprValueFromHeapAddress(ConstEvalContext* ctx,
                                          ConstexprValue address,
                                          TypeRecord* type,
                                          ConstexprValue* result) {
  if (!address.is_address || address.heap_block == NULL ||
      !address.heap_block->live ||
      address.heap_index >= address.heap_block->size) {
    return false;
  }
  unsigned char* byte =
      address.heap_block->memory + address.heap_index;
  if (type != NULL && TypeIsCharFamily(type)) {
    *result = (ConstexprValue){
        .state = (ValueState)address.heap_block->states[address.heap_index],
        .ivalue = (int64_t)(signed char)*byte};
    return true;
  }
  if (type != NULL && TypeIsIntegral(type)) {
    int64_t value = 0;
    size_t size = (size_t)type->size;
    if (address.heap_index + size > address.heap_block->size) {
      return false;
    }
    if (size == 0 || size > sizeof(value)) {
      return false;
    }
    memcpy(&value, byte, size);
    if (size < sizeof(value) && !TypeIsUnsigned(type) &&
        (value >> (size * 8 - 1)) & 1) {
      value |= (int64_t)(~(uint64_t)0 << (size * 8));
    }
    ValueState state = kValueStateValid;
    for (size_t i = 0; i < size; i++) {
      state = ValueStateMerge(
          state, (ValueState)address.heap_block
                     ->states[address.heap_index + i]);
    }
    *result = (ConstexprValue){.state = state, .ivalue = value};
    return true;
  }
  (void)ctx;
  return false;
}

static bool ConstexprPointerValueFromInteger(ConstEvalContext* ctx,
                                             int64_t ivalue,
                                             ConstexprValue* result) {
  if (ivalue == 0) {
    return ConstexprNullAddress(result);
  }
  void* memory = (void*)(intptr_t)ivalue;
  return ConstexprHeapAddress(ctx, memory, 0, result);
}

static Symbol* ConstexprFindSpecialMember(TypeRecord* type,
                                          CXXSpecialMemberKind kind) {
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return NULL;
  }
  Struct* str = type->info.struct_info;
  CXXDeclarePendingSpecialMembers(str);
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    for (StructMember* candidate = member; candidate != NULL;
         candidate = candidate->overload_next) {
      Symbol* symbol = candidate->symbol;
      if (symbol != NULL && TypeIsFunction(symbol->type) &&
          symbol->type->info.function.cxx_special_member_kind == kind &&
          !symbol->type->info.function.is_deleted) {
        return symbol;
      }
    }
  }
  return NULL;
}

static bool ConstexprStructCopySlots(ConstEvalContext* ctx,
                                     ConstexprObject* source,
                                     ConstexprObject* dest) {
  if (source == NULL || dest == NULL ||
      !TypeEqualIgnoringTopLevelQualifierMask(source->type, dest->type,
                                             kQualConst | kQualVolatile)) {
    return false;
  }
  dest->active_union_member = source->active_union_member;
  dest->lifetime_ended = source->lifetime_ended;
  for (size_t i = 0; i < source->slots.length; i++) {
    ConstexprValue* from = source->slots.value.p[i];
    ConstexprValue* to = dest->slots.value.p[i];
    if (from == NULL || to == NULL) {
      return false;
    }
    if (from->is_object) {
      to->is_object = true;
      to->is_address = false;
      to->is_floating = false;
      to->ivalue = 0;
      to->fvalue = 0;
      to->heap_block = NULL;
      to->heap_index = 0;
      to->lifetime_ended = from->lifetime_ended;
      to->state = from->state;
      to->object = CloneConstexprObject(ctx, from->object);
      if (to->object == NULL) {
        return false;
      }
      continue;
    }
    *to = *from;
    if (from->is_address && from->address_slot != NULL) {
      // Only a slot of |source| itself moves with the copy; `&table.header`
      // still designates the table.
      for (size_t j = 0; j < source->slots.length; j++) {
        if (source->slots.value.p[j] == from->address_slot) {
          to->address_slot = dest->slots.value.p[j];
          break;
        }
      }
    }
  }
  return true;
}

static bool ConstexprInvokeSpecialConstructor(ConstEvalContext* ctx,
                                              TypeRecord* type,
                                              ConstexprObject* dest,
                                              ConstexprObject* source,
                                              bool move) {
  if (dest == NULL || source == NULL || type == NULL) {
    return false;
  }
  CXXSpecialMemberKind kind = move ? kCXXSpecialMemberMoveConstructor
                                   : kCXXSpecialMemberCopyConstructor;
  Symbol* ctor_symbol = ConstexprFindSpecialMember(type, kind);
  if (ctor_symbol == NULL && move) {
    kind = kCXXSpecialMemberCopyConstructor;
    move = false;
    ctor_symbol = ConstexprFindSpecialMember(type, kind);
  }
  if (ctor_symbol == NULL ||
      ctor_symbol->type->info.function.is_trivial_special_member) {
    return ConstexprStructCopySlots(ctx, source, dest);
  }
  Symbol* ctor = ConstexprFunctionDefinition(ctor_symbol);
  if (ctor == NULL || ctor->type == NULL ||
      !ctor->type->info.function.is_constexpr ||
      ctor->type->info.function.body == NULL ||
      !ctor->type->info.function.is_constructor) {
    return ConstexprStructCopySlots(ctx, source, dest);
  }
  if (ctor->type->info.function.prototype.length != 2) {
    return false;
  }
  Symbol* this_formal = ctor->type->info.function.prototype.value.p[0];
  Symbol* source_formal = ctor->type->info.function.prototype.value.p[1];
  if (this_formal == NULL || source_formal == NULL) {
    return false;
  }
  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  PushConstexprBinding(ctx, this_formal,
                       (ConstexprValue){.is_object = true, .object = dest});
  PushConstexprBinding(ctx, source_formal,
                       (ConstexprValue){.is_object = true, .object = source});
  ConstexprValue ignored = {0};
  bool pre = EvaluateConstexprFunctionContracts(
      ctx, ctor->type, kContractPrecondition, &ignored);
  ConstexprStatementResult body =
      pre ? EvaluateConstexprStatement(ctx, ctor->type->info.function.body,
                                       ctor->type->next, &ignored)
          : kConstexprStmtInvalid;
  bool post =
      body == kConstexprStmtNormal &&
      EvaluateConstexprFunctionContracts(
          ctx, ctor->type, kContractPostcondition, &ignored);
  bool ok = pre && body == kConstexprStmtNormal && post;
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  return ok;
}

static bool ConstexprCopyConstructObject(ConstEvalContext* ctx,
                                         TypeRecord* type,
                                         ConstexprObject* source,
                                         ConstexprObject** result,
                                         bool move) {
  if (ctx == NULL || source == NULL || result == NULL || type == NULL) {
    return false;
  }
  TypeRecord* plain = ConstexprPlainObjectType(type);
  ConstexprObject* dest =
      NewConstexprObject(ctx, plain, ConstexprObjectSlotCount(plain));
  if (dest == NULL) {
    ConstexprReleasePlainObjectType(type, plain);
    return false;
  }
  bool ok = ConstexprInvokeSpecialConstructor(ctx, plain, dest, source, move);
  ConstexprReleasePlainObjectType(type, plain);
  if (!ok) {
    return false;
  }
  *result = dest;
  return true;
}

static Symbol* ConstexprResolveVirtualMember(ConstexprObject* object,
                                             Symbol* member) {
  if (object == NULL || member == NULL || member->type == NULL ||
      !TypeIsFunction(member->type) ||
      !member->type->info.function.is_virtual) {
    return member;
  }
  int vindex = member->type->info.function.virtual_index;
  if (vindex < 0 || object->type == NULL ||
      !TypeIsStructOrUnion(object->type) ||
      object->type->info.struct_info == NULL) {
    return member;
  }
  Struct* str = object->type->info.struct_info;
  if ((size_t)vindex >= str->virtual_members.length) {
    return member;
  }
  StructMember* resolved = str->virtual_members.value.p[vindex];
  if (resolved == NULL || resolved->symbol == NULL) {
    return member;
  }
  return resolved->symbol;
}

static bool ConstexprIsNamespaceAllocationName(Symbol* symbol,
                                              const char* name) {
  return symbol != NULL && StringEqual(&symbol->name, name) &&
         symbol->type != NULL && TypeIsFunction(symbol->type) &&
         symbol->type->info.function.cxx_member_owner == NULL;
}

static bool ConstexprIsAllocationFunction(Symbol* symbol) {
  return symbol != NULL &&
         (StringEqual(&symbol->name, "operator new") ||
          StringEqual(&symbol->name, "operator new[]") ||
          ConstexprIsNamespaceAllocationName(symbol, "malloc"));
}

static bool ConstexprIsDeallocationFunction(Symbol* symbol) {
  return symbol != NULL &&
         (StringEqual(&symbol->name, "operator delete") ||
          StringEqual(&symbol->name, "operator delete[]") ||
          ConstexprIsNamespaceAllocationName(symbol, "free"));
}

static bool ConstexprIsReallocationFunction(Symbol* symbol) {
  return symbol != NULL && StringEqual(&symbol->name, "realloc") &&
         symbol->type != NULL && TypeIsFunction(symbol->type) &&
         symbol->type->info.function.cxx_member_owner == NULL &&
         ConstexprFunctionDefinition(symbol) == NULL;
}

static CastASTNode* ConstexprAllocationNewCast(ASTNode* allocation) {
  for (ASTNode* parent = allocation != NULL ? allocation->parent : NULL;
       parent != NULL; parent = parent->parent) {
    if (parent->op == AST_OP(cast) &&
        (parent->flags & kASTCXXNewExpression) != 0) {
      return (CastASTNode*)parent;
    }
    if (parent->op == AST_OP(expr) || parent->op == AST_OP(compound) ||
        parent->op == AST_OP(call)) {
      break;
    }
  }
  return NULL;
}

static bool ConstexprEvaluateAllocationCall(ConstEvalContext* ctx,
                                            ASTNode* node,
                                            ConstexprValue* result) {
  if (node == NULL || node->op != AST_OP(call) || result == NULL) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->children == NULL || call->children->length == 0) {
    return false;
  }
  if (call->children->length >= 2) {
    ASTNode* placement = call->children->value.p[1];
    Symbol* allocation = ConstexprCallSymbol(node);
    TypeRecord* allocation_type =
        allocation != NULL ? allocation->type : NULL;
    Symbol* placement_formal =
        allocation_type != NULL && TypeIsFunction(allocation_type) &&
                allocation_type->info.function.prototype.length >= 2
            ? allocation_type->info.function.prototype.value.p[1] : NULL;
    TypeRecord* placement_type =
        placement_formal != NULL ? placement_formal->type : NULL;
    if (placement != NULL && placement_type != NULL &&
        TypeIsPointer(placement_type) &&
        placement_type->next != NULL &&
        TypeIsVoid(placement_type->next)) {
      CastASTNode* new_cast = ConstexprAllocationNewCast(node);
      if (new_cast == NULL && ctx->allocation_new_expression != NULL &&
          ctx->allocation_new_expression->op == AST_OP(cast)) {
        new_cast = (CastASTNode*)ctx->allocation_new_expression;
      }
      if (!CompilerCXXAtLeast(kLanguageStandardCXX26) &&
          (ctx->construct_at_call_depth == 0 ||
           ctx->call_depth != ctx->construct_at_call_depth)) {
        ReportConstexprPlacementFailure(
            node, "placement new is not permitted in this constant expression");
        return false;
      }
      if (new_cast == NULL) {
        ReportConstexprPlacementFailure(
            node, "placement allocation is not associated with a new-expression");
        return false;
      }
      ASTNode* placement_core = placement;
      while (placement_core != NULL &&
             (placement_core->op == AST_OP(cast) ||
              placement_core->op == AST_OP(expr_init))) {
        placement_core =
            placement_core->op == AST_OP(cast)
                ? ((CastASTNode*)placement_core)->expr
                : ((ExpressionInitializerASTNode*)placement_core)->expr;
      }
      if (placement_core != NULL &&
          placement_core->op == AST_OP(address) &&
          ((UnaryASTNode*)placement_core)->sub != NULL &&
          ((UnaryASTNode*)placement_core)->sub->op == AST_OP(identifier)) {
        Symbol* target =
            ((IdentifierASTNode*)((UnaryASTNode*)placement_core)->sub)->symbol;
        if (target != NULL && !target->flags.is_local &&
            !StorageIs(target->storage, STO(static))) {
          ReportConstexprPlacementFailure(
              node, "placement new target is not a constant address");
          return false;
        }
      }
      if (!EvaluateConstexprAddressValue(ctx, placement, result)) {
        ReportConstexprPlacementFailure(
            node, "placement new target is not a constant address");
        return false;
      }
      if (result->address_binding != NULL &&
          result->address_binding->symbol != NULL &&
          !result->address_binding->symbol->flags.is_local &&
          !StorageIs(result->address_binding->symbol->storage, STO(static))) {
        ReportConstexprPlacementFailure(
            node, "placement new target is not a constant address");
        return false;
      }
      TypeRecord* allocated_type =
          TypeIsPointer(new_cast->cast_type) ? new_cast->cast_type->next : NULL;
      TypeRecord* placement_pointee =
          placement->type != NULL && TypeIsPointer(placement->type)
              ? placement->type->next : NULL;
      TypeRecord* target_type =
          placement_pointee != NULL && !TypeIsVoid(placement_pointee)
              ? placement_pointee : ConstexprAddressPointeeType(ctx, *result);
      // A scalar slot records no type, e.g. a union member reached through
      // `static_cast<void*>(location)`; use the pointer's type before the
      // conversion to void*.
      for (ASTNode* operand = placement;
           target_type == NULL && operand != NULL &&
           (operand->op == AST_OP(cast) || operand->op == AST_OP(expr_init));) {
        operand = operand->op == AST_OP(cast)
                      ? ((CastASTNode*)operand)->expr
                      : ((ExpressionInitializerASTNode*)operand)->expr;
        if (operand != NULL && operand->type != NULL &&
            TypeIsPointer(operand->type) && operand->type->next != NULL &&
            !TypeIsVoid(operand->type->next)) {
          target_type = operand->type->next;
        }
      }
      if (allocated_type == NULL || target_type == NULL ||
          !TypeEqualIgnoringTopLevelQualifierMask(
              allocated_type, target_type,
              kQualConst | kQualVolatile | kQualRestrict)) {
        ReportConstexprPlacementFailure(
            node, "placement new target does not point to an object of the "
                  "allocated type");
        return false;
      }
      bool current_storage = ConstexprAddressStorageBegan(ctx, *result);
      if (!current_storage) {
        ReportConstexprPlacementFailure(
            node, "placement new target storage did not begin within this "
                  "constant evaluation");
        return false;
      }
      int64_t requested_size = 0;
      if (!EvaluateIntegerExpressionInContext(
              ctx, call->children->value.p[0], &requested_size) ||
          requested_size < 0) {
        ReportConstexprPlacementFailure(
            node, "placement new size is not a constant expression");
        return false;
      }
      size_t available = 0;
      if (result->heap_block != NULL &&
          result->heap_index <= result->heap_block->size) {
        available = result->heap_block->size - result->heap_index;
      } else if (result->address_object != NULL) {
        TypeRecord* storage_type = result->address_object->type;
        if (TypeIsFixedArray(storage_type) && storage_type->next != NULL &&
            result->address_index <= result->address_object->slots.length) {
          available =
              (result->address_object->slots.length - result->address_index) *
              (size_t)storage_type->next->size;
        } else if (result->address_index == 0 && storage_type != NULL) {
          available = (size_t)storage_type->size;
        }
      } else if (result->address_binding != NULL &&
                 result->address_binding->symbol != NULL &&
                 result->address_binding->symbol->type != NULL) {
        available = (size_t)result->address_binding->symbol->type->size;
      } else if (result->address_slot != NULL && allocated_type->size >= 0) {
        available = (size_t)allocated_type->size;
      }
      if ((uint64_t)requested_size > available) {
        ReportConstexprPlacementFailure(
            node, "placement new exceeds the bounds of its target storage");
        return false;
      }
      ConstexprObject* target_object =
          ConstexprAddressTargetObject(ctx, *result);
      if (target_object != NULL) {
        target_object->lifetime_ended = false;
        target_object->destroyed = false;
      }
      ConstexprValue* target_slot = result->address_slot;
      if (target_slot == NULL && result->address_object != NULL) {
        target_slot = ConstexprObjectSlot(result->address_object,
                                          result->address_index);
      }
      if (target_slot != NULL) {
        target_slot->lifetime_ended = false;
      }
      return true;
    }
    // `Node* const n = new (arena) Node;` is only probed for a constant value;
    // failing is how the initializer turns out to be dynamic.
    if (compiler->constant_evaluation_required_depth > 0) {
      ReportConstexprPlacementFailure(
          node, "selected placement allocation function is not permitted in a "
                "constant expression");
    }
    return false;
  }
  ASTNode* size_expr = call->children->value.p[0];
  int64_t size = 0;
  if (!EvaluateIntegerExpressionInContext(ctx, size_expr, &size) || size < 0) {
    return false;
  }
  size_t allocation_size = 0;
  void* memory = ConstexprHeapMalloc(ctx, (size_t)size, &allocation_size);
  if (memory == NULL) {
    return false;
  }
  *result = (ConstexprValue){0};
  return ConstexprHeapAddress(ctx, memory, 0, result);
}

static bool ConstexprEvaluateDeallocationCall(ConstEvalContext* ctx,
                                              ASTNode* node) {
  if (node == NULL || node->op != AST_OP(call)) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->children == NULL || call->children->length == 0) {
    return false;
  }
  ConstexprValue pointer = {0};
  ASTNode* pointer_arg = call->children->value.p[0];
  if (!EvaluateConstexprValue(ctx, pointer_arg, pointer_arg->type, &pointer)) {
    return false;
  }
  if (pointer.is_address && pointer.heap_block == NULL &&
      pointer.address_object != NULL) {
    ConstexprHeapBlock* block =
        ConstexprHeapBlockForObject(ctx, pointer.address_object);
    if (block == NULL || !block->live || pointer.address_index != 0 ||
        block->object_offset != 0) {
      return false;
    }
    ConstexprHeapFree(ctx, block->memory);
    return true;
  }
  if (pointer.is_address && pointer.heap_block != NULL) {
    if (pointer.heap_index != 0 || !pointer.heap_block->live ||
        !ConstexprHasHeapBlock(ctx, pointer.heap_block)) {
      return false;
    }
    ConstexprHeapFree(ctx, pointer.heap_block->memory);
    return true;
  }
  // Only a null pointer is left that may be deallocated.
  if (pointer.is_address) {
    return pointer.ivalue == 0 && pointer.address_binding == NULL &&
           pointer.address_slot == NULL && pointer.address_object == NULL;
  }
  int64_t address = 0;
  return ConstexprValueAsInteger(pointer, &address) && address == 0;
}

static bool ConstexprEvaluateReallocationCall(ConstEvalContext* ctx,
                                              ASTNode* node,
                                              ConstexprValue* result) {
  if (node == NULL || node->op != AST_OP(call) || result == NULL) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->children == NULL || call->children->length != 2) {
    return false;
  }
  ConstexprValue pointer = {0};
  ASTNode* pointer_arg = call->children->value.p[0];
  if (!EvaluateConstexprValue(ctx, pointer_arg, pointer_arg->type, &pointer)) {
    return false;
  }
  ConstexprHeapBlock* old_block = NULL;
  if (pointer.is_address && pointer.heap_block != NULL) {
    if (pointer.heap_index != 0 || !pointer.heap_block->live) {
      return false;
    }
    old_block = pointer.heap_block;
  } else if (pointer.is_address) {
    if (pointer.ivalue != 0 || pointer.address_binding != NULL ||
        pointer.address_slot != NULL || pointer.address_object != NULL) {
      return false;
    }
  } else {
    int64_t address = 0;
    if (!ConstexprValueAsInteger(pointer, &address) || address != 0) {
      return false;
    }
  }
  int64_t size = 0;
  if (!EvaluateIntegerExpressionInContext(ctx, call->children->value.p[1],
                                          &size) ||
      size < 0) {
    return false;
  }
  void* memory = ConstexprHeapMalloc(ctx, (size_t)size, NULL);
  if (memory == NULL) {
    return false;
  }
  if (old_block != NULL) {
    ConstexprHeapBlock* new_block = ConstexprFindHeapBlock(ctx, memory);
    size_t count = old_block->size < new_block->size ? old_block->size
                                                     : new_block->size;
    memcpy(new_block->memory, old_block->memory, count);
    memcpy(new_block->states, old_block->states, count);
    new_block->object_type = old_block->object_type;
    old_block->live = false;
  }
  *result = (ConstexprValue){0};
  return ConstexprHeapAddress(ctx, memory, 0, result);
}

static bool ConstexprDereferenceAddress(ConstexprValue address,
                                        ConstexprValue* result);
static bool ConstexprNullAddress(ConstexprValue* result);
static ConstexprValue* ConstexprObjectSlot(ConstexprObject* object,
                                           size_t index);
static bool ConstexprMaterializeBaseSubobjectSlots(ConstEvalContext* ctx,
                                                   ConstexprObject* object);
static TypeRecord* ConstexprExceptionObjectType(TypeRecord* type);

void ConstEvalContextInit(ConstEvalContext* ctx) {
  VectorInit(&ctx->bindings);
  VectorInit(&ctx->objects);
  VectorInit(&ctx->heap_blocks);
  VectorInit(&ctx->exception_handles);
  VectorInit(&ctx->temporaries);
  VectorInit(&ctx->retained_bindings);
  ctx->exception = NULL;
  ctx->call_depth = 0;
  ctx->steps = 0;
  ctx->max_steps = CONSTEXPR_MAX_STEPS;
  ctx->unwinding_exceptions = 0;
  ctx->destroy_at_depth = 0;
  ctx->construct_at_call_depth = 0;
  ctx->allocation_new_expression = NULL;
  ctx->pcode_failure_reason = NULL;
  ctx->pcode_failure_kind = kConstexprPCodeFailureUnsupported;
}

void ConstEvalContextDestruct(ConstEvalContext* ctx) {
  for (size_t i = 0; i < ctx->exception_handles.length; i++) {
    free(ctx->exception_handles.value.p[i]);
  }
  VectorDestruct(&ctx->exception_handles);
  for (size_t i = 0; i < ctx->bindings.length; i++) {
    free(ctx->bindings.value.p[i]);
  }
  VectorDestruct(&ctx->bindings);
  for (size_t i = 0; i < ctx->temporaries.length; i++) {
    free(ctx->temporaries.value.p[i]);
  }
  VectorDestruct(&ctx->temporaries);
  for (size_t i = 0; i < ctx->retained_bindings.length; i++) {
    free(ctx->retained_bindings.value.p[i]);
  }
  VectorDestruct(&ctx->retained_bindings);
  for (size_t i = 0; i < ctx->objects.length; i++) {
    ConstexprObject* object = ctx->objects.value.p[i];
    for (size_t j = 0; j < object->slots.length; j++) {
      free(object->slots.value.p[j]);
    }
    VectorDestruct(&object->slots);
    free(object);
  }
  VectorDestruct(&ctx->objects);
  for (size_t i = 0; i < ctx->heap_blocks.length; i++) {
    ConstexprHeapBlock* block = ctx->heap_blocks.value.p[i];
    if (block != NULL) {
      free(block->memory);
      free(block->states);
      free(block);
    }
  }
  VectorDestruct(&ctx->heap_blocks);
}

bool ConstEvalStep(ConstEvalContext* ctx) {
  ctx->steps++;
  return ctx->steps <= ctx->max_steps;
}

bool ConstexprReferenceUsableInCurrentFunction(Symbol* symbol) {
  if (symbol == NULL || !symbol->is_constexpr_representable ||
      SymbolExtraOf(symbol)->constexpr_reference_scope == NULL ||
      compiler->current_function == NULL) {
    return false;
  }
  TypeRecord* scope = SymbolExtraOf(symbol)->constexpr_reference_scope;
  TypeRecord* current = compiler->current_function;
  if (scope == current) {
    return true;
  }
  Symbol* scope_symbol =
      TypeIsFunction(scope) ? scope->info.function.symbol : NULL;
  Symbol* current_symbol =
      TypeIsFunction(current) ? current->info.function.symbol : NULL;
  Symbol* current_origin =
      TypeIsFunction(current) ? current->info.function.template_origin : NULL;
  Symbol* scope_origin =
      TypeIsFunction(scope) ? scope->info.function.template_origin : NULL;
  if (scope_symbol != NULL && current_symbol != NULL &&
      StringEqualString(&scope_symbol->name, &current_symbol->name) &&
      scope_symbol->location == current_symbol->location &&
      scope->info.function.cxx_member_owner ==
          current->info.function.cxx_member_owner) {
    return true;
  }
  bool usable = current_origin != NULL &&
         (current_origin == scope_symbol ||
          (scope_origin != NULL && current_origin == scope_origin));
  return usable;
}

static ConstexprBinding* FindConstexprBinding(ConstEvalContext* ctx,
                                              Symbol* symbol) {
  if (symbol == NULL) {
    return NULL;
  }
  for (size_t i = ctx->bindings.length; i > 0; i--) {
    ConstexprBinding* binding = ctx->bindings.value.p[i - 1];
    if (binding->symbol == symbol) {
      return binding;
    }
  }
  if (symbol->flags.is_temp) {
    for (size_t i = ctx->temporaries.length; i > 0; i--) {
      ConstexprBinding* binding = ctx->temporaries.value.p[i - 1];
      if (binding->symbol == symbol) {
        return binding;
      }
    }
  }
  // A function-template body can retain the primary template's formal symbols
  // while the instantiated function type owns cloned formals.  They denote the
  // same argument slot even though their Symbol pointers differ.  Resolve that
  // slot in the innermost active call frame by argument number and name.
  if (symbol->flags.is_argument) {
    for (size_t i = ctx->bindings.length; i > 0; i--) {
      ConstexprBinding* binding = ctx->bindings.value.p[i - 1];
      if (binding->symbol != NULL && binding->symbol->flags.is_argument &&
          binding->symbol->value.arg_number == symbol->value.arg_number &&
          StringEqual(&binding->symbol->name, symbol->name.value)) {
        return binding;
      }
    }
  }
  return NULL;
}

static void ConstexprRecordTemporary(ConstEvalContext* ctx, Symbol* symbol,
                                     ConstexprObject* object) {
  if (symbol == NULL || !symbol->flags.is_temp || object == NULL) {
    return;
  }
  // A recursive call materializes the same temporary while the caller's is
  // still alive; that one stays recorded for the caller's cleanup.
  ConstexprBinding* binding = NULL;
  for (size_t i = ctx->temporaries.length; i > 0 && binding == NULL; i--) {
    ConstexprBinding* candidate = ctx->temporaries.value.p[i - 1];
    if (candidate->symbol == symbol &&
        (candidate->temporary_call_depth == ctx->call_depth ||
         candidate->object == NULL || candidate->object->destroyed)) {
      binding = candidate;
    }
  }
  if (binding == NULL) {
    binding = malloc(sizeof(ConstexprBinding));
    VectorAppend(&ctx->temporaries, binding);
  }
  *binding = (ConstexprBinding){.symbol = symbol,
                                .state = kValueStateValid,
                                .object = object,
                                .temporary_call_depth = ctx->call_depth};
}

// A class prvalue argument is materialized as the compound literal `T{expr}`,
// and that temporary is the by-value parameter object.  The caller's
// full-expression cleanup destroys it by the literal's name after the callee's
// bindings are gone, including when the call exits by an exception.
static void ConstexprRecordArgumentTemporary(ConstEvalContext* ctx,
                                             ASTNode* actual,
                                             ConstexprValue value) {
  if (actual == NULL || actual->op != AST_OP(compound_literal) ||
      !value.is_object) {
    return;
  }
  ASTNode* literal_sym = ((CompoundLiteralASTNode*)actual)->sym;
  if (literal_sym != NULL && literal_sym->op == AST_OP(identifier)) {
    ConstexprRecordTemporary(ctx, ((IdentifierASTNode*)literal_sym)->symbol,
                             value.object);
  }
}

static ConstexprBinding* ConstexprRecordScalarTemporary(ConstEvalContext* ctx,
                                                        Symbol* symbol) {
  ConstexprBinding* binding = malloc(sizeof(ConstexprBinding));
  *binding = (ConstexprBinding){.symbol = symbol,
                                .state = kValueStateIndeterminate,
                                .temporary_call_depth = ctx->call_depth};
  VectorAppend(&ctx->temporaries, binding);
  return binding;
}

static void ConstexprForgetTemporaryObject(ConstEvalContext* ctx,
                                           ConstexprObject* object) {
  if (object == NULL) {
    return;
  }
  for (size_t i = ctx->temporaries.length; i > 0; i--) {
    ConstexprBinding* binding = ctx->temporaries.value.p[i - 1];
    if (binding->object == object) {
      free(binding);
      VectorDeleteElement(&ctx->temporaries, i - 1);
    }
  }
}

bool ConstexprHasBinding(ConstEvalContext* ctx, Symbol* symbol) {
  return ctx != NULL && FindConstexprBinding(ctx, symbol) != NULL;
}

static void PushConstexprBinding(ConstEvalContext* ctx, Symbol* symbol,
                                 ConstexprValue value) {
  ConstexprBinding* binding = malloc(sizeof(ConstexprBinding));
  binding->symbol = symbol;
  binding->is_address = value.is_address;
  binding->is_floating = value.is_floating;
  binding->state = value.state;
  binding->ivalue = value.ivalue;
  binding->ihi = value.ihi;
  binding->fvalue = value.fvalue;
  binding->object = value.object;
  binding->address_binding = value.address_binding;
  binding->address_slot = value.address_slot;
  binding->address_object = value.address_object;
  binding->address_index = value.address_index;
  binding->heap_block = value.heap_block;
  binding->heap_index = value.heap_index;
  binding->address_type =
      value.is_address ? ConstexprAddressPointeeType(ctx, value) : NULL;
  binding->address_storage_began =
      value.is_address && ConstexprAddressStorageBegan(ctx, value);
  binding->durable = false;
  binding->external = false;
  binding->temporary_call_depth = 0;
  VectorAppend(&ctx->bindings, binding);
}

bool ConstexprValueAsInteger(ConstexprValue value, int64_t* result) {
  if (value.is_address) {
    ConstexprValue dereferenced;
    return ConstexprDereferenceAddress(value, &dereferenced) &&
           ConstexprValueAsInteger(dereferenced, result);
  }
  if (value.is_object) {
    return false;
  }
  if (value.state != kValueStateValid) {
    return false;
  }
  *result = value.is_floating ? (int64_t)value.fvalue : value.ivalue;
  return true;
}

bool ConstexprValueAsFloating(ConstexprValue value, double* result) {
  if (value.is_address) {
    ConstexprValue dereferenced;
    return ConstexprDereferenceAddress(value, &dereferenced) &&
           ConstexprValueAsFloating(dereferenced, result);
  }
  if (value.is_object) {
    return false;
  }
  if (value.state != kValueStateValid) {
    return false;
  }
  *result = value.is_floating ? value.fvalue : (double)value.ivalue;
  return true;
}

bool ConstexprBindingAsInteger(ConstEvalContext* ctx, Symbol* symbol,
                               int64_t* result) {
  ConstexprBinding* binding = FindConstexprBinding(ctx, symbol);
  if (binding == NULL || binding->object != NULL) {
    return false;
  }
  if (binding->state != kValueStateValid) {
    ctx->pcode_failure_reason =
        binding->state == kValueStateErroneous
            ? "erroneous value read in constant expression"
            : "indeterminate value read in constant expression";
    ctx->pcode_failure_kind = kConstexprPCodeFailureInvalid;
    return false;
  }
  if (binding->is_address) {
    if (binding->address_object != NULL) {
      ConstexprValue* value = ConstexprObjectSlot(binding->address_object,
                                                  binding->address_index);
      return value != NULL && ConstexprValueAsInteger(*value, result);
    }
    ConstexprValue* value = binding->address_slot;
    if (value != NULL) {
      return ConstexprValueAsInteger(*value, result);
    }
    if (binding->address_binding != NULL &&
        binding->address_binding->object == NULL &&
        !binding->address_binding->is_address) {
      *result = binding->address_binding->is_floating
          ? (int64_t)binding->address_binding->fvalue
          : binding->address_binding->ivalue;
      return true;
    }
    return false;
  }
  *result = binding->is_floating ? (int64_t)binding->fvalue : binding->ivalue;
  return true;
}

bool ConstexprBindingAsFloating(ConstEvalContext* ctx, Symbol* symbol,
                                double* result) {
  ConstexprBinding* binding = FindConstexprBinding(ctx, symbol);
  if (binding == NULL || binding->object != NULL) {
    return false;
  }
  if (binding->state != kValueStateValid) {
    ctx->pcode_failure_reason =
        binding->state == kValueStateErroneous
            ? "erroneous value read in constant expression"
            : "indeterminate value read in constant expression";
    ctx->pcode_failure_kind = kConstexprPCodeFailureInvalid;
    return false;
  }
  if (binding->is_address) {
    if (binding->address_object != NULL) {
      ConstexprValue* value = ConstexprObjectSlot(binding->address_object,
                                                  binding->address_index);
      return value != NULL && ConstexprValueAsFloating(*value, result);
    }
    ConstexprValue* value = binding->address_slot;
    if (value != NULL) {
      return ConstexprValueAsFloating(*value, result);
    }
    if (binding->address_binding != NULL &&
        binding->address_binding->object == NULL &&
        !binding->address_binding->is_address) {
      *result = binding->address_binding->is_floating
          ? binding->address_binding->fvalue
          : (double)binding->address_binding->ivalue;
      return true;
    }
    return false;
  }
  *result = binding->is_floating ? binding->fvalue : (double)binding->ivalue;
  return true;
}

static ConstexprValue* NewConstexprValueSlot(void) {
  ConstexprValue* slot = malloc(sizeof(ConstexprValue));
  *slot = (ConstexprValue){0};
  return slot;
}

static ConstexprObject* NewConstexprObject(ConstEvalContext* ctx,
                                           TypeRecord* type,
                                           size_t slot_count) {
  ConstexprObject* object = malloc(sizeof(ConstexprObject));
  object->type = type;
  object->active_union_member = NULL;
  object->lifetime_ended = false;
  object->destroyed = false;
  object->complete_object = object;
  object->complete_offset = 0;
  VectorInit(&object->slots);
  for (size_t i = 0; i < slot_count; i++) {
    VectorAppend(&object->slots, NewConstexprValueSlot());
  }
  if (ctx != NULL) {
    VectorAppend(&ctx->objects, object);
  }
  return object;
}

static void ConstexprSetObjectValueState(ConstexprObject* object,
                                         ValueState state) {
  if (object == NULL) {
    return;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL) {
      continue;
    }
    slot->state = state;
    if (slot->is_object) {
      ConstexprSetObjectValueState(slot->object, state);
    }
  }
}

void ConstexprSetSymbolObjectValueState(Symbol* symbol, ValueState state) {
  if (symbol == NULL || !symbol->flags.value_set || symbol->value.other == NULL) {
    return;
  }
  ConstexprSetObjectValueState((ConstexprObject*)symbol->value.other, state);
}

Symbol* ConstexprAddressBindingSymbol(const ConstexprValue* value) {
  return value != NULL && value->is_address && value->address_binding != NULL
             ? value->address_binding->symbol
             : NULL;
}

void ConstexprCanonicalizeAddressValue(ConstexprValue* value) {
  if (value == NULL || !value->is_address) {
    return;
  }
  *value = ConstexprResolveForwardedAddress(*value);
  for (size_t depth = 0;
       depth < 1024 && value->is_address && value->address_object == NULL &&
       value->heap_block == NULL && value->address_binding != NULL;
       depth++) {
    ConstexprBinding* binding = value->address_binding;
    if (!ConstexprBindingForwards(binding)) {
      break;
    }
    if (binding->address_object != NULL) {
      value->address_object = binding->address_object;
      if ((uint64_t)value->address_index + (uint64_t)binding->address_index <=
          SIZE_MAX) {
        value->address_index += binding->address_index;
      }
      value->address_binding = NULL;
      value->address_slot = NULL;
      break;
    }
    if (binding->heap_block != NULL) {
      value->heap_block = binding->heap_block;
      value->heap_index += binding->heap_index;
      value->address_binding = NULL;
      value->address_slot = NULL;
      break;
    }
    if (binding->object != NULL) {
      value->address_object = binding->object;
      value->address_binding = NULL;
      value->address_slot = NULL;
      break;
    }
    if (binding->is_address) {
      value->address_binding = binding->address_binding;
      value->address_slot = binding->address_slot;
      value->address_object = binding->address_object;
      value->address_index = binding->address_index;
      value->heap_block = binding->heap_block;
      value->heap_index = binding->heap_index;
      continue;
    }
    break;
  }
}

static ConstexprObject* ConstexprAddressTargetObject(ConstEvalContext* ctx,
                                                     ConstexprValue value) {
  if (ConstexprContextOwnsBinding(ctx, value.address_binding) &&
      value.address_binding->object != NULL) {
    return value.address_binding->object;
  }
  if (ConstexprContextOwnsSlot(ctx, value.address_slot) &&
      value.address_slot->is_object) {
    return value.address_slot->object;
  }
  if (ConstexprContextOwnsObject(ctx, value.address_object)) {
    if (TypeIsFixedArray(value.address_object->type)) {
      ConstexprValue* slot =
          ConstexprObjectSlot(value.address_object, value.address_index);
      return slot != NULL && slot->is_object ? slot->object : NULL;
    }
    return value.address_index == 0 ? value.address_object : NULL;
  }
  return NULL;
}

static ConstexprObject* CloneConstexprObjectImpl(ConstEvalContext* ctx,
                                                 ConstexprObject* object,
                                                 Vector* sources,
                                                 Vector* clones) {
  if (object == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < sources->length; i++) {
    if (sources->value.p[i] == object) {
      return clones->value.p[i];
    }
  }
  ConstexprObject* clone =
      NewConstexprObject(ctx, object->type, object->slots.length);
  VectorAppend(sources, object);
  VectorAppend(clones, clone);
  clone->active_union_member = object->active_union_member;
  clone->lifetime_ended = object->lifetime_ended;
  clone->complete_offset = object->complete_offset;
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* from = object->slots.value.p[i];
    ConstexprValue* to = clone->slots.value.p[i];
    *to = *from;
    to->external = false;
    if (from->is_object) {
      to->object =
          CloneConstexprObjectImpl(ctx, from->object, sources, clones);
      if (to->object == NULL) {
        return NULL;
      }
    }
  }
  clone->complete_object =
      object->complete_object != NULL
          ? CloneConstexprObjectImpl(ctx, object->complete_object, sources,
                                     clones)
          : clone;
  return clone;
}

static ConstexprObject* CloneNonVirtualConstexprObject(
    ConstEvalContext* ctx, ConstexprObject* object) {
  if (object == NULL) {
    return NULL;
  }
  ConstexprObject* clone =
      NewConstexprObject(ctx, object->type, object->slots.length);
  clone->active_union_member = object->active_union_member;
  clone->lifetime_ended = object->lifetime_ended;
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* from = object->slots.value.p[i];
    ConstexprValue* to = clone->slots.value.p[i];
    *to = *from;
    to->external = false;
    if (from->is_object) {
      to->object = CloneNonVirtualConstexprObject(ctx, from->object);
      if (to->object == NULL) {
        return NULL;
      }
    }
  }
  return clone;
}

static ConstexprObject* CloneConstexprObject(ConstEvalContext* ctx,
                                             ConstexprObject* object) {
  ConstexprObject* root =
      object != NULL && object->complete_object != NULL
          ? object->complete_object
          : object;
  if (root != NULL && root->type != NULL &&
      TypeIsStructOrUnion(root->type) &&
      root->type->info.struct_info != NULL &&
      !StructHasVirtualBases(root->type->info.struct_info)) {
    return CloneNonVirtualConstexprObject(ctx, object);
  }
  Vector sources;
  Vector clones;
  VectorInit(&sources);
  VectorInit(&clones);
  ConstexprObject* clone =
      CloneConstexprObjectImpl(ctx, object, &sources, &clones);
  VectorDestruct(&sources);
  VectorDestruct(&clones);
  return clone;
}

static size_t ConstexprNonVirtualBaseCount(Struct* str) {
  if (str == NULL) {
    return 0;
  }
  size_t count = 0;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !base->is_virtual) {
      count++;
    }
  }
  return count;
}

size_t ConstexprBaseStorageIndex(Struct* str, size_t base_vector_index) {
  size_t storage = 0;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual) {
      continue;
    }
    if (i == base_vector_index) {
      return storage;
    }
    storage++;
  }
  return storage;
}

static size_t ConstexprVirtualBaseStorageIndex(Struct* str,
                                               size_t virtual_base_index) {
  return ConstexprNonVirtualBaseCount(str) + virtual_base_index;
}

size_t ConstexprMemberStorageIndex(Struct* str, StructMember* member) {
  if (str == NULL || member == NULL || str->is_union) {
    return member != NULL ? member->index : 0;
  }
  return ConstexprNonVirtualBaseCount(str) + str->virtual_bases.length +
         member->index;
}

size_t ConstexprObjectSlotCount(TypeRecord* type) {
  if (type != NULL && TypeIsFixedArray(type)) {
    return type->info.array.size.fixed;
  }
  if (type != NULL && TypeIsStructOrUnion(type) &&
      type->info.struct_info != NULL) {
    Struct* str = type->info.struct_info;
    // Every member has a slot, so declaring members after an object exists
    // would leave that object shorter than later ones.
    CXXDeclarePendingSpecialMembers(str);
    return str->is_union
               ? 1
               : str->members.length + ConstexprNonVirtualBaseCount(str) +
                     str->virtual_bases.length;
  }
  return 0;
}

static ConstexprValue* ConstexprSlotForOffset(TypeRecord* type,
                                              ConstexprObject* object,
                                              size_t offset) {
  if (type == NULL || object == NULL) {
    return NULL;
  }
  if (TypeIsFixedArray(type)) {
    size_t elem_size =
        type->next != NULL ? (size_t)type->next->size : 0;
    if (elem_size == 0) {
      return NULL;
    }
    size_t index = offset / elem_size;
    size_t elem_offset = offset % elem_size;
    ConstexprValue* slot = ConstexprObjectSlot(object, index);
    if (slot == NULL) {
      return NULL;
    }
    if (elem_offset == 0 || !slot->is_object) {
      return elem_offset == 0 ? slot : NULL;
    }
    return ConstexprSlotForOffset(type->next, slot->object, elem_offset);
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    Struct* str = type->info.struct_info;
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      if (base == NULL || base->type == NULL || base->is_virtual) {
        continue;
      }
      size_t base_size = (size_t)base->type->size;
      if (TypeIsStructOrUnion(base->type) &&
          base->type->info.struct_info != NULL) {
        base_size =
            (size_t)base->type->info.struct_info->non_virtual_size;
      }
      if (offset < (size_t)base->byte_offset ||
          offset >= (size_t)base->byte_offset + base_size) {
        continue;
      }
      ConstexprValue* base_slot = ConstexprObjectSlot(
          object, ConstexprBaseStorageIndex(str, i));
      if (base_slot == NULL) {
        return NULL;
      }
      if (!base_slot->is_object || base_slot->object == NULL) {
        base_slot->is_object = true;
        base_slot->is_address = false;
        base_slot->is_floating = false;
        base_slot->ivalue = 0;
        base_slot->fvalue = 0;
        base_slot->object = NewConstexprObject(
            NULL, base->type, ConstexprObjectSlotCount(base->type));
        if (base_slot->object != NULL) {
          ConstexprObject* root =
              object->complete_object != NULL &&
                      object->complete_object != object
                  ? object->complete_object
                  : object;
          if (base_slot->object != root) {
            base_slot->object->complete_object = root;
            size_t parent_offset =
                object->complete_object == root ? object->complete_offset : 0;
            base_slot->object->complete_offset =
                parent_offset + (size_t)base->byte_offset;
          }
        }
        if (base_slot->object == NULL ||
            !ConstexprMaterializeBaseSubobjectSlots(NULL, base_slot->object)) {
          return NULL;
        }
      }
      return ConstexprSlotForOffset(
          base->type, base_slot->object, offset - (size_t)base->byte_offset);
    }
    for (size_t i = 0; i < str->virtual_bases.length; i++) {
      CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
      if (base == NULL || base->type == NULL) {
        continue;
      }
      size_t base_size = (size_t)base->type->size;
      if (offset < (size_t)base->byte_offset ||
          offset >= (size_t)base->byte_offset + base_size) {
        continue;
      }
      ConstexprValue* base_slot = ConstexprObjectSlot(
          object, ConstexprVirtualBaseStorageIndex(str, i));
      if (base_slot == NULL || !base_slot->is_object ||
          base_slot->object == NULL) {
        return NULL;
      }
      return ConstexprSlotForOffset(
          base->type, base_slot->object, offset - (size_t)base->byte_offset);
    }
    for (size_t i = 0; i < str->members.length; i++) {
      StructMember* member = str->members.value.p[i];
      if (member == NULL || member->symbol == NULL || member->is_static ||
          member->is_member_function || member->is_bit_field ||
          StorageIs(member->symbol->storage, STO(typedef))) {
        continue;
      }
      size_t member_size = member->symbol->type != NULL
                               ? (size_t)member->symbol->type->size
                               : 0;
      if (offset < (size_t)member->byte_offset ||
          offset >= (size_t)member->byte_offset + member_size) {
        continue;
      }
      ConstexprValue* slot = ConstexprObjectSlot(
          object, ConstexprMemberStorageIndex(str, member));
      size_t member_offset = offset - (size_t)member->byte_offset;
      if (slot == NULL) {
        return NULL;
      }
      if (member_offset == 0 || !slot->is_object) {
        return member_offset == 0 ? slot : NULL;
      }
      return ConstexprSlotForOffset(member->symbol->type, slot->object,
                                    member_offset);
    }
  }
  return offset == 0 ? ConstexprObjectSlot(object, 0) : NULL;
}

static ConstexprObject* ConstexprSubobjectAtOffset(ConstexprObject* object,
                                                   TypeRecord* target_type,
                                                   size_t offset) {
  if (object == NULL || object->type == NULL || target_type == NULL) {
    return NULL;
  }
  if (offset == 0 &&
      TypeEqualIgnoringTopLevelQualifierMask(
          object->type, target_type, kQualConst | kQualVolatile)) {
    return object;
  }
  if (!TypeIsStructOrUnion(object->type) ||
      object->type->info.struct_info == NULL) {
    return NULL;
  }
  Struct* str = object->type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL ||
        offset < (size_t)base->byte_offset) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(
        object, ConstexprBaseStorageIndex(str, i));
    if (slot == NULL || !slot->is_object || slot->object == NULL) {
      continue;
    }
    size_t relative = offset - (size_t)base->byte_offset;
    ConstexprObject* found =
        ConstexprSubobjectAtOffset(slot->object, target_type, relative);
    if (found != NULL) {
      return found;
    }
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        offset < (size_t)base->byte_offset) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(
        object, ConstexprVirtualBaseStorageIndex(str, i));
    if (slot == NULL || !slot->is_object || slot->object == NULL) {
      continue;
    }
    size_t relative = offset - (size_t)base->byte_offset;
    ConstexprObject* found =
        ConstexprSubobjectAtOffset(slot->object, target_type, relative);
    if (found != NULL) {
      return found;
    }
  }
  return NULL;
}

static bool ConstexprMaterializeBaseSubobjectSlots(ConstEvalContext* ctx,
                                                   ConstexprObject* object) {
  if (ctx == NULL || object == NULL || object->type == NULL ||
      !TypeIsStructOrUnion(object->type) ||
      object->type->info.struct_info == NULL ||
      object->type->info.struct_info->is_union) {
    return true;
  }
  Struct* str = object->type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL) {
      continue;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i));
    if (slot == NULL) {
      return false;
    }
    if (slot->is_object && slot->object != NULL) {
      // A base records the complete object so a later cast back to the
      // derived class (`static_cast<D&>(*this)` from a CRTP base) can find it.
      ConstexprObject* root =
          object->complete_object != NULL ? object->complete_object : object;
      // New objects start as their own complete object.  A base that still
      // says that has not been attached to the object it is a part of.
      if (slot->object != root &&
          (slot->object->complete_object == NULL ||
           slot->object->complete_object == slot->object)) {
        slot->object->complete_object = root;
        slot->object->complete_offset =
            object->complete_offset + (size_t)base->byte_offset;
      }
      if (!ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object)) {
        return false;
      }
      continue;
    }
    slot->is_object = true;
    slot->is_address = false;
    slot->is_floating = false;
    slot->ivalue = 0;
    slot->fvalue = 0;
    slot->object =
        NewConstexprObject(ctx, base->type, ConstexprObjectSlotCount(base->type));
    ConstexprObject* root =
        object->complete_object != NULL ? object->complete_object : object;
    if (slot->object != NULL && slot->object != root) {
      slot->object->complete_object = root;
      slot->object->complete_offset =
          object->complete_offset + (size_t)base->byte_offset;
    }
    if (slot->object == NULL ||
        !ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object)) {
      return false;
    }
  }
  ConstexprObject* complete =
      object->complete_object != NULL ? object->complete_object : object;
  Struct* complete_struct =
      complete->type != NULL && TypeIsStructOrUnion(complete->type)
          ? complete->type->info.struct_info
          : NULL;
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* info = str->virtual_bases.value.p[i];
    if (info == NULL || info->type == NULL || complete_struct == NULL) {
      continue;
    }
    size_t complete_index = SIZE_MAX;
    CXXVirtualBaseInfo* complete_info = NULL;
    for (size_t j = 0; j < complete_struct->virtual_bases.length; j++) {
      CXXVirtualBaseInfo* candidate =
          complete_struct->virtual_bases.value.p[j];
      if (candidate != NULL && candidate->type != NULL &&
          TypeEqual(candidate->type, info->type)) {
        complete_index = j;
        complete_info = candidate;
        break;
      }
    }
    if (complete_index == SIZE_MAX || complete_info == NULL) {
      continue;
    }
    ConstexprValue* complete_slot = ConstexprObjectSlot(
        complete,
        ConstexprVirtualBaseStorageIndex(complete_struct, complete_index));
    ConstexprValue* local_slot = ConstexprObjectSlot(
        object, ConstexprVirtualBaseStorageIndex(str, i));
    if (complete_slot == NULL || local_slot == NULL) {
      return false;
    }
    if (!complete_slot->is_object || complete_slot->object == NULL) {
      complete_slot->is_object = true;
      complete_slot->object = NewConstexprObject(
          ctx, complete_info->type,
          ConstexprObjectSlotCount(complete_info->type));
      complete_slot->object->complete_object = complete;
      complete_slot->object->complete_offset =
          (size_t)complete_info->byte_offset;
      if (!ConstexprMaterializeBaseSubobjectSlots(ctx,
                                                 complete_slot->object)) {
        return false;
      }
    }
    *local_slot = *complete_slot;
  }
  return true;
}

// Gives each class element of the array |array|, at any depth, its own
// object, as a constructor run on `&a[i]` needs one to write to.
static bool ConstexprMaterializeClassElements(ConstEvalContext* ctx,
                                              ConstexprObject* array) {
  if (array == NULL || array->type == NULL || !TypeIsFixedArray(array->type)) {
    return true;
  }
  TypeRecord* element = array->type->next;
  if (element == NULL ||
      !(TypeIsFixedArray(element) || TypeIsStructOrUnion(element))) {
    return true;
  }
  for (size_t i = 0; i < array->slots.length; i++) {
    ConstexprValue* slot = array->slots.value.p[i];
    if (slot == NULL) {
      return false;
    }
    if (!slot->is_object || slot->object == NULL) {
      *slot = (ConstexprValue){
          .is_object = true,
          .object = NewConstexprObject(ctx, element,
                                       ConstexprObjectSlotCount(element)),
      };
    }
    if (slot->object == NULL ||
        !ConstexprMaterializeClassElements(ctx, slot->object) ||
        !ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object)) {
      return false;
    }
  }
  return true;
}

static ConstexprValue* ConstexprObjectSlot(ConstexprObject* object,
                                           size_t index) {
  if (object == NULL || index >= object->slots.length) {
    return NULL;
  }
  return object->slots.value.p[index];
}

static ConstexprObject* ConstexprCharArrayObject(ConstEvalContext* ctx,
                                                 TypeRecord* array_type,
                                                 const unsigned char* bytes,
                                                 size_t byte_count);

static bool ConstexprIsStringLiteral(ASTNode* node) {
  return node != NULL &&
         (node->op == AST_OP(string) || node->op == AST_OP(string_wide));
}

static ConstexprObject* ConstexprStringObject(ConstEvalContext* ctx,
                                              ASTNode* node,
                                              TypeRecord* array_type) {
  if (!ConstexprIsStringLiteral(node) || array_type == NULL ||
      !TypeIsFixedArray(array_type) || !TypeIsIntegral(array_type->next)) {
    return NULL;
  }
  ConstantASTNode* literal = (ConstantASTNode*)node;
  if (literal->value.string == NULL) {
    return NULL;
  }
  return ConstexprCharArrayObject(
      ctx, array_type, (const unsigned char*)literal->value.string->value,
      literal->value.string->length);
}

// The contents of a string literal hold each element in |element_size|
// little-endian bytes.
static ConstexprObject* ConstexprCharArrayObject(ConstEvalContext* ctx,
                                                 TypeRecord* array_type,
                                                 const unsigned char* bytes,
                                                 size_t byte_count) {
  size_t element_size =
      array_type->next->size > 0 ? (size_t)array_type->next->size : 1;
  size_t length = byte_count / element_size;
  size_t slot_count = ConstexprObjectSlotCount(array_type);
  if (slot_count < length + 1) {
    slot_count = length + 1;
  }
  ConstexprObject* object =
      NewConstexprObject(ctx, array_type, slot_count);
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = ConstexprObjectSlot(object, i);
    uint64_t value = 0;
    for (size_t b = 0; i < length && b < element_size && b < 8; b++) {
      value |= (uint64_t)bytes[i * element_size + b] << (8 * b);
    }
    slot->ivalue = (int64_t)value;
    slot->fvalue = (double)slot->ivalue;
  }
  return object;
}

ConstexprObject* ConstexprDurableCharArrayObject(TypeRecord* element,
                                                 const unsigned char* bytes,
                                                 size_t byte_count) {
  if (element == NULL || element->size <= 0 || !TypeIsIntegral(element)) {
    return NULL;
  }
  size_t length = byte_count / (size_t)element->size;
  TypeRecord* array_type =
      NewBasicArrayTypeRecord(kQualPlain, (int)length + 1, false);
  TypeRecordChain(array_type, TypeRecordCopy(element));
  array_type = TypeRecordCalculateSize(array_type);
  return ConstexprCharArrayObject(NULL, array_type, bytes, byte_count);
}

static bool ConstexprObjectIsUnion(ConstexprObject* object) {
  return object != NULL && TypeIsStructOrUnion(object->type) &&
         object->type->info.struct_info != NULL &&
         object->type->info.struct_info->is_union;
}

static size_t ConstexprMemberSlotIndex(ConstexprObject* object,
                                       StructMember* member) {
  if (ConstexprObjectIsUnion(object)) {
    return 0;
  }
  if (object == NULL || member == NULL || object->type == NULL ||
      object->type->info.struct_info == NULL) {
    return member != NULL ? member->index : 0;
  }
  return ConstexprMemberStorageIndex(object->type->info.struct_info, member);
}

static bool ConstexprIsBitField(StructMember* member) {
  return member != NULL && member->is_bit_field && member->bit_size > 0 &&
         member->symbol != NULL && member->symbol->type != NULL;
}

// The value a bit-field holds after storing |value|: its low bit_size bits,
// sign-extended unless the member's type is unsigned.
static int64_t ConstexprBitFieldValue(StructMember* member, int64_t value) {
  if (!ConstexprIsBitField(member) || member->bit_size >= 64) {
    return value;
  }
  uint64_t mask = (UINT64_C(1) << member->bit_size) - 1;
  uint64_t bits = (uint64_t)value & mask;
  TypeRecord* type = member->symbol->type;
  if (!TypeIsUnsigned(type) && !TypeIsBool(type) &&
      ((bits >> (member->bit_size - 1)) & 1) != 0) {
    bits |= ~mask;
  }
  return (int64_t)bits;
}

static void ConstexprTruncateBitFieldSlot(StructMember* member,
                                          ConstexprValue* slot) {
  if (ConstexprIsBitField(member) && slot != NULL && !slot->is_object &&
      !slot->is_address && !slot->is_floating) {
    slot->ivalue = ConstexprBitFieldValue(member, slot->ivalue);
    slot->fvalue = (double)slot->ivalue;
  }
}

// The bit-field an lvalue such as `r.a` or `p->a` designates, or NULL.
static StructMember* ConstexprLValueBitField(ASTNode* lvalue) {
  if (lvalue == NULL ||
      (lvalue->op != AST_OP(dot) && lvalue->op != AST_OP(arrow))) {
    return NULL;
  }
  ASTNode* right = ((BinaryASTNode*)lvalue)->right;
  if (right == NULL || right->op != AST_OP(structmember)) {
    return NULL;
  }
  StructMember* member = ((StructMemberASTNode*)right)->member;
  return ConstexprIsBitField(member) ? member : NULL;
}

static StructMember* ConstexprDirectMemberNamed(Struct* str, String* name);

// True when |member| is a member of an anonymous struct or union of |str|, at
// any depth.  Such a member is named through the enclosing class (`in_` of
// `struct B { union { Inner in_; }; }` is `b.in_`) but is stored in the
// anonymous member's own subobject.
static bool ConstexprStructHasAnonymousMember(Struct* str,
                                              StructMember* member) {
  for (size_t i = 0; str != NULL && i < str->members.length; i++) {
    StructMember* anon = str->members.value.p[i];
    if (anon == NULL || !anon->is_anon || anon->symbol == NULL ||
        anon->symbol->type == NULL ||
        !TypeIsStructOrUnion(anon->symbol->type) ||
        anon->symbol->type->info.struct_info == NULL) {
      continue;
    }
    Struct* inner = anon->symbol->type->info.struct_info;
    // The member the access names can be a different StructMember node than
    // the one in the anonymous type (see ConstexprResolveAnonymousMember), so
    // match by name, which is unique within the anonymous aggregate.
    if (member->symbol != NULL &&
        ConstexprDirectMemberNamed(inner, &member->symbol->name) != NULL) {
      return true;
    }
    if (ConstexprStructHasAnonymousMember(inner, member)) {
      return true;
    }
  }
  return false;
}

ConstexprObject* ConstexprObjectForMember(ConstexprObject* object,
                                          StructMember* member) {
  if (object == NULL || member == NULL || object->type == NULL ||
      !TypeIsStructOrUnion(object->type) ||
      object->type->info.struct_info == NULL) {
    return NULL;
  }
  Struct* str = object->type->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    if (str->members.value.p[i] == member) {
      return object;
    }
  }
  // A member of an anonymous aggregate is reached from the object that
  // declares the anonymous member, which is not necessarily the most derived
  // object a base class constructor was invoked on.
  if (ConstexprStructHasAnonymousMember(str, member)) {
    return object;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(
        object, ConstexprBaseStorageIndex(str, i));
    ConstexprObject* found =
        slot != NULL && slot->is_object
            ? ConstexprObjectForMember(slot->object, member)
            : NULL;
    if (found != NULL) {
      return found;
    }
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    ConstexprValue* slot = ConstexprObjectSlot(
        object, ConstexprVirtualBaseStorageIndex(str, i));
    ConstexprObject* found =
        slot != NULL && slot->is_object
            ? ConstexprObjectForMember(slot->object, member)
            : NULL;
    if (found != NULL) {
      return found;
    }
  }
  return NULL;
}

static StructMember* ConstexprDirectMemberNamed(Struct* str, String* name) {
  for (size_t i = 0; str != NULL && name != NULL && i < str->members.length;
       i++) {
    StructMember* direct = str->members.value.p[i];
    if (direct != NULL && direct->symbol != NULL &&
        StringEqualString(&direct->symbol->name, name)) {
      return direct;
    }
  }
  return NULL;
}

static bool ConstexprUnionMemberActive(ConstexprObject* object,
                                       StructMember* member);
static void ConstexprActivateUnionMember(ConstexprObject* object,
                                         StructMember* member);

// A member of an anonymous union or struct is named through the enclosing
// class (`m.b` for `struct M { union { void* f; long b; }; }`), but its value
// lives in the anonymous member's own subobject.  Descends `*object` into that
// subobject, creating it as needed (and activating it in a union when
// `activate`), and replaces `*member` with the anonymous type's own member.
// Returns false, changing nothing, when `*member` is not reached that way.
static bool ConstexprResolveAnonymousMember(ConstEvalContext* ctx,
                                            ConstexprObject** object,
                                            StructMember** member,
                                            bool activate) {
  ConstexprObject* current = *object;
  StructMember* target = *member;
  if (current == NULL || target == NULL || target->symbol == NULL ||
      current->type == NULL || !TypeIsStructOrUnion(current->type) ||
      current->type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = current->type->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    if (str->members.value.p[i] == target) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* anon = str->members.value.p[i];
    if (anon == NULL || !anon->is_anon || anon->symbol == NULL ||
        anon->symbol->type == NULL || !TypeIsStructOrUnion(anon->symbol->type) ||
        anon->symbol->type->info.struct_info == NULL) {
      continue;
    }
    Struct* inner_str = anon->symbol->type->info.struct_info;
    StructMember* inner =
        ConstexprDirectMemberNamed(inner_str, &target->symbol->name);
    if (inner == NULL &&
        FindStructMember(inner_str, &target->symbol->name) == NULL) {
      continue;
    }
    if (activate) {
      ConstexprActivateUnionMember(current, anon);
    } else if (!ConstexprUnionMemberActive(current, anon)) {
      return false;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(current, ConstexprMemberSlotIndex(current, anon));
    if (slot == NULL) {
      return false;
    }
    if (!slot->is_object || slot->object == NULL) {
      slot->is_object = true;
      slot->is_address = false;
      slot->is_floating = false;
      slot->ivalue = 0;
      slot->fvalue = 0;
      slot->object =
          NewConstexprObject(ConstexprSubobjectOwner(ctx, current),
                             anon->symbol->type,
                             ConstexprObjectSlotCount(anon->symbol->type));
      if (slot->object == NULL) {
        return false;
      }
    }
    *object = slot->object;
    *member = inner != NULL ? inner : target;
    if (inner == NULL) {
      ConstexprResolveAnonymousMember(ctx, object, member, activate);
    }
    return true;
  }
  return false;
}

static bool ConstexprObjectHasDirectMemberNamed(ConstexprObject* object,
                                                StructMember* member) {
  if (object == NULL || member == NULL || member->symbol == NULL ||
      object->type == NULL || !TypeIsStructOrUnion(object->type) ||
      object->type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = object->type->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* direct = str->members.value.p[i];
    if (direct != NULL && direct->symbol != NULL &&
        StringEqualString(&direct->symbol->name, &member->symbol->name)) {
      return true;
    }
  }
  return false;
}

static bool ConstexprObjectHasVirtualBases(ConstexprObject* object) {
  ConstexprObject* root =
      object != NULL && object->complete_object != NULL
          ? object->complete_object
          : object;
  return root != NULL && root->type != NULL &&
         TypeIsStructOrUnion(root->type) &&
         root->type->info.struct_info != NULL &&
         StructHasVirtualBases(root->type->info.struct_info);
}

static bool ConstexprUnionMemberActive(ConstexprObject* object,
                                       StructMember* member) {
  if (!ConstexprObjectIsUnion(object)) {
    return true;
  }
  StructMember* active = object->active_union_member;
  if (active == member) {
    return true;
  }
  // Template instantiation and initializer reconstruction can produce an
  // equivalent StructMember node for the same union field.  Member names are
  // unique within a union, so compare the canonical field identity rather than
  // requiring allocator identity.
  return active != NULL && active->symbol != NULL && member != NULL &&
         member->symbol != NULL &&
         StringEqualString(&active->symbol->name, &member->symbol->name);
}

static void ConstexprActivateUnionMember(ConstexprObject* object,
                                         StructMember* member) {
  if (ConstexprObjectIsUnion(object)) {
    Struct* str = object->type->info.struct_info;
    object->active_union_member = member;
    for (size_t i = 0; str != NULL && member != NULL &&
                       member->symbol != NULL && i < str->members.length; i++) {
      StructMember* direct = str->members.value.p[i];
      if (direct != NULL && direct->symbol != NULL &&
          StringEqualString(&direct->symbol->name, &member->symbol->name)) {
        object->active_union_member = direct;
        break;
      }
    }
  }
}

static bool ConstexprNullAddress(ConstexprValue* result) {
  *result = (ConstexprValue){.is_address = true};
  return true;
}

// Whether the address of |binding| is what it holds: a reference's address is
// its referent's, and `this` may hold the object itself.  A pointer variable's
// own address is not the address it holds.
static bool ConstexprBindingForwards(ConstexprBinding* binding) {
  return binding->symbol == NULL || binding->symbol->type == NULL ||
         !TypeIsPointer(binding->symbol->type) || !binding->is_address;
}

static ConstexprValue ConstexprResolveForwardedAddress(ConstexprValue value) {
  size_t forwarded = 0;
  while (value.is_address && value.address_binding != NULL &&
         forwarded++ < 1024) {
    ConstexprBinding* binding = value.address_binding;
    if (binding->is_address && ConstexprBindingForwards(binding)) {
      if (binding->address_binding == binding) {
        break;
      }
      value = (ConstexprValue){
          .is_address = true,
          .ivalue = binding->ivalue,
          .address_binding = binding->address_binding,
          .address_slot = binding->address_slot,
          .address_object = binding->address_object,
          .address_index = binding->address_index,
          .heap_block = binding->heap_block,
          .heap_index = binding->heap_index,
      };
      continue;
    }
    if (binding->object != NULL && TypeIsFixedArray(binding->object->type)) {
      value.address_binding = NULL;
      value.address_object = binding->object;
      value.address_index = 0;
    }
    break;
  }
  if (value.is_address && value.address_slot != NULL &&
      value.address_slot->is_object && value.address_slot->object != NULL &&
      TypeIsFixedArray(value.address_slot->object->type)) {
    value.address_object = value.address_slot->object;
    value.address_slot = NULL;
    value.address_index = 0;
  }
  return value;
}

// The address a pointer binding holds, or the location a reference binding
// designates.
static bool ConstexprBindingAddress(ConstexprBinding* binding,
                                    ConstexprValue* result) {
  if (binding->heap_block == NULL && binding->address_binding == NULL &&
      binding->address_slot == NULL && binding->address_object == NULL) {
    return false;
  }
  *result = (ConstexprValue){.is_address = true,
                             .address_binding = binding->address_binding,
                             .address_slot = binding->address_slot,
                             .address_object = binding->address_object,
                             .address_index = binding->address_index,
                             .heap_block = binding->heap_block,
                             .heap_index = binding->heap_index};
  return true;
}

static bool ConstexprDereferenceAddress(ConstexprValue address,
                                        ConstexprValue* result) {
  if (!address.is_address) {
    return false;
  }
  if (address.address_object != NULL) {
    ConstexprValue* slot =
        ConstexprObjectSlot(address.address_object, address.address_index);
    if (slot == NULL || slot->external || slot->lifetime_ended) {
      return false;
    }
    *result = *slot;
    return true;
  }
  if (address.address_slot != NULL) {
    if (address.address_slot->external) {
      return false;
    }
    *result = *address.address_slot;
    return true;
  }
  if (address.address_binding != NULL) {
    ConstexprBinding* binding = address.address_binding;
    if (binding->external) {
      return false;
    }
    *result = (ConstexprValue){
        .is_object = binding->object != NULL,
        .is_address = binding->is_address,
        .is_floating = binding->is_floating,
        .state = binding->state,
        .ivalue = binding->ivalue,
        .fvalue = binding->fvalue,
        .object = binding->object,
        .address_binding = binding->address_binding,
        .address_slot = binding->address_slot,
        .address_object = binding->address_object,
        .address_index = binding->address_index,
        .heap_block = binding->heap_block,
        .heap_index = binding->heap_index,
    };
    return true;
  }
  if (address.heap_block != NULL && address.heap_block->live) {
    if (address.heap_index >= address.heap_block->size) {
      return false;
    }
    *result = (ConstexprValue){
        .state = (ValueState)address.heap_block->states[address.heap_index],
        .ivalue = (int64_t)(signed char)address.heap_block->memory[address.heap_index],
    };
    return true;
  }
  return false;
}

// The value a pointer to |pointee| designates.  A class object's own address
// is `{address_object = object}`, which ConstexprDereferenceAddress reads as
// the object's first slot.  Only |designate_only| callers, which go on to
// name a member's storage rather than read the object, may reach a static
// that is not a constant.
static bool ConstexprDereferencePointee(ConstexprValue address,
                                        TypeRecord* pointee,
                                        bool designate_only,
                                        ConstexprValue* result) {
  ConstexprObject* object = address.address_object;
  if (object == NULL && address.address_binding != NULL &&
      address.address_slot == NULL) {
    object = address.address_binding->object;
  }
  if (address.is_address && object != NULL && address.address_index == 0 &&
      address.heap_block == NULL && pointee != NULL && object->type != NULL &&
      TypeIsStructOrUnion(object->type) &&
      TypeEqualIgnoringTopLevelQualifierMask(pointee, object->type,
                                             kQualConst | kQualVolatile)) {
    ConstexprValue* first = ConstexprObjectSlot(object, 0);
    if (!designate_only &&
        ((address.address_binding != NULL &&
          address.address_binding->external) ||
         (first != NULL && first->external))) {
      return false;
    }
    *result = (ConstexprValue){.is_object = true, .object = object};
    return true;
  }
  return ConstexprDereferenceAddress(address, result);
}

// Whether pointer-typed |node| designates |slot| in storage that is not a
// constant: the pointer is the slot's value, so the slot's address must not
// stand in for it.
static bool ConstexprPointerValueIsExternal(ASTNode* node,
                                            const ConstexprValue* slot) {
  return slot != NULL && slot->external && node != NULL &&
         node->type != NULL && TypeIsPointer(node->type);
}

static bool ConstexprAddressIsPastEnd(ConstexprValue address) {
  return address.address_object != NULL &&
         address.address_object->type != NULL &&
         TypeIsFixedArray(address.address_object->type) &&
         address.address_index >= address.address_object->slots.length;
}

static bool ConstexprAddressEqual(ConstexprValue left, ConstexprValue right) {
  // An element's address may also carry the element's slot.
  bool elements = left.address_object != NULL && right.address_object != NULL;
  return left.is_address && right.is_address &&
         left.address_binding == right.address_binding &&
         (elements || left.address_slot == right.address_slot) &&
         left.address_object == right.address_object &&
         left.address_index == right.address_index &&
         left.heap_block == right.heap_block &&
         left.heap_index == right.heap_index;
}

static bool EvaluateConstexprAddressValue(ConstEvalContext* ctx, ASTNode* node,
                                          ConstexprValue* result);

static bool EvaluateConstexprLValue(ConstEvalContext* ctx, ASTNode* node,
                                    ConstexprBinding** binding) {
  if (node == NULL || node->op != AST_OP(identifier)) {
    if (node != NULL && node->op == AST_OP(contents)) {
      UnaryASTNode* contents = (UnaryASTNode*)node;
      ConstexprValue address;
      if (EvaluateConstexprAddressValue(ctx, contents->sub, &address)) {
        if (address.address_binding != NULL) {
          *binding = address.address_binding;
          return true;
        }
        if (address.address_slot != NULL && address.address_slot->is_address &&
            address.address_slot->address_binding != NULL) {
          *binding = address.address_slot->address_binding;
          return true;
        }
      }
    }
    return false;
  }
  IdentifierASTNode* id = (IdentifierASTNode*)node;
  if (id->symbol == NULL || TypeIsConst(id->symbol->type)) {
    return false;
  }
  *binding = FindConstexprBinding(ctx, id->symbol);
  if (*binding == NULL && id->symbol->flags.is_temp &&
      id->symbol->type != NULL && TypeIsScalar(id->symbol->type)) {
    // A compiler temporary holding a full-expression's value while its
    // temporaries are destroyed: `(saved = f(T()), T.~T(), saved)`.
    *binding = ConstexprRecordScalarTemporary(ctx, id->symbol);
  }
  if (*binding != NULL && (*binding)->is_address) {
    if (TypeIsReference(id->symbol->type)) {
      if ((*binding)->address_binding != NULL) {
        *binding = (*binding)->address_binding;
        return true;
      }
      *binding = NULL;
      return false;
    }
    return true;
  }
  return *binding != NULL;
}

static bool StoreConstexprBinding(ConstEvalContext* ctx,
                                  ConstexprBinding* binding, TypeRecord* type,
                                  ConstexprValue value) {
  if (binding == NULL || binding->external) {
    return false;
  }
  binding->state = value.state;
  if (value.is_address) {
    value = ConstexprResolveForwardedAddress(value);
    binding->is_address = true;
    binding->address_binding = value.address_binding;
    binding->address_slot = value.address_slot;
    binding->address_object = value.address_object;
    binding->address_index = value.address_index;
    binding->heap_block = value.heap_block;
    binding->heap_index = value.heap_index;
    binding->address_type = ConstexprAddressPointeeType(ctx, value);
    binding->address_storage_began = ConstexprAddressStorageBegan(ctx, value);
    binding->object = NULL;
    binding->is_floating = false;
    binding->ivalue = 0;
    binding->ihi = 0;
    binding->fvalue = 0;
    return true;
  }
  binding->is_address = false;
  binding->address_binding = NULL;
  binding->address_slot = NULL;
  binding->address_object = NULL;
  binding->address_index = 0;
  binding->heap_block = NULL;
  binding->heap_index = 0;
  binding->address_type = NULL;
  binding->address_storage_began = false;
  if (value.is_object) {
    binding->object = CloneConstexprObject(ctx, value.object);
    binding->is_floating = false;
    binding->ivalue = 0;
    binding->ihi = 0;
    binding->fvalue = 0;
    return binding->object != NULL;
  }
  if (type != NULL && TypeIsFloatingPoint(type)) {
    double fvalue;
    ConstexprValueAsFloating(value, &fvalue);
    binding->object = NULL;
    binding->is_floating = true;
    binding->fvalue = fvalue;
    binding->ivalue = (int64_t)fvalue;
    binding->ihi = 0;
  } else {
    int64_t ivalue;
    ConstexprValueAsInteger(value, &ivalue);
    binding->object = NULL;
    binding->is_floating = false;
    binding->ivalue = ivalue;
    binding->ihi = value.ihi;
    binding->fvalue = (double)ivalue;
  }
  return true;
}

static bool StoreConstexprSlot(ConstEvalContext* ctx, ConstexprValue* slot,
                               TypeRecord* type, ConstexprValue value) {
  if (slot == NULL || slot->external) {
    return false;
  }
  slot->state = value.state;
  if (value.is_address) {
    value = ConstexprResolveForwardedAddress(value);
    ConstexprCanonicalizeAddressValue(&value);
    slot->is_object = false;
    slot->is_address = true;
    slot->is_floating = false;
    slot->ivalue = 0;
    slot->fvalue = 0;
    slot->object = NULL;
    slot->address_binding = value.address_binding;
    slot->address_slot = value.address_slot;
    slot->address_object = value.address_object;
    slot->address_index = value.address_index;
    slot->heap_block = value.heap_block;
    slot->heap_index = value.heap_index;
    return true;
  }
  slot->is_address = false;
  slot->address_binding = NULL;
  slot->address_slot = NULL;
  slot->address_object = NULL;
  slot->address_index = 0;
  slot->heap_block = NULL;
  slot->heap_index = 0;
  if (value.is_object) {
    slot->is_object = true;
    slot->is_address = false;
    slot->is_floating = false;
    slot->ivalue = 0;
    slot->ihi = 0;
    slot->fvalue = 0;
    slot->object = CloneConstexprObject(ctx, value.object);
    return slot->object != NULL;
  }
  slot->is_object = false;
  slot->object = NULL;
  if (type != NULL && TypeIsFloatingPoint(type)) {
    double fvalue;
    ConstexprValueAsFloating(value, &fvalue);
    slot->is_floating = true;
    slot->fvalue = fvalue;
    slot->ivalue = (int64_t)fvalue;
    slot->ihi = 0;
  } else {
    int64_t ivalue;
    ConstexprValueAsInteger(value, &ivalue);
    slot->is_floating = false;
    slot->ivalue = ivalue;
    slot->ihi = value.ihi;
    slot->fvalue = (double)ivalue;
  }
  return true;
}

static bool StoreConstexprHeapAddress(ConstexprValue address, TypeRecord* type,
                                      ConstexprValue value) {
  if (!address.is_address || address.heap_block == NULL ||
      !address.heap_block->live || type == NULL ||
      (!TypeIsIntegral(type) && !TypeIsFloatingPoint(type))) {
    return false;
  }
  size_t size = (size_t)type->size;
  if (size == 0 || address.heap_index > address.heap_block->size ||
      size > address.heap_block->size - address.heap_index) {
    return false;
  }
  unsigned char* memory =
      address.heap_block->memory + address.heap_index;
  if (value.state != kValueStateValid) {
    if (value.state == kValueStateErroneous) {
      memset(memory, 0, size);
    }
    memset(address.heap_block->states + address.heap_index, value.state, size);
    return true;
  }
  if (TypeIsFloatingPoint(type)) {
    double fvalue = 0;
    if (!ConstexprValueAsFloating(value, &fvalue) ||
        size > sizeof(fvalue)) {
      return false;
    }
    memcpy(memory, &fvalue, size);
    memset(address.heap_block->states + address.heap_index, value.state, size);
    return true;
  }
  if (TypeIsInt128(type)) {
    unsigned __int128 wide = ConstexprPackU128(value.ivalue, value.ihi);
    if (size > sizeof(wide)) {
      return false;
    }
    memcpy(memory, &wide, size);
    memset(address.heap_block->states + address.heap_index, value.state, size);
    return true;
  }
  int64_t ivalue = 0;
  if (!ConstexprValueAsInteger(value, &ivalue) || size > sizeof(ivalue)) {
    return false;
  }
  memcpy(memory, &ivalue, size);
  memset(address.heap_block->states + address.heap_index, value.state, size);
  return true;
}

static void PopConstexprBindings(ConstEvalContext* ctx, size_t mark);

static bool EvaluateConstexprObjectDestructor(ConstEvalContext* ctx,
                                              TypeRecord* object_type,
                                              ConstexprObject* object);

static bool DestroyConstexprBindingsFromMark(ConstEvalContext* ctx,
                                             size_t mark) {
  while (ctx->bindings.length > mark) {
    ConstexprBinding* binding =
        ctx->bindings.value.p[ctx->bindings.length - 1];
    bool ok = true;
    if (binding->object != NULL && binding->symbol != NULL &&
        !binding->object->destroyed) {
      ConstexprException* unwinding = ctx->exception;
      bool suppress_pending =
          unwinding != NULL && !unwinding->handling;
      if (suppress_pending) {
        unwinding->handling = true;
        ctx->unwinding_exceptions++;
      }
      ok = EvaluateConstexprObjectDestructor(ctx, binding->symbol->type,
                                             binding->object);
      if (suppress_pending) {
        ctx->unwinding_exceptions--;
        unwinding->handling = false;
      }
    }
    free(binding);
    ctx->bindings.length--;
    if (!ok) {
      return false;
    }
  }
  return true;
}

static void PopConstexprBindings(ConstEvalContext* ctx, size_t mark) {
  while (ctx->bindings.length > mark) {
    ConstexprBinding* binding =
        ctx->bindings.value.p[ctx->bindings.length - 1];
    free(binding);
    ctx->bindings.length--;
  }
}

// A returned reference can still name a binding of the returning call's frame,
// such as the `this` of `return *this;` when `this` holds the receiver object
// itself.  The frame's bindings are freed when it pops, so the result keeps a
// copy the context owns.
static void ConstexprRetainReturnedBinding(ConstEvalContext* ctx, size_t mark,
                                           ConstexprValue* result) {
  if (result == NULL || !result->is_address ||
      result->address_binding == NULL) {
    return;
  }
  for (size_t i = mark; i < ctx->bindings.length; i++) {
    ConstexprBinding* binding = ctx->bindings.value.p[i];
    if (binding == result->address_binding) {
      ConstexprBinding* retained = malloc(sizeof(ConstexprBinding));
      *retained = *binding;
      if (retained->address_binding == binding) {
        retained->address_binding = retained;
      }
      VectorAppend(&ctx->retained_bindings, retained);
      result->address_binding = retained;
      return;
    }
  }
}

static bool EvaluateConstexprValue(ConstEvalContext* ctx, ASTNode* node,
                                   TypeRecord* type,
                                   ConstexprValue* result);
bool EvaluateConstexprCall(ConstEvalContext* ctx, ASTNode* node,
                                  ConstexprValue* result);
static bool EvaluateConstexprConstructorCall(ConstEvalContext* ctx,
                                             ASTNode* node);
static bool EvaluateConstexprDestructorCall(ConstEvalContext* ctx,
                                            ASTNode* node);
static bool EvaluateConstexprObjectExpressionInitializer(ConstEvalContext* ctx,
                                                         TypeRecord* type,
                                                         ASTNode* initializer,
                                                         ConstexprValue* result);
static bool EvaluateConstexprConstructorCallForObject(ConstEvalContext* ctx,
                                                      ASTNode* node,
                                                      ConstexprObject* object);
static bool BindConstexprConstructorObjectActuals(ConstEvalContext* ctx,
                                                  Symbol* function,
                                                  ConstexprObject* object,
                                                  Vector* actuals);
static Symbol* ConstexprCallSymbol(ASTNode* node);
static Symbol* ConstexprMemberCallSymbol(ASTNode* node, ASTNode** receiver);
ASTNode* ConstexprInitializerExpression(ASTNode* initializer);
static ASTNode* ConstexprAggregateInitializerExpression(ASTNode* initializer);
static ConstexprStatementResult EvaluateConstexprStatement(
    ConstEvalContext* ctx, ASTNode* stmt, TypeRecord* return_type,
    ConstexprValue* result);
bool EvaluateConstexprMutation(ConstEvalContext* ctx, ASTNode* node,
                                      TypeRecord* type,
                                      ConstexprValue* result);
static bool EvaluateConstexprInitializer(ConstEvalContext* ctx,
                                         TypeRecord* type,
                                         ASTNode* initializer,
                                         ConstexprValue* result);
static bool EvaluateConstexprConvertingConstruction(ConstEvalContext* ctx,
                                                    ASTNode* from,
                                                    TypeRecord* to,
                                                    bool allow_explicit,
                                                    ConstexprValue* result);
bool EvaluateConstexprObjectAccess(ConstEvalContext* ctx,
                                          ASTNode* node,
                                          ConstexprValue* result);
static bool EvaluateConstexprObjectLValue(ConstEvalContext* ctx,
                                          ASTNode* node,
                                          ConstexprValue** slot,
                                          bool allow_object);
static bool EvaluateConstexprObjectAddress(ConstEvalContext* ctx,
                                           ASTNode* node,
                                           ConstexprObject** object);
static bool EvaluateConstexprAddressValue(ConstEvalContext* ctx, ASTNode* node,
                                          ConstexprValue* result);
static bool ConstexprDereferenceAddress(ConstexprValue address,
                                        ConstexprValue* result);

static bool EvaluateConstexprMutationLValue(ConstEvalContext* ctx,
                                            ASTNode* node,
                                            ConstexprBinding** binding,
                                            ConstexprValue** slot,
                                            bool allow_object) {
  *binding = NULL;
  *slot = NULL;
  if (node != NULL && node->op == AST_OP(contents)) {
    // A dereference may contain a side effect in its pointer expression
    // (`*--p = value`). Resolve that expression exactly once; probing the
    // scalar-lvalue, object-lvalue, and fallback paths independently would
    // otherwise apply the mutation multiple times.
    ConstexprValue address = {0};
    if (!EvaluateConstexprAddressValue(
            ctx, ((UnaryASTNode*)node)->sub, &address)) {
      return false;
    }
    address = ConstexprResolveForwardedAddress(address);
    if (address.address_binding != NULL) {
      *binding = address.address_binding;
      return true;
    }
    if (address.address_object != NULL) {
      *slot =
          ConstexprObjectSlot(address.address_object, address.address_index);
    } else {
      *slot = address.address_slot;
    }
    return *slot != NULL && (allow_object || !(*slot)->is_object);
  }
  if (EvaluateConstexprLValue(ctx, node, binding) ||
      EvaluateConstexprObjectLValue(ctx, node, slot, allow_object)) {
    return true;
  }

  // Calls returning references remain calls on the assignment LHS. Resolve
  // their returned address just as the constexpr read path does, then map the
  // address back to the binding or object slot that owns the referred value.
  ConstexprValue address = {0};
  if (!EvaluateConstexprAddressValue(ctx, node, &address)) {
    return false;
  }
  address = ConstexprResolveForwardedAddress(address);
  if (address.address_binding != NULL) {
    *binding = address.address_binding;
    return true;
  }
  if (address.address_object != NULL) {
    *slot =
        ConstexprObjectSlot(address.address_object, address.address_index);
  } else {
    *slot = address.address_slot;
  }
  return *slot != NULL && (allow_object || !(*slot)->is_object);
}

static TypeRecord* ConstexprObjectSlotType(TypeRecord* type,
                                           size_t slot_index) {
  if (type == NULL) {
    return NULL;
  }
  if (TypeIsFixedArray(type)) {
    return type->next;
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    Struct* str = type->info.struct_info;
    size_t base_count = ConstexprNonVirtualBaseCount(str);
    if (!str->is_union && slot_index < base_count) {
      size_t seen = 0;
      for (size_t i = 0; i < str->bases.length; i++) {
        CXXBaseSpecifier* base = str->bases.value.p[i];
        if (base == NULL || base->is_virtual || base->type == NULL) {
          continue;
        }
        if (seen == slot_index) {
          return base->type;
        }
        seen++;
      }
    }
    size_t virtual_count = str->virtual_bases.length;
    if (!str->is_union && slot_index >= base_count &&
        slot_index < base_count + virtual_count) {
      CXXVirtualBaseInfo* virtual_base =
          str->virtual_bases.value.p[slot_index - base_count];
      return virtual_base != NULL ? virtual_base->type : NULL;
    }
    size_t member_index =
        str->is_union ? slot_index
                      : slot_index - base_count - virtual_count;
    if (member_index < str->members.length) {
      StructMember* member = str->members.value.p[member_index];
      return member != NULL && member->symbol != NULL ? member->symbol->type
                                                      : NULL;
    }
  }
  return NULL;
}

static void ConstexprCollectObjectPairs(ConstexprObject* source,
                                        ConstexprObject* clone,
                                        Vector* sources, Vector* clones) {
  if (source == NULL || clone == NULL || sources == NULL || clones == NULL) {
    return;
  }
  for (size_t i = 0; i < sources->length; i++) {
    if (sources->value.p[i] == source) {
      return;
    }
  }
  VectorAppend(sources, source);
  VectorAppend(clones, clone);
  size_t count = source->slots.length < clone->slots.length
                     ? source->slots.length
                     : clone->slots.length;
  for (size_t i = 0; i < count; i++) {
    ConstexprValue* from = source->slots.value.p[i];
    ConstexprValue* to = clone->slots.value.p[i];
    if (from != NULL && to != NULL && from->is_object && to->is_object) {
      ConstexprCollectObjectPairs(from->object, to->object, sources, clones);
    }
  }
}

static ConstexprObject* ConstexprMappedClone(Vector* sources, Vector* clones,
                                             ConstexprObject* object) {
  if (object == NULL || sources == NULL || clones == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < sources->length && i < clones->length; i++) {
    if (sources->value.p[i] == object) {
      return clones->value.p[i];
    }
  }
  return NULL;
}

// The clone's counterpart of |slot|, a slot of one of |sources|.
static ConstexprValue* ConstexprMappedCloneSlot(Vector* sources,
                                                Vector* clones,
                                                ConstexprValue* slot) {
  if (slot == NULL || sources == NULL || clones == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < sources->length && i < clones->length; i++) {
    ConstexprObject* source = sources->value.p[i];
    ConstexprObject* clone = clones->value.p[i];
    for (size_t j = 0; j < source->slots.length && j < clone->slots.length;
         j++) {
      if (source->slots.value.p[j] == slot) {
        return clone->slots.value.p[j];
      }
    }
  }
  return NULL;
}

// Points the addresses |object| holds into one of |sources| at the matching
// part of the corresponding clone.
static void ConstexprRelocateObjectAddresses(ConstexprObject* object,
                                             Vector* sources, Vector* clones) {
  if (object == NULL) {
    return;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL) {
      continue;
    }
    if (slot->is_address) {
      ConstexprObject* mapped =
          ConstexprMappedClone(sources, clones, slot->address_object);
      if (mapped != NULL) {
        slot->address_object = mapped;
      }
      ConstexprValue* mapped_slot =
          ConstexprMappedCloneSlot(sources, clones, slot->address_slot);
      if (mapped_slot != NULL) {
        slot->address_slot = mapped_slot;
      }
    }
    if (slot->is_object) {
      ConstexprRelocateObjectAddresses(slot->object, sources, clones);
    }
  }
}

// |copy| replaces |source| as the same object, so the addresses it holds into
// |source| (a small-buffer pointer, say) must designate |copy|.
static void ConstexprMoveObjectIdentity(ConstexprObject* source,
                                        ConstexprObject* copy) {
  Vector sources;
  Vector clones;
  VectorInit(&sources);
  VectorInit(&clones);
  ConstexprCollectObjectPairs(source, copy, &sources, &clones);
  ConstexprRelocateObjectAddresses(copy, &sources, &clones);
  VectorDestruct(&sources);
  VectorDestruct(&clones);
}

// One binding per function for the whole translation unit.  It is not owned by
// an evaluation context: PopConstexprBindings would otherwise free the address
// while a returned pointer still refers to it, and a later comparison must see
// a single address for each function.  Cleared in ConstexprReleaseDurableBindings
// between TUs so symbol/object pointers do not outlive the arena.
static Vector durable_function_bindings;
static bool durable_function_bindings_ready;

static ConstexprBinding* ConstexprDurableFunctionBinding(Symbol* symbol) {
  if (symbol == NULL) {
    return NULL;
  }
  if (!durable_function_bindings_ready) {
    VectorInit(&durable_function_bindings);
    durable_function_bindings_ready = true;
  }
  for (size_t i = 0; i < durable_function_bindings.length; i++) {
    ConstexprBinding* existing = durable_function_bindings.value.p[i];
    if (existing != NULL && existing->symbol == symbol) {
      return existing;
    }
  }
  ConstexprBinding* binding = calloc(1, sizeof(ConstexprBinding));
  if (binding == NULL) {
    return NULL;
  }
  binding->symbol = symbol;
  binding->state = kValueStateValid;
  binding->durable = true;
  VectorAppend(&durable_function_bindings, binding);
  return binding;
}

static bool ConstexprIsStaticConstantObject(Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL || symbol->flags.is_temp ||
      symbol->flags.is_argument ||
      (symbol->flags.is_local && !StorageIs(symbol->storage, STO(static))) ||
      StorageIs(symbol->storage, STO(thread)) || !symbol->flags.value_set ||
      !TypeIsConst(symbol->type)) {
    return false;
  }
  if (TypeIsFixedArray(symbol->type) || TypeIsStructOrUnion(symbol->type)) {
    return symbol->value.other != NULL;
  }
  return TypeIsScalar(symbol->type) && !TypeIsPointer(symbol->type);
}

// A namespace-scope constant object gets the same treatment: `&g` can escape
// the call frame that took it, and every `&g` must compare equal.
static ConstexprBinding* ConstexprDurableConstantBinding(Symbol* symbol) {
  ConstexprBinding* binding = ConstexprDurableFunctionBinding(symbol);
  if (binding == NULL) {
    return NULL;
  }
  if (TypeIsFixedArray(symbol->type) || TypeIsStructOrUnion(symbol->type)) {
    binding->object = symbol->value.other;
  } else {
    binding->is_floating = TypeIsFloatingPoint(symbol->type);
    binding->ivalue = symbol->value.ivalue;
    binding->fvalue = symbol->value.fvalue;
  }
  return binding;
}

// The data member slots of |object|, recursively: scalar slots are given
// |state| when |set| is true, otherwise checked for it.  Marking materializes
// class and array subobjects (owned by |owner|) so that their scalars are
// marked too.  Unions are skipped, as only their active member holds a value.
static bool ConstexprWalkDataMembers(ConstEvalContext* owner,
                                     ConstexprObject* object, ValueState state,
                                     bool set, size_t depth);

static bool ConstexprWalkDataSubobject(ConstEvalContext* owner,
                                       ConstexprValue* slot, TypeRecord* type,
                                       ValueState state, bool set,
                                       size_t depth) {
  if (slot == NULL || type == NULL || TypeIsReference(type)) {
    return true;
  }
  bool aggregate = TypeIsFixedArray(type) || TypeIsStructOrUnion(type);
  if (aggregate && !slot->is_object) {
    if (!set || (TypeIsStructOrUnion(type) &&
                 (type->info.struct_info == NULL ||
                  type->info.struct_info->is_union))) {
      return true;
    }
    slot->is_object = true;
    slot->is_address = false;
    slot->object =
        NewConstexprObject(owner, type, ConstexprObjectSlotCount(type));
  }
  if (slot->is_object) {
    return ConstexprWalkDataMembers(owner, slot->object, state, set, depth + 1);
  }
  if (set) {
    if (state == kValueStateValid) {
      // Zero-initialization.
      *slot = (ConstexprValue){.state = kValueStateValid};
    }
    slot->state = state;
    return true;
  }
  return slot->state != state;
}

static bool ConstexprWalkDataMembers(ConstEvalContext* owner,
                                     ConstexprObject* object, ValueState state,
                                     bool set, size_t depth) {
  if (object == NULL || object->type == NULL || depth > 64) {
    return true;
  }
  TypeRecord* type = object->type;
  if (TypeIsFixedArray(type)) {
    for (size_t i = 0; i < object->slots.length; i++) {
      if (!ConstexprWalkDataSubobject(owner, object->slots.value.p[i],
                                      type->next, state, set, depth)) {
        return false;
      }
    }
    return true;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      type->info.struct_info->is_union) {
    return true;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !base->is_virtual &&
        !ConstexprWalkDataSubobject(
            owner, ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i)),
            base->type, state, set, depth)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base != NULL &&
        !ConstexprWalkDataSubobject(
            owner,
            ConstexprObjectSlot(object, ConstexprVirtualBaseStorageIndex(str, i)),
            base->type, state, set, depth)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_bit_field ||
        member->symbol->type == NULL ||
        TypeIsFunction(member->symbol->type) ||
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    // Vptr stores are not evaluated; an object image supplies the vptr.
    if (!set && member == str->vptr_member) {
      continue;
    }
    if (!ConstexprWalkDataSubobject(
            owner,
            ConstexprObjectSlot(object, ConstexprMemberStorageIndex(str, member)),
            member->symbol->type, state, set, depth)) {
      return false;
    }
  }
  return true;
}

static void ConstexprMarkDataMembers(ConstEvalContext* ctx,
                                     ConstexprObject* object,
                                     ValueState state) {
  ConstexprWalkDataMembers(ConstexprSubobjectOwner(ctx, object), object, state,
                           /*set=*/true, 0);
}

// Whether no scalar subobject of |object| is indeterminate: a constexpr
// object must be fully initialized ([expr.const]/13).
static bool ConstexprObjectFullyInitialized(ConstexprObject* object) {
  return ConstexprWalkDataMembers(NULL, object, kValueStateIndeterminate,
                                  /*set=*/false, 0);
}

// Storage allocated for objects of type T (`new T`, `new T[n]`, or
// `static_cast<T*>(::operator new(n))`) is given an array of T in place of its
// bytes from |offset| on, as T may be a pointer or hold one.  With no |offset|,
// |address| (the start of the block) is redirected to element 0; otherwise
// the bytes ahead of the elements are addressed as before.  Character storage
// stays bytewise, and storage of any other size is left alone.
static bool ConstexprTypeHeapStorage(ConstEvalContext* ctx,
                                     ConstexprValue* address, size_t offset) {
  ConstexprHeapBlock* block = address->heap_block;
  TypeRecord* type = block->object_type;
  if (address->heap_index != 0 || block->object != NULL || type == NULL ||
      TypeIsVoid(type) || TypeIsFunction(type) || TypeIsReference(type) ||
      TypeIsCharFamily(type) || type->size <= 0 || block->size <= offset ||
      (block->size - offset) % (size_t)type->size != 0) {
    return true;
  }
  size_t count = (block->size - offset) / (size_t)type->size;
  if (count > INT_MAX) {
    return false;
  }
  TypeRecord* array_type =
      NewBasicArrayTypeRecord(kQualPlain, (int)count, false);
  TypeRecordChain(array_type, TypeRecordCopy(type));
  array_type = TypeRecordCalculateSize(array_type);
  ConstexprObject* array = NewConstexprObject(ctx, array_type, count);
  if (array == NULL || !ConstexprMaterializeClassElements(ctx, array)) {
    return false;
  }
  ConstexprMarkDataMembers(ctx, array, kValueStateIndeterminate);
  block->object = array;
  block->object_offset = offset;
  if (offset == 0) {
    *address = (ConstexprValue){
        .is_address = true,
        .address_object = array,
        .address_index = 0,
    };
  }
  return true;
}

// A pointer cast between the bytewise header of an array new-expression and
// its typed elements: a byte address at an element, cast to a pointer to the
// element type, designates the element; element 0, cast to a pointer to the
// header's type, is the byte address just past the header.
static void ConstexprRetypeHeapAddress(ConstEvalContext* ctx,
                                       ConstexprValue* address,
                                       TypeRecord* target_pointee) {
  if (!address->is_address || target_pointee == NULL) {
    return;
  }
  if (address->heap_block != NULL) {
    ConstexprHeapBlock* block = address->heap_block;
    ConstexprObject* array = block->object;
    TypeRecord* element = array != NULL && array->type != NULL
                              ? array->type->next : NULL;
    if (element == NULL || block->object_offset == 0 ||
        element->size <= 0 || address->heap_index < block->object_offset ||
        (address->heap_index - block->object_offset) % (size_t)element->size !=
            0 ||
        !TypeEqualIgnoringTopLevelQualifierMask(target_pointee, element,
                                                kQualConst | kQualVolatile)) {
      return;
    }
    *address = (ConstexprValue){
        .is_address = true,
        .address_object = array,
        .address_index = (address->heap_index - block->object_offset) /
                         (size_t)element->size,
    };
    return;
  }
  if (address->address_object == NULL || address->address_index != 0 ||
      address->address_slot != NULL || !TypeIsIntegral(target_pointee) ||
      target_pointee->size <= 0) {
    return;
  }
  ConstexprHeapBlock* block =
      ConstexprHeapBlockForObject(ctx, address->address_object);
  if (block == NULL || block->object_offset == 0 ||
      (size_t)target_pointee->size != block->object_offset) {
    return;
  }
  *address = (ConstexprValue){
      .is_address = true,
      .heap_block = block,
      .heap_index = block->object_offset,
  };
}

// A static object that is not a usable constant (`int g;`) still has a
// constant address.  `&g`, `&h[1]` and `&s.b` may be formed, compared and
// stored, but not read or written through.
static bool ConstexprIsExternalStaticObject(Symbol* symbol) {
  return symbol != NULL && symbol->type != NULL && !symbol->flags.is_temp &&
         !symbol->flags.is_argument && !symbol->flags.invented &&
         (!symbol->flags.is_local || StorageIs(symbol->storage, STO(static))) &&
         !StorageIs(symbol->storage, STO(thread)) &&
         !StorageIs(symbol->storage, STO(typedef)) &&
         !TypeIsFunction(symbol->type) && !TypeIsReference(symbol->type) &&
         !TypeIsVoid(symbol->type) &&
         (symbol->type->size > 0 || TypeIsFixedArray(symbol->type)) &&
         (TypeIsScalar(symbol->type) || TypeIsFixedArray(symbol->type) ||
          TypeIsStructOrUnion(symbol->type)) &&
         !ConstexprIsStaticConstantObject(symbol) &&
         !CompilerSymbolIsMetaPromotedStatic(symbol);
}

static ConstexprObject* ConstexprNewExternalObject(TypeRecord* type);

static void ConstexprInitExternalSlot(ConstexprValue* slot, TypeRecord* type) {
  if (slot == NULL) {
    return;
  }
  slot->external = true;
  slot->state = kValueStateIndeterminate;
  if (type != NULL &&
      (TypeIsFixedArray(type) || TypeIsStructOrUnion(type))) {
    slot->is_object = true;
    slot->object = ConstexprNewExternalObject(type);
  }
}

static ConstexprObject* ConstexprNewExternalObject(TypeRecord* type) {
  ConstexprObject* object =
      NewConstexprObject(NULL, type, ConstexprObjectSlotCount(type));
  if (TypeIsFixedArray(type)) {
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprInitExternalSlot(object->slots.value.p[i], type->next);
    }
    return object;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return object;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !base->is_virtual && base->type != NULL) {
      ConstexprInitExternalSlot(
          ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i)),
          base->type);
    }
  }
  for (size_t i = 0; i < str->virtual_bases.length; i++) {
    CXXVirtualBaseInfo* base = str->virtual_bases.value.p[i];
    if (base != NULL && base->type != NULL) {
      ConstexprInitExternalSlot(
          ConstexprObjectSlot(object, ConstexprVirtualBaseStorageIndex(str, i)),
          base->type);
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function ||
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(object, ConstexprMemberStorageIndex(str, member));
    if (slot != NULL && !slot->external) {
      ConstexprInitExternalSlot(slot,
                                str->is_union ? NULL : member->symbol->type);
    }
  }
  return object;
}

// Kept apart from the constant bindings: a symbol whose address is taken
// during its own initialization becomes a constant afterwards, and addresses
// formed before then must still name this storage.
static Vector durable_external_bindings;
static bool durable_external_bindings_ready;

static void ConstexprFreeDurableBinding(ConstexprBinding* binding) {
  if (binding == NULL) {
    return;
  }
  if (binding->external && binding->object != NULL) {
    ConstexprObject* object = binding->object;
    for (size_t j = 0; j < object->slots.length; j++) {
      free(object->slots.value.p[j]);
    }
    VectorDestruct(&object->slots);
    free(object);
  }
  free(binding);
}

void ConstexprReleaseDurableBindings(void) {
  if (durable_function_bindings_ready) {
    for (size_t i = 0; i < durable_function_bindings.length; i++) {
      ConstexprFreeDurableBinding(durable_function_bindings.value.p[i]);
    }
    VectorDestruct(&durable_function_bindings);
    durable_function_bindings_ready = false;
  }
  if (durable_external_bindings_ready) {
    for (size_t i = 0; i < durable_external_bindings.length; i++) {
      ConstexprFreeDurableBinding(durable_external_bindings.value.p[i]);
    }
    VectorDestruct(&durable_external_bindings);
    durable_external_bindings_ready = false;
  }
}

static ConstexprBinding* ConstexprDurableExternalBinding(Symbol* symbol) {
  if (!ConstexprIsExternalStaticObject(symbol)) {
    return NULL;
  }
  if (!durable_external_bindings_ready) {
    VectorInit(&durable_external_bindings);
    durable_external_bindings_ready = true;
  }
  for (size_t i = 0; i < durable_external_bindings.length; i++) {
    ConstexprBinding* existing = durable_external_bindings.value.p[i];
    if (existing->symbol == symbol) {
      return existing;
    }
  }
  ConstexprBinding* binding = calloc(1, sizeof(ConstexprBinding));
  if (binding == NULL) {
    return NULL;
  }
  binding->symbol = symbol;
  binding->state = kValueStateIndeterminate;
  binding->durable = true;
  binding->external = true;
  if (TypeIsFixedArray(symbol->type) || TypeIsStructOrUnion(symbol->type)) {
    binding->object = ConstexprNewExternalObject(symbol->type);
  }
  VectorAppend(&durable_external_bindings, binding);
  return binding;
}

// The object an `h`, `s.m` or `a[i].m` designates when its root is a static
// object that is not a constant.
static ConstexprObject* ConstexprExternalObjectAt(ConstEvalContext* ctx,
                                                  ASTNode* node) {
  if (node == NULL) {
    return NULL;
  }
  if (node->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
    if (FindConstexprBinding(ctx, symbol) != NULL) {
      return NULL;
    }
    ConstexprBinding* binding = ConstexprDurableExternalBinding(symbol);
    return binding != NULL ? binding->object : NULL;
  }
  ConstexprValue* slot = NULL;
  if (node->op == AST_OP(dot) && ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* access = (BinaryASTNode*)node;
    if (access->right == NULL || access->right->op != AST_OP(structmember)) {
      return NULL;
    }
    StructMember* member = ((StructMemberASTNode*)access->right)->member;
    ConstexprObject* object = ConstexprExternalObjectAt(ctx, access->left);
    if (object == NULL || member == NULL) {
      return NULL;
    }
    if (ConstexprObjectHasVirtualBases(object) ||
        !ConstexprObjectHasDirectMemberNamed(object, member)) {
      ConstexprObject* owner = ConstexprObjectForMember(object, member);
      if (owner != NULL) {
        object = owner;
      }
    }
    slot = ConstexprObjectSlot(object, ConstexprMemberSlotIndex(object, member));
  } else if (node->op == AST_OP(subscript) &&
             ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* subscript = (BinaryASTNode*)node;
    int64_t index;
    ConstexprObject* object = ConstexprExternalObjectAt(ctx, subscript->left);
    if (object == NULL || !TypeIsFixedArray(object->type) ||
        !EvaluateIntegerExpressionInContext(ctx, subscript->right, &index) ||
        index < 0) {
      return NULL;
    }
    slot = ConstexprObjectSlot(object, (size_t)index);
  }
  return slot != NULL && slot->external && slot->is_object ? slot->object
                                                           : NULL;
}

// Byte offset of an address inside `object` (laid out as `type`), searching
// subobjects.
static bool ConstexprAddressOffsetIn(ConstexprObject* object,
                                     const ConstexprValue* address,
                                     size_t* offset) {
  if (object == NULL || object->type == NULL) {
    return false;
  }
  TypeRecord* type = object->type;
  if (address->address_object == object) {
    size_t unit = TypeIsFixedArray(type) && type->next != NULL
                      ? (size_t)type->next->size
                      : (size_t)type->size;
    *offset = address->address_index * unit;
    return true;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL) {
      continue;
    }
    size_t slot_offset = 0;
    bool placed = false;
    if (TypeIsFixedArray(type) && type->next != NULL) {
      slot_offset = i * (size_t)type->next->size;
      placed = true;
    } else if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
      Struct* str = type->info.struct_info;
      for (size_t b = 0; b < str->bases.length && !placed; b++) {
        CXXBaseSpecifier* base = str->bases.value.p[b];
        if (base != NULL && !base->is_virtual &&
            ConstexprBaseStorageIndex(str, b) == i) {
          slot_offset = (size_t)base->byte_offset;
          placed = true;
        }
      }
      for (size_t b = 0; b < str->virtual_bases.length && !placed; b++) {
        CXXVirtualBaseInfo* base = str->virtual_bases.value.p[b];
        if (base != NULL && ConstexprVirtualBaseStorageIndex(str, b) == i) {
          slot_offset = (size_t)base->byte_offset;
          placed = true;
        }
      }
      for (size_t m = 0; m < str->members.length && !placed; m++) {
        StructMember* member = str->members.value.p[m];
        if (member == NULL || member->symbol == NULL || member->is_static ||
            member->is_member_function || member->is_bit_field ||
            StorageIs(member->symbol->storage, STO(typedef)) ||
            member->byte_offset < 0 ||
            ConstexprMemberSlotIndex(object, member) != i) {
          continue;
        }
        if (str->is_union && object->active_union_member != NULL &&
            object->active_union_member != member) {
          continue;
        }
        slot_offset = (size_t)member->byte_offset;
        placed = true;
      }
    }
    if (!placed) {
      continue;
    }
    if (address->address_slot == slot) {
      *offset = slot_offset;
      return true;
    }
    size_t inner = 0;
    if (slot->is_object && slot->object != NULL &&
        ConstexprAddressOffsetIn(slot->object, address, &inner)) {
      *offset = slot_offset + inner;
      return true;
    }
  }
  return false;
}

static bool ConstexprAddressInBinding(ConstexprBinding* binding,
                                      const ConstexprValue* address,
                                      bool search_subobjects, size_t* offset) {
  if (binding == NULL || binding->symbol == NULL ||
      binding->symbol->type == NULL ||
      TypeIsFunction(binding->symbol->type)) {
    return false;
  }
  if (address->address_binding == binding) {
    *offset = address->address_index * (size_t)binding->symbol->type->size;
    return address->address_object == NULL && address->address_slot == NULL;
  }
  if (binding->object == NULL) {
    return false;
  }
  if (!search_subobjects) {
    return address->address_object == binding->object &&
           ConstexprAddressOffsetIn(binding->object, address, offset);
  }
  return ConstexprAddressOffsetIn(binding->object, address, offset);
}

static ConstexprBinding* ConstexprDurableAddressRootIn(
    Vector* bindings, const ConstexprValue* address, bool search_subobjects,
    size_t* offset) {
  for (size_t i = 0; i < bindings->length; i++) {
    ConstexprBinding* binding = bindings->value.p[i];
    if (ConstexprAddressInBinding(binding, address, search_subobjects,
                                  offset)) {
      return binding;
    }
  }
  return NULL;
}

// The static object a canonical address points into, and the byte offset.
static ConstexprBinding* ConstexprDurableAddressRoot(
    const ConstexprValue* address, size_t* offset) {
  if (address == NULL || !address->is_address ||
      address->heap_block != NULL) {
    return NULL;
  }
  for (int pass = 0; pass < 2; pass++) {
    ConstexprBinding* root = NULL;
    if (durable_external_bindings_ready) {
      root = ConstexprDurableAddressRootIn(&durable_external_bindings, address,
                                           pass == 1, offset);
    }
    if (root == NULL && durable_function_bindings_ready) {
      root = ConstexprDurableAddressRootIn(&durable_function_bindings, address,
                                           pass == 1, offset);
    }
    if (root != NULL) {
      return root;
    }
  }
  return NULL;
}

// The canonical address `offset` bytes into `root`, the inverse of
// ConstexprAddressOffsetIn: an array element is its array and index, a class
// member or base its slot.
static bool ConstexprAddressAtOffset(ConstexprObject* root, size_t offset,
                                     TypeRecord* pointee,
                                     ConstexprValue* result) {
  ConstexprObject* object = root;
  for (size_t depth = 0; object != NULL && object->type != NULL && depth < 64;
       depth++) {
    TypeRecord* type = object->type;
    if (TypeIsFixedArray(type)) {
      size_t element_size = type->next != NULL ? (size_t)type->next->size : 0;
      if (element_size == 0) {
        return false;
      }
      size_t index = offset / element_size;
      size_t rest = offset % element_size;
      ConstexprValue* slot = ConstexprObjectSlot(object, index);
      if (rest == 0 &&
          (slot == NULL || !slot->is_object || pointee == NULL ||
           TypeEqualIgnoringTopLevelQualifierMask(
               pointee, type->next, kQualConst | kQualVolatile))) {
        if (index > object->slots.length) {
          return false;
        }
        *result = (ConstexprValue){.is_address = true,
                                   .address_object = object,
                                   .address_index = index};
        return true;
      }
      if (slot == NULL || !slot->is_object) {
        return false;
      }
      object = slot->object;
      offset = rest;
      continue;
    }
    if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
      return false;
    }
    if (offset == 0 && pointee != NULL &&
        TypeEqualIgnoringTopLevelQualifierMask(pointee, type,
                                               kQualConst | kQualVolatile)) {
      *result = (ConstexprValue){.is_address = true, .address_object = object};
      return true;
    }
    ConstexprValue* slot = ConstexprSlotForOffset(type, object, offset);
    if (slot == NULL) {
      return false;
    }
    size_t slot_offset = 0;
    ConstexprValue probe = {.is_address = true, .address_slot = slot};
    if (!ConstexprAddressOffsetIn(object, &probe, &slot_offset) ||
        slot_offset > offset) {
      return false;
    }
    size_t rest = offset - slot_offset;
    if (rest == 0 &&
        (!slot->is_object || slot->object == NULL || pointee == NULL ||
         TypeEqualIgnoringTopLevelQualifierMask(pointee, slot->object->type,
                                                kQualConst | kQualVolatile))) {
      *result = (ConstexprValue){.is_address = true, .address_slot = slot};
      return true;
    }
    if (!slot->is_object) {
      return false;
    }
    object = slot->object;
    offset = rest;
  }
  return false;
}

// The static object and byte offset |value| addresses: inside |root|, the
// value of `equivalence_symbol` under comparison, or inside a durable static.
static void ConstexprStaticAddressIdentity(const ConstexprValue* value,
                                           ConstexprObject* root,
                                           Symbol** symbol, size_t* offset) {
  if (value == NULL || !value->is_address) {
    return;
  }
  ConstexprValue address = ConstexprResolveForwardedAddress(*value);
  ConstexprCanonicalizeAddressValue(&address);
  if (address.heap_block != NULL) {
    return;
  }
  if (root != NULL && equivalence_symbol != NULL &&
      ConstexprAddressOffsetIn(root, &address, offset)) {
    *symbol = equivalence_symbol;
    return;
  }
  ConstexprBinding* durable = ConstexprDurableAddressRoot(&address, offset);
  if (durable != NULL) {
    *symbol = durable->symbol;
  }
}

bool ConstexprSymbolIsExternalStatic(Symbol* symbol) {
  return ConstexprIsExternalStaticObject(symbol);
}

// The static object |value| points into and the byte offset, for the p-code
// evaluator, which addresses static objects as memory.
bool ConstexprStaticAddressTarget(const ConstexprValue* value, Symbol** symbol,
                                  size_t* offset) {
  if (value == NULL || !value->is_address) {
    return false;
  }
  ConstexprValue address = *value;
  ConstexprCanonicalizeAddressValue(&address);
  ConstexprBinding* root = ConstexprDurableAddressRoot(&address, offset);
  if (root == NULL) {
    return false;
  }
  *symbol = root->symbol;
  return true;
}

bool ConstexprAddressIsFunction(const ConstexprValue* value) {
  return value != NULL && value->is_address &&
         value->address_binding != NULL && value->address_index == 0 &&
         value->address_binding->symbol != NULL &&
         value->address_binding->symbol->type != NULL &&
         TypeIsFunction(value->address_binding->symbol->type);
}

// The inverse: the address |offset| bytes into static object |symbol|.
bool ConstexprStaticAddressAt(Symbol* symbol, size_t offset,
                              TypeRecord* pointee, ConstexprValue* result) {
  ConstexprBinding* binding =
      ConstexprIsExternalStaticObject(symbol)
          ? ConstexprDurableExternalBinding(symbol)
      : ConstexprIsStaticConstantObject(symbol)
          ? ConstexprDurableConstantBinding(symbol)
          : NULL;
  if (binding == NULL) {
    return false;
  }
  if (binding->object != NULL) {
    return ConstexprAddressAtOffset(binding->object, offset, pointee, result);
  }
  if (offset != 0) {
    return false;
  }
  *result = (ConstexprValue){.is_address = true, .address_binding = binding};
  return true;
}

static void ConstexprPersistAddressObjects(ConstexprObject* object,
                                           Vector* sources, Vector* clones) {
  if (object == NULL) {
    return;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL) {
      continue;
    }
    if (slot->is_address) {
      Symbol* function_symbol = NULL;
      if (slot->address_binding != NULL &&
          slot->address_binding->symbol != NULL &&
          slot->address_binding->symbol->type != NULL &&
          TypeIsFunction(slot->address_binding->symbol->type) &&
          slot->address_index == 0 && slot->address_object == NULL &&
          slot->address_slot == NULL && slot->heap_block == NULL) {
        function_symbol = slot->address_binding->symbol;
      }
      ConstexprCanonicalizeAddressValue(slot);
      size_t durable_offset = 0;
      if (function_symbol == NULL &&
          ConstexprDurableAddressRoot(slot, &durable_offset) != NULL) {
        // Storage of a static object outlives every evaluation context.
        continue;
      }
      // `this` stored in a member addresses the object under evaluation.
      // Canonicalization names that object; keep the pointer on the clone
      // that outlives the evaluation context.
      ConstexprObject* mapped =
          ConstexprMappedClone(sources, clones, slot->address_object);
      if (mapped != NULL) {
        slot->address_object = mapped;
      } else if (slot->address_object != NULL &&
                 slot->address_object->type != NULL &&
                 TypeIsFixedArray(slot->address_object->type)) {
        slot->address_object =
            CloneConstexprObject(NULL, slot->address_object);
      }
      if (function_symbol != NULL && slot->address_object == NULL &&
          slot->heap_block == NULL && slot->address_index == 0) {
        if (slot->address_binding == NULL ||
            slot->address_binding->symbol != function_symbol) {
          slot->address_binding =
              ConstexprDurableFunctionBinding(function_symbol);
        }
      } else if (slot->address_binding == NULL ||
                 !slot->address_binding->durable ||
                 slot->address_object != NULL || slot->heap_block != NULL) {
        slot->address_binding = NULL;
      }
      // `p(&v)`: a member's address keeps naming that member of the clone.
      slot->address_slot =
          slot->address_object == NULL && slot->heap_block == NULL
              ? ConstexprMappedCloneSlot(sources, clones, slot->address_slot)
              : NULL;
      if (slot->address_slot != NULL) {
        slot->address_binding = NULL;
      }
    }
    if (slot->is_object && slot->object != NULL) {
      ConstexprPersistAddressObjects(slot->object, sources, clones);
    }
  }
}

void ConstexprPersistObjectAddresses(ConstexprObject* object) {
  // The object itself persists, so addresses inside it stay as they are.
  Vector sources;
  Vector clones;
  VectorInit(&sources);
  VectorInit(&clones);
  ConstexprCollectObjectPairs(object, object, &sources, &clones);
  ConstexprPersistAddressObjects(object, &sources, &clones);
  VectorDestruct(&sources);
  VectorDestruct(&clones);
}

bool ConstexprAddressInsideObject(ConstexprObject* root, size_t offset,
                                  TypeRecord* pointee,
                                  ConstexprValue* result) {
  return ConstexprAddressAtOffset(root, offset, pointee, result);
}

static bool ConstexprEvaluateObjectConstantForSymbolAST(Symbol* symbol,
                                                        ASTNode* initializer) {
  if (symbol == NULL || symbol->type == NULL || initializer == NULL ||
      (!TypeIsFixedArray(symbol->type) && !TypeIsStructOrUnion(symbol->type))) {
    return false;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  ConstexprValue object_value = {0};
  ASTNode* expr = ConstexprInitializerExpression(initializer);
  bool ok = false;
  if (expr != NULL && expr->op == AST_OP(call) &&
      TypeIsStructOrUnion(symbol->type)) {
    ok = EvaluateConstexprCall(&ctx, expr, &object_value) &&
         object_value.is_object && object_value.object != NULL;
    if (!ok) {
      object_value.is_object = true;
      object_value.object = NewConstexprObject(
          &ctx, symbol->type, ConstexprObjectSlotCount(symbol->type));
      if (TypeIsStructOrUnion(symbol->type) &&
          StructHasVirtualBases(symbol->type->info.struct_info) &&
          !ConstexprMaterializeBaseSubobjectSlots(&ctx,
                                                  object_value.object)) {
        ConstEvalContextDestruct(&ctx);
        return false;
      }
      size_t mark = ctx.bindings.length;
      PushConstexprBinding(&ctx, symbol, object_value);
      ok = EvaluateConstexprConstructorCall(&ctx, expr);
      PopConstexprBindings(&ctx, mark);
    }
  } else {
    ok = EvaluateConstexprInitializer(&ctx, symbol->type, initializer,
                                      &object_value);
  }

  if (ok && object_value.object != NULL &&
      (ConstexprHasLiveExceptionHandles(&ctx) ||
       ConstexprObjectHasInvalidAddress(&ctx, object_value.object))) {
    ok = false;
  }
  if (ok && object_value.object != NULL) {
    ConstexprObject* stored =
        CloneConstexprObject(NULL, object_value.object);
    if (stored != NULL) {
      Vector address_sources;
      Vector address_clones;
      VectorInit(&address_sources);
      VectorInit(&address_clones);
      ConstexprCollectObjectPairs(object_value.object, stored,
                                  &address_sources, &address_clones);
      ConstexprPersistAddressObjects(stored, &address_sources,
                                     &address_clones);
      VectorDestruct(&address_sources);
      VectorDestruct(&address_clones);
    }
    symbol->value.other = stored;
    symbol->flags.value_set = stored != NULL;
    ok = symbol->flags.value_set;
  }
  ConstEvalContextDestruct(&ctx);
  return ok;
}

static bool ConstexprEvaluateObjectConstantForSymbolImpl(Symbol* symbol,
                                                         ASTNode* initializer);

bool ConstexprEvaluateObjectConstantForSymbol(Symbol* symbol,
                                              ASTNode* initializer) {
  bool ok = ConstexprEvaluateObjectConstantForSymbolImpl(symbol, initializer);
  if (ok && (symbol->flags.is_constexpr || symbol->flags.is_constinit) &&
      symbol->flags.value_set &&
      (TypeIsStructOrUnion(symbol->type) || TypeIsFixedArray(symbol->type)) &&
      !ConstexprObjectFullyInitialized(
          (ConstexprObject*)symbol->value.other)) {
    // Static storage is zeroed, but that does not make the member a constant.
    symbol->flags.value_set = false;
    symbol->value.other = NULL;
    return false;
  }
  return ok;
}

bool ConstexprIsConstantInitializedReference(Symbol* symbol) {
  return symbol != NULL && symbol->type != NULL &&
         TypeIsReference(symbol->type) && symbol->type->next != NULL &&
         SymbolExtraOf(symbol)->constexpr_initializer != NULL &&
         !symbol->is_constexpr_representable && !symbol->flags.is_argument &&
         !StorageIs(symbol->storage, STO(thread));
}

// [expr.const]: a reference is constant-initialized when it binds to an object
// with static storage duration, whether or not that object is itself constant.
// The value is not recorded (reads must observe the object), only the
// initializer the evaluators resolve the reference through.
bool ConstexprEvaluateReferenceConstantForSymbol(Symbol* symbol,
                                                 ASTNode* initializer) {
  if (symbol == NULL || initializer == NULL || symbol->type == NULL ||
      !TypeIsReference(symbol->type) || symbol->type->next == NULL) {
    return false;
  }
  ASTNode* expression = ConstexprInitializerExpression(initializer);
  if (expression == NULL || ExpressionIsTemplateDependent(expression)) {
    return false;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  ConstexprValue address = {0};
  Symbol* target = NULL;
  size_t offset = 0;
  bool ok = EvaluateConstexprReferenceInitializer(&ctx, expression,
                                                  symbol->type->next,
                                                  &address) &&
            (ConstexprAddressIsFunction(&address) ||
             ConstexprStaticAddressTarget(&address, &target, &offset));
  ConstEvalContextDestruct(&ctx);
  if (!ok) {
    return false;
  }
  // Only the bound expression: a local's `init` node also holds the reference
  // itself, which would make its initializer refer back to it.
  ASTNodeDelete(SymbolExtraOf(symbol)->constexpr_initializer);
  SymbolMutableExtra(symbol)->constexpr_initializer =
      ASTNodeClone(expression, IdentityCloneNode, NULL, NULL);
  return SymbolExtraOf(symbol)->constexpr_initializer != NULL;
}

static bool ConstexprEvaluateObjectConstantForSymbolImpl(Symbol* symbol,
                                                         ASTNode* initializer) {
  if (symbol == NULL || initializer == NULL) {
    return false;
  }
  ConstexprEvalMode mode = compiler->constexpr_eval_mode;
  ConstexprPCodeCapability capability =
      TypeIsConstevalOnly(symbol->type)
          ? kConstexprPCodeASTOnly
          : ConstexprPCodeCapabilityForExpression(initializer);
  bool pcode_attempted =
      mode != kConstexprEvalAST && capability != kConstexprPCodeASTOnly &&
      (mode != kConstexprEvalAuto ||
       capability != kConstexprPCodeEligible ||
       ConstexprPCodeAutoShouldAttempt(initializer));
  ConstEvalContext pcode_context;
  ConstEvalContextInit(&pcode_context);
  bool pcode_ok =
      pcode_attempted &&
      ConstexprPCodeEvaluateObjectConstantForSymbol(
          &pcode_context, symbol, initializer);
  if (mode == kConstexprEvalPCode &&
      capability != kConstexprPCodeASTOnly) {
    if (!pcode_ok) {
      ReportConstexprPCodeFailure(&pcode_context, initializer, false);
    }
    ConstEvalContextDestruct(&pcode_context);
    return pcode_ok;
  }
  if (mode == kConstexprEvalAuto && pcode_ok) {
    ConstEvalContextDestruct(&pcode_context);
    return true;
  }
  if (mode == kConstexprEvalAuto && pcode_attempted && !pcode_ok &&
      TypeIsStructOrUnion(symbol->type) &&
      symbol->type->info.struct_info != NULL &&
      symbol->type->info.struct_info->tag_name != NULL &&
      symbol->type->info.struct_info->tag_name->value != NULL &&
      strcmp(symbol->type->info.struct_info->tag_name->value,
             "exception_ptr") == 0) {
    ConstEvalContextDestruct(&pcode_context);
    return false;
  }
  ConstexprObject* pcode_object =
      pcode_ok ? (ConstexprObject*)symbol->value.other : NULL;
  if (pcode_ok) {
    symbol->flags.value_set = false;
    symbol->value.other = NULL;
  }
  if (mode == kConstexprEvalAudit ||
      capability == kConstexprPCodeASTOnly) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
  }
  bool ast_ok =
      ConstexprEvaluateObjectConstantForSymbolAST(symbol, initializer);
  compiler->constexpr_eval_mode = mode;
  ConstexprObject* ast_object =
      ast_ok ? (ConstexprObject*)symbol->value.other : NULL;
  bool values_match = false;
  if (pcode_ok && ast_ok) {
    equivalence_left_root = pcode_object;
    equivalence_right_root = ast_object;
    equivalence_symbol = symbol;
    values_match =
        ConstexprObjectsTemplateArgumentEquivalent(pcode_object, ast_object);
    equivalence_left_root = NULL;
    equivalence_right_root = NULL;
    equivalence_symbol = NULL;
  }
  if (mode == kConstexprEvalAudit && pcode_attempted && pcode_ok &&
      (!ast_ok || !values_match)) {
    SemanticError(
        initializer,
        pcode_ok
            ? "constexpr evaluator object mismatch"
            : "constexpr evaluator mismatch: pcode failed: %s",
        ConstexprPCodeFailureReason(&pcode_context));
    ast_ok = false;
  }
  if (pcode_object != NULL) {
    ConstexprPCodeDeleteObject(pcode_object);
  }
  ConstEvalContextDestruct(&pcode_context);
  return ast_ok;
}

static ASTNode* ConstexprValueInitializer(ConstexprValue* value,
                                          TypeRecord* type,
                                          SourceLocation location,
                                          bool preserve_external_addresses,
                                          Symbol* self_symbol,
                                          ConstexprObject* self_root);
static const char* ConstexprValueRawCString(ConstexprValue* value);

static bool EvaluateConstexprStatementExpression(ConstEvalContext* ctx,
                                                 ASTNode* node,
                                                 TypeRecord* type,
                                                 ConstexprValue* result) {
  if (ctx == NULL || node == NULL || node->op != AST_OP(stmt_expr) ||
      result == NULL) {
    return false;
  }
  ASTNode* body_node = ((UnaryASTNode*)node)->sub;
  if (body_node == NULL || body_node->op != AST_OP(compound)) {
    return false;
  }
  CompoundStatementASTNode* body = (CompoundStatementASTNode*)body_node;
  if (body->statements == NULL || body->statements->length == 0) {
    return TypeIsVoid(type);
  }
  size_t mark = ctx->bindings.length;
  bool ok = true;
  for (size_t i = 0; i + 1 < body->statements->length; ++i) {
    ConstexprValue ignored = {0};
    if (EvaluateConstexprStatement(ctx, body->statements->value.p[i],
                                   type, &ignored) != kConstexprStmtNormal) {
      ok = false;
      break;
    }
  }
  ASTNode* last =
      body->statements->value.p[body->statements->length - 1];
  if (ok && last != NULL && last->op == AST_OP(expr)) {
    ASTNode* expression = ((ExpressionStatementASTNode*)last)->expr;
    ok = expression != NULL &&
         EvaluateConstexprValue(ctx, expression, type, result);
  } else if (ok) {
    ok = false;
  }
  PopConstexprBindings(ctx, mark);
  return ok;
}

// `&root + offset`, with `offset` already a byte count.
static ASTNode* ConstexprStaticAddressExpression(Symbol* root, size_t offset,
                                                 TypeRecord* type,
                                                 SourceLocation location) {
  ASTNode* address = NewUnaryASTNode(AST_OP(address), NULL, location,
                                     NewIdentifierASTNode(root, location));
  address = AnalyzeExpression(address);
  if (offset == 0) {
    // `&array` points to the whole array; the stored pointer may point to its
    // first element.
    TypeRecordQualifierOverlay unqualified;
    if (address->type != NULL &&
        !TypeEqual(address->type,
                   TypeRecordOverlayQualifiers(&unqualified, type,
                                               GetQualifiers(address->type)))) {
      address = AnalyzeExpression(
          NewCastASTNode(TypeRecordCopy(type), location, address));
    }
    return address;
  }
  TypeRecord* long_type = NewTypeRecordWithSize(kTypeLong, kQualPlain);
  ASTNode* count = NewIntConstantASTNode((int64_t)offset, long_type, location);
  ASTNode* sum = NewBinaryASTNode(AST_OP(plus), TypeRecordCopy(type), location,
                                  address, count);
  sum->flags |= kASTAnalyzed;
  return sum;
}

// The evaluator does not store vptrs (it dispatches on an object's type), so
// an image fills each __vptr in from the class layout: a base subobject's vptr
// is set by the complete object's constructor.  The base loop names the next
// object's complete object and offset in it; any other object is complete.
static Struct* constexpr_image_base_complete = NULL;
static int constexpr_image_base_offset = 0;
// Set when part of an image cannot be expressed, which makes it unusable.
static bool constexpr_image_unrepresentable = false;

// Brackets building one image; nested builds keep the enclosing state.
static bool ConstexprImageBegin(void) {
  bool saved = constexpr_image_unrepresentable;
  constexpr_image_unrepresentable = false;
  return saved;
}

static ASTNode* ConstexprImageEnd(ASTNode* image, bool saved) {
  if (constexpr_image_unrepresentable) {
    ASTNodeDelete(image);
    image = NULL;
  }
  constexpr_image_unrepresentable = saved;
  return image;
}

static ASTNode* ConstexprVPtrInitializer(Struct* complete, int vptr_offset,
                                         SourceLocation location) {
  Symbol* vtable = SyntaxCXXVTableForVPtrOffset(complete, vptr_offset);
  if (vtable == NULL) {
    return NULL;
  }
  // The address point follows the offset-to-top and type_info entries.
  ASTNode* address = NewBinaryASTNode(
      AST_OP(plus), NULL, location, NewIdentifierASTNode(vtable, location),
      NewIntConstantASTNode(2, NewTypeRecordWithSize(kTypeInt, kQualPlain),
                            location));
  return NewExpressionInitializerASTNode(AnalyzeExpression(address), location);
}

static ASTNode* ConstexprObjectInitializer(ConstexprObject* object,
                                           SourceLocation location,
                                           bool preserve_external_addresses,
                                           Symbol* self_symbol,
                                           ConstexprObject* self_root) {
  Struct* complete = constexpr_image_base_complete;
  int subobject_offset = constexpr_image_base_offset;
  constexpr_image_base_complete = NULL;
  constexpr_image_base_offset = 0;
  if (object == NULL || object->type == NULL) {
    return NULL;
  }
  Vector* initializers = NewVector();
  bool has_inactive_subobjects = false;
  if (TypeIsFixedArray(object->type)) {
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* slot = object->slots.value.p[i];
      if (slot == NULL || slot->lifetime_ended) {
        has_inactive_subobjects = true;
        continue;
      }
      ASTNode* init = ConstexprValueInitializer(
          slot, object->type->next, location,
          preserve_external_addresses, self_symbol, self_root);
      if (init != NULL) {
        Vector* designators = NewVector();
        VectorAppend(designators,
                     NewArrayDesignator(object->type, (int)i));
        VectorAppend(initializers, NewDesignatedInitializerASTNode(
                                       designators, init, location));
      }
    }
  } else if (TypeIsStructOrUnion(object->type) &&
             object->type->info.struct_info != NULL) {
    Struct* str = object->type->info.struct_info;
    if (complete == NULL) {
      complete = str;
      subobject_offset = 0;
    }
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      if (base == NULL || base->is_virtual || base->type == NULL) {
        continue;
      }
      ConstexprValue* slot = ConstexprObjectSlot(
          object, ConstexprBaseStorageIndex(str, i));
      ASTNode* init = NULL;
      if (slot != NULL && slot->is_object && slot->object != NULL) {
        constexpr_image_base_complete = complete;
        constexpr_image_base_offset = subobject_offset + base->byte_offset;
        init = ConstexprValueInitializer(slot, base->type, location,
                                         preserve_external_addresses,
                                         self_symbol, self_root);
        constexpr_image_base_complete = NULL;
        constexpr_image_base_offset = 0;
      } else {
        if (TypeIsStructOrUnion(base->type) &&
            base->type->info.struct_info != NULL &&
            FindStructMemberByName(base->type->info.struct_info, "__vptr") !=
                NULL) {
          constexpr_image_unrepresentable = true;
        }
        init = NewBracedInitializerASTNode(NewVector(), base->type, location);
      }
      if (init != NULL) {
        VectorAppend(initializers, init);
      }
    }
    for (size_t i = 0; i < str->members.length; i++) {
      StructMember* member = str->members.value.p[i];
      if (member != NULL && member->symbol != NULL &&
          member->symbol->flags.invented && !member->is_member_function &&
          (StringStartsWith(&member->symbol->name, "__vptr") ||
           StringStartsWith(&member->symbol->name, "__vbptr"))) {
        ASTNode* vptr =
            member == str->vptr_member
                ? ConstexprVPtrInitializer(
                      complete, subobject_offset + member->byte_offset,
                      location)
                : NULL;
        if (vptr == NULL) {
          constexpr_image_unrepresentable = true;
        } else {
          VectorAppend(initializers, vptr);
        }
        continue;
      }
      if (member == NULL || member->symbol == NULL || member->is_static ||
          member->is_member_function ||
          StorageIs(member->symbol->storage, STO(typedef)) ||
          ConstexprMemberSlotIndex(object, member) >= object->slots.length ||
          (str->is_union && !ConstexprUnionMemberActive(object, member))) {
        continue;
      }
      ASTNode* init = ConstexprValueInitializer(
          object->slots.value.p[ConstexprMemberSlotIndex(object, member)],
          member->symbol->type, location, preserve_external_addresses,
          self_symbol, self_root);
      if (init != NULL) {
        if (str->is_union) {
          Vector* designators = NewVector();
          VectorAppend(designators, NewStructMemberDesignator(member));
          init = NewDesignatedInitializerASTNode(designators, init, location);
        }
        VectorAppend(initializers, init);
      }
      if (str->is_union) {
        break;
      }
    }
  }
  ASTNode* result =
      NewBracedInitializerASTNode(initializers, object->type, location);
  if (object->type != NULL && TypeIsStructOrUnion(object->type) &&
      object->type->info.struct_info != NULL &&
      !object->type->info.struct_info->is_aggregate) {
    result->flags |= kASTConstexprLifetimeInitializer;
  }
  if (object->type != NULL && TypeIsStructOrUnion(object->type) &&
      object->type->info.struct_info != NULL &&
      !object->type->info.struct_info->is_aggregate) {
    result->flags |= kASTConstexprLifetimeInitializer;
  }
  if (has_inactive_subobjects) {
    result->flags |= kASTConstexprLifetimeInitializer;
  }
  return result;
}

static ASTNode* ConstexprValueInitializer(ConstexprValue* value,
                                          TypeRecord* type,
                                          SourceLocation location,
                                          bool preserve_external_addresses,
                                          Symbol* self_symbol,
                                          ConstexprObject* self_root) {
  if (value == NULL || type == NULL) {
    return NULL;
  }
  if (value->lifetime_ended) {
    return NULL;
  }
  if (value->is_object) {
    return ConstexprObjectInitializer(value->object, location,
                                      preserve_external_addresses, self_symbol,
                                      self_root);
  }
  // An aggregate subobject the evaluator never wrote keeps its zeroed scalar
  // slot; it was value-initialized.  Emitting `{}` for a type whose
  // value-initialization runs code would apply what the evaluator did not.
  if ((TypeIsFixedArray(type) || TypeIsStructOrUnion(type)) &&
      !ConstexprValueInitializationRunsCode(type)) {
    return NewBracedInitializerASTNode(NewVector(), type, location);
  }
  ConstexprValue resolved = ConstexprResolveForwardedAddress(*value);
  ConstexprCanonicalizeAddressValue(&resolved);
  value = &resolved;
  if (self_symbol != NULL && self_root != NULL && TypeIsPointer(type) &&
      value->is_address && value->heap_block == NULL &&
      value->address_index == 0 && value->address_object == self_root) {
    // A constexpr constructor stored `this` in a member.  The persisted
    // address is the object being initialized, so emit that object's address.
    ASTNode* object = NewIdentifierASTNode(self_symbol, location);
    ASTNode* addr = NewUnaryASTNode(AST_OP(address), NULL, location, object);
    ASTNodeSetType(addr, TypeRecordCopy(type));
    return NewExpressionInitializerASTNode(addr, location);
  }
  if ((TypeIsPointer(type) || TypeIsReference(type)) && value->is_address &&
      value->heap_block == NULL) {
    size_t offset = 0;
    Symbol* root = NULL;
    if (self_symbol != NULL && self_root != NULL &&
        ConstexprAddressOffsetIn(self_root, value, &offset)) {
      root = self_symbol;
    } else {
      ConstexprBinding* durable = ConstexprDurableAddressRoot(value, &offset);
      root = durable != NULL ? durable->symbol : NULL;
    }
    if (root != NULL && TypeIsReference(type)) {
      // A reference member is initialized by the object it designates.
      TypeRecord* pointer =
          NewPointerTo(kQualPlain, TypeRecordCopy(type->next));
      TypeRecordCalculateSize(pointer);
      ASTNode* address =
          ConstexprStaticAddressExpression(root, offset, pointer, location);
      TypeRecordDecRef(pointer);
      ASTNode* object = NewUnaryASTNode(
          AST_OP(contents), TypeRecordCopy(type->next), location, address);
      object->flags |= kASTAnalyzed | kASTNeedAddress;
      return NewExpressionInitializerASTNode(object, location);
    }
    if (root != NULL) {
      return NewExpressionInitializerASTNode(
          ConstexprStaticAddressExpression(root, offset, type, location),
          location);
    }
  }
  ASTNode* expr = NULL;
  if (TypeIsPointer(type) && value->is_address &&
      value->address_object != NULL &&
      value->address_object->type != NULL &&
      TypeIsFixedArray(value->address_object->type) &&
      TypeIsCharFamily(value->address_object->type->next)) {
    String* contents = NewString("");
    for (size_t i = value->address_index;
         i < value->address_object->slots.length; i++) {
      ConstexprValue* character = value->address_object->slots.value.p[i];
      if (character == NULL || character->ivalue == 0) {
        break;
      }
      StringAppendChar(contents, (char)character->ivalue);
    }
    expr = NewStringConstantASTNode(
        contents, TypeRecordCopy(value->address_object->type), location);
  } else if (TypeIsPointer(type) && type->next != NULL &&
             TypeIsCharFamily(type->next)) {
    // P-code constexpr evaluation stores string-literal addresses as host
    // integers.  Reconstruct a guest string literal so runtime materialization
    // does not emit that interpreter pointer.
    const char* text = ConstexprValueRawCString(value);
    if (text != NULL) {
      size_t length = strlen(text);
      String* contents = NewStringWithLength(text, length);
      TypeRecord* array = NewBasicArrayTypeRecord(
          kQualPlain, (int)length + 1, false);
      TypeRecordChain(array, TypeRecordCopy(type->next));
      TypeRecordCalculateSize(array);
      expr = NewStringConstantASTNode(contents, array, location);
    }
  }
  if (expr != NULL) {
    return NewExpressionInitializerASTNode(expr, location);
  }
  bool function_address =
      (TypeIsPointer(type) || TypeIsReference(type)) &&
      value->is_address && value->address_binding != NULL &&
      value->address_index == 0 &&
      value->address_binding->symbol != NULL &&
      value->address_binding->symbol->type != NULL &&
      TypeIsFunction(value->address_binding->symbol->type);
  if ((preserve_external_addresses || function_address) &&
             (TypeIsPointer(type) || TypeIsReference(type)) &&
             value->is_address && value->address_binding != NULL &&
             value->address_binding->symbol != NULL &&
             value->address_index == 0) {
    Symbol* symbol = value->address_binding->symbol;
    ASTNode* object =
        NewIdentifierASTNode(symbol, location);
    if (TypeIsReference(type)) {
      // A reference is initialized by the function or object it designates.
      object->flags |= kASTAnalyzed | kASTNeedAddress;
      return NewExpressionInitializerASTNode(object, location);
    }
    expr = NewUnaryASTNode(AST_OP(address), NULL, location, object);
    ASTNodeSetType(expr, TypeRecordCopy(type));
  } else if (TypeIsReflection(type)) {
    expr = NewReflectionConstantASTNode(
        (ReflectionValue*)(intptr_t)value->ivalue, location);
  } else if (TypeIsFloatingPoint(type)) {
    expr = NewRealConstantASTNode(value->fvalue, TypeRecordCopy(type),
                                  location);
  } else {
    expr = TypeIsInt128(type)
               ? NewInt128ConstantASTNode(value->ivalue, value->ihi,
                                          TypeRecordCopy(type), location)
               : NewIntConstantASTNode(value->ivalue, TypeRecordCopy(type),
                                       location);
  }
  return NewExpressionInitializerASTNode(expr, location);
}

ASTNode* ConstexprObjectInitializerForSymbol(Symbol* symbol,
                                             SourceLocation location) {
  if (symbol == NULL || symbol->type == NULL || !symbol->flags.value_set ||
      (!TypeIsFixedArray(symbol->type) && !TypeIsStructOrUnion(symbol->type)) ||
      symbol->value.other == NULL) {
    return NULL;
  }
  bool saved = ConstexprImageBegin();
  return ConstexprImageEnd(
      ConstexprObjectInitializer((ConstexprObject*)symbol->value.other,
                                 location,
                                 /*preserve_external_addresses=*/false, symbol,
                                 (ConstexprObject*)symbol->value.other),
      saved);
}

static bool EvaluateConstexprInlineCall(ConstEvalContext* ctx,
                                        InlineCallASTNode* call,
                                        TypeRecord* type,
                                        ConstexprValue* result) {
  if (call == NULL || call->inlined == NULL ||
      call->inlined->op != AST_OP(compound)) {
    return false;
  }
  size_t mark = ctx->bindings.length;
  CompoundStatementASTNode* body =
      (CompoundStatementASTNode*)call->inlined;
  bool ok = true;
  for (size_t i = 0; i < body->statements->length; i++) {
    ConstexprStatementResult statement = EvaluateConstexprStatement(
        ctx, body->statements->value.p[i], type, result);
    if (statement != kConstexprStmtNormal) {
      ok = false;
      break;
    }
  }
  if (ok) {
    if (call->ret_value != NULL) {
      ok = EvaluateConstexprValue(ctx, call->ret_value,
                                  call->ret_value->type, result);
    } else {
      ok = type != NULL && TypeIsVoid(type);
    }
  }
  PopConstexprBindings(ctx, mark);
  return ok;
}

/* `&a[5]` of `int a[4]` designates no object.  Only the outermost subscript
 * may be the one-past-the-end index. */
static bool ConstexprAddressSubscriptsInBounds(ASTNode* lvalue) {
  bool one_past_end = true;
  while (lvalue != NULL) {
    if (lvalue->op == AST_OP(cast)) {
      lvalue = ((CastASTNode*)lvalue)->expr;
      continue;
    }
    if ((lvalue->op != AST_OP(subscript) && lvalue->op != AST_OP(dot)) ||
        ASTNodeGetShape(lvalue) != kASTShapeBinary) {
      return true;
    }
    BinaryASTNode* access = (BinaryASTNode*)lvalue;
    int64_t index = 0;
    if (lvalue->op == AST_OP(subscript) && access->left != NULL &&
        TypeIsFixedArray(access->left->type) &&
        EvaluateIntegerExpression(access->right, &index)) {
      int64_t length = access->left->type->info.array.size.fixed;
      if (index < 0 || index > length || (index == length && !one_past_end)) {
        return false;
      }
    }
    one_past_end = false;
    lvalue = access->left;
  }
  return true;
}

ASTNode* ConstexprFoldPointerExpression(ASTNode* expr) {
  if (expr == NULL || expr->type == NULL || !TypeIsPointer(expr->type)) {
    return NULL;
  }
  if (expr->op == AST_OP(address) &&
      !ConstexprAddressSubscriptsInBounds(((UnaryASTNode*)expr)->sub)) {
    return NULL;
  }
  if (expr->op == AST_OP(string) || expr->op == AST_OP(string_wide) ||
      expr->op == AST_OP(address)) {
    return ASTNodeClone(expr, IdentityCloneNode, NULL, NULL);
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  ConstexprValue value = {0};
  bool ok = EvaluateConstexprValue(&ctx, expr, expr->type, &value);
  ASTNode* folded = NULL;
  if (ok) {
    ASTNode* materialized = ConstexprValueInitializer(
        &value, expr->type, expr->location,
        /*preserve_external_addresses=*/true, NULL, NULL);
    ASTNode* inner = ConstexprInitializerExpression(materialized);
    if (inner != NULL) {
      folded = ASTNodeClone(inner, IdentityCloneNode, NULL, NULL);
    }
    ASTNodeDelete(materialized);
  }
  ConstEvalContextDestruct(&ctx);
  return folded;
}

static unsigned __int128 ConstexprPackU128(int64_t lo, int64_t hi) {
  return ((unsigned __int128)(uint64_t)hi << 64) | (uint64_t)lo;
}

static void ConstexprUnpackU128(unsigned __int128 value, ConstexprValue* result) {
  *result = (ConstexprValue){
      .ivalue = (int64_t)(uint64_t)value,
      .ihi = (int64_t)(uint64_t)(value >> 64),
  };
}

static bool EvaluateInt128Expression(ConstEvalContext* ctx, ASTNode* node,
                                     unsigned __int128* result) {
  if (node == NULL || result == NULL) {
    return false;
  }
  if (node->op == AST_OP(number) || node->op == AST_OP(charconst) ||
      node->op == AST_OP(charwide)) {
    ConstantASTNode* constant = (ConstantASTNode*)node;
    *result = ConstexprPackU128(constant->value.ivalue, constant->ihi);
    return true;
  }
  if (node->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
    ConstexprBinding* binding = FindConstexprBinding(ctx, symbol);
    if (binding != NULL) {
      if (binding->object != NULL) {
        return false;
      }
      *result = ConstexprPackU128(binding->ivalue, binding->ihi);
      return true;
    }
    // EvaluateScalarConstantForSymbol keeps a constant __int128 variable's
    // full value as a folded initializer; the symbol value is the low word.
    if (symbol != NULL && symbol->flags.value_set && symbol->type != NULL &&
        TypeIsInt128(symbol->type) &&
        SymbolExtraOf(symbol)->constexpr_initializer != NULL &&
        SymbolExtraOf(symbol)->constexpr_initializer->op == AST_OP(number)) {
      ConstantASTNode* constant =
          (ConstantASTNode*)SymbolExtraOf(symbol)->constexpr_initializer;
      *result = ConstexprPackU128(constant->value.ivalue, constant->ihi);
      return true;
    }
    return false;
  }
  if (node->op == AST_OP(cast) && ((CastASTNode*)node)->kind == kCastBit) {
    return false;
  }
  if (node->op == AST_OP(cast) ||
      (node->op >= AST_OP(i2s) && node->op <= AST_OP(b2ld))) {
    ASTNode* sub = node->op == AST_OP(cast) ? ((CastASTNode*)node)->expr
                                            : ((UnaryASTNode*)node)->sub;
    if (sub != NULL && sub->type != NULL && TypeIsInt128(sub->type)) {
      return EvaluateInt128Expression(ctx, sub, result);
    }
    int64_t value = 0;
    if (!EvaluateIntegerExpressionInContext(ctx, sub, &value)) {
      return false;
    }
    int64_t hi = 0;
    if (sub->type != NULL && !TypeIsUnsigned(sub->type) && value < 0) {
      hi = (int64_t)-1;
    }
    *result = ConstexprPackU128(value, hi);
    return true;
  }
  if (node->op == AST_OP(uminus) || node->op == AST_OP(onescomp) ||
      node->op == AST_OP(uplus)) {
    unsigned __int128 value = 0;
    if (!EvaluateInt128Expression(ctx, ((UnaryASTNode*)node)->sub, &value)) {
      return false;
    }
    if (node->op == AST_OP(uminus)) {
      value = (unsigned __int128)(-( __int128)value);
    } else if (node->op == AST_OP(onescomp)) {
      value = ~value;
    }
    *result = value;
    return true;
  }
  switch (node->op) {
    case AST_OP(plus):
    case AST_OP(minus):
    case AST_OP(mult):
    case AST_OP(div):
    case AST_OP(mod):
    case AST_OP(and):
    case AST_OP(bitor):
    case AST_OP(exor):
    case AST_OP(lshift):
    case AST_OP(rshiftl):
    case AST_OP(rshifta): {
      BinaryASTNode* binary = (BinaryASTNode*)node;
      unsigned __int128 left = 0;
      unsigned __int128 right = 0;
      if (!EvaluateInt128Expression(ctx, binary->left, &left) ||
          !EvaluateInt128Expression(ctx, binary->right, &right)) {
        return false;
      }
      bool is_unsigned =
          node->type != NULL && TypeIsUnsigned(node->type);
      switch (node->op) {
        case AST_OP(plus):
          *result = left + right;
          break;
        case AST_OP(minus):
          *result = left - right;
          break;
        case AST_OP(mult):
          *result = left * right;
          break;
        case AST_OP(div):
          if (right == 0) {
            return false;
          }
          *result = is_unsigned ? left / right
                                : (unsigned __int128)((__int128)left /
                                                      (__int128)right);
          break;
        case AST_OP(mod):
          if (right == 0) {
            return false;
          }
          *result = is_unsigned ? left % right
                                : (unsigned __int128)((__int128)left %
                                                      (__int128)right);
          break;
        case AST_OP(and):
          *result = left & right;
          break;
        case AST_OP(bitor):
          *result = left | right;
          break;
        case AST_OP(exor):
          *result = left ^ right;
          break;
        case AST_OP(lshift):
          *result = left << (uint64_t)right;
          break;
        case AST_OP(rshiftl):
          *result = left >> (uint64_t)right;
          break;
        case AST_OP(rshifta):
          *result = (unsigned __int128)((__int128)left >> (uint64_t)right);
          break;
        default:
          return false;
      }
      return true;
    }
    default:
      break;
  }
  if (node->op == AST_OP(call) || node->op == AST_OP(inline_call)) {
    ConstexprValue value = {0};
    if (!EvaluateConstexprCall(ctx, node, &value)) {
      return false;
    }
    *result = ConstexprPackU128(value.ivalue, value.ihi);
    return true;
  }
  int64_t value = 0;
  if (!EvaluateIntegerExpressionInContext(ctx, node, &value)) {
    return false;
  }
  int64_t hi = 0;
  if (node->type != NULL && !TypeIsUnsigned(node->type) && value < 0) {
    hi = (int64_t)-1;
  }
  *result = ConstexprPackU128(value, hi);
  return true;
}

bool ConstexprCompareInt128Operands(ConstEvalContext* ctx, ASTNode* node,
                                    int64_t* result) {
  BinaryASTNode* binary = (BinaryASTNode*)node;
  if (binary->left == NULL || binary->right == NULL ||
      binary->left->type == NULL || binary->right->type == NULL ||
      (!TypeIsInt128(binary->left->type) &&
       !TypeIsInt128(binary->right->type))) {
    return false;
  }
  unsigned __int128 left = 0;
  unsigned __int128 right = 0;
  if (!EvaluateInt128Expression(ctx, binary->left, &left) ||
      !EvaluateInt128Expression(ctx, binary->right, &right)) {
    return false;
  }
  bool is_unsigned = TypeIsUnsigned(binary->left->type) ||
                     TypeIsUnsigned(binary->right->type);
  int cmp = left == right ? 0
            : is_unsigned ? (left < right ? -1 : 1)
                          : ((__int128)left < (__int128)right ? -1 : 1);
  switch (node->op) {
    case AST_OP(equal):
      *result = cmp == 0;
      return true;
    case AST_OP(noteq):
      *result = cmp != 0;
      return true;
    case AST_OP(less):
      *result = cmp < 0;
      return true;
    case AST_OP(lesseq):
      *result = cmp <= 0;
      return true;
    case AST_OP(greater):
      *result = cmp > 0;
      return true;
    case AST_OP(greatereq):
      *result = cmp >= 0;
      return true;
    default:
      return false;
  }
}

bool EvaluateInt128Constant(ASTNode* node, int64_t* lo, int64_t* hi) {
  if (node == NULL || lo == NULL || hi == NULL) {
    return false;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  unsigned __int128 wide = 0;
  bool ok = EvaluateInt128Expression(&ctx, node, &wide);
  ConstEvalContextDestruct(&ctx);
  if (!ok) {
    return false;
  }
  *lo = (int64_t)(uint64_t)wide;
  *hi = (int64_t)(uint64_t)(wide >> 64);
  return true;
}

// A data member pointer stored in a constexpr object, read through an object
// access such as `bindings[i].reg`, folds to the value in that slot.  The slot
// holds the same encoding as `MemberPointerValue`: the offset in `ivalue` and
// the adjustment in `ihi`.  Data member pointers have no function symbol.
bool ConstexprMemberDataPointerObjectRead(ASTNode* node, MemberPointerValue* out) {
  if (node == NULL || out == NULL) {
    return false;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  ConstexprValue slot = {0};
  bool ok = EvaluateConstexprObjectAccess(&ctx, node, &slot) &&
            slot.state == kValueStateValid && !slot.is_object &&
            !slot.is_address;
  ConstEvalContextDestruct(&ctx);
  if (!ok) {
    return false;
  }
  *out = (MemberPointerValue){
      .ptr = slot.ivalue,
      .adj = slot.ihi,
  };
  return true;
}

static bool EvaluateConstexprMemberPointer(ASTNode* node, TypeRecord* type,
                                           ConstexprValue* result) {
  MemberPointerValue value;
  ASTNode* expr = node;
  while (expr != NULL &&
         (expr->op == AST_OP(cast) || expr->op == AST_OP(expr_init))) {
    expr = expr->op == AST_OP(cast) ? ((CastASTNode*)expr)->expr
                                    : ((ExpressionInitializerASTNode*)expr)->expr;
  }
  // A member-pointer-typed number is an encoded member pointer, not a null
  // pointer constant: `&S::a` at offset 0 is the number 0 of that type.
  bool is_null = expr != NULL && expr->op == AST_OP(number) &&
                 ((ConstantASTNode*)expr)->value.ivalue == 0 &&
                 !(expr->type != NULL && TypeIsMemberPointer(expr->type));
  bool got = is_null ? MemberPointerEncodeNull(type, &value)
                     : MemberPointerTryEvaluateConstant(node, type, &value);
  if (!got) {
    return false;
  }
  *result = (ConstexprValue){
      .state = kValueStateValid,
      .ivalue = value.ptr,
      .ihi = value.adj,
  };
  return true;
}

static bool EvaluateConstexprValue(ConstEvalContext* ctx, ASTNode* node,
                                   TypeRecord* type,
                                   ConstexprValue* result) {
  // Many callers declare the result uninitialized; a path that fills in only
  // some fields must not leave stale address components behind.
  if (result != NULL) {
    *result = (ConstexprValue){.state = kValueStateValid};
  }
  if (node != NULL && type != NULL && TypeIsMemberPointer(type)) {
    return EvaluateConstexprMemberPointer(node, type, result);
  }
  if (node != NULL && node->op == AST_OP(identifier) && type != NULL &&
      TypeIsUninitializedFriendly(type)) {
    ASTNode* parent = node->parent;
    bool propagating_context =
        parent != NULL && TypeIsUninitializedFriendly(type) &&
        (parent->op == AST_OP(init) || parent->op == AST_OP(expr_init) ||
         parent->op == AST_OP(designated_init) ||
         parent->op == AST_OP(assign) || parent->op == AST_OP(cast) ||
         parent->op == AST_OP(comma) || parent->op == AST_OP(question));
    ConstexprBinding* binding = FindConstexprBinding(
        ctx, ((IdentifierASTNode*)node)->symbol);
    if (propagating_context && binding != NULL &&
        binding->object == NULL && !binding->is_address &&
        binding->state != kValueStateValid) {
      *result = (ConstexprValue){
          .state = binding->state,
          .ivalue = binding->ivalue,
          .fvalue = binding->fvalue,
      };
      return true;
    }
  }
  if (node != NULL && node->op == AST_OP(stmt_expr)) {
    return EvaluateConstexprStatementExpression(ctx, node, type, result);
  }
  if (node != NULL && node->op == AST_OP(inline_call)) {
    return EvaluateConstexprInlineCall(
        ctx, (InlineCallASTNode*)node, type, result);
  }
  // A class-typed conditional (`ticks < 0 ? Make(a) : Make(b)`) is a prvalue
  // of the selected arm.  Evaluating the whole operator as an integer, or as
  // an aggregate initializer, drops that arm.
  if (node != NULL && node->op == AST_OP(question) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* question = (BinaryASTNode*)node;
    if (question->right != NULL && question->right->op == AST_OP(colon) &&
        ASTNodeGetShape(question->right) == kASTShapeBinary) {
      bool condition = false;
      if (!EvaluateConstexprCondition(ctx, question->left, &condition)) {
        return false;
      }
      BinaryASTNode* colon = (BinaryASTNode*)question->right;
      return EvaluateConstexprValue(ctx, condition ? colon->left : colon->right,
                                    type, result);
    }
  }
  if (node != NULL) {
    switch (node->op) {
      case AST_OP(assign):
      case AST_OP(pluseq):
      case AST_OP(minuseq):
      case AST_OP(multeq):
      case AST_OP(diveq):
      case AST_OP(percenteq):
      case AST_OP(andeq):
      case AST_OP(oreq):
      case AST_OP(exoreq):
      case AST_OP(lshifteq):
      case AST_OP(rshifteq):
      case AST_OP(rshifteql):
      case AST_OP(rshifteqa):
      case AST_OP(preinc):
      case AST_OP(predec):
      case AST_OP(postinc):
      case AST_OP(postdec):
      case AST_OP(comma):
        return EvaluateConstexprMutation(ctx, node, type, result);
      default:
        break;
    }
  }
  if (node != NULL && node->op == AST_OP(cast) &&
      ((CastASTNode*)node)->kind == kCastBit) {
    return ConstexprEvaluateBitCast(ctx, node, result);
  }
  if (type != NULL && TypeIsReference(type) && node != NULL &&
      node->op == AST_OP(contents)) {
    // Binding a reference to `*p` preserves the pointee's address. The regular
    // contents path below dereferences that address to obtain a value, which is
    // correct for scalar reads but loses the lvalue identity required here.
    return EvaluateConstexprAddressValue(
        ctx, ((UnaryASTNode*)node)->sub, result);
  }
  if (type != NULL && TypeIsReference(type) && type->next != NULL &&
      TypeIsPointer(type->next)) {
    return ConstexprBindPointerReference(ctx, node, type->next, result);
  }
  if (type != NULL && (TypeIsPointer(type) || TypeIsReference(type))) {
    return EvaluateConstexprAddressValue(ctx, node, result);
  }
  if (node != NULL && node->op == AST_OP(contents)) {
    return EvaluateConstexprAddressValue(ctx, node, result);
  }
  if (type != NULL && TypeIsReflection(type)) {
    ReflectionValue* reflection =
        ConstexprEvaluateReflectionExpression(ctx, node);
    if (reflection == NULL) {
      return false;
    }
    memset(result, 0, sizeof(*result));
    result->ivalue = (int64_t)(intptr_t)reflection;
    return true;
  }
  if (type != NULL && (TypeIsFixedArray(type) || TypeIsStructOrUnion(type))) {
    if (node != NULL && node->type != NULL && TypeIsStructOrUnion(type) &&
        TypeIsStructOrUnion(node->type) && !TypeEqual(node->type, type)) {
      TypeRecord* plain_type = ConstexprPlainObjectType(type);
      bool converted = EvaluateConstexprConvertingConstruction(
          ctx, node, plain_type, /*allow_explicit=*/false, result);
      ConstexprReleasePlainObjectType(type, plain_type);
      if (converted) {
        return true;
      }
    }
    return EvaluateConstexprInitializer(ctx, type, node, result);
  }
  if (type != NULL && TypeIsInt128(type)) {
    unsigned __int128 wide = 0;
    if (!EvaluateInt128Expression(ctx, node, &wide)) {
      return false;
    }
    ConstexprUnpackU128(wide, result);
    return true;
  }
  if (type != NULL && TypeIsFloatingPoint(type)) {
    double value;
    bool ok = node != NULL && node->type != NULL &&
                      TypeUsesLongDoubleRepresentation(node->type)
                  ? EvaluateLongDoubleAsDoubleInContext(ctx, node, &value)
                  : EvaluateFloatingPointExpressionInContext(ctx, node, &value);
    if (!ok) {
      return false;
    }
    *result = (ConstexprValue){
        .is_floating = true, .fvalue = value, .ivalue = (int64_t)value};
    return true;
  }
  int64_t value;
  if (!EvaluateIntegerExpressionInContext(ctx, node, &value)) {
    return false;
  }
  *result = (ConstexprValue){.ivalue = value, .fvalue = (double)value};
  return true;
}

static bool ConstexprHasPendingException(ConstEvalContext* ctx) {
  return ctx != NULL && ctx->exception != NULL && !ctx->exception->handling;
}

bool ConstexprEvaluateThrowExpression(ConstEvalContext* ctx, ASTNode* node) {
  if (ctx == NULL || node == NULL || node->op != AST_OP(throw) ||
      !CompilerCXXAtLeast(kLanguageStandardCXX26)) {
    return false;
  }
  ThrowASTNode* throw_node = (ThrowASTNode*)node;
  if (throw_node->expr == NULL) {
    if (ctx->exception == NULL || !ctx->exception->handling) {
      return false;
    }
    ctx->exception->handling = false;
    return true;
  }
  if (ConstexprHasPendingException(ctx)) {
    return false;
  }
  ConstexprValue value = {0};
  if (!EvaluateConstexprValue(ctx, throw_node->expr, throw_node->expr->type,
                              &value)) {
    return false;
  }
  // A prvalue operand initializes the exception object directly; the
  // exception, not the full-expression, now owns that temporary.
  if (value.is_object &&
      throw_node->expr->value_category == kValueCategoryPrvalue) {
    ConstexprForgetTemporaryObject(ctx, value.object);
  } else if (value.is_object) {
    TypeRecord* object_type =
        ConstexprExceptionObjectType(throw_node->expr->type);
    ConstexprObject* copied = NULL;
    bool move = throw_node->expr->value_category == kValueCategoryXvalue;
    if (!ConstexprCopyConstructObject(ctx, object_type, value.object, &copied,
                                      move)) {
      return false;
    }
    value.object = copied;
  }
  ConstexprException* exception = malloc(sizeof(ConstexprException));
  exception->type = throw_node->expr->type;
  exception->value = value;
  exception->throw_node = node;
  exception->throw_location = node->location;
  exception->handling = false;
  exception->reported = false;
  exception->active = true;
  exception->destroyed = false;
  exception->references = 0;
  exception->handlers = 0;
  exception->token = NULL;
  exception->previous = ctx->exception;
  VectorAppend(&ctx->exception_handles, exception);
  ctx->exception = exception;
  return true;
}

static void ReportUncaughtConstexprException(ConstEvalContext* ctx) {
  if (!ConstexprHasPendingException(ctx) || ctx->call_depth != 0 ||
      ctx->exception->reported) {
    return;
  }
  if (compiler->speculative_constant_fold_depth > 0 &&
      compiler->constant_evaluation_required_depth == 0) {
    return;
  }
  if (ctx->exception->throw_node != NULL &&
      (ctx->exception->throw_node->flags &
       kASTConstexprExceptionDiagnosed) != 0) {
    ctx->exception->reported = true;
    return;
  }
  TypeRecord* type = ConstexprExceptionObjectType(ctx->exception->type);
  String type_name;
  StringInit(&type_name, "");
  if (type != NULL) {
    TypeRecordToString(type, &type_name);
  } else {
    StringAppend(&type_name, "<unknown>");
  }
  SemanticError(ctx->exception->throw_node,
                "constant evaluation ended with an uncaught exception of type "
                "%s",
                type_name.value);
  if (ctx->exception->throw_node != NULL) {
    ctx->exception->throw_node->flags |= kASTConstexprExceptionDiagnosed;
  }
  StringDestruct(&type_name);
  ctx->exception->reported = true;
}

ReflectionValue* ConstexprEvaluateReflectionExpression(ConstEvalContext* ctx,
                                                       ASTNode* node) {
  ASTNode* expression = ConstexprInitializerExpression(node);
  expression = AnalyzeExpression(expression);
  ReflectionValue* value =
      SemanticReflectionValueFromExpression(expression);
  if (value != NULL) {
    return value;
  }
  if (expression == NULL || expression->op != AST_OP(identifier)) {
    ConstexprValue resolved = {0};
    if (expression != NULL &&
        EvaluateConstexprObjectAccess(ctx, expression, &resolved) &&
        !resolved.is_object && !resolved.is_address) {
      return (ReflectionValue*)(intptr_t)resolved.ivalue;
    }
    resolved = ConstexprResolveForwardedAddress(resolved);
    if (resolved.is_address && resolved.address_slot != NULL &&
        !resolved.address_slot->is_object) {
      return (ReflectionValue*)(intptr_t)resolved.address_slot->ivalue;
    }
    if (resolved.is_address && resolved.address_object != NULL) {
      ConstexprValue* slot =
          ConstexprObjectSlot(resolved.address_object, resolved.address_index);
      if (slot != NULL && !slot->is_object && !slot->is_address) {
        return (ReflectionValue*)(intptr_t)slot->ivalue;
      }
    }
    return NULL;
  }
  Symbol* symbol = ((IdentifierASTNode*)expression)->symbol;
  if (symbol == NULL || !TypeIsReflection(symbol->type)) {
    return NULL;
  }
  ConstexprBinding* binding = FindConstexprBinding(ctx, symbol);
  if (binding != NULL && !binding->is_address && binding->object == NULL) {
    return (ReflectionValue*)(intptr_t)binding->ivalue;
  }
  if (symbol->flags.value_set) {
    return (ReflectionValue*)symbol->value.other;
  }
  return NULL;
}

bool ConstexprMaterializeClassArgument(ConstEvalContext* ctx, ASTNode* arg,
                                       TypeRecord* object_type,
                                       ConstexprObject** object) {
  if (ctx == NULL || arg == NULL || object_type == NULL || object == NULL) {
    return false;
  }
  TypeRecord* plain_type = ConstexprPlainObjectType(object_type);
  ConstexprValue value = {0};
  bool ok = EvaluateConstexprValue(ctx, arg, plain_type, &value) &&
            value.is_object && value.object != NULL;
  ConstexprReleasePlainObjectType(object_type, plain_type);
  if (!ok) {
    return false;
  }
  *object = value.object;
  return true;
}

bool ConstexprEvaluateValue(ConstEvalContext* ctx, ASTNode* node,
                            TypeRecord* type, ConstexprValue* result) {
  return EvaluateConstexprValue(ctx, node, type, result);
}

static bool ConstexprIsVirtualPointerAssignment(BinaryASTNode* node) {
  if (node == NULL || node->base.op != AST_OP(assign) ||
      node->left == NULL ||
      (node->left->op != AST_OP(dot) &&
       node->left->op != AST_OP(arrow))) {
    return false;
  }
  ASTNode* member_node = ((BinaryASTNode*)node->left)->right;
  if (member_node == NULL || member_node->op != AST_OP(structmember)) {
    return false;
  }
  StructMember* member = ((StructMemberASTNode*)member_node)->member;
  return member != NULL && member->symbol != NULL &&
         (StringStartsWith(&member->symbol->name, "__vptr") ||
          StringStartsWith(&member->symbol->name, "__vbptr"));
}

// Moves the pointer |value| of |pointer_type| by |elements| within the array
// it points into; one past the end is a valid result.
static bool ConstexprAdvancePointer(ConstexprValue* value,
                                    TypeRecord* pointer_type,
                                    int64_t elements) {
  *value = ConstexprResolveForwardedAddress(*value);
  uint64_t magnitude = elements < 0 ? (uint64_t)0 - (uint64_t)elements
                                    : (uint64_t)elements;
  if (value->address_object != NULL) {
    size_t length = value->address_object->slots.length;
    if (value->address_index > length ||
        (elements < 0 ? magnitude > value->address_index
                      : magnitude > length - value->address_index)) {
      return false;
    }
    value->address_index = elements < 0
        ? value->address_index - (size_t)magnitude
        : value->address_index + (size_t)magnitude;
    value->address_slot = NULL;
    return true;
  }
  if (value->heap_block != NULL) {
    uint64_t element_size = pointer_type->next != NULL &&
            pointer_type->next->size > 0
        ? (uint64_t)pointer_type->next->size
        : 1;
    if (magnitude > SIZE_MAX / element_size) {
      return false;
    }
    size_t bytes = (size_t)(magnitude * element_size);
    if (value->heap_index > value->heap_block->size ||
        (elements < 0
             ? bytes > value->heap_index
             : bytes > value->heap_block->size - value->heap_index)) {
      return false;
    }
    value->heap_index = elements < 0 ? value->heap_index - bytes
                                     : value->heap_index + bytes;
    return true;
  }
  return elements == 0;
}

// `p += n` and `p -= n` on a pointer.
static bool EvaluateConstexprPointerCompoundAssignment(
    ConstEvalContext* ctx, BinaryASTNode* node, TypeRecord* pointer_type,
    ConstexprValue* result) {
  ASTNode* offset_expr = node->right;
  if (offset_expr != NULL && offset_expr->op == AST_OP(ptr_scale)) {
    offset_expr = ((PtrScaleASTNode*)offset_expr)->expr;
  } else if (pointer_type->next == NULL || pointer_type->next->size > 1) {
    return false;
  }
  int64_t offset;
  if (!EvaluateIntegerExpressionInContext(ctx, offset_expr, &offset)) {
    return false;
  }
  if (node->base.op == AST_OP(minuseq)) {
    if (offset == INT64_MIN) {
      return false;
    }
    offset = -offset;
  }
  ConstexprBinding* binding = NULL;
  ConstexprValue* slot = NULL;
  if (!EvaluateConstexprMutationLValue(ctx, node->left, &binding, &slot,
                                       false)) {
    return false;
  }
  ConstexprValue value = {.is_address = true};
  if (binding != NULL) {
    if (!binding->is_address) {
      return false;
    }
    ConstexprBindingAddress(binding, &value);
    value.state = binding->state;
  } else if (slot->is_address) {
    value = *slot;
  } else {
    return false;
  }
  if (!ConstexprAdvancePointer(&value, pointer_type, offset)) {
    return false;
  }
  bool stored = binding != NULL
      ? StoreConstexprBinding(ctx, binding, pointer_type, value)
      : StoreConstexprSlot(ctx, slot, pointer_type, value);
  if (!stored) {
    return false;
  }
  *result = value;
  return true;
}

static bool EvaluateConstexprBinaryMutation(ConstEvalContext* ctx,
                                            BinaryASTNode* node,
                                            TypeRecord* type,
                                            ConstexprValue* result) {
  if (node->base.op == AST_OP(comma)) {
    // Recognize the materialized-temporary idiom `(temp.Ctor(args), temp)` (or
    // the reverse) used for class-type prvalue temporaries (e.g. a converting
    // constructor or functional cast).  The constructor mutates `temp` through
    // its `this` binding, so the temporary must be created and bound before the
    // constructor runs; delegate to the object-initializer evaluator which does
    // exactly that.  (The generic comma path below would instead evaluate the
    // constructor call with `temp` still unbound and fail.)
    IdentifierASTNode* temporary = NULL;
    if (node->left != NULL && node->left->op == AST_OP(call) &&
        node->right != NULL && node->right->op == AST_OP(identifier)) {
      temporary = (IdentifierASTNode*)node->right;
    } else if (node->left != NULL && node->left->op == AST_OP(identifier) &&
               node->right != NULL && node->right->op == AST_OP(call)) {
      temporary = (IdentifierASTNode*)node->left;
    }
    if (temporary != NULL && temporary->symbol != NULL &&
        temporary->symbol->type != NULL &&
        (TypeIsStructOrUnion(temporary->symbol->type) ||
         TypeIsFixedArray(temporary->symbol->type))) {
      return EvaluateConstexprObjectExpressionInitializer(
          ctx, temporary->symbol->type, (ASTNode*)node, result);
    }
    ConstexprValue ignored;
    if (node->left != NULL && node->left->type != NULL &&
        (TypeIsVoid(node->left->type)
             ? !EvaluateConstexprVoidExpression(ctx, node->left)
             : !EvaluateConstexprValue(ctx, node->left, node->left->type,
                                       &ignored))) {
      return false;
    }
    return EvaluateConstexprValue(ctx, node->right, type, result);
  }

  // Compiler-generated vptr stores describe runtime dispatch state. The AST
  // evaluator records the dynamic type directly on ConstexprObject and resolves
  // virtual calls from that type, so evaluating the linker-owned vtable address
  // is both unnecessary and impossible during constant evaluation.
  if (ConstexprIsVirtualPointerAssignment(node)) {
    *result = (ConstexprValue){0};
    return true;
  }

  // A constructor's `this->r = x` with a reference result binds member `r`.
  if (node->base.op == AST_OP(assign) && TypeIsReference(node->base.type) &&
      ConstexprAccessesReferenceMember(node->left)) {
    ConstexprValue bound = {0};
    ConstexprValue* reference_slot = NULL;
    if (!ConstexprEvaluateReferenceBinding(ctx, node->right, node->left->type,
                                           &bound) ||
        !EvaluateConstexprObjectLValueImpl(ctx, node->left, &reference_slot,
                                           false) ||
        !StoreConstexprSlot(ctx, reference_slot, node->left->type->next,
                            bound)) {
      return false;
    }
    reference_slot->lifetime_ended = false;
    *result = bound;
    return true;
  }

  if (node->base.op == AST_OP(assign) && node->left != NULL &&
      (node->left->op == AST_OP(contents) ||
       node->left->op == AST_OP(subscript))) {
    ConstexprValue address = {0};
    ConstexprValue right = {0};
    TypeRecord* left_type = node->left->type;
    if (TypeIsReference(left_type)) {
      left_type = left_type->next;
    }
    // Since C++17, the right operand of assignment is sequenced before the
    // left operand, including side effects used to form the destination.
    if (!EvaluateConstexprValue(ctx, node->right, left_type, &right)) {
      return false;
    }
    bool located =
        node->left->op == AST_OP(contents)
            ? EvaluateConstexprAddressValue(
                  ctx, ((UnaryASTNode*)node->left)->sub, &address)
            : EvaluateConstexprSubscriptLocation(ctx, node->left, false,
                                                 &address);
    if (located) {
      if (ConstexprHasHeapBlock(ctx, address.heap_block)) {
        if (!StoreConstexprHeapAddress(address, left_type, right)) {
          return false;
        }
      } else {
        address = ConstexprResolveForwardedAddress(address);
        ConstexprValue* target_slot =
            address.address_object != NULL
                ? ConstexprObjectSlot(address.address_object,
                                      address.address_index)
                : address.address_slot;
        bool stored =
            address.address_binding != NULL
                ? StoreConstexprBinding(ctx, address.address_binding,
                                        left_type, right)
                : StoreConstexprSlot(ctx, target_slot, left_type, right);
        if (!stored) {
          return false;
        }
        if (target_slot != NULL) {
          target_slot->lifetime_ended = false;
        }
      }
      *result = right;
      return true;
    }
    return false;
  }

  ConstexprBinding* binding = NULL;
  ConstexprValue* slot = NULL;
  bool is_assignment = node->base.op == AST_OP(assign);
  TypeRecord* left_type = node->left->type;
  if (TypeIsReference(left_type)) {
    left_type = left_type->next;
  }
  if (node->left->op == AST_OP(subscript) && left_type != NULL &&
      left_type->declarator == kDeclArray) {
    left_type =
        left_type->next != NULL ? left_type->next : node->right->type;
  }
  if ((node->base.op == AST_OP(pluseq) || node->base.op == AST_OP(minuseq)) &&
      left_type != NULL && TypeIsPointer(left_type)) {
    return EvaluateConstexprPointerCompoundAssignment(ctx, node, left_type,
                                                      result);
  }
  ConstexprValue right;
  if (!EvaluateConstexprValue(ctx, node->right, left_type, &right)) {
    return false;
  }
  if (!EvaluateConstexprMutationLValue(ctx, node->left, &binding, &slot,
                                       is_assignment)) {
    return false;
  }
  StructMember* bit_field = ConstexprLValueBitField(node->left);
  if (node->base.op == AST_OP(assign) && bit_field != NULL) {
    ConstexprTruncateBitFieldSlot(bit_field, &right);
  }

  if (node->base.op == AST_OP(assign)) {
    bool stored = binding != NULL
        ? StoreConstexprBinding(ctx, binding, left_type, right)
        : StoreConstexprSlot(ctx, slot, left_type, right);
    if (!stored) {
      return false;
    }
    if (slot != NULL) {
      slot->lifetime_ended = false;
    }
    *result = right;
    return true;
  }

  ConstexprValue current;
  if (binding != NULL) {
    current = (ConstexprValue){
        .is_floating = binding->is_floating,
        .state = binding->state,
        .ivalue = binding->ivalue,
        .fvalue = binding->fvalue,
    };
  } else {
    current = *slot;
  }
  ConstexprTruncateBitFieldSlot(bit_field, &current);

  ConstexprValue next = current;
  if (left_type != NULL && TypeIsFloatingPoint(left_type)) {
    double left;
    double right_value;
    ConstexprValueAsFloating(current, &left);
    ConstexprValueAsFloating(right, &right_value);
    next.is_floating = true;
    switch (node->base.op) {
      case AST_OP(pluseq):
        next.fvalue = left + right_value;
        break;
      case AST_OP(minuseq):
        next.fvalue = left - right_value;
        break;
      case AST_OP(multeq):
        next.fvalue = left * right_value;
        break;
      case AST_OP(diveq):
        if (right_value == 0) {
          return false;
        }
        next.fvalue = left / right_value;
        break;
      default:
        return false;
    }
    next.ivalue = (int64_t)next.fvalue;
  } else {
    int64_t left;
    int64_t right_value;
    ConstexprValueAsInteger(current, &left);
    ConstexprValueAsInteger(right, &right_value);
    next.is_floating = false;
    switch (node->base.op) {
      case AST_OP(pluseq):
        next.ivalue = left + right_value;
        break;
      case AST_OP(minuseq):
        next.ivalue = left - right_value;
        break;
      case AST_OP(multeq):
        next.ivalue = left * right_value;
        break;
      case AST_OP(diveq):
        if (right_value == 0) {
          return false;
        }
        next.ivalue = left / right_value;
        break;
      case AST_OP(percenteq):
        if (right_value == 0) {
          return false;
        }
        next.ivalue = left % right_value;
        break;
      case AST_OP(andeq):
        next.ivalue = left & right_value;
        break;
      case AST_OP(oreq):
        next.ivalue = left | right_value;
        break;
      case AST_OP(exoreq):
        next.ivalue = left ^ right_value;
        break;
      case AST_OP(lshifteq):
        next.ivalue = left << right_value;
        break;
      case AST_OP(rshifteq):
      case AST_OP(rshifteqa):
        next.ivalue = left >> right_value;
        break;
      case AST_OP(rshifteql):
        next.ivalue = (uint64_t)left >> right_value;
        break;
      default:
        return false;
    }
    next.fvalue = (double)next.ivalue;
  }
  ConstexprTruncateBitFieldSlot(bit_field, &next);

  bool stored = binding != NULL
      ? StoreConstexprBinding(ctx, binding, left_type, next)
      : StoreConstexprSlot(ctx, slot, left_type, next);
  if (!stored) {
    return false;
  }
  *result = next;
  return true;
}

static bool EvaluateConstexprIncrement(ConstEvalContext* ctx,
                                       UnaryASTNode* node,
                                       ConstexprValue* result) {
  ConstexprBinding* binding = NULL;
  ConstexprValue* slot = NULL;
  if (!EvaluateConstexprMutationLValue(ctx, node->sub, &binding, &slot,
                                       false)) {
    return false;
  }
  ConstexprValue old_value;
  if (binding != NULL) {
    old_value = (ConstexprValue){
        .is_object = binding->object != NULL,
        .is_address = binding->is_address,
        .is_floating = binding->is_floating,
        .state = binding->state,
        .ivalue = binding->ivalue,
        .fvalue = binding->fvalue,
        .object = binding->object,
        .address_binding = binding->address_binding,
        .address_slot = binding->address_slot,
        .address_object = binding->address_object,
        .address_index = binding->address_index,
        .heap_block = binding->heap_block,
        .heap_index = binding->heap_index,
    };
  } else {
    old_value = *slot;
  }
  StructMember* bit_field = ConstexprLValueBitField(node->sub);
  ConstexprTruncateBitFieldSlot(bit_field, &old_value);
  ConstexprValue new_value = old_value;
  bool increment = node->base.op == AST_OP(preinc) ||
                   node->base.op == AST_OP(postinc);
  TypeRecord* value_type = node->sub->type;
  if (TypeIsReference(value_type)) {
    value_type = value_type->next;
  }
  if (value_type != NULL && TypeIsPointer(value_type)) {
    old_value = ConstexprResolveForwardedAddress(old_value);
    new_value = old_value;
    if ((new_value.address_object == NULL && new_value.heap_block == NULL) ||
        !ConstexprAdvancePointer(&new_value, value_type, increment ? 1 : -1)) {
      return false;
    }
  } else if (value_type != NULL && TypeIsFloatingPoint(value_type)) {
    double value;
    ConstexprValueAsFloating(old_value, &value);
    new_value.is_floating = true;
    new_value.fvalue = increment ? value + 1 : value - 1;
    new_value.ivalue = (int64_t)new_value.fvalue;
  } else {
    int64_t value;
    ConstexprValueAsInteger(old_value, &value);
    new_value.is_floating = false;
    new_value.ivalue = increment ? value + 1 : value - 1;
    new_value.fvalue = (double)new_value.ivalue;
  }
  ConstexprTruncateBitFieldSlot(bit_field, &new_value);
  bool stored = binding != NULL
      ? StoreConstexprBinding(ctx, binding, value_type, new_value)
      : StoreConstexprSlot(ctx, slot, value_type, new_value);
  if (!stored) {
    return false;
  }
  if (node->base.op == AST_OP(postinc) ||
      node->base.op == AST_OP(postdec)) {
    *result = old_value;
  } else {
    *result = new_value;
  }
  return true;
}

bool EvaluateConstexprMutation(ConstEvalContext* ctx, ASTNode* node,
                                      TypeRecord* type,
                                      ConstexprValue* result) {
  if (node == NULL || !ConstEvalStep(ctx)) {
    return false;
  }
  switch (node->op) {
    case AST_OP(assign):
    case AST_OP(pluseq):
    case AST_OP(minuseq):
    case AST_OP(multeq):
    case AST_OP(diveq):
    case AST_OP(percenteq):
    case AST_OP(andeq):
    case AST_OP(oreq):
    case AST_OP(exoreq):
    case AST_OP(lshifteq):
    case AST_OP(rshifteq):
    case AST_OP(rshifteql):
    case AST_OP(rshifteqa):
    case AST_OP(comma):
      return EvaluateConstexprBinaryMutation(ctx, (BinaryASTNode*)node, type,
                                             result);
    case AST_OP(preinc):
    case AST_OP(predec):
    case AST_OP(postinc):
    case AST_OP(postdec):
      return EvaluateConstexprIncrement(ctx, (UnaryASTNode*)node, result);
    default:
      return false;
  }
}

bool ConstexprEvaluateMutationAsInteger(ConstEvalContext* ctx, ASTNode* node,
                                        TypeRecord* type, int64_t* result) {
  ConstexprValue value;
  return EvaluateConstexprMutation(ctx, node, type, &value) &&
         ConstexprValueAsInteger(value, result);
}

bool ConstexprEvaluateMutationAsFloating(ConstEvalContext* ctx, ASTNode* node,
                                         TypeRecord* type, double* result) {
  ConstexprValue value;
  return EvaluateConstexprMutation(ctx, node, type, &value) &&
         ConstexprValueAsFloating(value, result);
}

static StructMember* ConstexprDesignatorMember(TypeRecord* type,
                                               Designator* designator) {
  if (type == NULL || designator == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL ||
      designator->designator_type != kDesignatorStruct) {
    return NULL;
  }
  if (designator->is_resolved_member) {
    return designator->value.struct_member;
  }
  if (designator->value.struct_member_name == NULL) {
    return NULL;
  }
  return FindStructMember(type->info.struct_info,
                          designator->value.struct_member_name);
}

static StructMember* ConstexprDirectDesignatorMember(TypeRecord* type,
                                                     Designator* designator) {
  StructMember* member = ConstexprDesignatorMember(type, designator);
  if (member == NULL || member->symbol == NULL || type == NULL ||
      !TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return NULL;
  }
  Struct* owner = type->info.struct_info;
  for (size_t i = 0; i < owner->members.length; i++) {
    StructMember* direct = owner->members.value.p[i];
    if (direct == member) {
      return member;
    }
    if (direct != NULL && direct->is_anon && direct->symbol != NULL &&
        TypeIsStructOrUnion(direct->symbol->type) &&
        FindStructMember(direct->symbol->type->info.struct_info,
                         &member->symbol->name) != NULL) {
      return member;
    }
  }
  return NULL;
}

static bool ConstexprInheritedDesignatorBase(TypeRecord* type,
                                             Designator* designator,
                                             size_t* base_index) {
  if (type == NULL || designator == NULL || base_index == NULL ||
      !TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      designator->designator_type != kDesignatorStruct ||
      designator->is_resolved_member) {
    return false;
  }
  Struct* owner = type->info.struct_info;
  size_t matches = 0;
  size_t selected = 0;
  for (size_t i = 0; i < owner->bases.length; i++) {
    CXXBaseSpecifier* base = owner->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    if (ConstexprDesignatorMember(base->type, designator) != NULL) {
      matches++;
      selected = i;
    }
  }
  if (matches != 1) {
    return false;
  }
  *base_index = selected;
  return true;
}

static bool ConstexprDesignatorSlotIndex(TypeRecord* type, Designator* designator,
                                         size_t* slot_index) {
  if (type == NULL || designator == NULL || slot_index == NULL) {
    return false;
  }
  if (designator->designator_type == kDesignatorArray) {
    if (!TypeIsFixedArray(type) || designator->value.array_index < 0) {
      return false;
    }
    *slot_index = (size_t)designator->value.array_index;
    return true;
  }
  if (designator->designator_type == kDesignatorBase) {
    if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
      return false;
    }
    Struct* str = type->info.struct_info;
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      if (base == designator->value.base ||
          (designator->value.base == NULL && base != NULL &&
           designator->type != NULL &&
           TypeEqual(base->type, designator->type))) {
        designator->value.base = base;
        designator->base_byte_offset = base->byte_offset;
        *slot_index = ConstexprBaseStorageIndex(str, i);
        return true;
      }
    }
    return false;
  }
  StructMember* member =
      ConstexprDirectDesignatorMember(type, designator);
  if (member == NULL) {
    return false;
  }
  *slot_index = type->info.struct_info->is_union
      ? 0
      : ConstexprMemberStorageIndex(type->info.struct_info, member);
  return true;
}

static bool EvaluateConstexprDesignatedInitializer(ConstEvalContext* ctx,
                                                   TypeRecord* type,
                                                   ConstexprObject* object,
                                                   Vector* designators,
                                                   size_t designator_index,
                                                   ASTNode* initializer) {
  if (type == NULL || object == NULL || designators == NULL ||
      designator_index >= designators->length) {
    return false;
  }

  size_t slot_index;
  Designator* designator = designators->value.p[designator_index];
  size_t inherited_base_index = 0;
  if (ConstexprInheritedDesignatorBase(type, designator,
                                       &inherited_base_index)) {
    Struct* owner = type->info.struct_info;
    CXXBaseSpecifier* base = owner->bases.value.p[inherited_base_index];
    size_t base_slot_index =
        ConstexprBaseStorageIndex(owner, inherited_base_index);
    ConstexprValue* base_slot =
        ConstexprObjectSlot(object, base_slot_index);
    if (base_slot == NULL || base == NULL || base->type == NULL) {
      return false;
    }
    if (!base_slot->is_object || base_slot->object == NULL) {
      base_slot->is_object = true;
      base_slot->is_address = false;
      base_slot->is_floating = false;
      base_slot->ivalue = 0;
      base_slot->fvalue = 0;
      base_slot->object = NewConstexprObject(
          ctx, base->type, ConstexprObjectSlotCount(base->type));
    }
    return base_slot->object != NULL &&
           EvaluateConstexprDesignatedInitializer(
               ctx, base->type, base_slot->object, designators,
               designator_index, initializer);
  }
  if (!ConstexprDesignatorSlotIndex(
          type, designator, &slot_index)) {
    return false;
  }
  if (TypeIsArray(type) && type->info.array.is_flexible) {
    while (object->slots.length <= slot_index) {
      VectorAppend(&object->slots, NewConstexprValueSlot());
    }
  }
  ConstexprValue* slot = ConstexprObjectSlot(object, slot_index);
  TypeRecord* slot_type = ConstexprObjectSlotType(type, slot_index);
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
      type->info.struct_info->is_union &&
      designator->designator_type == kDesignatorStruct) {
    StructMember* member = ConstexprDesignatorMember(type, designator);
    if (member == NULL || member->symbol == NULL) {
      return false;
    }
    slot_type = member->symbol->type;
    ConstexprActivateUnionMember(object, member);
  }
  if (slot == NULL || slot_type == NULL) {
    return false;
  }

  if (designator_index + 1 == designators->length) {
    // The image of a value-initialized class names its vptr, which is not
    // evaluated (see ConstexprIsVirtualPointerAssignment).
    if (designator->designator_type == kDesignatorStruct &&
        TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
        type->info.struct_info->vptr_member != NULL &&
        ConstexprDirectDesignatorMember(type, designator) ==
            type->info.struct_info->vptr_member) {
      return true;
    }
    bool initialized =
        EvaluateConstexprInitializer(ctx, slot_type, initializer, slot);
    if (initialized && designator->designator_type == kDesignatorStruct) {
      ConstexprTruncateBitFieldSlot(
          ConstexprDirectDesignatorMember(type, designator), slot);
    }
    return initialized;
  }

  if (!TypeIsFixedArray(slot_type) && !TypeIsStructOrUnion(slot_type)) {
    return false;
  }
  if (!slot->is_object || slot->object == NULL) {
    slot->is_object = true;
    slot->is_address = false;
    slot->is_floating = false;
    slot->ivalue = 0;
    slot->fvalue = 0;
    slot->object = NewConstexprObject(ctx, slot_type,
                                      ConstexprObjectSlotCount(slot_type));
  }
  return EvaluateConstexprDesignatedInitializer(
      ctx, slot_type, slot->object, designators, designator_index + 1,
      initializer);
}

// A string literal is a character array.  Copying that array object into a
// class (a constexpr aggregate member constructed from `"ns"`) would later
// be replayed as `[0] = 'n'` designators on the class.
static bool ConstexprCopiedObjectMatchesTarget(TypeRecord* target,
                                               TypeRecord* object_type) {
  if (target == NULL || object_type == NULL) {
    return false;
  }
  if (TypeEqual(target, object_type)) {
    return true;
  }
  if (TypeIsStructOrUnion(target) && TypeIsStructOrUnion(object_type) &&
      target->info.struct_info != NULL &&
      object_type->info.struct_info != NULL &&
      (target->info.struct_info == object_type->info.struct_info ||
       (target->info.struct_info->tag_name != NULL &&
        object_type->info.struct_info->tag_name != NULL &&
        StringEqual(target->info.struct_info->tag_name,
                    object_type->info.struct_info->tag_name->value)))) {
    return true;
  }
  return false;
}

static bool EvaluateConstexprObjectExpressionInitializer(ConstEvalContext* ctx,
                                                        TypeRecord* type,
                                                        ASTNode* initializer,
                                                        ConstexprValue* result) {
  if (initializer == NULL || type == NULL ||
      (!TypeIsFixedArray(type) && !TypeIsStructOrUnion(type))) {
    return false;
  }

  if (initializer->op == AST_OP(comma)) {
    BinaryASTNode* comma = (BinaryASTNode*)initializer;
    ASTNode* constructor = NULL;
    IdentifierASTNode* temporary = NULL;
    if (comma->left != NULL && comma->left->op == AST_OP(call) &&
        comma->right != NULL && comma->right->op == AST_OP(identifier)) {
      constructor = comma->left;
      temporary = (IdentifierASTNode*)comma->right;
    } else if (comma->left != NULL &&
               comma->left->op == AST_OP(identifier) &&
               comma->right != NULL &&
               comma->right->op == AST_OP(call)) {
      temporary = (IdentifierASTNode*)comma->left;
      constructor = comma->right;
    } else {
      return false;
    }
    VectorASTNode* constructor_call = (VectorASTNode*)constructor;
    Symbol* constructor_symbol =
        ConstexprFunctionDefinition(ConstexprCallSymbol(constructor));
    CXXSpecialMemberKind constructor_kind =
        constructor_symbol != NULL && constructor_symbol->type != NULL &&
                TypeIsFunction(constructor_symbol->type)
            ? constructor_symbol->type->info.function.cxx_special_member_kind
            : kCXXSpecialMemberNone;
    // Cloning the source stands in only for a copy that runs no user code.
    bool user_provided_constructor =
        constructor_symbol != NULL && constructor_symbol->type != NULL &&
        TypeIsFunction(constructor_symbol->type) &&
        constructor_symbol->type->info.function.body != NULL &&
        !constructor_symbol->type->info.function.is_trivial_special_member &&
        !constructor_symbol->type->info.function.is_defaulted;
    if (constructor_call->children != NULL &&
        constructor_call->children->length == 2 &&
        !user_provided_constructor) {
      ASTNode* source = constructor_call->children->value.p[
          constructor_call->children->length - 1];
      TypeRecord* source_type = source != NULL ? source->type : NULL;
      while (source_type != NULL && TypeIsReference(source_type)) {
        source_type = source_type->next;
      }
      bool direct_copy =
          source_type != NULL && TypeIsStructOrUnion(source_type) &&
          TypeIsStructOrUnion(type) &&
          (source_type->info.struct_info == type->info.struct_info ||
           (source_type->info.struct_info != NULL &&
            type->info.struct_info != NULL &&
            source_type->info.struct_info->tag_name != NULL &&
            type->info.struct_info->tag_name != NULL &&
            StringEqual(source_type->info.struct_info->tag_name,
                        type->info.struct_info->tag_name->value)));
      if ((constructor_kind == kCXXSpecialMemberCopyConstructor ||
           constructor_kind == kCXXSpecialMemberMoveConstructor ||
           direct_copy) &&
          source_type != NULL && TypeIsStructOrUnion(source_type)) {
        ConstexprValue source_value = {0};
        if (EvaluateConstexprObjectAccess(ctx, source, &source_value) &&
            source_value.is_object && source_value.object != NULL) {
          *result = (ConstexprValue){.is_object = true};
          result->object = CloneConstexprObject(ctx, source_value.object);
          ConstexprRecordTemporary(ctx, temporary->symbol, result->object);
          return result->object != NULL;
        }
      }
    }
    *result = (ConstexprValue){.is_object = true};
    result->object = NewConstexprObject(ctx, type,
                                        ConstexprObjectSlotCount(type));
    size_t mark = ctx->bindings.length;
    PushConstexprBinding(ctx, temporary->symbol, *result);
    bool ok = EvaluateConstexprConstructorCall(ctx, constructor);
    PopConstexprBindings(ctx, mark);
    if (ok) {
      ConstexprRecordTemporary(ctx, temporary->symbol, result->object);
    }
    return ok;
  }

  if (initializer->op == AST_OP(call)) {
    (void)ConstexprFunctionDefinition(ConstexprCallSymbol(initializer));
    ConstexprObject* pcode_object = NULL;
    if (ConstexprPCodeEvaluateCallObjectResult(ctx, initializer,
                                              &pcode_object)) {
      *result = (ConstexprValue){.is_object = true};
      result->object = CloneConstexprObject(ctx, pcode_object);
      if (result->object != NULL) {
        // The p-code object is deleted; its own addresses move to the clone.
        ConstexprMoveObjectIdentity(pcode_object, result->object);
      }
      ConstexprPCodeDeleteObject(pcode_object);
      return result->object != NULL;
    }
    ConstexprValue value;
    if (EvaluateConstexprCall(ctx, initializer, &value) &&
        value.is_object && value.object != NULL) {
      *result = (ConstexprValue){.is_object = true};
      result->object = CloneConstexprObject(ctx, value.object);
      return result->object != NULL;
    }
    *result = (ConstexprValue){.is_object = true};
    result->object = NewConstexprObject(ctx, type,
                                        ConstexprObjectSlotCount(type));
    return EvaluateConstexprConstructorCallForObject(ctx, initializer,
                                                     result->object);
  }

  ConstexprValue value;
  if (EvaluateConstexprObjectAccess(ctx, initializer, &value) &&
      value.is_object && value.object != NULL &&
      ConstexprCopiedObjectMatchesTarget(type, value.object->type)) {
    *result = (ConstexprValue){.is_object = true};
    result->object = CloneConstexprObject(ctx, value.object);
    return result->object != NULL;
  }

  return false;
}

static bool ConstexprPositionalDataMember(StructMember* member);

static bool ConstexprTypeHasDefaultMemberInitializerAt(TypeRecord* type,
                                                       int depth) {
  while (type != NULL && TypeIsFixedArray(type)) {
    type = type->next;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  // Data members and bases nest strictly, so the depth bound only guards
  // against a malformed class graph.
  if (str == NULL || depth > 64) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (ConstexprPositionalDataMember(member) &&
        (member->default_initializer != NULL ||
         ConstexprTypeHasDefaultMemberInitializerAt(member->symbol->type,
                                                    depth + 1))) {
      return true;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        ConstexprTypeHasDefaultMemberInitializerAt(base->type, depth + 1)) {
      return true;
    }
  }
  return false;
}

bool ConstexprTypeHasDefaultMemberInitializer(TypeRecord* type) {
  return ConstexprTypeHasDefaultMemberInitializerAt(type, 0);
}

static bool ConstexprClassHasNontrivialDefaultConstructor(TypeRecord* type) {
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str == NULL || str->is_union || str->is_aggregate) {
    return false;
  }
  Symbol* ctor = ConstexprConstructorForObjectType(type, 0);
  return ctor != NULL && ctor->type != NULL && TypeIsFunction(ctor->type) &&
         !ctor->type->info.function.is_trivial_special_member;
}

static bool ConstexprValueInitializationRunsCodeAt(TypeRecord* type,
                                                   int depth) {
  while (type != NULL && TypeIsFixedArray(type)) {
    type = type->next;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str == NULL || depth > 64) {
    return false;
  }
  if (ConstexprClassHasNontrivialDefaultConstructor(type)) {
    return true;
  }
  if (!str->is_aggregate) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (ConstexprPositionalDataMember(member) &&
        (member->default_initializer != NULL ||
         ConstexprValueInitializationRunsCodeAt(member->symbol->type,
                                                depth + 1))) {
      return true;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL &&
        ConstexprValueInitializationRunsCodeAt(base->type, depth + 1)) {
      return true;
    }
  }
  return false;
}

bool ConstexprValueInitializationRunsCode(TypeRecord* type) {
  return ConstexprValueInitializationRunsCodeAt(type, 0);
}

// Runs the constexpr default constructor of a non-aggregate class on
// |object|.  A class whose default constructor cannot be evaluated keeps its
// zeroed slots.
static bool ConstexprRunDefaultConstructor(ConstEvalContext* ctx,
                                           TypeRecord* type,
                                           ConstexprObject* object) {
  Symbol* ctor = ConstexprFunctionDefinition(
      ConstexprConstructorForObjectType(type, 0));
  if (ctor == NULL || ctor->type == NULL || !TypeIsFunction(ctor->type) ||
      !ctor->type->info.function.is_constructor ||
      ctor->type->info.function.is_destructor ||
      ctor->type->info.function.is_virtual ||
      ctor->type->info.function.varargs ||
      !ctor->type->info.function.is_constexpr ||
      ctor->type->info.function.body == NULL) {
    return true;
  }
  Vector actuals;
  VectorInit(&actuals);
  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  ConstexprValue ignored = {0};
  bool ok = BindConstexprConstructorObjectActuals(ctx, ctor, object,
                                                  &actuals) &&
            EvaluateConstexprStatement(ctx, ctor->type->info.function.body,
                                       ctor->type->next, &ignored) ==
                kConstexprStmtNormal;
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  VectorDestruct(&actuals);
  return ok;
}

static bool ConstexprValueInitializeAggregateSlot(ConstEvalContext* ctx,
                                                  TypeRecord* type,
                                                  ConstexprValue* slot);

// Applies the default member initializers of the members a braced aggregate
// initializer left out ([dcl.init.aggr]/5).  A member with no default member
// initializer keeps the zeroed slot the object was created with, which is what
// value initialization yields for the scalars this evaluator models.
static bool ApplyConstexprDefaultMemberInitializers(ConstEvalContext* ctx,
                                                    TypeRecord* type,
                                                    ConstexprObject* object,
                                                    const BitSet* initialized,
                                                    size_t slot_count) {
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      type->info.struct_info->is_union || initialized == NULL) {
    return true;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual) {
      continue;
    }
    size_t storage_index = ConstexprBaseStorageIndex(str, i);
    if (storage_index >= slot_count ||
        BitSetContains(initialized, storage_index)) {
      continue;
    }
    if (!ConstexprValueInitializeAggregateSlot(
            ctx, base->type, ConstexprObjectSlot(object, storage_index))) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (!ConstexprPositionalDataMember(member)) {
      continue;
    }
    size_t storage_index = ConstexprMemberStorageIndex(str, member);
    if (storage_index >= slot_count ||
        BitSetContains(initialized, storage_index)) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(object, storage_index);
    if (member->default_initializer == NULL) {
      if (!ConstexprValueInitializeAggregateSlot(ctx, member->symbol->type,
                                                 slot)) {
        return false;
      }
      continue;
    }
    if (slot == NULL ||
        !EvaluateConstexprInitializer(ctx, member->symbol->type,
                                      member->default_initializer, slot)) {
      return false;
    }
    ConstexprTruncateBitFieldSlot(member, slot);
  }
  return true;
}

// Initializes a subobject from an empty initializer list: an aggregate's
// default member initializers apply, recursively through bases and members,
// and a non-aggregate class runs its default constructor.  Other types keep
// the zeroed slot.
static bool ConstexprValueInitializeAggregateSlot(ConstEvalContext* ctx,
                                                  TypeRecord* type,
                                                  ConstexprValue* slot) {
  if (slot == NULL) {
    return false;
  }
  if (!ConstexprValueInitializationRunsCode(type)) {
    return true;
  }
  if (ConstexprClassHasNontrivialDefaultConstructor(type)) {
    if (!slot->is_object || slot->object == NULL) {
      *slot = (ConstexprValue){
          .is_object = true,
          .object = NewConstexprObject(ctx, type,
                                       ConstexprObjectSlotCount(type))};
    }
    return ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object) &&
           ConstexprRunDefaultConstructor(ctx, type, slot->object);
  }
  if (TypeIsFixedArray(type) && type->next != NULL &&
      (TypeIsStructOrUnion(type->next) || TypeIsFixedArray(type->next))) {
    if (!slot->is_object || slot->object == NULL) {
      *slot = (ConstexprValue){
          .is_object = true,
          .object = NewConstexprObject(ctx, type,
                                       ConstexprObjectSlotCount(type))};
    }
    for (size_t i = 0; i < slot->object->slots.length; i++) {
      if (!ConstexprValueInitializeAggregateSlot(
              ctx, type->next, ConstexprObjectSlot(slot->object, i))) {
        return false;
      }
    }
    return true;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str != NULL && str->is_union && str->is_aggregate) {
    // [dcl.init.aggr]: a union initialized without an initializer for any
    // member takes the one variant member that has a default member
    // initializer ([class.union]: at most one does) as its active member.
    // protobuf's SooRep has `union { char soo_data_[N]; ...; std::true_type
    // dummy_ = {}; };` and every constructor leaves it to this rule.
    StructMember* active = NULL;
    for (size_t i = 0; i < str->members.length && active == NULL; i++) {
      StructMember* member = str->members.value.p[i];
      if (ConstexprPositionalDataMember(member) &&
          member->default_initializer != NULL) {
        active = member;
      }
    }
    if (active == NULL) {
      return true;
    }
    if (!slot->is_object || slot->object == NULL) {
      *slot = (ConstexprValue){
          .is_object = true,
          .object = NewConstexprObject(ctx, type,
                                       ConstexprObjectSlotCount(type))};
    }
    ConstexprActivateUnionMember(slot->object, active);
    ConstexprValue* member_slot = ConstexprObjectSlot(
        slot->object, ConstexprMemberSlotIndex(slot->object, active));
    if (member_slot == NULL ||
        !EvaluateConstexprInitializer(ctx, active->symbol->type,
                                      active->default_initializer,
                                      member_slot)) {
      return false;
    }
    ConstexprTruncateBitFieldSlot(active, member_slot);
    return true;
  }
  if (str == NULL || str->is_union || !str->is_aggregate) {
    return true;
  }
  if (!slot->is_object || slot->object == NULL) {
    *slot = (ConstexprValue){
        .is_object = true,
        .object = NewConstexprObject(ctx, type,
                                     ConstexprObjectSlotCount(type))};
    if (!ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object)) {
      return false;
    }
  }
  size_t slot_count = slot->object->slots.length;
  BitSet initialized;
  BitSetInit(&initialized);
  bool ok = slot_count == 0 ||
            ApplyConstexprDefaultMemberInitializers(ctx, type, slot->object,
                                                    &initialized, slot_count);
  BitSetDestruct(&initialized);
  return ok;
}

static bool ConstexprInitializerDesignatesMember(
    TypeRecord* root_type, BracedInitializerASTNode* braced,
    StructMember* target) {
  if (root_type == NULL || braced == NULL || target == NULL) {
    return false;
  }
  for (size_t i = 0; i < braced->initializers->length; i++) {
    ASTNode* entry = braced->initializers->value.p[i];
    if (entry == NULL || entry->op != AST_OP(designated_init)) {
      continue;
    }
    DesignatedInitializerASTNode* designated =
        (DesignatedInitializerASTNode*)entry;
    TypeRecord* current = root_type;
    for (size_t j = 0; designated->designators != NULL &&
                       j < designated->designators->length; j++) {
      Designator* designator = designated->designators->value.p[j];
      if (designator == NULL || current == NULL ||
          !TypeIsStructOrUnion(current) ||
          current->info.struct_info == NULL) {
        break;
      }
      if (designator->designator_type == kDesignatorBase) {
        CXXBaseSpecifier* base = designator->value.base;
        if (base == NULL && designator->type != NULL) {
          for (size_t k = 0;
               k < current->info.struct_info->bases.length; k++) {
            CXXBaseSpecifier* candidate =
                current->info.struct_info->bases.value.p[k];
            if (candidate != NULL &&
                TypeEqual(candidate->type, designator->type)) {
              base = candidate;
              break;
            }
          }
        }
        current = base != NULL ? base->type : NULL;
        continue;
      }
      if (designator->designator_type != kDesignatorStruct) {
        break;
      }
      StructMember* member =
          ConstexprDesignatorMember(current, designator);
      if (member == target) {
        return true;
      }
      current = member != NULL && member->symbol != NULL
                    ? member->symbol->type
                    : NULL;
    }
  }
  return false;
}

static bool ApplyConstexprDesignatedBaseDefaults(
    ConstEvalContext* ctx, TypeRecord* root_type,
    BracedInitializerASTNode* braced, TypeRecord* base_type,
    ConstexprObject* base_object) {
  if (base_type == NULL || base_object == NULL ||
      !TypeIsStructOrUnion(base_type) ||
      base_type->info.struct_info == NULL) {
    return true;
  }
  Struct* str = base_type->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_using_declaration ||
        member->default_initializer == NULL ||
        ConstexprInitializerDesignatesMember(root_type, braced, member)) {
      continue;
    }
    size_t storage_index = ConstexprMemberStorageIndex(str, member);
    ConstexprValue* slot =
        ConstexprObjectSlot(base_object, storage_index);
    if (slot == NULL ||
        !EvaluateConstexprInitializer(ctx, member->symbol->type,
                                      member->default_initializer, slot)) {
      return false;
    }
    ConstexprTruncateBitFieldSlot(member, slot);
  }
  if (!ConstexprMaterializeBaseSubobjectSlots(ctx, base_object)) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(
        base_object, ConstexprBaseStorageIndex(str, i));
    if (slot == NULL || !slot->is_object || slot->object == NULL ||
        !ApplyConstexprDesignatedBaseDefaults(
            ctx, root_type, braced, base->type, slot->object)) {
      return false;
    }
  }
  return true;
}

static bool ApplyConstexprDesignatedBaseDefaultInitializers(
    ConstEvalContext* ctx, TypeRecord* type, ConstexprObject* object,
    BracedInitializerASTNode* braced) {
  if (type == NULL || object == NULL || braced == NULL ||
      !TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return true;
  }
  size_t positional_prefix = 0;
  bool has_designated = false;
  for (size_t i = 0; i < braced->initializers->length; i++) {
    ASTNode* entry = braced->initializers->value.p[i];
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      has_designated = true;
      break;
    }
    positional_prefix++;
  }
  if (!has_designated) {
    return true;
  }
  Struct* str = type->info.struct_info;
  if (!ConstexprMaterializeBaseSubobjectSlots(ctx, object)) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL ||
        i < positional_prefix) {
      continue;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i));
    if (slot == NULL || !slot->is_object || slot->object == NULL ||
        !ApplyConstexprDesignatedBaseDefaults(
            ctx, type, braced, base->type, slot->object)) {
      return false;
    }
  }
  return true;
}

// Positional aggregate initialization names data members only.  Typedefs
// and member functions sit in the member vector ahead of `T __elems[N]`
// in `std::array`, and must not consume initializer clauses.
static bool ConstexprPositionalDataMember(StructMember* member) {
  return member != NULL && member->symbol != NULL &&
         !member->is_member_function && !member->is_static &&
         !member->is_using_declaration &&
         !StorageIs(member->symbol->storage, STO(typedef));
}

// The data member a non-union class object holds in |slot_index|, or NULL.
static StructMember* ConstexprSlotMember(TypeRecord* type, size_t slot_index) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL || type->info.struct_info->is_union) {
    return NULL;
  }
  Struct* str = type->info.struct_info;
  size_t base_count =
      ConstexprNonVirtualBaseCount(str) + str->virtual_bases.length;
  if (slot_index < base_count ||
      slot_index - base_count >= str->members.length) {
    return NULL;
  }
  return str->members.value.p[slot_index - base_count];
}

static size_t ConstexprNextPositionalSlot(TypeRecord* type, size_t slot_index) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL || type->info.struct_info->is_union) {
    return slot_index;
  }
  Struct* str = type->info.struct_info;
  size_t base_count =
      ConstexprNonVirtualBaseCount(str) + str->virtual_bases.length;
  while (slot_index >= base_count) {
    size_t member_index = slot_index - base_count;
    if (member_index >= str->members.length) {
      break;
    }
    if (ConstexprPositionalDataMember(str->members.value.p[member_index])) {
      break;
    }
    slot_index++;
  }
  return slot_index;
}

// Whether |entry|, an element of a braced list initializing a subobject of
// aggregate |type|, had that subobject's braces elided: it is a scalar
// expression, so it initializes the subobject's first element.
static bool ConstexprEntryElidesBraces(TypeRecord* type, ASTNode* entry) {
  if (type == NULL || entry == NULL || entry->op == AST_OP(braced_init) ||
      entry->op == AST_OP(designated_init)) {
    return false;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (!TypeIsFixedArray(type) &&
      (str == NULL || str->is_union || !str->is_aggregate ||
       str->virtual_bases.length != 0)) {
    return false;
  }
  ASTNode* expr = ConstexprInitializerExpression(entry);
  if (expr != NULL && expr->type == NULL && entry->op == AST_OP(expr_init)) {
    ExpressionInitializerASTNode* expression_initializer =
        (ExpressionInitializerASTNode*)entry;
    expression_initializer->expr = AnalyzeExpression(expr);
    if (expression_initializer->expr != NULL) {
      expression_initializer->expr->parent = entry;
      expression_initializer->expr->child_id = 0;
    }
    expr = expression_initializer->expr;
  }
  return expr != NULL && expr->type != NULL && !ConstexprIsStringLiteral(expr) &&
         !TypeIsFixedArray(expr->type) && !TypeIsStructOrUnion(expr->type);
}

// Initializes |slot| of |type| from entries[*next...], consuming as many
// entries as brace elision assigns to it ([dcl.init.aggr]/16).
static bool ConstexprEvaluateElidedInitializer(ConstEvalContext* ctx,
                                               TypeRecord* type,
                                               Vector* entries, size_t* next,
                                               ConstexprValue* slot) {
  if (slot == NULL || *next >= entries->length) {
    return false;
  }
  ASTNode* entry = entries->value.p[*next];
  if (!ConstexprEntryElidesBraces(type, entry)) {
    (*next)++;
    return EvaluateConstexprInitializer(ctx, type, entry, slot);
  }
  ConstexprObject* object =
      NewConstexprObject(ctx, type, ConstexprObjectSlotCount(type));
  *slot = (ConstexprValue){.is_object = true, .object = object};
  if (TypeIsFixedArray(type)) {
    for (size_t i = 0; i < object->slots.length && *next < entries->length;
         i++) {
      ASTNode* element = entries->value.p[*next];
      if (element != NULL && element->op == AST_OP(designated_init)) {
        break;
      }
      if (!ConstexprEvaluateElidedInitializer(ctx, type->next, entries, next,
                                              ConstexprObjectSlot(object, i))) {
        return false;
      }
    }
    for (size_t i = 0; i < object->slots.length; i++) {
      if (!ConstexprValueInitializeAggregateSlot(
              ctx, type->next, ConstexprObjectSlot(object, i))) {
        return false;
      }
    }
    return true;
  }
  if (!ConstexprMaterializeBaseSubobjectSlots(ctx, object)) {
    return false;
  }
  size_t slot_count = object->slots.length;
  BitSet initialized;
  BitSetInit(&initialized);
  bool ok = true;
  for (size_t index = ConstexprNextPositionalSlot(type, 0);
       ok && index < slot_count && *next < entries->length;
       index = ConstexprNextPositionalSlot(type, index + 1)) {
    ASTNode* element = entries->value.p[*next];
    if (element != NULL && element->op == AST_OP(designated_init)) {
      break;
    }
    ok = ConstexprEvaluateElidedInitializer(
        ctx, ConstexprObjectSlotType(type, index), entries, next,
        ConstexprObjectSlot(object, index));
    BitSetInsert(&initialized, index);
  }
  ok = ok && ApplyConstexprDefaultMemberInitializers(ctx, type, object,
                                                     &initialized, slot_count);
  BitSetDestruct(&initialized);
  return ok;
}

static bool BracedInitializerHasDesignatedEntry(
    BracedInitializerASTNode* braced) {
  for (size_t i = 0;
       braced->initializers != NULL && i < braced->initializers->length; i++) {
    ASTNode* entry = braced->initializers->value.p[i];
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      return true;
    }
  }
  return false;
}

static bool EvaluateConstexprInitializer(ConstEvalContext* ctx,
                                         TypeRecord* type,
                                         ASTNode* initializer,
                                         ConstexprValue* result) {
  // For aggregate targets, peel transparent initializer wrappers (including a
  // compound literal `T{...}` produced for `return T{...};`) while preserving a
  // braced initializer.  ConstexprInitializerExpression would otherwise collapse
  // a single-element brace `{x}` into `x`, which loses the aggregate structure
  // for a one-member struct or one-element array.
  if (type != NULL && (TypeIsFixedArray(type) || TypeIsStructOrUnion(type))) {
    ASTNode* aggregate = ConstexprAggregateInitializerExpression(initializer);
    initializer = aggregate != NULL
                      ? aggregate
                      : ConstexprInitializerExpression(initializer);
  } else {
    initializer = ConstexprInitializerExpression(initializer);
  }
  if (initializer == NULL || type == NULL) {
    return false;
  }
  // `constexpr S s = cond ? S(0) : S(1)` is the selected arm, not an aggregate
  // initializer.  EvaluateConstexprValue chooses the arm.
  if (initializer->op == AST_OP(question) &&
      ASTNodeGetShape(initializer) == kASTShapeBinary) {
    return EvaluateConstexprValue(ctx, initializer, type, result);
  }
  if (TypeIsIntegral(type) || TypeIsFloatingPoint(type) ||
      TypeIsPointer(type) || TypeIsMemberPointer(type) ||
      TypeIsReference(type) || TypeIsReflection(type)) {
    // A brace element of a constexpr aggregate is not analyzed with the
    // variable (`SemanticAnalyzeVariableDefinition` leaves object
    // initializers for this interpreter).  `offsetof` is
    // `(size_t)(&((T*)0)->member)` and folds only after that member
    // designator has been resolved.
    if (initializer != NULL && (initializer->flags & kASTAnalyzed) == 0) {
      compiler->constant_evaluation_required_depth++;
      ASTNode* analyzed = AnalyzeExpression(initializer);
      compiler->constant_evaluation_required_depth--;
      if (analyzed != NULL) {
        if (initializer->parent != NULL &&
            initializer->parent->op == AST_OP(expr_init)) {
          ((ExpressionInitializerASTNode*)initializer->parent)->expr =
              analyzed;
          analyzed->parent = initializer->parent;
          analyzed->child_id = 0;
        }
        initializer = analyzed;
      }
    }
    // A brace element is evaluated before the initializer is analyzed, so
    // `{&Get<8, int>}` still names the primary template rather than the
    // specialization the member's function-pointer type selects.
    if (TypeIsPointer(type) || TypeIsReference(type)) {
      CXXTryResolveFunctionAddressNode(initializer, type);
    }
    if (TypeIsReference(type)) {
      return ConstexprEvaluateReferenceBinding(ctx, initializer, type, result);
    }
    return EvaluateConstexprValue(ctx, initializer, type, result);
  }
  if (!TypeIsFixedArray(type) && !TypeIsStructOrUnion(type)) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    ASTNode* string_init = ConstexprInitializerExpression(initializer);
    if (ConstexprIsStringLiteral(string_init)) {
      ConstexprObject* object = ConstexprStringObject(ctx, string_init, type);
      if (object == NULL) {
        return false;
      }
      *result = (ConstexprValue){.is_object = true, .object = object};
      return true;
    }
  }
  // Materializing a class prvalue can produce a compound literal whose
  // normalized braced initializer contains one designated entry initialized
  // by the complete source object. Treat that entry as whole-object
  // initialization, not as an initializer for the first scalar member.
  if (initializer->op == AST_OP(braced_init)) {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)initializer;
    if (braced->initializers != NULL &&
        braced->initializers->length == 1) {
      ASTNode* entry = braced->initializers->value.p[0];
      if (entry != NULL && entry->op == AST_OP(designated_init)) {
        ASTNode* whole =
            ((DesignatedInitializerASTNode*)entry)->init;
        if (whole != NULL && whole->type != NULL &&
            TypeEqual(whole->type, type)) {
          // A class-typed conditional initializes from its selected arm.
          if (whole->op == AST_OP(question) &&
              ASTNodeGetShape(whole) == kASTShapeBinary) {
            return EvaluateConstexprValue(ctx, whole, type, result);
          }
          if (EvaluateConstexprObjectExpressionInitializer(ctx, type, whole,
                                                           result)) {
            return true;
          }
        }
      }
    }
  }
  if (EvaluateConstexprObjectExpressionInitializer(ctx, type, initializer,
                                                  result)) {
    return true;
  }
  // List-initialization of a non-aggregate selects a constructor
  // ([dcl.init.list]).  The elements are constructor arguments, not member
  // initializers.  `ClassData{fn, offset, ...}` otherwise stores a function
  // pointer in an integer member whenever the argument order differs from
  // the member order.  Designators cannot name a non-aggregate's members in
  // source, so a designated list is a member-wise constant image (a
  // materialized consteval result) and is stored as written.
  if (CompilerIsCXX() && initializer->op == AST_OP(braced_init) &&
      (initializer->flags & kASTConstexprLifetimeInitializer) == 0 &&
      TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
      !type->info.struct_info->is_aggregate &&
      !BracedInitializerHasDesignatedEntry(
          (BracedInitializerASTNode*)initializer)) {
    BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
    static int constexpr_brace_ctor_depth = 0;
    if (constexpr_brace_ctor_depth < 8 && braced->initializers != NULL &&
        braced->initializers->length > 0) {
      // Hold the depth across evaluation.  Lowering builds a constructor
      // call whose constexpr execution can see another brace of the same
      // shape; dropping the depth first re-lowers that brace forever.
      constexpr_brace_ctor_depth++;
      // Lowering consumes the braced initializer (it moves the elements into
      // the constructor call and clears the list).  This evaluation is
      // speculative: a failed constant-expression attempt must leave the live
      // AST alone.  `s != 1 || values.find(2)->second` otherwise drops the
      // find() call and value-initializes the iterator.
      ASTNode* lowering_source =
          ASTNodeClone(initializer, IdentityCloneNode, NULL, NULL);
      ASTNode* constructed =
          LowerCXXBracedClassInitToConstructor(lowering_source, type);
      if (lowering_source != NULL && lowering_source->parent == NULL &&
          lowering_source != constructed) {
        ASTNodeDelete(lowering_source);
      }
      bool lowered = false;
      if (constructed != NULL) {
        lowered = EvaluateConstexprObjectExpressionInitializer(
            ctx, type, constructed, result);
      }
      constexpr_brace_ctor_depth--;
      if (constructed != NULL) {
        return lowered;
      }
    }
  }
  // Copy-list-initialization of a non-aggregate class from a single
  // expression (`ConvTag arr[] = { kFSign }`) must invoke a converting
  // constructor.  The brace walker would otherwise treat the source as a
  // first-member initializer, which is only valid for aggregates.
  if (CompilerIsCXX() && TypeIsStructOrUnion(type) &&
      type->info.struct_info != NULL &&
      !type->info.struct_info->is_aggregate &&
      initializer->op != AST_OP(braced_init)) {
    ASTNode* source = initializer;
    if (source->type == NULL || (source->flags & kASTAnalyzed) == 0) {
      source = AnalyzeExpression(source);
    }
    if (source != NULL) {
      TypeRecord* plain_type = ConstexprPlainObjectType(type);
      bool converted = EvaluateConstexprConvertingConstruction(
          ctx, source, plain_type, /*allow_explicit=*/false, result);
      ConstexprReleasePlainObjectType(type, plain_type);
      if (converted) {
        return true;
      }
    }
  }
  size_t slot_count = ConstexprObjectSlotCount(type);
  if (TypeIsArray(type) && type->info.array.is_flexible &&
      initializer->op == AST_OP(braced_init)) {
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)initializer;
    slot_count =
        braced->initializers != NULL ? braced->initializers->length : 0;
  }
  ConstexprObject* object = NewConstexprObject(ctx, type, slot_count);
  *result = (ConstexprValue){.is_object = true};
  result->object = object;

  if (initializer->op != AST_OP(braced_init)) {
    return false;
  }
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
  bool sparse_lifetime_initializer =
      TypeIsFixedArray(type) &&
      (initializer->flags & kASTConstexprLifetimeInitializer) != 0;
  if (sparse_lifetime_initializer) {
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* slot = object->slots.value.p[i];
      if (slot != NULL) {
        slot->lifetime_ended = true;
      }
    }
  }
  BitSet initialized;
  BitSetInit(&initialized);
  bool ok = true;
  size_t next_index = 0;
  for (size_t i = 0; ok && i < braced->initializers->length; i++) {
    ASTNode* entry = braced->initializers->value.p[i];
    size_t slot_index = next_index;
    ASTNode* entry_init = entry;
    bool is_designated_entry = false;
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      is_designated_entry = true;
      DesignatedInitializerASTNode* designated =
          (DesignatedInitializerASTNode*)entry;
      if (designated->designators == NULL ||
          designated->designators->length == 0) {
        ok = false;
        break;
      }
      size_t inherited_base_index = 0;
      bool inherited_designator = ConstexprInheritedDesignatorBase(
          type, designated->designators->value.p[0],
          &inherited_base_index);
      if (inherited_designator) {
        slot_index =
            ConstexprBaseStorageIndex(type->info.struct_info,
                                      inherited_base_index);
      } else if (!ConstexprDesignatorSlotIndex(
                     type, designated->designators->value.p[0],
                     &slot_index)) {
        ok = false;
        break;
      }
      if (designated->designators->length > 1 ||
          inherited_designator) {
        if (!EvaluateConstexprDesignatedInitializer(
                ctx, type, object, designated->designators, 0,
                designated->init)) {
          ok = false;
          break;
        }
        if (slot_index < slot_count) {
          BitSetInsert(&initialized, slot_index);
        }
        next_index = slot_index + 1;
        continue;
      }
      entry_init = designated->init;
    }
    if (!is_designated_entry) {
      slot_index = ConstexprNextPositionalSlot(type, slot_index);
    }
    ConstexprValue* slot = ConstexprObjectSlot(object, slot_index);
    if (slot == NULL) {
      ok = false;
      break;
    }
    if (sparse_lifetime_initializer) {
      slot->lifetime_ended = false;
    }
    TypeRecord* slot_type = ConstexprObjectSlotType(type, slot_index);
    if (!is_designated_entry &&
        TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
        type->info.struct_info->is_union) {
      if (i > 0 || type->info.struct_info->members.length == 0) {
        ok = false;
        break;
      }
      StructMember* member = type->info.struct_info->members.value.p[0];
      if (member == NULL || member->symbol == NULL) {
        ok = false;
        break;
      }
      slot_type = member->symbol->type;
      ConstexprActivateUnionMember(object, member);
    } else if (is_designated_entry &&
               TypeIsStructOrUnion(type) &&
               type->info.struct_info != NULL &&
               type->info.struct_info->is_union &&
               entry != NULL && entry->op == AST_OP(designated_init)) {
      DesignatedInitializerASTNode* designated =
          (DesignatedInitializerASTNode*)entry;
      Designator* designator = designated->designators->value.p[0];
      StructMember* member = ConstexprDesignatorMember(type, designator);
      if (member != NULL && member->symbol != NULL) {
        slot_type = member->symbol->type;
        ConstexprActivateUnionMember(object, member);
      }
    }
    if (!is_designated_entry && TypeIsStructOrUnion(slot_type) &&
        entry_init != NULL && entry_init->op == AST_OP(expr_init)) {
      ExpressionInitializerASTNode* expression_initializer =
          (ExpressionInitializerASTNode*)entry_init;
      if (expression_initializer->expr != NULL &&
          expression_initializer->expr->type == NULL) {
        expression_initializer->expr =
            AnalyzeExpression(expression_initializer->expr);
        if (expression_initializer->expr != NULL) {
          expression_initializer->expr->parent = entry_init;
          expression_initializer->expr->child_id = 0;
        }
      }
    }
    // Brace elision: `struct { Inner in; T e[N]; } x = {a, b, c}` initializes
    // the elements of `in` and then of `e`, not separate members.  A braced
    // element list (`e{...}`) is left for the recursive initializer.
    if (!is_designated_entry &&
        ConstexprEntryElidesBraces(slot_type, entry_init)) {
      size_t next = i;
      if (!ConstexprEvaluateElidedInitializer(ctx, slot_type,
                                              braced->initializers, &next,
                                              slot)) {
        ok = false;
        break;
      }
      if (slot_index < slot_count) {
        BitSetInsert(&initialized, slot_index);
      }
      next_index = slot_index + 1;
      i = next - 1;
      continue;
    }
    if (!EvaluateConstexprInitializer(ctx, slot_type, entry_init, slot)) {
      if (!is_designated_entry && TypeIsStructOrUnion(slot_type) &&
          slot_type->info.struct_info != NULL &&
          !slot_type->info.struct_info->is_union && entry_init != NULL &&
          entry_init->op != AST_OP(braced_init) &&
          entry_init->op != AST_OP(designated_init)) {
        if (!slot->is_object || slot->object == NULL) {
          slot->is_object = true;
          slot->is_address = false;
          slot->is_floating = false;
          slot->ivalue = 0;
          slot->fvalue = 0;
          slot->object = NewConstexprObject(
              ctx, slot_type, ConstexprObjectSlotCount(slot_type));
          if (slot->object == NULL ||
              !ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object)) {
            ok = false;
            break;
          }
        }
        TypeRecord* member_type = ConstexprObjectSlotType(slot_type, 0);
        ConstexprValue* member_slot = ConstexprObjectSlot(slot->object, 0);
        if (member_type == NULL || member_slot == NULL ||
            !EvaluateConstexprInitializer(ctx, member_type, entry_init,
                                          member_slot)) {
          ok = false;
          break;
        }
      } else {
        ok = false;
        break;
      }
    }
    ConstexprTruncateBitFieldSlot(ConstexprSlotMember(type, slot_index), slot);
    if (slot_index < slot_count) {
      BitSetInsert(&initialized, slot_index);
    }
    next_index = slot_index + 1;
  }
  if (ok) {
    ok = ApplyConstexprDefaultMemberInitializers(
        ctx, type, object, &initialized, slot_count);
  }
  if (ok && TypeIsFixedArray(type) && !sparse_lifetime_initializer) {
    for (size_t i = 0; ok && i < slot_count; i++) {
      if (BitSetContains(&initialized, i)) {
        continue;
      }
      ConstexprValue* slot = ConstexprObjectSlot(object, i);
      if (slot != NULL && !slot->is_object &&
          (TypeIsFixedArray(type->next) || TypeIsStructOrUnion(type->next))) {
        *slot = (ConstexprValue){
            .is_object = true,
            .object = NewConstexprObject(ctx, type->next,
                                         ConstexprObjectSlotCount(type->next))};
        ok = TypeIsFixedArray(type->next) ||
             ConstexprMaterializeBaseSubobjectSlots(ctx, slot->object);
      }
      ok = ok && ConstexprValueInitializeAggregateSlot(ctx, type->next, slot);
    }
  }
  if (ok) {
    ok = ApplyConstexprDesignatedBaseDefaultInitializers(
        ctx, type, object, braced);
  }
  BitSetDestruct(&initialized);
  if (ok && TypeIsStructOrUnion(type) && type->info.struct_info != NULL &&
      !type->info.struct_info->is_union) {
    ok = ConstexprMaterializeBaseSubobjectSlots(ctx, object);
    if (ok && !type->info.struct_info->is_aggregate &&
        !BracedInitializerHasDesignatedEntry(braced)) {
      ok = ConstexprRunDefaultConstructor(ctx, type, object);
    }
  }
  return ok;
}

static bool ConstexprValuePermittedInTemplateArgument(ConstexprValue* value);

static bool ConstexprObjectPermittedInTemplateArgument(ConstexprObject* object) {
  if (object == NULL) {
    return false;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    if (!ConstexprValuePermittedInTemplateArgument(object->slots.value.p[i])) {
      return false;
    }
  }
  return true;
}

static bool ConstexprValuePermittedInTemplateArgument(ConstexprValue* value) {
  if (value == NULL) {
    return true;
  }
  if (value->is_object) {
    return ConstexprObjectPermittedInTemplateArgument(value->object);
  }
  if (!value->is_address) {
    return true;
  }
  if (value->heap_block != NULL) {
    return false;
  }
  if (value->address_binding != NULL) {
    Symbol* symbol = value->address_binding->symbol;
    return symbol != NULL && !symbol->flags.is_temp &&
           !symbol->flags.is_argument &&
           !StorageIs(symbol->storage, STO(auto)) &&
           !StorageIs(symbol->storage, STO(register));
  }
  if (value->address_object != NULL) {
    return false;
  }
  return value->address_slot == NULL && value->address_index == 0;
}

static ASTNode* ConstexprObjectInitializerForExpressionImpl(
    TypeRecord* type, ASTNode* expression, bool template_argument) {
  if (type == NULL || expression == NULL ||
      (!TypeIsFixedArray(type) && !TypeIsStructOrUnion(type))) {
    return NULL;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  if (template_argument) {
    template_argument_object_evaluation_depth++;
  }
  ConstexprValue value = {0};
  bool ok = EvaluateConstexprInitializer(&ctx, type, expression, &value) &&
            value.is_object && value.object != NULL &&
            (!template_argument ||
             ConstexprObjectPermittedInTemplateArgument(value.object));
  if (template_argument) {
    template_argument_object_evaluation_depth--;
  }
  ASTNode* initializer = NULL;
  if (ok) {
    bool saved = ConstexprImageBegin();
    initializer = ConstexprImageEnd(
        ConstexprValueInitializer(&value, type, expression->location,
                                  template_argument, NULL, NULL),
        saved);
  }
  ConstEvalContextDestruct(&ctx);
  return initializer;
}

static ASTNode* ConstexprInitializerScalarExpression(ASTNode* initializer) {
  while (initializer != NULL) {
    if (initializer->op == AST_OP(expr_init)) {
      initializer = ((ExpressionInitializerASTNode*)initializer)->expr;
    } else if (initializer->op == AST_OP(designated_init)) {
      initializer = ((DesignatedInitializerASTNode*)initializer)->init;
    } else {
      break;
    }
  }
  return initializer;
}

static bool EvaluateScalarFloatingConstant(ASTNode* expression,
                                           double* result) {
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  bool ok =
      EvaluateFloatingPointExpressionInContext(&ctx, expression, result);
  ConstEvalContextDestruct(&ctx);
  return ok;
}

static bool EvaluateComplexConstantExpression(TypeRecord* type,
                                              ASTNode* expression,
                                              double* real,
                                              double* imaginary) {
  if (!TypeIsComplex(expression->type)) {
    *imaginary = 0.0;
    return EvaluateScalarFloatingConstant(expression, real);
  }
  if (expression->op == AST_OP(cast)) {
    if (((CastASTNode*)expression)->kind == kCastBit) {
      return false;
    }
    return EvaluateComplexConstantExpression(
        type, ((CastASTNode*)expression)->expr, real, imaginary);
  }
  if (expression->op == AST_OP(uplus) ||
      expression->op == AST_OP(uminus)) {
    bool ok = EvaluateComplexConstantExpression(
        type, ((UnaryASTNode*)expression)->sub, real, imaginary);
    if (ok && expression->op == AST_OP(uminus)) {
      *real = -*real;
      *imaginary = -*imaginary;
    }
    return ok;
  }
  if (expression->op == AST_OP(compound_literal)) {
    CompoundLiteralASTNode* compound =
        (CompoundLiteralASTNode*)expression;
    if (compound->initializer == NULL ||
        compound->initializer->op != AST_OP(braced_init)) {
      return false;
    }
    *real = 0.0;
    *imaginary = 0.0;
    size_t next_component = 0;
    BracedInitializerASTNode* braced =
        (BracedInitializerASTNode*)compound->initializer;
    for (size_t i = 0; i < braced->initializers->length; i++) {
      ASTNode* initializer = braced->initializers->value.p[i];
      size_t component = next_component;
      if (initializer->op == AST_OP(designated_init)) {
        DesignatedInitializerASTNode* designated =
            (DesignatedInitializerASTNode*)initializer;
        if (designated->designators->length == 0) {
          return false;
        }
        Designator* designator = designated->designators->value.p[0];
        if (designator->designator_type != kDesignatorStruct ||
            !designator->is_resolved_member ||
            designator->value.struct_member == NULL) {
          return false;
        }
        component = designator->value.struct_member->index;
      }
      if (component > 1) {
        return false;
      }
      ASTNode* scalar =
          ConstexprInitializerScalarExpression(initializer);
      double value;
      if (scalar == NULL ||
          !EvaluateScalarFloatingConstant(scalar, &value)) {
        return false;
      }
      if (component == 0) {
        *real = value;
      } else {
        *imaginary = value;
      }
      next_component = component + 1;
    }
    return true;
  }
  if (expression->op == AST_OP(plus) ||
      expression->op == AST_OP(minus) ||
      expression->op == AST_OP(mult) ||
      expression->op == AST_OP(div)) {
    BinaryASTNode* binary = (BinaryASTNode*)expression;
    double left_real, left_imaginary, right_real, right_imaginary;
    if (!EvaluateComplexConstantExpression(
            type, binary->left, &left_real, &left_imaginary) ||
        !EvaluateComplexConstantExpression(
            type, binary->right, &right_real, &right_imaginary)) {
      return false;
    }
    switch (expression->op) {
      case AST_OP(plus):
        *real = left_real + right_real;
        *imaginary = left_imaginary + right_imaginary;
        return true;
      case AST_OP(minus):
        *real = left_real - right_real;
        *imaginary = left_imaginary - right_imaginary;
        return true;
      case AST_OP(mult):
        *real = left_real * right_real - left_imaginary * right_imaginary;
        *imaginary =
            left_real * right_imaginary + left_imaginary * right_real;
        return true;
      case AST_OP(div): {
        double denominator =
            right_real * right_real + right_imaginary * right_imaginary;
        *real = (left_real * right_real +
                 left_imaginary * right_imaginary) /
                denominator;
        *imaginary = (left_imaginary * right_real -
                      left_real * right_imaginary) /
                     denominator;
        return true;
      }
      default:
        return false;
    }
  }

  ASTNode* initializer = ConstexprObjectInitializerForExpressionImpl(
      type, expression, /*template_argument=*/false);
  if (initializer == NULL || initializer->op != AST_OP(braced_init)) {
    ASTNodeDelete(initializer);
    return false;
  }
  BracedInitializerASTNode* braced =
      (BracedInitializerASTNode*)initializer;
  bool ok = braced->initializers->length >= 2;
  if (ok) {
    ASTNode* real_expression = ConstexprInitializerScalarExpression(
        braced->initializers->value.p[0]);
    ASTNode* imaginary_expression = ConstexprInitializerScalarExpression(
        braced->initializers->value.p[1]);
    ok = real_expression != NULL && imaginary_expression != NULL &&
         EvaluateScalarFloatingConstant(real_expression, real) &&
         EvaluateScalarFloatingConstant(imaginary_expression, imaginary);
  }
  ASTNodeDelete(initializer);
  return ok;
}

ASTNode* ConstexprObjectInitializerForExpression(TypeRecord* type,
                                                 ASTNode* expression) {
  ASTNode* initializer = ConstexprObjectInitializerForExpressionImpl(
      type, expression, /*template_argument=*/false);
  if (initializer != NULL || !TypeIsComplex(type)) {
    return initializer;
  }
  double real, imaginary;
  if (!EvaluateComplexConstantExpression(
          type, expression, &real, &imaginary)) {
    return NULL;
  }
  Type element_type = TypeComplexElementType(type);
  Vector* elements = NewVector();
  VectorAppend(
      elements,
      NewRealConstantASTNode(
          real, NewTypeRecordWithSize(element_type, kQualPlain),
          expression->location));
  VectorAppend(
      elements,
      NewRealConstantASTNode(
          imaginary, NewTypeRecordWithSize(element_type, kQualPlain),
          expression->location));
  return NewBracedInitializerASTNode(elements, type, expression->location);
}

ASTNode* ConstexprTemplateArgumentObjectInitializerForExpression(
    TypeRecord* type, ASTNode* expression) {
  return ConstexprObjectInitializerForExpressionImpl(
      type, expression, /*template_argument=*/true);
}

static bool ConstexprObjectsTemplateArgumentEquivalent(ConstexprObject* left,
                                                       ConstexprObject* right);

static bool ConstexprCharArrayEqualsCString(ConstexprObject* object,
                                            const char* text) {
  if (object == NULL || text == NULL || !TypeIsFixedArray(object->type) ||
      object->type->next == NULL || !TypeIsCharFamily(object->type->next)) {
    return false;
  }
  size_t i = 0;
  for (; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    unsigned char expected = slot != NULL ? (unsigned char)slot->ivalue : 0;
    if (expected != (unsigned char)text[i]) {
      return false;
    }
    if (expected == 0) {
      return true;
    }
  }
  return text[i] == '\0';
}

static bool ConstexprCharArraysEqual(ConstexprObject* left,
                                     ConstexprObject* right) {
  if (left == NULL || right == NULL || !TypeIsFixedArray(left->type) ||
      !TypeIsFixedArray(right->type) || left->type->next == NULL ||
      right->type->next == NULL || !TypeIsCharFamily(left->type->next) ||
      !TypeIsCharFamily(right->type->next)) {
    return false;
  }
  size_t length =
      left->slots.length < right->slots.length ? left->slots.length
                                               : right->slots.length;
  for (size_t i = 0; i < length; i++) {
    ConstexprValue* left_slot = left->slots.value.p[i];
    ConstexprValue* right_slot = right->slots.value.p[i];
    int64_t left_value = left_slot != NULL ? left_slot->ivalue : 0;
    int64_t right_value = right_slot != NULL ? right_slot->ivalue : 0;
    if (left_value != right_value) {
      return false;
    }
    if (left_value == 0) {
      return true;
    }
  }
  return true;
}

static ConstexprObject* ConstexprValueStringObject(ConstexprValue* value) {
  return value != NULL && value->is_address ? value->address_object : NULL;
}

static const char* ConstexprValueRawCString(ConstexprValue* value) {
  if (value == NULL || value->is_object || value->is_address ||
      value->is_floating || value->ivalue == 0) {
    return NULL;
  }
  return ConstexprPCodeCStringAt((uint64_t)value->ivalue);
}

static bool ConstexprStringPointerValuesEquivalent(ConstexprValue* left,
                                                   ConstexprValue* right) {
  ConstexprObject* left_object = ConstexprValueStringObject(left);
  ConstexprObject* right_object = ConstexprValueStringObject(right);
  const char* left_text = ConstexprValueRawCString(left);
  const char* right_text = ConstexprValueRawCString(right);
  if (left_object != NULL && right_object != NULL) {
    return ConstexprCharArraysEqual(left_object, right_object);
  }
  if (left_object != NULL && right_text != NULL) {
    return ConstexprCharArrayEqualsCString(left_object, right_text);
  }
  if (right_object != NULL && left_text != NULL) {
    return ConstexprCharArrayEqualsCString(right_object, left_text);
  }
  if (left_text != NULL && right_text != NULL) {
    return strcmp(left_text, right_text) == 0;
  }
  return false;
}

static bool ConstexprValuesTemplateArgumentEquivalent(ConstexprValue* left,
                                                      ConstexprValue* right) {
  if (left == NULL || right == NULL) {
    return left == right;
  }
  if (left->state != right->state) {
    return false;
  }
  if (left->is_object || right->is_object) {
    return left->is_object == right->is_object &&
           ConstexprObjectsTemplateArgumentEquivalent(left->object,
                                                      right->object);
  }
  if (ConstexprStringPointerValuesEquivalent(left, right)) {
    return true;
  }
  if (left->is_address != right->is_address) {
    // P-code results hold a null pointer as plain zero.
    ConstexprValue* address = left->is_address ? left : right;
    ConstexprValue* scalar = left->is_address ? right : left;
    return !scalar->is_object && !scalar->is_floating && scalar->ivalue == 0 &&
           address->ivalue == 0 && address->address_binding == NULL &&
           address->address_slot == NULL && address->address_object == NULL &&
           address->heap_block == NULL;
  }
  if (left->is_address || right->is_address) {
    if (left->is_address != right->is_address) {
      return false;
    }
    Symbol* left_symbol = NULL;
    Symbol* right_symbol = NULL;
    size_t left_offset = 0;
    size_t right_offset = 0;
    ConstexprStaticAddressIdentity(left, equivalence_left_root, &left_symbol,
                                   &left_offset);
    ConstexprStaticAddressIdentity(right, equivalence_right_root,
                                   &right_symbol, &right_offset);
    if (left_symbol != NULL || right_symbol != NULL) {
      return left_symbol == right_symbol && left_offset == right_offset;
    }
    if (left->address_index != right->address_index ||
        left->heap_index != right->heap_index) {
      return false;
    }
    if (left->address_binding != NULL || right->address_binding != NULL) {
      return left->address_binding != NULL && right->address_binding != NULL &&
             left->address_binding->symbol == right->address_binding->symbol;
    }
    if (equivalence_left_root != NULL) {
      ConstexprValue left_address = ConstexprResolveForwardedAddress(*left);
      ConstexprValue right_address = ConstexprResolveForwardedAddress(*right);
      ConstexprCanonicalizeAddressValue(&left_address);
      ConstexprCanonicalizeAddressValue(&right_address);
      if (left_address.address_object == equivalence_left_root ||
          right_address.address_object == equivalence_right_root) {
        return left_address.address_object == equivalence_left_root &&
               right_address.address_object == equivalence_right_root &&
               left_address.address_index == right_address.address_index;
      }
    }
    if (left->address_object != NULL || right->address_object != NULL) {
      return left->address_object == right->address_object;
    }
    return left->address_slot == right->address_slot &&
           left->heap_block == right->heap_block;
  }
  if (left->is_floating || right->is_floating) {
    return left->is_floating == right->is_floating &&
           memcmp(&left->fvalue, &right->fvalue, sizeof(left->fvalue)) == 0;
  }
  return left->ivalue == right->ivalue;
}

static bool ConstexprObjectHasData(ConstexprObject* object) {
  if (object == NULL) {
    return false;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot == NULL || slot->lifetime_ended) {
      continue;
    }
    if (slot->is_object) {
      if (ConstexprObjectHasData(slot->object)) {
        return true;
      }
      continue;
    }
    if (slot->is_address) {
      return true;
    }
    if (slot->is_floating) {
      if (slot->fvalue != 0.0) {
        return true;
      }
      continue;
    }
    if (slot->ivalue != 0) {
      return true;
    }
  }
  return false;
}

static bool ConstexprObjectsTemplateArgumentEquivalent(ConstexprObject* left,
                                                       ConstexprObject* right) {
  if (left == NULL || right == NULL) {
    return left == right;
  }
  if (!TypeEqualIgnoringTopLevelQualifierMask(left->type, right->type,
                                              kQualConst | kQualVolatile) ||
      left->active_union_member != right->active_union_member) {
    return false;
  }
  // Empty classes (and empty-base adaptors such as ranges::views::all) can
  // have a different slot layout in the AST and pcode evaluators.  With no
  // stored data the objects are equivalent regardless of that modeling.
  if (!ConstexprObjectHasData(left) && !ConstexprObjectHasData(right)) {
    return true;
  }
  if (left->slots.length != right->slots.length) {
    return false;
  }
  for (size_t i = 0; i < left->slots.length; i++) {
    ConstexprValue* left_slot = left->slots.value.p[i];
    ConstexprValue* right_slot = right->slots.value.p[i];
    if (left_slot != NULL && right_slot != NULL &&
        (left_slot->lifetime_ended || right_slot->lifetime_ended)) {
      if (left_slot->lifetime_ended != right_slot->lifetime_ended) {
        return false;
      }
      continue;
    }
    if (!ConstexprValuesTemplateArgumentEquivalent(left->slots.value.p[i],
                                                   right->slots.value.p[i])) {
      return false;
    }
  }
  return true;
}

bool ConstexprObjectInitializersEquivalent(TypeRecord* type, ASTNode* left,
                                           ASTNode* right) {
  if (type == NULL || left == NULL || right == NULL) {
    return left == right;
  }
  ConstEvalContext left_context;
  ConstEvalContext right_context;
  ConstEvalContextInit(&left_context);
  ConstEvalContextInit(&right_context);
  ConstexprValue left_value = {0};
  ConstexprValue right_value = {0};
  bool equivalent =
      EvaluateConstexprInitializer(&left_context, type, left, &left_value) &&
      EvaluateConstexprInitializer(&right_context, type, right, &right_value) &&
      left_value.is_object && right_value.is_object &&
      ConstexprObjectsTemplateArgumentEquivalent(left_value.object,
                                                 right_value.object);
  ConstEvalContextDestruct(&left_context);
  ConstEvalContextDestruct(&right_context);
  return equivalent;
}

static void AppendConstexprTemplateArgumentValueKey(ConstexprValue* value,
                                                    String* result);

static void AppendConstexprTemplateArgumentObjectKey(ConstexprObject* object,
                                                     String* result) {
  StringAppendChar(result, '{');
  if (object != NULL) {
    StringPrintf(
        result, "T%016llxU%lld:",
        (unsigned long long)TypeRecordSemanticIdentityHash(object->type),
        object->active_union_member != NULL
            ? (long long)object->active_union_member->index : -1LL);
    for (size_t i = 0; i < object->slots.length; i++) {
      if (i != 0) {
        StringAppendChar(result, ',');
      }
      ConstexprValue* slot = object->slots.value.p[i];
      if (slot != NULL && slot->lifetime_ended) {
        StringAppend(result, "X");
      } else {
        AppendConstexprTemplateArgumentValueKey(slot, result);
      }
    }
  }
  StringAppendChar(result, '}');
}

static void AppendConstexprTemplateArgumentValueKey(ConstexprValue* value,
                                                    String* result) {
  if (value == NULL) {
    StringAppend(result, "?");
  } else {
    StringPrintf(result, "S%d;", (int)value->state);
    if (value->is_object) {
    AppendConstexprTemplateArgumentObjectKey(value->object, result);
  } else if (value->is_address) {
    StringAppend(result, "A");
    if (value->address_binding != NULL &&
        value->address_binding->symbol != NULL) {
      Symbol* symbol = value->address_binding->symbol;
      if (SymbolHasAsmName(symbol)) {
        StringAppend(result, SymbolAsmName(symbol));
      } else {
        StringAppendString(result, &symbol->name);
      }
    } else {
      StringAppend(result, "-");
    }
    StringPrintf(result, ":%d:%lld", value->heap_index,
                 (long long)value->address_index);
    if (value->address_object != NULL) {
      StringPrintf(
          result, ":O%016llx",
          (unsigned long long)TypeRecordSemanticIdentityHash(
              value->address_object->type));
    } else if (value->address_slot != NULL) {
      StringAppend(result, ":S");
    }
  } else if (value->is_floating) {
    unsigned char bytes[sizeof(value->fvalue)];
    memcpy(bytes, &value->fvalue, sizeof(bytes));
    StringAppendChar(result, 'F');
    for (size_t i = 0; i < sizeof(bytes); i++) {
      StringPrintf(result, "%02x", bytes[i]);
    }
  } else {
    StringPrintf(result, "I%lld", (long long)value->ivalue);
  }
  }
}

bool ConstexprObjectInitializerTemplateKey(TypeRecord* type, ASTNode* expression,
                                           String* result) {
  if (type == NULL || expression == NULL || result == NULL) {
    return false;
  }
  ConstEvalContext context;
  ConstEvalContextInit(&context);
  ConstexprValue value = {0};
  bool ok = EvaluateConstexprInitializer(&context, type, expression, &value) &&
            value.is_object;
  if (ok) {
    AppendConstexprTemplateArgumentObjectKey(value.object, result);
  }
  ConstEvalContextDestruct(&context);
  return ok;
}

static ConstexprObject* ConstexprVirtualMemberRootObject(
    ConstEvalContext* ctx, ASTNode* node, StructMember* member) {
  if (node == NULL) {
    return NULL;
  }
  if (node->op == AST_OP(address)) {
    ASTNode* target = ((UnaryASTNode*)node)->sub;
    ConstexprValue value = {0};
    if (target != NULL &&
        EvaluateConstexprObjectAccess(ctx, target, &value) &&
        value.object != NULL &&
        ConstexprObjectForMember(value.object, member) != NULL) {
      return value.object;
    }
  }
  if (node->op == AST_OP(cast)) {
    return ConstexprVirtualMemberRootObject(
        ctx, ((CastASTNode*)node)->expr, member);
  }
  if (node->op == AST_OP(ptr_scale)) {
    return ConstexprVirtualMemberRootObject(
        ctx, ((PtrScaleASTNode*)node)->expr, member);
  }
  if (node->op == AST_OP(expr_init)) {
    return ConstexprVirtualMemberRootObject(
        ctx, ((ExpressionInitializerASTNode*)node)->expr, member);
  }
  ASTNodeShape shape = ASTNodeGetShape(node);
  if (shape == kASTShapeBinary) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    ConstexprObject* object =
        ConstexprVirtualMemberRootObject(ctx, binary->left, member);
    return object != NULL
               ? object
               : ConstexprVirtualMemberRootObject(ctx, binary->right, member);
  }
  if (shape == kASTShapeUnary) {
    return ConstexprVirtualMemberRootObject(
        ctx, ((UnaryASTNode*)node)->sub, member);
  }
  if (shape == kASTShapeVector) {
    VectorASTNode* vector = (VectorASTNode*)node;
    ConstexprObject* object =
        ConstexprVirtualMemberRootObject(ctx, vector->left, member);
    for (size_t i = 0;
         object == NULL && vector->children != NULL &&
         i < vector->children->length;
         i++) {
      object = ConstexprVirtualMemberRootObject(
          ctx, vector->children->value.p[i], member);
    }
    return object;
  }
  return NULL;
}

bool EvaluateConstexprObjectAccess(ConstEvalContext* ctx,
                                          ASTNode* node,
                                          ConstexprValue* result) {
  // Leave a defined value on every path out of here: a caller that keeps
  // reading after a false return, to follow an address chain for instance,
  // would otherwise see whatever it declared the value with.
  *result = (ConstexprValue){0};
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(comma) && node->type != NULL &&
      (TypeIsStructOrUnion(node->type) || TypeIsFixedArray(node->type))) {
    return EvaluateConstexprObjectExpressionInitializer(ctx, node->type, node,
                                                        result);
  }
  if (ConstexprIsStringLiteral(node)) {
    TypeRecord* type = node->type;
    if (type != NULL && TypeIsPointer(type)) {
      type = type->next;
    }
    ConstexprObject* object = ConstexprStringObject(ctx, node, type);
    if (object == NULL) {
      return false;
    }
    *result = (ConstexprValue){.is_object = true, .object = object};
    return true;
  }
  if (node->op == AST_OP(call)) {
    // A constexpr function, operator, or conversion that returns a class or
    // array by value produces an object we can subsequently access members of
    // (e.g. `make().field` or `widen(x) < 0`, where `< 0` is a member operator
    // whose receiver is the by-value result of `widen`).
    ConstexprValue value;
    if (EvaluateConstexprCall(ctx, node, &value)) {
      if (node->type != NULL && TypeContainsReflection(node->type) &&
          !value.is_object) {
        *result = value;
        return true;
      }
      if (value.is_object && value.object != NULL) {
        *result = value;
        return true;
      }
      // A call returning a class or array by reference yields the referent's
      // address.
      if (value.is_address && node->type != NULL &&
          (TypeIsStructOrUnion(node->type) || TypeIsFixedArray(node->type))) {
        ConstexprValue referent;
        // The address names the class object.  Reading its first slot would
        // be the first base or member, not the object the reference returns.
        if (!ConstexprDereferencePointee(value, node->type,
                                         /*designate_only=*/true, &referent) ||
            !referent.is_object || referent.object == NULL) {
          return false;
        }
        if (referent.object->lifetime_ended) {
          ReportConstexprPlacementFailure(
              node,
              "read of object outside its lifetime in constant expression");
          return false;
        }
        *result = referent;
        return true;
      }
    }
    if (node->type != NULL && TypeIsStructOrUnion(node->type)) {
      ConstexprObject* object =
          NewConstexprObject(ctx, node->type,
                             ConstexprObjectSlotCount(node->type));
      if (object != NULL &&
          EvaluateConstexprConstructorCallForObject(ctx, node, object)) {
        *result = (ConstexprValue){.is_object = true, .object = object};
        return true;
      }
    }
    return false;
  }
  if (node->op == AST_OP(compound_literal)) {
    // A materialized aggregate temporary, e.g. the `S{...}` receiver of a member
    // call.  Build its object from the compound literal's braced initializer.
    if (node->type == NULL ||
        (!TypeIsStructOrUnion(node->type) && !TypeIsFixedArray(node->type))) {
      return false;
    }
    if (!EvaluateConstexprInitializer(ctx, node->type, node, result) ||
        !result->is_object || result->object == NULL) {
      return false;
    }
    // The full-expression's cleanup destroys this temporary by name.
    ASTNode* literal_sym = ((CompoundLiteralASTNode*)node)->sym;
    if (literal_sym != NULL && literal_sym->op == AST_OP(identifier)) {
      ConstexprRecordTemporary(ctx, ((IdentifierASTNode*)literal_sym)->symbol,
                               result->object);
    }
    return true;
  }
  if (node->op == AST_OP(cast)) {
    // A cast to a class/array type is transparent for object access: any
    // user-defined conversion has already been spliced onto the operand (which
    // therefore already has the target object type), e.g. `(W)s` becomes a cast
    // wrapping the `s.operator W()` call.  Read the object off the operand.
    if (node->type == NULL ||
        (!TypeIsStructOrUnion(node->type) && !TypeIsFixedArray(node->type))) {
      return false;
    }
    if (((CastASTNode*)node)->kind == kCastBit) {
      return ConstexprEvaluateBitCast(ctx, node, result);
    }
    ASTNode* operand = ((CastASTNode*)node)->expr;
    if (EvaluateConstexprObjectAccess(ctx, operand, result)) {
      return true;
    }
    if (operand != NULL &&
        EvaluateConstexprConvertingConstruction(
            ctx, operand, node->type, /*allow_explicit=*/true, result)) {
      return true;
    }
    return operand != NULL &&
           EvaluateConstexprValue(ctx, operand, node->type, result) &&
           result->is_object && result->object != NULL;
  }
  if (node->op == AST_OP(spaceship)) {
    // The built-in three-way comparison of scalar operands yields a comparison
    // category temporary (strong_ordering / partial_ordering, etc.).  Codegen
    // stores the ordering value straight into the single `_v` member; mirror
    // that here so that e.g. `(a <=> b) < 0` and `std::is_lt(a <=> b)` are
    // constant expressions.  Encoding: less = -1, equal = 0, greater = 1,
    // unordered = 2 (see <compare>).
    BinaryASTNode* cmp = (BinaryASTNode*)node;
    if (node->type == NULL || !TypeIsStructOrUnion(node->type) ||
        cmp->left == NULL || cmp->right == NULL) {
      return false;
    }
    int64_t v;
    if (TypeIsFloatingPoint(cmp->left->type) ||
        TypeIsFloatingPoint(cmp->right->type)) {
      double a, b;
      if (!EvaluateFloatingPointExpressionInContext(ctx, cmp->left, &a) ||
          !EvaluateFloatingPointExpressionInContext(ctx, cmp->right, &b)) {
        return false;
      }
      v = a < b ? -1 : a > b ? 1 : a == b ? 0 : 2;
    } else {
      int64_t a, b;
      if (!EvaluateIntegerExpressionInContext(ctx, cmp->left, &a) ||
          !EvaluateIntegerExpressionInContext(ctx, cmp->right, &b)) {
        return false;
      }
      if (TypeIsUnsigned(cmp->left->type) || TypeIsUnsigned(cmp->right->type)) {
        uint64_t ua = (uint64_t)a;
        uint64_t ub = (uint64_t)b;
        v = ua < ub ? -1 : ua > ub ? 1 : 0;
      } else {
        v = a < b ? -1 : a > b ? 1 : 0;
      }
    }
    ConstexprObject* object =
        NewConstexprObject(ctx, node->type, ConstexprObjectSlotCount(node->type));
    ConstexprValue* slot = ConstexprObjectSlot(object, 0);
    if (slot == NULL) {
      return false;
    }
    slot->is_object = false;
    slot->is_address = false;
    slot->is_floating = false;
    slot->ivalue = v;
    slot->fvalue = 0;
    slot->object = NULL;
    *result = (ConstexprValue){.is_object = true};
    result->object = object;
    return true;
  }
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    ConstexprBinding* binding = FindConstexprBinding(ctx, id->symbol);
    bool static_reference =
        binding == NULL &&
        ConstexprIsConstantInitializedReference(id->symbol);
    if (binding == NULL && id->symbol != NULL &&
        (static_reference ||
         ConstexprReferenceUsableInCurrentFunction(id->symbol)) &&
        TypeIsReference(id->symbol->type) &&
        SymbolExtraOf(id->symbol)->constexpr_initializer != NULL) {
      ConstexprValue address = {0};
      bool ok;
      if (static_reference) {
        ok = ConstexprStaticReferenceTarget(ctx, id->symbol, &address);
      } else {
        symbolic_constexpr_reference_depth++;
        ok = EvaluateConstexprAddressValue(
            ctx,
            ConstexprInitializerExpression(
                SymbolExtraOf(id->symbol)->constexpr_initializer),
            &address);
        symbolic_constexpr_reference_depth--;
      }
      if (!ok ||
          (address.address_binding != NULL &&
           address.address_binding->symbol != NULL &&
           !address.address_binding->symbol->flags.value_set)) {
        return false;
      }
      while (address.is_address) {
        ConstexprValue dereferenced;
        if (!ConstexprDereferenceAddress(address, &dereferenced)) {
          return false;
        }
        address = dereferenced;
      }
      *result = address;
      return true;
    }
    if (binding == NULL && id->symbol != NULL &&
        CompilerSymbolIsMetaPromotedStatic(id->symbol)) {
      ConstexprEnsureMetaPromotedStaticObject(id->symbol);
    }
    if (binding == NULL && id->symbol != NULL &&
        TypeIsFixedArray(id->symbol->type) &&
        SymbolExtraOf(id->symbol)->constexpr_initializer != NULL &&
        (CompilerSymbolIsMetaPromotedStatic(id->symbol) ||
         !id->symbol->flags.value_set)) {
      ConstexprEvaluateObjectConstantForSymbol(
          id->symbol, SymbolExtraOf(id->symbol)->constexpr_initializer);
    }
    if (binding == NULL && id->symbol != NULL && !id->symbol->flags.value_set &&
        SymbolExtraOf(id->symbol)->constexpr_initializer != NULL &&
        TypeIsStructOrUnion(id->symbol->type)) {
      ConstexprEvaluateObjectConstantForSymbol(
          id->symbol, SymbolExtraOf(id->symbol)->constexpr_initializer);
    }
    if (binding == NULL && id->symbol != NULL &&
        id->symbol->flags.value_set &&
        (TypeIsFixedArray(id->symbol->type) ||
         TypeIsStructOrUnion(id->symbol->type))) {
      *result = (ConstexprValue){.is_object = true};
      result->object = id->symbol->value.other;
      if (result->object != NULL && result->object->lifetime_ended) {
        ReportConstexprPlacementFailure(
            node, "read of object outside its lifetime in constant expression");
        return false;
      }
      return result->object != NULL;
    }
    if (binding == NULL) {
      return false;
    }
    ConstexprValue bound = {
        .is_object = binding->object != NULL,
        .is_address = binding->is_address,
        .object = binding->object,
        .address_binding = binding->address_binding,
        .address_slot = binding->address_slot,
    };
    if (id->symbol != NULL && TypeIsReference(id->symbol->type)) {
      bound.address_object = binding->address_object;
      bound.address_index = binding->address_index;
      bound.heap_block = binding->heap_block;
      bound.heap_index = binding->heap_index;
    }
    // References can be forwarded through several constexpr calls, forming a
    // chain such as `d -> other -> lhs -> temporary`. Follow the complete
    // chain rather than only one address_binding edge.
    while (bound.is_address) {
      ConstexprValue dereferenced;
      if (!ConstexprDereferenceAddress(bound, &dereferenced)) {
        return false;
      }
      bound = dereferenced;
    }
    ConstexprObject* bound_object = bound.object;
    if (bound_object != NULL && bound_object->lifetime_ended) {
      ReportConstexprPlacementFailure(
          node, "read of object outside its lifetime in constant expression");
      return false;
    }
    if (bound_object == NULL) {
      return false;
    }
    *result = (ConstexprValue){.is_object = true};
    result->object = bound_object;
    return true;
  }
  if (node->op == AST_OP(subscript) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* subscript = (BinaryASTNode*)node;
    ConstexprValue object_value;
    int64_t index;
    if (!EvaluateIntegerExpressionInContext(ctx, subscript->right, &index)) {
      return false;
    }
    ConstexprValue* slot = NULL;
    if (EvaluateConstexprObjectAccess(ctx, subscript->left, &object_value) &&
        object_value.object != NULL) {
      if (index < 0) {
        return false;
      }
      slot = ConstexprObjectSlot(object_value.object, (size_t)index);
    } else {
      ConstexprValue address;
      if (!EvaluateConstexprAddressValue(ctx, subscript->left, &address) ||
          index < 0) {
        return false;
      }
      if (address.heap_block != NULL) {
        size_t element_size =
            node->type != NULL && node->type->size > 0
                ? (size_t)node->type->size : 1;
        if ((uint64_t)index > SIZE_MAX / element_size) {
          return false;
        }
        size_t byte_offset = (size_t)index * element_size;
        if (byte_offset > SIZE_MAX - address.heap_index) {
          return false;
        }
        address.heap_index += byte_offset;
        return ConstexprValueFromHeapAddress(ctx, address, node->type, result);
      }
      if (address.address_object == NULL ||
          (uint64_t)index > SIZE_MAX - address.address_index) {
        return false;
      }
      slot = ConstexprObjectSlot(address.address_object,
                                 address.address_index + (size_t)index);
    }
    if (slot == NULL) {
      return false;
    }
    if (slot->lifetime_ended) {
      ReportConstexprPlacementFailure(
          node, "read of object outside its lifetime in constant expression");
      return false;
    }
    *result = *slot;
    return true;
  }
  if (node->op == AST_OP(dot) || node->op == AST_OP(arrow)) {
    BinaryASTNode* member_access = (BinaryASTNode*)node;
    if (member_access->right == NULL ||
        member_access->right->op != AST_OP(structmember)) {
      return false;
    }
    ConstexprValue object_value;
    StructMemberASTNode* member_node =
        (StructMemberASTNode*)member_access->right;
    if (member_node->member == NULL) {
      return false;
    }
    // `MakeI<long>().value` names the static member, not a slot of the
    // (possibly empty) object.
    if (member_node->member->is_static &&
        !member_node->member->is_member_function &&
        member_node->member->symbol != NULL) {
      ASTNode* named = NewIdentifierASTNode(member_node->member->symbol,
                                            node->location);
      named->value_category = kValueCategoryLvalue;
      return EvaluateConstexprValue(ctx, named,
                                    member_node->member->symbol->type, result);
    }
    bool have_object = false;
    if (node->op == AST_OP(arrow)) {
      ConstexprValue address = {0};
      TypeRecord* pointer_type = member_access->left != NULL
                                     ? member_access->left->type : NULL;
      have_object =
          EvaluateConstexprAddressValue(ctx, member_access->left, &address) &&
          ConstexprDereferencePointee(
              address,
              pointer_type != NULL && TypeIsPointer(pointer_type)
                  ? pointer_type->next : NULL,
              /*designate_only=*/false, &object_value) &&
          object_value.object != NULL;
    }
    if (!have_object) {
      have_object =
          EvaluateConstexprObjectAccess(ctx, member_access->left,
                                        &object_value) &&
          object_value.object != NULL;
    }
    if (!have_object) {
      object_value = (ConstexprValue){
          .is_object = true,
          .object = ConstexprVirtualMemberRootObject(
              ctx, member_access->left, member_node->member),
      };
      if (object_value.object == NULL) {
        return false;
      }
    }
    if (!ConstexprObjectHasDirectMemberNamed(object_value.object,
                                             member_node->member)) {
      ConstexprObject* member_object =
          ConstexprObjectForMember(object_value.object, member_node->member);
      if (member_object != NULL) {
        object_value.object = member_object;
      }
    }
    StructMember* member = member_node->member;
    ConstexprResolveAnonymousMember(ctx, &object_value.object, &member,
                                    /*activate=*/false);
    if (!ConstexprUnionMemberActive(object_value.object, member)) {
      return false;
    }
    if (object_value.object->lifetime_ended) {
      ReportConstexprPlacementFailure(
          node, "read of object outside its lifetime in constant expression");
      return false;
    }
    size_t byte_offset = (size_t)member->byte_offset;
    // Union members share storage and some delayed layouts leave non-first
    // members without a byte offset.  Their active value is always slot zero.
    // Bit-fields likewise use their member slot rather than offset lookup.
    ConstexprValue* slot =
        ConstexprObjectIsUnion(object_value.object) ||
                ConstexprIsBitField(member)
            ? ConstexprObjectSlot(
                  object_value.object,
                  ConstexprMemberSlotIndex(object_value.object, member))
            : ConstexprSlotForOffset(object_value.object->type,
                                     object_value.object, byte_offset);
    if (slot == NULL) {
      return false;
    }
    if (ConstexprIsBitField(member)) {
      *result = *slot;
      ConstexprTruncateBitFieldSlot(member, result);
      return true;
    }
    TypeRecord* member_type =
        member->symbol != NULL ? member->symbol->type : NULL;
    if (member_type != NULL &&
        (TypeIsFixedArray(member_type) ||
         TypeIsStructOrUnion(member_type)) &&
        (!slot->is_object || slot->object == NULL)) {
      slot->is_object = true;
      slot->is_address = false;
      slot->object = NewConstexprObject(
          ConstexprSubobjectOwner(ctx, object_value.object), member_type,
          ConstexprObjectSlotCount(member_type));
    }
    *result = *slot;
    return true;
  }
  if (node->op == AST_OP(contents) && node->type != NULL &&
      (TypeIsStructOrUnion(node->type) || TypeIsFixedArray(node->type))) {
    ConstexprValue address;
    if (!EvaluateConstexprAddressValue(ctx, ((UnaryASTNode*)node)->sub,
                                       &address) ||
        !ConstexprDereferencePointee(address, node->type,
                                     /*designate_only=*/false, result) ||
        !result->is_object || result->object == NULL) {
      *result = (ConstexprValue){0};
      return false;
    }
    if (result->object->lifetime_ended) {
      ReportConstexprPlacementFailure(
          node, "read of object outside its lifetime in constant expression");
      *result = (ConstexprValue){0};
      return false;
    }
    return true;
  }
  return false;
}

bool ConstexprEvaluateObjectAccessAsInteger(ConstEvalContext* ctx,
                                            ASTNode* node, int64_t* result) {
  ConstexprValue value;
  return EvaluateConstexprObjectAccess(ctx, node, &value) &&
         ConstexprValueAsInteger(value, result);
}

bool ConstexprEvaluateObjectAccessAsFloating(ConstEvalContext* ctx,
                                             ASTNode* node, double* result) {
  ConstexprValue value;
  return EvaluateConstexprObjectAccess(ctx, node, &value) &&
         ConstexprValueAsFloating(value, result);
}

bool ConstexprEvaluateObjectSlotInteger(ASTNode* node, size_t slot,
                                        int64_t* result) {
  if (node == NULL || result == NULL) {
    return false;
  }
  ConstEvalContext context;
  ConstEvalContextInit(&context);
  ConstexprValue value = {0};
  bool ok = EvaluateConstexprObjectAccess(&context, node, &value) &&
            value.is_object && value.object != NULL &&
            slot < value.object->slots.length;
  if (ok) {
    ConstexprValue* member = value.object->slots.value.p[slot];
    ok = member != NULL && ConstexprValueAsInteger(*member, result);
  }
  ConstEvalContextDestruct(&context);
  return ok;
}

static bool ConstexprAccessesReferenceMember(ASTNode* node) {
  if (node == NULL ||
      (node->op != AST_OP(dot) && node->op != AST_OP(arrow)) ||
      ASTNodeGetShape(node) != kASTShapeBinary) {
    return false;
  }
  ASTNode* right = ((BinaryASTNode*)node)->right;
  StructMember* member =
      right != NULL && right->op == AST_OP(structmember)
          ? ((StructMemberASTNode*)right)->member
          : NULL;
  return member != NULL && member->symbol != NULL &&
         TypeIsReference(member->symbol->type);
}

// The slot |node| designates.  A reference member designates the object it is
// bound to, which has a slot only when that object is held by the evaluator.
static bool EvaluateConstexprObjectLValue(ConstEvalContext* ctx,
                                          ASTNode* node,
                                          ConstexprValue** slot,
                                          bool allow_object) {
  if (!EvaluateConstexprObjectLValueImpl(ctx, node, slot, allow_object)) {
    return false;
  }
  if (!ConstexprAccessesReferenceMember(node) || !(*slot)->is_address) {
    return true;
  }
  ConstexprValue target = ConstexprResolveForwardedAddress(**slot);
  ConstexprValue* bound = target.address_slot;
  if (bound == NULL && target.address_object != NULL) {
    bound = ConstexprObjectSlot(target.address_object, target.address_index);
  }
  if (bound == NULL || (!allow_object && bound->is_object)) {
    return false;
  }
  *slot = bound;
  return true;
}

static bool EvaluateConstexprObjectLValueImpl(ConstEvalContext* ctx,
                                              ASTNode* node,
                                              ConstexprValue** slot,
                                              bool allow_object) {
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    ConstexprBinding* binding = FindConstexprBinding(ctx, id->symbol);
    if (binding != NULL && binding->is_address &&
        binding->address_slot != NULL) {
      *slot = binding->address_slot;
      return allow_object || !(*slot)->is_object;
    }
    if (binding != NULL && binding->is_address &&
        binding->address_object != NULL && id->symbol != NULL &&
        TypeIsReference(id->symbol->type)) {
      *slot = ConstexprObjectSlot(binding->address_object,
                                  binding->address_index);
      return *slot != NULL && (allow_object || !(*slot)->is_object);
    }
  }
  if (node->op == AST_OP(subscript) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* subscript = (BinaryASTNode*)node;
    ConstexprValue object_value;
    int64_t index;
    if (!EvaluateIntegerExpressionInContext(ctx, subscript->right, &index)) {
      return false;
    }
    if (EvaluateConstexprObjectAccess(ctx, subscript->left, &object_value) &&
        object_value.object != NULL) {
      if (index < 0) {
        return false;
      }
      *slot = ConstexprObjectSlot(object_value.object, (size_t)index);
    } else {
      ConstexprValue address;
      if (!EvaluateConstexprAddressValue(ctx, subscript->left, &address) ||
          address.address_object == NULL || index < 0 ||
          (uint64_t)index > SIZE_MAX - address.address_index) {
        return false;
      }
      *slot = ConstexprObjectSlot(address.address_object,
                                  address.address_index + (size_t)index);
    }
    return *slot != NULL && (allow_object || !(*slot)->is_object);
  }
  if (node->op == AST_OP(contents)) {
    UnaryASTNode* contents = (UnaryASTNode*)node;
    ConstexprValue address;
    if (!EvaluateConstexprAddressValue(ctx, contents->sub, &address)) {
      return false;
    }
    if (address.address_binding != NULL) {
      return false;
    }
    ConstexprValue* pointee_slot = NULL;
    if (address.address_object != NULL) {
      pointee_slot =
          ConstexprObjectSlot(address.address_object, address.address_index);
    } else if (address.address_slot != NULL) {
      ConstexprValue* pointer_slot = address.address_slot;
      if (pointer_slot->is_address) {
        if (pointer_slot->address_binding != NULL) {
          return false;
        }
        if (pointer_slot->address_object != NULL) {
          pointee_slot = ConstexprObjectSlot(pointer_slot->address_object,
                                             pointer_slot->address_index);
        } else if (pointer_slot->address_slot != NULL) {
          pointee_slot = pointer_slot->address_slot;
        }
      } else {
        pointee_slot = pointer_slot;
      }
    }
    if (pointee_slot == NULL) {
      return false;
    }
    *slot = pointee_slot;
    return allow_object || !(*slot)->is_object;
  }
  if (node->op == AST_OP(dot) || node->op == AST_OP(arrow)) {
    BinaryASTNode* member_access = (BinaryASTNode*)node;
    if (member_access->right == NULL ||
        member_access->right->op != AST_OP(structmember)) {
      return false;
    }
    ConstexprValue object_value = {0};
    bool have_object = false;
    ASTNode* pointer = node->op == AST_OP(arrow) ? member_access->left
                       : member_access->left != NULL &&
                               member_access->left->op == AST_OP(contents)
                           ? ((UnaryASTNode*)member_access->left)->sub
                           : NULL;
    if (pointer != NULL) {
      TypeRecord* pointer_type = pointer->type;
      ConstexprValue address = {0};
      have_object =
          pointer_type != NULL && TypeIsPointer(pointer_type) &&
          EvaluateConstexprAddressValue(ctx, pointer, &address) &&
          ConstexprDereferencePointee(address, pointer_type->next,
                                      /*designate_only=*/true,
                                      &object_value) &&
          object_value.is_object && object_value.object != NULL &&
          !object_value.object->lifetime_ended;
    }
    if (!have_object &&
        (!EvaluateConstexprObjectAccess(ctx, member_access->left,
                                        &object_value) ||
         object_value.object == NULL)) {
      object_value = (ConstexprValue){
          .is_object = true,
          .object = node->op == AST_OP(dot)
                        ? ConstexprExternalObjectAt(ctx, member_access->left)
                        : NULL};
      if (object_value.object == NULL) {
        return false;
      }
    }
    StructMemberASTNode* member_node =
        (StructMemberASTNode*)member_access->right;
    if (member_node->member == NULL) {
      return false;
    }
    if (ConstexprObjectHasVirtualBases(object_value.object) ||
        !ConstexprObjectHasDirectMemberNamed(object_value.object,
                                             member_node->member)) {
      ConstexprObject* member_object =
          ConstexprObjectForMember(object_value.object, member_node->member);
      if (member_object != NULL) {
        object_value.object = member_object;
      }
    }
    StructMember* member = member_node->member;
    if (ConstexprResolveAnonymousMember(ctx, &object_value.object, &member,
                                        allow_object) &&
        object_value.object->lifetime_ended) {
      return false;
    }
    if (allow_object) {
      ConstexprActivateUnionMember(object_value.object, member);
    } else if (!ConstexprUnionMemberActive(object_value.object, member)) {
      return false;
    }
    *slot = ConstexprObjectSlot(
        object_value.object,
        ConstexprMemberSlotIndex(object_value.object, member));
    if (*slot != NULL && member->byte_offset >= 0 &&
        !ConstexprIsBitField(member)) {
      ConstexprValue* offset_slot = ConstexprSlotForOffset(
          object_value.object->type, object_value.object,
          (size_t)member->byte_offset);
      if (offset_slot != NULL) {
        *slot = offset_slot;
      }
    }
    TypeRecord* member_type =
        member->symbol != NULL ? member->symbol->type : NULL;
    if (*slot != NULL && member_type != NULL &&
        (TypeIsFixedArray(member_type) ||
         TypeIsStructOrUnion(member_type)) &&
        (!(*slot)->is_object || (*slot)->object == NULL)) {
      (*slot)->is_object = true;
      (*slot)->is_address = false;
      (*slot)->object = NewConstexprObject(
          ConstexprSubobjectOwner(ctx, object_value.object), member_type,
          ConstexprObjectSlotCount(member_type));
    }
    return *slot != NULL && (allow_object || !(*slot)->is_object);
  }
  return false;
}

// The address of a function is a constant.  Bind the function symbol so a later
// comparison sees one address per function, and so the value can be emitted as
// `&function` in a static initializer.
static bool ConstexprFunctionAddress(ConstEvalContext* ctx, Symbol* symbol,
                                     ConstexprValue* result) {
  if (ctx == NULL || result == NULL || symbol == NULL ||
      symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    return false;
  }
  // Not a context binding.  The call evaluator frees those before the caller
  // reads a returned function pointer.
  ConstexprBinding* binding = ConstexprDurableFunctionBinding(symbol);
  if (binding == NULL) {
    return false;
  }
  *result = (ConstexprValue){.is_address = true, .address_binding = binding};
  return true;
}

// The element `a[i]` designates, even when the element is a pointer.
static bool EvaluateConstexprSubscriptLocation(ConstEvalContext* ctx,
                                               ASTNode* node,
                                               bool allow_object,
                                               ConstexprValue* result) {
  BinaryASTNode* subscript = (BinaryASTNode*)node;
  ConstexprValue base;
  int64_t index;
  if (EvaluateConstexprAddressValue(ctx, subscript->left, &base) &&
      EvaluateIntegerExpressionInContext(ctx, subscript->right, &index) &&
      index >= 0) {
    base = ConstexprResolveForwardedAddress(base);
    if (base.heap_block != NULL) {
      size_t element_size =
          node->type != NULL && node->type->size > 0
              ? (size_t)node->type->size : 1;
      if ((uint64_t)index > SIZE_MAX / element_size) {
        return false;
      }
      size_t byte_offset = (size_t)index * element_size;
      if (byte_offset > SIZE_MAX - base.heap_index ||
          base.heap_index + byte_offset >= base.heap_block->size) {
        return false;
      }
      base.heap_index += byte_offset;
      *result = base;
      return true;
    }
    if (base.address_object != NULL &&
        (uint64_t)index <= SIZE_MAX - base.address_index &&
        base.address_index + (size_t)index <
            base.address_object->slots.length) {
      ConstexprValue* element = ConstexprObjectSlot(
          base.address_object, base.address_index + (size_t)index);
      if (ConstexprPointerValueIsExternal(node, element)) {
        return false;
      }
      base.address_index += (size_t)index;
      *result = base;
      return true;
    }
  }
  ConstexprValue* slot = NULL;
  if (EvaluateConstexprObjectLValue(ctx, node, &slot, allow_object) &&
      slot != NULL && !ConstexprPointerValueIsExternal(node, slot)) {
    *result = (ConstexprValue){.is_address = true, .address_slot = slot};
    return true;
  }
  return false;
}

// The static constant object |node| designates part of, as in `table.header`
// or `table.rows[2].name`, and the byte offset of that part.  The address of a
// member of such an object must be one in the object itself, not in a copy
// the evaluation made of it.
static bool ConstexprStaticConstantSubobject(ConstEvalContext* ctx,
                                             ASTNode* node, Symbol** symbol,
                                             size_t* offset) {
  if (node == NULL || template_argument_object_evaluation_depth > 0 ||
      symbolic_constexpr_reference_depth > 0) {
    return false;
  }
  if (node->op == AST_OP(identifier)) {
    Symbol* root = ((IdentifierASTNode*)node)->symbol;
    if (!ConstexprIsStaticConstantObject(root) ||
        !(TypeIsFixedArray(root->type) || TypeIsStructOrUnion(root->type))) {
      return false;
    }
    *symbol = root;
    *offset = 0;
    return true;
  }
  if (node->op == AST_OP(dot) && ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* access = (BinaryASTNode*)node;
    if (access->left == NULL || access->left->type == NULL ||
        !TypeIsStructOrUnion(access->left->type) ||
        access->right == NULL || access->right->op != AST_OP(structmember)) {
      return false;
    }
    StructMember* member = ((StructMemberASTNode*)access->right)->member;
    Struct* str = access->left->type->info.struct_info;
    bool direct_member = false;
    for (size_t i = 0; str != NULL && i < str->members.length; i++) {
      direct_member = direct_member || str->members.value.p[i] == member;
    }
    if (!direct_member || member->symbol == NULL || member->is_static ||
        member->is_mutable || member->is_bit_field || member->byte_offset < 0 ||
        TypeIsReference(member->symbol->type) || str->is_union ||
        str->virtual_bases.length != 0 ||
        !ConstexprStaticConstantSubobject(ctx, access->left, symbol,
                                          offset)) {
      return false;
    }
    *offset += (size_t)member->byte_offset;
    return true;
  }
  if (node->op == AST_OP(subscript) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* subscript = (BinaryASTNode*)node;
    int64_t index = 0;
    if (subscript->left == NULL || subscript->left->type == NULL ||
        !TypeIsFixedArray(subscript->left->type) ||
        subscript->left->type->next == NULL || node->type == NULL ||
        !ConstexprStaticConstantSubobject(ctx, subscript->left, symbol,
                                          offset) ||
        !EvaluateIntegerExpressionInContext(ctx, subscript->right, &index) ||
        index < 0 || index > subscript->left->type->info.array.size.fixed) {
      return false;
    }
    *offset += (size_t)index * (size_t)subscript->left->type->next->size;
    return true;
  }
  return false;
}

// The address of the named object that has no binding in |ctx|: a static
// object, or a symbolic target while the address itself is the result.
static bool ConstexprStaticIdentifierAddress(ConstEvalContext* ctx,
                                             Symbol* symbol,
                                             ConstexprValue* result) {
  bool static_storage =
      symbol != NULL && !symbol->flags.is_temp &&
      !symbol->flags.is_argument &&
      (!symbol->flags.is_local ||
       StorageIs(symbol->storage, STO(static)));
  bool template_argument_target =
      template_argument_object_evaluation_depth > 0 && static_storage;
  bool symbolic_reference_target =
      symbolic_constexpr_reference_depth > 0 && symbol != NULL &&
      !StorageIs(symbol->storage, STO(thread));
  if (ConstexprIsStaticConstantObject(symbol) &&
      !template_argument_target &&
      !symbolic_reference_target) {
    ConstexprBinding* binding = ConstexprDurableConstantBinding(symbol);
    *result = (ConstexprValue){
        .is_address = true,
        .address_binding = binding,
    };
    return binding != NULL;
  }
  if (template_argument_target || symbolic_reference_target) {
    ConstexprValue initial = {0};
    if (symbol->flags.value_set) {
      initial.is_floating = TypeIsFloatingPoint(symbol->type);
      initial.ivalue = symbol->value.ivalue;
      initial.fvalue = symbol->value.fvalue;
      if (TypeIsFixedArray(symbol->type) ||
          TypeIsStructOrUnion(symbol->type)) {
        initial.is_object = true;
        initial.object = symbol->value.other;
      }
    }
    PushConstexprBinding(ctx, symbol, initial);
    ConstexprBinding* external = FindConstexprBinding(ctx, symbol);
    *result = (ConstexprValue){
        .is_address = true,
        .address_binding = external,
    };
    return external != NULL;
  }
  ConstexprBinding* external = ConstexprDurableExternalBinding(symbol);
  if (external != NULL) {
    *result = (ConstexprValue){.is_address = true,
                               .address_binding = external};
    return true;
  }
  return false;
}

// The value of a static reference |symbol| used as an address: where the
// object it is bound to lives, or, for a reference to a pointer, that pointer.
static bool ConstexprStaticReferenceTarget(ConstEvalContext* ctx,
                                           Symbol* symbol,
                                           ConstexprValue* result) {
  if (!ConstexprIsConstantInitializedReference(symbol)) {
    return false;
  }
  TypeRecord* type = symbol->type;
  ConstexprValue location = {0};
  if (!EvaluateConstexprReferenceInitializer(
          ctx,
          ConstexprInitializerExpression(
              SymbolExtraOf(symbol)->constexpr_initializer),
          type->next, &location) ||
      !location.is_address) {
    return false;
  }
  if (TypeIsPointer(type->next)) {
    ConstexprValue stored = {0};
    if (!ConstexprDereferenceAddress(location, &stored) || !stored.is_address) {
      return false;
    }
    location = stored;
  }
  *result = location;
  return true;
}

// The address of a `define_static_object`/`define_static_array` object.
static bool ConstexprMetaPromotedAddress(ConstEvalContext* ctx,
                                         Symbol* promoted,
                                         ConstexprValue* result) {
  if ((TypeIsFixedArray(promoted->type) ||
       TypeIsStructOrUnion(promoted->type)) &&
      ConstexprEnsureMetaPromotedStaticObject(promoted) &&
      promoted->value.other != NULL) {
    *result = (ConstexprValue){
        .is_address = true,
        .address_object = (ConstexprObject*)promoted->value.other,
        .address_index = 0,
    };
    return true;
  }
  if (TypeIsIntegral(promoted->type) &&
      SymbolExtraOf(promoted)->constexpr_initializer != NULL) {
    int64_t value = 0;
    ASTNode* initializer = ConstexprInitializerExpression(
        SymbolExtraOf(promoted)->constexpr_initializer);
    if (EvaluateIntegerExpressionInContext(ctx, initializer, &value)) {
      ConstexprObject* object = NewConstexprObject(ctx, promoted->type, 1);
      ConstexprValue* slot = ConstexprObjectSlot(object, 0);
      if (slot != NULL) {
        slot->ivalue = value;
        *result = (ConstexprValue){
            .is_address = true,
            .address_object = object,
            .address_index = 0,
        };
        return true;
      }
    }
  }
  return false;
}

static bool EvaluateConstexprAddressValue(ConstEvalContext* ctx, ASTNode* node,
                                          ConstexprValue* result) {
  *result = (ConstexprValue){0};
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(question) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* question = (BinaryASTNode*)node;
    if (question->right != NULL && question->right->op == AST_OP(colon) &&
        ASTNodeGetShape(question->right) == kASTShapeBinary) {
      bool condition = false;
      if (!EvaluateConstexprCondition(ctx, question->left, &condition)) {
        return false;
      }
      BinaryASTNode* colon = (BinaryASTNode*)question->right;
      return EvaluateConstexprAddressValue(
          ctx, condition ? colon->left : colon->right, result);
    }
  }
  if (node->op == AST_OP(preinc) || node->op == AST_OP(predec) ||
      node->op == AST_OP(postinc) || node->op == AST_OP(postdec)) {
    // Pointer increments are mutations whose result is still an address.
    // They can appear directly inside an lvalue, as in `*--output = value`.
    return EvaluateConstexprMutation(ctx, node, node->type, result) &&
           result->is_address;
  }
  if (node->op == AST_OP(stmt_expr)) {
    return EvaluateConstexprStatementExpression(ctx, node, node->type,
                                                result) &&
           result->is_address;
  }
  if (node->op == AST_OP(call)) {
    ASTNode* synthesized =
        SemanticTryAnalyzeMetaSynthesisCall((VectorASTNode*)node);
    if (synthesized != NULL) {
      return EvaluateConstexprAddressValue(ctx, synthesized, result);
    }
    // A constexpr call that returns a pointer (`get_hash_slot_fn()`) is an
    // address, not an integer.  Evaluating it here is what lets that pointer
    // initialize a constexpr aggregate.
    ConstexprValue call_value = {0};
    if (!EvaluateConstexprCall(ctx, node, &call_value) ||
        !call_value.is_address) {
      return false;
    }
    // A call returning `T*&` (`std::move(p[0])`) may yield where the pointer
    // is stored rather than the pointer itself; an address designating a
    // stored pointer is that location, as a T* designates no pointer.
    Symbol* callee = ConstexprCallSymbol(node);
    TypeRecord* returned = callee != NULL && callee->type != NULL &&
                                   TypeIsFunction(callee->type)
                               ? callee->type->next
                               : NULL;
    if (returned != NULL && TypeIsReference(returned) &&
        returned->next != NULL && TypeIsPointer(returned->next)) {
      ConstexprValue stored = {0};
      if (ConstexprDereferenceAddress(ConstexprResolveForwardedAddress(
                                          call_value),
                                      &stored) &&
          stored.is_address) {
        call_value = stored;
      }
    }
    *result = call_value;
    return true;
  }
  if (node->op == AST_OP(expr_init)) {
    ExpressionInitializerASTNode* init = (ExpressionInitializerASTNode*)node;
    return EvaluateConstexprAddressValue(ctx, init->expr, result);
  }
  if (node->op == AST_OP(cast)) {
    CastASTNode* cast = (CastASTNode*)node;
    if (cast->kind == kCastBit) {
      return false;
    }
    ASTNode* saved_new_expression = ctx->allocation_new_expression;
    bool lowers_placement_new =
        cast->expr != NULL && cast->expr->op == AST_OP(call) &&
        ((VectorASTNode*)cast->expr)->children != NULL &&
        ((VectorASTNode*)cast->expr)->children->length > 1 &&
        ConstexprIsAllocationFunction(ConstexprCallSymbol(cast->expr));
    if ((node->flags & kASTCXXNewExpression) != 0 ||
        lowers_placement_new) {
      ctx->allocation_new_expression = node;
    }
    // A reference cast's operand is the glvalue `*p`.  Dereferencing it yields
    // the first slot of the class, not the class object the reference names.
    ASTNode* operand = cast->expr;
    if (cast->cast_type != NULL && TypeIsReference(cast->cast_type) &&
        operand != NULL && operand->op == AST_OP(contents)) {
      operand = ((UnaryASTNode*)operand)->sub;
    }
    bool operand_ok = EvaluateConstexprAddressValue(ctx, operand, result);
    ctx->allocation_new_expression = saved_new_expression;
    if (!operand_ok) {
      return false;
    }
    TypeRecord* source_pointee =
        operand != NULL && operand->type != NULL &&
                (TypeIsPointer(operand->type) || TypeIsReference(operand->type))
            ? operand->type->next
            : NULL;
    TypeRecord* target_pointee = NULL;
    if (cast->cast_type != NULL &&
        (TypeIsPointer(cast->cast_type) || TypeIsReference(cast->cast_type))) {
      target_pointee = cast->cast_type->next;
    }
    bool establishes_allocated_type =
        (node->flags & kASTCXXNewExpression) != 0 ||
        (result->heap_block != NULL && cast->expr != NULL &&
         cast->expr->op == AST_OP(call) &&
         (ConstexprIsAllocationFunction(ConstexprCallSymbol(cast->expr)) ||
          ConstexprIsReallocationFunction(ConstexprCallSymbol(cast->expr))));
    if (source_pointee != NULL && TypeIsVoid(source_pointee) &&
        target_pointee != NULL && !TypeIsVoid(target_pointee) &&
        !establishes_allocated_type && !lowers_placement_new) {
      // C constant initializers, and C++ static initializers, may convert a
      // constant address through void*.  A C++ core constant expression may
      // do that only from C++26, and only when the object type matches.
      bool core_constant =
          CompilerIsCXX() && compiler->cxx_core_constant_depth > 0;
      bool null_address =
          result->is_address && result->ivalue == 0 &&
          result->address_binding == NULL && result->address_slot == NULL &&
          result->address_object == NULL && result->heap_block == NULL;
      if (core_constant) {
        TypeRecord* address_type = ConstexprAddressPointeeType(ctx, *result);
        if (address_type == NULL && result->address_object != NULL) {
          TypeRecord* object_type = result->address_object->type;
          if (object_type != NULL) {
            address_type = TypeIsFixedArray(object_type) &&
                                   object_type->next != NULL
                               ? object_type->next
                               : object_type;
          }
        }
        // File-scope objects are named by a binding the current evaluation
        // context does not own.  The binding still records the object's type.
        if (address_type == NULL && result->address_binding != NULL) {
          ConstexprBinding* binding = result->address_binding;
          if (binding->address_type != NULL) {
            address_type = binding->address_type;
          } else if (binding->symbol != NULL && binding->symbol->type != NULL) {
            TypeRecord* type = binding->symbol->type;
            address_type =
                (TypeIsPointer(type) || TypeIsReference(type)) &&
                        type->next != NULL
                    ? type->next
                    : type;
          }
        }
        bool similar =
            address_type != NULL &&
            TypeEqualIgnoringTopLevelQualifierMask(
                target_pointee, address_type,
                kQualConst | kQualVolatile | kQualRestrict);
        if (!CompilerCXXAtLeast(kLanguageStandardCXX26) ||
            (!null_address && !similar)) {
          ReportConstexprPlacementFailure(
              node, "constexpr conversion from void pointer requires an object "
                    "of similar type");
          return false;
        }
      }
    }
    if (establishes_allocated_type && target_pointee != NULL) {
      if (result->heap_block != NULL) {
        result->heap_block->object_type = target_pointee;
        size_t header = 0;
        if ((node->flags & kASTCXXArrayNew) != 0 &&
            (node->flags & kASTCXXPlacementNew) == 0 &&
            CXXArrayNewNeedsCookie(target_pointee)) {
          TypeRecord* size_type = NewSizeTypeRecord();
          header = (size_t)size_type->size;
          TypeRecordDelete(size_type);
        }
        // C allocations stay bytewise unless they hold class objects:
        // realloc carries the bytes over, not typed storage.
        Symbol* allocator = cast->expr != NULL && cast->expr->op == AST_OP(call)
                                ? ConstexprCallSymbol(cast->expr)
                                : NULL;
        bool c_allocation =
            (node->flags & kASTCXXNewExpression) == 0 && allocator != NULL &&
            (StringEqual(&allocator->name, "malloc") ||
             ConstexprIsReallocationFunction(allocator));
        if (!lowers_placement_new &&
            (!c_allocation || TypeIsStructOrUnion(target_pointee)) &&
            !ConstexprTypeHeapStorage(ctx, result, header)) {
          return false;
        }
      }
    } else {
      ConstexprRetypeHeapAddress(ctx, result, target_pointee);
    }
    return true;
  }
  if (node->op == AST_OP(compound_literal) && node->type != NULL &&
      TypeIsFixedArray(node->type)) {
    ConstexprValue value = {0};
    if (!EvaluateConstexprInitializer(ctx, node->type, node, &value) ||
        !value.is_object || value.object == NULL) {
      return false;
    }
    *result = (ConstexprValue){
        .is_address = true,
        .address_object = value.object,
        .address_index = 0,
    };
    return true;
  }
  if (ConstexprIsStringLiteral(node)) {
    ConstexprObject* object = ConstexprStringObject(ctx, node, node->type);
    if (object == NULL) {
      return false;
    }
    *result = (ConstexprValue){
        .is_address = true,
        .address_object = object,
        .address_index = 0};
    return true;
  }
  if (node->op == AST_OP(number)) {
    ConstantASTNode* constant = (ConstantASTNode*)node;
    return constant->value.ivalue == 0 && ConstexprNullAddress(result);
  }
  if (node->op == AST_OP(address)) {
    UnaryASTNode* address = (UnaryASTNode*)node;
    if (address->sub != NULL && address->sub->type == NULL &&
        (address->sub->op == AST_OP(dot) || address->sub->op == AST_OP(arrow) ||
         address->sub->op == AST_OP(subscript))) {
      // A brace element such as `{&s.b}` is evaluated before the initializer
      // is analyzed; until then the member is named by a string.
      address->sub = AnalyzeExpression(address->sub);
      if (address->sub == NULL) {
        return false;
      }
      address->sub->parent = node;
      address->sub->child_id = 0;
    }
    if (address->sub != NULL &&
        address->sub->op == AST_OP(identifier)) {
      Symbol* symbol = ((IdentifierASTNode*)address->sub)->symbol;
      if (ConstexprFunctionAddress(ctx, symbol, result)) {
        return true;
      }
      if (CompilerSymbolIsMetaPromotedStatic(symbol) &&
          FindConstexprBinding(ctx, symbol) == NULL &&
          ConstexprMetaPromotedAddress(ctx, symbol, result)) {
        return true;
      }
      if (symbol != NULL && TypeIsReference(symbol->type)) {
        ConstexprBinding* binding = FindConstexprBinding(ctx, symbol);
        if (binding != NULL && binding->is_address &&
            ConstexprBindingAddress(binding, result)) {
          return true;
        }
        if (EvaluateConstexprAddressValue(ctx, address->sub, result)) {
          return true;
        }
      }
    }
    Symbol* static_root = NULL;
    size_t static_offset = 0;
    if (address->sub != NULL && address->sub->op == AST_OP(dot) &&
        ConstexprStaticConstantSubobject(ctx, address->sub, &static_root,
                                         &static_offset) &&
        ConstexprStaticAddressAt(static_root, static_offset,
                                 address->sub->type, result)) {
      return true;
    }
    if (address->sub != NULL &&
        address->sub->op == AST_OP(subscript) &&
        ASTNodeGetShape(address->sub) == kASTShapeBinary) {
      BinaryASTNode* subscript = (BinaryASTNode*)address->sub;
      ConstexprValue base;
      int64_t index;
      bool base_ok = EvaluateConstexprAddressValue(ctx, subscript->left, &base);
      if (!base_ok && subscript->left != NULL &&
          TypeIsFixedArray(subscript->left->type)) {
        ConstexprObject* external =
            ConstexprExternalObjectAt(ctx, subscript->left);
        base = (ConstexprValue){.is_address = true, .address_object = external};
        base_ok = external != NULL;
      }
      if (base_ok && base.address_object != NULL &&
          EvaluateIntegerExpressionInContext(ctx, subscript->right, &index) &&
          index >= 0 &&
          (uint64_t)index <= SIZE_MAX - base.address_index) {
        size_t address_index = base.address_index + (size_t)index;
        // `&a[N]` is the one-past-the-end address.
        if (address_index <= base.address_object->slots.length) {
          base.address_index = address_index;
          *result = base;
          return true;
        }
      }
      return false;
    }
    ConstexprBinding* binding = NULL;
    ConstexprValue* slot = NULL;
    if (EvaluateConstexprLValue(ctx, address->sub, &binding)) {
      *result = (ConstexprValue){.is_address = true,
                                 .address_binding = binding};
      return true;
    }
    if (ConstexprAccessesReferenceMember(address->sub) &&
        EvaluateConstexprObjectLValueImpl(ctx, address->sub, &slot, true) &&
        slot->is_address) {
      // A reference member's slot holds where the reference is bound.
      *result = *slot;
      return true;
    }
    if (EvaluateConstexprObjectLValue(ctx, address->sub, &slot, true)) {
      *result = (ConstexprValue){
          .is_address = true,
          .address_slot = slot,
      };
      return true;
    }
    if (address->sub != NULL && address->sub->op == AST_OP(identifier)) {
      return ConstexprStaticIdentifierAddress(
          ctx, ((IdentifierASTNode*)address->sub)->symbol, result);
    }
    return false;
  }
  if (node->op == AST_OP(contents)) {
    UnaryASTNode* contents = (UnaryASTNode*)node;
    ConstexprValue address;
    if (!EvaluateConstexprAddressValue(ctx, contents->sub, &address)) {
      return false;
    }
    if (node->type != NULL && TypeIsFixedArray(node->type)) {
      ConstexprValue resolved = ConstexprResolveForwardedAddress(address);
      ConstexprValue* element =
          resolved.address_object != NULL
              ? ConstexprObjectSlot(resolved.address_object,
                                    resolved.address_index)
              : NULL;
      if (element != NULL && element->is_object && element->object != NULL &&
          TypeIsFixedArray(element->object->type)) {
        // `*p` of an array decays to the address of its first element.
        *result = (ConstexprValue){.is_address = true,
                                   .address_object = element->object,
                                   .address_index = 0};
        return true;
      }
    }
    return ConstexprDereferenceAddress(address, result);
  }
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    // An unanalyzed `?:` arm such as `TransferN<sizeof(T)>` still names the
    // primary template.
    if (id->template_arguments != NULL && node->type != NULL &&
        TypeIsFunction(node->type)) {
      CXXTryResolveFunctionAddressNode(node, node->type);
    }
    // A function designator used as a pointer decays to the function's address.
    if (ConstexprFunctionAddress(ctx, id->symbol, result)) {
      return true;
    }
    ConstexprBinding* binding = FindConstexprBinding(ctx, id->symbol);
    if (binding != NULL && binding->is_address) {
      if (ConstexprBindingAddress(binding, result)) {
        // A `T*&` names where a pointer is stored (`x[0]` for `T*& v = x[0]`);
        // its value is that pointer.  An address designating no stored
        // pointer is already the value, as a T* designates no pointer.
        TypeRecord* type = id->symbol != NULL ? id->symbol->type : NULL;
        if (type != NULL && TypeIsReference(type) && type->next != NULL &&
            TypeIsPointer(type->next)) {
          ConstexprValue stored = {0};
          if (ConstexprDereferenceAddress(*result, &stored) &&
              stored.is_address) {
            *result = stored;
          }
        }
        return true;
      }
      if (id->symbol != NULL && TypeIsPointer(id->symbol->type)) {
        return ConstexprNullAddress(result);
      }
      *result = (ConstexprValue){.is_address = true,
                                 .address_binding = binding};
      return true;
    }
    bool static_constant_pointer =
        id->symbol != NULL && !id->symbol->flags.is_argument &&
        !id->symbol->flags.is_temp &&
        (!id->symbol->flags.is_local ||
         StorageIs(id->symbol->storage, STO(static))) &&
        !StorageIs(id->symbol->storage, STO(thread)) &&
        (TypeIsReference(id->symbol->type) || TypeIsConst(id->symbol->type));
    if (binding == NULL && id->symbol != NULL &&
        (static_constant_pointer || id->symbol->flags.is_constexpr)) {
      Symbol* function = CompilerConstantFunctionPointerTarget(id->symbol);
      if (function != NULL && ConstexprFunctionAddress(ctx, function, result)) {
        return true;
      }
    }
    if ((template_argument_object_evaluation_depth > 0 ||
         static_constant_pointer ||
         ConstexprReferenceUsableInCurrentFunction(id->symbol)) &&
        binding == NULL && id->symbol != NULL &&
        SymbolExtraOf(id->symbol)->constexpr_initializer != NULL &&
        (TypeIsPointer(id->symbol->type) ||
         TypeIsReference(id->symbol->type))) {
      bool symbolic = id->symbol->is_constexpr_representable;
      if (symbolic) {
        symbolic_constexpr_reference_depth++;
      }
      bool ok = ConstexprStaticReferenceTarget(ctx, id->symbol, result) ||
                EvaluateConstexprAddressValue(
                    ctx,
                    ConstexprInitializerExpression(
                        SymbolExtraOf(id->symbol)->constexpr_initializer),
                    result);
      if (symbolic) {
        symbolic_constexpr_reference_depth--;
      }
      return ok;
    }
    if (binding != NULL && binding->object == NULL && !binding->is_floating &&
        id->symbol != NULL && TypeIsPointer(id->symbol->type) &&
        ConstexprPointerValueFromInteger(ctx, binding->ivalue, result)) {
      return true;
    }
    if (binding != NULL && binding->object != NULL &&
        id->symbol != NULL &&
        (TypeIsPointer(id->symbol->type) ||
         TypeIsReference(id->symbol->type))) {
      // Implicit object parameters are represented by an object-bearing
      // binding even though their declared type is a pointer. Preserve an
      // address to that binding for expressions such as `return *this;`.
      *result = (ConstexprValue){
          .is_address = true,
          .address_binding = binding,
      };
      return true;
    }
    if (binding == NULL && static_constant_pointer &&
        TypeIsPointer(id->symbol->type) &&
        (id->symbol->flags.value_set || id->symbol->flags.is_constexpr) &&
        id->symbol->value.other != NULL &&
        ConstexprIsStaticConstantObject((Symbol*)id->symbol->value.other)) {
      ConstexprBinding* target =
          ConstexprDurableConstantBinding((Symbol*)id->symbol->value.other);
      *result = (ConstexprValue){.is_address = true, .address_binding = target};
      return target != NULL;
    }
    Symbol* promoted_target = CompilerMetaPromotedPointerTarget(id->symbol);
    if (promoted_target != NULL &&
        ConstexprMetaPromotedAddress(ctx, promoted_target, result)) {
      return true;
    }
    if (binding != NULL && binding->object != NULL &&
        TypeIsFixedArray(binding->object->type)) {
      *result = (ConstexprValue){.is_address = true,
                                 .address_object = binding->object,
                                 .address_index = 0};
      return true;
    }
    if (id->symbol != NULL && id->symbol->flags.is_constexpr &&
        SymbolExtraOf(id->symbol)->constexpr_initializer != NULL &&
        !id->symbol->is_constexpr_representable &&
        (TypeIsPointer(id->symbol->type) ||
         TypeIsReference(id->symbol->type))) {
      return EvaluateConstexprAddressValue(
          ctx,
          ConstexprInitializerExpression(
              SymbolExtraOf(id->symbol)->constexpr_initializer),
          result);
    }
    // EvaluateScalarConstantForSymbol records a null pointer constant as a
    // zero value.
    if (binding == NULL && id->symbol != NULL &&
        TypeIsPointer(id->symbol->type) &&
        (static_constant_pointer || id->symbol->flags.is_constexpr) &&
        id->symbol->flags.value_set &&
        SymbolExtraOf(id->symbol)->constexpr_initializer == NULL &&
        id->symbol->value.ivalue == 0 &&
        CompilerMetaPromotedPointerTarget(id->symbol) == NULL) {
      return ConstexprNullAddress(result);
    }
    if (id->symbol != NULL && CompilerSymbolIsMetaPromotedStatic(id->symbol)) {
      if (ConstexprEnsureMetaPromotedStaticObject(id->symbol) &&
          id->symbol->value.other != NULL &&
          TypeIsFixedArray(id->symbol->type)) {
        *result = (ConstexprValue){
            .is_address = true,
            .address_object = (ConstexprObject*)id->symbol->value.other,
            .address_index = 0,
        };
        return true;
      }
    }
    if (id->symbol != NULL && TypeIsFixedArray(id->symbol->type) &&
        SymbolExtraOf(id->symbol)->constexpr_initializer != NULL &&
        (CompilerSymbolIsMetaPromotedStatic(id->symbol) ||
         !id->symbol->flags.value_set)) {
      ConstexprEvaluateObjectConstantForSymbol(
          id->symbol, SymbolExtraOf(id->symbol)->constexpr_initializer);
    }
    if (id->symbol != NULL && id->symbol->flags.value_set &&
        TypeIsFixedArray(id->symbol->type) &&
        id->symbol->value.other != NULL) {
      if (ConstexprIsStaticConstantObject(id->symbol)) {
        // Registered so a stored `&array[i]` can be emitted as an address.
        ConstexprDurableConstantBinding(id->symbol);
      }
      *result = (ConstexprValue){
          .is_address = true,
          .address_object = (ConstexprObject*)id->symbol->value.other,
          .address_index = 0,
      };
      return true;
    }
    if (binding == NULL && id->symbol != NULL &&
        TypeIsFixedArray(id->symbol->type)) {
      ConstexprObject* external = ConstexprExternalObjectAt(ctx, node);
      if (external != NULL) {
        *result = (ConstexprValue){.is_address = true,
                                   .address_object = external};
        return true;
      }
    }
  }
  if (node->op == AST_OP(plus) || node->op == AST_OP(minus)) {
    BinaryASTNode* arithmetic = (BinaryASTNode*)node;
    ConstexprValue base;
    int64_t offset;
    ASTNode* offset_expr = arithmetic->right;
    bool offset_is_elements = false;
    if (offset_expr != NULL && offset_expr->op == AST_OP(ptr_scale)) {
      offset_expr = ((PtrScaleASTNode*)offset_expr)->expr;
      offset_is_elements = true;
    }
    bool base_ok =
        EvaluateConstexprAddressValue(ctx, arithmetic->left, &base);
    bool offset_ok =
        EvaluateIntegerExpressionInContext(ctx, offset_expr, &offset);
    if (!base_ok || !offset_ok) {
      return false;
    }
    base = ConstexprResolveForwardedAddress(base);
    ConstexprValue canonical_base = base;
    ConstexprCanonicalizeAddressValue(&canonical_base);
    if (ConstexprObjectHasVirtualBases(canonical_base.address_object)) {
      base = canonical_base;
    }
    size_t root_offset = 0;
    ConstexprBinding* root =
        !offset_is_elements && node->op == AST_OP(plus) && offset > 0 &&
                (node->flags & kASTAnalyzed) != 0 && TypeIsPointer(node->type)
            ? ConstexprDurableAddressRoot(&canonical_base, &root_offset)
            : NULL;
    if (root != NULL && root->object != NULL && root_offset == 0 &&
        canonical_base.address_object == root->object) {
      // `&s + 4`, the form a stored address into a static object is emitted
      // in: a byte count from the start of that object.
      return ConstexprAddressAtOffset(
          root->object, (size_t)offset,
          TypeIsPointer(node->type) ? node->type->next : NULL, result);
    }
    if (base.heap_block != NULL) {
      if (node->op == AST_OP(minus)) {
        if (offset == INT64_MIN) {
          return false;
        }
        offset = -offset;
      }
      // heap_index counts bytes; a scaled offset counts elements.
      TypeRecord* pointer_type = node->type;
      if (offset_is_elements && TypeIsPointer(pointer_type) &&
          pointer_type->next != NULL && pointer_type->next->size > 1) {
        int64_t element_size = pointer_type->next->size;
        if (offset > INT64_MAX / element_size ||
            offset < INT64_MIN / element_size) {
          return false;
        }
        offset *= element_size;
      }
      // One past the end is a valid pointer, though not dereferenceable.
      if (offset == INT64_MIN ||
          (offset < 0 && (uint64_t)(-offset) > base.heap_index) ||
          (offset >= 0 &&
           (uint64_t)offset > base.heap_block->size - base.heap_index)) {
        return false;
      }
      base.heap_index = (size_t)((int64_t)base.heap_index + offset);
      *result = base;
      return true;
    }
    TypeRecord* pointer_type = node->type;
    TypeRecord* pointee =
        TypeIsPointer(pointer_type) ? pointer_type->next : NULL;
    if (!offset_is_elements && offset < 0 && node->op == AST_OP(plus) &&
        base.address_object == NULL && pointee != NULL &&
        TypeIsStructOrUnion(pointee)) {
      ConstexprObject* source = NULL;
      if (base.address_binding != NULL) {
        source = base.address_binding->object != NULL
                     ? base.address_binding->object
                     : base.address_binding->address_object;
      }
      if (source == NULL && base.address_slot != NULL &&
          base.address_slot->is_object) {
        source = base.address_slot->object;
      }
      if (source != NULL) {
        base.address_object = source;
        base.address_binding = NULL;
        base.address_slot = NULL;
        base.address_index = 0;
      }
    }
    if (!offset_is_elements && offset < 0 && node->op == AST_OP(plus) &&
        base.address_object != NULL && pointee != NULL &&
        TypeIsStructOrUnion(pointee) &&
        TypeIsStructOrUnion(base.address_object->type)) {
      // A base-to-derived cast subtracts the base offset.  The source names
      // the base subobject; the result names the derived object that contains
      // it.
      ConstexprObject* source = base.address_object;
      ConstexprObject* root =
          source->complete_object != NULL && source->complete_object != source
              ? source->complete_object
              : source;
      size_t source_offset =
          source->complete_object == root ? source->complete_offset : 0;
      int64_t target_offset = (int64_t)source_offset + offset;
      if (target_offset >= 0) {
        ConstexprObject* subobject = ConstexprSubobjectAtOffset(
            root, pointee, (size_t)target_offset);
        if (subobject != NULL) {
          *result = (ConstexprValue){
              .is_address = true,
              .address_object = subobject,
          };
          return true;
        }
      }
    }
    if (!offset_is_elements && offset >= 0 &&
        base.address_object != NULL && pointee != NULL &&
        TypeIsStructOrUnion(pointee)) {
      ConstexprObject* subobject = ConstexprSubobjectAtOffset(
          base.address_object, pointee, (size_t)offset);
      if (subobject == NULL) {
        // The base slot may not have been materialized yet.  Building it also
        // records the complete object, so a later cast back to the derived
        // class can find the value that was initialized there.
        ConstexprValue at = {0};
        if (ConstexprAddressAtOffset(base.address_object, (size_t)offset,
                                     pointee, &at)) {
          if (at.address_object == NULL && at.address_slot != NULL &&
              at.address_slot->is_object && at.address_slot->object != NULL) {
            at.address_object = at.address_slot->object;
            at.address_slot = NULL;
            at.address_index = 0;
            at.is_address = true;
          }
          if (at.address_object != NULL) {
            *result = at;
            return true;
          }
        }
      }
      if (subobject != NULL) {
        *result = (ConstexprValue){
            .is_address = true,
            .address_object = subobject,
            .address_index = 0,
        };
        return true;
      }
    }
    if (offset == 0) {
      *result = base;
      return true;
    }
    if (base.address_object == NULL) {
      return false;
    }
    if (node->op == AST_OP(minus)) {
      if (offset == INT64_MIN) {
        return false;
      }
      offset = -offset;
    }
    // A byte offset is counted in elements of the pointer's pointee. A
    // `char *` into an array has pointee size 1, but `address_index` counts
    // the array's elements, so the step is the element size. An untyped
    // offset is already an element count and must not be scaled.
    if (!offset_is_elements && TypeIsPointer(pointer_type) &&
        pointer_type->next != NULL) {
      size_t index_unit = (size_t)pointer_type->next->size;
      if (index_unit <= 1 && base.address_object != NULL &&
          base.address_object->type != NULL &&
          TypeIsFixedArray(base.address_object->type) &&
          base.address_object->type->next != NULL &&
          base.address_object->type->next->size > 1) {
        index_unit = (size_t)base.address_object->type->next->size;
      }
      if (index_unit > 1) {
        if (offset % (int64_t)index_unit != 0) {
          return false;
        }
        offset /= (int64_t)index_unit;
      }
    }
    if ((offset < 0 && (uint64_t)(-offset) > base.address_index) ||
        (offset >= 0 && (uint64_t)offset > SIZE_MAX - base.address_index)) {
      return false;
    }
    size_t new_index =
        offset < 0 ? base.address_index - (size_t)(-offset)
                   : base.address_index + (size_t)offset;
    if (base.address_object != NULL &&
        new_index > base.address_object->slots.length) {
      return false;
    }
    base.address_index = new_index;
    *result = base;
    return true;
  }
  if (node->op == AST_OP(subscript)) {
    if (node->type != NULL && TypeIsPointer(node->type)) {
      ConstexprValue pointer = {0};
      if (EvaluateConstexprObjectAccess(ctx, node, &pointer) &&
          pointer.is_address) {
        *result = pointer;
        return true;
      }
    }
    if (EvaluateConstexprSubscriptLocation(ctx, node, false, result)) {
      // An array element `m[i]` decays to the address of its first element.
      ConstexprValue* element =
          node->type != NULL && TypeIsFixedArray(node->type) &&
                  result->address_object != NULL
              ? ConstexprObjectSlot(result->address_object,
                                    result->address_index)
              : NULL;
      if (element != NULL && element->is_object && element->object != NULL &&
          TypeIsFixedArray(element->object->type)) {
        *result = (ConstexprValue){.is_address = true,
                                   .address_object = element->object,
                                   .address_index = 0};
      }
      return true;
    }
  }
  if (node->op == AST_OP(dot) || node->op == AST_OP(arrow)) {
    if (node->type != NULL && TypeIsPointer(node->type)) {
      ConstexprValue value = {0};
      if (EvaluateConstexprObjectAccess(ctx, node, &value)) {
        if (value.is_address) {
          *result = value;
          return true;
        }
        // P-code objects hold a null pointer as zero.
        if (!value.is_object && !value.is_floating && value.ivalue == 0 &&
            value.state == kValueStateValid && !value.external) {
          return ConstexprNullAddress(result);
        }
      }
    }
    ConstexprValue* slot = NULL;
    if (EvaluateConstexprObjectLValue(ctx, node, &slot, true) &&
        slot != NULL) {
      if (slot->is_object && slot->object != NULL &&
          TypeIsFixedArray(slot->object->type)) {
        *result = (ConstexprValue){
            .is_address = true,
            .address_object = slot->object,
            .address_index = 0,
        };
        return true;
      }
      if (ConstexprPointerValueIsExternal(node, slot)) {
        return false;
      }
      *result = (ConstexprValue){
          .is_address = true,
          .address_slot = slot,
      };
      return true;
    }
    ConstexprValue value;
    if (EvaluateConstexprObjectAccess(ctx, node, &value)) {
      if (value.is_address) {
        *result = value;
        return true;
      }
      if (value.is_object && value.object != NULL &&
          TypeIsFixedArray(value.object->type)) {
        *result = (ConstexprValue){.is_address = true,
                                   .address_object = value.object,
                                   .address_index = 0};
        return true;
      }
    }
  }
  if (node->op == AST_OP(call)) {
    // The AST evaluator preserves an address's containing object and element
    // index.  The pcode bridge can only recover the pointed-to slot, which is
    // sufficient for dereference but loses the identity needed for pointer
    // arithmetic and same-object distance calculations.
    if (EvaluateConstexprCall(ctx, node, result) && result->is_address) {
      if (result->heap_block != NULL && result->heap_block->live &&
          ctx->call_depth == 0) {
        return false;
      }
      if (result->heap_block != NULL && TypeIsPointer(node->type) &&
          node->type->next != NULL && !TypeIsVoid(node->type->next) &&
          result->heap_block->object_type == NULL) {
        result->heap_block->object_type = node->type->next;
      }
      return true;
    }
    return ConstexprPCodeEvaluateCallAsAddress(ctx, node, result);
  }
  return false;
}

// Peels casts that change only a pointer's value category or top-level
// qualifiers (`static_cast<T*&&>(p)`), which leave the same pointer object.
static ASTNode* ConstexprStripPointerCasts(ASTNode* node) {
  while (node != NULL && node->op == AST_OP(cast) &&
         ((CastASTNode*)node)->kind != kCastBit) {
    ASTNode* operand = ((CastASTNode*)node)->expr;
    if (operand == NULL || node->type == NULL || operand->type == NULL ||
        !TypeIsPointer(node->type) || !TypeIsPointer(operand->type) ||
        !TypeEqual(node->type->next, operand->type->next)) {
      break;
    }
    node = operand;
  }
  return node;
}

// The location an lvalue a reference binds to designates, or false when
// |node| is not such an lvalue.  Each operand is evaluated once.
static bool ConstexprReferenceLocation(ConstEvalContext* ctx, ASTNode* node,
                                       ConstexprValue* result) {
  node = ConstexprStripPointerCasts(node);
  if (node != NULL && node->op == AST_OP(contents)) {
    return EvaluateConstexprAddressValue(ctx, ((UnaryASTNode*)node)->sub,
                                         result);
  }
  if (node != NULL && node->op == AST_OP(subscript)) {
    return EvaluateConstexprSubscriptLocation(ctx, node, true, result);
  }
  if (node != NULL && node->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
    if (symbol != NULL && symbol->type != NULL &&
        TypeIsFunction(symbol->type)) {
      return ConstexprFunctionAddress(ctx, symbol, result);
    }
    ConstexprBinding* reference =
        symbol != NULL && TypeIsReference(symbol->type)
            ? FindConstexprBinding(ctx, symbol) : NULL;
    if (reference != NULL && reference->is_address &&
        ConstexprBindingAddress(reference, result)) {
      return true;
    }
    if (reference == NULL && symbol != NULL &&
        TypeIsReference(symbol->type) &&
        ConstexprStaticReferenceTarget(ctx, symbol, result)) {
      return true;
    }
  }
  ConstexprBinding* binding = NULL;
  ConstexprValue* slot = NULL;
  if (ConstexprAccessesReferenceMember(node) &&
      EvaluateConstexprObjectLValueImpl(ctx, node, &slot, true)) {
    if (!slot->is_address) {
      return false;
    }
    *result = *slot;
    return true;
  }
  if (EvaluateConstexprLValue(ctx, node, &binding)) {
    *result = (ConstexprValue){.is_address = true, .address_binding = binding};
    return true;
  }
  if (EvaluateConstexprObjectLValue(ctx, node, &slot, true)) {
    *result = (ConstexprValue){.is_address = true, .address_slot = slot};
    return true;
  }
  if (node != NULL && node->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
    if (symbol != NULL && !TypeIsReference(symbol->type) &&
        FindConstexprBinding(ctx, symbol) == NULL) {
      return ConstexprStaticIdentifierAddress(ctx, symbol, result);
    }
  }
  return false;
}

// Binds a reference to a pointer object of |pointer_type|: an lvalue
// designates where the pointer is stored; a prvalue is materialized.
static bool ConstexprBindPointerReference(ConstEvalContext* ctx,
                                          ASTNode* node,
                                          TypeRecord* pointer_type,
                                          ConstexprValue* result) {
  ASTNode* lvalue = ConstexprStripPointerCasts(node);
  Symbol* callee = lvalue != NULL && lvalue->op == AST_OP(call)
      ? ConstexprCallSymbol(lvalue) : NULL;
  if (callee != NULL && callee->type != NULL &&
      TypeIsFunction(callee->type) && callee->type->next != NULL &&
      TypeIsReference(callee->type->next)) {
    return EvaluateConstexprCall(ctx, lvalue, result);
  }
  bool is_lvalue = lvalue != NULL &&
      (lvalue->op == AST_OP(identifier) || lvalue->op == AST_OP(contents) ||
       lvalue->op == AST_OP(subscript) || lvalue->op == AST_OP(dot) ||
       lvalue->op == AST_OP(arrow));
  if (is_lvalue) {
    return ConstexprReferenceLocation(ctx, lvalue, result);
  }
  if (lvalue != NULL && lvalue->op == AST_OP(compound_literal)) {
    node = ConstexprInitializerExpression(
        ((CompoundLiteralASTNode*)lvalue)->initializer);
  }
  ConstexprValue value = {0};
  if (!EvaluateConstexprAddressValue(ctx, node, &value)) {
    return false;
  }
  ConstexprObject* temporary = NewConstexprObject(ctx, pointer_type, 1);
  ConstexprValue* slot =
      temporary != NULL ? ConstexprObjectSlot(temporary, 0) : NULL;
  if (slot == NULL || !StoreConstexprSlot(ctx, slot, pointer_type, value)) {
    return false;
  }
  *result = (ConstexprValue){.is_address = true,
                             .address_object = temporary,
                             .address_index = 0,
                             .address_slot = slot};
  return true;
}

static bool EvaluateConstexprReferenceInitializer(ConstEvalContext* ctx,
                                                  ASTNode* node,
                                                  TypeRecord* formal_object_type,
                                                  ConstexprValue* result) {
  if (formal_object_type != NULL && TypeIsPointer(formal_object_type)) {
    return ConstexprBindPointerReference(ctx, node, formal_object_type,
                                         result);
  }
  if (node != NULL && (node->op == AST_OP(dot) || node->op == AST_OP(arrow))) {
    ConstexprValue* slot = NULL;
    if (EvaluateConstexprObjectLValue(ctx, node, &slot, true)) {
      // Prefer the element form so the location compares equal to `&s.m`.
      ConstexprValue address = {0};
      if (EvaluateConstexprAddressValue(ctx, node, &address) &&
          address.address_object != NULL) {
        address.address_slot = slot;
        *result = address;
      } else {
        *result = (ConstexprValue){.is_address = true, .address_slot = slot};
      }
      return true;
    }
  }
  if (ConstexprReferenceLocation(ctx, node, result)) {
    return true;
  }
  // A reference parameter can bind to a class/array prvalue that has been
  // materialized into a temporary (e.g. the `const S&` source operand of a
  // defaulted `operator<=>` called as `S{...} <=> S{...}`).  Such a temporary is
  // not an addressable lvalue binding/slot, so evaluate it to an object and let
  // the reference alias that object directly; subsequent member accesses read it
  // through the pushed binding.
  ConstexprValue object_value;
  if (node != NULL && node->type != NULL && formal_object_type != NULL &&
      TypeIsStructOrUnion(formal_object_type) &&
      TypeIsStructOrUnion(node->type) &&
      !TypeEqual(node->type, formal_object_type) &&
      EvaluateConstexprConvertingConstruction(
          ctx, node, formal_object_type, /*allow_explicit=*/false,
          &object_value)) {
    *result = object_value;
    return true;
  }
  if (node != NULL && node->type != NULL && formal_object_type != NULL &&
      TypeIsStructOrUnion(formal_object_type) &&
      TypeIsStructOrUnion(node->type) &&
      !TypeEqual(node->type, formal_object_type)) {
    return false;
  }
  if (node != NULL && node->type != NULL &&
      (TypeIsStructOrUnion(node->type) || TypeIsFixedArray(node->type)) &&
      EvaluateConstexprObjectAccess(ctx, node, &object_value) &&
      object_value.is_object && object_value.object != NULL) {
    *result = object_value;
    return true;
  }
  // `const double& r = 2.5;` binds to a materialized scalar temporary.
  if (node != NULL && node->op == AST_OP(compound_literal) &&
      formal_object_type != NULL &&
      (TypeIsIntegral(formal_object_type) ||
       TypeIsFloatingPoint(formal_object_type))) {
    ConstexprValue value = {0};
    ConstexprObject* temporary = NewConstexprObject(ctx, formal_object_type, 1);
    ConstexprValue* slot =
        temporary != NULL ? ConstexprObjectSlot(temporary, 0) : NULL;
    if (slot == NULL ||
        !EvaluateConstexprValue(
            ctx,
            ConstexprInitializerExpression(
                ((CompoundLiteralASTNode*)node)->initializer),
            formal_object_type, &value) ||
        !StoreConstexprSlot(ctx, slot, formal_object_type, value)) {
      return false;
    }
    *result = (ConstexprValue){.is_address = true,
                               .address_object = temporary,
                               .address_index = 0,
                               .address_slot = slot};
    return true;
  }
  return EvaluateConstexprAddressValue(ctx, node, result);
}

bool ConstexprEvaluateAddressValue(ConstEvalContext* ctx, ASTNode* node,
                                   ConstexprValue* result) {
  return EvaluateConstexprAddressValue(ctx, node, result);
}

// Where a reference of |reference_type| initialized by |node| is bound.
bool ConstexprEvaluateReferenceBinding(ConstEvalContext* ctx, ASTNode* node,
                                       TypeRecord* reference_type,
                                       ConstexprValue* result) {
  return node != NULL && reference_type != NULL &&
         TypeIsReference(reference_type) && reference_type->next != NULL &&
         EvaluateConstexprReferenceInitializer(ctx, node,
                                               reference_type->next, result) &&
         result->is_address;
}

static bool BindConstexprReferenceArgument(ConstEvalContext* ctx,
                                           ASTNode* actual,
                                           TypeRecord* formal_object_type,
                                           ConstexprValue* value) {
  // A class prvalue materialized into a compound literal binds to that
  // temporary, the object its end-of-full-expression destructor destroys
  // (and that a move leaves empty).
  if (actual != NULL && actual->op == AST_OP(compound_literal) &&
      actual->type != NULL && TypeIsStructOrUnion(actual->type)) {
    CompoundLiteralASTNode* literal = (CompoundLiteralASTNode*)actual;
    Symbol* temporary =
        literal->sym != NULL && literal->sym->op == AST_OP(identifier)
            ? ((IdentifierASTNode*)literal->sym)->symbol
            : NULL;
    ConstexprValue object = {0};
    if (temporary != NULL && temporary->flags.is_temp) {
      ConstexprException* handled = ctx->exception;
      if (EvaluateConstexprInitializer(ctx, actual->type, actual, &object) &&
          object.is_object && object.object != NULL) {
        ConstexprRecordTemporary(ctx, temporary, object.object);
        *value = object;
        return true;
      }
      if (ctx->exception != handled) {
        return false;
      }
    }
  }
  ASTNode* binding_expr = ConstexprInitializerExpression(actual);
  if (binding_expr == NULL) {
    binding_expr = actual;
  }
  if (binding_expr != NULL &&
      (TypeIsIntegral(formal_object_type) ||
       TypeIsFloatingPoint(formal_object_type)) &&
      binding_expr->op == AST_OP(compound_literal)) {
    binding_expr = ConstexprInitializerExpression(
        ((CompoundLiteralASTNode*)binding_expr)->initializer);
  }
  if (binding_expr != NULL && formal_object_type != NULL &&
      TypeIsPointer(formal_object_type)) {
    return ConstexprBindPointerReference(ctx, binding_expr,
                                         formal_object_type, value);
  }
  if (binding_expr != NULL && binding_expr->op == AST_OP(contents)) {
    if (EvaluateConstexprAddressValue(
            ctx, ((UnaryASTNode*)binding_expr)->sub, value)) {
      return true;
    }
  }
  if (binding_expr != NULL && binding_expr->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)binding_expr)->symbol;
    if (symbol != NULL && TypeIsReference(symbol->type) &&
        (ConstexprReferenceLocation(ctx, binding_expr, value) ||
         EvaluateConstexprAddressValue(ctx, binding_expr, value))) {
      return true;
    }
  }
  if (binding_expr != NULL && binding_expr->op == AST_OP(cast) &&
      ((CastASTNode*)binding_expr)->kind != kCastBit &&
      TypeIsStructOrUnion(formal_object_type)) {
    ConstexprValue object_value = {0};
    ASTNode* operand = ((CastASTNode*)binding_expr)->expr;
    if (EvaluateConstexprObjectAccess(ctx, operand, &object_value) &&
        object_value.is_object && object_value.object != NULL) {
      *value = object_value;
      return true;
    }
  }
  if (ConstexprReferenceLocation(ctx, binding_expr, value)) {
    return true;
  }
  if (binding_expr != NULL && binding_expr->op == AST_OP(call)) {
    ConstexprValue call_value = {0};
    if (EvaluateConstexprCall(ctx, binding_expr, &call_value) &&
        (call_value.is_address ||
         (call_value.is_object && call_value.object != NULL))) {
      *value = call_value;
      return true;
    }
  }
  TypeRecord* plain_type = ConstexprPlainObjectType(formal_object_type);
  bool ok = EvaluateConstexprValue(ctx, binding_expr, plain_type, value);
  // `std::size(arr)` is a constant even when `arr` is not: the reference
  // parameter is unused and the result is the bound.  Bind the address of a
  // static array without reading it.  Element slots stay indeterminate, so a
  // later read of a non-constant element still fails.
  if (!ok && TypeIsFixedArray(plain_type) && binding_expr != NULL &&
      binding_expr->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)binding_expr;
    if (id->symbol != NULL) {
      ConstexprObject* object = NewConstexprObject(
          ctx, plain_type, ConstexprObjectSlotCount(plain_type));
      if (object != NULL) {
        ConstexprSetObjectValueState(object, kValueStateIndeterminate);
        *value = (ConstexprValue){
            .is_address = true,
            .address_object = object,
            .state = kValueStateValid,
        };
        ConstexprReleasePlainObjectType(formal_object_type, plain_type);
        return true;
      }
    }
  }
  // A reference parameter bound to a scalar prvalue (`const T&` of a literal)
  // has to be an addressable temporary.  The body may return that reference
  // (`return b < a ? b : a` in `std::min`), which needs the parameter's
  // address, while a later integer read still uses the stored value.
  if (ok && value != NULL && !value->is_address && !value->is_object &&
      (TypeIsIntegral(plain_type) || TypeIsFloatingPoint(plain_type))) {
    ConstexprObject* object = NewConstexprObject(ctx, plain_type, 1);
    ConstexprValue* slot =
        object != NULL ? ConstexprObjectSlot(object, 0) : NULL;
    if (slot == NULL) {
      ConstexprReleasePlainObjectType(formal_object_type, plain_type);
      return false;
    }
    *slot = *value;
    slot->is_object = false;
    slot->is_address = false;
    value->is_address = true;
    value->address_object = object;
    value->address_index = 0;
    value->address_slot = slot;
  }
  ConstexprReleasePlainObjectType(formal_object_type, plain_type);
  return ok;
}

// The address of an undefined weak symbol is null unless some other object
// defines it, so it is not known until link time.
static bool ConstexprIsUndefinedWeakAddress(ASTNode* node) {
  while (node != NULL) {
    if (node->op == AST_OP(cast)) {
      node = ((CastASTNode*)node)->expr;
    } else if (node->op == AST_OP(address)) {
      node = ((UnaryASTNode*)node)->sub;
    } else {
      break;
    }
  }
  if (node == NULL || node->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  return symbol != NULL && symbol->flags.is_weak && !symbol->flags.is_defined;
}

bool ConstexprPointerTruthHasSideEffects(ASTNode* node) {
  return node != NULL &&
         (node->op == AST_OP(call) || node->op == AST_OP(preinc) ||
          node->op == AST_OP(predec) || node->op == AST_OP(postinc) ||
          node->op == AST_OP(postdec) || node->op == AST_OP(assign) ||
          node->op == AST_OP(pluseq) || node->op == AST_OP(minuseq) ||
          node->op == AST_OP(comma) || node->op == AST_OP(stmt_expr));
}

bool ConstexprEvaluatePointerTruth(ConstEvalContext* ctx, ASTNode* node,
                                   int64_t* result) {
  if (node == NULL || node->type == NULL ||
      (!TypeIsPointer(node->type) && !TypeIsNullPointer(node->type)) ||
      ConstexprIsUndefinedWeakAddress(node)) {
    return false;
  }
  ConstexprValue value;
  if (ConstexprPointerTruthHasSideEffects(node)) {
    // Evaluated exactly once.  A p-code result is a host address or zero.
    if (!EvaluateConstexprValue(ctx, node, node->type, &value) ||
        value.is_object || value.is_floating) {
      return false;
    }
    if (!value.is_address) {
      *result = value.ivalue != 0;
      return true;
    }
  } else if (!EvaluateConstexprAddressValue(ctx, node, &value)) {
    // A constant pointer to a static object that is not itself constant has
    // no evaluator address, but is still non-null.
    Symbol* symbol = node->op == AST_OP(identifier)
                         ? ((IdentifierASTNode*)node)->symbol
                         : NULL;
    if (symbol == NULL || !TypeIsPointer(symbol->type) ||
        FindConstexprBinding(ctx, symbol) != NULL ||
        (!TypeIsConst(symbol->type) && !symbol->flags.is_constexpr) ||
        !symbol->flags.value_set) {
      return false;
    }
    Symbol* target = NULL;
    if (SymbolExtraOf(symbol)->constexpr_initializer == NULL) {
      target = (Symbol*)symbol->value.other;
    } else {
      ASTNode* initializer = ConstexprInitializerExpression(
          SymbolExtraOf(symbol)->constexpr_initializer);
      while (initializer != NULL && initializer->op == AST_OP(cast)) {
        initializer = ((CastASTNode*)initializer)->expr;
      }
      if (initializer != NULL && (initializer->op == AST_OP(string) ||
                                  initializer->op == AST_OP(string_wide))) {
        *result = 1;
        return true;
      }
      if (initializer == NULL || initializer->op != AST_OP(address)) {
        return false;
      }
      ASTNode* object = ((UnaryASTNode*)initializer)->sub;
      while (object != NULL) {
        if (object->op == AST_OP(cast)) {
          object = ((CastASTNode*)object)->expr;
        } else if (object->op == AST_OP(dot)) {
          object = ((BinaryASTNode*)object)->left;
        } else if (object->op == AST_OP(subscript)) {
          // Only an array element of a static object is known to be
          // non-null; a pointer operand may itself be null.
          object = ((BinaryASTNode*)object)->left;
          if (object == NULL || object->type == NULL ||
              !TypeIsArray(object->type)) {
            return false;
          }
        } else {
          break;
        }
      }
      if (object == NULL || object->op != AST_OP(identifier)) {
        return false;
      }
      target = ((IdentifierASTNode*)object)->symbol;
      if (target == NULL || target->flags.is_temp ||
          target->flags.is_argument ||
          (target->flags.is_local &&
           !StorageIs(target->storage, STO(static)))) {
        return false;
      }
    }
    if (target == NULL || (target->flags.is_weak && !target->flags.is_defined)) {
      return false;
    }
    *result = 1;
    return true;
  }
  value = ConstexprResolveForwardedAddress(value);
  if (value.is_object) {
    return false;
  }
  *result = value.address_binding != NULL || value.address_slot != NULL ||
            value.address_object != NULL || value.heap_block != NULL ||
            value.ivalue != 0;
  return true;
}

bool ConstexprEvaluatePointerComparison(ConstEvalContext* ctx, ASTNode* node,
                                        int64_t* result) {
  if (node == NULL ||
      (node->op != AST_OP(equal) && node->op != AST_OP(noteq) &&
       node->op != AST_OP(less) && node->op != AST_OP(lesseq) &&
       node->op != AST_OP(greater) && node->op != AST_OP(greatereq))) {
    return false;
  }
  BinaryASTNode* binary = (BinaryASTNode*)node;
  if (ConstexprIsUndefinedWeakAddress(binary->left) ||
      ConstexprIsUndefinedWeakAddress(binary->right)) {
    return false;
  }
  bool left_is_pointer =
      binary->left != NULL && binary->left->type != NULL &&
      (TypeIsPointer(binary->left->type) ||
       TypeIsFixedArray(binary->left->type) ||
       TypeIsNullPointer(binary->left->type));
  bool right_is_pointer =
      binary->right != NULL && binary->right->type != NULL &&
      (TypeIsPointer(binary->right->type) ||
       TypeIsFixedArray(binary->right->type) ||
       TypeIsNullPointer(binary->right->type));
  if (!left_is_pointer && !right_is_pointer) {
    return false;
  }
  ConstexprValue left;
  ConstexprValue right;
  if (!EvaluateConstexprAddressValue(ctx, binary->left, &left) ||
      !EvaluateConstexprAddressValue(ctx, binary->right, &right)) {
    return false;
  }
  left = ConstexprResolveForwardedAddress(left);
  right = ConstexprResolveForwardedAddress(right);
  // P-code objects hold pointers as host addresses, and null as plain zero.
  ConstexprValue* sides[] = {&left, &right};
  for (size_t i = 0; i < 2; i++) {
    if (sides[i]->external || sides[i]->state != kValueStateValid) {
      return false;
    }
    if (!sides[i]->is_address && !sides[i]->is_object &&
        !sides[i]->is_floating && sides[i]->ivalue == 0) {
      *sides[i] = (ConstexprValue){.is_address = true};
    }
  }
  if (!left.is_address || !right.is_address) {
    if (left.is_object || right.is_object ||
        (node->op != AST_OP(equal) && node->op != AST_OP(noteq))) {
      return false;
    }
    bool same;
    if (!left.is_address && !right.is_address) {
      same = left.ivalue == right.ivalue;
    } else {
      // A host address is never null; it cannot be ordered against an
      // AST-evaluated address.
      ConstexprValue* address = left.is_address ? &left : &right;
      if (address->address_binding != NULL || address->address_slot != NULL ||
          address->address_object != NULL || address->heap_block != NULL) {
        return false;
      }
      same = false;
    }
    *result = node->op == AST_OP(equal) ? same : !same;
    return true;
  }
  bool equal = ConstexprAddressEqual(left, right);
  if (node->op == AST_OP(equal) || node->op == AST_OP(noteq)) {
    // A static object is reachable through its binding or through its value's
    // object (`this` stored during construction), so differing handles may
    // still name the same storage.
    bool left_null = left.address_binding == NULL &&
                     left.address_slot == NULL && left.address_object == NULL;
    bool right_null = right.address_binding == NULL &&
                      right.address_slot == NULL &&
                      right.address_object == NULL;
    // Whether a past-the-end address equals the start of another object is
    // unspecified.
    if (!equal && !left_null && !right_null &&
        left.address_object != right.address_object &&
        (ConstexprAddressIsPastEnd(left) || ConstexprAddressIsPastEnd(right))) {
      return false;
    }
    if (!equal && !left_null && !right_null &&
        left.heap_block == NULL && right.heap_block == NULL &&
        (left.address_binding != right.address_binding ||
         left.address_slot != right.address_slot ||
         left.address_object != right.address_object)) {
      Symbol* left_symbol = NULL;
      Symbol* right_symbol = NULL;
      size_t left_offset = 0;
      size_t right_offset = 0;
      if (ConstexprStaticAddressTarget(&left, &left_symbol, &left_offset) &&
          ConstexprStaticAddressTarget(&right, &right_symbol, &right_offset)) {
        equal = left_symbol == right_symbol && left_offset == right_offset;
      }
    }
    *result = node->op == AST_OP(equal) ? equal : !equal;
    return true;
  }
  // Relational pointer comparisons are constant only when both pointers name
  // elements (or the one-past element) of the same array object.
  if (left.address_object == NULL ||
      left.address_object != right.address_object) {
    return false;
  }
  if (node->op == AST_OP(less)) {
    *result = left.address_index < right.address_index;
  } else if (node->op == AST_OP(lesseq)) {
    *result = left.address_index <= right.address_index;
  } else if (node->op == AST_OP(greater)) {
    *result = left.address_index > right.address_index;
  } else {
    *result = left.address_index >= right.address_index;
  }
  return true;
}

bool ConstexprEvaluatePointerDifference(ConstEvalContext* ctx, ASTNode* node,
                                        int64_t* result) {
  if (ctx == NULL || node == NULL || node->op != AST_OP(minus) ||
      result == NULL) {
    return false;
  }
  BinaryASTNode* difference = (BinaryASTNode*)node;
  if (difference->left == NULL || difference->right == NULL ||
      difference->left->type == NULL || difference->right->type == NULL ||
      !(TypeIsPointer(difference->left->type) ||
        TypeIsFixedArray(difference->left->type)) ||
      !(TypeIsPointer(difference->right->type) ||
        TypeIsFixedArray(difference->right->type))) {
    return false;
  }
  ConstexprValue left = {0};
  ConstexprValue right = {0};
  if (!EvaluateConstexprAddressValue(ctx, difference->left, &left) ||
      !EvaluateConstexprAddressValue(ctx, difference->right, &right)) {
    return false;
  }
  left = ConstexprResolveForwardedAddress(left);
  right = ConstexprResolveForwardedAddress(right);

  size_t left_index;
  size_t right_index;
  if (left.address_object != NULL &&
      left.address_object == right.address_object) {
    left_index = left.address_index;
    right_index = right.address_index;
  } else if (left.heap_block != NULL &&
             left.heap_block == right.heap_block) {
    size_t element_size = difference->left->type->next != NULL &&
            difference->left->type->next->size > 0
        ? (size_t)difference->left->type->next->size
        : 1;
    if (left.heap_index % element_size != 0 ||
        right.heap_index % element_size != 0) {
      return false;
    }
    left_index = left.heap_index / element_size;
    right_index = right.heap_index / element_size;
  } else if (ConstexprAddressEqual(left, right)) {
    *result = 0;
    return true;
  } else {
    return false;
  }

  if (left_index >= right_index) {
    size_t distance = left_index - right_index;
    if (distance > INT64_MAX) {
      return false;
    }
    *result = (int64_t)distance;
  } else {
    size_t distance = right_index - left_index;
    if (distance > INT64_MAX) {
      return false;
    }
    *result = -(int64_t)distance;
  }
  return true;
}

bool ConstexprSameObjectPointerDistance(ConstEvalContext* ctx,
                                        ASTNode* begin_expr, ASTNode* end_expr,
                                        size_t* count) {
  if (ctx == NULL || begin_expr == NULL || end_expr == NULL ||
      count == NULL) {
    return false;
  }
  ConstexprValue begin_value = {0};
  ConstexprValue end_value = {0};
  if (!EvaluateConstexprAddressValue(ctx, begin_expr, &begin_value) ||
      !EvaluateConstexprAddressValue(ctx, end_expr, &end_value)) {
    return false;
  }
  begin_value = ConstexprResolveForwardedAddress(begin_value);
  end_value = ConstexprResolveForwardedAddress(end_value);
  if (begin_value.address_object == NULL ||
      begin_value.address_object != end_value.address_object ||
      end_value.address_index < begin_value.address_index) {
    return false;
  }
  *count = (size_t)(end_value.address_index - begin_value.address_index);
  return true;
}

bool ConstexprEvaluatePointerDereferenceAsInteger(ConstEvalContext* ctx,
                                                  ASTNode* node,
                                                  int64_t* result) {
  if (node == NULL || node->op != AST_OP(contents)) {
    return false;
  }
  ConstexprValue value;
  return EvaluateConstexprAddressValue(ctx, node, &value) &&
         ConstexprValueAsInteger(value, result);
}

bool ConstexprEvaluatePointerDereferenceAsFloating(ConstEvalContext* ctx,
                                                   ASTNode* node,
                                                   double* result) {
  if (node == NULL || node->op != AST_OP(contents)) {
    return false;
  }
  ConstexprValue value;
  return EvaluateConstexprAddressValue(ctx, node, &value) &&
         ConstexprValueAsFloating(value, result);
}

ReflectionValue* ConstexprEvaluatePointerDereferenceAsReflection(
    ConstEvalContext* ctx, ASTNode* node) {
  if (node == NULL || node->op != AST_OP(contents)) {
    return NULL;
  }
  ConstexprValue value = {0};
  if (!EvaluateConstexprAddressValue(ctx, node, &value) ||
      value.is_object || value.is_address) {
    return NULL;
  }
  return (ReflectionValue*)(intptr_t)value.ivalue;
}

static ConstexprObject* ConstexprBaseSubobjectOfType(ConstEvalContext* ctx,
                                                     ConstexprObject* object,
                                                     TypeRecord* type);

static bool EvaluateConstexprObjectAddress(ConstEvalContext* ctx,
                                           ASTNode* node,
                                           ConstexprObject** object) {
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(address)) {
    UnaryASTNode* address = (UnaryASTNode*)node;
    ConstexprValue* slot = NULL;
    if (address->sub != NULL && address->sub->type != NULL &&
        (TypeIsStructOrUnion(address->sub->type) ||
         TypeIsFixedArray(address->sub->type)) &&
        EvaluateConstexprObjectLValue(ctx, address->sub, &slot, true) &&
        slot != NULL) {
      if (!slot->is_object || slot->object == NULL) {
        slot->is_object = true;
        slot->is_address = false;
        slot->is_floating = false;
        slot->ivalue = 0;
        slot->fvalue = 0;
        slot->object = NewConstexprObject(
            ConstexprSubobjectOwnerForSlot(ctx, slot), address->sub->type,
            ConstexprObjectSlotCount(address->sub->type));
      }
      *object = slot->object;
      return *object != NULL;
    }
    // `&(const B&)*p`: a qualification cast between class lvalues names the
    // object `p` points to.
    ASTNode* designated = address->sub;
    while (designated != NULL && designated->op == AST_OP(cast) &&
           designated->type != NULL && TypeIsStructOrUnion(designated->type) &&
           ((CastASTNode*)designated)->expr != NULL &&
           ((CastASTNode*)designated)->expr->type != NULL &&
           TypeIsStructOrUnion(((CastASTNode*)designated)->expr->type) &&
           ((CastASTNode*)designated)->expr->type->info.struct_info ==
               designated->type->info.struct_info) {
      designated = ((CastASTNode*)designated)->expr;
    }
    if (designated != address->sub && designated->op == AST_OP(contents) &&
        EvaluateConstexprObjectAddress(ctx, ((UnaryASTNode*)designated)->sub,
                                       object)) {
      return true;
    }
    ConstexprValue value;
    bool ok = EvaluateConstexprObjectAccess(ctx, address->sub, &value);
    if ((!ok || value.object == NULL) && address->sub != NULL) {
      ok = EvaluateConstexprValue(ctx, address->sub, address->sub->type,
                                  &value);
    }
    if (!ok || value.object == NULL) {
      return false;
    }
    *object = value.object;
    return true;
  }
  // A derived-to-base conversion of a class prvalue's address (`this` for a
  // base member called on `make()`) has no address slot to offset.  It is a
  // cast, or for a base at a nonzero offset the member call's `p + offset`.
  // The operand of an offset-0 cast may already carry the base type, so the
  // evaluated object's class decides.
  bool this_adjustment =
      node->op == AST_OP(plus) &&
      ((BinaryASTNode*)node)->right != NULL &&
      ASTNodeIsIntConstant(((BinaryASTNode*)node)->right);
  if (node->op == AST_OP(cast) || this_adjustment) {
    ASTNode* operand = this_adjustment ? ((BinaryASTNode*)node)->left
                                       : ((CastASTNode*)node)->expr;
    Struct* target = node->type != NULL &&
                             TypeIsStructOrUnionPointer(node->type)
                         ? node->type->next->info.struct_info
                         : NULL;
    ConstexprObject* derived = NULL;
    if (target != NULL && operand != NULL && operand->type != NULL &&
        TypeIsStructOrUnionPointer(operand->type) &&
        (!this_adjustment ||
         operand->type->next->info.struct_info != target) &&
        EvaluateConstexprObjectAddress(ctx, operand, &derived) &&
        derived != NULL && derived->type != NULL &&
        TypeIsStructOrUnion(derived->type)) {
      Struct* source = derived->type->info.struct_info;
      int base_offset = 0;
      bool related =
          this_adjustment
              ? source != target &&
                    TypeBaseOffset(derived->type, node->type->next,
                                   /*public_only=*/false, &base_offset) &&
                    base_offset ==
                        ASTNodeConstantValue(((BinaryASTNode*)node)->right)
              : source == target ||
                    StructIsDerivedFrom(source, target, /*public_only=*/false);
      if (related) {
        *object = ConstexprBaseSubobjectOfType(ctx, derived, node->type->next);
        if (*object != NULL) {
          return true;
        }
      }
    }
  }
  ConstexprValue value;
  if (EvaluateConstexprObjectAccess(ctx, node, &value) &&
      value.object != NULL) {
    *object = value.object;
    return true;
  }
  ConstexprValue address = {0};
  ConstexprValue pointee = {0};
  bool address_ok = EvaluateConstexprAddressValue(ctx, node, &address);
  if (address_ok &&
      address.address_object != NULL && address.address_index == 0 &&
      node->type != NULL && TypeIsPointer(node->type) &&
      TypeEqual(address.address_object->type, node->type->next)) {
    *object = address.address_object;
    return true;
  }
  if (address_ok && address.is_address &&
      ConstexprDereferenceAddress(address, &pointee) &&
      pointee.is_object && pointee.object != NULL) {
    *object = pointee.object;
    return true;
  }
  return false;
}

bool ConstexprEvaluateObjectAddress(ConstEvalContext* ctx, ASTNode* node,
                                    ConstexprObject** object) {
  return EvaluateConstexprObjectAddress(ctx, node, object);
}

bool ConstexprEvaluateCharacterSequence(ASTNode* pointer, size_t count,
                                        String* result) {
  if (pointer == NULL || result == NULL) {
    return false;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  ConstexprValue address = {0};
  ConstexprEvalMode mode = compiler->constexpr_eval_mode;
  compiler->constexpr_eval_mode = kConstexprEvalAST;
  bool evaluated = EvaluateConstexprAddressValue(&ctx, pointer, &address) &&
                   address.is_address;
  compiler->constexpr_eval_mode = mode;
  ConstexprObject* object = address.address_object;
  size_t index = address.address_index;
  if (evaluated && object == NULL && address.heap_block != NULL) {
    bool ok = address.heap_index + count <= address.heap_block->size;
    if (ok) {
      StringClear(result);
      for (size_t i = 0; i < count; i++) {
        StringAppendChar(result,
                         (char)address.heap_block->memory[address.heap_index +
                                                          i]);
      }
    }
    ConstEvalContextDestruct(&ctx);
    if (!ok) {
      StringClear(result);
    }
    return ok;
  }
  if (evaluated && object == NULL && address.address_slot != NULL &&
      address.address_slot->is_object) {
    object = address.address_slot->object;
    index = 0;
  }
  bool ok = evaluated && object != NULL && index <= object->slots.length &&
            count <= object->slots.length - index;
  if (ok) {
    StringClear(result);
    for (size_t i = 0; i < count; i++) {
      ConstexprValue* value =
          ConstexprObjectSlot(object, index + i);
      if (value == NULL || value->is_object || value->is_address ||
          value->is_floating) {
        ok = false;
        break;
      }
      StringAppendChar(result, (char)value->ivalue);
    }
  }
  ConstEvalContextDestruct(&ctx);
  if (!ok) {
    StringClear(result);
  }
  return ok;
}

Symbol* ConstexprFunctionDefinition(Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    return NULL;
  }
  Symbol* canonical = symbol->type->info.function.symbol;
  if (symbol->type->info.function.body == NULL &&
      symbol->value.func_defn == NULL && canonical != NULL &&
      canonical != symbol && canonical->type != NULL &&
      TypeIsFunction(canonical->type)) {
    symbol = canonical;
  }
  if (symbol->type->info.function.body == NULL &&
      symbol->type->info.function.cxx_member_owner != NULL) {
    TypeEnsureTemplateMemberFunctionDefinition(&compiler->syntax, symbol);
  }
  Symbol* definition = NULL;
  if (symbol->type->info.function.body != NULL) {
    definition = symbol;
  }
  if (definition == NULL &&
      symbol->type->info.function.template_origin != NULL &&
      symbol->type->template_arguments != NULL) {
    Symbol* origin = symbol->type->info.function.template_origin;
    Vector* args = symbol->type->template_arguments;
    definition = FindFunctionTemplateInstantiation(origin, symbol->type, args);
    if (definition == NULL) {
      TypeRecord* origin_type = origin->type;
      if (origin_type != NULL && TypeIsFunction(origin_type) &&
          FunctionExtraOf(&origin_type->info.function)
                  ->template_parameters.length == 0 &&
          origin->value.func_defn != NULL &&
          origin->value.func_defn->type != NULL &&
          TypeIsFunction(origin->value.func_defn->type) &&
          FunctionExtraOf(&origin->value.func_defn->type->info.function)
                  ->template_parameters.length > 0) {
        origin_type = origin->value.func_defn->type;
      }
      if (origin_type != NULL && TypeIsFunction(origin_type) &&
          FunctionExtraOf(&origin_type->info.function)
                  ->template_parameters.length > 0) {
        definition = TypeInstantiateFunctionTemplateWithCompletedArguments(
            &compiler->syntax, origin, args);
      }
    }
  }
  if (definition == NULL && symbol->value.func_defn != NULL &&
      symbol->value.func_defn->type != NULL &&
      TypeIsFunction(symbol->value.func_defn->type)) {
    definition = symbol->value.func_defn;
  }
  if (definition == NULL || definition->type == NULL ||
      !TypeIsFunction(definition->type) ||
      definition->type->info.function.body == NULL) {
    return NULL;
  }
  ASTNode* body = definition->type->info.function.body;
  bool being_analyzed = false;
  for (size_t i = 0; i < compiler->functions_being_analyzed.length; i++) {
    if (compiler->functions_being_analyzed.value.p[i] == definition->type) {
      being_analyzed = true;
      break;
    }
  }
  // A primary template body is intentionally only partially analyzed. Re-enter
  // semantic analysis only after instantiation has produced a fully concrete
  // function; otherwise dependent names and `if constexpr` conditions are
  // analyzed on the pattern itself (marking them kASTAnalyzed before
  // substitution), even when the template parameters do not appear in the
  // function's own parameter/return types.
  Struct* member_owner = definition->type->info.function.cxx_member_owner;
  bool is_template_pattern =
      TypeContainsTemplateParameter(definition->type) ||
      (definition->type->info.function.template_origin == NULL &&
       (definition->flags.is_template ||
        FunctionExtraOf(&definition->type->info.function)
                ->template_parameter_count > 0 ||
        (member_owner != NULL &&
         (member_owner->is_template ||
          member_owner->defining_template_scope_count > 0))));
  if ((body->flags & kASTAnalyzed) == 0 && !being_analyzed &&
      !is_template_pattern) {
    TypeRecord* saved_function = compiler->current_function;
    compiler->current_function = definition->type;
    ASTNode* declaration = NewVariableDeclarationASTNode(
        definition, NULL, definition->location);
    SemanticAnalyzeFunction(&compiler->syntax, declaration);
    ASTNodeDelete(declaration);
    compiler->current_function = saved_function;
  }
  return definition;
}

static TypeRecord* ConstexprPlainObjectType(TypeRecord* type) {
  if (type == NULL || GetQualifiers(type) == kQualPlain) {
    return type;
  }
  // Objects built for the result keep borrowing their type.
  if (TypeRecordCanIntern(type)) {
    return TypeRecordInternQualified(type, kQualPlain);
  }
  TypeRecord* plain = TypeRecordCopy(type);
  SetQualifiers(plain, kQualPlain);
  return plain;
}

static void ConstexprReleasePlainObjectType(TypeRecord* requested,
                                            TypeRecord* plain) {
  if (plain != NULL && plain != requested) {
    TypeRecordDelete(plain);
  }
}

static bool EvaluateConstexprConvertingConstruction(ConstEvalContext* ctx,
                                                    ASTNode* from,
                                                    TypeRecord* to,
                                                    bool allow_explicit,
                                                    ConstexprValue* result) {
  if (!CompilerIsCXX() || ctx == NULL || from == NULL || to == NULL ||
      result == NULL || !TypeIsStructOrUnion(to)) {
    return false;
  }
  TypeRecord* plain_to = ConstexprPlainObjectType(to);
  StructMember* ctor =
      CXXFindConvertingConstructorCandidate(plain_to, from,
                                            allow_explicit);
  if (ctor == NULL || ctor->symbol == NULL) {
    ConstexprReleasePlainObjectType(to, plain_to);
    return false;
  }
  Symbol* ctor_symbol = ctor->symbol;
  Symbol* callee = NULL;
  if (ctor_symbol->flags.is_template) {
    Vector actuals;
    VectorInit(&actuals);
    VectorAppend(&actuals, from);
    DiagnosticSuppressBegin();
    Symbol* candidate = TypeCreateFunctionTemplateCandidate(
        &compiler->syntax, ctor_symbol, NULL, &actuals,
        /*first_formal_arg=*/1);
    DiagnosticSuppressEnd();
    VectorDestruct(&actuals);
    if (candidate == NULL || candidate->type == NULL ||
        candidate->type->template_arguments == NULL) {
      if (candidate != NULL) {
        SymbolDelete(candidate);
      }
      ConstexprReleasePlainObjectType(to, plain_to);
      return false;
    }
    DiagnosticSuppressBegin();
    callee = TypeInstantiateFunctionTemplateWithCompletedArguments(
        &compiler->syntax, ctor_symbol,
        candidate->type->template_arguments);
    DiagnosticSuppressEnd();
    SymbolDelete(candidate);
  } else {
    callee = ConstexprFunctionDefinition(ctor_symbol);
  }
  if (callee == NULL || callee->type == NULL ||
      !TypeIsFunction(callee->type) ||
      !callee->type->info.function.is_constexpr ||
      callee->type->info.function.body == NULL ||
      !callee->type->info.function.is_constructor) {
    ConstexprReleasePlainObjectType(to, plain_to);
    return false;
  }
  *result = (ConstexprValue){.is_object = true};
  result->object =
      NewConstexprObject(ctx, plain_to, ConstexprObjectSlotCount(plain_to));
  Vector actuals;
  VectorInit(&actuals);
  VectorAppend(&actuals, from);
  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  ConstexprValue ignored = {0};
  bool bound = BindConstexprConstructorObjectActuals(
      ctx, callee, result->object, &actuals);
  bool evaluated =
      bound && EvaluateConstexprStatement(ctx,
                                          callee->type->info.function.body,
                                          callee->type->next, &ignored) ==
                   kConstexprStmtNormal;
  bool ok = evaluated;
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  VectorDestruct(&actuals);
  ConstexprReleasePlainObjectType(to, plain_to);
  return ok;
}

static Symbol* ConstexprCallSymbol(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(call)) {
    return NULL;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  ASTNode* callee = call->left;
  while (callee != NULL && callee->op == AST_OP(comma)) {
    callee = ((BinaryASTNode*)callee)->right;
  }
  if (callee == NULL || callee->op != AST_OP(identifier)) {
    return NULL;
  }
  Symbol* symbol = ((IdentifierASTNode*)callee)->symbol;
  Symbol* function = CompilerConstantFunctionPointerTarget(symbol);
  return function != NULL ? function : symbol;
}

// The function an indirect callee (`p()`, `(*p)()`, `s.fn()`) designates.
static Symbol* ConstexprIndirectCallTarget(ConstEvalContext* ctx,
                                           ASTNode* callee) {
  if (callee == NULL || callee->type == NULL) {
    return NULL;
  }
  ConstexprValue address = {0};
  bool located = false;
  if (TypeIsPointer(callee->type) && callee->type->next != NULL &&
      TypeIsFunction(callee->type->next)) {
    located = EvaluateConstexprAddressValue(ctx, callee, &address);
  } else if (TypeIsFunction(callee->type)) {
    located = ConstexprReferenceLocation(ctx, callee, &address);
  }
  if (!located) {
    return NULL;
  }
  address = ConstexprResolveForwardedAddress(address);
  return ConstexprAddressIsFunction(&address) ? address.address_binding->symbol
                                              : NULL;
}

static bool ConstexprParameterTypeSupported(TypeRecord* type) {
  return TypeIsIntegral(type) || TypeIsFloatingPoint(type) ||
         TypeIsFixedArray(type) || TypeIsStructOrUnion(type) ||
         TypeIsPointer(type) || TypeIsMemberPointer(type) ||
         TypeIsReference(type) || TypeIsReflection(type);
}

static bool ConstexprClassHasObjectState(TypeRecord* type) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return true;
  }
  Struct* str = type->info.struct_info;
  if (str->virtual_bases.length > 0 || str->virtual_members.length > 0) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member != NULL && !member->is_static && !member->is_member_function &&
        !member->is_using_declaration && !StructMemberIsNestedType(member)) {
      return true;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && ConstexprClassHasObjectState(base->type)) {
      return true;
    }
  }
  return false;
}

// A constexpr member call whose receiver is a function parameter has no object
// when the body is instantiated rather than invoked -- Abseil's
// `static_assert(SpecifierCount(i) == ParametersPassed(j))` with
// `ErrorMaker<B> SpecifierCount = {}`.  Value-initialize a temporary of the
// parameter's class type so stateless constexpr wrappers still fold.  A class
// with data members has a runtime value that is not known here.
static ConstexprObject* ConstexprValueInitParameterObject(
    ConstEvalContext* ctx, ASTNode* actual) {
  if (ctx == NULL || actual == NULL) {
    return NULL;
  }
  while (actual->op == AST_OP(address) || actual->op == AST_OP(contents)) {
    actual = ((UnaryASTNode*)actual)->sub;
    if (actual == NULL) {
      return NULL;
    }
  }
  if (actual->op != AST_OP(identifier)) {
    return NULL;
  }
  Symbol* symbol = ((IdentifierASTNode*)actual)->symbol;
  if (symbol == NULL || symbol->type == NULL) {
    return NULL;
  }
  TypeRecord* type = symbol->type;
  if (TypeIsPointer(type) || TypeIsReference(type)) {
    type = type->next;
  }
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      ConstexprClassHasObjectState(type)) {
    return NULL;
  }
  return NewConstexprObject(ctx, type, ConstexprObjectSlotCount(type));
}

// Applies the array-to-pointer conversion used for by-value call arguments.
// The semantic AST can retain the array identifier while recording the pointer
// formal type, so constant evaluation must form its address explicitly.
static bool EvaluateConstexprArgumentValue(ConstEvalContext* ctx,
                                           ASTNode* actual,
                                           TypeRecord* formal_type,
                                           ConstexprValue* result) {
  TypeRecord* source_type = actual != NULL ? actual->type : NULL;
  if (actual != NULL && actual->op == AST_OP(identifier) &&
      ((IdentifierASTNode*)actual)->symbol != NULL &&
      TypeIsArray(((IdentifierASTNode*)actual)->symbol->type)) {
    source_type = ((IdentifierASTNode*)actual)->symbol->type;
  }
  if (TypeIsPointer(formal_type) && TypeIsArray(source_type)) {
    if (actual->op == AST_OP(identifier) &&
        ConstexprStaticIdentifierAddress(
            ctx, ((IdentifierASTNode*)actual)->symbol, result)) {
      return true;
    }
    return EvaluateConstexprAddressValue(ctx, actual, result);
  }
  return EvaluateConstexprValue(ctx, actual, formal_type, result);
}

static bool BindConstexprActuals(ConstEvalContext* ctx, Symbol* function,
                                 Vector* actuals) {
  TypeRecord* func = function->type;
  size_t count = actuals->length;
  size_t named = func->info.function.prototype.length;
  if (func->info.function.varargs) {
    if (count < named) {
      return false;
    }
    count = named;
  } else if (count != named) {
    return false;
  }
  // Evaluate every actual argument in the *caller's* binding context before
  // binding any formal parameter.  Pushing a formal's binding eagerly (as the
  // arguments are evaluated one by one) would let a later actual resolve a
  // name against the freshly bound, not-yet-complete parameters instead of the
  // caller's arguments.  For example, the recursive call `gcd(b, a % b)` would
  // otherwise evaluate `a % b` after `a` had already been rebound to the value
  // of `b`, yielding `b % b == 0` and a wrong result.
  Symbol** formals = count > 0 ? malloc(count * sizeof(Symbol*)) : NULL;
  ConstexprValue* values = count > 0 ? malloc(count * sizeof(ConstexprValue)) : NULL;
  bool ok = true;
  for (size_t i = 0; i < count; i++) {
    Symbol* formal = func->info.function.prototype.value.p[i];
    ASTNode* actual = actuals->value.p[i];
    ConstexprValue value = {0};
    if (formal != NULL && StringEqual(&formal->name, "this")) {
      ConstexprObject* object = NULL;
      bool symbolic_external = false;
      // Const methods rewritten as `fn(&obj)`: bind a durable static address
      // for `this` so `return &member` stays link-time relocatable (protobuf
      // `class_data_.base()`).  Do not do this for constructors — durable
      // bindings reject stores and break constinit (Abseil AtomicHook).
      bool const_method_this =
          formal->type != NULL && TypeIsPointer(formal->type) &&
          formal->type->next != NULL && TypeIsConst(formal->type->next);
      ASTNode* static_receiver =
          actual != NULL && actual->op == AST_OP(address)
              ? ((UnaryASTNode*)actual)->sub
              : actual;
      if (const_method_this && static_receiver != NULL &&
          static_receiver->op == AST_OP(identifier)) {
        ConstexprValue address = {0};
        if (ConstexprStaticIdentifierAddress(
                ctx, ((IdentifierASTNode*)static_receiver)->symbol,
                &address) &&
            address.address_binding != NULL) {
          value = address;
          symbolic_external = true;
        }
      }
      if (!symbolic_external && actual != NULL && actual->op == AST_OP(identifier) &&
          ((IdentifierASTNode*)actual)->symbol != NULL &&
          StringEqual(&((IdentifierASTNode*)actual)->symbol->name, "this")) {
        ConstexprObject* fallback_object = NULL;
        TypeRecord* required_object_type =
            formal->type != NULL && TypeIsPointer(formal->type)
                ? formal->type->next : NULL;
        for (size_t binding_index = ctx->bindings.length;
             binding_index > 0; --binding_index) {
          ConstexprBinding* this_binding =
              ctx->bindings.value.p[binding_index - 1];
          if (this_binding->symbol != NULL &&
              StringEqual(&this_binding->symbol->name, "this") &&
              this_binding->object != NULL) {
            if (fallback_object == NULL) {
              fallback_object = this_binding->object;
            }
            if (required_object_type != NULL &&
                TypeEqual(this_binding->object->type,
                          required_object_type)) {
              object = this_binding->object;
              break;
            }
          }
        }
        if (object == NULL) {
          object = fallback_object;
        }
      }
      if (!symbolic_external && object == NULL &&
          !EvaluateConstexprObjectAddress(ctx, actual, &object)) {
        if (static_receiver != NULL &&
            static_receiver->op == AST_OP(identifier)) {
          ConstexprValue address = {0};
          if (ConstexprStaticIdentifierAddress(
                  ctx, ((IdentifierASTNode*)static_receiver)->symbol,
                  &address) &&
              address.address_binding != NULL &&
              address.address_binding->external &&
              address.address_binding->object != NULL) {
            value = address;
            symbolic_external = true;
          }
        }
        if (!symbolic_external) {
          object = ConstexprValueInitParameterObject(ctx, actual);
          if (object == NULL) {
            ok = false;
            break;
          }
        }
      }
      if (!symbolic_external) {
        value.is_object = true;
        value.object = object;
      }
    } else if (formal == NULL || actual == NULL ||
               !ConstexprParameterTypeSupported(formal->type)) {
      ok = false;
      break;
    } else if (TypeIsReference(formal->type)) {
      if (!BindConstexprReferenceArgument(ctx, actual, formal->type->next,
                                          &value)) {
        ok = false;
        break;
      }
    } else if (!EvaluateConstexprArgumentValue(ctx, actual, formal->type,
                                               &value)) {
      ok = false;
      break;
    }
    ConstexprRecordArgumentTemporary(ctx, actual, value);
    formals[i] = formal;
    values[i] = value;
  }
  if (ok) {
    for (size_t i = 0; i < count; i++) {
      PushConstexprBinding(ctx, formals[i], values[i]);
    }
  }
  free(formals);
  free(values);
  return ok;
}

static bool BindConstexprConstructorObjectActuals(ConstEvalContext* ctx,
                                                  Symbol* function,
                                                  ConstexprObject* object,
                                                  Vector* actuals) {
  if (object == NULL || function == NULL || function->type == NULL) {
    return false;
  }
  TypeRecord* func = function->type;
  size_t named = func->info.function.prototype.length;
  size_t formal_offset = 1;
  bool has_complete_object_parameter =
      named >= 2 &&
      func->info.function.prototype.value.p[1] != NULL &&
      StringEqual(
          &((Symbol*)func->info.function.prototype.value.p[1])->name,
          "__complete_object");
  size_t implicit = 1 + (has_complete_object_parameter ? 1 : 0);
  size_t named_actuals = named >= implicit ? named - implicit : 0;
  if (func->info.function.varargs) {
    if (actuals->length < named_actuals) {
      return false;
    }
  } else if (named !=
             actuals->length + 1 + (has_complete_object_parameter ? 1 : 0)) {
    return false;
  }
  Symbol* this_formal = func->info.function.prototype.value.p[0];
  if (this_formal == NULL || !StringEqual(&this_formal->name, "this")) {
    return false;
  }
  PushConstexprBinding(ctx, this_formal,
                       (ConstexprValue){.is_object = true, .object = object});
  if (has_complete_object_parameter) {
    Symbol* complete_formal = func->info.function.prototype.value.p[1];
    PushConstexprBinding(ctx, complete_formal,
                         (ConstexprValue){.ivalue = 1});
    formal_offset++;
  }
  for (size_t i = 0; i < named_actuals; i++) {
    Symbol* formal =
        func->info.function.prototype.value.p[i + formal_offset];
    ASTNode* actual = actuals->value.p[i];
    if (formal == NULL || actual == NULL ||
        !ConstexprParameterTypeSupported(formal->type)) {
      return false;
    }
    ConstexprValue value;
    if (TypeIsReference(formal->type)) {
      if (!BindConstexprReferenceArgument(ctx, actual, formal->type->next,
                                          &value)) {
        return false;
      }
    } else if (!EvaluateConstexprArgumentValue(ctx, actual, formal->type,
                                               &value)) {
      return false;
    }
    ConstexprRecordArgumentTemporary(ctx, actual, value);
    PushConstexprBinding(ctx, formal, value);
  }
  return true;
}

static bool ConstexprConstructorCandidateMatches(Symbol* candidate,
                                                 VectorASTNode* call) {
  if (candidate == NULL || candidate->type == NULL ||
      !TypeIsFunction(candidate->type) ||
      !candidate->type->info.function.is_constructor) {
    return false;
  }
  size_t named = candidate->type->info.function.prototype.length;
  size_t named_actuals = named > 0 ? named - 1 : 0;
  size_t actual_count = call->children != NULL ? call->children->length : 0;
  if (candidate->type->info.function.varargs) {
    if (actual_count < named_actuals) {
      return false;
    }
  } else if (named != actual_count + 1) {
    return false;
  }
  for (size_t a = 0; a < named_actuals; a++) {
    ASTNode* actual = call->children->value.p[a];
    Symbol* formal =
        candidate->type->info.function.prototype.value.p[a + 1];
    TypeRecord* formal_type =
        formal != NULL && TypeIsReference(formal->type)
            ? formal->type->next : formal != NULL ? formal->type : NULL;
    if (actual == NULL || actual->type == NULL || formal_type == NULL ||
        !TypeAssignmentCompatible(actual->type, formal_type)) {
      return false;
    }
  }
  return true;
}

Symbol* ConstexprRawConstructorCallSymbol(ASTNode* node, ASTNode** receiver) {
  if (node == NULL || node->op != AST_OP(call)) {
    return NULL;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL ||
      (call->left->op != AST_OP(dot) && call->left->op != AST_OP(arrow))) {
    return NULL;
  }
  BinaryASTNode* member_access = (BinaryASTNode*)call->left;
  if (member_access->left == NULL || member_access->right == NULL) {
    return NULL;
  }
  TypeRecord* receiver_type = member_access->left->type;
  if (member_access->base.op == AST_OP(arrow) &&
      TypeIsPointerOrArray(receiver_type)) {
    receiver_type = receiver_type->next;
  }
  if (!TypeIsStructOrUnion(receiver_type) ||
      receiver_type->info.struct_info == NULL) {
    return NULL;
  }

  StructMember* member = NULL;
  if (member_access->right->op == AST_OP(structmember)) {
    member = ((StructMemberASTNode*)member_access->right)->member;
  } else if (member_access->right->op == AST_OP(string)) {
    ConstantASTNode* member_name = (ConstantASTNode*)member_access->right;
    member = FindStructMember(receiver_type->info.struct_info,
                              member_name->value.string);
  }
  Symbol* arity_fallback = NULL;
  while (member != NULL) {
    if (member->symbol != NULL && member->symbol->type != NULL &&
        TypeIsFunction(member->symbol->type)) {
      Symbol* constructor_template =
          member->symbol->flags.is_template ? member->symbol : NULL;
      if (constructor_template == NULL &&
          member->symbol->value.func_defn != NULL &&
          member->symbol->value.func_defn->type != NULL &&
          TypeIsFunction(member->symbol->value.func_defn->type) &&
          FunctionExtraOf(&member->symbol->value.func_defn->type->info.function)
                  ->template_parameters.length > 0) {
        constructor_template = member->symbol->value.func_defn;
      }
      if (constructor_template != NULL) {
        DiagnosticSuppressBegin();
        Symbol* candidate = TypeCreateFunctionTemplateCandidate(
            &compiler->syntax, constructor_template, NULL, call->children,
            /*first_formal_arg=*/1);
        Symbol* instantiated =
            candidate != NULL && candidate->type != NULL &&
                    candidate->type->template_arguments != NULL
                ? TypeInstantiateFunctionTemplateWithCompletedArguments(
                      &compiler->syntax, constructor_template,
                      candidate->type->template_arguments)
                : NULL;
        DiagnosticSuppressEnd();
        if (candidate != NULL) {
          SymbolDelete(candidate);
        }
        if (instantiated != NULL && instantiated->type != NULL &&
            TypeIsFunction(instantiated->type) &&
            instantiated->type->info.function.is_constructor &&
            instantiated->type->info.function.prototype.length ==
                call->children->length + 1) {
          *receiver = member_access->left;
          return instantiated;
        }
      }
      for (Symbol* candidate = member->symbol->overload_next;
           candidate != NULL; candidate = candidate->overload_next) {
        if (ConstexprConstructorCandidateMatches(candidate, call)) {
          *receiver = member_access->left;
          return candidate;
        }
      }
      const Vector* instantiations =
          &FunctionExtraOf(&member->symbol->type->info.function)
               ->template_instantiations;
      for (size_t i = 0; i < instantiations->length; i++) {
        Symbol* candidate = instantiations->value.p[i];
        if (ConstexprConstructorCandidateMatches(candidate, call)) {
          *receiver = member_access->left;
          return candidate;
        }
      }
    }
    if (member->is_member_function &&
        ConstexprConstructorCandidateMatches(member->symbol, call)) {
      *receiver = member_access->left;
      return member->symbol;
    }
    if (arity_fallback == NULL && member->is_member_function &&
        member->symbol != NULL &&
        member->symbol->type != NULL && TypeIsFunction(member->symbol->type) &&
        member->symbol->type->info.function.is_constructor &&
        member->symbol->type->info.function.prototype.length ==
            call->children->length + 1) {
      arity_fallback = member->symbol;
    }
    member = member->overload_next;
  }
  if (arity_fallback != NULL) {
    *receiver = member_access->left;
  }
  return arity_fallback;
}

Symbol* ConstexprConstructorForObjectType(TypeRecord* type,
                                          size_t actual_count) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return NULL;
  }
  Struct* str = type->info.struct_info;
  CXXDeclarePendingSpecialMembers(str);
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    while (member != NULL) {
      if (member->is_member_function && member->symbol != NULL &&
          member->symbol->type != NULL &&
          TypeIsFunction(member->symbol->type) &&
          member->symbol->type->info.function.is_constructor) {
        size_t named = member->symbol->type->info.function.prototype.length;
        bool varargs = member->symbol->type->info.function.varargs;
        if (varargs ? actual_count + 1 >= named
                    : named == actual_count + 1) {
          return member->symbol;
        }
      }
      member = member->overload_next;
    }
  }
  return NULL;
}

static bool BindConstexprConstructorActuals(ConstEvalContext* ctx,
                                            Symbol* function,
                                            ASTNode* receiver,
                                            Vector* actuals) {
  if (receiver == NULL) {
    return BindConstexprActuals(ctx, function, actuals);
  }
  TypeRecord* func = function->type;
  size_t named = func->info.function.prototype.length;
  size_t named_actuals = named > 0 ? named - 1 : 0;
  if (func->info.function.varargs) {
    if (actuals->length < named_actuals) {
      return false;
    }
  } else if (named != actuals->length + 1) {
    return false;
  }
  Symbol* this_formal = func->info.function.prototype.value.p[0];
  if (this_formal == NULL || !StringEqual(&this_formal->name, "this")) {
    return false;
  }
  // Const non-constructor methods on a named static object: bind durable
  // `this` so `return &member` is link-time relocatable.  Not for
  // constructors — durable bindings reject stores (Abseil AtomicHook).
  ConstexprValue this_address = {0};
  bool static_ok =
      !func->info.function.is_constructor &&
      this_formal->type != NULL && TypeIsPointer(this_formal->type) &&
      this_formal->type->next != NULL && TypeIsConst(this_formal->type->next) &&
      receiver->op == AST_OP(identifier) &&
      ConstexprStaticIdentifierAddress(
          ctx, ((IdentifierASTNode*)receiver)->symbol, &this_address) &&
      this_address.address_binding != NULL;
  if (static_ok) {
    PushConstexprBinding(ctx, this_formal, this_address);
  } else {
    ConstexprObject* object = NULL;
    if (!EvaluateConstexprObjectAddress(ctx, receiver, &object)) {
      // A static object need not have a constant value for its address to be a
      // constant expression.  Preserve that symbolic address as `this`; reads
      // and writes still fail because the durable binding is marked external.
      ConstexprValue address = {0};
      if (receiver->op != AST_OP(identifier) ||
          !ConstexprStaticIdentifierAddress(
              ctx, ((IdentifierASTNode*)receiver)->symbol, &address) ||
          address.address_binding == NULL ||
          !address.address_binding->external ||
          address.address_binding->object == NULL) {
        return false;
      }
      PushConstexprBinding(ctx, this_formal, address);
    } else {
      PushConstexprBinding(ctx, this_formal,
                           (ConstexprValue){.is_object = true, .object = object});
    }
  }
  for (size_t i = 0; i < named_actuals; i++) {
    Symbol* formal = func->info.function.prototype.value.p[i + 1];
    ASTNode* actual = actuals->value.p[i];
    if (formal == NULL || actual == NULL ||
        !ConstexprParameterTypeSupported(formal->type)) {
      return false;
    }
    ConstexprValue value;
    if (TypeIsReference(formal->type)) {
      if (!BindConstexprReferenceArgument(ctx, actual, formal->type->next,
                                          &value)) {
        return false;
      }
    } else if (!EvaluateConstexprArgumentValue(ctx, actual, formal->type,
                                               &value)) {
      return false;
    }
    ConstexprRecordArgumentTemporary(ctx, actual, value);
    PushConstexprBinding(ctx, formal, value);
  }
  return true;
}

// Peel transparent initializer wrappers without collapsing a braced
// initializer, so that aggregate (array / struct) structure is preserved even
// for single-element initializers.  In particular a compound literal `T{...}`
// is reduced to its braced initializer.
static ASTNode* ConstexprAggregateInitializerExpression(ASTNode* initializer) {
  while (initializer != NULL) {
    switch (initializer->op) {
      case AST_OP(init):
        initializer = ((BinaryASTNode*)initializer)->right;
        break;
      case AST_OP(expr_init):
        initializer = ((ExpressionInitializerASTNode*)initializer)->expr;
        break;
      case AST_OP(compound_literal):
        initializer = ((CompoundLiteralASTNode*)initializer)->initializer;
        break;
      default:
        return initializer;
    }
  }
  return NULL;
}

ASTNode* ConstexprInitializerExpression(ASTNode* initializer) {
  while (initializer != NULL) {
    switch (initializer->op) {
      case AST_OP(init): {
        BinaryASTNode* init = (BinaryASTNode*)initializer;
        initializer = init->right;
        break;
      }
      case AST_OP(expr_init): {
        ExpressionInitializerASTNode* expr_init =
            (ExpressionInitializerASTNode*)initializer;
        initializer = expr_init->expr;
        break;
      }
      case AST_OP(braced_init): {
        BracedInitializerASTNode* braced =
            (BracedInitializerASTNode*)initializer;
        if (braced->initializers == NULL ||
            braced->initializers->length != 1) {
          return initializer;
        }
        initializer = braced->initializers->value.p[0];
        break;
      }
      case AST_OP(designated_init): {
        DesignatedInitializerASTNode* designated =
            (DesignatedInitializerASTNode*)initializer;
        initializer = designated->init;
        break;
      }
      default:
        return initializer;
    }
  }
  return NULL;
}

static bool PushConstexprSymbolValue(ConstEvalContext* ctx, Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL || !symbol->flags.value_set) {
    return false;
  }
  ConstexprValue value = {0};
  if (TypeIsFloatingPoint(symbol->type)) {
    value.is_object = false;
    value.object = NULL;
    value.is_floating = true;
    value.fvalue = symbol->value.fvalue;
    value.ivalue = (int64_t)symbol->value.fvalue;
  } else if (TypeIsIntegral(symbol->type)) {
    value.is_object = false;
    value.object = NULL;
    value.is_floating = false;
    value.ivalue = symbol->value.ivalue;
    value.fvalue = (double)symbol->value.ivalue;
  } else {
    return false;
  }
  PushConstexprBinding(ctx, symbol, value);
  return true;
}

static ASTNode* ConstexprFindClassResultCall(ASTNode* node) {
  if (node == NULL) {
    return NULL;
  }
  if (node->op == AST_OP(call)) {
    Symbol* symbol = ConstexprCallSymbol(node);
    if (symbol != NULL && symbol->name.value != NULL &&
        (strcmp(symbol->name.value, "current_exception") == 0 ||
         strcmp(symbol->name.value, "make_exception_ptr") == 0)) {
      return node;
    }
  }
  if (node->op == AST_OP(expr_init)) {
    return ConstexprFindClassResultCall(
        ((ExpressionInitializerASTNode*)node)->expr);
  }
  if (node->op == AST_OP(compound_literal)) {
    return ConstexprFindClassResultCall(
        ((CompoundLiteralASTNode*)node)->initializer);
  }
  if (node->op == AST_OP(braced_init)) {
    Vector* initializers = ((BracedInitializerASTNode*)node)->initializers;
    if (initializers != NULL) {
      for (size_t i = 0; i < initializers->length; i++) {
        ASTNode* result =
            ConstexprFindClassResultCall(initializers->value.p[i]);
        if (result != NULL) {
          return result;
        }
      }
    }
  }
  if (node->op == AST_OP(designated_init)) {
    return ConstexprFindClassResultCall(
        ((DesignatedInitializerASTNode*)node)->init);
  }
  ASTNodeShape shape = ASTNodeGetShape(node);
  if (shape == kASTShapeBinary) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    ASTNode* result = ConstexprFindClassResultCall(binary->left);
    return result != NULL ? result
                          : ConstexprFindClassResultCall(binary->right);
  }
  if (shape == kASTShapeVector) {
    VectorASTNode* vector = (VectorASTNode*)node;
    if (vector->children != NULL) {
      for (size_t i = 0; i < vector->children->length; i++) {
        ASTNode* result =
            ConstexprFindClassResultCall(vector->children->value.p[i]);
        if (result != NULL) {
          return result;
        }
      }
    }
  }
  return NULL;
}

static bool EvaluateConstexprVariableDeclarationInitializer(
    ConstEvalContext* ctx, VariableDeclarationASTNode* decl,
    ASTNode* decl_initializer) {
  if (decl == NULL || decl->symbol == NULL ||
      TypeIsFunction(decl->symbol->type)) {
    return false;
  }
  if (StorageIs(decl->symbol->storage, STO(static) | STO(thread))) {
    if (!CompilerCXXAtLeast(kLanguageStandardCXX23) ||
        !decl->symbol->flags.is_constexpr) {
      return false;
    }
  }
  bool directly_track_uninitialized_state =
      !TypeIsStructOrUnion(decl->symbol->type) ||
      decl->symbol->type->info.struct_info == NULL ||
      decl->symbol->type->info.struct_info->is_aggregate ||
      decl->symbol->type->info.struct_info->is_union;
  if (directly_track_uninitialized_state && decl_initializer == NULL &&
      (decl->symbol->storage == STO(implicit) ||
       StorageIs(decl->symbol->storage, STO(auto)) ||
       StorageIs(decl->symbol->storage, STO(register)))) {
    ValueState state = SymbolInitialValueState(decl->symbol);
    ConstexprValue value = {.state = state};
    if (TypeIsFixedArray(decl->symbol->type) ||
        TypeIsStructOrUnion(decl->symbol->type)) {
      value.is_object = true;
      value.state = kValueStateValid;
      value.object = NewConstexprObject(
          ctx, decl->symbol->type,
          ConstexprObjectSlotCount(decl->symbol->type));
      ConstexprSetObjectValueState(value.object, state);
    } else if (TypeIsFloatingPoint(decl->symbol->type)) {
      value.is_floating = true;
    }
    PushConstexprBinding(ctx, decl->symbol, value);
    return true;
  }
  if (PushConstexprSymbolValue(ctx, decl->symbol)) {
    return true;
  }
  if (TypeIsReflection(decl->symbol->type)) {
    ReflectionValue* reflection =
        ConstexprEvaluateReflectionExpression(ctx, decl_initializer);
    if (reflection == NULL) {
      return false;
    }
    PushConstexprBinding(
        ctx, decl->symbol,
        (ConstexprValue){.ivalue = (int64_t)(intptr_t)reflection});
    return true;
  }
  if (TypeIsPointer(decl->symbol->type) || TypeIsReference(decl->symbol->type)) {
    ASTNode* initializer = ConstexprInitializerExpression(decl_initializer);
    if (initializer == NULL) {
      if (TypeIsPointer(decl->symbol->type) &&
          StringStartsWith(&decl->symbol->name, "__invented__")) {
        ConstexprValue null_value = {0};
        ConstexprNullAddress(&null_value);
        PushConstexprBinding(ctx, decl->symbol, null_value);
        return true;
      }
      return false;
    }
    ConstexprValue value;
    bool ok = TypeIsReference(decl->symbol->type)
        ? EvaluateConstexprReferenceInitializer(ctx, initializer,
                                                decl->symbol->type->next, &value)
        : EvaluateConstexprAddressValue(ctx, initializer, &value);
    if (!ok) {
      return false;
    }
    PushConstexprBinding(ctx, decl->symbol, value);
    return true;
  }
  if (TypeIsFixedArray(decl->symbol->type) ||
      TypeIsStructOrUnion(decl->symbol->type)) {
    ASTNode* initializer = ConstexprInitializerExpression(decl_initializer);
    if (initializer == NULL &&
        CompilerCXXAtLeast(kLanguageStandardCXX26) &&
        TypeIsStructOrUnion(decl->symbol->type) &&
        decl->symbol->type->info.struct_info != NULL &&
        decl->symbol->type->info.struct_info->is_union) {
      ConstexprValue object_value = {
          .is_object = true,
          .object = NewConstexprObject(
              ctx, decl->symbol->type,
              ConstexprObjectSlotCount(decl->symbol->type)),
      };
      PushConstexprBinding(ctx, decl->symbol, object_value);
      return true;
    }
    if (initializer != NULL && initializer->op == AST_OP(stmt_expr) &&
        TypeIsFixedArray(decl->symbol->type)) {
      // `T a[n];` of class type: the statement expression runs each
      // element's constructor on `&a[i]`, so the array must exist first.
      ConstexprValue array_value = {
          .is_object = true,
          .object = NewConstexprObject(
              ctx, decl->symbol->type,
              ConstexprObjectSlotCount(decl->symbol->type)),
      };
      if (!ConstexprMaterializeClassElements(ctx, array_value.object)) {
        return false;
      }
      size_t mark = ctx->bindings.length;
      PushConstexprBinding(ctx, decl->symbol, array_value);
      if (!EvaluateConstexprVoidExpression(ctx, initializer)) {
        PopConstexprBindings(ctx, mark);
        return false;
      }
      return true;
    }
    ASTNode* result_call = ConstexprFindClassResultCall(initializer);
    if (result_call != NULL) {
      ConstexprValue object_value = {0};
      if (EvaluateConstexprCall(ctx, result_call, &object_value) &&
          object_value.is_object && object_value.object != NULL) {
        PushConstexprBinding(ctx, decl->symbol, object_value);
        return true;
      }
    }
    ASTNode* class_call = initializer;
    ASTNode* class_cleanup = NULL;
    // `(T(&tmp, args), tmp)` initializes from a constructed temporary; only a
    // trailing call is a temporary's cleanup.
    if (initializer != NULL && initializer->op == AST_OP(comma) &&
        ((BinaryASTNode*)initializer)->right != NULL &&
        ((BinaryASTNode*)initializer)->right->op != AST_OP(identifier)) {
      BinaryASTNode* comma = (BinaryASTNode*)initializer;
      class_call = comma->left;
      class_cleanup = comma->right;
    }
    if (class_call != NULL && class_call->op == AST_OP(call)) {
      ConstexprValue object_value = {0};
      if (EvaluateConstexprCall(ctx, class_call, &object_value) &&
          object_value.is_object && object_value.object != NULL) {
        PushConstexprBinding(ctx, decl->symbol, object_value);
        return class_cleanup == NULL ||
               EvaluateConstexprVoidExpression(ctx, class_cleanup);
      }
      object_value = (ConstexprValue){
          .is_object = true,
          .object = NewConstexprObject(
              ctx, decl->symbol->type,
              ConstexprObjectSlotCount(decl->symbol->type)),
      };
      if (StructHasVirtualBases(decl->symbol->type->info.struct_info) &&
          !ConstexprMaterializeBaseSubobjectSlots(ctx,
                                                  object_value.object)) {
        return false;
      }
      size_t mark = ctx->bindings.length;
      PushConstexprBinding(ctx, decl->symbol, object_value);
      if (!EvaluateConstexprConstructorCall(ctx, class_call) ||
          (class_cleanup != NULL &&
           !EvaluateConstexprVoidExpression(ctx, class_cleanup))) {
        PopConstexprBindings(ctx, mark);
        return false;
      }
      return true;
    }
    ConstexprValue object_value = {0};
    if (!EvaluateConstexprInitializer(ctx, decl->symbol->type,
                                      decl_initializer, &object_value)) {
      return false;
    }
    PushConstexprBinding(ctx, decl->symbol, object_value);
    return true;
  }
  if (!TypeIsIntegral(decl->symbol->type) &&
      !TypeIsFloatingPoint(decl->symbol->type)) {
    return false;
  }
  ASTNode* expr = ConstexprInitializerExpression(decl_initializer);
  if (expr == NULL) {
    return false;
  }
  ConstexprValue value;
  if (!EvaluateConstexprValue(ctx, expr, decl->symbol->type, &value)) {
    return false;
  }
  PushConstexprBinding(ctx, decl->symbol, value);
  return true;
}

static bool EvaluateConstexprDestructorCall(ConstEvalContext* ctx,
                                            ASTNode* node);
static bool EvaluateConstexprExceptionCall(ConstEvalContext* ctx,
                                           ASTNode* node, Symbol* symbol,
                                           ConstexprValue* result,
                                           bool* handled);

// Collects the temporary destructor calls trailing a full-expression,
// `((expr, a.~A()), b.~B())`, outermost first, and returns the expression they
// follow.
static ASTNode* ConstexprCollectTemporaryCleanups(ASTNode* expr,
                                                 Vector* cleanups) {
  while (expr != NULL && expr->op == AST_OP(comma)) {
    ASTNode* cleanup = ((BinaryASTNode*)expr)->right;
    if (cleanup == NULL || cleanup->op != AST_OP(call) ||
        (cleanup->flags & kASTTemporaryCleanupCall) == 0) {
      break;
    }
    VectorAppend(cleanups, cleanup);
    expr = ((BinaryASTNode*)expr)->left;
  }
  return expr;
}

// An exception leaving a full-expression destroys the temporaries it had
// already constructed, most recent first.  A temporary not yet reached has no
// live object and is skipped.
static bool ConstexprUnwindTemporaryCleanups(ConstEvalContext* ctx,
                                             Vector* cleanups) {
  ConstexprException* unwinding = ctx->exception;
  if (cleanups->length == 0 || unwinding == NULL || unwinding->handling) {
    return true;
  }
  unwinding->handling = true;
  ctx->unwinding_exceptions++;
  bool ok = true;
  for (size_t i = cleanups->length; ok && i > 0; i--) {
    ASTNode* cleanup = cleanups->value.p[i - 1];
    ASTNode* receiver = NULL;
    (void)ConstexprMemberCallSymbol(cleanup, &receiver);
    VectorASTNode* call = (VectorASTNode*)cleanup;
    if (receiver == NULL && call->children != NULL &&
        call->children->length > 0) {
      receiver = call->children->value.p[0];
    }
    ConstexprObject* object = NULL;
    if (receiver != NULL &&
        EvaluateConstexprObjectAddress(ctx, receiver, &object) &&
        object != NULL && !object->destroyed) {
      ok = EvaluateConstexprDestructorCall(ctx, cleanup);
    }
  }
  ctx->unwinding_exceptions--;
  unwinding->handling = false;
  return ok;
}

// The temporaries of a declaration's full-expression are destroyed after the
// variable is initialized: `(init(x, expr), x_tmp.~T(), ...)`.
static bool EvaluateConstexprVariableDeclaration(
    ConstEvalContext* ctx, VariableDeclarationASTNode* decl) {
  if (decl != NULL && decl->symbol != NULL &&
      StorageIs(decl->symbol->storage, STO(typedef))) {
    return true;
  }
  ASTNode* initializer = decl != NULL ? decl->initializer : NULL;
  Vector cleanups;
  VectorInit(&cleanups);
  while (initializer != NULL && initializer->op == AST_OP(comma) &&
         ((BinaryASTNode*)initializer)->right != NULL &&
         ((BinaryASTNode*)initializer)->right->type != NULL &&
         TypeIsVoid(((BinaryASTNode*)initializer)->right->type)) {
    VectorAppend(&cleanups, ((BinaryASTNode*)initializer)->right);
    initializer = ((BinaryASTNode*)initializer)->left;
  }
  ASTNode* initialized =
      initializer != NULL && initializer->op == AST_OP(init)
          ? ((BinaryASTNode*)initializer)->left : NULL;
  if (cleanups.length == 0 || initialized == NULL ||
      initialized->op != AST_OP(identifier) ||
      ((IdentifierASTNode*)initialized)->symbol != decl->symbol) {
    VectorDestruct(&cleanups);
    return EvaluateConstexprVariableDeclarationInitializer(
        ctx, decl, decl != NULL ? decl->initializer : NULL);
  }
  bool ok = EvaluateConstexprVariableDeclarationInitializer(ctx, decl,
                                                            initializer);
  for (size_t i = cleanups.length; ok && i > 0; i--) {
    ok = EvaluateConstexprVoidExpression(ctx, cleanups.value.p[i - 1]);
  }
  VectorDestruct(&cleanups);
  return ok;
}

bool ConstexprBindVariableDeclaration(ConstEvalContext* ctx,
                                      VariableDeclarationASTNode* decl) {
  return EvaluateConstexprVariableDeclaration(ctx, decl);
}

bool ConstexprBindExpansionRangeHidden(ConstEvalContext* ctx,
                                       VariableDeclarationASTNode* hidden_decl,
                                       ASTNode* init_expr) {
  if (ctx == NULL || hidden_decl == NULL || hidden_decl->symbol == NULL) {
    return false;
  }
  if (init_expr != NULL && init_expr->op == AST_OP(identifier)) {
    Symbol* range_symbol = ((IdentifierASTNode*)init_expr)->symbol;
    if (range_symbol != NULL && !range_symbol->flags.value_set &&
        SymbolExtraOf(range_symbol)->constexpr_initializer != NULL) {
      ConstexprEvaluateObjectConstantForSymbol(
          range_symbol, SymbolExtraOf(range_symbol)->constexpr_initializer);
    }
  }
  if (ConstexprBindVariableDeclaration(ctx, hidden_decl)) {
    return true;
  }
  if (init_expr == NULL) {
    return false;
  }
  TypeRecord* object_type = hidden_decl->symbol->type;
  if (object_type != NULL && TypeIsReference(object_type)) {
    object_type = object_type->next;
  }
  ConstexprValue value = {0};
  if (EvaluateConstexprObjectAccess(ctx, init_expr, &value) &&
      value.is_object && value.object != NULL) {
    PushConstexprBinding(ctx, hidden_decl->symbol, value);
    if (init_expr->op == AST_OP(identifier)) {
      Symbol* range_sym = ((IdentifierASTNode*)init_expr)->symbol;
      if (range_sym != NULL && range_sym != hidden_decl->symbol) {
        PushConstexprBinding(ctx, range_sym, value);
      }
    }
    return true;
  }
  if (object_type != NULL &&
      EvaluateConstexprReferenceInitializer(ctx, init_expr, object_type,
                                            &value)) {
    PushConstexprBinding(ctx, hidden_decl->symbol, value);
    if (init_expr->op == AST_OP(identifier)) {
      Symbol* range_sym = ((IdentifierASTNode*)init_expr)->symbol;
      if (range_sym != NULL && range_sym != hidden_decl->symbol) {
        PushConstexprBinding(ctx, range_sym, value);
      }
    }
    return true;
  }
  if (object_type != NULL &&
      EvaluateConstexprInitializer(ctx, object_type, init_expr, &value) &&
      value.is_object && value.object != NULL) {
    PushConstexprBinding(ctx, hidden_decl->symbol, value);
    if (init_expr->op == AST_OP(identifier)) {
      Symbol* range_sym = ((IdentifierASTNode*)init_expr)->symbol;
      if (range_sym != NULL && range_sym != hidden_decl->symbol) {
        PushConstexprBinding(ctx, range_sym, value);
      }
    }
    return true;
  }
  return false;
}

static bool EvaluateConstexprDeclarationList(ConstEvalContext* ctx,
                                             DeclarationListASTNode* node) {
  for (size_t i = 0; i < node->declarations->length; i++) {
    ASTNode* decl = node->declarations->value.p[i];
    if (decl == NULL) {
      return false;
    }
    // A function-scope static_assert was already diagnosed when the function
    // was instantiated.  It is not a runtime declaration, and rejecting it
    // here makes `FromInt64` (and any other constexpr function that opens with
    // static_assert) not a constant expression.
    if (decl->op == AST_OP(static_assert)) {
      continue;
    }
    if (decl->op != AST_OP(vardecl) ||
        !EvaluateConstexprVariableDeclaration(
            ctx, (VariableDeclarationASTNode*)decl)) {
      return false;
    }
  }
  return true;
}

static bool EvaluateConstexprCondition(ConstEvalContext* ctx, ASTNode* cond,
                                       bool* result) {
  int64_t value;
  if (!EvaluateTruthInContext(ctx, cond, &value)) {
    return false;
  }
  *result = value != 0;
  return true;
}

static ConstexprStatementResult ConstexprFailureStatementResult(
    ConstEvalContext* ctx) {
  return ConstexprHasPendingException(ctx) ? kConstexprStmtThrow
                                           : kConstexprStmtInvalid;
}

static bool ConstexprVoidExpressionThrows(ASTNode* expr) {
  if (expr == NULL) {
    return false;
  }
  if (expr->op == AST_OP(throw)) {
    return true;
  }
  if (expr->op == AST_OP(comma)) {
    BinaryASTNode* comma = (BinaryASTNode*)expr;
    return ConstexprVoidExpressionThrows(comma->left) ||
           ConstexprVoidExpressionThrows(comma->right);
  }
  return false;
}

static bool EvaluateConstexprStartLifetime(ConstEvalContext* ctx,
                                           ASTNode* expr) {
  if (expr == NULL || expr->op != AST_OP(builtin_start_lifetime)) {
    return false;
  }
  VectorASTNode* builtin = (VectorASTNode*)expr;
  if (builtin->children == NULL || builtin->children->length != 1) {
    return false;
  }
  ASTNode* operand = builtin->children->value.p[0];
  ConstexprValue address = {0};
  if (!EvaluateConstexprAddressValue(ctx, operand, &address)) {
    return false;
  }
  ConstexprObject* object = ConstexprAddressTargetObject(ctx, address);
  if (object == NULL && address.address_slot != NULL &&
      address.address_slot->is_object) {
    object = address.address_slot->object;
  }
  if (object == NULL) {
    return false;
  }
  object->lifetime_ended = false;
  if (TypeIsStructOrUnion(object->type) &&
      object->type->info.struct_info != NULL &&
      object->type->info.struct_info->is_union) {
    object->active_union_member = NULL;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot != NULL) {
      slot->lifetime_ended = true;
      if (slot->is_object && slot->object != NULL) {
        slot->object->lifetime_ended = true;
      }
    }
  }
  if (address.address_slot != NULL) {
    address.address_slot->lifetime_ended = false;
  }
  return true;
}

static bool EvaluateConstexprVoidExpression(ConstEvalContext* ctx,
                                            ASTNode* expr) {
  if (expr == NULL) {
    return true;
  }
  if (expr->op == AST_OP(throw)) {
    (void)ConstexprEvaluateThrowExpression(ctx, expr);
    return false;
  }
  if (expr->op == AST_OP(builtin_start_lifetime)) {
    return EvaluateConstexprStartLifetime(ctx, expr);
  }
  if (expr->op == AST_OP(builtin_observable_checkpoint)) {
    return true;
  }
  if (expr->op == AST_OP(stmt_expr)) {
    ASTNode* body = ((UnaryASTNode*)expr)->sub;
    if (body == NULL) {
      return true;
    }
    size_t mark = ctx->bindings.length;
    ConstexprValue ignored = {0};
    bool ok = EvaluateConstexprStatement(ctx, body, expr->type, &ignored) ==
              kConstexprStmtNormal;
    PopConstexprBindings(ctx, mark);
    return ok;
  }
  if (expr->op == AST_OP(comma)) {
    BinaryASTNode* comma = (BinaryASTNode*)expr;
    ASTNode* result_call = ConstexprFindClassResultCall(expr);
    Symbol* left_callee = comma->left != NULL &&
                                  comma->left->op == AST_OP(call)
                              ? ConstexprCallSymbol(comma->left)
                              : NULL;
    if (result_call != NULL && left_callee != NULL &&
        left_callee->type != NULL && TypeIsFunction(left_callee->type) &&
        left_callee->type->info.function.is_constructor) {
      VectorASTNode* constructor = (VectorASTNode*)comma->left;
      if (constructor->children != NULL &&
          constructor->children->length != 0) {
        ASTNode* destination = constructor->children->value.p[0];
        if (destination != NULL && destination->op == AST_OP(address)) {
          destination = ((UnaryASTNode*)destination)->sub;
        }
        ConstexprValue* slot = NULL;
        ConstexprValue value = {0};
        if (destination != NULL &&
            EvaluateConstexprObjectLValue(ctx, destination, &slot, true) &&
            EvaluateConstexprCall(ctx, result_call, &value) &&
            value.is_object && value.object != NULL && slot != NULL) {
          *slot = value;
          return true;
        }
      }
    }
    // Both operands are discarded-value expressions: a call yielding a class
    // object (such as `a = b` returning `A&`) runs for its effects and is not
    // read as a value.
    ConstexprValue ignored = {0};
    ASTNode* operands[2] = {comma->left, comma->right};
    for (size_t i = 0; i < 2; i++) {
      ASTNode* operand = operands[i];
      bool ok =
          operand == NULL || TypeIsVoid(operand->type) ||
                  (operand->op == AST_OP(call) &&
                   TypeIsStructOrUnion(operand->type)) ||
                  operand->op == AST_OP(comma) ||
                  operand->op == AST_OP(throw)
              ? EvaluateConstexprVoidExpression(ctx, operand)
              : EvaluateConstexprValue(ctx, operand, operand->type, &ignored);
      if (!ok) {
        return false;
      }
    }
    return true;
  }
  if (expr->op == AST_OP(cast)) {
    ASTNode* operand = ((CastASTNode*)expr)->expr;
    if (operand == NULL) {
      return true;
    }
    if (TypeIsVoid(operand->type) || operand->op == AST_OP(call) ||
        operand->op == AST_OP(comma) || operand->op == AST_OP(cast) ||
        operand->op == AST_OP(question) || operand->op == AST_OP(throw)) {
      return EvaluateConstexprVoidExpression(ctx, operand);
    }
    ConstexprValue ignored = {0};
    return EvaluateConstexprValue(ctx, operand, operand->type, &ignored);
  }
  if (expr->op == AST_OP(question) &&
      ASTNodeGetShape(expr) == kASTShapeBinary) {
    BinaryASTNode* question = (BinaryASTNode*)expr;
    if (question->right == NULL || question->right->op != AST_OP(colon) ||
        ASTNodeGetShape(question->right) != kASTShapeBinary) {
      return false;
    }
    bool condition = false;
    if (!EvaluateConstexprCondition(ctx, question->left, &condition)) {
      return false;
    }
    BinaryASTNode* colon = (BinaryASTNode*)question->right;
    ASTNode* arm = condition ? colon->left : colon->right;
    if (arm == NULL || TypeIsVoid(arm->type) || arm->op == AST_OP(call) ||
        arm->op == AST_OP(comma) || arm->op == AST_OP(question) ||
        arm->op == AST_OP(throw)) {
      return EvaluateConstexprVoidExpression(ctx, arm);
    }
    ConstexprValue ignored = {0};
    return EvaluateConstexprValue(ctx, arm, arm->type, &ignored);
  }
  if (expr->op != AST_OP(call)) {
    return true;
  }
  if (ConstexprIsDeallocationFunction(ConstexprCallSymbol(expr))) {
    return ConstexprEvaluateDeallocationCall(ctx, expr);
  }
  if (ConstexprIsReallocationFunction(ConstexprCallSymbol(expr))) {
    ConstexprValue ignored = {0};
    return ConstexprEvaluateReallocationCall(ctx, expr, &ignored);
  }
  ASTNode* receiver = NULL;
  Symbol* callee =
      ConstexprFunctionDefinition(ConstexprCallSymbol(expr));
  if (callee == NULL) {
    callee = ConstexprFunctionDefinition(
        ConstexprMemberCallSymbol(expr, &receiver));
  }
  if (callee == NULL) {
    callee =
        ConstexprFunctionDefinition(ConstexprVirtualCallSymbol(ctx, expr,
                                                               &receiver));
  }
  Symbol* named = ConstexprCallSymbol(expr);
  if (callee == NULL && named != NULL &&
      StringStartsWith(&named->name, "__davecc_exception_ptr_")) {
    // The exception_ptr runtime hooks have no definition; the evaluator
    // models them directly.
    bool handled = false;
    ConstexprValue ignored = {0};
    bool ok =
        EvaluateConstexprExceptionCall(ctx, expr, named, &ignored, &handled);
    if (handled) {
      return ok;
    }
  }
  if (callee == NULL || callee->type == NULL ||
      !TypeIsFunction(callee->type)) {
    return true;
  }
  if (callee->type->info.function.is_constructor) {
    return EvaluateConstexprConstructorCall(ctx, expr);
  }
  if (callee->type->info.function.is_destructor) {
    return EvaluateConstexprDestructorCall(ctx, expr);
  }
  ConstexprValue ignored = {0};
  return EvaluateConstexprCall(ctx, expr, &ignored);
}

static TypeRecord* ConstexprExceptionObjectType(TypeRecord* type) {
  while (type != NULL && TypeIsReference(type)) {
    type = type->next;
  }
  return type;
}

static bool ConstexprExceptionTypesMatch(TypeRecord* thrown,
                                         TypeRecord* caught) {
  thrown = ConstexprExceptionObjectType(thrown);
  caught = ConstexprExceptionObjectType(caught);
  if (thrown == NULL || caught == NULL) {
    return false;
  }
  TypeRecordQualifierOverlay thrown_overlay;
  TypeRecordQualifierOverlay caught_overlay;
  return TypeEqual(
      TypeRecordOverlayQualifiers(&thrown_overlay, thrown, kQualPlain),
      TypeRecordOverlayQualifiers(&caught_overlay, caught, kQualPlain));
}

static size_t ConstexprPublicBasePathCount(Struct* derived, Struct* target,
                                           size_t limit) {
  if (derived == NULL || target == NULL || limit == 0) {
    return 0;
  }
  size_t count = 0;
  for (size_t i = 0; i < derived->bases.length && count < limit; i++) {
    CXXBaseSpecifier* base = derived->bases.value.p[i];
    if (base == NULL || base->access != kAccessPublic ||
        base->type == NULL || !TypeIsStructOrUnion(base->type) ||
        base->type->info.struct_info == NULL) {
      continue;
    }
    Struct* base_struct = base->type->info.struct_info;
    if (base_struct == target) {
      count++;
    } else {
      count += ConstexprPublicBasePathCount(
          base_struct, target, limit - count);
    }
  }
  return count;
}

static bool ConstexprCatchMatches(CatchASTNode* handler,
                                  ConstexprException* exception) {
  if (handler == NULL || exception == NULL) {
    return false;
  }
  if (handler->is_catch_all) {
    return true;
  }
  if (handler->symbol == NULL) {
    return false;
  }
  if (ConstexprExceptionTypesMatch(exception->type, handler->symbol->type)) {
    return true;
  }
  TypeRecord* thrown = ConstexprExceptionObjectType(exception->type);
  TypeRecord* caught = ConstexprExceptionObjectType(handler->symbol->type);
  return TypeIsStructOrUnion(thrown) && TypeIsStructOrUnion(caught) &&
         thrown->info.struct_info != NULL && caught->info.struct_info != NULL &&
         ConstexprPublicBasePathCount(thrown->info.struct_info,
                                      caught->info.struct_info, 2) == 1;
}

static void ConstexprRemoveException(ConstEvalContext* ctx,
                                     ConstexprException* exception) {
  if (ctx == NULL || exception == NULL) {
    return;
  }
  if (ctx->exception == exception) {
    ctx->exception = exception->previous;
  } else {
    for (ConstexprException* current = ctx->exception;
         current != NULL && current->previous != NULL;
         current = current->previous) {
      if (current->previous == exception) {
        current->previous = exception->previous;
        break;
      }
    }
  }
  exception->active = false;
  exception->previous = NULL;
  if (exception->references != 0) {
    return;
  }
  if (exception->token != NULL) {
    ConstexprHeapFree(ctx, exception->token);
  }
  for (size_t i = 0; i < ctx->exception_handles.length; i++) {
    if (ctx->exception_handles.value.p[i] == exception) {
      ctx->exception_handles.value.p[i] = NULL;
      break;
    }
  }
  free(exception);
}

static bool ConstexprBindCatch(ConstEvalContext* ctx, CatchASTNode* handler,
                               ConstexprException* exception) {
  if (handler->symbol == NULL) {
    return true;
  }
  ConstexprValue value = exception->value;
  if (TypeIsReference(handler->symbol->type)) {
    value = (ConstexprValue){
        .is_address = true,
        .address_slot = &exception->value,
    };
  } else if (value.is_object) {
    TypeRecord* object_type =
        ConstexprExceptionObjectType(exception->type);
    ConstexprObject* copied = NULL;
    if (!ConstexprCopyConstructObject(ctx, object_type, value.object, &copied,
                                      false)) {
      return false;
    }
    value.object = copied;
  }
  PushConstexprBinding(ctx, handler->symbol, value);
  return true;
}

static Symbol* ConstexprFindDestructorSymbol(TypeRecord* type) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return NULL;
  }
  CXXDeclarePendingSpecialMembers(type->info.struct_info);
  for (size_t i = 0; i < type->info.struct_info->members.length; i++) {
    StructMember* member = type->info.struct_info->members.value.p[i];
    if (member != NULL && member->is_member_function &&
        member->symbol != NULL && member->symbol->type != NULL &&
        TypeIsFunction(member->symbol->type) &&
        member->symbol->type->info.function.is_destructor) {
      Symbol* destructor = ConstexprFunctionDefinition(member->symbol);
      if (destructor != NULL && destructor->type != NULL &&
          destructor->type->info.function.cxx_member_owner ==
              type->info.struct_info) {
        return destructor;
      }
    }
  }
  return NULL;
}

static bool ConstexprDestroyObjectMembersAndBases(ConstEvalContext* ctx,
                                                  TypeRecord* type,
                                                  ConstexprObject* object) {
  if (type == NULL || object == NULL || type->info.struct_info == NULL) {
    return true;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = str->members.length; i > 0; --i) {
    StructMember* member = str->members.value.p[i - 1];
    if (member == NULL || member->is_static || member->is_member_function ||
        member->symbol == NULL || member->symbol->type == NULL) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(
        object, ConstexprMemberStorageIndex(str, member));
    if (slot != NULL && slot->is_object && slot->object != NULL &&
        !EvaluateConstexprObjectDestructor(ctx, member->symbol->type,
                                           slot->object)) {
      return false;
    }
  }
  for (size_t i = str->bases.length; i > 0; --i) {
    CXXBaseSpecifier* base = str->bases.value.p[i - 1];
    if (base == NULL || base->is_virtual || base->type == NULL) {
      continue;
    }
    ConstexprValue* slot = ConstexprObjectSlot(
        object, ConstexprBaseStorageIndex(str, i - 1));
    if (slot != NULL && slot->is_object && slot->object != NULL &&
        !EvaluateConstexprObjectDestructor(ctx, base->type, slot->object)) {
      return false;
    }
  }
  return true;
}

static bool EvaluateConstexprObjectDestructor(ConstEvalContext* ctx,
                                              TypeRecord* object_type,
                                              ConstexprObject* object) {
  TypeRecord* type = ConstexprExceptionObjectType(object_type);
  if (type != NULL && object != NULL && object->type != NULL &&
      !TypeEqual(object->type, type) &&
      !TypeIsDerivedFrom(object->type, type)) {
    type = object->type;
  }
  if (type == NULL || !TypeIsStructOrUnion(type) || object == NULL ||
      type->info.struct_info == NULL) {
    return true;
  }
  Symbol* destructor = ConstexprFindDestructorSymbol(type);
  if (destructor != NULL && destructor->type != NULL &&
      destructor->type->info.function.is_virtual) {
    destructor = ConstexprResolveVirtualMember(object, destructor);
  }
  if (destructor == NULL || destructor->type == NULL ||
      destructor->type->info.function.is_trivial_special_member) {
    return ConstexprDestroyObjectMembersAndBases(ctx, type, object);
  }
  if (!destructor->type->info.function.is_constexpr) {
    return ConstexprDestroyObjectMembersAndBases(ctx, type, object);
  }
  if (destructor->type->info.function.body == NULL) {
    if (destructor->type->info.function.is_defaulted) {
      return ConstexprDestroyObjectMembersAndBases(ctx, type, object);
    }
    return false;
  }
  Vector actuals;
  VectorInit(&actuals);
  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  ConstexprValue ignored = {0};
  bool bound = BindConstexprConstructorObjectActuals(
      ctx, destructor, object, &actuals);
  ConstexprStatementResult destructor_result =
      bound ? EvaluateConstexprStatement(
                  ctx, destructor->type->info.function.body,
                  destructor->type->next, &ignored)
            : kConstexprStmtInvalid;
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  VectorDestruct(&actuals);
  if (destructor_result != kConstexprStmtNormal) {
    return false;
  }
  // The parser appends the member and base destructor calls to every
  // destructor body, so the body has already destroyed them.
  return true;
}

static bool EvaluateConstexprExceptionDestructor(
    ConstEvalContext* ctx, ConstexprException* exception) {
  if (exception == NULL || exception->destroyed ||
      exception->references != 0) {
    return true;
  }
  bool ok = EvaluateConstexprObjectDestructor(ctx, exception->type,
                                              exception->value.object);
  if (ok) {
    exception->destroyed = true;
  }
  return ok;
}

static ConstexprStatementResult EvaluateConstexprTry(
    ConstEvalContext* ctx, TryASTNode* try_stmt, TypeRecord* return_type,
    ConstexprValue* result) {
  size_t try_mark = ctx->bindings.length;
  ConstexprStatementResult try_result = EvaluateConstexprStatement(
      ctx, try_stmt->try_stmt, return_type, result);
  if (try_result != kConstexprStmtThrow) {
    return try_result;
  }
  if (!DestroyConstexprBindingsFromMark(ctx, try_mark)) {
    return kConstexprStmtInvalid;
  }
  ConstexprException* exception = ctx->exception;
  if (exception == NULL) {
    return kConstexprStmtInvalid;
  }
  for (size_t i = 0; i < try_stmt->catches->length; i++) {
    CatchASTNode* handler = try_stmt->catches->value.p[i];
    if (!ConstexprCatchMatches(handler, exception)) {
      continue;
    }
    size_t mark = ctx->bindings.length;
    exception->handling = true;
    if (!ConstexprBindCatch(ctx, handler, exception)) {
      exception->handling = false;
      return kConstexprStmtInvalid;
    }
    ConstexprObject* catch_object = NULL;
    if (handler->symbol != NULL &&
        !TypeIsReference(handler->symbol->type)) {
      ConstexprBinding* binding =
          FindConstexprBinding(ctx, handler->symbol);
      catch_object = binding != NULL ? binding->object : NULL;
    }
    exception->handlers++;
    ConstexprStatementResult handler_result = EvaluateConstexprStatement(
        ctx, handler->stmt, return_type, result);
    exception->handlers--;
    // An enclosing handler still handling this exception keeps it alive.
    bool enclosing_handler = exception->handlers > 0;
    if (handler_result != kConstexprStmtThrow &&
        ctx->exception == exception && !enclosing_handler &&
        !EvaluateConstexprExceptionDestructor(ctx, exception)) {
      ConstexprRemoveException(ctx, exception);
      return kConstexprStmtInvalid;
    }
    bool catch_destroyed =
        catch_object == NULL ||
        EvaluateConstexprObjectDestructor(
            ctx, handler->symbol->type, catch_object);
    PopConstexprBindings(ctx, mark);
    if (!catch_destroyed) {
      if (ctx->exception == exception) {
        ConstexprRemoveException(ctx, exception);
      }
      return kConstexprStmtInvalid;
    }
    bool exception_consumed =
        handler_result != kConstexprStmtThrow || ctx->exception != exception;
    if (exception_consumed && enclosing_handler) {
      exception->handling = true;
    } else if (exception_consumed) {
      ConstexprException* unwinding = ctx->exception;
      bool suppress_pending =
          unwinding != NULL && unwinding != exception && !unwinding->handling;
      if (suppress_pending) {
        unwinding->handling = true;
        ctx->unwinding_exceptions++;
      }
      bool destroyed = EvaluateConstexprExceptionDestructor(ctx, exception);
      if (suppress_pending) {
        ctx->unwinding_exceptions--;
        unwinding->handling = false;
      }
      if (!destroyed) {
        return kConstexprStmtInvalid;
      }
      ConstexprRemoveException(ctx, exception);
    }
    return handler_result;
  }
  return kConstexprStmtThrow;
}

// Runs the kASTEHCleanupOnly statements among body's first `end` statements
// for an exception leaving the block: each run of consecutive statements (one
// subobject) in emitted order, the runs in reverse construction order.
static bool EvaluateConstexprEHCleanups(ConstEvalContext* ctx,
                                        CompoundStatementASTNode* body,
                                        size_t end, TypeRecord* return_type) {
  ConstexprException* unwinding = ctx->exception;
  bool suppress_pending = unwinding != NULL && !unwinding->handling;
  if (suppress_pending) {
    unwinding->handling = true;
    ctx->unwinding_exceptions++;
  }
  bool ok = true;
  size_t i = end;
  while (ok && i > 0) {
    if (!(((ASTNode*)body->statements->value.p[i - 1])->flags &
          kASTEHCleanupOnly)) {
      i--;
      continue;
    }
    size_t run_end = i;
    while (i > 0 && (((ASTNode*)body->statements->value.p[i - 1])->flags &
                     kASTEHCleanupOnly)) {
      i--;
    }
    for (size_t j = i; ok && j < run_end; j++) {
      ConstexprValue ignored = {0};
      ok = EvaluateConstexprStatement(ctx, body->statements->value.p[j],
                                      return_type, &ignored) ==
           kConstexprStmtNormal;
    }
  }
  if (suppress_pending) {
    ctx->unwinding_exceptions--;
    unwinding->handling = false;
  }
  return ok;
}

static ConstexprStatementResult EvaluateConstexprCompound(
    ConstEvalContext* ctx, CompoundStatementASTNode* body,
    TypeRecord* return_type, ConstexprValue* result) {
  size_t mark = ctx->bindings.length;
  for (size_t i = 0; i < body->statements->length; i++) {
    ASTNode* stmt = body->statements->value.p[i];
    if (stmt->flags & kASTEHCleanupOnly) {
      // A constructor's partial-construction cleanup runs only when an
      // exception leaves the constructor.
      continue;
    }
    ConstexprStatementResult stmt_result =
        EvaluateConstexprStatement(ctx, stmt, return_type, result);
    if (stmt_result != kConstexprStmtNormal) {
      if (stmt_result == kConstexprStmtThrow) {
        if (!DestroyConstexprBindingsFromMark(ctx, mark) ||
            !EvaluateConstexprEHCleanups(ctx, body, i, return_type)) {
          return kConstexprStmtInvalid;
        }
        return kConstexprStmtThrow;
      }
      PopConstexprBindings(ctx, mark);
      return stmt_result;
    }
  }
  PopConstexprBindings(ctx, mark);
  return kConstexprStmtNormal;
}

static ConstexprStatementResult EvaluateConstexprWhile(
    ConstEvalContext* ctx, CombinedStatementASTNode* loop,
    TypeRecord* return_type, ConstexprValue* result) {
  for (;;) {
    bool condition;
    if (!EvaluateConstexprCondition(ctx, loop->cond, &condition)) {
      return ConstexprFailureStatementResult(ctx);
    }
    if (!condition) {
      return kConstexprStmtNormal;
    }
    ConstexprStatementResult stmt_result =
        EvaluateConstexprStatement(ctx, loop->stmt, return_type, result);
    switch (stmt_result) {
      case kConstexprStmtNormal:
      case kConstexprStmtContinue:
        break;
      case kConstexprStmtBreak:
        return kConstexprStmtNormal;
      default:
        return stmt_result;
    }
  }
}

static ConstexprStatementResult EvaluateConstexprDo(
    ConstEvalContext* ctx, CombinedStatementASTNode* loop,
    TypeRecord* return_type, ConstexprValue* result) {
  for (;;) {
    ConstexprStatementResult stmt_result =
        EvaluateConstexprStatement(ctx, loop->stmt, return_type, result);
    switch (stmt_result) {
      case kConstexprStmtNormal:
      case kConstexprStmtContinue:
        break;
      case kConstexprStmtBreak:
        return kConstexprStmtNormal;
      default:
        return stmt_result;
    }
    bool condition;
    if (!EvaluateConstexprCondition(ctx, loop->cond, &condition)) {
      return ConstexprFailureStatementResult(ctx);
    }
    if (!condition) {
      return kConstexprStmtNormal;
    }
  }
}

static ConstexprStatementResult EvaluateConstexprFor(
    ConstEvalContext* ctx, ForStatementASTNode* loop,
    TypeRecord* return_type, ConstexprValue* result) {
  size_t mark = ctx->bindings.length;
  if (loop->c1 != NULL) {
    if (loop->c1->op == AST_OP(decl_list)) {
      if (!EvaluateConstexprDeclarationList(ctx,
                                            (DeclarationListASTNode*)loop->c1)) {
        PopConstexprBindings(ctx, mark);
        return ConstexprFailureStatementResult(ctx);
      }
    } else {
      ConstexprValue ignored;
      if (!EvaluateConstexprValue(ctx, loop->c1, loop->c1->type, &ignored)) {
        PopConstexprBindings(ctx, mark);
        return ConstexprFailureStatementResult(ctx);
      }
    }
  }
  for (;;) {
    if (loop->c2 != NULL) {
      bool condition;
      if (!EvaluateConstexprCondition(ctx, loop->c2, &condition)) {
        PopConstexprBindings(ctx, mark);
        return ConstexprFailureStatementResult(ctx);
      }
      if (!condition) {
        PopConstexprBindings(ctx, mark);
        return kConstexprStmtNormal;
      }
    }
    ConstexprStatementResult stmt_result =
        EvaluateConstexprStatement(ctx, loop->stmt, return_type, result);
    switch (stmt_result) {
      case kConstexprStmtNormal:
      case kConstexprStmtContinue:
        break;
      case kConstexprStmtBreak:
        PopConstexprBindings(ctx, mark);
        return kConstexprStmtNormal;
      default:
        PopConstexprBindings(ctx, mark);
        return stmt_result;
    }
    if (loop->c3 != NULL) {
      ConstexprValue ignored;
      if (!EvaluateConstexprValue(ctx, loop->c3, loop->c3->type, &ignored)) {
        PopConstexprBindings(ctx, mark);
        return ConstexprFailureStatementResult(ctx);
      }
    }
  }
}

static bool ConstexprSwitchMatches(ConstEvalContext* ctx,
                                   CaseLabelASTNode* label,
                                   int64_t value,
                                   bool* matches) {
  (void)ctx;
  if (label->expr == NULL) {
    *matches = false;
    return true;
  }
  *matches = label->value == value;
  return true;
}

static ConstexprStatementResult EvaluateConstexprSwitchCompound(
    ConstEvalContext* ctx, SwitchStatementASTNode* sw,
    CompoundStatementASTNode* compound, int64_t value,
    TypeRecord* return_type, ConstexprValue* result) {
  bool active = false;
  bool matched = false;
  for (size_t i = 0; i < compound->statements->length; i++) {
    ASTNode* stmt = compound->statements->value.p[i];
    if (stmt == NULL) {
      continue;
    }
    if (stmt->op == AST_OP(case)) {
      CaseLabelASTNode* label = (CaseLabelASTNode*)stmt;
      bool label_matches;
      if (label->expr == NULL) {
        label_matches = !matched &&
                        (sw->default_node == NULL || sw->default_node == label);
      } else if (!ConstexprSwitchMatches(ctx, label, value, &label_matches)) {
        return kConstexprStmtInvalid;
      }
      if (label_matches) {
        active = true;
        matched = true;
      }
      if (active && label->stmt != NULL) {
        ConstexprStatementResult stmt_result =
            EvaluateConstexprStatement(ctx, label->stmt, return_type, result);
        if (stmt_result == kConstexprStmtBreak) {
          return kConstexprStmtNormal;
        }
        if (stmt_result != kConstexprStmtNormal) {
          return stmt_result;
        }
      }
      continue;
    }
    if (!active) {
      continue;
    }
    ConstexprStatementResult stmt_result =
        EvaluateConstexprStatement(ctx, stmt, return_type, result);
    if (stmt_result == kConstexprStmtBreak) {
      return kConstexprStmtNormal;
    }
    if (stmt_result != kConstexprStmtNormal) {
      return stmt_result;
    }
  }
  return kConstexprStmtNormal;
}

static ConstexprStatementResult EvaluateConstexprSwitch(
    ConstEvalContext* ctx, SwitchStatementASTNode* sw,
    TypeRecord* return_type, ConstexprValue* result) {
  int64_t value;
  if (!EvaluateIntegerExpressionInContext(ctx, sw->expr, &value)) {
    return ConstexprFailureStatementResult(ctx);
  }
  if (sw->stmt != NULL && sw->stmt->op == AST_OP(compound)) {
    return EvaluateConstexprSwitchCompound(ctx, sw,
                                           (CompoundStatementASTNode*)sw->stmt,
                                           value, return_type, result);
  }
  CaseLabelASTNode* selected = NULL;
  for (size_t i = 0; i < sw->cases.length; i++) {
    CaseLabelASTNode* label = sw->cases.value.p[i];
    bool matches;
    if (!ConstexprSwitchMatches(ctx, label, value, &matches)) {
      return kConstexprStmtInvalid;
    }
    if (matches) {
      selected = label;
      break;
    }
  }
  if (selected == NULL) {
    selected = sw->default_node;
  }
  if (selected == NULL || selected->stmt == NULL) {
    return kConstexprStmtNormal;
  }
  ConstexprStatementResult stmt_result =
      EvaluateConstexprStatement(ctx, selected->stmt, return_type, result);
  return stmt_result == kConstexprStmtBreak ? kConstexprStmtNormal
                                           : stmt_result;
}

static ConstexprStatementResult EvaluateConstexprStatementImpl(
    ConstEvalContext* ctx, ASTNode* stmt, TypeRecord* return_type,
    ConstexprValue* result);

static ConstexprStatementResult EvaluateConstexprStatement(
    ConstEvalContext* ctx, ASTNode* stmt, TypeRecord* return_type,
    ConstexprValue* result) {
  ConstexprStatementResult stmt_result =
      EvaluateConstexprStatementImpl(ctx, stmt, return_type, result);
  if (stmt_result != kConstexprStmtThrow) {
    return stmt_result;
  }
  Vector cleanups;
  VectorInit(&cleanups);
  if (stmt->op == AST_OP(expr)) {
    (void)ConstexprCollectTemporaryCleanups(
        ((ExpressionStatementASTNode*)stmt)->expr, &cleanups);
  } else if (stmt->op == AST_OP(return)) {
    (void)ConstexprCollectTemporaryCleanups(
        ((CombinedStatementASTNode*)stmt)->cond, &cleanups);
  } else if (stmt->op == AST_OP(vardecl)) {
    (void)ConstexprCollectTemporaryCleanups(
        ((VariableDeclarationASTNode*)stmt)->initializer, &cleanups);
  } else if (stmt->op == AST_OP(decl_list)) {
    Vector* declarations = ((DeclarationListASTNode*)stmt)->declarations;
    for (size_t i = 0; i < declarations->length; i++) {
      ASTNode* decl = declarations->value.p[i];
      if (decl != NULL && decl->op == AST_OP(vardecl)) {
        (void)ConstexprCollectTemporaryCleanups(
            ((VariableDeclarationASTNode*)decl)->initializer, &cleanups);
      }
    }
  }
  bool unwound = ConstexprUnwindTemporaryCleanups(ctx, &cleanups);
  VectorDestruct(&cleanups);
  return unwound ? kConstexprStmtThrow : kConstexprStmtInvalid;
}

static ConstexprStatementResult EvaluateConstexprStatementImpl(
    ConstEvalContext* ctx, ASTNode* stmt, TypeRecord* return_type,
    ConstexprValue* result) {
  if (stmt == NULL) {
    return kConstexprStmtNormal;
  }
  if (!ConstEvalStep(ctx)) {
    return kConstexprStmtInvalid;
  }
  switch (stmt->op) {
    case AST_OP(static_assert):
      return kConstexprStmtNormal;
    case AST_OP(decl_list):
      return EvaluateConstexprDeclarationList(
                 ctx, (DeclarationListASTNode*)stmt)
                 ? kConstexprStmtNormal
                 : ConstexprFailureStatementResult(ctx);
    case AST_OP(vardecl):
      return EvaluateConstexprVariableDeclaration(
                 ctx, (VariableDeclarationASTNode*)stmt)
                 ? kConstexprStmtNormal
                 : ConstexprFailureStatementResult(ctx);
    case AST_OP(expr): {
      ExpressionStatementASTNode* expr = (ExpressionStatementASTNode*)stmt;
      if (expr->expr == NULL) {
        return kConstexprStmtNormal;
      }
      if (expr->expr->op == AST_OP(call)) {
        ASTNode* receiver = NULL;
        Symbol* callee =
            ConstexprFunctionDefinition(ConstexprCallSymbol(expr->expr));
        if (callee == NULL) {
          callee = ConstexprFunctionDefinition(
              ConstexprMemberCallSymbol(expr->expr, &receiver));
        }
        if (callee == NULL) {
          callee = ConstexprFunctionDefinition(
              ConstexprVirtualCallSymbol(ctx, expr->expr, &receiver));
        }
        if (callee != NULL && callee->type != NULL &&
            TypeIsFunction(callee->type)) {
          bool ok = false;
          if (callee->type->info.function.is_constructor) {
            ok = EvaluateConstexprConstructorCall(ctx, expr->expr);
          } else if (callee->type->info.function.is_destructor) {
            ok = EvaluateConstexprDestructorCall(ctx, expr->expr);
          } else {
            ConstexprValue ignored = {0};
            ok = EvaluateConstexprCall(ctx, expr->expr, &ignored);
          }
          return ok ? kConstexprStmtNormal
                    : ConstexprFailureStatementResult(ctx);
        }
      }
      if (expr->expr->op == AST_OP(init) &&
          (expr->expr->flags & kASTValueInitMemzero) != 0) {
        // `m()` for a class or array member: zero-fill before any
        // constructor runs.
        ConstexprValue* slot = NULL;
        BinaryASTNode* init = (BinaryASTNode*)expr->expr;
        if (!EvaluateConstexprObjectLValue(ctx, init->left, &slot, true) ||
            slot == NULL) {
          return ConstexprFailureStatementResult(ctx);
        }
        if (slot->is_object) {
          ConstexprMarkDataMembers(ctx, slot->object, kValueStateValid);
        }
        return kConstexprStmtNormal;
      }
      if (expr->expr->op == AST_OP(init) &&
          ((BinaryASTNode*)expr->expr)->right != NULL &&
          ((BinaryASTNode*)expr->expr)->right->op == AST_OP(braced_init) &&
          TypeIsStructOrUnion(expr->expr->type)) {
        // `m{...}` for a class member, or `new T{...}`.
        BinaryASTNode* init = (BinaryASTNode*)expr->expr;
        ConstexprValue* slot = NULL;
        ConstexprValue value = {0};
        if (!EvaluateConstexprObjectLValue(ctx, init->left, &slot, true) ||
            slot == NULL ||
            !EvaluateConstexprInitializer(ctx, expr->expr->type, init->right,
                                          &value) ||
            !value.is_object || value.object == NULL) {
          return ConstexprFailureStatementResult(ctx);
        }
        *slot = value;
        return kConstexprStmtNormal;
      }
      if (expr->expr->op == AST_OP(throw)) {
        if (!ConstexprEvaluateThrowExpression(ctx, expr->expr)) {
          return ConstexprFailureStatementResult(ctx);
        }
        return kConstexprStmtThrow;
      }
      if (TypeIsVoid(expr->expr->type)) {
        // A reached throw-expression is not a core constant expression before
        // C++26. Other void expressions, including a conditional operator whose
        // arms are calls, still have to run so their side effects are visible.
        if (!CompilerCXXAtLeast(kLanguageStandardCXX26) &&
            ConstexprVoidExpressionThrows(expr->expr)) {
          return kConstexprStmtInvalid;
        }
        if (!EvaluateConstexprVoidExpression(ctx, expr->expr)) {
          if (!CompilerCXXAtLeast(kLanguageStandardCXX26)) {
            return kConstexprStmtInvalid;
          }
          return ConstexprFailureStatementResult(ctx);
        }
        return kConstexprStmtNormal;
      }
      ConstexprValue ignored;
      bool ok =
          EvaluateConstexprValue(ctx, expr->expr, expr->expr->type, &ignored);
      return ok ? kConstexprStmtNormal
                : ConstexprFailureStatementResult(ctx);
    }
    case AST_OP(contract_assert): {
      if (compiler->contract_semantic == kContractSemanticIgnore) {
        return kConstexprStmtNormal;
      }
      bool satisfied = false;
      ContractAssertASTNode* assertion = (ContractAssertASTNode*)stmt;
      ASTNode* predicate = assertion->predicate;
      if ((stmt->flags & kASTVirtualCallerContract) != 0 &&
          predicate != NULL && predicate->op == AST_OP(logor)) {
        predicate = ((BinaryASTNode*)predicate)->right;
      }
      return EvaluateConstexprCondition(ctx, predicate,
                                        &satisfied) &&
                     satisfied
                 ? kConstexprStmtNormal
                 : kConstexprStmtInvalid;
    }
    case AST_OP(compound):
      return EvaluateConstexprCompound(ctx, (CompoundStatementASTNode*)stmt,
                                       return_type, result);
    case AST_OP(try):
      if (!CompilerCXXAtLeast(kLanguageStandardCXX26)) {
        // Before C++26 a reached throw-expression is not a core constant
        // expression, even when a handler could catch it.  A non-throwing path
        // through a try block is nevertheless permitted.
        return EvaluateConstexprStatement(
            ctx, ((TryASTNode*)stmt)->try_stmt, return_type, result);
      }
      return EvaluateConstexprTry(ctx, (TryASTNode*)stmt, return_type, result);
    case AST_OP(if): {
      IfStatementASTNode* if_stmt = (IfStatementASTNode*)stmt;
      if (if_stmt->is_consteval) {
        return EvaluateConstexprStatement(
            ctx,
            if_stmt->consteval_negated ? if_stmt->else_part
                                       : if_stmt->if_part,
            return_type, result);
      }
      bool condition;
      if (!EvaluateConstexprCondition(ctx, if_stmt->cond, &condition)) {
        return ConstexprFailureStatementResult(ctx);
      }
      return EvaluateConstexprStatement(ctx,
                                        condition ? if_stmt->if_part
                                                  : if_stmt->else_part,
                                        return_type, result);
    }
    case AST_OP(while):
      return EvaluateConstexprWhile(ctx, (CombinedStatementASTNode*)stmt,
                                    return_type, result);
    case AST_OP(do):
      return EvaluateConstexprDo(ctx, (CombinedStatementASTNode*)stmt,
                                 return_type, result);
    case AST_OP(for):
      return EvaluateConstexprFor(ctx, (ForStatementASTNode*)stmt, return_type,
                                  result);
    case AST_OP(expansion_for):
      return kConstexprStmtInvalid;
    case AST_OP(switch):
      return EvaluateConstexprSwitch(ctx, (SwitchStatementASTNode*)stmt,
                                     return_type, result);
    case AST_OP(case): {
      CaseLabelASTNode* label = (CaseLabelASTNode*)stmt;
      return EvaluateConstexprStatement(ctx, label->stmt, return_type, result);
    }
    case AST_OP(label):
      return CompilerCXXAtLeast(kLanguageStandardCXX23)
                 ? EvaluateConstexprStatement(
                       ctx, ((LabelASTNode*)stmt)->stmt, return_type, result)
                 : kConstexprStmtInvalid;
    case AST_OP(goto):
      // P2242 permits a goto in a constexpr function definition, but a
      // constant-evaluated path still may not execute it.
      return kConstexprStmtInvalid;
    case AST_OP(return): {
      CombinedStatementASTNode* ret = (CombinedStatementASTNode*)stmt;
      ConstexprValue return_value = {0};
      if (ret->cond == NULL) {
        if (return_type != NULL && !TypeIsVoid(return_type)) {
          return kConstexprStmtInvalid;
        }
      } else if (!EvaluateConstexprValue(ctx, ret->cond, return_type,
                                         &return_value)) {
        return ConstexprFailureStatementResult(ctx);
      }
      if (ret->stmt != NULL) {
        ConstexprValue cleanup_value = {0};
        ConstexprStatementResult cleanup = EvaluateConstexprStatement(
            ctx, ret->stmt, return_type, &cleanup_value);
        if (cleanup != kConstexprStmtNormal) {
          return cleanup;
        }
      }
      *result = ConstexprResolveForwardedAddress(return_value);
      return kConstexprStmtReturn;
    }
    case AST_OP(break):
      return kConstexprStmtBreak;
    case AST_OP(continue):
      return kConstexprStmtContinue;
    default:
      return kConstexprStmtInvalid;
  }
}

static bool EvaluateConstexprFunctionBody(ConstEvalContext* ctx, TypeRecord* func,
                                          ConstexprValue* result) {
  if (func->info.function.body == NULL) {
    return false;
  }
  ConstexprStatementResult stmt_result = EvaluateConstexprStatement(
      ctx, func->info.function.body, func->next, result);
  return stmt_result == kConstexprStmtReturn ||
         (TypeIsVoid(func->next) && stmt_result == kConstexprStmtNormal);
}

static bool EvaluateConstexprFunctionContracts(
    ConstEvalContext* ctx, TypeRecord* func, ContractAssertionKind kind,
    ConstexprValue* result) {
  if (compiler->contract_semantic == kContractSemanticIgnore) {
    return true;
  }
  const Vector* assertions =
      &FunctionExtraOf(&func->info.function)->contract_assertions;
  for (size_t i = 0; i < assertions->length; i++) {
    ContractAssertion* assertion = assertions->value.p[i];
    if (assertion->kind != kind) {
      continue;
    }
    size_t mark = ctx->bindings.length;
    if (assertion->result_binding != NULL) {
      PushConstexprBinding(ctx, assertion->result_binding, *result);
    }
    bool satisfied = false;
    bool ok = EvaluateConstexprCondition(ctx, assertion->predicate,
                                         &satisfied) &&
              satisfied;
    PopConstexprBindings(ctx, mark);
    if (!ok) {
      return false;
    }
  }
  return true;
}

static ConstexprValue ConstexprValueFromBinding(ConstexprBinding* binding) {
  if (binding == NULL) {
    return (ConstexprValue){0};
  }
  return (ConstexprValue){
      .is_object = binding->object != NULL && !binding->is_address,
      .is_address = binding->is_address,
      .is_floating = binding->is_floating,
      .state = binding->state,
      .ivalue = binding->ivalue,
      .ihi = binding->ihi,
      .fvalue = binding->fvalue,
      .object = binding->object,
      .address_binding = binding->address_binding,
      .address_slot = binding->address_slot,
      .address_object = binding->address_object,
      .address_index = binding->address_index,
      .heap_block = binding->heap_block,
      .heap_index = binding->heap_index,
  };
}

static bool BindConstexprCallerContractParameters(ConstEvalContext* ctx,
                                                  TypeRecord* callee_func,
                                                  TypeRecord* caller_func) {
  if (callee_func == NULL || caller_func == NULL ||
      !TypeIsFunction(callee_func) || !TypeIsFunction(caller_func) ||
      callee_func->info.function.prototype.length !=
          caller_func->info.function.prototype.length) {
    return false;
  }
  for (size_t i = 0; i < callee_func->info.function.prototype.length; i++) {
    Symbol* callee_formal =
        callee_func->info.function.prototype.value.p[i];
    Symbol* caller_formal =
        caller_func->info.function.prototype.value.p[i];
    ConstexprBinding* binding = FindConstexprBinding(ctx, callee_formal);
    if (caller_formal == NULL || binding == NULL) {
      return false;
    }
    PushConstexprBinding(ctx, caller_formal,
                         ConstexprValueFromBinding(binding));
  }
  return true;
}

// Resolve a non-static member function call of the form `obj.f(args)` or
// `obj->f(args)` (including operator and conversion functions, which are
// member calls under the hood).  On success the receiver expression is
// returned through `*receiver` so the caller can bind it to the implicit
// `this` parameter.  Constructors are intentionally excluded: those have a
// dedicated evaluation path.
static Symbol* ConstexprMemberCallSymbol(ASTNode* node, ASTNode** receiver) {
  if (node == NULL || node->op != AST_OP(call)) {
    return NULL;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL ||
      (call->left->op != AST_OP(dot) && call->left->op != AST_OP(arrow))) {
    return NULL;
  }
  BinaryASTNode* member_access = (BinaryASTNode*)call->left;
  if (member_access->left == NULL || member_access->right == NULL ||
      member_access->right->op != AST_OP(structmember)) {
    return NULL;
  }
  StructMember* member = ((StructMemberASTNode*)member_access->right)->member;
  if (member == NULL || !member->is_member_function || member->symbol == NULL ||
      member->symbol->type == NULL ||
      !TypeIsFunction(member->symbol->type) ||
      member->symbol->type->info.function.is_constructor) {
    return NULL;
  }
  *receiver = member_access->left;
  return member->symbol;
}

static Symbol* ConstexprVirtualCallSymbol(ConstEvalContext* ctx, ASTNode* node,
                                          ASTNode** receiver) {
  if (ctx == NULL || node == NULL || node->op != AST_OP(call) ||
      receiver == NULL) {
    return NULL;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL || call->left->op != AST_OP(subscript) ||
      call->children == NULL || call->children->length == 0) {
    return NULL;
  }
  BinaryASTNode* vtable_slot = (BinaryASTNode*)call->left;
  if (vtable_slot->left == NULL ||
      (vtable_slot->left->op != AST_OP(dot) &&
       vtable_slot->left->op != AST_OP(arrow)) ||
      vtable_slot->right == NULL ||
      vtable_slot->right->op != AST_OP(number)) {
    return NULL;
  }
  ASTNode* vptr_node = ((BinaryASTNode*)vtable_slot->left)->right;
  if (vptr_node == NULL || vptr_node->op != AST_OP(structmember)) {
    return NULL;
  }
  StructMember* vptr = ((StructMemberASTNode*)vptr_node)->member;
  if (vptr == NULL || vptr->symbol == NULL ||
      !StringStartsWith(&vptr->symbol->name, "__vptr")) {
    return NULL;
  }
  int64_t virtual_index = ((ConstantASTNode*)vtable_slot->right)->value.ivalue;
  if (virtual_index < 0) {
    return NULL;
  }
  ASTNode* object_actual = call->children->value.p[0];
  ConstexprObject* object = NULL;
  if (!EvaluateConstexprObjectAddress(ctx, object_actual, &object) ||
      object == NULL || object->type == NULL ||
      !TypeIsStructOrUnion(object->type) ||
      object->type->info.struct_info == NULL ||
      (uint64_t)virtual_index >=
          object->type->info.struct_info->virtual_members.length) {
    return NULL;
  }
  StructMember* member =
      object->type->info.struct_info->virtual_members.value.p[virtual_index];
  if (member == NULL || member->symbol == NULL) {
    return NULL;
  }
  *receiver = object_actual;
  return member->symbol;
}

static bool ConstexprExceptionFunction(Symbol* symbol, const char* name) {
  return symbol != NULL && symbol->name.value != NULL &&
         strcmp(symbol->name.value, name) == 0;
}

// exception_ptr's pointer data member holds the token; member functions and
// nested types also occupy entries in the member list.
static ConstexprValue* ConstexprExceptionPtrTokenSlot(ConstexprObject* object) {
  TypeRecord* type = object != NULL ? object->type : NULL;
  Struct* str = type != NULL && TypeIsStructOrUnion(type)
                    ? type->info.struct_info : NULL;
  for (size_t i = 0; str != NULL && i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member != NULL && !member->is_member_function && !member->is_static &&
        member->symbol != NULL && member->symbol->type != NULL &&
        TypeIsPointer(member->symbol->type)) {
      return ConstexprObjectSlot(object,
                                 ConstexprMemberStorageIndex(str, member));
    }
  }
  return ConstexprObjectSlot(object, 0);
}

static ConstexprException* ConstexprFindExceptionHandle(
    ConstEvalContext* ctx, ConstexprValue value) {
  if (value.is_object && value.object != NULL) {
    ConstexprValue* slot = ConstexprExceptionPtrTokenSlot(value.object);
    if (slot == NULL) {
      return NULL;
    }
    value = *slot;
  }
  value = ConstexprResolveForwardedAddress(value);
  if (value.is_address && value.heap_block == NULL &&
      value.address_slot != NULL && value.address_slot->is_address &&
      value.address_slot->heap_block != NULL) {
    value = *value.address_slot;
  }
  void* token = NULL;
  if (value.is_address && value.heap_block != NULL) {
    token = value.heap_block->memory + value.heap_index;
  } else if (!value.is_address && !value.is_object) {
    token = (void*)(intptr_t)value.ivalue;
  }
  if (token == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < ctx->exception_handles.length; i++) {
    ConstexprException* exception = ctx->exception_handles.value.p[i];
    if (exception != NULL && exception->token == token) {
      return exception;
    }
  }
  return NULL;
}

static bool ConstexprEnsureExceptionToken(ConstEvalContext* ctx,
                                          ConstexprException* exception,
                                          ConstexprValue* value) {
  if (exception->token == NULL) {
    size_t allocation_size = 0;
    exception->token = ConstexprHeapMalloc(ctx, 1, &allocation_size);
    if (exception->token == NULL) {
      return false;
    }
  }
  return ConstexprHeapAddress(ctx, exception->token, 0, value);
}

static bool ConstexprMakeExceptionPtrValue(ConstEvalContext* ctx,
                                           TypeRecord* type,
                                           ConstexprException* exception,
                                           ConstexprValue* result) {
  ConstexprValue pointer = {0};
  if (exception != NULL) {
    if (!ConstexprEnsureExceptionToken(ctx, exception, &pointer)) {
      return false;
    }
    exception->references++;
  } else {
    ConstexprNullAddress(&pointer);
  }
  ConstexprObject* object =
      NewConstexprObject(ctx, type, ConstexprObjectSlotCount(type));
  ConstexprValue* slot = ConstexprExceptionPtrTokenSlot(object);
  if (slot == NULL) {
    return false;
  }
  *slot = pointer;
  *result = (ConstexprValue){.is_object = true, .object = object};
  return true;
}

static bool ConstexprExceptionCallArgument(ConstEvalContext* ctx,
                                           ASTNode* node,
                                           ConstexprValue* value) {
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->children == NULL || call->children->length == 0) {
    return false;
  }
  ASTNode* argument = call->children->value.p[0];
  if (!EvaluateConstexprValue(ctx, argument, argument->type, value)) {
    return false;
  }
  ConstexprRecordArgumentTemporary(ctx, argument, *value);
  return true;
}

static bool ConstexprIsExceptionStateFunction(Symbol* symbol) {
  if (symbol == NULL || symbol->name.value == NULL) {
    return false;
  }
  const char* name = symbol->name.value;
  return strncmp(name, "__davecc_exception_ptr_", 23) == 0 ||
         strcmp(name, "__davecc_uncaught_exceptions") == 0 ||
         strcmp(name, "current_exception") == 0 ||
         strcmp(name, "rethrow_exception") == 0 ||
         strcmp(name, "make_exception_ptr") == 0 ||
         strcmp(name, "uncaught_exceptions") == 0 ||
         strcmp(name, "uncaught_exception") == 0;
}

static bool EvaluateConstexprExceptionCall(ConstEvalContext* ctx,
                                           ASTNode* node, Symbol* symbol,
                                           ConstexprValue* result,
                                           bool* handled) {
  if (compiler->functions_being_analyzed.length != 0 &&
      ConstexprIsExceptionStateFunction(symbol)) {
    // These calls depend on the dynamic exception state. Do not fold them
    // while semantically analyzing a function body; evaluate them only when
    // that function is actually invoked as a constant expression.
    *handled = true;
    return false;
  }
  *handled = true;
  if (ConstexprExceptionFunction(symbol, "current_exception")) {
    return ConstexprMakeExceptionPtrValue(ctx, node->type, ctx->exception,
                                          result);
  }
  if (ConstexprExceptionFunction(symbol,
                                 "__davecc_exception_ptr_current")) {
    if (ctx->exception == NULL) {
      return ConstexprNullAddress(result);
    }
    ctx->exception->references++;
    return ConstexprEnsureExceptionToken(ctx, ctx->exception, result);
  }
  if (ConstexprExceptionFunction(symbol, "make_exception_ptr")) {
    VectorASTNode* call = (VectorASTNode*)node;
    if (call->children == NULL || call->children->length == 0) {
      return false;
    }
    ASTNode* argument = call->children->value.p[0];
    ConstexprValue value = {0};
    if (!EvaluateConstexprValue(ctx, argument, argument->type, &value)) {
      return false;
    }
    if (value.is_object) {
      TypeRecord* type = ConstexprExceptionObjectType(argument->type);
      ConstexprObject* copy = NULL;
      if (!ConstexprCopyConstructObject(ctx, type, value.object, &copy,
                                        false)) {
        return false;
      }
      value.object = copy;
    }
    ConstexprException* exception = calloc(1, sizeof(*exception));
    if (exception == NULL) {
      return false;
    }
    exception->type = argument->type;
    exception->value = value;
    exception->throw_node = node;
    exception->throw_location = node->location;
    VectorAppend(&ctx->exception_handles, exception);
    return ConstexprMakeExceptionPtrValue(ctx, node->type, exception, result);
  }
  if (ConstexprExceptionFunction(symbol, "__davecc_exception_ptr_retain") ||
      ConstexprExceptionFunction(symbol, "__davecc_exception_ptr_release")) {
    ConstexprValue argument = {0};
    if (!ConstexprExceptionCallArgument(ctx, node, &argument)) {
      return false;
    }
    ConstexprException* exception =
        ConstexprFindExceptionHandle(ctx, argument);
    if (exception == NULL) {
      // Retaining or releasing a null exception_ptr is a no-op.
      return argument.is_address && argument.heap_block == NULL;
    }
    if (ConstexprExceptionFunction(symbol,
                                   "__davecc_exception_ptr_retain")) {
      exception->references++;
      return true;
    }
    if (exception->references == 0) {
      return false;
    }
    exception->references--;
    if (exception->references == 0 && !exception->active) {
      if (!EvaluateConstexprExceptionDestructor(ctx, exception)) {
        return false;
      }
      ConstexprRemoveException(ctx, exception);
    }
    return true;
  }
  if (ConstexprExceptionFunction(symbol, "rethrow_exception") ||
      ConstexprExceptionFunction(symbol,
                                 "__davecc_exception_ptr_rethrow")) {
    ConstexprValue argument = {0};
    if (!ConstexprExceptionCallArgument(ctx, node, &argument)) {
      return false;
    }
    ConstexprException* exception =
        ConstexprFindExceptionHandle(ctx, argument);
    if (exception == NULL && ctx->exception != NULL) {
      // A nested_exception subobject may have been copied as part of the
      // enclosing exception object. If the copied opaque token cannot be
      // resolved through the subobject slot, use the most recently retained
      // inactive exception rather than keeping it on the active throw chain.
      for (size_t i = ctx->exception_handles.length; i > 0; --i) {
        ConstexprException* candidate =
            ctx->exception_handles.value.p[i - 1];
        if (candidate != NULL && !candidate->active &&
            candidate->references != 0) {
          exception = candidate;
          break;
        }
      }
    }
    if (exception == NULL) {
      return false;
    }
    if (ctx->exception == exception) {
      if (!exception->handling) {
        return false;
      }
      exception->handling = false;
      return false;
    }
    if (exception->active) {
      ConstexprRemoveException(ctx, exception);
      exception->active = true;
    }
    exception->previous = ctx->exception;
    exception->handling = false;
    exception->reported = false;
    exception->active = true;
    ctx->exception = exception;
    return false;
  }
  if (ConstexprExceptionFunction(symbol, "uncaught_exceptions") ||
      ConstexprExceptionFunction(symbol, "__davecc_uncaught_exceptions")) {
    int64_t count = ctx->unwinding_exceptions;
    for (ConstexprException* exception = ctx->exception;
         exception != NULL; exception = exception->previous) {
      if (!exception->handling) {
        count++;
      }
    }
    *result = (ConstexprValue){.ivalue = count};
    return true;
  }
  *handled = false;
  return false;
}

static bool ConstexprBitCastScalarType(TypeRecord* type) {
  return type != NULL && type->size > 0 && type->size <= 8 &&
         (TypeIsIntegral(type) || TypeIsFloatingPoint(type)) &&
         !TypeUsesLongDoubleRepresentation(type) && !TypeIsInt128(type);
}

static uint64_t ConstexprScalarBits(ConstexprValue value, TypeRecord* type) {
  uint64_t bits = 0;
  if (TypeIsFloatingPoint(type)) {
    double wide = 0;
    ConstexprValueAsFloating(value, &wide);
    if (type->size == sizeof(float)) {
      float narrow = (float)wide;
      memcpy(&bits, &narrow, sizeof(narrow));
    } else {
      memcpy(&bits, &wide, sizeof(wide));
    }
    return bits;
  }
  int64_t integer = 0;
  ConstexprValueAsInteger(value, &integer);
  bits = (uint64_t)integer;
  return type->size < 8 ? bits & ((UINT64_C(1) << (type->size * 8)) - 1)
                        : bits;
}

static ConstexprValue ConstexprScalarFromBits(uint64_t bits,
                                              TypeRecord* type) {
  if (TypeIsFloatingPoint(type)) {
    double wide = 0;
    if (type->size == sizeof(float)) {
      float narrow = 0;
      memcpy(&narrow, &bits, sizeof(narrow));
      wide = narrow;
    } else {
      memcpy(&wide, &bits, sizeof(wide));
    }
    return (ConstexprValue){
        .is_floating = true, .fvalue = wide, .ivalue = (int64_t)wide};
  }
  int shift = 64 - (int)type->size * 8;
  int64_t integer = (int64_t)bits;
  if (shift > 0 && !TypeIsUnsigned(type)) {
    integer = (int64_t)(bits << shift) >> shift;
  }
  return (ConstexprValue){.ivalue = integer};
}

static const char* const constexpr_memory_functions[] = {"memcpy", "memmove",
                                                         "memcmp"};

int ConstexprMemoryFunctionCall(ASTNode* node) {
  Symbol* symbol = ConstexprCallSymbol(node);
  if (node == NULL || node->op != AST_OP(call) || symbol == NULL ||
      symbol->name.value == NULL || !TypeIsFunction(symbol->type) ||
      symbol->type->info.function.is_constexpr) {
    return -1;
  }
  for (size_t i = 0; i < sizeof(constexpr_memory_functions) /
                             sizeof(constexpr_memory_functions[0]);
       i++) {
    if (strcmp(symbol->name.value, constexpr_memory_functions[i]) == 0) {
      return (int)i;
    }
  }
  return -1;
}

static bool ConstexprBitCastStructMember(StructMember* member) {
  return ConstexprPositionalDataMember(member) &&
         member->symbol->type != NULL &&
         !TypeIsFunction(member->symbol->type);
}

bool ConstexprClassHasData(TypeRecord* type) {
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str == NULL) {
    return true;
  }
  if (str->virtual_bases.length != 0) {
    return true;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    if (ConstexprBitCastStructMember(str->members.value.p[i])) {
      return true;
    }
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual ||
        ConstexprClassHasData(base->type)) {
      return true;
    }
  }
  return false;
}

// Writes `value`'s object representation to `bytes`, marking in `valid` the
// bytes that hold a value; padding and indeterminate scalars stay unmarked.
static bool ConstexprBitCastWrite(TypeRecord* type, ConstexprValue* value,
                                  unsigned char* bytes, BitSet* valid,
                                  size_t byte_offset) {
  if (type == NULL || value == NULL || type->size <= 0) {
    return false;
  }
  if (ConstexprBitCastScalarType(type)) {
    if (value->is_object || value->is_address) {
      return false;
    }
    if (value->state == kValueStateValid) {
      uint64_t bits = ConstexprScalarBits(*value, type);
      memcpy(bytes + byte_offset, &bits, (size_t)type->size);
      for (size_t b = 0; b < (size_t)type->size; b++) {
        BitSetInsert(valid, byte_offset + b);
      }
    }
    return true;
  }
  if (!value->is_object || value->object == NULL) {
    return false;
  }
  ConstexprObject* object = value->object;
  if (TypeIsFixedArray(type)) {
    TypeRecord* element = type->next;
    size_t count = type->info.array.size.fixed;
    if (element == NULL || element->size <= 0) {
      return false;
    }
    for (size_t i = 0; i < count; i++) {
      size_t offset = i * (size_t)element->size;
      if (!ConstexprBitCastWrite(element, ConstexprObjectSlot(object, i),
                                 bytes, valid, byte_offset + offset)) {
        return false;
      }
    }
    return true;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str == NULL || str->is_union || str->virtual_bases.length != 0) {
    return false;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL ||
        base->type->size <= 0) {
      return false;
    }
    // An empty base has no bytes of its own.
    if (!ConstexprClassHasData(base->type)) {
      continue;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i));
    if (!ConstexprBitCastWrite(base->type, slot, bytes, valid,
                               byte_offset + (size_t)base->byte_offset)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (!ConstexprBitCastStructMember(member)) {
      continue;
    }
    if (member->is_bit_field) {
      return false;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(object, ConstexprMemberStorageIndex(str, member));
    if (!ConstexprBitCastWrite(member->symbol->type, slot, bytes, valid,
                               byte_offset + (size_t)member->byte_offset)) {
      return false;
    }
  }
  return true;
}

// Builds a value of `type` from an object representation.  Every byte of a
// scalar must hold a value.
static bool ConstexprBitCastRead(ConstEvalContext* ctx, TypeRecord* type,
                                 const unsigned char* bytes,
                                 const BitSet* valid, size_t byte_offset,
                                 ConstexprValue* result) {
  if (type == NULL || type->size <= 0) {
    return false;
  }
  if (ConstexprBitCastScalarType(type)) {
    for (int i = 0; i < type->size; i++) {
      if (!BitSetContains(valid, byte_offset + (size_t)i)) {
        return false;
      }
    }
    uint64_t bits = 0;
    memcpy(&bits, bytes + byte_offset, (size_t)type->size);
    *result = ConstexprScalarFromBits(bits, type);
    return true;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (!TypeIsFixedArray(type) &&
      (str == NULL || str->is_union || str->virtual_bases.length != 0)) {
    return false;
  }
  ConstexprObject* object =
      NewConstexprObject(ctx, type, ConstexprObjectSlotCount(type));
  if (TypeIsFixedArray(type)) {
    TypeRecord* element = type->next;
    size_t count = type->info.array.size.fixed;
    if (element == NULL || element->size <= 0) {
      return false;
    }
    for (size_t i = 0; i < count; i++) {
      size_t offset = i * (size_t)element->size;
      ConstexprValue* slot = ConstexprObjectSlot(object, i);
      if (slot == NULL ||
          !ConstexprBitCastRead(ctx, element, bytes, valid,
                                byte_offset + offset, slot)) {
        return false;
      }
    }
  } else {
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      if (base == NULL || base->is_virtual || base->type == NULL) {
        return false;
      }
      ConstexprValue* slot =
          ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i));
      if (slot == NULL) {
        return false;
      }
      if (!ConstexprBitCastRead(ctx, base->type, bytes, valid,
                                byte_offset + (size_t)base->byte_offset,
                                slot)) {
        return false;
      }
    }
    for (size_t i = 0; i < str->members.length; i++) {
      StructMember* member = str->members.value.p[i];
      if (!ConstexprBitCastStructMember(member)) {
        continue;
      }
      ConstexprValue* slot = ConstexprObjectSlot(
          object, ConstexprMemberStorageIndex(str, member));
      if (member->is_bit_field || slot == NULL ||
          !ConstexprBitCastRead(ctx, member->symbol->type, bytes, valid,
                                byte_offset + (size_t)member->byte_offset,
                                slot)) {
        return false;
      }
    }
  }
  *result = (ConstexprValue){.is_object = true, .object = object};
  return true;
}

// The operand's object representation read as the target type.
static bool ConstexprEvaluateBitCast(ConstEvalContext* ctx, ASTNode* node,
                                     ConstexprValue* result) {
  CastASTNode* cast = (CastASTNode*)node;
  TypeRecord* to = cast->base.type;
  TypeRecord* from = cast->expr != NULL ? cast->expr->type : NULL;
  if (to == NULL || from == NULL || to->size <= 0 ||
      to->size != from->size ||
      !CXXTypeBitCastableInConstantExpression(to) ||
      !CXXTypeBitCastableInConstantExpression(from)) {
    return false;
  }
  ASTNode* operand = cast->expr;
  if (operand->op == AST_OP(compound_literal)) {
    // A prvalue operand, materialized so that code generation can address it.
    operand = ((CompoundLiteralASTNode*)operand)->initializer;
    if (ConstexprBitCastScalarType(from)) {
      operand = ConstexprInitializerExpression(operand);
    }
    if (operand == NULL) {
      return false;
    }
  }
  ConstexprValue value = {0};
  bool aggregate = TypeIsFixedArray(from) || TypeIsStructOrUnion(from);
  if (!(aggregate && EvaluateConstexprObjectAccess(ctx, operand, &value) &&
        value.is_object) &&
      !EvaluateConstexprValue(ctx, operand, from, &value)) {
    return false;
  }
  size_t size = (size_t)to->size;
  unsigned char* bytes = calloc(size, 1);
  BitSet valid;
  BitSetInit(&valid);
  bool ok = bytes != NULL &&
            ConstexprBitCastWrite(from, &value, bytes, &valid, 0) &&
            ConstexprBitCastRead(ctx, to, bytes, &valid, 0, result);
  free(bytes);
  BitSetDestruct(&valid);
  return ok;
}

bool ConstexprEvaluateBitCastAsInteger(ConstEvalContext* ctx, ASTNode* node,
                                       int64_t* result) {
  ConstexprValue value = {0};
  return ConstexprEvaluateBitCast(ctx, node, &value) &&
         ConstexprValueAsInteger(value, result);
}

bool ConstexprEvaluateBitCastAsFloating(ConstEvalContext* ctx, ASTNode* node,
                                        double* result) {
  ConstexprValue value = {0};
  return ConstexprEvaluateBitCast(ctx, node, &value) &&
         ConstexprValueAsFloating(value, result);
}

bool EvaluateConstexprCall(ConstEvalContext* ctx, ASTNode* node,
                                  ConstexprValue* result) {
  if (ctx->call_depth >= CONSTEXPR_MAX_CALL_DEPTH) {
    return false;
  }
  *result = (ConstexprValue){0};
  if (ConstexprMemoryFunctionCall(node) >= 0) {
    return false;
  }
  Symbol* allocation_symbol = ConstexprCallSymbol(node);
  bool exception_call = false;
  bool exception_result = EvaluateConstexprExceptionCall(
      ctx, node, allocation_symbol, result, &exception_call);
  if (exception_call) {
    return exception_result;
  }
  if (ConstexprIsAllocationFunction(allocation_symbol)) {
    return ConstexprEvaluateAllocationCall(ctx, node, result);
  }
  if (ConstexprIsDeallocationFunction(allocation_symbol)) {
    return ConstexprEvaluateDeallocationCall(ctx, node);
  }
  if (ConstexprIsReallocationFunction(allocation_symbol)) {
    return ConstexprEvaluateReallocationCall(ctx, node, result);
  }
  ASTNode* receiver = NULL;
  bool receiver_is_explicit_actual = false;
  VectorASTNode* call = (VectorASTNode*)node;
  TypeRecord* caller_contract_func =
      node->op == AST_OP(call) ? call->caller_contract_function : NULL;
  Symbol* call_symbol = allocation_symbol;
  Symbol* callee = ConstexprFunctionDefinition(call_symbol);
  if (callee == NULL) {
    callee =
        ConstexprFunctionDefinition(ConstexprMemberCallSymbol(node, &receiver));
  }
  if (callee == NULL) {
    callee =
        ConstexprFunctionDefinition(ConstexprVirtualCallSymbol(ctx, node,
                                                               &receiver));
    receiver_is_explicit_actual = callee != NULL;
  }
  if (callee == NULL && node->op == AST_OP(call)) {
    callee = ConstexprFunctionDefinition(
        ConstexprIndirectCallTarget(ctx, call->left));
  }
  if (callee == NULL || callee->type == NULL || !TypeIsFunction(callee->type)) {
    return false;
  }
  if (receiver != NULL && callee->type->info.function.is_virtual) {
    ConstexprObject* receiver_object = NULL;
    if (EvaluateConstexprObjectAddress(ctx, receiver, &receiver_object) &&
        receiver_object != NULL) {
      callee = ConstexprResolveVirtualMember(receiver_object, callee);
      if (callee == NULL || callee->type == NULL ||
          !TypeIsFunction(callee->type)) {
        return false;
      }
    }
  }
  TypeRecord* func = callee->type;
  CXXSpecialMemberKind special_member_kind =
      func->info.function.cxx_special_member_kind;
  if (special_member_kind == kCXXSpecialMemberCopyAssignment ||
      special_member_kind == kCXXSpecialMemberMoveAssignment) {
    ASTNode* assignment_actual =
        receiver != NULL
            ? receiver
            : call->children != NULL && call->children->length != 0
                  ? call->children->value.p[0] : NULL;
    ConstexprValue* assigned_slot = NULL;
    bool assignment_lvalue =
        assignment_actual != NULL &&
        EvaluateConstexprObjectLValue(
            ctx, assignment_actual, &assigned_slot, /*allow_object=*/true);
    ConstexprObject* assigned_object = NULL;
    if (!assignment_lvalue && assignment_actual != NULL) {
      ConstexprValue assigned_address = {0};
      bool address_ok = EvaluateConstexprAddressValue(
          ctx, assignment_actual, &assigned_address);
      if (address_ok) {
        assigned_slot = assigned_address.address_slot;
        assigned_object =
            ConstexprAddressTargetObject(ctx, assigned_address);
        if (assigned_slot == NULL &&
            assigned_address.address_object != NULL) {
          assigned_slot = ConstexprObjectSlot(
              assigned_address.address_object,
              assigned_address.address_index);
          if (assigned_slot != NULL && assigned_slot->is_object) {
            assigned_object = assigned_slot->object;
          }
        }
        if (assigned_slot == NULL) {
          assigned_slot =
              ConstexprSlotOwningObject(ctx, assigned_object);
        }
        assignment_lvalue =
            assigned_slot != NULL || assigned_object != NULL;
      }
    }
    if (assignment_lvalue && assigned_slot != NULL) {
      assigned_slot->lifetime_ended = false;
      if (assigned_slot->is_object && assigned_slot->object != NULL) {
        assigned_slot->object->lifetime_ended = false;
      }
    }
    if (assignment_lvalue && assigned_object != NULL) {
      assigned_object->lifetime_ended = false;
    }
    Struct* owner = func->info.function.cxx_member_owner;
    size_t source_index = receiver != NULL ? 0 : 1;
    if (func->info.function.is_trivial_special_member && owner != NULL &&
        owner->is_union && call->children != NULL &&
        call->children->length == source_index + 1) {
      ConstexprObject* destination = NULL;
      if (!EvaluateConstexprObjectAddress(ctx, assignment_actual,
                                          &destination) ||
          !ConstexprCopyObjectFrom(ctx, call->children->value.p[source_index],
                                   destination)) {
        return false;
      }
      *result = (ConstexprValue){.is_address = true,
                                 .address_object = destination};
      return true;
    }
  }
  if (callee->name.value != NULL &&
      strcmp(callee->name.value, "construct_at") == 0 &&
      call->children != NULL && call->children->length == 2 &&
      func->next != NULL && TypeIsPointer(func->next) &&
      func->next->next != NULL) {
    TypeRecord* target_type = func->next->next;
    ConstexprValue address = {0};
    ConstexprValue constructed = {0};
    bool address_ok = EvaluateConstexprAddressValue(
        ctx, call->children->value.p[0], &address);
    ASTNode* argument = call->children->value.p[1];
    TypeRecord* argument_type = argument != NULL ? argument->type : NULL;
    while (TypeIsReference(argument_type)) {
      argument_type = argument_type->next;
    }
    bool same_class_type =
        TypeIsStructOrUnion(argument_type) &&
        TypeIsStructOrUnion(target_type) &&
        argument_type->info.struct_info == target_type->info.struct_info;
    bool constructed_ok =
        address_ok &&
        (TypeIsStructOrUnion(target_type) &&
                 !same_class_type
             ? EvaluateConstexprConvertingConstruction(
                   ctx, call->children->value.p[1], target_type,
                   /*allow_explicit=*/true, &constructed)
             : EvaluateConstexprValue(ctx, call->children->value.p[1],
                                      target_type, &constructed));
    if (!address_ok || !constructed_ok) {
      return false;
    }
    if (address.heap_block != NULL) {
      // Character storage from an allocation; other storage is typed.
      if (!StoreConstexprHeapAddress(address, target_type, constructed)) {
        return false;
      }
      *result = address;
      return true;
    }
    ConstexprValue* slot = address.address_slot;
    if (slot == NULL && address.address_object != NULL) {
      slot = ConstexprObjectSlot(address.address_object,
                                 address.address_index);
    }
    if (slot == NULL && address.address_binding != NULL &&
        StoreConstexprBinding(ctx, address.address_binding, target_type,
                              constructed)) {
      if (address.address_binding->object != NULL) {
        address.address_binding->object->lifetime_ended = false;
      }
      *result = address;
      return true;
    }
    if (slot == NULL ||
        !StoreConstexprSlot(ctx, slot, target_type, constructed)) {
      return false;
    }
    slot->lifetime_ended = false;
    *result = address;
    return true;
  }
  if (!func->info.function.is_constexpr ||
      func->info.function.body == NULL ||
      func->info.function.is_constructor ||
      func->info.function.is_destructor) {
    return false;
  }
  // Refuse to interpret a body that is still being semantically analyzed (its
  // nodes are not yet fully typed); this is the recursive/mutually-recursive
  // constexpr case reached during the function's own analysis.
  for (size_t i = 0; i < compiler->functions_being_analyzed.length; i++) {
    if (compiler->functions_being_analyzed.value.p[i] == func) {
      return false;
    }
  }

  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  if (call->left != NULL && call->left->op == AST_OP(comma)) {
    ConstexprValue discarded;
    if (!EvaluateConstexprValue(
            ctx, ((BinaryASTNode*)call->left)->left,
            ((BinaryASTNode*)call->left)->left->type, &discarded)) {
      ctx->call_depth--;
      return false;
    }
  }
  // A member call binds the receiver to the implicit `this` parameter and the
  // explicit arguments to the remaining parameters; an ordinary call binds the
  // arguments positionally.  BindConstexprConstructorActuals implements exactly
  // the former (it is not constructor specific despite its name).
  bool bound =
      receiver != NULL && !receiver_is_explicit_actual
          ? BindConstexprConstructorActuals(ctx, callee, receiver,
                                            call->children)
          : BindConstexprActuals(ctx, callee, call->children);
  bool distinct_caller_contracts =
      caller_contract_func != NULL &&
      caller_contract_func->info.function.symbol != callee;
  bool caller_bound =
      !distinct_caller_contracts ||
      (bound && BindConstexprCallerContractParameters(
                    ctx, func, caller_contract_func));
  bool caller_pre =
      caller_bound &&
      (!distinct_caller_contracts ||
       EvaluateConstexprFunctionContracts(
           ctx, caller_contract_func, kContractPrecondition, result));
  bool pre =
      bound && caller_pre &&
      EvaluateConstexprFunctionContracts(
          ctx, func, kContractPrecondition, result);
  bool tracks_destroyed_lifetime =
      callee->name.value != NULL &&
      strcmp(callee->name.value, "destroy_at") == 0;
  ConstexprValue destroyed_address = {0};
  bool has_destroyed_address = false;
  if (tracks_destroyed_lifetime && bound &&
      func->info.function.prototype.length != 0) {
    Symbol* location_formal = func->info.function.prototype.value.p[0];
    ConstexprBinding* location =
        FindConstexprBinding(ctx, location_formal);
    if (location != NULL && location->is_address) {
      destroyed_address = (ConstexprValue){
          .is_address = true,
          .address_binding = location->address_binding,
          .address_slot = location->address_slot,
          .address_object = location->address_object,
          .address_index = location->address_index,
          .heap_block = location->heap_block,
          .heap_index = location->heap_index,
      };
      ConstexprCanonicalizeAddressValue(&destroyed_address);
      has_destroyed_address = true;
    }
  }
  if (tracks_destroyed_lifetime) {
    ctx->destroy_at_depth++;
  }
  Symbol* origin = func->info.function.template_origin != NULL
                       ? func->info.function.template_origin
                       : callee;
  int saved_construct_at_call_depth = ctx->construct_at_call_depth;
  if (StringEqual(&origin->name, "construct_at") &&
      SymbolIsInStdNamespace(origin)) {
    ctx->construct_at_call_depth = ctx->call_depth;
  }
  bool body = pre && EvaluateConstexprFunctionBody(ctx, func, result);
  ctx->construct_at_call_depth = saved_construct_at_call_depth;
  if (tracks_destroyed_lifetime) {
    ctx->destroy_at_depth--;
  }
  bool callee_post =
      body && EvaluateConstexprFunctionContracts(
                  ctx, func, kContractPostcondition, result);
  bool post =
      callee_post &&
      (!distinct_caller_contracts ||
       EvaluateConstexprFunctionContracts(
           ctx, caller_contract_func, kContractPostcondition, result));
  if (body && has_destroyed_address) {
    ConstexprObject* destroyed_object =
        ConstexprAddressTargetObject(ctx, destroyed_address);
    if (destroyed_object != NULL) {
      destroyed_object->lifetime_ended = true;
    }
    ConstexprValue* destroyed_slot = destroyed_address.address_slot;
    if (destroyed_slot == NULL) {
      destroyed_slot = ConstexprSlotOwningObject(ctx, destroyed_object);
    }
    if (destroyed_slot != NULL) {
      destroyed_slot->lifetime_ended = true;
    }
  }
  bool ok = bound && caller_bound && pre && body && post;
  ctx->call_depth--;
  if (ok) {
    ConstexprRetainReturnedBinding(ctx, mark, result);
  }
  PopConstexprBindings(ctx, mark);
  return ok;
}

static bool ConstexprIsExceptionPropagationCall(ASTNode* node) {
  return ConstexprIsExceptionStateFunction(ConstexprCallSymbol(node));
}

bool ConstexprEvaluateCallAsInteger(ConstEvalContext* ctx, ASTNode* node,
                                    int64_t* result) {
  (void)ConstexprFunctionDefinition(ConstexprCallSymbol(node));
  ConstexprEvalMode mode = compiler->constexpr_eval_mode;
  ConstexprPCodeCapability capability =
      ConstexprPCodeCapabilityForExpression(node);
  bool use_overlay_result = false;
  int64_t overlay_result = 0;
  if ((mode == kConstexprEvalPCode || mode == kConstexprEvalAuto ||
       mode == kConstexprEvalAudit) &&
      capability != kConstexprPCodeEligible) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
    ConstexprValue overlay_value;
    bool overlay_ok = EvaluateConstexprCall(ctx, node, &overlay_value);
    if (overlay_ok && overlay_value.state != kValueStateValid &&
        node->op == AST_OP(call)) {
      VectorASTNode* call = (VectorASTNode*)node;
      ASTNode* receiver =
          call->children != NULL && call->children->length != 0
              ? call->children->value.p[0]
              : NULL;
      if (receiver != NULL && receiver->op == AST_OP(identifier)) {
        Symbol* symbol = ((IdentifierASTNode*)receiver)->symbol;
        if (symbol != NULL && symbol->requires_ast_constexpr) {
          overlay_value.state = kValueStateValid;
        }
      }
    }
    overlay_ok =
        overlay_ok && ConstexprValueAsInteger(overlay_value, &overlay_result);
    compiler->constexpr_eval_mode = mode;
    if (!overlay_ok) {
      ReportUncaughtConstexprException(ctx);
      return false;
    }
    use_overlay_result = true;
  }
  if (capability == kConstexprPCodeASTOnly && use_overlay_result) {
    *result = overlay_result;
    return true;
  }
  int64_t pcode_result = 0;
  if (mode == kConstexprEvalAuto) {
    compiler->constexpr_eval_mode = kConstexprEvalPCode;
  }
  bool auto_attempt_pcode =
      mode != kConstexprEvalAuto || capability != kConstexprPCodeEligible ||
      ConstexprPCodeAutoShouldAttempt(node);
  bool pcode_ok = mode != kConstexprEvalAST && auto_attempt_pcode &&
                  ConstexprPCodeEvaluateCallAsInteger(ctx, node, &pcode_result);
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalPCode) {
    if (!pcode_ok) {
      ReportConstexprPCodeFailure(ctx, node, false);
      return false;
    }
    *result = use_overlay_result ? overlay_result : pcode_result;
    return true;
  }
  if (mode == kConstexprEvalAuto && pcode_ok) {
    *result = use_overlay_result ? overlay_result : pcode_result;
    return true;
  }
  if (mode == kConstexprEvalAudit && use_overlay_result) {
    if (!pcode_ok || pcode_result != overlay_result) {
      if (pcode_ok) {
        SemanticError(node,
                      "constexpr evaluator mismatch: pcode=%lld, ast=%lld",
                      (long long)pcode_result, (long long)overlay_result);
      } else {
        SemanticError(node, "constexpr evaluator mismatch: pcode failed: %s",
                      ConstexprPCodeFailureReason(ctx));
      }
      return false;
    }
    *result = overlay_result;
    return true;
  }
  if (mode == kConstexprEvalAuto && !use_overlay_result && !pcode_ok &&
      ctx->pcode_failure_kind == kConstexprPCodeFailureInvalid) {
    ReportConstexprPCodeFailure(ctx, node, false);
    return false;
  }
  if (mode == kConstexprEvalAudit) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
  }
  int ast_start_steps = ctx->steps;
  ConstexprValue value;
  bool ast_ok = EvaluateConstexprCall(ctx, node, &value) &&
                ConstexprValueAsInteger(value, result);
  if (mode == kConstexprEvalAuto && !auto_attempt_pcode) {
    ConstexprPCodeAutoRecordASTEvaluation(node, ctx->steps - ast_start_steps);
  }
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalAudit &&
      ctx->call_depth == 0 &&
      !ConstexprIsExceptionPropagationCall(node) &&
      (pcode_ok != ast_ok || (pcode_ok && pcode_result != *result))) {
    if (pcode_ok && ast_ok) {
      SemanticError(node,
                    "constexpr evaluator mismatch: pcode=%lld, ast=%lld",
                    (long long)pcode_result, (long long)*result);
    } else {
      SemanticError(node,
                    pcode_ok
                        ? "constexpr evaluator mismatch"
                        : "constexpr evaluator mismatch: pcode failed: %s",
                    ConstexprPCodeFailureReason(ctx));
    }
    return false;
  }
  if (pcode_ok) {
    *result = pcode_result;
    return true;
  }
  if (!ast_ok) {
    ReportUncaughtConstexprException(ctx);
  }
  return ast_ok;
}

bool ConstexprEvaluateCallAsFloating(ConstEvalContext* ctx, ASTNode* node,
                                     double* result) {
  (void)ConstexprFunctionDefinition(ConstexprCallSymbol(node));
  ConstexprEvalMode mode = compiler->constexpr_eval_mode;
  ConstexprPCodeCapability capability =
      ConstexprPCodeCapabilityForExpression(node);
  bool use_overlay_result = false;
  double overlay_result = 0;
  if ((mode == kConstexprEvalPCode || mode == kConstexprEvalAuto ||
       mode == kConstexprEvalAudit) &&
      capability != kConstexprPCodeEligible) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
    ConstexprValue overlay_value;
    bool overlay_ok = EvaluateConstexprCall(ctx, node, &overlay_value) &&
                      ConstexprValueAsFloating(overlay_value, &overlay_result);
    compiler->constexpr_eval_mode = mode;
    if (!overlay_ok) {
      ReportUncaughtConstexprException(ctx);
      return false;
    }
    use_overlay_result = true;
  }
  if (capability == kConstexprPCodeASTOnly && use_overlay_result) {
    *result = overlay_result;
    return true;
  }
  double pcode_result = 0;
  if (mode == kConstexprEvalAuto) {
    compiler->constexpr_eval_mode = kConstexprEvalPCode;
  }
  bool auto_attempt_pcode =
      mode != kConstexprEvalAuto || capability != kConstexprPCodeEligible ||
      ConstexprPCodeAutoShouldAttempt(node);
  bool pcode_ok = mode != kConstexprEvalAST && auto_attempt_pcode &&
                  ConstexprPCodeEvaluateCallAsFloating(ctx, node, &pcode_result);
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalPCode) {
    if (!pcode_ok) {
      ReportConstexprPCodeFailure(ctx, node, false);
      return false;
    }
    *result = use_overlay_result ? overlay_result : pcode_result;
    return true;
  }
  if (mode == kConstexprEvalAuto && pcode_ok) {
    *result = use_overlay_result ? overlay_result : pcode_result;
    return true;
  }
  if (mode == kConstexprEvalAudit && use_overlay_result) {
    if (!pcode_ok ||
        memcmp(&pcode_result, &overlay_result, sizeof(pcode_result)) != 0) {
      SemanticError(node, "constexpr evaluator mismatch%s",
                    pcode_ok ? "" : ": pcode evaluation failed");
      return false;
    }
    *result = overlay_result;
    return true;
  }
  if (mode == kConstexprEvalAudit) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
  }
  int ast_start_steps = ctx->steps;
  ConstexprValue value;
  bool ast_ok = EvaluateConstexprCall(ctx, node, &value) &&
                ConstexprValueAsFloating(value, result);
  if (mode == kConstexprEvalAuto && !auto_attempt_pcode) {
    ConstexprPCodeAutoRecordASTEvaluation(node, ctx->steps - ast_start_steps);
  }
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalAudit &&
      (pcode_ok != ast_ok ||
       (pcode_ok &&
        memcmp(&pcode_result, result, sizeof(pcode_result)) != 0))) {
    SemanticError(node, "constexpr evaluator mismatch%s",
                  pcode_ok ? "" : ": pcode evaluation failed");
    return false;
  }
  if (pcode_ok) {
    *result = pcode_result;
    return true;
  }
  if (!ast_ok) {
    ReportUncaughtConstexprException(ctx);
  }
  return ast_ok;
}

bool ConstexprEvaluateCallAsObject(ConstEvalContext* ctx, ASTNode* node) {
  (void)ConstexprFunctionDefinition(ConstexprCallSymbol(node));
  ConstexprEvalMode mode = compiler->constexpr_eval_mode;
  ConstexprPCodeCapability capability =
      ConstexprPCodeCapabilityForExpression(node);
  if ((mode == kConstexprEvalPCode || mode == kConstexprEvalAuto ||
       mode == kConstexprEvalAudit) &&
      capability != kConstexprPCodeEligible) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
    ConstexprValue overlay_value;
    bool overlay_ok = EvaluateConstexprCall(ctx, node, &overlay_value) &&
                      overlay_value.is_object &&
                      overlay_value.object != NULL;
    compiler->constexpr_eval_mode = mode;
    if (!overlay_ok) {
      ReportUncaughtConstexprException(ctx);
      return false;
    }
    if (capability == kConstexprPCodeASTOnly) {
      return true;
    }
  }
  if (mode == kConstexprEvalAuto) {
    compiler->constexpr_eval_mode = kConstexprEvalPCode;
  }
  bool auto_attempt_pcode =
      mode != kConstexprEvalAuto || capability != kConstexprPCodeEligible ||
      ConstexprPCodeAutoShouldAttempt(node);
  bool pcode_ok =
      mode != kConstexprEvalAST && auto_attempt_pcode &&
      ConstexprPCodeEvaluateCallAsObject(ctx, node);
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalPCode) {
    if (!pcode_ok) {
      ReportConstexprPCodeFailure(ctx, node, false);
    }
    return pcode_ok;
  }
  if (mode == kConstexprEvalAuto && pcode_ok) {
    return true;
  }
  if (mode == kConstexprEvalAuto && auto_attempt_pcode && !pcode_ok &&
      node->type != NULL &&
      TypeIsStructOrUnion(node->type) && node->type->info.struct_info != NULL &&
      node->type->info.struct_info->tag_name != NULL &&
      node->type->info.struct_info->tag_name->value != NULL &&
      strcmp(node->type->info.struct_info->tag_name->value,
             "exception_ptr") == 0) {
    // A non-null exception_ptr cannot outlive the constant-evaluation
    // context. Preserve the p-code escape diagnosis instead of accepting an
    // AST fallback that would contain an evaluator-owned opaque token.
    return false;
  }
  if (mode == kConstexprEvalAuto || mode == kConstexprEvalAudit) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
  }
  int ast_start_steps = ctx->steps;
  ConstexprValue value;
  bool ast_ok = EvaluateConstexprCall(ctx, node, &value) && value.is_object &&
                value.object != NULL;
  if (mode == kConstexprEvalAuto && !auto_attempt_pcode) {
    ConstexprPCodeAutoRecordASTEvaluation(node, ctx->steps - ast_start_steps);
  }
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalAudit &&
      ctx->call_depth == 0 &&
      !ConstexprIsExceptionPropagationCall(node) && pcode_ok != ast_ok) {
    SemanticError(node,
                  pcode_ok
                      ? "constexpr evaluator mismatch"
                      : "constexpr evaluator mismatch: pcode failed: %s",
                  ConstexprPCodeFailureReason(ctx));
    return false;
  }
  if (!pcode_ok && !ast_ok) {
    ReportUncaughtConstexprException(ctx);
  }
  return pcode_ok || ast_ok;
}

bool ConstexprEvaluateConstructorCallForSymbol(ConstEvalContext* ctx,
                                               ASTNode* node,
                                               Symbol* symbol) {
  ASTNode* receiver = NULL;
  Symbol* constructor = ConstexprRawConstructorCallSymbol(node, &receiver);
  if (constructor == NULL) {
    constructor = ConstexprFunctionDefinition(ConstexprCallSymbol(node));
    if (constructor != NULL && constructor->type != NULL &&
        TypeIsFunction(constructor->type) &&
        constructor->type->info.function.is_constructor &&
        node->op == AST_OP(call) &&
        ((VectorASTNode*)node)->children->length > 0) {
      receiver = ((VectorASTNode*)node)->children->value.p[0];
      if (receiver != NULL && receiver->op == AST_OP(address)) {
        receiver = ((UnaryASTNode*)receiver)->sub;
      }
    }
  }
  if (constructor == NULL || receiver == NULL ||
      receiver->op != AST_OP(identifier) || receiver->type == NULL ||
      ((IdentifierASTNode*)receiver)->symbol != symbol) {
    return false;
  }
  size_t mark = ctx->bindings.length;
  ConstexprObject* object = NewConstexprObject(
      ctx, receiver->type, ConstexprObjectSlotCount(receiver->type));
  PushConstexprBinding(
      ctx, symbol, (ConstexprValue){.is_object = true, .object = object});
  bool ok = EvaluateConstexprConstructorCall(ctx, node);
  PopConstexprBindings(ctx, mark);
  if (ok) {
    symbol->flags.value_set = true;
    symbol->value.other = object;
  }
  return ok;
}

bool ConstexprEvaluateCall(ConstEvalContext* ctx, ASTNode* node) {
  ConstexprEvalMode mode = compiler->constexpr_eval_mode;
  ConstexprPCodeCapability capability =
      ConstexprPCodeCapabilityForExpression(node);
  ASTNode* constructor_receiver = NULL;
  Symbol* function =
      ConstexprRawConstructorCallSymbol(node, &constructor_receiver);
  if (function == NULL) {
    function = ConstexprFunctionDefinition(ConstexprCallSymbol(node));
  }
  ConstexprPCodeCapability function_capability =
      ConstexprPCodeCapabilityForFunction(function);
  if (function != NULL && function->type != NULL &&
      TypeIsFunction(function->type) &&
      function->type->info.function.is_constructor &&
      ConstexprPCodeFunctionContainsThrow(function)) {
    function_capability = kConstexprPCodeASTOnly;
  }
  if (function_capability > capability) {
    capability = function_capability;
  }
  if ((mode == kConstexprEvalPCode || mode == kConstexprEvalAuto ||
       mode == kConstexprEvalAudit) &&
      capability != kConstexprPCodeEligible) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
    bool overlay_ok = ConstexprEvaluateCall(ctx, node);
    compiler->constexpr_eval_mode = mode;
    if (!overlay_ok) {
      ReportUncaughtConstexprException(ctx);
      return false;
    }
    if (capability == kConstexprPCodeASTOnly) {
      return true;
    }
  }
  bool pcode_ok =
      (mode == kConstexprEvalPCode || mode == kConstexprEvalAudit) &&
      ConstexprPCodeEvaluateCall(ctx, node);
  if (mode == kConstexprEvalPCode) {
    if (!pcode_ok) {
      ReportConstexprPCodeFailure(ctx, node, false);
    }
    return pcode_ok;
  }
  if (mode == kConstexprEvalAudit) {
    compiler->constexpr_eval_mode = kConstexprEvalAST;
  }
  bool ast_ok = false;
  if (EvaluateConstexprConstructorCall(ctx, node)) {
    ast_ok = true;
    goto done;
  }
  ASTNode* receiver = NULL;
  Symbol* constructor = ConstexprRawConstructorCallSymbol(node, &receiver);
  if (constructor == NULL) {
    constructor = ConstexprFunctionDefinition(ConstexprCallSymbol(node));
    if (constructor != NULL && constructor->type != NULL &&
        TypeIsFunction(constructor->type) &&
        constructor->type->info.function.is_constructor &&
        node->op == AST_OP(call) &&
        ((VectorASTNode*)node)->children->length > 0) {
      receiver = ((VectorASTNode*)node)->children->value.p[0];
      if (receiver != NULL && receiver->op == AST_OP(address)) {
        receiver = ((UnaryASTNode*)receiver)->sub;
      }
    }
  }
  if (constructor != NULL && receiver != NULL &&
      receiver->op == AST_OP(identifier) && receiver->type != NULL) {
    size_t mark = ctx->bindings.length;
    ConstexprObject* object = NewConstexprObject(
        ctx, receiver->type, ConstexprObjectSlotCount(receiver->type));
    PushConstexprBinding(
        ctx, ((IdentifierASTNode*)receiver)->symbol,
        (ConstexprValue){.is_object = true, .object = object});
    bool ok = EvaluateConstexprConstructorCall(ctx, node);
    PopConstexprBindings(ctx, mark);
    ast_ok = ok;
    goto done;
  }
  if (EvaluateConstexprDestructorCall(ctx, node)) {
    ast_ok = true;
    goto done;
  }
  ConstexprValue value = {0};
  ast_ok = EvaluateConstexprCall(ctx, node, &value);
done:
  compiler->constexpr_eval_mode = mode;
  if (mode == kConstexprEvalAudit &&
      ctx->call_depth == 0 &&
      !ConstexprIsExceptionPropagationCall(node) && pcode_ok != ast_ok) {
    SemanticError(node,
                  pcode_ok
                      ? "constexpr evaluator mismatch"
                      : "constexpr evaluator mismatch: pcode failed: %s",
                  ConstexprPCodeFailureReason(ctx));
    return false;
  }
  if (!ast_ok) {
    ReportUncaughtConstexprException(ctx);
  }
  return ast_ok;
}

static bool EvaluateConstexprDestructorCall(ConstEvalContext* ctx,
                                            ASTNode* node) {
  if (ctx->call_depth > 32) {
    return false;
  }
  ASTNode* receiver = NULL;
  bool receiver_is_explicit_actual = false;
  Symbol* callee = ConstexprFunctionDefinition(ConstexprCallSymbol(node));
  if (callee == NULL) {
    callee = ConstexprFunctionDefinition(
        ConstexprMemberCallSymbol(node, &receiver));
  }
  if (callee == NULL) {
    callee =
        ConstexprFunctionDefinition(ConstexprVirtualCallSymbol(ctx, node,
                                                               &receiver));
    receiver_is_explicit_actual = callee != NULL;
  }
  if (callee == NULL || callee->type == NULL || !TypeIsFunction(callee->type)) {
    return false;
  }
  TypeRecord* func = callee->type;
  VectorASTNode* call = (VectorASTNode*)node;
  ASTNode* object_actual =
      receiver != NULL
          ? receiver
          : call->children != NULL && call->children->length > 0
                ? call->children->value.p[0] : NULL;
  ConstexprObject* receiver_object = NULL;
  ConstexprValue* receiver_slot = NULL;
  if (object_actual != NULL) {
    (void)EvaluateConstexprObjectAddress(
        ctx, object_actual, &receiver_object);
    (void)EvaluateConstexprObjectLValue(
        ctx, object_actual, &receiver_slot, /*allow_object=*/true);
  }
  if ((node->flags & kASTConditionalTemporaryCleanup) != 0 &&
      (receiver_object == NULL || receiver_object->destroyed)) {
    // The branch that constructs this temporary was not evaluated.
    return true;
  }
  if (func->info.function.is_destructor &&
      func->info.function.body == NULL &&
      func->info.function.is_trivial_special_member) {
    if (ctx->destroy_at_depth > 0) {
      if (receiver_object != NULL) {
        receiver_object->lifetime_ended = true;
      }
      if (receiver_slot == NULL) {
        receiver_slot = ConstexprSlotOwningObject(ctx, receiver_object);
      }
      if (receiver_slot != NULL) {
        receiver_slot->lifetime_ended = true;
      }
    }
    return true;
  }
  if (receiver != NULL && func->info.function.is_virtual) {
    ConstexprObject* receiver_object = NULL;
    if (EvaluateConstexprObjectAddress(ctx, receiver, &receiver_object) &&
        receiver_object != NULL) {
      callee = ConstexprResolveVirtualMember(receiver_object, callee);
      if (callee == NULL || callee->type == NULL ||
          !TypeIsFunction(callee->type)) {
        return false;
      }
      func = callee->type;
    }
  }
  if (!func->info.function.is_constexpr ||
      func->info.function.body == NULL ||
      !func->info.function.is_destructor ||
      func->info.function.is_constructor ||
      func->info.function.varargs) {
    return false;
  }

  Symbol* this_formal =
      func->info.function.prototype.length > 0
          ? func->info.function.prototype.value.p[0] : NULL;
  TypeRecord* formal_object_type =
      this_formal != NULL && this_formal->type != NULL &&
              TypeIsPointer(this_formal->type)
          ? this_formal->type->next : NULL;
  if (object_actual != NULL && formal_object_type != NULL &&
      EvaluateConstexprObjectAddress(ctx, object_actual, &receiver_object) &&
      receiver_object != NULL &&
      !TypeEqual(receiver_object->type, formal_object_type) &&
      !TypeIsDerivedFrom(receiver_object->type, formal_object_type)) {
    // Template cleanup synthesis can retain a destructor symbol from the
    // enclosing class while targeting a member subobject. Such a mismatched
    // cleanup is not a call to that enclosing destructor.
    return true;
  }
  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  ConstexprValue ignored = {0};
  bool ok = (receiver != NULL && !receiver_is_explicit_actual
                 ? BindConstexprConstructorActuals(ctx, callee, receiver,
                                                   call->children)
                 : BindConstexprActuals(ctx, callee, call->children)) &&
            EvaluateConstexprFunctionContracts(
                ctx, func, kContractPrecondition, &ignored) &&
            EvaluateConstexprStatement(ctx, func->info.function.body,
                                       func->next, &ignored) ==
                kConstexprStmtNormal &&
            EvaluateConstexprFunctionContracts(
                ctx, func, kContractPostcondition, &ignored);
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  if (ok && receiver_object != NULL &&
      TypeEqual(receiver_object->type, formal_object_type)) {
    receiver_object->destroyed = true;
    ConstexprForgetTemporaryObject(ctx, receiver_object);
  }
  if (ok && receiver_object != NULL && ctx->destroy_at_depth > 0) {
    receiver_object->lifetime_ended = true;
  }
  if (ok && receiver_slot == NULL && ctx->destroy_at_depth > 0) {
    receiver_slot = ConstexprSlotOwningObject(ctx, receiver_object);
  }
  if (ok && receiver_slot != NULL && ctx->destroy_at_depth > 0) {
    receiver_slot->lifetime_ended = true;
  }
  return ok;
}

// A user-provided constructor default-initializes every member its
// initializers and body do not set, leaving scalars indeterminate
// ([dcl.init]/7).  The object's storage may hold stale values from zeroing
// or an earlier object, so mark them before the body runs.
static void ConstexprBeginUserConstructor(ConstEvalContext* ctx,
                                          TypeRecord* func) {
  if (!func->info.function.is_user_provided ||
      func->info.function.prototype.length == 0) {
    return;
  }
  Symbol* this_formal = func->info.function.prototype.value.p[0];
  if (this_formal == NULL || !StringEqual(&this_formal->name, "this")) {
    return;
  }
  ConstexprBinding* binding = FindConstexprBinding(ctx, this_formal);
  if (binding == NULL) {
    return;
  }
  ConstexprObject* object = binding->object;
  if (object == NULL && binding->is_address) {
    ConstexprValue address = {.is_address = true,
                              .address_binding = binding->address_binding,
                              .address_slot = binding->address_slot,
                              .address_object = binding->address_object,
                              .address_index = binding->address_index,
                              .heap_block = binding->heap_block,
                              .heap_index = binding->heap_index};
    ConstexprValue pointee = {0};
    TypeRecord* this_type = this_formal->type;
    if (address.heap_block == NULL && this_type != NULL &&
        TypeIsPointer(this_type) &&
        ConstexprDereferencePointee(address, this_type->next,
                                    /*designate_only=*/true, &pointee) &&
        pointee.is_object) {
      object = pointee.object;
    }
  }
  ConstexprMarkDataMembers(ctx, object, kValueStateIndeterminate);
}

// A defaulted trivial copy or move constructor has no synthesized body for the
// AST evaluator to execute.  Copy its modeled slots directly instead.
static bool ConstexprIsTrivialObjectCopy(TypeRecord* func) {
  CXXSpecialMemberKind kind = func->info.function.cxx_special_member_kind;
  return func->info.function.is_constructor &&
         func->info.function.is_trivial_special_member &&
         (kind == kCXXSpecialMemberCopyConstructor ||
          kind == kCXXSpecialMemberMoveConstructor);
}

// A constructor's `this` is bound to the complete object, so a base
// initializer that copies (`D(C c) : C(c)`) names its base subobject only
// through the static type `C*`.  Returns the subobject of `object` of class
// `type`, or `object` itself when it already has that class.
static ConstexprObject* ConstexprBaseSubobjectOfType(ConstEvalContext* ctx,
                                                     ConstexprObject* object,
                                                     TypeRecord* type) {
  if (object == NULL || object->type == NULL || type == NULL ||
      !TypeIsStructOrUnion(object->type) || !TypeIsStructOrUnion(type) ||
      object->type->info.struct_info == type->info.struct_info) {
    return object;
  }
  Struct* str = object->type->info.struct_info;
  for (size_t i = 0; str != NULL && i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->type == NULL ||
        !TypeIsStructOrUnion(base->type) ||
        !(base->type->info.struct_info == type->info.struct_info ||
          StructIsDerivedFrom(base->type->info.struct_info,
                              type->info.struct_info,
                              /*public_only=*/false))) {
      continue;
    }
    ConstexprValue* slot =
        ConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i));
    if (slot == NULL) {
      return NULL;
    }
    if (!slot->is_object || slot->object == NULL) {
      slot->is_object = true;
      slot->is_address = false;
      slot->is_floating = false;
      slot->ivalue = 0;
      slot->fvalue = 0;
      slot->object = NewConstexprObject(ConstexprSubobjectOwner(ctx, object),
                                        base->type,
                                        ConstexprObjectSlotCount(base->type));
    }
    if (slot->object != NULL &&
        (slot->object->complete_object == NULL ||
         slot->object->complete_object == slot->object)) {
      ConstexprObject* root =
          object->complete_object != NULL && object->complete_object != object
              ? object->complete_object
              : object;
      slot->object->complete_object = root;
      slot->object->complete_offset =
          (root == object ? 0 : object->complete_offset) +
          (size_t)base->byte_offset;
    }
    return ConstexprBaseSubobjectOfType(ctx, slot->object, type);
  }
  return object;
}

static bool ConstexprCopyObjectFrom(ConstEvalContext* ctx, ASTNode* source,
                                    ConstexprObject* destination) {
  ConstexprValue value = {0};
  return destination != NULL &&
         EvaluateConstexprValue(ctx, source, destination->type, &value) &&
         value.is_object &&
         ConstexprStructCopySlots(ctx, value.object, destination);
}

static bool EvaluateConstexprConstructorCall(ConstEvalContext* ctx,
                                             ASTNode* node) {
  if (ctx->call_depth > 32) {
    return false;
  }
  ASTNode* elided_source = ASTCXXElidedCopyConstructorSource(node);
  if (elided_source != NULL) {
    // The prvalue initializes the destination itself; no copy constructor
    // runs.
    ConstexprObject* destination = NULL;
    ConstexprValue value = {0};
    VectorASTNode* copy = (VectorASTNode*)node;
    if (!EvaluateConstexprObjectAddress(ctx, copy->children->value.p[0],
                                        &destination) ||
        !(elided_source->op == AST_OP(call) ||
                  elided_source->op == AST_OP(inline_call)
              ? EvaluateConstexprCall(ctx, elided_source, &value)
              : EvaluateConstexprValue(ctx, elided_source, destination->type,
                                       &value)) ||
        !value.is_object ||
        !ConstexprStructCopySlots(ctx, value.object, destination)) {
      return false;
    }
    ConstexprMoveObjectIdentity(value.object, destination);
    return true;
  }
  ASTNode* receiver = NULL;
  Symbol* callee = ConstexprFunctionDefinition(ConstexprCallSymbol(node));
  if (callee == NULL) {
    callee = ConstexprFunctionDefinition(
        ConstexprRawConstructorCallSymbol(node, &receiver));
  }
  if (callee == NULL || callee->type == NULL || !TypeIsFunction(callee->type)) {
    return false;
  }
  TypeRecord* func = callee->type;
  Vector* actuals = ((VectorASTNode*)node)->children;
  size_t source_index = receiver != NULL ? 0 : 1;
  if (ConstexprIsTrivialObjectCopy(func) && actuals != NULL &&
      actuals->length == source_index + 1) {
    ConstexprObject* destination = NULL;
    ASTNode* address = receiver != NULL ? receiver : actuals->value.p[0];
    if (!EvaluateConstexprObjectAddress(ctx, address, &destination)) {
      return false;
    }
    TypeRecord* target = address->type;
    if (target != NULL && TypeIsPointer(target)) {
      target = target->next;
    }
    return ConstexprCopyObjectFrom(
        ctx, actuals->value.p[source_index],
        ConstexprBaseSubobjectOfType(ctx, destination, target));
  }
  if (func->info.function.is_constructor &&
      func->info.function.body == NULL &&
      func->info.function.is_trivial_special_member) {
    return true;
  }
  if (!func->info.function.is_constexpr ||
      func->info.function.body == NULL ||
      !func->info.function.is_constructor ||
      func->info.function.is_destructor) {
    return false;
  }

  VectorASTNode* call = (VectorASTNode*)node;
  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  ConstexprValue ignored = {0};
  bool bound =
      BindConstexprConstructorActuals(ctx, callee, receiver, call->children);
  if (bound) {
    ConstexprBeginUserConstructor(ctx, func);
  }
  bool pre = bound && EvaluateConstexprFunctionContracts(
                          ctx, func, kContractPrecondition, &ignored);
  ConstexprStatementResult body_result =
      pre ? EvaluateConstexprStatement(ctx, func->info.function.body,
                                       func->next, &ignored)
          : kConstexprStmtInvalid;
  bool post = body_result == kConstexprStmtNormal &&
              EvaluateConstexprFunctionContracts(
                  ctx, func, kContractPostcondition, &ignored);
  bool ok = bound && pre && body_result == kConstexprStmtNormal && post;
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  return ok;
}

static bool EvaluateConstexprConstructorCallForObject(ConstEvalContext* ctx,
                                                      ASTNode* node,
                                                      ConstexprObject* object) {
  if (ctx->call_depth > 32 || object == NULL) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  Symbol* named = ConstexprCallSymbol(node);
  Symbol* callee = ConstexprFunctionDefinition(named);
  // Only a call naming a constructor (or no function at all) may fall back to
  // the object type's constructor; `fn()` returning a class by value or by
  // reference is not a default construction of that class.
  if (callee == NULL &&
      (named == NULL || named->type == NULL || !TypeIsFunction(named->type) ||
       named->type->info.function.is_constructor)) {
    callee = ConstexprFunctionDefinition(
        ConstexprConstructorForObjectType(object->type, call->children->length));
  }
  if (callee == NULL || callee->type == NULL || !TypeIsFunction(callee->type)) {
    return false;
  }
  TypeRecord* func = callee->type;
  if (ConstexprIsTrivialObjectCopy(func) && call->children != NULL &&
      call->children->length == 1) {
    return ConstexprCopyObjectFrom(ctx, call->children->value.p[0], object);
  }
  if (func->info.function.is_constructor &&
      func->info.function.body == NULL &&
      func->info.function.is_trivial_special_member) {
    if (TypeIsStructOrUnion(object->type) &&
        object->type->info.struct_info != NULL &&
        object->type->info.struct_info->is_union) {
      object->active_union_member = NULL;
    }
    return true;
  }
  if (!func->info.function.is_constexpr ||
      func->info.function.body == NULL ||
      !func->info.function.is_constructor ||
      func->info.function.is_destructor) {
    return false;
  }

  size_t mark = ctx->bindings.length;
  ctx->call_depth++;
  ConstexprValue ignored = {0};
  bool bound = BindConstexprConstructorObjectActuals(ctx, callee, object,
                                                     call->children);
  if (bound && func->info.function.is_user_provided) {
    ConstexprMarkDataMembers(ctx, object, kValueStateIndeterminate);
  }
  bool ok = bound &&
            EvaluateConstexprFunctionContracts(
                ctx, func, kContractPrecondition, &ignored) &&
            EvaluateConstexprStatement(ctx, func->info.function.body,
                                       func->next, &ignored) ==
                kConstexprStmtNormal &&
            EvaluateConstexprFunctionContracts(
                ctx, func, kContractPostcondition, &ignored);
  ctx->call_depth--;
  PopConstexprBindings(ctx, mark);
  return ok;
}
