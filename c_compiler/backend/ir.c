//
//  ir.c
//  c_compiler
//
//  Created by David Allison on 11/21/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "ir.h"
#include "basic_block.h"
#include "compiler.h"
#include "member_pointer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>

// To avoid passing this around to lots of functions.
static SourceLocation current_location;

void IRSetLocation(SourceLocation loc) {
  current_location = loc;
}

static struct {
  IROpcode opcode;
  const char* name;
} opcodes[] = {
    {IR_OP(nop), "nop"},
    {IR_OP(tmp), "tmp"},

    // Constants.
    {IR_OP(const32), "const32"},
    {IR_OP(const8), "const8"},
    {IR_OP(const16), "const16"},
    {IR_OP(const64), "const64"},
    {IR_OP(constf), "constf"},
    {IR_OP(constd), "constd"},
    {IR_OP(consta), "consta"},

    // Moves.
    {IR_OP(movi), "movi"},
    {IR_OP(movf), "movf"},
    {IR_OP(movd), "movd"},
    {IR_OP(mova), "mova"},

//    {IR_OP(rmovi), "rmovi"},
//    {IR_OP(rmovf), "rmovf"},
//    {IR_OP(rmovd), "rmovd"},
//    {IR_OP(rmova), "rmova"},

    {IR_OP(label), "label"},
    {IR_OP(named_label), "namedlabel"},

    // loads.
    {IR_OP(load32), "load32"},
    {IR_OP(load8), "load8"},
    {IR_OP(load64), "load64"},
    {IR_OP(load16), "load16"},
    {IR_OP(loadu32), "loadu32"},
    {IR_OP(loadu8), "loadu8"},
    {IR_OP(loadu16), "loadu16"},
    {IR_OP(loadf), "loadf"},
    {IR_OP(loadd), "loadd"},
    {IR_OP(loada), "loada"},
    {IR_OP(structarg), "structarg"},
    {IR_OP(vectorarg), "vectorarg"},

    // stores.
    {IR_OP(store32), "store32"},
    {IR_OP(store8), "store8"},
    {IR_OP(store16), "store16"},
    {IR_OP(store64), "store64"},
    {IR_OP(storef), "storef"},
    {IR_OP(stored), "stored"},
    {IR_OP(storea), "storea"},

    {IR_OP(getbit), "getbit"},

    // Store bit field in value of given size.
    {IR_OP(setbit), "setbit"},

    // Add.
    {IR_OP(addi), "addi"},
    {IR_OP(addf), "addf"},
    {IR_OP(addd), "addd"},
    {IR_OP(adda), "adda"},

    // Subtract.
    {IR_OP(subi), "subi"},
    {IR_OP(subf), "subf"},
    {IR_OP(subd), "subd"},
    {IR_OP(suba), "suba"},

    // Multiply.
    {IR_OP(muli), "muli"},
    {IR_OP(mulf), "mulf"},
    {IR_OP(muld), "muld"},

    // Divide.
    {IR_OP(divi), "divi"},
    {IR_OP(divf), "divf"},
    {IR_OP(divd), "divd"},

    // Modulus.
    {IR_OP(modi), "modi"},

    // Shifts.
    {IR_OP(lsri), "lsri"},
    {IR_OP(asri), "asri"},
    {IR_OP(lsli), "lsli"},
    {IR_OP(rotli), "rotli"},
    {IR_OP(rotri), "rotri"},
    {IR_OP(clzi), "clzi"},
    {IR_OP(ctzi), "ctzi"},
    {IR_OP(popcounti), "popcounti"},

    // Bitwise.
    {IR_OP(ori), "ori"},
    {IR_OP(andi), "andi"},
    {IR_OP(xori), "xori"},

    {IR_OP(noti), "noti"},
    {IR_OP(nota), "nota"},
    {IR_OP(onescomp), "onescomp"},
    {IR_OP(negi), "negi"},
    {IR_OP(negf), "negf"},
    {IR_OP(negd), "negd"},

    {IR_OP(vadd), "vadd"},
    {IR_OP(vsub), "vsub"},
    {IR_OP(vmul), "vmul"},
    {IR_OP(vdiv), "vdiv"},
    {IR_OP(vmod), "vmod"},
    {IR_OP(vlsl), "vlsl"},
    {IR_OP(vlsr), "vlsr"},
    {IR_OP(vasr), "vasr"},
    {IR_OP(vand), "vand"},
    {IR_OP(vor), "vor"},
    {IR_OP(vxor), "vxor"},
    {IR_OP(vneg), "vneg"},
    {IR_OP(vonescomp), "vonescomp"},
    {IR_OP(vcmpeq), "vcmpeq"},
    {IR_OP(vcmpne), "vcmpne"},
    {IR_OP(vcmplt), "vcmplt"},
    {IR_OP(vcmple), "vcmple"},
    {IR_OP(vcmpgt), "vcmpgt"},
    {IR_OP(vcmpge), "vcmpge"},
    {IR_OP(vcmpltu), "vcmpltu"},
    {IR_OP(vcmpleu), "vcmpleu"},
    {IR_OP(vcmpgtu), "vcmpgtu"},
    {IR_OP(vcmpgeu), "vcmpgeu"},

    // Compares.
    {IR_OP(cmpeqi), "cmpeqi"},
    {IR_OP(cmpnei), "cmpnei"},
    {IR_OP(cmplti), "cmplti"},
    {IR_OP(cmplei), "cmplei"},
    {IR_OP(cmpgti), "cmpgti"},
    {IR_OP(cmpgei), "cmpgei"},

    {IR_OP(cmpeqf), "cmpeqf"},
    {IR_OP(cmpnef), "cmpnef"},
    {IR_OP(cmpltf), "cmpltf"},
    {IR_OP(cmplef), "cmplef"},
    {IR_OP(cmpgtf), "cmpgtf"},
    {IR_OP(cmpgef), "cmpgef"},

    {IR_OP(cmpeqd), "cmpeqd"},
    {IR_OP(cmpned), "cmpned"},
    {IR_OP(cmpltd), "cmpltd"},
    {IR_OP(cmpled), "cmpled"},
    {IR_OP(cmpgtd), "cmpgtd"},
    {IR_OP(cmpged), "cmpged"},

    {IR_OP(cmpeqa), "cmpeqa"},
    {IR_OP(cmpnea), "cmpnea"},
    {IR_OP(cmplta), "cmplta"},
    {IR_OP(cmplea), "cmplea"},
    {IR_OP(cmpgta), "cmpgta"},
    {IR_OP(cmpgea), "cmpgea"},

    {IR_OP(cmp3wayi), "cmp3wayi"},
    {IR_OP(cmp3wayu), "cmp3wayu"},
    {IR_OP(cmp3wayf), "cmp3wayf"},
    {IR_OP(cmp3wayd), "cmp3wayd"},
    {IR_OP(cmp3waya), "cmp3waya"},

    // Relative branches.
    {IR_OP(btrue), "btrue"},
    {IR_OP(bfalse), "bfalse"},
    {IR_OP(bra), "bra"},
    {IR_OP(cbra), "cbra"},
    {IR_OP(indirect_bra), "indirect_bra"},

    // Call and return.
    {IR_OP(calla), "calla"},
    {IR_OP(ret), "ret"},

    // Procedure entry and exit.
    {IR_OP(enter), "enter"},
    {IR_OP(leave), "leave"},

    {IR_OP(localvar), "localvar"},
    {IR_OP(externvar), "externvar"},
    {IR_OP(argument), "argument"},
    {IR_OP(staticvar), "staticvar"},
    {IR_OP(tempvar), "tempvar"},
    {IR_OP(ssavar), "ssavar"},

    {IR_OP(structreturn), "structreturn"},
    {IR_OP(addressof), "addressof"},

    {IR_OP(literalref), "literalref"},
    {IR_OP(loc), "loc"},
    {IR_OP(observable_checkpoint), "observable_checkpoint"},
    {IR_OP(prefetch), "prefetch"},
    {IR_OP(named_label), "label"},

    {IR_OP(pusharg), "pusharg"},

    {IR_OP(resulti), "resulti"},
    {IR_OP(resultf), "resultf"},
    {IR_OP(resultd), "resultd"},
    {IR_OP(resulta), "resulta"},
    {IR_OP(resultv), "resultv"},
    {IR_OP(capturev), "capturev"},
    {IR_OP(resultagg), "resultagg"},
    {IR_OP(captureagg), "captureagg"},

    {IR_OP(i2f), "i2f"},
    {IR_OP(i2d), "i2d"},
    {IR_OP(f2d), "f2d"},
    {IR_OP(d2f), "d2f"},
    {IR_OP(f2i), "f2i"},
    {IR_OP(d2i), "d2i"},

    {IR_OP(zeroextendi), "zeroextendi"},
    {IR_OP(signextendi), "signextendi"},
  {IR_OP(aligni), "signextendi"},

    {IR_OP(memzero), "memzero"},
    {IR_OP(memcpy), "memcpy"},
    {IR_OP(cast), "cast"},
  
    {IR_OP(phi), "phi"},
    {IR_OP(asm), "asm"},
    {IR_OP(nrvoval), "nvroval"},

  {IR_OP(decsp), "decsp"},
  {IR_OP(savesp), "savesp"},
  {IR_OP(frameaddr), "frameaddr"},
  {IR_OP(restoresp), "restoresp"},

    {IR_OP(builtin_va_start), "builtin_va_start"},
    {IR_OP(builtin_va_arg), "builtin_va_arg"},
    {IR_OP(builtin_va_end), "builtin_va_end"},
    {IR_OP(builtin_va_copy), "builtin_va_copy"},

    {IR_OP(atomic_load), "atomic_load"},
    {IR_OP(atomic_store), "atomic_store"},
    {IR_OP(atomic_fetch_add), "atomic_fetch_add"},
    {IR_OP(atomic_fetch_sub), "atomic_fetch_sub"},
    {IR_OP(atomic_add_fetch), "atomic_add_fetch"},
    {IR_OP(atomic_sub_fetch), "atomic_sub_fetch"},
    {IR_OP(atomic_exchange), "atomic_exchange"},
    {IR_OP(atomic_compare_exchange_bool), "atomic_compare_exchange_bool"},
    {IR_OP(atomic_compare_exchange_val), "atomic_compare_exchange_val"},
    {IR_OP(atomic_compare_exchange_n), "atomic_compare_exchange_n"},
    {IR_OP(atomic_fence), "atomic_fence"},
  
  {IR_OP(inc8), "inc8"},
  {IR_OP(inc16), "inc16"},
  {IR_OP(inc32), "inc32"},
  {IR_OP(inc64), "inc64"},
  {IR_OP(uinc8), "uinc8"},
  {IR_OP(uinc16), "uinc16"},
  {IR_OP(uinc32), "uinc32"},
  {IR_OP(uinc64), "uinc64"},
 {IR_OP(inca), "inca"},
  {IR_OP(incf), "incf"},
  {IR_OP(incd), "incd"},
  
    {IR_OP(dec8), "dec8"},
    {IR_OP(dec16), "dec16"},
    {IR_OP(dec32), "dec32"},
    {IR_OP(dec64), "dec64"},
  {IR_OP(udec8), "udec8"},
  {IR_OP(udec16), "udec16"},
  {IR_OP(udec32), "udec32"},
  {IR_OP(udec64), "udec64"},
   {IR_OP(deca), "deca"},
    {IR_OP(decf), "decf"},
    {IR_OP(decd), "decd"},
  };

