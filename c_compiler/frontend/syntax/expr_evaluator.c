//
//  expr_evaluator.c
//  c_compiler
//
//  Created by David Allison on 11/3/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "expr_evaluator.h"
#include <stdio.h>
#include "assembler.h"
#include "compiler.h"
#include "concepts.h"
#include "constexpr.h"
#include "constexpr_pcode.h"
#include "fp_extended.h"
#include "reflection.h"
#include "syntax.h"
#include "type.h"

bool EvaluateFloatingPointExpressionInContext(ConstEvalContext* ctx,
                                              ASTNode* node,
                                              double* result);

static SourceLocation BuiltinSourceLocation(ASTNode* node) {
  ASTNode* current = node;
  while (current != NULL && (current->flags & kASTDefaultArgument) != 0 &&
         current->parent != NULL) {
    current = current->parent;
  }
  return current != NULL ? current->location : SOURCE_LOCATION_MISSING;
}

static Symbol* EvaluatorCallSymbol(ASTNode* node) {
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
    BinaryASTNode* access = (BinaryASTNode*)call->left;
    if (access->right != NULL && access->right->op == AST_OP(structmember)) {
      StructMember* member = ((StructMemberASTNode*)access->right)->member;
      return member != NULL ? member->symbol : NULL;
    }
  }
  return NULL;
}

static bool FunctionOwnerIsSourceLocation(TypeRecord* func) {
  Struct* owner = func != NULL ? func->info.function.cxx_member_owner : NULL;
  return owner != NULL && owner->tag_name != NULL &&
         StringEqual(owner->tag_name, "source_location") &&
         SymbolIsInStdNamespace(owner->tag_symbol);
}

static Symbol* SourceLocationReceiverCallSymbol(ASTNode* receiver) {
  if (receiver == NULL) {
    return NULL;
  }
  if (receiver->op == AST_OP(address)) {
    return SourceLocationReceiverCallSymbol(((UnaryASTNode*)receiver)->sub);
  }
  if (receiver->op == AST_OP(comma)) {
    BinaryASTNode* comma = (BinaryASTNode*)receiver;
    Symbol* right = SourceLocationReceiverCallSymbol(comma->right);
    return right != NULL ? right : SourceLocationReceiverCallSymbol(comma->left);
  }
  return EvaluatorCallSymbol(receiver);
}

static bool EvaluateSourceLocationAccessor(ASTNode* node, int64_t* result) {
  if (node == NULL || node->op != AST_OP(call) || result == NULL) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  ASTNode* receiver = NULL;
  Symbol* accessor_symbol = NULL;
  if (call->left != NULL && call->left->op == AST_OP(identifier)) {
    accessor_symbol = ((IdentifierASTNode*)call->left)->symbol;
    if (call->children != NULL && call->children->length > 0) {
      receiver = call->children->value.p[0];
      if (receiver != NULL && receiver->op == AST_OP(address)) {
        receiver = ((UnaryASTNode*)receiver)->sub;
      }
    }
  } else if (call->left != NULL &&
             (call->left->op == AST_OP(dot) ||
              call->left->op == AST_OP(arrow))) {
    BinaryASTNode* access = (BinaryASTNode*)call->left;
    receiver = access->left;
    if (access->right == NULL || access->right->op != AST_OP(structmember)) {
      return false;
    }
    StructMember* accessor = ((StructMemberASTNode*)access->right)->member;
    accessor_symbol = accessor != NULL ? accessor->symbol : NULL;
  }
  if (accessor_symbol == NULL || accessor_symbol->type == NULL ||
      !TypeIsFunction(accessor_symbol->type) ||
      !FunctionOwnerIsSourceLocation(accessor_symbol->type)) {
    return false;
  }
  bool want_line = StringEqual(&accessor_symbol->name, "line");
  bool want_column = StringEqual(&accessor_symbol->name, "column");
  if (!want_line && !want_column) {
    return false;
  }

  Symbol* receiver_symbol = SourceLocationReceiverCallSymbol(receiver);
  if (receiver_symbol == NULL || receiver_symbol->type == NULL ||
      !TypeIsFunction(receiver_symbol->type) ||
      !FunctionOwnerIsSourceLocation(receiver_symbol->type)) {
    return false;
  }
  if (StringEqual(&receiver_symbol->name, "current")) {
    int fileno = 0;
    int lineno = 0;
    int colno = 0;
    SourceLocationNumbers(BuiltinSourceLocation(receiver), &fileno, &lineno,
                          &colno);
    (void)fileno;
    *result = want_line ? lineno : colno + 1;
    return true;
  }
  if (receiver_symbol->type->info.function.is_constructor) {
    *result = 0;
    return true;
  }
  return false;
}

static int64_t NormalizeIntegerValueForType(int64_t value, TypeRecord* type) {
  if (type == NULL || !TypeIsIntegral(type)) {
    return value;
  }
  int bits =
      TypeIsBitInt(type) ? type->bit_width : (int)type->size * 8;
  if (bits <= 0 || bits >= 64) {
    return value;
  }
  uint64_t mask = (1ULL << bits) - 1ULL;
  uint64_t normalized = (uint64_t)value & mask;
  if (!TypeIsUnsigned(type) && (normalized & (1ULL << (bits - 1))) != 0) {
    normalized |= ~mask;
  }
  return (int64_t)normalized;
}

static int64_t NormalizeIntegerValueForNode(int64_t value, ASTNode* node) {
  return NormalizeIntegerValueForType(value, node != NULL ? node->type : NULL);
}

static bool IsStringLiteral(ASTNode* node) {
  return node->op == AST_OP(string) || node->op == AST_OP(string_wide);
}

static bool TypeIsUnsignedIntegral(TypeRecord* type) {
  return type != NULL && TypeIsIntegral(type) && TypeIsUnsigned(type) &&
         !TypeIsBool(type);
}

static TypeRecord* BinaryUnsignedIntegerConversionType(
    BinaryASTNode* binary_node) {
  TypeRecord* left_type = binary_node->left != NULL ? binary_node->left->type
                                                    : NULL;
  TypeRecord* right_type = binary_node->right != NULL ? binary_node->right->type
                                                      : NULL;
  bool left_unsigned = TypeIsUnsignedIntegral(left_type);
  bool right_unsigned = TypeIsUnsignedIntegral(right_type);
  if (left_unsigned && right_unsigned) {
    return left_type->size >= right_type->size ? left_type : right_type;
  }
  if (left_unsigned) {
    return left_type;
  }
  if (right_unsigned) {
    return right_type;
  }
  return NULL;
}

static bool BinaryOperandsUseFloatingPoint(BinaryASTNode* binary_node) {
  return (binary_node->left != NULL &&
          TypeIsFloatingPoint(binary_node->left->type)) ||
         (binary_node->right != NULL &&
          TypeIsFloatingPoint(binary_node->right->type));
}

static int LongDoubleEvalFormat(void) {
  return compiler != NULL ? compiler->long_double_format
                          : kFPExtFormatIEEEf128;
}

static bool EvaluateLongDoubleBits(ConstEvalContext* ctx, ASTNode* node,
                                   FPBits* bits);

static bool BinaryOperandsUseLongDouble(BinaryASTNode* binary_node) {
  return (binary_node->left != NULL &&
          TypeUsesLongDoubleRepresentation(binary_node->left->type)) ||
         (binary_node->right != NULL &&
          TypeUsesLongDoubleRepresentation(binary_node->right->type));
}

