//
//  gvn.c
//  c_compiler
//
//  Created by David Allison on 12/20/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "gvn.h"
#include "compiler.h"
#include "type_compare.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <inttypes.h>

// Mix a cast's result type into its GVN key.  Casts of the same operand to
// types that differ only in signedness (e.g. `(int)-1` vs `(unsigned)-1`)
// must not share a value number: later users read signedness from
// `node->type` (see `IRComparisonIsUnsigned`), and a shared VN would make an
// unsigned cast look signed even when the cast instruction itself was left
// alone.
static uint64_t CastResultTypeKey(TypeRecord* type) {
  uint64_t hash = UINT64_C(0xcbf29ce484222325);
  int depth = 0;
  while (type != NULL && depth++ < 8) {
    hash ^= (uint64_t)type->declarator + 1;
    hash *= UINT64_C(0x100000001b3);
    hash ^= (uint64_t)type->type;
    hash *= UINT64_C(0x100000001b3);
    hash ^= (uint64_t)(uint32_t)type->size;
    hash *= UINT64_C(0x100000001b3);
    hash ^= (uint64_t)GetQualifiers(type);
    hash *= UINT64_C(0x100000001b3);
    if (TypeIsUnsigned(type)) {
      hash ^= UINT64_C(0x9e3779b97f4a7c15);
    }
    type = type->next;
  }
  return hash;
}

Value* NewValue(int64_t key, int32_t value_number, IRNode* inst) {
  Value* v = malloc(sizeof(Value));
  v->key = key;
  v->value_number = value_number;
  v->instruction = inst;
  return v;
}

void ValueDelete(Value* value) { free(value); }

Value* ValueCopy(Value* v) {
  return NewValue(v->key, v->value_number, v->instruction);
}

// The key for the hash table is the 64 bit integer representing the key
// for an instruction.  The hash value is just this key.
static size_t HashInstruction(void* value, HashTable* table, HashMode mode) {
  int64_t hash;
  switch (mode) {
    case kHashInsert:
      // Insert mode, value is a Value pointer.
      hash = ((Value*)value)->key;
      break;
    case kHashSearch:
      // Search mode, value is key to find.
      hash = (int64_t)value;
      break;
  }
  return hash;
}

// Hash table insertion for a Value.
static bool InsertValue(void* entry, void* value, void** parent) {
  Vector* buckets = entry;
  if (buckets == NULL) {
    // No bucket list, create a new one.
    buckets = NewVector();
    *parent = buckets;
  }

  // Append to bucket list.
  VectorAppend(buckets, value);
  return true;
}

// Hash table search function.  Passed pointer to vector of values.
static void* FindValue(void* entry, void* value) {
  Vector* buckets = entry;
  if (buckets == NULL) {
    return NULL;
  }
  int64_t key = (int64_t)value;
  for (size_t i = 0; i < buckets->length; i++) {
    Value* v = buckets->value.p[i];
    if (key == v->key) {
      return v;
    }
  }
  return NULL;
}

typedef struct {
  IRNode* inst;
  int32_t value_number;
} NumberedInstruction;

static size_t HashNumbered(void* value, HashTable* table, HashMode mode) {
  (void)table;
  IRNode* inst = mode == kHashInsert ? ((NumberedInstruction*)value)->inst
                                     : (IRNode*)value;
  return (size_t)((uintptr_t)inst >> 4);
}

static bool InsertNumbered(void* entry, void* value, void** parent) {
  Vector* buckets = entry;
  if (buckets == NULL) {
    buckets = NewVector();
    *parent = buckets;
  }
  NumberedInstruction* numbered = value;
  for (size_t i = 0; i < buckets->length; i++) {
    NumberedInstruction* existing = buckets->value.p[i];
    if (existing->inst == numbered->inst) {
      existing->value_number = numbered->value_number;
      free(numbered);
      return true;
    }
  }
  VectorAppend(buckets, numbered);
  return true;
}

static void* FindNumbered(void* entry, void* value) {
  Vector* buckets = entry;
  if (buckets == NULL) {
    return NULL;
  }
  IRNode* inst = value;
  for (size_t i = 0; i < buckets->length; i++) {
    NumberedInstruction* numbered = buckets->value.p[i];
    if (numbered->inst == inst) {
      return numbered;
    }
  }
  return NULL;
}

static void DeleteNumberedList(void* list, void* data) {
  (void)data;
  Vector* vec = list;
  for (size_t i = 0; i < vec->length; i++) {
    free(vec->value.p[i]);
  }
  VectorDelete(vec);
}

