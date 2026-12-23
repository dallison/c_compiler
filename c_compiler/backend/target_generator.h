//
//  target_generator.h
//  c_compiler_library
//
//  Created by David Allison on 2/24/18.
//  Copyright © 2018 David Allison. All rights reserved.
//

#ifndef target_generator_h
#define target_generator_h

#include "codegen.h"
#include "hashmap.h"
#include "hashtable.h"
#include "list.h"

#define TARGET_OP(op) kTarget_##op

#define TargetOpcodeEq(op, arch_op) ((int)(op) == (int)(arch_op))
#define TargetOpcodeNe(op, arch_op) ((int)(op) != (int)(arch_op))

typedef enum {
  // Pseudo ops.
  TARGET_OP(save),      // Save registers.
  TARGET_OP(restore),   // Restore registers.

  TARGET_OP(symbol),    // Static symbol.
  TARGET_OP(literal),   // String literal.
  TARGET_OP(tmp),       // Temporary result.

  // Constants.
  TARGET_OP(const8),    // 8-bit int constant.
  TARGET_OP(const16),    // 16-bit int constant.
  TARGET_OP(const32),    // 32-bit int constant.
  TARGET_OP(const64),    // 64-bit int constant.
  TARGET_OP(constf),    // 32-bit float constant.
  TARGET_OP(constd),    // 64-bit float constant.

  TARGET_OP(mov),       // Move int register.
  TARGET_OP(movf),      // Move 32-bit float register.
  TARGET_OP(movd),      // Move 64-bit float register.
  
  TARGET_OP(movc),      // Move 32-int constant.
  TARGET_OP(movfc),     // Move 32-bit float constant.
  TARGET_OP(movdc),     // Move 64-bit float constant.
  TARGET_OP(movxc),     // Move 64-bit int constant.

//  TARGET_OP(rmov),      // Move int reg to reg.
//  TARGET_OP(rmovf),     // Move 32-bit float reg to reg.
//  TARGET_OP(rmovd),     // Move 64 bit float reg to reg.

  TARGET_OP(ret),       // Return from subroutine.

  TARGET_OP(label),     // Label.

  TARGET_OP(fp),  // Frame pointer pseudo operation.
  TARGET_OP(sp),  // Stack pointer pseudo operation.
  TARGET_OP(tp),  // Thread pointer pseudo operation.

  // Function result registers.
  TARGET_OP(resulti),     // Place in int result reg.
  TARGET_OP(resultf),     // Place in 32-bit float result reg.
  TARGET_OP(resultd),     // Place in 64-bit float result reg.

  TARGET_OP(structreturn),  // Struct return address.

  TARGET_OP(asm),       // Insert assembly language.

  TARGET_OP(loc),       // Code location.
  TARGET_OP(named_label),     // Named label.
  
  // Variable assigned to registers,
  TARGET_OP(ivarreg),
  TARGET_OP(fvarreg),
} TargetOpcode;

typedef enum {
  kTargetType8Bit,       // 8-bit int.
  kTargetType16Bit,       // 16-bit int.
  kTargetType32Bit,       // 32-bit int.
  kTargetType64Bit,   // 64-bit int.
  kTargetTypeFloat,      // 32-bit float.
  kTargetTypeDouble,     // 64-bit float.
  kTargetTypeAddress,    // 32 or 64-bit address.
} TargetType;

// A register.
typedef struct TargetRegister {
  int num;                          // Register number.
  bool reserved;                    // Is reserved.
  struct TargetInstruction* owner;  // Owner instruction.
} TargetRegister;

#define TARGET_MAX_OPERANDS 4

struct TargetBasicBlock;