static bool CompareLongDoubleOperands(ConstEvalContext* ctx,
                                      BinaryASTNode* binary_node, int op,
                                      int64_t* result) {
  FPBits left;
  FPBits right;
  if (!EvaluateLongDoubleBits(ctx, binary_node->left, &left) ||
      !EvaluateLongDoubleBits(ctx, binary_node->right, &right)) {
    return false;
  }
  int cmp = FPCompare(left, right, LongDoubleEvalFormat());
  if (op == AST_OP(equal)) {
    *result = cmp == 0;
  } else if (op == AST_OP(noteq)) {
    *result = cmp != 0;
  } else if (op == AST_OP(less)) {
    *result = cmp < 0;
  } else if (op == AST_OP(lesseq)) {
    *result = cmp <= 0;
  } else if (op == AST_OP(greater)) {
    *result = cmp > 0;
  } else if (op == AST_OP(greatereq)) {
    *result = cmp >= 0;
  } else {
    return false;
  }
  return true;
}

static bool EvaluateOffsetofStyleAddress(ASTNode* node, int64_t* result);

// Fold a member designator rooted at a null object to its byte offset.
// FreeType's FT_FRAME_FIELD uses `offsetof(T, field[i])`, which expands to
// `&((T*)0)->field[i]`.
static bool EvaluateOffsetofDesignator(ASTNode* node, int64_t* result) {
  while (node != NULL && node->op == AST_OP(cast)) {
    node = ((CastASTNode*)node)->expr;
  }
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(arrow) || node->op == AST_OP(dot)) {
    BinaryASTNode* access = (BinaryASTNode*)node;
    if (access->right == NULL || access->right->op != AST_OP(structmember)) {
      return false;
    }
    StructMember* member = ((StructMemberASTNode*)access->right)->member;
    if (member == NULL) {
      return false;
    }
    int64_t base = 0;
    if (node->op == AST_OP(arrow)) {
      if (!EvaluateOffsetofStyleAddress(access->left, &base)) {
        return false;
      }
    } else if (!EvaluateOffsetofDesignator(access->left, &base)) {
      return false;
    }
    *result = base + member->byte_offset;
    return true;
  }
  if (node->op == AST_OP(subscript) &&
      ASTNodeGetShape(node) == kASTShapeBinary) {
    BinaryASTNode* subscript = (BinaryASTNode*)node;
    int64_t base = 0;
    int64_t index = 0;
    if (subscript->right == NULL ||
        !EvaluateIntegerExpression(subscript->right, &index)) {
      return false;
    }
    if (subscript->left != NULL && TypeIsPointer(subscript->left->type)) {
      if (!EvaluateOffsetofStyleAddress(subscript->left, &base)) {
        return false;
      }
    } else if (!EvaluateOffsetofDesignator(subscript->left, &base)) {
      return false;
    }
    if (node->type == NULL) {
      return false;
    }
    TypeRecordCalculateSize(node->type);
    *result = base + index * (int64_t)node->type->size;
    return true;
  }
  return false;
}

// Fold `&((T*)0)->member` (and nested `.` / `->` / `[]` designators) to the
// member's byte offset.  This is what `offsetof` expands to.
static bool EvaluateOffsetofStyleAddress(ASTNode* node, int64_t* result) {
  while (node != NULL && node->op == AST_OP(cast)) {
    node = ((CastASTNode*)node)->expr;
  }
  if (node == NULL) {
    return false;
  }
  if (node->op == AST_OP(number) || node->op == AST_OP(charconst)) {
    *result = ((ConstantASTNode*)node)->value.ivalue;
    return true;
  }
  if (node->op != AST_OP(address)) {
    return false;
  }
  return EvaluateOffsetofDesignator(((UnaryASTNode*)node)->sub, result);
}

// Whether |node| is a floating value the host-double evaluator can compute;
// long double keeps its own representation and is left to the integer walk.
static bool EvaluatesAsHostFloating(ASTNode* node) {
  return node != NULL && node->type != NULL &&
         TypeIsFloatingPoint(node->type) &&
         !TypeUsesLongDoubleRepresentation(node->type);
}

// Floating-integral conversion truncates toward zero; a value outside the
// 64-bit range (or NaN) is undefined and not a constant.
static bool FloatingToInteger(double value, int64_t* result) {
  if (!(value >= -9223372036854775808.0 && value < 18446744073709551616.0)) {
    return false;
  }
  *result = value >= 9223372036854775808.0 ? (int64_t)(uint64_t)value
                                           : (int64_t)value;
  return true;
}

static bool EvaluatesAsLongDouble(ASTNode* node) {
  return node != NULL && node->type != NULL &&
         TypeUsesLongDoubleRepresentation(node->type);
}

bool EvaluateLongDoubleAsDoubleInContext(ConstEvalContext* ctx, ASTNode* node,
                                         double* result) {
  FPBits bits;
  if (!EvaluateLongDoubleBits(ctx, node, &bits)) {
    return false;
  }
  *result = FPBitsToF64(bits, LongDoubleEvalFormat());
  return true;
}

static bool LongDoubleToInteger(ConstEvalContext* ctx, ASTNode* node,
                                int64_t* result) {
  FPBits bits;
  if (!EvaluateLongDoubleBits(ctx, node, &bits)) {
    return false;
  }
  int format = LongDoubleEvalFormat();
  double approx = FPBitsToF64(bits, format);
  int64_t unused;
  if (!FloatingToInteger(approx, &unused)) {
    return false;
  }
  *result = approx >= 9223372036854775808.0
                ? (int64_t)FPBitsToU64(bits, format)
                : FPBitsToI64(bits, format);
  return true;
}

bool EvaluateTruthInContext(ConstEvalContext* ctx, ASTNode* node,
                            int64_t* result) {
  FPBits long_double_bits;
  if (EvaluatesAsLongDouble(node) &&
      EvaluateLongDoubleBits(ctx, node, &long_double_bits)) {
    *result = !FPIsZero(long_double_bits, LongDoubleEvalFormat());
    return true;
  }
  if (EvaluatesAsHostFloating(node)) {
    double value;
    if (!EvaluateFloatingPointExpressionInContext(ctx, node, &value)) {
      return false;
    }
    *result = value != 0;
    return true;
  }
  // Integer evaluation of a pointer binding reads its pointee, so try the
  // pointer first.
  if (node != NULL && node->type != NULL &&
      (TypeIsPointer(node->type) || TypeIsNullPointer(node->type))) {
    if (ConstexprEvaluatePointerTruth(ctx, node, result)) {
      return true;
    }
    if (ConstexprPointerTruthHasSideEffects(node)) {
      return false;
    }
  }
  return EvaluateIntegerExpressionInContext(ctx, node, result);
}

