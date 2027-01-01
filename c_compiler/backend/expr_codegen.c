//
//  expr_codegen.c
//  c_compiler
//
//  Created by David Allison on 11/21/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "expr_codegen.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "compiler.h"
#include "long_double_codegen.h"
#include "constexpr.h"
#include "constexpr_pcode.h"
#include "expr_evaluator.h"
#include "symbol_table.h"
#include "rtti.h"
#include "member_pointer.h"
#include "semantics.h"
#include "statement_codegen.h"
#include "type_special_member.h"
#include "type_template.h"
#include "ast.h"

static bool TypeUsesDoubleIROperations(TypeRecord* type) {
  return TypeUsesFloat64Representation(type);
}

// Table to translate an AST node and type into an IR operation.
static struct {
  ASTOpcode node_op;
  bool (*type_func)(TypeRecord*);
  IROpcode ir_op;
  bool commutative;
} expr_operators[] = {
    {AST_OP(plus), TypeIsIntegral, IR_OP(addi), true},
    {AST_OP(plus), TypeUsesFloat32Representation, IR_OP(addf), true},
    {AST_OP(plus), TypeUsesDoubleIROperations, IR_OP(addd), true},
    {AST_OP(plus), TypeIsPointerOrArray, IR_OP(adda), true},

    {AST_OP(minus), TypeIsIntegral, IR_OP(subi)},
    {AST_OP(minus), TypeUsesFloat32Representation, IR_OP(subf)},
    {AST_OP(minus), TypeUsesDoubleIROperations, IR_OP(subd)},
    {AST_OP(minus), TypeIsPointerOrArray, IR_OP(suba)},

    {AST_OP(mult), TypeIsIntegral, IR_OP(muli), true},
    {AST_OP(mult), TypeUsesFloat32Representation, IR_OP(mulf), true},
    {AST_OP(mult), TypeUsesDoubleIROperations, IR_OP(muld), true},

    {AST_OP(div), TypeIsIntegral, IR_OP(divi)},
    {AST_OP(div), TypeUsesFloat32Representation, IR_OP(divf)},
    {AST_OP(div), TypeUsesDoubleIROperations, IR_OP(divd)},

    {AST_OP(mod), TypeIsIntegral, IR_OP(modi)},

    {AST_OP(lshift), TypeIsIntegral, IR_OP(lsli)},
    {AST_OP(rshiftl), TypeIsIntegral, IR_OP(lsri)},
    {AST_OP(rshifta), TypeIsIntegral, IR_OP(asri)},

    {AST_OP(and), TypeIsIntegral, IR_OP(andi), true},
    {AST_OP(bitor), TypeIsIntegral, IR_OP(ori), true},
    {AST_OP(exor), TypeIsIntegral, IR_OP(xori), true},

    {AST_OP(equal), TypeIsIntegral, IR_OP(cmpeqi), true},
    {AST_OP(noteq), TypeIsIntegral, IR_OP(cmpnei), true},
    {AST_OP(less), TypeIsIntegral, IR_OP(cmplti)},
    {AST_OP(lesseq), TypeIsIntegral, IR_OP(cmplei)},
    {AST_OP(greater), TypeIsIntegral, IR_OP(cmpgti)},
    {AST_OP(greatereq), TypeIsIntegral, IR_OP(cmpgei)},

    {AST_OP(equal), TypeUsesFloat32Representation, IR_OP(cmpeqf), true},
    {AST_OP(noteq), TypeUsesFloat32Representation, IR_OP(cmpnef), true},
    {AST_OP(less), TypeUsesFloat32Representation, IR_OP(cmpltf)},
    {AST_OP(lesseq), TypeUsesFloat32Representation, IR_OP(cmplef)},
    {AST_OP(greater), TypeUsesFloat32Representation, IR_OP(cmpgtf)},
    {AST_OP(greatereq), TypeUsesFloat32Representation, IR_OP(cmpgef)},

    {AST_OP(equal), TypeUsesDoubleIROperations, IR_OP(cmpeqd), true},
    {AST_OP(noteq), TypeUsesDoubleIROperations, IR_OP(cmpned), true},
    {AST_OP(less), TypeUsesDoubleIROperations, IR_OP(cmpltd)},
    {AST_OP(lesseq), TypeUsesDoubleIROperations, IR_OP(cmpled)},
    {AST_OP(greater), TypeUsesDoubleIROperations, IR_OP(cmpgtd)},
    {AST_OP(greatereq), TypeUsesDoubleIROperations, IR_OP(cmpged)},

    {AST_OP(equal), TypeIsPointerOrArray, IR_OP(cmpeqa), true},
    {AST_OP(noteq), TypeIsPointerOrArray, IR_OP(cmpnea), true},
    {AST_OP(equal), TypeIsNullPointer, IR_OP(cmpeqa), true},
    {AST_OP(noteq), TypeIsNullPointer, IR_OP(cmpnea), true},
    {AST_OP(equal), TypeIsMemberPointerScalar, IR_OP(cmpeqa), true},
    {AST_OP(noteq), TypeIsMemberPointerScalar, IR_OP(cmpnea), true},
    {AST_OP(less), TypeIsPointerOrArray, IR_OP(cmplta)},
    {AST_OP(lesseq), TypeIsPointerOrArray, IR_OP(cmplea)},
    {AST_OP(greater), TypeIsPointerOrArray, IR_OP(cmpgta)},
    {AST_OP(greatereq), TypeIsPointerOrArray, IR_OP(cmpgea)},

    // A function designator used as an operand decays to its address, so a
    // comparison against it (e.g. `fp == some_function`) compares pointers.
    {AST_OP(equal), TypeIsFunction, IR_OP(cmpeqa), true},
    {AST_OP(noteq), TypeIsFunction, IR_OP(cmpnea), true},

    {AST_OP(not), TypeIsIntegral, IR_OP(noti)},
    {AST_OP(not), TypeIsPointer, IR_OP(nota)},
    {AST_OP(onescomp), TypeIsIntegral, IR_OP(onescomp)},
    {AST_OP(uminus), TypeIsIntegral, IR_OP(negi)},
    {AST_OP(uminus), TypeUsesFloat32Representation, IR_OP(negf)},
    {AST_OP(uminus), TypeUsesDoubleIROperations, IR_OP(negd)},
 

    {AST_OP(bad), NULL, IR_OP(nop)},
};

// Given an AST node and an operation (might not be the same as node->op),
// return an IR opcode based on the AST operation and node type.
static IROpcode FindIROpcodeForType(TypeRecord* type, ASTOpcode op) {
  for (size_t i = 0; expr_operators[i].node_op != AST_OP(bad); i++) {
    if (expr_operators[i].node_op == op) {
      if (expr_operators[i].type_func(type)) {
        return expr_operators[i].ir_op;
      }
    }
  }
  // During speculative constant evaluation `type` may be NULL (or an otherwise
  // unhandled type) because the callee's body has not been semantically
  // analyzed yet.  Bail out of the fold gracefully rather than aborting; see
  // Compiler::constexpr_codegen_recover.
  if (compiler->constexpr_codegen_recover) {
    longjmp(compiler->constexpr_codegen_abort, 1);
  }
  assert(false);
  return IR_OP(nop);
}

static IROpcode FindIROpcode(ASTNode* node, ASTOpcode op) {
  return FindIROpcodeForType(node->type, op);
}

static bool IsCommutative(ASTOpcode op) {
  for (size_t i = 0; expr_operators[i].node_op != AST_OP(bad); i++) {
    if (expr_operators[i].node_op == op) {
      return expr_operators[i].commutative;
    }
  }
  assert(false);
  return false;
}

// Table to translate a type into a size.
static int Char16Size(void) {
  return 2;
}

static int Char32Size(void) {
  return 4;
}

static int WcharSize(void) {
  return compiler->wchar_size ? compiler->wchar_size : 4;
}

static struct {
  bool (*type_func)(TypeRecord*);
  int (*size_func)(void);
} int_type_sizes[] = {
  {TypeIsChar32, Char32Size},
  {TypeIsChar16, Char16Size},
  {TypeIsWchar, WcharSize},
  {TypeIsShort, ShortSize},
  {TypeIsLong, LongSize},
  {TypeIsLongLong, LongLongSize},
  {TypeIsInt, IntSize},
  {TypeIsChar8, CharSize},
  {TypeIsChar, CharSize},
  {TypeIsBool, BoolSize},
  {NULL, NULL},
};

static struct {
  int size;
  IROpcode signed_load;
  IROpcode unsigned_load;
  IROpcode store;
} int_opcodes[] = {
  {1, IR_OP(load8), IR_OP(loadu8), IR_OP(store8)},
  {2, IR_OP(load16), IR_OP(loadu16), IR_OP(store16)},
  {4, IR_OP(load32), IR_OP(loadu32), IR_OP(store32)},
  {8, IR_OP(load64), IR_OP(load64), IR_OP(store64)},
  {0, IR_OP(nop), IR_OP(nop), IR_OP(nop)},
};

// Table to translate a type into load and store operations.
static struct {
  bool (*type_func)(TypeRecord*);
  IROpcode signed_load;
  IROpcode unsigned_load;
  IROpcode store;
} load_store_ops[] = {
    {TypeUsesFloat32Representation, IR_OP(loadf), IR_OP(loadf),
     IR_OP(storef)},
    {TypeUsesDoubleIROperations, IR_OP(loadd), IR_OP(loadd), IR_OP(stored)},
    {TypeUsesLongDoubleRepresentation, IR_OP(loada), IR_OP(loada),
     IR_OP(storea)},
    {TypeIsInt128, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsPointerOrArray, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsNullPointer, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsMemberPointerScalar, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsFunction, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsStructOrUnion, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsMemberPointerAggregate, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsVector, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {TypeIsComplex, IR_OP(loada), IR_OP(loada), IR_OP(storea)},
    {NULL, IR_OP(nop), IR_OP(nop), IR_OP(nop)},
};

static TypeRecord* ReferenceReferent(TypeRecord* type) {
  if (type != NULL && TypeIsReference(type) && type->next != NULL) {
    return type->next;
  }
  return type;
}

static TypeRecord* LoadStoreType(TypeRecord* type) {
  while (type != NULL && TypeIsReference(type) && type->next != NULL) {
    type = type->next;
  }
  return type;
}

static int IntegralLoadStoreSize(TypeRecord* type) {
  if (type == NULL) {
    return 0;
  }
  if (TypeIsBitInt(type)) {
    return type->size;
  }
  for (size_t i = 0; int_type_sizes[i].type_func != NULL; i++) {
    if (int_type_sizes[i].type_func(type)) {
      return int_type_sizes[i].size_func();
    }
  }
  if (TypeIsEnum(type)) {
    if (type->size <= 0) {
      TypeRecordCalculateSize(type);
    }
    return type->size;
  }
  return 0;
}

IROpcode GetLoadOpcodeForType(TypeRecord* type) {
  type = LoadStoreType(type);
  if (TypeIsPointerOrArray(type) || TypeIsNullPointer(type) ||
      TypeIsMemberPointerScalar(type) || TypeIsFunction(type)) {
    return IR_OP(loada);
  }
  // Get size of integral type from compiler object.
  int size = IntegralLoadStoreSize(type);
  
  // If integral size, translate to opcode.
  if (size > 0) {
    for (size_t i = 0; int_opcodes[i].size != 0; i++) {
      if (int_opcodes[i].size == size) {
        if (TypeIsUnsigned(type)) {
          return int_opcodes[i].unsigned_load;
        } else {
          return int_opcodes[i].signed_load;
        }
      }
    }
  }

  // Not integral, call type inference funcs.  This has to run before the
  // scalar-size fallback: a float is a 4-byte scalar, and treating it as
  // store32/load32 writes the integer result register instead of xmm
  // (`unordered_map`'s `max_load_factor_` stays 0 and rehash never stops).
  for (size_t i = 0; load_store_ops[i].type_func != NULL; i++) {
    if (load_store_ops[i].type_func(type)) {
      if (TypeIsUnsigned(type)) {
        return load_store_ops[i].unsigned_load;
      } else {
        return load_store_ops[i].signed_load;
      }
    }
  }

  if (size == 0 && type != NULL && type->size > 0 && TypeIsScalar(type)) {
    size = type->size;
    for (size_t i = 0; int_opcodes[i].size != 0; i++) {
      if (int_opcodes[i].size == size) {
        if (TypeIsUnsigned(type)) {
          return int_opcodes[i].unsigned_load;
        } else {
          return int_opcodes[i].signed_load;
        }
      }
    }
  }
  // During speculative constant evaluation `type` may be NULL because the
  // callee's inline body has not been analyzed yet.  Bail out of the fold
  // instead of aborting; see Compiler::constexpr_codegen_recover.
  if (compiler->constexpr_codegen_recover) {
    longjmp(compiler->constexpr_codegen_abort, 1);
  }
  assert(false);
  return IR_OP(nop);
}

static TypeRecord* PointerPointee(TypeRecord* pointer) {
  if (pointer == NULL) {
    return NULL;
  }
  pointer = ReferenceReferent(pointer);
  if (TypeIsPointerOrArray(pointer) && pointer->next != NULL) {
    return pointer->next;
  }
  return NULL;
}

// Expression nodes should carry a type after semantic analysis, but some
// lowered forms (for example a ternary arm) can still reach codegen with a
// missing node type while the symbol remains typed.
static TypeRecord* ObjectTypeForExpression(ASTNode* node) {
  if (node == NULL) {
    return NULL;
  }
  TypeRecord* type = node->type;
  if (type != NULL) {
    return ReferenceReferent(type);
  }
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    if (id->symbol != NULL && id->symbol->type != NULL) {
      return ReferenceReferent(id->symbol->type);
    }
  }
  if (node->op == AST_OP(contents)) {
    UnaryASTNode* un = (UnaryASTNode*)node;
    return PointerPointee(un->sub != NULL ? un->sub->type : NULL);
  }
  return NULL;
}

static IROpcode GetLoadOpcode(ASTNode* node) {
  return GetLoadOpcodeForType(ObjectTypeForExpression(node));
}

static int BitSizeToByteSize(int bit_size) {
  if (bit_size > 32) {
    return 8;
  } else if (bit_size > 16) {
    return 4;
  } else if (bit_size > 8) {
    return 2;
  }
  return 1;
}

static COMPILER_UNUSED IROpcode GetLoadOpcodeFromSize(ASTNode* node, int bit_size) {
  // Round bit size to byte size.
  int size = BitSizeToByteSize(bit_size);

  for (size_t i = 0; int_opcodes[i].size != 0; i++) {
    if (int_opcodes[i].size == size) {
      if (TypeIsUnsigned(node->type)) {
        return int_opcodes[i].unsigned_load;
      } else {
        return int_opcodes[i].signed_load;
      }
    }
  }
  assert(false);
  return IR_OP(nop);
}

IROpcode GetStoreOpcodeForType(TypeRecord* type) {
  type = LoadStoreType(type);
  if (TypeIsPointerOrArray(type) || TypeIsNullPointer(type) ||
      TypeIsMemberPointerScalar(type) || TypeIsFunction(type)) {
    return IR_OP(storea);
  }
  // Get size of integral type from compiler object.
  int size = IntegralLoadStoreSize(type);
  
  // If integral size, translate to opcode.
  if (size > 0) {
    for (size_t i = 0; int_opcodes[i].size != 0; i++) {
      if (int_opcodes[i].size == size) {
        return int_opcodes[i].store;
      }
    }
  }

  // See GetLoadOpcodeForType: float/double must not fall into the integer
  // store selected by scalar size.
  for (size_t i = 0; load_store_ops[i].type_func != NULL; i++) {
    if (load_store_ops[i].type_func(type)) {
      return load_store_ops[i].store;
    }
  }

  if (size == 0 && type != NULL && type->size > 0 && TypeIsScalar(type)) {
    size = type->size;
    for (size_t i = 0; int_opcodes[i].size != 0; i++) {
      if (int_opcodes[i].size == size) {
        return int_opcodes[i].store;
      }
    }
  }
  if (compiler->constexpr_codegen_recover) {
    longjmp(compiler->constexpr_codegen_abort, 1);
  }
  assert(false);
  return IR_OP(nop);
}

static IROpcode GetStoreOpcode(ASTNode* node) {
  return GetStoreOpcodeForType(ObjectTypeForExpression(node));
}

// Narrow bitfield RMWs to the smallest low-aligned 1/2/4/8-byte chunk of the
// allocation unit that covers the field (clang's ldrb/strb for an 8-bit flag
// pack declared as `unsigned` bitfields).  Fields that start past the first
// chunk still use the full unit so we do not need an address adjust here.
static int BitfieldAccessSize(StructMember* bf) {
  if (bf == NULL || bf->symbol == NULL || bf->symbol->type == NULL) {
    return 4;
  }
  int unit = bf->symbol->type->size;
  if (unit <= 0) {
    return 4;
  }
  if (bf->bit_size <= 0 || bf->bit_offset < 0) {
    return unit;
  }
  int end = bf->bit_offset + bf->bit_size;
  if (end <= 8) {
    return 1;
  }
  if (end <= 16 && unit >= 2) {
    return 2;
  }
  if (end <= 32 && unit >= 4) {
    return 4;
  }
  return unit;
}

static TypeRecord* BitfieldWordType(StructMember* bf) {
  int size = BitfieldAccessSize(bf);
  Type type = kTypeUnsigned;
  if (size <= 1) {
    type |= kTypeChar;
  } else if (size == 2) {
    type |= kTypeShort;
  } else if (size <= 4) {
    type |= kTypeInt;
  } else {
    type |= kTypeLongLong;
  }
  return NewTypeRecordWithSize(type, kQualPlain);
}

static IROpcode BitfieldLoadOpcode(StructMember* bf) {
  return GetLoadOpcodeForType(BitfieldWordType(bf));
}

static IROpcode BitfieldStoreOpcode(StructMember* bf) {
  return GetStoreOpcodeForType(BitfieldWordType(bf));
}

static IRNode* RemoveUnnecesaryShortening(Generator* gen, IRNode* value,
                                           IROpcode store);
static IRNode* NormalizeBitIntValue(Generator* gen, IRNode* value,
                                    TypeRecord* type);

static IRNode* AtomicSeqCstOrder(Generator* gen) {
  TypeRecord* int_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  return GeneratorGetIntConstant(gen, int_type, 5);
}

static TypeRecord* AtomicValueType(TypeRecord* type) {
  TypeRecord* value_type = TypeRecordCopy(type);
  if (value_type != NULL) {
    SetQualifiers(value_type,
                  GetQualifiers(value_type) & ~(kQualAtomic | kQualConst |
                                                kQualVolatile | kQualRestrict));
  }
  return value_type;
}

static IRNode* AtomicObjectAddress(Generator* gen, IRNode* address,
                                   TypeRecord* object_type) {
  if (IRIsVariable(address)) {
    address = GeneratorEmit(gen, NewIR1(IR_OP(addressof), address));
  }
  return IRSetType(address, NewPointerTo(kQualPlain, object_type));
}

static IRNode* EmitObjectLoad(Generator* gen, ASTNode* node, IRNode* address) {
  TypeRecord* object_type = ObjectTypeForExpression(node);
  if (object_type == NULL) {
    object_type = node->type;
  }
  if (TypeIsInt128(object_type)) {
    return IRSetType(address, object_type);
  }
  if (TypeUsesLongDoubleRepresentation(object_type)) {
    return LoadLongDoubleFromAddress(gen, address, object_type);
  }
  if (!TypeIsAtomic(object_type)) {
    return IRSetType(
        GeneratorEmit(gen, NewIR1(GetLoadOpcode(node), address)), object_type);
  }
  address = AtomicObjectAddress(gen, address, object_type);
  IRNode* load = GeneratorEmit(
      gen, NewIR2(IR_OP(atomic_load), address, AtomicSeqCstOrder(gen)));
  return IRSetType(load, AtomicValueType(object_type));
}

static IRNode* EmitObjectStore(Generator* gen, ASTNode* node, IRNode* address,
                               IRNode* value) {
  IROpcode ordinary_store = GetStoreOpcode(node);
  value = RemoveUnnecesaryShortening(gen, value, ordinary_store);
  if (!TypeIsAtomic(node->type)) {
    return GeneratorEmit(gen, NewIR2(ordinary_store, address, value));
  }
  address = AtomicObjectAddress(gen, address, node->type);
  IRNode* store = GeneratorEmit(
      gen, NewIR3(IR_OP(atomic_store), address, value, AtomicSeqCstOrder(gen)));
  return IRSetType(store, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
}

static IRNode* Int128ObjectAddress(Generator* gen, IRNode* value,
                                   TypeRecord* type);

// Spills a scalar/pointer `value` of `type` into a fresh stack temporary and
// returns the temporary's address.  Used so a return value survives calls
// emitted between its computation and the return (the scope-exit destructors),
// which the register allocator does not otherwise keep live across the
// `result` opcode.  Reload the value with GeneratorReloadSpilledValue.
// An array expression is represented by its address.  Spilling that value
// stores a pointer, so the temporary is the decayed pointer type.  A flexible
// array member has size 0 and cannot be the temporary's object type.
static TypeRecord* SpillValueType(TypeRecord* type) {
  if (type != NULL && TypeIsArray(type) && type->next != NULL) {
    return NewPointerTo(kQualPlain, type->next);
  }
  return type;
}

IRNode* GeneratorSpillValueToTemp(Generator* gen, IRNode* value,
                                  TypeRecord* type) {
  type = SpillValueType(type);
  Symbol* tmp = SyntaxNewTemporary(gen->syntax, type);
  // The spill is explicitly addressed below and must remain stack-backed.
  // Register variables do not have an address the target can reload through.
  tmp->flags.address_taken = true;
  IRNode* var = GeneratorGetVariable(gen, tmp);
  IRNode* addr = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), var)),
                           NewPointerTo(kQualPlain, type));
  if (TypeUsesLongDoubleRepresentation(type)) {
    StoreLongDoubleToAddress(gen, addr, value, type);
  } else if (TypeIsInt128(type)) {
    GeneratorEmit(gen, NewIR3(IR_OP(memcpy), addr,
                              Int128ObjectAddress(gen, value, type),
                              GeneratorGetIntConstant(gen, NULL, type->size)));
  } else {
    GeneratorEmit(gen, NewIR2(GetStoreOpcodeForType(type), addr, value));
  }
  return addr;
}

IRNode* GeneratorReloadSpilledValue(Generator* gen, IRNode* addr,
                                    TypeRecord* type) {
  type = SpillValueType(type);
  assert(addr->opcode == IR_OP(addressof));
  IRNode* reload_addr =
      IRSetType(GeneratorEmit(
                    gen, NewIR1(IR_OP(addressof), addr->inputs.value.p[0])),
                addr->type);
  if (TypeUsesLongDoubleRepresentation(type)) {
    return LoadLongDoubleFromAddress(gen, reload_addr, type);
  }
  if (TypeIsInt128(type)) {
    return IRSetType(addr->inputs.value.p[0], type);
  }
  return IRSetType(
      GeneratorEmit(gen, NewIR1(GetLoadOpcodeForType(type), reload_addr)), type);
}

static IRNode* GeneratorSpillObjectToTemp(Generator* gen,
                                          IRNode* source_address,
                                          TypeRecord* type) {
  Symbol* tmp = SyntaxNewTemporary(gen->syntax, type);
  tmp->flags.address_taken = true;
  IRNode* var = GeneratorGetVariable(gen, tmp);
  IRNode* tmp_address =
      IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), var)),
                NewPointerTo(kQualPlain, type));
  GeneratorEmit(
      gen, NewIR3(IR_OP(memcpy), tmp_address, source_address,
                  GeneratorGetIntConstant(gen, NULL, type->size)));
  return tmp_address;
}

// String literals are global to the compiler.  Each one has a
// unique id allocated by the compiler.  The IR instruction
// contains this ID.
static IRNode* GenerateLiteral(Generator* gen, ConstantASTNode* node) {
  int element_size = 1;
  if (TypeIsArray(node->base.type) && node->base.type->next != NULL) {
    TypeRecordCalculateSize(node->base.type->next);
    element_size = node->base.type->next->size;
  }
  int literal_id =
      CompilerAddStringLiteral(node->value.string, element_size);

  return IRSetType(GeneratorEmit(
      gen, NewIR1(IR_OP(literalref),
                  GeneratorGetIntConstant(gen, node->base.type, literal_id))), node->base.type);
}

static SourceLocation BuiltinSourceLocation(VectorASTNode* node) {
  ASTNode* current = &node->base;
  while ((current->flags & kASTDefaultArgument) != 0 &&
         current->parent != NULL) {
    current = current->parent;
  }
  return current->location;
}

static IRNode* GenerateBuiltinSourceString(Generator* gen, VectorASTNode* node,
                                           const char* value) {
  String string;
  StringInit(&string, value);
  int literal_id = CompilerAddStringLiteral(&string, 1);
  StringDestruct(&string);
  return IRSetType(GeneratorEmit(
      gen, NewIR1(IR_OP(literalref),
                  GeneratorGetIntConstant(gen, node->base.type, literal_id))),
                   node->base.type);
}

static TypeRecord* BuiltinCurrentFunction(Generator* gen) {
  if (gen != NULL && gen->func != NULL) {
    return gen->func;
  }
  return compiler->current_function;
}

static IRNode* GenerateBuiltinSourceFile(Generator* gen, VectorASTNode* node) {
  const char* filename = NULL;
  int lineno = 0;
  int start = 0;
  int end = 0;
  DecodeSourceLocation(BuiltinSourceLocation(node), &filename, &lineno, &start,
                       &end);
  (void)lineno;
  (void)start;
  (void)end;
  return GenerateBuiltinSourceString(gen, node,
                                     filename != NULL ? filename : "<unknown>");
}

static IRNode* GenerateBuiltinSourceFunction(Generator* gen,
                                             VectorASTNode* node) {
  const char* function_name = "";
  TypeRecord* func = BuiltinCurrentFunction(gen);
  if (func != NULL && func->info.function.symbol != NULL) {
    function_name = func->info.function.symbol->name.value;
  }
  return GenerateBuiltinSourceString(gen, node, function_name);
}

static IRNode* GenerateBuiltinSourcePrettyFunction(Generator* gen,
                                                   VectorASTNode* node) {
  String name;
  StringInit(&name, NULL);
  TypeRecordFunctionPrettyName(BuiltinCurrentFunction(gen), &name);
  IRNode* result =
      GenerateBuiltinSourceString(gen, node, name.value != NULL ? name.value : "");
  StringDestruct(&name);
  return result;
}

static IRNode* GenerateBuiltinSourceLine(Generator* gen, VectorASTNode* node) {
  int fileno = 0;
  int lineno = 0;
  int colno = 0;
  SourceLocationNumbers(BuiltinSourceLocation(node), &fileno, &lineno, &colno);
  (void)fileno;
  return GeneratorGetIntConstant(gen, node->base.type, lineno);
}

static IRNode* GenerateBuiltinSourceColumn(Generator* gen,
                                           VectorASTNode* node) {
  int fileno = 0;
  int lineno = 0;
  int colno = 0;
  SourceLocationNumbers(BuiltinSourceLocation(node), &fileno, &lineno, &colno);
  (void)fileno;
  (void)lineno;
  return GeneratorGetIntConstant(gen, node->base.type, colno + 1);
}

static struct {
  bool (*type_func)(TypeRecord*);
  IROpcode opcode;
} mov_opcodes[] = {
    {TypeIsIntegral, IR_OP(movi)},
    {TypeUsesFloat32Representation, IR_OP(movf)},
    {TypeUsesDoubleIROperations, IR_OP(movd)},
    {TypeUsesLongDoubleRepresentation, IR_OP(mova)},
    {TypeIsStructOrUnion, IR_OP(mova)},
    {TypeIsPointerOrArray, IR_OP(mova)}, {TypeIsMemberPointerScalar, IR_OP(mova)},
    {TypeIsMemberPointerAggregate, IR_OP(mova)},
    {TypeIsFunction, IR_OP(mova)},       {TypeIsVoid, IR_OP(mova)},
    {NULL, 0},
};

static IROpcode MoveToTmpOpcode(TypeRecord* type) {
  for (size_t i = 0; type != NULL && mov_opcodes[i].type_func != NULL; i++) {
    if (mov_opcodes[i].type_func(type)) {
      return mov_opcodes[i].opcode;
    }
  }
  // A NULL/unclassifiable type only reaches here during speculative constant
  // evaluation of a not-yet-fully-analyzed body (e.g. a forward-declared
  // mutually-recursive constexpr callee); recover instead of aborting.  See
  // Compiler::constexpr_codegen_recover.
  if (compiler->constexpr_codegen_recover) {
    longjmp(compiler->constexpr_codegen_abort, 1);
  }
  assert(false);
  return IR_OP(nop);
}

static IRNode* RemoveUnnecesaryShortening(Generator* gen, IRNode* value,
                                          IROpcode opcode) {
  if (value->opcode != IR_OP(signextendi) && value->opcode != IR_OP(zeroextendi)) {
    return value;
  }
  IRNode* input = value->inputs.value.p[0];
  int width = input->type->size;
  bool remove_op = false;
  switch (opcode) {
    case IR_OP(store8):
      remove_op = width > 1;
      break;
    case IR_OP(store16):
      remove_op = width > 2;
      break;
    case IR_OP(store32):
      remove_op = width > 4;
      break;
    default:
      return value;
  }
  return remove_op ? input : value;
}

// Stash the result of a calla node into a temporary.
static IRNode* StashCallResult(Generator* gen, IRNode* node,
                               bool route_conversion_to_dest) {
  IRNode* tmp = GeneratorEmit(gen, NewIR(IR_OP(tmp)));
  node->dest = tmp;
  if (route_conversion_to_dest) {
    node->flags |= kIRStashedCallResult;
  }
  // IROpcode op = MoveToTmpOpcode(node->type);
  // IRNode* rmov = GeneratorEmit(gen, NewIR2(op, tmp, node));
  //IRSetType(rmov, node->type);
  IRSetType(tmp, node->type);
  return tmp;
}

static IRNode* StashValueAcrossCall(Generator* gen, IRNode* value,
                                    bool rebuild_address_at_reload) {
  IRNode* address = GeneratorSpillValueToTemp(gen, value, value->type);
  IRNode* marker =
      IRSetType(GeneratorEmit(gen, NewIR(IR_OP(tmp))), value->type);
  marker->flags |= kIRDeferredArgReload;
  if (rebuild_address_at_reload) {
    marker->flags |= kIRDeferredArgRebuildAddress;
    marker->aux = address->inputs.value.p[0];
  } else {
    marker->aux = address;
  }
  return marker;
}

typedef struct {
  bool found_call;
} CallFinder;

static bool FindCall(ASTNode* node, void* data, int child_id, VisitorMode mode) {
  CallFinder* finder = data;
  if (node->op == AST_OP(call) || node->op == AST_OP(inline_call)) {
    finder->found_call = true;
  }
  return !((CallFinder*)data)->found_call;
}

static bool ContainsCall(ASTNode* node) {
  CallFinder finder = {false};
  ASTNodeVisit(node, FindCall, 0, &finder);
  return finder.found_call;
}

static ASTNode* IgnoreExpressionCasts(ASTNode* node) {
  while (node != NULL && node->op == AST_OP(cast)) {
    node = ((CastASTNode*)node)->expr;
  }
  return node;
}

// Literals and other side-effect-free expressions that codegen can evaluate
// again after a call on a sibling subtree, without a stack temporary.
static bool CanRegenerateExpressionAcrossCall(ASTNode* node) {
  node = IgnoreExpressionCasts(node);
  if (node == NULL) {
    return false;
  }
  switch (node->op) {
    case AST_OP(number):
    case AST_OP(fnumber):
    case AST_OP(charconst):
    case AST_OP(charwide):
    case AST_OP(sizeof):
    case AST_OP(alignof):
      return true;
    case AST_OP(uminus):
      return CanRegenerateExpressionAcrossCall(((UnaryASTNode*)node)->sub);
    default:
      return false;
  }
}

static bool GenerateIsNullMemberPointerOperand(ASTNode* node, TypeRecord* pm_type);
static bool ExpressionReturnsReference(ASTNode* node);
static bool ExpressionConstructsAggregateInPlace(ASTNode* expr);
static void GenerateConstexprLifetimeMarker(
    Generator* gen, IRNode* address, uint64_t marker_value,
    uint64_t semantic_token, SourceLocation location);
static void GenerateConstexprObjectMarker(Generator* gen, Symbol* symbol,
                                          IRNode* address,
                                          SourceLocation location);

// The address operand of a marker that names no object.  It must be
// pointer-typed: the marker's arguments are passed as for a call.
static IRNode* ConstexprMarkerNullAddress(Generator* gen) {
  return GeneratorGetIntConstant(
      gen,
      NewPointerTo(kQualPlain, NewTypeRecordWithSize(kTypeVoid, kQualPlain)),
      0);
}

static IRNode* GenerateMemberPointerComparison(Generator* gen,
                                               BinaryASTNode* node);
static IRNode* GenerateZeroExtend(Generator* gen, ASTNode* node,
                                  IRNode* input);
static IRNode* GenerateConversion(Generator* gen, ASTNode* node, IRNode* sub);

static TypeRecord* Int128WordType(Generator* gen) {
  if (gen->int128_word == NULL) {
    gen->int128_word = TypeRecordAdopt(
        NewTypeRecordWithSize(kTypeLongLong | kTypeUnsigned, kQualPlain));
  }
  return gen->int128_word;
}

static IRNode* Int128ObjectAddress(Generator* gen, IRNode* value,
                                   TypeRecord* type) {
  if (value == NULL) {
    return NULL;
  }
  if (value->opcode == IR_OP(literalref) || value->opcode == IR_OP(addressof) ||
      value->opcode == IR_OP(adda) || value->opcode == IR_OP(suba) ||
      value->opcode == IR_OP(loada) || TypeIsPointer(value->type)) {
    return IRSetType(value, NewPointerTo(kQualPlain, type));
  }
  return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), value)),
                   NewPointerTo(kQualPlain, type));
}

static IRNode* NewInt128Object(Generator* gen, TypeRecord* type) {
  Symbol* temporary = SyntaxNewTemporary(gen->syntax, type);
  temporary->flags.address_taken = true;
  return GeneratorGetVariable(gen, temporary);
}

static IRNode* Int128WordPointer(Generator* gen, IRNode* address, bool high) {
  TypeRecord* word = Int128WordType(gen);
  if (!high) {
    return IRSetType(address, NewPointerTo(kQualPlain, word));
  }
  IRNode* offset = GeneratorGetIntConstant(gen, word, 8);
  return IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(adda), address, offset)),
                   NewPointerTo(kQualPlain, word));
}

static IRNode* LoadInt128Word(Generator* gen, IRNode* address, bool high) {
  TypeRecord* word = Int128WordType(gen);
  IRNode* word_addr = Int128WordPointer(gen, address, high);
  return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(load64), word_addr)), word);
}

static void StoreInt128Word(Generator* gen, IRNode* address, bool high,
                            IRNode* value) {
  IRNode* word_addr = Int128WordPointer(gen, address, high);
  GeneratorEmit(gen, NewIR2(IR_OP(store64), word_addr, value));
}

static IRNode* Int128UnsignedLess(Generator* gen, IRNode* left, IRNode* right) {
  TypeRecord* word = Int128WordType(gen);
  IRNode* lhs = IRSetType(left, word);
  IRNode* rhs = IRSetType(right, word);
  return GeneratorEmit(gen, NewIR2(IR_OP(cmplti), lhs, rhs));
}

static IRNode* Int128Select(Generator* gen, IRNode* cond, IRNode* if_true,
                            IRNode* if_false, TypeRecord* word) {
  IRNode* diff =
      IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(subi), if_true, if_false)),
                word);
  IRNode* scaled =
      IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), cond, diff)), word);
  return IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), if_false, scaled)),
                   word);
}

static IRNode* GenerateInt128FromWords(Generator* gen, TypeRecord* type,
                                       IRNode* lo, IRNode* hi) {
  IRNode* object = NewInt128Object(gen, type);
  IRNode* address = Int128ObjectAddress(gen, object, type);
  StoreInt128Word(gen, address, false, lo);
  StoreInt128Word(gen, address, true, hi);
  return IRSetType(object, type);
}

static IRNode* GenerateInt128Constant(Generator* gen, TypeRecord* type,
                                      int64_t lo, int64_t hi) {
  TypeRecord* word = Int128WordType(gen);
  return GenerateInt128FromWords(
      gen, type, GeneratorGetIntConstant(gen, word, lo),
      GeneratorGetIntConstant(gen, word, hi));
}

static IRNode* WidenIntegerToInt128(Generator* gen, IRNode* value,
                                    TypeRecord* from, TypeRecord* to) {
  TypeRecord* word = Int128WordType(gen);
  IRNode* lo = IRSetType(value, word);
  if (from != NULL && from->size > 0 && from->size < 8) {
    IROpcode extend = (!TypeIsUnsigned(from) && !TypeIsBool(from))
                          ? IR_OP(signextendi)
                          : IR_OP(zeroextendi);
    // The extend operand is the number of bits added, as in GenerateSignExtend.
    IRNode* bits = GeneratorGetIntConstant(gen, word, (8 - from->size) * 8);
    lo = IRSetType(GeneratorEmit(gen, NewIR2(extend, value, bits)), word);
  }
  IRNode* hi;
  if (TypeIsUnsigned(from) || TypeIsBool(from)) {
    hi = GeneratorGetIntConstant(gen, word, 0);
  } else {
    // The word type is unsigned, so a comparison with zero would never find
    // the value negative; the arithmetic shift copies the sign bit instead.
    hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(asri), lo,
                                             GeneratorGetIntConstant(gen, word,
                                                                     63))),
                   word);
  }
  return GenerateInt128FromWords(gen, to, lo, hi);
}

static IRNode* NarrowInt128ToInteger(Generator* gen, IRNode* value,
                                     TypeRecord* from, TypeRecord* to) {
  IRNode* address = Int128ObjectAddress(gen, value, from);
  IRNode* lo = LoadInt128Word(gen, address, false);
  if (to != NULL && TypeIsBool(to)) {
    IRNode* hi = LoadInt128Word(gen, address, true);
    IRNode* zero = GeneratorGetIntConstant(gen, Int128WordType(gen), 0);
    IRNode* lo_nz = GeneratorEmit(gen, NewIR2(IR_OP(cmpnei), lo, zero));
    IRNode* hi_nz = GeneratorEmit(gen, NewIR2(IR_OP(cmpnei), hi, zero));
    return IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(ori), lo_nz, hi_nz)), to);
  }
  return IRSetType(lo, to);
}

static IRNode* GenerateInt128Unary(Generator* gen, UnaryASTNode* node) {
  TypeRecord* type = node->base.type;
  TypeRecord* word = Int128WordType(gen);
  IRNode* value = GenerateExpression(gen, node->sub);
  IRNode* address = Int128ObjectAddress(gen, value, node->sub->type);
  IRNode* lo = LoadInt128Word(gen, address, false);
  IRNode* hi = LoadInt128Word(gen, address, true);
  switch (node->base.op) {
    case AST_OP(uminus): {
      IRNode* not_lo = GeneratorEmit(gen, NewIR1(IR_OP(onescomp), lo));
      IRNode* not_hi = GeneratorEmit(gen, NewIR1(IR_OP(onescomp), hi));
      IRNode* one = GeneratorGetIntConstant(gen, word, 1);
      IRNode* sum_lo = IRSetType(
          GeneratorEmit(gen, NewIR2(IR_OP(addi), not_lo, one)), word);
      IRNode* carry = Int128UnsignedLess(gen, sum_lo, one);
      IRNode* sum_hi = IRSetType(
          GeneratorEmit(gen, NewIR2(IR_OP(addi), not_hi, carry)), word);
      return GenerateInt128FromWords(gen, type, sum_lo, sum_hi);
    }
    case AST_OP(onescomp): {
      IRNode* not_lo = GeneratorEmit(gen, NewIR1(IR_OP(onescomp), lo));
      IRNode* not_hi = GeneratorEmit(gen, NewIR1(IR_OP(onescomp), hi));
      return GenerateInt128FromWords(gen, type, not_lo, not_hi);
    }
    default:
      return IRSetType(value, type);
  }
}

static IRNode* GenerateInt128Shift(Generator* gen, IRNode* lo, IRNode* hi,
                                   IRNode* amount, TypeRecord* type,
                                   bool left, bool arithmetic) {
  TypeRecord* word = Int128WordType(gen);
  IRNode* object = NewInt128Object(gen, type);
  IRNode* result = Int128ObjectAddress(gen, object, type);
  IRNode* amt = IRSetType(amount, word);
  IRNode* c0 = GeneratorGetIntConstant(gen, word, 0);
  IRNode* c64 = GeneratorGetIntConstant(gen, word, 64);
  IRNode* c127 = GeneratorGetIntConstant(gen, word, 127);
  IRNode* masked = IRSetType(
      GeneratorEmit(gen, NewIR2(IR_OP(andi), amt, c127)), word);
  IRNode* lt64 = Int128UnsignedLess(gen, masked, c64);
  IRNode* ge64 = GeneratorEmit(gen, NewIR1(IR_OP(noti), lt64));
  IRNode* amt64 = IRSetType(
      GeneratorEmit(gen, NewIR2(IR_OP(subi), masked, c64)), word);
  IRNode* out_lo;
  IRNode* out_hi;
  if (left) {
    IRNode* lo_lt = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(lsli), lo, masked)), word);
    IRNode* hi_lt = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(lsli), hi, masked)), word);
    IRNode* inv = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(subi), c64, masked)), word);
    IRNode* is_zero = GeneratorEmit(gen, NewIR2(IR_OP(cmpeqi), masked, c0));
    IRNode* lo_to_hi = Int128Select(
        gen, is_zero, c0,
        IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(lsri), lo, inv)), word),
        word);
    hi_lt = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(ori), hi_lt, lo_to_hi)),
                      word);
    IRNode* lo_ge = c0;
    IRNode* hi_ge = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(lsli), lo, amt64)), word);
    out_lo = Int128Select(gen, ge64, lo_ge, lo_lt, word);
    out_hi = Int128Select(gen, ge64, hi_ge, hi_lt, word);
  } else {
    IROpcode shift = arithmetic ? IR_OP(asri) : IR_OP(lsri);
    IRNode* lo_lt = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(lsri), lo, masked)), word);
    IRNode* hi_lt = IRSetType(
        GeneratorEmit(gen, NewIR2(shift, hi, masked)), word);
    IRNode* inv = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(subi), c64, masked)), word);
    IRNode* is_zero = GeneratorEmit(gen, NewIR2(IR_OP(cmpeqi), masked, c0));
    IRNode* hi_to_lo = Int128Select(
        gen, is_zero, c0,
        IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(lsli), hi, inv)), word),
        word);
    lo_lt = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(ori), lo_lt, hi_to_lo)),
                      word);
    IRNode* sign = arithmetic
                       ? IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(asri), hi,
                                                             c127)),
                                   word)
                       : c0;
    IRNode* lo_ge = IRSetType(
        GeneratorEmit(gen, NewIR2(shift, hi, amt64)), word);
    out_lo = Int128Select(gen, ge64, lo_ge, lo_lt, word);
    out_hi = Int128Select(gen, ge64, sign, hi_lt, word);
  }
  StoreInt128Word(gen, result, false, out_lo);
  StoreInt128Word(gen, result, true, out_hi);
  return IRSetType(object, type);
}

static IRNode* GenerateInt128Mul(Generator* gen, IRNode* a_lo, IRNode* a_hi,
                                 IRNode* b_lo, IRNode* b_hi, TypeRecord* type) {
  TypeRecord* word = Int128WordType(gen);
  IRNode* mask = GeneratorGetIntConstant(gen, word, 0xffffffffu);
  IRNode* c32 = GeneratorGetIntConstant(gen, word, 32);
  IRNode* al = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(andi), a_lo, mask)),
                         word);
  IRNode* ah = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(lsri), a_lo, c32)),
                         word);
  IRNode* bl = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(andi), b_lo, mask)),
                         word);
  IRNode* bh = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(lsri), b_lo, c32)),
                         word);
  IRNode* p0 = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), al, bl)), word);
  IRNode* p1 = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), al, bh)), word);
  IRNode* p2 = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), ah, bl)), word);
  IRNode* p3 = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), ah, bh)), word);
  IRNode* mid = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), p1, p2)), word);
  // The two cross products can carry out of 64 bits; that carry is worth 2^96.
  IRNode* mid_carry = IRSetType(
      GeneratorEmit(gen, NewIR2(IR_OP(lsli), Int128UnsignedLess(gen, mid, p1),
                                c32)),
      word);
  IRNode* mid_hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(lsri), mid, c32)),
                             word);
  mid_hi =
      IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), mid_hi, mid_carry)), word);
  IRNode* mid_lo = IRSetType(
      GeneratorEmit(gen, NewIR2(IR_OP(lsli),
                                GeneratorEmit(gen, NewIR2(IR_OP(andi), mid,
                                                          mask)),
                                c32)),
      word);
  IRNode* lo = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), p0, mid_lo)),
                         word);
  IRNode* carry = Int128UnsignedLess(gen, lo, p0);
  IRNode* hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), p3, mid_hi)),
                         word);
  hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), hi, carry)), word);
  IRNode* cross_a = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), a_lo, b_hi)),
                              word);
  IRNode* cross_b = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(muli), a_hi, b_lo)),
                              word);
  hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), hi, cross_a)), word);
  hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), hi, cross_b)), word);
  return GenerateInt128FromWords(gen, type, lo, hi);
}

// `left` and `right` are values of `left_from` and `right_from`; either may be
// a narrower integer, which is widened first.
static IRNode* GenerateInt128BinaryValues(Generator* gen, ASTOpcode op,
                                          TypeRecord* type,
                                          TypeRecord* left_from,
                                          TypeRecord* right_from,
                                          IRNode* left, IRNode* right) {
  TypeRecord* word = Int128WordType(gen);
  TypeRecord* left_type = TypeIsInt128(left_from) ? left_from : type;
  TypeRecord* right_type = TypeIsInt128(right_from) ? right_from : type;
  if (!TypeIsInt128(left_from)) {
    left = WidenIntegerToInt128(gen, left, left_from, left_type);
  }
  if (!TypeIsInt128(right_from)) {
    right = WidenIntegerToInt128(gen, right, right_from, right_type);
  }
  IRNode* left_addr = Int128ObjectAddress(gen, left, left_type);
  IRNode* right_addr = Int128ObjectAddress(gen, right, right_type);
  IRNode* a_lo = LoadInt128Word(gen, left_addr, false);
  IRNode* a_hi = LoadInt128Word(gen, left_addr, true);
  IRNode* b_lo = LoadInt128Word(gen, right_addr, false);
  IRNode* b_hi = LoadInt128Word(gen, right_addr, true);
  switch (op) {
    case AST_OP(plus): {
      IRNode* lo = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), a_lo, b_lo)),
                             word);
      IRNode* carry = Int128UnsignedLess(gen, lo, a_lo);
      IRNode* hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), a_hi, b_hi)),
                             word);
      hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(addi), hi, carry)), word);
      return GenerateInt128FromWords(gen, type, lo, hi);
    }
    case AST_OP(minus): {
      IRNode* lo = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(subi), a_lo, b_lo)),
                             word);
      IRNode* borrow = Int128UnsignedLess(gen, a_lo, b_lo);
      IRNode* hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(subi), a_hi, b_hi)),
                             word);
      hi = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(subi), hi, borrow)), word);
      return GenerateInt128FromWords(gen, type, lo, hi);
    }
    case AST_OP(and): {
      IRNode* lo = GeneratorEmit(gen, NewIR2(IR_OP(andi), a_lo, b_lo));
      IRNode* hi = GeneratorEmit(gen, NewIR2(IR_OP(andi), a_hi, b_hi));
      return GenerateInt128FromWords(gen, type, lo, hi);
    }
    case AST_OP(bitor): {
      IRNode* lo = GeneratorEmit(gen, NewIR2(IR_OP(ori), a_lo, b_lo));
      IRNode* hi = GeneratorEmit(gen, NewIR2(IR_OP(ori), a_hi, b_hi));
      return GenerateInt128FromWords(gen, type, lo, hi);
    }
    case AST_OP(exor): {
      IRNode* lo = GeneratorEmit(gen, NewIR2(IR_OP(xori), a_lo, b_lo));
      IRNode* hi = GeneratorEmit(gen, NewIR2(IR_OP(xori), a_hi, b_hi));
      return GenerateInt128FromWords(gen, type, lo, hi);
    }
    case AST_OP(mult):
      return GenerateInt128Mul(gen, a_lo, a_hi, b_lo, b_hi, type);
    case AST_OP(div):
    case AST_OP(mod): {
      bool is_unsigned = TypeIsUnsigned(type);
      const char* helper =
          op == AST_OP(div)
              ? (is_unsigned ? "__davecc_i128_udiv" : "__davecc_i128_sdiv")
              : (is_unsigned ? "__davecc_i128_umod" : "__davecc_i128_smod");
      return LongDoubleBinaryValues(gen, helper, left_addr, right_addr, type);
    }
    case AST_OP(lshift):
      return GenerateInt128Shift(gen, a_lo, a_hi, b_lo, type, true, false);
    case AST_OP(rshiftl):
      return GenerateInt128Shift(gen, a_lo, a_hi, b_lo, type, false,
                                 !TypeIsUnsigned(type));
    case AST_OP(rshifta):
      return GenerateInt128Shift(gen, a_lo, a_hi, b_lo, type, false, true);
    case AST_OP(equal):
    case AST_OP(noteq):
    case AST_OP(less):
    case AST_OP(lesseq):
    case AST_OP(greater):
    case AST_OP(greatereq): {
      bool is_unsigned = TypeIsUnsigned(left_from) || TypeIsUnsigned(right_from);
      IRNode* hi_eq = GeneratorEmit(gen, NewIR2(IR_OP(cmpeqi), a_hi, b_hi));
      IRNode* lo_eq = GeneratorEmit(gen, NewIR2(IR_OP(cmpeqi), a_lo, b_lo));
      IRNode* eq = GeneratorEmit(gen, NewIR2(IR_OP(andi), hi_eq, lo_eq));
      if (op == AST_OP(equal)) {
        return IRSetType(eq, type);
      }
      if (op == AST_OP(noteq)) {
        return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(noti), eq)), type);
      }
      IRNode* hi_lt = is_unsigned
                          ? Int128UnsignedLess(gen, a_hi, b_hi)
                          : GeneratorEmit(gen, NewIR2(IR_OP(cmplti), a_hi, b_hi));
      IRNode* lo_lt = Int128UnsignedLess(gen, a_lo, b_lo);
      IRNode* lt = GeneratorEmit(
          gen, NewIR2(IR_OP(ori), hi_lt,
                      GeneratorEmit(gen, NewIR2(IR_OP(andi), hi_eq, lo_lt))));
      IRNode* result = lt;
      if (op == AST_OP(greater)) {
        result = GeneratorEmit(gen, NewIR1(IR_OP(noti),
                                           GeneratorEmit(gen, NewIR2(
                                               IR_OP(ori), lt, eq))));
      } else if (op == AST_OP(lesseq)) {
        result = GeneratorEmit(gen, NewIR2(IR_OP(ori), lt, eq));
      } else if (op == AST_OP(greatereq)) {
        result = GeneratorEmit(gen, NewIR1(IR_OP(noti), lt));
      }
      return IRSetType(result, type);
    }
    default:
      return GenerateInt128FromWords(gen, type, a_lo, a_hi);
  }
}

static IRNode* GenerateInt128Binary(Generator* gen, BinaryASTNode* node) {
  IRNode* left = GenerateExpression(gen, node->left);
  IRNode* right = GenerateExpression(gen, node->right);
  return GenerateInt128BinaryValues(gen, node->base.op, node->base.type,
                                    node->left->type, node->right->type, left,
                                    right);
}

static TypeRecord* ComplexElementTypeRecord(TypeRecord* complex_type) {
  return NewTypeRecordWithSize(TypeComplexElementType(complex_type),
                               kQualPlain);
}

static IRNode* ComplexObjectAddress(Generator* gen, IRNode* value,
                                    TypeRecord* complex_type) {
  if (TypeIsPointer(value->type) && value->type->next != NULL &&
      TypeIsComplex(value->type->next)) {
    return value;
  }
  return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), value)),
                   NewPointerTo(kQualPlain, complex_type));
}

static IRNode* ComplexComponentAddress(Generator* gen, IRNode* address,
                                       TypeRecord* element_type,
                                       bool imaginary) {
  if (!imaginary) {
    return address;
  }
  return IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(adda), address,
                      GeneratorGetIntConstant(gen, NULL, element_type->size))),
      NewPointerTo(kQualPlain, element_type));
}

static IRNode* LoadComplexComponent(Generator* gen, IRNode* address,
                                    TypeRecord* element_type,
                                    bool imaginary) {
  IRNode* component_address =
      ComplexComponentAddress(gen, address, element_type, imaginary);
  if (TypeUsesLongDoubleRepresentation(element_type)) {
    return LoadLongDoubleFromAddress(gen, component_address, element_type);
  }
  return IRSetType(
      GeneratorEmit(
          gen, NewIR1(GetLoadOpcodeForType(element_type), component_address)),
      element_type);
}

static ASTOpcode ComplexScalarConversionOpcode(TypeRecord* from,
                                               TypeRecord* to) {
  if (TypeIsIntegral(from)) {
    return TypeUsesFloat32Representation(to) ? AST_OP(i2f) : AST_OP(i2d);
  }
  if (TypeUsesFloat32Representation(from)) {
    if (TypeUsesFloat64Representation(to)) {
      return AST_OP(f2d);
    }
    if (TypeIsBool(to)) {
      return AST_OP(f2b);
    }
    if (TypeIsCharFamily(to)) {
      return AST_OP(f2c);
    }
    if (TypeIsShort(to)) {
      return AST_OP(f2s);
    }
    if (TypeIsLongLong(to)) {
      return AST_OP(f2ll);
    }
    if (TypeIsLong(to)) {
      return AST_OP(f2l);
    }
    return AST_OP(f2i);
  }
  if (TypeUsesFloat64Representation(from)) {
    if (TypeUsesFloat32Representation(to)) {
      return AST_OP(d2f);
    }
    if (TypeIsBool(to)) {
      return AST_OP(d2b);
    }
    if (TypeIsCharFamily(to)) {
      return AST_OP(d2c);
    }
    if (TypeIsShort(to)) {
      return AST_OP(d2s);
    }
    if (TypeIsLongLong(to)) {
      return AST_OP(d2ll);
    }
    if (TypeIsLong(to)) {
      return AST_OP(d2l);
    }
    return AST_OP(d2i);
  }
  return AST_OP(bad);
}

static IRNode* ConvertComplexScalar(Generator* gen, IRNode* value,
                                    TypeRecord* from, TypeRecord* to) {
  if (TypeUsesLongDoubleRepresentation(to) &&
      !TypeUsesLongDoubleRepresentation(from)) {
    return ConvertValueToLongDouble(gen, value, from, to);
  }
  if (TypeUsesLongDoubleRepresentation(from) &&
      !TypeUsesLongDoubleRepresentation(to)) {
    return ConvertValueFromLongDouble(gen, value, from, to);
  }
  if (TypeUsesLongDoubleRepresentation(from) &&
      TypeUsesLongDoubleRepresentation(to)) {
    return IRSetType(value, to);
  }
  if ((TypeUsesFloat32Representation(from) &&
       TypeUsesFloat32Representation(to)) ||
      (TypeUsesFloat64Representation(from) &&
       TypeUsesFloat64Representation(to)) ||
      (TypeIsIntegral(from) && TypeIsIntegral(to))) {
    return IRSetType(value, to);
  }
  ASTOpcode opcode = ComplexScalarConversionOpcode(from, to);
  assert(opcode != AST_OP(bad));
  UnaryASTNode conversion = {0};
  conversion.base.op = opcode;
  conversion.base.type = to;
  return IRSetType(
      GenerateConversion(gen, &conversion.base, value), to);
}

static IRNode* LoadConvertedComplexComponent(
    Generator* gen, IRNode* address, TypeRecord* complex_type,
    TypeRecord* target_element_type, bool imaginary) {
  TypeRecord* source_element_type =
      ComplexElementTypeRecord(complex_type);
  IRNode* value = LoadComplexComponent(gen, address, source_element_type,
                                       imaginary);
  return ConvertComplexScalar(gen, value, source_element_type,
                              target_element_type);
}

static IRNode* NewComplexResult(Generator* gen, TypeRecord* complex_type,
                                IRNode** address) {
  Symbol* temporary = SyntaxNewTemporary(gen->syntax, complex_type);
  temporary->flags.address_taken = true;
  IRNode* result = GeneratorGetVariable(gen, temporary);
  *address = ComplexObjectAddress(gen, result, complex_type);
  return result;
}

static void StoreComplexComponent(Generator* gen, IRNode* address,
                                  TypeRecord* element_type, bool imaginary,
                                  IRNode* value) {
  IRNode* dest =
      ComplexComponentAddress(gen, address, element_type, imaginary);
  if (TypeUsesLongDoubleRepresentation(element_type)) {
    StoreLongDoubleToAddress(gen, dest, value, element_type);
    return;
  }
  GeneratorEmit(gen, NewIR2(GetStoreOpcodeForType(element_type), dest, value));
}

static IRNode* StoreComplexResult(Generator* gen, TypeRecord* complex_type,
                                  IRNode* real, IRNode* imaginary) {
  TypeRecord* element_type = ComplexElementTypeRecord(complex_type);
  IRNode* address = NULL;
  IRNode* result = NewComplexResult(gen, complex_type, &address);
  StoreComplexComponent(gen, address, element_type, false, real);
  StoreComplexComponent(gen, address, element_type, true, imaginary);
  return result;
}

static IRNode* GenerateFloatingAbsoluteValue(Generator* gen, IRNode* value,
                                             TypeRecord* type,
                                             bool use_float) {
  IROpcode negate = use_float ? IR_OP(negf) : IR_OP(negd);
  IROpcode less = use_float ? IR_OP(cmpltf) : IR_OP(cmpltd);
  IRNode* source = GeneratorSpillValueToTemp(gen, value, type);
  IRNode* result = GeneratorSpillValueToTemp(
      gen, GeneratorReloadSpilledValue(gen, source, type), type);
  IRNode* negative = GeneratorEmit(
      gen, NewIR2(less, GeneratorReloadSpilledValue(gen, source, type),
                  GeneratorEmit(
                      gen, NewIR1(negate, GeneratorReloadSpilledValue(
                                             gen, source, type)))));
  IRNode* end = NewIR(IR_OP(label));
  GeneratorEmit(gen, NewIR2(IR_OP(bfalse), negative, end));
  IRNode* negated = GeneratorEmit(
      gen, NewIR1(negate, GeneratorReloadSpilledValue(gen, source, type)));
  GeneratorEmit(
      gen, NewIR2(GetStoreOpcodeForType(type), result, negated));
  GeneratorEmit(gen, end);
  return GeneratorReloadSpilledValue(gen, result, type);
}

static void GenerateStableComplexDivisionBranch(
    Generator* gen, IRNode* result_address, TypeRecord* element_type,
    bool use_float, IRNode* ar_spill, IRNode* ai_spill, IRNode* br_spill,
    IRNode* bi_spill, bool real_denominator_dominates) {
  IROpcode add = use_float ? IR_OP(addf) : IR_OP(addd);
  IROpcode sub = use_float ? IR_OP(subf) : IR_OP(subd);
  IROpcode mul = use_float ? IR_OP(mulf) : IR_OP(muld);
  IROpcode div = use_float ? IR_OP(divf) : IR_OP(divd);
  IRNode* dominant = real_denominator_dominates ? br_spill : bi_spill;
  IRNode* secondary = real_denominator_dominates ? bi_spill : br_spill;
  IRNode* ratio = GeneratorEmit(
      gen, NewIR2(div, GeneratorReloadSpilledValue(gen, secondary, element_type),
                  GeneratorReloadSpilledValue(gen, dominant, element_type)));
  IRNode* ratio_spill =
      GeneratorSpillValueToTemp(gen, ratio, element_type);
  IRNode* ratio_squared = GeneratorEmit(
      gen, NewIR2(mul, GeneratorReloadSpilledValue(gen, ratio_spill,
                                                   element_type),
                  GeneratorReloadSpilledValue(gen, ratio_spill,
                                              element_type)));
  IRNode* one = GeneratorEmitConstant(
      gen, NewFloatingPointIRConstant(element_type, 1.0));
  IRNode* denominator = GeneratorEmit(gen, NewIR2(add, one, ratio_squared));
  IRNode* denominator_spill =
      GeneratorSpillValueToTemp(gen, denominator, element_type);

  IRNode* ar_over_dominant = GeneratorEmit(
      gen, NewIR2(div, GeneratorReloadSpilledValue(gen, ar_spill, element_type),
                  GeneratorReloadSpilledValue(gen, dominant, element_type)));
  IRNode* ai_over_dominant = GeneratorEmit(
      gen, NewIR2(div, GeneratorReloadSpilledValue(gen, ai_spill, element_type),
                  GeneratorReloadSpilledValue(gen, dominant, element_type)));
  IRNode* ar_over_spill =
      GeneratorSpillValueToTemp(gen, ar_over_dominant, element_type);
  IRNode* ai_over_spill =
      GeneratorSpillValueToTemp(gen, ai_over_dominant, element_type);

  IRNode* real;
  IRNode* imaginary;
  if (real_denominator_dominates) {
    IRNode* scaled_imaginary = GeneratorEmit(
        gen, NewIR2(mul, GeneratorReloadSpilledValue(gen, ai_over_spill,
                                                     element_type),
                    GeneratorReloadSpilledValue(gen, ratio_spill,
                                                element_type)));
    IRNode* real_numerator = GeneratorEmit(
        gen, NewIR2(add, GeneratorReloadSpilledValue(gen, ar_over_spill,
                                                     element_type),
                    scaled_imaginary));
    real = GeneratorEmit(
        gen, NewIR2(div, real_numerator,
                    GeneratorReloadSpilledValue(gen, denominator_spill,
                                                element_type)));

    IRNode* scaled_real = GeneratorEmit(
        gen, NewIR2(mul, GeneratorReloadSpilledValue(gen, ar_over_spill,
                                                     element_type),
                    GeneratorReloadSpilledValue(gen, ratio_spill,
                                                element_type)));
    IRNode* imaginary_numerator = GeneratorEmit(
        gen, NewIR2(sub, GeneratorReloadSpilledValue(gen, ai_over_spill,
                                                     element_type),
                    scaled_real));
    imaginary = GeneratorEmit(
        gen, NewIR2(div, imaginary_numerator,
                    GeneratorReloadSpilledValue(gen, denominator_spill,
                                                element_type)));
  } else {
    IRNode* scaled_real = GeneratorEmit(
        gen, NewIR2(mul, GeneratorReloadSpilledValue(gen, ar_over_spill,
                                                     element_type),
                    GeneratorReloadSpilledValue(gen, ratio_spill,
                                                element_type)));
    IRNode* real_numerator = GeneratorEmit(
        gen, NewIR2(add, scaled_real,
                    GeneratorReloadSpilledValue(gen, ai_over_spill,
                                                element_type)));
    real = GeneratorEmit(
        gen, NewIR2(div, real_numerator,
                    GeneratorReloadSpilledValue(gen, denominator_spill,
                                                element_type)));

    IRNode* scaled_imaginary = GeneratorEmit(
        gen, NewIR2(mul, GeneratorReloadSpilledValue(gen, ai_over_spill,
                                                     element_type),
                    GeneratorReloadSpilledValue(gen, ratio_spill,
                                                element_type)));
    IRNode* imaginary_numerator = GeneratorEmit(
        gen, NewIR2(sub, scaled_imaginary,
                    GeneratorReloadSpilledValue(gen, ar_over_spill,
                                                element_type)));
    imaginary = GeneratorEmit(
        gen, NewIR2(div, imaginary_numerator,
                    GeneratorReloadSpilledValue(gen, denominator_spill,
                                                element_type)));
  }
  IRSetType(real, element_type);
  IRSetType(imaginary, element_type);
  StoreComplexComponent(gen, result_address, element_type, false, real);
  StoreComplexComponent(gen, result_address, element_type, true, imaginary);
}

static IRNode* GenerateComplexLongDoubleBinaryFromAddresses(
    Generator* gen, BinaryASTNode* node, IRNode* left_address,
    IRNode* right_address, TypeRecord* element_type, bool comparison) {
  if (comparison) {
    IRNode* ar = LoadConvertedComplexComponent(
        gen, left_address, node->left->type, element_type, false);
    IRNode* ai = LoadConvertedComplexComponent(
        gen, left_address, node->left->type, element_type, true);
    IRNode* br = LoadConvertedComplexComponent(
        gen, right_address, node->right->type, element_type, false);
    IRNode* bi = LoadConvertedComplexComponent(
        gen, right_address, node->right->type, element_type, true);
    IRNode* real_cmp = LongDoubleCompareValues(gen, ar, br, element_type);
    IRNode* imag_cmp = LongDoubleCompareValues(gen, ai, bi, element_type);
    IROpcode pred =
        node->base.op == AST_OP(equal) ? IR_OP(cmpeqi) : IR_OP(cmpnei);
    IRNode* zero = GeneratorGetIntConstant(gen, real_cmp->type, 0);
    IRNode* real_compare = GeneratorEmit(gen, NewIR2(pred, real_cmp, zero));
    IRNode* imag_compare = GeneratorEmit(gen, NewIR2(pred, imag_cmp, zero));
    IRNode* result = GeneratorEmit(
        gen, NewIR2(node->base.op == AST_OP(equal) ? IR_OP(andi)
                                                   : IR_OP(ori),
                    real_compare, imag_compare));
    IRSetType(result, NewTypeRecordWithSize(kTypeBool, kQualPlain));
    return TypeIsBool(node->base.type)
               ? result
               : GenerateZeroExtend(gen, &node->base, result);
  }

  if (node->base.op == AST_OP(plus) || node->base.op == AST_OP(minus)) {
    const char* helper =
        node->base.op == AST_OP(plus) ? "__davecc_ld_add" : "__davecc_ld_sub";
    IRNode* result_address = NULL;
    IRNode* result = NewComplexResult(gen, node->base.type, &result_address);
    IRNode* real = LongDoubleBinaryValues(
        gen, helper,
        LoadConvertedComplexComponent(gen, left_address, node->left->type,
                                      element_type, false),
        LoadConvertedComplexComponent(gen, right_address, node->right->type,
                                      element_type, false),
        element_type);
    StoreComplexComponent(gen, result_address, element_type, false, real);
    IRNode* imaginary = LongDoubleBinaryValues(
        gen, helper,
        LoadConvertedComplexComponent(gen, left_address, node->left->type,
                                      element_type, true),
        LoadConvertedComplexComponent(gen, right_address, node->right->type,
                                      element_type, true),
        element_type);
    StoreComplexComponent(gen, result_address, element_type, true, imaginary);
    return result;
  }

  switch (node->base.op) {
    case AST_OP(mult): {
      IRNode* result_address = NULL;
      IRNode* result = NewComplexResult(gen, node->base.type, &result_address);
      IRNode* ar = LoadConvertedComplexComponent(
          gen, left_address, node->left->type, element_type, false);
      IRNode* ai = LoadConvertedComplexComponent(
          gen, left_address, node->left->type, element_type, true);
      IRNode* br = LoadConvertedComplexComponent(
          gen, right_address, node->right->type, element_type, false);
      IRNode* bi = LoadConvertedComplexComponent(
          gen, right_address, node->right->type, element_type, true);
      IRNode* arbr =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ar, br, element_type);
      IRNode* aibi =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ai, bi, element_type);
      IRNode* real = LongDoubleBinaryValues(gen, "__davecc_ld_sub", arbr, aibi,
                                            element_type);
      StoreComplexComponent(gen, result_address, element_type, false, real);
      IRNode* arbi =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ar, bi, element_type);
      IRNode* aibr =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ai, br, element_type);
      IRNode* imaginary = LongDoubleBinaryValues(gen, "__davecc_ld_add", arbi,
                                                 aibr, element_type);
      StoreComplexComponent(gen, result_address, element_type, true,
                            imaginary);
      return result;
    }
    case AST_OP(div): {
      IRNode* result_address = NULL;
      IRNode* result = NewComplexResult(gen, node->base.type, &result_address);
      IRNode* ar = LoadConvertedComplexComponent(
          gen, left_address, node->left->type, element_type, false);
      IRNode* ai = LoadConvertedComplexComponent(
          gen, left_address, node->left->type, element_type, true);
      IRNode* br = LoadConvertedComplexComponent(
          gen, right_address, node->right->type, element_type, false);
      IRNode* bi = LoadConvertedComplexComponent(
          gen, right_address, node->right->type, element_type, true);
      IRNode* brbr =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", br, br, element_type);
      IRNode* bibi =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", bi, bi, element_type);
      IRNode* denom = LongDoubleBinaryValues(gen, "__davecc_ld_add", brbr, bibi,
                                             element_type);
      IRNode* arbr =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ar, br, element_type);
      IRNode* aibi =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ai, bi, element_type);
      IRNode* real_num = LongDoubleBinaryValues(gen, "__davecc_ld_add", arbr,
                                                aibi, element_type);
      IRNode* real = LongDoubleBinaryValues(gen, "__davecc_ld_div", real_num,
                                            denom, element_type);
      StoreComplexComponent(gen, result_address, element_type, false, real);
      IRNode* aibr =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ai, br, element_type);
      IRNode* arbi =
          LongDoubleBinaryValues(gen, "__davecc_ld_mul", ar, bi, element_type);
      IRNode* imag_num = LongDoubleBinaryValues(gen, "__davecc_ld_sub", aibr,
                                                arbi, element_type);
      IRNode* imaginary = LongDoubleBinaryValues(gen, "__davecc_ld_div",
                                                 imag_num, denom, element_type);
      StoreComplexComponent(gen, result_address, element_type, true,
                            imaginary);
      return result;
    }
    default:
      return LoadConvertedComplexComponent(gen, left_address, node->left->type,
                                           element_type, false);
  }
}

static IRNode* GenerateComplexBinaryFromAddresses(
    Generator* gen, BinaryASTNode* node, IRNode* left_address,
    IRNode* right_address) {
  bool comparison = node->base.op == AST_OP(equal) ||
                    node->base.op == AST_OP(noteq);
  TypeRecord* element_type = ComplexElementTypeRecord(
      comparison ? node->left->type : node->base.type);
  if (TypeUsesLongDoubleRepresentation(element_type)) {
    return GenerateComplexLongDoubleBinaryFromAddresses(
        gen, node, left_address, right_address, element_type, comparison);
  }
  bool use_float = TypeUsesFloat32Representation(element_type);

  if (comparison) {
    IRNode* ar = LoadConvertedComplexComponent(
        gen, left_address, node->left->type, element_type, false);
    IRNode* ai = LoadConvertedComplexComponent(
        gen, left_address, node->left->type, element_type, true);
    IRNode* br = LoadConvertedComplexComponent(
        gen, right_address, node->right->type, element_type, false);
    IRNode* bi = LoadConvertedComplexComponent(
        gen, right_address, node->right->type, element_type, true);
    IROpcode compare =
        node->base.op == AST_OP(equal)
            ? (use_float ? IR_OP(cmpeqf) : IR_OP(cmpeqd))
            : (use_float ? IR_OP(cmpnef) : IR_OP(cmpned));
    IRNode* real_compare = GeneratorEmit(gen, NewIR2(compare, ar, br));
    IRNode* imag_compare = GeneratorEmit(gen, NewIR2(compare, ai, bi));
    IRNode* result = GeneratorEmit(
        gen, NewIR2(node->base.op == AST_OP(equal) ? IR_OP(andi)
                                                   : IR_OP(ori),
                    real_compare, imag_compare));
    IRSetType(result, NewTypeRecordWithSize(kTypeBool, kQualPlain));
    return TypeIsBool(node->base.type)
               ? result
               : GenerateZeroExtend(gen, &node->base, result);
  }

  IROpcode add = use_float ? IR_OP(addf) : IR_OP(addd);
  IROpcode sub = use_float ? IR_OP(subf) : IR_OP(subd);
  IROpcode mul = use_float ? IR_OP(mulf) : IR_OP(muld);
  IROpcode div = use_float ? IR_OP(divf) : IR_OP(divd);
  if (node->base.op == AST_OP(plus) ||
      node->base.op == AST_OP(minus)) {
    IROpcode operation =
        node->base.op == AST_OP(plus) ? add : sub;
    IRNode* result_address = NULL;
    IRNode* result =
        NewComplexResult(gen, node->base.type, &result_address);
    IRNode* real = GeneratorEmit(
        gen, NewIR2(operation,
                    LoadConvertedComplexComponent(
                        gen, left_address, node->left->type, element_type,
                        false),
                    LoadConvertedComplexComponent(
                        gen, right_address, node->right->type, element_type,
                        false)));
    IRSetType(real, element_type);
    StoreComplexComponent(gen, result_address, element_type, false, real);
    IRNode* imaginary = GeneratorEmit(
        gen, NewIR2(operation,
                    LoadConvertedComplexComponent(
                        gen, left_address, node->left->type, element_type,
                        true),
                    LoadConvertedComplexComponent(
                        gen, right_address, node->right->type, element_type,
                        true)));
    IRSetType(imaginary, element_type);
    StoreComplexComponent(gen, result_address, element_type, true,
                          imaginary);
    return result;
  }

  switch (node->base.op) {
    case AST_OP(mult): {
      IRNode* result_address = NULL;
      IRNode* result =
          NewComplexResult(gen, node->base.type, &result_address);
      IRNode* arbr = GeneratorEmit(
          gen, NewIR2(mul,
                      LoadConvertedComplexComponent(
                          gen, left_address, node->left->type, element_type,
                          false),
                      LoadConvertedComplexComponent(
                          gen, right_address, node->right->type, element_type,
                          false)));
      IRNode* arbr_spill =
          GeneratorSpillValueToTemp(gen, arbr, element_type);
      IRNode* aibi = GeneratorEmit(
          gen, NewIR2(mul,
                      LoadConvertedComplexComponent(
                          gen, left_address, node->left->type, element_type,
                          true),
                      LoadConvertedComplexComponent(
                          gen, right_address, node->right->type, element_type,
                          true)));
      arbr =
          GeneratorReloadSpilledValue(gen, arbr_spill, element_type);
      IRNode* real = GeneratorEmit(gen, NewIR2(sub, arbr, aibi));
      IRSetType(real, element_type);
      StoreComplexComponent(gen, result_address, element_type, false, real);

      IRNode* arbi = GeneratorEmit(
          gen, NewIR2(mul,
                      LoadConvertedComplexComponent(
                          gen, left_address, node->left->type, element_type,
                          false),
                      LoadConvertedComplexComponent(
                          gen, right_address, node->right->type, element_type,
                          true)));
      IRNode* arbi_spill =
          GeneratorSpillValueToTemp(gen, arbi, element_type);
      IRNode* aibr = GeneratorEmit(
          gen, NewIR2(mul,
                      LoadConvertedComplexComponent(
                          gen, left_address, node->left->type, element_type,
                          true),
                      LoadConvertedComplexComponent(
                          gen, right_address, node->right->type, element_type,
                          false)));
      arbi =
          GeneratorReloadSpilledValue(gen, arbi_spill, element_type);
      IRNode* imaginary = GeneratorEmit(gen, NewIR2(add, arbi, aibr));
      IRSetType(imaginary, element_type);
      StoreComplexComponent(gen, result_address, element_type, true,
                            imaginary);
      return result;
    }
    case AST_OP(div): {
      IRNode* result_address = NULL;
      IRNode* result =
          NewComplexResult(gen, node->base.type, &result_address);
      if (StringEqual(compiler->target_name, "65c02")) {
        IRNode* denominator_real = LoadConvertedComplexComponent(
            gen, right_address, node->right->type, element_type, false);
        IRNode* brbr = GeneratorEmit(
            gen, NewIR2(mul, denominator_real, denominator_real));
        IRNode* brbr_spill =
            GeneratorSpillValueToTemp(gen, brbr, element_type);
        IRNode* denominator_imag = LoadConvertedComplexComponent(
            gen, right_address, node->right->type, element_type, true);
        IRNode* bibi = GeneratorEmit(
            gen, NewIR2(mul, denominator_imag, denominator_imag));
        brbr =
            GeneratorReloadSpilledValue(gen, brbr_spill, element_type);
        IRNode* denominator = GeneratorEmit(gen, NewIR2(add, brbr, bibi));
        IRNode* denominator_spill =
            GeneratorSpillValueToTemp(gen, denominator, element_type);

        IRNode* arbr = GeneratorEmit(
            gen, NewIR2(mul,
                        LoadConvertedComplexComponent(
                            gen, left_address, node->left->type, element_type,
                            false),
                        LoadConvertedComplexComponent(
                            gen, right_address, node->right->type, element_type,
                            false)));
        IRNode* arbr_spill =
            GeneratorSpillValueToTemp(gen, arbr, element_type);
        IRNode* aibi = GeneratorEmit(
            gen, NewIR2(mul,
                        LoadConvertedComplexComponent(
                            gen, left_address, node->left->type, element_type,
                            true),
                        LoadConvertedComplexComponent(
                            gen, right_address, node->right->type, element_type,
                            true)));
        arbr =
            GeneratorReloadSpilledValue(gen, arbr_spill, element_type);
        IRNode* numerator_real =
            GeneratorEmit(gen, NewIR2(add, arbr, aibi));
        denominator = GeneratorReloadSpilledValue(
            gen, denominator_spill, element_type);
        IRNode* real = GeneratorEmit(
            gen, NewIR2(div, numerator_real, denominator));
        IRSetType(real, element_type);
        StoreComplexComponent(
            gen, result_address, element_type, false, real);

        IRNode* aibr = GeneratorEmit(
            gen, NewIR2(mul,
                        LoadConvertedComplexComponent(
                            gen, left_address, node->left->type, element_type,
                            true),
                        LoadConvertedComplexComponent(
                            gen, right_address, node->right->type, element_type,
                            false)));
        IRNode* aibr_spill =
            GeneratorSpillValueToTemp(gen, aibr, element_type);
        IRNode* arbi = GeneratorEmit(
            gen, NewIR2(mul,
                        LoadConvertedComplexComponent(
                            gen, left_address, node->left->type, element_type,
                            false),
                        LoadConvertedComplexComponent(
                            gen, right_address, node->right->type, element_type,
                            true)));
        aibr =
            GeneratorReloadSpilledValue(gen, aibr_spill, element_type);
        IRNode* numerator_imag =
            GeneratorEmit(gen, NewIR2(sub, aibr, arbi));
        denominator = GeneratorReloadSpilledValue(
            gen, denominator_spill, element_type);
        IRNode* imaginary = GeneratorEmit(
            gen, NewIR2(div, numerator_imag, denominator));
        IRSetType(imaginary, element_type);
        StoreComplexComponent(
            gen, result_address, element_type, true, imaginary);
        return result;
      }
      IRNode* ar_spill = GeneratorSpillValueToTemp(
          gen, LoadConvertedComplexComponent(
                   gen, left_address, node->left->type, element_type, false),
          element_type);
      IRNode* ai_spill = GeneratorSpillValueToTemp(
          gen, LoadConvertedComplexComponent(
                   gen, left_address, node->left->type, element_type, true),
          element_type);
      IRNode* br_spill = GeneratorSpillValueToTemp(
          gen, LoadConvertedComplexComponent(
                   gen, right_address, node->right->type, element_type, false),
          element_type);
      IRNode* bi_spill = GeneratorSpillValueToTemp(
          gen, LoadConvertedComplexComponent(
                   gen, right_address, node->right->type, element_type, true),
          element_type);
      IRNode* absolute_br = GenerateFloatingAbsoluteValue(
          gen, GeneratorReloadSpilledValue(gen, br_spill, element_type),
          element_type, use_float);
      IRNode* absolute_br_spill =
          GeneratorSpillValueToTemp(gen, absolute_br, element_type);
      IRNode* absolute_bi = GenerateFloatingAbsoluteValue(
          gen, GeneratorReloadSpilledValue(gen, bi_spill, element_type),
          element_type, use_float);
      IROpcode greater_equal =
          use_float ? IR_OP(cmpgef) : IR_OP(cmpged);
      IRNode* real_dominates = GeneratorEmit(
          gen, NewIR2(greater_equal,
                      GeneratorReloadSpilledValue(
                          gen, absolute_br_spill, element_type),
                      absolute_bi));
      IRNode* imaginary_branch = NewIR(IR_OP(label));
      IRNode* end = NewIR(IR_OP(label));
      GeneratorEmit(
          gen, NewIR2(IR_OP(bfalse), real_dominates, imaginary_branch));
      GenerateStableComplexDivisionBranch(
          gen, result_address, element_type, use_float, ar_spill, ai_spill,
          br_spill, bi_spill, true);
      GeneratorEmit(gen, NewIR1(IR_OP(bra), end));
      GeneratorEmit(gen, imaginary_branch);
      GenerateStableComplexDivisionBranch(
          gen, result_address, element_type, use_float, ar_spill, ai_spill,
          br_spill, bi_spill, false);
      GeneratorEmit(gen, end);
      return result;
    }
    default:
      assert(false);
      return NULL;
  }
}

static IRNode* GenerateComplexBinaryExpression(Generator* gen,
                                               BinaryASTNode* node) {
  IRNode* left_value = GenerateExpression(gen, node->left);
  IRNode* left_address =
      ComplexObjectAddress(gen, left_value, node->left->type);
  // Complex expression results use addressable temporary storage. Preserve
  // the left operand before evaluating the right, which may reuse that storage
  // even when neither expression contains a call (for example, two CMPLX
  // compound literals).
  left_address = GeneratorSpillObjectToTemp(
      gen, left_address, node->left->type);
  IRNode* right_value = GenerateExpression(gen, node->right);
  IRNode* right_address =
      ComplexObjectAddress(gen, right_value, node->right->type);
  return GenerateComplexBinaryFromAddresses(gen, node, left_address,
                                            right_address);
}

static IRNode* GenerateBinaryExpression(Generator* gen, BinaryASTNode* node) {
  if (TypeIsVector(node->left->type) ||
      TypeIsVector(node->right->type)) {
    IROpcode opcode = IR_OP(nop);
    switch (node->base.op) {
      case AST_OP(plus): opcode = IR_OP(vadd); break;
      case AST_OP(minus): opcode = IR_OP(vsub); break;
      case AST_OP(mult): opcode = IR_OP(vmul); break;
      case AST_OP(div): opcode = IR_OP(vdiv); break;
      case AST_OP(mod): opcode = IR_OP(vmod); break;
      case AST_OP(lshift): opcode = IR_OP(vlsl); break;
      case AST_OP(rshiftl): opcode = IR_OP(vlsr); break;
      case AST_OP(rshifta): opcode = IR_OP(vasr); break;
      case AST_OP(and): opcode = IR_OP(vand); break;
      case AST_OP(bitor): opcode = IR_OP(vor); break;
      case AST_OP(exor): opcode = IR_OP(vxor); break;
      case AST_OP(equal): opcode = IR_OP(vcmpeq); break;
      case AST_OP(noteq): opcode = IR_OP(vcmpne); break;
      case AST_OP(less): opcode = IR_OP(vcmplt); break;
      case AST_OP(lesseq): opcode = IR_OP(vcmple); break;
      case AST_OP(greater): opcode = IR_OP(vcmpgt); break;
      case AST_OP(greatereq): opcode = IR_OP(vcmpge); break;
      default:
        assert(false && "unsupported vector binary operation");
    }
    if (TypeIsUnsigned(TypeVectorElement(node->left->type))) {
      switch (opcode) {
        case IR_OP(vcmplt): opcode = IR_OP(vcmpltu); break;
        case IR_OP(vcmple): opcode = IR_OP(vcmpleu); break;
        case IR_OP(vcmpgt): opcode = IR_OP(vcmpgtu); break;
        case IR_OP(vcmpge): opcode = IR_OP(vcmpgeu); break;
        default: break;
      }
    }
    IRNode* left = GenerateExpression(gen, node->left);
    IRNode* right = GenerateExpression(gen, node->right);
    Symbol* temporary = SyntaxNewTemporary(gen->syntax, node->base.type);
    temporary->flags.address_taken = true;
    IRNode* destination = GeneratorGetVariable(gen, temporary);
    IRNode* operation =
        IRSetType(GeneratorEmit(gen, NewIR3(opcode, destination, left, right)),
                  node->base.type);
    operation->aux = node->left->type;
    return destination;
  }
  if (TypeIsInt128(node->base.type) || TypeIsInt128(node->left->type) ||
      TypeIsInt128(node->right->type)) {
    return GenerateInt128Binary(gen, node);
  }
  if (TypeIsComplex(node->left->type) ||
      TypeIsComplex(node->right->type)) {
    return GenerateComplexBinaryExpression(gen, node);
  }
  if (TypeUsesLongDoubleRepresentation(node->base.type) ||
      TypeUsesLongDoubleRepresentation(node->left->type) ||
      TypeUsesLongDoubleRepresentation(node->right->type)) {
    return GenerateLongDoubleBinary(gen, node);
  }
  // Preserve the left result while evaluating a call on the right. Targets
  // with selectable return registers can still use a globally shared
  // temporary register bank that callees clobber (notably the 65C02).
  ASTNode* lhs = node->left;
  ASTNode* rhs = node->right;
  bool is_commutative = IsCommutative(node->base.op);
  TypeRecord* pm_compare_type = NULL;
  if (node->base.op == AST_OP(equal) || node->base.op == AST_OP(noteq)) {
    if (TypeIsMemberPointer(lhs->type) &&
        (TypeIsMemberPointer(rhs->type) ||
         GenerateIsNullMemberPointerOperand(rhs, lhs->type))) {
      pm_compare_type = lhs->type;
    } else if (TypeIsMemberPointer(rhs->type) &&
               GenerateIsNullMemberPointerOperand(lhs, rhs->type)) {
      pm_compare_type = rhs->type;
      ASTNode* tmp = lhs;
      lhs = rhs;
      rhs = tmp;
    }
  }
  // If the operation is commutative, put a constant on the right side so that
  // it's easier to fold constants.
  if (is_commutative && pm_compare_type == NULL) {
    if (CanRegenerateExpressionAcrossCall(lhs) &&
        !CanRegenerateExpressionAcrossCall(rhs)) {
      ASTNode* tmp = lhs;
      lhs = rhs;
      rhs = tmp;
    }
  }
  bool stash_call_results = ContainsCall(rhs);
  bool regenerate_left_after_call =
      stash_call_results && CanRegenerateExpressionAcrossCall(lhs);
  IRNode* left = NULL;
  IRNode* left_spill = NULL;
  TypeRecord* left_spill_type = NULL;
  if (!regenerate_left_after_call) {
    left = GenerateExpression(gen, lhs);
    if (stash_call_results) {
      left_spill_type = left->type;
      left_spill = GeneratorSpillValueToTemp(gen, left, left_spill_type);
    }
  }
  IRNode* right = GenerateExpression(gen, rhs);
  if (regenerate_left_after_call) {
    left = GenerateExpression(gen, lhs);
  } else if (left_spill != NULL) {
    left = GeneratorReloadSpilledValue(gen, left_spill, left_spill_type);
  }
  if (pm_compare_type != NULL) {
    node->left = lhs;
    node->right = rhs;
    return GenerateMemberPointerComparison(gen, node);
  }
  ASTNode* opcode_type_node =
      (node->base.op == AST_OP(plus) || node->base.op == AST_OP(minus)) &&
              TypeIsPointerOrArray(node->base.type)
          ? &node->base
          : rhs;
  IROpcode opcode = FindIROpcode(opcode_type_node, node->base.op);
  IRNode* result = GeneratorEmit(gen, NewIR2(opcode, left, right));
  if (IRIsComparison(result)) {
    TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
    if (node->base.type == NULL || TypeIsBool(node->base.type)) {
      return IRSetType(result,
                       node->base.type == NULL ? bool_type : node->base.type);
    }
    IRSetType(result, bool_type);
    return GenerateZeroExtend(gen, &node->base, result);
  }
  // Division and remainder signedness belongs to the converted operands. An
  // enclosing cast can make the AST result type differ from that operation
  // type; carrying the cast type here would select signed division for an
  // unsigned quotient before the separate cast IR node is applied.
  TypeRecord* result_type =
      opcode == IR_OP(divi) || opcode == IR_OP(modi) ? left->type
                                                     : node->base.type;
  return IRSetType(result, result_type);
}

// Pick the cmp3way IR opcode for the (converted, common) operand type.
static IROpcode ThreeWayIROpcode(TypeRecord* type) {
  if (TypeUsesFloat32Representation(type)) {
    return IR_OP(cmp3wayf);
  }
  if (TypeUsesFloat64Representation(type)) {
    return IR_OP(cmp3wayd);
  }
  if (TypeIsPointerOrArray(type)) {
    return IR_OP(cmp3waya);
  }
  if (TypeIsUnsigned(type)) {
    return IR_OP(cmp3wayu);
  }
  return IR_OP(cmp3wayi);
}

// Lower a built-in scalar `a <=> b`.  The cmp3way op yields a signed integer
// -1/0/1 (and 2 = unordered for floats); that value is stored into the `int _v`
// member (offset 0) of a fresh comparison-category temporary, mirroring the way
// struct-by-value results are materialized.
static IRNode* GenerateThreeWayComparison(Generator* gen, BinaryASTNode* node) {
  bool stash_left = ContainsCall(node->right);
  bool regenerate_left_after_call =
      stash_left && CanRegenerateExpressionAcrossCall(node->left);
  IRNode* left = NULL;
  IRNode* left_spill = NULL;
  TypeRecord* left_spill_type = NULL;
  if (!regenerate_left_after_call) {
    left = GenerateExpression(gen, node->left);
    if (stash_left) {
      left_spill_type = left->type;
      left_spill = GeneratorSpillValueToTemp(gen, left, left_spill_type);
    }
  }
  IRNode* right = GenerateExpression(gen, node->right);
  if (regenerate_left_after_call) {
    left = GenerateExpression(gen, node->left);
  } else if (left_spill != NULL) {
    left = GeneratorReloadSpilledValue(gen, left_spill, left_spill_type);
  }
  TypeRecord* operand_type = node->right->type;
  IROpcode opcode = ThreeWayIROpcode(operand_type);
  IRNode* cmp = GeneratorEmit(gen, NewIR2(opcode, left, right));
  TypeRecord* int_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  IRSetType(cmp, int_type);

  IRNode* result;
  IRNode* addr;
  if (gen->current_struct_address != NULL) {
    addr = gen->current_struct_address;
    result = addr;
  } else {
    Symbol* tmp = SyntaxNewTemporary(gen->syntax, node->base.type);
    IRNode* var = GeneratorGetVariable(gen, tmp);
    addr = GeneratorEmit(gen, NewIR1(IR_OP(addressof), var));
    IRSetType(addr, NewPointerTo(kQualPlain, node->base.type));
    result = var;
  }
  // Store into the category's `int _v` member (offset 0).  The store width must
  // match the target's int size (e.g. 16-bit on the 6502).
  IROpcode store_op = int_type->size >= 4   ? IR_OP(store32)
                      : int_type->size == 2 ? IR_OP(store16)
                                            : IR_OP(store8);
  GeneratorEmit(gen, NewIR2(store_op, addr, cmp));
  return result;
}

static IRNode* GenerateUnaryExpression(Generator* gen, UnaryASTNode* node) {
  if (TypeIsInt128(node->base.type) || TypeIsInt128(node->sub->type)) {
    return GenerateInt128Unary(gen, node);
  }
  IRNode* sub = GenerateExpression(gen, node->sub);
  if (TypeIsVector(node->sub->type)) {
    if (node->base.op == AST_OP(uplus)) {
      return sub;
    }
    IROpcode opcode = node->base.op == AST_OP(uminus)
                          ? IR_OP(vneg)
                          : IR_OP(vonescomp);
    Symbol* temporary = SyntaxNewTemporary(gen->syntax, node->base.type);
    temporary->flags.address_taken = true;
    IRNode* destination = GeneratorGetVariable(gen, temporary);
    IRSetType(GeneratorEmit(gen, NewIR2(opcode, destination, sub)),
              node->base.type);
    return destination;
  }
  if (TypeIsComplex(node->sub->type)) {
    if (node->base.op == AST_OP(uplus)) {
      return sub;
    }
    assert(node->base.op == AST_OP(uminus));
    TypeRecord* element_type = ComplexElementTypeRecord(node->sub->type);
    IRNode* address =
        ComplexObjectAddress(gen, sub, node->sub->type);
    if (TypeUsesLongDoubleRepresentation(element_type)) {
      IRNode* real = GenerateLongDoubleNegate(
          gen, LoadComplexComponent(gen, address, element_type, false),
          element_type);
      IRNode* imaginary = GenerateLongDoubleNegate(
          gen, LoadComplexComponent(gen, address, element_type, true),
          element_type);
      return StoreComplexResult(gen, node->base.type, real, imaginary);
    }
    IROpcode negate = TypeUsesFloat32Representation(element_type)
                          ? IR_OP(negf)
                          : IR_OP(negd);
    IRNode* real = GeneratorEmit(
        gen, NewIR1(negate,
                    LoadComplexComponent(gen, address, element_type, false)));
    IRNode* imaginary = GeneratorEmit(
        gen, NewIR1(negate,
                    LoadComplexComponent(gen, address, element_type, true)));
    IRSetType(real, element_type);
    IRSetType(imaginary, element_type);
    return StoreComplexResult(gen, node->base.type, real, imaginary);
  }
  if (node->base.op == AST_OP(uplus)) {
    return sub;
  }
  if (TypeUsesLongDoubleRepresentation(node->base.type) &&
      node->base.op == AST_OP(uminus)) {
    return GenerateLongDoubleNegate(gen, sub, node->base.type);
  }
  IROpcode opcode = FindIROpcode(&node->base, node->base.op);
  IRNode* result = GeneratorEmit(gen, NewIR1(opcode, sub));
  if (node->base.op == AST_OP(not) && !TypeIsBool(node->base.type)) {
    IRSetType(result, NewTypeRecordWithSize(kTypeBool, kQualPlain));
    return GenerateZeroExtend(gen, (ASTNode*)node, result);
  }
  return IRSetType(result, node->base.type);
}


static IROpcode IncDecArithmeticOp(ASTNode* node, bool is_inc) {
  if (TypeIsIntegral(node->type)) {
    return is_inc ? IR_OP(addi) : IR_OP(subi);
  }
  if (TypeUsesFloat32Representation(node->type)) {
    return is_inc ? IR_OP(addf) : IR_OP(subf);
  }
  if (TypeUsesFloat64Representation(node->type)) {
    return is_inc ? IR_OP(addd) : IR_OP(subd);
  }
  return is_inc ? IR_OP(adda) : IR_OP(suba);
}

static IROpcode IncDecOp(ASTNode* node, bool is_inc) {
  if (TypeIsIntegral(node->type)) {
    int size = node->type->size;
    if (TypeIsUnsigned(node->type)) {
      switch (size) {
        case 1:
          return is_inc ? IR_OP(uinc8) : IR_OP(udec8);
        case 2:
          return is_inc ? IR_OP(uinc16) : IR_OP(udec16);
        case 4:
          return is_inc ? IR_OP(uinc32) : IR_OP(udec32);
        case 8:
          return is_inc ? IR_OP(uinc64) : IR_OP(udec64);
        default:
          abort();
      }
    } else {
      switch (size) {
        case 1:
          return is_inc ? IR_OP(inc8) : IR_OP(dec8);
        case 2:
          return is_inc ? IR_OP(inc16) : IR_OP(dec16);
        case 4:
          return is_inc ? IR_OP(inc32) : IR_OP(dec32);
        case 8:
          return is_inc ? IR_OP(inc64) : IR_OP(dec64);
        default:
          abort();
      }
    }
  }
  if (TypeUsesFloat32Representation(node->type)) {
    return is_inc ? IR_OP(incf) : IR_OP(decf);
  }
  if (TypeUsesFloat64Representation(node->type)) {
    return is_inc ? IR_OP(incd) : IR_OP(decd);
  }
  return is_inc ? IR_OP(inca) : IR_OP(deca);
}

static StructMember* BitfieldReferenceMember(ASTNode* node) {
  if (node == NULL || !IsBitfieldReference(node)) {
    return NULL;
  }
  StructMember* member =
      ((StructMemberASTNode*)((BinaryASTNode*)node)->right)->member;
  return member != NULL && member->symbol != NULL ? member : NULL;
}

static IRNode* EmitBitfieldIntOp(Generator* gen, IROpcode opcode,
                                 IRNode* value, int64_t constant,
                                 TypeRecord* type) {
  return IRSetType(
      GeneratorEmit(gen, NewIR2(opcode, value,
                                GeneratorGetIntConstant(gen, type, constant))),
      type);
}

static IRNode* EmitBitfieldBinaryOp(Generator* gen, IROpcode opcode,
                                    IRNode* left, IRNode* right,
                                    TypeRecord* type) {
  return IRSetType(GeneratorEmit(gen, NewIR2(opcode, left, right)), type);
}

// getbit and setbit work within one register, which cannot hold a 64-bit
// storage unit on 32-bit targets; those fields use ordinary 64-bit shifts and
// masks instead.
static bool BitfieldNeedsWideOps(StructMember* bitfield) {
  return bitfield->symbol->type->size > 4;
}

// The value of |bitfield| held in |word|, the storage unit containing it.
static IRNode* ExtractBitfieldValue(Generator* gen, IRNode* word,
                                    StructMember* bitfield) {
  if (bitfield->bit_size == bitfield->symbol->type->size * 8) {
    return word;
  }
  if (BitfieldNeedsWideOps(bitfield)) {
    TypeRecord* type = bitfield->symbol->type;
    IRNode* high = EmitBitfieldIntOp(
        gen, IR_OP(lsli), word, 64 - (bitfield->bit_offset + bitfield->bit_size),
        type);
    return EmitBitfieldIntOp(gen,
                             TypeIsUnsigned(type) ? IR_OP(lsri) : IR_OP(asri),
                             high, 64 - bitfield->bit_size, type);
  }
  IRNode* bitload = GeneratorEmit(
      gen, NewIR3(IR_OP(getbit), word,
                  GeneratorGetIntConstant(gen, bitfield->symbol->type,
                                          bitfield->bit_offset),
                  GeneratorGetIntConstant(gen, bitfield->symbol->type,
                                          bitfield->bit_size)));
  return IRSetType(bitload, bitfield->symbol->type);
}

// |word| with the bits of |bitfield| replaced by |value|.
static IRNode* InsertBitfieldValue(Generator* gen, IRNode* word, IRNode* value,
                                   StructMember* bitfield) {
  if (bitfield->bit_size == bitfield->symbol->type->size * 8) {
    return value;
  }
  if (BitfieldNeedsWideOps(bitfield)) {
    TypeRecord* type = bitfield->symbol->type;
    uint64_t mask = ((UINT64_C(1) << bitfield->bit_size) - 1)
                    << bitfield->bit_offset;
    IRNode* shifted =
        EmitBitfieldIntOp(gen, IR_OP(lsli), value, bitfield->bit_offset, type);
    IRNode* field =
        EmitBitfieldIntOp(gen, IR_OP(andi), shifted, (int64_t)mask, type);
    IRNode* rest =
        EmitBitfieldIntOp(gen, IR_OP(andi), word, (int64_t)~mask, type);
    return EmitBitfieldBinaryOp(gen, IR_OP(ori), field, rest, type);
  }
  IRNode* bitstore = GeneratorEmit(
      gen, NewIR4(IR_OP(setbit), word, value,
                  GeneratorGetIntConstant(gen, bitfield->symbol->type,
                                          bitfield->bit_offset),
                  GeneratorGetIntConstant(gen, bitfield->symbol->type,
                                          bitfield->bit_size)));
  // The result is the updated storage word, not the field itself: keep the
  // word's type so store-to-load forwarding can match a later load of that word.
  TypeRecord* word_type =
      word->type != NULL ? word->type : bitfield->symbol->type;
  return IRSetType(bitstore, word_type);
}

static IRNode* LoadBitfield(Generator* gen, IRNode* load, BinaryASTNode* node) {
  StructMember* bitfield = BitfieldReferenceMember((ASTNode*)node);
  if (bitfield == NULL) {
    return load;
  }
  // The word load is a use of the variable that contains the field. Callers
  // must not mark that load again.
  CheckForVarUse(load, (ASTNode*)node);
  return ExtractBitfieldValue(gen, load, bitfield);
}

// Given a value loaded from a struct word containing a bitfield and new value
// to store in the bitfield, return the new word value to be stored back into
// the struct.
static IRNode* CalculateNewBitfieldValue(Generator* gen, IRNode* load,
                                         IRNode* value,
                                         BinaryASTNode* member_ref_node) {
  StructMember* member = BitfieldReferenceMember((ASTNode*)member_ref_node);
  if (member == NULL) {
    return value;
  }
  // setbit only builds the updated word in a register.  The store that writes
  // that word back is the variable definition; marking setbit itself makes
  // SSA renaming assert, because a definition has to be a store.
  return InsertBitfieldValue(gen, load, value, member);
}

static IRNode* GenerateVariableReference(Generator* gen,
                                         IdentifierASTNode* node) {
  // A VLA object declaration stores its runtime address holder in value.other.
  // A function parameter uses the same union slot for arg_number, even when
  // its adjusted array type still contains a variable bound.
  if (!node->symbol->flags.is_argument && TypeIsVLAObject(node->symbol->type) &&
      node->symbol->value.other != NULL) {
    IRNode* address_holder = node->symbol->value.other;
    return GeneratorReloadSpilledValue(
        gen, address_holder, address_holder->type->next);
  }
  if (SymbolNeedsDynamicStackAllocation(node->symbol) &&
      node->symbol->value.other != NULL) {
    IRNode* address_holder = node->symbol->value.other;
    IRNode* address = GeneratorReloadSpilledValue(
        gen, address_holder, address_holder->type->next);
    if ((node->base.flags & kASTNeedAddress) != 0 ||
        TypeIsArray(node->base.type) ||
        TypeIsVector(node->base.type) ||
        TypeIsStructOrUnion(node->base.type) ||
        TypeUsesLongDoubleRepresentation(node->base.type) ||
        TypeIsInt128(node->base.type) ||
        TypeIsMemberPointerAggregate(node->base.type)) {
      return address;
    }
    IRNode* result = EmitObjectLoad(gen, &node->base, address);
    return result;
  }
  IRNode* var_ref = GeneratorGetVariable(gen, node->symbol);
  if (TypeIsReference(node->symbol->type)) {
    if ((node->base.flags & kASTIsDeclaration) != 0 &&
        (node->base.flags & kASTNeedAddress) != 0) {
      return var_ref;
    }
    TypeRecord* referent = ObjectTypeForExpression(&node->base);
    IRNode* ref_addr =
        IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(loada), var_ref)),
                  NewPointerTo(kQualPlain, referent));
    if ((node->base.flags & kASTNeedAddress) != 0 ||
        TypeIsArray(referent) || TypeIsVector(referent) ||
        TypeIsStructOrUnion(referent) ||
        TypeUsesLongDoubleRepresentation(referent) ||
        TypeIsInt128(referent) ||
        TypeIsMemberPointerAggregate(referent) ||
        TypeIsFunction(referent)) {
      // The slot holds the object address.  Mark the load as a use so SSA
      // keeps the storea that bound the reference; without this, a later
      // `B& b = d; b.virtual()` reads an uninitialized register.
      IRSetVarUse(ref_addr, node->symbol);
      return ref_addr;
    }
    IRNode* result = EmitObjectLoad(gen, &node->base, ref_addr);
    IRSetVarUse(result, node->symbol);
    return result;
  }
  IRNode* result;
  if ((node->base.flags & kASTNeedAddress) != 0 ||
      TypeIsArray(node->base.type) ||
      TypeIsFunction(node->base.type) ||
      TypeIsVector(node->base.type) ||
      TypeIsStructOrUnion(node->base.type) ||
      TypeUsesLongDoubleRepresentation(node->base.type) ||
      TypeIsInt128(node->base.type) ||
      TypeIsMemberPointerAggregate(node->base.type)) {
    if (TypeIsInt128(node->base.type) && node->symbol != NULL) {
      node->symbol->flags.address_taken = true;
    }
    // Need the address of the node, not the value.  A whole struct/union is
    // likewise handled by its address: the raw variable/argument node is
    // returned directly and never loaded here.  Do NOT mark it as a var-use --
    // it is the variable node itself, not a load, and a non-load var reference
    // breaks SSA renaming.  Consumers that copy the whole aggregate (a
    // struct-by-value call argument, a struct return, etc.) attach the var-use
    // to the load-like node (`structarg`, ...) they build around it.
    if (TypeIsArray(node->symbol->type) ||
        TypeIsStructOrUnion(node->symbol->type)) {
      GenerateConstexprObjectMarker(gen, node->symbol, var_ref,
                                    node->base.location);
    }
    result = var_ref;
  } else {
    if (TypeIsAtomic(node->base.type) && node->symbol != NULL) {
      node->symbol->flags.address_taken = true;
    }
    result = EmitObjectLoad(gen, &node->base, var_ref);
    if (!TypeIsAtomic(node->base.type)) {
      IRSetVarUse(result, node->symbol);
    }
  }
  if ((node->base.flags & kASTNrvoMarker) != 0) {
    var_ref->flags |= kIRNrvoMarker;
  }
  return result;
}

// Increment or decrement a complex thing.  This will generate a load, modify,
// store sequence.
static IRNode* IncDecComplex(Generator* gen, UnaryASTNode* node, bool is_post,
                              bool is_inc) {
  IRNode* addr = GenerateExpression(gen, node->sub);
  IRNode* inc_amount;
  // IROpcode mov_op;
  TypeRecord* type = node->base.type;
  if (TypeIsPointer(node->sub->type)) {
    if (TypeIsVLA(node->sub->type->next)) {
      inc_amount = node->sub->type->next->info.array.size.vla.codegen_info;
     // mov_op = IR_OP(rmova);
    } else {
      // Increment by size of thing pointed to.
      inc_amount = GeneratorGetIntConstant(gen, type,
                                           node->sub->type->next->size);
      //mov_op = IR_OP(rmova);
      type = node->sub->type;
    }
  } else {
    // Increment or decrement by one.
   // mov_op = IR_OP(rmovi);
    if (TypeIsFloatingPoint(node->sub->type)) {
//      if (TypeIsFloat(node->sub->type)) {
//        mov_op = IR_OP(rmovf);
//      } else {
//        mov_op = IR_OP(rmovd);
//      }
      inc_amount = GeneratorGetFloatingPointConstant(gen, type, 1);
    } else {
      inc_amount = GeneratorGetIntConstant(gen, type, 1);
    }
  }

   
  StructMember* inc_bitfield = BitfieldReferenceMember(node->sub);
  IROpcode load_op = inc_bitfield != NULL ? BitfieldLoadOpcode(inc_bitfield)
                                         : GetLoadOpcode((ASTNode*)node);
  TypeRecord* load_ty =
      inc_bitfield != NULL ? BitfieldWordType(inc_bitfield) : type;
  IRNode* load =
      IRSetType(GeneratorEmit(gen, NewIR1(load_op, addr)), load_ty);

  // If his is a bitfield, the 'load' contains the value of the whole
  // word containing the bitfield.  We extract the bits of the field into
  // 'value'.
  IRNode* value = load;
  if (inc_bitfield != NULL) {
    // LoadBitfield records the variable use on this load.
    value = LoadBitfield(gen, load, (BinaryASTNode*)node->sub);
  } else {
    CheckForVarUse(load, node->sub);
  }

  bool value_is_used = ASTNodeUsesValue(node->base.parent, &node->base);
  
  IRNode* tmp = NULL;
  if (is_post && value_is_used) {
    // If this is a post-operation (x++ or x--) then we need to record
    // the pre-incremented value in a temporary.
    tmp = GeneratorEmit(gen, NewIR(IR_OP(tmp)));
    IRSetType(tmp, load->type);
    load->dest = tmp;
    // IRNode* move = GeneratorEmit(gen, NewIR2(mov_op, tmp, load));
    // IRSetType(move, load->type);
  }
  IROpcode op = IncDecArithmeticOp(node->sub, is_inc);

  // Increment or decrement the value.
  IRNode* new_value = GeneratorEmit(gen, NewIR2(op, value, inc_amount));
  IRSetType(new_value, node->base.type);

  // If we are operating on a bitfield, we need to set the value back into the
   // word we are storing.
   if (inc_bitfield != NULL) {
     new_value = CalculateNewBitfieldValue(gen, load, new_value,
                                           (BinaryASTNode*)node->sub);
   } else if (TypeIsBitInt(node->base.type)) {
     new_value = NormalizeBitIntValue(gen, new_value, node->base.type);
   }

  IROpcode store = inc_bitfield != NULL ? BitfieldStoreOpcode(inc_bitfield)
                                       : GetStoreOpcode((ASTNode*)node);
  IRNode* write = GeneratorEmit(gen, NewIR2(store, addr,
                                            RemoveUnnecesaryShortening(gen, new_value, store)));

  IRSetType(write, new_value->type);
  CheckForVarDef(write, node->sub);

  if (tmp == NULL) {
    // This is a pre-increment operation, store the value and return the
    // post-incremented value.
    // Also does this if the value of the expression is not used.
    StructMember* bitfield = BitfieldReferenceMember(node->sub);
    if (bitfield != NULL && value_is_used) {
      return ExtractBitfieldValue(gen, new_value, bitfield);
    }
    return write;
  }

  // Post increment operation, store value and return pre-incremented value.
  StructMember* bitfield = BitfieldReferenceMember(node->sub);
  if (bitfield != NULL) {
    return ExtractBitfieldValue(gen, tmp, bitfield);
  }
  return tmp;
}

static IRNode* GenerateAtomicIncDec(Generator* gen, UnaryASTNode* node,
                                    bool is_post, bool is_inc) {
  IRNode* address = GenerateExpression(gen, node->sub);
  address = AtomicObjectAddress(gen, address, node->sub->type);
  int amount = TypeIsPointer(node->sub->type) && node->sub->type->next != NULL
                   ? node->sub->type->next->size
                   : 1;
  TypeRecord* value_type = AtomicValueType(node->sub->type);
  IRNode* increment = GeneratorGetIntConstant(gen, value_type, amount);
  IROpcode opcode =
      is_inc ? (is_post ? IR_OP(atomic_fetch_add) : IR_OP(atomic_add_fetch))
             : (is_post ? IR_OP(atomic_fetch_sub) : IR_OP(atomic_sub_fetch));
  IRNode* result = GeneratorEmit(
      gen, NewIR3(opcode, address, increment, AtomicSeqCstOrder(gen)));
  IRSetType(result, AtomicValueType(node->sub->type));
  return result;
}

// Increment and decrement, both pre and post.
// This is a little complex because of the variations in the
// types.
static IRNode* GenerateIncDec(Generator* gen, UnaryASTNode* node, bool is_post,
                              bool is_inc) {
  if (TypeIsAtomic(node->sub->type)) {
    return GenerateAtomicIncDec(gen, node, is_post, is_inc);
  }
  if (TypeUsesLongDoubleRepresentation(node->sub->type)) {
    IRNode* addr = GenerateExpression(gen, node->sub);
    TypeRecord* type = node->sub->type;
    IRNode* value = LoadLongDoubleFromAddress(gen, addr, type);
    bool value_is_used = ASTNodeUsesValue(node->base.parent, &node->base);
    IRNode* old_value = NULL;
    if (is_post && value_is_used) {
      old_value = value;
    }
    IRNode* one = GenerateLongDoubleConstant(gen, type, 1.0);
    IRNode* result = LongDoubleBinaryValues(
        gen, is_inc ? "__davecc_ld_add" : "__davecc_ld_sub", value, one, type);
    IRNode* store = StoreLongDoubleToAddress(gen, addr, result, type);
    CheckForVarDef(store, node->sub);
    if (!is_post && (node->base.flags & kASTNeedAddress) != 0) {
      return addr;
    }
    return (is_post && value_is_used) ? old_value : result;
  }
  // For a bitfield or VLA, we use a load/add/store operation sequence.
  if (IsBitfieldReference(node->sub) ||
      (TypeIsPointer(node->sub->type) && TypeIsVLA(node->sub->type->next))) {
    return IncDecComplex(gen, node, is_post, is_inc);
   }
  
  // Not a bitfield.  We an use the inc/dec IR operations to allow
  // for optimizations at lowering time.
  IRNode* addr = GenerateExpression(gen, node->sub);
  IRNode* inc_amount;
  // IROpcode mov_op;
  TypeRecord* type = node->base.type;
  if (TypeIsPointer(node->sub->type)) {
    // Increment by size of thing pointed to.
    inc_amount = GeneratorGetIntConstant(gen, type,
                                         node->sub->type->next->size);
    // mov_op = IR_OP(rmova);
    type = node->sub->type;
  } else {
    // Increment or decrement by one.
   //  mov_op = IR_OP(rmovi);
    if (TypeIsFloatingPoint(node->sub->type)) {
//      if (TypeIsFloat(node->sub->type)) {
//        mov_op = IR_OP(rmovf);
//      } else {
//        mov_op = IR_OP(rmovd);
//      }
      inc_amount = GeneratorGetFloatingPointConstant(gen, type, 1);
    } else {
      inc_amount = GeneratorGetIntConstant(gen, type, 1);
    }
  }
  
  IRNode* load = NULL;
  bool value_is_used = ASTNodeUsesValue(node->base.parent, &node->base);
  if (is_post && value_is_used) {
    // If this is a post-operation (x++ or x--) then we need to record
    // the pre-incremented value in a temporary.
    IROpcode load_op = GetLoadOpcode((ASTNode*)node);
    load = GeneratorEmit(gen, NewIR1(load_op, addr));
    // The load inherited the address's pointer type; the old value has the
    // operand's type, so a later widening (e.g. `p[(*sp)++]`) must
    // sign-extend it.
    IRSetType(load, node->base.type);
    CheckForVarUse(load, node->sub);
  }
  
  IROpcode op = IncDecOp(node->sub, is_inc);

  // Increment or decrement the value.
  IRNode* modified_value = GeneratorEmit(gen, NewIR2(op, addr, inc_amount));
  if (load != NULL) {
    // Add a fake input to the load.  This allows an optimizer to know that
    // it can't be removed even though it would otherwise have only one
    // output.
    IRAddInput(modified_value, load, true);
  }
  IRSetType(modified_value, node->base.type);

  CheckForVarDef(modified_value, node->sub);

  if (!is_post && (node->base.flags & kASTNeedAddress) != 0) {
    // C++ `++x` is an lvalue; `(++x) += n` needs its address.
    return addr;
  }
  if (load == NULL) {
    // This is a pre-increment operation, store the value and return the
    // post-incremented value.
    // Also does this if the value of the expression is not used.
    return modified_value;
  }

  // Post increment operation, store value and return pre-incremented value.
  return load;
}

static int IntegerTypeBitWidth(TypeRecord* type) {
  if (type != NULL && TypeIsBitInt(type) && type->bit_width > 0) {
    return type->bit_width;
  }
  return type != NULL ? (int)type->size * 8 : 0;
}

static TypeRecord* PointerOffsetTypeFor(TypeRecord* from) {
  if (from != NULL && (TypeIsUnsigned(from) || TypeIsBool(from))) {
    return NewSizeTypeRecord();
  }
  if (compiler->pointer_size == 8) {
    return NewTypeRecordWithSize(kTypeLong, kQualPlain);
  }
  return NewTypeRecordWithSize(kTypeInt, kQualPlain);
}

static IRNode* WidenPointerIndex(Generator* gen, IRNode* index) {
  if (index == NULL || index->type == NULL ||
      TypeIsInt128(index->type) ||
      index->type->size >= compiler->pointer_size) {
    return index;
  }
  TypeRecord* to_type = PointerOffsetTypeFor(index->type);
  int from_bits = IntegerTypeBitWidth(index->type);
  int diff_bytes = (int)to_type->size - (int)index->type->size;
  bool is_unsigned = TypeIsUnsigned(index->type) || TypeIsBool(index->type);
  IRNode* widened;
  if (IRIsConst(index)) {
    IRConstant* c = (IRConstant*)index;
    uint64_t value = (uint64_t)c->value.ivalue;
    uint64_t mask =
        from_bits >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << from_bits) - 1;
    value &= mask;
    if (!is_unsigned && from_bits > 0 &&
        (value & ((uint64_t)1 << (from_bits - 1))) != 0) {
      value |= ~mask;
    }
    widened = GeneratorGetIntConstant(gen, to_type, (int64_t)value);
  } else {
    IROpcode ext_op = is_unsigned ? IR_OP(zeroextendi) : IR_OP(signextendi);
    widened = IRSetType(
        GeneratorEmit(gen,
                      NewIR2(ext_op, index,
                             GeneratorGetIntConstant(gen, to_type,
                                                     diff_bytes * 8))),
        to_type);
  }
  return widened;
}

// This is the scaling of an expression by the size of the type a pointer is
// referring to.  The type is in ref_type and the expression is in expr.  The
// scale can be multiply or divide.  The type's size can be a constant or can
// be derived from the declaration of a Varaible Length Array (VLA).
static IRNode* GeneratePointerScale(Generator* gen, PtrScaleASTNode* node) {
  IRNode* expr = GenerateExpression(gen, node->expr);
  // ptr_scale's AST type is the scaled result (pointer for *element, ptrdiff_t
  // for /element).  Always publish that on the IR value — including the
  // size==1 fast path — so a pointer difference is never left typed as the
  // pointee array (`char[]` size 0) that `suba` inherited.
  TypeRecord* result_type =
      node->base.type != NULL ? node->base.type : expr->type;
  if (result_type != NULL && TypeIsArray(result_type)) {
    // `array + n` scales n with the array operand's type.  The index is a
    // pointer-sized value, not an array: an array-typed IR value is taken to
    // be an object address (the 6502 backend then adds the address of n's
    // variable instead of n).
    result_type = NewPointerTo(kQualPlain, result_type->next);
  }
  IRNode* size_expr;
  if (TypeIsVLA(node->ref_type)) {
    size_expr = node->ref_type->info.array.size.vla.codegen_info;
    if (node->scale_op == AST_OP(mult)) {
      expr = WidenPointerIndex(gen, expr);
      size_expr = WidenPointerIndex(gen, size_expr);
    }
  } else {
    int64_t size = node->ref_type->size;
    if (size == 1) {
      // The index still needs widening: once retyped as the pointer, the add
      // uses all 64 bits of a register whose upper half an `int` leaves
      // unspecified.
      if (node->scale_op == AST_OP(mult)) {
        expr = WidenPointerIndex(gen, expr);
      }
      // Int constants are pooled, so retype a copy rather than the shared node.
      if (IRIsConst(expr) && TypeIsIntegral(expr->type)) {
        return GeneratorGetIntConstant(gen, result_type,
                                       ((IRConstant*)expr)->value.ivalue);
      }
      return IRSetType(expr, result_type);
    }
    if (node->scale_op == AST_OP(mult)) {
      expr = WidenPointerIndex(gen, expr);
    }
    size_expr = GeneratorGetIntConstant(gen, expr->type, size);
  }

  // Scaled by multiplying or dividing.
  IROpcode scale_opcode = IR_OP(muli);
  if (node->scale_op == AST_OP(div)) {
    scale_opcode = IR_OP(divi);
  }
  return IRSetType(GeneratorEmit(gen, NewIR2(scale_opcode, expr, size_expr)),
                   result_type);
}

static IRNode* InitArrayWithString(Generator* gen, ASTNode* node, IRNode* destaddr,
                      IRNode* value, ASTNode* init, TypeRecord* dest_type) {
  // Copy into the destination array, not the string literal.  The literal
  // includes a terminating NUL; an exact-fit array (`char a[3] = "abc"`)
  // stores only the characters.
  size_t memory_size = dest_type != NULL ? (size_t)dest_type->size
                                         : (size_t)init->type->size;
  size_t length;
  ConstantASTNode* string_node = (ConstantASTNode*)init;
  if (TypeIsInt(init->type)) {
    // Wide string literal, string length includes 0 at end.
    length = string_node->value.string->length;
  } else {
    // String literal, string length doesn't include \0.
    length = string_node->value.string->length + 1;
  }
  if (length > memory_size) {
    length = memory_size;
  }
  IRNode* result = IRSetType(GeneratorEmit(gen, NewIR3(IR_OP(memcpy), destaddr, value,
                            GeneratorGetIntConstant(
                                gen, NULL, length))), node->type);
  // CheckForVarDef(result, node);
  return result;
}


// Generate code for a braced initializer.  This contains a vector of designated
// initializers generated by the semantic analyzer.
static bool CXXDesignatedInitFunctionalCastConstructor(ASTNode* init,
                                                     ASTNode** ctor_call) {
  if (init == NULL || ctor_call == NULL) {
    return false;
  }
  if (init->op == AST_OP(expr_init)) {
    return CXXDesignatedInitFunctionalCastConstructor(
        ((ExpressionInitializerASTNode*)init)->expr, ctor_call);
  }
  if (init->op == AST_OP(cast)) {
    return CXXDesignatedInitFunctionalCastConstructor(
        ((CastASTNode*)init)->expr, ctor_call);
  }
  if (init->op == AST_OP(call)) {
    TypeRecord* callee_type = ((VectorASTNode*)init)->left != NULL
                                  ? ((VectorASTNode*)init)->left->type
                                  : NULL;
    if (callee_type != NULL && TypeIsFunction(callee_type) &&
        callee_type->info.function.is_constructor) {
      *ctor_call = init;
      return true;
    }
    return false;
  }
  if (ASTIsInlinedConstructor(init)) {
    *ctor_call = init;
    return true;
  }
  if (init->op == AST_OP(comma)) {
    BinaryASTNode* comma = (BinaryASTNode*)init;
    return CXXDesignatedInitFunctionalCastConstructor(comma->left, ctor_call);
  }
  return false;
}

// The bit-field a designated initializer's final designator names, or NULL.
static StructMember* DesignatedBitfieldMember(
    DesignatedInitializerASTNode* init) {
  if (init->designators == NULL || init->designators->length == 0) {
    return NULL;
  }
  Designator* last =
      init->designators->value.p[init->designators->length - 1];
  if (last->designator_type != kDesignatorStruct) {
    return NULL;
  }
  StructMember* member = last->value.struct_member;
  return member != NULL && member->is_bit_field && member->bit_size > 0 &&
                 member->symbol != NULL && member->symbol->type != NULL
             ? member
             : NULL;
}

static void GenerateBracedInitializer(Generator* gen, ASTNode* node,
                                      BracedInitializerASTNode* init,
                                      IRNode* dest,
                                      bool destination_was_zeroed) {
  for (size_t i = 0; i < init->initializers->length; i++) {
    IRNode* destaddr = dest;
    ASTNode* subinit = (ASTNode*)init->initializers->value.p[i];
    DesignatedInitializerASTNode sequential_init;
    DesignatedInitializerASTNode* designated_init = NULL;
    if (subinit->op == AST_OP(designated_init)) {
      designated_init = (DesignatedInitializerASTNode*)subinit;
    } else {
      // Template instantiation can expose an unflattened array initializer
      // after substituting the dependent element type. Treat its entries as
      // ordinary sequential array elements.
      TypeRecord* aggregate_type =
          init->base.type != NULL ? init->base.type : node->type;
      assert(aggregate_type != NULL &&
             (TypeIsArray(aggregate_type) || TypeIsVector(aggregate_type)));
      memset(&sequential_init, 0, sizeof(sequential_init));
      sequential_init.base.op = AST_OP(designated_init);
      sequential_init.base.type = aggregate_type->next;
      sequential_init.init = subinit;
      designated_init = &sequential_init;
      int offset = (int)i * sequential_init.base.type->size;
      if (offset != 0) {
        destaddr = GeneratorEmit(
            gen, NewIR2(IR_OP(adda), dest,
                        GeneratorGetIntConstant(gen, NULL, offset)));
      }
      subinit = (ASTNode*)designated_init;
    }
    IRNode* started_union_member = NULL;
    if (designated_init->designators != NULL) {
      if (designated_init->designators->length > 0) {
        // We have designators.  Need to build up an address from the
        // designators.
        int offset = 0;
        TypeRecord* designated_type =
            init->base.type != NULL ? init->base.type : node->type;
        for (size_t i = 0; i < designated_init->designators->length; i++) {
          Designator* d = (Designator*)designated_init->designators->value.p[i];
          switch (d->designator_type) {
            case kDesignatorArray:
              // Array index.  Add index * size of lower dimensions to offset.
              offset += d->value.array_index * d->type->size;
              designated_type = d->type;
              break;
            case kDesignatorStruct:
              // A constant evaluation tracks which member of a union is
              // active.
              if (gen->for_constant_evaluation && designated_type != NULL &&
                  TypeIsStructOrUnion(designated_type) &&
                  designated_type->info.struct_info != NULL &&
                  designated_type->info.struct_info->is_union) {
                IRNode* base = dest;
                if (IRIsVariable(base)) {
                  base = IRSetType(
                      GeneratorEmit(gen, NewIR1(IR_OP(addressof), base)),
                      NewPointerTo(kQualPlain, init->base.type != NULL
                                                   ? init->base.type
                                                   : node->type));
                }
                started_union_member =
                    offset == 0
                        ? base
                        : GeneratorEmit(
                              gen, NewIR2(IR_OP(adda), base,
                                          GeneratorGetIntConstant(gen, NULL,
                                                                  offset)));
                GenerateConstexprLifetimeMarker(
                    gen, started_union_member,
                    CONSTEXPR_PCODE_UNION_MEMBER_ADDRESS_MARKER,
                    d->value.struct_member->index + 1, subinit->location);
              }
              offset += d->value.struct_member->byte_offset;
              designated_type = d->value.struct_member->symbol != NULL
                                    ? d->value.struct_member->symbol->type
                                    : NULL;
              break;
            case kDesignatorBase:
              offset += d->value.base != NULL
                            ? d->value.base->byte_offset
                            : d->base_byte_offset;
              designated_type =
                  d->value.base != NULL ? d->value.base->type : d->type;
              break;
          }
        }
        if (started_union_member != NULL) {
          GenerateConstexprLifetimeMarker(
              gen, started_union_member,
              CONSTEXPR_PCODE_LIFETIME_CONSTRUCTION_MARKER, 0,
              subinit->location);
        }

        // Add the offset to the destination to get the address.
        if (offset == 0) {
          destaddr = dest;
        } else {
          destaddr = GeneratorEmit(
            gen, NewIR2(IR_OP(adda), dest,
                        GeneratorGetIntConstant(gen, NULL, offset)));
        }
      }
    }
    IRNode* old_struct_address = gen->current_struct_address;
    // For a struct/union we set the gen->current_struct_address to the
    // address we want to store it in.
    if (TypeIsStructOrUnion(designated_init->base.type) ||
        TypeIsVector(designated_init->base.type) ||
        TypeIsMemberPointerAggregate(designated_init->base.type)) {
      IRNode* ref = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), destaddr)), NewPointerTo(kQualPlain, designated_init->base.type));
      IRSetType(ref, NewPointerTo(kQualPlain, designated_init->base.type));
      gen->current_struct_address = ref;
    }

    ASTNode* ctor_call = NULL;
    if (TypeIsStructOrUnion(designated_init->base.type) &&
        CXXDesignatedInitFunctionalCastConstructor(designated_init->init,
                                                   &ctor_call)) {
      GenerateExpression(gen, ctor_call);
      gen->current_struct_address = old_struct_address;
      continue;
    }
    
    ASTNode* designated_expr = designated_init->init;
    if (designated_expr->op == AST_OP(expr_init)) {
      designated_expr =
          ((ExpressionInitializerASTNode*)designated_expr)->expr;
    }
    IRNode* value = GenerateExpression(gen, designated_init->init);
    IRNode* write = NULL;
    if (TypeIsStructOrUnion(designated_init->base.type) ||
        TypeIsVector(designated_init->base.type) ||
        TypeIsMemberPointerAggregate(designated_init->base.type)) {
      // A call that returns the struct *by value* constructs its result
      // directly into the destination address (sret), so no copy is needed.
      // Any other initializer must be copied in -- including a call that
      // returns a *reference* (a prvalue vs. glvalue distinction): such a call
      // yields a pointer to an existing source object rather than constructing
      // into the destination.
      bool by_value_call =
          ExpressionConstructsAggregateInPlace(designated_expr);
      if (!by_value_call && !TypeIsEmptyClass(designated_init->base.type)) {
        // A reference-returning call already produces a pointer to the source
        // object; other struct expressions produce the object and need their
        // address taken first.
        if (designated_expr->op != AST_OP(call)) {
          value = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), value)), NewPointerTo(kQualPlain, designated_init->base.type));
        }
        CheckForVarUse(value, designated_init->init);
        write = GeneratorEmit(gen, NewIR3(IR_OP(memcpy), destaddr, value,
                                  GeneratorGetIntConstant(
                                      gen, NULL, subinit->type->size)));
        }
    } else if (TypeIsArray(designated_init->base.type)) {
      // Init of an array with a string literal.
      write = InitArrayWithString(gen, node, destaddr, value, designated_init->init,
                                  designated_init->base.type);
    } else {
      // If this is zero inside a real braced initializer we
      // can omit the store because the memory will already be zero:
      //    struct T s = {0};
      // but if it was from a scalar initailizer;
      //    int i = 0;
      // we have to store it.
      if (destination_was_zeroed && init->base.type != NULL &&
          (TypeIsArray(init->base.type) || TypeIsVector(init->base.type) ||
           TypeIsStructOrUnion(init->base.type) ||
           TypeIsMemberPointerAggregate(init->base.type)) &&
          IRIsZero(value)) {
        // If we have eliminated a memzero for a union we have to store the zero
        // and can't eliminate it.
        if ((init->base.type->type & kTypeUnion) == 0) {
          // No need to store zero.
          continue;
        }
       }
      StructMember* bitfield = DesignatedBitfieldMember(designated_init);
      if (bitfield != NULL) {
        // Bit-fields share their storage unit, so merge into the word.
        IRNode* word = IRSetType(
            GeneratorEmit(gen, NewIR1(GetLoadOpcodeForType(
                                          bitfield->symbol->type),
                                      destaddr)),
            bitfield->symbol->type);
        value = InsertBitfieldValue(gen, word, value, bitfield);
      }
      // A reference slot holds a pointer to the referent.  kASTNeedAddress on
      // an identifier yields the variable node itself, which storea would
      // materialize as a value (or skip for a class object).  Take the address
      // unless the initializer is already a pointer -- a dereference, a
      // reference-returning call, or an explicit address-of.
      bool reference_slot = TypeIsReference(designated_init->base.type);
      if (reference_slot && !TypeIsPointer(value->type) &&
          value->opcode != IR_OP(addressof)) {
        TypeRecord* referent = designated_init->base.type->next;
        value = IRSetType(
            GeneratorEmit(gen, NewIR1(IR_OP(addressof), value)),
            NewPointerTo(kQualPlain, referent != NULL ? referent
                                                      : designated_init->base.type));
      }
      if (reference_slot) {
        // The initializer expression has the referent's type; the slot itself
        // is a pointer.
        write = IRSetType(
            GeneratorEmit(gen, NewIR2(IR_OP(storea), destaddr, value)),
            node->type);
      } else if (TypeUsesLongDoubleRepresentation(designated_init->base.type)) {
        write = StoreLongDoubleToAddress(gen, destaddr, value,
                                         designated_init->base.type);
      } else if (TypeIsInt128(designated_init->base.type)) {
        write = GeneratorEmit(
            gen,
            NewIR3(IR_OP(memcpy), destaddr,
                   Int128ObjectAddress(gen, value, designated_init->base.type),
                   GeneratorGetIntConstant(gen, NULL,
                                           designated_init->base.type->size)));
      } else {
        IROpcode store = GetStoreOpcode(subinit);
        write = IRSetType(GeneratorEmit(gen, NewIR2(store, destaddr,
                                  RemoveUnnecesaryShortening(gen, value, store))), node->type);
      }
    }
    if (write != NULL) {
      CheckForVarDef(write, node);
    }
    gen->current_struct_address = old_struct_address;
  }
}

static bool InitializerCoversWholeObject(
    TypeRecord* type, DesignatedInitializerASTNode* init) {
  if (type == NULL || init == NULL || init->base.type == NULL ||
      type->size <= 0 || init->base.type->size != type->size) {
    return false;
  }

  int64_t offset = 0;
  if (init->designators != NULL) {
    for (size_t i = 0; i < init->designators->length; i++) {
      Designator* designator = init->designators->value.p[i];
      switch (designator->designator_type) {
        case kDesignatorStruct:
          if (designator->value.struct_member->bit_size != 0) {
            return false;
          }
          offset += designator->value.struct_member->byte_offset;
          break;
        case kDesignatorBase:
          // Derived-class members can occupy a non-POD base's tail padding.
          return false;
        case kDesignatorArray:
          return false;
      }
    }
  }
  return offset == 0;
}

// We can omit the memzero if the single initializer either initializes from
// another complete aggregate or writes one non-bitfield member that spans
// the entire object.  The latter handles one-word wrapper structs without
// weakening zero initialization for padding or omitted members.
static bool CanElideMemzero(BracedInitializerASTNode* node) {
  if (node->initializers->length != 1) {
    return false;
  }
  DesignatedInitializerASTNode* init = node->initializers->value.p[0];
  TypeRecord* type = node->base.type;
  if (TypeIsStructOrUnion(type)) {
    // Initializing a struct or union.  We can eliminate the memzero if
    // it is a union and the size of the member we are initializing is
    // the same as the initializer size.
    if ((type->type & kTypeUnion) != 0) {
      // Type is a union.  Can eliminate if the size of the type we are
      // using to initialize is the same as the size of tne union.
      if (type->size == init->init->type->size) {
        return true;
      }
    }
  }
  if (InitializerCoversWholeObject(type, init)) {
    return true;
  }
  // An aggregate value with no designator path is the whole object; one with a
  // path is a subobject, and the rest of the object still needs zeroing.
  bool whole_object =
      init->designators == NULL || init->designators->length == 0;
  return whole_object && (TypeIsStructOrUnion(init->init->type) ||
                          TypeIsMemberPointerAggregate(init->init->type) ||
                          TypeIsArray(init->init->type));
}

static ASTNode* UnwrapInitializerExpression(ASTNode* node) {
  while (node != NULL) {
    if (node->op == AST_OP(expr_init)) {
      node = ((ExpressionInitializerASTNode*)node)->expr;
    } else if (node->op == AST_OP(braced_init)) {
      BracedInitializerASTNode* braced = (BracedInitializerASTNode*)node;
      node = (braced->initializers != NULL && braced->initializers->length == 1)
                 ? braced->initializers->value.p[0]
                 : NULL;
    } else if (node->op == AST_OP(designated_init)) {
      node = ((DesignatedInitializerASTNode*)node)->init;
    } else {
      break;
    }
  }
  return node;
}

static IRNode* GenerateReferenceBinding(Generator* gen, BinaryASTNode* node,
                                        Symbol* symbol) {
  ASTNode* init_expr = UnwrapInitializerExpression(node->right);
  if (init_expr == NULL) {
    init_expr = node->right;
  }
  int old_flags = init_expr->flags;
  init_expr->flags |= kASTNeedAddress;
  IRNode* value = GenerateExpression(gen, init_expr);
  init_expr->flags = old_flags;
  if (value != NULL && !TypeIsPointer(value->type) &&
      value->opcode != IR_OP(addressof)) {
    TypeRecord* referent = symbol->type != NULL && TypeIsReference(symbol->type)
                               ? symbol->type->next
                               : symbol->type;
    if (IRIsVariable(value) && ((IRVariable*)value)->symbol != NULL) {
      ((IRVariable*)value)->symbol->flags.address_taken = true;
    }
    value = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), value)),
                      NewPointerTo(kQualPlain, referent));
  }
  IRNode* dest = GeneratorGetVariable(gen, symbol);
  IRNode* store = GeneratorEmit(gen, NewIR2(IR_OP(storea), dest, value));
  IRSetVarDef(store, symbol);
  return dest;
}

static IRNode* GenerateAssignment(Generator* gen, BinaryASTNode* node);

// Initialization.  Semantic analysis converts the initializer to a
// braced initializer containing only designated initalizers.
static IRNode* GenerateInitialization(Generator* gen, BinaryASTNode* node) {
  if (node->left != NULL && node->left->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node->left)->symbol;
    if (symbol != NULL && TypeIsReference(symbol->type)) {
      return GenerateReferenceBinding(gen, node, symbol);
    }
  }
  if (node->right->op != AST_OP(braced_init)) {
    // During speculative constant evaluation the callee's (e.g. freshly
    // instantiated constexpr template) body may not have been semantically
    // analyzed yet, so its initializers were never lowered to braced-init
    // form.  Bail out of the fold gracefully rather than aborting; the
    // function is later analyzed and code-generated through the normal path.
    // See Compiler::constexpr_codegen_recover.
    if (compiler->constexpr_codegen_recover) {
      longjmp(compiler->constexpr_codegen_abort, 1);
    }
    // A copy initialization that stayed an expression (`auto state = call()`)
    // is stored like an assignment.
    return GenerateAssignment(gen, node);
  }

  // Get destination address.
  IRNode* dest = GenerateExpression(gen, node->left);

  BracedInitializerASTNode* init = (BracedInitializerASTNode*)node->right;
  bool destination_was_zeroed = false;

  // Zero the memory if we are initializing a struct or an array.  The
  // standard says that all non-initialized members should be initialized
  // as if they are static.  This means that we zero out the memory.
  if (TypeIsStructOrUnion(node->base.type) || TypeIsArray(node->base.type) ||
      TypeIsVector(node->base.type) ||
      TypeIsMemberPointerAggregate(node->base.type)) {
    if (!CanElideMemzero(init)) {
      IRNode* memzero = GeneratorEmit(gen, NewIR1(IR_OP(memzero), dest));
      // The memzero spans the whole object being initialized.  Record its type
      // explicitly: the destination may be a pointer-typed slot (e.g. an sret
      // return location) with no backing symbol, so the size cannot always be
      // recovered from the destination operand during lowering.
      IRSetType(memzero, node->base.type);
      CheckForVarDef(memzero, &node->base);
      destination_was_zeroed = true;
    }
  }
  GenerateBracedInitializer(gen, (ASTNode*)node, init, dest,
                            destination_was_zeroed);
  return dest;
}

static bool CompoundLiteralResultIsAddress(CompoundLiteralASTNode* node) {
  return (node->base.flags & kASTNeedAddress) != 0 ||
         TypeIsArray(node->base.type) || TypeIsFunction(node->base.type) ||
         TypeIsVector(node->base.type) ||
         TypeIsStructOrUnion(node->base.type) ||
         TypeUsesLongDoubleRepresentation(node->base.type) ||
         TypeIsInt128(node->base.type) ||
         TypeIsMemberPointerAggregate(node->base.type);
}

static IRNode* GenerateCompoundLiteral(Generator* gen, CompoundLiteralASTNode* node) {
  if (node->sym != NULL && node->sym->op == AST_OP(identifier)) {
    Symbol* symbol = ((IdentifierASTNode*)node->sym)->symbol;
    if (symbol != NULL &&
        (StorageIs(symbol->storage, STO(static)) ||
         StorageIs(symbol->storage, STO(thread)))) {
      // The object was constant-initialized in static storage. Evaluating the
      // literal yields that object; it is not initialized again. A scalar
      // rvalue is the object's value; an aggregate, or a use that asked for
      // the address, yields the object itself.
      if (CompoundLiteralResultIsAddress(node)) {
        node->sym->flags |= kASTNeedAddress;
      } else {
        node->sym->flags &= ~kASTNeedAddress;
      }
      return GenerateExpression(gen, node->sym);
    }
  }
  assert(node->initializer->op == AST_OP(braced_init));

  // The temporary is stored through its address. A scalar identifier would
  // otherwise load the uninitialized object and use that value as the pointer.
  if (node->sym != NULL) {
    node->sym->flags |= kASTNeedAddress;
  }
  // Get destination address.
  IRNode* dest = gen->current_struct_address != NULL &&
                         (TypeIsStructOrUnion(node->base.type) ||
                          TypeIsMemberPointerAggregate(node->base.type))
                     ? gen->current_struct_address
                     : GenerateExpression(gen, node->sym);

  BracedInitializerASTNode* init = (BracedInitializerASTNode*)node->initializer;
  bool destination_was_zeroed = false;

  // Zero the memory if we are initializing a struct or an array.  The
  // standard says that all non-initialized members should be initialized
  // as if they are static.  This means that we zero out the memory.
  if (TypeIsStructOrUnion(node->base.type) || TypeIsArray(node->base.type) ||
      TypeIsVector(node->base.type) ||
      TypeIsMemberPointerAggregate(node->base.type)) {
    if (!CanElideMemzero(init)) {
      IRNode* memzero = GeneratorEmit(gen, NewIR1(IR_OP(memzero), dest));
      // See GenerateInitialization: record the zeroed object's type so the size
      // is available even when the destination is a symbol-less pointer slot.
      IRSetType(memzero, node->base.type);
      CheckForVarDef(memzero, &node->base);
      destination_was_zeroed = true;
    }
  }
  GenerateBracedInitializer(gen, (ASTNode*)node, init, dest,
                            destination_was_zeroed);
  if (CompoundLiteralResultIsAddress(node)) {
    return dest;
  }
  return EmitObjectLoad(gen, (ASTNode*)node, dest);
}

/* C++ assignment expressions are lvalues. The outer operation in a
 * left-assignment fold therefore needs the inner assignment's destination,
 * rather than its stored value, as its own left operand, and so does a
 * reference bound to the assignment (`return l = r;` from a `T&` function). */
static bool AssignmentResultIsOuterAssignmentLHS(ASTNode* node) {
  if (node == NULL || (node->flags & kASTNeedAddress) == 0) {
    return false;
  }
  if (CompilerIsCXX()) {
    return true;
  }
  if (node->parent == NULL || node->child_id != 0) {
    return false;
  }
  switch (node->parent->op) {
    case AST_OP(assign):
    case AST_OP(pluseq):
    case AST_OP(minuseq):
    case AST_OP(multeq):
    case AST_OP(diveq):
    case AST_OP(percenteq):
    case AST_OP(lshifteq):
    case AST_OP(rshifteq):
    case AST_OP(rshifteql):
    case AST_OP(rshifteqa):
    case AST_OP(andeq):
    case AST_OP(oreq):
    case AST_OP(exoreq):
      return true;
    default:
      return false;
  }
}

// Simple assignment.
static IRNode* GenerateAssignment(Generator* gen, BinaryASTNode* node) {
  bool result_address_needed =
      AssignmentResultIsOuterAssignmentLHS((ASTNode*)node);
  IRNode* dest = NULL;

  IRNode* value;
  IRNode* assignment;
  StructMember* bitfield = NULL;
  if (TypeIsStructOrUnion(node->left->type) ||
      TypeUsesLongDoubleRepresentation(node->left->type) ||
      TypeIsInt128(node->left->type) ||
      TypeIsVector(node->left->type) ||
      TypeIsMemberPointerAggregate(node->left->type)) {
    dest = GenerateExpression(gen, node->left);
    if (ExpressionConstructsAggregateInPlace(node->right)) {
      // Assignment from a by-value-returning call or class-type ternary:
      // the RHS constructs its result directly into the destination.
      IRNode* old_struct_address = gen->current_struct_address;
      IRNode* ref = GeneratorEmit(gen, NewIR1(IR_OP(addressof), dest));
      IRSetType(ref, NewPointerTo(kQualPlain, node->left->type));
      gen->current_struct_address = ref;
      value = GenerateExpression(gen, node->right);
      gen->current_struct_address = old_struct_address;
      return result_address_needed ? dest : value;
    } else if (TypeIsEmptyClass(node->left->type)) {
      value = GenerateExpression(gen, node->right);
      assignment = NULL;
    } else {
      // Struct or union assignment, use memcpy.  A call that returns a
      // reference already yields a pointer to the source object; any other
      // struct expression yields the object and needs its address taken.
      value = GenerateExpression(gen, node->right);
      if (node->right->op != AST_OP(call)) {
        if (TypeUsesLongDoubleRepresentation(node->left->type)) {
          value = LongDoubleObjectAddress(gen, value, node->left->type);
        } else if (TypeIsInt128(node->left->type)) {
          value = Int128ObjectAddress(gen, value, node->left->type);
        } else {
          value = GeneratorEmit(gen, NewIR1(IR_OP(addressof), value));
        }
      }
      // A long double reference is already a `loada` marked as a variable use.
      // Marking that same instruction again trips IRSetVarUse.
      if (value != NULL && (value->flags & kIRVarUse) == 0) {
        CheckForVarUse(value, node->right);
      }
      assignment = GeneratorEmit(
          gen,
          NewIR3(IR_OP(memcpy), dest, value,
                 GeneratorGetIntConstant(gen, NULL, node->base.type->size)));
    }
  } else {
    // Since C++17, the right operand of assignment is sequenced before the
    // left operand. Besides observable side effects, evaluating the address
    // first can leave it in caller-clobbered storage while the RHS runs.
    int right_flags = node->right->flags;
    bool right_returns_reference = ExpressionReturnsReference(node->right);
    if (right_returns_reference && !TypeIsReference(node->left->type)) {
      node->right->flags &= ~kASTNeedAddress;
    }
    bool regenerate_value_after_lhs =
        compiler->call_return_fixed_reg && ContainsCall(node->left) &&
        CanRegenerateExpressionAcrossCall(node->right);
    IRNode* value_tmp_addr = NULL;
    TypeRecord* value_tmp_type = NULL;
    if (!regenerate_value_after_lhs) {
      value = GenerateExpression(gen, node->right);
      if (compiler->call_return_fixed_reg && ContainsCall(node->left) &&
          !IRIsVariable(value)) {
        value_tmp_type = value->type;
        value_tmp_addr =
            GeneratorSpillValueToTemp(gen, value, value_tmp_type);
      }
    }
    node->right->flags = right_flags;
    dest = GenerateExpression(gen, node->left);
    if (regenerate_value_after_lhs) {
      value = GenerateExpression(gen, node->right);
    } else if (value_tmp_addr != NULL) {
      value =
          GeneratorReloadSpilledValue(gen, value_tmp_addr, value_tmp_type);
    }
    bitfield = BitfieldReferenceMember(node->left);
    if (bitfield != NULL) {
      // Assigning to a bitfield.  The dest will be the address of the word
      // containing the bitfield.  We need to mask out the bitfield (set the
      // bits to zero) then OR in the new value, masked appropriately.
      TypeRecord* word_ty = BitfieldWordType(bitfield);
      IROpcode load_op = BitfieldLoadOpcode(bitfield);
      IRNode* load =
          IRSetType(GeneratorEmit(gen, NewIR1(load_op, dest)), word_ty);

      CheckForVarUse(load, node->left);

      value = CalculateNewBitfieldValue(gen, load, value,
                                        (BinaryASTNode*)node->left);
    }

    // A constructor mem-initializer for a reference member writes the
    // referent's address into the member's pointer-sized storage.  Ordinary
    // reference assignments write through the reference and therefore still
    // use the referent's scalar store selected by EmitObjectStore.
    bool binds_reference_member =
        (node->base.flags & kASTCXXMemberInitializer) != 0 &&
        TypeIsReference(node->left->type);
    if (binds_reference_member) {
      assignment = GeneratorEmit(gen, NewIR2(IR_OP(storea), dest, value));
    } else if (bitfield != NULL) {
      assignment = GeneratorEmit(
          gen, NewIR2(BitfieldStoreOpcode(bitfield), dest, value));
    } else {
      assignment = EmitObjectStore(gen, node->left, dest, value);
    }
    // A store to a variable names the variable, not its address.
    if (!IRIsVariable(dest)) {
      GenerateConstexprLifetimeMarker(
          gen, dest, CONSTEXPR_PCODE_LIFETIME_CONSTRUCTION_MARKER, 0,
          node->base.location);
    }
  }

  if (assignment != NULL && !TypeIsAtomic(node->left->type)) {
    CheckForVarDef(assignment, node->left);
  }
  if (TypeIsStructOrUnion(node->left->type) ||
      TypeUsesLongDoubleRepresentation(node->left->type) ||
      TypeIsInt128(node->left->type) ||
      TypeIsVector(node->left->type) ||
      TypeIsMemberPointerAggregate(node->left->type)) {
    GenerateConstexprLifetimeMarker(
          gen, dest, CONSTEXPR_PCODE_LIFETIME_CONSTRUCTION_MARKER, 0,
          node->base.location);
  }

  if (bitfield != NULL && !result_address_needed) {
    // The value of the assignment is the value the bit-field now holds.
    return ExtractBitfieldValue(gen, value, bitfield);
  }
  if (TypeIsStructOrUnion(node->left->type) ||
      TypeUsesLongDoubleRepresentation(node->left->type) ||
      TypeIsInt128(node->left->type) || TypeIsVector(node->left->type) ||
      TypeIsMemberPointerAggregate(node->left->type)) {
    // A struct expression yields the object, not the source address used by
    // the memcpy.  Returning that address made `a = b = c` take the address
    // of the address and copy the wrong bytes.
    return dest;
  }
  return result_address_needed ? dest : value;
}

static struct {
  ASTOpcode assignment;
  ASTOpcode op;
} compound_assignment_ops[] = {
    {AST_OP(pluseq), AST_OP(plus)},       {AST_OP(minuseq), AST_OP(minus)},
    {AST_OP(multeq), AST_OP(mult)},       {AST_OP(diveq), AST_OP(div)},
    {AST_OP(percenteq), AST_OP(mod)}, {AST_OP(lshifteq), AST_OP(lshift)},
    {AST_OP(rshifteq), AST_OP(rshifta)},
    {AST_OP(rshifteqa), AST_OP(rshifta)},  {AST_OP(rshifteql), AST_OP(rshiftl)},
    {AST_OP(andeq), AST_OP(and)},
    {AST_OP(oreq), AST_OP(bitor)},        {AST_OP(exoreq), AST_OP(exor)},
    {AST_OP(bad), AST_OP(bad)},
};

static IRNode* GenerateAtomicCompoundAssignment(Generator* gen,
                                                 BinaryASTNode* node) {
  bool regenerate_value_after_lhs =
      compiler->call_return_fixed_reg && ContainsCall(node->left) &&
      CanRegenerateExpressionAcrossCall(node->right);
  IRNode* value = NULL;
  IRNode* value_tmp_addr = NULL;
  TypeRecord* value_tmp_type = NULL;
  if (!regenerate_value_after_lhs) {
    value = GenerateExpression(gen, node->right);
    if (compiler->call_return_fixed_reg && ContainsCall(node->left) &&
        !IRIsVariable(value)) {
      value_tmp_type = value->type;
      value_tmp_addr =
          GeneratorSpillValueToTemp(gen, value, value_tmp_type);
    }
  }
  IRNode* address = GenerateExpression(gen, node->left);
  if (regenerate_value_after_lhs) {
    value = GenerateExpression(gen, node->right);
  } else if (value_tmp_addr != NULL) {
    value =
        GeneratorReloadSpilledValue(gen, value_tmp_addr, value_tmp_type);
  }
  address = AtomicObjectAddress(gen, address, node->left->type);
  bool add = node->base.op == AST_OP(pluseq);
  IRNode* result = GeneratorEmit(
      gen, NewIR3(add ? IR_OP(atomic_add_fetch) : IR_OP(atomic_sub_fetch),
                  address, value, AtomicSeqCstOrder(gen)));
  IRSetType(result, AtomicValueType(node->left->type));
  return AssignmentResultIsOuterAssignmentLHS((ASTNode*)node) ? address
                                                               : result;
}

// `dest` is the left operand's address and `value` the generated right operand.
// A narrower left operand is computed in the right operand's __int128 type.
static IRNode* GenerateInt128CompoundAssignment(Generator* gen,
                                                BinaryASTNode* node,
                                                ASTOpcode alu_op, IRNode* dest,
                                                IRNode* value,
                                                bool result_address_needed) {
  TypeRecord* store_type = node->base.type;
  TypeRecord* right_type = node->right->type;
  if (TypeIsInt128(store_type)) {
    IRNode* address = Int128ObjectAddress(gen, dest, store_type);
    IRNode* result = GenerateInt128BinaryValues(
        gen, alu_op, store_type, store_type, right_type, address, value);
    IRNode* assignment = GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), address,
                    Int128ObjectAddress(gen, result, store_type),
                    GeneratorGetIntConstant(gen, NULL, store_type->size)));
    CheckForVarDef(assignment, node->left);
    return result_address_needed ? dest : result;
  }
  IRNode* load = IRSetType(
      GeneratorEmit(gen, NewIR1(GetLoadOpcode(node->left), dest)), store_type);
  CheckForVarUse(load, node->left);
  IRNode* result = GenerateInt128BinaryValues(gen, alu_op, right_type,
                                              store_type, right_type, load,
                                              value);
  IRNode* narrowed = NarrowInt128ToInteger(gen, result, right_type, store_type);
  IRNode* store =
      GeneratorEmit(gen, NewIR2(GetStoreOpcode(node->left), dest, narrowed));
  CheckForVarDef(store, node->left);
  return result_address_needed ? dest : narrowed;
}

// Compound assignment.
static IRNode* GenerateCompoundAssignment(Generator* gen,
                                           BinaryASTNode* node) {
  if (TypeIsAtomic(node->left->type) &&
      (node->base.op == AST_OP(pluseq) ||
       node->base.op == AST_OP(minuseq))) {
    return GenerateAtomicCompoundAssignment(gen, node);
  }
  bool result_address_needed =
      AssignmentResultIsOuterAssignmentLHS((ASTNode*)node);
  bool regenerate_value_after_lhs =
      compiler->call_return_fixed_reg && ContainsCall(node->left) &&
      CanRegenerateExpressionAcrossCall(node->right);
  IRNode* value = NULL;
  IRNode* value_tmp_addr = NULL;
  TypeRecord* value_tmp_type = NULL;
  IRNode* complex_value_tmp_addr = NULL;
  if (!regenerate_value_after_lhs) {
    value = GenerateExpression(gen, node->right);
    if (TypeIsComplex(node->left->type) && ContainsCall(node->left)) {
      IRNode* value_address =
          ComplexObjectAddress(gen, value, node->right->type);
      complex_value_tmp_addr = GeneratorSpillObjectToTemp(
          gen, value_address, node->right->type);
    } else if (compiler->call_return_fixed_reg && ContainsCall(node->left) &&
               !IRIsVariable(value)) {
      value_tmp_type = value->type;
      value_tmp_addr =
          GeneratorSpillValueToTemp(gen, value, value_tmp_type);
    }
  }

  // Get destination/source.
  IRNode* dest = GenerateExpression(gen, node->left);
  if (regenerate_value_after_lhs) {
    value = GenerateExpression(gen, node->right);
  } else if (value_tmp_addr != NULL) {
    value =
        GeneratorReloadSpilledValue(gen, value_tmp_addr, value_tmp_type);
  }

  // Translate the assignment into an ALU operation.
  ASTOpcode alu_op = AST_OP(bad);
  for (int i = 0; compound_assignment_ops[i].assignment != AST_OP(bad); i++) {
    if (compound_assignment_ops[i].assignment == node->base.op) {
      alu_op = compound_assignment_ops[i].op;
      break;
    }
  }
  assert(alu_op != AST_OP(bad));

  if (TypeIsComplex(node->left->type)) {
    BinaryASTNode operation = *node;
    operation.base.op = alu_op;
    operation.base.type = node->right->type;
    IRNode* left_address =
        ComplexObjectAddress(gen, dest, node->left->type);
    IRNode* right_address = complex_value_tmp_addr != NULL
                                ? complex_value_tmp_addr
                                : ComplexObjectAddress(
                                      gen, value, node->right->type);
    IRNode* result = GenerateComplexBinaryFromAddresses(
        gen, &operation, left_address, right_address);
    if (!TypeEqual(operation.base.type, node->left->type)) {
      TypeRecord* from_element =
          ComplexElementTypeRecord(operation.base.type);
      TypeRecord* to_element =
          ComplexElementTypeRecord(node->left->type);
      IRNode* source_address =
          ComplexObjectAddress(gen, result, operation.base.type);
      IRNode* real = ConvertComplexScalar(
          gen, LoadComplexComponent(gen, source_address, from_element, false),
          from_element, to_element);
      IRNode* imaginary = ConvertComplexScalar(
          gen, LoadComplexComponent(gen, source_address, from_element, true),
          from_element, to_element);
      result =
          StoreComplexResult(gen, node->left->type, real, imaginary);
    }
    IRNode* result_address =
        ComplexObjectAddress(gen, result, node->left->type);
    IRNode* assignment = GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), left_address, result_address,
                    GeneratorGetIntConstant(gen, NULL,
                                            node->left->type->size)));
    CheckForVarDef(assignment, node->left);
    return result_address_needed ? left_address : result;
  }

  // Special case for right shift.  If the type is unsigned we use a logical
  // shift, otherwise it's an arithmetic shift (sign extended).
  if (alu_op == AST_OP(rshifta)) {
    if (TypeIsUnsigned(node->base.type)) {
      alu_op = AST_OP(rshiftl);
    }
  }

  if (TypeIsInt128(node->base.type) ||
      (TypeIsInt128(node->right->type) && TypeIsIntegral(node->base.type) &&
       !IsBitfieldReference(node->left))) {
    return GenerateInt128CompoundAssignment(gen, node, alu_op, dest, value,
                                            result_address_needed);
  }

  // The result is stored back to the left operand using its own type, but the
  // arithmetic may need to be performed in a wider type (e.g. `float += double`
  // computes in double then narrows to float - see ConvertCompoundAssignmentOperand).
  TypeRecord* store_type = node->base.type;       // == node->left->type
  TypeRecord* op_type = node->right->type;          // common arithmetic type
  bool widen = !TypeEqual(store_type, op_type) &&
               TypeIsFloatingPoint(store_type) && TypeIsFloatingPoint(op_type);

  if (TypeUsesLongDoubleRepresentation(store_type) ||
      TypeUsesLongDoubleRepresentation(op_type)) {
    // A long double operand is copied out of its address into a temporary,
    // like GenerateIncDec; the temporary is not a load of the variable.  A
    // narrower operand (`double d; d += 1.0L`) is an ordinary load.
    IRNode* load;
    if (TypeUsesLongDoubleRepresentation(store_type)) {
      load = LoadLongDoubleFromAddress(gen, dest, store_type);
    } else {
      load = IRSetType(
          GeneratorEmit(gen, NewIR1(GetLoadOpcode(node->left), dest)),
          store_type);
      if (IsBitfieldReference(node->left)) {
        load = LoadBitfield(gen, load, (BinaryASTNode*)node->left);
      } else {
        CheckForVarUse(load, node->left);
      }
    }
    if (!TypeUsesLongDoubleRepresentation(store_type)) {
      load = ConvertValueToLongDouble(gen, load, store_type, op_type);
    } else if (!TypeEqual(store_type, op_type) &&
               !TypeUsesLongDoubleRepresentation(op_type)) {
      load = ConvertValueFromLongDouble(gen, load, store_type, op_type);
    }
    IRNode* right = value;
    if (TypeUsesLongDoubleRepresentation(op_type) &&
        !TypeUsesLongDoubleRepresentation(node->right->type)) {
      right = ConvertValueToLongDouble(gen, value, node->right->type, op_type);
    }
    const char* helper = NULL;
    switch (alu_op) {
      case AST_OP(plus):
        helper = "__davecc_ld_add";
        break;
      case AST_OP(minus):
        helper = "__davecc_ld_sub";
        break;
      case AST_OP(mult):
        helper = "__davecc_ld_mul";
        break;
      case AST_OP(div):
        helper = "__davecc_ld_div";
        break;
      default:
        helper = "__davecc_ld_add";
        break;
    }
    if (TypeUsesLongDoubleRepresentation(op_type)) {
      value = LongDoubleBinaryValues(gen, helper, load, right, op_type);
    } else {
      IROpcode ir_op = FindIROpcodeForType(op_type, alu_op);
      value = IRSetType(GeneratorEmit(gen, NewIR2(ir_op, load, right)), op_type);
    }
    if (TypeUsesLongDoubleRepresentation(op_type) &&
        !TypeUsesLongDoubleRepresentation(store_type)) {
      value = ConvertValueFromLongDouble(gen, value, op_type, store_type);
    } else if (!TypeUsesLongDoubleRepresentation(op_type) &&
               TypeUsesLongDoubleRepresentation(store_type)) {
      value = ConvertValueToLongDouble(gen, value, op_type, store_type);
    }
    IRNode* store;
    if (TypeUsesLongDoubleRepresentation(store_type)) {
      store = StoreLongDoubleToAddress(gen, dest, value, store_type);
    } else {
      IROpcode store_op = GetStoreOpcode(node->left);
      store = GeneratorEmit(gen, NewIR2(store_op, dest, value));
    }
    CheckForVarDef(store, node->left);
    return result_address_needed ? dest : value;
  }

  // Load the value (always at the left operand's storage type).  Bitfields
  // may use a narrowed chunk of the allocation unit.
  StructMember* bitfield = BitfieldReferenceMember(node->left);
  TypeRecord* word_ty =
      bitfield != NULL ? BitfieldWordType(bitfield) : store_type;
  IROpcode load_op = bitfield != NULL ? BitfieldLoadOpcode(bitfield)
                                     : GetLoadOpcode(node->left);
  IRNode* load = IRSetType(GeneratorEmit(gen, NewIR1(load_op, dest)), word_ty);
  IRNode* bitfield_word = load;

  // For a bitfield we need to load the bits from the word loaded.
  // LoadBitfield records the variable use; a plain load records it here.
  if (bitfield != NULL) {
    load = LoadBitfield(gen, load, (BinaryASTNode*)node->left);
  } else {
    CheckForVarUse(load, node->left);
  }

  if (widen) {
    // Promote the loaded float to the wider operation type before operating.
    load = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(f2d), load)), op_type);
  }

  // Get the ALU operation to perform (in the operation type).
  IROpcode ir_op = FindIROpcodeForType(op_type, alu_op);

  // Operate on the value.
  value = IRSetType(GeneratorEmit(gen, NewIR2(ir_op, load, value)), op_type);

  if (widen) {
    // Narrow the result back to the stored (float) type.
    value = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(d2f), value)), store_type);
  }

  // Bitfield? Mask in the value.
  if (bitfield != NULL) {
    value = CalculateNewBitfieldValue(gen, bitfield_word, value,
                                      (BinaryASTNode*)node->left);
  } else if (TypeIsBitInt(store_type)) {
    value = NormalizeBitIntValue(gen, value, store_type);
  }

  // Store back to the destination.
  IROpcode store_op = bitfield != NULL ? BitfieldStoreOpcode(bitfield)
                                      : GetStoreOpcode(node->left);

  IRNode* result = GeneratorEmit(gen, NewIR2(store_op, dest,
                                             RemoveUnnecesaryShortening(gen, value, store_op)));
  CheckForVarDef(result, node->left);

  if (result_address_needed) {
    return dest;
  }
  // A store lowers to its destination address on several targets. The value
  // of a compound-assignment expression is the value written, not that
  // address.
  if (bitfield != NULL) {
    value = ExtractBitfieldValue(gen, value, bitfield);
  }
  return IRSetType(value,
                   node->base.type != NULL ? node->base.type : store_type);
}

static IRNode* GenerateIndexExpression(Generator* gen, BinaryASTNode* node) {
  IRNode* addr = GenerateExpression(gen, node->left);
  IRNode* index = GenerateExpression(gen, node->right);
  IRNode* scaled_index;
  TypeRecord* element_type =
      node->left->type != NULL ? node->left->type->next : NULL;
  if (element_type == NULL) {
    element_type = node->base.type;
  }
  if (TypeIsVLA(element_type)) {
    index = WidenPointerIndex(gen, index);
    IRNode* size =
        WidenPointerIndex(gen, element_type->info.array.size.vla.codegen_info);
    scaled_index = GeneratorEmit(gen, NewIR2(IR_OP(muli), index, size));
  } else {
    int64_t size = element_type != NULL ? element_type->size : 1;
    if (size == 1) {
      scaled_index = index;
    } else {
      index = WidenPointerIndex(gen, index);
      if (IRIsConst(index)) {
        // Index is constant, do scale in compiler.
        IRConstant* c = (IRConstant*)index;
        scaled_index = GeneratorGetIntConstant(gen, index->type,
                                               c->value.ivalue * size);
      } else {
        scaled_index = GeneratorEmit(
            gen, NewIR2(IR_OP(muli), index,
                        GeneratorGetIntConstant(gen, index->type, size)));
      }
    }
  }
  IRSetType(scaled_index, index->type);
  addr = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(adda), addr, scaled_index)),
                   NewPointerTo(kQualPlain, node->base.type));
  if ((node->base.flags & kASTNeedAddress) != 0) {
    return addr;
  }
  // If the indexed element is itself an aggregate (e.g. the inner subscript of
  // a multi-dimensional array, where arr[i] has array type), it decays to its
  // address rather than being loaded.
  if (TypeIsArray(node->base.type) || TypeIsStructOrUnion(node->base.type) ||
      TypeIsVector(node->base.type) ||
      TypeIsMemberPointerAggregate(node->base.type) ||
      TypeUsesLongDoubleRepresentation(node->base.type) ||
      TypeIsInt128(node->base.type) ||
      TypeIsFunction(node->base.type)) {
    return IRSetType(addr, node->base.type);
  }
  IRNode* result = EmitObjectLoad(gen, (ASTNode*)node, addr);
  if (!TypeIsAtomic(node->base.type)) {
    CheckForVarUse(result, node->left);
  }
  return result;
}

static bool GenerateIsNullMemberPointerOperand(ASTNode* node, TypeRecord* pm_type) {
  if (node == NULL || pm_type == NULL) {
    return false;
  }
  if (TypeIsNullPointer(node->type)) {
    return true;
  }
  if (ASTNodeIsIntConstant(node)) {
    return ((ConstantASTNode*)node)->value.ivalue == 0;
  }
  return false;
}

static IRNode* GenerateMemberPointerComparison(Generator* gen,
                                               BinaryASTNode* node) {
  IRNode* left = GenerateExpression(gen, node->left);
  IRNode* right = GenerateExpression(gen, node->right);
  if (GenerateIsNullMemberPointerOperand(node->right, node->left->type) ||
      GenerateIsNullMemberPointerOperand(node->left, node->right->type)) {
    MemberPointerValue null_value;
    MemberPointerEncodeNull(node->left->type, &null_value);
    bool aggregate = TypeIsMemberPointerAggregate(node->left->type);
    IRNode* ptr_value = left;
    TypeRecord* word_type = NULL;
    if (aggregate) {
      word_type = NewPointerTypeRecord(kQualPlain);
      ptr_value = IRSetType(
          GeneratorEmit(gen, NewIR1(IR_OP(loada), left)), word_type);
    }
    IRNode* null_ptr =
        GeneratorGetIntConstant(gen, word_type, null_value.ptr);
    IROpcode ptr_opcode =
        aggregate
            ? (node->base.op == AST_OP(equal) ? IR_OP(cmpeqa) : IR_OP(cmpnea))
            : (node->base.op == AST_OP(equal) ? IR_OP(cmpeqi) : IR_OP(cmpnei));
    IRNode* ptr_cmp =
        GeneratorEmit(gen, NewIR2(ptr_opcode, ptr_value, null_ptr));
    if (!aggregate) {
      return IRSetType(ptr_cmp, node->base.type);
    }
    TypeRecord* aggregate_pointer_type =
        NewPointerTo(kQualPlain, node->left->type);
    IRNode* left_address = IRSetType(
        GeneratorEmit(gen, NewIR1(IR_OP(addressof), left)),
        aggregate_pointer_type);
    IRNode* left_adj_addr = IRSetType(
        GeneratorEmit(
            gen, NewIR2(IR_OP(adda), left_address,
                        GeneratorGetIntConstant(gen, NULL,
                                                compiler->pointer_size))),
        aggregate_pointer_type);
    IROpcode load_adj = compiler->pointer_size >= 8 ? IR_OP(load64)
                        : compiler->pointer_size == 4 ? IR_OP(load32)
                                                      : IR_OP(load16);
    TypeRecord* adjustment_type = NewSizeTypeRecord();
    IRNode* left_adj = IRSetType(
        GeneratorEmit(gen, NewIR1(load_adj, left_adj_addr)), adjustment_type);
    IRNode* null_adj =
        GeneratorGetIntConstant(gen, adjustment_type, null_value.adj);
    IRNode* adj_cmp = GeneratorEmit(
        gen, NewIR2(ptr_opcode, left_adj, null_adj));
    IROpcode combine = node->base.op == AST_OP(equal) ? IR_OP(andi) : IR_OP(ori);
    return IRSetType(GeneratorEmit(gen, NewIR2(combine, ptr_cmp, adj_cmp)),
                     node->base.type);
  }
  if (!TypeIsMemberPointerAggregate(node->left->type)) {
    IROpcode opcode = node->base.op == AST_OP(equal) ? IR_OP(cmpeqa)
                                                     : IR_OP(cmpnea);
    return IRSetType(GeneratorEmit(gen, NewIR2(opcode, left, right)),
                     node->base.type);
  }
  TypeRecord* pointer_word_type = NewPointerTypeRecord(kQualPlain);
  IRNode* left_ptr = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(loada), left)), pointer_word_type);
  IRNode* right_ptr = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(loada), right)), pointer_word_type);
  IRNode* ptr_cmp = GeneratorEmit(gen, NewIR2(
      node->base.op == AST_OP(equal) ? IR_OP(cmpeqa) : IR_OP(cmpnea), left_ptr,
      right_ptr));
  TypeRecord* aggregate_pointer_type =
      NewPointerTo(kQualPlain, node->left->type);
  IRNode* left_address = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), left)),
      aggregate_pointer_type);
  IRNode* right_address = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), right)),
      aggregate_pointer_type);
  IRNode* left_adj_addr = IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(adda), left_address,
                      GeneratorGetIntConstant(gen, NULL,
                                              compiler->pointer_size))),
      aggregate_pointer_type);
  IRNode* right_adj_addr = IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(adda), right_address,
                      GeneratorGetIntConstant(gen, NULL,
                                              compiler->pointer_size))),
      aggregate_pointer_type);
  IROpcode load_adj = compiler->pointer_size >= 8 ? IR_OP(load64)
                      : compiler->pointer_size == 4 ? IR_OP(load32)
                                                    : IR_OP(load16);
  TypeRecord* adjustment_type = NewSizeTypeRecord();
  IRNode* left_adj = IRSetType(
      GeneratorEmit(gen, NewIR1(load_adj, left_adj_addr)), adjustment_type);
  IRNode* right_adj = IRSetType(
      GeneratorEmit(gen, NewIR1(load_adj, right_adj_addr)), adjustment_type);
  IRNode* adj_cmp = GeneratorEmit(gen, NewIR2(
      node->base.op == AST_OP(equal) ? IR_OP(cmpeqi) : IR_OP(cmpnei), left_adj,
      right_adj));
  IROpcode combine = node->base.op == AST_OP(equal) ? IR_OP(andi) : IR_OP(ori);
  return IRSetType(GeneratorEmit(gen, NewIR2(combine, ptr_cmp, adj_cmp)),
                   node->base.type);
}

static void PushArg(Generator* gen, IRNode* call,
                    IRNode* expr, size_t argnum, Vector* callargs) {
  // Generate an IR_OP(pusharg) containing the expression to push and the
  // argument number.  Some backends will use this to either push the
  // expression onto the stack or put it in a register.
  // Pass NULL so the (plain int) type is only created on a constant-pool miss;
  // creating it here would leak it whenever the constant is already pooled.
  IRNode* arg_num = GeneratorGetIntConstant(gen, NULL, argnum);
  IRNode* push = NewIR2(IR_OP(pusharg), expr, arg_num);
  IRSetType(push, expr->type);
  // Do not emit the push yet. A later argument may itself contain a call, and
  // that nested call must finish before any outer-call arguments are placed on
  // the stack. The caller emits this vector after every argument expression
  // has been evaluated.
  VectorAppend(callargs, push);
}

static size_t PushArgNumber(IRNode* push) {
  assert(push != NULL && push->opcode == IR_OP(pusharg) &&
         push->inputs.length >= 2 && IRIsConst(push->inputs.value.p[1]));
  return (size_t)((IRConstant*)push->inputs.value.p[1])->value.ivalue;
}

static IRNode* FreshCallAddress(Generator* gen, IRNode* address) {
  if (address == NULL) {
    return address;
  }
  if (address->opcode != IR_OP(addressof) || address->inputs.length == 0) {
    return address;
  }
  IRNode* fresh =
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), address->inputs.value.p[0]));
  return IRSetType(fresh, address->type);
}

static bool CanSinkAddressToPush(IRNode* value, IRNode* push) {
  return value != NULL && value->opcode == IR_OP(addressof) &&
         value->inputs.length == 1 &&
         IRIsVariable(value->inputs.value.p[0]) && IRInList(value) &&
         value->outputs.length == 1 && value->outputs.value.p[0] == push;
}

static IRNode* GenerateMemberPointerCall(Generator* gen, VectorASTNode* node) {
  BinaryASTNode* access = (BinaryASTNode*)node->left;
  bool receiver_is_pointer = access->base.op == AST_OP(arrowstar);

  IRNode* receiver = GenerateExpression(gen, access->left);
  if (receiver_is_pointer) {
    receiver = GeneratorEmit(gen, NewIR1(IR_OP(loada), receiver));
  }

  IRNode* pm = GenerateExpression(gen, access->right);
  if (TypeIsMemberPointerAggregate(access->right->type)) {
    if (!IRIsVariable(pm)) {
      pm = GeneratorEmit(gen, NewIR1(IR_OP(mova), pm));
    }
  }

  IRNode* pm_addr = GeneratorEmit(gen, NewIR1(IR_OP(addressof), pm));
  IRNode* fn_ptr = GeneratorEmit(gen, NewIR1(IR_OP(loada), pm_addr));

  IRNode* this_ptr = receiver;
  if (MemberPointerUsesPairLayout(access->right->type)) {
    IRNode* adj_addr = GeneratorEmit(
        gen, NewIR2(IR_OP(adda), pm_addr,
                    GeneratorGetIntConstant(gen, NULL, compiler->pointer_size)));
    IROpcode load_adj = compiler->pointer_size >= 8 ? IR_OP(load64)
                        : compiler->pointer_size == 4 ? IR_OP(load32)
                                                      : IR_OP(load16);
    IRNode* adj = GeneratorEmit(gen, NewIR1(load_adj, adj_addr));
    if (MemberPointerTargetABI() == kMemberPointerABIArmEabi) {
      adj = GeneratorEmit(
          gen, NewIR2(IR_OP(lsri), adj,
                      GeneratorGetIntConstant(gen, NULL, 1)));
    }
    this_ptr = GeneratorEmit(gen, NewIR2(IR_OP(adda), receiver, adj));
  }

  IRNode* func = fn_ptr;

  IRNode* call = NewIR1(IR_OP(calla), func);
  Vector args_right_to_left = {0};
  for (ssize_t i = node->children->length - 1; i >= 0; i--) {
    IRNode* arg_value = GenerateExpression(gen, node->children->value.p[i]);
    PushArg(gen, call, arg_value, (size_t)i, &args_right_to_left);
  }
  PushArg(gen, call, this_ptr, node->children->length, &args_right_to_left);
  for (size_t i = 0; i < args_right_to_left.length; i++) {
    IRNode* push = args_right_to_left.value.p[i];
    IRNode* value = push->inputs.value.p[0];
    GeneratorEmit(gen, push);
    if (CanSinkAddressToPush(value, push)) {
      GeneratorMoveInstructionBefore(gen, value, push);
    }
  }
  IRNode* result = GeneratorEmit(gen, call);
  return IRSetType(result, node->base.type);
}

static bool ExpressionReturnsReference(ASTNode* node) {
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(call)) {
    VectorASTNode* call = (VectorASTNode*)node;
    TypeRecord* callee_type = call->left != NULL ? call->left->type : NULL;
    if (call->left != NULL && call->left->op == AST_OP(identifier)) {
      callee_type = ((IdentifierASTNode*)call->left)->symbol->type;
    }
    if (TypeIsPointer(callee_type)) {
      callee_type = callee_type->next;
    }
    return TypeIsFunction(callee_type) &&
           TypeIsReference(callee_type->next);
  }
  if (node->op == AST_OP(inline_call)) {
    InlineCallASTNode* call = (InlineCallASTNode*)node;
    return call->ret_value != NULL &&
           TypeIsPointer(call->ret_value->type) &&
           node->value_category != kValueCategoryPrvalue;
  }
  if (node->op == AST_OP(cast)) {
    return TypeIsReference(((CastASTNode*)node)->cast_type);
  }
  return false;
}

static bool FindSideEffect(ASTNode* node, void* data, int child_id,
                           VisitorMode mode) {
  bool* found = data;
  switch (node->op) {
    case AST_OP(call):
    case AST_OP(inline_call):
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
    case AST_OP(postinc):
    case AST_OP(postdec):
    case AST_OP(preinc):
    case AST_OP(predec):
    case AST_OP(stmt_expr):
    case AST_OP(compound_literal):
    case AST_OP(builtin_va_arg):
      *found = true;
      break;
    default:
      break;
  }
  return !*(bool*)data;
}

static bool ContainsSideEffect(ASTNode* node) {
  bool found = false;
  ASTNodeVisit(node, FindSideEffect, 0, &found);
  return found;
}

// A virtual call `make()->f()` is lowered with the callee
// `make()->__vptr[index]`, which repeats the `this` argument.  Returns that
// repeated receiver inside the callee.
static ASTNode* VirtualCalleeReceiverCopy(VectorASTNode* node) {
  if (node->left == NULL || node->left->op != AST_OP(subscript) ||
      node->children == NULL || node->children->length == 0) {
    return NULL;
  }
  BinaryASTNode* slot = (BinaryASTNode*)node->left;
  if (slot->left == NULL || slot->left->op != AST_OP(arrow) ||
      slot->right == NULL || slot->right->op != AST_OP(number)) {
    return NULL;
  }
  BinaryASTNode* vptr = (BinaryASTNode*)slot->left;
  if (vptr->right == NULL || vptr->right->op != AST_OP(structmember)) {
    return NULL;
  }
  StructMember* member = ((StructMemberASTNode*)vptr->right)->member;
  if (member == NULL || member->symbol == NULL ||
      !StringStartsWith(&member->symbol->name, "__vptr")) {
    return NULL;
  }
  ASTNode* receiver = node->children->value.p[0];
  ASTNode* copy = vptr->left;
  while (copy != NULL && copy->op != receiver->op &&
         copy->op == AST_OP(cast)) {
    copy = ((CastASTNode*)copy)->expr;
  }
  return copy != NULL && receiver != NULL && copy->op == receiver->op &&
                 TypeIsPointer(receiver->type)
             ? copy
             : NULL;
}

static IRNode* GenerateFunctionCall(Generator* gen, VectorASTNode* node) {
  if ((node->base.flags & kASTDependentFunctorCall) != 0) {
    SemanticError(&node->base,
                  "Internal error: unresolved dependent call reached code "
                  "generation");
  }
  int memory_function = gen->for_constant_evaluation
                            ? ConstexprMemoryFunctionCall(&node->base)
                            : -1;
  if (memory_function >= 0) {
    GenerateConstexprLifetimeMarker(
        gen, ConstexprMarkerNullAddress(gen),
        CONSTEXPR_PCODE_MEMORY_FUNCTION_MARKER, (uint64_t)memory_function,
        node->base.location);
  }
  if (node->left != NULL &&
      (node->left->op == AST_OP(dotstar) || node->left->op == AST_OP(arrowstar))) {
    return GenerateMemberPointerCall(gen, node);
  }
  ASTNode* elided_source = ASTCXXElidedCopyConstructorSource(&node->base);
  if (elided_source != NULL) {
    IRNode* old_struct_address = gen->current_struct_address;
    IRNode* destination = old_struct_address;
    if (destination == NULL) {
      destination = GenerateExpression(gen, node->children->value.p[0]);
    }
    gen->current_struct_address = destination;
    ASTNode* constructor = NULL;
    IRNode* result = GenerateExpression(
        gen, CXXDesignatedInitFunctionalCastConstructor(elided_source,
                                                        &constructor)
                 ? constructor
                 : elided_source);
    gen->current_struct_address = old_struct_address;
    return result;
  }
  // The object expression of a virtual call is evaluated once, before the
  // callee is read from its vtable and before the other arguments.
  IRNode* receiver_spill = NULL;
  ASTNode* receiver_copy = VirtualCalleeReceiverCopy(node);
  if (receiver_copy != NULL &&
      ContainsSideEffect(node->children->value.p[0])) {
    ASTNode* receiver = node->children->value.p[0];
    IRNode* receiver_value = GenerateExpression(gen, receiver);
    receiver_spill =
        GeneratorSpillValueToTemp(gen, receiver_value, receiver->type);
  }
  ASTNode* saved_receiver_copy = gen->virtual_receiver_copy;
  IRNode* saved_receiver_spill = gen->virtual_receiver_spill;
  if (receiver_spill != NULL) {
    gen->virtual_receiver_copy = receiver_copy;
    gen->virtual_receiver_spill = receiver_spill;
  }
  // Address to call.
  IRNode* func = GenerateExpression(gen, node->left);
  gen->virtual_receiver_copy = saved_receiver_copy;
  gen->virtual_receiver_spill = saved_receiver_spill;

  // Call instruction (not yet emitted).
  IRNode* call = NewIR1(IR_OP(calla), func);
  
  // Arguments are evaluated right-to-left.  When more than one argument
  // contains a call, an earlier-evaluated call's result (held in the fixed
  // return register) would be clobbered by a later argument's call before it
  // reaches its own argument register.  Stash each call-bearing scalar
  // argument's result into a temporary so it survives, mirroring
  // GenerateBinaryExpression.
  Vector args_right_to_left = {0};
  TypeRecord* callee_type = node->left->type;
  if (callee_type == NULL && node->left->op == AST_OP(identifier)) {
    callee_type = ((IdentifierASTNode*)node->left)->symbol->type;
  }
  if (TypeIsPointer(callee_type)) {
    callee_type = callee_type->next;
  }
  bool returns_reference = TypeIsFunction(callee_type) &&
                           TypeIsReference(callee_type->next);
  bool returns_struct = TypeReturnedThroughHiddenPointer(node->base.type) &&
                        !returns_reference;
  bool cxx_constructor_call = TypeIsFunction(callee_type) &&
                              callee_type->info.function.is_constructor;
  bool cxx_destructor_call = TypeIsFunction(callee_type) &&
                             callee_type->info.function.is_destructor;
  IRNode* destructor_object_address = NULL;
  
  // Evaluate right-to-left. If an argument to the left contains a call, the
  // current scalar must be preserved before that later evaluation clobbers
  // the target's fixed return/value registers.
  for (ssize_t i = node->children->length - 1; i >= 0; i--) {
    ASTNode* ordered_arg = node->children->value.p[i];
    bool argument_contains_call = ContainsCall(ordered_arg);
    bool must_survive_later_call = false;
    for (ssize_t j = 0; j < i; j++) {
      if (ContainsCall((ASTNode*)node->children->value.p[j])) {
        must_survive_later_call = true;
        break;
      }
    }
    size_t argnum = returns_struct ? i + 1 : i;
    ASTNode* arg = (ASTNode*)node->children->value.p[i];
    bool reference_returning_call = ExpressionReturnsReference(arg);
    IRNode* arg_value = NULL;
    if (cxx_constructor_call && i == 0 &&
        gen->current_struct_address != NULL) {
      arg_value = FreshCallAddress(gen, gen->current_struct_address);
    } else {
      IRNode* old_struct_address = gen->current_struct_address;
      gen->current_struct_address = NULL;
      bool reference_formal = false;
      if (callee_type != NULL && TypeIsFunction(callee_type) &&
          (size_t)i < callee_type->info.function.prototype.length) {
        Symbol* formal = callee_type->info.function.prototype.value.p[i];
        reference_formal = TypeIsReference(formal->type) ||
                           TypePassedByObjectAddress(formal->type);
      }
      uint64_t old_arg_flags = arg->flags;
      if (reference_formal &&
          (arg->value_category == kValueCategoryLvalue ||
           reference_returning_call) &&
          !TypeIsStructOrUnion(arg->type) && !TypeIsVector(arg->type)) {
        arg->flags |= kASTNeedAddress;
      } else if (reference_formal) {
        // A reference bound to a conversion/prvalue needs a fresh temporary
        // containing the value.  Do not let an address request inherited from
        // an inner lvalue turn the converted value itself into pointer bits.
        arg->flags &= ~kASTNeedAddress;
      }
      arg_value = i == 0 && receiver_spill != NULL
                      ? GeneratorReloadSpilledValue(gen, receiver_spill,
                                                    arg->type)
                      : GenerateExpression(gen, arg);
      arg->flags = old_arg_flags;
      gen->current_struct_address = old_struct_address;
    }
    if (cxx_constructor_call && i == 0 &&
        arg_value == gen->current_struct_address &&
        TypeIsStructOrUnion(arg_value->type)) {
      IRSetType(arg_value, NewPointerTo(kQualPlain, arg_value->type));
    }
    if (cxx_constructor_call && i == 0 &&
        (node->base.flags & kASTValueInitConstructorCall) != 0) {
      // The object may be the elided destination rather than the receiver
      // `arg` names, so the zero-fill is not recorded as a definition of it.
      IRNode* zero = GeneratorEmit(
          gen, NewIR1(IR_OP(memzero), FreshCallAddress(gen, arg_value)));
      IRSetType(zero, TypeIsPointer(arg->type) ? arg->type->next : arg->type);
    }
    bool reference_formal = false;
    bool function_reference_formal = false;
    TypeRecord* formal_type = NULL;
    if (callee_type != NULL && TypeIsFunction(callee_type) &&
        (size_t)i < callee_type->info.function.prototype.length) {
      Symbol* formal = callee_type->info.function.prototype.value.p[i];
      formal_type = formal->type;
      reference_formal = TypeIsReference(formal->type) ||
                         TypePassedByObjectAddress(formal->type);
      function_reference_formal =
          reference_formal && formal->type->next != NULL &&
          TypeIsFunction(formal->type->next) &&
          !TypeIsPointer(formal->type->next);
    }

    // Scalar arguments (integer, pointer and floating-point) need stashing
    // here: a call returns its result in a fixed return register, so an
    // earlier-evaluated call's result would be clobbered by a later argument's
    // call before it reaches its own argument register.  Struct/array
    // arguments are passed by address (and struct returns land in memory), so
    // leave those untouched.
    bool aggregate_actual =
        TypeIsStructOrUnion(arg->type) || TypeIsArray(arg->type) ||
        TypeIsVector(arg->type) ||
        TypeUsesLongDoubleRepresentation(arg->type) ||
        TypeIsInt128(arg->type) ||
        TypeIsMemberPointerAggregate(arg->type);
    bool stashable_reference_actual =
        reference_formal && !TypeIsStructOrUnion(arg_value->type) &&
        !TypeIsArray(arg_value->type);
    bool call_result_reference_actual =
        reference_returning_call && arg_value->opcode == IR_OP(calla);
    bool aggregate_reference_actual =
        !compiler->call_return_fixed_reg && CompilerIsCXX() &&
        reference_formal && aggregate_actual;
    bool stash_value_across_call = false;
    // Reference binding can turn a scalar lvalue into an address expression.
    // Defer C++ spills until after that conversion, but keep call-result
    // stashing immediate for aggregate/reference cases whose representation
    // must not change.
    bool preserve_noncall_argument =
        (!compiler->call_return_fixed_reg &&
         (!aggregate_actual || stashable_reference_actual)) ||
        (compiler->call_return_fixed_reg && CompilerIsCXX() &&
         reference_formal && !aggregate_actual);
    if (preserve_noncall_argument &&
        must_survive_later_call &&
        !argument_contains_call &&
        !TypeIsFunction(arg_value->type)) {
      if (CompilerIsCXX()) {
        stash_value_across_call = true;
      } else {
        arg_value = StashValueAcrossCall(
            gen, arg_value, /*rebuild_address_at_reload=*/false);
      }
    } else if (must_survive_later_call && argument_contains_call &&
               (!aggregate_actual || stashable_reference_actual ||
                call_result_reference_actual || aggregate_reference_actual)) {
      if (CompilerIsCXX() && formal_type != NULL &&
          formal_type->declarator == kDeclReference &&
          !reference_returning_call && !aggregate_actual &&
          compiler->call_return_fixed_reg) {
        // The reference-binding path below immediately materializes this
        // scalar prvalue in addressable temporary storage.  Stashing the fixed
        // return register here as well creates a deferred spill that is then
        // treated as the temporary's address, producing a null/dangling
        // reference when another argument call is evaluated.
      } else if (CompilerIsCXX() &&
          ((!reference_formal && !aggregate_actual) ||
           (!compiler->call_return_fixed_reg &&
            (stashable_reference_actual || aggregate_reference_actual)))) {
        stash_value_across_call = true;
      } else {
        arg_value = StashCallResult(gen, arg_value,
                                    /*route_conversion_to_dest=*/true);
      }
    }

    // An array lvalue bound to a reference to a pointer (`const char* const& p`
    // from the string literal "-") first decays to a pointer prvalue.  The
    // reference must bind to a temporary holding that pointer.  Binding the
    // array itself makes the callee read the literal's bytes as the pointer.
    bool array_decay_reference =
        reference_formal && !reference_returning_call &&
        TypeIsArray(arg->type) && formal_type != NULL &&
        TypeIsReference(formal_type) && formal_type->next != NULL &&
        TypeIsPointer(formal_type->next);
    if (array_decay_reference) {
      arg_value = GeneratorSpillValueToTemp(gen, arg_value, formal_type->next);
      IRSetType(arg_value, NewPointerTo(kQualPlain, formal_type->next));
    }

    if (reference_formal &&
        !reference_returning_call &&
        (!TypeIsPointerOrArray(arg_value->type) ||
         arg->value_category != kValueCategoryLvalue) &&
        (!TypeIsFunction(arg_value->type) || !function_reference_formal) &&
        !TypeIsStructOrUnion(arg->type) &&
        !TypeIsArray(arg->type) &&
        !TypeIsVector(arg->type) &&
        !TypeIsStructOrUnion(arg_value->type) &&
        !TypeIsArray(arg_value->type) &&
        !TypeIsVector(arg_value->type) &&
        !TypeIsMemberPointerAggregate(arg_value->type)) {
      // An implicit conversion in a return statement can synthesize an
      // argument node without retaining its source type.  The reference
      // formal still supplies the exact object type to materialize.
      TypeRecord* reference_object_type = arg->type;
      if (reference_object_type == NULL && TypeIsReference(formal_type)) {
        reference_object_type = formal_type->next;
      }
      if (reference_object_type == NULL) {
        reference_object_type = arg_value->type;
      }
      IRNode* ref_source = arg_value;
      bool materialize_prvalue =
          arg->value_category == kValueCategoryPrvalue &&
          !function_reference_formal;
      if (!IRIsVariable(ref_source) || materialize_prvalue) {
        arg_value =
            GeneratorSpillValueToTemp(gen, arg_value, reference_object_type);
      } else {
        IRVariable* variable = (IRVariable*)ref_source;
        if (variable->symbol != NULL) {
          variable->symbol->flags.address_taken = true;
        }
        arg_value = GeneratorEmit(gen, NewIR1(IR_OP(addressof), ref_source));
      }
      IRSetType(arg_value, NewPointerTo(kQualPlain, reference_object_type));
    }

    if (reference_formal && reference_returning_call) {
      if (TypeIsStructOrUnion(arg_value->type) ||
          TypeIsArray(arg_value->type) ||
          TypeIsVector(arg_value->type)) {
        arg_value =
            GeneratorEmit(gen, NewIR1(IR_OP(addressof), arg_value));
      }
      IRSetType(arg_value, NewPointerTo(kQualPlain, arg->type));
    } else if (reference_formal &&
               (TypeIsStructOrUnion(arg_value->type) ||
                TypeIsVector(arg_value->type))) {
      // A member access is already the object's address (`adda` / `loada`).
      // Taking its address again passes a pointer to that temporary address,
      // so `path::compare` reads the wrong string.
      if (arg_value->opcode == IR_OP(adda) ||
          arg_value->opcode == IR_OP(loada) ||
          arg_value->opcode == IR_OP(addressof)) {
        IRSetType(arg_value, NewPointerTo(kQualPlain, arg->type));
      } else {
        if (IRIsVariable(arg_value)) {
          IRVariable* variable = (IRVariable*)arg_value;
          if (variable->symbol != NULL) {
            variable->symbol->flags.address_taken = true;
          }
        }
        arg_value = GeneratorEmit(gen, NewIR1(IR_OP(addressof), arg_value));
        IRSetType(arg_value, NewPointerTo(kQualPlain, arg->type));
      }
      // Binding a reference consumes the object's current storage; it does not
      // create a fresh definition at the point where its address is taken.
      // Treating this as a definition lets SSA rename the address to a new,
      // uninitialized aggregate slot at optimized levels.
      CheckForVarUse(arg_value, arg);
    } else if (reference_formal && !array_decay_reference) {
      IRSetType(arg_value, NewPointerTo(kQualPlain, arg->type));
    }
    if (cxx_destructor_call && i == 0) {
      destructor_object_address = arg_value;
    }

    // Preserve the final argument representation. In particular, aggregate
    // reference binding above turns the materialized class temporary into an
    // address. Stashing the aggregate first leaves the deferred-reload marker
    // hidden below a later addressof node, so the argument emission pass never
    // reloads it after evaluating subsequent arguments.
    if (stash_value_across_call &&
        (!compiler->call_return_fixed_reg ||
         (!IRIsVariable(arg_value) &&
          arg_value->opcode != IR_OP(addressof)))) {
      arg_value = StashValueAcrossCall(
          gen, arg_value, /*rebuild_address_at_reload=*/true);
    }

    bool aggregate_value_formal =
        formal_type != NULL && !reference_formal &&
        (TypeIsStructOrUnion(formal_type) ||
         TypeIsVector(formal_type) ||
         TypeUsesLongDoubleRepresentation(formal_type) ||
         TypeIsInt128(formal_type) ||
         TypeIsMemberPointerAggregate(formal_type));
    bool native_vector_value =
        !reference_formal &&
        TypeUsesNativeVectorABI(formal_type != NULL ? formal_type : arg->type);
    if (native_vector_value) {
      arg_value =
          IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(vectorarg), arg_value)),
                    formal_type != NULL ? formal_type : arg->type);
      CheckForVarUse(arg_value, arg);
    } else if ((aggregate_value_formal || TypeIsStructOrUnion(arg->type) ||
         TypeIsVector(arg->type) ||
         TypeUsesLongDoubleRepresentation(arg->type) ||
         TypeIsInt128(arg->type) ||
         TypeIsMemberPointerAggregate(arg->type)) &&
        !reference_formal) {
      // If the argument is the result of another call it may
      // have been converted to an IR_OP(addressof) which is no longer
      // a struct type (we want its address, not its value)
      // A variadic long double is passed by value like a prototyped one; its
      // IR value can be the address of an over-aligned object.
      bool variadic_long_double =
          formal_type == NULL && TypeUsesLongDoubleRepresentation(arg->type);
      if (variadic_long_double &&
          !TypeUsesLongDoubleRepresentation(arg_value->type)) {
        arg_value = IRSetType(
            GeneratorEmit(gen, NewIR1(IR_OP(structarg), arg_value)), arg->type);
        CheckForVarUse(arg_value, arg);
      } else if (aggregate_value_formal ||
          TypeIsStructOrUnion(arg_value->type) ||
          TypeIsVector(arg_value->type) ||
          TypeUsesLongDoubleRepresentation(arg_value->type) ||
          TypeIsInt128(arg_value->type) ||
          TypeIsMemberPointerAggregate(arg_value->type)) {
        arg_value = GeneratorEmit(gen,
                               NewIR1(IR_OP(structarg),
                                      arg_value));
        if (aggregate_value_formal) {
          // A by-value aggregate parameter whose type is a class template
          // specialization can still be a deferred template-id (its struct is
          // the uninstantiated primary, size 0) when the referenced template
          // was completed only after this function was instantiated -- e.g.
          // std::basic_string's `basic_string_view` parameter, whose type is
          // resolved lazily.  Copying such a parameter by value would transfer
          // 0 bytes and leave the callee reading stack garbage.  Resolve it to
          // the concrete specialization so the argument copy uses the real
          // layout; the argument value's own (complete) type is an equivalent
          // fallback when materialization is unavailable.
          TypeRecord* copy_type = formal_type;
          if (TypeIsStructOrUnion(copy_type)) {
            TypeRecord* materialized =
                TypeMaterializeClassTemplateSpecialization(gen->syntax,
                                                           copy_type);
            if (materialized != NULL && materialized->size != 0) {
              copy_type = materialized;
            } else if (copy_type->size == 0 && arg->type != NULL &&
                       TypeIsStructOrUnion(arg->type) && arg->type->size != 0) {
              copy_type = arg->type;
            }
          }
          IRSetType(arg_value, copy_type);
        }
        if (arg->op == AST_OP(call)) {
          arg_value->flags |= kIRFromCall;
        }
        CheckForVarUse(arg_value, arg);
      }
    } else if (TypeIsArray(arg->type) &&
               arg->op != AST_OP(string) && arg->op != AST_OP(string_wide)) {
       arg_value = GeneratorEmit(gen,
                                 NewIR1(IR_OP(addressof), arg_value));
       CheckForVarUse(arg_value, arg);
    }
    PushArg(gen, call, arg_value, argnum, &args_right_to_left);
  }

  // If we are returning a struct or union we need to add an invisible
  // first argument holding the address of where the function is to
  // store the result.
  if (returns_struct) {
    call->flags |= kIRStructReturnCall;
    if ((node->base.flags & kASTRvoCall) != 0 &&
        gen->struct_return_value != NULL) {
      // Return Value Optimization call.
      PushArg(gen, call, gen->struct_return_value, 0, &args_right_to_left);
      call->flags |= kIRRvoCall;
    } else {
      if (gen->current_struct_address == NULL) {
        // No assignment address, create a temporary.
        Symbol* tmp = SyntaxNewTemporary(gen->syntax, node->base.type);
        IRNode* var = GeneratorGetVariable(gen, tmp);
        IRNode* ref = GeneratorEmit(gen, NewIR1(IR_OP(addressof), var));
        IRSetType(ref, NewPointerTo(kQualPlain, node->base.type));
        PushArg(gen, call, ref, 0, &args_right_to_left);
      } else {
        // We have a destination address, add it to the args.
        PushArg(gen, call, FreshCallAddress(gen, gen->current_struct_address),
                0, &args_right_to_left);
      }
    }
  }
  
  // Emit stack/register arguments by formal argument number, independent of
  // the safe evaluation order above.
  for (size_t argnum = args_right_to_left.length; argnum > 0; argnum--) {
    for (size_t i = 0; i < args_right_to_left.length; i++) {
      IRNode* push = args_right_to_left.value.p[i];
      if (PushArgNumber(push) == argnum - 1) {
        IRNode* value = push->inputs.value.p[0];
        if ((value->flags & kIRDeferredArgReload) != 0) {
          IRNode* reload_address = value->aux;
          if ((value->flags & kIRDeferredArgRebuildAddress) != 0) {
            // The original addressof node may have been consumed by earlier
            // lowering. Rebuild it from the durable spill variable.
            reload_address = IRSetType(
                GeneratorEmit(gen, NewIR1(IR_OP(addressof), reload_address)),
                NewPointerTo(kQualPlain, value->type));
          }
          IRNode* reload = GeneratorReloadSpilledValue(
              gen, reload_address, value->type);
          IRReplaceInput(push, 0, reload);
          IRSetType(push, reload->type);
          value = reload;
        }
        GeneratorEmit(gen, push);
        if (CanSinkAddressToPush(value, push)) {
          GeneratorMoveInstructionBefore(gen, value, push);
        }
        break;
      }
    }
  }
  // Call inputs remain in formal left-to-right order for register-argument
  // assignment and other target analyses.
  for (size_t argnum = 0; argnum < args_right_to_left.length; argnum++) {
    for (size_t i = 0; i < args_right_to_left.length; i++) {
      IRNode* push = args_right_to_left.value.p[i];
      if (PushArgNumber(push) == argnum) {
        IRAddInput(call, push, false);
        break;
      }
    }
  }
  VectorDestruct(&args_right_to_left);
  
  // Emit call instruction.
  // A reference return is an address.  Keep the referent's cv-qualifiers on
  // that pointer: an rvalue use of `volatile T&` still loads a volatile
  // object, and dropping volatile here makes SCTLR.A codegen split the MMIO
  // access into byte loads.
  TypeRecord* reference_referent = node->base.type;
  if (returns_reference && callee_type != NULL && callee_type->next != NULL &&
      callee_type->next->next != NULL) {
    reference_referent = callee_type->next->next;
  }
  TypeRecord* call_result_type =
      returns_reference ? NewPointerTo(kQualPlain, reference_referent)
                        : node->base.type;
  call = IRSetType(GeneratorEmit(gen, call), call_result_type);
  if (destructor_object_address != NULL) {
    TypeRecord* destroyed_type =
        TypeIsPointer(destructor_object_address->type)
            ? destructor_object_address->type->next
            : NULL;
    GenerateConstexprLifetimeMarker(
        gen, destructor_object_address, CONSTEXPR_PCODE_LIFETIME_END_MARKER,
        destroyed_type != NULL ? ConstexprPCodeTypeToken(destroyed_type) : 0,
        node->base.location);
  }
  if (returns_struct) {
    // We are returning a struct.  The result in whatever was passed
    // as the first arguments to the call (the second input to the
    // calla instruction).
    // However this is going to be an IR_OP(addressof) and the function
    // is returning the struct itself.
    IRNode* ret = NULL;
    for (size_t i = 1; i < call->inputs.length; i++) {
      IRNode* input = call->inputs.value.p[i];
      if (input == NULL || input->opcode != IR_OP(pusharg) ||
          input->inputs.length < 2 || !IRIsConst(input->inputs.value.p[1])) {
        continue;
      }
      IRConstant* arg_num = (IRConstant*)input->inputs.value.p[1];
      if (arg_num->value.ivalue == 0) {
        ret = input;
        break;
      }
    }
    assert(ret != NULL && ret->opcode == IR_OP(pusharg));
    // This will be a pusharg so dereference its first operand to get
    // the value being pushed,
    ret = ret->inputs.value.p[0];
    if (ret->opcode == IR_OP(addressof)) {
      ret = ret->inputs.value.p[0];
    }
    return ret;
  }
  // A call that returns T& / T&& yields a pointer, even when the expression
  // type is a small aggregate.  Capturing x0/x1 as the object would store
  // that pointer and then pass its address, which is what broke std::move.
  if (!returns_reference && TypeUsesNativeVectorABI(node->base.type)) {
    IRNode* destination;
    if (gen->current_struct_address != NULL) {
      destination = FreshCallAddress(gen, gen->current_struct_address);
    } else {
      Symbol* temporary = SyntaxNewTemporary(gen->syntax, node->base.type);
      temporary->flags.address_taken = true;
      destination = GeneratorGetVariable(gen, temporary);
    }
    IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(capturev), destination, call)),
              node->base.type);
    return destination;
  }
  if (!returns_reference &&
      TypeReturnedInAArch64IntegerRegisters(node->base.type)) {
    IRNode* destination;
    if (gen->current_struct_address != NULL) {
      destination = FreshCallAddress(gen, gen->current_struct_address);
    } else {
      Symbol* temporary = SyntaxNewTemporary(gen->syntax, node->base.type);
      temporary->flags.address_taken = true;
      destination = GeneratorGetVariable(gen, temporary);
    }
    IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(captureagg), destination, call)),
              node->base.type);
    return destination;
  }
  if (returns_reference &&
      (node->base.flags & kASTNeedAddress) == 0 &&
      !TypeIsStructOrUnion(node->base.type) &&
      !TypeIsArray(node->base.type) &&
      !TypeIsMemberPointerAggregate(node->base.type) &&
      !TypeIsFunction(node->base.type)) {
    IROpcode load = GetLoadOpcodeForType(reference_referent);
    return IRSetType(GeneratorEmit(gen, NewIR1(load, call)),
                     reference_referent);
  }
  return call;
}

static Symbol* GetDaveCCThrowFunction(const char* function_name,
                                      SourceLocation location) {
  String name;
  StringInit(&name, function_name);
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    symbol->flags.noreturn = true;
    return symbol;
  }

  TypeRecord* func_type = NewFunctionTypeRecord();
  TypeRecordChain(func_type, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  symbol = NewSymbol(function_name, func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->flags.noreturn = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

static Symbol* GetBuiltinAbortFunction(SourceLocation location) {
  String name;
  StringInit(&name, "abort");
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    symbol->flags.noreturn = true;
    return symbol;
  }

  TypeRecord* func_type = NewFunctionTypeRecord();
  TypeRecordChain(func_type, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  symbol = NewSymbol("abort", func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->flags.noreturn = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

static Symbol* GetBuiltinStartLifetimeFunction(SourceLocation location) {
  String name;
  StringInit(&name, "__davecc_start_lifetime");
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    return symbol;
  }
  TypeRecord* func_type = NewFunctionTypeRecord();
  func_type->info.function.unknown_args = true;
  TypeRecordChain(func_type, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  symbol = NewSymbol("__davecc_start_lifetime", func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

// A union's defaulted copy or move copies whichever member is active; its
// memberwise body is not what selects the member.
static bool GeneratorInTrivialUnionCopy(Generator* gen) {
  TypeRecord* func = gen->func;
  if (func == NULL || !TypeIsFunction(func) ||
      !func->info.function.is_trivial_special_member ||
      func->info.function.cxx_member_owner == NULL ||
      !func->info.function.cxx_member_owner->is_union) {
    return false;
  }
  CXXSpecialMemberKind kind = func->info.function.cxx_special_member_kind;
  return kind == kCXXSpecialMemberCopyConstructor ||
         kind == kCXXSpecialMemberMoveConstructor ||
         kind == kCXXSpecialMemberCopyAssignment ||
         kind == kCXXSpecialMemberMoveAssignment;
}

static void GenerateConstexprLifetimeMarker(
    Generator* gen, IRNode* address, uint64_t marker_value,
    uint64_t semantic_token, SourceLocation location) {
  if (!gen->for_constant_evaluation || address == NULL) {
    return;
  }
  if ((marker_value == CONSTEXPR_PCODE_UNION_MEMBER_ADDRESS_MARKER ||
       marker_value == CONSTEXPR_PCODE_LIFETIME_CONSTRUCTION_MARKER) &&
      GeneratorInTrivialUnionCopy(gen)) {
    return;
  }
  TypeRecord* integer_type =
      NewTypeRecordWithSize(kTypeLongLong, kQualPlain);
  integer_type->type |= kTypeUnsigned;
  IRNode* marker = GeneratorGetIntConstant(
      gen, integer_type, (int64_t)marker_value);
  IRNode* semantic = GeneratorGetIntConstant(
      gen, integer_type, (int64_t)semantic_token);
  Symbol* function = GetBuiltinStartLifetimeFunction(location);
  IRNode* call =
      NewIR1(IR_OP(calla), GeneratorGetVariable(gen, function));
  Vector args = {0};
  PushArg(gen, call, semantic, 2, &args);
  PushArg(gen, call, marker, 1, &args);
  PushArg(gen, call, address, 0, &args);
  for (ssize_t i = args.length - 1; i >= 0; i--) {
    IRAddInput(call, GeneratorEmit(gen, args.value.p[i]), false);
  }
  VectorDestruct(&args);
  GeneratorEmit(gen, call);
}

// C++26 converts from void* and places objects only where an object of the
// right type already is, so a constant evaluation is told what each local
// object and allocation holds.
static bool GeneratorTypesConstexprObjects(Generator* gen) {
  return gen->for_constant_evaluation &&
         CompilerCXXAtLeast(kLanguageStandardCXX26);
}

static void GenerateConstexprObjectMarker(Generator* gen, Symbol* symbol,
                                          IRNode* address,
                                          SourceLocation location) {
  if (!GeneratorTypesConstexprObjects(gen) || symbol == NULL ||
      !symbol->flags.is_local ||
      StorageIs(symbol->storage, STO(static) | STO(thread)) ||
      symbol->type == NULL || symbol->type->size <= 0 ||
      TypeIsReference(symbol->type) || TypeIsFunction(symbol->type) ||
      TypeIsVLAObject(symbol->type) || SymbolNeedsDynamicStackAllocation(symbol)) {
    return;
  }
  if (IRIsVariable(address)) {
    address = IRSetType(
        GeneratorEmit(gen, NewIR1(IR_OP(addressof), address)),
        NewPointerTo(kQualPlain, symbol->type));
  }
  GenerateConstexprLifetimeMarker(gen, address, CONSTEXPR_PCODE_OBJECT_MARKER,
                                  ConstexprPCodeTypeToken(symbol->type),
                                  location);
}

void GenerateConstexprUninitializedObjectMarker(Generator* gen,
                                                Symbol* symbol,
                                                SourceLocation location) {
  if (!gen->for_constant_evaluation || symbol == NULL ||
      !symbol->flags.is_local ||
      StorageIs(symbol->storage, STO(static) | STO(thread) | STO(extern)) ||
      symbol->type == NULL || symbol->type->size <= 0 ||
      TypeIsReference(symbol->type) || TypeIsFunction(symbol->type) ||
      TypeIsVLAObject(symbol->type) || SymbolNeedsDynamicStackAllocation(symbol)) {
    return;
  }
  IRNode* address = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof),
                                GeneratorGetVariable(gen, symbol))),
      NewPointerTo(kQualPlain, symbol->type));
  uint64_t marker = SymbolInitialValueState(symbol) == kValueStateErroneous
                        ? CONSTEXPR_PCODE_ERRONEOUS_OBJECT_MARKER
                        : CONSTEXPR_PCODE_INDETERMINATE_OBJECT_MARKER;
  GenerateConstexprLifetimeMarker(gen, address, marker,
                                  ConstexprPCodeTypeToken(symbol->type),
                                  location);
}

// A user-provided constructor leaves members it does not initialize
// indeterminate, whatever the storage held before.
void GenerateConstexprConstructorEntryMarker(Generator* gen,
                                             SourceLocation location) {
  TypeRecord* func = gen->func;
  if (!gen->for_constant_evaluation || func == NULL || !TypeIsFunction(func) ||
      !func->info.function.is_constructor ||
      !func->info.function.is_user_provided ||
      func->info.function.prototype.length == 0) {
    return;
  }
  Symbol* this_symbol = func->info.function.prototype.value.p[0];
  if (this_symbol == NULL || !StringEqual(&this_symbol->name, "this") ||
      this_symbol->type == NULL || !TypeIsPointer(this_symbol->type) ||
      this_symbol->type->next == NULL || this_symbol->type->next->size <= 0) {
    return;
  }
  IRNode* object = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(loada),
                                GeneratorGetVariable(gen, this_symbol))),
      this_symbol->type);
  GenerateConstexprLifetimeMarker(
      gen, object, CONSTEXPR_PCODE_INDETERMINATE_OBJECT_MARKER,
      ConstexprPCodeTypeToken(this_symbol->type->next), location);
}

void GenerateConstexprUnionCopyMarker(Generator* gen,
                                      SourceLocation location) {
  if (!gen->for_constant_evaluation || !GeneratorInTrivialUnionCopy(gen)) {
    return;
  }
  Vector* prototype = &gen->func->info.function.prototype;
  Symbol* this_symbol = prototype->length == 2 ? prototype->value.p[0] : NULL;
  Symbol* source_symbol = prototype->length == 2 ? prototype->value.p[1] : NULL;
  if (this_symbol == NULL || source_symbol == NULL ||
      this_symbol->type == NULL || !TypeIsPointer(this_symbol->type) ||
      source_symbol->type == NULL || !TypeIsReference(source_symbol->type)) {
    return;
  }
  IRNode* source = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(loada),
                                GeneratorGetVariable(gen, source_symbol))),
      this_symbol->type);
  GenerateConstexprLifetimeMarker(
      gen, source, CONSTEXPR_PCODE_UNION_COPY_SOURCE_MARKER, 0, location);
  IRNode* object = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(loada),
                                GeneratorGetVariable(gen, this_symbol))),
      this_symbol->type);
  GenerateConstexprLifetimeMarker(
      gen, object, CONSTEXPR_PCODE_UNION_COPY_MARKER, 0, location);
}

static bool GeneratorIsInStdConstructAt(Generator* gen) {
  Symbol* origin = gen->func != NULL && TypeIsFunction(gen->func)
                       ? gen->func->info.function.template_origin
                       : NULL;
  return origin != NULL && StringEqual(&origin->name, "construct_at") &&
         SymbolIsInStdNamespace(origin);
}

static bool IsReservedPlacementAllocationFunction(Symbol* function) {
  if (function == NULL || function->type == NULL ||
      !TypeIsFunction(function->type) ||
      function->type->info.function.prototype.length != 2) {
    return false;
  }
  Symbol* pointer_formal = function->type->info.function.prototype.value.p[1];
  return pointer_formal != NULL && TypeIsPointer(pointer_formal->type) &&
         TypeIsVoid(pointer_formal->type->next);
}

static void GenerateConstexprPointerCastMarker(Generator* gen,
                                               CastASTNode* cast,
                                               IRNode* result) {
  if (!gen->for_constant_evaluation || cast->expr == NULL) {
    return;
  }
  TypeRecord* source =
      TypeIsPointer(cast->expr->type) ? cast->expr->type->next : NULL;
  TypeRecord* target =
      TypeIsPointer(cast->cast_type) ? cast->cast_type->next : NULL;
  if (source == NULL || !TypeIsVoid(source) || target == NULL ||
      TypeIsVoid(target) || TypeIsFunction(target)) {
    return;
  }
  // A cast of what operator new returns lowers a new-expression, whether or
  // not it still carries the new-expression flag.
  ASTNode* allocation = cast->expr;
  Symbol* allocation_function =
      allocation->op == AST_OP(call) &&
              ((VectorASTNode*)allocation)->left != NULL &&
              ((VectorASTNode*)allocation)->left->op == AST_OP(identifier)
          ? ((IdentifierASTNode*)((VectorASTNode*)allocation)->left)->symbol
          : NULL;
  bool new_expression =
      (cast->base.flags & kASTCXXNewExpression) != 0 ||
      (allocation_function != NULL &&
       (StringEqual(&allocation_function->name, "operator new") ||
        StringEqual(&allocation_function->name, "operator new[]")));
  bool placement = new_expression && allocation->op == AST_OP(call) &&
                   ((VectorASTNode*)allocation)->children != NULL &&
                   ((VectorASTNode*)allocation)->children->length > 1;
  if (!GeneratorTypesConstexprObjects(gen)) {
    // Before C++26 a void-pointer conversion is not a constant expression,
    // and only std::construct_at may place an object.
    if (placement &&
        IsReservedPlacementAllocationFunction(allocation_function) &&
        !GeneratorIsInStdConstructAt(gen)) {
      GenerateConstexprLifetimeMarker(
          gen, result, CONSTEXPR_PCODE_PLACEMENT_NEW_FORBIDDEN_MARKER, 0,
          cast->base.location);
    } else if (!new_expression && CompilerIsCXX()) {
      GenerateConstexprLifetimeMarker(
          gen, result, CONSTEXPR_PCODE_VOID_POINTER_CAST_FORBIDDEN_MARKER, 0,
          cast->base.location);
    }
    return;
  }
  uint64_t marker = CONSTEXPR_PCODE_VOID_POINTER_CAST_MARKER;
  if (placement) {
    marker = CONSTEXPR_PCODE_PLACEMENT_NEW_MARKER;
  } else if (new_expression) {
    if ((cast->base.flags & kASTCXXArrayNew) != 0 ||
        (allocation_function != NULL &&
         StringEqual(&allocation_function->name, "operator new[]"))) {
      // The elements start after the count stored ahead of them; the first
      // typed pointer to one of them types the allocation from there.
      return;
    }
    marker = CONSTEXPR_PCODE_ALLOCATED_OBJECT_MARKER;
  }
  GenerateConstexprLifetimeMarker(gen, result, marker,
                                  ConstexprPCodeTypeToken(target),
                                  cast->base.location);
}

static Symbol* GetDaveCCDynamicCastFunction(bool is_reference,
                                            SourceLocation location) {
  const char* func_name =
      is_reference ? "__davecc_dynamic_cast_ref" : "__davecc_dynamic_cast";
  String name;
  StringInit(&name, func_name);
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    return symbol;
  }
  TypeRecord* void_type = NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  TypeRecord* void_ptr = NewPointerTo(kQualPlain, void_type);
  TypeRecord* func_type = NewFunctionTypeRecord();
  TypeRecordChain(func_type, void_ptr);
  symbol = NewSymbol(func_name, func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

static Symbol* GetItaniumDynamicCastFunction(bool is_reference,
                                             SourceLocation location) {
  const char* func_name =
      is_reference ? "__dynamic_cast_ref" : "__dynamic_cast";
  String name;
  StringInit(&name, func_name);
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    return symbol;
  }
  TypeRecord* void_type = NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  TypeRecord* void_ptr = NewPointerTo(kQualPlain, void_type);
  TypeRecord* func_type = NewFunctionTypeRecord();
  TypeRecordChain(func_type, void_ptr);
  symbol = NewSymbol(func_name, func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

// Lowers a polymorphic dynamic_cast (downcast/sidecast) into a call to the RTTI
// runtime.  The pointer form yields the runtime result directly (null on
// failure); the reference form calls the throwing variant.
static IRNode* GenerateDynamicCast(Generator* gen, CastASTNode* node) {
  bool is_reference = TypeIsReference(node->cast_type);
  TypeRecord* dest_class = node->cast_type->next;
  TypeRecord* from = node->expr->type;
  TypeRecord* src_class =
      (TypeIsReference(from) || TypeIsPointer(from)) ? from->next : from;
  IRNode* source = GenerateExpression(gen, node->expr);

  Symbol* dst_type_info = RttiGetTypeInfoSymbol(dest_class);
  Symbol* func_symbol = RttiUsesItaniumABI()
                            ? GetItaniumDynamicCastFunction(
                                  is_reference, node->base.location)
                            : GetDaveCCDynamicCastFunction(
                                  is_reference, node->base.location);
  IRNode* func = GeneratorGetVariable(gen, func_symbol);
  IRNode* dst_info = GeneratorGetVariable(gen, dst_type_info);

  IRNode* call = NewIR1(IR_OP(calla), func);
  Vector args = {0};
  if (RttiUsesItaniumABI()) {
    Symbol* src_type_info = RttiGetTypeInfoSymbol(src_class);
    TypeRecord* ptrdiff_type = NewTypeRecordWithSize(
        SizeofPointer() == 8 ? kTypeLong : kTypeInt, kQualPlain);
    IRNode* src2dst = GeneratorGetIntConstant(gen, ptrdiff_type, -1);
    PushArg(gen, call, src2dst, 3, &args);
    PushArg(gen, call, dst_info, 2, &args);
    PushArg(gen, call, GeneratorGetVariable(gen, src_type_info), 1, &args);
    PushArg(gen, call, source, 0, &args);
  } else {
    PushArg(gen, call, dst_info, 1, &args);
    PushArg(gen, call, source, 0, &args);
  }
  for (ssize_t i = args.length - 1; i >= 0; i--) {
    IRAddInput(call, GeneratorEmit(gen, args.value.p[i]), false);
  }
  VectorDestruct(&args);
  return IRSetType(GeneratorEmit(gen, call), node->base.type);
}

static Symbol* NewExceptionTypeInfoSymbol(EHTypeInfo* info,
                                          SourceLocation location) {
  TypeRecord* void_type = NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  TypeRecord* typeinfo_type = NewPointerTo(kQualPlain, void_type);
  Symbol* symbol = NewSymbol(info->symbol_name.value, typeinfo_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->location = location;
  return symbol;
}

static void AppendRuntimeFunctionFormal(TypeRecord* func_type,
                                        TypeRecord* formal_type) {
  Symbol* formal = NewSymbol("", formal_type, STO(auto));
  formal->flags.is_argument = true;
  formal->value.arg_number = (int)func_type->info.function.prototype.length;
  VectorAppend(&func_type->info.function.prototype, formal);
}

static Symbol* GetCxaAllocateExceptionFunction(SourceLocation location) {
  TypeRecord* void_ptr = NewPointerTo(kQualPlain,
                                      NewTypeRecordWithSize(kTypeVoid,
                                                            kQualPlain));
  TypeRecord* size_type = NewTypeRecordWithSize(
      SizeofPointer() == 8 ? kTypeLong : kTypeInt, kQualPlain);
  size_type->type |= kTypeUnsigned;
  TypeRecord* func_type = NewFunctionTypeRecord();
  AppendRuntimeFunctionFormal(func_type, size_type);
  TypeRecordChain(func_type, void_ptr);
  String name;
  StringInit(&name, "__cxa_allocate_exception");
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    return symbol;
  }
  symbol = NewSymbol("__cxa_allocate_exception", func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

static Symbol* GetCxaThrowFunction(const char* function_name,
                                   SourceLocation location) {
  TypeRecord* void_ptr = NewPointerTo(kQualPlain,
                                      NewTypeRecordWithSize(kTypeVoid,
                                                            kQualPlain));
  TypeRecord* func_type = NewFunctionTypeRecord();
  for (int i = 0; i < 3; i++) {
    AppendRuntimeFunctionFormal(func_type, TypeRecordCopy(void_ptr));
  }
  TypeRecordChain(func_type, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  String name;
  StringInit(&name, function_name);
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    symbol->flags.noreturn = true;
    return symbol;
  }
  symbol = NewSymbol(function_name, func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->flags.noreturn = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

static Symbol* GetCxaRethrowFunction(const char* function_name,
                                     SourceLocation location) {
  String name;
  StringInit(&name, function_name);
  Symbol* symbol = FindGlobalSymbol(&name);
  StringDestruct(&name);
  if (symbol != NULL) {
    symbol->flags.noreturn = true;
    return symbol;
  }
  TypeRecord* func_type = NewFunctionTypeRecord();
  TypeRecordChain(func_type, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  symbol = NewSymbol(function_name, func_type, STO(extern));
  symbol->flags.invented = true;
  symbol->flags.is_forward_declared = true;
  symbol->flags.noreturn = true;
  symbol->location = location;
  SyntaxAddSymbol(&compiler->syntax, symbol);
  return symbol;
}

static Symbol* FindExceptionSpecialMember(TypeRecord* type,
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

static bool ExceptionSpecialMemberIsTrivial(Symbol* symbol) {
  return symbol == NULL ||
         symbol->type->info.function.is_trivial_special_member;
}

static void EmitExceptionConstructorCall(Generator* gen, Symbol* constructor,
                                         IRNode* object, IRNode* source) {
  IRNode* call =
      NewIR1(IR_OP(calla), GeneratorGetVariable(gen, constructor));
  Vector args = {0};
  PushArg(gen, call, source, 1, &args);
  PushArg(gen, call, object, 0, &args);
  for (ssize_t i = args.length - 1; i >= 0; i--) {
    IRAddInput(call, GeneratorEmit(gen, args.value.p[i]), false);
  }
  VectorDestruct(&args);
  IRSetType(GeneratorEmit(gen, call), constructor->type->next);
}

static bool CanElideExceptionCopy(ASTNode* expr) {
  return expr != NULL && expr->value_category == kValueCategoryPrvalue &&
         (expr->op == AST_OP(call) || expr->op == AST_OP(inline_call) ||
          expr->op == AST_OP(compound_literal) || expr->op == AST_OP(comma) ||
          expr->op == AST_OP(question));
}

// The exception object lives in a runtime-allocated header, which owns it until
// its last handler ends.  The DaveCC ABI hands the header to the frame-pointer
// unwinder instead of _Unwind_RaiseException and matches handlers against its
// own type records.
static IRNode* GenerateAllocatedThrowExpression(Generator* gen,
                                                ThrowASTNode* node) {
  SourceLocation location = node->base.location;
  bool itanium = RttiUsesItaniumABI();

  if (node->expr == NULL) {
    Symbol* rethrow = GetCxaRethrowFunction(
        itanium ? "__cxa_rethrow" : "__davecc_rethrow", location);
    IRNode* call = NewIR1(IR_OP(calla), GeneratorGetVariable(gen, rethrow));
    return IRSetType(GeneratorEmit(gen, call),
                     NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  }

  TypeRecord* throw_type = node->expr->type;
  TypeRecordCalculateSize(throw_type);
  int64_t thrown_size = throw_type->size > 0 ? throw_type->size : 1;

  Symbol* alloc_fn = GetCxaAllocateExceptionFunction(location);
  IRNode* alloc_call =
      NewIR1(IR_OP(calla), GeneratorGetVariable(gen, alloc_fn));
  TypeRecord* size_type = NewTypeRecordWithSize(
      SizeofPointer() == 8 ? kTypeLong : kTypeInt, kQualPlain);
  size_type->type |= kTypeUnsigned;
  IRNode* size_node = GeneratorGetIntConstant(gen, size_type, thrown_size);
  Vector size_args = {0};
  PushArg(gen, alloc_call, size_node, 0, &size_args);
  IRAddInput(alloc_call, GeneratorEmit(gen, size_args.value.p[0]), false);
  VectorDestruct(&size_args);
  IRNode* object = IRSetType(GeneratorEmit(gen, alloc_call), alloc_fn->type);
  TypeRecord* object_pointer_type = NewPointerTo(kQualPlain, throw_type);
  IRSetType(object, object_pointer_type);
  IRNode* object_slot =
      GeneratorSpillValueToTemp(gen, object, object_pointer_type);
  object =
      GeneratorReloadSpilledValue(gen, object_slot, object_pointer_type);

  bool elide_copy =
      TypeIsStructOrUnion(throw_type) && CanElideExceptionCopy(node->expr);
  IRNode* thrown_value;
  if (elide_copy) {
    IRNode* old_struct_address = gen->current_struct_address;
    gen->current_struct_address = object;
    thrown_value = GenerateExpression(gen, node->expr);
    gen->current_struct_address = old_struct_address;
  } else {
    thrown_value = GenerateExpression(gen, node->expr);
  }
  if (TypeIsStructOrUnion(throw_type)) {
    if (!elide_copy) {
      IRNode* source = thrown_value;
      if (source->opcode != IR_OP(addressof)) {
        source = GeneratorEmit(gen, NewIR1(IR_OP(addressof), source));
        IRSetType(source, NewPointerTo(kQualPlain, throw_type));
      }
      CXXSpecialMemberKind preferred =
          node->expr->value_category == kValueCategoryLvalue
              ? kCXXSpecialMemberCopyConstructor
              : kCXXSpecialMemberMoveConstructor;
      Symbol* constructor = FindExceptionSpecialMember(throw_type, preferred);
      if (constructor == NULL &&
          preferred == kCXXSpecialMemberMoveConstructor) {
        constructor = FindExceptionSpecialMember(
            throw_type, kCXXSpecialMemberCopyConstructor);
      }
      if (ExceptionSpecialMemberIsTrivial(constructor)) {
        GeneratorEmit(gen,
                      NewIR3(IR_OP(memcpy), object, source,
                             GeneratorGetIntConstant(gen, NULL, thrown_size)));
      } else {
        EmitExceptionConstructorCall(gen, constructor, object, source);
      }
      // A prvalue operand's temporary is not a full-expression temporary
      // (see CollectCXXTemporarySymbols); it ends here, once moved from.
      Symbol* destructor = FindExceptionSpecialMember(
          throw_type, kCXXSpecialMemberDestructor);
      if (node->expr->value_category == kValueCategoryPrvalue &&
          !ExceptionSpecialMemberIsTrivial(destructor)) {
        IRNode* call =
            NewIR1(IR_OP(calla), GeneratorGetVariable(gen, destructor));
        IRNode* moved_from = IRSetType(
            GeneratorEmit(gen, NewIR1(IR_OP(addressof),
                                      source->inputs.value.p[0])),
            source->type);
        Vector args = {0};
        PushArg(gen, call, moved_from, 0, &args);
        IRAddInput(call, GeneratorEmit(gen, args.value.p[0]), false);
        VectorDestruct(&args);
        IRSetType(GeneratorEmit(gen, call), destructor->type->next);
      }
    }
  } else {
    IROpcode store_op = GetStoreOpcode((ASTNode*)node->expr);
    GeneratorEmit(gen, NewIR2(store_op, object, thrown_value));
  }

  Symbol* throw_fn = GetCxaThrowFunction(
      itanium ? "__cxa_throw" : "__davecc_throw_object", location);
  IRNode* throw_call = NewIR1(IR_OP(calla), GeneratorGetVariable(gen, throw_fn));
  Symbol* typeinfo =
      itanium ? RttiGetTypeInfoSymbol(throw_type)
              : NewExceptionTypeInfoSymbol(
                    GeneratorGetExceptionTypeInfo(gen, throw_type), location);
  TypeRecord* void_ptr = NewPointerTo(
      kQualPlain, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  IRNode* destructor =
      IRSetType(GeneratorGetIntConstant(gen, void_ptr, 0), void_ptr);
  if (TypeIsStructOrUnion(throw_type)) {
    Symbol* destructor_symbol = FindExceptionSpecialMember(
        throw_type, kCXXSpecialMemberDestructor);
    if (!ExceptionSpecialMemberIsTrivial(destructor_symbol)) {
      destructor = GeneratorGetVariable(gen, destructor_symbol);
    }
  }
  Vector args = {0};
  object = GeneratorReloadSpilledValue(gen, object_slot, object_pointer_type);
  PushArg(gen, throw_call, destructor, 2, &args);
  PushArg(gen, throw_call, GeneratorGetVariable(gen, typeinfo), 1, &args);
  PushArg(gen, throw_call, object, 0, &args);
  for (ssize_t i = args.length - 1; i >= 0; i--) {
    IRAddInput(throw_call, GeneratorEmit(gen, args.value.p[i]), false);
  }
  VectorDestruct(&args);
  return IRSetType(GeneratorEmit(gen, throw_call),
                   NewTypeRecordWithSize(kTypeVoid, kQualPlain));
}

static IRNode* GenerateThrowExpression(Generator* gen, ThrowASTNode* node) {
  if (gen->for_constant_evaluation &&
      !CompilerCXXAtLeast(kLanguageStandardCXX26)) {
    Symbol* throw_symbol = GetDaveCCThrowFunction(
        "__davecc_constexpr_invalid_throw", node->base.location);
    IRNode* func = GeneratorGetVariable(gen, throw_symbol);
    IRNode* call = NewIR1(IR_OP(calla), func);
    return IRSetType(GeneratorEmit(gen, call),
                     NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  }
  if (!gen->for_constant_evaluation &&
      (RttiUsesItaniumABI() || CompilerExceptionsEnabled())) {
    return GenerateAllocatedThrowExpression(gen, node);
  }

  IRNode* exception_object = NULL;
  if (node->expr != NULL) {
    exception_object = GenerateExpression(gen, node->expr);
    if (TypeIsStructOrUnion(node->expr->type) &&
        exception_object->opcode != IR_OP(addressof)) {
      IRNode* address = GeneratorEmit(gen, NewIR1(IR_OP(addressof),
                                                  exception_object));
      IRSetType(address, NewPointerTo(kQualPlain, node->expr->type));
      exception_object = address;
    }
    // The runtime takes the exception object bitwise, so an lvalue or xvalue
    // operand is first copied (or moved) into a temporary the runtime owns.
    if (TypeIsStructOrUnion(node->expr->type) &&
        node->expr->value_category != kValueCategoryPrvalue) {
      CXXSpecialMemberKind preferred =
          node->expr->value_category == kValueCategoryLvalue
              ? kCXXSpecialMemberCopyConstructor
              : kCXXSpecialMemberMoveConstructor;
      Symbol* constructor =
          FindExceptionSpecialMember(node->expr->type, preferred);
      if (constructor == NULL &&
          preferred == kCXXSpecialMemberMoveConstructor) {
        constructor = FindExceptionSpecialMember(
            node->expr->type, kCXXSpecialMemberCopyConstructor);
      }
      if (!ExceptionSpecialMemberIsTrivial(constructor)) {
        Symbol* copy = SyntaxNewTemporary(gen->syntax, node->expr->type);
        copy->flags.address_taken = true;
        TypeRecord* pointer_type = NewPointerTo(kQualPlain, node->expr->type);
        IRNode* copy_address = IRSetType(
            GeneratorEmit(gen, NewIR1(IR_OP(addressof),
                                      GeneratorGetVariable(gen, copy))),
            pointer_type);
        EmitExceptionConstructorCall(gen, constructor, copy_address,
                                     exception_object);
        exception_object = IRSetType(
            GeneratorEmit(gen, NewIR1(IR_OP(addressof),
                                      GeneratorGetVariable(gen, copy))),
            pointer_type);
      }
    }
  }

  const char* throw_function = "__davecc_throw";
  if (node->expr != NULL && TypeIsFloatingPoint(node->expr->type)) {
    throw_function = node->expr->type->size == 4 ? "__davecc_throw_f4"
                                                 : "__davecc_throw_f8";
  } else if (node->expr != NULL && TypeIsIntegral(node->expr->type)) {
    throw_function = "__davecc_throw_i8";
    Type wide_type = kTypeLongLong;
    if (TypeIsUnsigned(node->expr->type)) {
      wide_type |= kTypeUnsigned;
    }
    IRSetType(exception_object,
              NewTypeRecordWithSize(wide_type, kQualPlain));
  }
  bool constexpr_direct_throw =
      gen->for_constant_evaluation &&
      strcmp(throw_function, "__davecc_throw") == 0;
  if (constexpr_direct_throw) {
    throw_function = "__davecc_constexpr_throw";
  }
  Symbol* throw_symbol =
      GetDaveCCThrowFunction(throw_function, node->base.location);
  IRNode* func = GeneratorGetVariable(gen, throw_symbol);
  IRNode* call = NewIR1(IR_OP(calla), func);
  Vector args = {0};
  if (exception_object == NULL || TypeIsVoid(exception_object->type)) {
    TypeRecord* intptr_type = NewTypeRecordWithSize(
        SizeofPointer() == 8 ? kTypeLong : kTypeInt, kQualPlain);
    exception_object =
        IRSetType(GeneratorGetIntConstant(gen, intptr_type, 0), intptr_type);
  }
  TypeRecord* void_ptr = NewPointerTo(
      kQualPlain, NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  IRNode* exception_typeinfo =
      IRSetType(GeneratorGetIntConstant(gen, void_ptr, 0), void_ptr);
  IRNode* exception_destructor =
      IRSetType(GeneratorGetIntConstant(gen, void_ptr, 0), void_ptr);
  if (node->expr != NULL) {
    EHTypeInfo* info = GeneratorGetExceptionTypeInfo(gen, node->expr->type);
    Symbol* typeinfo_symbol =
        NewExceptionTypeInfoSymbol(info, node->base.location);
    exception_typeinfo = GeneratorGetVariable(gen, typeinfo_symbol);
    if (constexpr_direct_throw &&
        TypeIsStructOrUnion(node->expr->type)) {
      Symbol* destructor = FindExceptionSpecialMember(
          node->expr->type, kCXXSpecialMemberDestructor);
      if (!ExceptionSpecialMemberIsTrivial(destructor)) {
        exception_destructor = GeneratorGetVariable(gen, destructor);
      }
    }
  }
  if (constexpr_direct_throw) {
    PushArg(gen, call, exception_destructor, 2, &args);
  }
  PushArg(gen, call, exception_typeinfo, 1, &args);
  PushArg(gen, call, exception_object, 0, &args);
  for (ssize_t i = args.length - 1; i >= 0; i--) {
    IRAddInput(call, GeneratorEmit(gen, args.value.p[i]), false);
  }
  VectorDestruct(&args);
  call = IRSetType(GeneratorEmit(gen, call),
                   NewTypeRecordWithSize(kTypeVoid, kQualPlain));
  return call;
}

static IRNode* GenerateContentsOf(Generator* gen, UnaryASTNode* node) {
  IRNode* addr = GenerateExpression(gen, node->sub);
  if ((node->base.flags & kASTNeedAddress) != 0) {
    return addr;
  }

  if (TypeIsStructOrUnion(node->base.type) || TypeIsVector(node->base.type)) {
    // We are dereferencing a struct or vector pointer.  We can't load the
    // value because the user of this expression will be expecting the
    // address of the object.
    return addr;
  }

  if (TypeIsArray(node->base.type)) {
    // Loading contents of a pointer to an array.  Don't dereference the
    // array.
    return addr;
  }

  if (TypeIsFunction(node->base.type)) {
    // Loading contents of a pointer to a function.  Don't dereference the
    // function.
    return addr;
  }

  // All other types: load the value.
  return EmitObjectLoad(gen, (ASTNode*)node, addr);
}

// An inline function call is an InlineCallASTNode containing a
// CompoundStatementASTNode as its inlined node.  If the ret_value node
// is non-NULL it refers to the variable that will contain the
// result of the call.
static IRNode* GenerateInlineCall(Generator* gen, InlineCallASTNode* node) {
  extern void GenerateStatement(Generator* gen, ASTNode* node);
  IRNode* destination = NULL;
  // Like an out-of-line call (see the capturev path in GenerateFunctionCall), a
  // vector returned in SIMD registers is constructed into the enclosing
  // initializer's destination, and ExpressionConstructsAggregateInPlace tells
  // the initializer not to copy it again.
  if (gen->current_struct_address != NULL &&
      (TypeReturnedThroughHiddenPointer(node->base.type) ||
       TypeReturnedInAArch64IntegerRegisters(node->base.type) ||
       (TypeUsesNativeVectorABI(node->base.type) &&
        !ExpressionReturnsReference(&node->base)))) {
    destination = gen->current_struct_address;
    // The inlined body owns its own return temporary. Do not let calls or
    // compound literals inside it mistake the enclosing initializer's
    // destination for their destination.
    gen->current_struct_address = NULL;
  }
  IRNode* ctor_this = NULL;
  IRNode* saved_struct_address = gen->current_struct_address;
  if (ASTIsInlinedConstructor(&node->base) &&
      gen->current_struct_address != NULL) {
    ctor_this = FreshCallAddress(gen, gen->current_struct_address);
    gen->current_struct_address = NULL;
  }
  IRNode* saved_ctor_this = gen->inlined_constructor_this;
  gen->inlined_constructor_this = ctor_this;
  SourceLocation caller_location = gen->last_emitted_location;
  GenerateStatement(gen, node->inlined);
  gen->inlined_constructor_this = saved_ctor_this;
  if (caller_location != 0 && gen->last_emitted_location != caller_location) {
    // Code following the inlined body belongs to the caller's statement.
    GeneratorEmit(gen, NewIRLocation(caller_location));
    gen->last_emitted_location = caller_location;
  }
  if (ctor_this != NULL) {
    gen->current_struct_address = saved_struct_address;
  }
  IRNode* result = NULL;
  if (node->ret_value != NULL) {
    result = GenerateExpression(gen, node->ret_value);
  } else {
    // No return value, return a zero constant.
    result = GeneratorGetIntConstant(gen, NULL, 0);
  }
  if (destination != NULL) {
    IRNode* source = GeneratorEmit(gen, NewIR1(IR_OP(addressof), result));
    CheckForVarUse(source, node->ret_value);
    IRNode* copy = GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), destination, source,
                    GeneratorGetIntConstant(gen, NULL, node->base.type->size)));
    CheckForVarDef(copy, &node->base);
    gen->current_struct_address = destination;
  }
  if (ExpressionReturnsReference((ASTNode*)node) &&
      (node->base.flags & kASTNeedAddress) == 0 &&
      !TypeIsStructOrUnion(node->base.type) &&
      !TypeIsArray(node->base.type) &&
      !TypeIsMemberPointerAggregate(node->base.type) &&
      !TypeIsFunction(node->base.type)) {
    IROpcode load = GetLoadOpcodeForType(node->base.type);
    return IRSetType(GeneratorEmit(gen, NewIR1(load, result)),
                     node->base.type);
  }
  return result;
}

// The address of `sub`, which carries kASTNeedAddress, as a `pointer_type`
// value.  `owner` is the expression the address is computed for.
static IRNode* GenerateOperandAddress(Generator* gen, ASTNode* owner,
                                      ASTNode* sub, TypeRecord* pointer_type) {
  IRNode* expr = GenerateExpression(gen, sub);
  bool sub_returns_reference = ExpressionReturnsReference(sub);
  if (sub->op == AST_OP(compound_literal)) {
    IRSetType(expr, pointer_type);
    return expr;
  }
  if (sub->op == AST_OP(dot) ||
      sub->op == AST_OP(arrow) ||
      sub->op == AST_OP(subscript) ||
      sub->op == AST_OP(contents)) {
    IRSetType(expr, pointer_type);
    return expr;
  }
  if (sub_returns_reference || TypeIsReference(sub->type) ||
      (sub->op == AST_OP(identifier) &&
       TypeIsReference(((IdentifierASTNode*)sub)->symbol->type))) {
    IRSetType(expr, pointer_type);
    return expr;
  }
  if (sub->op == AST_OP(identifier) &&
      (TypeIsVLAObject(((IdentifierASTNode*)sub)->symbol->type) ||
       SymbolNeedsDynamicStackAllocation(
           ((IdentifierASTNode*)sub)->symbol))) {
    IRSetType(expr, pointer_type);
    return expr;
  }
  if (TypeIsFunction(sub->type)) {
    IRSetType(expr, pointer_type);
    return expr;
  }
  IRNode* result = GeneratorEmit(gen, NewIR1(IR_OP(addressof), expr));
  CheckForVarDef(result, owner);
  IRSetType(result, pointer_type);
  if (sub->op == AST_OP(identifier)) {
    GenerateConstexprObjectMarker(gen, ((IdentifierASTNode*)sub)->symbol,
                                  result, owner->location);
  }
  return result;
}

static IRNode* GenerateAddressOf(Generator* gen, UnaryASTNode* node) {
  // The sub node has the kASTNeedAddress flag set so generating code for
  // it will calculate its address.
  return GenerateOperandAddress(gen, &node->base, node->sub, node->base.type);
}

// The operand's bytes read as the target type.  A class result is, like any
// class value here, the address of its bytes.
static IRNode* GenerateBitCast(Generator* gen, CastASTNode* node) {
  TypeRecord* to = node->base.type;
  if (gen->for_constant_evaluation &&
      (!CXXTypeBitCastableInConstantExpression(to) ||
       !CXXTypeBitCastableInConstantExpression(node->expr->type))) {
    GenerateConstexprLifetimeMarker(
        gen, ConstexprMarkerNullAddress(gen),
        CONSTEXPR_PCODE_BIT_CAST_FORBIDDEN_MARKER, 0, node->base.location);
  }
  IRNode* address = GenerateOperandAddress(gen, &node->base, node->expr,
                                           NewPointerTo(kQualPlain, to));
  if ((node->base.flags & kASTNeedAddress) != 0 ||
      TypeIsStructOrUnion(to) || TypeIsMemberPointerAggregate(to)) {
    return address;
  }
  return EmitObjectLoad(gen, &node->base, address);
}

static IRNode* GenerateMemberReference(Generator* gen, BinaryASTNode* node) {
  if (node->left != NULL &&
      (node->left->op == AST_OP(dot) ||
       node->left->op == AST_OP(arrow)) &&
      gen->func != NULL && TypeIsFunction(gen->func) &&
      gen->func->info.function.cxx_member_owner != NULL) {
    BinaryASTNode* receiver_access = (BinaryASTNode*)node->left;
    if (receiver_access->right != NULL &&
        receiver_access->right->op == AST_OP(string)) {
      ConstantASTNode* unresolved =
          (ConstantASTNode*)receiver_access->right;
      StructMember* resolved = FindStructMember(
          gen->func->info.function.cxx_member_owner,
          unresolved->value.string);
      if (resolved != NULL && resolved->symbol != NULL) {
        ASTNode* old_member = receiver_access->right;
        receiver_access->right =
            NewStructMemberASTNode(resolved, old_member->location);
        receiver_access->right->parent = &receiver_access->base;
        receiver_access->right->child_id = 1;
        ASTNodeDelete(old_member);
      }
    }
    if (receiver_access->right != NULL &&
        receiver_access->right->op == AST_OP(structmember)) {
      StructMemberASTNode* receiver_member =
          (StructMemberASTNode*)receiver_access->right;
      if (receiver_member->member != NULL &&
          receiver_member->member->symbol == NULL) {
        StructMember* rebound =
            receiver_member->member->symbol != NULL
                ? FindStructMember(
                      gen->func->info.function.cxx_member_owner,
                      &receiver_member->member->symbol->name)
                : NULL;
        if (receiver_member->member->symbol != NULL) {
          for (size_t i = 0;
               i <
               gen->func->info.function.cxx_member_owner->members.length;
               i++) {
            StructMember* candidate =
                gen->func->info.function.cxx_member_owner->members.value.p[i];
            if (candidate != NULL && candidate->symbol != NULL &&
                StringEqualString(
                    &candidate->symbol->name,
                    &receiver_member->member->symbol->name)) {
              if (!TypeContainsTemplateParameter(candidate->symbol->type)) {
                rebound = candidate;
                break;
              }
            }
          }
        }
        if (rebound == NULL &&
            receiver_member->member->index <
                gen->func->info.function.cxx_member_owner->members.length) {
          rebound =
              gen->func->info.function.cxx_member_owner->members.value.p[
                  receiver_member->member->index];
        }
        if (rebound != NULL && rebound->symbol != NULL &&
            rebound->is_static == receiver_member->member->is_static &&
            rebound->is_member_function ==
                receiver_member->member->is_member_function) {
          StructMemberASTNodeSetMember(receiver_member, rebound);
          ASTNodeSetType(node->left, rebound->symbol->type);
        }
      }
    }
  }
  if (node->right != NULL && node->right->op == AST_OP(string) &&
      node->left != NULL) {
    TypeRecord* receiver_type = node->left->type;
    while (receiver_type != NULL &&
           (TypeIsPointer(receiver_type) || TypeIsReference(receiver_type))) {
      receiver_type = receiver_type->next;
    }
    if (receiver_type != NULL && TypeIsStructOrUnion(receiver_type) &&
        receiver_type->info.struct_info != NULL) {
      ConstantASTNode* unresolved = (ConstantASTNode*)node->right;
      StructMember* resolved = FindStructMember(
          receiver_type->info.struct_info, unresolved->value.string);
      if (resolved != NULL && resolved->symbol != NULL) {
        ASTNode* old_member = node->right;
        node->right =
            NewStructMemberASTNode(resolved, old_member->location);
        node->right->parent = &node->base;
        node->right->child_id = 1;
        ASTNodeDelete(old_member);
      }
    }
  }
  StructMemberASTNode* member = (StructMemberASTNode*)node->right;
  if (member != NULL && member->base.op == AST_OP(structmember) &&
      member->member != NULL && member->member->symbol == NULL &&
      node->left != NULL) {
    TypeRecord* receiver_type = node->left->type;
    while (receiver_type != NULL &&
           (TypeIsPointer(receiver_type) || TypeIsReference(receiver_type))) {
      receiver_type = receiver_type->next;
    }
    if (receiver_type != NULL && TypeIsStructOrUnion(receiver_type) &&
        receiver_type->info.struct_info != NULL) {
      Struct* receiver_owner = receiver_type->info.struct_info;
      if (receiver_owner->lexical_parent != NULL &&
          receiver_owner->tag_name != NULL && gen->func != NULL &&
          TypeIsFunction(gen->func) &&
          gen->func->info.function.cxx_member_owner != NULL) {
        StructMember* nested = FindStructMember(
            gen->func->info.function.cxx_member_owner,
            receiver_owner->tag_name);
        if (nested != NULL && nested->symbol != NULL &&
            TypeIsStructOrUnion(nested->symbol->type) &&
            nested->symbol->type->info.struct_info != NULL) {
          receiver_owner = nested->symbol->type->info.struct_info;
        }
      }
      StructMember* rebound =
          member->member->symbol != NULL
              ? FindStructMember(receiver_owner,
                                 &member->member->symbol->name)
              : NULL;
      if (rebound == NULL) {
        for (size_t i = 0; i < receiver_owner->members.length; i++) {
          StructMember* candidate = receiver_owner->members.value.p[i];
          if (candidate != NULL && candidate->symbol != NULL &&
              candidate->index == member->member->index &&
              candidate->is_static == member->member->is_static &&
              candidate->is_member_function ==
                  member->member->is_member_function) {
            rebound = candidate;
            break;
          }
        }
      }
      if (rebound == NULL && !member->member->is_static &&
          !member->member->is_member_function) {
        for (size_t i = 0; i < receiver_owner->members.length; i++) {
          StructMember* candidate = receiver_owner->members.value.p[i];
          if (candidate != NULL && candidate->symbol != NULL &&
              !candidate->is_static && !candidate->is_member_function &&
              candidate->byte_offset == member->member->byte_offset) {
            rebound = candidate;
            break;
          }
        }
      }
      if (rebound == NULL &&
          member->member->index < receiver_owner->members.length) {
        rebound =
            receiver_owner->members.value.p[member->member->index];
      }
      if (rebound != NULL && rebound->symbol != NULL &&
          rebound->is_static == member->member->is_static &&
          rebound->is_member_function == member->member->is_member_function) {
        StructMemberASTNodeSetMember(member, rebound);
        ASTNodeSetType(&member->base, rebound->symbol->type);
        ASTNodeSetType(&node->base, rebound->symbol->type);
      }
    }
  }
  if (member != NULL && member->base.op == AST_OP(structmember) &&
      member->member != NULL &&
      member->member->symbol == NULL && gen->func != NULL &&
      TypeIsFunction(gen->func) &&
      gen->func->info.function.cxx_member_owner != NULL &&
      member->member->index <
          gen->func->info.function.cxx_member_owner->members.length) {
    StructMember* rebound =
        gen->func->info.function.cxx_member_owner->members.value.p[
            member->member->index];
    if (rebound != NULL && rebound->symbol != NULL &&
        rebound->is_static == member->member->is_static &&
        rebound->is_member_function == member->member->is_member_function) {
      StructMemberASTNodeSetMember(member, rebound);
      ASTNodeSetType(&member->base, rebound->symbol->type);
      ASTNodeSetType(&node->base, rebound->symbol->type);
    }
  }
  if (member != NULL && member->base.op == AST_OP(structmember) &&
      member->member != NULL && member->member->symbol != NULL &&
      node->base.type == NULL) {
    // A by-value lambda capture rewritten to `this->field` can reach code
    // generation before semantic analysis has copied the captured type onto
    // the field.  The captured variable still has it.
    Symbol* field = member->member->symbol;
    TypeRecord* recovered = field->type;
    if (recovered == NULL &&
        SymbolExtraOf(field)->lambda_capture_source != NULL) {
      recovered = SymbolExtraOf(field)->lambda_capture_source->type;
      if (recovered != NULL && TypeIsReference(recovered)) {
        recovered = recovered->next;
      }
      if (recovered != NULL && field->lambda_capture_by_reference) {
        recovered = NewPointerTo(kQualPlain, TypeRecordCopy(recovered));
      }
    }
    if (recovered != NULL) {
      if (field->type == NULL) {
        field->type = TypeRecordCopy(recovered);
      }
      ASTNodeSetType(&node->base, recovered);
      ASTNodeSetType(&member->base, recovered);
    }
  }
  if (member == NULL || member->base.op != AST_OP(structmember) ||
      member->member == NULL || member->member->symbol == NULL) {
    // Unresolved or ill-formed member access (e.g. an undeclared name rewritten
    // as a closure-member lookup).  Speculative constexpr lowering must not
    // crash; fail the fold instead.
    if (compiler->constexpr_codegen_recover) {
      longjmp(compiler->constexpr_codegen_abort, 1);
    }
    return GeneratorGetIntConstant(gen, node->base.type, 0);
  }
  if (!gen->for_constant_evaluation && member->member->is_member_function) {
    CompilerMarkFunctionReferenced(member->member->symbol);
  }
  if (member->member->is_static) {
    Symbol* symbol = member->member->symbol;
    // The object expression is evaluated even though its value is not used
    // (`next().count`).
    if (node->left != NULL && node->left->op != AST_OP(identifier)) {
      GenerateExpression(gen, node->left);
    }
    IRNode* var_ref = GeneratorGetVariable(gen, symbol);
    // `obj.f` naming a static member function is the function's address.
    if ((node->base.flags & kASTNeedAddress) != 0 ||
        TypeIsFunction(symbol->type)) {
      return var_ref;
    }
    if (TypeIsArray(symbol->type) || TypeIsVector(symbol->type) ||
        TypeIsStructOrUnion(symbol->type) ||
        TypeUsesLongDoubleRepresentation(symbol->type) ||
        TypeIsInt128(symbol->type) ||
        TypeIsMemberPointerAggregate(symbol->type)) {
      IRSetType(var_ref, node->base.type);
      return var_ref;
    }
    if (TypeIsAtomic(node->base.type)) {
      symbol->flags.address_taken = true;
    }
    IRNode* load = EmitObjectLoad(gen, (ASTNode*)node, var_ref);
    if (!TypeIsAtomic(node->base.type)) {
      IRSetVarUse(load, symbol);
    }
    return load;
  }

  // Address of struct or pointer.
  IRNode* addr = GenerateExpression(gen, node->left);

  // Member, containing information on the location inside the struct.

  addr = GeneratorEmit(
      gen,
      NewIR2(IR_OP(adda), addr,
             GeneratorGetIntConstant(gen, NULL, member->byte_offset)));
  IRSetType(addr, NewPointerTo(kQualPlain, node->base.type));
  TypeRecord* receiver_type = node->left->type;
  while (receiver_type != NULL &&
         (TypeIsPointer(receiver_type) || TypeIsReference(receiver_type))) {
    receiver_type = receiver_type->next;
  }
  if (receiver_type != NULL && TypeIsStructOrUnion(receiver_type) &&
      receiver_type->info.struct_info != NULL &&
      receiver_type->info.struct_info->is_union) {
    GenerateConstexprLifetimeMarker(
        gen, addr, CONSTEXPR_PCODE_UNION_MEMBER_ADDRESS_MARKER,
        member->member->index + 1,
        node->base.location);
  }

  TypeRecord* member_decl_type = member->member->symbol->type;
  if (!member->member->is_member_function && TypeIsReference(member_decl_type)) {
    // Reference data member: the slot at `addr` holds a pointer to the referent.
    // A constructor member-initializer target (its enclosing assign carries
    // kASTCXXMemberInitializer and this access is that assign's left operand)
    // BINDS the reference, so hand back the slot for the caller to store the
    // referent address into.  Any other use dereferences the slot to reach the
    // referent, matching how a reference *variable* is loaded.
    ASTNode* parent = node->base.parent;
    bool bind_target = parent != NULL &&
                       (parent->flags & kASTCXXMemberInitializer) != 0 &&
                       node->base.child_id == 0;
    if (bind_target) {
      return addr;
    }
    TypeRecord* referent = member_decl_type->next;
    IRNode* ref_addr =
        IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(loada), addr)),
                  NewPointerTo(kQualPlain, referent));
    if ((node->base.flags & kASTNeedAddress) != 0 || TypeIsArray(referent) ||
        TypeIsFunction(referent) || TypeIsVector(referent) ||
        TypeIsStructOrUnion(referent) ||
        TypeIsMemberPointerAggregate(referent)) {
      return ref_addr;
    }
    IROpcode load_op = GetLoadOpcodeForType(referent);
    IRNode* load =
        IRSetType(GeneratorEmit(gen, NewIR1(load_op, ref_addr)), referent);
    CheckForVarUse(load, (ASTNode*)node);
    return load;
  }

  if ((node->base.flags & kASTNeedAddress) != 0) {
    // Only address needed.
    return addr;
  }

  // For a bitfield we need to load the word, shift it right to the LSB and then
  // either sign extend or mask it.
  if (StructMemberIsBitField(member->member)) {
    TypeRecord* word_ty = BitfieldWordType(member->member);
    IROpcode load_op = BitfieldLoadOpcode(member->member);
    IRNode* load =
        IRSetType(GeneratorEmit(gen, NewIR1(load_op, addr)), word_ty);
    return LoadBitfield(gen, load, node);
  } else {
    // Need value, load it.
    // Unless it's an array or struct/union.
    if (TypeIsArray(member->member->symbol->type) ||
        TypeIsVector(member->member->symbol->type) ||
        TypeIsStructOrUnion(member->member->symbol->type) ||
        TypeUsesLongDoubleRepresentation(member->member->symbol->type) ||
        TypeIsInt128(member->member->symbol->type) ||
        TypeIsMemberPointerAggregate(member->member->symbol->type)) {
      IRSetType(addr, node->base.type);
      return addr;
    }
    IRNode* load = EmitObjectLoad(gen, (ASTNode*)node, addr);
    if (!TypeIsAtomic(node->base.type)) {
      CheckForVarUse(load, (ASTNode*)node);
    }
    return load;
  }
}

static IRNode* GenerateBooleanValue(Generator* gen, IRNode* value) {
  if (TypeIsBool(value->type)) {
    return value;
  }
  IRNode* input =
      value->inputs.length != 0 ? value->inputs.value.p[0] : NULL;
  if (value->opcode == IR_OP(zeroextendi) && input != NULL &&
      TypeIsBool(input->type)) {
    return input;
  }
  TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
  if (IRIsConst(value)) {
    bool truth = TypeIsFloatingPoint(value->type)
                     ? ((IRConstant*)value)->value.fvalue != 0.0
                     : IRIntConstValue(value) != 0;
    return GeneratorGetIntConstant(gen, bool_type, truth ? 1 : 0);
  }
  IROpcode opcode = IR_OP(cmpnei);
  IRNode* zero = NULL;
  if (TypeUsesLongDoubleRepresentation(value->type)) {
    IRNode* ld_zero = GenerateLongDoubleConstant(gen, value->type, 0.0);
    IRNode* cmp =
        LongDoubleCompareValues(gen, value, ld_zero, value->type);
    return IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(cmpnei), cmp,
                                  GeneratorGetIntConstant(gen, cmp->type, 0))),
        bool_type);
  }
  if (TypeUsesFloat32Representation(value->type)) {
    opcode = IR_OP(cmpnef);
    zero = GeneratorGetFloatingPointConstant(gen, value->type, 0.0);
  } else if (TypeUsesFloat64Representation(value->type)) {
    opcode = IR_OP(cmpned);
    zero = GeneratorGetFloatingPointConstant(gen, value->type, 0.0);
  } else {
    if (TypeIsPointerOrArray(value->type) || TypeIsFunction(value->type) ||
        TypeIsReference(value->type)) {
      opcode = IR_OP(cmpnea);
    }
    zero = GeneratorGetIntConstant(gen, value->type, 0);
  }
  return IRSetType(GeneratorEmit(gen, NewIR2(opcode, value, zero)), bool_type);
}

// Strip casts, i2b, and integer promotions (s2i/…) so range folding can match
// `addr >= lo && addr <= hi` after the usual conversions have been inserted.
static ASTNode* ASTStripCasts(ASTNode* node) {
  while (node != NULL) {
    if (node->op == AST_OP(cast)) {
      node = ((CastASTNode*)node)->expr;
      continue;
    }
    if (node->op == AST_OP(i2b) || node->op == AST_OP(s2i) ||
        node->op == AST_OP(c2i) || node->op == AST_OP(i2s) ||
        node->op == AST_OP(s2c) || node->op == AST_OP(l2i) ||
        node->op == AST_OP(i2l) || node->op == AST_OP(ll2i) ||
        node->op == AST_OP(i2ll)) {
      node = ((UnaryASTNode*)node)->sub;
      continue;
    }
    break;
  }
  return node;
}

static bool ASTSameComparedValue(ASTNode* a, ASTNode* b) {
  if (a == NULL || b == NULL) {
    return false;
  }
  if (a == b) {
    return a->type == NULL || !TypeIsVolatile(a->type);
  }
  if (a->type != NULL && b->type != NULL &&
      (a->type->size != b->type->size ||
       TypeIsUnsigned(a->type) != TypeIsUnsigned(b->type))) {
    return false;
  }
  if (a->op == AST_OP(identifier) && b->op == AST_OP(identifier)) {
    Symbol* sa = ((IdentifierASTNode*)a)->symbol;
    Symbol* sb = ((IdentifierASTNode*)b)->symbol;
    return sa == sb && sa != NULL &&
           (sa->type == NULL || !TypeIsVolatile(sa->type));
  }
  if (a->op == b->op &&
      (a->op == AST_OP(cast) || a->op == AST_OP(c2i) || a->op == AST_OP(i2c) ||
       a->op == AST_OP(s2i) || a->op == AST_OP(i2s) || a->op == AST_OP(c2s) ||
       a->op == AST_OP(s2c) || a->op == AST_OP(l2i) || a->op == AST_OP(i2l) ||
       a->op == AST_OP(ll2i) || a->op == AST_OP(i2ll))) {
    return ASTSameComparedValue(((UnaryASTNode*)a)->sub,
                                ((UnaryASTNode*)b)->sub);
  }
  return false;
}

static bool ASTIsRelationalOp(ASTOpcode op) {
  return op == AST_OP(less) || op == AST_OP(lesseq) || op == AST_OP(greater) ||
         op == AST_OP(greatereq);
}

static ASTOpcode ASTFlipRelationalOp(ASTOpcode op) {
  switch (op) {
    case AST_OP(less):
      return AST_OP(greater);
    case AST_OP(lesseq):
      return AST_OP(greatereq);
    case AST_OP(greater):
      return AST_OP(less);
    case AST_OP(greatereq):
      return AST_OP(lesseq);
    default:
      return op;
  }
}

// Integer promotions wrap literals in cast nodes; peel those so a relational
// against `0xfc00` still looks like a constant compare.
static bool ASTIsIntConstantExpr(ASTNode* node, int64_t* constant) {
  node = ASTStripCasts(node);
  if (node == NULL || !ASTNodeIsIntConstant(node)) {
    return false;
  }
  if (constant != NULL) {
    *constant = ASTNodeConstantValue(node);
  }
  return true;
}

// Match `value RELOP const` or `const RELOP value`, normalizing the constant
// onto the right-hand side.
static bool MatchRelationalAgainstConstant(ASTNode* node, ASTNode** value,
                                           ASTOpcode* op, int64_t* constant) {
  node = ASTStripCasts(node);
  if (node == NULL || !ASTIsRelationalOp(node->op)) {
    return false;
  }
  BinaryASTNode* bin = (BinaryASTNode*)node;
  int64_t cst = 0;
  if (ASTIsIntConstantExpr(bin->right, &cst) &&
      !ASTIsIntConstantExpr(bin->left, NULL)) {
    *value = bin->left;
    *op = node->op;
    *constant = cst;
    return true;
  }
  if (ASTIsIntConstantExpr(bin->left, &cst) &&
      !ASTIsIntConstantExpr(bin->right, NULL)) {
    *value = bin->right;
    *op = ASTFlipRelationalOp(node->op);
    *constant = cst;
    return true;
  }
  return false;
}

// Flatten a tree of `&&` into leaf operands (order preserved).
static void CollectLogAndLeaves(ASTNode* node, ASTNode** leaves, int* count,
                                int max_leaves) {
  node = ASTStripCasts(node);
  if (node == NULL || *count >= max_leaves) {
    return;
  }
  if (node->op == AST_OP(logand)) {
    BinaryASTNode* bin = (BinaryASTNode*)node;
    CollectLogAndLeaves(bin->left, leaves, count, max_leaves);
    CollectLogAndLeaves(bin->right, leaves, count, max_leaves);
    return;
  }
  leaves[(*count)++] = node;
}

static bool ApplyRelationalBound(ASTOpcode op, int64_t cst, bool* has_lo,
                                  bool* has_hi, int64_t* lo, int64_t* hi) {
  switch (op) {
    case AST_OP(greatereq):
      if (*has_lo) {
        return false;
      }
      *has_lo = true;
      *lo = cst;
      return true;
    case AST_OP(greater):
      if (*has_lo || cst == INT64_MAX) {
        return false;
      }
      *has_lo = true;
      *lo = cst + 1;
      return true;
    case AST_OP(lesseq):
      if (*has_hi) {
        return false;
      }
      *has_hi = true;
      *hi = cst;
      return true;
    case AST_OP(less):
      if (*has_hi || cst == INT64_MIN) {
        return false;
      }
      *has_hi = true;
      *hi = cst - 1;
      return true;
    default:
      return false;
  }
}

static IRNode* EmitUnsignedRangeCompare(Generator* gen, ASTNode* value_ast,
                                        ASTNode* result_ast, int64_t lo,
                                        uint64_t span) {
  TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
  IRNode* value = GenerateExpression(gen, value_ast);
  TypeRecord* cmp_type =
      (value->type != NULL && value->type->size > 4)
          ? NewTypeRecordWithSize(kTypeLongLong | kTypeUnsigned, kQualPlain)
          : NewTypeRecordWithSize(kTypeInt | kTypeUnsigned, kQualPlain);
  if (value->type != NULL && value->type->size < cmp_type->size) {
    int diff_bits = (cmp_type->size - value->type->size) * 8;
    IROpcode ext_op =
        TypeIsUnsigned(value->type) ? IR_OP(zeroextendi) : IR_OP(signextendi);
    value = IRSetType(
        GeneratorEmit(gen, NewIR2(ext_op, value,
                                  GeneratorGetIntConstant(gen, cmp_type,
                                                          diff_bits))),
        cmp_type);
  } else if (value->type == NULL || !TypeIsUnsigned(value->type) ||
             value->type->size != cmp_type->size) {
    // Emit an explicit cast rather than mutating value->type in place so
    // GVN/memopt/SSA never conflate the signed source with the unsigned view.
    value = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(cast), value)), cmp_type);
  }
  IRNode* diff = value;
  if (lo != 0) {
    IRNode* lo_node = GeneratorGetIntConstant(gen, cmp_type, lo);
    diff = IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(subi), value, lo_node)),
                     cmp_type);
  }
  IRNode* span_node = GeneratorGetIntConstant(gen, cmp_type, (int64_t)span);
  IRNode* cmp =
      IRSetType(GeneratorEmit(gen, NewIR2(IR_OP(cmplei), diff, span_node)),
                bool_type);
  if (result_ast != NULL && !TypeIsBool(result_ast->type)) {
    return GenerateZeroExtend(gen, result_ast, cmp);
  }
  return cmp;
}

// Analyze an `&&` chain for a foldable unsigned range.  On success fills the
// out-params; returns false when the pattern does not apply.  Range conjuncts
// must be contiguous so non-range conjuncts are never reordered past them
// (e.g. `i >= 0 && i < n && arr[i] == 0` must check the range before indexing).
static bool AnalyzeUnsignedRangeConjunction(
    ASTNode* node, ASTNode** range_value, int64_t* lo, uint64_t* span,
    ASTNode** before_leaves, int* before_count, ASTNode** after_leaves,
    int* after_count) {
  ASTNode* leaves[8];
  int leaf_count = 0;
  CollectLogAndLeaves(node, leaves, &leaf_count, 8);
  if (leaf_count < 2) {
    return false;
  }

  // Find a contiguous pair of relational bounds on the same pure value.
  for (int i = 0; i + 1 < leaf_count; i++) {
    ASTNode* v0 = NULL;
    ASTNode* v1 = NULL;
    ASTOpcode op0 = AST_OP(less);
    ASTOpcode op1 = AST_OP(less);
    int64_t c0 = 0;
    int64_t c1 = 0;
    if (!MatchRelationalAgainstConstant(leaves[i], &v0, &op0, &c0) ||
        !MatchRelationalAgainstConstant(leaves[i + 1], &v1, &op1, &c1)) {
      continue;
    }
    if (v0 == NULL || v1 == NULL || v0->type == NULL || v1->type == NULL ||
        !TypeIsIntegral(v0->type) || !TypeIsIntegral(v1->type) ||
        TypeIsVolatile(v0->type) || TypeIsVolatile(v1->type) ||
        TypeIsInt128(v0->type) || TypeIsBitInt(v0->type) ||
        v0->type->size > 8 || v0->type->size != v1->type->size ||
        TypeIsUnsigned(v0->type) != TypeIsUnsigned(v1->type) ||
        !ASTSameComparedValue(v0, v1)) {
      continue;
    }
    if (TypeIsUnsigned(v0->type) && (c0 < 0 || c1 < 0)) {
      continue;
    }
    bool has_lo = false;
    bool has_hi = false;
    int64_t lo_val = 0;
    int64_t hi_val = 0;
    if (!ApplyRelationalBound(op0, c0, &has_lo, &has_hi, &lo_val, &hi_val) ||
        !ApplyRelationalBound(op1, c1, &has_lo, &has_hi, &lo_val, &hi_val) ||
        !has_lo || !has_hi || lo_val > hi_val) {
      continue;
    }
    if (v0->type->size <= 4) {
      if (TypeIsUnsigned(v0->type)) {
        if (lo_val < 0 || hi_val > (int64_t)UINT32_MAX) {
          continue;
        }
      } else {
        if (lo_val < INT32_MIN || hi_val > INT32_MAX) {
          continue;
        }
      }
    }
    uint64_t span_val = (uint64_t)hi_val - (uint64_t)lo_val;
    if (v0->type->size <= 4 && span_val > UINT32_MAX) {
      continue;
    }
    int nb = 0;
    for (int j = 0; j < i; j++) {
      if (before_leaves != NULL && nb < 8) {
        before_leaves[nb] = leaves[j];
      }
      nb++;
    }
    int na = 0;
    for (int j = i + 2; j < leaf_count; j++) {
      if (after_leaves != NULL && na < 8) {
        after_leaves[na] = leaves[j];
      }
      na++;
    }
    if (range_value != NULL) {
      *range_value = v0;
    }
    if (lo != NULL) {
      *lo = lo_val;
    }
    if (span != NULL) {
      *span = span_val;
    }
    if (before_count != NULL) {
      *before_count = nb;
    }
    if (after_count != NULL) {
      *after_count = na;
    }
    return true;
  }
  return false;
}

bool ASTLogAndHasFoldableRange(ASTNode* cond) {
  if (!OptLevel1() || cond == NULL) {
    return false;
  }
  cond = ASTStripCasts(cond);
  if (cond->op != AST_OP(logand)) {
    return false;
  }
  return AnalyzeUnsignedRangeConjunction(cond, NULL, NULL, NULL, NULL, NULL,
                                         NULL, NULL);
}

// Fold `x >= lo && x <= hi` (and open/closed variants, possibly mixed with
// other `&&` conjuncts) into the unsigned range form `(x - lo) <= (hi - lo)`.
// This is the dominant check in BBC memory-mapped I/O paths.
static IRNode* TryFoldUnsignedRangeConjunction(Generator* gen,
                                               BinaryASTNode* node) {
  if (!OptLevel1() || node->base.op != AST_OP(logand)) {
    return NULL;
  }

  ASTNode* range_value = NULL;
  int64_t lo = 0;
  uint64_t span = 0;
  ASTNode* before_leaves[8];
  ASTNode* after_leaves[8];
  int before_count = 0;
  int after_count = 0;
  if (!AnalyzeUnsignedRangeConjunction((ASTNode*)node, &range_value, &lo, &span,
                                       before_leaves, &before_count,
                                       after_leaves, &after_count)) {
    return NULL;
  }

  // Pure range: emit directly without temporary or branches.
  if (before_count == 0 && after_count == 0) {
    return EmitUnsignedRangeCompare(gen, range_value, (ASTNode*)node, lo, span);
  }

  // Emit before_leaves && range_compare && after_leaves in original
  // left-to-right short-circuit order.
  TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
  Symbol* result = SyntaxNewTemporary(gen->syntax, bool_type);
  IRNode* result_var = GeneratorGetVariable(gen, result);
  IROpcode store_op = GetStoreOpcodeForType(bool_type);
  IRNode* end_label = NewIR(IR_OP(label));

  for (int i = 0; i < before_count; i++) {
    IRNode* cond = GenerateExpression(gen, before_leaves[i]);
    IRNode* cond_bool = GenerateBooleanValue(gen, cond);
    IRNode* store =
        GeneratorEmit(gen, NewIR2(store_op, result_var, cond_bool));
    IRSetType(store, bool_type);
    IRSetVarDef(store, result);
    GeneratorEmit(gen, NewIR2(IR_OP(bfalse), cond, end_label));
  }

  IRNode* range_cmp =
      EmitUnsignedRangeCompare(gen, range_value, NULL, lo, span);
  IRNode* range_store =
      GeneratorEmit(gen, NewIR2(store_op, result_var, range_cmp));
  IRSetType(range_store, bool_type);
  IRSetVarDef(range_store, result);
  if (after_count > 0) {
    GeneratorEmit(gen, NewIR2(IR_OP(bfalse), range_cmp, end_label));
  }

  for (int i = 0; i < after_count; i++) {
    IRNode* cond = GenerateExpression(gen, after_leaves[i]);
    IRNode* cond_bool = GenerateBooleanValue(gen, cond);
    IRNode* store =
        GeneratorEmit(gen, NewIR2(store_op, result_var, cond_bool));
    IRSetType(store, bool_type);
    IRSetVarDef(store, result);
    if (i + 1 < after_count) {
      GeneratorEmit(gen, NewIR2(IR_OP(bfalse), cond, end_label));
    }
  }

  GeneratorEmit(gen, end_label);
  IRNode* value = IRSetType(
      GeneratorEmit(gen, NewIR1(GetLoadOpcodeForType(bool_type), result_var)),
      bool_type);
  IRSetVarUse(value, result);
  if (!TypeIsBool(node->base.type)) {
    return GenerateZeroExtend(gen, (ASTNode*)node, value);
  }
  return value;
}

// True when `expr` is a tiny, pure, trap-free, memory-load-free scalar integer
// expression reading only local/parameter scalar variables and constants.
static bool ASTExprIsTinyPureRegisterOnly(ASTNode* expr, int* budget) {
  if (expr == NULL || *budget <= 0 || expr->type == NULL ||
      TypeIsVolatile(expr->type) || !TypeIsIntegral(expr->type) ||
      TypeIsInt128(expr->type) || TypeIsBitInt(expr->type) ||
      expr->type->size > 8 ||
      (expr->flags & (kASTNeedAddress | kASTTemporaryCleanupCall)) != 0) {
    return false;
  }
  (*budget)--;
  if (ASTNodeIsIntConstant(expr)) {
    return true;
  }
  switch (expr->op) {
    case AST_OP(identifier): {
      Symbol* sym = ((IdentifierASTNode*)expr)->symbol;
      return sym != NULL &&
             (sym->flags.is_local || sym->flags.is_argument) &&
             !StorageIs(sym->storage, STO(static)) && sym->type != NULL &&
             !TypeIsVolatile(sym->type) && TypeIsIntegral(sym->type) &&
             !TypeIsArray(sym->type) && !TypeIsFunction(sym->type) &&
             !TypeIsReference(sym->type) && sym->type->size <= 8;
    }
    case AST_OP(not):
    case AST_OP(onescomp):
    case AST_OP(uplus):
    case AST_OP(c2i):
    case AST_OP(c2s):
    case AST_OP(c2l):
    case AST_OP(c2ll):
    case AST_OP(c2b):
    case AST_OP(s2i):
    case AST_OP(s2c):
    case AST_OP(s2l):
    case AST_OP(s2ll):
    case AST_OP(s2b):
    case AST_OP(i2c):
    case AST_OP(i2s):
    case AST_OP(i2l):
    case AST_OP(i2ll):
    case AST_OP(i2b):
    case AST_OP(l2c):
    case AST_OP(l2s):
    case AST_OP(l2i):
    case AST_OP(l2ll):
    case AST_OP(l2b):
    case AST_OP(ll2c):
    case AST_OP(ll2s):
    case AST_OP(ll2i):
    case AST_OP(ll2l):
    case AST_OP(ll2b):
    case AST_OP(b2c):
    case AST_OP(b2s):
    case AST_OP(b2i):
    case AST_OP(b2l):
    case AST_OP(b2ll):
      return ASTExprIsTinyPureRegisterOnly(((UnaryASTNode*)expr)->sub, budget);
    case AST_OP(cast): {
      CastASTNode* cn = (CastASTNode*)expr;
      if (cn->kind == kCastDynamic || cn->kind == kCastBit ||
          TypeIsReference(cn->cast_type)) {
        return false;
      }
      return ASTExprIsTinyPureRegisterOnly(cn->expr, budget);
    }
    case AST_OP(and):
    case AST_OP(bitor):
    case AST_OP(exor):
    case AST_OP(logand):
    case AST_OP(logor):
    case AST_OP(equal):
    case AST_OP(noteq):
    case AST_OP(less):
    case AST_OP(lesseq):
    case AST_OP(greater):
    case AST_OP(greatereq): {
      BinaryASTNode* bn = (BinaryASTNode*)expr;
      return ASTExprIsTinyPureRegisterOnly(bn->left, budget) &&
             ASTExprIsTinyPureRegisterOnly(bn->right, budget);
    }
    case AST_OP(lshift):
    case AST_OP(rshiftl):
    case AST_OP(rshifta): {
      BinaryASTNode* bn = (BinaryASTNode*)expr;
      if (!ASTNodeIsIntConstant(bn->right) || bn->left == NULL ||
          bn->left->type == NULL) {
        return false;
      }
      int64_t sh = ((ConstantASTNode*)bn->right)->value.ivalue;
      int width = bn->left->type->size * 8;
      if (sh < 0 || sh >= width) {
        return false;
      }
      return ASTExprIsTinyPureRegisterOnly(bn->left, budget);
    }
    default:
      return false;
  }
}

static IRNode* GenerateLogicalOperation(Generator* gen, BinaryASTNode* node) {
 IRNode* folded_range = TryFoldUnsignedRangeConjunction(gen, node);
 if (folded_range != NULL) {
   return folded_range;
 }
 // If the left node is constant we can omit the comparison and branches.
 if (OptLevel1() && ASTNodeIsIntConstant(node->left)) {
   ConstantASTNode* c = (ConstantASTNode*)node->left;
   if (node->base.op == AST_OP(logand)) {
     if (c->value.ivalue == 0) {
       // Left of && is zero, no need to evaluate the right, result is
       // zero.
       return GeneratorGetIntConstant(gen, node->base.type, 0);
     }
     // Left of && is non-zero, result is the right.
     IRNode* result =
         GenerateBooleanValue(gen, GenerateExpression(gen, node->right));
     return TypeIsBool(node->base.type)
                ? result
                : GenerateZeroExtend(gen, (ASTNode*)node, result);
   }
   
   // Logical OR
   if (c->value.ivalue != 0) {
     // Left of || is non-zero, no need to evaluate the right, result is
     // left.
     return GeneratorGetIntConstant(gen, node->base.type, 1);
   }
   // Left of || is zero, result is the right.
   IRNode* result =
       GenerateBooleanValue(gen, GenerateExpression(gen, node->right));
   return TypeIsBool(node->base.type)
              ? result
              : GenerateZeroExtend(gen, (ASTNode*)node, result);
 }
 if (OptLevel2() && !gen->for_constant_evaluation &&
     (node->base.flags & kASTNeedAddress) == 0) {
   int budget = 8;
   if (ASTExprIsTinyPureRegisterOnly(node->right, &budget)) {
     TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
     IRNode* left_bool =
         GenerateBooleanValue(gen, GenerateExpression(gen, node->left));
     IRNode* right_bool =
         GenerateBooleanValue(gen, GenerateExpression(gen, node->right));
     IROpcode comb = node->base.op == AST_OP(logand) ? IR_OP(andi) : IR_OP(ori);
     IRNode* value =
         IRSetType(GeneratorEmit(gen, NewIR2(comb, left_bool, right_bool)),
                   bool_type);
     if (!TypeIsBool(node->base.type)) {
       return GenerateZeroExtend(gen, (ASTNode*)node, value);
     }
     return value;
   }
 }
 // Constexpr pcode evaluation spills boolean temps to the stack for && / ||.
 // That spill can overlap EH catch-binding storage and clobber the caught
 // object before the short-circuit RHS is evaluated (e.g.
 // `ex.error() == 23 && ex.what()[0] == 'b'`).  Use an IR tmp merge like
 // the conditional operator instead.
 if (gen->for_constant_evaluation) {
   TypeRecord* bool_type = NewTypeRecordWithSize(kTypeBool, kQualPlain);
   IRNode* short_label = NewIR(IR_OP(label));
   IRNode* end_label = NewIR(IR_OP(label));
   IRNode* tmp = GeneratorEmit(gen, NewIR(IR_OP(tmp)));
   IRSetType(tmp, bool_type);

   IRNode* left = GenerateExpression(gen, node->left);
   GeneratorEmit(gen, NewIR2(node->base.op == AST_OP(logand) ? IR_OP(bfalse)
                                                             : IR_OP(btrue),
                               left, short_label));

   IRNode* right =
       GenerateBooleanValue(gen, GenerateExpression(gen, node->right));
   right = IRSetType(GeneratorEmit(gen, NewIR1(MoveToTmpOpcode(bool_type), right)),
                     bool_type);
   right->dest = tmp;
   GeneratorEmit(gen, NewIR1(IR_OP(bra), end_label));

   GeneratorEmit(gen, short_label);
   IRNode* short_value = GeneratorGetIntConstant(
       gen, bool_type, node->base.op == AST_OP(logand) ? 0 : 1);
   short_value =
       IRSetType(GeneratorEmit(gen, NewIR1(MoveToTmpOpcode(bool_type), short_value)),
                 bool_type);
   short_value->dest = tmp;

   GeneratorEmit(gen, end_label);
   if (!TypeIsBool(node->base.type)) {
     return GenerateZeroExtend(gen, (ASTNode*)node, tmp);
   }
   return tmp;
 }
 // Every logical expression must produce a value for its enclosing expression
 // or branch. Returning the right operand directly is invalid on a
 // short-circuit path because that operand was never evaluated; nested chains
 // would then consume an uninitialized value and could execute a skipped
 // dereference.
 //
 // Non-constant logical operation: short-circuit with a branch on the left
 // operand's truthiness, then merge through a register-promotable temporary.
 // Do not materialize left as a bool value — on the short-circuit path the
 // result is the constant 0 (&&) or 1 (||), and on the fall-through path it
 // is only bool(right).  Storing left_bool before the branch forced a cset
 // (or equivalent) even when the flags were only needed for the branch, which
 // showed up heavily in ChargeCycles/UpdatePace (`waiting = !i && (...)`).
 IRNode* short_label = NewIR(IR_OP(label));
 IRNode* end_label = NewIR(IR_OP(label));
 TypeRecord* bool_type =
     NewTypeRecordWithSize(kTypeBool, kQualPlain);
 Symbol* result = SyntaxNewTemporary(gen->syntax, bool_type);
 IRNode* result_var = GeneratorGetVariable(gen, result);
 IROpcode store_op = GetStoreOpcodeForType(bool_type);

 IRNode* left = GenerateExpression(gen, node->left);
 GeneratorEmit(gen, NewIR2(node->base.op == AST_OP(logand) ? IR_OP(bfalse)
                                                           : IR_OP(btrue),
                           left, short_label));

 IRNode* right =
     GenerateBooleanValue(gen, GenerateExpression(gen, node->right));
 IRNode* store = GeneratorEmit(gen, NewIR2(store_op, result_var, right));
 IRSetType(store, bool_type);
 IRSetVarDef(store, result);
 GeneratorEmit(gen, NewIR1(IR_OP(bra), end_label));

 GeneratorEmit(gen, short_label);
 IRNode* short_value = GeneratorGetIntConstant(
     gen, bool_type, node->base.op == AST_OP(logand) ? 0 : 1);
 store = GeneratorEmit(gen, NewIR2(store_op, result_var, short_value));
 IRSetType(store, bool_type);
 IRSetVarDef(store, result);

 GeneratorEmit(gen, end_label);
 IRNode* value = IRSetType(
     GeneratorEmit(gen, NewIR1(GetLoadOpcodeForType(bool_type), result_var)),
     bool_type);
 IRSetVarUse(value, result);
 if (!TypeIsBool(node->base.type)) {
   return GenerateZeroExtend(gen, (ASTNode*)node, value);
 }
 return value;
}

static bool TypeIsTernaryMemoryAggregate(TypeRecord* type) {
  return TypeIsStructOrUnion(type) || TypeIsVector(type) ||
         TypeUsesLongDoubleRepresentation(type) || TypeIsInt128(type) ||
         TypeIsMemberPointerAggregate(type);
}

static bool ExpressionIsConstructorCall(ASTNode* expr) {
  if (expr == NULL || expr->op != AST_OP(call)) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)expr;
  TypeRecord* callee_type = call->left != NULL ? call->left->type : NULL;
  if (call->left != NULL && call->left->op == AST_OP(identifier)) {
    callee_type = ((IdentifierASTNode*)call->left)->symbol->type;
  }
  if (TypeIsPointer(callee_type)) {
    callee_type = callee_type->next;
  }
  return TypeIsFunction(callee_type) &&
         callee_type->info.function.is_constructor;
}

// By-value calls, class-type ternaries, converting-constructor commas,
// compound literals, and spaceship results construct into
// current_struct_address when it is set.  The caller must not memcpy the
// result a second time (taking addressof of that pointer clobbered
// AArch64/RISC-V string/path results).
static bool ExpressionConstructsAggregateInPlace(ASTNode* expr) {
  if (expr == NULL || !TypeIsTernaryMemoryAggregate(expr->type)) {
    return false;
  }
  switch (expr->op) {
    case AST_OP(call):
    case AST_OP(inline_call):
      return expr->value_category == kValueCategoryPrvalue ||
             ExpressionIsConstructorCall(expr);
    case AST_OP(compound_literal):
      // GenerateCompoundLiteral builds only these in the destination; a
      // vector or array literal lives in its own object and is copied.
      return TypeIsStructOrUnion(expr->type) ||
             TypeIsMemberPointerAggregate(expr->type);
    case AST_OP(question):
      return expr->value_category == kValueCategoryPrvalue;
    case AST_OP(spaceship):
      return true;
    case AST_OP(comma): {
      BinaryASTNode* comma = (BinaryASTNode*)expr;
      return ExpressionIsConstructorCall(comma->left) ||
             ASTIsInlinedConstructor(comma->left) ||
             ExpressionConstructsAggregateInPlace(comma->right);
    }
    default:
      return false;
  }
}

static IRNode* AggregateValueAddress(Generator* gen, IRNode* value,
                                     ASTNode* expr, TypeRecord* type) {
  if (value == NULL) {
    return NULL;
  }
  if (value->opcode == IR_OP(addressof)) {
    return value;
  }
  if (ExpressionReturnsReference(expr) ||
      (TypeIsPointer(value->type) && value->type->next != NULL &&
       TypeIsTernaryMemoryAggregate(value->type->next))) {
    return value;
  }
  return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), value)),
                   NewPointerTo(kQualPlain, type));
}

static void CopyAggregateInto(Generator* gen, IRNode* dest_address,
                              IRNode* dest_object, IRNode* value,
                              ASTNode* expr, TypeRecord* type) {
  IRNode* src = AggregateValueAddress(gen, value, expr, type);
  if (src == NULL || dest_address == NULL) {
    return;
  }
  if (src == dest_address || value == dest_object || value == dest_address ||
      (src->opcode == IR_OP(addressof) &&
       src->inputs.value.p[0] == dest_object)) {
    return;
  }
  GeneratorEmit(gen,
                NewIR3(IR_OP(memcpy), dest_address, src,
                       GeneratorGetIntConstant(gen, NULL, type->size)));
}

// The condition of `?:` is never the object being initialized.  Leaving
// current_struct_address set lets a constructor inside an inlined condition
// write into the enclosing return slot or destination.
static IRNode* GenerateConditionalCondition(Generator* gen, ASTNode* cond) {
  IRNode* saved_struct_address = gen->current_struct_address;
  gen->current_struct_address = NULL;
  IRNode* result = GenerateExpression(gen, cond);
  gen->current_struct_address = saved_struct_address;
  return result;
}

static IRNode* GenerateConditionalExpression(Generator* gen,
                                             BinaryASTNode* node) {
  BinaryASTNode* colon = (BinaryASTNode*)node->right;
  if (node->left == NULL || colon == NULL ||
      colon->base.op != AST_OP(colon) || colon->left == NULL ||
      colon->right == NULL) {
    return GeneratorGetIntConstant(gen, node->base.type, 0);
  }

  // The complex and aggregate paths below write the result into
  // current_struct_address; the selected arm alone would not.
  bool fills_struct_address =
      gen->current_struct_address != NULL &&
      (TypeIsComplex(node->base.type) ||
       (TypeIsTernaryMemoryAggregate(node->base.type) &&
        node->base.value_category == kValueCategoryPrvalue));
  if (OptLevel1() && ASTNodeIsIntConstant(node->left) &&
      !fills_struct_address) {
    // Condition is constant.  Just return the selected arm.  A reference
    // result needs that arm's address; generating it as a value returns the
    // loaded object and the caller loads through the value.
    ConstantASTNode* c = (ConstantASTNode*)node->left;
    ASTNode* selected = c->value.ivalue != 0 ? colon->left : colon->right;
    if ((node->base.flags & kASTNeedAddress) != 0) {
      selected->flags |= kASTNeedAddress;
    }
    return GenerateExpression(gen, selected);
  }

  // Class, GNU-vector, and member-pointer results cannot be merged through a
  // scalar temporary.  Prvalue / converting-constructor arms construct into
  // the merge slot (current_struct_address).  A glvalue result is one of the
  // two objects ([expr.cond]): copying them into a temporary and returning
  // that slot makes `return cond ? typeid(T) : typeid(U)` bind a reference
  // to the copy, so `any::type()` is not `typeid(void)`.
  if (TypeIsTernaryMemoryAggregate(node->base.type) &&
      node->base.value_category == kValueCategoryPrvalue) {
    IRNode* saved_struct_address = gen->current_struct_address;
    IRNode* result_address = saved_struct_address;
    IRNode* result_object = result_address;
    if (result_address == NULL) {
      Symbol* temporary = SyntaxNewTemporary(gen->syntax, node->base.type);
      temporary->flags.address_taken = true;
      result_object = GeneratorGetVariable(gen, temporary);
      result_address = IRSetType(
          GeneratorEmit(gen, NewIR1(IR_OP(addressof), result_object)),
          NewPointerTo(kQualPlain, node->base.type));
    } else if (result_address->opcode == IR_OP(addressof)) {
      result_object = result_address->inputs.value.p[0];
    }
    IRNode* false_label = NewIR(IR_OP(label));
    IRNode* end_label = NewIR(IR_OP(label));
    IRNode* cond = GenerateConditionalCondition(gen, node->left);
    GeneratorEmit(gen, NewIR2(IR_OP(bfalse), cond, false_label));

    if (colon->left->op != AST_OP(throw)) {
      bool left_inplace = ExpressionConstructsAggregateInPlace(colon->left);
      gen->current_struct_address = left_inplace ? result_address : NULL;
      IRNode* left = GenerateExpression(gen, colon->left);
      if (!left_inplace) {
        CopyAggregateInto(gen, result_address, result_object, left,
                          colon->left, node->base.type);
      }
      GeneratorEmit(gen, NewIR1(IR_OP(bra), end_label));
    } else {
      GenerateExpression(gen, colon->left);
    }

    GeneratorEmit(gen, false_label);
    bool right_inplace = ExpressionConstructsAggregateInPlace(colon->right);
    gen->current_struct_address = right_inplace ? result_address : NULL;
    IRNode* right = GenerateExpression(gen, colon->right);
    if (!right_inplace) {
      CopyAggregateInto(gen, result_address, result_object, right,
                        colon->right, node->base.type);
    }
    GeneratorEmit(gen, end_label);

    gen->current_struct_address = saved_struct_address;
    return result_object;
  }

  if (TypeIsComplex(node->base.type)) {
    IRNode* result_address = gen->current_struct_address;
    IRNode* result = result_address;
    if (result_address == NULL) {
      result = NewComplexResult(gen, node->base.type, &result_address);
    }
    IRNode* false_label = NewIR(IR_OP(label));
    IRNode* end_label = NewIR(IR_OP(label));
    IRNode* cond = GenerateConditionalCondition(gen, node->left);
    GeneratorEmit(gen, NewIR2(IR_OP(bfalse), cond, false_label));

    IRNode* left = GenerateExpression(gen, colon->left);
    IRNode* left_address =
        ComplexObjectAddress(gen, left, colon->left->type);
    GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), result_address, left_address,
                    GeneratorGetIntConstant(gen, NULL, node->base.type->size)));
    GeneratorEmit(gen, NewIR1(IR_OP(bra), end_label));

    GeneratorEmit(gen, false_label);
    IRNode* right = GenerateExpression(gen, colon->right);
    IRNode* right_address =
        ComplexObjectAddress(gen, right, colon->right->type);
    GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), result_address, right_address,
                    GeneratorGetIntConstant(gen, NULL, node->base.type->size)));
    GeneratorEmit(gen, end_label);
    return result;
  }
  
  bool value_is_used = OptLevel0() || ASTNodeUsesValue(node->base.parent, &node->base);
  bool direct_struct_destination =
      gen->current_struct_address != NULL &&
      TypeIsStructOrUnion(node->base.type) &&
      (node->base.flags & kASTNeedAddress) == 0 &&
      node->base.value_category == kValueCategoryPrvalue;
  bool need_address = (node->base.flags & kASTNeedAddress) != 0 ||
                      direct_struct_destination ||
                      (TypeIsTernaryMemoryAggregate(node->base.type) &&
                       node->base.value_category != kValueCategoryPrvalue);

  if (OptLevel2() && !gen->for_constant_evaluation && value_is_used &&
      node->base.value_category == kValueCategoryPrvalue &&
      !need_address && !fills_struct_address && node->base.type != NULL &&
      TypeIsIntegral(node->base.type) && !TypeIsInt128(node->base.type) &&
      !TypeIsBitInt(node->base.type) && node->base.type->size <= 8 &&
      ASTNodeIsIntConstant(colon->left) && ASTNodeIsIntConstant(colon->right)) {
    int64_t c1 = ((ConstantASTNode*)colon->left)->value.ivalue;
    int64_t c0 = ((ConstantASTNode*)colon->right)->value.ivalue;
    int bits = TypeIsBool(node->base.type) ? 1 : node->base.type->size * 8;
    if (bits > 0 && bits < 64) {
      uint64_t mask = (UINT64_C(1) << bits) - 1;
      uint64_t u1 = (uint64_t)c1 & mask;
      uint64_t u0 = (uint64_t)c0 & mask;
      if (!TypeIsUnsigned(node->base.type) && !TypeIsBool(node->base.type)) {
        if ((u1 & (UINT64_C(1) << (bits - 1))) != 0) u1 |= ~mask;
        if ((u0 & (UINT64_C(1) << (bits - 1))) != 0) u0 |= ~mask;
      }
      c1 = (int64_t)u1;
      c0 = (int64_t)u0;
    }
    if (c1 == c0) {
      GenerateConditionalCondition(gen, node->left);
      return GeneratorGetIntConstant(gen, node->base.type, c1);
    }
    uint64_t pos_diff = (uint64_t)c1 - (uint64_t)c0;
    uint64_t neg_diff = (uint64_t)c0 - (uint64_t)c1;
    bool pos_pow2 = pos_diff > 0 && pos_diff <= (UINT64_C(1) << 62) &&
                    (pos_diff & (pos_diff - 1)) == 0;
    bool neg_pow2 = !pos_pow2 && neg_diff > 0 &&
                    neg_diff <= (UINT64_C(1) << 62) &&
                    (neg_diff & (neg_diff - 1)) == 0;
    if (pos_pow2 || neg_pow2) {
      IRNode* cond_bool =
          GenerateBooleanValue(gen, GenerateConditionalCondition(gen, node->left));
      if (neg_pow2) {
        cond_bool = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(noti), cond_bool)),
                              cond_bool->type);
      }
      IRNode* bit_val = TypeIsBool(node->base.type)
                            ? cond_bool
                            : GenerateZeroExtend(gen, (ASTNode*)node, cond_bool);
      uint64_t delta = pos_pow2 ? pos_diff : neg_diff;
      int64_t base_c = pos_pow2 ? c0 : c1;
      IRNode* scaled = bit_val;
      if (delta > 1) {
        int shift = 0;
        for (uint64_t tmp_d = delta; tmp_d > 1; tmp_d >>= 1) {
          shift++;
        }
        scaled = IRSetType(
            GeneratorEmit(
                gen, NewIR2(IR_OP(lsli), bit_val,
                            GeneratorGetIntConstant(gen, NULL, shift))),
            node->base.type);
      }
      if (base_c == 0) {
        return scaled;
      }
      return IRSetType(
          GeneratorEmit(
              gen, NewIR2(IR_OP(addi), scaled,
                          GeneratorGetIntConstant(gen, node->base.type, base_c))),
          node->base.type);
    }
  }

  // Non-constant condition, emit comparison and assignments to tmp.
  IRNode* false_label = NewIR(IR_OP(label));
  IRNode* end_label = NewIR(IR_OP(label));

  IRNode* tmp = NULL;
  IRNode* tmp_addr = NULL;
  TypeRecord* merge_type =
      need_address ? NewPointerTo(kQualPlain, node->base.type)
                   : node->base.type;
  bool use_ir_tmp =
      gen->for_constant_evaluation || TypeIsVoid(merge_type);
  // An ordinary integer, real floating or pointer result merges through a
  // local that is stored and loaded directly, never addressed, so it stays
  // eligible for a register.  Complex, long double, __int128 and aggregate
  // values move through memory and keep the addressed spill slot.
  bool register_mergeable =
      (TypeIsPointer(merge_type) ||
       (TypeIsPrimitive(merge_type) && !TypeIsComplex(merge_type) &&
        !TypeIsStructOrUnion(merge_type))) &&
      !TypeUsesLongDoubleRepresentation(merge_type) &&
      !TypeIsInt128(merge_type);
  Symbol* merge_symbol = NULL;
  IRNode* merge_var = NULL;
  if (value_is_used && !direct_struct_destination &&
      use_ir_tmp) {
    tmp = GeneratorEmit(gen, NewIR(IR_OP(tmp)));
    IRSetType(tmp, merge_type);
  } else if (value_is_used && !direct_struct_destination &&
             register_mergeable) {
    merge_symbol = SyntaxNewTemporary(gen->syntax, merge_type);
    merge_var = GeneratorGetVariable(gen, merge_symbol);
  }

  // GNU `cond ?: alt` evaluates cond once.  The true arm is a clone used only
  // for analysis; the runtime value is the condition evaluated here.
  bool gnu_omitted_middle =
      (colon->base.flags & kASTCompilerGeneratedGoto) != 0;
  IRNode* left = NULL;
  IRNode* cond = NULL;
  if (gnu_omitted_middle) {
    if (need_address) {
      colon->left->flags |= kASTNeedAddress;
    }
    left = GenerateExpression(gen, colon->left);
    cond = GenerateBooleanValue(gen, left);
  } else {
    cond = GenerateConditionalCondition(gen, node->left);
  }

  // Branch to false label.
  GeneratorEmit(gen, NewIR2(IR_OP(bfalse), cond, false_label));

  // Generate true branch.
  if (!gnu_omitted_middle) {
    if (need_address) {
      colon->left->flags |= kASTNeedAddress;
    }
    left = GenerateExpression(gen, colon->left);
  }
  if (value_is_used && !direct_struct_destination &&
      colon->left->op != AST_OP(throw)) {
    if (use_ir_tmp) {
      if (!IRIsExpression(left) || IRIsConstant(left) || IRIsVariable(left) ||
          left->opcode == IR_OP(addressof) ||
          left->opcode == IR_OP(literalref)) {
        IROpcode move_opcode =
            need_address ? IR_OP(mova) : MoveToTmpOpcode(colon->left->type);
        left = IRSetType(GeneratorEmit(gen, NewIR1(move_opcode, left)),
                         merge_type);
      }
      left->dest = tmp;
    } else if (merge_var != NULL) {
      IRNode* store = GeneratorEmit(
          gen, NewIR2(GetStoreOpcodeForType(merge_type), merge_var, left));
      IRSetVarDef(store, merge_symbol);
    } else {
      tmp_addr = GeneratorSpillValueToTemp(gen, left, merge_type);
    }
  }
  
  // Branch to end.
  if (colon->left->op != AST_OP(throw)) {
    GeneratorEmit(gen, NewIR1(IR_OP(bra), end_label));
  }

  // false_label:
  GeneratorEmit(gen, false_label);

  // Generate false branch,
  if (need_address) {
    colon->right->flags |= kASTNeedAddress;
  }
  IRNode* right = GenerateExpression(gen, colon->right);
  if (value_is_used && !direct_struct_destination &&
      colon->right->op != AST_OP(throw)) {
    if (use_ir_tmp) {
      if (!IRIsExpression(right) || IRIsConstant(right) ||
          IRIsVariable(right) || right->opcode == IR_OP(addressof) ||
          right->opcode == IR_OP(literalref)) {
        IROpcode move_opcode =
            need_address ? IR_OP(mova) : MoveToTmpOpcode(colon->left->type);
        right = IRSetType(GeneratorEmit(gen, NewIR1(move_opcode, right)),
                          merge_type);
      }
      right->dest = tmp;
    } else if (merge_var != NULL) {
      IRNode* store = GeneratorEmit(
          gen, NewIR2(GetStoreOpcodeForType(merge_type), merge_var, right));
      IRSetVarDef(store, merge_symbol);
    } else {
      if (tmp_addr == NULL) {
        tmp_addr = GeneratorSpillValueToTemp(gen, right, merge_type);
      } else {
        IRNode* right_addr =
            IRSetType(GeneratorEmit(
                          gen, NewIR1(IR_OP(addressof),
                                      tmp_addr->inputs.value.p[0])),
                      tmp_addr->type);
        GeneratorEmit(gen,
                      NewIR2(GetStoreOpcodeForType(merge_type), right_addr,
                             right));
      }
    }
  }
  // end_label:
  GeneratorEmit(gen, end_label);

  // If the value is used we return the temporary holding it.  Otherwise
  // the value will be ignored so we just return zero.
  if (direct_struct_destination) {
    return gen->current_struct_address;
  }
  if (merge_var != NULL) {
    IRNode* load = IRSetType(
        GeneratorEmit(gen,
                      NewIR1(GetLoadOpcodeForType(merge_type), merge_var)),
        merge_type);
    IRSetVarUse(load, merge_symbol);
    return load;
  }
  if (tmp_addr != NULL) {
    return GeneratorReloadSpilledValue(gen, tmp_addr, merge_type);
  }
  return value_is_used ? tmp :
      GeneratorGetIntConstant(gen, NULL, 0);
}

static IRNode* GenerateBuiltinVaStart(Generator* gen, VectorASTNode* node) {
  IRNode* ap = GenerateExpression(gen, node->children->value.p[0]);
  IRNode* arg = GenerateExpression(gen, node->children->value.p[1]);
  IRNode* result = GeneratorEmit(gen, NewIR2(IR_OP(builtin_va_start), ap, arg));
  CheckForVarDef(result, &node->base);
  return IRSetType(result, node->base.type);
}

static IRNode* GenerateBuiltinVaArg(Generator* gen, VectorASTNode* node) {
  IRNode* ap = GenerateExpression(gen, node->children->value.p[0]);
  IRNode* size = GeneratorEmit(
      gen, NewIntIRConstant(node->base.type, node->base.type->size));
  IRNode* result = GeneratorEmit(gen, NewIR2(IR_OP(builtin_va_arg), ap, size));
  CheckForVarDef(result, &node->base);
  IRSetType(result, node->base.type);
  if (TypeUsesLongDoubleRepresentation(node->base.type)) {
    // Backends lower this to the address of the 16-byte object.  Copy it
    // into a real temporary so later uses (assignment, helper calls) see
    // an object rather than a raw pointer value.
    Symbol* tmp = SyntaxNewTemporary(gen->syntax, node->base.type);
    tmp->flags.address_taken = true;
    IRNode* dest = GeneratorGetVariable(gen, tmp);
    IRNode* dest_addr = LongDoubleObjectAddress(gen, dest, node->base.type);
    GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), dest_addr, result,
                    GeneratorGetIntConstant(gen, NULL, node->base.type->size)));
    return dest;
  }
  return result;
}

static IRNode* GenerateBuiltinVaEnd(Generator* gen, VectorASTNode* node) {
  IRNode* ap = GenerateExpression(gen, node->children->value.p[0]);
  IRNode* result = GeneratorEmit(gen, NewIR1(IR_OP(builtin_va_end), ap));
  CheckForVarDef(result, &node->base);
  return IRSetType(result, node->base.type);
}

static IRNode* GenerateBuiltinVaCopy(Generator* gen, VectorASTNode* node) {
  IRNode* d = GenerateExpression(gen, node->children->value.p[0]);
  IRNode* s = GenerateExpression(gen, node->children->value.p[1]);
  IRNode* result = GeneratorEmit(gen, NewIR2(IR_OP(builtin_va_copy), d, s));
  CheckForVarDef(result, &node->base);
  return IRSetType(result, node->base.type);
}

static IRNode* GenerateBuiltinAtomic(Generator* gen, VectorASTNode* node,
                                     IROpcode opcode) {
  IRNode* result = NewIR(opcode);
  for (size_t i = 0; i < node->children->length; i++) {
    IRNode* child = GenerateExpression(gen, node->children->value.p[i]);
    bool is_order =
        (opcode == IR_OP(atomic_load) && i == 1) ||
        (opcode == IR_OP(atomic_store) && i == 2) ||
        ((opcode == IR_OP(atomic_fetch_add) ||
          opcode == IR_OP(atomic_fetch_sub) ||
          opcode == IR_OP(atomic_add_fetch) ||
          opcode == IR_OP(atomic_sub_fetch) ||
          opcode == IR_OP(atomic_exchange)) &&
         i == 2) ||
        (opcode == IR_OP(atomic_fence) && i == 0);
    if (is_order && !IRIsConst(child)) {
      TypeRecord* int_type =
          NewTypeRecordWithSize(kTypeInt, kQualPlain);
      child = GeneratorGetIntConstant(gen, int_type, 5);
    }
    IRAddInput(result, child, i == 0);
  }
  // The legacy __sync builtins do not carry an explicit memory order.  Their
  // contract is sequential consistency, so make that part of the shared IR
  // rather than asking each target to infer it from a missing operand.
  bool needs_default_order =
      (opcode == IR_OP(atomic_fence) && node->children->length == 0) ||
      ((opcode == IR_OP(atomic_fetch_add) ||
        opcode == IR_OP(atomic_fetch_sub) ||
        opcode == IR_OP(atomic_add_fetch) ||
        opcode == IR_OP(atomic_sub_fetch) ||
        opcode == IR_OP(atomic_exchange)) &&
       node->children->length == 2);
  if (needs_default_order) {
    TypeRecord* int_type =
        NewTypeRecordWithSize(kTypeInt, kQualPlain);
    IRAddInput(result, GeneratorGetIntConstant(gen, int_type, 5), false);
  }
  result = GeneratorEmit(gen, result);
  CheckForVarDef(result, &node->base);
  return IRSetType(result, node->base.type);
}

// Lower __atomic_fetch_{and,or,xor} to a compare-exchange loop so every
// atomic target can implement the GCC bitwise fetch builtins.
static IRNode* GenerateBuiltinAtomicFetchBitwise(Generator* gen,
                                                 VectorASTNode* node,
                                                 IROpcode bitop) {
  TypeRecord* value_type = node->base.type;
  TypeRecord* int_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  IRNode* ptr = GenerateExpression(gen, node->children->value.p[0]);
  IRNode* operand = GenerateExpression(gen, node->children->value.p[1]);
  IRNode* order;
  if (node->children->length > 2) {
    order = GenerateExpression(gen, node->children->value.p[2]);
    if (!IRIsConst(order)) {
      order = GeneratorGetIntConstant(gen, int_type, 5);
    }
  } else {
    order = GeneratorGetIntConstant(gen, int_type, 5);
  }

  ASTNode* ptr_node = node->children->value.p[0];
  IRNode* ptr_addr = GeneratorSpillValueToTemp(gen, ptr, ptr_node->type);
  IRNode* operand_addr =
      GeneratorSpillValueToTemp(gen, operand, value_type);

  Symbol* expected_sym = SyntaxNewTemporary(gen->syntax, value_type);
  expected_sym->flags.address_taken = true;
  IRNode* expected_var = GeneratorGetVariable(gen, expected_sym);
  IRNode* expected_addr = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), expected_var)),
      NewPointerTo(kQualPlain, value_type));

  IRNode* load_ptr =
      GeneratorReloadSpilledValue(gen, ptr_addr, ptr_node->type);
  IRNode* load = NewIR(IR_OP(atomic_load));
  IRAddInput(load, load_ptr, true);
  IRAddInput(load, order, false);
  load = IRSetType(GeneratorEmit(gen, load), value_type);
  GeneratorEmit(gen, NewIR2(GetStoreOpcodeForType(value_type), expected_addr,
                            load));

  IRNode* loop = NewIR(IR_OP(label));
  GeneratorEmit(gen, loop);

  IRNode* expected_addr_reload = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), expected_var)),
      expected_addr->type);
  IRNode* old = IRSetType(
      GeneratorEmit(gen, NewIR1(GetLoadOpcodeForType(value_type),
                                expected_addr_reload)),
      value_type);
  IRNode* operand_reload =
      GeneratorReloadSpilledValue(gen, operand_addr, value_type);
  IRNode* desired =
      IRSetType(GeneratorEmit(gen, NewIR2(bitop, old, operand_reload)),
                value_type);

  IRNode* cas_ptr =
      GeneratorReloadSpilledValue(gen, ptr_addr, ptr_node->type);
  IRNode* cas_expected = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), expected_var)),
      expected_addr->type);
  IRNode* cas = NewIR(IR_OP(atomic_compare_exchange_n));
  IRAddInput(cas, cas_ptr, true);
  IRAddInput(cas, cas_expected, false);
  IRAddInput(cas, desired, false);
  IRAddInput(cas, GeneratorGetIntConstant(gen, int_type, 1), false);
  IRAddInput(cas, order, false);
  IRAddInput(cas, GeneratorGetIntConstant(gen, int_type, 0), false);
  cas = IRSetType(GeneratorEmit(gen, cas),
                  NewTypeRecordWithSize(kTypeBool, kQualPlain));
  GeneratorEmit(gen, NewIR2(IR_OP(bfalse), cas, loop));

  IRNode* result_addr = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), expected_var)),
      expected_addr->type);
  IRNode* result = IRSetType(
      GeneratorEmit(gen, NewIR1(GetLoadOpcodeForType(value_type), result_addr)),
      value_type);
  return result;
}

static IRNode* GenerateBuiltinAtomicCompareExchange(Generator* gen,
                                                    VectorASTNode* node,
                                                    bool expected_is_pointer,
                                                    bool returns_bool) {
  IROpcode opcode =
      expected_is_pointer
          ? IR_OP(atomic_compare_exchange_n)
          : (returns_bool ? IR_OP(atomic_compare_exchange_bool)
                          : IR_OP(atomic_compare_exchange_val));
  IRNode* result = NewIR(opcode);
  for (size_t i = 0; i < node->children->length; i++) {
    IRNode* child = GenerateExpression(gen, node->children->value.p[i]);
    size_t first_order = expected_is_pointer ? 4 : 3;
    if (i >= first_order && !IRIsConst(child)) {
      TypeRecord* int_type =
          NewTypeRecordWithSize(kTypeInt, kQualPlain);
      child = GeneratorGetIntConstant(gen, int_type, 5);
    }
    IRAddInput(result, child, i == 0);
  }
  if (!expected_is_pointer) {
    // __sync_* compare/exchange is sequentially consistent on both paths.
    TypeRecord* int_type =
        NewTypeRecordWithSize(kTypeInt, kQualPlain);
    IRAddInput(result, GeneratorGetIntConstant(gen, int_type, 5), false);
    IRAddInput(result, GeneratorGetIntConstant(gen, int_type, 5), false);
  }
  result = GeneratorEmit(gen, result);
  CheckForVarDef(result, &node->base);
  return IRSetType(result, node->base.type);
}

static IRNode* GenerateBuiltinExpect(Generator* gen, VectorASTNode* node) {
  IRNode* value = GenerateExpression(gen, node->children->value.p[0]);
  GenerateExpression(gen, node->children->value.p[1]);
  return IRSetType(value, node->base.type);
}

static IRNode* EmitBitIR1(Generator* gen, IROpcode op, IRNode* input,
                          TypeRecord* type) {
  return IRSetType(GeneratorEmit(gen, NewIR1(op, input)), type);
}

static IRNode* EmitBitIR2(Generator* gen, IROpcode op, IRNode* left,
                          IRNode* right, TypeRecord* type) {
  return IRSetType(GeneratorEmit(gen, NewIR2(op, left, right)), type);
}

static IRNode* BitConstant(Generator* gen, TypeRecord* type, uint64_t value) {
  if (type->size < 8) {
    value &= (UINT64_C(1) << (type->size * 8)) - 1;
  }
  return GeneratorGetIntConstant(gen, type, (int64_t)value);
}

static IRNode* GenerateSoftwarePopcount(Generator* gen, IRNode* value,
                                        TypeRecord* value_type,
                                        TypeRecord* result_type, int width) {
  IRNode* shifted = EmitBitIR2(gen, IR_OP(lsri), value,
                               BitConstant(gen, value_type, 1), value_type);
  IRNode* masked = EmitBitIR2(gen, IR_OP(andi), shifted,
                              BitConstant(gen, value_type,
                                          UINT64_C(0x5555555555555555)),
                              value_type);
  value = EmitBitIR2(gen, IR_OP(subi), value, masked, value_type);
  IRNode* low = EmitBitIR2(gen, IR_OP(andi), value,
                           BitConstant(gen, value_type,
                                       UINT64_C(0x3333333333333333)),
                           value_type);
  shifted = EmitBitIR2(gen, IR_OP(lsri), value,
                       BitConstant(gen, value_type, 2), value_type);
  shifted = EmitBitIR2(gen, IR_OP(andi), shifted,
                        BitConstant(gen, value_type,
                                    UINT64_C(0x3333333333333333)),
                        value_type);
  value = EmitBitIR2(gen, IR_OP(addi), low, shifted, value_type);
  shifted = EmitBitIR2(gen, IR_OP(lsri), value,
                       BitConstant(gen, value_type, 4), value_type);
  value = EmitBitIR2(gen, IR_OP(addi), value, shifted, value_type);
  value = EmitBitIR2(gen, IR_OP(andi), value,
                      BitConstant(gen, value_type,
                                  UINT64_C(0x0f0f0f0f0f0f0f0f)),
                      value_type);
  for (int shift = 8; shift < width; shift *= 2) {
    shifted = EmitBitIR2(gen, IR_OP(lsri), value,
                         BitConstant(gen, value_type, shift), value_type);
    value = EmitBitIR2(gen, IR_OP(addi), value, shifted, value_type);
  }
  return EmitBitIR2(gen, IR_OP(andi), value,
                    BitConstant(gen, value_type, 0x7f), result_type);
}

static bool TargetHasNativeBitOperation(ASTOpcode op, int size) {
  if (StringEqual(compiler->target_name, "aarch64")) {
    return size == 4 || size == 8;
  }
  if (StringEqual(compiler->target_name, "arm") ||
      StringEqual(compiler->target_name, "armv7") ||
      StringEqual(compiler->target_name, "armv7-a") ||
      StringEqual(compiler->target_name, "arm32")) {
    return size == 4;
  }
  if (StringEqual(compiler->target_name, "x86_64")) {
    return size == 4 || size == 8;
  }
  return false;
}

static IRNode* GenerateBuiltinBitOperation(Generator* gen,
                                           VectorASTNode* node) {
  IRNode* value = GenerateExpression(gen, node->children->value.p[0]);
  TypeRecord* value_type = value->type;
  int width = TypeIsBitInt(value_type) ? value_type->bit_width
                                       : value_type->size * 8;
  ASTOpcode op = node->base.op;
  if (op != AST_OP(builtin_rotl) && op != AST_OP(builtin_rotr) &&
      node->children->length == 2) {
    int64_t explicit_width = 0;
    bool have_width = EvaluateIntegerExpression(
        node->children->value.p[1], &explicit_width);
    if (!have_width) {
      IRNode* width_ir =
          GenerateExpression(gen, node->children->value.p[1]);
      if (IRIsConst(width_ir)) {
        explicit_width = ((IRConstant*)width_ir)->value.ivalue;
        have_width = true;
      }
    }
    if (have_width && explicit_width > 0 && explicit_width <= 64) {
      width = (int)explicit_width;
      if (width > value_type->size * 8) {
        value_type = NewTypeRecordWithSize(
            width == 64 ? kTypeLongLong | kTypeUnsigned
                        : kTypeInt | kTypeUnsigned,
            kQualPlain);
      }
    }
  }
  if (width < value_type->size * 8) {
    value = EmitBitIR2(
        gen, IR_OP(andi), value,
        BitConstant(gen, value_type, (UINT64_C(1) << width) - 1), value_type);
  }
  bool native = !gen->for_constant_evaluation &&
                width == value_type->size * 8 &&
                op != AST_OP(builtin_bswap) &&
                TargetHasNativeBitOperation(op, value_type->size);
  if (native) {
    IROpcode ir_op = IR_OP(popcounti);
    if (op == AST_OP(builtin_rotl)) ir_op = IR_OP(rotli);
    if (op == AST_OP(builtin_rotr)) ir_op = IR_OP(rotri);
    if (op == AST_OP(builtin_clz)) ir_op = IR_OP(clzi);
    if (op == AST_OP(builtin_ctz)) ir_op = IR_OP(ctzi);
    if (op == AST_OP(builtin_popcount)) {
      native = false;
    } else if (op == AST_OP(builtin_rotl) ||
               op == AST_OP(builtin_rotr)) {
      IRNode* count = GenerateExpression(gen, node->children->value.p[1]);
      IRNode* result =
          EmitBitIR2(gen, ir_op, value, count, node->base.type);
      if (width > 32) result->flags |= kIRBitWidth64;
      return result;
    } else {
      if (StringEqual(compiler->target_name, "x86_64")) {
        uint64_t guard =
            op == AST_OP(builtin_clz) ? UINT64_C(1)
                                     : UINT64_C(1) << (value_type->size * 8 - 1);
        IRNode* guarded =
            EmitBitIR2(gen, IR_OP(ori), value,
                       BitConstant(gen, value_type, guard), value_type);
        IRNode* count = EmitBitIR1(gen, ir_op, guarded, value_type);
        if (width > 32) count->flags |= kIRBitWidth64;
        IRNode* is_zero =
            EmitBitIR1(gen, IR_OP(noti), value, node->base.type);
        return EmitBitIR2(gen, IR_OP(addi), count, is_zero, node->base.type);
      }
      IRNode* result = EmitBitIR1(gen, ir_op, value, value_type);
      if (width > 32) result->flags |= kIRBitWidth64;
      return result;
    }
  }
  // A value narrower than int may carry stray bits above its type (a narrow
  // argument is not extended by the caller), and a mask typed that narrow
  // looks redundant to the optimizer.  The shifts below would move those bits
  // into the result, so work on the zero-extended value as an unsigned int.
  if (value_type->size < 4 && op != AST_OP(builtin_bswap)) {
    TypeRecord* wide = NewTypeRecordWithSize(kTypeInt | kTypeUnsigned,
                                             kQualPlain);
    value = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(zeroextendi), value,
                                  GeneratorGetIntConstant(
                                      gen, wide, (4 - value_type->size) * 8))),
        wide);
    value_type = wide;
  }
  if (op == AST_OP(builtin_popcount)) {
    return GenerateSoftwarePopcount(gen, value, value_type, node->base.type,
                                    width);
  }
  if (op == AST_OP(builtin_clz)) {
    for (int shift = 1; shift < width; shift *= 2) {
      IRNode* part = EmitBitIR2(gen, IR_OP(lsri), value,
                                BitConstant(gen, value_type, shift), value_type);
      value = EmitBitIR2(gen, IR_OP(ori), value, part, value_type);
    }
    IRNode* count =
        GenerateSoftwarePopcount(gen, value, value_type, node->base.type,
                                 width);
    return EmitBitIR2(gen, IR_OP(subi),
                      BitConstant(gen, node->base.type, width), count,
                      node->base.type);
  }
  if (op == AST_OP(builtin_ctz)) {
    IRNode* negative = EmitBitIR1(gen, IR_OP(negi), value, value_type);
    IRNode* lowest =
        EmitBitIR2(gen, IR_OP(andi), value, negative, value_type);
    IRNode* below = EmitBitIR2(gen, IR_OP(subi), lowest,
                               BitConstant(gen, value_type, 1), value_type);
    if (value_type->size < 8) {
      below = EmitBitIR2(
          gen, IR_OP(andi), below,
          BitConstant(gen, value_type,
                      (UINT64_C(1) << (value_type->size * 8)) - 1),
          value_type);
    }
    return GenerateSoftwarePopcount(gen, below, value_type, node->base.type,
                                    width);
  }
  if (op == AST_OP(builtin_bswap)) {
    IRNode* result = BitConstant(gen, node->base.type, 0);
    int bytes = width / 8;
    if (bytes < 2) {
      return IRSetType(value, node->base.type);
    }
    for (int i = 0; i < bytes; i++) {
      uint64_t byte_mask = UINT64_C(0xFF) << (8 * i);
      IRNode* part = EmitBitIR2(gen, IR_OP(andi), value,
                                BitConstant(gen, value_type, byte_mask),
                                value_type);
      int shift = 8 * (bytes - 1 - 2 * i);
      IROpcode shift_op = shift >= 0 ? IR_OP(lsli) : IR_OP(lsri);
      int amount = shift >= 0 ? shift : -shift;
      part = EmitBitIR2(gen, shift_op, part,
                        BitConstant(gen, value_type, (uint64_t)amount),
                        value_type);
      result = EmitBitIR2(gen, IR_OP(ori), result, part, node->base.type);
    }
    return result;
  }
  if (width < 64) {
    value = EmitBitIR2(
        gen, IR_OP(andi), value,
        BitConstant(gen, value_type, (UINT64_C(1) << width) - 1),
        value_type);
  }
  IRNode* count = GenerateExpression(gen, node->children->value.p[1]);
  if (op == AST_OP(builtin_rotr)) {
    count = EmitBitIR1(gen, IR_OP(negi), count, count->type);
  }
  IRNode* count_mask = BitConstant(gen, count->type, width - 1);
  IRNode* normalized =
      EmitBitIR2(gen, IR_OP(andi), count, count_mask, count->type);
  IRNode* opposite =
      EmitBitIR1(gen, IR_OP(negi), normalized, count->type);
  opposite =
      EmitBitIR2(gen, IR_OP(andi), opposite, count_mask, count->type);
  IRNode* left;
  IRNode* right;
  left = EmitBitIR2(gen, IR_OP(lsli), value, normalized, value_type);
  right = EmitBitIR2(gen, IR_OP(lsri), value, opposite, value_type);
  IRNode* result = EmitBitIR2(gen, IR_OP(ori), left, right, value_type);
  if (width < 64) {
    result = EmitBitIR2(
        gen, IR_OP(andi), result,
        BitConstant(gen, value_type, (UINT64_C(1) << width) - 1),
        value_type);
  }
  return IRSetType(result, node->base.type);
}

static IRNode* GenerateBuiltinPrefetch(Generator* gen, VectorASTNode* node) {
  IRNode* address = GenerateExpression(gen, node->children->value.p[0]);
  int64_t rw = 0;
  int64_t locality = 3;
  if (node->children->length >= 2) {
    EvaluateIntegerExpression(node->children->value.p[1], &rw);
  }
  if (node->children->length >= 3) {
    EvaluateIntegerExpression(node->children->value.p[2], &locality);
  }
  TypeRecord* int_type = NewTypeRecordWithSize(kTypeInt, kQualPlain);
  IRNode* prefetch = NewIR3(
      IR_OP(prefetch), address, GeneratorGetIntConstant(gen, int_type, rw),
      GeneratorGetIntConstant(gen, int_type, locality));
  return IRSetType(GeneratorEmit(gen, prefetch), node->base.type);
}

// The allocation lives until the function returns; the epilogue rebuilds the
// stack pointer from the frame pointer whenever the frame is non-empty, which
// the spill slot guarantees.
static IRNode* GenerateBuiltinAlloca(Generator* gen, VectorASTNode* node) {
  // Reserve the bytes, then align the pointer down. Aligning only the size
  // leaves the pointer misaligned when the stack pointer is not already a
  // multiple of the alignment (p-code's entry stack is eight-byte aligned).
  // When it is aligned, this is the same address as rounding the size up.
  int64_t alignment = compiler->target->stack_alignment;
  if (alignment < 1) {
    alignment = 1;
  }
  // alloca storage is sixteen-byte aligned on every target with at least
  // four-byte pointers. Aligning the pointer, rather than the target's
  // frame alignment, leaves ARM's eight-byte stack ABI alone.
  if (alignment < 16 && compiler->target->pointer_size >= 4) {
    alignment = 16;
  }
  IRNode* size = GenerateExpression(gen, node->children->value.p[0]);
  GeneratorEmit(gen, NewIR1(IR_OP(decsp), size));
  IRNode* raw =
      IRSetType(GeneratorEmit(gen, NewIR(IR_OP(tmp))), node->base.type);
  GeneratorEmit(gen, NewIR1(IR_OP(savesp), raw));
  IRNode* address = raw;
  if (alignment > 1) {
    IRNode* backed = GeneratorEmit(
        gen, NewIR2(IR_OP(suba), raw,
                    GeneratorGetIntConstant(gen, NULL, alignment - 1)));
    address = GeneratorEmit(
        gen, NewIR2(IR_OP(aligni), backed,
                    GeneratorGetIntConstant(gen, NULL, alignment)));
    address = IRSetType(address, node->base.type);
    GeneratorEmit(gen, NewIR1(IR_OP(restoresp), address));
  }
  IRNode* holder = GeneratorSpillValueToTemp(gen, address, node->base.type);
  return GeneratorReloadSpilledValue(gen, holder, node->base.type);
}

// The frame record is the caller's frame pointer followed by the return
// address, so each level up is one load.  Targets that keep no such record
// answer null, as GCC does when it cannot walk the stack.
static IRNode* GenerateBuiltinFrameAddress(Generator* gen,
                                           VectorASTNode* node) {
  if (gen->for_constant_evaluation || !compiler->target->has_frame_record) {
    return GeneratorGetIntConstant(gen, node->base.type, 0);
  }
  int64_t level = 0;
  EvaluateIntegerExpression(node->children->value.p[0], &level);
  IRNode* raw =
      IRSetType(GeneratorEmit(gen, NewIR(IR_OP(tmp))), node->base.type);
  GeneratorEmit(gen, NewIR1(IR_OP(frameaddr), raw));
  IRNode* holder = GeneratorSpillValueToTemp(gen, raw, node->base.type);
  // Walk at run time. Even an arbitrarily large constant depth must not
  // expand the IR, and the outermost frame may have a null predecessor.
  IRNode* done = NULL;
  if (level > 0) {
    TypeRecord* depth = NewTypeRecordWithSize(kTypeLongLong, kQualPlain);
    IRNode* remaining = GeneratorSpillValueToTemp(
        gen, GeneratorGetIntConstant(gen, depth, level), depth);
    IRNode* loop = GeneratorEmit(gen, NewIR(IR_OP(label)));
    IRNode* current = GeneratorReloadSpilledValue(gen, holder, node->base.type);
    IRNode* caller = IRSetType(
        GeneratorEmit(gen, NewIR1(IR_OP(loada), current)), node->base.type);
    GeneratorEmit(gen, NewIR2(IR_OP(storea), holder, caller));
    done = NewIR(IR_OP(label));
    GeneratorEmit(gen, NewIR2(IR_OP(bfalse),
        GeneratorReloadSpilledValue(gen, holder, node->base.type), done));
    IRNode* count = GeneratorReloadSpilledValue(gen, remaining, depth);
    IRNode* next = IRSetType(GeneratorEmit(gen, NewIR2(
        IR_OP(subi), count, GeneratorGetIntConstant(gen, depth, 1))), depth);
    GeneratorEmit(gen, NewIR2(GetStoreOpcodeForType(depth), remaining, next));
    GeneratorEmit(gen, NewIR2(IR_OP(btrue),
        GeneratorReloadSpilledValue(gen, remaining, depth), loop));
  }
  IRNode* frame = GeneratorReloadSpilledValue(gen, holder, node->base.type);
  if (node->base.op == AST_OP(builtin_return_address)) {
    IRNode* slot = IRSetType(
        GeneratorEmit(gen, NewIR2(IR_OP(adda), frame,
                                  GeneratorGetIntConstant(
                                      gen, NULL,
                                      compiler->target->pointer_size))),
        node->base.type);
    frame = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(loada), slot)),
                      node->base.type);
    if (done != NULL) {
      GeneratorEmit(gen, NewIR2(IR_OP(storea), holder, frame));
    }
  }
  if (done != NULL) {
    GeneratorEmit(gen, done);
    return GeneratorReloadSpilledValue(gen, holder, node->base.type);
  }
  return frame;
}

static IRNode* GenerateBuiltinStartLifetime(Generator* gen,
                                            VectorASTNode* node) {
  if (!gen->for_constant_evaluation) {
    if (node->children->length >= 1) {
      GenerateExpression(gen, node->children->value.p[0]);
    }
    if (node->base.type == NULL || TypeIsVoid(node->base.type)) {
      return IRSetType(GeneratorEmit(gen, NewIR(IR_OP(nop))), node->base.type);
    }
    return IRSetType(
        GeneratorGetIntConstant(gen, node->base.type, 0), node->base.type);
  }
  IRNode* address = GenerateExpression(gen, node->children->value.p[0]);
  TypeRecord* target =
      node->children->length == 1 &&
              ((ASTNode*)node->children->value.p[0])->type != NULL &&
              TypeIsPointer(((ASTNode*)node->children->value.p[0])->type)
          ? ((ASTNode*)node->children->value.p[0])->type->next
          : NULL;
  TypeRecord* integer_type =
      NewTypeRecordWithSize(kTypeLongLong, kQualPlain);
  integer_type->type |= kTypeUnsigned;
  IRNode* size = GeneratorGetIntConstant(
      gen, integer_type, target != NULL ? target->size : 0);
  IRNode* type_token = GeneratorGetIntConstant(
      gen, integer_type,
      target != NULL
          ? (int64_t)TypeRecordSemanticIdentityHash(target) : 0);
  Symbol* function =
      GetBuiltinStartLifetimeFunction(node->base.location);
  IRNode* call =
      NewIR1(IR_OP(calla), GeneratorGetVariable(gen, function));
  Vector args = {0};
  PushArg(gen, call, type_token, 2, &args);
  PushArg(gen, call, size, 1, &args);
  PushArg(gen, call, address, 0, &args);
  for (ssize_t i = args.length - 1; i >= 0; i--) {
    IRAddInput(call, GeneratorEmit(gen, args.value.p[i]), false);
  }
  VectorDestruct(&args);
  return IRSetType(GeneratorEmit(gen, call), node->base.type);
}

static IRNode* GenerateBuiltinObservableCheckpoint(Generator* gen,
                                                   VectorASTNode* node) {
  return IRSetType(
      GeneratorEmit(gen, NewIR(IR_OP(observable_checkpoint))),
      node->base.type);
}

static IRNode* GenerateBuiltinTerminator(Generator* gen, VectorASTNode* node) {
  Symbol* abort_function = GetBuiltinAbortFunction(node->base.location);
  IRNode* function = GeneratorGetVariable(gen, abort_function);
  IRNode* call = NewIR1(IR_OP(calla), function);
  return IRSetType(GeneratorEmit(gen, call), node->base.type);
}

static IRNode* GenerateZeroExtend(Generator* gen, ASTNode* node, IRNode* input) {
  int diff = node->type->size - input->type->size;  // Difference in bytes.
   if (diff == 0) {
     return IRSetType(input, node->type);
   }
   
   if (IRIsConst(input)) {
     IRConstant* c = (IRConstant*)input;
     int64_t value = c->value.ivalue;
     if (diff > 0) {
       int64_t mask = (1LL << input->type->size * 8) - 1;
       value &= mask;
     }
     return GeneratorGetIntConstant(gen, node->type, value);
   }
   return IRSetType(GeneratorEmit(gen,
                        NewIR2(IR_OP(zeroextendi), input,
                               GeneratorGetIntConstant(gen, node->type, diff*8))), node->type);

}

static IRNode* GenerateSignExtend(Generator* gen, IRNode* from, ASTNode* to) {
  // Use bit_width for _BitInt so e.g. signed _BitInt(5) extends from bit 4,
  // not from the storage byte's bit 7.
  int from_bits = IntegerTypeBitWidth(from->type);
  int to_bits = IntegerTypeBitWidth(to->type);
  int diff_bits = to_bits - from_bits;
  int diff_bytes = to->type->size - from->type->size;
  if (diff_bits == 0 && diff_bytes == 0) {
    return IRSetType(from, to->type);
  }
  
  if (IRIsConst(from)) {
    IRConstant* c = (IRConstant*)from;
    uint64_t value = (uint64_t)c->value.ivalue;
    if (diff_bits < 0) {
      int bits = to_bits;
      uint64_t mask =
          bits == 64 ? ~(uint64_t)0 : ((uint64_t)1 << bits) - 1;
      value &= mask;
      if (!TypeIsUnsigned(to->type) &&
          (value & ((uint64_t)1 << (bits - 1))) != 0) {
        value |= ~mask;
      }
    } else {
      int bits = from_bits;
      uint64_t mask =
          bits == 64 ? ~(uint64_t)0 : ((uint64_t)1 << bits) - 1;
      value &= mask;
      if ((value & ((uint64_t)1 << (bits - 1))) != 0) {
        value |= ~mask;
      }
    }
    return GeneratorGetIntConstant(gen, to->type, (int64_t)value);
  }
  // LowerSignExtend consumes a bit count and converts to bytes; pass the
  // storage-size delta in bits so the copy loop still matches allocated size.
  // For equal storage with a narrower BitInt payload, still emit an extend
  // of the payload width into the destination storage.
  int emit_bits = diff_bytes != 0 ? diff_bytes * 8 : diff_bits;
  if (emit_bits == 0) {
    return IRSetType(from, to->type);
  }
  return IRSetType(GeneratorEmit(gen,
                       NewIR2(IR_OP(signextendi), from,
                              GeneratorGetIntConstant(gen, to->type, emit_bits))), to->type);
}

static IRNode* GenerateToInt(Generator* gen, ASTNode* node, IROpcode op,
                             IRNode* input, int mask) {
  IRNode* convert = GeneratorEmit(gen, NewIR1(op, input));
  IRSetType(convert, node->type);
  if (!TypeIsUnsigned(node->type)) {
    return convert;
  }
  return IRSetType(GeneratorEmit(gen,
                       NewIR2(IR_OP(zeroextendi), convert,
                              GeneratorGetIntConstant(gen, node->type, mask))), node->type);
}

static IRNode* ShortenInt(Generator* gen, ASTNode* node, IRNode* sub) {
  // Narrowing keeps the low bits.  An unsigned result is zero-extended so the
  // register holds that unsigned value: `(unsigned short)(base + index)` for
  // base 0xE100 must stay 0xE10E, not become the sign-extended displacement
  // 0xFFFFE10E.  A signed result is sign-extended.  Widening that still
  // reaches this helper follows the source type, as LengthenInt does.
  int dest_size = node->type != NULL ? node->type->size : 0;
  int src_size = sub->type != NULL ? sub->type->size : 0;
  if (dest_size != 0 && dest_size < src_size && !TypeIsBitInt(node->type) &&
      (sub->type == NULL || !TypeIsBitInt(sub->type))) {
    if (TypeIsUnsigned(node->type) || TypeIsBool(node->type)) {
      return GenerateZeroExtend(gen, node, sub);
    }
    return GenerateSignExtend(gen, sub, node);
  }
  if (TypeIsUnsigned(sub->type) || TypeIsBool(sub->type)) {
    return GenerateZeroExtend(gen, node, sub);
  }
  return GenerateSignExtend(gen, sub, node);
}

static IRNode* LengthenInt(Generator* gen, ASTNode* node, IRNode* sub) {
  if (TypeIsBool(sub->type)) {
    // Booleans are unsigned.
    return GenerateZeroExtend(gen, node, sub);
  }
  // Widening preserves the value, so the kind of extension is determined by the
  // signedness of the *source* type, not the destination: a signed value is
  // sign-extended (e.g. (unsigned long long)(int)-1 == 0xffffffffffffffff).
  if (TypeIsUnsigned(sub->type)) {
    return GenerateZeroExtend(gen, node, sub);
  } else {
    return GenerateSignExtend(gen, sub, node);
  }
}

// The IR node for a local long double is often the address of a
// dynamically-allocated 16-byte slot (targets whose stack alignment is
// narrower than 16).  That node's type is a pointer, so conversions must
// read the AST operand type rather than sub->type.
static TypeRecord* ConversionSourceType(ASTNode* node, IRNode* sub) {
  if (node != NULL) {
    if (node->op == AST_OP(cast)) {
      CastASTNode* cast = (CastASTNode*)node;
      if (cast->expr != NULL && cast->expr->type != NULL) {
        return cast->expr->type;
      }
    } else {
      UnaryASTNode* unary = (UnaryASTNode*)node;
      if (unary->sub != NULL && unary->sub->type != NULL) {
        return unary->sub->type;
      }
    }
  }
  return sub != NULL ? sub->type : NULL;
}

// Conversion.
static IRNode* GenerateConversion(Generator* gen, ASTNode* node, IRNode* sub) {
  TypeRecord* from = ConversionSourceType(node, sub);
  if (TypeIsInt128(node->type) && !TypeIsInt128(from)) {
    if (TypeIsFloatingPoint(from)) {
      IRNode* as_ll = IRSetType(
          GeneratorEmit(gen, NewIR1(TypeUsesFloat32Representation(from)
                                        ? IR_OP(f2i)
                                        : IR_OP(d2i),
                                    sub)),
          Int128WordType(gen));
      return WidenIntegerToInt128(gen, as_ll, Int128WordType(gen), node->type);
    }
    return WidenIntegerToInt128(gen, sub, from, node->type);
  }
  if (TypeIsInt128(from) && !TypeIsInt128(node->type)) {
    if (TypeIsFloatingPoint(node->type)) {
      IRNode* lo = LoadInt128Word(
          gen, Int128ObjectAddress(gen, sub, from), false);
      return IRSetType(
          GeneratorEmit(gen, NewIR1(TypeUsesFloat32Representation(node->type)
                                        ? IR_OP(i2f)
                                        : IR_OP(i2d),
                                    lo)),
          node->type);
    }
    return NarrowInt128ToInteger(gen, sub, from, node->type);
  }
  if (TypeIsInt128(from) && TypeIsInt128(node->type)) {
    IRNode* address = Int128ObjectAddress(gen, sub, from);
    IRNode* object = NewInt128Object(gen, node->type);
    IRNode* result = Int128ObjectAddress(gen, object, node->type);
    GeneratorEmit(
        gen, NewIR3(IR_OP(memcpy), result, address,
                    GeneratorGetIntConstant(gen, NULL, 16)));
    return IRSetType(object, node->type);
  }
  if (TypeUsesLongDoubleRepresentation(node->type) &&
      !TypeUsesLongDoubleRepresentation(from)) {
    return ConvertValueToLongDouble(gen, sub, from != NULL ? from : sub->type,
                                    node->type);
  }
  if (TypeUsesLongDoubleRepresentation(from) &&
      !TypeUsesLongDoubleRepresentation(node->type)) {
    return ConvertValueFromLongDouble(gen, sub, from, node->type);
  }
  switch (node->op) {
    case AST_OP(i2s):
    case AST_OP(l2s):
    case AST_OP(ll2s):
      return ShortenInt(gen, node, sub);
    case AST_OP(i2c):
    case AST_OP(s2c):
    case AST_OP(l2c):
    case AST_OP(ll2c):
      return ShortenInt(gen, node, sub);
    case AST_OP(i2b):
    case AST_OP(s2b):
    case AST_OP(l2b):
    case AST_OP(ll2b):
      return GenerateBooleanValue(gen, sub);
    case AST_OP(i2l):
      return ShortenInt(gen, node, sub);
    case AST_OP(i2ll):
      return LengthenInt(gen, node, sub);
    case AST_OP(i2f):
    case AST_OP(c2f):
    case AST_OP(s2f):
    case AST_OP(l2f):
    case AST_OP(ll2f):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(i2f), sub)), node->type);
    case AST_OP(i2d):
    case AST_OP(i2ld):
    case AST_OP(c2d):
    case AST_OP(c2ld):
    case AST_OP(s2d):
    case AST_OP(s2ld):
    case AST_OP(l2d):
    case AST_OP(l2ld):
    case AST_OP(ll2d):
    case AST_OP(ll2ld):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(i2d), sub)), node->type);
    case AST_OP(c2i):
    case AST_OP(c2s):
    case AST_OP(c2l):
    case AST_OP(c2ll):
    case AST_OP(l2ll):
    case AST_OP(ll2l):
    case AST_OP(s2i):
    case AST_OP(s2l):
    case AST_OP(s2ll):
      return LengthenInt(gen, node, sub);
    case AST_OP(c2b):
      return GenerateBooleanValue(gen, sub);
    case AST_OP(l2i):
    case AST_OP(ll2i):
      return ShortenInt(gen, node, sub);
    case AST_OP(f2i):
      return GenerateToInt(gen, node, IR_OP(f2i), sub, 0xffff);
    case AST_OP(f2s):
      return GenerateToInt(gen, node, IR_OP(f2i), sub, 0xffffffff);

    case AST_OP(f2l):
    case AST_OP(f2ll):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(f2i), sub)), node->type);

    case AST_OP(f2d):
    case AST_OP(f2ld):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(f2d), sub)), node->type);
    case AST_OP(f2c):
      return GenerateToInt(gen, node, IR_OP(f2i), sub, 0xff);
    case AST_OP(f2b):
      return GenerateBooleanValue(gen, sub);
    case AST_OP(d2i):
    case AST_OP(ld2i):
      return GenerateToInt(gen, node, IR_OP(d2i), sub, 0xffffffff);
    case AST_OP(d2c):
    case AST_OP(ld2c):
      return GenerateToInt(gen, node, IR_OP(d2i), sub, 0xff);
    case AST_OP(d2b):
    case AST_OP(ld2b):
      return GenerateBooleanValue(gen, sub);
    case AST_OP(d2s):
    case AST_OP(ld2s):
      return GenerateToInt(gen, node, IR_OP(d2i), sub, 0xfffff);
    case AST_OP(d2l):
    case AST_OP(d2ll):
    case AST_OP(ld2l):
    case AST_OP(ld2ll):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(d2i), sub)), node->type);
    case AST_OP(d2f):
    case AST_OP(ld2f):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(d2f), sub)), node->type);
    case AST_OP(d2ld):
    case AST_OP(ld2d):
      return sub;
    case AST_OP(b2c):
      return sub;
    case AST_OP(b2s):
    case AST_OP(b2l):
    case AST_OP(b2ll):
    case AST_OP(b2i):
      return LengthenInt(gen, node, sub);
    case AST_OP(b2f):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(i2f), sub)), node->type);
    case AST_OP(b2d):
    case AST_OP(b2ld):
      return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(i2d), sub)), node->type);
    default:
      return sub;
  }
}

static IRNode* GenerateComplexCast(Generator* gen, CastASTNode* node) {
  TypeRecord* from = node->expr->type;
  TypeRecord* to = node->cast_type;
  IRNode* source = GenerateExpression(gen, node->expr);

  if (TypeIsVoid(to)) {
    IRNode* result = GeneratorEmit(gen, NewIR1(IR_OP(cast), source));
    return IRSetType(result, to);
  }

  if (TypeIsComplex(from)) {
    TypeRecord* from_element = ComplexElementTypeRecord(from);
    IRNode* source_address =
        ComplexObjectAddress(gen, source, from);
    IRNode* real =
        LoadComplexComponent(gen, source_address, from_element, false);
    IRNode* imaginary =
        LoadComplexComponent(gen, source_address, from_element, true);
    if (TypeIsComplex(to)) {
      TypeRecord* to_element = ComplexElementTypeRecord(to);
      real = ConvertComplexScalar(gen, real, from_element, to_element);
      imaginary =
          ConvertComplexScalar(gen, imaginary, from_element, to_element);
      return StoreComplexResult(gen, to, real, imaginary);
    }
    if (TypeIsBool(to)) {
      if (TypeUsesLongDoubleRepresentation(from_element)) {
        IRNode* zero = GenerateLongDoubleConstant(gen, from_element, 0.0);
        IRNode* real_cmp =
            LongDoubleCompareValues(gen, real, zero, from_element);
        IRNode* imag_cmp =
            LongDoubleCompareValues(gen, imaginary, zero, from_element);
        IRNode* z = GeneratorGetIntConstant(gen, real_cmp->type, 0);
        IRNode* real_nonzero =
            GeneratorEmit(gen, NewIR2(IR_OP(cmpnei), real_cmp, z));
        IRNode* imag_nonzero =
            GeneratorEmit(gen, NewIR2(IR_OP(cmpnei), imag_cmp, z));
        return IRSetType(
            GeneratorEmit(gen, NewIR2(IR_OP(ori), real_nonzero, imag_nonzero)),
            to);
      }
      bool use_float = TypeUsesFloat32Representation(from_element);
      IROpcode compare = use_float ? IR_OP(cmpnef) : IR_OP(cmpned);
      IRNode* zero =
          GeneratorGetFloatingPointConstant(gen, from_element, 0.0);
      IRNode* real_nonzero =
          GeneratorEmit(gen, NewIR2(compare, real, zero));
      IRNode* imag_nonzero =
          GeneratorEmit(gen, NewIR2(compare, imaginary, zero));
      return IRSetType(
          GeneratorEmit(gen, NewIR2(IR_OP(ori), real_nonzero, imag_nonzero)),
          to);
    }
    return ConvertComplexScalar(gen, real, from_element, to);
  }

  assert(TypeIsComplex(to));
  TypeRecord* to_element = ComplexElementTypeRecord(to);
  IRNode* real = ConvertComplexScalar(gen, source, from, to_element);
  IRNode* imaginary =
      GeneratorGetFloatingPointConstant(gen, to_element, 0.0);
  return StoreComplexResult(gen, to, real, imaginary);
}

// Assembly language IR node.  This refers to a string literal.
static IRNode* GenerateAsm(Generator* gen, AsmASTNode* node) {
  int literal_id = CompilerAddStringLiteral(node->text, 1);

  IRNode* asm_ir = NewIR1(IR_OP(asm), GeneratorGetIntConstant(gen, NULL, literal_id));
  asm_ir->aux = node;
  if (AsmASTNodeClobbersMemory(node)) {
    asm_ir->flags |= kIRAsmMemoryClobber;
  }
  return IRSetType(GeneratorEmit(gen, asm_ir), node->base.type);
}


#if 0
static IRNode* SignExtendOrMaskExpression(Generator* gen, IRNode* inst,
                                          ASTNode* node) {
  if (!IRIsExpression(inst)) {
    return inst;
  }
  if (TypeIsChar(node->type)) {
    if (TypeIsUnsigned(node->type)) {
      // Unsigned char, mask to 8 bits.
      return GenerateMask(gen, node, inst, 0xff);
    }
    // Signed char, sign extend to 64 bits.
    return GenerateSignExtend(gen, inst, node, 8, 64);
  }
  if (TypeIsShort(node->type)) {
    if (TypeIsUnsigned(node->type)) {
      // Unsigned short, mask to 16 bits.
      return GenerateMask(gen, node, inst, 0xffff);
    }
    // Signed short, sign extend to 64 bits.
    return GenerateSignExtend(gen, inst, node, 16, 64);
  }
  if (TypeIsInt(node->type)) {
    if (TypeIsUnsigned(node->type)) {
      // Unsigned int, mask to 32 bits.
      return GenerateMask(gen, node, inst, 0xffffffff);
    }
    // Signed int, sign extend to 64 bits.
    return GenerateSignExtend(gen, inst, node, 32, 64);
  }

  return inst;
}
#endif

static IRNode* GenerateMemberPointerValue(Generator* gen, TypeRecord* type,
                                          const MemberPointerValue* pm_value) {
  IRNode* ptr_val;
  if (pm_value->fn_symbol != NULL) {
    ptr_val = GeneratorGetVariable(gen, pm_value->fn_symbol);
  } else {
    ptr_val = GeneratorGetIntConstant(gen, NULL, pm_value->ptr);
  }
  if (!MemberPointerUsesPairLayout(type)) {
    return IRSetType(ptr_val, type);
  }

  Symbol* tmp = SyntaxNewTemporary(gen->syntax, type);
  IRNode* var = GeneratorGetVariable(gen, tmp);
  TypeRecord* storage_ptr_type = NewPointerTo(kQualPlain, type);
  IRNode* base_addr = IRSetType(
      GeneratorEmit(gen, NewIR1(IR_OP(addressof), var)), storage_ptr_type);
  GeneratorEmit(gen, NewIR2(IR_OP(storea), base_addr, ptr_val));

  IRNode* adj_addr = IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(adda), base_addr,
                      GeneratorGetIntConstant(gen, NULL,
                                              compiler->pointer_size))),
      storage_ptr_type);
  IRNode* adj_val = GeneratorGetIntConstant(gen, NULL, pm_value->adj);
  IROpcode store_adj = compiler->pointer_size >= 8 ? IR_OP(store64)
                      : compiler->pointer_size == 4 ? IR_OP(store32)
                                                    : IR_OP(store16);
  GeneratorEmit(gen, NewIR2(store_adj, adj_addr, adj_val));

  return IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(mova), var)), type);
}

static IRNode* NormalizeBitIntValue(Generator* gen, IRNode* value,
                                    TypeRecord* type) {
  if (value == NULL || !TypeIsBitInt(type) || type->bit_width <= 0) {
    return value;
  }
  int storage_bits = type->size * 8;
  if (type->bit_width >= storage_bits) {
    return IRSetType(value, type);
  }
  uint64_t mask = (UINT64_C(1) << type->bit_width) - UINT64_C(1);
  IRNode* masked = IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(andi), value,
                      GeneratorGetIntConstant(gen, type, (int64_t)mask))),
      type);
  if (TypeIsUnsigned(type)) {
    return masked;
  }
  int64_t sign_bit = (int64_t)(UINT64_C(1) << (type->bit_width - 1));
  IRNode* biased = IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(xori), masked,
                      GeneratorGetIntConstant(gen, type, sign_bit))),
      type);
  return IRSetType(
      GeneratorEmit(
          gen, NewIR2(IR_OP(subi), biased,
                      GeneratorGetIntConstant(gen, type, sign_bit))),
      type);
}

// Main expression code generator.  Generates code for one expression and
// returns the IR Node coding it.
IRNode* GenerateExpression(Generator* gen, ASTNode* node) {
  ConstantASTNode* const_node = (ConstantASTNode*)node;
  IdentifierASTNode* id_node = (IdentifierASTNode*)node;
  BinaryASTNode* binary_node = (BinaryASTNode*)node;
  UnaryASTNode* unary_node = (UnaryASTNode*)node;
  CastASTNode* cast_node = (CastASTNode*)node;
  VectorASTNode* vector_node = (VectorASTNode*)node;
  SizeofASTNode* sizeof_node = (SizeofASTNode*)node;

  IRSetLocation(node->location);

  if (node == gen->virtual_receiver_copy) {
    return GeneratorReloadSpilledValue(gen, gen->virtual_receiver_spill,
                                       node->type);
  }

  IRNode* result = NULL;
  switch (node->op) {
    case AST_OP(number):
    case AST_OP(charconst):
    case AST_OP(charwide):
      if (TypeIsInt128(node->type)) {
        result = GenerateInt128Constant(gen, node->type, const_node->value.ivalue,
                                        const_node->ihi);
      } else if (TypeIsMemberPointerAggregate(node->type)) {
        // `nullptr` converted to a pointer to member function: both words.
        MemberPointerValue pm_value = {0};
        if (const_node->value.ivalue == 0) {
          MemberPointerEncodeNull(node->type, &pm_value);
        } else {
          pm_value.ptr = const_node->value.ivalue;
        }
        result = GenerateMemberPointerValue(gen, node->type, &pm_value);
      } else {
        result =
            GeneratorGetIntConstant(gen, node->type, const_node->value.ivalue);
      }
      break;

    case AST_OP(fnumber):
      if (TypeUsesLongDoubleRepresentation(node->type)) {
        result = GenerateLongDoubleConstant(gen, node->type,
                                            const_node->value.fvalue);
      } else {
        result = GeneratorEmitConstant(
            gen,
            NewFloatingPointIRConstant(node->type, const_node->value.fvalue));
      }
      break;

    case AST_OP(string):
    case AST_OP(string_wide):
      result = GenerateLiteral(gen, const_node);
      break;

    case AST_OP(identifier):
      result = GenerateVariableReference(gen, id_node);
      break;

    case AST_OP(plus):
    case AST_OP(minus):
    case AST_OP(mult):
    case AST_OP(div):
    case AST_OP(mod):
    case AST_OP(lshift):
    case AST_OP(rshifta):
    case AST_OP(rshiftl):
    case AST_OP(and):
    case AST_OP(bitor):
    case AST_OP(exor):
    case AST_OP(less):
    case AST_OP(lesseq):
    case AST_OP(greater):
    case AST_OP(greatereq):
    case AST_OP(equal):
    case AST_OP(noteq):
      result = GenerateBinaryExpression(gen, binary_node);
      break;

    case AST_OP(spaceship):
      result = GenerateThreeWayComparison(gen, binary_node);
      break;

    // Conversions.
    case AST_OP(i2s):
    case AST_OP(i2c):
    case AST_OP(i2l):
    case AST_OP(i2ll):
    case AST_OP(i2f):
    case AST_OP(i2d):
    case AST_OP(i2ld):
    case AST_OP(i2b):
    case AST_OP(c2i):
    case AST_OP(c2s):
    case AST_OP(c2l):
    case AST_OP(c2ll):
    case AST_OP(c2f):
    case AST_OP(c2d):
    case AST_OP(c2ld):
    case AST_OP(c2b):
    case AST_OP(s2i):
    case AST_OP(s2c):
    case AST_OP(s2l):
    case AST_OP(s2ll):
    case AST_OP(s2f):
    case AST_OP(s2d):
    case AST_OP(s2ld):
    case AST_OP(s2b):
    case AST_OP(l2i):
    case AST_OP(l2c):
    case AST_OP(l2s):
    case AST_OP(l2ll):
    case AST_OP(l2f):
    case AST_OP(l2d):
    case AST_OP(l2ld):
    case AST_OP(l2b):
    case AST_OP(ll2i):
    case AST_OP(ll2c):
    case AST_OP(ll2s):
    case AST_OP(ll2l):
    case AST_OP(ll2f):
    case AST_OP(ll2d):
    case AST_OP(ll2ld):
    case AST_OP(ll2b):
    case AST_OP(f2i):
    case AST_OP(f2c):
    case AST_OP(f2s):
    case AST_OP(f2l):
    case AST_OP(f2ll):
    case AST_OP(f2d):
    case AST_OP(f2ld):
    case AST_OP(f2b):
    case AST_OP(d2i):
    case AST_OP(d2c):
    case AST_OP(d2s):
    case AST_OP(d2l):
    case AST_OP(d2ll):
    case AST_OP(d2f):
    case AST_OP(d2ld):
    case AST_OP(d2b):
    case AST_OP(ld2i):
    case AST_OP(ld2c):
    case AST_OP(ld2s):
    case AST_OP(ld2l):
    case AST_OP(ld2ll):
    case AST_OP(ld2f):
    case AST_OP(ld2d):
    case AST_OP(ld2b):
    case AST_OP(b2i):
    case AST_OP(b2c):
    case AST_OP(b2s):
    case AST_OP(b2l):
    case AST_OP(b2ll):
    case AST_OP(b2f):
    case AST_OP(b2d):
    case AST_OP(b2ld): {
      IRNode* sub = GenerateExpression(gen, unary_node->sub);
      result = GenerateConversion(gen, (ASTNode*)unary_node, sub);
      break;
    }

    case AST_OP(cast):
      if (cast_node->kind == kCastBit) {
        result = GenerateBitCast(gen, cast_node);
        break;
      }
      if (TypeIsComplex(cast_node->cast_type) ||
          TypeIsComplex(cast_node->expr->type)) {
        result = GenerateComplexCast(gen, cast_node);
        break;
      }
      if (cast_node->kind == kCastDynamic && cast_node->dynamic_runtime) {
        result = GenerateDynamicCast(gen, cast_node);
        break;
      }
      // Propagate flags down to child.  Use OR rather than assignment so that
      // flags the operand already carries are preserved.  In particular an
      // array/function/struct operand has kASTNeedAddress set during semantic
      // analysis (it decays to its address); clobbering the operand's flags
      // would drop that and cause a spurious load of the array contents.
      cast_node->expr->flags |= cast_node->base.flags;
      result = GenerateExpression(gen, cast_node->expr);
      if (TypeIsReference(cast_node->cast_type)) {
        // A reference cast (e.g. `static_cast<T&>(x)`, the core of
        // std::forward) is a glvalue: it yields the operand's object, not a
        // fresh value.  When the referent's address was requested (typically
        // when binding the cast to a reference parameter), the operand already
        // produced that address as a pointer.  Re-typing the result to the
        // scalar referent type here would make it look like a loaded value and
        // force a spurious temporary at the use site (the reference would then
        // bind to that dead temporary instead of the real object).  Preserve
        // the pointer type for scalar reference casts that want an address;
        // aggregates still expose their (struct/array) type so the callee's
        // by-reference address is taken downstream as before.
        bool wants_address = (cast_node->base.flags & kASTNeedAddress) != 0;
        bool aggregate = TypeIsStructOrUnion(node->type) ||
                         TypeIsArray(node->type) ||
                         TypeIsMemberPointerAggregate(node->type);
        if (!wants_address || aggregate) {
          IRSetType(result, node->type);
        }
        break;
      }
      // An integer narrower than the pointer extends by its own signedness,
      // as GCC and Clang define it: `(void*)-1` (MAP_FAILED) is all ones.
      // A cast shares its operand's register, whose upper bits are not
      // otherwise defined.
      if (TypeIsPointer(node->type) && TypeIsIntegral(cast_node->expr->type) &&
          !TypeIsInt128(cast_node->expr->type) && result->type != NULL &&
          result->type->size < node->type->size) {
        result = TypeIsUnsigned(cast_node->expr->type) ||
                         TypeIsBool(cast_node->expr->type)
                     ? GenerateZeroExtend(gen, node, result)
                     : GenerateSignExtend(gen, result, node);
      }
      if (TypeIsBool(node->type) && result->type != NULL &&
          !TypeIsBool(result->type)) {
        result = GenerateBooleanValue(gen, result);
        break;
      }
      result = GeneratorEmit(gen, NewIR1(IR_OP(cast), result));
      IRSetType(result, node->type);
      GenerateConstexprPointerCastMarker(gen, cast_node, result);
      break;

    case AST_OP(compound_literal):
      if ((node->flags & kASTStaticInit) == 0) {
        // Only generate code for the initialization if we are not
        // initializing a static variable.
        result = GenerateCompoundLiteral(gen, (CompoundLiteralASTNode*)node);
      } else {
        // Just emit an integer zero.
        result =
          GeneratorGetIntConstant(gen, NULL, 0);
      }
      break;
      
    case AST_OP(ptr_scale):
      result = GeneratePointerScale(gen, (PtrScaleASTNode*)node);
      break;
      
    case AST_OP(preinc):
      result = GenerateIncDec(gen, unary_node, false, true);
      break;

    case AST_OP(predec):
      result = GenerateIncDec(gen, unary_node, false, false);
      break;

    case AST_OP(postinc):
      result = GenerateIncDec(gen, unary_node, true, true);
      break;

    case AST_OP(postdec):
      result = GenerateIncDec(gen, unary_node, true, false);
      break;

    case AST_OP(init):
      if ((node->flags & kASTStaticInit) == 0) {
        // Only generate code for the initialization if we are not
        // initializing a static variable.
        result = GenerateInitialization(gen, binary_node);
      } else {
        // Just emit an integer zero.
        result =
          GeneratorGetIntConstant(gen, NULL, 0);
      }
      break;

    case AST_OP(assign):
      result = GenerateAssignment(gen, binary_node);
      break;

    case AST_OP(pluseq):
    case AST_OP(minuseq):
    case AST_OP(multeq):
    case AST_OP(diveq):
    case AST_OP(percenteq):
    case AST_OP(lshifteq):
    case AST_OP(rshifteq):
    case AST_OP(rshifteqa):
    case AST_OP(rshifteql):
    case AST_OP(andeq):
    case AST_OP(oreq):
    case AST_OP(exoreq):
      result = GenerateCompoundAssignment(gen, binary_node);
      break;

    case AST_OP(uplus):
    case AST_OP(uminus):
    case AST_OP(not):
    case AST_OP(onescomp):
      result = GenerateUnaryExpression(gen, unary_node);
      break;

    case AST_OP(subscript):
      result = GenerateIndexExpression(gen, binary_node);
      break;

    case AST_OP(call):
      result = GenerateFunctionCall(gen, vector_node);
      break;

    case AST_OP(throw):
      result = GenerateThrowExpression(gen, (ThrowASTNode*)node);
      break;

    case AST_OP(inline_call):
      result = GenerateInlineCall(gen, (InlineCallASTNode*)node);
      break;
      
    case AST_OP(contents):
      result = GenerateContentsOf(gen, unary_node);
      break;

    case AST_OP(address):
      result = GenerateAddressOf(gen, unary_node);
      break;

    case AST_OP(label_address): {
      LabelAddressASTNode* la = (LabelAddressASTNode*)node;
      LabelASTNode* lbl = (LabelASTNode*)la->label;
      assert(lbl != NULL && lbl->address_symbol != NULL);
      if (lbl->label == NULL) {
        lbl->label = lbl->named ? NewIRNamedLabel(lbl->name.value)
                                : NewIR(IR_OP(label));
      }
      GeneratorRecordAddressTakenLabel(gen, lbl->label, lbl->address_symbol);
      IRNode* var = GeneratorGetVariable(gen, lbl->address_symbol);
      result = IRSetType(GeneratorEmit(gen, NewIR1(IR_OP(addressof), var)),
                         node->type);
      break;
    }

    case AST_OP(dot):
    case AST_OP(arrow):
      result = GenerateMemberReference(gen, binary_node);
      break;

    case AST_OP(member_ptr): {
      UnaryASTNode* unary = (UnaryASTNode*)node;
      MemberPointerValue pm_value;
      if (unary->sub != NULL && unary->sub->op == AST_OP(structmember)) {
        StructMemberASTNode* member_node = (StructMemberASTNode*)unary->sub;
        StructMember* member = member_node->member;
        Struct* class_info = TypeMemberPointerClass(node->type);
        if (member != NULL && class_info != NULL &&
            MemberPointerEncodeFromMember(member, class_info, &pm_value)) {
          result = GenerateMemberPointerValue(gen, node->type, &pm_value);
          break;
        }
      }
      MemberPointerValue null_value;
      MemberPointerEncodeNull(node->type, &null_value);
      result = GenerateMemberPointerValue(gen, node->type, &null_value);
      break;
    }

    case AST_OP(sizeof):
    case AST_OP(alignof):
      if (node->op == AST_OP(sizeof) && sizeof_node->expr != NULL &&
          TypeIsVLAObject(sizeof_node->expr->type)) {
        result = sizeof_node->expr->type->info.array.size.vla.codegen_info;
        assert(result != NULL);
      } else {
        result = GeneratorGetIntConstant(gen, node->type,
                                       sizeof_node->base.value.ivalue);
      }
      break;

    case AST_OP(noexcept_expr): {
      int64_t value = 0;
      if (!EvaluateIntegerExpression(node, &value)) {
        assert(false);
      }
      result = GeneratorGetIntConstant(gen, node->type, value);
      break;
    }

    case AST_OP(logand):
    case AST_OP(logor):
      result = GenerateLogicalOperation(gen, binary_node);
      break;

    case AST_OP(question):
      result = GenerateConditionalExpression(gen, binary_node);
      break;

    case AST_OP(comma):
      if ((node->flags & kASTNeedAddress) != 0) {
        binary_node->right->flags |= kASTNeedAddress;
      }
      if ((binary_node->right->flags & kASTTemporaryCleanupCall) != 0) {
        result = GenerateTemporaryCleanupComma(gen, binary_node);
        break;
      }
      GenerateExpression(gen, binary_node->left);
      result = GenerateExpression(gen, binary_node->right);
      break;

    case AST_OP(stmt_expr): {
      // GCC statement expression: emit each statement; the value is the result
      // of the final statement when it is an expression statement.
      extern void GenerateStatement(Generator * gen, ASTNode * node);
      CompoundStatementASTNode* comp =
          (CompoundStatementASTNode*)unary_node->sub;
      size_t n = comp->statements->length;
      // An object initialized from the statement expression is the result of
      // its final expression only; the constructors of the block's locals
      // must not build into it.
      IRNode* result_address = gen->current_struct_address;
      gen->current_struct_address = NULL;
      for (size_t i = 0; i < n; i++) {
        ASTNode* stmt = comp->statements->value.p[i];
        if (i + 1 == n && stmt->op == AST_OP(expr)) {
          gen->current_struct_address = result_address;
          result =
              GenerateExpression(gen, ((ExpressionStatementASTNode*)stmt)->expr);
        } else {
          GenerateStatement(gen, stmt);
        }
      }
      gen->current_struct_address = result_address;
      if (result == NULL) {
        result =
            GeneratorGetIntConstant(gen, NULL, 0);
      }
      break;
    }

    case AST_OP(designated_init):
      result =
          GenerateExpression(gen, ((DesignatedInitializerASTNode*)node)->init);
      break;

    case AST_OP(expr_init):
      ((ExpressionInitializerASTNode*)node)->expr->flags |= node->flags;
      result =
          GenerateExpression(gen, ((ExpressionInitializerASTNode*)node)->expr);
      break;

    case AST_OP(braced_init):
      // No code to generate for this.
      break;

    case AST_OP(builtin_va_start):
      result = GenerateBuiltinVaStart(gen, vector_node);
      break;

    case AST_OP(builtin_va_arg):
      result = GenerateBuiltinVaArg(gen, vector_node);
      break;
    case AST_OP(builtin_va_end):
      result = GenerateBuiltinVaEnd(gen, vector_node);
      break;
    case AST_OP(builtin_va_copy):
      result = GenerateBuiltinVaCopy(gen, vector_node);
      break;

    case AST_OP(builtin_atomic_load):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_load));
      break;

    case AST_OP(builtin_atomic_store):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_store));
      break;

    case AST_OP(builtin_atomic_fetch_add):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_fetch_add));
      break;

    case AST_OP(builtin_atomic_fetch_sub):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_fetch_sub));
      break;

    case AST_OP(builtin_atomic_fetch_and):
      result = GenerateBuiltinAtomicFetchBitwise(gen, vector_node, IR_OP(andi));
      break;

    case AST_OP(builtin_atomic_fetch_or):
      result = GenerateBuiltinAtomicFetchBitwise(gen, vector_node, IR_OP(ori));
      break;

    case AST_OP(builtin_atomic_fetch_xor):
      result = GenerateBuiltinAtomicFetchBitwise(gen, vector_node, IR_OP(xori));
      break;

    case AST_OP(builtin_atomic_add_fetch):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_add_fetch));
      break;

    case AST_OP(builtin_atomic_sub_fetch):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_sub_fetch));
      break;

    case AST_OP(builtin_atomic_exchange):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_exchange));
      break;

    case AST_OP(builtin_atomic_compare_exchange_bool):
      result =
          GenerateBuiltinAtomicCompareExchange(gen, vector_node, false, true);
      break;

    case AST_OP(builtin_atomic_compare_exchange_val):
      result =
          GenerateBuiltinAtomicCompareExchange(gen, vector_node, false, false);
      break;

    case AST_OP(builtin_atomic_compare_exchange_n):
      result =
          GenerateBuiltinAtomicCompareExchange(gen, vector_node, true, true);
      break;

    case AST_OP(builtin_atomic_fence):
      result = GenerateBuiltinAtomic(gen, vector_node, IR_OP(atomic_fence));
      break;

    case AST_OP(builtin_expect):
      result = GenerateBuiltinExpect(gen, vector_node);
      break;

    case AST_OP(builtin_clz):
    case AST_OP(builtin_ctz):
    case AST_OP(builtin_popcount):
    case AST_OP(builtin_rotl):
    case AST_OP(builtin_rotr):
    case AST_OP(builtin_bswap):
      result = GenerateBuiltinBitOperation(gen, vector_node);
      break;

    case AST_OP(builtin_prefetch):
      result = GenerateBuiltinPrefetch(gen, vector_node);
      break;

    case AST_OP(builtin_start_lifetime):
      result = GenerateBuiltinStartLifetime(gen, vector_node);
      break;

    case AST_OP(builtin_alloca):
      result = GenerateBuiltinAlloca(gen, vector_node);
      break;

    case AST_OP(builtin_frame_address):
    case AST_OP(builtin_return_address):
      result = GenerateBuiltinFrameAddress(gen, vector_node);
      break;

    case AST_OP(builtin_observable_checkpoint):
      result = GenerateBuiltinObservableCheckpoint(gen, vector_node);
      break;

    case AST_OP(builtin_trap):
    case AST_OP(builtin_unreachable):
      result = GenerateBuiltinTerminator(gen, vector_node);
      break;

    case AST_OP(builtin_constant_p): {
      int64_t ignored = 0;
      ASTNode* arg =
          vector_node->children != NULL && vector_node->children->length > 0
              ? vector_node->children->value.p[0]
              : NULL;
      int value =
          arg != NULL && EvaluateIntegerExpression(arg, &ignored) ? 1 : 0;
      result = GeneratorGetIntConstant(gen, vector_node->base.type, value);
      break;
    }

    case AST_OP(builtin_types_compatible_p): {
      int value = 0;
      if (vector_node->children != NULL && vector_node->children->length == 2) {
        ASTNode* left_type = vector_node->children->value.p[0];
        ASTNode* right_type = vector_node->children->value.p[1];
        if (left_type != NULL && right_type != NULL &&
            left_type->type != NULL && right_type->type != NULL) {
          value = TypeCompatibleIgnoringTopLevelQualifiers(left_type->type,
                                                           right_type->type)
                      ? 1
                      : 0;
        }
      }
      result = GeneratorGetIntConstant(gen, vector_node->base.type, value);
      break;
    }

    case AST_OP(builtin_is_constant_evaluated):
      result = GeneratorGetIntConstant(
          gen, vector_node->base.type, gen->for_constant_evaluation ? 1 : 0);
      break;

    case AST_OP(builtin_source_file):
      result = GenerateBuiltinSourceFile(gen, vector_node);
      break;

    case AST_OP(builtin_source_line):
      result = GenerateBuiltinSourceLine(gen, vector_node);
      break;

    case AST_OP(builtin_source_column):
      result = GenerateBuiltinSourceColumn(gen, vector_node);
      break;

    case AST_OP(builtin_source_function):
      result = GenerateBuiltinSourceFunction(gen, vector_node);
      break;

    case AST_OP(builtin_source_pretty_function):
      result = GenerateBuiltinSourcePrettyFunction(gen, vector_node);
      break;

    case AST_OP(asm):
      // This can happen if a function containing a return asm(...)
      // is inlinec.
      result = gen->for_constant_evaluation
                   ? GenerateBuiltinTerminator(gen, (VectorASTNode*)node)
                   : GenerateAsm(gen, (AsmASTNode*)node);
      break;

    case AST_OP(reflection_constant):
    case AST_OP(token_sequence_literal): {
      ReflectionASTNode* reflection = (ReflectionASTNode*)node;
      int64_t encoded =
          reflection->value != NULL ? (int64_t)(intptr_t)reflection->value : 0;
      result = GeneratorGetIntConstant(gen, NULL, encoded);
      break;
    }
      
    default:
      fprintf(stderr, "Invalid expression AST op: %s (%d)\n", ASTOpcodeName(node->op), node->op);
      assert(false);
      break;
  }

  // During speculative constant evaluation an expression may lower to a
  // result with no type because the enclosing (constexpr) function body is not
  // yet fully analyzed -- e.g. a recursive call reached while that same body's
  // conditional operator is still mid-analysis, so its common type has not been
  // computed.  Recover gracefully instead of aborting; see
  // Compiler::constexpr_codegen_recover.
  // `braced_init` and other nodes that produce no value leave `result` NULL.
  // Speculative constant evaluation must fail the fold instead of dereferencing
  // that pointer (a `return { ... }` inside a constexpr function).
  if ((result == NULL || result->type == NULL) &&
      compiler->constexpr_codegen_recover) {
    longjmp(compiler->constexpr_codegen_abort, 1);
  }
  if (TypeIsBitInt(node->type) && (node->flags & kASTNeedAddress) == 0) {
    result = NormalizeBitIntValue(gen, result, node->type);
  }
  if (gen->temporary_cleanups.length > 0) {
    GenerateNoteTemporaryConstruction(gen, node);
  }
  assert(result->type != NULL);
  return result;
}