const char* IROpcodeName(IROpcode opcode) {
  for (int i = 0; i < last_ir_opcode; i++) {
    if (opcodes[i].opcode == opcode) {
      return opcodes[i].name;
    }
  }
  return "unknown";
}

static int next_ir_id = 1;

void IRResetNodeId() { next_ir_id = 1; }

void IRRenumberList(List* code) {
  IRResetNodeId();
  if (code == NULL) {
    return;
  }
  for (ListElement* e = code->first; e != NULL; e = e->next) {
    ((IRNode*)e)->id = next_ir_id++;
  }
}

static IRVariable* IRAddressVariable(IRNode* origin) {
  IRNode* inst = origin;
  int steps = 0;
  while (inst != NULL && steps++ < 32) {
    if (IRIsVariable(inst)) {
      return (IRVariable*)inst;
    }
    if (inst->inputs.length == 0) {
      break;
    }
    if (IRIsLoad(inst) || IRIsStore(inst) || inst->opcode == IR_OP(adda) ||
        inst->opcode == IR_OP(addressof)) {
      inst = (IRNode*)inst->inputs.value.p[0];
      continue;
    }
    break;
  }
  return NULL;
}

void IRRepairVarDefUse(List* code) {
  if (code == NULL) {
    return;
  }
  for (ListElement* e = code->first; e != NULL; e = e->next) {
    IRNode* node = (IRNode*)e;
    if ((node->flags & kIRVarDef) != 0) {
      IRVariable* var = IRAddressVariable(node);
      if (var != NULL && var->symbol != NULL) {
        node->var.def = var->symbol;
      } else {
        node->flags &= ~kIRVarDef;
        node->var.def = NULL;
      }
    }
    if ((node->flags & kIRVarUse) != 0) {
      IRVariable* var = IRAddressVariable(node);
      if (var != NULL && var->symbol != NULL) {
        node->var.use = var->symbol;
      } else {
        node->flags &= ~kIRVarUse;
        node->var.use = NULL;
      }
    }
  }
}

