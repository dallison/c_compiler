//
//  constexpr_pcode.c
//  c_compiler
//

#include "constexpr_pcode.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ast.h"
#include "bitset.h"
#include "codegen.h"
#include "compiler.h"
#include "errors.h"
#include "expr_semantics.h"
#include "fp_extended.h"
#include "member_pointer.h"
#include "p_code_object.h"
#include "p_code_reg_alloc.h"
#include "p_code_target.h"
#include "symbol.h"
#include "p_code_vm.h"
#include "type.h"
#include "type_internal.h"

typedef struct {
  const char* reason;
  bool ok;
} ValidationState;

const char* ConstexprPCodeFailureReason(ConstEvalContext* ctx) {
  return ctx != NULL && ctx->pcode_failure_reason != NULL
             ? ctx->pcode_failure_reason
             : "constexpr pcode evaluation failed";
}

static bool ConstexprPCodeSuccess(ConstEvalContext* ctx) {
  ctx->pcode_failure_reason = NULL;
  ctx->pcode_failure_kind = kConstexprPCodeFailureUnsupported;
  return true;
}

static bool ConstexprPCodeFailure(ConstEvalContext* ctx,
                                  ConstexprPCodeFailureKind kind,
                                  const char* reason) {
  ctx->pcode_failure_reason =
      reason != NULL ? reason : "constexpr pcode evaluation failed";
  ctx->pcode_failure_kind = kind;
  return false;
}

static const char* ConstexprPCodeInvalidValueRead(const PCodeVM* vm,
                                                  PCodeVMStatus status) {
  if (status != kPCodeVMStatusInvalidRead) {
    return NULL;
  }
  switch (vm->failed_read_state) {
    case kValueStateIndeterminate:
      return "indeterminate value read in constexpr pcode";
    case kValueStateErroneous:
      return "erroneous value read in constexpr pcode";
    default:
      return NULL;
  }
}

static ConstexprPCodeFailureKind ConstexprPCodeVMFailureKind(
    PCodeVMStatus status, bool heap_activity) {
  if (!heap_activity) {
    return kConstexprPCodeFailureUnsupported;
  }
  switch (status) {
    case kPCodeVMStatusInvalidRead:
    case kPCodeVMStatusInvalidWrite:
    case kPCodeVMStatusInvalidFree:
      return kConstexprPCodeFailureInvalid;
    default:
      return kConstexprPCodeFailureUnsupported;
  }
}

typedef struct {
  const char* name;
  int64_t base_count;
  const void* bases;
  int64_t object_size;
  int64_t object_is_class;
} ConstexprPCodeTypeInfo;

typedef struct {
  const char* name;
  int64_t offset;
} ConstexprPCodeTypeInfoBase;

typedef struct {
  uint64_t try_start;
  uint64_t try_end;
  uint64_t catch_label;
  uint64_t catch_typeinfo;
} ConstexprPCodeExceptionRange;

typedef struct {
  unsigned char* text;
  size_t text_size;
  uint64_t text_base;
  unsigned char* rodata;
  size_t rodata_size;
  unsigned char* exception_table;
  size_t exception_table_size;
  uint64_t entry;
  bool owns_memory;
} ConstexprPCodeImage;

typedef struct {
  TypeRecord* func;
  unsigned char* text;
  size_t text_size;
  unsigned char* rodata;
  size_t rodata_size;
  unsigned char* exception_table;
  size_t exception_table_size;
  uint64_t entry_offset;
} ConstexprPCodeImageCacheEntry;

// Per-function memoization of relocatable pcode. Lowering a function body to
// pcode (GenerateFunction: IR + SSA + optimization + pcode codegen) is the
// expensive step and is context-independent, so it is cached once per function
// and reused whenever the function appears in another root's closure.
typedef struct {
  TypeRecord* func;
  PCodeObject object;
  Vector referenced;  // TypeRecord* callees referenced by the function body
} ConstexprPCodeObjectCacheEntry;

typedef struct {
  ASTNode* expression;
  TypeRecord* function;
} ConstexprPCodeThunkCacheEntry;

typedef struct {
  String name;
  unsigned char* memory;
  size_t size;
  // The object this is a copy of, so a pointer into it maps back to an AST
  // address.  NULL for literals and generated statics.
  Symbol* symbol;
  // Storage of a static object that is not a constant: neither readable nor
  // writable.
  bool external;
  // A string literal's element size, or 0.
  int literal_element_size;
  // The AST form of the literal, so that every pointer into it designates
  // one array.
  ConstexprObject* literal_object;
} ConstexprPCodeStaticData;

typedef struct ConstexprPCodeFreeBlock {
  size_t length;
  struct ConstexprPCodeFreeBlock* next;
} ConstexprPCodeFreeBlock;

typedef struct {
  void* memory;
  size_t size;
  size_t allocation_size;
  bool live;
} ConstexprPCodeHeapBlock;

typedef struct {
  unsigned char* memory;
  size_t size;
  TypeRecord* type;
  ConstexprObject* object;
  // A copy of an AST-evaluated array an argument points into, rather than an
  // argument object itself.
  bool pointee;
  // The static object, and offset into it, an argument object copy stands
  // for, or NULL.
  Symbol* static_symbol;
  size_t static_offset;
} ConstexprPCodeAddressRegion;

typedef struct {
  uint64_t pc;
  uint64_t ap;
  uint64_t fp;
  uint64_t scope_start;
  uint64_t scope_end;
  bool active;
} ConstexprPCodeExceptionResume;

typedef enum {
  kConstexprPCodeExceptionDirect,
  kConstexprPCodeExceptionI8,
  kConstexprPCodeExceptionF4,
  kConstexprPCodeExceptionF8,
} ConstexprPCodeExceptionKind;

typedef struct {
  uint64_t typeinfo;
  uint64_t destructor;
  uint64_t direct;
  int64_t i8;
  float f4;
  double f8;
  unsigned char* storage;
  size_t storage_size;
  int64_t base_offset;
  ConstexprPCodeExceptionKind kind;
  bool handling;
  int handler_depth;
} ConstexprPCodeSavedException;

typedef struct {
  ConstexprPCodeSavedException exception;
  size_t references;
} ConstexprPCodeExceptionHandle;

typedef enum {
  kConstexprPCodeLifetimeStartAggregate,
  kConstexprPCodeLifetimePlacementConstruction,
  kConstexprPCodeLifetimeEnd,
  kConstexprPCodeUnionMemberAddress,
} ConstexprPCodeLifetimeEventKind;

typedef struct {
  uint64_t address;
  size_t size;
  uint64_t type_token;
  size_t union_member_index_plus_one;
  ConstexprPCodeLifetimeEventKind kind;
} ConstexprPCodeLifetimeEvent;

// What C++26 knows to live at an address: one object of `type`, or for an
// allocation a run of `type` elements filling `size` bytes.
typedef struct {
  uint64_t address;
  size_t size;
  TypeRecord* type;
  bool elements;
  uint64_t serial;
} ConstexprPCodeObjectFact;

typedef struct {
  Vector heap_blocks;
  Vector exception_stack;
  Vector exception_handles;
  Vector lifetime_events;
  Vector object_facts;  // ConstexprPCodeObjectFact*
  uint64_t object_fact_serial;
  uint64_t placement_address;
  size_t placement_size;
  // The source of the union copy whose destination marker comes next.
  uint64_t union_copy_source;
  // Why a typing check stopped the evaluation, for the failure report.
  const char* diagnostic;
  unsigned char* heap;
  size_t heap_size;
  ConstexprPCodeFreeBlock* free_list;
  size_t source_size_t_size;
  ConstexprPCodeImage* image;
  uint64_t exception_typeinfo;
  uint64_t exception_destructor;
  uint64_t exception_direct;
  int64_t exception_i8;
  float exception_f4;
  double exception_f8;
  unsigned char* exception_storage;
  size_t exception_storage_size;
  int64_t exception_base_offset;
  ConstexprPCodeExceptionKind exception_kind;
  bool has_exception;
  bool handling_exception;
  int exception_handler_depth;
  bool ending_exception;
  // The exception in flight was rethrown by `throw;` and has not yet left the
  // handler that rethrew it.
  bool rethrown_exception;
  // The destructor running is that of a handled exception replaced by the one
  // in flight, which stays in flight.
  bool ending_replaced_exception;
  bool halt_after_exception_destructor;
  // The calling evaluator holds thrown, handled or captured exceptions this
  // run cannot see, so the run must not report what is currently thrown.
  bool outer_exception_state;
  ConstexprPCodeExceptionResume resume;
} ConstexprPCodeRuntime;

static bool ConstexprPCodeCopyLifetimeEvents(
    ConstexprPCodeRuntime* runtime, uint64_t source, uint64_t destination,
    size_t size) {
  size_t original_event_count = runtime->lifetime_events.length;
  for (size_t i = 0; i < original_event_count; i++) {
    ConstexprPCodeLifetimeEvent* event =
        runtime->lifetime_events.value.p[i];
    if (event == NULL || event->address < source) {
      continue;
    }
    uint64_t offset = event->address - source;
    if (offset > size || event->size > size - offset) {
      continue;
    }
    ConstexprPCodeLifetimeEvent* copy = malloc(sizeof(*copy));
    if (copy == NULL) {
      return false;
    }
    *copy = *event;
    copy->address = destination + offset;
    VectorAppend(&runtime->lifetime_events, copy);
  }
  return true;
}

static PCodeVMStatus ConstexprEscape(PCodeVM* vm, int32_t code, void* data);
static bool ConstexprPCodeTypeIsExceptionPtr(TypeRecord* type);
static bool ConstexprHasExceptionState(ConstEvalContext* ctx);
static void ConstexprPCodeRuntimeInit(ConstexprPCodeRuntime* runtime);
static void ConstexprPCodeRuntimeDestruct(ConstexprPCodeRuntime* runtime);
static bool ConstexprPCodeRuntimeHasLiveHeap(ConstexprPCodeRuntime* runtime);
static bool ConstexprPCodeNormalizeAddress(PCodeVM* vm, uint64_t raw,
                                           size_t size, bool write,
                                           uint64_t* normalized);
static Symbol* PCodeConstexprFunctionDefinition(Symbol* symbol);
static ConstexprValue* PCodeConstexprObjectSlot(ConstexprObject* object,
                                                size_t index);
static ConstexprValue* PCodeConstexprSlotForOffset(TypeRecord* type,
                                                   ConstexprObject* object,
                                                   size_t offset);
static void DeletePCodeConstexprObject(ConstexprObject* object);
static ConstexprObject* NewPCodeConstexprObject(TypeRecord* type);
static size_t PCodeConstexprMemberSlotIndex(Struct* str, StructMember* member);
static bool PCodeDataMember(StructMember* member);
static bool RegisterConstexprPCodeStaticData(Symbol* symbol);
static bool PCodeSymbolIsExternalStatic(Symbol* symbol);
static bool RegisterConstexprPCodeExternalData(Symbol* symbol);
static bool RegisterConstexprPCodeStaticRegion(PCodeVM* vm,
                                               ConstexprPCodeStaticData* entry);
static bool RegisterConstexprPCodeLiteral(const char* name);
static ConstexprPCodeStaticData* FindConstexprPCodeStaticData(const char* name);
static bool ConstexprPCodeEvaluateConstructorObject(ConstEvalContext* ctx,
                                                    TypeRecord* object_type,
                                                    ASTNode* node,
                                                    ConstexprObject** result);

static Vector pcode_image_cache;
static bool pcode_image_cache_initialized = false;

static Vector pcode_object_cache;
static bool pcode_object_cache_initialized = false;

static Vector pcode_static_data;
static bool pcode_static_data_initialized = false;
static Vector pcode_thunk_cache;
static bool pcode_thunk_cache_initialized = false;

typedef struct {
  TypeRecord* function;
  size_t static_cost;
  uint64_t ast_steps;
  unsigned ast_evaluations;
} ConstexprPCodeAutoStats;

static Vector pcode_auto_stats;
static bool pcode_auto_stats_initialized = false;

#define CONSTEXPR_PCODE_AUTO_STATIC_COST 256
#define CONSTEXPR_PCODE_AUTO_EVALUATIONS 8
#define CONSTEXPR_PCODE_AUTO_AST_STEPS 2048

#define CONSTEXPR_PCODE_HEAP_SIZE (1024 * 1024)

enum {
  kConstexprPCodeEscapeMalloc = 100,
  kConstexprPCodeEscapeFree = 101,
  kConstexprPCodeEscapeRealloc = 102,
  kConstexprPCodeEscapePlacementNew = 103,
  kConstexprPCodeEscapeThrow = 104,
  kConstexprPCodeEscapeMemcpy = 105,
  kConstexprPCodeEscapeInvalidConstantOperation = 106,
  kConstexprPCodeEscapeThrowI8 = 107,
  kConstexprPCodeEscapeThrowF4 = 108,
  kConstexprPCodeEscapeThrowF8 = 109,
  kConstexprPCodeEscapeCurrentExceptionInteger = 110,
  kConstexprPCodeEscapeCurrentExceptionF4 = 111,
  kConstexprPCodeEscapeCurrentExceptionF8 = 112,
  kConstexprPCodeEscapeCurrentExceptionPointer = 113,
  kConstexprPCodeEscapeCurrentExceptionAddress = 114,
  kConstexprPCodeEscapeResume = 115,
  kConstexprPCodeEscapeConstexprThrow = 116,
  kConstexprPCodeEscapeEndCatch = 117,
  kConstexprPCodeEscapeEndCatchComplete = 118,
  kConstexprPCodeEscapeExceptionPtrCurrent = 119,
  kConstexprPCodeEscapeExceptionPtrRetain = 120,
  kConstexprPCodeEscapeExceptionPtrRelease = 121,
  kConstexprPCodeEscapeExceptionPtrRethrow = 122,
  kConstexprPCodeEscapeUncaughtExceptions = 123,
  kConstexprPCodeEscapeStartLifetime = 124,
  kConstexprPCodeEscapeLdAdd = 125,
  kConstexprPCodeEscapeLdSub = 126,
  kConstexprPCodeEscapeLdMul = 127,
  kConstexprPCodeEscapeLdDiv = 128,
  kConstexprPCodeEscapeLdNeg = 129,
  kConstexprPCodeEscapeLdCmp = 130,
  kConstexprPCodeEscapeLdFromF32 = 131,
  kConstexprPCodeEscapeLdFromF64 = 132,
  kConstexprPCodeEscapeLdFromI64 = 133,
  kConstexprPCodeEscapeLdToF32 = 134,
  kConstexprPCodeEscapeLdToF64 = 135,
  kConstexprPCodeEscapeLdToI64 = 136,
  kConstexprPCodeEscapeLdFromU64 = 137,
  kConstexprPCodeEscapeLdToU64 = 138,
};

static const uint32_t constexpr_pcode_malloc_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeMalloc,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_free_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeFree,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_realloc_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeRealloc,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_placement_new_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapePlacementNew,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_start_lifetime_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeStartLifetime,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_throw_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeThrow,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_throw_i8_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeThrowI8,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_throw_f4_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeThrowF4,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_throw_f8_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeThrowF8,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_current_exception_integer_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeCurrentExceptionInteger,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_current_exception_f4_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeCurrentExceptionF4,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_current_exception_f8_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeCurrentExceptionF8,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_current_exception_pointer_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeCurrentExceptionPointer,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_current_exception_address_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeCurrentExceptionAddress,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_resume_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeResume,
};

static const uint32_t constexpr_pcode_constexpr_throw_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeConstexprThrow,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_end_catch_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeEndCatch,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_end_catch_complete_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeEndCatchComplete,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_exception_ptr_current_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeExceptionPtrCurrent,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_exception_ptr_retain_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeExceptionPtrRetain,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_exception_ptr_release_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeExceptionPtrRelease,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_exception_ptr_rethrow_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeExceptionPtrRethrow,
};

static const uint32_t constexpr_pcode_uncaught_exceptions_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeUncaughtExceptions,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_memcpy_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeMemcpy,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_ld_add_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdAdd,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_sub_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdSub,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_mul_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdMul,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_div_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdDiv,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_neg_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdNeg,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_cmp_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdCmp,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_from_f32_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdFromF32,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_from_f64_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdFromF64,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_from_i64_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdFromI64,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_to_f32_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdToF32,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_to_f64_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdToF64,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_to_i64_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdToI64,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_from_u64_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdFromU64,
    (PCODE_OP(ret) << 24),
};
static const uint32_t constexpr_pcode_ld_to_u64_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeLdToU64,
    (PCODE_OP(ret) << 24),
};

static const uint32_t constexpr_pcode_invalid_operation_stub[] = {
    (PCODE_OP(esc) << 24) | kConstexprPCodeEscapeInvalidConstantOperation,
};

// Must match the definition in constexpr.c field for field; both translation
// units allocate and read the same values.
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
  void* address_binding;
  ConstexprValue* address_slot;
  ConstexprObject* address_object;
  size_t address_index;
  ConstexprHeapBlock* heap_block;
  size_t heap_index;
  bool external;
};

// Must match the definition in constexpr.c: objects pass between the two.
struct ConstexprObject {
  TypeRecord* type;
  Vector slots;
  StructMember* active_union_member;
  bool lifetime_ended;
  bool destroyed;
  ConstexprObject* complete_object;
  size_t complete_offset;
};

// Defined in constexpr.c; dereference an address-valued ConstexprValue and
// read the referred-to scalar.  Declared here (rather than in constexpr.h)
// because passing ConstexprValue by value requires its complete type, which is
// private to these two translation units.
bool ConstexprValueAsInteger(ConstexprValue value, int64_t* result);
bool ConstexprValueAsFloating(ConstexprValue value, double* result);
bool ConstexprSymbolIsExternalStatic(Symbol* symbol);
bool ConstexprStaticAddressTarget(const ConstexprValue* value, Symbol** symbol,
                                  size_t* offset);
bool ConstexprEvaluateReferenceBinding(ConstEvalContext* ctx, ASTNode* node,
                                       TypeRecord* reference_type,
                                       ConstexprValue* result);
bool ConstexprAddressIsFunction(const ConstexprValue* value);
bool ConstexprStaticAddressAt(Symbol* symbol, size_t offset,
                              TypeRecord* pointee, ConstexprValue* result);
bool ConstexprAddressInsideObject(ConstexprObject* root, size_t offset,
                                  TypeRecord* pointee, ConstexprValue* result);
ConstexprObject* ConstexprDurableCharArrayObject(TypeRecord* element,
                                                 const unsigned char* bytes,
                                                 size_t byte_count);

static void ConstexprPCodeImageInit(ConstexprPCodeImage* image) {
  image->text = NULL;
  image->text_size = 0;
  image->text_base = 0;
  image->rodata = NULL;
  image->rodata_size = 0;
  image->exception_table = NULL;
  image->exception_table_size = 0;
  image->entry = 0;
  image->owns_memory = true;
}

static void ConstexprPCodeImageDestruct(ConstexprPCodeImage* image) {
  if (image->owns_memory) {
    free(image->text);
    free(image->rodata);
    free(image->exception_table);
  }
  image->text = NULL;
  image->text_size = 0;
  image->text_base = 0;
  image->rodata = NULL;
  image->rodata_size = 0;
  image->exception_table = NULL;
  image->exception_table_size = 0;
  image->entry = 0;
  image->owns_memory = true;
}

static size_t ConstexprPCodeHostBufferSize(size_t object_size) {
  size_t size = object_size == 0 ? 1 : object_size;
  size = (size + 7) & ~(size_t)7;
  return size < 64 ? 64 : size;
}

static bool ConstexprPCodeImageCopyFromCache(
    ConstexprPCodeImageCacheEntry* entry, ConstexprPCodeImage* image) {
  image->text = entry->text;
  image->text_size = entry->text_size;
  image->text_base = (uint64_t)(uintptr_t)image->text;
  image->rodata = entry->rodata;
  image->rodata_size = entry->rodata_size;
  image->exception_table = entry->exception_table;
  image->exception_table_size = entry->exception_table_size;
  image->entry = image->text_base + entry->entry_offset;
  image->owns_memory = false;
  return true;
}

static ConstexprPCodeImageCacheEntry* ConstexprPCodeFindCachedImage(
    TypeRecord* func) {
  if (!pcode_image_cache_initialized) {
    return NULL;
  }
  for (size_t i = 0; i < pcode_image_cache.length; i++) {
    ConstexprPCodeImageCacheEntry* entry = pcode_image_cache.value.p[i];
    if (entry != NULL && entry->func == func) {
      return entry;
    }
  }
  return NULL;
}

static void ConstexprPCodeCacheImage(TypeRecord* func,
                                     ConstexprPCodeImage* image) {
  if (!pcode_image_cache_initialized) {
    VectorInit(&pcode_image_cache);
    pcode_image_cache_initialized = true;
  }
  ConstexprPCodeImageCacheEntry* entry =
      malloc(sizeof(ConstexprPCodeImageCacheEntry));
  if (entry == NULL) {
    return;
  }
  entry->func = func;
  entry->text = image->text;
  entry->text_size = image->text_size;
  entry->rodata = image->rodata;
  entry->rodata_size = image->rodata_size;
  entry->exception_table = image->exception_table;
  entry->exception_table_size = image->exception_table_size;
  entry->entry_offset = image->entry - image->text_base;
  image->owns_memory = false;
  VectorAppend(&pcode_image_cache, entry);
}

static ConstexprPCodeObjectCacheEntry* ConstexprPCodeFindCachedObject(
    TypeRecord* func) {
  if (!pcode_object_cache_initialized) {
    return NULL;
  }
  for (size_t i = 0; i < pcode_object_cache.length; i++) {
    ConstexprPCodeObjectCacheEntry* entry = pcode_object_cache.value.p[i];
    if (entry != NULL && entry->func == func) {
      return entry;
    }
  }
  return NULL;
}

static void ConstexprPCodeCacheObject(TypeRecord* func, PCodeObject* object,
                                      Vector* referenced) {
  if (!pcode_object_cache_initialized) {
    VectorInit(&pcode_object_cache);
    pcode_object_cache_initialized = true;
  }
  ConstexprPCodeObjectCacheEntry* entry = malloc(sizeof(*entry));
  if (entry == NULL) {
    return;
  }
  entry->func = func;
  if (!PCodeObjectCopy(&entry->object, object)) {
    free(entry);
    return;
  }
  VectorInit(&entry->referenced);
  for (size_t i = 0; i < referenced->length; i++) {
    VectorAppend(&entry->referenced, referenced->value.p[i]);
  }
  VectorAppend(&pcode_object_cache, entry);
}

void ConstexprPCodeClearImageCache(void) {
  if (pcode_image_cache_initialized) {
    for (size_t i = 0; i < pcode_image_cache.length; i++) {
      ConstexprPCodeImageCacheEntry* entry = pcode_image_cache.value.p[i];
      if (entry != NULL) {
        free(entry->text);
        free(entry->rodata);
        free(entry->exception_table);
        free(entry);
      }
    }
    VectorDestruct(&pcode_image_cache);
    pcode_image_cache_initialized = false;
  }
  if (pcode_object_cache_initialized) {
    for (size_t i = 0; i < pcode_object_cache.length; i++) {
      ConstexprPCodeObjectCacheEntry* entry =
          pcode_object_cache.value.p[i];
      if (entry != NULL) {
        PCodeObjectDestruct(&entry->object);
        VectorDestruct(&entry->referenced);
        free(entry);
      }
    }
    VectorDestruct(&pcode_object_cache);
    pcode_object_cache_initialized = false;
  }
  if (pcode_static_data_initialized) {
    for (size_t i = 0; i < pcode_static_data.length; i++) {
      ConstexprPCodeStaticData* entry = pcode_static_data.value.p[i];
      if (entry != NULL) {
        StringDestruct(&entry->name);
        free(entry->memory);
        free(entry);
      }
    }
    VectorDestruct(&pcode_static_data);
    pcode_static_data_initialized = false;
  }
  if (pcode_thunk_cache_initialized) {
    VectorDestructWithContents(&pcode_thunk_cache, NULL, /*free_element=*/true);
    pcode_thunk_cache_initialized = false;
  }
  if (pcode_auto_stats_initialized) {
    VectorDestructWithContents(&pcode_auto_stats, NULL, /*free_element=*/true);
    pcode_auto_stats_initialized = false;
  }
}

const char* ConstexprPCodeCStringAt(uint64_t address) {
  if (address == 0) {
    return NULL;
  }
  if (pcode_static_data_initialized) {
    for (size_t i = 0; i < pcode_static_data.length; i++) {
      ConstexprPCodeStaticData* entry = pcode_static_data.value.p[i];
      if (entry == NULL || entry->memory == NULL || entry->size == 0) {
        continue;
      }
      uint64_t start = (uint64_t)(uintptr_t)entry->memory;
      uint64_t end = start + entry->size;
      if (address >= start && address < end) {
        return (const char*)(uintptr_t)address;
      }
    }
  }
  if (pcode_image_cache_initialized) {
    for (size_t i = 0; i < pcode_image_cache.length; i++) {
      ConstexprPCodeImageCacheEntry* entry = pcode_image_cache.value.p[i];
      if (entry == NULL || entry->rodata == NULL || entry->rodata_size == 0) {
        continue;
      }
      uint64_t start = (uint64_t)(uintptr_t)entry->rodata;
      uint64_t end = start + entry->rodata_size;
      if (address >= start && address < end) {
        return (const char*)(uintptr_t)address;
      }
    }
  }
  return NULL;
}

static bool VectorContainsPointer(Vector* vector, void* value) {
  for (size_t i = 0; i < vector->length; i++) {
    if (vector->value.p[i] == value) {
      return true;
    }
  }
  return false;
}

static Symbol* CollectReferencedConstexprSymbol(Symbol* symbol,
                                                Vector* referenced) {
  Symbol* callee = PCodeConstexprFunctionDefinition(symbol);
  if (callee == NULL || callee->type == NULL ||
      !callee->type->info.function.is_constexpr ||
      VectorContainsPointer(referenced, callee->type)) {
    return callee;
  }
  VectorAppend(referenced, callee->type);
  return callee;
}

static InitializedStaticVariable* FindConstexprInitializedStatic(
    Symbol* symbol) {
  if (symbol == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariable* var =
        compiler->initialized_static_variables.value.p[i];
    if (var != NULL && var->symbol == symbol) {
      return var;
    }
  }
  return NULL;
}

static void CollectConstexprStaticFunctionReferences(Symbol* symbol,
                                                     Vector* referenced) {
  InitializedStaticVariable* var = FindConstexprInitializedStatic(symbol);
  if (var == NULL) {
    return;
  }
  for (size_t i = 0; i < var->initializers.length; i++) {
    Initializer* init = var->initializers.value.p[i];
    if (init != NULL && init->type == kInitTypeSymbol) {
      (void)CollectReferencedConstexprSymbol(init->value.symbol, referenced);
    }
  }
}

static void CollectReferencedConstexprFunctions(PCodeGenerator* pcode,
                                                Vector* referenced) {
  for (TargetInstruction* inst = TargetFirstInstruction(&pcode->base);
       inst != NULL; inst = TargetNext(inst)) {
    if (inst->opcode == (TargetOpcode)P_OP(symbol)) {
      TargetSymbol* symbol_inst = (TargetSymbol*)inst;
      Symbol* callee =
          CollectReferencedConstexprSymbol(symbol_inst->symbol, referenced);
      if (callee != NULL && callee->type != NULL &&
          callee->type->info.function.is_constexpr) {
        symbol_inst->symbol = callee;
      } else {
        (void)RegisterConstexprPCodeStaticData(symbol_inst->symbol);
        CollectConstexprStaticFunctionReferences(symbol_inst->symbol,
                                                 referenced);
      }
    }
    for (int i = 0; i < TARGET_MAX_OPERANDS; i++) {
      TargetInstruction* operand = inst->operand[i];
      if (operand != NULL && operand->opcode == (TargetOpcode)P_OP(symbol)) {
        TargetSymbol* symbol_operand = (TargetSymbol*)operand;
        Symbol* callee = CollectReferencedConstexprSymbol(
            symbol_operand->symbol, referenced);
        if (callee != NULL && callee->type != NULL &&
            callee->type->info.function.is_constexpr) {
          symbol_operand->symbol = callee;
        } else {
          (void)RegisterConstexprPCodeStaticData(symbol_operand->symbol);
          CollectConstexprStaticFunctionReferences(symbol_operand->symbol,
                                                   referenced);
        }
      }
    }
  }
}

static bool IsUninitializedFriendlyPCodePropagation(IRNode* inst) {
  if (inst == NULL || !TypeIsUninitializedFriendly(inst->type) ||
      inst->outputs.length == 0) {
    return false;
  }
  for (size_t i = 0; i < inst->outputs.length; i++) {
    IRNode* user = inst->outputs.value.p[i];
    if (user == NULL || !TypeIsUninitializedFriendly(user->type) ||
        (!IRIsStore(user) && user->opcode != IR_OP(movi) &&
         user->opcode != IR_OP(cast))) {
      return false;
    }
  }
  return true;
}

static IRNode* FindInvalidPCodeValueRead(Generator* gen) {
  for (IRNode* inst = GeneratorFirstInstruction(gen); inst != NULL;
       inst = IRNext(inst)) {
    if (inst->value_state == kValueStateValid || IRIsVariable(inst) ||
        IRIsStore(inst) || inst->opcode == IR_OP(memzero) ||
        inst->opcode == IR_OP(addressof) ||
        inst->opcode == IR_OP(observable_checkpoint) ||
        inst->opcode == IR_OP(pusharg) ||
        (IRIsCall(inst) && inst->outputs.length == 0) ||
        (inst->type != NULL && TypeIsVoid(inst->type)) ||
        IsUninitializedFriendlyPCodePropagation(inst)) {
      continue;
    }
    return inst;
  }
  return NULL;
}

// Code generation reads the pass selection from the compiler rather than from
// compiler->target, so pointing the target at p-code is not enough: the p-code
// lowering would still run whichever passes the real target asked for.  That
// matters because p-code keeps its own selection, in particular leaving the
// loop passes off since it depends on the loop and phi shape they rewrite.
// The evaluator binds symbols itself and maps no GOT, so the p-code is never
// position independent, whatever the real target uses.
typedef struct {
  CompilerTarget* target;
  IROptimizations ir_optimizations;
  bool keep_ssa;
  bool pic;
  bool optimize;
  bool optimize_for_size;
  int opt_level;
} SavedCodegenTarget;

static SavedCodegenTarget EnterPCodeTarget(CompilerTarget* pcode_target) {
  SavedCodegenTarget saved;
  saved.target = compiler->target;
  saved.ir_optimizations = compiler->ir_optimizations;
  saved.keep_ssa = compiler->keep_ssa;
  saved.pic = compiler->pic;
  saved.optimize = compiler->optimize;
  saved.optimize_for_size = compiler->optimize_for_size;
  saved.opt_level = compiler->opt_level;
  compiler->target = pcode_target;
  compiler->ir_optimizations = pcode_target->ir_optimizations;
  compiler->keep_ssa = pcode_target->keep_ssa;
  compiler->pic = false;
  // Constant results must not depend on the caller's -O level.  The -O2
  // passes rewrite stack slots in a way the p-code lowering does not read
  // back, so a nested local folds to zero.
  compiler->optimize = false;
  compiler->optimize_for_size = false;
  compiler->opt_level = 0;
  return saved;
}

static void LeavePCodeTarget(SavedCodegenTarget saved) {
  compiler->target = saved.target;
  compiler->ir_optimizations = saved.ir_optimizations;
  compiler->keep_ssa = saved.keep_ssa;
  compiler->pic = saved.pic;
  compiler->optimize = saved.optimize;
  compiler->optimize_for_size = saved.optimize_for_size;
  compiler->opt_level = saved.opt_level;
}

static bool CompileFunctionToPCodeObject(TypeRecord* func, PCodeObject* object,
                                         Vector* referenced,
                                         const char** reason) {
  if (func == NULL || func->info.function.symbol == NULL) {
    *reason = "constexpr function has no symbol";
    return false;
  }
  // A function whose body is still being semantically analyzed has untyped
  // nodes and cannot be lowered.  This is the recursive/mutually-recursive
  // constexpr case: fail the fold cleanly here rather than relying on the
  // code-generation recovery longjmp below to catch every fatal path.
  if (VectorContainsPointer(&compiler->functions_being_analyzed, func)) {
    *reason = "callee body is still being analyzed";
    return false;
  }
  if (func->info.function.body == NULL ||
      (func->info.function.body->flags & kASTAnalyzed) == 0) {
    *reason = "callee body has not finished semantic analysis";
    return false;
  }
  Generator gen;
  GeneratorInit(&gen, &compiler->syntax, func);
  // This IR is only interpreted for constant evaluation, so suppress runtime-
  // only constructs like the noexcept terminate guard.
  gen.for_constant_evaluation = true;

  CompilerTarget* pcode_target = NewPCodeTarget();
  SavedCodegenTarget saved_target = EnterPCodeTarget(pcode_target);
  TypeRecord* saved_current_function = compiler->current_function;
  compiler->current_function = func;

  // Constant evaluation is speculative and may reach a callee whose inline body
  // has not yet been semantically analyzed (untyped nodes).  Lowering such a
  // body would otherwise hit an assertion deep in code generation; instead we
  // arm a recovery point so those paths longjmp back here and we fail the fold
  // gracefully.  Save/restore the previous state to support nested compilation.
  bool saved_recover = compiler->constexpr_codegen_recover;
  jmp_buf saved_abort;
  memcpy(saved_abort, compiler->constexpr_codegen_abort, sizeof(jmp_buf));
  compiler->constexpr_codegen_recover = true;
  PCodeGenerator* pcode = NULL;
  int saved_instantiation_depth = compiler->template_instantiation_depth;
  if (setjmp(compiler->constexpr_codegen_abort) == 0) {
    pcode = GenerateFunction(&gen);
  } else {
    pcode = NULL;  // recovered from an otherwise-fatal code generation path
    compiler->template_instantiation_depth = saved_instantiation_depth;
  }
  compiler->constexpr_codegen_recover = saved_recover;
  memcpy(compiler->constexpr_codegen_abort, saved_abort, sizeof(jmp_buf));

  if (pcode == NULL) {
    compiler->current_function = saved_current_function;
    LeavePCodeTarget(saved_target);
    pcode_target->cleanup = NULL;
    free(pcode_target);
    GeneratorDestruct(&gen);
    *reason = "pcode lowering failed";
    return false;
  }
  IRNode* invalid_read = FindInvalidPCodeValueRead(&gen);
  if (invalid_read != NULL) {
    *reason =
        invalid_read->value_state == kValueStateErroneous
            ? "erroneous value read in constexpr pcode"
            : "indeterminate value read in constexpr pcode";
    compiler->current_function = saved_current_function;
    LeavePCodeTarget(saved_target);
    pcode_target->cleanup(pcode);
    pcode_target->cleanup = NULL;
    free(pcode_target);
    GeneratorDestruct(&gen);
    return false;
  }
  if (referenced != NULL) {
    CollectReferencedConstexprFunctions(pcode, referenced);
  }
  bool built = PCodeObjectBuildFunction(object, pcode, reason);

  compiler->current_function = saved_current_function;
  LeavePCodeTarget(saved_target);
  pcode_target->cleanup(pcode);
  pcode_target->cleanup = NULL;
  free(pcode_target);
  GeneratorDestruct(&gen);
  return built;
}

typedef struct {
  const char* name;
  const uint32_t* stub;
} ConstexprPCodeRuntimeSymbol;

// Keep this table sorted by name for the binary search below.  Mangled names
// are matched in full: a prefix identifies an overload set, not a particular
// function ABI.
static const ConstexprPCodeRuntimeSymbol constexpr_pcode_runtime_symbols[] = {
    {"_Z4freePv", constexpr_pcode_free_stub},
    {"_Z6mallocj", constexpr_pcode_malloc_stub},
    {"_Z6mallocm", constexpr_pcode_malloc_stub},
    {"_Z6mallocy", constexpr_pcode_malloc_stub},
    {"_Z7reallocPvj", constexpr_pcode_realloc_stub},
    {"_Z7reallocPvm", constexpr_pcode_realloc_stub},
    {"_Z7reallocPvy", constexpr_pcode_realloc_stub},
    {"_ZdaPv", constexpr_pcode_free_stub},
    {"_ZdaPvj", constexpr_pcode_free_stub},
    {"_ZdaPvm", constexpr_pcode_free_stub},
    {"_ZdaPvy", constexpr_pcode_free_stub},
    {"_ZdlPv", constexpr_pcode_free_stub},
    {"_ZdlPvj", constexpr_pcode_free_stub},
    {"_ZdlPvm", constexpr_pcode_free_stub},
    {"_ZdlPvy", constexpr_pcode_free_stub},
    {"_Znaj", constexpr_pcode_malloc_stub},
    {"_ZnajPv", constexpr_pcode_placement_new_stub},
    {"_Znam", constexpr_pcode_malloc_stub},
    {"_ZnamPv", constexpr_pcode_placement_new_stub},
    {"_Znay", constexpr_pcode_malloc_stub},
    {"_ZnayPv", constexpr_pcode_placement_new_stub},
    {"_Znwj", constexpr_pcode_malloc_stub},
    {"_ZnwjPv", constexpr_pcode_placement_new_stub},
    {"_Znwm", constexpr_pcode_malloc_stub},
    {"_ZnwmPv", constexpr_pcode_placement_new_stub},
    {"_Znwy", constexpr_pcode_malloc_stub},
    {"_ZnwyPv", constexpr_pcode_placement_new_stub},
    {"__davecc_constexpr_end_catch", constexpr_pcode_end_catch_stub},
    {"__davecc_constexpr_invalid_throw",
     constexpr_pcode_invalid_operation_stub},
    {"__davecc_constexpr_throw", constexpr_pcode_constexpr_throw_stub},
    {"__davecc_current_exception_addr",
     constexpr_pcode_current_exception_address_stub},
    {"__davecc_current_exception_f4",
     constexpr_pcode_current_exception_f4_stub},
    {"__davecc_current_exception_f8",
     constexpr_pcode_current_exception_f8_stub},
    {"__davecc_current_exception_i1",
     constexpr_pcode_current_exception_integer_stub},
    {"__davecc_current_exception_i2",
     constexpr_pcode_current_exception_integer_stub},
    {"__davecc_current_exception_i4",
     constexpr_pcode_current_exception_integer_stub},
    {"__davecc_current_exception_i8",
     constexpr_pcode_current_exception_integer_stub},
    {"__davecc_current_exception_int",
     constexpr_pcode_current_exception_integer_stub},
    {"__davecc_current_exception_object",
     constexpr_pcode_current_exception_pointer_stub},
    {"__davecc_current_exception_ptr",
     constexpr_pcode_current_exception_pointer_stub},
    {"__davecc_exception_ptr_current",
     constexpr_pcode_exception_ptr_current_stub},
    {"__davecc_exception_ptr_release",
     constexpr_pcode_exception_ptr_release_stub},
    {"__davecc_exception_ptr_retain",
     constexpr_pcode_exception_ptr_retain_stub},
    {"__davecc_exception_ptr_rethrow",
     constexpr_pcode_exception_ptr_rethrow_stub},
    {"__davecc_ld_add", constexpr_pcode_ld_add_stub},
    {"__davecc_ld_cmp", constexpr_pcode_ld_cmp_stub},
    {"__davecc_ld_div", constexpr_pcode_ld_div_stub},
    {"__davecc_ld_from_f32", constexpr_pcode_ld_from_f32_stub},
    {"__davecc_ld_from_f64", constexpr_pcode_ld_from_f64_stub},
    {"__davecc_ld_from_i64", constexpr_pcode_ld_from_i64_stub},
    {"__davecc_ld_from_u64", constexpr_pcode_ld_from_u64_stub},
    {"__davecc_ld_mul", constexpr_pcode_ld_mul_stub},
    {"__davecc_ld_neg", constexpr_pcode_ld_neg_stub},
    {"__davecc_ld_sub", constexpr_pcode_ld_sub_stub},
    {"__davecc_ld_to_f32", constexpr_pcode_ld_to_f32_stub},
    {"__davecc_ld_to_f64", constexpr_pcode_ld_to_f64_stub},
    {"__davecc_ld_to_i64", constexpr_pcode_ld_to_i64_stub},
    {"__davecc_ld_to_u64", constexpr_pcode_ld_to_u64_stub},
    {"__davecc_resume", constexpr_pcode_resume_stub},
    {"__davecc_start_lifetime", constexpr_pcode_start_lifetime_stub},
    {"__davecc_throw", constexpr_pcode_throw_stub},
    {"__davecc_throw_f4", constexpr_pcode_throw_f4_stub},
    {"__davecc_throw_f8", constexpr_pcode_throw_f8_stub},
    {"__davecc_throw_i8", constexpr_pcode_throw_i8_stub},
    {"__davecc_uncaught_exceptions",
     constexpr_pcode_uncaught_exceptions_stub},
    {"abort", constexpr_pcode_invalid_operation_stub},
    {"free", constexpr_pcode_free_stub},
    {"malloc", constexpr_pcode_malloc_stub},
    {"memcpy", constexpr_pcode_memcpy_stub},
    {"operator delete", constexpr_pcode_free_stub},
    {"operator delete[]", constexpr_pcode_free_stub},
    {"operator new", constexpr_pcode_malloc_stub},
    {"operator new[]", constexpr_pcode_malloc_stub},
    {"realloc", constexpr_pcode_realloc_stub},
};