bool EvaluateIntegerExpressionInContext(ConstEvalContext* ctx,
                                               ASTNode* node,
                                               int64_t* result) {
  if (node == NULL) {
    return false;
  }
  if (!ConstEvalStep(ctx)) {
    return false;
  }
  if (node->op == AST_OP(throw)) {
    (void)ConstexprEvaluateThrowExpression(ctx, node);
    return false;
  }
  if (node->type != NULL &&
      !TypeIsIntegral(node->type) && !TypeIsFloatingPoint(node->type)) {
    return false;
  }
  if (EvaluatesAsHostFloating(node)) {
    double value;
    return EvaluateFloatingPointExpressionInContext(ctx, node, &value) &&
           FloatingToInteger(value, result);
  }
  if (EvaluatesAsLongDouble(node) && LongDoubleToInteger(ctx, node, result)) {
    return true;
  }
  ConstantASTNode* const_node = (ConstantASTNode*)node;
  IdentifierASTNode* id_node = (IdentifierASTNode*)node;
  BinaryASTNode* binary_node = (BinaryASTNode*)node;
  UnaryASTNode* unary_node = (UnaryASTNode*)node;
  VectorASTNode* vector_node = (VectorASTNode*)node;

  int64_t left;
  int64_t right;

  switch (node->op) {
    case AST_OP(builtin_source_line): {
      int fileno = 0;
      int lineno = 0;
      int colno = 0;
      SourceLocationNumbers(BuiltinSourceLocation(node), &fileno, &lineno,
                            &colno);
      (void)fileno;
      (void)colno;
      *result = lineno;
      return true;
    }
    case AST_OP(builtin_source_column): {
      int fileno = 0;
      int lineno = 0;
      int colno = 0;
      SourceLocationNumbers(BuiltinSourceLocation(node), &fileno, &lineno,
                            &colno);
      (void)fileno;
      (void)lineno;
      *result = colno + 1;
      return true;
    }
    case AST_OP(builtin_expect):
      if (vector_node->children->length == 2 &&
          EvaluateIntegerExpressionInContext(
              ctx, vector_node->children->value.p[0], &left) &&
          EvaluateIntegerExpressionInContext(
              ctx, vector_node->children->value.p[1], &right)) {
        *result = left;
        return true;
      }
      return false;

    case AST_OP(builtin_constant_p): {
      int64_t ignored = 0;
      ASTNode* arg =
          vector_node->children != NULL && vector_node->children->length > 0
              ? vector_node->children->value.p[0]
              : NULL;
      *result = arg != NULL &&
                        EvaluateIntegerExpressionInContext(ctx, arg, &ignored)
                    ? 1
                    : 0;
      return true;
    }

    case AST_OP(builtin_types_compatible_p): {
      if (vector_node->children == NULL || vector_node->children->length != 2) {
        return false;
      }
      ASTNode* left_type = vector_node->children->value.p[0];
      ASTNode* right_type = vector_node->children->value.p[1];
      if (left_type == NULL || right_type == NULL || left_type->type == NULL ||
          right_type->type == NULL) {
        return false;
      }
      *result = TypeCompatibleIgnoringTopLevelQualifiers(left_type->type,
                                                         right_type->type)
                    ? 1
                    : 0;
      return true;
    }

    case AST_OP(builtin_is_constant_evaluated):
      // Keep the builtin in function bodies so runtime and constant evaluation
      // can disagree.  Fold only in an actual constant-evaluation context.
      if (compiler->constant_evaluation_required_depth > 0 ||
          compiler->immediate_function_context_depth > 0 ||
          (ctx != NULL && ctx->call_depth > 0)) {
        *result = 1;
        return true;
      }
      return false;

    case AST_OP(noexcept_expr):
      *result =
          !ExpressionPotentiallyThrows(((UnaryASTNode*)node)->sub);
      return true;

    case AST_OP(builtin_clz):
    case AST_OP(builtin_ctz):
    case AST_OP(builtin_popcount):
    case AST_OP(builtin_rotl):
    case AST_OP(builtin_rotr):
    case AST_OP(builtin_bswap): {
      if (vector_node->children->length == 0 ||
          !EvaluateIntegerExpressionInContext(
              ctx, vector_node->children->value.p[0], &left)) {
        return false;
      }
      ASTNode* value_node = vector_node->children->value.p[0];
      if (value_node->type == NULL || TypeIsUnknown(value_node->type) ||
          TypeContainsTemplateParameter(value_node->type)) {
        return false;
      }
      int width = value_node->type != NULL
                      ? (TypeIsBitInt(value_node->type)
                             ? value_node->type->bit_width
                             : value_node->type->size * 8)
                      : 64;
      if (node->op != AST_OP(builtin_rotl) &&
          node->op != AST_OP(builtin_rotr) &&
          node->op != AST_OP(builtin_bswap) &&
          vector_node->children->length == 2) {
        if (!EvaluateIntegerExpressionInContext(
                ctx, vector_node->children->value.p[1], &right) ||
            right <= 0 || right > 64) {
          return false;
        }
        width = (int)right;
      }
      uint64_t mask = width >= 64 ? UINT64_MAX : (UINT64_C(1) << width) - 1;
      uint64_t value = (uint64_t)left & mask;
      if (node->op == AST_OP(builtin_bswap)) {
        uint64_t swapped = value;
        if (width == 16) {
          swapped = ((value & 0x00FFu) << 8) | ((value & 0xFF00u) >> 8);
        } else if (width == 32) {
          swapped = ((value & 0x000000FFu) << 24) |
                    ((value & 0x0000FF00u) << 8) |
                    ((value & 0x00FF0000u) >> 8) |
                    ((value & 0xFF000000u) >> 24);
        } else if (width == 64) {
          swapped = ((value & UINT64_C(0x00000000000000FF)) << 56) |
                    ((value & UINT64_C(0x000000000000FF00)) << 40) |
                    ((value & UINT64_C(0x0000000000FF0000)) << 24) |
                    ((value & UINT64_C(0x00000000FF000000)) << 8) |
                    ((value & UINT64_C(0x000000FF00000000)) >> 8) |
                    ((value & UINT64_C(0x0000FF0000000000)) >> 24) |
                    ((value & UINT64_C(0x00FF000000000000)) >> 40) |
                    ((value & UINT64_C(0xFF00000000000000)) >> 56);
        }
        *result = (int64_t)swapped;
        return true;
      }
      if (node->op == AST_OP(builtin_popcount)) {
        int count = 0;
        for (; value != 0; value &= value - 1) {
          count++;
        }
        *result = count;
        return true;
      }
      if (node->op == AST_OP(builtin_clz)) {
        int count = 0;
        for (int bit = width - 1; bit >= 0 &&
                                  (value & (UINT64_C(1) << bit)) == 0;
             bit--) {
          count++;
        }
        *result = count;
        return true;
      }
      if (node->op == AST_OP(builtin_ctz)) {
        int count = 0;
        while (count < width && (value & (UINT64_C(1) << count)) == 0) {
          count++;
        }
        *result = count;
        return true;
      }
      if (vector_node->children->length != 2 ||
          !EvaluateIntegerExpressionInContext(
              ctx, vector_node->children->value.p[1], &right)) {
        return false;
      }
      int amount = (int)(right % width);
      if (amount < 0) {
        amount += width;
      }
      if (node->op == AST_OP(builtin_rotl)) {
        value = amount == 0
                    ? value
                    : ((value << amount) | (value >> (width - amount))) & mask;
      } else {
        value = amount == 0
                    ? value
                    : ((value >> amount) | (value << (width - amount))) & mask;
      }
      *result = (int64_t)value;
      return true;
    }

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
    case AST_OP(comma): {
      return ConstexprEvaluateMutationAsInteger(ctx, node, node->type, result);
    }
    case AST_OP(number):
    case AST_OP(charconst):
    case AST_OP(charwide):
      *result = const_node->value.ivalue;
      return true;
    case AST_OP(fnumber):
      *result = (int64_t)const_node->value.fvalue;
      return true;
    case AST_OP(requires_expr): {
      RequiresExpressionASTNode* requires_node =
          (RequiresExpressionASTNode*)node;
      return ConceptsEvaluateConstraint(requires_node->constraint, result);
    }
    case AST_OP(subscript):
    case AST_OP(dot):
    case AST_OP(arrow):
      return ConstexprEvaluateObjectAccessAsInteger(ctx, node, result);
    case AST_OP(contents):
      return ConstexprEvaluatePointerDereferenceAsInteger(ctx, node, result);
    case AST_OP(identifier): {
      if (ConceptsEvaluateInteger(node, result)) {
        return true;
      }
      if (ConstexprBindingAsInteger(ctx, id_node->symbol, result)) {
        return true;
      }
      if (id_node->symbol != NULL &&
          (ConstexprReferenceUsableInCurrentFunction(id_node->symbol) ||
           ConstexprIsConstantInitializedReference(id_node->symbol)) &&
          SymbolExtraOf(id_node->symbol)->constexpr_initializer != NULL) {
        ASTNode* initializer = ConstexprInitializerExpression(
            SymbolExtraOf(id_node->symbol)->constexpr_initializer);
        if (initializer != NULL && initializer != node &&
            EvaluateIntegerExpressionInContext(ctx, initializer, result)) {
          return true;
        }
      }
      // A static constexpr member can still be unevaluated when a template
      // argument names it (`Apply<T>::value` inside `integral_constant`).
      // Fold the initializer now that its operands are concrete.
      if (id_node->symbol != NULL && !id_node->symbol->flags.value_set &&
          id_node->symbol->flags.is_constexpr &&
          SymbolExtraOf(id_node->symbol)->constexpr_initializer != NULL &&
          id_node->symbol->type != NULL &&
          TypeIsIntegral(id_node->symbol->type)) {
        ASTNode* initializer = ConstexprInitializerExpression(
            SymbolExtraOf(id_node->symbol)->constexpr_initializer);
        if (initializer != NULL && initializer != node &&
            EvaluateIntegerExpressionInContext(ctx, initializer, result)) {
          id_node->symbol->value.ivalue = *result;
          id_node->symbol->flags.value_set = true;
          return true;
        }
      }
      if (StorageIs(id_node->symbol->storage, STO(assembler))) {
        // Assembler symbol, extract the value from the 'other'
        // value field.
        AssemblerSymbol* asm_sym = id_node->symbol->value.other;
        if (asm_sym == NULL) {
          return false;
        }
        if (!asm_sym->defined) {
          return false;
        }
        *result = asm_sym->value;
        return true;
      }
      TypeRecord* type = id_node->symbol->type;
      if (id_node->symbol->flags.is_constexpr &&
          id_node->symbol->flags.value_set &&
          (TypeIsIntegral(type) || TypeIsEnum(type))) {
        *result = id_node->symbol->value.ivalue;
        return true;
      }
      if (!CompilerIsCXX() && CompilerCAtLeast(kLanguageStandardC23) &&
          !id_node->symbol->flags.is_constexpr) {
        return false;
      }
      if ((GetQualifiers(type) & kQualConst) == 0) {
        return false;
      }
      if (!id_node->symbol->flags.value_set) {
        return false;
      }
      if (TypeIsIntegral(type) || TypeIsEnum(type)) {
        *result = id_node->symbol->value.ivalue;
      } else if (TypeIsFloatingPoint(type)) {
        *result = id_node->symbol->value.fvalue;
      } else {
        return false;
      }
      return true;
    }

    case AST_OP(call): {
      if (EvaluateSourceLocationAccessor(node, result)) {
        return true;
      }
      return ConstexprEvaluateCallAsInteger(ctx, node, result);
    }

    // Macros are always evaluated as the constant zero.
    case AST_OP(macro):
      *result = 0;
      return true;

#define EVAL_BINARY_OP(ast_op, op) \
    case AST_OP(ast_op): \
      if (EvaluateIntegerExpressionInContext(ctx, binary_node->left, &left) && \
          EvaluateIntegerExpressionInContext(ctx, binary_node->right, &right)) { \
        *result = NormalizeIntegerValueForNode(left op right, node); \
        return true; \
      } \
      break;

      EVAL_BINARY_OP(plus, +)
      EVAL_BINARY_OP(minus, -)
      EVAL_BINARY_OP(mult, *)


    case AST_OP(div):
      if (EvaluateIntegerExpressionInContext(ctx, binary_node->left, &left) &&
          EvaluateIntegerExpressionInContext(ctx, binary_node->right, &right)) {
        if (right == 0) {
          return false;
        }
        TypeRecord* unsigned_type =
            BinaryUnsignedIntegerConversionType(binary_node);
        if (unsigned_type != NULL) {
          uint64_t uleft =
              (uint64_t)NormalizeIntegerValueForType(left, unsigned_type);
          uint64_t uright =
              (uint64_t)NormalizeIntegerValueForType(right, unsigned_type);
          *result = (int64_t)(uleft / uright);
        } else {
          *result = left / right;
        }
        return true;
      }
      break;

    case AST_OP(mod):
      if (EvaluateIntegerExpressionInContext(ctx, binary_node->left, &left) &&
          EvaluateIntegerExpressionInContext(ctx, binary_node->right, &right)) {
        if (right == 0) {
          return false;
        }
        TypeRecord* unsigned_type =
            BinaryUnsignedIntegerConversionType(binary_node);
        if (unsigned_type != NULL) {
          uint64_t uleft =
              (uint64_t)NormalizeIntegerValueForType(left, unsigned_type);
          uint64_t uright =
              (uint64_t)NormalizeIntegerValueForType(right, unsigned_type);
          *result = (int64_t)(uleft % uright);
        } else {
          *result = left % right;
        }
        return true;
      }
      break;

      EVAL_BINARY_OP(lshift, <<)
      EVAL_BINARY_OP(rshifta, >>)

  
    case AST_OP(rshiftl):
      if (EvaluateIntegerExpressionInContext(ctx, binary_node->left, &left) &&
          EvaluateIntegerExpressionInContext(ctx, binary_node->right, &right)) {
        *result = (uint64_t)left >> right;
        return true;
      }
      break;

    case AST_OP(less):
    case AST_OP(lesseq):
    case AST_OP(greater):
    case AST_OP(greatereq):
      if (ConstexprEvaluatePointerComparison(ctx, node, result)) {
        return true;
      }
      if (BinaryOperandsUseLongDouble(binary_node) &&
          CompareLongDoubleOperands(ctx, binary_node, node->op, result)) {
        return true;
      }
      if (BinaryOperandsUseFloatingPoint(binary_node)) {
        double fleft;
        double fright;
        if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left,
                                                     &fleft) &&
            EvaluateFloatingPointExpressionInContext(ctx, binary_node->right,
                                                     &fright)) {
          if (node->op == AST_OP(less)) {
            *result = fleft < fright;
          } else if (node->op == AST_OP(lesseq)) {
            *result = fleft <= fright;
          } else if (node->op == AST_OP(greater)) {
            *result = fleft > fright;
          } else {
            *result = fleft >= fright;
          }
          return true;
        }
        break;
      }
      if (ConstexprCompareInt128Operands(ctx, node, result)) {
        return true;
      }
      if (EvaluateIntegerExpressionInContext(ctx, binary_node->left, &left) &&
          EvaluateIntegerExpressionInContext(ctx, binary_node->right, &right)) {
        TypeRecord* unsigned_type =
            BinaryUnsignedIntegerConversionType(binary_node);
        if (unsigned_type != NULL) {
          uint64_t uleft =
              (uint64_t)NormalizeIntegerValueForType(left, unsigned_type);
          uint64_t uright =
              (uint64_t)NormalizeIntegerValueForType(right, unsigned_type);
          if (node->op == AST_OP(less)) {
            *result = uleft < uright;
          } else if (node->op == AST_OP(lesseq)) {
            *result = uleft <= uright;
          } else if (node->op == AST_OP(greater)) {
            *result = uleft > uright;
          } else {
            *result = uleft >= uright;
          }
        } else {
          if (node->op == AST_OP(less)) {
            *result = left < right;
          } else if (node->op == AST_OP(lesseq)) {
            *result = left <= right;
          } else if (node->op == AST_OP(greater)) {
            *result = left > right;
          } else {
            *result = left >= right;
          }
        }
        return true;
      }
      break;

    case AST_OP(equal):
    case AST_OP(noteq):
      if ((binary_node->left != NULL && binary_node->left->type != NULL &&
           TypeContainsReflection(binary_node->left->type)) ||
          (binary_node->right != NULL && binary_node->right->type != NULL &&
           TypeContainsReflection(binary_node->right->type))) {
        ReflectionValue* left_reflection =
            ConstexprEvaluateReflectionExpression(ctx, binary_node->left);
        ReflectionValue* right_reflection =
            ConstexprEvaluateReflectionExpression(ctx, binary_node->right);
        if (left_reflection != NULL && right_reflection != NULL) {
          bool equal =
              ReflectionValueEqual(left_reflection, right_reflection);
          *result = node->op == AST_OP(equal) ? equal : !equal;
          return true;
        }
      }
      if (ConstexprEvaluatePointerComparison(ctx, node, result)) {
        return true;
      }
      if (BinaryOperandsUseLongDouble(binary_node) &&
          CompareLongDoubleOperands(ctx, binary_node, node->op, result)) {
        return true;
      }
      if (BinaryOperandsUseFloatingPoint(binary_node)) {
        double fleft;
        double fright;
        if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left,
                                                     &fleft) &&
            EvaluateFloatingPointExpressionInContext(ctx, binary_node->right,
                                                     &fright)) {
          *result = node->op == AST_OP(equal) ? fleft == fright
                                              : fleft != fright;
          return true;
        }
        break;
      }
      if (ConstexprCompareInt128Operands(ctx, node, result)) {
        return true;
      }
      if (EvaluateIntegerExpressionInContext(ctx, binary_node->left, &left) &&
          EvaluateIntegerExpressionInContext(ctx, binary_node->right, &right)) {
        TypeRecord* unsigned_type =
            BinaryUnsignedIntegerConversionType(binary_node);
        if (unsigned_type != NULL) {
          uint64_t uleft =
              (uint64_t)NormalizeIntegerValueForType(left, unsigned_type);
          uint64_t uright =
              (uint64_t)NormalizeIntegerValueForType(right, unsigned_type);
          *result = node->op == AST_OP(equal) ? uleft == uright
                                              : uleft != uright;
        } else {
          *result = node->op == AST_OP(equal) ? left == right : left != right;
        }
        return true;
      }
      break;
      EVAL_BINARY_OP(and, &)
      EVAL_BINARY_OP(bitor, |)
      EVAL_BINARY_OP(exor, ^)

