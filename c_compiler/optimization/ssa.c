//
//  ssa.c
//  c_compiler
//
//  Created by David Allison on 12/14/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "ssa.h"
#include <assert.h>
#include <stdlib.h>
#include "codegen.h"
#include "map.h"
#include "vector.h"

// Static Single Assignment (SSA) form transformations.

// Given a symbol, find the version stack associated with it.  If there
// isn't one, add one for it.
static Vector* FindVariableStack(Map* stacks, Symbol* symbol) {
  void* result = MapFindPointerKey(stacks, symbol);
  if (result != NULL) {
    return result;
  }

  // Not found, add a new one for this symbol.
  Vector* versions = NewVector();
  MapKeyValue kv;
  kv.key.p = symbol;
  kv.value.p = versions;
  MapInsert(stacks, kv);
  return versions;
}

// Change the IRNode associated with the most recent (top of stack)
// variable to that given.
static void RenameTopVariable(Map* stacks, Symbol* symbol, IRNode* ssavar) {
  Vector* versions = MapFindPointerKey(stacks, symbol);
  assert(versions != NULL);
  IRNode** top = (IRNode**)&versions->value.p[versions->length - 1];
  *top = ssavar;
}

// Find the most recent (top of stack) IRNode associated with
// the given variable.  Returns NULL if there isn't one.
static IRNode* GetTopVariable(Map* stacks, Symbol* symbol) {
  Vector* versions = MapFindPointerKey(stacks, symbol);
  if (versions == NULL) {
    return NULL;
  }
  if (versions->length == 0) {
    return NULL;
  }
  return versions->value.p[versions->length - 1];
}

// Follow the instructions to find a reference to the given
// symbol.  This might pass through address calculation instructions and
// terminate with a load or a direct reference.  Returns the instruction
// that references the variable.
static IRNode* FindVariableReference(IRNode* origin, Symbol* symbol) {
  IRNode* inst = origin;
  IRNode* prev = origin;
  while (inst != NULL) {
    if (IRIsVariable(inst)) {
      IRVariable* var = (IRVariable*)inst;
      if (var->symbol == symbol) {
        // Found variable.
        return prev;
      }
    }
    if (inst->opcode == IR_OP(structreturn)) {
      return inst;
    }
    prev = inst;
    if (IRIsLoad(inst) || IRIsStore(inst) ||
        inst->opcode == IR_OP(adda)) {
      inst = inst->inputs.value.p[0];
      continue;
    }
    break;
  }
  return NULL;
}

typedef struct PhiBlockInfo {
  size_t num_phis;
  size_t num_preds;
  Vector inputs;
} PhiBlockInfo;

static void PhiBlockInfoDestruct(void* p) {
  PhiBlockInfo* info = p;
  if (info != NULL) {
    VectorDestruct(&info->inputs);
  }
}

static IRNode* FirstPhiInBlock(BasicBlock* block) {
  IRNode* inst = block->code;
  while (inst != NULL && inst->block == block &&
         inst->opcode == IR_OP(ssavar)) {
    inst = IRNext(inst);
  }
  return (inst != NULL && inst->block == block && inst->opcode == IR_OP(phi))
             ? inst
             : NULL;
}