static void* CopyNumberedList(void* list) {
  Vector* from = list;
  Vector* to = NewVector();
  for (size_t i = 0; i < from->length; i++) {
    NumberedInstruction* src = from->value.p[i];
    NumberedInstruction* copy = malloc(sizeof(NumberedInstruction));
    *copy = *src;
    VectorAppend(to, copy);
  }
  return to;
}

static void RememberValueNumber(ValueSet* set, IRNode* inst,
                                int32_t value_number) {
  NumberedInstruction* numbered = malloc(sizeof(NumberedInstruction));
  numbered->inst = inst;
  numbered->value_number = value_number;
  HashTableInsert(&set->numbered, numbered);
}

void ValueSetInit(ValueSet* opt) {
  opt->next_value_number = 1;
  HashTableInit(&opt->values, "values", 111, HashInstruction, InsertValue,
                FindValue);
  HashTableInit(&opt->numbered, "numbered", 111, HashNumbered, InsertNumbered,
                FindNumbered);
}

ValueSet* NewValueSet() {
  ValueSet* opt = malloc(sizeof(ValueSet));
  ValueSetInit(opt);
  return opt;
}

static void DeleteValueList(void* list, void* data) {
  Vector* vec = (Vector*)list;
  for (size_t i = 0; i < vec->length; i++) {
    Value* value = vec->value.p[i];
    ValueDelete(value);
  }
  VectorDelete((Vector*)list);
}

void ValueSetDelete(ValueSet* set) {
  // Delete all bucket lists held in the hash table.
  HashTableTraverse(&set->values, DeleteValueList, NULL);
  HashTableTraverse(&set->numbered, DeleteNumberedList, NULL);

  // Delete the hash table itself.
  HashTableDestruct(&set->values);
  HashTableDestruct(&set->numbered);
}

static COMPILER_UNUSED bool CanPoolFromDominator(Generator* gen, BasicBlock* block) {
  for (size_t i = 0; i < block->in_edges.length; i++) {
    BlockId id = block->in_edges.value.w[i];
    BasicBlock* in_block = gen->basic_blocks.value.p[id];
    if (BasicBlockDominatedBy(gen, block, in_block)) {
      return false;
    }
  }
  return true;
}

// This is the main function to calculate a unique key for
// an instruction.  The key is constructed as a 64 bit number as follows:
//
// +---------------------+-------------------------+-----------+
// |   operand 2 value   |   operand 1 value       |  opcode   |
// +---------------------+-------------------------+-----------+
//      22 bits              22 bits                  20 bits

// 22 bits for the value gives us 2^22 = 4 million possible values.
// That should be enough for one function.  20 bits gives us 1 million
// possible nodes in a function.

// The opcode is either the instruction id for a constant or variable
// or the instruction opcode for an expression instruction (add, mul, etc.)
// For commutative operations we sort the op values so that operand 1 value
// is less or equal to than operand 2 value.

static bool IsRegisterScalar(Symbol* symbol) {
  TypeRecord* type = symbol->type;
  return !symbol->flags.address_taken && !symbol->is_nrvo && type != NULL &&
         !TypeIsVolatile(type) && !TypeIsAtomic(type) &&
         !TypeIsStructOrUnion(type) && !TypeIsArray(type) &&
         !TypeIsVector(type) && !TypeIsReference(type) &&
         !TypeUsesLongDoubleRepresentation(type) && !TypeIsInt128(type) &&
         !TypeIsVLAObject(type) && !SymbolNeedsDynamicStackAllocation(symbol);
}