static bool ConstexprPCodeRuntimeSymbolAddress(const char* symbol,
                                               uint64_t* address) {
  if (symbol == NULL || address == NULL) {
    return false;
  }
  size_t begin = 0;
  size_t end = sizeof(constexpr_pcode_runtime_symbols) /
               sizeof(constexpr_pcode_runtime_symbols[0]);
  while (begin < end) {
    size_t middle = begin + (end - begin) / 2;
    const ConstexprPCodeRuntimeSymbol* candidate =
        &constexpr_pcode_runtime_symbols[middle];
    int comparison = strcmp(symbol, candidate->name);
    if (comparison < 0) {
      end = middle;
    } else if (comparison > 0) {
      begin = middle + 1;
    } else {
      *address = (uint64_t)(uintptr_t)candidate->stub;
      return true;
    }
  }
  return false;
}

static bool IsConstexprPCodeRuntimeCallSymbol(Symbol* symbol) {
  if (symbol == NULL || symbol->name.value == NULL) {
    return false;
  }
  // A source definition takes precedence over a runtime hook with the same
  // external name.
  if (PCodeConstexprFunctionDefinition(symbol) != NULL) {
    return false;
  }
  const char* runtime_name = SymbolAsmNameOrName(symbol);
  uint64_t address;
  return ConstexprPCodeRuntimeSymbolAddress(runtime_name, &address);
}

static InitializedStaticVariable* FindConstexprInitializedStaticByName(
    const char* name) {
  if (name == NULL) {
    return NULL;
  }
  char namebuf[1024];
  for (size_t i = 0; i < compiler->initialized_static_variables.length; i++) {
    InitializedStaticVariable* var =
        compiler->initialized_static_variables.value.p[i];
    if (var != NULL && var->symbol != NULL &&
        strcmp(TargetSymbolName(var->symbol, namebuf, sizeof(namebuf)), name) ==
            0) {
      return var;
    }
  }
  return NULL;
}

static unsigned char* DirectImageSectionMemory(
    ConstexprPCodeImage* image, PCodeObjectSection section, size_t* size) {
  switch (section) {
    case kPCodeObjectText:
      if (size != NULL) *size = image->text_size;
      return image->text;
    case kPCodeObjectROData:
      if (size != NULL) *size = image->rodata_size;
      return image->rodata;
    case kPCodeObjectExceptionTable:
      if (size != NULL) *size = image->exception_table_size;
      return image->exception_table;
  }
  if (size != NULL) *size = 0;
  return NULL;
}

static uint64_t DirectSymbolRuntimeAddress(PCodeObject* object,
                                           ConstexprPCodeImage* image,
                                           const char* name, bool* ok);

// Where an unresolved data symbol points: no memory is mapped there, so only
// following the pointer fails.
#define kConstexprPCodeUnresolvedAddress UINT64_C(1)

// An image whose code or data names a symbol this compilation cannot supply
// still runs when a constant result is required; evaluation fails only if the
// symbol is actually used.
static bool ConstexprPCodeMayStubUnresolvedSymbols(void) {
  return (compiler->constexpr_eval_mode == kConstexprEvalPCode ||
          compiler->constexpr_eval_mode == kConstexprEvalAudit) &&
         (compiler->current_function == NULL ||
          compiler->constant_evaluation_required_depth > 0);
}

static bool StoreDirectConstexprPCodeInitializer(
    PCodeObject* object, ConstexprPCodeImage* image,
    ConstexprPCodeStaticData* entry, Initializer* init) {
  if (entry == NULL || init == NULL || init->offset < 0 ||
      (size_t)init->offset >= entry->size) {
    return false;
  }
  unsigned char* dest = entry->memory + init->offset;
  size_t available = entry->size - (size_t)init->offset;
  switch (init->type) {
    case kInitTypeByte:
      if (available < sizeof(init->value.byte)) return false;
      memcpy(dest, &init->value.byte, sizeof(init->value.byte));
      return true;
    case kInitTypeHalf:
      if (available < sizeof(init->value.half)) return false;
      memcpy(dest, &init->value.half, sizeof(init->value.half));
      return true;
    case kInitTypeWord:
      if (available < sizeof(init->value.word)) return false;
      memcpy(dest, &init->value.word, sizeof(init->value.word));
      return true;
    case kInitTypeLong:
      if (available < sizeof(init->value._long)) return false;
      memcpy(dest, &init->value._long, sizeof(init->value._long));
      return true;
    case kInitTypeSymbol: {
      char symbol_name[1024];
      const char* target_name =
          TargetSymbolName(init->value.symbol, symbol_name, sizeof(symbol_name));
      bool address_ok = true;
      uint64_t address = DirectSymbolRuntimeAddress(
          object, image, target_name, &address_ok);
      if (!address_ok) {
        // Such as a vtable's type_info pointer, whose own vtable lives in the
        // C++ runtime: the data stays usable unless the pointer is followed.
        if (!ConstexprPCodeMayStubUnresolvedSymbols()) {
          return false;
        }
        address = kConstexprPCodeUnresolvedAddress;
      }
      address += (uint64_t)init->symbol_addend;
      size_t pointer_size = (size_t)SizeofPointer();
      if (available < pointer_size) return false;
      memcpy(dest, &address, pointer_size);
      return true;
    }
    case kInitTypeString: {
      char literal_name[64];
      snprintf(literal_name, sizeof(literal_name), ".str.%d",
               init->value.literal_id);
      bool address_ok = true;
      uint64_t address = DirectSymbolRuntimeAddress(
          object, image, literal_name, &address_ok);
      size_t pointer_size = (size_t)SizeofPointer();
      if (!address_ok || available < pointer_size) return false;
      memcpy(dest, &address, pointer_size);
      return true;
    }
    case kInitTypeMemory: {
      size_t length = init->value.memory.length;
      if (length > available) {
        return false;
      }
      if (length != 0) {
        if (init->value.memory.value == NULL) {
          return false;
        }
        memcpy(dest, init->value.memory.value, length);
      }
      return true;
    }
  }
  return false;
}

static bool RegisterDirectConstexprPCodeGeneratedStatic(
    PCodeObject* object, ConstexprPCodeImage* image, const char* name) {
  InitializedStaticVariable* var =
      FindConstexprInitializedStaticByName(name);
  if (var == NULL) {
    return false;
  }
  if (PCodeSymbolIsExternalStatic(var->symbol)) {
    // Its runtime initializer is not its value during constant evaluation.
    return RegisterConstexprPCodeExternalData(var->symbol);
  }
  size_t size = var->size == 0 ? 1 : var->size;
  ConstexprPCodeStaticData* entry = calloc(1, sizeof(*entry));
  unsigned char* memory = calloc(1, size);
  if (entry == NULL || memory == NULL) {
    free(entry);
    free(memory);
    return false;
  }
  StringInit(&entry->name, name);
  entry->memory = memory;
  entry->size = size;
  if (!pcode_static_data_initialized) {
    VectorInit(&pcode_static_data);
    pcode_static_data_initialized = true;
  }
  VectorAppend(&pcode_static_data, entry);
  for (size_t i = 0; i < var->initializers.length; i++) {
    Initializer* init = var->initializers.value.p[i];
    if (!StoreDirectConstexprPCodeInitializer(object, image, entry, init)) {
      // Storing an initializer can register other statics (a vptr's typeinfo,
      // a string literal). Those land after this entry, so dropping the last
      // element would free this entry while leaving it in the vector.
      for (size_t j = 0; j < pcode_static_data.length; j++) {
        if (pcode_static_data.value.p[j] == entry) {
          for (size_t k = j + 1; k < pcode_static_data.length; k++) {
            pcode_static_data.value.p[k - 1] = pcode_static_data.value.p[k];
          }
          pcode_static_data.length--;
          break;
        }
      }
      StringDestruct(&entry->name);
      free(entry->memory);
      free(entry);
      return false;
    }
  }
  return true;
}

static uint64_t DirectSymbolRuntimeAddress(PCodeObject* object,
                                           ConstexprPCodeImage* image,
                                           const char* name, bool* ok) {
  PCodeObjectSymbol* object_symbol = PCodeObjectFindSymbol(object, name);
  if (object_symbol != NULL && object_symbol->defined) {
    unsigned char* memory =
        DirectImageSectionMemory(image, object_symbol->section, NULL);
    if (memory == NULL) {
      *ok = false;
      return 0;
    }
    return (uint64_t)(uintptr_t)memory + object_symbol->offset;
  }
  uint64_t runtime_address = 0;
  if (ConstexprPCodeRuntimeSymbolAddress(name, &runtime_address)) {
    return runtime_address;
  }
  ConstexprPCodeStaticData* static_data =
      FindConstexprPCodeStaticData(name);
  if (static_data == NULL && RegisterConstexprPCodeLiteral(name)) {
    static_data = FindConstexprPCodeStaticData(name);
  }
  if (static_data == NULL &&
      RegisterDirectConstexprPCodeGeneratedStatic(object, image, name)) {
    static_data = FindConstexprPCodeStaticData(name);
  }
  if (static_data != NULL) {
    return (uint64_t)(uintptr_t)static_data->memory;
  }
  PCodeObjectSymbol* symbol = PCodeObjectFindSymbol(object, name);
  if (symbol == NULL || !symbol->defined) {
    *ok = false;
    return 0;
  }
  unsigned char* memory =
      DirectImageSectionMemory(image, symbol->section, NULL);
  if (memory == NULL) {
    *ok = false;
    return 0;
  }
  return (uint64_t)(uintptr_t)memory + symbol->offset;
}

static bool CopyDirectPCodeSection(const String* section,
                                   unsigned char** memory, size_t* size,
                                   const char** reason) {
  *size = section->length;
  *memory = malloc(*size == 0 ? 1 : *size);
  if (*memory == NULL) {
    *reason = "could not allocate direct constexpr pcode section";
    return false;
  }
  memcpy(*memory, section->value, *size);
  return true;
}

static bool ApplyDirectPCodeFixup(PCodeObject* object,
                                  ConstexprPCodeImage* image,
                                  PCodeObjectFixup* fixup,
                                  const char** reason) {
  size_t section_size = 0;
  unsigned char* section = DirectImageSectionMemory(
      image, fixup->section, &section_size);
  size_t write_size =
      fixup->kind == kPCodeFixupData32 ? sizeof(uint32_t) : sizeof(uint64_t);
  if (section == NULL || fixup->offset > section_size ||
      write_size > section_size - fixup->offset) {
    *reason = "bad direct constexpr pcode fixup";
    return false;
  }
  bool ok = true;
  uint64_t symbol = DirectSymbolRuntimeAddress(
      object, image, fixup->symbol_name.value, &ok);
  if (!ok && ConstexprPCodeMayStubUnresolvedSymbols()) {
    if (fixup->kind == kPCodeFixupCall) {
      symbol = (uint64_t)(uintptr_t)constexpr_pcode_invalid_operation_stub;
    } else if (fixup->kind == kPCodeFixupAbsolute ||
               fixup->kind == kPCodeFixupAddress ||
               fixup->kind == kPCodeFixupData64 ||
               fixup->kind == kPCodeFixupData32) {
      symbol = kConstexprPCodeUnresolvedAddress;
    } else {
      *reason = "unresolved direct constexpr pcode symbol";
      return false;
    }
  } else if (!ok) {
    *reason = "unresolved direct constexpr pcode symbol";
    return false;
  }
  unsigned char* target = section + fixup->offset;
  uint64_t value = symbol + fixup->addend;
  switch (fixup->kind) {
    case kPCodeFixupBranch:
      value -= (uint64_t)(uintptr_t)target + 8;
      memcpy(target + 4, &value, sizeof(uint32_t));
      return true;
    case kPCodeFixupAddress:
    case kPCodeFixupPCRelative:
    case kPCodeFixupCall:
    case kPCodeFixupJump:
      value -= (uint64_t)(uintptr_t)target + 12;
      memcpy(target + 4, &value, sizeof(value));
      return true;
    case kPCodeFixupAbsolute:
      memcpy(target + 4, &value, sizeof(value));
      return true;
    case kPCodeFixupData64:
      memcpy(target, &value, sizeof(value));
      return true;
    case kPCodeFixupData32: {
      uint32_t value32 = (uint32_t)value;
      memcpy(target, &value32, sizeof(value32));
      return true;
    }
  }
  *reason = "unknown direct constexpr pcode fixup";
  return false;
}

static bool FinalizeDirectPCodeImage(PCodeObject* object,
                                     const char* entry_name,
                                     ConstexprPCodeImage* image,
                                     const char** reason) {
  if (!CopyDirectPCodeSection(&object->text, &image->text,
                              &image->text_size, reason) ||
      !CopyDirectPCodeSection(&object->rodata, &image->rodata,
                              &image->rodata_size, reason) ||
      !CopyDirectPCodeSection(&object->exception_table,
                              &image->exception_table,
                              &image->exception_table_size, reason)) {
    return false;
  }
  image->text_base = (uint64_t)(uintptr_t)image->text;
  for (size_t i = 0; i < object->fixups.length; i++) {
    if (!ApplyDirectPCodeFixup(object, image, object->fixups.value.p[i],
                               reason)) {
      return false;
    }
  }
  bool ok = true;
  image->entry =
      DirectSymbolRuntimeAddress(object, image, entry_name, &ok);
  if (!ok) {
    *reason = "could not resolve direct constexpr pcode entry";
    return false;
  }
  return true;
}

static bool CompileFunctionToPCodeObjectCached(TypeRecord* func,
                                                PCodeObject* object,
                                                Vector* referenced,
                                                const char** reason) {
  ConstexprPCodeObjectCacheEntry* cached =
      ConstexprPCodeFindCachedObject(func);
  if (cached != NULL) {
    if (!PCodeObjectAppend(object, &cached->object, reason)) {
      return false;
    }
    for (size_t i = 0; i < cached->referenced.length; i++) {
      VectorAppend(referenced, cached->referenced.value.p[i]);
    }
    return true;
  }
  PCodeObject part;
  PCodeObjectInit(&part);
  Vector local_referenced;
  VectorInit(&local_referenced);
  bool ok =
      CompileFunctionToPCodeObject(func, &part, &local_referenced, reason);
  if (ok) {
    ConstexprPCodeCacheObject(func, &part, &local_referenced);
    ok = PCodeObjectAppend(object, &part, reason);
  }
  if (ok) {
    for (size_t i = 0; i < local_referenced.length; i++) {
      VectorAppend(referenced, local_referenced.value.p[i]);
    }
  }
  VectorDestruct(&local_referenced);
  PCodeObjectDestruct(&part);
  return ok;
}

static bool CompileConstexprFunctionImage(TypeRecord* func,
                                          ConstexprPCodeImage* image,
                                          const char** reason) {
  ConstexprPCodeImageCacheEntry* cached =
      ConstexprPCodeFindCachedImage(func);
  if (cached != NULL) {
    if (ConstexprPCodeImageCopyFromCache(cached, image)) {
      return true;
    }
    *reason = "could not copy cached constexpr pcode image";
    return false;
  }

  PCodeObject object;
  PCodeObjectInit(&object);
  Vector pending;
  Vector emitted;
  VectorInit(&pending);
  VectorInit(&emitted);
  VectorAppend(&pending, func);
  bool ok = true;
  for (size_t i = 0; ok && i < pending.length; i++) {
    TypeRecord* current = pending.value.p[i];
    if (VectorContainsPointer(&emitted, current)) {
      continue;
    }
    VectorAppend(&emitted, current);
    Vector referenced;
    VectorInit(&referenced);
    ok = CompileFunctionToPCodeObjectCached(current, &object, &referenced,
                                             reason);
    if (ok) {
      for (size_t j = 0; j < referenced.length; j++) {
        TypeRecord* callee = referenced.value.p[j];
        if (!VectorContainsPointer(&emitted, callee) &&
            !VectorContainsPointer(&pending, callee)) {
          VectorAppend(&pending, callee);
        }
      }
    }
    VectorDestruct(&referenced);
  }
  VectorDestruct(&pending);
  VectorDestruct(&emitted);
  if (!ok) {
    PCodeObjectDestruct(&object);
    return false;
  }

  char namebuf[256];
  const char* entry_name =
      TargetSymbolName(func->info.function.symbol, namebuf, sizeof(namebuf));
  ok = FinalizeDirectPCodeImage(&object, entry_name, image, reason);
  PCodeObjectDestruct(&object);
  if (ok) {
    ConstexprPCodeCacheImage(func, image);
  }
  return ok;
}

static size_t ConstexprPCodeArgumentSize(TypeRecord* type) {
  if (type == NULL) {
    return 0;
  }
  TypeRecordCalculateSize(type);
  if (TypeIsMemberPointer(type)) {
    int size = MemberPointerSize(type);
    return size < 4 ? 4 : (size_t)size;
  }
  if (TypeUsesFloat32Representation(type) || TypeIsInt(type) ||
      TypeIsShort(type) ||
      TypeIsCharFamily(type)) {
    return 4;
  }
  if (TypeIsLong(type)) {
    return type->size > 4 ? 8 : 4;
  }
  if (TypeUsesFloat64Representation(type) ||
      TypeIsLongLong(type) || TypeIsPointerOrArray(type) ||
      TypeIsFunction(type)) {
    return 8;
  }
  // The pcode callee places a class argument at its exact type size, with no
  // padding between parameters. Rounding a one-byte class up to a word puts
  // the next argument in that padding, so the callee reads it as zero.
  if (TypeIsStructOrUnion(type) && type->size > 0) {
    return (size_t)type->size;
  }
  return type->size < 4 ? 4 : type->size;
}

static void StoreConstexprPCodeWord(unsigned char* dest, int64_t value,
                                    int word) {
  if (word == 4) {
    int32_t narrowed = (int32_t)value;
    memcpy(dest, &narrowed, sizeof(narrowed));
  } else if (word == 2) {
    int16_t narrowed = (int16_t)value;
    memcpy(dest, &narrowed, sizeof(narrowed));
  } else {
    memcpy(dest, &value, sizeof(value));
  }
}

static bool ResolveConstexprPCodeFunctionAddress(PCodeVM* vm, Symbol* function,
                                                 uint64_t* address,
                                                 const char** reason) {
  if (function == NULL || function->type == NULL ||
      !TypeIsFunction(function->type) || address == NULL) {
    *reason = "could not resolve constexpr function-pointer argument";
    return false;
  }
  ConstexprPCodeImage image;
  ConstexprPCodeImageInit(&image);
  DiagnosticSuppressBegin();
  bool ok = CompileConstexprFunctionImage(function->type, &image, reason);
  DiagnosticSuppressEnd();
  if (!ok) {
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  if (!PCodeVMRegisterMemoryRegion(vm, image.text, image.text_size, false) ||
      !PCodeVMRegisterMemoryRegion(vm, image.rodata, image.rodata_size,
                                   false) ||
      !PCodeVMRegisterMemoryRegion(vm, image.exception_table,
                                   image.exception_table_size, false)) {
    ConstexprPCodeImageDestruct(&image);
    *reason = "could not register constexpr function-pointer image";
    return false;
  }
  *address = image.entry;
  ConstexprPCodeImageDestruct(&image);
  return true;
}

static bool StoreConstexprMemberPointerArgument(PCodeVM* vm, TypeRecord* type,
                                                ASTNode* arg,
                                                unsigned char* dest,
                                                const char** reason) {
  MemberPointerValue value;
  if (!MemberPointerTryEvaluateConstant(arg, type, &value)) {
    *reason = "could not evaluate member-pointer constexpr argument";
    return false;
  }
  int word = compiler != NULL ? compiler->pointer_size : 8;
  int64_t ptr = value.ptr;
  if (value.fn_symbol != NULL) {
    uint64_t address = 0;
    if (!ResolveConstexprPCodeFunctionAddress(vm, value.fn_symbol, &address,
                                              reason)) {
      return false;
    }
    ptr = (int64_t)address;
  }
  StoreConstexprPCodeWord(dest, ptr, word);
  if (MemberPointerUsesPairLayout(type)) {
    StoreConstexprPCodeWord(dest + word, value.adj, word);
  }
  return true;
}

static bool StoreConstexprScalarBytes(TypeRecord* type, ConstexprValue* value,
                                      unsigned char* dest) {
  if (type == NULL || value == NULL || dest == NULL || value->is_object ||
      value->is_address) {
    return false;
  }
  if (TypeIsFloatingPoint(type)) {
    if (TypeUsesFloat32Representation(type)) {
      float fvalue = (float)value->fvalue;
      memcpy(dest, &fvalue, sizeof(fvalue));
      return true;
    }
    if (TypeUsesLongDoubleRepresentation(type)) {
      double dvalue = value->is_floating ? value->fvalue : (double)value->ivalue;
      FPBits bits = FPBitsFromF64(dvalue, compiler->long_double_format);
      memcpy(dest, &bits, sizeof(bits));
      return true;
    }
    double dvalue = value->is_floating ? value->fvalue : (double)value->ivalue;
    memcpy(dest, &dvalue, sizeof(dvalue));
    return true;
  }
  int64_t ivalue = value->is_floating ? (int64_t)value->fvalue : value->ivalue;
  size_t size = type->size == 0 ? sizeof(int64_t) : type->size;
  if (size == 1) {
    int8_t v = (int8_t)ivalue;
    memcpy(dest, &v, sizeof(v));
  } else if (size == 2) {
    int16_t v = (int16_t)ivalue;
    memcpy(dest, &v, sizeof(v));
  } else if (size == 4) {
    int32_t v = (int32_t)ivalue;
    memcpy(dest, &v, sizeof(v));
  } else {
    memcpy(dest, &ivalue, sizeof(ivalue));
  }
  return true;
}

// Where marshalling an AST-evaluated object for one p-code run puts the
// objects its pointers designate.
typedef struct {
  PCodeVM* vm;
  Vector* allocations;      // host memory freed after the run
  Vector* address_regions;  // ConstexprPCodeAddressRegion*
} ConstexprPCodeMarshal;

// The bytes of a character array the AST evaluator built, or NULL.
static unsigned char* ConstexprPCodeCharArrayBytes(ConstexprObject* array,
                                                   size_t* size) {
  TypeRecord* type = array->type;
  size_t elem_size = type->next->size;
  *size = array->slots.length * elem_size;
  if (*size == 0) {
    return NULL;
  }
  unsigned char* bytes = calloc(1, *size);
  if (bytes == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < array->slots.length; i++) {
    ConstexprValue* slot = array->slots.value.p[i];
    if (slot == NULL || slot->is_object || slot->is_address ||
        !StoreConstexprScalarBytes(type->next, slot, bytes + i * elem_size)) {
      free(bytes);
      return NULL;
    }
  }
  return bytes;
}

// The host copy, for this run, of a character array the AST evaluator points
// into.  Its address region maps pointers the run returns back to |array|.
static unsigned char* ConstexprPCodeCharArrayMemory(
    ConstexprPCodeMarshal* marshal, ConstexprObject* array) {
  for (size_t i = 0; i < marshal->address_regions->length; i++) {
    ConstexprPCodeAddressRegion* region =
        marshal->address_regions->value.p[i];
    if (region != NULL && region->pointee && region->object == array) {
      return region->memory;
    }
  }
  size_t size = 0;
  unsigned char* bytes = ConstexprPCodeCharArrayBytes(array, &size);
  if (bytes == NULL) {
    return NULL;
  }
  ConstexprPCodeAddressRegion* region = malloc(sizeof(*region));
  if (region == NULL) {
    free(bytes);
    return NULL;
  }
  if (!PCodeVMRegisterMemoryRegion(marshal->vm, bytes, size, false)) {
    free(region);
    free(bytes);
    return NULL;
  }
  VectorAppend(marshal->allocations, bytes);
  *region = (ConstexprPCodeAddressRegion){
      .memory = bytes,
      .size = size,
      .type = array->type,
      .object = array,
      .pointee = true,
  };
  VectorAppend(marshal->address_regions, region);
  return bytes;
}

// The read-only copy, kept with the p-code static data, of a character array
// that AST-evaluated static data points into.  Pointers into it are host
// addresses of static data, as in p-code-evaluated objects.
static unsigned char* ConstexprPCodeStaticCharArrayMemory(
    ConstexprObject* array) {
  size_t size = 0;
  unsigned char* bytes = ConstexprPCodeCharArrayBytes(array, &size);
  if (bytes == NULL) {
    return NULL;
  }
  if (!pcode_static_data_initialized) {
    VectorInit(&pcode_static_data);
    pcode_static_data_initialized = true;
  }
  for (size_t i = 0; i < pcode_static_data.length; i++) {
    ConstexprPCodeStaticData* entry = pcode_static_data.value.p[i];
    if (entry != NULL && entry->name.value == NULL && entry->size == size &&
        memcmp(entry->memory, bytes, size) == 0) {
      free(bytes);
      return entry->memory;
    }
  }
  ConstexprPCodeStaticData* entry = calloc(1, sizeof(*entry));
  if (entry == NULL) {
    free(bytes);
    return NULL;
  }
  StringInit(&entry->name, NULL);
  entry->memory = bytes;
  entry->size = size;
  VectorAppend(&pcode_static_data, entry);
  return bytes;
}

// |marshal| is NULL for static data, which outlives any one run.
static bool StoreConstexprAddressBytes(ConstexprPCodeMarshal* marshal,
                                       TypeRecord* type,
                                       ConstexprValue* value,
                                       unsigned char* dest) {
  if (!TypeIsPointer(type)) {
    return false;
  }
  ConstexprValue address = *value;
  ConstexprCanonicalizeAddressValue(&address);
  ConstexprValue host = {0};
  if (address.address_object == NULL && address.address_binding == NULL &&
      address.address_slot == NULL && address.heap_block == NULL) {
    host.ivalue = address.ivalue;
    return StoreConstexprScalarBytes(type, &host, dest);
  }
  Symbol* target = NULL;
  size_t target_offset = 0;
  if (ConstexprStaticAddressTarget(&address, &target, &target_offset) &&
      RegisterConstexprPCodeStaticData(target)) {
    char namebuf[1024];
    ConstexprPCodeStaticData* entry = FindConstexprPCodeStaticData(
        TargetSymbolName(target, namebuf, sizeof(namebuf)));
    if (entry != NULL && target_offset <= entry->size &&
        (marshal == NULL || RegisterConstexprPCodeStaticRegion(marshal->vm,
                                                               entry))) {
      host.ivalue = (int64_t)(uintptr_t)(entry->memory + target_offset);
      return StoreConstexprScalarBytes(type, &host, dest);
    }
  }
  Symbol* symbol = ConstexprAddressBindingSymbol(&address);
  if (symbol != NULL && address.address_object == NULL &&
      address.address_slot == NULL && address.heap_block == NULL &&
      symbol->type != NULL && TypeIsConst(symbol->type) &&
      (TypeIsIntegral(symbol->type) || TypeIsFloatingPoint(symbol->type)) &&
      !symbol->flags.is_temp && !symbol->flags.is_argument &&
      (!symbol->flags.is_local || StorageIs(symbol->storage, STO(static)))) {
    char namebuf[1024];
    ConstexprPCodeStaticData* entry =
        RegisterConstexprPCodeStaticData(symbol)
            ? FindConstexprPCodeStaticData(
                  TargetSymbolName(symbol, namebuf, sizeof(namebuf)))
            : NULL;
    if (entry == NULL ||
        (marshal != NULL &&
         !PCodeVMRegisterMemoryRegion(marshal->vm, entry->memory, entry->size,
                                      false))) {
      return false;
    }
    host.ivalue = (int64_t)(uintptr_t)entry->memory;
    return StoreConstexprScalarBytes(type, &host, dest);
  }
  ConstexprObject* array = address.address_object;
  if ((marshal != NULL && marshal->address_regions == NULL) || array == NULL ||
      address.address_binding != NULL || address.heap_block != NULL ||
      array->type == NULL || !TypeIsFixedArray(array->type) ||
      array->type->next == NULL ||
      !(TypeIsCharFamily(array->type->next) ||
        TypeIsWchar(array->type->next)) ||
      address.address_index > array->slots.length) {
    return false;
  }
  unsigned char* memory =
      marshal != NULL ? ConstexprPCodeCharArrayMemory(marshal, array)
                      : ConstexprPCodeStaticCharArrayMemory(array);
  if (memory == NULL) {
    return false;
  }
  host.ivalue = (int64_t)(uintptr_t)(memory + address.address_index *
                                                  array->type->next->size);
  return StoreConstexprScalarBytes(type, &host, dest);
}

static bool StoreConstexprSlotBytes(ConstexprPCodeMarshal* marshal,
                                    TypeRecord* type, ConstexprValue* value,
                                    unsigned char* dest) {
  if (value != NULL && value->is_address && !value->is_object) {
    return StoreConstexprAddressBytes(marshal, type, value, dest);
  }
  return StoreConstexprScalarBytes(type, value, dest);
}

// A bit-field lives in bits [bit_offset, bit_offset + bit_size) of the
// little-endian word of its type's size at its byte offset.
static bool PCodeBitFieldWord(StructMember* member, size_t* word_size,
                              uint64_t* mask) {
  TypeRecord* type = member->symbol->type;
  if (type == NULL || type->size <= 0 || type->size > 8 ||
      member->bit_size <= 0 || member->bit_offset < 0 ||
      member->bit_offset + member->bit_size > type->size * 8) {
    return false;
  }
  *word_size = (size_t)type->size;
  *mask = member->bit_size >= 64 ? ~UINT64_C(0)
                                 : (UINT64_C(1) << member->bit_size) - 1;
  return true;
}

static bool LoadConstexprBitFieldBytes(StructMember* member,
                                       unsigned char* object_src,
                                       ConstexprValue* value) {
  size_t word_size = 0;
  uint64_t mask = 0;
  if (!PCodeBitFieldWord(member, &word_size, &mask)) {
    return false;
  }
  uint64_t word = 0;
  memcpy(&word, object_src + member->byte_offset, word_size);
  uint64_t bits = (word >> member->bit_offset) & mask;
  TypeRecord* type = member->symbol->type;
  if (!TypeIsUnsigned(type) && !TypeIsBool(type) && member->bit_size < 64 &&
      ((bits >> (member->bit_size - 1)) & 1) != 0) {
    bits |= ~mask;
  }
  *value = (ConstexprValue){.ivalue = (int64_t)bits,
                            .fvalue = (double)(int64_t)bits};
  return true;
}

static bool StoreConstexprBitFieldBytes(StructMember* member,
                                        ConstexprValue* value,
                                        unsigned char* object_dest) {
  size_t word_size = 0;
  uint64_t mask = 0;
  if (!PCodeBitFieldWord(member, &word_size, &mask) ||
      (value != NULL && (value->is_object || value->is_address))) {
    return false;
  }
  uint64_t bits = value != NULL ? (uint64_t)value->ivalue & mask : 0;
  uint64_t word = 0;
  memcpy(&word, object_dest + member->byte_offset, word_size);
  word = (word & ~(mask << member->bit_offset)) |
         (bits << member->bit_offset);
  memcpy(object_dest + member->byte_offset, &word, word_size);
  return true;
}

static bool StoreConstexprObjectBytes(ConstexprPCodeMarshal* marshal,
                                      TypeRecord* type,
                                      ConstexprObject* object,
                                      unsigned char* dest) {
  if (type == NULL || object == NULL || dest == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    size_t elem_size = type->next != NULL ? type->next->size : 0;
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* slot = object->slots.value.p[i];
      unsigned char* elem = dest + i * elem_size;
      // A static object that is not a usable constant has an address but no
      // value p-code may read; copying it would expose zeroes as its value.
      if (slot != NULL && slot->external) {
        return false;
      }
      if (slot != NULL && slot->is_object) {
        if (!StoreConstexprObjectBytes(marshal, type->next, slot->object, elem)) {
          return false;
        }
      } else if (!StoreConstexprSlotBytes(marshal, type->next, slot, elem)) {
        return false;
      }
    }
    return true;
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    Struct* str = type->info.struct_info;
    if (str->virtual_bases.length != 0) {
      return false;
    }
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      if (base == NULL || base->is_virtual) {
        return false;
      }
      if (!ConstexprClassHasData(base->type)) {
        continue;
      }
      ConstexprValue* slot = PCodeConstexprObjectSlot(
          object, ConstexprBaseStorageIndex(str, i));
      if (slot == NULL) {
        return false;
      }
      // The AST evaluator creates a base subobject only once it is written.
      if (slot->is_object &&
          !StoreConstexprObjectBytes(marshal, base->type, slot->object,
                                     dest + base->byte_offset)) {
        return false;
      }
    }
    for (size_t i = 0; i < str->members.length; i++) {
      StructMember* member = str->members.value.p[i];
      if (member == NULL || member->symbol == NULL || member->is_static ||
          member->is_member_function ||
          StorageIs(member->symbol->storage, STO(typedef))) {
        continue;
      }
      if (str->is_union &&
          (object->active_union_member == NULL ||
           object->active_union_member != member)) {
        continue;
      }
      ConstexprValue* slot = PCodeConstexprObjectSlot(
          object, PCodeConstexprMemberSlotIndex(str, member));
      if (slot != NULL && slot->external) {
        return false;
      }
      unsigned char* member_dest = dest + member->byte_offset;
      if (member->is_bit_field) {
        if (member->bit_size != 0 &&
            !StoreConstexprBitFieldBytes(member, slot, dest)) {
          return false;
        }
      } else if (slot != NULL && slot->is_object) {
        if (!StoreConstexprObjectBytes(marshal, member->symbol->type, slot->object,
                                       member_dest)) {
          return false;
        }
      } else if (!StoreConstexprSlotBytes(marshal, member->symbol->type, slot,
                                           member_dest)) {
        return false;
      }
      if (str->is_union) {
        break;
      }
    }
    return true;
  }
  return false;
}

static ConstexprPCodeStaticData* FindConstexprPCodeStaticData(
    const char* name) {
  if (!pcode_static_data_initialized || name == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < pcode_static_data.length; i++) {
    ConstexprPCodeStaticData* entry = pcode_static_data.value.p[i];
    if (entry != NULL && entry->name.value != NULL &&
        strcmp(entry->name.value, name) == 0) {
      return entry;
    }
  }
  return NULL;
}

static bool RegisterConstexprPCodeLiteral(const char* name) {
  if (name == NULL) {
    return false;
  }
  const char* id_text = NULL;
  if (strncmp(name, ".str.", 5) == 0) {
    id_text = name + 5;
  } else if (strncmp(name, ".lit.", 5) == 0) {
    id_text = name + 5;
  } else {
    return false;
  }
  char* end = NULL;
  long id = strtol(id_text, &end, 10);
  if (end == id_text || *end != '\0' || id < 0) {
    return false;
  }
  Literal* literal = CompilerFindLiteral((int)id);
  if (literal == NULL) {
    return false;
  }
  size_t size = 0;
  size_t copy = 0;
  const void* bytes = NULL;
  if (literal->type == kLiteralBuffer) {
    BufferLiteral* buffer = (BufferLiteral*)literal;
    size = buffer->value.length;
    copy = buffer->value.length;
    bytes = buffer->value.value;
  } else {
    StringLiteral* string = (StringLiteral*)literal;
    size = string->value.length + (size_t)string->element_size;
    copy = string->value.length;
    bytes = string->value.value;
  }
  unsigned char* memory = calloc(1, size == 0 ? 1 : size);
  if (memory == NULL) {
    return false;
  }
  if (bytes != NULL && copy != 0) {
    memcpy(memory, bytes, copy);
  }
  if (!pcode_static_data_initialized) {
    VectorInit(&pcode_static_data);
    pcode_static_data_initialized = true;
  }
  ConstexprPCodeStaticData* entry = calloc(1, sizeof(*entry));
  if (entry == NULL) {
    free(memory);
    return false;
  }
  StringInit(&entry->name, name);
  entry->memory = memory;
  entry->size = size == 0 ? 1 : size;
  if (literal->type != kLiteralBuffer) {
    entry->literal_element_size = ((StringLiteral*)literal)->element_size;
  }
  VectorAppend(&pcode_static_data, entry);
  return true;
}