static bool IRWritesVariable(IRNode* inst, IRNode* var) {
  if ((inst->flags & kIRVarDef) != 0 && inst->var.def != NULL &&
      inst->var.def == ((IRVariable*)var)->symbol) {
    return true;
  }
  return inst->inputs.length > 0 && inst->inputs.value.p[0] == var &&
         (IRIsStore(inst) || inst->opcode == IR_OP(memcpy) ||
          inst->opcode == IR_OP(memzero));
}

// An argument or local variable whose address is never taken and that is
// written at most once (before `load`) keeps that value for the rest of the
// function.
static bool IRVariableNeverRedefinedAfter(IRNode* load, IRNode* var) {
  Symbol* symbol = ((IRVariable*)var)->symbol;
  if (symbol == NULL || symbol->flags.address_taken) {
    return false;
  }
  IRNode* single_store = NULL;
  for (size_t i = 0; i < var->outputs.length; i++) {
    IRNode* user = var->outputs.value.p[i];
    if (IRIsLoadOnly(user) && user->inputs.value.p[0] == var) {
      continue;
    }
    if (var->opcode != IR_OP(argument) && IRIsStoreOnly(user) &&
        user->inputs.length == 2 && user->inputs.value.p[0] == var &&
        single_store == NULL) {
      single_store = user;
      continue;
    }
    return false;
  }
  if (single_store == NULL) {
    return var->opcode == IR_OP(argument);
  }
  if (single_store->block == NULL || load->block == NULL) {
    return false;
  }
  if (single_store->block == load->block) {
    for (IRNode* inst = IRNext(single_store);
         inst != NULL && inst->block == load->block; inst = IRNext(inst)) {
      if (inst == load) {
        return true;
      }
    }
    return false;
  }
  return BitSetContains(&load->block->dominators, single_store->block->block_id) &&
         BitSetCount(&single_store->block->in_back_edges) == 0 &&
         single_store->block->loop_nesting == 0;
}

bool IRLoadedVariableRedefinedBeforeUse(IRNode* load) {
  if (load == NULL || load->inputs.length == 0 ||
      !IRIsVariable(load->inputs.value.p[0])) {
    return false;
  }
  IRNode* var = load->inputs.value.p[0];
  if (IRVariableNeverRedefinedAfter(load, var)) {
    return false;
  }
  size_t remaining = load->outputs.length;
  for (IRNode* inst = IRNext(load); inst != NULL && remaining > 0;
       inst = IRNext(inst)) {
    if (inst->block != load->block) {
      return true;
    }
    for (size_t i = 0; i < load->outputs.length; i++) {
      if (load->outputs.value.p[i] == inst) {
        remaining--;
      }
    }
    if (remaining > 0 && IRWritesVariable(inst, var)) {
      return true;
    }
  }
  return remaining > 0;
}

void IRInit(IRNode* inst, IROpcode opcode) {
  ListElementInit(&inst->header);
  inst->id = next_ir_id++;
  inst->opcode = opcode;
  VectorInit(&inst->inputs);
  VectorInit(&inst->outputs);
  inst->block = NULL;
  inst->flags = 0;
  inst->data.ptr = NULL;
  inst->data.ivalue = 0;
  inst->data.lvalue = 0;
  inst->var.def = NULL;
  inst->type = NULL;
  inst->value_state = kValueStateValid;
  inst->location = current_location;
  inst->aux = NULL;
  inst->dest = NULL;
}

void IRDestruct(IRNode* inst) {
  VectorDestruct(&inst->inputs);
  VectorDestruct(&inst->outputs);
  TypeRecordDelete(inst->type);
}

void IRDelete(IRNode* inst) {
  IRDestruct(inst);
  free(inst);
}

IRNode* NewIR(IROpcode opcode) {
  IRNode* inst = malloc(sizeof(IRNode));
  IRInit(inst, opcode);
  return inst;
}

IRNode* IRNext(IRNode* node) { return (IRNode*)node->header.next; }

IRNode* IRPrev(IRNode* node) { return (IRNode*)node->header.prev; }

IRNode* IRSetType(IRNode* node, TypeRecord* type) {
  if (type == NULL || type == node->type) {
    return node;
  }
  if (node->type != NULL) {
    // Replacing a type.
    TypeRecordDelete(node->type);
  }
  TypeRecordIncRef(type);
  node->type = type;
  return node;
}

bool IRInList(IRNode* node) {
  return node->header.next != NULL || node->header.prev != NULL;
}

static void IRRecomputeValueState(IRNode* node) {
  if (node == NULL || node->inputs.length == 0 ||
      node->opcode == IR_OP(addressof) ||
      node->opcode == IR_OP(observable_checkpoint)) {
    return;
  }
  if ((node->flags & kIRInvalidValueDefinition) != 0) {
    IRNode* storage = node->inputs.value.p[0];
    while (storage != NULL && storage->opcode == IR_OP(addressof) &&
           storage->inputs.length != 0) {
      storage = storage->inputs.value.p[0];
    }
    if (storage != NULL && IRIsVariable(storage)) {
      storage->value_state = node->value_state;
    }
    return;
  }
  if ((IRIsStoreOnly(node) || node->opcode == IR_OP(memcpy) ||
       node->opcode == IR_OP(atomic_store)) &&
      node->inputs.length > 1) {
    IRNode* destination = node->inputs.value.p[0];
    IRNode* source = node->inputs.value.p[1];
    node->value_state =
        source != NULL ? source->value_state : kValueStateValid;
    IRNode* storage = destination;
    while (storage != NULL && storage->opcode == IR_OP(addressof) &&
           storage->inputs.length != 0) {
      storage = storage->inputs.value.p[0];
    }
    if (storage != NULL && IRIsVariable(storage)) {
      storage->value_state = node->value_state;
    }
    return;
  }
  ValueState state = kValueStateValid;
  for (size_t i = 0; i < node->inputs.length; i++) {
    IRNode* input = node->inputs.value.p[i];
    if (input != NULL) {
      state = ValueStateMerge(state, input->value_state);
    }
  }
  node->value_state = state;
}