#define EVAL_UNARY_OP(ast_op, op) \
case AST_OP(ast_op): \
      if (EvaluateIntegerExpressionInContext(ctx, unary_node->sub, &left)) { \
        *result = NormalizeIntegerValueForNode(op left, node); \
        return true; \
      } \
      break;
      
      EVAL_UNARY_OP(uminus, -)
      EVAL_UNARY_OP(uplus, +)
      EVAL_UNARY_OP(onescomp, ~)
      EVAL_UNARY_OP(b2c, (char))
      EVAL_UNARY_OP(i2c, (char))
      EVAL_UNARY_OP(s2c, (char))
      EVAL_UNARY_OP(l2c, (char))
      EVAL_UNARY_OP(ll2c, (char))
      EVAL_UNARY_OP(c2b, (_Bool))

    case AST_OP(not):
      if (EvaluateTruthInContext(ctx, unary_node->sub, &left)) {
        *result = NormalizeIntegerValueForNode(!left, node);
        return true;
      }
      break;

    case AST_OP(logand):
      if (BinaryOperandsUseFloatingPoint(binary_node)) {
        double fleft;
        double fright;
        if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left,
                                                     &fleft)) {
          if (fleft == 0) {
            *result = 0;
            return true;
          }
          if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->right,
                                                       &fright)) {
            *result = fright != 0;
            return true;
          }
        }
        break;
      }
      if (EvaluateTruthInContext(ctx, binary_node->left, &left)) {
        if (left == 0) {
          *result = 0;
          return true;
        }
        if (EvaluateTruthInContext(ctx, binary_node->right, &right)) {
          *result = right != 0;
          return true;
        }
        // `assert(cond && "message")` uses the string as a boolean.  A string
        // literal is a non-null pointer, so the condition is true whenever
        // `cond` is.
        if (binary_node->right != NULL &&
            IsStringLiteral(binary_node->right)) {
          *result = 1;
          return true;
        }
      }
      break;

    case AST_OP(logor):
      if (BinaryOperandsUseFloatingPoint(binary_node)) {
        double fleft;
        double fright;
        if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left,
                                                     &fleft)) {
          if (fleft != 0) {
            *result = 1;
            return true;
          }
          if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->right,
                                                       &fright)) {
            *result = fright != 0;
            return true;
          }
        }
        break;
      }
      if (EvaluateTruthInContext(ctx, binary_node->left, &left)) {
        if (left == 0) {
          if (EvaluateTruthInContext(ctx, binary_node->right, &right)) {
            *result = right != 0;
            return true;
          }
          if (binary_node->right != NULL &&
              IsStringLiteral(binary_node->right)) {
            *result = 1;
            return true;
          }
        } else {
          *result = 1;
          return true;
        }
      }
      break;

    case AST_OP(question):
      if (binary_node->right == NULL ||
          binary_node->right->op != AST_OP(colon)) {
        break;
      }
      if (EvaluateTruthInContext(ctx, binary_node->left, &left)) {
        // Depending on the value of left (the left for the ? operator) we
        // either evaluate the left or right of the colon operator (right right
        // node of the ? operator).
        if (left != 0) {
          node = ((BinaryASTNode*)binary_node->right)->left;
        } else {
          node = ((BinaryASTNode*)binary_node->right)->right;
        }
        if (node != NULL &&
            EvaluateIntegerExpressionInContext(ctx, node, &left)) {
          *result = left;
          return true;
        }
      }
      break;

    case AST_OP(ptr_scale): {
      PtrScaleASTNode* scale = (PtrScaleASTNode*)node;
      if (scale->scale_op == AST_OP(div) &&
          ConstexprEvaluatePointerDifference(ctx, scale->expr, result)) {
        return true;
      }
      if (!EvaluateIntegerExpressionInContext(ctx, scale->expr, &left)) {
        break;
      }
      int64_t element_size =
          scale->ref_type != NULL && scale->ref_type->size > 0
              ? scale->ref_type->size
              : 1;
      if (scale->scale_op == AST_OP(mult)) {
        *result = NormalizeIntegerValueForNode(left * element_size, node);
        return true;
      }
      if (scale->scale_op == AST_OP(div)) {
        *result = NormalizeIntegerValueForNode(left / element_size, node);
        return true;
      }
      break;
    }

    case AST_OP(cast): {
      CastASTNode* c = (CastASTNode*)node;
      if (c->kind == kCastBit) {
        return ConstexprEvaluateBitCastAsInteger(ctx, node, result);
      }
      // A string literal converted to bool is non-null. Any other integer
      // conversion yields the literal's address, which is not a compile-time
      // integer (`(long)"abc"` must not fold to 1); leave it to codegen.
      if (c->expr != NULL && IsStringLiteral(c->expr) &&
          c->cast_type != NULL && TypeIsBool(c->cast_type)) {
        *result = 1;
        return true;
      }
      if (c->cast_type != NULL && TypeIsBool(c->cast_type) &&
          EvaluatesAsHostFloating(c->expr)) {
        return EvaluateTruthInContext(ctx, c->expr, result);
      }
      if (EvaluateIntegerExpressionInContext(ctx, c->expr, &left)) {
        *result = NormalizeIntegerValueForType(left, c->cast_type);
        return true;
      }
      if (c->cast_type != NULL && TypeIsBool(c->cast_type) &&
          ConstexprEvaluatePointerTruth(ctx, c->expr, &left)) {
        *result = left;
        return true;
      }
      // `offsetof` expands to `(size_t)(&((T*)0)->member)`.  The address
      // operand is a pointer, so the recursive integer walk rejects it;
      // fold the null-base member offset here instead.
      if (TypeIsIntegral(c->cast_type) &&
          EvaluateOffsetofStyleAddress(c->expr, &left)) {
        *result = NormalizeIntegerValueForType(left, c->cast_type);
        return true;
      }
      break;
    }

 
    // Conversions.
    case AST_OP(i2b):
    case AST_OP(s2b):
    case AST_OP(l2b):
    case AST_OP(ll2b):
    case AST_OP(f2b):
    case AST_OP(d2b):
    case AST_OP(ld2b):
      if (EvaluateTruthInContext(ctx, unary_node->sub, &left)) {
        *result = left != 0 ? 1 : 0;
        return true;
      }
      break;

      
      EVAL_UNARY_OP(b2i, (int))
      EVAL_UNARY_OP(c2i, (int))
      EVAL_UNARY_OP(s2i, (int))
      EVAL_UNARY_OP(l2i, (int))
      EVAL_UNARY_OP(ll2i, (int))
      EVAL_UNARY_OP(f2i, (int))
      EVAL_UNARY_OP(d2i, (int))
      EVAL_UNARY_OP(ld2i, (int))

      EVAL_UNARY_OP(b2s, (short))
      EVAL_UNARY_OP(c2s, (short))
      EVAL_UNARY_OP(i2s, (short))
      EVAL_UNARY_OP(l2s, (short))
      EVAL_UNARY_OP(ll2s, (short))
      EVAL_UNARY_OP(f2s, (short))
      EVAL_UNARY_OP(d2s, (short))
      EVAL_UNARY_OP(ld2s, (short))

      EVAL_UNARY_OP(b2l, (long))
      EVAL_UNARY_OP(c2l, (long))
      EVAL_UNARY_OP(i2l, (long))
      EVAL_UNARY_OP(s2l, (long))
      EVAL_UNARY_OP(ll2l, (long))
      EVAL_UNARY_OP(f2l, (long))
      EVAL_UNARY_OP(d2l, (long))
      EVAL_UNARY_OP(ld2l, (long))

 
      EVAL_UNARY_OP(b2ll, (long long))
      EVAL_UNARY_OP(c2ll, (long long))
      EVAL_UNARY_OP(i2ll, (long long))
      EVAL_UNARY_OP(s2ll, (long long))
      EVAL_UNARY_OP(l2ll, (long long))
      EVAL_UNARY_OP(f2ll, (long long))
      EVAL_UNARY_OP(d2ll, (long long))
      EVAL_UNARY_OP(ld2ll, (long long))

    case AST_OP(sizeof):
    case AST_OP(alignof): {
      SizeofASTNode* snode = (SizeofASTNode*)node;
      if (snode->is_pack_size) {
        return false;
      }
      if (TypeContainsTemplateParameter(snode->type_operand) ||
          (snode->expr != NULL &&
           ExpressionIsTemplateDependent(snode->expr))) {
        return false;
      }
      if (snode->expr != NULL && TypeIsVLAObject(snode->expr->type)) {
        return false;
      }
      if (snode->expr != NULL) {
        TypeRecord* operand_type = snode->expr->type;
        if (snode->expr->op == AST_OP(identifier)) {
          IdentifierASTNode* id = (IdentifierASTNode*)snode->expr;
          if (id->symbol != NULL && id->symbol->type != NULL) {
            operand_type = id->symbol->type;
          }
        }
        // An operand that has not been analyzed yet has no size to report.
        if (operand_type == NULL) {
          return false;
        }
        if (CompilerIsCXX() && TypeIsReference(operand_type)) {
          operand_type = operand_type->next;
        }
        if (operand_type != NULL && TypeIsArray(operand_type) &&
            operand_type->info.array.is_flexible) {
          return false;
        }
        // `sizeof` of a forward-declared class has no value to fold.  During
        // template instantiation the incomplete-type diagnostic is suppressed,
        // and folding the placeholder size as 0 would cache a wrong non-type
        // argument (`PaddedEnd<Foo>` before `Foo` is defined).
        if (TypeIncompleteObjectClass(operand_type, false) != NULL) {
          return false;
        }
        if (operand_type != NULL && !TypeIsVLAObject(operand_type)) {
          TypeRecordCalculateSize(operand_type);
          *result = node->op == AST_OP(alignof)
                        ? TypeRecordAlignment(operand_type)
                        : operand_type->size;
          return true;
        }
      }
      *result = snode->base.value.ivalue;
      return true;
    }

    case AST_OP(expr_init): {
      ExpressionInitializerASTNode* e = (ExpressionInitializerASTNode*)node;
      return EvaluateIntegerExpressionInContext(ctx, e->expr, result);
      break;
    }
    default:
      return false;
  }
  return false;
}