typedef struct TargetInstruction {
  ListElement header;
  TargetOpcode opcode;
  int id;                     // Unique instruction id.
  int call_epoch;             // Scratch epoch for call-crossing analysis.
  int ra_slot;                // Scratch index for the coloring allocator.
  struct TargetInstruction* dest;  // Optional destination.
  struct TargetRegister* reg;  // Register assigned by register allocator.
  struct TargetInstruction* operand[TARGET_MAX_OPERANDS];
  Vector users;                // Instructions using this instruction's value.
  Vector* user_index;          // Lazy ID-sorted index for high-fanout values.
  int uses;                    // Current number of uses.
  struct TargetBasicBlock* block;                 // Target basic block.
  int addr;                    // Calculated address for instruction.
  
  // Flags.  The lower 16 bits are reserved for TargetInstruction use
  // The upper 16 bits are free for code generators.
  int flags;
  // C++26 semantic ordering marker. Kept separate from flags because every
  // backend already assigns target-specific meanings to overlapping flag bits.
  bool observable_checkpoint;
} TargetInstruction;

// Flag for TargetInstruction to mark an instruction as dead.
#define TARGET_INST_DEAD 1

// Register has been spilled onto the stack.
#define TARGET_INST_SPILLED 2

// Instruction has been processed by something.
#define TARGET_INST_PROCESSED 4

// A table jump instruction.
#define TARGET_INST_TABLE_JUMP 8

// An incoming argument register (live from function entry until copied to its
// home register).  The register allocator must reserve its physical register
// at entry so temporaries do not steal it before the argument is consumed.
#define TARGET_INST_INCOMING_ARG 16

// Keep this instruction's block even when it has no normal CFG predecessor.
// Used for exception landing pads, which are reached by unwind metadata.
#define TARGET_INST_KEEP_UNREACHABLE 32
#define TARGET_INST_EXCEPTION_LANDING 64
// Computed goto (`goto *expr`) indirect jump targeting any address-taken label.
#define TARGET_INST_INDIRECT_JUMP 128
// A constant.
typedef struct {
  TargetInstruction base;
  TargetType type;
  union {
    int64_t ivalue;
    double dvalue;
    String* svalue;
  } value;
  int literal_id;
} TargetConstant;

typedef struct {
  TargetInstruction base;
  SourceLocation location;
} TargetLocation;

// Symbol reference.
typedef struct {
  TargetInstruction base;
  Symbol* symbol;
} TargetSymbol;

// A String literal with an id.
typedef struct {
  TargetInstruction base;
  int literal_id;
} TargetLiteral;

typedef struct {
  TargetInstruction* inst;
  IRNode* target;
  int operand;
} TargetBranchFixup;

typedef struct {
  TargetInstruction base;
  const char* name;
} TargetNamedLabel;

typedef const char* (*TargetOpcodeNameFunc)(int op);
typedef bool (*TargetInferenceFunc)(TargetInstruction* inst);
typedef TargetInstruction* (*TargetGetBranchTargetFunc)(TargetInstruction* inst);

// Target virtual functions, provided by individual architecture specific
// target generators.
typedef struct {
  TargetOpcodeNameFunc opcode_name;
  TargetInferenceFunc is_branch;
  TargetInferenceFunc is_return;
  TargetInferenceFunc is_call;
  TargetInferenceFunc is_spill;
  TargetInferenceFunc is_label;
  TargetInferenceFunc is_floating_point;
  TargetInferenceFunc is_conditional_branch;
  TargetInferenceFunc is_fixed_register;
  TargetInferenceFunc is_const;
  TargetInferenceFunc is_symbol;
  TargetInferenceFunc is_expression;
  TargetInferenceFunc is_table_entry;
  TargetGetBranchTargetFunc get_branch_target;
  bool calls_may_stay_in_block;
} TargetVirtuals;