void IRAddInput(IRNode* from, IRNode* to, bool copy_type) {
  if (to->opcode != IR_OP(label)) {
    // For nodes other than labels we need to have seen the input before
    // we use it.  This will be caused by forgetting to emit the instruction,
    // a common error that will result in failures later.
    assert(IRInList(to));
  }
  VectorAppend(&from->inputs, to);
  VectorAppend(&to->outputs, from);
  if (copy_type) {
    IRSetType(from, to->type);
  }
  IRRecomputeValueState(from);
}

void IRSetVarUse(IRNode* inst, Symbol* var) {
  assert(inst->flags == 0);
  inst->var.use = var;
  inst->flags |= kIRVarUse;
}

void IRSetVarDef(IRNode* inst, Symbol* var) {
  assert(inst->flags == 0);
  inst->var.def = var;
  inst->flags |= kIRVarDef;
}

void IRReplaceInput(IRNode* node, size_t index, IRNode* new) {
  IRNode* existing = node->inputs.value.p[index];

  // The existing input points to an IRNode.  This node will
  // have an output pointing back to this node.  Delete the node
  // from the output list.  Then point the input for this node
  // (at the given index) to the new node and add this node
  // as an output for the new node.
  for (size_t i = 0; i < existing->outputs.length; i++) {
    IRNode* output = existing->outputs.value.p[i];
    if (output == node) {
      VectorDeleteElement(&existing->outputs, i);

      node->inputs.value.p[index] = new;
      VectorAppend(&new->outputs, node);
      IRRecomputeValueState(node);
      return;
    }
  }
  abort();
}

void IRRemoveInput(IRNode* node, size_t index) {
  IRNode* input = node->inputs.value.p[index];
  for (size_t i = 0; i < input->outputs.length; i++) {
    IRNode* output = input->outputs.value.p[i];
    if (output == node) {
      VectorDeleteElement(&input->outputs, i);
      VectorDeleteElement(&node->inputs, index);
      IRRecomputeValueState(node);
      return;
    }
  }
  abort();
}

void IRRemoveNode(IRNode* node) {
  // Remove this node from the outputs of all inputs.
  for (size_t i = 0; i < node->inputs.length; i++) {
    IRNode* input = node->inputs.value.p[i];
    for (size_t j = 0; j < input->outputs.length; j++) {
      if (input->outputs.value.p[j] == node) {
        VectorDeleteElement(&input->outputs, j);
        break;
      }
    }
  }

  // Remove this node from the inputs of all outputs.
  for (size_t i = 0; i < node->outputs.length; i++) {
    IRNode* output = node->outputs.value.p[i];
    for (size_t j = 0; j < output->inputs.length; j++) {
      if (output->inputs.value.p[j] == node) {
        VectorDeleteElement(&output->inputs, j);
        break;
      }
    }
  }
}

IRNode* NewIR1(IROpcode opcode, IRNode* op) {
  IRNode* inst = NewIR(opcode);
  IRAddInput(inst, op, true);
  return inst;
}

IRNode* NewIR2(IROpcode opcode, IRNode* op1, IRNode* op2) {
  IRNode* inst = NewIR(opcode);
  IRAddInput(inst, op1, true);
  IRAddInput(inst, op2, false);
  return inst;
}

IRNode* NewIR3(IROpcode opcode, IRNode* op1, IRNode* op2, IRNode* op3) {
  IRNode* inst = NewIR(opcode);
  IRAddInput(inst, op1, true);
  IRAddInput(inst, op2, false);
  IRAddInput(inst, op3, false);
  return inst;
}

IRNode* NewIR4(IROpcode opcode, IRNode* op1, IRNode* op2, IRNode* op3,
               IRNode* op4) {
  IRNode* inst = NewIR(opcode);
  IRAddInput(inst, op1, true);
  IRAddInput(inst, op2, false);
  IRAddInput(inst, op3, false);
  IRAddInput(inst, op4, false);
  return inst;
}

static struct {
  bool (*type_func)(TypeRecord*);
  IROpcode opcode;
} type_table[] = {
    {TypeUsesFloat32Representation, IR_OP(constf)},
    {TypeUsesFloat64Representation, IR_OP(constd)},
    {TypeIsLongDouble, IR_OP(constd)},
  {TypeIsPointerOrArray, IR_OP(consta)},
  {TypeIsMemberPointer, IR_OP(consta)},
  {TypeIsStructOrUnion, IR_OP(consta)},
    {NULL, IR_OP(nop)},
};

static struct {
  int size;
  IROpcode opcode;
} int_size_to_opcode[] = {
  {1, IR_OP(const8)},
  {2, IR_OP(const16)},
  {4, IR_OP(const32)},
  {8, IR_OP(const64)},
  {0, IR_OP(nop)},
};

static IROpcode IntConstOpcode(TypeRecord* type) {
  int size = 0;
  if (type == NULL) {
    size = compiler->int_size;
  } else if (TypeIsMemberPointerScalar(type)) {
    size = MemberPointerSize(type);
  } else if (TypeIsBitInt(type)) {
    size = type->size;
  } else if (TypeIsShort(type)) {
    size = compiler->short_size;
  } else if (TypeIsBool(type)) {
    size = compiler->bool_size;
  } else if (TypeIsChar16(type)) {
    size = 2;
  } else if (TypeIsChar32(type)) {
    size = 4;
  } else if (TypeIsCharFamily(type)) {
    size = 1;
  } else if (TypeIsLong(type)) {
    size = compiler->long_size;
  } else if (TypeIsLongLong(type)) {
    size = compiler->long_long_size;
  } else if (TypeIsInt128(type)) {
    // 128-bit constants are lowered as two 64-bit words elsewhere. The
    // low-word opcode is only used when a caller still emits a scalar 0.
    size = 8;
  } else if (TypeIsWchar(type)) {
    size = compiler->wchar_size ? compiler->wchar_size : 4;
  } else if (TypeIsInt(type)) {
    size = compiler->int_size;
  } else if (TypeIsEnum(type)) {
    if (type->size <= 0) {
      TypeRecordCalculateSize(type);
    }
    size = type->size;
  } else if (TypeIsIntegral(type)) {
    size = compiler->int_size;
  }
  for (size_t i = 0; int_size_to_opcode[i].size != 0; i++) {
    if (size == int_size_to_opcode[i].size) {
      return int_size_to_opcode[i].opcode;
    }
  }
  abort();
}