#undef EVAL_BINARY_OP
#undef EVAL_UNARY_OP

bool EvaluateIntegerExpression(ASTNode* node, int64_t* result) {
  if (node != NULL && TypeIsNullPointer(node->type)) {
    return false;
  }
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  bool ok = EvaluateIntegerExpressionInContext(&ctx, node, result);
  ok = ok && !ConstEvalContextHasLiveAllocation(&ctx);
  ConstEvalContextDestruct(&ctx);
  return ok;
}

bool EvaluateTruthExpression(ASTNode* node, int64_t* result) {
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  bool ok = EvaluateTruthInContext(&ctx, node, result);
  ok = ok && !ConstEvalContextHasLiveAllocation(&ctx);
  ConstEvalContextDestruct(&ctx);
  return ok;
}

bool EvaluateFloatingPointExpression(ASTNode* node, double* result) {
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  bool ok = EvaluateFloatingPointExpressionInContext(&ctx, node, result);
  ok = ok && !ConstEvalContextHasLiveAllocation(&ctx);
  ConstEvalContextDestruct(&ctx);
  return ok;
}

static bool EvaluateLongDoubleBits(ConstEvalContext* ctx, ASTNode* node,
                                   FPBits* bits);

bool EvaluateLongDoubleExpression(ASTNode* node, FPBits* result) {
  ConstEvalContext ctx;
  ConstEvalContextInit(&ctx);
  bool ok = EvaluateLongDoubleBits(&ctx, node, result);
  if (!ok) {
    double value = 0;
    ok = EvaluateFloatingPointExpressionInContext(&ctx, node, &value);
    if (ok) {
      *result = FPBitsFromF64(value, LongDoubleEvalFormat());
    }
  }
  ok = ok && !ConstEvalContextHasLiveAllocation(&ctx);
  ConstEvalContextDestruct(&ctx);
  return ok;
}