typedef struct TargetGenerator {
  TargetVirtuals* virtuals;
  String function_name;   // Current function name.
  Symbol* function_symbol;  // Function being emitted, for attributes.
  bool is_global;         // Function is global.
  bool is_weak;           // Function has weak external binding.
  int num_calls;          // Number of calls in function.
  bool varargs;           // Function uses variable args.
  bool is_void;           // Function returns void.
  
  List code;                         // The code.
  Vector deleted_instructions;       // Removed instructions, freed at teardown.
  TargetInstruction* last_constant;  // Last constant.
  TargetInstruction* first_symbol;   // First symbol.
  TargetInstruction* last_symbol;    // Last symbol.
  struct TargetSymbolIndexEntry* symbol_index;
  size_t symbol_index_capacity;
  size_t symbol_index_count;
  
  TargetInstruction* frame_pointer;  // Frame pointer.
  TargetInstruction* stack_pointer;  // Stack pointer.
  TargetInstruction* thread_pointer;  // Thread pointer.

  // Size of stack frame for current function.
  int32_t stack_frame_size;

  Vector fixups;    // Fixups to be applied.

  Vector basic_blocks;
  struct TargetBasicBlock* entry_block;
  struct TargetBasicBlock* exit_block;

  // We use the libc functions memcpy and memset for automatic
  // array and struct operations.
  Symbol* memcpy;
  Symbol* memset;
  
  Symbol* __tls_get_addr;   // Get address of TLS variable.

  // TargetExceptionEdge* pairing each protected region with its landing pad, so
  // the CFG can model the unwinder's entry into the pad.
  Vector exception_edges;

  // Address-taken label instructions (`&&label`) in this function and their
  // corresponding local code label symbols.
  Vector indirect_jump_targets;
  Vector indirect_jump_symbols;

  // The debug label to emit before each instruction that has one, or NULL
  // when none do.  See target_debug_ranges.h.
  HashMap* debug_labels;
} TargetGenerator;

void TargetRecordIndirectJumpTarget(TargetGenerator* gen,
                                    TargetInstruction* label,
                                    Symbol* symbol);
Symbol* TargetIndirectJumpSymbol(TargetGenerator* gen,
                                 TargetInstruction* label);

// The unwinder reaches a landing pad from inside a protected region.  Recording
// which region belongs to which pad lets the CFG give the pad a predecessor that
// the region's own dominators reach, rather than the function entry.
typedef struct {
  TargetInstruction* try_start;
  TargetInstruction* try_end;
  TargetInstruction* catch_label;
} TargetExceptionEdge;

void TargetRecordExceptionEdge(TargetGenerator* gen,
                               TargetInstruction* try_start,
                               TargetInstruction* try_end,
                               TargetInstruction* catch_label);

void TargetGeneratorInit(TargetGenerator* Target, Generator* gen, TargetVirtuals* virtuals);
TargetGenerator* NewTargetGenerator(Generator* gen);

void TargetGeneratorDestruct(TargetGenerator* Target);
void TargetGeneratorDelete(TargetGenerator* Target);

void TargetPrintInstruction(TargetInstruction* inst,
                            const char* (*name_func)(int), FILE* fp);

TargetInstruction* TargetFirstInstruction(TargetGenerator* Target);
TargetInstruction* TargetLastInstruction(TargetGenerator* Target);
TargetInstruction* TargetNext(TargetInstruction* inst);
TargetInstruction* TargetPrev(TargetInstruction* inst);

void TargetAddUser(TargetInstruction* inst, TargetInstruction* user);
void TargetRemoveUser(TargetInstruction* inst, TargetInstruction* user);

// Lower the IR to Target.
void TargetLower(TargetGenerator* Target, Generator* gen);
void TargetPrint(TargetGenerator* Target);

const char* TargetOpcodeName(int op);
bool TargetIsConst(TargetInstruction* inst);
bool TargetIsZero(TargetInstruction* inst);
int64_t TargetIntValue(TargetInstruction* inst);

TargetInstruction* TargetFirstInstruction(TargetGenerator* target);

TargetInstruction* TargetLastConstant(TargetGenerator* target);

TargetInstruction* TargetFirstSymbol(TargetGenerator* target);

TargetInstruction* TargetLastSymbol(TargetGenerator* target);

TargetInstruction* TargetNext(TargetInstruction* inst);

TargetInstruction* TargetPrev(TargetInstruction* inst);

void TargetDeleteInstruction(TargetGenerator* target, TargetInstruction* inst);
void TargetTrackOrphanInstruction(TargetGenerator* target, TargetInstruction* inst);
void TargetReplaceInstruction(TargetGenerator* target, TargetInstruction* old, TargetInstruction* new);
void TargetRetargetInstruction(TargetInstruction* old, TargetInstruction* new);
void TargetRetargetInstructionIf(TargetInstruction* old, TargetInstruction* new,
                                 bool (*predicate)(TargetInstruction*, void* data), void* data);