static IROpcode ConstantOpcode(TypeRecord* type) {
  if (type == NULL) {
    // Allow default of integer.
    return IntConstOpcode(NULL);
  }
  if (TypeIsNullPointer(type)) {
    return IR_OP(consta);
  }
  if (TypeIsIntegral(type)) {
    return IntConstOpcode(type);
  }
  // Function and array NTTP materialization can leave a function type on a
  // constant that still represents an address.
  if (TypeIsFunction(type)) {
    return IR_OP(consta);
  }
  for (size_t i = 0; type_table[i].type_func != NULL; i++) {
    if (type_table[i].type_func(type)) {
      return type_table[i].opcode;
    }
  }
  if (TypeIsComplex(type)) {
    return IR_OP(consta);
  }
  if (TypeIsReflection(type)) {
    return IR_OP(consta);
  }
  if (type != NULL &&
      (TypeIsUnknown(type) || (type->type & kTypeAuto) != 0)) {
    return IR_OP(consta);
  }
  assert(false);
  return IR_OP(nop);
}

IRNode* NewIntIRConstant(TypeRecord* type, int64_t value) {
  IRConstant* inst = malloc(sizeof(IRConstant));
  IRInit(&inst->base, ConstantOpcode(type));
  inst->value.ivalue = value;
  IRSetType(&inst->base, type);
  return &inst->base;
}

IRNode* NewFloatingPointIRConstant(TypeRecord* type, double value) {
  IRConstant* inst = malloc(sizeof(IRConstant));
  IRInit(&inst->base, ConstantOpcode(type));
  inst->value.fvalue = value;
  IRSetType(&inst->base, type);
  return &inst->base;
}

IRNode* NewIRLocation(SourceLocation location) {
  IRLocation* inst = malloc(sizeof(IRLocation));
  IRInit(&inst->base, IR_OP(loc));
  inst->location = location;
  return &inst->base;
}

IRNode* NewIRNamedLabel(const char* name) {
  IRNamedLabel* inst = malloc(sizeof(IRNamedLabel));
  IRInit(&inst->base, IR_OP(named_label));
  inst->name = name;
  return &inst->base;
}

IRNode* NewIRVariable(Symbol* sym) {
  IRVariable* inst = malloc(sizeof(IRVariable));
  IROpcode op = IR_OP(staticvar);
  if (sym->flags.is_argument) {
    op = IR_OP(argument);
  } else if (sym->flags.is_temp) {
    op = IR_OP(tempvar);
  } else if (sym->flags.is_local) {
    if (!StorageIs(sym->storage, STO(static))) {
      op = IR_OP(localvar);
    }
  } else {
    // Global variable.  If it's extern it will have no storage.
    if (StorageIs(sym->storage, STO(extern))) {
      op = IR_OP(externvar);
    }
  }
  IRInit(&inst->base, op);
  inst->symbol = sym;
  IRSetType(&inst->base, sym->type);
  return &inst->base;
}

// New PHI node.
IRNode* NewIRPhi(Symbol* sym) {
  IRVariable* inst = malloc(sizeof(IRVariable));
  IRInit(&inst->base, IR_OP(phi));
  inst->symbol = sym;
  IRSetType(&inst->base, sym->type);
  return &inst->base;
}

IRNode* NewIRSSAVar(Symbol* sym) {
  IRVariable* inst = malloc(sizeof(IRVariable));
  IRInit(&inst->base, IR_OP(ssavar));
  inst->symbol = sym;
  IRSetType(&inst->base, sym->type);
  return &inst->base;
}

void IRPrint(IRNode* inst, FILE* fp) {
  fprintf(fp, "$%d %s(", inst->id, IROpcodeName(inst->opcode));
  const char* sep = "";
  for (size_t i = 0; i < inst->inputs.length; i++) {
    IRNode* op = (IRNode*)inst->inputs.value.p[i];
    fprintf(fp, "%s$%d", sep, op->id);
    sep = ", ";
  }
  fprintf(fp, ")");
  // Print outputs.
  fprintf(fp, " [");
  sep = "";
  for (size_t i = 0; i < inst->outputs.length; i++) {
    IRNode* op = (IRNode*)inst->outputs.value.p[i];
    fprintf(fp, "%s$%d", sep, op->id);
    sep = ", ";
  }
  fprintf(fp, "]");
  IRConstant* constant = (IRConstant*)inst;
  IRVariable* var = (IRVariable*)inst;
  IRLocation* loc = (IRLocation*)inst;
  switch (inst->opcode) {
    case IR_OP(const32):
    case IR_OP(const8):
    case IR_OP(const16):
    case IR_OP(const64):
    case IR_OP(consta):
      fprintf(fp, " %" PRId64 "", constant->value.ivalue);
      break;
    case IR_OP(constd):
      fprintf(fp, " %g", constant->value.fvalue);
      break;
    case IR_OP(localvar):
    case IR_OP(externvar):
    case IR_OP(argument):
    case IR_OP(staticvar):
    case IR_OP(tempvar):
    case IR_OP(phi):
    case IR_OP(ssavar):
      fprintf(fp, " %s", var->symbol->name.value);
      break;
    case IR_OP(loc): {
      const char* filename;
      int lineno;
      int start;
      int end;
      DecodeSourceLocation(loc->location, &filename, &lineno, &start, &end);
      fprintf(fp, " %s, %d, %d, %d", filename, lineno, start, end);
      break;
    }
    case IR_OP(calla):
      if ((inst->flags & kIRTailCall) != 0) {
        fprintf(fp, " [tail]");
      }
      break;
    default:
      break;
  }
  fprintf(fp, " *%zd", inst->outputs.length);
  if (IRIsVarDef(inst)) {
    fprintf(fp, " DEF %s", inst->var.def->name.value);
  } else if (IRIsVarRef(inst)) {
    fprintf(fp, " REF %s", inst->var.use->name.value);
  }
  if (inst->flags != 0) {
    fprintf(fp, " {");
    const char* sep = "";
    static const char* kFlagNames[] = {
        "vardef",
        "varuse",
        "tailcall",
        "returnjump",
        "rvocall",
        "nrvomarker",
        "jumptablebranch",
        "fakeunsigned",
        "fromcall",
        "stashedcallresult",
        "structreturncall",
        "deferredargreload",
        "deferredargrebuildaddress",
        "asmmemoryclobber",
        "bitwidth64",
        "invalidvaluedefinition",
    };
    size_t flag_name_count = sizeof(kFlagNames) / sizeof(kFlagNames[0]);
    for (size_t i = 0; i < 32; i++) {
      if ((inst->flags & (1u << i)) != 0) {
        if (i < flag_name_count) {
          fprintf(fp, "%s%s", sep, kFlagNames[i]);
        } else {
          fprintf(fp, "%sflag%zu", sep, i);
        }
        sep = ",";
      }
    }
    fprintf(fp, "}");
  }
 
  if (inst->dest != NULL) {
    fprintf(fp, " -> $%d", inst->dest->id);
  }
  fprintf(fp, "\n");
}