bool EvaluateScalarConstantForSymbol(Symbol* symbol, ASTNode* initializer) {
  if (symbol == NULL || symbol->type == NULL || initializer == NULL) {
    return false;
  }
  initializer = ConstexprInitializerExpression(initializer);
  if (initializer == NULL) {
    return false;
  }
  // `T x{}` value-initializes a scalar to zero.
  if (initializer->op == AST_OP(braced_init) &&
      (((BracedInitializerASTNode*)initializer)->initializers == NULL ||
       ((BracedInitializerASTNode*)initializer)->initializers->length == 0) &&
      (TypeIsIntegral(symbol->type) || TypeIsFloatingPoint(symbol->type) ||
       TypeIsPointer(symbol->type) || TypeIsNullPointer(symbol->type))) {
    if (TypeIsFloatingPoint(symbol->type)) {
      symbol->value.fvalue = 0;
    } else {
      symbol->value.ivalue = 0;
    }
    symbol->flags.value_set = true;
    return true;
  }
  // A non-dependent result type does not make a dependent initializer safe to
  // cache.  For example, `constexpr size_t n = sizeof(T)` must be evaluated
  // separately for every specialization rather than retaining the template
  // pattern's placeholder size.
  if (ExpressionIsTemplateDependent(initializer)) {
    symbol->flags.value_set = false;
    return false;
  }
  if (TypeIsInt128(symbol->type)) {
    // The symbol value holds only the low word; the full value is kept as a
    // folded constant for EvaluateInt128Expression.
    int64_t lo = 0;
    int64_t hi = 0;
    symbol->flags.value_set = EvaluateInt128Constant(initializer, &lo, &hi);
    if (symbol->flags.value_set) {
      symbol->value.ivalue = lo;
      if (SymbolExtraOf(symbol)->constexpr_initializer == NULL) {
        SymbolMutableExtra(symbol)->constexpr_initializer =
            NewInt128ConstantASTNode(lo, hi, symbol->type,
                                     initializer->location);
      }
    }
    return symbol->flags.value_set;
  }
  if (TypeIsIntegral(symbol->type) || TypeIsEnum(symbol->type)) {
    symbol->flags.value_set =
        EvaluateIntegerExpression(initializer, &symbol->value.ivalue);
    return symbol->flags.value_set;
  }
  if (TypeIsFloatingPoint(symbol->type)) {
    symbol->flags.value_set =
        EvaluateFloatingPointExpression(initializer, &symbol->value.fvalue);
    return symbol->flags.value_set;
  }
  if (TypeIsPointer(symbol->type) || TypeIsNullPointer(symbol->type)) {
    // `constexpr auto p = (int*)nullptr;` keeps the cast the declarator
    // would otherwise have applied.
    while (initializer->op == AST_OP(cast) &&
           ((CastASTNode*)initializer)->expr != NULL &&
           (TypeIsPointer(((CastASTNode*)initializer)->cast_type) ||
            TypeIsNullPointer(((CastASTNode*)initializer)->cast_type))) {
      initializer = ((CastASTNode*)initializer)->expr;
    }
    // Every `std::nullptr_t` value is the null pointer (`= S::shared_destroy`
    // where that member is `static constexpr auto shared_destroy = nullptr`).
    bool null_constant =
        (initializer->op == AST_OP(number) &&
         ((ConstantASTNode*)initializer)->value.ivalue == 0) ||
        (initializer->op == AST_OP(identifier) &&
         TypeIsNullPointer(initializer->type));
    if (null_constant) {
      symbol->value.ivalue = 0;
      symbol->flags.value_set = true;
      return true;
    }
  }
  return false;
}