void TargetReplaceOperand(TargetInstruction* inst, int op, TargetInstruction* new);

bool TargetIsConst(TargetInstruction* inst);

int64_t TargetIntValue(TargetInstruction* inst);

// Get the lowered instruction from the IR node.  This is
// held in the data.ptr field of the node.  It must
// have already been set.
TargetInstruction* TargetGetLoweredNode(IRNode* node);

TargetInstruction* TargetSetLoweredNode(IRNode* node, TargetInstruction* inst);

void TargetInitInstruction(TargetInstruction* inst, TargetOpcode opcode);
void TargetUpdateOperandUsers(TargetInstruction* inst);

TargetInstruction* TargetNewInstruction(TargetOpcode opcode);

TargetInstruction* TargetNewInstruction1(TargetOpcode opcode,
                                         TargetInstruction* op1);

TargetInstruction* TargetNewInstruction2(TargetOpcode opcode,
                                         TargetInstruction* op1,
                                         TargetInstruction* op2);
TargetInstruction* TargetNewInstruction3(TargetOpcode opcode,
                                         TargetInstruction* op1,
                                         TargetInstruction* op2,
                                         TargetInstruction* op3);
TargetInstruction* TargetNewInstruction4(TargetOpcode opcode,
                                         TargetInstruction* op1,
                                         TargetInstruction* op2,
                                         TargetInstruction* op3,
                                         TargetInstruction* op4);
TargetInstruction* TargetSetDest(TargetInstruction* inst,
                                 TargetInstruction* dest);

TargetInstruction* TargetEmit(TargetGenerator* target, TargetInstruction* inst);
TargetInstruction* TargetEmitBefore(TargetGenerator* target,
                                    TargetInstruction* inst,
                                    TargetInstruction* pos);

TargetInstruction* TargetEmitAfter(TargetGenerator* target,
                                   TargetInstruction* inst,
                                   TargetInstruction* pos);

TargetInstruction* TargetEmitConstant(TargetGenerator* target,
                                      TargetInstruction* c);

TargetInstruction* TargetEmitSymbol(TargetGenerator* target,
                                    TargetInstruction* c);
TargetInstruction* TargetFramePointer(TargetGenerator* target);
TargetInstruction* TargetThreadPointer(TargetGenerator* target);

TargetInstruction* TargetStackPointer(TargetGenerator* target);
TargetInstruction* TargetNewLiteral(int id);

bool TargetIsConst(TargetInstruction* inst);

TargetInstruction* TargetNewIntConstant(IRNode* node, TargetType type,
                                        int64_t value);
TargetInstruction* TargetNewFloatingPointConstant(IRNode* node, TargetType type,
                                                  double value);

TargetInstruction* TargetGetIntConstant(TargetGenerator* target, IRNode* node,
                                        TargetType type, int64_t value);
TargetInstruction* TargetGetFloatingPointConstant(TargetGenerator* target,
                                                  IRNode* node, TargetType type,
                                                  double value);

TargetInstruction* TargetNewLocation(IRLocation* loc);
TargetInstruction* TargetNewNamedLabel(const char* name);
// A label -g emits to bound a block's debug address range (see
// NewPCLabelASTNode).  Passes that weigh code should not count it, so that -g
// does not change the code.
bool TargetIsDebugRangeLabel(const TargetInstruction* inst);

TargetInstruction* NewTargetSymbol(Symbol* symbol);

TargetInstruction* TargetGetSymbol(TargetGenerator* target, IRNode* node,
                                   Symbol* symbol);
TargetBranchFixup* NewBranchFixup(TargetInstruction* inst, IRNode* target,
                                  int operand);

void TargetApplyFixups(TargetGenerator* target, IRNode* label_node);

void TargetRegisterInit(TargetRegister* reg, int num);

// Generate the name of a symbol in the name given.
const char* TargetSymbolName(Symbol* symbol, char* buf, size_t len);
const char* TargetSanitizedSymbolName(const char* name, char* buf, size_t len);

#endif /* target_generator_h */