// Traverse the dominator tree depth first.  At each node, find all the variable
// definitions and push them onto a stack associated with that variable.  The
// stack contains references to the IRNode representing the variable.
static void RenameVariables(Generator* gen, BasicBlock* block,
                            Map* var_stacks, const Vector* phi_info) {
  // Push all variable definitions onto the var_stack.
  for (size_t i = 0; i < block->defined_vars.length; i++) {
    Symbol* sym = block->defined_vars.values[i].key.p;
    Vector* stack = FindVariableStack(var_stacks, sym);
    IRNode* var;
    // Either duplicate the top of the stack or add the original variable
    // to the stack.
    if (stack->length == 0) {
      var = GeneratorGetVariable(gen, sym);
    } else {
      var = stack->value.p[stack->length - 1];
    }
    VectorPush(stack, var);
  }

  // Now traverse all nodes in the block and:
  // 1. For each var definition, add a new 'ssavar' IR node and set the top
  //    stack entry for the symbol to that node.
  // 2. For each var reference, replace the IR node's variable reference
  //    with the most recent ssavar IR node.
  IRNode* inst = block->code;
  while (inst != NULL && IRPrev(inst) != block->end_code) {
    if (IRIsVarDef(inst) && inst->opcode != IR_OP(setbit)) {
      // Node defines a variable.
      if (inst->opcode == IR_OP(phi)) {
        // A PHI node doesn't have any references to the variables yet.
        RenameTopVariable(var_stacks, inst->var.def, inst);
      } else {
        assert(IRIsStore(inst));
        IRNode* ref = FindVariableReference(inst, inst->var.def);
        assert(ref != NULL);
        
        // Returning a struct doesn't create an SSA var.  Neither does a store
        // through a loaded pointer (for example `this->member = value`): that
        // mutates the pointee, not the pointer variable used to form the
        // address.  Treating the latter as a pointer definition leaves the
        // newly-created SSA version uninitialized.
        if (ref->opcode != IR_OP(structreturn) && ref == inst) {
          IRNode* ssavar = NewIRSSAVar(inst->var.def);
          ssavar->value_state = inst->value_state;
#if 0
          // Emit ssavar at beginning of entry basic block.
          BasicBlockInsertVar(gen, gen->entry_block, ssavar);
#else
          BasicBlockInsertVar(gen, ref->block, ssavar);
#endif
          RenameTopVariable(var_stacks, inst->var.def, ssavar);
          IRReplaceInput(ref, 0, ssavar);
        }
      }
    } else if (IRIsVarRef(inst)) {
      // Node references a variable.  Usually a load; `adda` is also marked
      // when the use is the address of a member of a reference parameter
      // (`__other.field`).  The first input is replaced by the IRNode at the
      // top of the var stack for the symbol.
      assert(IRIsLoad(inst) || inst->opcode == IR_OP(adda));
      IRNode* ref = FindVariableReference(inst, inst->var.def);
      assert(ref != NULL);
      IRNode* var = GetTopVariable(var_stacks, inst->var.use);
      if (var != NULL) {
        IRReplaceInput(ref, 0, var);
      }
    }
    inst = IRNext(inst);
  }

  // Record incoming values for PHI nodes in all CFG successors using the
  // active rename stacks (Cytron et al.), avoiding per-(phi, pred) graph walks.
  for (size_t e = 0; e < block->out_edges.length; e++) {
    BlockId succ_id = (BlockId)block->out_edges.value.w[e];
    if (succ_id < 0 || (size_t)succ_id >= gen->basic_blocks.length) {
      continue;
    }
    PhiBlockInfo* info = phi_info->value.p[succ_id];
    if (info == NULL) {
      continue;
    }
    bool duplicate_succ = false;
    for (size_t prev = 0; prev < e; prev++) {
      if ((BlockId)block->out_edges.value.w[prev] == succ_id) {
        duplicate_succ = true;
        break;
      }
    }
    if (duplicate_succ) {
      continue;
    }
    BasicBlock* succ = VectorGet(&gen->basic_blocks, succ_id);
    IRNode* first_phi = FirstPhiInBlock(succ);
    for (size_t k = 0; k < succ->in_edges.length; k++) {
      if ((BlockId)succ->in_edges.value.w[k] != block->block_id) {
        continue;
      }
      IRNode* phi_inst = first_phi;
      size_t p = 0;
      while (phi_inst != NULL && phi_inst->block == succ &&
             phi_inst->opcode == IR_OP(phi)) {
        IRVariable* phi = (IRVariable*)phi_inst;
        // An argument (or other symbol) that this predecessor never
        // defined has nothing on the rename stack.  Its value on that
        // edge is still the pooled variable — typically the incoming
        // parameter — so record that rather than leaving a NULL hole.
        // Skipping the operand makes the phi shorter than in_edges and
        // lets later passes treat the back-edge definition as the only
        // version of an argument that is also live on entry.
        IRNode* reaching = GetTopVariable(var_stacks, phi->symbol);
        if (reaching == NULL) {
          reaching = GeneratorGetVariable(gen, phi->symbol);
        }
        info->inputs.value.p[p * info->num_preds + k] = reaching;
        p++;
        phi_inst = IRNext(phi_inst);
      }
    }
  }

  // Process all blocks dominated by this one.
  for (size_t i = 0; i < block->dominatees.length; i++) {
    BasicBlock* b =
        VectorGet(&gen->basic_blocks, (BlockId)block->dominatees.value.p[i]);
    RenameVariables(gen, b, var_stacks, phi_info);
  }

  // Pop all stacks for all defined vars.
  for (size_t i = 0; i < block->defined_vars.length; i++) {
    Symbol* sym = block->defined_vars.values[i].key.p;
    Vector* stack = FindVariableStack(var_stacks, sym);

    // Store the most recent IRNode assigned to the defined variable to the
    // value held in the defined_vars map for this symbol.  This allows us
    // to know what SSA variable to use for the PHI node inputs.
    block->defined_vars.values[i].value.p = stack->value.p[stack->length - 1];
    VectorPop(stack);
  }
}