static bool RegisterConstexprPCodeStaticRegion(PCodeVM* vm,
                                               ConstexprPCodeStaticData* entry) {
  return entry->external
             ? PCodeVMRegisterStatefulMemoryRegion(vm, entry->memory,
                                                   entry->size, false,
                                                   kValueStateIndeterminate)
             : PCodeVMRegisterMemoryRegion(vm, entry->memory, entry->size,
                                           false);
}

static bool PCodeSymbolIsExternalStatic(Symbol* symbol) {
  return ConstexprSymbolIsExternalStatic(symbol) &&
         !TypeIsConst(symbol->type);
}

static bool RegisterConstexprPCodeExternalData(Symbol* symbol) {
  char namebuf[1024];
  const char* name = TargetSymbolName(symbol, namebuf, sizeof(namebuf));
  ConstexprPCodeStaticData* existing = FindConstexprPCodeStaticData(name);
  if (existing != NULL) {
    return existing->external;
  }
  size_t size = ConstexprPCodeHostBufferSize(symbol->type->size);
  unsigned char* memory = calloc(1, size);
  ConstexprPCodeStaticData* entry = calloc(1, sizeof(*entry));
  if (memory == NULL || entry == NULL) {
    free(memory);
    free(entry);
    return false;
  }
  if (!pcode_static_data_initialized) {
    VectorInit(&pcode_static_data);
    pcode_static_data_initialized = true;
  }
  StringInit(&entry->name, name);
  entry->memory = memory;
  entry->size = size;
  entry->symbol = symbol;
  entry->external = true;
  VectorAppend(&pcode_static_data, entry);
  return true;
}

static bool RegisterConstexprPCodeStaticData(Symbol* symbol) {
  if (PCodeSymbolIsExternalStatic(symbol)) {
    return RegisterConstexprPCodeExternalData(symbol);
  }
  if (symbol == NULL || symbol->type == NULL || !symbol->flags.value_set ||
      (!TypeIsIntegral(symbol->type) && !TypeIsFloatingPoint(symbol->type) &&
       !TypeIsPointer(symbol->type) && !TypeIsStructOrUnion(symbol->type) &&
       !TypeIsFixedArray(symbol->type))) {
    return false;
  }
  char namebuf[1024];
  const char* name = TargetSymbolName(symbol, namebuf, sizeof(namebuf));
  if (FindConstexprPCodeStaticData(name) != NULL) {
    return true;
  }
  size_t size = ConstexprPCodeHostBufferSize(symbol->type->size);
  unsigned char* memory = calloc(1, size);
  if (memory == NULL) {
    return false;
  }
  bool ok = false;
  if (TypeIsStructOrUnion(symbol->type) || TypeIsFixedArray(symbol->type)) {
    // `value.other` shares storage with `value.ivalue`.  A mis-cached scalar
    // is not an object; copying it would fault on the pointer.
    if (symbol->value.other == NULL ||
        ((unsigned long)symbol->value.other & (sizeof(void*) - 1)) != 0) {
      free(memory);
      return false;
    }
    ok = StoreConstexprObjectBytes(NULL, symbol->type,
                                   (ConstexprObject*)symbol->value.other,
                                   memory);
  } else {
    ConstexprValue value = {
        .is_floating = TypeIsFloatingPoint(symbol->type),
        .ivalue = symbol->value.ivalue,
        .fvalue = symbol->value.fvalue,
    };
    ok = StoreConstexprScalarBytes(symbol->type, &value, memory);
  }
  if (!ok) {
    free(memory);
    return false;
  }
  if (!pcode_static_data_initialized) {
    VectorInit(&pcode_static_data);
    pcode_static_data_initialized = true;
  }
  ConstexprPCodeStaticData* entry = calloc(1, sizeof(*entry));
  if (entry == NULL) {
    free(memory);
    return false;
  }
  StringInit(&entry->name, name);
  entry->memory = memory;
  entry->size = size;
  entry->symbol = symbol;
  VectorAppend(&pcode_static_data, entry);
  return true;
}

static bool ConstexprPCodeAggregateHasStoredMembers(TypeRecord* type) {
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function ||
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    return true;
  }
  return false;
}

static bool LoadConstexprScalarBytes(TypeRecord* type, unsigned char* src,
                                     ConstexprValue* value) {
  if (type == NULL || src == NULL || value == NULL) {
    return false;
  }
  *value = (ConstexprValue){0};
  if (TypeIsFloatingPoint(type)) {
    if (TypeUsesFloat32Representation(type)) {
      float fvalue;
      memcpy(&fvalue, src, sizeof(fvalue));
      value->is_floating = true;
      value->fvalue = fvalue;
      value->ivalue = (int64_t)fvalue;
      return true;
    }
    if (TypeUsesLongDoubleRepresentation(type)) {
      FPBits bits;
      memcpy(&bits, src, sizeof(bits));
      value->is_floating = true;
      value->fvalue = FPBitsToF64(bits, compiler->long_double_format);
      value->ivalue = (int64_t)value->fvalue;
      return true;
    }
    double dvalue;
    memcpy(&dvalue, src, sizeof(dvalue));
    value->is_floating = true;
    value->fvalue = dvalue;
    value->ivalue = (int64_t)dvalue;
    return true;
  }
  if (!TypeIsIntegral(type) && !TypeIsPointer(type) &&
      !TypeIsReference(type)) {
    return false;
  }
  int64_t ivalue = 0;
  size_t size = type->size == 0 ? sizeof(int64_t) : type->size;
  bool zero_extend = TypeIsIntegral(type) && TypeIsUnsigned(type);
  if (size == 1) {
    int8_t v;
    memcpy(&v, src, sizeof(v));
    ivalue = zero_extend ? (int64_t)(uint8_t)v : v;
  } else if (size == 2) {
    int16_t v;
    memcpy(&v, src, sizeof(v));
    ivalue = zero_extend ? (int64_t)(uint16_t)v : v;
  } else if (size == 4) {
    int32_t v;
    memcpy(&v, src, sizeof(v));
    ivalue = zero_extend ? (int64_t)(uint32_t)v : v;
  } else {
    memcpy(&ivalue, src, sizeof(ivalue));
  }
  value->ivalue = ivalue;
  value->fvalue = (double)ivalue;
  return true;
}

static bool LoadConstexprObjectBytes(TypeRecord* type, unsigned char* src,
                                     ConstexprPCodeRuntime* runtime,
                                     ConstexprObject** result);

static bool LoadConstexprValueBytes(TypeRecord* type, unsigned char* src,
                                    ConstexprPCodeRuntime* runtime,
                                    ConstexprValue* value) {
  if (TypeIsFixedArray(type) || TypeIsStructOrUnion(type)) {
    ConstexprObject* object = NULL;
    if (!LoadConstexprObjectBytes(type, src, runtime, &object)) {
      return false;
    }
    *value = (ConstexprValue){
        .is_object = true,
        .object = object,
    };
    return true;
  }
  return LoadConstexprScalarBytes(type, src, value);
}

static bool LoadConstexprObjectBytes(TypeRecord* type, unsigned char* src,
                                     ConstexprPCodeRuntime* runtime,
                                     ConstexprObject** result) {
  if (type == NULL || src == NULL || result == NULL) {
    return false;
  }
  ConstexprObject* object = NewPCodeConstexprObject(type);
  if (object == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type)) {
    size_t elem_size = type->next != NULL ? type->next->size : 0;
    bool aggregate_started = false;
    // Only what is placed after the array's lifetime starts is alive in it.
    size_t first_element_event = 0;
    if (runtime != NULL) {
      for (size_t i = 0; i < runtime->lifetime_events.length; i++) {
        ConstexprPCodeLifetimeEvent* event =
            runtime->lifetime_events.value.p[i];
        if (event != NULL &&
            event->kind == kConstexprPCodeLifetimeStartAggregate &&
            event->address == (uint64_t)(uintptr_t)src &&
            (event->type_token == 0 ||
             event->type_token == TypeRecordSemanticIdentityHash(type))) {
          aggregate_started = true;
          first_element_event = i + 1;
        }
      }
    }
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* slot = PCodeConstexprObjectSlot(object, i);
      if (slot == NULL ||
          !LoadConstexprValueBytes(type->next, src + i * elem_size, runtime,
                                   slot)) {
        DeletePCodeConstexprObject(object);
        return false;
      }
      if (aggregate_started) {
        slot->lifetime_ended = true;
        uint64_t element_address =
            (uint64_t)(uintptr_t)(src + i * elem_size);
        for (size_t j = first_element_event;
             j < runtime->lifetime_events.length; j++) {
          ConstexprPCodeLifetimeEvent* event =
              runtime->lifetime_events.value.p[j];
          if (event != NULL && event->address == element_address) {
            if (event->kind ==
                kConstexprPCodeLifetimePlacementConstruction) {
              slot->lifetime_ended = false;
            } else if (event->kind == kConstexprPCodeLifetimeEnd) {
              slot->lifetime_ended = true;
            }
          }
        }
      }
    }
    *result = object;
    return true;
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    Struct* str = type->info.struct_info;
    uint64_t started_union_member_token = 0;
    size_t started_union_member_index_plus_one = 0;
    bool started_union_member_ended = false;
    if (str->is_union && runtime != NULL) {
      for (size_t i = 0; i < runtime->lifetime_events.length; i++) {
        ConstexprPCodeLifetimeEvent* event =
            runtime->lifetime_events.value.p[i];
        if (event != NULL &&
            (event->kind == kConstexprPCodeLifetimeStartAggregate ||
             event->kind == kConstexprPCodeLifetimePlacementConstruction) &&
            event->address == (uint64_t)(uintptr_t)src) {
          started_union_member_token = event->type_token;
          started_union_member_index_plus_one =
              event->union_member_index_plus_one;
          started_union_member_ended = false;
        } else if (event != NULL &&
                   event->kind == kConstexprPCodeLifetimeEnd &&
                   event->address == (uint64_t)(uintptr_t)src) {
          started_union_member_ended = true;
        }
      }
    }
    if (str->is_union && started_union_member_ended) {
      *result = object;
      return true;
    }
    if (str->virtual_bases.length != 0) {
      DeletePCodeConstexprObject(object);
      return false;
    }
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      ConstexprValue* slot =
          base != NULL && !base->is_virtual
              ? PCodeConstexprObjectSlot(object,
                                         ConstexprBaseStorageIndex(str, i))
              : NULL;
      if (slot == NULL ||
          !LoadConstexprValueBytes(base->type, src + base->byte_offset,
                                   runtime, slot)) {
        DeletePCodeConstexprObject(object);
        return false;
      }
    }
    for (size_t i = 0; i < str->members.length; i++) {
      StructMember* member = str->members.value.p[i];
      if (member == NULL || member->symbol == NULL || member->is_static ||
          member->is_member_function ||
          StorageIs(member->symbol->storage, STO(typedef))) {
        continue;
      }
      if (str->is_union) {
        if (started_union_member_index_plus_one != 0) {
          if (member->index + 1 != started_union_member_index_plus_one) {
            continue;
          }
        } else if (started_union_member_token != 0 &&
                   TypeRecordSemanticIdentityHash(member->symbol->type) !=
                       started_union_member_token) {
          continue;
        }
      }
      ConstexprValue* slot = PCodeConstexprObjectSlot(
          object, PCodeConstexprMemberSlotIndex(str, member));
      if (member->is_bit_field) {
        if (member->bit_size == 0) {
          continue;
        }
        if (slot == NULL || !LoadConstexprBitFieldBytes(member, src, slot)) {
          DeletePCodeConstexprObject(object);
          return false;
        }
      } else if (slot == NULL ||
                 !LoadConstexprValueBytes(member->symbol->type,
                                          src + member->byte_offset, runtime,
                                          slot)) {
        DeletePCodeConstexprObject(object);
        return false;
      }
      if (str->is_union) {
        object->active_union_member = member;
        break;
      }
    }
    *result = object;
    return true;
  }
  DeletePCodeConstexprObject(object);
  return false;
}

// Marks the scalar slots of |object|, loaded from memory whose byte states
// are |states|, whose bytes were never written.
static void ApplyConstexprPCodeMemoryStates(TypeRecord* type,
                                            ConstexprObject* object,
                                            const unsigned char* states,
                                            size_t depth);

static void ApplyConstexprPCodeSlotState(TypeRecord* type,
                                         ConstexprValue* slot,
                                         const unsigned char* states,
                                         size_t depth) {
  if (type == NULL || slot == NULL || TypeIsReference(type)) {
    return;
  }
  if (slot->is_object) {
    ApplyConstexprPCodeMemoryStates(type, slot->object, states, depth + 1);
    return;
  }
  if (TypeIsFixedArray(type) || TypeIsStructOrUnion(type)) {
    return;
  }
  for (size_t i = 0; i < (size_t)type->size; i++) {
    if (states[i] != kValueStateValid) {
      slot->state = (ValueState)states[i];
      return;
    }
  }
}

static void ApplyConstexprPCodeMemoryStates(TypeRecord* type,
                                            ConstexprObject* object,
                                            const unsigned char* states,
                                            size_t depth) {
  if (type == NULL || object == NULL || states == NULL || depth > 64) {
    return;
  }
  if (TypeIsFixedArray(type)) {
    size_t elem_size = type->next != NULL ? (size_t)type->next->size : 0;
    for (size_t i = 0; i < object->slots.length; i++) {
      ApplyConstexprPCodeSlotState(type->next,
                                   PCodeConstexprObjectSlot(object, i),
                                   states + i * elem_size, depth);
    }
    return;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL ||
      type->info.struct_info->is_union) {
    return;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !base->is_virtual && base->byte_offset >= 0) {
      ApplyConstexprPCodeSlotState(
          base->type,
          PCodeConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i)),
          states + base->byte_offset, depth);
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_bit_field ||
        member->byte_offset < 0 ||
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    ApplyConstexprPCodeSlotState(
        member->symbol->type,
        PCodeConstexprObjectSlot(object,
                                 PCodeConstexprMemberSlotIndex(str, member)),
        states + member->byte_offset, depth);
  }
}

// The inverse of ApplyConstexprPCodeMemoryStates: gives the bytes of
// |object|, stored at |memory|, the states of its scalar slots, so that
// p-code cannot read a value the AST evaluator holds as indeterminate.
static bool MarkConstexprPCodeObjectStates(PCodeVM* vm, TypeRecord* type,
                                           ConstexprObject* object,
                                           unsigned char* memory,
                                           size_t depth);

static bool MarkConstexprPCodeSlotState(PCodeVM* vm, TypeRecord* type,
                                        ConstexprValue* slot,
                                        unsigned char* memory, size_t depth) {
  if (type == NULL || slot == NULL || TypeIsReference(type)) {
    return true;
  }
  if (slot->is_object) {
    return MarkConstexprPCodeObjectStates(vm, type, slot->object, memory,
                                          depth + 1);
  }
  if (TypeIsFixedArray(type) || TypeIsStructOrUnion(type) ||
      slot->state == kValueStateValid || type->size <= 0) {
    return true;
  }
  return PCodeVMSetMemoryState(vm, (uint64_t)(uintptr_t)memory,
                               (size_t)type->size, slot->state);
}

static bool MarkConstexprPCodeObjectStates(PCodeVM* vm, TypeRecord* type,
                                           ConstexprObject* object,
                                           unsigned char* memory,
                                           size_t depth) {
  if (type == NULL || object == NULL || memory == NULL || depth > 64) {
    return true;
  }
  if (TypeIsFixedArray(type)) {
    size_t elem_size = type->next != NULL ? (size_t)type->next->size : 0;
    for (size_t i = 0; i < object->slots.length; i++) {
      if (!MarkConstexprPCodeSlotState(vm, type->next,
                                       PCodeConstexprObjectSlot(object, i),
                                       memory + i * elem_size, depth)) {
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
    if (base != NULL && !base->is_virtual && base->byte_offset >= 0 &&
        !MarkConstexprPCodeSlotState(
            vm, base->type,
            PCodeConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i)),
            memory + base->byte_offset, depth)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function || member->is_bit_field ||
        member->byte_offset < 0 ||
        StorageIs(member->symbol->storage, STO(typedef))) {
      continue;
    }
    if (!MarkConstexprPCodeSlotState(
            vm, member->symbol->type,
            PCodeConstexprObjectSlot(object,
                                     PCodeConstexprMemberSlotIndex(str, member)),
            memory + member->byte_offset, depth)) {
      return false;
    }
  }
  return true;
}

static const unsigned char* ConstexprPCodeRegionStates(PCodeVM* vm,
                                                       void* memory) {
  for (size_t i = vm->memory_region_count; i > 0; --i) {
    PCodeVMMemoryRegion* region = &vm->memory_regions[i - 1];
    if (region->start == (uint64_t)(uintptr_t)memory) {
      return region->states;
    }
  }
  return NULL;
}

static ConstexprObject* ConstexprObjectArgument(ASTNode* arg) {
  if (arg == NULL) {
    return NULL;
  }
  if (arg->op == AST_OP(expr_init)) {
    return ConstexprObjectArgument(((ExpressionInitializerASTNode*)arg)->expr);
  }
  if (arg->op == AST_OP(cast)) {
    return ConstexprObjectArgument(((CastASTNode*)arg)->expr);
  }
  if (arg->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)arg)->symbol;
    TypeRecord* symbol_type = symbol != NULL ? symbol->type : NULL;
    if (TypeIsReference(symbol_type)) {
      symbol_type = symbol_type->next;
    }
    if (symbol != NULL && symbol->flags.value_set &&
        (TypeIsStructOrUnion(symbol_type) || TypeIsFixedArray(symbol_type)) &&
        symbol->value.other != NULL) {
      return (ConstexprObject*)symbol->value.other;
    }
  }
  if (arg->op == AST_OP(subscript)) {
    BinaryASTNode* subscript = (BinaryASTNode*)arg;
    ConstexprObject* object = ConstexprObjectArgument(subscript->left);
    int64_t index = 0;
    ConstEvalContext ctx;
    ConstEvalContextInit(&ctx);
    bool ok = EvaluateIntegerExpressionInContext(&ctx, subscript->right, &index);
    ConstEvalContextDestruct(&ctx);
    if (ok && index >= 0) {
      ConstexprValue* slot =
          PCodeConstexprObjectSlot(object, (size_t)index);
      return slot != NULL && slot->is_object ? slot->object : NULL;
    }
  }
  if (arg->op == AST_OP(dot) || arg->op == AST_OP(arrow)) {
    BinaryASTNode* member_access = (BinaryASTNode*)arg;
    ConstexprObject* object = ConstexprObjectArgument(member_access->left);
    if (object != NULL && member_access->right != NULL &&
        member_access->right->op == AST_OP(structmember)) {
      StructMember* member =
          ((StructMemberASTNode*)member_access->right)->member;
      ConstexprObject* owner = ConstexprObjectForMember(object, member);
      if (owner != NULL) {
        ConstexprValue* slot = PCodeConstexprObjectSlot(
            owner, PCodeConstexprMemberSlotIndex(owner->type->info.struct_info,
                                                 member));
        return slot != NULL && slot->is_object ? slot->object : NULL;
      }
    }
  }
  if (arg->op == AST_OP(address)) {
    return ConstexprObjectArgument(((UnaryASTNode*)arg)->sub);
  }
  return NULL;
}

static bool StoreConstexprPCodeObjectPointer(ConstEvalContext* ctx,
                                             PCodeVM* vm,
                                             unsigned char** sp,
                                             TypeRecord* type, ASTNode* arg,
                                             Vector* allocations,
                                             Vector* address_regions,
                                             const char** reason) {
  TypeRecord* object_type = type != NULL ? type->next : NULL;
  ConstexprObject* object = NULL;
  if (ctx != NULL && TypeIsReference(type) && object_type != NULL &&
      TypeIsStructOrUnion(object_type) && arg != NULL) {
    if (!ConstexprMaterializeClassArgument(ctx, arg, object_type, &object)) {
      *reason = "could not materialize constexpr reference argument";
      return false;
    }
  } else {
    object = ConstexprObjectArgument(arg);
    // Materialize a class prvalue as its own type.  Using the formal pointee
    // would copy only the base and drop the derived members a later cast
    // reads back.
    if (object == NULL && ctx != NULL && arg != NULL && arg->type != NULL &&
        TypeIsStructOrUnion(arg->type)) {
      (void)ConstexprMaterializeClassArgument(ctx, arg, arg->type, &object);
    }
    if (object == NULL && ctx != NULL) {
      (void)ConstexprEvaluateObjectAddress(ctx, arg, &object);
    }
    // `this` for a base member of a prvalue is `&temporary + offset`, a cast
    // of that pointer.  The temporary is the complete object; the pointer
    // adjustment only selects the base inside it.
    if (ctx != NULL && arg != NULL) {
      ASTNode* source = arg;
      while (source != NULL &&
             (source->op == AST_OP(cast) || source->op == AST_OP(address) ||
              source->op == AST_OP(expr_init))) {
        source = source->op == AST_OP(cast)
                     ? ((CastASTNode*)source)->expr
                 : source->op == AST_OP(address)
                     ? ((UnaryASTNode*)source)->sub
                     : ((ExpressionInitializerASTNode*)source)->expr;
      }
      if (source != NULL &&
          (source->op == AST_OP(plus) || source->op == AST_OP(minus))) {
        source = ((BinaryASTNode*)source)->left;
        while (source != NULL &&
               (source->op == AST_OP(address) || source->op == AST_OP(cast))) {
          source = source->op == AST_OP(address)
                       ? ((UnaryASTNode*)source)->sub
                       : ((CastASTNode*)source)->expr;
        }
      }
      if (source != NULL && source->type != NULL &&
          TypeIsStructOrUnion(source->type) &&
          (object == NULL || object->type == NULL ||
           source->type->size > object->type->size)) {
        ConstexprObject* complete = NULL;
        if (ConstexprMaterializeClassArgument(ctx, source, source->type,
                                              &complete) &&
            complete != NULL) {
          object = complete;
        }
      }
    }
  }
  if (object_type == NULL) {
    return false;
  }
  // A member call on a derived prvalue passes `this` as a pointer to the base
  // subobject.  Keep the complete object in the buffer and point `this` at the
  // base, so a cast back to the derived class still sees the other members.
  if (object != NULL && object->complete_object != NULL &&
      object->complete_object != object) {
    object = object->complete_object;
  }
  TypeRecord* store_type = object_type;
  size_t pointer_offset = 0;
  bool binds_temporary = false;
  if (object != NULL && object->type != NULL &&
      TypeIsStructOrUnion(object->type) && TypeIsStructOrUnion(object_type) &&
      !TypeEqualIgnoringTopLevelQualifierMask(object->type, object_type,
                                             kQualConst | kQualVolatile)) {
    int base_offset = 0;
    if (TypeBaseOffset(object->type, object_type, /*public_only=*/false,
                       &base_offset) &&
        base_offset >= 0 && object->type->size >= base_offset) {
      store_type = object->type;
      pointer_offset = (size_t)base_offset;
    }
  }
  size_t memory_size = ConstexprPCodeHostBufferSize(store_type->size);
  unsigned char* memory = calloc(1, memory_size);
  if (memory == NULL) {
    *reason = "could not allocate constexpr object argument";
    return false;
  }
  ConstexprPCodeMarshal marshal = {
      .vm = vm, .allocations = allocations, .address_regions = address_regions};
  if (object != NULL) {
    if (!StoreConstexprObjectBytes(&marshal, store_type, object, memory)) {
      free(memory);
      return false;
    }
  } else if (!TypeIsReference(type)) {
    // An empty class temporary has no symbolic slots to materialize, but its
    // implicit object parameter still needs a valid address for a member call.
    if (!TypeIsPointer(type) || !TypeIsStructOrUnion(object_type) ||
        ConstexprPCodeAggregateHasStoredMembers(object_type) || arg == NULL ||
        !TypeIsStructOrUnion(arg->type)) {
      free(memory);
      return false;
    }
  } else if (TypeIsReference(type)) {
    // Binding a reference to a scalar prvalue materializes the temporary as a
    // compound literal, `(const int){37000000}`.
    if (arg != NULL && arg->op == AST_OP(compound_literal) &&
        !TypeIsFixedArray(object_type) && !TypeIsStructOrUnion(object_type)) {
      ASTNode* value = ConstexprInitializerExpression(
          ((CompoundLiteralASTNode*)arg)->initializer);
      if (value != NULL) {
        arg = value;
        binds_temporary = true;
      }
    }
    if (TypeIsFloatingPoint(object_type)) {
      double value;
      if (!EvaluateFloatingPointExpressionInContext(ctx, arg, &value)) {
        free(memory);
        return false;
      }
      ConstexprValue constexpr_value = {
          .is_floating = true,
          .fvalue = value,
          .ivalue = (int64_t)value,
      };
      if (!StoreConstexprScalarBytes(object_type, &constexpr_value, memory)) {
        free(memory);
        return false;
      }
    } else if (TypeIsIntegral(object_type) || TypeIsPointer(object_type) ||
               TypeIsFunction(object_type)) {
      int64_t value;
      if (!EvaluateIntegerExpressionInContext(ctx, arg, &value)) {
        free(memory);
        return false;
      }
      ConstexprValue constexpr_value = {.ivalue = value};
      if (!StoreConstexprScalarBytes(object_type, &constexpr_value, memory)) {
        free(memory);
        return false;
      }
    } else if (!TypeIsStructOrUnion(object_type) ||
               ConstexprPCodeAggregateHasStoredMembers(object_type)) {
      free(memory);
      return false;
    }
  } else {
    free(memory);
    return false;
  }
  if (!PCodeVMRegisterMemoryRegion(vm, memory, memory_size, true)) {
    free(memory);
    *reason = "could not register constexpr object argument";
    return false;
  }
  VectorAppend(allocations, memory);
  if (object != NULL &&
      !MarkConstexprPCodeObjectStates(vm, store_type, object, memory, 0)) {
    *reason = "could not mark constexpr object argument";
    return false;
  }
  if (address_regions != NULL) {
    ConstexprPCodeAddressRegion* region = malloc(sizeof(*region));
    if (region == NULL) {
      *reason = "could not track constexpr object argument";
      return false;
    }
    *region = (ConstexprPCodeAddressRegion){
        .memory = memory,
        .size = store_type->size,
        .type = store_type,
        .object = object,
    };
    ASTNode* address_of = arg;
    while (address_of != NULL && (address_of->op == AST_OP(cast) ||
                                  address_of->op == AST_OP(expr_init))) {
      address_of = address_of->op == AST_OP(cast)
                       ? ((CastASTNode*)address_of)->expr
                       : ((ExpressionInitializerASTNode*)address_of)->expr;
    }
    // Evaluated a second time, so only an `&object` without side effects.
    ConstexprValue address = {0};
    if (ctx != NULL && TypeIsPointer(type) && address_of != NULL &&
        address_of->op == AST_OP(address) &&
        ConstexprEvaluateAddressValue(ctx, arg, &address) &&
        !ConstexprStaticAddressTarget(&address, &region->static_symbol,
                                      &region->static_offset)) {
      region->static_symbol = NULL;
    }
    // A reference bound to a static object (`Make(k)` for `const int&`)
    // designates that object: `&a` in the callee is `&k`, not this copy.
    if (ctx != NULL && TypeIsReference(type) && arg != NULL &&
        !binds_temporary && arg->op != AST_OP(compound_literal) &&
        region->static_symbol == NULL) {
      ConstexprValue bound = {0};
      if (!ConstexprEvaluateReferenceBinding(ctx, arg, type, &bound) ||
          ConstexprAddressIsFunction(&bound) ||
          !ConstexprStaticAddressTarget(&bound, &region->static_symbol,
                                        &region->static_offset)) {
        region->static_symbol = NULL;
        region->static_offset = 0;
      }
    }
    VectorAppend(address_regions, region);
  }
  *sp -= sizeof(uint64_t);
  uint64_t address = (uint64_t)(uintptr_t)(memory + pointer_offset);
  memcpy(*sp, &address, sizeof(address));
  return true;
}

static SourceLocation PCodeBuiltinSourceLocation(ASTNode* node) {
  ASTNode* current = node;
  while (current != NULL && (current->flags & kASTDefaultArgument) != 0 &&
         current->parent != NULL) {
    current = current->parent;
  }
  return current != NULL ? current->location : SOURCE_LOCATION_MISSING;
}

static bool PCodeSourceBuiltinStringValue(ASTNode* arg, String* value) {
  if (arg == NULL) {
    return false;
  }
  if (arg->op == AST_OP(builtin_source_file)) {
    const char* filename = NULL;
    int lineno = 0;
    int start = 0;
    int end = 0;
    DecodeSourceLocation(PCodeBuiltinSourceLocation(arg), &filename, &lineno,
                         &start, &end);
    (void)lineno;
    (void)start;
    (void)end;
    StringInit(value, filename != NULL ? filename : "<unknown>");
    return true;
  }
  if (arg->op == AST_OP(builtin_source_function)) {
    const char* function_name = "";
    if (compiler->current_function != NULL &&
        compiler->current_function->info.function.symbol != NULL) {
      function_name =
          compiler->current_function->info.function.symbol->name.value;
    }
    StringInit(value, function_name);
    return true;
  }
  if (arg->op == AST_OP(builtin_source_pretty_function)) {
    StringInit(value, NULL);
    TypeRecordFunctionPrettyName(compiler->current_function, value);
    if (value->value == NULL) {
      StringSet(value, "");
    }
    return true;
  }
  return false;
}

static bool StoreConstexprPCodeSourceStringArgument(PCodeVM* vm,
                                                   unsigned char** sp,
                                                   ASTNode* arg,
                                                   Vector* allocations,
                                                   const char** reason) {
  String value;
  ASTNode* expression = arg;
  while (expression != NULL &&
         (expression->op == AST_OP(expr_init) ||
          expression->op == AST_OP(cast))) {
    expression =
        expression->op == AST_OP(expr_init)
            ? ((ExpressionInitializerASTNode*)expression)->expr
            : ((CastASTNode*)expression)->expr;
  }
  size_t element_size = 1;
  if (expression != NULL && (expression->op == AST_OP(string) ||
                             expression->op == AST_OP(string_wide))) {
    String* literal = ((ConstantASTNode*)expression)->value.string;
    if (literal == NULL) {
      return false;
    }
    if (expression->type != NULL && TypeIsFixedArray(expression->type) &&
        expression->type->next != NULL && expression->type->next->size > 0) {
      element_size = (size_t)expression->type->next->size;
    }
    StringInitFromSegment(&value, literal->value, literal->length);
  } else if (!PCodeSourceBuiltinStringValue(arg, &value)) {
    return false;
  }
  size_t size = value.length + element_size;
  char* memory = calloc(1, size);
  if (memory == NULL) {
    StringDestruct(&value);
    *reason = "could not allocate constexpr source string argument";
    return false;
  }
  memcpy(memory, value.value, value.length);
  StringDestruct(&value);
  if (!PCodeVMRegisterMemoryRegion(vm, memory, size, false)) {
    free(memory);
    *reason = "could not register constexpr source string argument";
    return false;
  }
  // The constructed object may store this pointer.  Keep the bytes alive for
  // the rest of compilation and in the static-data table so materialization
  // can recover a guest string literal instead of the host address.
  (void)allocations;
  if (!pcode_static_data_initialized) {
    VectorInit(&pcode_static_data);
    pcode_static_data_initialized = true;
  }
  ConstexprPCodeStaticData* entry = calloc(1, sizeof(*entry));
  if (entry == NULL) {
    *reason = "could not register constexpr source string argument";
    return false;
  }
  StringInit(&entry->name, NULL);
  entry->memory = (unsigned char*)memory;
  entry->size = size;
  entry->literal_element_size = (int)element_size;
  VectorAppend(&pcode_static_data, entry);
  *sp -= sizeof(uint64_t);
  uint64_t address = (uint64_t)(uintptr_t)memory;
  memcpy(*sp, &address, sizeof(address));
  return true;
}

static bool StoreConstexprPCodeArgument(ConstEvalContext* ctx,
                                        PCodeVM* vm,
                                        unsigned char** sp,
                                        TypeRecord* type, ASTNode* arg,
                                        Vector* allocations,
                                        Vector* address_regions,
                                        const char** reason) {
  size_t size = ConstexprPCodeArgumentSize(type);
  if (size == 0) {
    *reason = "bad constexpr pcode argument type";
    return false;
  }
  if ((TypeIsPointerOrArray(type) || TypeIsReference(type)) &&
      StoreConstexprPCodeObjectPointer(ctx, vm, sp, type, arg, allocations,
                                       address_regions, reason)) {
    return true;
  }
  if (TypeIsPointer(type) &&
      StoreConstexprPCodeSourceStringArgument(vm, sp, arg, allocations,
                                             reason)) {
    return true;
  }
  *sp -= size;
  ConstexprPCodeMarshal marshal = {
      .vm = vm, .allocations = allocations, .address_regions = address_regions};
  if (TypeIsMemberPointer(type)) {
    return StoreConstexprMemberPointerArgument(vm, type, arg, *sp, reason);
  }
  if (TypeIsStructOrUnion(type)) {
    ConstexprObject* object = ConstexprObjectArgument(arg);
    bool delete_object = false;
    if (object == NULL && ctx != NULL && arg != NULL) {
      // The evaluation context owns successfully materialized arguments.
      (void)ConstexprMaterializeClassArgument(ctx, arg, type, &object);
    }
    if (object == NULL && arg != NULL && arg->op == AST_OP(call) &&
        ConstexprPCodeEvaluateCallObjectResult(ctx, arg, &object)) {
      delete_object = true;
    }
    if (object == NULL && !ConstexprPCodeAggregateHasStoredMembers(type)) {
      memset(*sp, 0, size);
      return true;
    }
    if (object == NULL || !StoreConstexprObjectBytes(&marshal, type, object, *sp) ||
        !MarkConstexprPCodeObjectStates(vm, type, object, *sp, 0)) {
      if (delete_object) {
        DeletePCodeConstexprObject(object);
      }
      *reason = "could not marshal aggregate constexpr argument";
      return false;
    }
    if (delete_object) {
      DeletePCodeConstexprObject(object);
    }
    return true;
  }
  if (TypeUsesLongDoubleRepresentation(type)) {
    double value;
    if (!EvaluateFloatingPointExpressionInContext(ctx, arg, &value)) {
      *reason = "could not evaluate long double constexpr argument";
      return false;
    }
    FPBits bits = FPBitsFromF64(value, compiler->long_double_format);
    memcpy(*sp, &bits, sizeof(bits));
    return true;
  }
  if (TypeIsFloatingPoint(type)) {
    double value;
    if (!EvaluateFloatingPointExpressionInContext(ctx, arg, &value)) {
      *reason = "could not evaluate floating constexpr argument";
      return false;
    }
    if (TypeUsesFloat32Representation(type)) {
      float fvalue = (float)value;
      memcpy(*sp, &fvalue, sizeof(fvalue));
    } else {
      memcpy(*sp, &value, sizeof(value));
    }
    return true;
  }
  if (TypeIsIntegral(type) || TypeIsPointer(type) || TypeIsFunction(type)) {
    int64_t value;
    if (!EvaluateIntegerExpressionInContext(ctx, arg, &value)) {
      ConstexprValue address = {0};
      if (TypeIsPointer(type) && ctx != NULL && arg != NULL &&
          ConstexprEvaluateValue(ctx, arg, type, &address) &&
          address.is_address &&
          StoreConstexprAddressBytes(&marshal, type, &address, *sp)) {
        return true;
      }
      *reason = "could not evaluate integer constexpr argument";
      return false;
    }
    if (size == 4) {
      int32_t narrowed = (int32_t)value;
      memcpy(*sp, &narrowed, sizeof(narrowed));
    } else {
      memcpy(*sp, &value, sizeof(value));
    }
    return true;
  }
  ConstexprValue evaluated = {0};
  if (ctx != NULL && arg != NULL &&
      ConstexprEvaluateValue(ctx, arg, type, &evaluated)) {
    if (evaluated.is_object) {
      if (evaluated.object != NULL &&
          StoreConstexprObjectBytes(&marshal, type, evaluated.object, *sp) &&
          MarkConstexprPCodeObjectStates(vm, type, evaluated.object, *sp, 0)) {
        return true;
      }
    } else if (StoreConstexprScalarBytes(type, &evaluated, *sp)) {
      return true;
    }
  }
  *reason = "could not marshal constexpr argument";
  return false;
}

static bool PrepareConstexprPCodeCallStack(ConstEvalContext* ctx,
                                           PCodeVM* vm, TypeRecord* func,
                                           ASTNode* call_node,
                                           uint32_t* halt_instruction,
                                           Vector* allocations,
                                           Vector* address_regions,
                                           unsigned char* struct_return,
                                           const char** reason) {
  if (call_node == NULL || call_node->op != AST_OP(call)) {
    *reason = "constexpr pcode invocation needs a call expression";
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)call_node;
  bool has_receiver =
      call->left != NULL &&
      (call->left->op == AST_OP(dot) || call->left->op == AST_OP(arrow));
  size_t explicit_count = call->children != NULL ? call->children->length : 0;
  size_t actual_count = explicit_count + (has_receiver ? 1 : 0);
  size_t named_count = func->info.function.prototype.length;
  if (func->info.function.varargs) {
    if (actual_count < named_count) {
      *reason = "constexpr pcode argument count mismatch";
      return false;
    }
  } else if (actual_count != named_count) {
    *reason = "constexpr pcode argument count mismatch";
    return false;
  }

  unsigned char* sp = (unsigned char*)vm->stack + vm->stack_size;
  for (size_t i = explicit_count; i > 0; i--) {
    size_t formal_index = i - 1 + (has_receiver ? 1 : 0);
    ASTNode* arg = call->children->value.p[i - 1];
    TypeRecord* arg_type = NULL;
    if (formal_index < named_count) {
      Symbol* formal = func->info.function.prototype.value.p[formal_index];
      if (formal == NULL) {
        *reason = "constexpr pcode argument count mismatch";
        return false;
      }
      arg_type = formal->type;
    } else if (arg != NULL) {
      arg_type = arg->type;
    }
    if (!StoreConstexprPCodeArgument(ctx, vm, &sp, arg_type, arg,
                                     allocations, address_regions, reason)) {
      return false;
    }
  }
  if (has_receiver) {
    Symbol* formal = func->info.function.prototype.value.p[0];
    ASTNode* receiver = ((BinaryASTNode*)call->left)->left;
    if (formal == NULL ||
        !StoreConstexprPCodeArgument(ctx, vm, &sp, formal->type, receiver,
                                     allocations, address_regions, reason)) {
      return false;
    }
  }
  if (struct_return != NULL) {
    sp -= sizeof(uint64_t);
    uint64_t address = (uint64_t)(uintptr_t)struct_return;
    memcpy(sp, &address, sizeof(address));
  }

  *halt_instruction = (uint32_t)(PCODE_OP(esc) << 24 | 4);
  sp -= sizeof(uint64_t);
  uint64_t return_address = (uint64_t)(uintptr_t)halt_instruction;
  memcpy(sp, &return_address, sizeof(return_address));
  vm->iregs[PCODE_SP_REG] = (int64_t)(uintptr_t)sp;
  return true;
}