// In SSA form every write to an automatic creates a new ssavar, so a version
// is only ever written by the one store that defines it.  Loads of such a
// version all read the same value and can be numbered like any other pure
// expression.  A global or static local is not one of these: a call writes it
// without a new version (effect() stores to g between two loads of the same
// ssavar).  Anything else touching the node (an address, a store that was not
// renamed, an inc/dec) means its contents can change.
static bool LoadsSSAValue(IRNode* load) {
  if (!IRIsLoadOnly(load) || load->inputs.length != 1 || load->dest != NULL ||
      (load->flags & ~kIRVarUse) != 0) {
    return false;
  }
  IRNode* var = load->inputs.value.p[0];
  switch (var->opcode) {
    case IR_OP(ssavar):
    case IR_OP(argument):
    case IR_OP(localvar):
    case IR_OP(tempvar):
      break;
    default:
      return false;
  }
  Symbol* symbol = ((IRVariable*)var)->symbol;
  if (symbol == NULL || !IsRegisterScalar(symbol)) {
    return false;
  }
  // A call writes a global or a static local without creating a new version.
  // Only an automatic, argument, or temporary is unchanged across a call.
  if (!(symbol->flags.is_argument || symbol->flags.is_temp ||
        (symbol->flags.is_local &&
         !StorageIs(symbol->storage, STO(static))))) {
    return false;
  }
  size_t stores = 0;
  for (size_t i = 0; i < var->outputs.length; i++) {
    IRNode* user = var->outputs.value.p[i];
    if (user->opcode == IR_OP(phi)) {
      continue;
    }
    if (user->inputs.length == 0 || user->inputs.value.p[0] != var) {
      return false;
    }
    if (IRIsLoadOnly(user)) {
      continue;
    }
    if (var->opcode == IR_OP(ssavar) && IRIsStoreOnly(user) &&
        IRIsVarDef(user) && user->var.def == symbol && ++stores == 1) {
      continue;
    }
    return false;
  }
  return true;
}

// A small non-zero constant offset folds into the addressing mode of each load
// or store that uses it.  Sharing one adda across uses would keep the address
// live in a register for nothing once the offset has been folded.  Offset 0 is
// excluded so identical `adda(p, 0)` nodes still CSE: memopt needs a common
// address node to forward consecutive bitfield stores through a pointer.
static bool IsFoldableAddressOffset(IRNode* inst) {
  if (inst->opcode != IR_OP(adda) || inst->inputs.length != 2) {
    return false;
  }
  IRNode* offset = inst->inputs.value.p[1];
  if (!IRIsIntConst(offset)) {
    return false;
  }
  int64_t value = ((IRConstant*)offset)->value.ivalue;
  return value > 0 && value < 4096;
}