static void InsertPhiNodes(Generator* gen) {
  // Inserting PHI nodes in basic blocks adds a new variable definition to the
  // block.  We need to keep trying until we get all the PHI nodes inserted.
  bool changed;

  do {
    changed = false;
    for (size_t i = 0; i < gen->basic_blocks.length; i++) {
      BasicBlock* block = gen->basic_blocks.value.p[i];
      for (size_t j = 0; j < block->defined_vars.length; j++) {
        Symbol* sym = block->defined_vars.values[j].key.p;
        BitSetIterator it;
        BitSetIteratorStart(&it, &block->dominance_frontier);
        while (!BitSetIteratorDone(&it)) {
          BasicBlock* df_node =
              VectorGet(&gen->basic_blocks, (BlockId)BitSetIteratorValue(&it));

          // Insert PHI node into block.  This will not add the a PHI node to
          // the same variable more than once.  It returns true if it adds a new
          // PHI node.
          bool new_phi = BasicBlockInsertPhi(gen, df_node, sym);
          if (new_phi) {
            // We've added a new PHI node.  This defines a new variable in the
            // destination block.  Add it.
            MapKeyValue kv;
            kv.key.p = sym;
            kv.value.p = NULL;
            MapInsert(&df_node->defined_vars, kv);
          }
          changed |= new_phi;
          BitSetIteratorNext(&it);
        }
      }
    }
  } while (changed);
}

static void AddPhiInputs(Generator* gen, BasicBlock* block,
                         const PhiBlockInfo* info) {
  if (info == NULL) {
    return;
  }
  IRNode* inst = FirstPhiInBlock(block);
  size_t p = 0;
  while (inst != NULL && inst->block == block && inst->opcode == IR_OP(phi)) {
    for (size_t k = 0; k < info->num_preds; k++) {
      IRNode* latest_var = info->inputs.value.p[p * info->num_preds + k];
      // Every predecessor must contribute an operand so inputs line up
      // with in_edges.  A NULL slot means rename never saw a definition
      // on that edge; fall back to the pooled variable (see rename).
      if (latest_var == NULL) {
        latest_var = GeneratorGetVariable(gen, ((IRVariable*)inst)->symbol);
      }
      if (latest_var != NULL) {
        IRAddInput(inst, latest_var, false);
      }
    }
    p++;
    inst = IRNext(inst);
  }
}

// Map entry comparison function for comparing a map whose keys are Symbol
// pointers.  Order by address rather than by the (truncated) difference between
// the two: symbols allocated far enough apart differ by a multiple of 2^32, so
// the low 32 bits of the difference can be zero or carry the wrong sign, making
// the map's binary search miss a key that is present.
static int SymbolCompare(const void* a, const void* b) {
  uintptr_t s1 = (uintptr_t)((MapKeyValue*)a)->key.p;
  uintptr_t s2 = (uintptr_t)((MapKeyValue*)b)->key.p;

  if (s1 == s2) {
    return 0;
  }
  return s1 < s2 ? -1 : 1;
}

// Rename all variables in basic blocks to generate a Static Single Assignment
// to them.
static void GeneratorRenameVariables(Generator* gen, const Vector* phi_info) {
  // We need a mapping for each variable to a stack of values it has been
  // renamed to.
  Map var_stacks;
  MapInit(&var_stacks, SymbolCompare);

  // Perform the rename.
  RenameVariables(gen, gen->entry_block, &var_stacks, phi_info);

  // Clean up.
  for (size_t i = 0; i < var_stacks.length; i++) {
    VectorDelete(var_stacks.values[i].value.p);
  }
  MapDestruct(&var_stacks);
}