static bool EvaluateLongDoubleBits(ConstEvalContext* ctx, ASTNode* node,
                                   FPBits* bits) {
  if (node == NULL || bits == NULL) {
    return false;
  }
  if (!ConstEvalStep(ctx)) {
    return false;
  }
  int format = LongDoubleEvalFormat();
  if (node->op == AST_OP(fnumber)) {
    *bits = FPBitsFromF64(((ConstantASTNode*)node)->value.fvalue, format);
    return true;
  }
  if (node->op == AST_OP(call)) {
    double value;
    if (!ConstexprEvaluateCallAsFloating(ctx, node, &value)) {
      return false;
    }
    *bits = FPBitsFromF64(value, format);
    return true;
  }
  if (node->op == AST_OP(identifier)) {
    IdentifierASTNode* id = (IdentifierASTNode*)node;
    double value;
    // Constexpr bindings (parameters and locals of the function being
    // evaluated) are carried as host doubles.
    if (id->symbol != NULL &&
        ConstexprBindingAsFloating(ctx, id->symbol, &value)) {
      *bits = FPBitsFromF64(value, format);
      return true;
    }
    if (id->symbol == NULL || !id->symbol->flags.value_set) {
      return false;
    }
    *bits = FPBitsFromF64(id->symbol->value.fvalue, format);
    return true;
  }
  if (node->op == AST_OP(dot) || node->op == AST_OP(arrow) ||
      node->op == AST_OP(subscript) || node->op == AST_OP(contents)) {
    double value;
    bool ok = node->op == AST_OP(contents)
                  ? ConstexprEvaluatePointerDereferenceAsFloating(ctx, node,
                                                                  &value)
                  : ConstexprEvaluateObjectAccessAsFloating(ctx, node, &value);
    if (!ok) {
      return false;
    }
    *bits = FPBitsFromF64(value, format);
    return true;
  }
  if (node->op == AST_OP(plus) || node->op == AST_OP(minus) ||
      node->op == AST_OP(mult) || node->op == AST_OP(div)) {
    BinaryASTNode* binary = (BinaryASTNode*)node;
    FPBits left;
    FPBits right;
    if (!EvaluateLongDoubleBits(ctx, binary->left, &left) ||
        !EvaluateLongDoubleBits(ctx, binary->right, &right)) {
      return false;
    }
    if (node->op == AST_OP(plus)) {
      *bits = FPAdd(left, right, format);
    } else if (node->op == AST_OP(minus)) {
      *bits = FPSub(left, right, format);
    } else if (node->op == AST_OP(mult)) {
      *bits = FPMul(left, right, format);
    } else {
      *bits = FPDiv(left, right, format);
    }
    return true;
  }
  if (node->op == AST_OP(uminus) || node->op == AST_OP(uplus)) {
    UnaryASTNode* unary = (UnaryASTNode*)node;
    if (!EvaluateLongDoubleBits(ctx, unary->sub, bits)) {
      return false;
    }
    if (node->op == AST_OP(uminus)) {
      *bits = FPNeg(*bits, format);
    }
    return true;
  }
  if (node->op == AST_OP(cast)) {
    CastASTNode* cast = (CastASTNode*)node;
    ASTNode* expr = cast->expr;
    if (cast->kind == kCastBit) {
      return false;
    }
    if (expr != NULL && TypeUsesLongDoubleRepresentation(expr->type)) {
      return EvaluateLongDoubleBits(ctx, expr, bits);
    }
    if (expr != NULL && TypeIsIntegral(expr->type)) {
      int64_t ivalue = 0;
      if (!EvaluateIntegerExpressionInContext(ctx, expr, &ivalue)) {
        return false;
      }
      *bits = TypeIsUnsigned(expr->type)
                  ? FPBitsFromU64((uint64_t)ivalue, format)
                  : FPBitsFromI64(ivalue, format);
      return true;
    }
    double value = 0;
    if (!EvaluateFloatingPointExpressionInContext(ctx, expr, &value)) {
      return false;
    }
    *bits = FPBitsFromF64(value, format);
    return true;
  }
  if (node->op == AST_OP(expr_init)) {
    return EvaluateLongDoubleBits(
        ctx, ((ExpressionInitializerASTNode*)node)->expr, bits);
  }
  if (node->op == AST_OP(i2ld) || node->op == AST_OP(ll2ld) ||
      node->op == AST_OP(l2ld) || node->op == AST_OP(s2ld) ||
      node->op == AST_OP(b2ld)) {
    int64_t ivalue = 0;
    ASTNode* sub = ((UnaryASTNode*)node)->sub;
    if (!EvaluateIntegerExpressionInContext(ctx, sub, &ivalue)) {
      return false;
    }
    *bits = sub->type != NULL && TypeIsUnsigned(sub->type)
                ? FPBitsFromU64((uint64_t)ivalue, format)
                : FPBitsFromI64(ivalue, format);
    return true;
  }
  if (node->op == AST_OP(f2ld) || node->op == AST_OP(d2ld)) {
    double value = 0;
    if (!EvaluateFloatingPointExpressionInContext(
            ctx, ((UnaryASTNode*)node)->sub, &value)) {
      return false;
    }
    *bits = FPBitsFromF64(value, format);
    return true;
  }
  return false;
}

static bool EvaluateFloatingPointValueInContext(ConstEvalContext* ctx,
                                                ASTNode* node, double* result);

// A float-typed result is a float even though it is carried in a double.
bool EvaluateFloatingPointExpressionInContext(ConstEvalContext* ctx,
                                              ASTNode* node, double* result) {
  if (!EvaluateFloatingPointValueInContext(ctx, node, result)) {
    return false;
  }
  if (node->type != NULL && TypeIsFloatingPoint(node->type) &&
      node->type->size == sizeof(float)) {
    *result = (double)(float)*result;
  }
  return true;
}