// `ssa_loads` enables LoadsSSAValue.  Exception edges are not in the CFG, so in
// a function with handlers a landing pad can read a variable whose SSA version
// is stale; the reload there must stay a real read.
static uint64_t CalculateInstructionKey(ValueSet* set, IRNode* inst,
                                        bool ssa_loads) {
  uint32_t id;
  
  // Lower 20 bits are either the node id or the opcode
  // for the instruction.  If the instruction is a variable
  // or constant we use the node id since we are pooling these.
  switch (inst->opcode) {
    case IR_OP(ssavar):
    case IR_OP(const32):
    case IR_OP(const8):
    case IR_OP(const16):
    case IR_OP(const64):
    case IR_OP(constd):
    case IR_OP(constf):
    case IR_OP(consta):
    case IR_OP(localvar):   // Local variable.
    case IR_OP(externvar):  // External global variable.
    case IR_OP(argument):   // Function formal argument.
    case IR_OP(staticvar):
    case IR_OP(tempvar):
    case IR_OP(literalref):
    case IR_OP(phi):
    case IR_OP(calla):
    case IR_OP(tmp):
    // Loads must not be value-numbered together: this GVN has no memory
    // dependence/alias analysis, so two loads of the same address that look
    // identical may actually read different values when a call or store
    // between them changes memory (e.g. `if (g) ...; effect(); if (g != 1)`
    // where effect() writes the global g).  Keying loads by id keeps each one
    // distinct so a stale value is never reused.
    case IR_OP(load8):
    case IR_OP(load16):
    case IR_OP(load32):
    case IR_OP(load64):
    case IR_OP(loadu8):
    case IR_OP(loadu16):
    case IR_OP(loadu32):
    case IR_OP(loadf):
    case IR_OP(loadd):
    case IR_OP(loada):
    case IR_OP(structarg):
    case IR_OP(store32):
    case IR_OP(store8):
    case IR_OP(store16):
    case IR_OP(store64):
    case IR_OP(storef):
    case IR_OP(stored):
    case IR_OP(storea):
    case IR_OP(atomic_load):
    case IR_OP(atomic_store):
    case IR_OP(atomic_fetch_add):
    case IR_OP(atomic_fetch_sub):
    case IR_OP(atomic_add_fetch):
    case IR_OP(atomic_sub_fetch):
    case IR_OP(atomic_exchange):
    case IR_OP(atomic_compare_exchange_bool):
    case IR_OP(atomic_compare_exchange_val):
    case IR_OP(atomic_compare_exchange_n):
    case IR_OP(atomic_fence):
    case IR_OP(inc8):
    case IR_OP(inc16):
    case IR_OP(inc32):
    case IR_OP(inc64):
    case IR_OP(uinc8):
    case IR_OP(uinc16):
    case IR_OP(uinc32):
    case IR_OP(uinc64):
    case IR_OP(inca):
    case IR_OP(incf):
    case IR_OP(incd):
    case IR_OP(dec8):
    case IR_OP(dec16):
    case IR_OP(dec32):
    case IR_OP(dec64):
    case IR_OP(udec8):
    case IR_OP(udec16):
    case IR_OP(udec32):
    case IR_OP(udec64):
    case IR_OP(deca):
    case IR_OP(decf):
    case IR_OP(decd):
      id = inst->id + last_ir_opcode;
      break;
    default:
      id = inst->opcode;
      break;
  }
  if (ssa_loads && LoadsSSAValue(inst)) {
    id = inst->opcode;
  } else if (IsFoldableAddressOffset(inst)) {
    id = inst->id + last_ir_opcode;
  }

  uint64_t key = id;
  
  if (inst->opcode == IR_OP(phi)) {
    // Handle PHI nodes differently.  They may have more than two
    // operands and these operands may not be in dominators.  We
    // just use the node id as the key for these because that is
    // unique
    return key;
  }

  // Calls can also have more than two operands.
  // We can't reuse a call instruction anyway since they have
  // side effects.
  if (inst->opcode == IR_OP(calla)) {
    return key;
  }

  // Temp nodes need to be unique.
  if (inst->opcode == IR_OP(tmp)) {
    return key;
  }
  
  // Volatile things prevent this optimization.  The key so far is only the
  // opcode for most instructions, so it has to be made unique here too.
  if (TypeIsVolatile(inst->type)) {
    return (uint64_t)inst->id + last_ir_opcode;
  }
  
  // If we have a destination set, keep unique.  The key computed so far is
  // only the opcode for most instructions, which would make every dest-having
  // instruction of the same opcode compare equal (e.g. two `load -> tmp` that
  // feed the two arms of a `||`), so GVN would wrongly merge them and drop one
  // arm.  Use the instruction id to make the key genuinely unique.
  if (inst->dest != NULL) {
    return (uint64_t)inst->id + last_ir_opcode;
  }
  
  // We can only deal with 1 or 2 operands but inc and dec instructions
  // might have 3 inputs, third of which isn't really an input.
  int32_t op_values[2] = {0, 0};
  size_t n = inst->inputs.length > 2 ? 2 : inst->inputs.length;
  
  // Get the values for the operands.  Each operand was numbered when it was
  // visited, so the key does not rewalk the operand's expression tree.
  for (size_t i = 0; i < n; i++) {
    IRNode* input = inst->inputs.value.p[i];
    NumberedInstruction* numbered =
        input == NULL ? NULL : HashTableSearch(&set->numbered, input);
    if (numbered == NULL) {
      // Operand is not available in this block's value set yet.
      return (uint64_t)inst->id + last_ir_opcode;
    }
    op_values[i] = numbered->value_number;
  }

  // If the instruction is commutative we sort the two operand
  // values to allow us to find reversed operations (add(a,b) is the same
  // as add(b,a)).
  if (IRIsCommutative(inst)) {
    if (op_values[0] > op_values[1]) {
      // Swap values.
      int32_t tmp = op_values[0];
      op_values[0] = op_values[1];
      op_values[1] = tmp;
    }
  }

  // The upper bits are the values of the operands, 22 bits for each.
  key |= (int64_t)op_values[0] << 20;
  key |= (int64_t)op_values[1] << (22 + 20);

  if (inst->opcode == IR_OP(cast)) {
    key ^= CastResultTypeKey(inst->type);
  } else if (inst->type != NULL && TypeIsIntegral(inst->type)) {
    key ^= ((uint64_t)(uint32_t)inst->type->size << 58);
    if (TypeIsUnsigned(inst->type)) {
      key ^= UINT64_C(0x9e3779b97f4a7c15);
    }
  }

  return key;
}

// Where each block sits in the instruction list, indexed by block id.  Code is
// lowered in a single forward walk of that list, so a definition has to appear
// ahead of every use of it.  Dominance alone does not give that: a rotated loop
// lays its body out ahead of the condition block that dominates the body, so
// reusing a value the condition computed would leave the use ahead of its
// definition.
typedef struct {
  int* block_position;
  // Block ids of the exception landing pads, so DoGlobalValueNumbering can
  // refuse to hand one the values its dominator computed.
  BitSet landing_pads;
  // Block ids containing at least one call instruction.
  BitSet call_blocks;
  size_t num_blocks;
} BlockLayout;