bool IRIsBranch(IRNode* node) {
  return node->opcode == IR_OP(btrue) || node->opcode == IR_OP(bfalse) ||
         node->opcode == IR_OP(bra) || node->opcode == IR_OP(cbra) ||
         node->opcode == IR_OP(indirect_bra);
}

bool IRIsUnconditionalBranch(IRNode* node) {
  return node->opcode == IR_OP(bra);
}

bool IRIsConditionalBranch(IRNode* node) {
  return node->opcode == IR_OP(btrue) || node->opcode == IR_OP(bfalse);
}

bool IRIsReturn(IRNode* node) { return node->opcode == IR_OP(ret); }

bool IRIsCall(IRNode* node) { return node->opcode == IR_OP(calla); }

bool IRAsmClobbersMemory(IRNode* node) {
  return node != NULL && node->opcode == IR_OP(asm) &&
         (node->flags & kIRAsmMemoryClobber) != 0;
}

bool IRIsConst(IRNode* node) {
  return node->opcode >= IR_OP(const8) && node->opcode <= IR_OP(consta);
}

bool IRIsZero(IRNode* node) {
  if (!IRIsConst(node)) {
    return false;
  }
  IRConstant* c = (IRConstant*)node;
  if (node->opcode == IR_OP(constf) || node->opcode == IR_OP(constd)) {
    return c->value.fvalue == 0.0;
  }
  return c->value.ivalue == 0;
}

bool IRIsIntConst(IRNode* node) {
  return IRIsConst(node) && node->opcode != IR_OP(constf) && node->opcode != IR_OP(constd);
}

int64_t IRIntConstValue(IRNode* node) {
  IRConstant* c = (IRConstant*)node;
  return c->value.ivalue;
}

bool IRIsVariable(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(localvar):
    case IR_OP(externvar):
    case IR_OP(argument):
    case IR_OP(staticvar):
    case IR_OP(tempvar):
    case IR_OP(ssavar):
    case IR_OP(phi):
    case IR_OP(structreturn):
    case IR_OP(tmp):
      return true;
    default:
      return false;
  }
}

Symbol* IRGetVariableSymbol(IRNode* node) {
  if (node == NULL || !IRIsVariable(node) || node->opcode == IR_OP(tmp) ||
      node->opcode == IR_OP(structreturn)) {
    return NULL;
  }
  return ((IRVariable*)node)->symbol;
}

bool IRIsAutoVariable(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(localvar):
    case IR_OP(tempvar):
      return true;
    default:
      return false;
  }
}

bool IRIsArgument(IRNode* node) { return node->opcode == IR_OP(argument); }

bool IRIsStaticVariable(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(staticvar):
    case IR_OP(externvar):
      return true;
    default:
      return false;
  }
}

bool IRIsThreadVariable(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(staticvar):
    case IR_OP(externvar): {
      IRVariable* var = (IRVariable*)node;
      return StorageIs(var->symbol->storage, STO(thread));
    }
    default:
      return false;
  }
}
bool IRIsVarDef(IRNode* inst) { return (inst->flags & kIRVarDef) != 0; }

bool IRIsVarRef(IRNode* inst) { return (inst->flags & kIRVarUse) != 0; }

bool IRIsConstant(IRNode* inst) {
  switch (inst->opcode) {
    case IR_OP(const32):
    case IR_OP(const8):
    case IR_OP(const16):
    case IR_OP(const64):
    case IR_OP(constf):
    case IR_OP(constd):
    case IR_OP(consta):
      return true;
    default:
      return false;
  }
}