static void StoreConstexprPCodePointer(unsigned char** sp, void* pointer) {
  *sp -= sizeof(uint64_t);
  uint64_t address = (uint64_t)(uintptr_t)pointer;
  memcpy(*sp, &address, sizeof(address));
}

static bool PrepareConstexprPCodeConstructorStack(ConstEvalContext* ctx,
                                                  PCodeVM* vm,
                                                  TypeRecord* func,
                                                  ASTNode* call_node,
                                                  uint32_t* halt_instruction,
                                                  Vector* allocations,
                                                  Vector* address_regions,
                                                  unsigned char* object_memory,
                                                  const char** reason) {
  if (call_node == NULL || call_node->op != AST_OP(call) ||
      object_memory == NULL) {
    *reason = "constexpr pcode constructor invocation needs a call expression";
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)call_node;
  size_t child_count = call->children != NULL ? call->children->length : 0;
  size_t named_count = func->info.function.prototype.length;
  size_t argument_offset = 0;
  if (child_count == named_count) {
    // Some analyzed constructor calls retain the implicit receiver as their
    // first child. The pcode entry stack supplies its own destination object.
    argument_offset = 1;
  } else if (func->info.function.varargs && named_count > 0 &&
             child_count > named_count) {
    Symbol* this_param = func->info.function.prototype.value.p[0];
    ASTNode* first = call->children->value.p[0];
    TypeRecord* this_type = this_param != NULL ? this_param->type : NULL;
    TypeRecord* first_type = first != NULL ? first->type : NULL;
    if (TypeIsReference(first_type)) {
      first_type = first_type->next;
    }
    if (TypeIsPointer(this_type) && this_type->next != NULL &&
        first_type != NULL &&
        ((TypeIsPointer(first_type) && first_type->next != NULL &&
          TypeEqualIgnoringTopLevelQualifierMask(
              this_type->next, first_type->next, kQualConst | kQualVolatile)) ||
         TypeEqualIgnoringTopLevelQualifierMask(
             this_type->next, first_type, kQualConst | kQualVolatile))) {
      argument_offset = 1;
    }
  }
  size_t explicit_count = child_count - argument_offset;
  size_t expected_explicit = named_count > 0 ? named_count - 1 : 0;
  if (func->info.function.varargs) {
    if (explicit_count < expected_explicit) {
      *reason = "constexpr pcode constructor argument count mismatch";
      return false;
    }
  } else if (explicit_count != expected_explicit) {
    *reason = "constexpr pcode constructor argument count mismatch";
    return false;
  }

  unsigned char* sp = (unsigned char*)vm->stack + vm->stack_size;
  for (size_t i = explicit_count; i > 0; i--) {
    ASTNode* arg = call->children->value.p[argument_offset + i - 1];
    TypeRecord* arg_type = NULL;
    if (i < named_count) {
      Symbol* formal = func->info.function.prototype.value.p[i];
      if (formal == NULL) {
        *reason = "constexpr pcode constructor argument count mismatch";
        return false;
      }
      arg_type = formal->type;
    } else if (arg != NULL) {
      arg_type = arg->type;
    }
    if (!StoreConstexprPCodeArgument(ctx, vm, &sp, arg_type, arg,
                                     allocations, address_regions, reason)) {
      return false;
    }
  }
  StoreConstexprPCodePointer(&sp, object_memory);

  *halt_instruction = (uint32_t)(PCODE_OP(esc) << 24 | 4);
  sp -= sizeof(uint64_t);
  uint64_t return_address = (uint64_t)(uintptr_t)halt_instruction;
  memcpy(sp, &return_address, sizeof(return_address));
  vm->iregs[PCODE_SP_REG] = (int64_t)(uintptr_t)sp;
  return true;
}