static void BlockLayoutInit(BlockLayout* layout, Generator* gen) {
  layout->num_blocks = gen->basic_blocks.length;
  layout->block_position = malloc(layout->num_blocks * sizeof(int));
  for (size_t i = 0; i < layout->num_blocks; i++) {
    layout->block_position[i] = -1;
  }
  BitSetInit(&layout->landing_pads);
  BitSetInit(&layout->call_blocks);
  for (size_t i = 0; i < gen->exception_ranges.length; i++) {
    ExceptionHandlerRange* range = gen->exception_ranges.value.p[i];
    if (range->catch_label != NULL && range->catch_label->block != NULL) {
      BitSetInsert(&layout->landing_pads,
                   (size_t)range->catch_label->block->block_id);
    }
  }
  int next_position = 0;
  for (ListElement* element = gen->code.first; element != NULL;
       element = element->next) {
    IRNode* inst = (IRNode*)element;
    if (inst->block == NULL) {
      continue;
    }
    size_t id = (size_t)inst->block->block_id;
    if (id < layout->num_blocks) {
      if (layout->block_position[id] < 0) {
        layout->block_position[id] = next_position++;
      }
      if (IRIsCall(inst)) {
        BitSetInsert(&layout->call_blocks, id);
      }
    }
  }
}

static void BlockLayoutDestruct(BlockLayout* layout) {
  free(layout->block_position);
  layout->block_position = NULL;
  BitSetDestruct(&layout->landing_pads);
  BitSetDestruct(&layout->call_blocks);
}

// True if using 'definition' in place of 'use' keeps the definition ahead of
// the use in the instruction list.  Within one block the caller scans forward,
// so the definition it found is already ahead.
static bool DefinitionPrecedesUse(BlockLayout* layout, IRNode* definition,
                                  IRNode* use) {
  if (definition->block == NULL || use->block == NULL) {
    return false;
  }
  if (definition->block == use->block) {
    return true;
  }
  // Coming earlier in the layout is not enough: the use has to be reachable
  // only through the definition.  An exception landing pad is entered from the
  // middle of the block it protects, so code after the catch sits later in the
  // layout than the try body without the try body ever having run.  Reusing a
  // value from there hands the catch whatever the register happened to hold.
  if (!BitSetContains(&use->block->dominators,
                      definition->block->block_id)) {
    return false;
  }
  size_t definition_id = (size_t)definition->block->block_id;
  size_t use_id = (size_t)use->block->block_id;
  if (definition_id >= layout->num_blocks || use_id >= layout->num_blocks) {
    return false;
  }
  int definition_position = layout->block_position[definition_id];
  int use_position = layout->block_position[use_id];
  if (definition_position < 0 || use_position < 0) {
    return false;
  }
  return definition_position < use_position;
}

static bool IsConstOffsetAdda(IRNode* inst) {
  return inst != NULL && inst->opcode == IR_OP(adda) &&
         inst->inputs.length == 2 && IRIsIntConst(inst->inputs.value.p[1]);
}