bool IRIsExpression(IRNode* inst) {
  switch (inst->opcode) {
    case IR_OP(const32):
    case IR_OP(const8):
    case IR_OP(const16):
    case IR_OP(const64):
    case IR_OP(constf):
    case IR_OP(constd):
    case IR_OP(consta):

    // Moves.
    case IR_OP(movi):
    case IR_OP(movf):
    case IR_OP(movd):
    case IR_OP(mova):
//    case IR_OP(rmovi):
//    case IR_OP(rmovf):
//    case IR_OP(rmovd):
//    case IR_OP(rmova):
    case IR_OP(tmp):

    case IR_OP(load32):
    case IR_OP(load8):
    case IR_OP(load64):
    case IR_OP(load16):
    case IR_OP(loadu32):
    case IR_OP(loadu8):
    case IR_OP(loadu16):
    case IR_OP(loadf):
    case IR_OP(loadd):
    case IR_OP(loada):
    case IR_OP(structarg):
    case IR_OP(vectorarg):

      // Stores are expressions;
    case IR_OP(store32):
    case IR_OP(store8):
    case IR_OP(store16):
    case IR_OP(store64):
    case IR_OP(storef):
    case IR_OP(stored):
    case IR_OP(storea):

    case IR_OP(addi):
    case IR_OP(addf):
    case IR_OP(addd):
    case IR_OP(adda):

    // Subtract.
    case IR_OP(subi):
    case IR_OP(subf):
    case IR_OP(subd):
    case IR_OP(suba):

    // Multiply.
    case IR_OP(muli):
    case IR_OP(mulf):
    case IR_OP(muld):

    // Divide.
    case IR_OP(divi):
    case IR_OP(divf):
    case IR_OP(divd):

    // Modulus.
    case IR_OP(modi):

    // Shifts.
    case IR_OP(lsri):
    case IR_OP(asri):
    case IR_OP(lsli):
    case IR_OP(rotli):
    case IR_OP(rotri):
    case IR_OP(clzi):
    case IR_OP(ctzi):
    case IR_OP(popcounti):

    // Bitwise.
    case IR_OP(ori):
    case IR_OP(andi):
    case IR_OP(xori):

    case IR_OP(noti):
    case IR_OP(nota):
    case IR_OP(onescomp):
    case IR_OP(negi):
    case IR_OP(negf):
    case IR_OP(negd):
    case IR_OP(vadd):
    case IR_OP(vsub):
    case IR_OP(vmul):
    case IR_OP(vdiv):
    case IR_OP(vmod):
    case IR_OP(vlsl):
    case IR_OP(vlsr):
    case IR_OP(vasr):
    case IR_OP(vand):
    case IR_OP(vor):
    case IR_OP(vxor):
    case IR_OP(vneg):
    case IR_OP(vonescomp):
    case IR_OP(vcmpeq):
    case IR_OP(vcmpne):
    case IR_OP(vcmplt):
    case IR_OP(vcmple):
    case IR_OP(vcmpgt):
    case IR_OP(vcmpge):
    case IR_OP(vcmpltu):
    case IR_OP(vcmpleu):
    case IR_OP(vcmpgtu):
    case IR_OP(vcmpgeu):

    case IR_OP(localvar):   // Local variable.
    case IR_OP(externvar):  // External global variable.
    case IR_OP(argument):   // Function formal argument.
    case IR_OP(staticvar):
    case IR_OP(tempvar):
    case IR_OP(ssavar):  // SSA renamed variable.

    case IR_OP(i2f):
    case IR_OP(i2d):
    case IR_OP(f2d):
    case IR_OP(d2f):
    case IR_OP(f2i):
    case IR_OP(d2i):

    case IR_OP(zeroextendi):
    case IR_OP(signextendi):
    case IR_OP(phi):
    case IR_OP(calla):
    case IR_OP(builtin_va_arg):
    case IR_OP(atomic_load):
    case IR_OP(atomic_fetch_add):
    case IR_OP(atomic_fetch_sub):
    case IR_OP(atomic_add_fetch):
    case IR_OP(atomic_sub_fetch):
    case IR_OP(atomic_exchange):
    case IR_OP(atomic_compare_exchange_bool):
    case IR_OP(atomic_compare_exchange_val):
    case IR_OP(atomic_compare_exchange_n):

    case IR_OP(cmpeqi):
    case IR_OP(cmpnei):
    case IR_OP(cmplti):
    case IR_OP(cmplei):
    case IR_OP(cmpgti):
    case IR_OP(cmpgei):

    case IR_OP(cmpeqf):
    case IR_OP(cmpnef):
    case IR_OP(cmpltf):
    case IR_OP(cmplef):
    case IR_OP(cmpgtf):
    case IR_OP(cmpgef):

    case IR_OP(cmpeqd):
    case IR_OP(cmpned):
    case IR_OP(cmpltd):
    case IR_OP(cmpled):
    case IR_OP(cmpgtd):
    case IR_OP(cmpged):

    case IR_OP(cmpeqa):
    case IR_OP(cmpnea):
    case IR_OP(cmplta):
    case IR_OP(cmplea):
    case IR_OP(cmpgta):
    case IR_OP(cmpgea):

    case IR_OP(cmp3wayi):
    case IR_OP(cmp3wayu):
    case IR_OP(cmp3wayf):
    case IR_OP(cmp3wayd):
    case IR_OP(cmp3waya):

    case IR_OP(literalref):
    case IR_OP(addressof):
    case IR_OP(cast):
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
     return true;
    default:
      return false;
  }
}

bool IRIsCommutative(IRNode* inst) {
  switch (inst->opcode) {
    case IR_OP(addi):
    case IR_OP(addf):
    case IR_OP(addd):
    case IR_OP(adda):

    // Multiply.
    case IR_OP(muli):
    case IR_OP(mulf):
    case IR_OP(muld):

    // Bitwise.
    case IR_OP(ori):
    case IR_OP(andi):
    case IR_OP(xori):
    case IR_OP(vadd):
    case IR_OP(vmul):
    case IR_OP(vand):
    case IR_OP(vor):
    case IR_OP(vxor):
    case IR_OP(vcmpeq):
    case IR_OP(vcmpne):
    case IR_OP(phi):
      return true;
    default:
      return false;
  }
}

// Returns true if the IR node is a comparison.
bool IRIsComparison(IRNode* node) {
  return node->opcode >= IR_OP(cmpeqi) && node->opcode <= IR_OP(cmpgea);
}

bool IRComparisonIsUnsigned(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(cmplta):
    case IR_OP(cmplea):
    case IR_OP(cmpgta):
    case IR_OP(cmpgea):
    case IR_OP(cmp3wayu):
    case IR_OP(cmp3waya):
      return true;
    case IR_OP(cmplti):
    case IR_OP(cmplei):
    case IR_OP(cmpgti):
    case IR_OP(cmpgei):
    case IR_OP(cmp3wayi): {
      IRNode* lhs =
          node->inputs.length != 0 ? node->inputs.value.p[0] : NULL;
      return lhs != NULL && TypeIsUnsigned(lhs->type);
    }
    default:
      return false;
  }
}