static bool EvaluateFloatingPointValueInContext(ConstEvalContext* ctx,
                                                ASTNode* node, double* result) {
  if (node == NULL) {
    return false;
  }
  if (!ConstEvalStep(ctx)) {
    return false;
  }
  if (node->op == AST_OP(throw)) {
    (void)ConstexprEvaluateThrowExpression(ctx, node);
    return false;
  }
  if (node->type == NULL) {
    return false;
  }
  if (!TypeIsIntegral(node->type) && !TypeIsFloatingPoint(node->type)) {
    return false;
  }
  if (TypeUsesLongDoubleRepresentation(node->type) &&
      node->op != AST_OP(fnumber)) {
    // Do not fold distinct long double through host double.  Semantic
    // analysis would replace 1.0L + tiny with 1.0 and destroy the extra
    // bits that constexpr p-code is supposed to keep.
    return false;
  }
  ConstantASTNode* const_node = (ConstantASTNode*)node;
  IdentifierASTNode* id_node = (IdentifierASTNode*)node;
  BinaryASTNode* binary_node = (BinaryASTNode*)node;
  UnaryASTNode* unary_node = (UnaryASTNode*)node;

  double left;
  double right;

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
    case AST_OP(comma): {
      return ConstexprEvaluateMutationAsFloating(ctx, node, node->type, result);
    }
    case AST_OP(number):
    case AST_OP(charconst):
      *result = TypeIsUnsigned(node->type)
                    ? (double)(uint64_t)const_node->value.ivalue
                    : (double)const_node->value.ivalue;
      return true;
    case AST_OP(fnumber):
      *result = const_node->value.fvalue;
      return true;
    case AST_OP(subscript):
    case AST_OP(dot):
    case AST_OP(arrow):
      return ConstexprEvaluateObjectAccessAsFloating(ctx, node, result);
    case AST_OP(contents):
      return ConstexprEvaluatePointerDereferenceAsFloating(ctx, node, result);
    case AST_OP(identifier): {
      if (ConstexprBindingAsFloating(ctx, id_node->symbol, result)) {
        return true;
      }
      if (ConstexprIsConstantInitializedReference(id_node->symbol)) {
        ASTNode* initializer = ConstexprInitializerExpression(
            SymbolExtraOf(id_node->symbol)->constexpr_initializer);
        if (initializer != NULL && initializer != node &&
            EvaluateFloatingPointExpressionInContext(ctx, initializer,
                                                     result)) {
          return true;
        }
      }
      TypeRecord* type = id_node->symbol->type;
      if (!CompilerIsCXX() && CompilerCAtLeast(kLanguageStandardC23) &&
          !id_node->symbol->flags.is_constexpr) {
        return false;
      }
      if ((GetQualifiers(type) & kQualConst) == 0) {
        return false;
      }
      if (!id_node->symbol->flags.value_set) {
        return false;
      }
      if (TypeIsIntegral(type)) {
        *result = TypeIsUnsigned(type)
                      ? (double)(uint64_t)id_node->symbol->value.ivalue
                      : (double)id_node->symbol->value.ivalue;
      } else if (TypeIsFloatingPoint(type)) {
        *result = id_node->symbol->value.fvalue;
      } else {
        return false;
      }
      return true;
    }

    case AST_OP(call): {
      return ConstexprEvaluateCallAsFloating(ctx, node, result);
    }

#define EVAL_BINARY_OP(ast_op, op) \
  case AST_OP(ast_op): \
    if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left, &left) && \
        EvaluateFloatingPointExpressionInContext(ctx, binary_node->right, &right)) { \
      *result = left op right; \
      return true; \
    } \
    break;

      EVAL_BINARY_OP(plus, +)
      EVAL_BINARY_OP(minus, -)
      EVAL_BINARY_OP(mult, *)
      
    case AST_OP(div):
      if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left, &left) &&
          EvaluateFloatingPointExpressionInContext(ctx, binary_node->right, &right)) {
        // IEEE floating division by zero is a constant: infinity, or NaN when
        // the dividend is also zero.  Integer division by zero is rejected in
        // the integer evaluator.
        *result = left / right;
        return true;
      }
      break;

      EVAL_BINARY_OP(less, <)
      EVAL_BINARY_OP(lesseq, <=)
      EVAL_BINARY_OP(greater, >)
      EVAL_BINARY_OP(greatereq, >=)
      EVAL_BINARY_OP(equal, ==)
      EVAL_BINARY_OP(noteq, !=)

#define EVAL_UNARY_OP(ast_op, op) \
  case AST_OP(ast_op): \
    if (EvaluateFloatingPointExpressionInContext(ctx, unary_node->sub, &left)) { \
      *result = op left; \
      return true; \
    } \
  break;
      
      EVAL_UNARY_OP(uminus, -)
      EVAL_UNARY_OP(uplus, +)
      EVAL_UNARY_OP(not, !)


    case AST_OP(logand):
      if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left, &left)) {
        if (left == 0) {
          *result = 0;
          return true;
        }
        if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->right, &right)) {
          *result = right != 0;
          return true;
        }
      }
      break;

    case AST_OP(logor):
      if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->left, &left)) {
        if (left == 0) {
          if (EvaluateFloatingPointExpressionInContext(ctx, binary_node->right, &right)) {
            *result = right != 0;
            return true;
          }
        } else {
          *result = 1;
          return true;
        }
      }
      break;

    case AST_OP(question):
      if (binary_node->right == NULL ||
          binary_node->right->op != AST_OP(colon)) {
        break;
      }
      bool condition_ok;
      if (binary_node->left != NULL && binary_node->left->type != NULL &&
          (TypeIsPointer(binary_node->left->type) ||
           TypeIsNullPointer(binary_node->left->type))) {
        int64_t condition = 0;
        condition_ok =
            EvaluateTruthInContext(ctx, binary_node->left, &condition);
        left = condition;
      } else {
        condition_ok = EvaluateFloatingPointExpressionInContext(
            ctx, binary_node->left, &left);
      }
      if (condition_ok) {
        // Depending on the value of left (the left for the ? operator) we
        // either evaluate the left or right of the colon operator (right right
        // node of the ? operator).
        if (left != 0) {
          node = ((BinaryASTNode*)binary_node->right)->left;
        } else {
          node = ((BinaryASTNode*)binary_node->right)->right;
        }
        if (node != NULL &&
            EvaluateFloatingPointExpressionInContext(ctx, node, &left)) {
          *result = left;
          return true;
        }
      }
      break;

    case AST_OP(cast): {
      CastASTNode* c = (CastASTNode*)node;
      if (c->kind == kCastBit) {
        return ConstexprEvaluateBitCastAsFloating(ctx, node, result);
      }
      if (EvaluatesAsLongDouble(c->expr)) {
        return EvaluateLongDoubleAsDoubleInContext(ctx, c->expr, result);
      }
      if (EvaluateFloatingPointExpressionInContext(ctx, c->expr, &left)) {
        *result = left;
        return true;
      }
      break;
    }

    case AST_OP(ld2f):
    case AST_OP(ld2d):
      if (EvaluatesAsLongDouble(unary_node->sub)) {
        // The float result is rounded by the caller, from this double.
        return EvaluateLongDoubleAsDoubleInContext(ctx, unary_node->sub, result);
      }
      if (EvaluateFloatingPointExpressionInContext(ctx, unary_node->sub,
                                                   &left)) {
        *result = node->op == AST_OP(ld2f) ? (float)left : left;
        return true;
      }
      break;

      EVAL_UNARY_OP(b2f, (float))
      EVAL_UNARY_OP(i2f, (float))
      EVAL_UNARY_OP(s2f, (float))
      EVAL_UNARY_OP(l2f, (float))
      EVAL_UNARY_OP(ll2f, (float))
      EVAL_UNARY_OP(d2f, (float))

 
      EVAL_UNARY_OP(b2d, (double))
      EVAL_UNARY_OP(i2d, (double))
      EVAL_UNARY_OP(s2d, (double))
      EVAL_UNARY_OP(l2d, (double))
      EVAL_UNARY_OP(ll2d, (double))
      EVAL_UNARY_OP(f2d, (double))

      EVAL_UNARY_OP(b2ld, (double))
      EVAL_UNARY_OP(i2ld, (double))
      EVAL_UNARY_OP(s2ld, (double))
      EVAL_UNARY_OP(l2ld, (double))
      EVAL_UNARY_OP(ll2ld, (double))
      EVAL_UNARY_OP(f2ld, (double))
      EVAL_UNARY_OP(d2ld, (double))

      case AST_OP(expr_init): {
         ExpressionInitializerASTNode* e = (ExpressionInitializerASTNode*)node;
         return EvaluateFloatingPointExpressionInContext(ctx, e->expr, result);
         break;
       }

    default:
      return false;
  }
  return false;
}

#undef EVAL_BINARY_OP
#undef EVAL_UNARY_OP