static bool HasCallBetweenDominatorAndUse(Generator* gen, BlockLayout* layout,
                                          IRNode* def, IRNode* use) {
  if (def->block == NULL || use->block == NULL) {
    return true;
  }
  if (def->block == use->block) {
    for (IRNode* p = IRNext(def);
         p != NULL && p != use && !BasicBlockIsEmpty(def->block) &&
         p != BasicBlockEnd(def->block);
         p = IRNext(p)) {
      if (IRIsCall(p)) {
        return true;
      }
    }
    return false;
  }
  for (IRNode* p = IRNext(def);
       p != NULL && !BasicBlockIsEmpty(def->block) &&
       p != BasicBlockEnd(def->block);
       p = IRNext(p)) {
    if (IRIsCall(p)) {
      return true;
    }
  }
  for (IRNode* p = BasicBlockBegin(use->block);
       p != NULL && p != use && !BasicBlockIsEmpty(use->block) &&
       p != BasicBlockEnd(use->block);
       p = IRNext(p)) {
    if (IRIsCall(p)) {
      return true;
    }
  }
  size_t n = gen->basic_blocks.length;
  BitSet seen;
  BitSetInit(&seen);
  Vector work;
  VectorInit(&work);
  if ((size_t)def->block->block_id < n) {
    BitSetInsert(&seen, (size_t)def->block->block_id);
  }
  for (size_t i = 0; i < use->block->in_edges.length; i++) {
    BlockId pred_id = use->block->in_edges.value.w[i];
    if (pred_id >= 0 && (size_t)pred_id < n &&
        !BitSetContains(&seen, (size_t)pred_id)) {
      BitSetInsert(&seen, (size_t)pred_id);
      VectorAppend(&work, gen->basic_blocks.value.p[pred_id]);
    }
  }
  bool has_call = false;
  while (work.length > 0) {
    BasicBlock* cur = VectorLast(&work);
    VectorPop(&work);
    if (BitSetContains(&layout->call_blocks, (size_t)cur->block_id)) {
      has_call = true;
      break;
    }
    for (size_t i = 0; i < cur->in_edges.length; i++) {
      BlockId pred_id = cur->in_edges.value.w[i];
      if (pred_id >= 0 && (size_t)pred_id < n &&
          !BitSetContains(&seen, (size_t)pred_id)) {
        BitSetInsert(&seen, (size_t)pred_id);
        VectorAppend(&work, gen->basic_blocks.value.p[pred_id]);
      }
    }
  }
  VectorDestruct(&work);
  BitSetDestruct(&seen);
  return has_call;
}

// Given an instruction use its calculated value to look up the
// table of known values.  It is found, meaning that there is
// another instruction with exactly the same value then we know
// that we can use that instruction instead.
//
// If the instruction isn't found, add a new entry in the hash
// table with the next value.
static Value* LookupValueEntry(ValueSet* set, IRNode* inst, bool ssa_loads) {
  uint64_t key = CalculateInstructionKey(set, inst, ssa_loads);
  Value* value = HashTableSearch(&set->values, (void*)key);
  if (value == NULL) {
    value = NewValue(key, set->next_value_number++, inst);
    HashTableInsert(&set->values, value);
  }
  RememberValueNumber(set, inst, value->value_number);
  return value;
}

// Copy the value list.  This needs to actually copy the vector
// of values because a block will modify the contents of the vector
// and we need to keep the dominating block unmodified for other
// dominated blocks.
static void* CopyValueList(void* list) {
  Vector* from = list;
  Vector* to = NewVector();
  VectorCopy(to, from);
  for (size_t i = 0; i < to->length; i++) {
    Value* value = ValueCopy(from->value.p[i]);
    to->value.p[i] = value;
  }
  return to;
}

static void PrintValue(Value* value) {
  printf("key: 0x%" PRIx64 ", value number: %d, node: $%d\n", value->key,
         value->value_number, value->instruction->id);
}

static void PrintValueList(void* list, void* data) {
  Vector* vec = (Vector*)list;
  for (size_t i = 0; i < vec->length; i++) {
    PrintValue(vec->value.p[i]);
  }
}

static COMPILER_UNUSED void PrintValueSet(ValueSet* set) {
  HashTableTraverse(&set->values, PrintValueList, NULL);
}

// Look at every instruction in the block.  If the instruction is an
// expression, calculate the key for it and look it up in the value set.
// If we find an instruction in the value set with the same key we replace
// the current instruction by the one we found.  Replacing the instruction
// means all references to it are moved to the other instruction and the
// instruction is removed from the code.
static void DoLocalValueNumbering(Generator* gen, BlockLayout* layout,
                                  ValueSet* set, BasicBlock* block) {
  IRNode* next = NULL;
  for (IRNode* inst = block->code; inst != NULL && block->end_code != NULL &&
       IRPrev(inst) != block->end_code; inst = next) {
    next = block->end_code == NULL ? NULL : IRNext(inst);
    if (IRIsObservableCheckpoint(inst)) {
      int32_t next_value_number = set->next_value_number;
      ValueSetDelete(set);
      ValueSetInit(set);
      set->next_value_number = next_value_number;
      continue;
    }
    if (IRIsExpression(inst)) {
      Value* entry =
          LookupValueEntry(set, inst, gen->exception_ranges.length == 0);
      IRNode* prev_inst = entry->instruction;
      if (prev_inst != inst && DefinitionPrecedesUse(layout, prev_inst, inst)) {
        if (inst->opcode == IR_OP(cast) &&
            (prev_inst->type == NULL || inst->type == NULL ||
             !TypeEqual(prev_inst->type, inst->type))) {
          // Defense in depth: cast keys already mix the result type, so
          // distinct targets should not collide.  Still refuse a rewrite if
          // they do, so signedness/TBAA cannot be lost through a shared VN.
        } else if (inst->type != NULL && prev_inst->type != NULL &&
                   TypeIsIntegral(inst->type) &&
                   TypeIsIntegral(prev_inst->type) &&
                   (inst->type->size != prev_inst->type->size ||
                    TypeIsUnsigned(inst->type) !=
                        TypeIsUnsigned(prev_inst->type))) {
          // Never conflate integral expressions of differing width or
          // signedness; downstream comparisons read signedness from node->type.
        } else if (IsConstOffsetAdda(inst) &&
                   HasCallBetweenDominatorAndUse(gen, layout, prev_inst, inst)) {
          // Refresh the entry to the post-call adda so subsequent call-free
          // accesses share it in a scratch register instead of carrying a
          // 1-cycle pointer offset across calls in a callee-saved register.
          entry->instruction = inst;
        } else {
          GeneratorReplaceInstruction(gen, inst, prev_inst);
          BasicBlockRemoveInstruction(gen, block, inst);
        }
      }
    }
    inst = next;
  }
}