static bool EnableConstexprPCodeCheckedMemory(PCodeVM* vm,
                                              ConstexprPCodeImage* image,
                                              ConstexprPCodeRuntime* runtime,
                                              uint32_t* halt_instruction,
                                              const char** reason) {
  if (!PCodeVMEnableCheckedMemory(vm) ||
      !PCodeVMRegisterMemoryRegion(vm, image->text, image->text_size,
                                   false) ||
      !PCodeVMRegisterMemoryRegion(vm, image->rodata, image->rodata_size,
                                   false) ||
      !PCodeVMRegisterMemoryRegion(vm, image->exception_table,
                                   image->exception_table_size, false) ||
      !PCodeVMRegisterMemoryRegion(vm, runtime, sizeof(*runtime), true) ||
      !PCodeVMRegisterMemoryRegion(vm, halt_instruction,
                                   sizeof(*halt_instruction), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_malloc_stub,
          sizeof(constexpr_pcode_malloc_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_placement_new_stub,
          sizeof(constexpr_pcode_placement_new_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_start_lifetime_stub,
          sizeof(constexpr_pcode_start_lifetime_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_free_stub, sizeof(constexpr_pcode_free_stub),
          false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_realloc_stub,
          sizeof(constexpr_pcode_realloc_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_throw_stub,
          sizeof(constexpr_pcode_throw_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_throw_i8_stub,
          sizeof(constexpr_pcode_throw_i8_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_throw_f4_stub,
          sizeof(constexpr_pcode_throw_f4_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_throw_f8_stub,
          sizeof(constexpr_pcode_throw_f8_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_current_exception_integer_stub,
          sizeof(constexpr_pcode_current_exception_integer_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_current_exception_f4_stub,
          sizeof(constexpr_pcode_current_exception_f4_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_current_exception_f8_stub,
          sizeof(constexpr_pcode_current_exception_f8_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_current_exception_pointer_stub,
          sizeof(constexpr_pcode_current_exception_pointer_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_current_exception_address_stub,
          sizeof(constexpr_pcode_current_exception_address_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_resume_stub,
          sizeof(constexpr_pcode_resume_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_constexpr_throw_stub,
          sizeof(constexpr_pcode_constexpr_throw_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_end_catch_stub,
          sizeof(constexpr_pcode_end_catch_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_end_catch_complete_stub,
          sizeof(constexpr_pcode_end_catch_complete_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_exception_ptr_current_stub,
          sizeof(constexpr_pcode_exception_ptr_current_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_exception_ptr_retain_stub,
          sizeof(constexpr_pcode_exception_ptr_retain_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_exception_ptr_release_stub,
          sizeof(constexpr_pcode_exception_ptr_release_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_exception_ptr_rethrow_stub,
          sizeof(constexpr_pcode_exception_ptr_rethrow_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_uncaught_exceptions_stub,
          sizeof(constexpr_pcode_uncaught_exceptions_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_memcpy_stub,
          sizeof(constexpr_pcode_memcpy_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_add_stub,
          sizeof(constexpr_pcode_ld_add_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_sub_stub,
          sizeof(constexpr_pcode_ld_sub_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_mul_stub,
          sizeof(constexpr_pcode_ld_mul_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_div_stub,
          sizeof(constexpr_pcode_ld_div_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_neg_stub,
          sizeof(constexpr_pcode_ld_neg_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_cmp_stub,
          sizeof(constexpr_pcode_ld_cmp_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_from_f32_stub,
          sizeof(constexpr_pcode_ld_from_f32_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_from_f64_stub,
          sizeof(constexpr_pcode_ld_from_f64_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_from_i64_stub,
          sizeof(constexpr_pcode_ld_from_i64_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_to_f32_stub,
          sizeof(constexpr_pcode_ld_to_f32_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_to_f64_stub,
          sizeof(constexpr_pcode_ld_to_f64_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_to_i64_stub,
          sizeof(constexpr_pcode_ld_to_i64_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_from_u64_stub,
          sizeof(constexpr_pcode_ld_from_u64_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_ld_to_u64_stub,
          sizeof(constexpr_pcode_ld_to_u64_stub), false) ||
      !PCodeVMRegisterMemoryRegion(
          vm, (void*)constexpr_pcode_invalid_operation_stub,
          sizeof(constexpr_pcode_invalid_operation_stub), false)) {
    *reason = "could not enable checked constexpr pcode memory";
    return false;
  }
  if (pcode_static_data_initialized) {
    for (size_t i = 0; i < pcode_static_data.length; i++) {
      ConstexprPCodeStaticData* entry = pcode_static_data.value.p[i];
      if (entry != NULL && !RegisterConstexprPCodeStaticRegion(vm, entry)) {
        *reason = "could not register constexpr pcode static data";
        return false;
      }
    }
  }
  if (pcode_image_cache_initialized) {
    for (size_t i = 0; i < pcode_image_cache.length; i++) {
      ConstexprPCodeImageCacheEntry* entry = pcode_image_cache.value.p[i];
      if (entry != NULL) {
        if (entry->text == image->text) {
          continue;
        }
        if (!PCodeVMRegisterMemoryRegion(vm, entry->text, entry->text_size,
                                         false) ||
            !PCodeVMRegisterMemoryRegion(vm, entry->rodata,
                                         entry->rodata_size, false) ||
            !PCodeVMRegisterMemoryRegion(vm, entry->exception_table,
                                         entry->exception_table_size, false)) {
          *reason = "could not register cached constexpr pcode image";
          return false;
        }
      }
    }
  }
  return true;
}

// The buffer a p-code result object was built in.  A pointer to its start is
// a `this` stored by the constructor; the AST form of that is the object's own
// address.  A pointer elsewhere into it has no AST form, so the result is
// left to the AST evaluator.
typedef struct {
  uint64_t start;
  size_t size;
  ConstexprObject* root;
  bool interior_address;
} ConstexprPCodeResultRegion;

static void PCodeMapPointeeAddress(PCodeVM* vm, TypeRecord* type,
                                   ConstexprValue* slot, Vector* regions,
                                   bool narrow,
                                   ConstexprPCodeResultRegion* result) {
  if (slot == NULL || (!TypeIsPointer(type) && !TypeIsReference(type)) ||
      slot->is_object || slot->is_address || slot->ivalue == 0) {
    return;
  }
  uint64_t address = (uint64_t)slot->ivalue;
  if (narrow) {
    uint64_t normalized = 0;
    if (!ConstexprPCodeNormalizeAddress(vm, address & UINT64_C(0xffffffff), 0,
                                        false, &normalized)) {
      return;
    }
    // Keep the full host address: static data is recognized by it after
    // this run's memory map is gone.
    address = normalized;
    slot->ivalue = (int64_t)address;
    slot->fvalue = (double)slot->ivalue;
  }
  if (result != NULL && address >= result->start &&
      address <= result->start + result->size) {
    // A pointer to a first member also holds the start address.
    if (address == result->start && type->next != NULL &&
        TypeEqualIgnoringTopLevelQualifierMask(type->next, result->root->type,
                                               kQualConst | kQualVolatile)) {
      *slot = (ConstexprValue){
          .is_address = true,
          .address_object = result->root,
      };
    } else {
      ConstexprValue interior = {0};
      if (ConstexprAddressInsideObject(result->root,
                                       (size_t)(address - result->start),
                                       type->next, &interior)) {
        *slot = interior;
      } else {
        result->interior_address = true;
      }
    }
    return;
  }
  for (size_t i = 0; regions != NULL && i < regions->length; i++) {
    ConstexprPCodeAddressRegion* region = regions->value.p[i];
    if (region == NULL) {
      continue;
    }
    if (!region->pointee) {
      // This run's copy of an object passed by address, such as
      // `&table.header` stored by a constructor: it designates that object.
      uint64_t start = (uint64_t)(uintptr_t)region->memory;
      if (address < start || address > start + region->size) {
        continue;
      }
      size_t offset = (size_t)(address - start);
      ConstexprValue interior = {0};
      if (region->static_symbol != NULL
              ? ConstexprStaticAddressAt(region->static_symbol,
                                         region->static_offset + offset,
                                         type->next, &interior)
              : region->object != NULL &&
                    ConstexprAddressInsideObject(region->object, offset,
                                                 type->next, &interior)) {
        *slot = interior;
      }
      return;
    }
    uint64_t start = (uint64_t)(uintptr_t)region->memory;
    size_t elem_size = region->type->next->size;
    // One past the end is a valid pointer value too.
    if (elem_size == 0 || address < start || address > start + region->size ||
        (address - start) % elem_size != 0) {
      continue;
    }
    *slot = (ConstexprValue){
        .is_address = true,
        .address_object = region->object,
        .address_index = (size_t)((address - start) / elem_size),
    };
    return;
  }
  for (size_t i = 0; pcode_static_data_initialized &&
                     i < pcode_static_data.length;
       i++) {
    ConstexprPCodeStaticData* entry = pcode_static_data.value.p[i];
    if (entry != NULL && entry->literal_element_size > 0) {
      uint64_t start = (uint64_t)(uintptr_t)entry->memory;
      size_t element_size = (size_t)entry->literal_element_size;
      if (address < start || address >= start + entry->size) {
        continue;
      }
      if (type->next == NULL || type->next->size != (int)element_size ||
          (address - start) % element_size != 0) {
        return;
      }
      if (entry->literal_object == NULL) {
        entry->literal_object = ConstexprDurableCharArrayObject(
            type->next, entry->memory, entry->size - element_size);
      }
      if (entry->literal_object != NULL) {
        *slot = (ConstexprValue){
            .is_address = true,
            .address_object = entry->literal_object,
            .address_index = (size_t)((address - start) / element_size),
        };
      }
      return;
    }
    if (entry == NULL || entry->symbol == NULL ||
        entry->symbol->type == NULL) {
      continue;
    }
    uint64_t start = (uint64_t)(uintptr_t)entry->memory;
    if (address < start ||
        address > start + (uint64_t)entry->symbol->type->size) {
      continue;
    }
    ConstexprValue mapped = {0};
    if (ConstexprStaticAddressAt(entry->symbol, (size_t)(address - start),
                                 type->next, &mapped)) {
      *slot = mapped;
    }
    return;
  }
}

// Rewrites the pointers a p-code result holds into this run's copies of
// AST-evaluated arrays as addresses of those arrays, and widens the others
// back to host addresses on targets with narrower pointers.
static void PCodeMapPointeeAddresses(PCodeVM* vm, TypeRecord* type,
                                     ConstexprObject* object, Vector* regions,
                                     bool narrow,
                                     ConstexprPCodeResultRegion* result) {
  if (object == NULL || type == NULL) {
    return;
  }
  if (TypeIsFixedArray(type)) {
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* slot = PCodeConstexprObjectSlot(object, i);
      if (slot != NULL && slot->is_object) {
        PCodeMapPointeeAddresses(vm, type->next, slot->object, regions,
                                 narrow, result);
      } else {
        PCodeMapPointeeAddress(vm, type->next, slot, regions, narrow, result);
      }
    }
    return;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str == NULL || str->virtual_bases.length != 0) {
    return;
  }
  if (str->is_union) {
    StructMember* member = object->active_union_member;
    if (member == NULL || !PCodeDataMember(member)) {
      return;
    }
    ConstexprValue* slot = PCodeConstexprObjectSlot(
        object, PCodeConstexprMemberSlotIndex(str, member));
    if (slot != NULL && slot->is_object) {
      PCodeMapPointeeAddresses(vm, member->symbol->type, slot->object,
                               regions, narrow, result);
    } else {
      PCodeMapPointeeAddress(vm, member->symbol->type, slot, regions, narrow,
                             result);
    }
    return;
  }
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    ConstexprValue* slot =
        base != NULL && !base->is_virtual
            ? PCodeConstexprObjectSlot(object, ConstexprBaseStorageIndex(str, i))
            : NULL;
    if (slot != NULL && slot->is_object) {
      PCodeMapPointeeAddresses(vm, base->type, slot->object, regions, narrow,
                               result);
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (!PCodeDataMember(member)) {
      continue;
    }
    ConstexprValue* slot = PCodeConstexprObjectSlot(
        object, PCodeConstexprMemberSlotIndex(str, member));
    if (slot != NULL && slot->is_object) {
      PCodeMapPointeeAddresses(vm, member->symbol->type, slot->object,
                               regions, narrow, result);
    } else {
      PCodeMapPointeeAddress(vm, member->symbol->type, slot, regions, narrow,
                             result);
    }
  }
}

static bool RunRealPCodeCall(ConstEvalContext* ctx, ASTNode* node,
                             TypeRecord* func, int64_t* int_result,
                             double* double_result,
                             ConstexprObject** object_result,
                             ConstexprValue* address_result,
                             ConstexprPCodeFailureKind* failure_kind,
                             const char** reason) {
  *failure_kind = kConstexprPCodeFailureUnsupported;
  bool returns_exception_ptr = ConstexprPCodeTypeIsExceptionPtr(func->next);
  if (returns_exception_ptr && ConstexprHasExceptionState(ctx)) {
    // The result may hold a handle of the calling evaluator's.
    *reason = "constexpr pcode cannot return the evaluator's exception_ptr";
    return false;
  }
  ConstexprPCodeImage image;
  ConstexprPCodeImageInit(&image);
  DiagnosticSuppressBegin();
  bool image_ok = CompileConstexprFunctionImage(func, &image, reason);
  DiagnosticSuppressEnd();
  if (!image_ok) {
    ConstexprPCodeImageDestruct(&image);
    return false;
  }

  PCodeVM vm;
  if (!PCodeVMInitWithStack(&vm, P_CODE_VM_DEFAULT_STACK_SIZE)) {
    ConstexprPCodeImageDestruct(&image);
    *reason = "could not allocate constexpr pcode stack";
    return false;
  }
  ConstexprPCodeRuntime runtime;
  ConstexprPCodeRuntimeInit(&runtime);
  runtime.image = &image;
  runtime.outer_exception_state = ConstexprHasExceptionState(ctx);
  PCodeVMSetEscapeHandler(&vm, ConstexprEscape, &runtime);
  uint32_t halt_instruction = 0;
  if (!EnableConstexprPCodeCheckedMemory(&vm, &image, &runtime,
                                         &halt_instruction,
                                         reason)) {
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  Vector allocations;
  VectorInit(&allocations);
  unsigned char* struct_return = NULL;
  bool hidden_return =
      func->next != NULL && TypeReturnedThroughHiddenPointer(func->next);
  if (object_result != NULL && !hidden_return) {
    *reason = "constexpr pcode object result requires aggregate return type";
    VectorDestruct(&allocations);
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  if (hidden_return) {
    struct_return =
        calloc(1, ConstexprPCodeHostBufferSize(func->next->size));
    if (struct_return == NULL) {
      *reason = "could not allocate constexpr pcode object result";
      VectorDestruct(&allocations);
      ConstexprPCodeRuntimeDestruct(&runtime);
      PCodeVMDestruct(&vm);
      ConstexprPCodeImageDestruct(&image);
      return false;
    }
    VectorAppend(&allocations, struct_return);
    if (!PCodeVMRegisterMemoryRegion(
            &vm, struct_return, ConstexprPCodeHostBufferSize(func->next->size),
            true)) {
      *reason = "could not register constexpr pcode object result";
      for (size_t i = 0; i < allocations.length; i++) {
        free(allocations.value.p[i]);
      }
      VectorDestruct(&allocations);
      ConstexprPCodeRuntimeDestruct(&runtime);
      PCodeVMDestruct(&vm);
      ConstexprPCodeImageDestruct(&image);
      return false;
    }
  }
  Vector address_regions;
  VectorInit(&address_regions);
  ConstexprEvalMode saved_eval_mode = compiler->constexpr_eval_mode;
  compiler->constexpr_eval_mode = kConstexprEvalAST;
  bool prepared = PrepareConstexprPCodeCallStack(
      ctx, &vm, func, node, &halt_instruction, &allocations, &address_regions,
      struct_return, reason);
  compiler->constexpr_eval_mode = saved_eval_mode;
  if (!prepared) {
    for (size_t i = 0; i < allocations.length; i++) {
      free(allocations.value.p[i]);
    }
    VectorDestruct(&allocations);
    VectorDestructWithContents(&address_regions, NULL, /*free_element=*/true);
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  PCodeVMSetEntry(&vm, image.entry);
  vm.max_steps = 100000;
  PCodeVMStatus status = PCodeVMRun(&vm);
  if (status == kPCodeVMStatusHalted) {
    if (int_result != NULL) {
      *int_result = vm.iregs[PCODE_INT_RETURN_REG];
      // A reference result is the referent's address; read the referent
      // while the memory it may live in is still mapped.
      TypeRecord* referent =
          TypeIsReference(func->next) ? func->next->next : NULL;
      if (referent != NULL &&
          (TypeIsIntegral(referent) || TypeIsPointer(referent))) {
        uint64_t address = 0;
        ConstexprValue value = {0};
        if (!ConstexprPCodeNormalizeAddress(&vm, (uint64_t)*int_result,
                                            referent->size, false,
                                            &address) ||
            !LoadConstexprScalarBytes(referent,
                                      (unsigned char*)(uintptr_t)address,
                                      &value)) {
          *failure_kind = kConstexprPCodeFailureInvalid;
          *reason = "constexpr pcode reference result is not readable";
          for (size_t i = 0; i < allocations.length; i++) {
            free(allocations.value.p[i]);
          }
          VectorDestruct(&allocations);
          VectorDestructWithContents(&address_regions, NULL,
                                     /*free_element=*/true);
          ConstexprPCodeRuntimeDestruct(&runtime);
          PCodeVMDestruct(&vm);
          ConstexprPCodeImageDestruct(&image);
          return false;
        }
        *int_result = value.ivalue;
      }
    }
    if (double_result != NULL) {
      if (TypeUsesLongDoubleRepresentation(func->next) &&
          struct_return != NULL) {
        FPBits bits;
        memcpy(&bits, struct_return, sizeof(bits));
        *double_result = FPBitsToF64(bits, compiler->long_double_format);
      } else {
        *double_result = TypeUsesFloat32Representation(func->next)
                             ? (double)vm.fregs[PCODE_FLOAT_RETURN_REG]
                             : vm.dregs[PCODE_DOUBLE_RETURN_REG];
      }
    }
    if (address_result != NULL) {
      uint64_t address = (uint64_t)vm.iregs[PCODE_INT_RETURN_REG];
      if (runtime.source_size_t_size < sizeof(uint64_t) && address != 0) {
        uint64_t normalized_address = 0;
        if (ConstexprPCodeNormalizeAddress(
                &vm, address, 0, false, &normalized_address)) {
          address = normalized_address;
        }
      }
      *address_result = (ConstexprValue){0};
      if (address == 0) {
        address_result->is_address = true;
      } else {
        bool found = false;
        for (size_t i = 0; i < address_regions.length; i++) {
          ConstexprPCodeAddressRegion* region = address_regions.value.p[i];
          if (region == NULL) {
            continue;
          }
          uint64_t start = (uint64_t)(uintptr_t)region->memory;
          uint64_t end = start + region->size;
          if (address >= start && address < end) {
            ConstexprValue* slot = PCodeConstexprSlotForOffset(
                region->type, region->object, (size_t)(address - start));
            if (slot == NULL) {
              *reason = "could not map constexpr pcode returned address";
              for (size_t j = 0; j < allocations.length; j++) {
                free(allocations.value.p[j]);
              }
              VectorDestruct(&allocations);
              VectorDestructWithContents(&address_regions, NULL,
                                         /*free_element=*/true);
              ConstexprPCodeRuntimeDestruct(&runtime);
              PCodeVMDestruct(&vm);
              ConstexprPCodeImageDestruct(&image);
              return false;
            }
            *address_result = (ConstexprValue){
                .is_address = true,
                .address_slot = slot,
            };
            found = true;
            break;
          }
        }
        if (!found) {
          *failure_kind = kConstexprPCodeFailureInvalid;
          *reason = "constexpr pcode returned escaping address";
          for (size_t j = 0; j < allocations.length; j++) {
            free(allocations.value.p[j]);
          }
          VectorDestruct(&allocations);
          VectorDestructWithContents(&address_regions, NULL,
                                     /*free_element=*/true);
          ConstexprPCodeRuntimeDestruct(&runtime);
          PCodeVMDestruct(&vm);
          ConstexprPCodeImageDestruct(&image);
          return false;
        }
      }
    }
    uint64_t returned_exception_handle = 0;
    if (object_result != NULL && returns_exception_ptr &&
        struct_return != NULL) {
      size_t pointer_size =
          compiler->target != NULL
              ? (size_t)compiler->target->pointer_size
              : sizeof(returned_exception_handle);
      if (pointer_size > sizeof(returned_exception_handle)) {
        pointer_size = sizeof(returned_exception_handle);
      }
      memcpy(&returned_exception_handle, struct_return, pointer_size);
    }
    if (returned_exception_handle != 0) {
      *failure_kind = kConstexprPCodeFailureInvalid;
      *reason = "constexpr pcode returned escaping exception_ptr";
      for (size_t i = 0; i < allocations.length; i++) {
        free(allocations.value.p[i]);
      }
      VectorDestruct(&allocations);
      VectorDestructWithContents(&address_regions, NULL,
                                 /*free_element=*/true);
      ConstexprPCodeRuntimeDestruct(&runtime);
      PCodeVMDestruct(&vm);
      ConstexprPCodeImageDestruct(&image);
      return false;
    }
    if (object_result != NULL && struct_return != NULL &&
        func->next->size != 0) {
      uint64_t return_address = (uint64_t)(uintptr_t)struct_return;
      bool return_has_lifetime_state = false;
      for (size_t i = 0; i < runtime.lifetime_events.length; i++) {
        ConstexprPCodeLifetimeEvent* event =
            runtime.lifetime_events.value.p[i];
        if (event != NULL &&
            event->kind == kConstexprPCodeLifetimeStartAggregate &&
            event->address == return_address) {
          return_has_lifetime_state = true;
          break;
        }
      }
      if (!return_has_lifetime_state) {
        for (size_t i = runtime.lifetime_events.length; i > 0; i--) {
          ConstexprPCodeLifetimeEvent* event =
              runtime.lifetime_events.value.p[i - 1];
          uint64_t source_address = 0;
          if (event == NULL ||
              event->kind != kConstexprPCodeLifetimeStartAggregate ||
              event->size != func->next->size ||
              !ConstexprPCodeNormalizeAddress(
                  &vm, event->address, event->size, false, &source_address) ||
              memcmp((void*)(uintptr_t)source_address, struct_return,
                     event->size) != 0) {
            continue;
          }
          if (!ConstexprPCodeCopyLifetimeEvents(
                  &runtime, source_address, return_address, event->size)) {
            *reason = "could not marshal constexpr pcode lifetime state";
            for (size_t j = 0; j < allocations.length; j++) {
              free(allocations.value.p[j]);
            }
            VectorDestruct(&allocations);
            VectorDestructWithContents(&address_regions, NULL,
                                       /*free_element=*/true);
            ConstexprPCodeRuntimeDestruct(&runtime);
            PCodeVMDestruct(&vm);
            ConstexprPCodeImageDestruct(&image);
            return false;
          }
          break;
        }
      }
    }
    ConstexprPCodeResultRegion result_region = {0};
    if (object_result != NULL &&
        LoadConstexprObjectBytes(func->next, struct_return, &runtime,
                                 object_result)) {
      result_region = (ConstexprPCodeResultRegion){
          .start = (uint64_t)(uintptr_t)struct_return,
          .size = func->next->size,
          .root = *object_result,
      };
      PCodeMapPointeeAddresses(&vm, func->next, *object_result,
                               &address_regions,
                               runtime.source_size_t_size < sizeof(uint64_t),
                               &result_region);
    } else if (object_result != NULL) {
      *reason = "could not decode constexpr pcode object result";
      for (size_t i = 0; i < allocations.length; i++) {
        free(allocations.value.p[i]);
      }
      VectorDestruct(&allocations);
      VectorDestructWithContents(&address_regions, NULL,
                                 /*free_element=*/true);
      ConstexprPCodeRuntimeDestruct(&runtime);
      PCodeVMDestruct(&vm);
      ConstexprPCodeImageDestruct(&image);
      return false;
    }
    if (result_region.interior_address) {
      DeletePCodeConstexprObject(*object_result);
      *object_result = NULL;
      *failure_kind = kConstexprPCodeFailureUnsupported;
      *reason = "constexpr pcode result holds an address inside itself";
      for (size_t i = 0; i < allocations.length; i++) {
        free(allocations.value.p[i]);
      }
      VectorDestruct(&allocations);
      VectorDestructWithContents(&address_regions, NULL,
                                 /*free_element=*/true);
      ConstexprPCodeRuntimeDestruct(&runtime);
      PCodeVMDestruct(&vm);
      ConstexprPCodeImageDestruct(&image);
      return false;
    }
    if (ConstexprPCodeRuntimeHasLiveHeap(&runtime)) {
      *failure_kind = kConstexprPCodeFailureInvalid;
      *reason = "constexpr pcode evaluation leaked allocation";
      for (size_t i = 0; i < allocations.length; i++) {
        free(allocations.value.p[i]);
      }
      VectorDestruct(&allocations);
      VectorDestructWithContents(&address_regions, NULL,
                                 /*free_element=*/true);
      ConstexprPCodeRuntimeDestruct(&runtime);
      PCodeVMDestruct(&vm);
      ConstexprPCodeImageDestruct(&image);
      return false;
    }
  } else if (runtime.diagnostic != NULL) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = runtime.diagnostic;
  } else if (status == kPCodeVMStatusInvalidRead && vm.read_after_lifetime) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = "read of object outside its lifetime in constant expression";
  } else if (ConstexprPCodeInvalidValueRead(&vm, status) != NULL) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = ConstexprPCodeInvalidValueRead(&vm, status);
  } else {
    *failure_kind = ConstexprPCodeVMFailureKind(
        status, runtime.heap_blocks.length != 0);
    *reason = PCodeVMStatusName(status);
  }
  for (size_t i = 0; i < allocations.length; i++) {
    free(allocations.value.p[i]);
  }
  VectorDestruct(&allocations);
  VectorDestructWithContents(&address_regions, NULL, /*free_element=*/true);
  ConstexprPCodeRuntimeDestruct(&runtime);
  PCodeVMDestruct(&vm);
  ConstexprPCodeImageDestruct(&image);
  return status == kPCodeVMStatusHalted;
}

static bool RunRealPCodeConstructor(ConstEvalContext* ctx, TypeRecord* object_type,
                                    ASTNode* node, TypeRecord* func,
                                    ConstexprObject** object_result,
                                    ConstexprPCodeFailureKind* failure_kind,
                                    const char** reason) {
  *failure_kind = kConstexprPCodeFailureUnsupported;
  ConstexprPCodeImage image;
  ConstexprPCodeImageInit(&image);
  DiagnosticSuppressBegin();
  bool image_ok = CompileConstexprFunctionImage(func, &image, reason);
  DiagnosticSuppressEnd();
  if (!image_ok) {
    ConstexprPCodeImageDestruct(&image);
    return false;
  }

  PCodeVM vm;
  if (!PCodeVMInitWithStack(&vm, P_CODE_VM_DEFAULT_STACK_SIZE)) {
    ConstexprPCodeImageDestruct(&image);
    *reason = "could not allocate constexpr pcode stack";
    return false;
  }
  ConstexprPCodeRuntime runtime;
  ConstexprPCodeRuntimeInit(&runtime);
  runtime.image = &image;
  runtime.outer_exception_state = ConstexprHasExceptionState(ctx);
  PCodeVMSetEscapeHandler(&vm, ConstexprEscape, &runtime);
  uint32_t halt_instruction = 0;
  if (!EnableConstexprPCodeCheckedMemory(&vm, &image, &runtime,
                                         &halt_instruction,
                                         reason)) {
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  Vector allocations;
  VectorInit(&allocations);
  unsigned char* object_memory =
      calloc(1, ConstexprPCodeHostBufferSize(object_type->size));
  if (object_memory == NULL) {
    *reason = "could not allocate constexpr pcode constructor object";
    VectorDestruct(&allocations);
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  VectorAppend(&allocations, object_memory);
  // A user-provided constructor leaves members it does not initialize
  // indeterminate; other constructors run on zero-initialized storage.
  bool track_states = func->info.function.is_user_provided;
  size_t object_buffer_size = ConstexprPCodeHostBufferSize(object_type->size);
  if (!(track_states
            ? PCodeVMRegisterStatefulMemoryRegion(&vm, object_memory,
                                                  object_buffer_size, true,
                                                  kValueStateIndeterminate)
            : PCodeVMRegisterMemoryRegion(&vm, object_memory,
                                          object_buffer_size, true))) {
    *reason = "could not register constexpr pcode constructor object";
    for (size_t i = 0; i < allocations.length; i++) {
      free(allocations.value.p[i]);
    }
    VectorDestruct(&allocations);
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }

  Vector address_regions;
  VectorInit(&address_regions);
  ConstexprEvalMode saved_eval_mode = compiler->constexpr_eval_mode;
  compiler->constexpr_eval_mode = kConstexprEvalAST;
  bool prepared = PrepareConstexprPCodeConstructorStack(
      ctx, &vm, func, node, &halt_instruction, &allocations, &address_regions,
      object_memory, reason);
  compiler->constexpr_eval_mode = saved_eval_mode;
  if (!prepared) {
    for (size_t i = 0; i < allocations.length; i++) {
      free(allocations.value.p[i]);
    }
    VectorDestruct(&allocations);
    VectorDestructWithContents(&address_regions, NULL, /*free_element=*/true);
    ConstexprPCodeRuntimeDestruct(&runtime);
    PCodeVMDestruct(&vm);
    ConstexprPCodeImageDestruct(&image);
    return false;
  }
  PCodeVMSetEntry(&vm, image.entry);
  vm.max_steps = 100000;
  PCodeVMStatus status = PCodeVMRun(&vm);
  bool ok = status == kPCodeVMStatusHalted &&
            LoadConstexprObjectBytes(object_type, object_memory, &runtime,
                                     object_result);
  if (ok && track_states) {
    ApplyConstexprPCodeMemoryStates(
        object_type, *object_result,
        ConstexprPCodeRegionStates(&vm, object_memory), 0);
  }
  ConstexprPCodeResultRegion result_region = {0};
  if (ok) {
    result_region = (ConstexprPCodeResultRegion){
        .start = (uint64_t)(uintptr_t)object_memory,
        .size = object_type->size,
        .root = *object_result,
    };
    PCodeMapPointeeAddresses(&vm, object_type, *object_result,
                             &address_regions,
                             runtime.source_size_t_size < sizeof(uint64_t),
                             &result_region);
  }
  if (status != kPCodeVMStatusHalted && runtime.diagnostic != NULL) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = runtime.diagnostic;
  } else if (status == kPCodeVMStatusInvalidRead && vm.read_after_lifetime) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = "read of object outside its lifetime in constant expression";
  } else if (ConstexprPCodeInvalidValueRead(&vm, status) != NULL) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = ConstexprPCodeInvalidValueRead(&vm, status);
  } else if (status != kPCodeVMStatusHalted) {
    *failure_kind = ConstexprPCodeVMFailureKind(
        status, runtime.heap_blocks.length != 0);
    *reason = PCodeVMStatusName(status);
  } else if (!ok) {
    *reason = "could not decode constexpr pcode constructor object";
  } else if (result_region.interior_address) {
    DeletePCodeConstexprObject(*object_result);
    *object_result = NULL;
    *reason = "constexpr pcode result holds an address inside itself";
    ok = false;
  } else if (ConstexprPCodeRuntimeHasLiveHeap(&runtime)) {
    *failure_kind = kConstexprPCodeFailureInvalid;
    *reason = "constexpr pcode evaluation leaked allocation";
    ok = false;
  }
  for (size_t i = 0; i < allocations.length; i++) {
    free(allocations.value.p[i]);
  }
  VectorDestruct(&allocations);
  VectorDestructWithContents(&address_regions, NULL, /*free_element=*/true);
  ConstexprPCodeRuntimeDestruct(&runtime);
  PCodeVMDestruct(&vm);
  ConstexprPCodeImageDestruct(&image);
  return ok;
}

static Symbol* PCodeConstexprFunctionDefinition(Symbol* symbol) {
  if (symbol == NULL || symbol->type == NULL || !TypeIsFunction(symbol->type)) {
    return NULL;
  }
  Symbol* resolved = ConstexprFunctionDefinition(symbol);
  if (resolved != NULL && resolved->type != NULL &&
      TypeIsFunction(resolved->type) &&
      resolved->type->info.function.body != NULL) {
    SymbolSetCXXMangledAsmName(resolved);
    if (!SymbolHasAsmName(symbol) && SymbolHasAsmName(resolved)) {
      SymbolSetAsmNameCString(symbol, SymbolAsmName(resolved));
    }
    return resolved;
  }
  if (symbol->value.func_defn != NULL &&
      symbol->value.func_defn->type != NULL &&
      TypeIsFunction(symbol->value.func_defn->type) &&
      symbol->value.func_defn->type->info.function.body != NULL) {
    SymbolSetCXXMangledAsmName(symbol->value.func_defn);
    if (!SymbolHasAsmName(symbol) &&
        SymbolHasAsmName(symbol->value.func_defn)) {
      SymbolSetAsmNameCString(symbol, SymbolAsmName(symbol->value.func_defn));
    }
    return symbol->value.func_defn;
  }
  if (symbol->type->info.function.body != NULL) {
    SymbolSetCXXMangledAsmName(symbol);
    return symbol;
  }
  return NULL;
}

static Symbol* PCodeConstexprCallSymbol(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(call)) {
    return NULL;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL) {
    return NULL;
  }
  if (call->left->op == AST_OP(identifier)) {
    return ((IdentifierASTNode*)call->left)->symbol;
  }
  if (call->left->op == AST_OP(dot) || call->left->op == AST_OP(arrow)) {
    BinaryASTNode* member_access = (BinaryASTNode*)call->left;
    if (member_access->right != NULL &&
        member_access->right->op == AST_OP(structmember)) {
      StructMember* member =
          ((StructMemberASTNode*)member_access->right)->member;
      if (member != NULL && member->is_member_function) {
        return member->symbol;
      }
    }
  }
  return NULL;
}

typedef struct {
  size_t cost;
  bool ast_safe;
} ConstexprPCodeStaticCost;

// AST-first evaluation is restricted to pure scalar functions. More involved
// functions go directly to pcode because the AST evaluator intentionally does
// not model every object-lifetime and compiler-intrinsic rule.
static bool MeasureConstexprPCodeStaticCost(ASTNode* node, void* data,
                                           int child_id, VisitorMode mode) {
  (void)child_id;
  if (node == NULL || mode != kVisitPreChildren) {
    return true;
  }
  ConstexprPCodeStaticCost* measurement = data;
  measurement->cost++;
  if ((node->type != NULL &&
       (TypeIsPointerOrArray(node->type) || TypeIsReference(node->type) ||
        TypeIsStructOrUnion(node->type))) ||
      node->op == AST_OP(contents) || node->op == AST_OP(address) ||
      node->op == AST_OP(arrow) || node->op == AST_OP(dot) ||
      node->op == AST_OP(subscript) || node->op == AST_OP(call) ||
      node->op == AST_OP(inline_call) || node->op == AST_OP(try) ||
      node->op == AST_OP(catch) || node->op == AST_OP(throw) ||
      node->op == AST_OP(consteval_block) ||
      node->op == AST_OP(vardecl) || node->op == AST_OP(assign) ||
      node->op == AST_OP(pluseq) || node->op == AST_OP(minuseq) ||
      node->op == AST_OP(multeq) || node->op == AST_OP(diveq) ||
      node->op == AST_OP(percenteq) || node->op == AST_OP(andeq) ||
      node->op == AST_OP(oreq) || node->op == AST_OP(exoreq) ||
      node->op == AST_OP(lshifteq) || node->op == AST_OP(rshifteq) ||
      node->op == AST_OP(rshifteql) || node->op == AST_OP(rshifteqa) ||
      node->op == AST_OP(preinc) || node->op == AST_OP(predec) ||
      node->op == AST_OP(postinc) || node->op == AST_OP(postdec) ||
      node->op == AST_OP(braced_init) ||
      node->op == AST_OP(designated_init) ||
      node->op == AST_OP(compound_literal) ||
      node->op == AST_OP(expansion_for) ||
      node->op == AST_OP(builtin_source_file) ||
      node->op == AST_OP(builtin_source_line) ||
      node->op == AST_OP(builtin_source_column) ||
      node->op == AST_OP(builtin_source_function) ||
      node->op == AST_OP(builtin_source_pretty_function) ||
      (node->op >= AST_OP(builtin_va_start) &&
       node->op <= AST_OP(builtin_is_constant_evaluated)) ||
      node->op == AST_OP(builtin_types_compatible_p)) {
    measurement->ast_safe = false;
  }
  switch (node->op) {
    case AST_OP(call):
      measurement->cost += 8;
      break;
    case AST_OP(while):
    case AST_OP(do):
    case AST_OP(for):
    case AST_OP(expansion_for):
      measurement->cost += 96;
      break;
    case AST_OP(if):
    case AST_OP(switch):
    case AST_OP(question):
      measurement->cost += 8;
      break;
    default:
      break;
  }
  return true;
}

static ConstexprPCodeAutoStats* ConstexprPCodeAutoStatsForCall(ASTNode* node,
                                                              bool create) {
  Symbol* function =
      PCodeConstexprFunctionDefinition(PCodeConstexprCallSymbol(node));
  if (function == NULL || function->type == NULL ||
      !TypeIsFunction(function->type)) {
    return NULL;
  }
  if (pcode_auto_stats_initialized) {
    for (size_t i = 0; i < pcode_auto_stats.length; i++) {
      ConstexprPCodeAutoStats* stats = pcode_auto_stats.value.p[i];
      if (stats != NULL && stats->function == function->type) {
        return stats;
      }
    }
  }
  if (!create) {
    return NULL;
  }
  if (!pcode_auto_stats_initialized) {
    VectorInit(&pcode_auto_stats);
    pcode_auto_stats_initialized = true;
  }
  ConstexprPCodeStaticCost measurement = {.ast_safe = true};
  ASTNodeVisit(function->type->info.function.body,
               MeasureConstexprPCodeStaticCost, 0, &measurement);
  if (function->type->info.function.cxx_member_owner != NULL ||
      function->type->info.function.is_constructor ||
      function->type->info.function.is_destructor) {
    measurement.ast_safe = false;
  }
  TypeRecord* return_type = function->type->next;
  if (return_type == NULL || TypeIsPointerOrArray(return_type) ||
      TypeIsReference(return_type) || TypeIsStructOrUnion(return_type)) {
    measurement.ast_safe = false;
  }
  for (size_t i = 0;
       measurement.ast_safe &&
       i < function->type->info.function.prototype.length;
       i++) {
    Symbol* parameter =
        function->type->info.function.prototype.value.p[i];
    TypeRecord* parameter_type = parameter != NULL ? parameter->type : NULL;
    if (parameter_type == NULL || TypeIsPointerOrArray(parameter_type) ||
        TypeIsReference(parameter_type) ||
        TypeIsStructOrUnion(parameter_type)) {
      measurement.ast_safe = false;
    }
  }
  ConstexprPCodeAutoStats* stats = calloc(1, sizeof(*stats));
  if (stats == NULL) {
    return NULL;
  }
  stats->function = function->type;
  stats->static_cost = measurement.ast_safe ? measurement.cost : SIZE_MAX;
  VectorAppend(&pcode_auto_stats, stats);
  return stats;
}

bool ConstexprPCodeAutoShouldAttempt(ASTNode* node) {
  ConstexprPCodeAutoStats* stats =
      ConstexprPCodeAutoStatsForCall(node, /*create=*/true);
  if (stats == NULL) {
    // Preserve existing behavior for expression thunks and calls that cannot
    // be associated with a completed constexpr function definition.
    return true;
  }
  if (ConstexprPCodeFindCachedObject(stats->function) != NULL) {
    return true;
  }
  return stats->static_cost >= CONSTEXPR_PCODE_AUTO_STATIC_COST ||
         stats->ast_evaluations >= CONSTEXPR_PCODE_AUTO_EVALUATIONS ||
         stats->ast_steps >= CONSTEXPR_PCODE_AUTO_AST_STEPS;
}

void ConstexprPCodeAutoRecordASTEvaluation(ASTNode* node, int steps) {
  ConstexprPCodeAutoStats* stats =
      ConstexprPCodeAutoStatsForCall(node, /*create=*/true);
  if (stats == NULL) {
    return;
  }
  stats->ast_evaluations++;
  if (steps > 0) {
    stats->ast_steps += (uint64_t)steps;
  }
}

static void ValidationReject(ValidationState* state, const char* reason) {
  if (state->ok) {
    state->ok = false;
    state->reason = reason;
  }
}

static bool PointerExpressionUsesFixedArray(ASTNode* node) {
  if (node == NULL) {
    return false;
  }
  if (TypeIsFixedArray(node->type)) {
    return true;
  }
  switch (node->op) {
    case AST_OP(address):
      return PointerExpressionUsesFixedArray(((UnaryASTNode*)node)->sub);
    case AST_OP(subscript):
    case AST_OP(plus):
    case AST_OP(minus):
      return PointerExpressionUsesFixedArray(((BinaryASTNode*)node)->left);
    default:
      return false;
  }
}

static bool ValidateASTNode(ASTNode* node, void* data, int child_id,
                            VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL) {
    return true;
  }
  ValidationState* state = data;
  if (!state->ok) {
    return true;
  }
  switch (node->op) {
    case AST_OP(goto):
      if (((GotoStatementASTNode*)node)->target_expr != NULL) {
        ValidationReject(state, "computed goto is not a constant expression");
      } else if (!CompilerCXXAtLeast(kLanguageStandardCXX23)) {
        ValidationReject(
            state, "goto requires C++23 constexpr evaluation rules");
      }
      return true;
    case AST_OP(label_address):
      ValidationReject(state, "address of label is not a constant expression");
      return true;
    case AST_OP(label):
      if (!CompilerCXXAtLeast(kLanguageStandardCXX23)) {
        ValidationReject(
            state, "labels require C++23 constexpr evaluation rules");
      }
      return true;
    case AST_OP(vardecl): {
      VariableDeclarationASTNode* declaration =
          (VariableDeclarationASTNode*)node;
      if (declaration->symbol != NULL &&
          StorageIs(declaration->symbol->storage, STO(static) | STO(thread)) &&
          !CompilerCXXAtLeast(kLanguageStandardCXX23)) {
        ValidationReject(
            state,
            "static and thread_local variables require AST constexpr evaluation");
      }
      return true;
    }
    case AST_OP(call): {
      if (PCodeConstexprCallSymbol(node) == NULL) {
        // Indirect calls are linked through expression thunks. If the selected
        // target cannot be resolved into the pcode image, checked execution
        // rejects the path rather than accepting a host address.
        return true;
      }
      if (IsConstexprPCodeRuntimeCallSymbol(PCodeConstexprCallSymbol(node))) {
        return true;
      }
      Symbol* callee =
          PCodeConstexprFunctionDefinition(PCodeConstexprCallSymbol(node));
      if (callee == NULL || callee->type == NULL) {
        // The unresolved call is linked to a trap stub. It therefore rejects
        // the expression only when execution actually reaches this path.
        return true;
      }
      return true;
    }
    case AST_OP(subscript): {
      return true;
    }
    case AST_OP(cast): {
      ASTNode* allocation = ((CastASTNode*)node)->expr;
      if ((node->flags & kASTCXXNewExpression) == 0 ||
          !CompilerCXXAtLeast(kLanguageStandardCXX26) ||
          allocation == NULL || allocation->op != AST_OP(call) ||
          ((VectorASTNode*)allocation)->children == NULL ||
          ((VectorASTNode*)allocation)->children->length < 2) {
        return true;
      }
      // Of the placement forms only the reserved operator new(size_t, void*)
      // may run in a constant expression.
      Symbol* function = PCodeConstexprCallSymbol(allocation);
      TypeRecord* type = function != NULL ? function->type : NULL;
      Symbol* placement =
          type != NULL && TypeIsFunction(type) &&
                  type->info.function.prototype.length == 2
              ? type->info.function.prototype.value.p[1]
              : NULL;
      if (placement == NULL || !TypeIsPointer(placement->type) ||
          placement->type->next == NULL ||
          !TypeIsVoid(placement->type->next)) {
        ValidationReject(state,
                         "selected placement allocation function is not "
                         "permitted in a constant expression");
      }
      return true;
    }
    case AST_OP(dot):
    case AST_OP(arrow): {
      BinaryASTNode* access = (BinaryASTNode*)node;
      TypeRecord* receiver = access->left != NULL ? access->left->type : NULL;
      if (node->op == AST_OP(arrow) && TypeIsPointer(receiver)) {
        receiver = receiver->next;
      }
      if (TypeIsStructOrUnion(receiver) &&
          receiver->info.struct_info != NULL &&
          receiver->info.struct_info->is_union) {
        // Active-member legality is checked by the semantic overlay before
        // byte-oriented pcode execution.
      }
      return true;
    }
    case AST_OP(plus):
    case AST_OP(minus): {
      BinaryASTNode* binary = (BinaryASTNode*)node;
      if (TypeIsPointer(node->type) && binary->left != NULL &&
          PointerExpressionUsesFixedArray(binary->left)) {
        // Formation bounds are checked by the semantic overlay; checked-memory
        // execution still validates any subsequent access.
      }
      return true;
    }
    default:
      return true;
  }
  return true;
}

static bool ValidateFunction(TypeRecord* func, const char** reason) {
  if (func == NULL || !TypeIsFunction(func)) {
    *reason = "callee is not a function";
    return false;
  }
  if (!func->info.function.is_constexpr) {
    *reason = "callee is not constexpr";
    return false;
  }
  if (func->info.function.body == NULL) {
    *reason = "callee has no body";
    return false;
  }
  ValidationState state = {.reason = "ok", .ok = true};
  ASTNodeVisit(func->info.function.body, ValidateASTNode, 0, &state);
  if (!state.ok) {
    *reason = state.reason;
    return false;
  }
  return true;
}

bool ConstexprPCodeValidateCall(ASTNode* node, const char** reason) {
  static const char* ok = "ok";
  if (reason == NULL) {
    reason = &ok;
  }
  *reason = ok;
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  if (callee == NULL) {
    *reason = "call is not a direct constexpr function definition";
    return false;
  }
  return ValidateFunction(callee->type, reason);
}

typedef struct {
  bool required;
  bool ast_only;
  bool has_throw;
  int function_depth;
  Vector visited_functions;  // Symbol*
} ConstexprASTOverlayScan;

static void ScanConstexprFunctionCapabilities(
    Symbol* function, ConstexprASTOverlayScan* scan);

static bool ConstexprASTOverlayVisited(ConstexprASTOverlayScan* scan,
                                       Symbol* function) {
  for (size_t i = 0; i < scan->visited_functions.length; ++i) {
    if (scan->visited_functions.value.p[i] == function) {
      return true;
    }
  }
  return false;
}

// `p()`, `(*p)()` or `s.fn()`: the callee is a function pointer or reference
// whose target is only known by evaluating it.  P-code evaluates an expression
// from a named entry function, so such a call at the top level is AST-only.
static bool PCodeIsIndirectCall(ASTNode* node) {
  ASTNode* callee = ((VectorASTNode*)node)->left;
  while (callee != NULL && callee->op == AST_OP(comma)) {
    callee = ((BinaryASTNode*)callee)->right;
  }
  if (callee == NULL || callee->type == NULL) {
    return false;
  }
  if (TypeIsPointer(callee->type)) {
    return callee->type->next != NULL && TypeIsFunction(callee->type->next);
  }
  if (!TypeIsFunction(callee->type)) {
    return false;
  }
  if (callee->op == AST_OP(contents)) {
    return true;
  }
  if (callee->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)callee)->symbol;
    return symbol != NULL && TypeIsReference(symbol->type);
  }
  if ((callee->op == AST_OP(dot) || callee->op == AST_OP(arrow)) &&
      ASTNodeGetShape(callee) == kASTShapeBinary) {
    ASTNode* right = ((BinaryASTNode*)callee)->right;
    StructMember* member =
        right != NULL && right->op == AST_OP(structmember)
            ? ((StructMemberASTNode*)right)->member
            : NULL;
    return member != NULL && !member->is_member_function &&
           member->symbol != NULL && TypeIsReference(member->symbol->type);
  }
  return false;
}

// P-code stores aggregate bytes but does not retain the active member of an
// anonymous union embedded in a class.  Such a class must remain in the AST
// evaluator when one of its member expressions participates in evaluation.
static bool PCodeStructHasAnonymousUnion(Struct* str) {
  if (str == NULL) {
    return false;
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    TypeRecord* member_type =
        member != NULL && member->symbol != NULL ? member->symbol->type : NULL;
    if (member != NULL && member->is_anon &&
        TypeIsStructOrUnion(member_type) &&
        member_type->info.struct_info != NULL &&
        member_type->info.struct_info->is_union) {
      return true;
    }
  }
  return false;
}

static bool PCodeTypeHasAnonymousUnion(TypeRecord* type) {
  return PCodeStructHasAnonymousUnion(
      TypeIsStructOrUnion(type) ? type->info.struct_info : NULL);
}

static bool DetectConstexprASTOverlay(ASTNode* node, void* data, int child_id,
                                      VisitorMode mode) {
  (void)child_id;
  ConstexprASTOverlayScan* scan = data;
  if (mode != kVisitPreChildren || node == NULL || scan->ast_only) {
    return true;
  }
  if (CompilerCXXAtLeast(kLanguageStandardCXX26) &&
      node->op == AST_OP(throw)) {
    scan->has_throw = true;
  }
  if ((node->flags & kASTRequiresASTConstexpr) != 0 ||
      (node->op == AST_OP(identifier) &&
       ((IdentifierASTNode*)node)->symbol != NULL &&
       ((IdentifierASTNode*)node)->symbol->requires_ast_constexpr) ||
      node->op == AST_OP(reflect) ||
      node->op == AST_OP(reflection_constant) ||
      node->op == AST_OP(token_sequence_literal) ||
      node->op == AST_OP(splice) ||
      node->op == AST_OP(splice_qualified) ||
      node->op == AST_OP(contract_assert) ||
      (node->type != NULL && TypeContainsReflection(node->type))) {
    scan->required = true;
    scan->ast_only = true;
  } else if (scan->function_depth <= 1 &&
             (node->op == AST_OP(dot) || node->op == AST_OP(arrow))) {
    BinaryASTNode* access = (BinaryASTNode*)node;
    TypeRecord* receiver = access->left != NULL ? access->left->type : NULL;
    if (node->op == AST_OP(arrow) && TypeIsPointer(receiver)) {
      receiver = receiver->next;
    }
    if (TypeIsStructOrUnion(receiver) &&
        receiver->info.struct_info != NULL &&
        receiver->info.struct_info->is_union) {
      scan->required = true;
      // For a non-aggregate union, a constructor can select an active member
      // with an ordinary member initializer.  The bytecode VM does not retain
      // that selection as a lifetime event, so loading the resulting object
      // would otherwise assume the union's first member.
      if (!receiver->info.struct_info->is_aggregate) {
        scan->ast_only = true;
      }
    } else if (PCodeTypeHasAnonymousUnion(receiver)) {
      scan->required = true;
      scan->ast_only = true;
    }
  } else if (scan->function_depth <= 1 &&
             (node->op == AST_OP(plus) || node->op == AST_OP(minus))) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    if (TypeIsPointer(node->type) && binary->left != NULL &&
        PointerExpressionUsesFixedArray(binary->left)) {
      scan->required = true;
    }
  } else if (node->op == AST_OP(call)) {
    Symbol* call_symbol = PCodeConstexprCallSymbol(node);
    if (call_symbol != NULL &&
        SymbolHasAttribute(call_symbol, "meta_intrinsic")) {
      scan->required = true;
      scan->ast_only = true;
      return true;
    }
    Symbol* callee = PCodeConstexprFunctionDefinition(
        call_symbol);
    if (callee == NULL && scan->function_depth == 0 &&
        PCodeIsIndirectCall(node)) {
      scan->required = true;
      scan->ast_only = true;
      return true;
    }
    ScanConstexprFunctionCapabilities(callee, scan);
  }
  return true;
}

static void ScanConstexprFunctionCapabilities(
    Symbol* function, ConstexprASTOverlayScan* scan) {
  if (function == NULL || function->type == NULL ||
      !TypeIsFunction(function->type) ||
      ConstexprASTOverlayVisited(scan, function)) {
    return;
  }
  VectorAppend(&scan->visited_functions, function);
  Struct* owner = function->type->info.function.cxx_member_owner;
  if (PCodeStructHasAnonymousUnion(owner)) {
    scan->required = true;
    scan->ast_only = true;
    return;
  }
  if (FunctionExtraOf(&function->type->info.function)
          ->contract_assertions.length != 0) {
    scan->required = true;
    scan->ast_only = true;
    return;
  }
  if (function->type->info.function.body != NULL) {
    scan->function_depth++;
    ASTNodeVisit(function->type->info.function.body,
                 DetectConstexprASTOverlay, 0, scan);
    scan->function_depth--;
  }
}

ConstexprPCodeCapability ConstexprPCodeCapabilityForExpression(ASTNode* node) {
  ConstexprASTOverlayScan scan = {0};
  VectorInit(&scan.visited_functions);
  ASTNodeVisit(node, DetectConstexprASTOverlay, 0, &scan);
  VectorDestruct(&scan.visited_functions);
  return scan.ast_only
             ? kConstexprPCodeASTOnly
             : scan.required ? kConstexprPCodeRequiresOverlay
                             : kConstexprPCodeEligible;
}

ConstexprPCodeCapability ConstexprPCodeCapabilityForFunction(
    Symbol* function) {
  ConstexprASTOverlayScan scan = {0};
  VectorInit(&scan.visited_functions);
  ScanConstexprFunctionCapabilities(function, &scan);
  VectorDestruct(&scan.visited_functions);
  return scan.ast_only
             ? kConstexprPCodeASTOnly
             : scan.required ? kConstexprPCodeRequiresOverlay
                             : kConstexprPCodeEligible;
}

bool ConstexprPCodeFunctionContainsThrow(Symbol* function) {
  ConstexprASTOverlayScan scan = {0};
  VectorInit(&scan.visited_functions);
  ScanConstexprFunctionCapabilities(function, &scan);
  VectorDestruct(&scan.visited_functions);
  return scan.has_throw;
}

bool ConstexprPCodeRequiresASTOverlay(ASTNode* node) {
  return ConstexprPCodeCapabilityForExpression(node) !=
         kConstexprPCodeEligible;
}

static bool ConstexprPCodeTypeIsExceptionPtr(TypeRecord* type) {
  return type != NULL && TypeIsStructOrUnion(type) &&
         type->info.struct_info != NULL &&
         type->info.struct_info->tag_name != NULL &&
         type->info.struct_info->tag_name->value != NULL &&
         strcmp(type->info.struct_info->tag_name->value, "exception_ptr") == 0;
}

static bool ConstexprHasExceptionState(ConstEvalContext* ctx) {
  return ctx != NULL &&
         (ctx->exception != NULL || ctx->exception_handles.length != 0 ||
          ctx->unwinding_exceptions != 0);
}

static void ConstexprPCodeRuntimeInit(ConstexprPCodeRuntime* runtime) {
  memset(runtime, 0, sizeof(*runtime));
  VectorInit(&runtime->heap_blocks);
  VectorInit(&runtime->exception_stack);
  VectorInit(&runtime->exception_handles);
  VectorInit(&runtime->lifetime_events);
  VectorInit(&runtime->object_facts);
  runtime->source_size_t_size =
      compiler->target != NULL ? (size_t)compiler->target->pointer_size
                               : sizeof(size_t);
}

static void ConstexprPCodeRuntimeDestruct(ConstexprPCodeRuntime* runtime) {
  for (size_t i = 0; i < runtime->heap_blocks.length; i++) {
    ConstexprPCodeHeapBlock* block = runtime->heap_blocks.value.p[i];
    if (block != NULL) {
      free(block);
    }
  }
  VectorDestruct(&runtime->heap_blocks);
  for (size_t i = 0; i < runtime->exception_stack.length; i++) {
    ConstexprPCodeSavedException* saved =
        runtime->exception_stack.value.p[i];
    if (saved != NULL) {
      free(saved->storage);
      free(saved);
    }
  }
  VectorDestruct(&runtime->exception_stack);
  for (size_t i = 0; i < runtime->exception_handles.length; i++) {
    ConstexprPCodeExceptionHandle* handle =
        runtime->exception_handles.value.p[i];
    if (handle != NULL) {
      free(handle->exception.storage);
      free(handle);
    }
  }
  VectorDestruct(&runtime->exception_handles);
  VectorDestructWithContents(&runtime->lifetime_events, NULL,
                             /*free_element=*/true);
  VectorDestructWithContents(&runtime->object_facts, NULL,
                             /*free_element=*/true);
  free(runtime->heap);
  free(runtime->exception_storage);
  runtime->heap = NULL;
  runtime->heap_size = 0;
  runtime->free_list = NULL;
  runtime->exception_storage = NULL;
  runtime->exception_storage_size = 0;
}

static bool ConstexprPCodeRuntimeHasLiveHeap(
    ConstexprPCodeRuntime* runtime) {
  for (size_t i = 0; i < runtime->heap_blocks.length; i++) {
    ConstexprPCodeHeapBlock* block = runtime->heap_blocks.value.p[i];
    if (block != NULL && block->live) {
      return true;
    }
  }
  return false;
}

static ConstexprPCodeHeapBlock* ConstexprPCodeFindHeapBlock(
    ConstexprPCodeRuntime* runtime, void* memory) {
  ConstexprPCodeHeapBlock* dead_match = NULL;
  for (size_t i = 0; i < runtime->heap_blocks.length; i++) {
    ConstexprPCodeHeapBlock* block = runtime->heap_blocks.value.p[i];
    if (block != NULL && block->memory == memory) {
      if (block->live) {
        return block;
      }
      dead_match = block;
    }
  }
  return dead_match;
}

static size_t ConstexprPCodeAlignHeapSize(size_t size) {
  return (size + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1);
}

static bool ConstexprPCodeRuntimeInitHeap(ConstexprPCodeRuntime* runtime) {
  if (runtime->heap != NULL) {
    return true;
  }
  runtime->heap = calloc(1, CONSTEXPR_PCODE_HEAP_SIZE);
  if (runtime->heap == NULL) {
    return false;
  }
  runtime->heap_size = CONSTEXPR_PCODE_HEAP_SIZE;
  runtime->free_list = (ConstexprPCodeFreeBlock*)runtime->heap;
  runtime->free_list->length = runtime->heap_size;
  runtime->free_list->next = NULL;
  return true;
}

static void ConstexprPCodeRemoveFreeBlock(ConstexprPCodeRuntime* runtime,
                                          ConstexprPCodeFreeBlock* previous,
                                          ConstexprPCodeFreeBlock* block) {
  if (previous == NULL) {
    runtime->free_list = block->next;
  } else {
    previous->next = block->next;
  }
}

static void ConstexprPCodeInsertFreeBlock(ConstexprPCodeRuntime* runtime,
                                          ConstexprPCodeFreeBlock* block,
                                          size_t length) {
  block->length = length;
  block->next = NULL;

  ConstexprPCodeFreeBlock* previous = NULL;
  ConstexprPCodeFreeBlock* current = runtime->free_list;
  while (current != NULL && current < block) {
    previous = current;
    current = current->next;
  }

  block->next = current;
  if (previous == NULL) {
    runtime->free_list = block;
  } else {
    previous->next = block;
  }

  if (current != NULL &&
      (unsigned char*)block + block->length == (unsigned char*)current) {
    block->length += current->length;
    block->next = current->next;
  }
  if (previous != NULL &&
      (unsigned char*)previous + previous->length == (unsigned char*)block) {
    previous->length += block->length;
    previous->next = block->next;
  }
}

static void* ConstexprPCodeHeapMalloc(ConstexprPCodeRuntime* runtime,
                                      size_t size, size_t* allocated_size) {
  if (!ConstexprPCodeRuntimeInitHeap(runtime)) {
    return NULL;
  }
  size_t aligned_size = ConstexprPCodeAlignHeapSize(size == 0 ? 1 : size);
  size_t full_size = aligned_size + sizeof(size_t);
  ConstexprPCodeFreeBlock* previous = NULL;
  ConstexprPCodeFreeBlock* block = runtime->free_list;
  while (block != NULL) {
    if (block->length >= full_size) {
      size_t block_length = block->length;
      if (block_length - full_size >= sizeof(ConstexprPCodeFreeBlock)) {
        ConstexprPCodeFreeBlock* remainder =
            (ConstexprPCodeFreeBlock*)((unsigned char*)block + full_size);
        remainder->length = block_length - full_size;
        remainder->next = block->next;
        if (previous == NULL) {
          runtime->free_list = remainder;
        } else {
          previous->next = remainder;
        }
      } else {
        full_size = block_length;
        aligned_size = full_size - sizeof(size_t);
        ConstexprPCodeRemoveFreeBlock(runtime, previous, block);
      }
      *(size_t*)block = aligned_size;
      *allocated_size = aligned_size;
      return (unsigned char*)block + sizeof(size_t);
    }
    previous = block;
    block = block->next;
  }
  return NULL;
}

static void ConstexprPCodeHeapFree(ConstexprPCodeRuntime* runtime,
                                   void* memory, size_t size) {
  ConstexprPCodeFreeBlock* block =
      (ConstexprPCodeFreeBlock*)((unsigned char*)memory - sizeof(size_t));
  ConstexprPCodeInsertFreeBlock(runtime, block, size + sizeof(size_t));
}

static uint64_t ConstexprPCodeStackArgumentAt(PCodeVM* vm, size_t byte_offset,
                                              size_t size) {
  assert(size <= sizeof(uint64_t));
  uint64_t value = 0;
  memcpy(&value,
         (void*)(uintptr_t)(vm->iregs[PCODE_SP_REG] + sizeof(uint64_t) +
                            (int64_t)byte_offset),
         size);
  return value;
}

// The generated code pushes each argument at the width the source type has on
// the real target, so an argument starts where the previous one ended rather
// than at a fixed eight byte slot.  On a target with 32 bit pointers a
// void*/size_t pair occupies eight bytes in total, not sixteen.
typedef struct {
  PCodeVM* vm;
  size_t pointer_size;
  size_t offset;
} ConstexprPCodeArguments;

static ConstexprPCodeArguments ConstexprPCodeArgumentsFor(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  return (ConstexprPCodeArguments){
      .vm = vm,
      .pointer_size = runtime->source_size_t_size,
      .offset = 0,
  };
}

static uint64_t ConstexprPCodeNextArgument(ConstexprPCodeArguments* args,
                                           size_t size) {
  uint64_t value =
      ConstexprPCodeStackArgumentAt(args->vm, args->offset, size);
  args->offset += size;
  return value;
}

// A size_t argument, in the width the source target gives it.
static uint64_t ConstexprPCodeNextWordArgument(ConstexprPCodeArguments* args) {
  return ConstexprPCodeNextArgument(args, args->pointer_size);
}

// A pointer argument always occupies a full width slot, but only the target's
// pointer width of it is the program's value.
static uint64_t ConstexprPCodeNextPointerArgument(
    ConstexprPCodeArguments* args) {
  uint64_t value = ConstexprPCodeNextArgument(args, sizeof(uint64_t));
  if (args->pointer_size < sizeof(uint64_t)) {
    value &= (UINT64_C(1) << (8 * args->pointer_size)) - 1;
  }
  return value;
}

// A pointer the program handed over arrives with the high half of the host
// address cut off when the target's pointers are narrower, so it has to be
// mapped back onto the memory it names before it can be dereferenced.  A null
// pointer stays null.
static bool ConstexprPCodeAddressOf(ConstexprPCodeArguments* args, uint64_t raw,
                                    size_t size, bool write,
                                    uint64_t* address) {
  if (raw == 0 || args->pointer_size >= sizeof(uint64_t)) {
    *address = raw;
    return true;
  }
  return ConstexprPCodeNormalizeAddress(args->vm, raw, size, write, address);
}

static bool ConstexprPCodeNextAddressArgument(ConstexprPCodeArguments* args,
                                              size_t size, bool write,
                                              uint64_t* address) {
  return ConstexprPCodeAddressOf(args, ConstexprPCodeNextPointerArgument(args),
                                 size, write, address);
}

// Generated code names a type to the runtime by its index in this table.
static Vector constexpr_pcode_type_tokens;  // TypeRecord*

uint64_t ConstexprPCodeTypeToken(TypeRecord* type) {
  if (type == NULL) {
    return 0;
  }
  for (size_t i = 0; i < constexpr_pcode_type_tokens.length; i++) {
    if (constexpr_pcode_type_tokens.value.p[i] == type) {
      return i + 1;
    }
  }
  VectorAppend(&constexpr_pcode_type_tokens, type);
  return constexpr_pcode_type_tokens.length;
}

static TypeRecord* ConstexprPCodeTypeForToken(uint64_t token) {
  return token != 0 && token <= constexpr_pcode_type_tokens.length
             ? constexpr_pcode_type_tokens.value.p[token - 1]
             : NULL;
}

static ConstexprPCodeHeapBlock* ConstexprPCodeHeapBlockContaining(
    ConstexprPCodeRuntime* runtime, uint64_t address) {
  for (size_t i = 0; i < runtime->heap_blocks.length; i++) {
    ConstexprPCodeHeapBlock* block = runtime->heap_blocks.value.p[i];
    uint64_t start = (uint64_t)(uintptr_t)(block != NULL ? block->memory
                                                         : NULL);
    if (block != NULL && block->live && address >= start &&
        address - start < block->size) {
      return block;
    }
  }
  return NULL;
}

static bool ConstexprPCodeRecordObject(ConstexprPCodeRuntime* runtime,
                                       uint64_t address, size_t size,
                                       TypeRecord* type, bool elements) {
  ConstexprPCodeObjectFact* fact = NULL;
  for (size_t i = 0; i < runtime->object_facts.length; i++) {
    ConstexprPCodeObjectFact* existing = runtime->object_facts.value.p[i];
    if (existing->address == address) {
      fact = existing;
      break;
    }
  }
  if (fact == NULL) {
    fact = malloc(sizeof(*fact));
    if (fact == NULL) {
      return false;
    }
    VectorAppend(&runtime->object_facts, fact);
  }
  *fact = (ConstexprPCodeObjectFact){
      .address = address,
      .size = size,
      .type = type,
      .elements = elements,
      .serial = ++runtime->object_fact_serial,
  };
  return true;
}

static void ConstexprPCodeForgetObjects(ConstexprPCodeRuntime* runtime,
                                        uint64_t start, size_t size) {
  size_t kept = 0;
  for (size_t i = 0; i < runtime->object_facts.length; i++) {
    ConstexprPCodeObjectFact* fact = runtime->object_facts.value.p[i];
    if (fact->address >= start && fact->address - start < size) {
      free(fact);
    } else {
      runtime->object_facts.value.p[kept++] = fact;
    }
  }
  runtime->object_facts.length = kept;
}

typedef enum {
  kConstexprPCodeObjectUntyped,
  kConstexprPCodeObjectUnknown,
  kConstexprPCodeObjectFound,
  kConstexprPCodeObjectMissing,
} ConstexprPCodeObjectOutcome;

// Whether an object similar to `wanted` lies `offset` bytes into an object of
// `type`, and if so how many bytes of storage run on from it.
static ConstexprPCodeObjectOutcome ConstexprPCodeFindSubobject(
    TypeRecord* type, uint64_t offset, TypeRecord* wanted, size_t* available) {
  if (type == NULL || type->size <= 0 || offset >= (uint64_t)type->size) {
    return kConstexprPCodeObjectUnknown;
  }
  if (offset == 0 &&
      TypeEqualIgnoringTopLevelQualifierMask(
          wanted, type, kQualConst | kQualVolatile | kQualRestrict)) {
    *available = (size_t)type->size;
    return kConstexprPCodeObjectFound;
  }
  if (TypeIsFixedArray(type)) {
    TypeRecord* element = type->next;
    if (element == NULL || element->size <= 0) {
      return kConstexprPCodeObjectUnknown;
    }
    uint64_t element_size = (uint64_t)element->size;
    uint64_t index = offset / element_size;
    ConstexprPCodeObjectOutcome outcome = ConstexprPCodeFindSubobject(
        element, offset - index * element_size, wanted, available);
    if (outcome == kConstexprPCodeObjectFound &&
        offset == index * element_size &&
        TypeEqualIgnoringTopLevelQualifierMask(
            wanted, element, kQualConst | kQualVolatile | kQualRestrict)) {
      *available = (size_t)((uint64_t)type->size - offset);
    }
    return outcome;
  }
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return kConstexprPCodeObjectMissing;
  }
  Struct* str = type->info.struct_info;
  if (str->virtual_bases.length != 0) {
    return kConstexprPCodeObjectUnknown;
  }
  ConstexprPCodeObjectOutcome result = kConstexprPCodeObjectMissing;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual || base->type == NULL ||
        offset < (uint64_t)base->byte_offset) {
      continue;
    }
    ConstexprPCodeObjectOutcome outcome = ConstexprPCodeFindSubobject(
        base->type, offset - (uint64_t)base->byte_offset, wanted, available);
    if (outcome == kConstexprPCodeObjectFound) {
      return outcome;
    }
    if (outcome == kConstexprPCodeObjectUnknown &&
        offset - (uint64_t)base->byte_offset < (uint64_t)base->type->size) {
      result = kConstexprPCodeObjectUnknown;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (member == NULL || member->symbol == NULL || member->is_static ||
        member->is_member_function ||
        StorageIs(member->symbol->storage, STO(typedef)) ||
        member->symbol->type == NULL ||
        offset < (uint64_t)member->byte_offset ||
        offset - (uint64_t)member->byte_offset >=
            (uint64_t)(member->symbol->type->size > 0
                           ? member->symbol->type->size : 0)) {
      continue;
    }
    if (member->is_bit_field) {
      result = kConstexprPCodeObjectUnknown;
      continue;
    }
    ConstexprPCodeObjectOutcome outcome = ConstexprPCodeFindSubobject(
        member->symbol->type, offset - (uint64_t)member->byte_offset, wanted,
        available);
    if (outcome == kConstexprPCodeObjectFound) {
      return outcome;
    }
    if (outcome == kConstexprPCodeObjectUnknown) {
      result = kConstexprPCodeObjectUnknown;
    }
  }
  return result;
}

// Looks for an object similar to `wanted` at `address` in the newest fact that
// covers it.  Storage nothing is known about could hold anything.
static ConstexprPCodeObjectOutcome ConstexprPCodeObjectAt(
    ConstexprPCodeRuntime* runtime, uint64_t address, TypeRecord* wanted,
    size_t* available) {
  ConstexprPCodeObjectFact* newest = NULL;
  for (size_t i = 0; i < runtime->object_facts.length; i++) {
    ConstexprPCodeObjectFact* fact = runtime->object_facts.value.p[i];
    if (address >= fact->address && address - fact->address < fact->size &&
        (newest == NULL || fact->serial > newest->serial)) {
      newest = fact;
    }
  }
  if (newest == NULL) {
    return kConstexprPCodeObjectUntyped;
  }
  uint64_t offset = address - newest->address;
  if (!newest->elements) {
    return ConstexprPCodeFindSubobject(newest->type, offset, wanted,
                                       available);
  }
  if (newest->type->size <= 0) {
    return kConstexprPCodeObjectUnknown;
  }
  uint64_t element_size = (uint64_t)newest->type->size;
  uint64_t index = offset / element_size;
  ConstexprPCodeObjectOutcome outcome = ConstexprPCodeFindSubobject(
      newest->type, offset - index * element_size, wanted, available);
  if (outcome == kConstexprPCodeObjectFound &&
      offset == index * element_size &&
      TypeEqualIgnoringTopLevelQualifierMask(
          wanted, newest->type, kQualConst | kQualVolatile | kQualRestrict)) {
    *available = newest->size - (size_t)offset;
  }
  return outcome;
}

static PCodeVMStatus ConstexprPCodeTypingFailure(
    ConstexprPCodeRuntime* runtime, const char* diagnostic) {
  runtime->diagnostic = diagnostic;
  return kPCodeVMStatusInvalidConstantOperation;
}

// An allocation gets its type from the first typed pointer made to it.
static bool ConstexprPCodeTypeAllocation(ConstexprPCodeRuntime* runtime,
                                         uint64_t address, TypeRecord* type) {
  ConstexprPCodeHeapBlock* block =
      ConstexprPCodeHeapBlockContaining(runtime, address);
  if (block == NULL) {
    return true;
  }
  uint64_t end = (uint64_t)(uintptr_t)block->memory + block->size;
  return ConstexprPCodeRecordObject(runtime, address,
                                    (size_t)(end - address), type, true);
}

static PCodeVMStatus ConstexprPCodeObjectTyping(
    ConstexprPCodeRuntime* runtime, uint64_t address, uint64_t marker,
    TypeRecord* type) {
  if (address == 0 || type == NULL || type->size <= 0) {
    return kPCodeVMStatusRunning;
  }
  size_t available = 0;
  ConstexprPCodeObjectOutcome outcome = kConstexprPCodeObjectUntyped;
  switch (marker) {
    case CONSTEXPR_PCODE_OBJECT_MARKER:
      if (!ConstexprPCodeRecordObject(runtime, address, (size_t)type->size,
                                      type, false)) {
        return kPCodeVMStatusAllocationFailure;
      }
      return kPCodeVMStatusRunning;
    case CONSTEXPR_PCODE_ALLOCATED_OBJECT_MARKER:
      return ConstexprPCodeTypeAllocation(runtime, address, type)
                 ? kPCodeVMStatusRunning
                 : kPCodeVMStatusAllocationFailure;
    case CONSTEXPR_PCODE_VOID_POINTER_CAST_MARKER:
      outcome = ConstexprPCodeObjectAt(runtime, address, type, &available);
      if (outcome == kConstexprPCodeObjectMissing) {
        return ConstexprPCodeTypingFailure(
            runtime, "constexpr conversion from void pointer requires an "
                     "object of similar type");
      }
      break;
    case CONSTEXPR_PCODE_PLACEMENT_NEW_MARKER:
      outcome = ConstexprPCodeObjectAt(runtime, address, type, &available);
      if (outcome == kConstexprPCodeObjectMissing) {
        return ConstexprPCodeTypingFailure(
            runtime, "placement new target does not point to an object of "
                     "the allocated type");
      }
      if (outcome == kConstexprPCodeObjectFound &&
          runtime->placement_address == address &&
          runtime->placement_size > available) {
        return ConstexprPCodeTypingFailure(
            runtime, "placement new exceeds the bounds of its target storage");
      }
      break;
    default:
      return kPCodeVMStatusRunning;
  }
  if (outcome == kConstexprPCodeObjectUntyped &&
      !ConstexprPCodeTypeAllocation(runtime, address, type)) {
    return kPCodeVMStatusAllocationFailure;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeAllocateHeapBlock(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime, size_t size) {
  size_t object_size = size == 0 ? 1 : size;
  size_t allocation_size = 0;
  void* memory = ConstexprPCodeHeapMalloc(runtime, size, &allocation_size);
  if (memory == NULL) {
    return kPCodeVMStatusAllocationFailure;
  }
  memset(memory, 0, allocation_size);
  ConstexprPCodeHeapBlock* block = malloc(sizeof(*block));
  if (block == NULL) {
    ConstexprPCodeHeapFree(runtime, memory, allocation_size);
    return kPCodeVMStatusAllocationFailure;
  }
  *block = (ConstexprPCodeHeapBlock){
      .memory = memory,
      .size = object_size,
      .allocation_size = allocation_size,
      .live = true,
  };
  if (!PCodeVMRegisterStatefulMemoryRegion(
          vm, memory, object_size, true, kValueStateIndeterminate)) {
    free(block);
    ConstexprPCodeHeapFree(runtime, memory, allocation_size);
    return kPCodeVMStatusAllocationFailure;
  }
  VectorAppend(&runtime->heap_blocks, block);
  vm->iregs[PCODE_INT_RETURN_REG] = (int64_t)(uintptr_t)memory;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeMalloc(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  size_t size = (size_t)ConstexprPCodeNextWordArgument(&args);
  return ConstexprPCodeAllocateHeapBlock(vm, runtime, size);
}

static PCodeVMStatus ConstexprPCodeEscapeFree(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t address = 0;
  if (!ConstexprPCodeNextAddressArgument(&args, 0, true, &address)) {
    return kPCodeVMStatusInvalidFree;
  }
  void* memory = (void*)(uintptr_t)address;
  if (memory == NULL) {
    return kPCodeVMStatusRunning;
  }
  ConstexprPCodeHeapBlock* block =
      ConstexprPCodeFindHeapBlock(runtime, memory);
  if (block == NULL || !block->live) {
    return kPCodeVMStatusInvalidFree;
  }
  ConstexprPCodeForgetObjects(runtime, address, block->size);
  PCodeVMUnregisterMemoryRegion(vm, memory);
  ConstexprPCodeHeapFree(runtime, memory, block->allocation_size);
  block->live = false;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeRealloc(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t address = 0;
  if (!ConstexprPCodeNextAddressArgument(&args, 0, true, &address)) {
    return kPCodeVMStatusInvalidFree;
  }
  void* memory = (void*)(uintptr_t)address;
  size_t size = (size_t)ConstexprPCodeNextWordArgument(&args);
  if (memory == NULL) {
    return ConstexprPCodeAllocateHeapBlock(vm, runtime, size);
  }
  if (size == 0) {
    PCodeVMStatus status = ConstexprPCodeEscapeFree(vm, runtime);
    if (status == kPCodeVMStatusRunning) {
      vm->iregs[PCODE_INT_RETURN_REG] = 0;
    }
    return status;
  }
  ConstexprPCodeHeapBlock* block =
      ConstexprPCodeFindHeapBlock(runtime, memory);
  if (block == NULL || !block->live) {
    return kPCodeVMStatusInvalidFree;
  }
  size_t object_size = size == 0 ? 1 : size;
  size_t allocation_size = 0;
  void* new_memory = ConstexprPCodeHeapMalloc(runtime, size, &allocation_size);
  if (new_memory == NULL) {
    return kPCodeVMStatusAllocationFailure;
  }
  memset(new_memory, 0, allocation_size);
  size_t copy_size = block->size < object_size ? block->size : object_size;
  memcpy(new_memory, memory, copy_size);
  if (!PCodeVMRegisterStatefulMemoryRegion(
          vm, new_memory, object_size, true, kValueStateIndeterminate)) {
    ConstexprPCodeHeapFree(runtime, new_memory, allocation_size);
    return kPCodeVMStatusAllocationFailure;
  }
  if (!PCodeVMCopyMemoryState(
          vm, (uint64_t)(uintptr_t)new_memory,
          (uint64_t)(uintptr_t)memory, copy_size)) {
    PCodeVMUnregisterMemoryRegion(vm, new_memory);
    ConstexprPCodeHeapFree(runtime, new_memory, allocation_size);
    return kPCodeVMStatusInvalidWrite;
  }
  ConstexprPCodeForgetObjects(runtime, address, block->size);
  PCodeVMUnregisterMemoryRegion(vm, memory);
  ConstexprPCodeHeapFree(runtime, memory, block->allocation_size);
  block->memory = new_memory;
  block->size = object_size;
  block->allocation_size = allocation_size;
  block->live = true;
  vm->iregs[PCODE_INT_RETURN_REG] = (int64_t)(uintptr_t)new_memory;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapePlacementNew(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  size_t size = (size_t)ConstexprPCodeNextWordArgument(&args);
  uint64_t address = 0;
  if (!ConstexprPCodeNextAddressArgument(&args, 0, false, &address)) {
    return kPCodeVMStatusInvalidRead;
  }
  ConstexprPCodeLifetimeEvent* event = malloc(sizeof(*event));
  if (event == NULL) {
    return kPCodeVMStatusAllocationFailure;
  }
  size_t union_member_index_plus_one = 0;
  for (size_t i = runtime->lifetime_events.length; i > 0; i--) {
    ConstexprPCodeLifetimeEvent* provenance =
        runtime->lifetime_events.value.p[i - 1];
    if (provenance != NULL &&
        provenance->kind == kConstexprPCodeUnionMemberAddress &&
        provenance->address == address) {
      union_member_index_plus_one = (size_t)provenance->type_token;
      break;
    }
  }
  *event = (ConstexprPCodeLifetimeEvent){
      .address = address,
      .size = size,
      .union_member_index_plus_one = union_member_index_plus_one,
      .kind = kConstexprPCodeLifetimePlacementConstruction,
  };
  VectorAppend(&runtime->lifetime_events, event);
  runtime->placement_address = address;
  runtime->placement_size = size;
  vm->iregs[PCODE_INT_RETURN_REG] = (int64_t)address;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeStartLifetime(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  // The marker call is built during code generation, so its arguments are full
  // width; only the address it carries came from the program and can be narrow.
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t raw_address = ConstexprPCodeNextPointerArgument(&args);
  size_t size = (size_t)ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t type_token = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t address = 0;
  if (size == CONSTEXPR_PCODE_PLACEMENT_NEW_FORBIDDEN_MARKER) {
    return ConstexprPCodeTypingFailure(
        runtime, "placement new is not permitted in this constant expression");
  }
  if (size == CONSTEXPR_PCODE_VOID_POINTER_CAST_FORBIDDEN_MARKER) {
    return ConstexprPCodeTypingFailure(
        runtime, "cast from void pointer is not allowed in a constant "
                 "expression");
  }
  if (size == CONSTEXPR_PCODE_BIT_CAST_FORBIDDEN_MARKER) {
    return ConstexprPCodeTypingFailure(
        runtime, "bit_cast of a pointer, reference, union or volatile "
                 "subobject is not a constant expression");
  }
  if (size == CONSTEXPR_PCODE_MEMORY_FUNCTION_MARKER) {
    static const char* const reasons[] = {
        "call to non-constexpr function 'memcpy'",
        "call to non-constexpr function 'memmove'",
        "call to non-constexpr function 'memcmp'",
    };
    return ConstexprPCodeTypingFailure(
        runtime, type_token < sizeof(reasons) / sizeof(reasons[0])
                     ? reasons[type_token]
                     : "call to a non-constexpr function");
  }
  if (size == CONSTEXPR_PCODE_INDETERMINATE_OBJECT_MARKER ||
      size == CONSTEXPR_PCODE_ERRONEOUS_OBJECT_MARKER) {
    TypeRecord* type = ConstexprPCodeTypeForToken(type_token);
    if (type == NULL || type->size <= 0 ||
        !ConstexprPCodeAddressOf(&args, raw_address, 0, false, &address)) {
      return kPCodeVMStatusRunning;
    }
    ValueState state = size == CONSTEXPR_PCODE_ERRONEOUS_OBJECT_MARKER
                           ? kValueStateErroneous
                           : kValueStateIndeterminate;
    return PCodeVMSetMemoryState(vm, address, (size_t)type->size, state)
               ? kPCodeVMStatusRunning
               : kPCodeVMStatusAllocationFailure;
  }
  if (size >= CONSTEXPR_PCODE_PLACEMENT_NEW_MARKER &&
      size <= CONSTEXPR_PCODE_OBJECT_MARKER) {
    // Typing what cannot be mapped back to memory would only lose a check.
    if (!ConstexprPCodeAddressOf(&args, raw_address, 0, false, &address)) {
      return kPCodeVMStatusRunning;
    }
    return ConstexprPCodeObjectTyping(runtime, address, size,
                                      ConstexprPCodeTypeForToken(type_token));
  }
  if (!ConstexprPCodeAddressOf(&args, raw_address, 0, false, &address)) {
    return kPCodeVMStatusInvalidRead;
  }
  ConstexprPCodeLifetimeEvent* event = malloc(sizeof(*event));
  if (event == NULL) {
    return kPCodeVMStatusAllocationFailure;
  }
  if (size == CONSTEXPR_PCODE_UNION_MEMBER_ADDRESS_MARKER) {
    *event = (ConstexprPCodeLifetimeEvent){
        .address = address,
        .type_token = type_token,
        .kind = kConstexprPCodeUnionMemberAddress,
    };
    VectorAppend(&runtime->lifetime_events, event);
    return kPCodeVMStatusRunning;
  }
  if (size == CONSTEXPR_PCODE_LIFETIME_END_MARKER) {
    *event = (ConstexprPCodeLifetimeEvent){
        .address = address,
        .kind = kConstexprPCodeLifetimeEnd,
    };
    VectorAppend(&runtime->lifetime_events, event);
    TypeRecord* destroyed = ConstexprPCodeTypeForToken(type_token);
    if (destroyed != NULL && destroyed->size > 0 &&
        !PCodeVMEndLifetime(vm, address, (size_t)destroyed->size)) {
      return kPCodeVMStatusAllocationFailure;
    }
    return kPCodeVMStatusRunning;
  }
  if (size == CONSTEXPR_PCODE_UNION_COPY_SOURCE_MARKER) {
    free(event);
    runtime->union_copy_source = address;
    return kPCodeVMStatusRunning;
  }
  if (size == CONSTEXPR_PCODE_UNION_COPY_MARKER) {
    size_t union_member_index_plus_one = 0;
    uint64_t member_type_token = 0;
    for (size_t i = runtime->lifetime_events.length; i > 0; i--) {
      ConstexprPCodeLifetimeEvent* started =
          runtime->lifetime_events.value.p[i - 1];
      if (started == NULL || started->address != runtime->union_copy_source) {
        continue;
      }
      if (started->kind == kConstexprPCodeLifetimeEnd) {
        break;
      }
      if (started->kind == kConstexprPCodeLifetimeStartAggregate ||
          started->kind == kConstexprPCodeLifetimePlacementConstruction) {
        union_member_index_plus_one = started->union_member_index_plus_one;
        member_type_token = started->type_token;
        break;
      }
    }
    *event = (ConstexprPCodeLifetimeEvent){
        .address = address,
        .type_token = member_type_token,
        .union_member_index_plus_one = union_member_index_plus_one,
        .kind = kConstexprPCodeLifetimePlacementConstruction,
    };
    VectorAppend(&runtime->lifetime_events, event);
    return kPCodeVMStatusRunning;
  }
  if (size == CONSTEXPR_PCODE_LIFETIME_CONSTRUCTION_MARKER) {
    size_t union_member_index_plus_one = 0;
    for (size_t i = runtime->lifetime_events.length; i > 0; i--) {
      ConstexprPCodeLifetimeEvent* provenance =
          runtime->lifetime_events.value.p[i - 1];
      if (provenance != NULL &&
          provenance->kind == kConstexprPCodeUnionMemberAddress &&
          provenance->address == address) {
        union_member_index_plus_one = (size_t)provenance->type_token;
        break;
      }
    }
    *event = (ConstexprPCodeLifetimeEvent){
        .address = address,
        .union_member_index_plus_one = union_member_index_plus_one,
        .kind = kConstexprPCodeLifetimePlacementConstruction,
    };
    VectorAppend(&runtime->lifetime_events, event);
    return kPCodeVMStatusRunning;
  }
  size_t union_member_index_plus_one = 0;
  for (size_t i = runtime->lifetime_events.length; i > 0; i--) {
    ConstexprPCodeLifetimeEvent* provenance =
        runtime->lifetime_events.value.p[i - 1];
    if (provenance != NULL &&
        provenance->kind == kConstexprPCodeUnionMemberAddress &&
        provenance->address == address) {
      union_member_index_plus_one = (size_t)provenance->type_token;
      break;
    }
  }
  *event = (ConstexprPCodeLifetimeEvent){
      .address = address,
      .size = size,
      .type_token = type_token,
      .union_member_index_plus_one = union_member_index_plus_one,
      .kind = kConstexprPCodeLifetimeStartAggregate,
  };
  VectorAppend(&runtime->lifetime_events, event);
  return kPCodeVMStatusRunning;
}

static bool ConstexprPCodeRegionContains(uint64_t start, size_t region_size,
                                         uint64_t address, size_t size) {
  if (size == 0) {
    return address >= start && address <= start + region_size;
  }
  if (size > UINT64_MAX - address || size > UINT64_MAX - start) {
    return false;
  }
  return address >= start && address + size <= start + region_size;
}

static bool ConstexprPCodeNormalizeAddress(PCodeVM* vm, uint64_t raw,
                                           size_t size, bool write,
                                           uint64_t* normalized) {
  if (vm->stack != NULL && vm->stack_size != 0) {
    uint64_t stack_start = (uint64_t)(uintptr_t)vm->stack;
    uint64_t stack_end = stack_start + vm->stack_size;
    if (raw >= stack_start && raw + size <= stack_end) {
      if (raw >= (uint64_t)vm->iregs[PCODE_SP_REG]) {
        *normalized = raw;
        return true;
      }
    }
    for (size_t i = vm->memory_region_count; i > 0; --i) {
      PCodeVMMemoryRegion* region = &vm->memory_regions[i - 1];
      if ((!write || region->writable) &&
          ConstexprPCodeRegionContains(region->start, region->size, raw,
                                       size)) {
        *normalized = raw;
        return true;
      }
    }
    uint64_t stack_address =
        (stack_start & ~UINT64_C(0xffffffff)) | (raw & UINT64_C(0xffffffff));
    if (stack_address + size <= stack_end &&
        stack_address >= (uint64_t)vm->iregs[PCODE_SP_REG]) {
      *normalized = stack_address;
      return true;
    }
  }
  for (size_t i = vm->memory_region_count; i > 0; --i) {
    PCodeVMMemoryRegion* region = &vm->memory_regions[i - 1];
    if (write && !region->writable) {
      continue;
    }
    uint64_t region_address =
        (region->start & ~UINT64_C(0xffffffff)) | (raw & UINT64_C(0xffffffff));
    if (ConstexprPCodeRegionContains(region->start, region->size,
                                     region_address, size)) {
      *normalized = region_address;
      return true;
    }
  }
  return false;
}

static PCodeVMStatus ConstexprPCodeEscapeMemcpy(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  // Struct copies are lowered during code generation, where the pointer and
  // size types are the p-code target's own, so these arguments are full width
  // whatever the real target's pointers look like.
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t raw_dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t raw_src = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  size_t size = (size_t)ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t dest_address = 0;
  uint64_t src_address = 0;
  if (!ConstexprPCodeNormalizeAddress(vm, raw_dest, size, true,
                                      &dest_address)) {
    return kPCodeVMStatusInvalidWrite;
  }
  if (!ConstexprPCodeNormalizeAddress(vm, raw_src, size, false,
                                      &src_address)) {
    return kPCodeVMStatusInvalidRead;
  }
  void* dest = (void*)(uintptr_t)dest_address;
  void* src = (void*)(uintptr_t)src_address;
  memcpy(dest, src, size);
  if (!PCodeVMCopyMemoryState(vm, dest_address, src_address, size)) {
    return kPCodeVMStatusInvalidWrite;
  }
  if (!ConstexprPCodeCopyLifetimeEvents(
          runtime, src_address, dest_address, size)) {
    return kPCodeVMStatusAllocationFailure;
  }
  vm->iregs[PCODE_INT_RETURN_REG] = (int64_t)dest_address;
  return kPCodeVMStatusRunning;
}

static int ConstexprPCodeLongDoubleFormat(void) {
  return compiler != NULL ? compiler->long_double_format
                          : kFPExtFormatIEEEf128;
}

static bool ConstexprPCodeMarkValid(PCodeVM* vm, uint64_t address,
                                    size_t size) {
  for (size_t i = vm->memory_region_count; i > 0; --i) {
    PCodeVMMemoryRegion* region = &vm->memory_regions[i - 1];
    if (region->states == NULL) {
      continue;
    }
    if (!ConstexprPCodeRegionContains(region->start, region->size, address,
                                      size)) {
      continue;
    }
    memset(region->states + (size_t)(address - region->start),
           kValueStateValid, size);
    return true;
  }
  return true;
}

static bool ConstexprPCodeReadFPBits(PCodeVM* vm, uint64_t raw, FPBits* bits) {
  uint64_t address = 0;
  if (!ConstexprPCodeNormalizeAddress(vm, raw, sizeof(*bits), false,
                                      &address)) {
    return false;
  }
  memcpy(bits, (void*)(uintptr_t)address, sizeof(*bits));
  return true;
}

static bool ConstexprPCodeWriteFPBits(PCodeVM* vm, uint64_t raw, FPBits bits) {
  uint64_t address = 0;
  if (!ConstexprPCodeNormalizeAddress(vm, raw, sizeof(bits), true, &address)) {
    return false;
  }
  memcpy((void*)(uintptr_t)address, &bits, sizeof(bits));
  return ConstexprPCodeMarkValid(vm, address, sizeof(bits));
}

static PCodeVMStatus ConstexprPCodeEscapeLdBinary(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime,
    FPBits (*op)(FPBits, FPBits, int)) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t left_raw = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t right_raw = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits left;
  FPBits right;
  if (!ConstexprPCodeReadFPBits(vm, left_raw, &left) ||
      !ConstexprPCodeReadFPBits(vm, right_raw, &right)) {
    return kPCodeVMStatusInvalidRead;
  }
  if (!ConstexprPCodeWriteFPBits(
          vm, dest, op(left, right, ConstexprPCodeLongDoubleFormat()))) {
    return kPCodeVMStatusInvalidWrite;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdNeg(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t src = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits value;
  if (!ConstexprPCodeReadFPBits(vm, src, &value)) {
    return kPCodeVMStatusInvalidRead;
  }
  if (!ConstexprPCodeWriteFPBits(
          vm, dest, FPNeg(value, ConstexprPCodeLongDoubleFormat()))) {
    return kPCodeVMStatusInvalidWrite;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdCmp(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t left_raw = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t right_raw = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits left;
  FPBits right;
  if (!ConstexprPCodeReadFPBits(vm, left_raw, &left) ||
      !ConstexprPCodeReadFPBits(vm, right_raw, &right)) {
    return kPCodeVMStatusInvalidRead;
  }
  vm->iregs[PCODE_INT_RETURN_REG] =
      FPCompare(left, right, ConstexprPCodeLongDoubleFormat());
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdFromF32(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint32_t bits = (uint32_t)ConstexprPCodeNextArgument(&args, sizeof(float));
  float value;
  memcpy(&value, &bits, sizeof(value));
  if (!ConstexprPCodeWriteFPBits(
          vm, dest, FPBitsFromF32(value, ConstexprPCodeLongDoubleFormat()))) {
    return kPCodeVMStatusInvalidWrite;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdFromF64(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t bits = ConstexprPCodeNextArgument(&args, sizeof(double));
  double value;
  memcpy(&value, &bits, sizeof(value));
  if (!ConstexprPCodeWriteFPBits(
          vm, dest, FPBitsFromF64(value, ConstexprPCodeLongDoubleFormat()))) {
    return kPCodeVMStatusInvalidWrite;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdFromI64(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  int64_t value = (int64_t)ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  if (!ConstexprPCodeWriteFPBits(
          vm, dest, FPBitsFromI64(value, ConstexprPCodeLongDoubleFormat()))) {
    return kPCodeVMStatusInvalidWrite;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdToF32(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t src = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits value;
  if (!ConstexprPCodeReadFPBits(vm, src, &value)) {
    return kPCodeVMStatusInvalidRead;
  }
  vm->fregs[PCODE_FLOAT_RETURN_REG] =
      FPBitsToF32(value, ConstexprPCodeLongDoubleFormat());
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdToF64(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t src = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits value;
  if (!ConstexprPCodeReadFPBits(vm, src, &value)) {
    return kPCodeVMStatusInvalidRead;
  }
  vm->dregs[PCODE_DOUBLE_RETURN_REG] =
      FPBitsToF64(value, ConstexprPCodeLongDoubleFormat());
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdToI64(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t src = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits value;
  if (!ConstexprPCodeReadFPBits(vm, src, &value)) {
    return kPCodeVMStatusInvalidRead;
  }
  vm->iregs[PCODE_INT_RETURN_REG] =
      FPBitsToI64(value, ConstexprPCodeLongDoubleFormat());
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdFromU64(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t dest = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t value = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  if (!ConstexprPCodeWriteFPBits(
          vm, dest, FPBitsFromU64(value, ConstexprPCodeLongDoubleFormat()))) {
    return kPCodeVMStatusInvalidWrite;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeLdToU64(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t src = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  FPBits value;
  if (!ConstexprPCodeReadFPBits(vm, src, &value)) {
    return kPCodeVMStatusInvalidRead;
  }
  vm->iregs[PCODE_INT_RETURN_REG] =
      FPBitsToU64(value, ConstexprPCodeLongDoubleFormat());
  return kPCodeVMStatusRunning;
}

static bool ConstexprPCodeExceptionStringEqual(const char* left,
                                               const char* right) {
  return left == right ||
         (left != NULL && right != NULL && strcmp(left, right) == 0);
}

static bool ConstexprPCodeExceptionTypeMatches(
    const ConstexprPCodeTypeInfo* thrown,
    const ConstexprPCodeTypeInfo* caught, int64_t* offset) {
  *offset = 0;
  if (caught == NULL) {
    return true;
  }
  if (thrown == NULL) {
    return false;
  }
  if (thrown == caught ||
      ConstexprPCodeExceptionStringEqual(thrown->name, caught->name)) {
    return true;
  }
  const ConstexprPCodeTypeInfoBase* bases = thrown->bases;
  for (int64_t i = 0; bases != NULL && i < thrown->base_count; i++) {
    if (ConstexprPCodeExceptionStringEqual(bases[i].name, caught->name)) {
      *offset = bases[i].offset;
      return true;
    }
  }
  return false;
}

static bool ConstexprPCodeRangeEncloses(uint64_t start, uint64_t end,
                                        uint64_t pc, uint64_t scope_start,
                                        uint64_t scope_end) {
  if (pc < start || pc > end) {
    return false;
  }
  if (start > scope_start || end < scope_end) {
    return false;
  }
  return start < scope_start || end > scope_end;
}

static ConstexprPCodeExceptionRange* ConstexprPCodeFindExceptionAction(
    ConstexprPCodeRuntime* runtime, uint64_t pc, uint64_t scope_start,
    uint64_t scope_end, bool* is_catch, int64_t* offset) {
  if (runtime == NULL || runtime->image == NULL ||
      runtime->image->exception_table == NULL) {
    return NULL;
  }
  size_t count = runtime->image->exception_table_size /
                 sizeof(ConstexprPCodeExceptionRange);
  ConstexprPCodeExceptionRange* ranges =
      (ConstexprPCodeExceptionRange*)runtime->image->exception_table;
  ConstexprPCodeExceptionRange* best = NULL;
  bool best_is_catch = false;
  int64_t best_offset = 0;
  const ConstexprPCodeTypeInfo* thrown =
      (const ConstexprPCodeTypeInfo*)(uintptr_t)runtime->exception_typeinfo;
  for (size_t i = 0; i < count; i++) {
    ConstexprPCodeExceptionRange* range = &ranges[i];
    if (!ConstexprPCodeRangeEncloses(range->try_start, range->try_end, pc,
                                     scope_start, scope_end)) {
      continue;
    }
    bool range_is_catch = range->catch_typeinfo !=
                          DAVECC_EH_CLEANUP_MARKER;
    int64_t range_offset = 0;
    if (range_is_catch &&
        !ConstexprPCodeExceptionTypeMatches(
            thrown,
            (const ConstexprPCodeTypeInfo*)(uintptr_t)range->catch_typeinfo,
            &range_offset)) {
      continue;
    }
    if (best == NULL || range->try_start > best->try_start ||
        (range->try_start == best->try_start &&
         range->try_end < best->try_end)) {
      best = range;
      best_is_catch = range_is_catch;
      best_offset = range_offset;
    }
  }
  if (best != NULL) {
    *is_catch = best_is_catch;
    *offset = best_offset;
  }
  return best;
}

static bool ConstexprPCodeStackContains(PCodeVM* vm, uint64_t address,
                                        size_t size);

static bool ConstexprPCodeResolveReadableAddress(PCodeVM* vm, uint64_t raw,
                                                 size_t size,
                                                 uint64_t* resolved);

static PCodeVMStatus ConstexprPCodeUnwindStep(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime, uint64_t pc, uint64_t ap,
    uint64_t fp, uint64_t scope_start, uint64_t scope_end) {
  for (;;) {
    bool is_catch = false;
    int64_t offset = 0;
    ConstexprPCodeExceptionRange* action =
        ConstexprPCodeFindExceptionAction(runtime, pc, scope_start, scope_end,
                                          &is_catch, &offset);
    if (action != NULL) {
      if (is_catch) {
        runtime->rethrown_exception = false;
        runtime->handling_exception = true;
        runtime->exception_handler_depth++;
        runtime->exception_base_offset = offset;
        runtime->resume.active = false;
      } else {
        runtime->resume = (ConstexprPCodeExceptionResume){
            .pc = pc,
            .ap = ap,
            .fp = fp,
            .scope_start = action->try_start,
            .scope_end = action->try_end,
            .active = true,
        };
      }
      vm->iregs[PCODE_PC_REG] = (int64_t)action->catch_label;
      vm->iregs[PCODE_AP_REG] = (int64_t)ap;
      vm->iregs[PCODE_FP_REG] = (int64_t)fp;
      return kPCodeVMStatusRunning;
    }
    if (ap == 0 || fp == 0) {
      return kPCodeVMStatusUncaughtException;
    }
    uint64_t readable_ap = 0;
    uint64_t readable_fp = 0;
    if (!ConstexprPCodeResolveReadableAddress(
            vm, ap, 2 * sizeof(uint64_t), &readable_ap) ||
        !ConstexprPCodeResolveReadableAddress(vm, fp, sizeof(uint64_t),
                                              &readable_fp)) {
      return kPCodeVMStatusInvalidRead;
    }
    uint64_t caller_ap = 0;
    uint64_t caller_pc = 0;
    uint64_t caller_fp = 0;
    memcpy(&caller_ap, (void*)(uintptr_t)readable_ap, sizeof(caller_ap));
    memcpy(&caller_pc,
           (void*)(uintptr_t)(readable_ap + sizeof(uint64_t)),
           sizeof(caller_pc));
    memcpy(&caller_fp, (void*)(uintptr_t)readable_fp, sizeof(caller_fp));
    pc = caller_pc;
    ap = caller_ap;
    fp = caller_fp;
    scope_start = caller_pc;
    scope_end = caller_pc;
  }
}

static void ConstexprPCodeClearException(PCodeVM* vm,
                                         ConstexprPCodeRuntime* runtime);

static bool ConstexprPCodeStackContains(PCodeVM* vm, uint64_t address,
                                        size_t size) {
  if (vm->stack == NULL || vm->stack_size == 0 || size == 0) {
    return false;
  }
  if (size > UINT64_MAX - address) {
    return false;
  }
  uint64_t start = (uint64_t)(uintptr_t)vm->stack;
  uint64_t end = start + vm->stack_size;
  return address >= start && address + size <= end;
}

static bool ConstexprPCodeResolveReadableAddress(PCodeVM* vm, uint64_t raw,
                                                 size_t size,
                                                 uint64_t* resolved) {
  if (ConstexprPCodeStackContains(vm, raw, size)) {
    *resolved = raw;
    return true;
  }
  return ConstexprPCodeNormalizeAddress(vm, raw, size, false, resolved);
}

static bool ConstexprPCodeThrowSitePC(PCodeVM* vm, uint64_t* throw_pc) {
  uint64_t sp = (uint64_t)vm->iregs[PCODE_SP_REG];
  uint64_t readable_sp = 0;
  if (ConstexprPCodeResolveReadableAddress(vm, sp, sizeof(*throw_pc),
                                           &readable_sp)) {
    memcpy(throw_pc, (void*)(uintptr_t)readable_sp, sizeof(*throw_pc));
    return true;
  }
  uint64_t ap = (uint64_t)vm->iregs[PCODE_AP_REG];
  if (ap != 0 &&
      ConstexprPCodeResolveReadableAddress(
          vm, ap + sizeof(uint64_t), sizeof(*throw_pc), &readable_sp)) {
    memcpy(throw_pc, (void*)(uintptr_t)readable_sp, sizeof(*throw_pc));
    return true;
  }
  return false;
}

static PCodeVMStatus ConstexprPCodeBeginUnwind(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  uint64_t throw_pc = 0;
  if (!ConstexprPCodeThrowSitePC(vm, &throw_pc)) {
    return kPCodeVMStatusInvalidRead;
  }
  return ConstexprPCodeUnwindStep(
      vm, runtime, throw_pc, (uint64_t)vm->iregs[PCODE_AP_REG],
      (uint64_t)vm->iregs[PCODE_FP_REG], throw_pc, throw_pc);
}

static PCodeVMStatus ConstexprPCodeInstallException(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime,
    ConstexprPCodeExceptionKind kind, uint64_t value,
    uint64_t typeinfo_address, uint64_t destructor_address) {
  if (runtime->has_exception && !runtime->handling_exception) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  if (runtime->has_exception) {
    ConstexprPCodeSavedException* saved = malloc(sizeof(*saved));
    if (saved == NULL) {
      return kPCodeVMStatusAllocationFailure;
    }
    *saved = (ConstexprPCodeSavedException){
        .typeinfo = runtime->exception_typeinfo,
        .destructor = runtime->exception_destructor,
        .direct = runtime->exception_direct,
        .i8 = runtime->exception_i8,
        .f4 = runtime->exception_f4,
        .f8 = runtime->exception_f8,
        .storage = runtime->exception_storage,
        .storage_size = runtime->exception_storage_size,
        .base_offset = runtime->exception_base_offset,
        .kind = runtime->exception_kind,
        .handling = runtime->handling_exception,
        .handler_depth = runtime->exception_handler_depth,
    };
    VectorAppend(&runtime->exception_stack, saved);
  } else {
    if (runtime->exception_storage != NULL) {
      PCodeVMUnregisterMemoryRegion(vm, runtime->exception_storage);
    }
    free(runtime->exception_storage);
  }
  runtime->exception_storage = NULL;
  runtime->exception_storage_size = 0;
  runtime->exception_direct = 0;
  runtime->exception_i8 = 0;
  runtime->exception_f4 = 0;
  runtime->exception_f8 = 0;
  runtime->exception_kind = kind;
  runtime->exception_typeinfo = typeinfo_address;
  runtime->exception_destructor = destructor_address;
  runtime->exception_base_offset = 0;
  runtime->has_exception = true;
  runtime->handling_exception = false;
  runtime->exception_handler_depth = 0;
  runtime->rethrown_exception = false;
  runtime->resume.active = false;
  if (kind == kConstexprPCodeExceptionDirect) {
    const ConstexprPCodeTypeInfo* typeinfo =
        (const ConstexprPCodeTypeInfo*)(uintptr_t)typeinfo_address;
    runtime->exception_direct = value;
    if (typeinfo != NULL && typeinfo->object_is_class &&
        typeinfo->object_size > 0) {
      uint64_t source = 0;
      if (!ConstexprPCodeResolveReadableAddress(
              vm, value, (size_t)typeinfo->object_size, &source)) {
        ConstexprPCodeClearException(vm, runtime);
        return kPCodeVMStatusInvalidRead;
      }
      runtime->exception_storage =
          malloc((size_t)typeinfo->object_size);
      if (runtime->exception_storage == NULL) {
        ConstexprPCodeClearException(vm, runtime);
        return kPCodeVMStatusAllocationFailure;
      }
      runtime->exception_storage_size = (size_t)typeinfo->object_size;
      memcpy(runtime->exception_storage, (void*)(uintptr_t)source,
             runtime->exception_storage_size);
      if (!PCodeVMRegisterMemoryRegion(
              vm, runtime->exception_storage,
              runtime->exception_storage_size, true)) {
        free(runtime->exception_storage);
        runtime->exception_storage = NULL;
        runtime->exception_storage_size = 0;
        ConstexprPCodeClearException(vm, runtime);
        return kPCodeVMStatusAllocationFailure;
      }
      runtime->exception_direct =
          (uint64_t)(uintptr_t)runtime->exception_storage;
    }
  } else if (kind == kConstexprPCodeExceptionI8) {
    runtime->exception_i8 = (int64_t)value;
  } else if (kind == kConstexprPCodeExceptionF4) {
    uint32_t bits = (uint32_t)value;
    memcpy(&runtime->exception_f4, &bits, sizeof(bits));
  } else {
    memcpy(&runtime->exception_f8, &value, sizeof(value));
  }
  return ConstexprPCodeBeginUnwind(vm, runtime);
}

static PCodeVMStatus ConstexprPCodeEscapeThrow(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime,
    ConstexprPCodeExceptionKind kind) {
  // Built during code generation, so every argument is a full width slot; the
  // single precision value is the exception because it is pushed as a float.
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t value = ConstexprPCodeNextArgument(
      &args, kind == kConstexprPCodeExceptionF4 ? sizeof(float)
                                               : sizeof(uint64_t));
  uint64_t typeinfo = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  if (kind == kConstexprPCodeExceptionDirect && value == 0 &&
      typeinfo == 0) {
    if (!runtime->has_exception || !runtime->handling_exception) {
      return kPCodeVMStatusInvalidConstantOperation;
    }
    runtime->handling_exception = false;
    runtime->rethrown_exception = true;
    runtime->exception_base_offset = 0;
    return ConstexprPCodeBeginUnwind(vm, runtime);
  }
  return ConstexprPCodeInstallException(vm, runtime, kind, value, typeinfo, 0);
}

static uint64_t ConstexprPCodeCurrentExceptionPointer(
    ConstexprPCodeRuntime* runtime) {
  uint64_t pointer = runtime->exception_direct;
  if (runtime->exception_storage != NULL) {
    pointer = (uint64_t)(uintptr_t)runtime->exception_storage;
  }
  return pointer + (uint64_t)runtime->exception_base_offset;
}

// An exception_ptr holds its handle's position in `exception_handles` plus
// one rather than a host address, so that it fits a 32-bit target's pointer.
static ConstexprPCodeExceptionHandle* ConstexprPCodeFindExceptionHandle(
    ConstexprPCodeRuntime* runtime, uint64_t token, size_t* index) {
  if (token == 0 || token > runtime->exception_handles.length) {
    return NULL;
  }
  if (index != NULL) {
    *index = (size_t)(token - 1);
  }
  return runtime->exception_handles.value.p[token - 1];
}

static PCodeVMStatus ConstexprPCodeExceptionPtrCurrent(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  if (!runtime->has_exception) {
    if (runtime->outer_exception_state) {
      return kPCodeVMStatusInvalidConstantOperation;
    }
    vm->iregs[PCODE_INT_RETURN_REG] = 0;
    return kPCodeVMStatusRunning;
  }
  ConstexprPCodeExceptionHandle* handle = calloc(1, sizeof(*handle));
  if (handle == NULL) {
    return kPCodeVMStatusAllocationFailure;
  }
  handle->exception = (ConstexprPCodeSavedException){
      .typeinfo = runtime->exception_typeinfo,
      .destructor = runtime->exception_destructor,
      .direct = runtime->exception_direct,
      .i8 = runtime->exception_i8,
      .f4 = runtime->exception_f4,
      .f8 = runtime->exception_f8,
      .storage_size = runtime->exception_storage_size,
      .base_offset = runtime->exception_base_offset,
      .kind = runtime->exception_kind,
  };
  if (runtime->exception_storage_size != 0) {
    handle->exception.storage = malloc(runtime->exception_storage_size);
    if (handle->exception.storage == NULL) {
      free(handle);
      return kPCodeVMStatusAllocationFailure;
    }
    memcpy(handle->exception.storage, runtime->exception_storage,
           runtime->exception_storage_size);
    if (runtime->exception_direct >=
            (uint64_t)(uintptr_t)runtime->exception_storage &&
        runtime->exception_direct <
            (uint64_t)(uintptr_t)runtime->exception_storage +
                runtime->exception_storage_size) {
      handle->exception.direct =
          (uint64_t)(uintptr_t)handle->exception.storage +
          (runtime->exception_direct -
           (uint64_t)(uintptr_t)runtime->exception_storage);
    }
  }
  handle->references = 1;
  VectorAppend(&runtime->exception_handles, handle);
  vm->iregs[PCODE_INT_RETURN_REG] =
      (int64_t)runtime->exception_handles.length;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeExceptionPtrRetainRelease(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime, bool retain) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t address = ConstexprPCodeNextPointerArgument(&args);
  if (address == 0) {
    return kPCodeVMStatusRunning;
  }
  size_t index = 0;
  ConstexprPCodeExceptionHandle* handle =
      ConstexprPCodeFindExceptionHandle(runtime, address, &index);
  if (handle == NULL || handle->references == 0) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  if (retain) {
    handle->references++;
    return kPCodeVMStatusRunning;
  }
  handle->references--;
  if (handle->references == 0) {
    if (handle->exception.destructor != 0) {
      return kPCodeVMStatusInvalidConstantOperation;
    }
    free(handle->exception.storage);
    free(handle);
    runtime->exception_handles.value.p[index] = NULL;
  }
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeExceptionPtrRethrow(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t address = ConstexprPCodeNextPointerArgument(&args);
  ConstexprPCodeExceptionHandle* handle =
      ConstexprPCodeFindExceptionHandle(runtime, address, NULL);
  if (handle == NULL || handle->references == 0 ||
      (runtime->has_exception && !runtime->handling_exception)) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  if (runtime->has_exception) {
    ConstexprPCodeSavedException* saved = malloc(sizeof(*saved));
    if (saved == NULL) {
      return kPCodeVMStatusAllocationFailure;
    }
    *saved = (ConstexprPCodeSavedException){
        .typeinfo = runtime->exception_typeinfo,
        .destructor = runtime->exception_destructor,
        .direct = runtime->exception_direct,
        .i8 = runtime->exception_i8,
        .f4 = runtime->exception_f4,
        .f8 = runtime->exception_f8,
        .storage = runtime->exception_storage,
        .storage_size = runtime->exception_storage_size,
        .base_offset = runtime->exception_base_offset,
        .kind = runtime->exception_kind,
        .handling = runtime->handling_exception,
        .handler_depth = runtime->exception_handler_depth,
    };
    VectorAppend(&runtime->exception_stack, saved);
  }
  runtime->exception_storage = NULL;
  runtime->exception_storage_size = handle->exception.storage_size;
  if (handle->exception.storage_size != 0) {
    runtime->exception_storage = malloc(handle->exception.storage_size);
    if (runtime->exception_storage == NULL) {
      return kPCodeVMStatusAllocationFailure;
    }
    memcpy(runtime->exception_storage, handle->exception.storage,
           handle->exception.storage_size);
    if (!PCodeVMRegisterMemoryRegion(
            vm, runtime->exception_storage, runtime->exception_storage_size,
            true)) {
      free(runtime->exception_storage);
      runtime->exception_storage = NULL;
      runtime->exception_storage_size = 0;
      return kPCodeVMStatusAllocationFailure;
    }
  }
  runtime->exception_typeinfo = handle->exception.typeinfo;
  runtime->exception_destructor = handle->exception.destructor;
  runtime->exception_direct = handle->exception.direct;
  if (handle->exception.storage != NULL &&
      handle->exception.direct >=
          (uint64_t)(uintptr_t)handle->exception.storage &&
      handle->exception.direct <
          (uint64_t)(uintptr_t)handle->exception.storage +
              handle->exception.storage_size) {
    runtime->exception_direct =
        (uint64_t)(uintptr_t)runtime->exception_storage +
        (handle->exception.direct -
         (uint64_t)(uintptr_t)handle->exception.storage);
  }
  runtime->exception_i8 = handle->exception.i8;
  runtime->exception_f4 = handle->exception.f4;
  runtime->exception_f8 = handle->exception.f8;
  runtime->exception_base_offset = handle->exception.base_offset;
  runtime->exception_kind = handle->exception.kind;
  runtime->has_exception = true;
  runtime->handling_exception = false;
  runtime->exception_handler_depth = 0;
  runtime->ending_exception = false;
  runtime->rethrown_exception = false;
  runtime->resume.active = false;
  return ConstexprPCodeBeginUnwind(vm, runtime);
}

static PCodeVMStatus ConstexprPCodeUncaughtExceptions(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  if (runtime->outer_exception_state) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  int64_t count =
      runtime->has_exception && !runtime->handling_exception ? 1 : 0;
  for (size_t i = 0; i < runtime->exception_stack.length; i++) {
    ConstexprPCodeSavedException* saved =
        runtime->exception_stack.value.p[i];
    if (saved != NULL && !saved->handling) {
      count++;
    }
  }
  vm->iregs[PCODE_INT_RETURN_REG] = count;
  return kPCodeVMStatusRunning;
}

static void ConstexprPCodeClearException(PCodeVM* vm,
                                         ConstexprPCodeRuntime* runtime) {
  if (runtime->exception_storage != NULL) {
    PCodeVMUnregisterMemoryRegion(vm, runtime->exception_storage);
    free(runtime->exception_storage);
  }
  runtime->exception_storage = NULL;
  runtime->exception_storage_size = 0;
  runtime->exception_typeinfo = 0;
  runtime->exception_destructor = 0;
  runtime->exception_direct = 0;
  runtime->exception_base_offset = 0;
  runtime->has_exception = false;
  runtime->handling_exception = false;
  runtime->exception_handler_depth = 0;
  runtime->ending_exception = false;
  runtime->rethrown_exception = false;
  runtime->resume.active = false;
  if (runtime->exception_stack.length != 0) {
    ConstexprPCodeSavedException* saved =
        VectorLast(&runtime->exception_stack);
    runtime->exception_stack.length--;
    runtime->exception_typeinfo = saved->typeinfo;
    runtime->exception_destructor = saved->destructor;
    runtime->exception_direct = saved->direct;
    runtime->exception_i8 = saved->i8;
    runtime->exception_f4 = saved->f4;
    runtime->exception_f8 = saved->f8;
    runtime->exception_storage = saved->storage;
    runtime->exception_storage_size = saved->storage_size;
    runtime->exception_base_offset = saved->base_offset;
    runtime->exception_kind = saved->kind;
    runtime->has_exception = true;
    runtime->handling_exception = saved->handling;
    runtime->exception_handler_depth = saved->handler_depth;
    free(saved);
  }
}

static void ConstexprPCodeDropSavedException(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeSavedException* saved = VectorLast(&runtime->exception_stack);
  runtime->exception_stack.length--;
  if (saved->storage != NULL) {
    PCodeVMUnregisterMemoryRegion(vm, saved->storage);
    free(saved->storage);
  }
  free(saved);
}

// A new exception leaving the handler of the one it replaced ends that
// handler, destroying the replaced exception unless another handler still
// holds it.  A rethrown exception leaves its own handler with no such effect.
static PCodeVMStatus ConstexprPCodeEndReplacedCatch(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  if (runtime->rethrown_exception) {
    runtime->rethrown_exception = false;
    return kPCodeVMStatusRunning;
  }
  if (runtime->exception_stack.length == 0) {
    return kPCodeVMStatusRunning;
  }
  ConstexprPCodeSavedException* saved = VectorLast(&runtime->exception_stack);
  if (!saved->handling) {
    return kPCodeVMStatusRunning;
  }
  if (saved->handler_depth > 1) {
    saved->handler_depth--;
    return kPCodeVMStatusRunning;
  }
  if (saved->destructor == 0) {
    ConstexprPCodeDropSavedException(vm, runtime);
    return kPCodeVMStatusRunning;
  }
  uint64_t object = saved->storage != NULL
                        ? (uint64_t)(uintptr_t)saved->storage
                        : saved->direct;
  uint64_t sp = (uint64_t)vm->iregs[PCODE_SP_REG] - 2 * sizeof(uint64_t);
  uint64_t normalized_sp = 0;
  if (!ConstexprPCodeNormalizeAddress(
          vm, sp, 2 * sizeof(uint64_t), true, &normalized_sp)) {
    return kPCodeVMStatusInvalidWrite;
  }
  memcpy((void*)(uintptr_t)(normalized_sp + sizeof(uint64_t)), &object,
         sizeof(object));
  uint64_t completion =
      (uint64_t)(uintptr_t)constexpr_pcode_end_catch_complete_stub;
  memcpy((void*)(uintptr_t)normalized_sp, &completion, sizeof(completion));
  vm->iregs[PCODE_SP_REG] = (int64_t)normalized_sp;
  PCodeVMForgetEndedStackLifetimes(vm);
  vm->iregs[PCODE_PC_REG] = (int64_t)saved->destructor;
  runtime->ending_replaced_exception = true;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeBeginEndCatch(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime, bool halt_after) {
  if (!halt_after && runtime->has_exception &&
      !runtime->handling_exception && !runtime->ending_exception) {
    return ConstexprPCodeEndReplacedCatch(vm, runtime);
  }
  if (!runtime->has_exception || !runtime->handling_exception) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  if (runtime->exception_handler_depth > 1) {
    runtime->exception_handler_depth--;
    return halt_after ? kPCodeVMStatusHalted : kPCodeVMStatusRunning;
  }
  if (runtime->exception_handler_depth != 1) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  if (runtime->exception_destructor == 0) {
    ConstexprPCodeClearException(vm, runtime);
    return halt_after ? kPCodeVMStatusHalted : kPCodeVMStatusRunning;
  }
  uint64_t object = runtime->exception_storage != NULL
                        ? (uint64_t)(uintptr_t)runtime->exception_storage
                        : runtime->exception_direct;
  uint64_t sp = (uint64_t)vm->iregs[PCODE_SP_REG] -
                2 * sizeof(uint64_t);
  uint64_t normalized_sp = 0;
  if (!ConstexprPCodeNormalizeAddress(
          vm, sp, 2 * sizeof(uint64_t), true, &normalized_sp)) {
    return kPCodeVMStatusInvalidWrite;
  }
  memcpy((void*)(uintptr_t)(normalized_sp + sizeof(uint64_t)), &object,
         sizeof(object));
  uint64_t completion =
      (uint64_t)(uintptr_t)constexpr_pcode_end_catch_complete_stub;
  memcpy((void*)(uintptr_t)normalized_sp, &completion, sizeof(completion));
  vm->iregs[PCODE_SP_REG] = (int64_t)normalized_sp;
  PCodeVMForgetEndedStackLifetimes(vm);
  vm->iregs[PCODE_PC_REG] = (int64_t)runtime->exception_destructor;
  runtime->handling_exception = false;
  runtime->ending_exception = true;
  runtime->halt_after_exception_destructor = halt_after;
  return kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeCompleteEndCatch(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  if (runtime->ending_replaced_exception) {
    runtime->ending_replaced_exception = false;
    vm->iregs[PCODE_SP_REG] += sizeof(uint64_t);
    ConstexprPCodeDropSavedException(vm, runtime);
    return kPCodeVMStatusRunning;
  }
  if (!runtime->has_exception || !runtime->ending_exception) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  bool halt_after = runtime->halt_after_exception_destructor;
  vm->iregs[PCODE_SP_REG] += sizeof(uint64_t);
  ConstexprPCodeClearException(vm, runtime);
  return halt_after ? kPCodeVMStatusHalted : kPCodeVMStatusRunning;
}

static PCodeVMStatus ConstexprPCodeEscapeConstexprThrow(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  ConstexprPCodeArguments args = ConstexprPCodeArgumentsFor(vm, runtime);
  uint64_t value = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t typeinfo = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  uint64_t destructor = ConstexprPCodeNextArgument(&args, sizeof(uint64_t));
  if (value == 0 && typeinfo == 0) {
    return ConstexprPCodeEscapeThrow(
        vm, runtime, kConstexprPCodeExceptionDirect);
  }
  return ConstexprPCodeInstallException(
      vm, runtime, kConstexprPCodeExceptionDirect, value, typeinfo,
      destructor);
}

static PCodeVMStatus ConstexprPCodeEscapeResume(
    PCodeVM* vm, ConstexprPCodeRuntime* runtime) {
  if (!runtime->has_exception || !runtime->resume.active) {
    return kPCodeVMStatusInvalidConstantOperation;
  }
  ConstexprPCodeExceptionResume resume = runtime->resume;
  runtime->resume.active = false;
  return ConstexprPCodeUnwindStep(
      vm, runtime, resume.pc, resume.ap, resume.fp, resume.scope_start,
      resume.scope_end);
}

static PCodeVMStatus ConstexprEscape(PCodeVM* vm, int32_t code, void* data) {
  ConstexprPCodeRuntime* runtime = data;
  switch (code) {
    case 4:
      if (runtime != NULL && runtime->has_exception &&
          runtime->handling_exception) {
        return ConstexprPCodeBeginEndCatch(vm, runtime, true);
      }
      return kPCodeVMStatusHalted;
    case kConstexprPCodeEscapeMalloc:
      return runtime != NULL ? ConstexprPCodeEscapeMalloc(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeFree:
      return runtime != NULL ? ConstexprPCodeEscapeFree(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeRealloc:
      return runtime != NULL ? ConstexprPCodeEscapeRealloc(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapePlacementNew:
      return runtime != NULL ? ConstexprPCodeEscapePlacementNew(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeStartLifetime:
      return runtime != NULL
                 ? ConstexprPCodeEscapeStartLifetime(vm, runtime)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeThrow:
      return runtime != NULL
                 ? ConstexprPCodeEscapeThrow(
                       vm, runtime, kConstexprPCodeExceptionDirect)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeThrowI8:
      return runtime != NULL
                 ? ConstexprPCodeEscapeThrow(
                       vm, runtime, kConstexprPCodeExceptionI8)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeThrowF4:
      return runtime != NULL
                 ? ConstexprPCodeEscapeThrow(
                       vm, runtime, kConstexprPCodeExceptionF4)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeThrowF8:
      return runtime != NULL
                 ? ConstexprPCodeEscapeThrow(
                       vm, runtime, kConstexprPCodeExceptionF8)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeCurrentExceptionInteger:
      if (runtime == NULL || !runtime->has_exception) {
        return kPCodeVMStatusInvalidConstantOperation;
      }
      vm->iregs[PCODE_INT_RETURN_REG] =
          runtime->exception_kind == kConstexprPCodeExceptionI8
              ? runtime->exception_i8
              : (int64_t)runtime->exception_direct;
      return kPCodeVMStatusRunning;
    case kConstexprPCodeEscapeCurrentExceptionF4:
      if (runtime == NULL ||
          runtime->exception_kind != kConstexprPCodeExceptionF4) {
        return kPCodeVMStatusInvalidConstantOperation;
      }
      vm->fregs[PCODE_FLOAT_RETURN_REG] = runtime->exception_f4;
      return kPCodeVMStatusRunning;
    case kConstexprPCodeEscapeCurrentExceptionF8:
      if (runtime == NULL ||
          runtime->exception_kind != kConstexprPCodeExceptionF8) {
        return kPCodeVMStatusInvalidConstantOperation;
      }
      vm->dregs[PCODE_DOUBLE_RETURN_REG] = runtime->exception_f8;
      return kPCodeVMStatusRunning;
    case kConstexprPCodeEscapeCurrentExceptionPointer:
      if (runtime == NULL || !runtime->has_exception) {
        return kPCodeVMStatusInvalidConstantOperation;
      }
      vm->iregs[PCODE_INT_RETURN_REG] =
          (int64_t)ConstexprPCodeCurrentExceptionPointer(runtime);
      return kPCodeVMStatusRunning;
    case kConstexprPCodeEscapeCurrentExceptionAddress:
      if (runtime == NULL || !runtime->has_exception) {
        return kPCodeVMStatusInvalidConstantOperation;
      }
      if (runtime->exception_kind == kConstexprPCodeExceptionI8) {
        vm->iregs[PCODE_INT_RETURN_REG] =
            (int64_t)(uintptr_t)&runtime->exception_i8;
      } else if (runtime->exception_kind == kConstexprPCodeExceptionF4) {
        vm->iregs[PCODE_INT_RETURN_REG] =
            (int64_t)(uintptr_t)&runtime->exception_f4;
      } else if (runtime->exception_kind == kConstexprPCodeExceptionF8) {
        vm->iregs[PCODE_INT_RETURN_REG] =
            (int64_t)(uintptr_t)&runtime->exception_f8;
      } else {
        vm->iregs[PCODE_INT_RETURN_REG] =
            (int64_t)(uintptr_t)&runtime->exception_direct;
      }
      return kPCodeVMStatusRunning;
    case kConstexprPCodeEscapeResume:
      return runtime != NULL ? ConstexprPCodeEscapeResume(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeConstexprThrow:
      return runtime != NULL
                 ? ConstexprPCodeEscapeConstexprThrow(vm, runtime)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeEndCatch:
      return runtime != NULL
                 ? ConstexprPCodeBeginEndCatch(vm, runtime, false)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeEndCatchComplete:
      return runtime != NULL
                 ? ConstexprPCodeCompleteEndCatch(vm, runtime)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeExceptionPtrCurrent:
      return runtime != NULL
                 ? ConstexprPCodeExceptionPtrCurrent(vm, runtime)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeExceptionPtrRetain:
      return runtime != NULL
                 ? ConstexprPCodeExceptionPtrRetainRelease(vm, runtime, true)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeExceptionPtrRelease:
      return runtime != NULL
                 ? ConstexprPCodeExceptionPtrRetainRelease(vm, runtime, false)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeExceptionPtrRethrow:
      return runtime != NULL
                 ? ConstexprPCodeExceptionPtrRethrow(vm, runtime)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeUncaughtExceptions:
      return runtime != NULL
                 ? ConstexprPCodeUncaughtExceptions(vm, runtime)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeMemcpy:
      return runtime != NULL ? ConstexprPCodeEscapeMemcpy(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdAdd:
      return runtime != NULL
                 ? ConstexprPCodeEscapeLdBinary(vm, runtime, FPAdd)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdSub:
      return runtime != NULL
                 ? ConstexprPCodeEscapeLdBinary(vm, runtime, FPSub)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdMul:
      return runtime != NULL
                 ? ConstexprPCodeEscapeLdBinary(vm, runtime, FPMul)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdDiv:
      return runtime != NULL
                 ? ConstexprPCodeEscapeLdBinary(vm, runtime, FPDiv)
                 : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdNeg:
      return runtime != NULL ? ConstexprPCodeEscapeLdNeg(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdCmp:
      return runtime != NULL ? ConstexprPCodeEscapeLdCmp(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdFromF32:
      return runtime != NULL ? ConstexprPCodeEscapeLdFromF32(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdFromF64:
      return runtime != NULL ? ConstexprPCodeEscapeLdFromF64(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdFromI64:
      return runtime != NULL ? ConstexprPCodeEscapeLdFromI64(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdToF32:
      return runtime != NULL ? ConstexprPCodeEscapeLdToF32(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdToF64:
      return runtime != NULL ? ConstexprPCodeEscapeLdToF64(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdToI64:
      return runtime != NULL ? ConstexprPCodeEscapeLdToI64(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdFromU64:
      return runtime != NULL ? ConstexprPCodeEscapeLdFromU64(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeLdToU64:
      return runtime != NULL ? ConstexprPCodeEscapeLdToU64(vm, runtime)
                             : kPCodeVMStatusUndefinedEscape;
    case kConstexprPCodeEscapeInvalidConstantOperation:
      return kPCodeVMStatusInvalidConstantOperation;
    default:
      return kPCodeVMStatusUndefinedEscape;
  }
}

static ASTNode* IdentityConstexprThunkClone(ASTNode* node, void* data) {
  (void)data;
  return node;
}

typedef struct {
  ConstEvalContext* ctx;
  ASTNode* expression;
  // A thunk compiles the whole expression, so the evaluator's bindings of the
  // automatic variables it names never reach it.
  bool bindings_reachable;
  bool has_unbound_automatic;
} ConstexprThunkBindingCheck;

static bool CheckConstexprThunkBindings(ASTNode* node, void* data, int child_id,
                                        VisitorMode mode) {
  (void)child_id;
  ConstexprThunkBindingCheck* check = data;
  if (mode != kVisitPreChildren || node == NULL ||
      check->has_unbound_automatic || node->op != AST_OP(identifier)) {
    return true;
  }
  for (ASTNode* parent = node->parent; parent != NULL;
       parent = parent->parent) {
    if (parent == check->expression) {
      break;
    }
    if ((parent->flags & kASTLambdaExpression) != 0) {
      return true;
    }
  }
  Symbol* symbol = ((IdentifierASTNode*)node)->symbol;
  if (symbol != NULL &&
      (symbol->flags.is_argument ||
       StorageIs(symbol->storage, STO(auto) | STO(register)) ||
       (symbol->flags.is_local && !symbol->flags.invented &&
        !symbol->flags.is_temp &&
        !StorageIs(symbol->storage, STO(static) | STO(thread) | STO(extern) |
                                        STO(typedef)) &&
        (symbol->type == NULL || !TypeIsFunction(symbol->type)))) &&
      !symbol->flags.value_set &&
      (!check->bindings_reachable ||
       !ConstexprHasBinding(check->ctx, symbol))) {
    check->has_unbound_automatic = true;
  }
  return true;
}

static bool ConstexprExpressionHasNoUnboundAutomatic(
    ConstEvalContext* ctx, ASTNode* expression, bool bindings_reachable) {
  ConstexprThunkBindingCheck check = {
      .ctx = ctx,
      .expression = expression,
      .bindings_reachable = bindings_reachable,
      .has_unbound_automatic = false,
  };
  ASTNodeVisit(expression, CheckConstexprThunkBindings, 0, &check);
  return !check.has_unbound_automatic;
}

static bool ConstexprExpressionCanUseThunk(ConstEvalContext* ctx,
                                           ASTNode* expression) {
  return ConstexprExpressionHasNoUnboundAutomatic(ctx, expression,
                                                  /*bindings_reachable=*/true);
}

static TypeRecord* NewConstexprExpressionThunk(ASTNode* expression) {
  static uint64_t next_thunk_id;
  if (expression == NULL || expression->type == NULL) {
    return NULL;
  }
  if (pcode_thunk_cache_initialized) {
    for (size_t i = 0; i < pcode_thunk_cache.length; i++) {
      ConstexprPCodeThunkCacheEntry* entry = pcode_thunk_cache.value.p[i];
      if (entry != NULL && entry->expression == expression) {
        return entry->function;
      }
    }
  }
  char name[64];
  snprintf(name, sizeof(name), "__davecc_constexpr_thunk_%llu",
           (unsigned long long)next_thunk_id++);
  TypeRecord* function = NewFunctionTypeRecord();
  TypeRecordChain(function, TypeRecordCopy(expression->type));
  Symbol* symbol = NewSymbol(name, function, STO(static));
  symbol->flags.is_defined = true;
  symbol->flags.is_inline_defn = true;
  function->info.function.symbol = symbol;
  function->info.function.definition = true;
  function->info.function.is_inline = true;
  function->info.function.is_constexpr = true;

  ASTNode* cloned = ASTNodeClone(expression, IdentityConstexprThunkClone, NULL,
                                 NULL);
  if (cloned == NULL) {
    return NULL;
  }
  ASTNode* return_statement = NewCombinedStatementASTNode(
      AST_OP(return), cloned, NULL, expression->location);
  return_statement->flags |= kASTAnalyzed;
  Vector* statements = NewVector();
  VectorAppend(statements, return_statement);
  function->info.function.body =
      NewCompoundStatementASTNode(statements, expression->location);
  function->info.function.body->flags |= kASTAnalyzed;
  VectorAppend(&compiler->orphan_function_symbols, symbol);
  if (!pcode_thunk_cache_initialized) {
    VectorInit(&pcode_thunk_cache);
    pcode_thunk_cache_initialized = true;
  }
  ConstexprPCodeThunkCacheEntry* entry = malloc(sizeof(*entry));
  if (entry != NULL) {
    *entry = (ConstexprPCodeThunkCacheEntry){
        .expression = expression,
        .function = function,
    };
    VectorAppend(&pcode_thunk_cache, entry);
  }
  return function;
}

static bool RunConstexprExpressionThunk(
    ConstEvalContext* ctx, ASTNode* expression, int64_t* integer_result,
    double* floating_result, ConstexprObject** object_result,
    ConstexprValue* address_result,
    ConstexprPCodeFailureKind* failure_kind, const char** reason) {
  *failure_kind = kConstexprPCodeFailureUnsupported;
  if (!ConstexprExpressionHasNoUnboundAutomatic(
          ctx, expression, /*bindings_reachable=*/false)) {
    *reason = "constexpr pcode thunk names an automatic variable";
    return false;
  }
  TypeRecord* thunk = NewConstexprExpressionThunk(expression);
  if (thunk == NULL || thunk->info.function.symbol == NULL) {
    *reason = "could not build constexpr pcode expression thunk";
    return false;
  }
  ASTNode* callee =
      NewIdentifierASTNode(thunk->info.function.symbol, expression->location);
  ASTNode* call = NewVectorASTNode(AST_OP(call), TypeRecordCopy(thunk->next),
                                   expression->location, callee, NewVector());
  call->flags |= kASTAnalyzed;
  bool ok = RunRealPCodeCall(ctx, call, thunk, integer_result, floating_result,
                             object_result, address_result, failure_kind,
                             reason);
  ASTNodeDelete(call);
  return ok;
}

bool ConstexprPCodeEvaluateCallAsInteger(ConstEvalContext* ctx, ASTNode* node,
                                         int64_t* result) {
  const char* reason = NULL;
  if (!ConstexprExpressionCanUseThunk(ctx, node)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has an unbound automatic variable");
  }
  if (!ConstexprPCodeValidateCall(node, &reason)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported, reason);
  }
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  // A function returning a reference leaves the address of the referent (not
  // the referent's value) in the integer return register.  Reading it as the
  // integer result would leak that address, so evaluate the call as an address
  // and dereference it to obtain the referred-to integer.
  if (callee != NULL && callee->type != NULL && callee->type->next != NULL &&
      TypeIsReference(callee->type->next)) {
    ConstexprValue value = {0};
    if (ConstexprPCodeEvaluateCallAsAddress(ctx, node, &value) &&
        ConstexprValueAsInteger(value, result)) {
      return ConstexprPCodeSuccess(ctx);
    }
    // The referent may be p-code static data, which has no AST address;
    // RunRealPCodeCall reads such a referent itself.
  }
  ConstexprPCodeFailureKind failure_kind =
      kConstexprPCodeFailureUnsupported;
  bool ok = RunRealPCodeCall(ctx, node, callee->type, result, NULL, NULL, NULL,
                             &failure_kind, &reason);
  if (!ok &&
      (compiler->constexpr_eval_mode == kConstexprEvalAuto ||
       compiler->constexpr_eval_mode == kConstexprEvalAudit ||
       (compiler->constexpr_eval_mode == kConstexprEvalPCode &&
        (compiler->current_function == NULL ||
         compiler->constant_evaluation_required_depth > 0)))) {
    ok = RunConstexprExpressionThunk(ctx, node, result, NULL, NULL, NULL,
                                     &failure_kind, &reason);
  }
  return ok ? ConstexprPCodeSuccess(ctx)
            : ConstexprPCodeFailure(ctx, failure_kind, reason);
}

bool ConstexprPCodeEvaluateCallAsFloating(ConstEvalContext* ctx, ASTNode* node,
                                          double* result) {
  const char* reason = NULL;
  if (!ConstexprExpressionCanUseThunk(ctx, node)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has an unbound automatic variable");
  }
  if (!ConstexprPCodeValidateCall(node, &reason)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported, reason);
  }
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  // See ConstexprPCodeEvaluateCallAsInteger: a reference return yields the
  // referent's address in the return register; dereference it instead of
  // reinterpreting the address bits as a floating-point value.
  if (callee != NULL && callee->type != NULL && callee->type->next != NULL &&
      TypeIsReference(callee->type->next)) {
    ConstexprValue value = {0};
    if (!ConstexprPCodeEvaluateCallAsAddress(ctx, node, &value)) {
      return false;
    }
    if (!ConstexprValueAsFloating(value, result)) {
      return ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "could not decode constexpr pcode reference result");
    }
    return ConstexprPCodeSuccess(ctx);
  }
  ConstexprPCodeFailureKind failure_kind =
      kConstexprPCodeFailureUnsupported;
  TypeRecord* return_type =
      callee != NULL && callee->type != NULL ? callee->type->next : NULL;
  if (TypeIsIntegral(return_type)) {
    int64_t integer = 0;
    bool ok = RunRealPCodeCall(ctx, node, callee->type, &integer, NULL, NULL,
                               NULL, &failure_kind, &reason);
    if (!ok) {
      ok = RunConstexprExpressionThunk(ctx, node, &integer, NULL, NULL, NULL,
                                       &failure_kind, &reason);
    }
    if (ok) {
      *result = TypeIsUnsigned(return_type) ? (double)(uint64_t)integer
                                            : (double)integer;
    }
    return ok ? ConstexprPCodeSuccess(ctx)
              : ConstexprPCodeFailure(ctx, failure_kind, reason);
  }
  if (return_type == NULL) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has no function definition");
  }
  bool ok = RunRealPCodeCall(ctx, node, callee->type, NULL, result, NULL, NULL,
                             &failure_kind, &reason);
  if (!ok) {
    ok = RunConstexprExpressionThunk(ctx, node, NULL, result, NULL, NULL,
                                     &failure_kind, &reason);
  }
  return ok ? ConstexprPCodeSuccess(ctx)
            : ConstexprPCodeFailure(ctx, failure_kind, reason);
}

bool ConstexprPCodeEvaluateCall(ConstEvalContext* ctx, ASTNode* node) {
  const char* reason = NULL;
  if (!ConstexprExpressionCanUseThunk(ctx, node)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has an unbound automatic variable");
  }
  if (!ConstexprPCodeValidateCall(node, &reason)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported, reason);
  }
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  if (callee == NULL || callee->type == NULL) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has no function definition");
  }
  if (callee->type->info.function.is_constructor &&
      callee->type->info.function.prototype.length != 0) {
    Symbol* this_parameter =
        callee->type->info.function.prototype.value.p[0];
    TypeRecord* object_type =
        this_parameter != NULL ? this_parameter->type : NULL;
    if (TypeIsPointer(object_type)) {
      object_type = object_type->next;
    }
    ConstexprObject* object = NULL;
    bool ok = TypeIsStructOrUnion(object_type) &&
              ConstexprPCodeEvaluateConstructorObject(ctx, object_type, node,
                                                     &object);
    DeletePCodeConstexprObject(object);
    return ok;
  }
  ConstexprPCodeFailureKind failure_kind =
      kConstexprPCodeFailureUnsupported;
  bool ok = RunRealPCodeCall(ctx, node, callee->type, NULL, NULL, NULL, NULL,
                             &failure_kind, &reason);
  if (!ok) {
    ok = RunConstexprExpressionThunk(ctx, node, NULL, NULL, NULL, NULL,
                                     &failure_kind, &reason);
  }
  return ok ? ConstexprPCodeSuccess(ctx)
            : ConstexprPCodeFailure(ctx, failure_kind, reason);
}

bool ConstexprPCodeEvaluateCallObjectResult(ConstEvalContext* ctx,
                                            ASTNode* node,
                                            ConstexprObject** result) {
  const char* reason = NULL;
  if (!ConstexprExpressionCanUseThunk(ctx, node)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has an unbound automatic variable");
  }
  if (!ConstexprPCodeValidateCall(node, &reason)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported, reason);
  }
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  if (callee == NULL || callee->type == NULL ||
      !TypeIsStructOrUnion(callee->type->next)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call does not return an object");
  }
  ConstexprPCodeFailureKind failure_kind =
      kConstexprPCodeFailureUnsupported;
  bool ok = RunRealPCodeCall(ctx, node, callee->type, NULL, NULL, result, NULL,
                             &failure_kind, &reason);
  if (!ok) {
    ok = RunConstexprExpressionThunk(ctx, node, NULL, NULL, result, NULL,
                                     &failure_kind, &reason);
  }
  return ok ? ConstexprPCodeSuccess(ctx)
            : ConstexprPCodeFailure(ctx, failure_kind, reason);
}

bool ConstexprPCodeEvaluateCallAsAddress(ConstEvalContext* ctx, ASTNode* node,
                                         ConstexprValue* result) {
  const char* reason = NULL;
  if (result != NULL) {
    *result = (ConstexprValue){0};
  }
  if (!ConstexprExpressionCanUseThunk(ctx, node)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call has an unbound automatic variable");
  }
  if (!ConstexprPCodeValidateCall(node, &reason)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported, reason);
  }
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  if (callee == NULL || callee->type == NULL || callee->type->next == NULL ||
      (!TypeIsPointer(callee->type->next) &&
       !TypeIsReference(callee->type->next))) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode call does not return an address");
  }
  ConstexprPCodeFailureKind failure_kind =
      kConstexprPCodeFailureUnsupported;
  bool ok = RunRealPCodeCall(ctx, node, callee->type, NULL, NULL, NULL, result,
                             &failure_kind, &reason);
  if (!ok && compiler->constexpr_eval_mode == kConstexprEvalPCode &&
      (compiler->current_function == NULL ||
       compiler->constant_evaluation_required_depth > 0)) {
    ok = RunConstexprExpressionThunk(ctx, node, NULL, NULL, NULL, result,
                                     &failure_kind, &reason);
  }
  return ok ? ConstexprPCodeSuccess(ctx)
            : ConstexprPCodeFailure(ctx, failure_kind, reason);
}

static bool ConstexprPCodeEvaluateConstructorObject(ConstEvalContext* ctx,
                                                    TypeRecord* object_type,
                                                    ASTNode* node,
                                                    ConstexprObject** result) {
  const char* reason = NULL;
  if (!ConstexprExpressionCanUseThunk(ctx, node)) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode constructor has an unbound automatic variable");
  }
  ASTNode* receiver = NULL;
  Symbol* callee = PCodeConstexprFunctionDefinition(
      PCodeConstexprCallSymbol(node));
  if (callee == NULL &&
      compiler->constexpr_eval_mode == kConstexprEvalPCode) {
    callee = PCodeConstexprFunctionDefinition(
        ConstexprRawConstructorCallSymbol(node, &receiver));
  }
  if (callee == NULL &&
      compiler->constexpr_eval_mode == kConstexprEvalPCode &&
      node != NULL && node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    callee = PCodeConstexprFunctionDefinition(
        ConstexprConstructorForObjectType(
            object_type, call->children != NULL ? call->children->length : 0));
  }
  if (callee == NULL || callee->type == NULL) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode constructor has no body");
  }
  if (!callee->type->info.function.is_constexpr) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "pcode constructor is not constexpr");
  }
  if (!callee->type->info.function.is_constructor ||
      callee->type->info.function.is_destructor) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "pcode call target is not a constructor");
  }
  ValidationState state = {.reason = "ok", .ok = true};
  ASTNodeVisit(callee->type->info.function.body, ValidateASTNode, 0, &state);
  if (!state.ok) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported, state.reason);
  }
  ConstexprPCodeFailureKind failure_kind =
      kConstexprPCodeFailureUnsupported;
  bool ok = RunRealPCodeConstructor(ctx, object_type, node, callee->type,
                                    result, &failure_kind, &reason);
  return ok ? ConstexprPCodeSuccess(ctx)
            : ConstexprPCodeFailure(ctx, failure_kind, reason);
}

bool ConstexprPCodeEvaluateCallAsObject(ConstEvalContext* ctx, ASTNode* node) {
  ConstexprObject* object = NULL;
  bool ok = ConstexprPCodeEvaluateCallObjectResult(ctx, node, &object);
  if (!ok) {
    ASTNode* receiver = NULL;
    Symbol* constructor = ConstexprRawConstructorCallSymbol(node, &receiver);
    TypeRecord* object_type = receiver != NULL ? receiver->type : NULL;
    if (constructor == NULL) {
      constructor = PCodeConstexprFunctionDefinition(
          PCodeConstexprCallSymbol(node));
    }
    if (constructor != NULL && constructor->type != NULL &&
        constructor->type->info.function.is_constructor &&
        constructor->type->info.function.prototype.length != 0) {
      Symbol* this_parameter =
          constructor->type->info.function.prototype.value.p[0];
      if (this_parameter != NULL) {
        object_type = this_parameter->type;
      }
    }
    if (constructor != NULL && TypeIsPointer(object_type)) {
      object_type = object_type->next;
    }
    if (constructor != NULL && TypeIsStructOrUnion(object_type)) {
      ok = ConstexprPCodeEvaluateConstructorObject(ctx, object_type, node,
                                                   &object);
    }
  }
  DeletePCodeConstexprObject(object);
  return ok;
}

static ConstexprValue* NewPCodeConstexprValueSlot(void) {
  ConstexprValue* slot = malloc(sizeof(ConstexprValue));
  if (slot != NULL) {
    *slot = (ConstexprValue){0};
  }
  return slot;
}

static size_t PCodeConstexprObjectSlotCount(TypeRecord* type) {
  if (type != NULL && TypeIsFixedArray(type)) {
    size_t count = type->info.array.size.fixed;
    if (count == 0 && type->next != NULL && type->next->size != 0) {
      count = type->size / type->next->size;
    }
    return count;
  }
  return ConstexprObjectSlotCount(type);
}

static size_t PCodeConstexprMemberSlotIndex(Struct* str, StructMember* member) {
  return str->is_union ? 0 : ConstexprMemberStorageIndex(str, member);
}

static void DeletePCodeConstexprObject(ConstexprObject* object) {
  if (object == NULL) {
    return;
  }
  for (size_t i = 0; i < object->slots.length; i++) {
    ConstexprValue* slot = object->slots.value.p[i];
    if (slot != NULL && slot->is_object) {
      DeletePCodeConstexprObject(slot->object);
    }
    free(slot);
  }
  VectorDestruct(&object->slots);
  free(object);
}

void ConstexprPCodeDeleteObject(ConstexprObject* object) {
  DeletePCodeConstexprObject(object);
}

static ConstexprObject* NewPCodeConstexprObject(TypeRecord* type) {
  ConstexprObject* object = malloc(sizeof(ConstexprObject));
  if (object == NULL) {
    return NULL;
  }
  object->type = type;
  object->active_union_member = NULL;
  object->lifetime_ended = false;
  object->destroyed = false;
  object->complete_object = object;
  object->complete_offset = 0;
  VectorInit(&object->slots);
  size_t slots = PCodeConstexprObjectSlotCount(type);
  for (size_t i = 0; i < slots; i++) {
    ConstexprValue* slot = NewPCodeConstexprValueSlot();
    if (slot == NULL) {
      DeletePCodeConstexprObject(object);
      return NULL;
    }
    VectorAppend(&object->slots, slot);
  }
  return object;
}

static ConstexprValue* PCodeConstexprObjectSlot(ConstexprObject* object,
                                                size_t index) {
  if (object == NULL || index >= object->slots.length) {
    return NULL;
  }
  return object->slots.value.p[index];
}

static ConstexprValue* PCodeConstexprSlotForOffset(TypeRecord* type,
                                                   ConstexprObject* object,
                                                   size_t offset) {
  if (type == NULL || object == NULL) {
    return NULL;
  }
  if (TypeIsFixedArray(type)) {
    size_t elem_size = type->next != NULL ? type->next->size : 0;
    if (elem_size == 0) {
      return NULL;
    }
    size_t index = offset / elem_size;
    size_t elem_offset = offset % elem_size;
    ConstexprValue* slot = PCodeConstexprObjectSlot(object, index);
    if (slot == NULL) {
      return NULL;
    }
    if (elem_offset == 0 || !slot->is_object) {
      return elem_offset == 0 ? slot : NULL;
    }
    return PCodeConstexprSlotForOffset(type->next, slot->object, elem_offset);
  }
  if (TypeIsStructOrUnion(type) && type->info.struct_info != NULL) {
    Struct* str = type->info.struct_info;
    for (size_t i = 0; i < str->members.length; i++) {
      StructMember* member = str->members.value.p[i];
      if (member == NULL || member->symbol == NULL || member->is_static ||
          member->is_member_function ||
          StorageIs(member->symbol->storage, STO(typedef))) {
        continue;
      }
      size_t member_size = member->symbol->type != NULL
                               ? member->symbol->type->size
                               : 0;
      if (offset < member->byte_offset ||
          offset >= member->byte_offset + member_size) {
        continue;
      }
      ConstexprValue* slot = PCodeConstexprObjectSlot(
          object, PCodeConstexprMemberSlotIndex(str, member));
      size_t member_offset = offset - member->byte_offset;
      if (slot == NULL) {
        return NULL;
      }
      if (member_offset == 0 || !slot->is_object) {
        return member_offset == 0 ? slot : NULL;
      }
      return PCodeConstexprSlotForOffset(member->symbol->type, slot->object,
                                         member_offset);
    }
    for (size_t i = 0; i < str->bases.length; i++) {
      CXXBaseSpecifier* base = str->bases.value.p[i];
      if (base == NULL || base->is_virtual || base->type == NULL ||
          !ConstexprClassHasData(base->type) || offset < base->byte_offset ||
          offset >= base->byte_offset + base->type->size) {
        continue;
      }
      ConstexprValue* slot = PCodeConstexprObjectSlot(
          object, ConstexprBaseStorageIndex(str, i));
      return slot != NULL && slot->is_object
                 ? PCodeConstexprSlotForOffset(base->type, slot->object,
                                               offset - base->byte_offset)
                 : NULL;
    }
    if (str->bases.length != 0 || str->virtual_bases.length != 0) {
      return NULL;
    }
  }
  return offset == 0 ? PCodeConstexprObjectSlot(object, 0) : NULL;
}

static bool PCodeEvaluatePointerInitializer(ASTNode* expr, int64_t* result) {
  if (expr == NULL || result == NULL) {
    return false;
  }
  if (expr->op == AST_OP(string)) {
    ConstantASTNode* string = (ConstantASTNode*)expr;
    if (string->value.string == NULL) {
      return false;
    }
    *result = (int64_t)(uintptr_t)string->value.string->value;
    return true;
  }
  String source_string;
  if (PCodeSourceBuiltinStringValue(expr, &source_string)) {
    size_t size = source_string.length + 1;
    char* memory = malloc(size);
    if (memory == NULL) {
      StringDestruct(&source_string);
      return false;
    }
    memcpy(memory, source_string.value, size);
    StringDestruct(&source_string);
    *result = (int64_t)(uintptr_t)memory;
    return true;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  bool ok = expr->op == AST_OP(call)
                ? ConstexprPCodeEvaluateCallAsInteger(&ctx, expr, result)
                : EvaluateIntegerExpressionInContext(&ctx, expr, result);
  ConstEvalContextDestruct(&ctx);
  return ok;
}

static bool PCodeEvaluateScalarInitializer(ConstEvalContext* ctx,
                                           TypeRecord* type,
                                           ASTNode* initializer,
                                           ConstexprValue* result) {
  ASTNode* expr = ConstexprInitializerExpression(initializer);
  if (expr == NULL || result == NULL) {
    return false;
  }
  if (TypeIsFloatingPoint(type)) {
    double fvalue;
    ConstEvalContext ctx;
    ConstEvalContextInit(&ctx);
    bool ok = expr->op == AST_OP(call)
                  ? ConstexprPCodeEvaluateCallAsFloating(&ctx, expr, &fvalue)
                  : EvaluateFloatingPointExpressionInContext(&ctx, expr,
                                                             &fvalue);
    ConstEvalContextDestruct(&ctx);
    if (!ok) {
      return false;
    }
    *result = (ConstexprValue){
        .is_floating = true,
        .ivalue = (int64_t)fvalue,
        .fvalue = fvalue,
    };
    return true;
  }
  if (TypeIsPointer(type)) {
    // A brace element is evaluated before the initializer is analyzed, so
    // `{&Get<8, int>}` still names the primary template rather than the
    // specialization the member's function-pointer type selects.
    CXXTryResolveFunctionAddressNode(expr, type);
    if (ConstexprEvaluateAddressValue(ctx, expr, result)) {
      return true;
    }
  }
  if (TypeIsIntegral(type) || TypeIsPointer(type)) {
    int64_t ivalue;
    bool ok = TypeIsPointer(type)
                  ? PCodeEvaluatePointerInitializer(expr, &ivalue)
                  : false;
    if (!ok) {
      ConstEvalContext ctx;
      ConstEvalContextInit(&ctx);
      ok = expr->op == AST_OP(call)
               ? ConstexprPCodeEvaluateCallAsInteger(&ctx, expr, &ivalue)
               : EvaluateIntegerExpressionInContext(&ctx, expr, &ivalue);
      ConstEvalContextDestruct(&ctx);
    }
    if (!ok) {
      return false;
    }
    *result = (ConstexprValue){
        .is_floating = false,
        .ivalue = ivalue,
        .fvalue = (double)ivalue,
    };
    return true;
  }
  return false;
}

static bool BuildPCodeConstexprObject(ConstEvalContext* ctx, TypeRecord* type,
                                      ASTNode* initializer,
                                      ConstexprObject** result);

static ASTNode* PCodeAggregateInitializer(ASTNode* initializer) {
  while (initializer != NULL) {
    if (initializer->op == AST_OP(init)) {
      initializer = ((BinaryASTNode*)initializer)->right;
    } else if (initializer->op == AST_OP(expr_init)) {
      initializer = ((ExpressionInitializerASTNode*)initializer)->expr;
    } else if (initializer->op == AST_OP(designated_init)) {
      initializer = ((DesignatedInitializerASTNode*)initializer)->init;
    } else if (initializer->op == AST_OP(compound_literal)) {
      initializer = ((CompoundLiteralASTNode*)initializer)->initializer;
    } else {
      break;
    }
  }
  return initializer;
}

static bool PCodeStoreInitializer(ConstEvalContext* ctx, TypeRecord* type,
                                  ASTNode* initializer,
                                  ConstexprValue* slot) {
  if (type == NULL || initializer == NULL || slot == NULL) {
    return false;
  }
  if (TypeIsFixedArray(type) || TypeIsStructOrUnion(type)) {
    ConstexprObject* object = NULL;
    ASTNode* expr = ConstexprInitializerExpression(initializer);
    bool ok = expr != NULL && expr->op == AST_OP(call) &&
              (ConstexprPCodeEvaluateCallObjectResult(ctx, expr, &object) ||
               ConstexprPCodeEvaluateConstructorObject(ctx, type, expr,
                                                       &object));
    if (!ok) {
      ok = BuildPCodeConstexprObject(ctx, type, initializer, &object);
    }
    if (!ok) {
      return false;
    }
    *slot = (ConstexprValue){
        .is_object = true,
        .object = object,
    };
    return true;
  }
  if (TypeIsReference(type)) {
    ConstexprValue address = {0};
    Symbol* target = NULL;
    size_t offset = 0;
    bool bound = ConstexprEvaluateReferenceBinding(
        ctx, ConstexprInitializerExpression(initializer), type, &address);
    if (!bound ||
        (!ConstexprAddressIsFunction(&address) &&
         !ConstexprStaticAddressTarget(&address, &target, &offset))) {
      return ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "constexpr pcode reference member is not bound to a static object");
    }
    *slot = address;
    return true;
  }
  return PCodeEvaluateScalarInitializer(ctx, type, initializer, slot);
}

static StructMember* PCodeDesignatorMember(TypeRecord* type,
                                           Designator* designator) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL || designator == NULL ||
      designator->designator_type != kDesignatorStruct) {
    return NULL;
  }
  if (designator->is_resolved_member) {
    return designator->value.struct_member;
  }
  if (designator->value.struct_member_name == NULL) {
    return NULL;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* candidate = str->members.value.p[i];
    if (candidate != NULL && candidate->symbol != NULL &&
        StringEqual(designator->value.struct_member_name,
                    candidate->symbol->name.value)) {
      return candidate;
    }
  }
  return NULL;
}

static bool PCodeStructDeclaresMember(Struct* str, StructMember* member) {
  for (size_t i = 0; i < str->members.length; i++) {
    if (str->members.value.p[i] == member) {
      return true;
    }
  }
  return false;
}

// The non-virtual base of |str| through which |member| is inherited.
static bool PCodeBaseIndexDeclaringMember(Struct* str, StructMember* member,
                                          size_t* base_index) {
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    Struct* base_str = base != NULL && !base->is_virtual &&
                               TypeIsStructOrUnion(base->type)
                           ? base->type->info.struct_info
                           : NULL;
    size_t ignored = 0;
    if (base_str != NULL &&
        (PCodeStructDeclaresMember(base_str, member) ||
         PCodeBaseIndexDeclaringMember(base_str, member, &ignored))) {
      *base_index = i;
      return true;
    }
  }
  return false;
}

static bool PCodeDesignatedBaseIndex(TypeRecord* type, Designator* designator,
                                     size_t* base_index) {
  if (!TypeIsStructOrUnion(type) || type->info.struct_info == NULL) {
    return false;
  }
  Struct* str = type->info.struct_info;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base != NULL && !base->is_virtual &&
        (base == designator->value.base ||
         (designator->value.base == NULL && designator->type != NULL &&
          TypeEqual(base->type, designator->type)))) {
      *base_index = i;
      return true;
    }
  }
  return false;
}

// Stores |initializer| into the subobject named by designators[index...],
// creating the aggregate objects the chain passes through.
static bool PCodeStoreDesignatedInitializer(ConstEvalContext* ctx,
                                            TypeRecord* type,
                                            ConstexprObject* object,
                                            Vector* designators, size_t index,
                                            ASTNode* initializer) {
  if (type == NULL || object == NULL || designators == NULL ||
      index >= designators->length) {
    return false;
  }
  Designator* designator = designators->value.p[index];
  if (designator == NULL) {
    return false;
  }
  size_t first;
  size_t last;
  TypeRecord* slot_type;
  StructMember* union_member = NULL;
  if (designator->designator_type == kDesignatorArray) {
    if (!TypeIsFixedArray(type) || designator->value.array_index < 0 ||
        designator->array_index_end < designator->value.array_index) {
      return false;
    }
    first = (size_t)designator->value.array_index;
    last = (size_t)designator->array_index_end;
    slot_type = type->next;
  } else if (designator->designator_type == kDesignatorBase) {
    size_t base_index = 0;
    if (!PCodeDesignatedBaseIndex(type, designator, &base_index)) {
      return false;
    }
    Struct* str = type->info.struct_info;
    CXXBaseSpecifier* base = str->bases.value.p[base_index];
    first = last = ConstexprBaseStorageIndex(str, base_index);
    slot_type = base->type;
  } else {
    StructMember* member = PCodeDesignatorMember(type, designator);
    if (member == NULL || member->symbol == NULL) {
      return false;
    }
    Struct* str = type->info.struct_info;
    size_t base_index = 0;
    if (!PCodeStructDeclaresMember(str, member)) {
      // A member of a base, named without the base: store into that base.
      if (!PCodeBaseIndexDeclaringMember(str, member, &base_index)) {
        return false;
      }
      CXXBaseSpecifier* base = str->bases.value.p[base_index];
      ConstexprValue* slot = PCodeConstexprObjectSlot(
          object, ConstexprBaseStorageIndex(str, base_index));
      if (slot == NULL) {
        return false;
      }
      if (!slot->is_object || slot->object == NULL) {
        ConstexprObject* subobject = NewPCodeConstexprObject(base->type);
        if (subobject == NULL) {
          return false;
        }
        *slot = (ConstexprValue){.is_object = true, .object = subobject};
      }
      return PCodeStoreDesignatedInitializer(ctx, base->type, slot->object,
                                             designators, index, initializer);
    }
    first = last = PCodeConstexprMemberSlotIndex(str, member);
    slot_type = member->symbol->type;
    union_member = str->is_union ? member : NULL;
  }
  if (slot_type == NULL) {
    return false;
  }
  for (size_t i = first; i <= last; i++) {
    ConstexprValue* slot = PCodeConstexprObjectSlot(object, i);
    if (slot == NULL) {
      return false;
    }
    if (union_member != NULL && object->active_union_member != union_member) {
      if (slot->is_object) {
        DeletePCodeConstexprObject(slot->object);
      }
      *slot = (ConstexprValue){0};
      object->active_union_member = union_member;
    }
    if (index + 1 == designators->length) {
      if (!PCodeStoreInitializer(ctx, slot_type, initializer, slot)) {
        return false;
      }
    } else {
      if (!TypeIsFixedArray(slot_type) && !TypeIsStructOrUnion(slot_type)) {
        return false;
      }
      if (!slot->is_object || slot->object == NULL) {
        ConstexprObject* subobject = NewPCodeConstexprObject(slot_type);
        if (subobject == NULL) {
          return false;
        }
        *slot = (ConstexprValue){.is_object = true, .object = subobject};
      }
      if (!PCodeStoreDesignatedInitializer(ctx, slot_type, slot->object,
                                           designators, index + 1,
                                           initializer)) {
        return false;
      }
    }
    slot->lifetime_ended = false;
  }
  return true;
}

static bool PCodeValueInitializeSlot(ConstEvalContext* ctx, TypeRecord* type,
                                     ConstexprValue* slot);

static bool BuildPCodeArrayObject(ConstEvalContext* ctx, TypeRecord* type,
                                  ASTNode* initializer,
                                  ConstexprObject* object) {
  ASTNode* expression = ConstexprInitializerExpression(initializer);
  if (expression != NULL &&
      (expression->op == AST_OP(string) ||
       expression->op == AST_OP(string_wide)) &&
      type != NULL && type->next != NULL &&
      TypeIsIntegral(type->next) && type->next->size > 0) {
    String* value = ((ConstantASTNode*)expression)->value.string;
    if (value != NULL) {
      size_t element_size = (size_t)type->next->size;
      size_t length = value->length / element_size;
      if (object->slots.length == 0) {
        for (size_t i = 0; i <= length; i++) {
          ConstexprValue* slot = NewPCodeConstexprValueSlot();
          if (slot == NULL) {
            return false;
          }
          VectorAppend(&object->slots, slot);
        }
      }
      for (size_t i = 0; i < object->slots.length; i++) {
        ConstexprValue* slot = PCodeConstexprObjectSlot(object, i);
        if (slot == NULL) {
          ConstexprPCodeFailure(
              ctx, kConstexprPCodeFailureUnsupported,
              "constexpr pcode string array has no object slot");
          return false;
        }
        uint64_t element = 0;
        for (size_t b = 0; i < length && b < element_size && b < 8; b++) {
          element |= (uint64_t)(unsigned char)value->value[i * element_size + b]
                     << (8 * b);
        }
        slot->ivalue = (int64_t)element;
        slot->fvalue = (double)slot->ivalue;
      }
      return true;
    }
  }
  if (initializer == NULL || initializer->op != AST_OP(braced_init)) {
    ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode array initializer is not a braced list");
    return false;
  }
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
  bool sparse_lifetime_initializer =
      (initializer->flags & kASTConstexprLifetimeInitializer) != 0;
  if (sparse_lifetime_initializer) {
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* slot = PCodeConstexprObjectSlot(object, i);
      if (slot != NULL) {
        slot->lifetime_ended = true;
      }
    }
  }
  size_t slot_count = object->slots.length;
  BitSet initialized;
  BitSetInit(&initialized);
  bool ok = true;
  size_t next_index = 0;
  for (size_t i = 0; ok && i < braced->initializers->length; i++) {
    ASTNode* entry = braced->initializers->value.p[i];
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      // Brace elision leaves one entry per scalar, such as `[0].n = 1`.
      DesignatedInitializerASTNode* designated =
          (DesignatedInitializerASTNode*)entry;
      Designator* first = designated->designators != NULL &&
                                  designated->designators->length != 0
                              ? designated->designators->value.p[0]
                              : NULL;
      if (first == NULL || first->designator_type != kDesignatorArray ||
          !PCodeStoreDesignatedInitializer(ctx, type, object,
                                           designated->designators, 0,
                                           designated->init)) {
        ConstexprPCodeFailure(
            ctx, kConstexprPCodeFailureUnsupported,
            "constexpr pcode could not store designated array element");
        ok = false;
        break;
      }
      for (size_t k = (size_t)first->value.array_index;
           k <= (size_t)first->array_index_end && k < slot_count; k++) {
        BitSetInsert(&initialized, k);
      }
      next_index = (size_t)first->array_index_end + 1;
      continue;
    }
    size_t slot_index = next_index;
    ConstexprValue* slot = PCodeConstexprObjectSlot(object, slot_index);
    if (slot == NULL) {
      ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "constexpr pcode array initializer has too many elements");
      ok = false;
      break;
    }
    if (!PCodeStoreInitializer(ctx, type->next, entry, slot)) {
      ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "constexpr pcode could not store array initializer element");
      ok = false;
      break;
    }
    slot->lifetime_ended = false;
    BitSetInsert(&initialized, slot_index);
    next_index = slot_index + 1;
  }
  for (size_t i = 0; ok && !sparse_lifetime_initializer && i < slot_count;
       i++) {
    if (BitSetContains(&initialized, i)) {
      continue;
    }
    ConstexprValue* slot = PCodeConstexprObjectSlot(object, i);
    if (slot != NULL && !slot->is_object &&
        (TypeIsFixedArray(type->next) || TypeIsStructOrUnion(type->next))) {
      ConstexprObject* element = NewPCodeConstexprObject(type->next);
      if (element == NULL) {
        ok = false;
        break;
      }
      *slot = (ConstexprValue){.is_object = true, .object = element};
    }
    if (!PCodeValueInitializeSlot(ctx, type->next, slot)) {
      ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "constexpr pcode could not value-initialize array element");
      ok = false;
    }
  }
  BitSetDestruct(&initialized);
  return ok;
}

static bool PCodeDataMember(StructMember* member) {
  return member != NULL && member->symbol != NULL && !member->is_static &&
         !member->is_member_function && !member->is_using_declaration &&
         !StorageIs(member->symbol->storage, STO(typedef));
}

// The k-th element of positional aggregate initialization: the bases, then
// the data members.
static bool PCodePositionalElement(Struct* str, size_t k, size_t* slot_index,
                                   TypeRecord** slot_type) {
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual) {
      continue;
    }
    if (k-- == 0) {
      *slot_index = ConstexprBaseStorageIndex(str, i);
      *slot_type = base->type;
      return true;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (!PCodeDataMember(member)) {
      continue;
    }
    if (k-- == 0) {
      *slot_index = PCodeConstexprMemberSlotIndex(str, member);
      *slot_type = member->symbol->type;
      return true;
    }
  }
  return false;
}

// The slot of |type| that a designator chain starting with |designator|
// initializes (part of).
static bool PCodeDesignatedTopSlot(TypeRecord* type, Designator* designator,
                                   size_t* slot_index) {
  Struct* str = type->info.struct_info;
  size_t base_index = 0;
  if (designator->designator_type == kDesignatorBase) {
    if (!PCodeDesignatedBaseIndex(type, designator, &base_index)) {
      return false;
    }
    *slot_index = ConstexprBaseStorageIndex(str, base_index);
    return true;
  }
  StructMember* member = PCodeDesignatorMember(type, designator);
  if (member == NULL) {
    return false;
  }
  if (PCodeStructDeclaresMember(str, member)) {
    *slot_index = PCodeConstexprMemberSlotIndex(str, member);
    return true;
  }
  if (!PCodeBaseIndexDeclaringMember(str, member, &base_index)) {
    return false;
  }
  *slot_index = ConstexprBaseStorageIndex(str, base_index);
  return true;
}

static bool PCodeInitializeOmittedSubobjects(ConstEvalContext* ctx,
                                             TypeRecord* type,
                                             ConstexprObject* object,
                                             const BitSet* initialized);

// Default-constructs the non-aggregate class in |slot|.
static bool PCodeDefaultConstructSlot(ConstEvalContext* ctx, TypeRecord* type,
                                      ConstexprValue* slot) {
  Symbol* callee = PCodeConstexprFunctionDefinition(
      ConstexprConstructorForObjectType(type, 0));
  if (callee == NULL || callee->type == NULL ||
      !callee->type->info.function.is_constexpr ||
      !callee->type->info.function.is_constructor ||
      callee->type->info.function.body == NULL) {
    return false;
  }
  ValidationState state = {.reason = "ok", .ok = true};
  ASTNodeVisit(callee->type->info.function.body, ValidateASTNode, 0, &state);
  if (!state.ok) {
    return false;
  }
  ASTNode* call = NewVectorASTNode(AST_OP(call), NULL,
                                   SOURCE_LOCATION_MISSING, NULL, NewVector());
  ConstexprObject* object = NULL;
  ConstexprPCodeFailureKind failure_kind = kConstexprPCodeFailureUnsupported;
  const char* reason = NULL;
  bool ok = RunRealPCodeConstructor(ctx, type, call, callee->type, &object,
                                    &failure_kind, &reason);
  ASTNodeDelete(call);
  if (!ok) {
    return false;
  }
  if (slot->is_object) {
    DeletePCodeConstexprObject(slot->object);
  }
  *slot = (ConstexprValue){.is_object = true, .object = object};
  return true;
}

// Initializes |slot| from an empty initializer list.  Only aggregates with
// default member initializers, and classes with a non-trivial default
// constructor, differ from the zeroed slot.
static bool PCodeValueInitializeSlot(ConstEvalContext* ctx, TypeRecord* type,
                                     ConstexprValue* slot) {
  if (slot == NULL) {
    return false;
  }
  if (!ConstexprValueInitializationRunsCode(type)) {
    return true;
  }
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  if (str != NULL && !str->is_union && !str->is_aggregate) {
    return PCodeDefaultConstructSlot(ctx, type, slot);
  }
  if (!TypeIsFixedArray(type) && (str == NULL || str->is_union)) {
    return false;
  }
  if (!slot->is_object || slot->object == NULL) {
    ConstexprObject* subobject = NewPCodeConstexprObject(type);
    if (subobject == NULL) {
      return false;
    }
    *slot = (ConstexprValue){.is_object = true, .object = subobject};
  }
  if (TypeIsFixedArray(type)) {
    for (size_t i = 0; i < slot->object->slots.length; i++) {
      if (!PCodeValueInitializeSlot(ctx, type->next,
                                    PCodeConstexprObjectSlot(slot->object, i))) {
        return false;
      }
    }
    return true;
  }
  return PCodeInitializeOmittedSubobjects(ctx, type, slot->object, NULL);
}

// Initializes the bases and members of |object| that |initialized| (when
// given) does not mark: from their default member initializers, or from an
// empty initializer list ([dcl.init.aggr]/5).
static bool PCodeInitializeOmittedSubobjects(ConstEvalContext* ctx,
                                             TypeRecord* type,
                                             ConstexprObject* object,
                                             const BitSet* initialized) {
  Struct* str = type->info.struct_info;
  if (str->virtual_bases.length != 0) {
    return false;
  }
  size_t slot_count = object->slots.length;
  for (size_t i = 0; i < str->bases.length; i++) {
    CXXBaseSpecifier* base = str->bases.value.p[i];
    if (base == NULL || base->is_virtual) {
      return false;
    }
    size_t index = ConstexprBaseStorageIndex(str, i);
    if (index < slot_count && initialized != NULL &&
        BitSetContains(initialized, index)) {
      continue;
    }
    ConstexprValue* slot = PCodeConstexprObjectSlot(object, index);
    if (slot == NULL) {
      return false;
    }
    if (!slot->is_object || slot->object == NULL) {
      ConstexprObject* subobject = NewPCodeConstexprObject(base->type);
      if (subobject == NULL) {
        return false;
      }
      *slot = (ConstexprValue){.is_object = true, .object = subobject};
    }
    if (!PCodeValueInitializeSlot(ctx, base->type, slot)) {
      return false;
    }
  }
  for (size_t i = 0; i < str->members.length; i++) {
    StructMember* member = str->members.value.p[i];
    if (!PCodeDataMember(member)) {
      continue;
    }
    size_t index = PCodeConstexprMemberSlotIndex(str, member);
    if (index < slot_count && initialized != NULL &&
        BitSetContains(initialized, index)) {
      continue;
    }
    ConstexprValue* slot = PCodeConstexprObjectSlot(object, index);
    if (member->default_initializer != NULL) {
      if (!PCodeStoreInitializer(ctx, member->symbol->type,
                                 member->default_initializer, slot)) {
        return false;
      }
    } else if (!PCodeValueInitializeSlot(ctx, member->symbol->type, slot)) {
      return false;
    }
  }
  return true;
}

static bool PCodeStoreElidedInitializer(ConstEvalContext* ctx,
                                        TypeRecord* type, Vector* entries,
                                        size_t* next, ConstexprValue* slot);

// A braced list for a non-aggregate class names constructor arguments, not
// member values; only a designated list (a materialized constant image) or
// a lifetime image built by the evaluator is stored member-wise.
static bool PCodeBracedInitNeedsConstructor(TypeRecord* type,
                                            ASTNode* initializer) {
  if (type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL || initializer == NULL ||
      initializer->op != AST_OP(braced_init) ||
      (initializer->flags & kASTConstexprLifetimeInitializer) != 0) {
    return false;
  }
  Struct* str = type->info.struct_info;
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
  if (str->is_aggregate || str->is_union || braced->initializers == NULL ||
      braced->initializers->length == 0) {
    return false;
  }
  for (size_t i = 0; i < braced->initializers->length; i++) {
    ASTNode* entry = braced->initializers->value.p[i];
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      return false;
    }
  }
  return true;
}

static bool BuildPCodeStructObject(ConstEvalContext* ctx, TypeRecord* type,
                                   ASTNode* initializer,
                                   ConstexprObject* object) {
  if (initializer == NULL || initializer->op != AST_OP(braced_init) ||
      type == NULL || !TypeIsStructOrUnion(type) ||
      type->info.struct_info == NULL) {
    return false;
  }
  BracedInitializerASTNode* braced = (BracedInitializerASTNode*)initializer;
  Struct* str = type->info.struct_info;
  if (CompilerIsCXX() && PCodeBracedInitNeedsConstructor(type, initializer)) {
    return false;
  }
  if (str->is_union) {
    if (braced->initializers->length == 0) {
      return true;
    }
    if (braced->initializers->length != 1) {
      return false;
    }
    ASTNode* entry = braced->initializers->value.p[0];
    StructMember* selected = NULL;
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      DesignatedInitializerASTNode* designated =
          (DesignatedInitializerASTNode*)entry;
      if (designated->designators == NULL ||
          designated->designators->length != 1) {
        return false;
      }
      selected =
          PCodeDesignatorMember(type, designated->designators->value.p[0]);
      entry = designated->init;
    } else {
      for (size_t i = 0; i < str->members.length && selected == NULL; i++) {
        if (PCodeDataMember(str->members.value.p[i])) {
          selected = str->members.value.p[i];
        }
      }
    }
    if (selected == NULL || selected->symbol == NULL ||
        !PCodeStoreInitializer(ctx, selected->symbol->type, entry,
                               PCodeConstexprObjectSlot(object, 0))) {
      return false;
    }
    object->active_union_member = selected;
    return true;
  }
  size_t slot_count = object->slots.length;
  BitSet initialized;
  BitSetInit(&initialized);
  bool ok = true;
  size_t positional = 0;
  size_t next = 0;
  while (ok && next < braced->initializers->length) {
    ASTNode* entry = braced->initializers->value.p[next];
    size_t slot_index = 0;
    if (entry != NULL && entry->op == AST_OP(designated_init)) {
      DesignatedInitializerASTNode* designated =
          (DesignatedInitializerASTNode*)entry;
      ok = designated->designators != NULL &&
           designated->designators->length != 0 &&
           PCodeDesignatedTopSlot(type, designated->designators->value.p[0],
                                  &slot_index) &&
           PCodeStoreDesignatedInitializer(ctx, type, object,
                                           designated->designators, 0,
                                           designated->init);
      next++;
    } else {
      TypeRecord* slot_type = NULL;
      ok = PCodePositionalElement(str, positional++, &slot_index,
                                  &slot_type) &&
           PCodeStoreElidedInitializer(
               ctx, slot_type, braced->initializers, &next,
               PCodeConstexprObjectSlot(object, slot_index));
    }
    if (ok && slot_index < slot_count) {
      BitSetInsert(&initialized, slot_index);
    }
  }
  ok = ok && PCodeInitializeOmittedSubobjects(ctx, type, object, &initialized);
  BitSetDestruct(&initialized);
  return ok;
}

// Stores entries[*next...] into |slot|.  When the entry is not a braced list
// and does not itself initialize the whole aggregate |type|, its braces were
// elided: it and the entries after it initialize the aggregate's elements in
// order ([dcl.init.aggr]/16).
static bool PCodeStoreElidedInitializer(ConstEvalContext* ctx,
                                        TypeRecord* type, Vector* entries,
                                        size_t* next, ConstexprValue* slot) {
  if (slot == NULL || *next >= entries->length) {
    return false;
  }
  ASTNode* entry = entries->value.p[*next];
  ASTNode* expr = ConstexprInitializerExpression(entry);
  Struct* str = TypeIsStructOrUnion(type) ? type->info.struct_info : NULL;
  bool aggregate = TypeIsFixedArray(type) ||
                   (str != NULL && !str->is_union && str->is_aggregate);
  bool elided =
      aggregate && entry != NULL && entry->op != AST_OP(braced_init) &&
      entry->op != AST_OP(designated_init) && expr != NULL &&
      expr->op != AST_OP(string) && expr->op != AST_OP(string_wide) &&
      (expr->type == NULL || (!TypeIsFixedArray(expr->type) &&
                              !TypeIsStructOrUnion(expr->type)));
  if (!elided) {
    (*next)++;
    return PCodeStoreInitializer(ctx, type, entry, slot);
  }
  if (!slot->is_object || slot->object == NULL) {
    ConstexprObject* subobject = NewPCodeConstexprObject(type);
    if (subobject == NULL) {
      return false;
    }
    *slot = (ConstexprValue){.is_object = true, .object = subobject};
  }
  ConstexprObject* object = slot->object;
  if (TypeIsFixedArray(type)) {
    for (size_t i = 0; i < object->slots.length && *next < entries->length;
         i++) {
      ASTNode* element = entries->value.p[*next];
      if (element != NULL && element->op == AST_OP(designated_init)) {
        break;
      }
      if (!PCodeStoreElidedInitializer(ctx, type->next, entries, next,
                                       PCodeConstexprObjectSlot(object, i))) {
        return false;
      }
    }
    for (size_t i = 0; i < object->slots.length; i++) {
      ConstexprValue* element = PCodeConstexprObjectSlot(object, i);
      if (!element->is_object &&
          !PCodeValueInitializeSlot(ctx, type->next, element)) {
        return false;
      }
    }
    return true;
  }
  size_t slot_count = object->slots.length;
  BitSet initialized;
  BitSetInit(&initialized);
  bool ok = true;
  size_t slot_index = 0;
  TypeRecord* slot_type = NULL;
  for (size_t k = 0; ok && *next < entries->length &&
                     PCodePositionalElement(str, k, &slot_index, &slot_type);
       k++) {
    ASTNode* element = entries->value.p[*next];
    if (element != NULL && element->op == AST_OP(designated_init)) {
      break;
    }
    ok = PCodeStoreElidedInitializer(
        ctx, slot_type, entries, next,
        PCodeConstexprObjectSlot(object, slot_index));
    if (ok && slot_index < slot_count) {
      BitSetInsert(&initialized, slot_index);
    }
  }
  ok = ok && PCodeInitializeOmittedSubobjects(ctx, type, object, &initialized);
  BitSetDestruct(&initialized);
  return ok;
}

static bool BuildPCodeConstexprObject(ConstEvalContext* ctx, TypeRecord* type,
                                      ASTNode* initializer,
                                      ConstexprObject** result) {
  initializer = PCodeAggregateInitializer(initializer);
  if (type == NULL || initializer == NULL || result == NULL) {
    ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode object initializer is incomplete");
    return false;
  }
  ConstexprObject* object = NewPCodeConstexprObject(type);
  if (object == NULL) {
    ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode could not allocate object model");
    return false;
  }
  bool ok = false;
  ASTNode* single = NULL;
  if (TypeIsStructOrUnion(type) && initializer->op == AST_OP(braced_init)) {
    Vector* entries = ((BracedInitializerASTNode*)initializer)->initializers;
    if (entries != NULL && entries->length == 1 &&
        entries->value.p[0] != NULL &&
        ((ASTNode*)entries->value.p[0])->op != AST_OP(designated_init) &&
        ((ASTNode*)entries->value.p[0])->op != AST_OP(braced_init)) {
      single = ConstexprInitializerExpression(entries->value.p[0]);
    }
  }
  TypeRecord* single_type = single != NULL ? single->type : NULL;
  if (single != NULL && single->op == AST_OP(call)) {
    ASTNode* callee = ((VectorASTNode*)single)->left;
    TypeRecord* callee_type = callee != NULL ? callee->type : NULL;
    if (callee_type != NULL && TypeIsPointer(callee_type)) {
      callee_type = callee_type->next;
    }
    if (callee_type != NULL && TypeIsFunction(callee_type)) {
      if (callee_type->info.function.is_constructor) {
        // `T{args}` lowered to a constructor call is built by the
        // constructor path, not copied from a T-valued expression.
        single_type = NULL;
      } else if (single_type == NULL) {
        single_type = callee_type->next;
      }
    }
  }
  if (single_type != NULL && TypeIsStructOrUnion(single_type) &&
      TypeEqualIgnoringTopLevelQualifierMask(single_type, type,
                                             kQualConst | kQualVolatile)) {
    // [dcl.init.list]/3.2: `T{e}` with `e` of type T initializes from `e`
    // rather than aggregate-initializing T's first member with it.
    DeletePCodeConstexprObject(object);
    ConstexprValue slot = {0};
    if (!PCodeStoreInitializer(ctx, type, single, &slot) || !slot.is_object) {
      return false;
    }
    *result = slot.object;
    return true;
  }
  if (CompilerIsCXX() && PCodeBracedInitNeedsConstructor(type, initializer)) {
    // [dcl.init.list]/3.7: a non-aggregate class is initialized by the
    // constructor overload resolution selects for the list elements.
    // Lowering consumes the list, so lower a clone of the live AST.
    static int brace_ctor_depth = 0;
    DeletePCodeConstexprObject(object);
    if (brace_ctor_depth >= 8) {
      return false;
    }
    brace_ctor_depth++;
    ASTNode* source = ASTNodeClone(initializer, IdentityCloneNode, NULL, NULL);
    ASTNode* constructed = LowerCXXBracedClassInitToConstructor(source, type);
    if (source != NULL && source->parent == NULL && source != constructed) {
      ASTNodeDelete(source);
    }
    if (constructed != NULL && constructed->op == AST_OP(comma)) {
      // `(T(&tmp, args), tmp)`: the constructor call builds the object.
      BinaryASTNode* comma = (BinaryASTNode*)constructed;
      constructed = comma->left != NULL && comma->left->op == AST_OP(call)
                        ? comma->left
                        : comma->right;
    }
    ConstexprObject* built = NULL;
    ok = constructed != NULL && constructed->op == AST_OP(call) &&
         (ConstexprPCodeEvaluateCallObjectResult(ctx, constructed, &built) ||
          ConstexprPCodeEvaluateConstructorObject(ctx, type, constructed,
                                                  &built));
    brace_ctor_depth--;
    if (!ok) {
      return false;
    }
    *result = built;
    return true;
  }
  if (TypeIsFixedArray(type)) {
    ok = BuildPCodeArrayObject(ctx, type, initializer, object);
  } else if (TypeIsStructOrUnion(type)) {
    ok = BuildPCodeStructObject(ctx, type, initializer, object);
  } else {
    ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode object type is not an aggregate");
  }
  if (!ok) {
    DeletePCodeConstexprObject(object);
    return false;
  }
  *result = object;
  return true;
}

bool ConstexprPCodeEvaluateObjectConstantForSymbol(ConstEvalContext* ctx,
                                                   Symbol* symbol,
                                                   ASTNode* initializer) {
  if (symbol == NULL || symbol->type == NULL || initializer == NULL ||
      (!TypeIsFixedArray(symbol->type) && !TypeIsStructOrUnion(symbol->type))) {
    return ConstexprPCodeFailure(
        ctx, kConstexprPCodeFailureUnsupported,
        "constexpr pcode object initializer has an invalid type");
  }
  ConstexprObject* object = NULL;
  bool ok =
      BuildPCodeConstexprObject(ctx, symbol->type, initializer, &object);
  if (!ok) {
    ASTNode* expr = ConstexprInitializerExpression(initializer);
    if (expr == NULL || !TypeIsStructOrUnion(symbol->type)) {
      return ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "constexpr pcode initializer has no object expression");
    }
    const char* reason = NULL;
    if (expr->op == AST_OP(call)) {
      ok = ConstexprPCodeEvaluateCallObjectResult(ctx, expr, &object) ||
           ConstexprPCodeEvaluateConstructorObject(ctx, symbol->type, expr,
                                                   &object);
    } else if (compiler->current_function == NULL ||
               compiler->constant_evaluation_required_depth > 0) {
      ConstexprPCodeFailureKind failure_kind =
          kConstexprPCodeFailureUnsupported;
      ok = RunConstexprExpressionThunk(ctx, expr, NULL, NULL, &object, NULL,
                                       &failure_kind, &reason);
      if (ok) {
        ConstexprPCodeSuccess(ctx);
      } else {
        ConstexprPCodeFailure(ctx, failure_kind, reason);
      }
    } else {
      ok = false;
      ConstexprPCodeFailure(
          ctx, kConstexprPCodeFailureUnsupported,
          "object expression is not manifestly constant-evaluated");
    }
    if (!ok) {
      return false;
    }
  }
  ConstexprPersistObjectAddresses(object);
  symbol->value.other = object;
  symbol->flags.value_set = true;
  return ConstexprPCodeSuccess(ctx);
}