bool IRIsStoreOnly(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(store32):
    case IR_OP(store8):
    case IR_OP(store16):
    case IR_OP(store64):
    case IR_OP(storef):
    case IR_OP(stored):
    case IR_OP(storea):
      return true;
    default:
      return false;
  }
}
bool IRIsStore(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(store32):
    case IR_OP(store8):
    case IR_OP(store16):
    case IR_OP(store64):
    case IR_OP(storef):
    case IR_OP(stored):
    case IR_OP(storea):
    case IR_OP(addressof):
    case IR_OP(cast):
    case IR_OP(builtin_va_start):
    case IR_OP(builtin_va_end):
    case IR_OP(builtin_va_arg):
    case IR_OP(builtin_va_copy):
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
    case IR_OP(memzero):
    case IR_OP(memcpy):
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
    // setbit is a pure register insert (word, value, pos, size).  It is not a
    // memory store; treating it as one makes alias analysis report an unknown
    // clobber (decode fails on the word operand) and kills prior field stores
    // before dead-store elimination can coalesce consecutive bitfield writes.
    case IR_OP(capturev):
    case IR_OP(captureagg):
    case IR_OP(vadd):
    case IR_OP(vsub):
    case IR_OP(vmul):
    case IR_OP(vdiv):
    case IR_OP(vmod):
    case IR_OP(vlsl):
    case IR_OP(vlsr):
    case IR_OP(vasr):
    case IR_OP(vand):
    case IR_OP(vor):
    case IR_OP(vxor):
    case IR_OP(vneg):
    case IR_OP(vonescomp):
    case IR_OP(vcmpeq):
    case IR_OP(vcmpne):
    case IR_OP(vcmplt):
    case IR_OP(vcmple):
    case IR_OP(vcmpgt):
    case IR_OP(vcmpge):
    case IR_OP(vcmpltu):
    case IR_OP(vcmpleu):
    case IR_OP(vcmpgtu):
    case IR_OP(vcmpgeu):
     return true;
    default:
      return IRIsIncDec(node);
  }
}

bool IRIsIncDec(IRNode* node) {
  switch (node->opcode) {
      case IR_OP(inc8):
    case IR_OP(inc16):
    case IR_OP(inc32):
    case IR_OP(inc64):
    case IR_OP(inca):
    case IR_OP(incf):
    case IR_OP(incd):
    case IR_OP(dec16):
    case IR_OP(dec32):
    case IR_OP(dec64):
    case IR_OP(deca):
    case IR_OP(decf):
    case IR_OP(decd):
      return true;
    default:
      return false;
  }
}
  
bool IRIsLoad(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(load32):
    case IR_OP(load8):
    case IR_OP(load64):
    case IR_OP(load16):
    case IR_OP(loadu32):
    case IR_OP(loadu8):
    case IR_OP(loadu16):
    case IR_OP(loadf):
    case IR_OP(loadd):
    case IR_OP(loada):
    case IR_OP(structarg):
    case IR_OP(vectorarg):
    case IR_OP(pusharg):
    case IR_OP(addressof):
    case IR_OP(cast):
    case IR_OP(getbit):
      return true;
    default:
      return IRIsIncDec(node);
  }
}


bool IRIsLoadOnly(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(load32):
    case IR_OP(load8):
    case IR_OP(load64):
    case IR_OP(load16):
    case IR_OP(loadu32):
    case IR_OP(loadu8):
    case IR_OP(loadu16):
    case IR_OP(loadf):
    case IR_OP(loadd):
    case IR_OP(loada):
      return true;
    default:
      return false;
  }
}
// A variable node stands for the variable's storage, so an instruction that
// reads or writes through it as its base address is just a read or write of the
// variable and is satisfied equally well by a register.  Anywhere else the node
// appears, its value -- the address of the storage -- is what is wanted, and a
// register variable has no address to give.  Binding a reference is the usual
// case: `int& r = a` stores the address of `a` into `r`, and nothing in the
// front end records that as taking a's address.
bool IRVariableAddressEscapes(IRNode* var_node) {
  for (size_t i = 0; i < var_node->outputs.length; i++) {
    IRNode* user = var_node->outputs.value.p[i];
    if (!IRIsLoadOnly(user) && !IRIsStoreOnly(user) && !IRIsIncDec(user)) {
      return true;
    }
    // A store's value is input 1 and a load has only the base, so the base is
    // input 0 throughout.  Appearing anywhere else means the address is the
    // operand rather than the location.
    for (size_t j = 1; j < user->inputs.length; j++) {
      if (user->inputs.value.p[j] == var_node) {
        return true;
      }
    }
  }
  return false;
}

bool IRIsResult(IRNode* node) {
  switch (node->opcode) {
    case IR_OP(resulti):
    case IR_OP(resultf):
    case IR_OP(resultd):
    case IR_OP(resulta):
    case IR_OP(resultv):
    case IR_OP(resultagg):
       return true;
    default:
      return false;
  }
}

static bool TypeChainIsVolatile(TypeRecord* type) {
  for (TypeRecord* current = type; current != NULL; current = current->next) {
    if (TypeIsVolatile(current)) {
      return true;
    }
  }
  return false;
}

bool IRHasSideEffects(IRNode* node) {
  if (IRIsObservableCheckpoint(node)) {
    return true;
  }
  if (IRIsBranch(node) || IRIsReturn(node) || IRIsCall(node) ||
      IRIsResult(node)) {
    return true;
  }

  // IRIsStore also covers atomics, va_list mutation, inc/dec, memcpy and
  // memzero.  addressof and cast are included by that historical predicate
  // even though they are pure, so exclude those two.
  if (IRIsStore(node) && node->opcode != IR_OP(addressof) &&
      node->opcode != IR_OP(cast)) {
    return true;
  }

  switch (node->opcode) {
    case IR_OP(enter):
    case IR_OP(leave):
    case IR_OP(pusharg):
    case IR_OP(asm):
    case IR_OP(decsp):
    case IR_OP(savesp):
    case IR_OP(frameaddr):
    case IR_OP(restoresp):
      return true;
    default:
      break;
  }

  if (IRIsLoadOnly(node)) {
    if (TypeChainIsVolatile(node->type)) {
      return true;
    }
    for (size_t i = 0; i < node->inputs.length; i++) {
      IRNode* input = node->inputs.value.p[i];
      if (input != NULL && TypeChainIsVolatile(input->type)) {
        return true;
      }
    }
  }
  return false;
}

bool IRIsObservableCheckpoint(IRNode* node) {
  return node != NULL && node->opcode == IR_OP(observable_checkpoint);
}

bool IRCheckpointBetween(IRNode* earlier, IRNode* later) {
  if (earlier == NULL || later == NULL || earlier->block == NULL ||
      earlier->block != later->block) {
    return false;
  }
  for (IRNode* node = IRNext(earlier);
       node != NULL && node->block == earlier->block && node != later;
       node = IRNext(node)) {
    if (IRIsObservableCheckpoint(node)) {
      return true;
    }
  }
  return false;
}