// Perform GVN (Global Value Numbering) on the basic block.  This traverses
// every instruction creating value numbers for each expression instruction.
// If it finds an instruction that has the same value we replace the current
// instruction with that previously seen one and remove the current
// instruction.  This has the effect of reusing instructions that have
// already calculated the value we need inside the block.
//
// It then does the same to all blocks dominated by this block.  It copies
// the value set from the dominator to the current block.
static void DoGlobalValueNumbering(Generator* gen, BlockLayout* layout,
                                   BasicBlock* block) {
  ValueSet* dominator_value_set = NULL;
  // TODO: check this and fix it.
  bool can_pool_from_dominator = true; // CanPoolFromDominator(gen, block);

  // A landing pad is dominated by the block holding the protected region, but
  // the unwinder enters it from the middle of that region: whatever the region
  // computes after the call that threw never ran.  Inheriting the dominator's
  // value set would offer those definitions to the handler, which then reads a
  // register that was never written on the path it actually took.  Start the
  // pad from nothing instead; handlers are cold, so nothing is lost by it.
  if (BitSetContains(&layout->landing_pads, (size_t)block->block_id)) {
    can_pool_from_dominator = false;
  }
  
  ValueSet* set = NULL;
  if (can_pool_from_dominator) {
    if (block->idom != NULL) {
      // If we have an immediate dominator we propagate the
      // value set from it to this node.
      dominator_value_set = block->idom->optimizer_data;
    }

    if (block->idom != NULL && block->idom->dominatees.length == 1) {
      // This block is the only one dominated by the dominator so we
      // can just reuse the value set from the dominator.
      set = dominator_value_set;
      block->idom->optimizer_data = NULL;  // This is no longer valid.
      block->optimizer_data = set;
    } else {
      // There is more than one block that is dominated by my dominator.
      // We need to copy the value set from the dominator.
      set = NewValueSet();
      block->optimizer_data = set;
      if (dominator_value_set != NULL) {
        HashTableCopy(&set->values, &dominator_value_set->values, CopyValueList);
        HashTableCopy(&set->numbered, &dominator_value_set->numbered,
                      CopyNumberedList);
        set->next_value_number = dominator_value_set->next_value_number;
      }
    }
  } else {
    set = NewValueSet();
    block->optimizer_data = set;
  }
  
  // Apply local value numbering algorithm on the block.
  DoLocalValueNumbering(gen, layout, set, block);

  // printf("Value set for block %d\n", block->block_id);
  // PrintValueSet(set);
  // printf("\n");

  // Now perform value numbering on all blocks dominated by this one.
  for (size_t i = 0; i < block->dominatees.length; i++) {
    BlockId id = (BlockId)block->dominatees.value.p[i];
    BasicBlock* b = VectorGet(&gen->basic_blocks, id);
    DoGlobalValueNumbering(gen, layout, b);
  }
}