// Convert the generated IR to Static Single Assignment (SSA) form.
void GeneratorConvertToSSA(Generator* gen) {
  // Insert PHI nodes for all variables.
  InsertPhiNodes(gen);

  size_t num_blocks = gen->basic_blocks.length;
  Vector phi_info;
  VectorInit(&phi_info);
  VectorResize(&phi_info, num_blocks);
  for (size_t i = 0; i < num_blocks; i++) {
    BasicBlock* b = gen->basic_blocks.value.p[i];
    if (b->in_edges.length == 0) {
      continue;
    }
    size_t num_phis = 0;
    for (IRNode* n = FirstPhiInBlock(b);
         n != NULL && n->block == b && n->opcode == IR_OP(phi); n = IRNext(n)) {
      num_phis++;
    }
    if (num_phis > 0) {
      PhiBlockInfo* info = calloc(1, sizeof(PhiBlockInfo));
      info->num_phis = num_phis;
      info->num_preds = b->in_edges.length;
      VectorInit(&info->inputs);
      VectorResize(&info->inputs, num_phis * b->in_edges.length);
      phi_info.value.p[i] = info;
    }
  }

  // Rename all variables, creating a single assignment to each.
  GeneratorRenameVariables(gen, &phi_info);

  // Add inputs to all phi nodes in the blocks in exact in_edges order.
  for (size_t i = 0; i < num_blocks; i++) {
    AddPhiInputs(gen, gen->basic_blocks.value.p[i], phi_info.value.p[i]);
  }
  VectorDestructWithContents(&phi_info, PhiBlockInfoDestruct,
                             /*free_element=*/true);
}

//
// Remove all SSA transformations.
//

// Remove phi nodes from the code.  The phi nodes are always
// at the beginning of the block.  To remove them we reassign
// all the nodes referring to them (their outputs) to their
// first input.  This input will be an SSA variable (ssavar IR node) and
// will be removed in a subsequent pass.
static void RemovePhiNodes(Generator* gen, BasicBlock* block) {
  IRNode* inst = block->code;
  // ssavar nodes in the block are before the phi nodes.
  while (inst != NULL && inst->opcode == IR_OP(ssavar)) {
    inst = IRNext(inst);
  }
  while (inst != NULL && inst->opcode == IR_OP(phi)) {
    IRNode* next = IRNext(inst);

    // Replace all references to the PHI node with a reference the
    // original var node
    IRNode* input = GeneratorGetVariable(gen, inst->var.def);
    assert(input != NULL);

    size_t i = 0;
    while (i < inst->outputs.length) {
      IRNode* node = inst->outputs.value.p[i];
      bool modified = false;
      for (size_t j = 0; j < node->inputs.length; j++) {
        if (node->inputs.value.p[j] == inst) {
          IRReplaceInput(node, j, input);
          modified = true;
          break;
        }
      }
      if (!modified) {
        i++;
      }
    }

    BasicBlockRemoveInstruction(gen, block, inst);
    inst = next;
  }
}

// Remove all SSA varaibles.  Each ssavar node is removed and all references
// to it are replaced by a reference to the actual (pooled) variable for
// which it was initially created.
static void RemoveSSAVariables(Generator* gen, BasicBlock* block) {
  if (block->code == NULL || block->end_code == NULL) {
    return;
  }
  // Removing the block's last instructions moves end_code (possibly to NULL),
  // so fix the stopping point before mutating the block.
  IRNode* stop = IRNext(block->end_code);
  IRNode* inst = block->code;
  while (inst != NULL && inst != stop) {
    IRNode* next = IRNext(inst);
    if (inst->opcode == IR_OP(ssavar)) {
      // This is an SSA variable, remove it.

      IRVariable* var = (IRVariable*)inst;

      // Find the pooled real variable and replace all references to
      // the instruction being removed by a reference to the variable node.
      IRNode* input = GeneratorGetVariable(gen, var->symbol);
      size_t i = 0;
      while (i < inst->outputs.length) {
        IRNode* node = inst->outputs.value.p[i];
        bool modified = false;
        for (size_t j = 0; j < node->inputs.length; j++) {
          if (node->inputs.value.p[j] == inst) {
            IRReplaceInput(node, j, input);
            modified = true;
            break;
          }
        }
        if (!modified) {
          i++;
        }
      }

      BasicBlockRemoveInstruction(gen, block, inst);
    }
    inst = next;
  }
}

void GeneratorRemoveSSA(Generator* gen) {
  // Pass 1: remove phi nodes.
  for (size_t i = 0; i < gen->basic_blocks.length; i++) {
    RemovePhiNodes(gen, gen->basic_blocks.value.p[i]);
  }

  // Pass 2: remove SSA variables.
  for (size_t i = 0; i < gen->basic_blocks.length; i++) {
    RemoveSSAVariables(gen, gen->basic_blocks.value.p[i]);
  }
}