// `mem[i + C]` arrives as `adda(mem, addi(zext(i), C))`, which lowers to
// `ldrb [base, sxtw(i+C)]`.  Rewrite to `adda(adda(mem, zext(i)), C)` so the
// constant folds into `[base, #C]` after the index add (clang's shape).
static void ReassociateAddressIndexOffsets(Generator* gen) {
  for (size_t i = 0; i < gen->basic_blocks.length; i++) {
    BasicBlock* block = gen->basic_blocks.value.p[i];
    if (block->end_code == NULL) {
      continue;
    }
    for (IRNode* inst = block->code; inst != NULL;
         inst = inst == block->end_code ? NULL : IRNext(inst)) {
      if (inst->opcode != IR_OP(adda) || inst->inputs.length != 2 ||
          inst->dest != NULL) {
        continue;
      }
      IRNode* base = inst->inputs.value.p[0];
      IRNode* index = inst->inputs.value.p[1];
      if (index == NULL || index->opcode != IR_OP(addi) ||
          index->inputs.length != 2 || index->dest != NULL) {
        continue;
      }
      IRNode* idx_lhs = index->inputs.value.p[0];
      IRNode* idx_rhs = index->inputs.value.p[1];
      IRNode* idx_base = NULL;
      IRNode* idx_const = NULL;
      if (IRIsIntConst(idx_rhs) && !IRIsIntConst(idx_lhs)) {
        idx_base = idx_lhs;
        idx_const = idx_rhs;
      } else if (IRIsIntConst(idx_lhs) && !IRIsIntConst(idx_rhs)) {
        idx_base = idx_rhs;
        idx_const = idx_lhs;
      } else {
        continue;
      }
      int64_t value = ((IRConstant*)idx_const)->value.ivalue;
      if (value <= 0 || value >= 4096) {
        continue;
      }
      // Only rewrite when this addi exists to feed the address; other uses
      // need the summed index value as-is.
      if (index->outputs.length != 1) {
        continue;
      }
      TypeRecord* addr_type =
          base->type != NULL ? base->type
                            : (inst->type != NULL ? inst->type : NULL);
      IRNode* inner = IRSetType(NewIR2(IR_OP(adda), base, idx_base), addr_type);
      BasicBlockEmitBefore(gen, block, inner, inst);
      IRReplaceInput(inst, 0, inner);
      IRReplaceInput(inst, 1, idx_const);
    }
  }
}

// AArch64 loads and stores take an unsigned 12-bit offset.  Rewrite
// `base + C` with a larger C as `(base + (C & ~0xfff)) + (C & 0xfff)` so the
// high part, a single `add ..., lsl #12`, is shared between the accesses to
// one large object and the low part folds into each load or store.
static void SplitLargeAddressOffsets(Generator* gen) {
  for (size_t i = 0; i < gen->basic_blocks.length; i++) {
    BasicBlock* block = gen->basic_blocks.value.p[i];
    if (block->end_code == NULL) {
      continue;
    }
    for (IRNode* inst = block->code; inst != NULL;
         inst = inst == block->end_code ? NULL : IRNext(inst)) {
      if (inst->opcode != IR_OP(adda) || inst->inputs.length != 2 ||
          inst->dest != NULL || !IRIsIntConst(inst->inputs.value.p[1])) {
        continue;
      }
      int64_t value = ((IRConstant*)inst->inputs.value.p[1])->value.ivalue;
      if (value < 4096 || value > 0xffffff || (value & 0xfff) == 0) {
        continue;
      }
      IRNode* base_input = inst->inputs.value.p[0];
      IRNode* base = IRSetType(
          NewIR2(IR_OP(adda), base_input,
                 GeneratorGetIntConstant(gen, NULL, value & ~(int64_t)0xfff)),
          base_input->type != NULL ? base_input->type : inst->type);
      BasicBlockEmitBefore(gen, block, base, inst);
      IRReplaceInput(inst, 0, base);
      IRReplaceInput(inst, 1, GeneratorGetIntConstant(gen, NULL, value & 0xfff));
    }
  }
}

void GlobalValueNumberingOptimization(Generator* gen) {
  if (StringEqual(compiler->target_name, "aarch64")) {
    ReassociateAddressIndexOffsets(gen);
    SplitLargeAddressOffsets(gen);
  }
  BlockLayout layout;
  BlockLayoutInit(&layout, gen);
  DoGlobalValueNumbering(gen, &layout, gen->entry_block);
  BlockLayoutDestruct(&layout);

  // Done with all the value sets, delete them from every block.
  for (size_t i = 0; i < gen->basic_blocks.length; i++) {
    BasicBlock* block = gen->basic_blocks.value.p[i];
    if (block->optimizer_data != NULL) {
      ValueSetDelete((ValueSet*)block->optimizer_data);
      block->optimizer_data = NULL;
    }
  }
}
