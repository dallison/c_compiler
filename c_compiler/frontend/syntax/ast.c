//
//  ast.c
//  c_compiler
//
//  Created by David Allison on 10/28/17.
//  Copyright © 2017 David Allison. All rights reserved.
//

#include "ast.h"
#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include "concepts.h"
#include "errors.h"
#include "reflection.h"
#include "symbol.h"
#include "compiler.h"
#include "type_compare.h"

static int next_ast_node_id = 1;

//
// AST arena allocator.
//
// All AST node structs are allocated from a bump allocator made up of a linked
// list of large blocks.  The AST is a graph (it has non-owning reference edges
// such as switch cases, goto targets and label back-pointers), so individual
// nodes cannot be safely free()d during teardown.  Instead the whole AST is
// "destructed" (releasing the non-arena resources each node owns: type
// references, owned strings/vectors) and then the arena blocks are freed in one
// shot.  See ASTNodeDelete (which is idempotent via kASTDestructed) and
// ASTArenaRelease.
//
// Nodes fill a block from the start of `data`.  Their sizes, in 16-byte units,
// fill it backward from the end, one byte per node, so that teardown can visit
// every node, including those that semantic analysis replaced or discarded and
// which are therefore no longer reachable from any declaration root.  A node
// too large for one byte has a block of its own, with a size byte of 0.
typedef struct ASTArenaBlock {
  struct ASTArenaBlock* next;  // The block allocated before this one.
  size_t used;                 // Node bytes at the start of data.
  size_t count;                // Nodes, and size bytes at the end of data.
  size_t capacity;
  char data[];
} ASTArenaBlock;

#define AST_ARENA_BLOCK_SIZE (256 * 1024)
#define AST_ARENA_UNIT 16
#define AST_ARENA_MAX_UNITS UCHAR_MAX

static ASTArenaBlock* ast_arena = NULL;
static size_t ast_arena_nodes = 0;

static ASTArenaBlock* NewASTArenaBlock(size_t capacity) {
  ASTArenaBlock* block = malloc(capacity + sizeof(ASTArenaBlock));
  block->next = NULL;
  block->used = 0;
  block->count = 0;
  block->capacity = capacity;
  return block;
}

static unsigned char* ASTArenaBlockUnits(ASTArenaBlock* block, size_t index) {
  return (unsigned char*)block->data + block->capacity - 1 - index;
}

// Allocate node memory from the arena.  Memory is 16-byte aligned and zeroed.
void* ASTArenaAlloc(size_t size) {
  size_t aligned = (size + AST_ARENA_UNIT - 1) & ~(size_t)(AST_ARENA_UNIT - 1);
  size_t units = aligned / AST_ARENA_UNIT;
  ASTArenaBlock* block = ast_arena;
  if (units > AST_ARENA_MAX_UNITS) {
    block = NewASTArenaBlock(aligned + 1);
    units = 0;
    // Behind the current block, which still has room for small nodes.
    if (ast_arena != NULL) {
      block->next = ast_arena->next;
      ast_arena->next = block;
    } else {
      ast_arena = block;
    }
  } else if (block == NULL ||
             block->used + aligned + block->count + 1 > block->capacity) {
    block = NewASTArenaBlock(AST_ARENA_BLOCK_SIZE);
    block->next = ast_arena;
    ast_arena = block;
  }
  void* p = block->data + block->used;
  block->used += aligned;
  *ASTArenaBlockUnits(block, block->count++) = (unsigned char)units;
  ast_arena_nodes++;
  memset(p, 0, size);
  return p;
}

// Free all arena blocks.  First destruct every node, oldest first, so the
// non-arena resources they own (type references, owned strings/vectors) are
// released; this is idempotent (see ASTNodeDelete) so nodes already destructed
// via a declaration root are skipped.  Then free the node structs wholesale.
void ASTArenaRelease(void) {
  ASTArenaBlock* oldest_first = NULL;
  while (ast_arena != NULL) {
    ASTArenaBlock* block = ast_arena;
    ast_arena = block->next;
    block->next = oldest_first;
    oldest_first = block;
  }
  // ASTNodeDelete does nothing once ast_arena is NULL.
  ast_arena = oldest_first;
  for (ASTArenaBlock* block = oldest_first; block != NULL;
       block = block->next) {
    size_t offset = 0;
    for (size_t i = 0; i < block->count; i++) {
      size_t units = *ASTArenaBlockUnits(block, i);
      ASTNodeDelete((ASTNode*)(block->data + offset));
      offset += units != 0 ? units * AST_ARENA_UNIT : block->used;
    }
  }
  ASTArenaBlock* block = oldest_first;
  while (block != NULL) {
    ASTArenaBlock* next = block->next;
    free(block);
    block = next;
  }
  ast_arena = NULL;
  ast_arena_nodes = 0;
}

size_t ASTArenaBytes(void) {
  size_t bytes = 0;
  for (ASTArenaBlock* block = ast_arena; block != NULL; block = block->next) {
    bytes += block->used;
  }
  return bytes;
}

size_t ASTArenaNodeCount(void) { return ast_arena_nodes; }

const char* ASTOpcodeName(ASTOpcode op) {
  switch (op) {
    case AST_OP(bad):
      return "bad";
    case AST_OP(number):
      return "number";
    case AST_OP(identifier):
      return "identifier";
    case AST_OP(string):
      return "string";
    case AST_OP(string_wide):
      return "wide string";
    case AST_OP(charconst):
      return "char const";
    case AST_OP(fnumber):
      return "fnumber";
    case AST_OP(postinc):
      return "++";
    case AST_OP(postdec):
      return "--";
    case AST_OP(uminus):
      return "-";
    case AST_OP(uplus):
      return "+";
    case AST_OP(contents):
      return "*";
    case AST_OP(address):
      return "&";
    case AST_OP(and):
      return "&";
    case AST_OP(andeq):
      return "&=";
    case AST_OP(arrow):
      return "->";
    case AST_OP(assign):
      return "=";
    case AST_OP(not):
      return "!";
    case AST_OP(bitor):
      return "|";
    case AST_OP(break):
      return "break";
    case AST_OP(exor):
      return "^";
    case AST_OP(exoreq):
      return "^=";
    case AST_OP(case):
      return "case";
    case AST_OP(colon):
      return ":";
    case AST_OP(comma):
      return ",";
    case AST_OP(complex):
      return "_Complex";
    case AST_OP(continue):
      return "continue";
    case AST_OP(do):
      return "do";
    case AST_OP(dot):
      return ".";
    case AST_OP(dotstar):
      return ".*";
    case AST_OP(arrowstar):
      return "->*";
    case AST_OP(equal):
      return "==";
    case AST_OP(for):
      return "for";
    case AST_OP(expansion_for):
      return "template for";
    case AST_OP(goto):
      return "goto";
    case AST_OP(label_address):
      return "&&";
    case AST_OP(greater):
      return ">";
    case AST_OP(greatereq):
      return ">=";
    case AST_OP(if):
      return "if";
    case AST_OP(imaginary):
      return "_Imaginary";
    case AST_OP(compound):
      return "{";
    case AST_OP(try):
      return "try";
    case AST_OP(catch):
      return "catch";
    case AST_OP(less):
      return "<";
    case AST_OP(lesseq):
      return "<=";
    case AST_OP(spaceship):
      return "<=>";
    case AST_OP(logand):
      return "&&";
    case AST_OP(logor):
      return "||";
    case AST_OP(call):
    case AST_OP(inline_call):
      return "(";
    case AST_OP(lshift):
      return "<<";
    case AST_OP(lshifteq):
      return "<<=";
    case AST_OP(subscript):
      return "[";
    case AST_OP(pack_index):
      return "...[";
    case AST_OP(minus):
      return "-";
    case AST_OP(minuseq):
      return "-=";
    case AST_OP(predec):
      return "--";
    case AST_OP(noteq):
      return "!=";
    case AST_OP(oreq):
      return "|=";
    case AST_OP(mod):
      return "%";
    case AST_OP(percenteq):
      return "%=";
    case AST_OP(plus):
      return "+";
    case AST_OP(pluseq):
      return "+=";
    case AST_OP(preinc):
      return "++";
    case AST_OP(question):
      return "?";
    case AST_OP(return ):
      return "return";
    case AST_OP(co_return):
      return "co_return";
    case AST_OP(throw):
      return "throw";
    case AST_OP(co_await):
      return "co_await";
    case AST_OP(co_yield):
      return "co_yield";
    case AST_OP(rshift):
    case AST_OP(rshiftl):
    case AST_OP(rshifta):
      return ">>";
    case AST_OP(rshifteq):
    case AST_OP(rshifteql):
    case AST_OP(rshifteqa):
      return ">>=";
    case AST_OP(sizeof):
      return "sizeof";
    case AST_OP(alignof):
      return "alignof";
    case AST_OP(typeid):
      return "typeid";
    case AST_OP(reflect):
      return "^^";
    case AST_OP(reflection_constant):
      return "<reflection>";
    case AST_OP(token_sequence_literal):
      return "^{...}";
    case AST_OP(token_sequence_id_args):
      return "token_sequence_id_args";
    case AST_OP(splice):
      return "[: :]";
    case AST_OP(splice_qualified):
      return "[: ]::";
    case AST_OP(consteval_block):
      return "consteval { }";
    case AST_OP(div):
      return "/";
    case AST_OP(diveq):
      return "/=";
    case AST_OP(mult):
      return "*";
    case AST_OP(multeq):
      return "*=";
    case AST_OP(switch):
      return "switch";
    case AST_OP(onescomp):
      return "~";
    case AST_OP(while):
      return "while";
    case AST_OP(structmember):
      return "structmember";
    case AST_OP(member_ptr):
      return "member_ptr";
    case AST_OP(asm):
      return "__asm";
    case AST_OP(attribute):
      return "__attribute";

    case AST_OP(builtin_va_start):
      return "builtin_va_start";
    case AST_OP(builtin_va_arg):
      return "builtin_va_arg";
    case AST_OP(builtin_va_end):
      return "builtin_va_end";
    case AST_OP(builtin_va_copy):
      return "builtin_va_copy";
    case AST_OP(builtin_atomic_load):
      return "builtin_atomic_load";
    case AST_OP(builtin_atomic_store):
      return "builtin_atomic_store";
    case AST_OP(builtin_atomic_fetch_add):
      return "builtin_atomic_fetch_add";
    case AST_OP(builtin_atomic_fetch_sub):
      return "builtin_atomic_fetch_sub";
    case AST_OP(builtin_atomic_fetch_and):
      return "builtin_atomic_fetch_and";
    case AST_OP(builtin_atomic_fetch_or):
      return "builtin_atomic_fetch_or";
    case AST_OP(builtin_atomic_fetch_xor):
      return "builtin_atomic_fetch_xor";
    case AST_OP(builtin_atomic_add_fetch):
      return "builtin_atomic_add_fetch";
    case AST_OP(builtin_atomic_sub_fetch):
      return "builtin_atomic_sub_fetch";
    case AST_OP(builtin_atomic_exchange):
      return "builtin_atomic_exchange";
    case AST_OP(builtin_atomic_compare_exchange_bool):
      return "builtin_atomic_compare_exchange_bool";
    case AST_OP(builtin_atomic_compare_exchange_val):
      return "builtin_atomic_compare_exchange_val";
    case AST_OP(builtin_atomic_compare_exchange_n):
      return "builtin_atomic_compare_exchange_n";
    case AST_OP(builtin_atomic_fence):
      return "builtin_atomic_fence";
    case AST_OP(builtin_source_file):
      return "builtin_source_file";
    case AST_OP(builtin_source_line):
      return "builtin_source_line";
    case AST_OP(builtin_source_column):
      return "builtin_source_column";
    case AST_OP(builtin_source_function):
      return "builtin_source_function";
    case AST_OP(builtin_source_pretty_function):
      return "builtin_source_pretty_function";
    case AST_OP(noexcept_expr):
      return "noexcept_expr";
    case AST_OP(builtin_expect):
      return "builtin_expect";
    case AST_OP(builtin_prefetch):
      return "builtin_prefetch";
    case AST_OP(builtin_start_lifetime):
      return "builtin_start_lifetime";
    case AST_OP(builtin_observable_checkpoint):
      return "builtin_observable_checkpoint";
    case AST_OP(builtin_clz):
      return "builtin_clz";
    case AST_OP(builtin_ctz):
      return "builtin_ctz";
    case AST_OP(builtin_popcount):
      return "builtin_popcount";
    case AST_OP(builtin_rotl):
      return "builtin_rotl";
    case AST_OP(builtin_rotr):
      return "builtin_rotr";
    case AST_OP(builtin_bswap):
      return "builtin_bswap";
    case AST_OP(builtin_trap):
      return "builtin_trap";
    case AST_OP(builtin_unreachable):
      return "builtin_unreachable";
    case AST_OP(builtin_constant_p):
      return "builtin_constant_p";
    case AST_OP(builtin_is_constant_evaluated):
      return "builtin_is_constant_evaluated";
    case AST_OP(builtin_alloca):
      return "builtin_alloca";
    case AST_OP(builtin_frame_address):
      return "builtin_frame_address";
    case AST_OP(builtin_return_address):
      return "builtin_return_address";
    case AST_OP(builtin_types_compatible_p):
      return "builtin_types_compatible_p";

    case AST_OP(cast):
      return "cast";
    case AST_OP(label):
      return "label";
    case AST_OP(vardecl):
      return "variable";
    case AST_OP(structured_binding):
      return "structured_binding";
    case AST_OP(decl_list):
      return "decl_list";
    case AST_OP(macro):
      return "macro";
    case AST_OP(expr):
      return "expr";
    case AST_OP(init):
      return "init";

    case AST_OP(expr_init):
      return "expr-init";
    case AST_OP(braced_init):
      return "braced-init";
    case AST_OP(designated_init):
      return "designated-init";

    case AST_OP(ptr_scale):
      return "ptr-scale";
      case AST_OP(compound_literal):
        return "compound_literal";
    case AST_OP(stmt_expr):
      return "stmt-expr";
    case AST_OP(range_begin):
      return "range-begin";
    case AST_OP(range_end):
      return "range-end";

    // Integer to...
    case AST_OP(i2s):
      return "i2s";
    case AST_OP(i2c):
      return "i2c";
    case AST_OP(i2l):
      return "i2l";
    case AST_OP(i2ll):
      return "i2ll";
    case AST_OP(i2f):
      return "i2f";
    case AST_OP(i2d):
      return "i2d";
    case AST_OP(i2ld):
      return "i2ld";
    case AST_OP(i2b):
      return "i2b";

    // Character to...
    case AST_OP(c2i):
      return "c2i";
    case AST_OP(c2s):
      return "c2s";
    case AST_OP(c2l):
      return "c2l";
    case AST_OP(c2ll):
      return "c2ll";
    case AST_OP(c2f):
      return "c2f";
    case AST_OP(c2d):
      return "c2d";
    case AST_OP(c2ld):
      return "c2ld";
    case AST_OP(c2b):
      return "c2b";

    // Short to...
    case AST_OP(s2i):
      return "s2i";
    case AST_OP(s2c):
      return "s2c";
    case AST_OP(s2l):
      return "s2l";
    case AST_OP(s2ll):
      return "s2ll";
    case AST_OP(s2f):
      return "s2f";
    case AST_OP(s2d):
      return "s2d";
    case AST_OP(s2ld):
      return "s2ld";
    case AST_OP(s2b):
      return "s2b";

    // Long to...
    case AST_OP(l2i):
      return "l2i";
    case AST_OP(l2c):
      return "l2c";
    case AST_OP(l2s):
      return "l2s";
    case AST_OP(l2ll):
      return "l2ll";
    case AST_OP(l2f):
      return "l2f";
    case AST_OP(l2d):
      return "l2d";
    case AST_OP(l2ld):
      return "l2ld";
    case AST_OP(l2b):
      return "l2b";

    // Long long to...
    case AST_OP(ll2i):
      return "ll2i";
    case AST_OP(ll2c):
      return "ll2c";
    case AST_OP(ll2s):
      return "ll2s";
    case AST_OP(ll2l):
      return "ll2l";
    case AST_OP(ll2f):
      return "ll2f";
    case AST_OP(ll2d):
      return "ll2d";
    case AST_OP(ll2ld):
      return "ll2ld";
    case AST_OP(ll2b):
      return "ll2b";

    // Float to...
    case AST_OP(f2i):
      return "f2i";
    case AST_OP(f2c):
      return "f2c";
    case AST_OP(f2s):
      return "f2s";
    case AST_OP(f2l):
      return "f2l";
    case AST_OP(f2ll):
      return "f2ll";
    case AST_OP(f2d):
      return "f2d";
    case AST_OP(f2ld):
      return "f2ld";
    case AST_OP(f2b):
      return "f2b";

    // Double to...
    case AST_OP(d2i):
      return "d2i";
    case AST_OP(d2c):
      return "d2c";
    case AST_OP(d2s):
      return "d2s";
    case AST_OP(d2l):
      return "d2l";
    case AST_OP(d2ll):
      return "d2ll";
    case AST_OP(d2f):
      return "d2f";
    case AST_OP(d2ld):
      return "d2ld";
    case AST_OP(d2b):
      return "d2b";

    // Long double to...
    case AST_OP(ld2i):
      return "ld2i";
    case AST_OP(ld2c):
      return "ld2c";
    case AST_OP(ld2s):
      return "ld2s";
    case AST_OP(ld2l):
      return "ld2l";
    case AST_OP(ld2ll):
      return "ld2ll";
    case AST_OP(ld2f):
      return "ld2f";
    case AST_OP(ld2d):
      return "ld2d";
    case AST_OP(ld2b):
      return "ld2b";

    // Bool to.
    case AST_OP(b2i):
      return "b2i";
    case AST_OP(b2c):
      return "b2c";
    case AST_OP(b2s):
      return "b2s";
    case AST_OP(b2l):
      return "b2l";
    case AST_OP(b2ll):
      return "b2ll";
    case AST_OP(b2f):
      return "b2f";
    case AST_OP(b2ld):
      return "b2ld";
    case AST_OP(b2d):
      return "b2d";
    default:
      return "<unknown>";
  }
}

// Fills in an AST node with deleter and printer functions.
void ASTNodeInit(ASTNode* node, ASTOpcode op, TypeRecord* type,
                 SourceLocation location, ASTNodeVirtuals* virtuals) {
  assert(virtuals != NULL);
  assert(op != AST_OP(bad));
  node->op = op;
  node->id = next_ast_node_id++;
  node->flags = 0;
  node->type = NULL;
  node->value_category = kValueCategoryPrvalue;
  node->parent = NULL;
  node->child_id = 0;
  node->location = location;
  node->virtuals = virtuals;
  ASTNodeSetType(node, type);
}

static void ASTNodeBaseDelete(ASTNode* node) {
  // Release the type reference this node holds.  The node struct itself is arena
  // allocated and is not freed here (see ASTNodeDelete / ASTArenaRelease).
  if (node->type != NULL) {
    TypeRecordDelete(node->type);
  }
}

static void SetParent(ASTNode* child, ASTNode* parent, int child_id) {
  if (child == NULL) {
    return;
  }
  child->parent = parent;
  child->child_id = child_id;
}

static void Indent(int indents, FILE* fp) {
  for (int i = 0; i < indents; i++) {
    fputc(' ', fp);
  }
}

static bool ValueNotUsed(ASTNode* node, ASTNode* value) {
  return false;
}

static bool ValueAlwaysUsed(ASTNode* node, ASTNode* value) {
  return true;
}

static void ASTNodeBasePrint(ASTNode* node, int indents, FILE* fp) {
  Indent(indents, fp);
  fprintf(fp,"(#%d) %s ", node->id, ASTOpcodeName(node->op));
  if (node->type != NULL) {
    TypeRecordPrint(node->type, fp);
  }
  fprintf(fp,"\n");
}

static void ASTNodeBaseCopy(ASTNode* dest, const ASTNode* src) {
  memcpy(dest, src, sizeof(ASTNode));
  if (dest->type != NULL) {
    TypeRecordIncRef(dest->type);
  }
}

static ASTNodeVirtuals base_vtbl = {ASTNodeBaseDelete, ASTNodeBasePrint, NULL,
                                    NULL, NULL, NULL};

ASTNode* NewASTNode(ASTOpcode op, TypeRecord* type, SourceLocation location) {
  ASTNode* node = ASTArenaAlloc(sizeof(ASTNode));
  ASTNodeInit(node, op, type, location, &base_vtbl);
  return node;
}

void ASTNodeDelete(ASTNode* node) {
  if (node == NULL) {
    return;
  }
  // Once the arena has been released every node struct has already been
  // destructed (via the arena sweep in ASTArenaRelease) and its backing
  // memory freed, so ast_arena is NULL.  Later teardown steps still hold
  // pointers to arena nodes -- e.g. Symbol default arguments and variable-
  // template / partial-specialization initializers reached from SymbolDestruct
  // -- and would call ASTNodeDelete on them.  Reading such a freed node here is
  // an order-dependent, layout-sensitive use-after-free, so bail out: the node
  // is already destructed and there is nothing left to release.
  if (ast_arena == NULL) {
    return;
  }
  // The AST is a graph: nodes can be reached more than once (switch cases, goto
  // targets, label back-pointers, shared subtrees produced by inlining) which
  // would otherwise cause infinite recursion or double-release during teardown.
  // Destruct each node at most once.  The node struct itself is not freed here;
  // it lives in the AST arena and is reclaimed wholesale by ASTArenaRelease.
  if ((node->flags & kASTDestructed) != 0) {
    return;
  }
  node->flags |= kASTDestructed;
  assert(node->virtuals->deleter != NULL);
  node->virtuals->deleter(node);
}

void ASTNodeSetType(ASTNode* node, TypeRecord* type) {
  if (node == NULL || type == NULL) {
    return;
  }
  if (node->type == type) {
    // Already set, nothing to do.
    return;
  }
  if (node->type != NULL) {
    TypeRecordDelete(node->type);
  }
  node->type = type;
  TypeRecordIncRef(type);
}

void ASTNodeClearType(ASTNode* node) {
  if (node == NULL || node->type == NULL) {
    return;
  }
  TypeRecordDelete(node->type);
  node->type = NULL;
}

static bool ASTTypeIsFunctionTemplatePrimary(TypeRecord* type) {
  if (type == NULL || !TypeIsFunction(type)) {
    return false;
  }
  Symbol* sym = type->info.function.symbol;
  return sym != NULL && sym->flags.is_template && sym->type == type;
}

void ASTNodeSetInstantiatedCalleeType(ASTNode* node, TypeRecord* type) {
  if (type == NULL) {
    return;
  }
  if (node->type == type) {
    return;
  }
  TypeRecord* old = node->type;
  TypeRecordIncRef(type);
  node->type = type;
  if (old != NULL && !ASTTypeIsFunctionTemplatePrimary(old)) {
    TypeRecordDelete(old);
  }
}

void ASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  if (node == NULL) {
    return;
  }
  assert(node->virtuals->printer != NULL);
  node->virtuals->printer(node, indents, fp);
}

typedef struct {
  int indents;
  int depth;
  FILE* fp;
} ASTTreePrintContext;

static void ASTTreePrintNodeDescription(ASTNode* node, FILE* fp) {
  fprintf(fp, "(#%d) %s", node->id, ASTOpcodeName(node->op));
  switch (node->op) {
    case AST_OP(identifier): {
      IdentifierASTNode* identifier = (IdentifierASTNode*)node;
      if (identifier->symbol != NULL) {
        fprintf(fp, " %s", identifier->symbol->name.value);
      }
      break;
    }
    case AST_OP(structmember): {
      StructMemberASTNode* member = (StructMemberASTNode*)node;
      if (member->member != NULL && member->member->symbol != NULL) {
        fprintf(fp, " %s@%d", member->member->symbol->name.value,
                member->byte_offset);
      }
      break;
    }
    case AST_OP(number):
    case AST_OP(charconst):
      fprintf(fp, " %" PRId64, ((ConstantASTNode*)node)->value.ivalue);
      break;
    case AST_OP(fnumber):
      fprintf(fp, " %g", ((ConstantASTNode*)node)->value.fvalue);
      break;
    case AST_OP(string):
    case AST_OP(string_wide): {
      String escaped = {0};
      StringEscape(((ConstantASTNode*)node)->value.string, &escaped);
      fprintf(fp, " \"%s\"", escaped.value);
      StringDestruct(&escaped);
      break;
    }
    case AST_OP(vardecl): {
      VariableDeclarationASTNode* declaration =
          (VariableDeclarationASTNode*)node;
      if (declaration->symbol != NULL) {
        fprintf(fp, " %s", declaration->symbol->name.value);
      }
      break;
    }
    default:
      break;
  }
  if (node->type != NULL) {
    String type_name;
    StringInit(&type_name, "");
    TypeRecordToString(node->type, &type_name);
    fprintf(fp, " -> %s", type_name.value);
    StringDestruct(&type_name);
  }
  fputc('\n', fp);
}

static bool ASTTreePrintVisitor(ASTNode* node, void* data, int child_id,
                                VisitorMode mode) {
  (void)child_id;
  if (node == NULL) {
    return true;
  }
  ASTTreePrintContext* context = data;
  if (mode == kVisitPostChildren) {
    context->depth--;
    return true;
  }
  Indent(context->indents, context->fp);
  for (int i = 1; i < context->depth; i++) {
    fputs("|   ", context->fp);
  }
  if (context->depth > 0) {
    fputs("+-- ", context->fp);
  }
  ASTTreePrintNodeDescription(node, context->fp);
  if (node->virtuals->visitor != NULL) {
    context->depth++;
  }
  return true;
}

void ASTNodePrintTree(ASTNode* node, int indents, FILE* fp) {
  if (node == NULL) {
    return;
  }
  ASTTreePrintContext context = {
      .indents = indents,
      .depth = 0,
      .fp = fp,
  };
  ASTNodeVisit(node, ASTTreePrintVisitor, 0, &context);
}

void ASTNodeReplaceChild(ASTNode* parent, int child_id, ASTNode* child,
                         bool delete_old_child) {
  if (parent == NULL) {
    return;
  }
  assert(parent->virtuals->replacer != NULL);
  parent->virtuals->replacer(parent, child_id, child, delete_old_child);
}

bool ASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  if (node == NULL) {
    return false;
  }
  if (node->virtuals->uses_value == NULL) {
    return false;
  }
  return node->virtuals->uses_value(node, value);
}

ASTNode* ASTNodeClone(const ASTNode* node,
                      ASTNode* (*func)(ASTNode* node, void*), void* data,
                      ASTNode* new_parent) {
  if (node == NULL) {
    return NULL;
  }
  if (node->virtuals == NULL) {
    // Stale node from a previous TU (cross-TU cache not cleared), or
    // incompletely constructed AST.  Cloning would fault on virtuals->cloner.
    return NULL;
  }
  ASTNode* clone;
  if (node->virtuals->cloner == NULL) {
    // Base class only.
    clone = ASTArenaAlloc(sizeof(ASTNode));
    ASTNodeBaseCopy(clone, node);
    clone = func(clone, data);
  } else {
    clone = node->virtuals->cloner(node, func, data);
  }
  if (clone != NULL) {
    clone->parent = new_parent;
  }
  return clone;
}

bool ASTNodeVisit(ASTNode* node, ASTNodeVisitFunc func, int child_id,
                  void* data) {
  if (node == NULL) {
    return true;
  }
  if (node->virtuals->visitor == NULL) {
    // Base class only.
    return func(node, data, child_id, kVisitPreChildren);
  }
  return node->virtuals->visitor(node, func, child_id, data);
}

typedef struct {
  ASTNodeUpwardVisitor predicate;
  void* data;
} ASTNodeAnyContext;

static bool ASTNodeAnyVisitor(ASTNode* node, void* data, int child_id,
                              VisitorMode mode) {
  (void)child_id;
  ASTNodeAnyContext* context = data;
  // predicate returns true on a match.  Stop the walk then.
  return !(mode == kVisitPreChildren &&
           context->predicate(node, context->data));
}

bool ASTNodeAny(ASTNode* node, ASTNodeUpwardVisitor predicate, void* data) {
  if (node == NULL || predicate == NULL) {
    return false;
  }
  ASTNodeAnyContext context = {predicate, data};
  return !ASTNodeVisit(node, ASTNodeAnyVisitor, 0, &context);
}

void ASTNodeVisitUpwards(ASTNode* node, ASTNodeUpwardVisitor func,
                         void* data) {
  if (func == NULL) {
    return;
  }
  for (ASTNode* current = node; current != NULL; current = current->parent) {
    if (!func(current, data)) {
      return;
    }
  }
}

// A transformer may return a new node that wraps the one it was given (a
// re-analyzed pointer difference comes back as `ptr_scale(minus)`).  The
// original then lives on inside the replacement and must not be deleted.
static bool ASTNodeIsWithin(const ASTNode* node, const ASTNode* root) {
  for (const ASTNode* p = node; p != NULL; p = p->parent) {
    if (p == root) {
      return true;
    }
  }
  return false;
}

static ASTNode* ASTNodeTransformCurrent(ASTNode* node, ASTNodeTransformer func,
                                        void* data) {
  ASTNodeTransformAction action = kASTTransformContinue;
  ASTNode* transformed = func(node, data, &action);
  if (transformed == NULL || transformed != node ||
      action == kASTTransformSkipChildren) {
    return transformed;
  }
  if (node->virtuals->transformer != NULL) {
    node->virtuals->transformer(node, func, data);
  }
  return node;
}

ASTNode* ASTNodeVisitAndTransform(ASTNode* node, ASTNodeTransformer func,
                                  void* data) {
  if (node == NULL || func == NULL) {
    return node;
  }
  return ASTNodeTransformCurrent(node, func, data);
}

ASTNode* ASTNodeVisitAndTransformUpwards(ASTNode* node,
                                         ASTNodeTransformer func,
                                         void* data) {
  if (node == NULL || func == NULL) {
    return node;
  }
  ASTNode* result = node;
  for (ASTNode* current = node; current != NULL;) {
    ASTNode* parent = current->parent;
    int child_id = current->child_id;
    ASTNodeTransformAction action = kASTTransformContinue;
    ASTNode* transformed = func(current, data, &action);
    if (transformed != current) {
      if (current == result) {
        result = transformed;
      }
      if (parent != NULL) {
        ASTNodeReplaceChild(parent, child_id, transformed,
                            transformed == NULL ||
                                !ASTNodeIsWithin(current, transformed));
      }
    }
    if (action == kASTTransformSkipChildren) {
      return result;
    }
    current = transformed != NULL ? transformed->parent : parent;
  }
  return result;
}

bool ASTNodeIsStatement(ASTNode* node) {
  if (node == NULL) {
    return false;
  }
  switch (node->op) {
    case AST_OP(asm):
    case AST_OP(break):
    case AST_OP(case):
    case AST_OP(co_return):
    case AST_OP(compound):
    case AST_OP(continue):
    case AST_OP(decl_list):
    case AST_OP(do):
    case AST_OP(expr):
    case AST_OP(for):
    case AST_OP(expansion_for):
    case AST_OP(goto):
    case AST_OP(if):
    case AST_OP(label):
    case AST_OP(return):
    case AST_OP(switch):
    case AST_OP(throw):
    case AST_OP(try):
    case AST_OP(while):
      return true;
    default:
      return false;
  }
}

bool ASTNodeChildIsStatement(ASTNode* parent, int child_id) {
  if (parent == NULL) {
    return false;
  }
  switch (parent->op) {
    case AST_OP(compound):
      return true;
    case AST_OP(if):
      return child_id == 1 || child_id == 2;
    case AST_OP(while):
    case AST_OP(do):
      return child_id == 1;
    case AST_OP(for):
      return child_id == 3;
    case AST_OP(expansion_for):
      return child_id == 2;
    case AST_OP(switch):
      return child_id == 1;
    case AST_OP(try):
      return child_id == 0;
    case AST_OP(catch):
      return child_id == 0;
    case AST_OP(case):
      return child_id == 1;
    case AST_OP(label):
      return child_id == 0;
    default:
      return false;
  }
}

static void ASTNodeTransformChild(ASTNode* parent, int child_id,
                                  ASTNode* child, ASTNodeTransformer func,
                                  void* data) {
  ASTNode* transformed = ASTNodeVisitAndTransform(child, func, data);
  if (transformed != child) {
    ASTNodeReplaceChild(parent, child_id, transformed,
                        child == NULL || transformed == NULL ||
                            !ASTNodeIsWithin(child, transformed));
  } else {
    SetParent(child, parent, child_id);
  }
}

static void ASTNodeTransformVectorElement(ASTNode* parent, Vector* children,
                                          size_t index,
                                          ASTNodeTransformer func,
                                          void* data) {
  ASTNode* child = children->value.p[index];
  ASTNode* transformed = ASTNodeVisitAndTransform(child, func, data);
  if (transformed == child) {
    SetParent(child, parent, (int)index);
    return;
  }
  if (transformed == NULL) {
    ASTNodeDelete(child);
    VectorDeleteElement(children, index);
    for (size_t i = index; i < children->length; i++) {
      ASTNode* remaining = children->value.p[i];
      if (remaining != NULL) {
        remaining->child_id = (int)i;
      }
    }
    return;
  }
  bool child_survives = ASTNodeIsWithin(child, transformed);
  children->value.p[index] = transformed;
  SetParent(transformed, parent, (int)index);
  if (!child_survives) {
    ASTNodeDelete(child);
  }
}

bool ASTNodeIsIntConstant(ASTNode* node) {
  switch (node->op) {
    case AST_OP(number):
    case AST_OP(sizeof):
    case AST_OP(alignof):
      return true;
    default:
      return false;
  }
}

int64_t ASTNodeConstantValue(ASTNode* node) {
  switch (node->op) {
    case AST_OP(number):
      return ((ConstantASTNode*)node)->value.ivalue;
    case AST_OP(sizeof):
    case AST_OP(alignof):
      return ((SizeofASTNode*)node)->base.value.ivalue;
    default:
      assert(false);
      return false;
  }
}

// True for "call-like" nodes: an ordinary or inline call and the variadic /
// atomic builtins.  These are all VectorASTNodes whose callee/target occupies
// child slot 0 and whose argument list is stored in the child vector starting
// at child_id 1, so callers indexing the argument vector must subtract one.
bool ASTIsInlinedConstructor(ASTNode* node) {
  return node != NULL && node->op == AST_OP(inline_call) &&
         (node->flags & kASTInlinedConstructor) != 0;
}

bool ASTIsInlinedDestructor(ASTNode* node) {
  return node != NULL && node->op == AST_OP(inline_call) &&
         (node->flags & kASTInlinedDestructor) != 0;
}

static bool ASTSameClass(TypeRecord* left, TypeRecord* right) {
  return TypeIsStructOrUnion(left) && TypeIsStructOrUnion(right) &&
         left->info.struct_info != NULL &&
         left->info.struct_info == right->info.struct_info;
}

// A base-class subobject may overlap other storage, so only a variable, a
// member, `*p` or a new-expression's storage pointer is initialized from the
// prvalue directly.
static bool ASTIsCompleteObjectAddress(ASTNode* address) {
  if (address != NULL && address->op == AST_OP(identifier)) {
    return true;
  }
  if (address == NULL || address->op != AST_OP(address)) {
    return false;
  }
  ASTNode* object = ((UnaryASTNode*)address)->sub;
  return object != NULL &&
         (object->op == AST_OP(identifier) || object->op == AST_OP(dot) ||
          object->op == AST_OP(arrow) || object->op == AST_OP(contents));
}

// Does `init`, an initializer of a whole object, construct that object in
// place: a constructor call, possibly as `(temp.T(args), temp)`?
static bool ASTInitializerConstructsInPlace(ASTNode* init) {
  while (init != NULL &&
         (init->op == AST_OP(expr_init) || init->op == AST_OP(cast) ||
          init->op == AST_OP(comma))) {
    if (init->op == AST_OP(expr_init)) {
      init = ((ExpressionInitializerASTNode*)init)->expr;
    } else if (init->op == AST_OP(cast)) {
      init = ((CastASTNode*)init)->expr;
    } else {
      init = ((BinaryASTNode*)init)->left;
    }
  }
  if (ASTIsInlinedConstructor(init)) {
    return true;
  }
  if (init == NULL || init->op != AST_OP(call)) {
    return false;
  }
  ASTNode* callee = ((VectorASTNode*)init)->left;
  return callee != NULL && TypeIsFunction(callee->type) &&
         callee->type->info.function.is_constructor;
}

// Is the class compound literal built by constructing it rather than by
// copying another object of its class: member by member (`T{}` of a class
// without a user-provided default constructor, aggregate initialization), or
// by a constructor call?  Code generation can then build it in any storage.
static bool ASTClassLiteralIsConstructed(CompoundLiteralASTNode* literal) {
  ASTNode* init = literal->initializer;
  if (init == NULL || init->op != AST_OP(braced_init)) {
    return false;
  }
  Vector* initializers = ((BracedInitializerASTNode*)init)->initializers;
  bool member_wise = true;
  for (size_t i = 0; initializers != NULL && i < initializers->length; i++) {
    ASTNode* element = initializers->value.p[i];
    if (element == NULL || element->op != AST_OP(designated_init)) {
      return false;
    }
    Vector* designators = ((DesignatedInitializerASTNode*)element)->designators;
    if (designators == NULL || designators->length == 0) {
      member_wise = false;
    }
  }
  if (member_wise) {
    return true;
  }
  if (initializers->length != 1) {
    return false;
  }
  DesignatedInitializerASTNode* only = initializers->value.p[0];
  return ASTSameClass(only->base.type, literal->base.type) &&
         ASTInitializerConstructsInPlace(only->init);
}

// Is `expr` the prvalue `(temp.T(args), temp)`: a temporary of `type` built
// by a constructor call and then yielded?
static bool ASTIsTemporaryConstruction(ASTNode* expr, TypeRecord* type) {
  if (expr == NULL || expr->op != AST_OP(comma) ||
      expr->value_category != kValueCategoryPrvalue) {
    return false;
  }
  ASTNode* constructor = ((BinaryASTNode*)expr)->left;
  ASTNode* result = ((BinaryASTNode*)expr)->right;
  if (result == NULL || result->op != AST_OP(identifier)) {
    return false;
  }
  Symbol* temp = ((IdentifierASTNode*)result)->symbol;
  if (temp == NULL || !temp->flags.is_temp || !ASTSameClass(temp->type, type)) {
    return false;
  }
  if (ASTIsInlinedConstructor(constructor)) {
    return ((InlineCallASTNode*)constructor)->cxx_receiver == temp;
  }
  if (!ASTInitializerConstructsInPlace(constructor)) {
    return false;
  }
  VectorASTNode* call = (VectorASTNode*)constructor;
  ASTNode* receiver = call->children != NULL && call->children->length > 0
                          ? call->children->value.p[0]
                          : NULL;
  if (receiver != NULL && receiver->op == AST_OP(address)) {
    receiver = ((UnaryASTNode*)receiver)->sub;
  }
  return receiver != NULL && receiver->op == AST_OP(identifier) &&
         ((IdentifierASTNode*)receiver)->symbol == temp;
}

ASTNode* ASTCXXElidedCopyConstructorSource(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(call) || !CompilerIsCXX()) {
    return NULL;
  }
  VectorASTNode* call = (VectorASTNode*)node;
  if (call->left == NULL || call->left->op != AST_OP(identifier) ||
      call->children == NULL) {
    return NULL;
  }
  Symbol* callee = ((IdentifierASTNode*)call->left)->symbol;
  if (callee == NULL || !TypeIsFunction(callee->type) ||
      !callee->type->info.function.is_constructor) {
    return NULL;
  }
  // A class with virtual bases passes a complete-object flag after `this`;
  // only a complete object is initialized from the prvalue directly.
  Vector* prototype = &callee->type->info.function.prototype;
  size_t source_index = 1;
  if (prototype->length == 3 && call->children->length == 3) {
    Symbol* flag = prototype->value.p[1];
    ASTNode* complete_object = call->children->value.p[1];
    if (flag == NULL || !StringEqual(&flag->name, "__complete_object") ||
        complete_object == NULL || complete_object->op != AST_OP(number) ||
        ((ConstantASTNode*)complete_object)->value.ivalue == 0) {
      return NULL;
    }
    source_index = 2;
  } else if (prototype->length != 2 || call->children->length != 2) {
    return NULL;
  }
  Symbol* source_formal = prototype->value.p[source_index];
  ASTNode* address = call->children->value.p[0];
  ASTNode* actual = call->children->value.p[source_index];
  if (source_formal != NULL && TypeIsReference(source_formal->type) &&
      ASTIsCompleteObjectAddress(address) && TypeIsPointer(address->type) &&
      ASTSameClass(address->type->next, source_formal->type->next) &&
      ASTIsTemporaryConstruction(actual, address->type->next)) {
    return actual;
  }
  if (source_formal == NULL || !TypeIsReference(source_formal->type) ||
      !ASTIsCompleteObjectAddress(address) || actual == NULL ||
      actual->op != AST_OP(compound_literal) ||
      !TypeIsPointer(address->type) ||
      !ASTSameClass(address->type->next, actual->type) ||
      !ASTSameClass(source_formal->type->next, actual->type)) {
    return NULL;
  }
  if (ASTClassLiteralIsConstructed((CompoundLiteralASTNode*)actual)) {
    return actual;
  }
  ASTNode* init = ((CompoundLiteralASTNode*)actual)->initializer;
  if (init == NULL || init->op != AST_OP(braced_init) ||
      ((BracedInitializerASTNode*)init)->initializers->length != 1) {
    return NULL;
  }
  ASTNode* only = ((BracedInitializerASTNode*)init)->initializers->value.p[0];
  if (only == NULL || only->op != AST_OP(designated_init)) {
    return NULL;
  }
  ASTNode* source = ((DesignatedInitializerASTNode*)only)->init;
  if (source != NULL && source->op == AST_OP(expr_init)) {
    source = ((ExpressionInitializerASTNode*)source)->expr;
  }
  if (source == NULL ||
      (source->op != AST_OP(call) && source->op != AST_OP(inline_call)) ||
      ASTIsInlinedConstructor(source) ||
      source->value_category != kValueCategoryPrvalue ||
      !ASTSameClass(source->type, actual->type)) {
    return NULL;
  }
  return source;
}

bool ASTIsCallNode(ASTNode* node) {
  if (node == NULL) {
    return false;
  }
  switch (node->op) {
    case AST_OP(call):
    case AST_OP(inline_call):
    case AST_OP(builtin_va_start):
    case AST_OP(builtin_va_arg):
    case AST_OP(builtin_va_end):
    case AST_OP(builtin_va_copy):
    case AST_OP(builtin_atomic_load):
    case AST_OP(builtin_atomic_store):
    case AST_OP(builtin_atomic_fetch_add):
    case AST_OP(builtin_atomic_fetch_sub):
    case AST_OP(builtin_atomic_fetch_and):
    case AST_OP(builtin_atomic_fetch_or):
    case AST_OP(builtin_atomic_fetch_xor):
    case AST_OP(builtin_atomic_add_fetch):
    case AST_OP(builtin_atomic_sub_fetch):
    case AST_OP(builtin_atomic_exchange):
    case AST_OP(builtin_atomic_compare_exchange_bool):
    case AST_OP(builtin_atomic_compare_exchange_val):
    case AST_OP(builtin_atomic_compare_exchange_n):
    case AST_OP(builtin_atomic_fence):
      return true;
    default:
      return false;
  }
}

static void IdentifierASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  Indent(indents, fp);
  IdentifierASTNode* inode = (IdentifierASTNode*)node;
  fprintf(fp,"%s\n", inode->symbol->name.value);
  ASTNodeBasePrint(node, indents + 2, fp);
}

static void IdentifierASTNodeDelete(ASTNode* node) {
  IdentifierASTNode* inode = (IdentifierASTNode*)node;
  if (inode->template_arguments != NULL) {
    VectorDeleteWithContents(inode->template_arguments,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  ASTNodeBaseDelete(node);
}

static ASTNode* IdentifierASTNodeClone(const ASTNode* node,
                                       ASTNode* (*func)(ASTNode* node, void*),
                                       void* data) {
  IdentifierASTNode* from = (IdentifierASTNode*)node;
  IdentifierASTNode* to = ASTArenaAlloc(sizeof(IdentifierASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->symbol = from->symbol;
  to->template_arguments =
      TemplateArgumentVectorCopy(from->template_arguments);
  return func(&to->base, data);
}

static ASTNodeVirtuals identifier_vtbl = {IdentifierASTNodeDelete,
                                          IdentifierASTNodePrint, NULL,
                                          IdentifierASTNodeClone, NULL,
                                          NULL,
};

ASTNode* NewIdentifierASTNode(Symbol* symbol, SourceLocation location) {
  IdentifierASTNode* node = ASTArenaAlloc(sizeof(IdentifierASTNode));
  ASTNodeInit(&node->base, AST_OP(identifier), symbol->type, location,
              &identifier_vtbl);
  node->symbol = symbol;
  node->template_arguments = NULL;
  return (ASTNode*)node;
}

ASTNode* NewRawIdentifierASTNode(void* symbol, SourceLocation location) {
  IdentifierASTNode* node = ASTArenaAlloc(sizeof(IdentifierASTNode));
  ASTNodeInit(&node->base, AST_OP(identifier), NULL, location,
              &identifier_vtbl);
  node->symbol = symbol;
  node->template_arguments = NULL;
  return (ASTNode*)node;
}

static void StructMemberASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  Indent(indents, fp);
  StructMemberASTNode* mnode = (StructMemberASTNode*)node;
  fprintf(fp,"%s@%d\n", mnode->member->symbol->name.value,
         mnode->byte_offset);
  ASTNodeBasePrint(node, indents + 2, fp);
}

static void StructMemberASTNodeDelete(ASTNode* node) {
  StructMemberASTNode* mnode = (StructMemberASTNode*)node;
  if (mnode->template_arguments != NULL) {
    VectorDeleteWithContents(mnode->template_arguments,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  TypeRecordDelete(mnode->owner_type);
  ASTNodeBaseDelete(node);
}

static ASTNode* StructMemberASTNodeClone(const ASTNode* node,
                                         ASTNode* (*func)(ASTNode* node, void*),
                                         void* data) {
  StructMemberASTNode* from = (StructMemberASTNode*)node;
  StructMemberASTNode* to = ASTArenaAlloc(sizeof(StructMemberASTNode));
  ASTNodeBaseCopy(&to->base, node);
  StructMemberASTNodeSetMember(to, from->member);
  // SetMember stores the member's offset within its declaring class.  A
  // qualified access such as `C::value` on a `D` object keeps the offset
  // within `D` on the node; copying must not replace that with zero.
  to->byte_offset = from->byte_offset;
  to->access = from->access;
  to->template_arguments =
      TemplateArgumentVectorCopy(from->template_arguments);
  to->owner_type = from->owner_type;
  TypeRecordIncRef(to->owner_type);
  return func(&to->base, data);
}

static ASTNodeVirtuals struct_member_vtbl = {StructMemberASTNodeDelete,
                                             StructMemberASTNodePrint, NULL,
                                             StructMemberASTNodeClone, NULL,
                                             NULL,
};

void StructMemberASTNodeSetMember(StructMemberASTNode* node,
                                  StructMember* member) {
  if (node == NULL || member == NULL) {
    return;
  }
  node->member = member;
  node->access = member->access;
  node->byte_offset = member->byte_offset;
}

ASTNode* NewStructMemberASTNode(StructMember* member, SourceLocation location) {
  StructMemberASTNode* node = ASTArenaAlloc(sizeof(StructMemberASTNode));
  ASTNodeInit(&node->base, AST_OP(structmember), member->symbol->type, location,
              &struct_member_vtbl);
  StructMemberASTNodeSetMember(node, member);
  node->template_arguments = NULL;
  node->owner_type = NULL;
  return (ASTNode*)node;
}

static void ConstantASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  Indent(indents, fp);
  ConstantASTNode* cnode = (ConstantASTNode*)node;
  switch (cnode->base.op) {
    case AST_OP(number):
      fprintf(fp,"%" PRId64 "\n", cnode->value.ivalue);
      break;
    case AST_OP(fnumber):
      fprintf(fp,"%g\n", cnode->value.fvalue);
      break;
    case AST_OP(string):
    case AST_OP(string_wide): {
      String escaped = {0};
      StringEscape(cnode->value.string, &escaped);
      fprintf(fp,"\"%s\"\n", escaped.value);
      StringDestruct(&escaped);
      break;
    }
    case AST_OP(charwide):
    case AST_OP(charconst):
      fprintf(fp,"'\\x%04x'\n", (int)cnode->value.ivalue);
      break;
    case AST_OP(label):
      fprintf(fp,"label %s\n", cnode->value.string->value);
      break;
    case AST_OP(sizeof):
    case AST_OP(alignof): {
      fprintf(fp,"%s\n", node->op == AST_OP(sizeof) ? "sizeof" : "alignof");
      SizeofASTNode* s = (SizeofASTNode*)node;
      ASTNodePrint(s->expr, indents + 2, fp);
      break;
    }
    default:
      fprintf(fp,"unknown constant op %d\n", cnode->base.op);
  }
}

// String constants own a heap-allocated String value; other constants store
// it inline in the union.
static bool ConstantOwnsString(const ASTNode* node) {
  return node->op == AST_OP(string) || node->op == AST_OP(string_wide);
}

static void ConstantASTNodeDelete(ASTNode* node) {
  ConstantASTNode* cnode = (ConstantASTNode*)node;
  if (ConstantOwnsString(node) && cnode->value.string != NULL) {
    StringDelete(cnode->value.string);
  }
  if (cnode->template_arguments != NULL) {
    VectorDeleteWithContents(cnode->template_arguments,
                             (VectorElementDestructor)TemplateArgumentDelete,
                             /*free_element=*/false);
  }
  if (cnode->conversion_type != NULL) {
    TypeRecordDelete(cnode->conversion_type);
  }
  ASTNodeBaseDelete(node);
}

static ASTNode* ConstantASTNodeClone(const ASTNode* node,
                                     ASTNode* (*func)(ASTNode* node, void*),
                                     void* data) {
  ConstantASTNode* from = (ConstantASTNode*)node;
  ConstantASTNode* to = ASTArenaAlloc(sizeof(ConstantASTNode));
  ASTNodeBaseCopy(&to->base, node);
  memcpy(&to->value, &from->value, sizeof(to->value));
  to->ihi = from->ihi;
  // The clone needs its own copy of the owned string so each node can free it.
  if (ConstantOwnsString(node) && from->value.string != NULL) {
    to->value.string = NewStringWithLength(from->value.string->value,
                                           from->value.string->length);
  }
  to->template_arguments =
      TemplateArgumentVectorCopy(from->template_arguments);
  to->conversion_type = from->conversion_type;
  if (to->conversion_type != NULL) {
    TypeRecordIncRef(to->conversion_type);
  }
  return func(&to->base, data);
}

static ASTNodeVirtuals constant_vtbl = {ConstantASTNodeDelete,
                                        ConstantASTNodePrint,
                                        NULL, ConstantASTNodeClone, NULL, NULL};

void IntConstantASTNodeInit(ConstantASTNode* node, int64_t value,
                            TypeRecord* type, SourceLocation location) {
  ASTNodeInit(&node->base, AST_OP(number), type, location, &constant_vtbl);
  node->value.ivalue = value;
  node->ihi = 0;
  node->template_arguments = NULL;
}

ASTNode* NewIntConstantASTNode(int64_t value, TypeRecord* type,
                               SourceLocation location) {
  ConstantASTNode* node = ASTArenaAlloc(sizeof(ConstantASTNode));
  IntConstantASTNodeInit(node, value, type, location);
  return (ASTNode*)node;
}

ASTNode* NewInt128ConstantASTNode(int64_t lo, int64_t hi, TypeRecord* type,
                                  SourceLocation location) {
  ConstantASTNode* node = (ConstantASTNode*)NewIntConstantASTNode(
      lo, type, location);
  node->ihi = hi;
  return (ASTNode*)node;
}

ASTNode* NewRealConstantASTNode(double value, TypeRecord* type,
                                SourceLocation location) {
  ConstantASTNode* node = ASTArenaAlloc(sizeof(ConstantASTNode));
  ASTNodeInit(&node->base, AST_OP(fnumber), type, location, &constant_vtbl);
  node->value.fvalue = value;
  node->template_arguments = NULL;
  return (ASTNode*)node;
}

ASTNode* NewStringConstantASTNode(String* value, TypeRecord* type,
                                  SourceLocation location) {
  ConstantASTNode* node = ASTArenaAlloc(sizeof(ConstantASTNode));
  ASTNodeInit(&node->base, AST_OP(string), type, location, &constant_vtbl);
  node->base.value_category = kValueCategoryLvalue;
  node->value.string = value;
  node->template_arguments = NULL;
  return (ASTNode*)node;
}

ASTNode* NewWideStringConstantASTNode(String* value, TypeRecord* type,
                                      SourceLocation location) {
  ConstantASTNode* node = ASTArenaAlloc(sizeof(ConstantASTNode));
  ASTNodeInit(&node->base, AST_OP(string_wide), type, location, &constant_vtbl);
  node->base.value_category = kValueCategoryLvalue;
  node->value.string = value;
  node->template_arguments = NULL;
  return (ASTNode*)node;
}

ASTNode* NewCharConstantASTNode(int value, TypeRecord* type,
                                SourceLocation location) {
  ConstantASTNode* node = ASTArenaAlloc(sizeof(ConstantASTNode));
  ASTNodeInit(&node->base, AST_OP(charconst), type, location, &constant_vtbl);
  node->value.ivalue = value;
  node->template_arguments = NULL;
  return (ASTNode*)node;
}

static void UnaryASTNodeDelete(ASTNode* node) {
  UnaryASTNode* unode = (UnaryASTNode*)node;
  if (unode->sub != NULL) {
    ASTNodeDelete(unode->sub);
  }
  ASTNodeBaseDelete(node);
}

static void UnaryASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ASTNodeBasePrint(node, indents, fp);
  UnaryASTNode* unode = (UnaryASTNode*)node;
  if (unode->sub != NULL) {
    ASTNodePrint(unode->sub, indents + 2, fp);
  }
}

static void UnaryASTNodeReplaceChild(ASTNode* parent, int child_id,
                                     ASTNode* child, bool delete_old_child) {
  UnaryASTNode* node = (UnaryASTNode*)parent;
  ASTNode* old = node->sub;
  node->sub = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* UnaryASTNodeClone(const ASTNode* node,
                                  ASTNode* (*func)(ASTNode* node, void*),
                                  void* data) {
  UnaryASTNode* from = (UnaryASTNode*)node;
  UnaryASTNode* to = ASTArenaAlloc(sizeof(UnaryASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->sub = ASTNodeClone(from->sub, func, data, &to->base);
  return func(&to->base, data);
}

static bool UnaryASTNodeVisit(ASTNode* node,
                              ASTNodeVisitFunc func,
                              int child_id,
                              void* data) {
  UnaryASTNode* n = (UnaryASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->sub, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void UnaryASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                  void* data) {
  UnaryASTNode* n = (UnaryASTNode*)node;
  ASTNodeTransformChild(node, 0, n->sub, func, data);
}

static ASTNodeVirtuals unary_vtbl = {UnaryASTNodeDelete, UnaryASTNodePrint,
                                     UnaryASTNodeReplaceChild,
                                     UnaryASTNodeClone, UnaryASTNodeVisit,
                                     ValueAlwaysUsed, UnaryASTNodeTransform};

// Unary AST node with a single child.
ASTNode* NewUnaryASTNode(ASTOpcode op, TypeRecord* type,
                         SourceLocation location, ASTNode* sub) {
  UnaryASTNode* node = ASTArenaAlloc(sizeof(UnaryASTNode));
  ASTNodeInit(&node->base, op, type, location, &unary_vtbl);
  node->sub = sub;
  if (sub != NULL) {
    sub->parent = (ASTNode*)node;
  }
  return (ASTNode*)node;
}

static void BinaryASTNodeDelete(ASTNode* node) {
  BinaryASTNode* bnode = (BinaryASTNode*)node;
  if (bnode->left != NULL) {
    ASTNodeDelete(bnode->left);
  }
  if (bnode->right != NULL) {
    ASTNodeDelete(bnode->right);
  }
  ASTNodeBaseDelete(node);
}

static void BinaryASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  BinaryASTNode* bnode = (BinaryASTNode*)node;
  if (bnode->right != NULL) {
    ASTNodePrint(bnode->right, indents + 2, fp);
  }
  ASTNodeBasePrint(node, indents, fp);
  if (bnode->left != NULL) {
    ASTNodePrint(bnode->left, indents + 1, fp);
  }
}

static void BinaryASTNodeReplaceChild(ASTNode* parent, int child_id,
                                      ASTNode* child, bool delete_old_child) {
  BinaryASTNode* node = (BinaryASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:  // Left child.
      old = node->left;
      node->left = child;
      break;
    case 1:  // Right child.
      old = node->right;
      node->right = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* BinaryASTNodeClone(const ASTNode* node,
                                   ASTNode* (*func)(ASTNode* node, void*),
                                   void* data) {
  BinaryASTNode* from = (BinaryASTNode*)node;
  BinaryASTNode* to = ASTArenaAlloc(sizeof(BinaryASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->left = ASTNodeClone(from->left, func, data, &to->base);
  to->right = ASTNodeClone(from->right, func, data, &to->base);
  return func(&to->base, data);
}

static bool BinaryASTNodeVisit(ASTNode* node,
                               ASTNodeVisitFunc func,
                               int child_id,
                               void* data) {
  BinaryASTNode* n = (BinaryASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->left, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->right, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void BinaryASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                   void* data) {
  BinaryASTNode* n = (BinaryASTNode*)node;
  ASTNodeTransformChild(node, 0, n->left, func, data);
  ASTNodeTransformChild(node, 1, n->right, func, data);
}

static ASTNodeVirtuals binary_vtbl = {BinaryASTNodeDelete, BinaryASTNodePrint,
                                      BinaryASTNodeReplaceChild,
                                      BinaryASTNodeClone, BinaryASTNodeVisit,
  ValueAlwaysUsed, BinaryASTNodeTransform
};

// Binary AST node, which a left and right child.
ASTNode* NewBinaryASTNode(ASTOpcode op, TypeRecord* type,
                          SourceLocation location, ASTNode* left,
                          ASTNode* right) {
  BinaryASTNode* node = ASTArenaAlloc(sizeof(BinaryASTNode));
  ASTNodeInit(&node->base, op, type, location, &binary_vtbl);
  node->left = left;
  if (left != NULL) {
    left->parent = (ASTNode*)node;
    left->child_id = 0;
  }
  node->right = right;
  if (right != NULL) {
    right->parent = (ASTNode*)node;
    right->child_id = 1;
  }
  return (ASTNode*)node;
}

// Inlined call

static void InlineCallASTNodeDelete(ASTNode* node) {
  InlineCallASTNode* bnode = (InlineCallASTNode*)node;
  if (bnode->inlined != NULL) {
    ASTNodeDelete(bnode->inlined);
  }
  if (bnode->ret_value != NULL) {
    ASTNodeDelete(bnode->ret_value);
  }
  ASTNodeBaseDelete(node);
}

static void InlineCallASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  InlineCallASTNode* cnode = (InlineCallASTNode*)node;
  if (cnode->inlined != NULL) {
    ASTNodePrint(cnode->inlined, indents + 2, fp);
  }
  ASTNodeBasePrint(node, indents, fp);
  if (cnode->ret_value != NULL) {
    ASTNodePrint(cnode->ret_value, indents + 1, fp);
  }
}

static void InlineCallASTNodeReplaceChild(ASTNode* parent, int child_id,
                                          ASTNode* child,
                                          bool delete_old_child) {
  InlineCallASTNode* node = (InlineCallASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:  // Inlined child.
      old = node->inlined;
      node->inlined = child;
      break;
    case 1:  // ret_value child.
      old = node->ret_value;
      node->ret_value = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

typedef struct {
  InlineCallASTNode* owner;
  GotoStatementASTNode* jump;
} InlineCallGotoReconnect;

static bool InlineCallNodeBelongsTo(ASTNode* node,
                                    InlineCallASTNode* owner) {
  for (ASTNode* parent = node != NULL ? node->parent : NULL;
       parent != NULL; parent = parent->parent) {
    if (parent->op == AST_OP(inline_call)) {
      return parent == (ASTNode*)owner;
    }
  }
  return false;
}

static bool FindInlineCallGotoLabel(ASTNode* node, void* data, int child_id,
                                    VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(label)) {
    return true;
  }
  InlineCallGotoReconnect* reconnect = data;
  LabelASTNode* label = (LabelASTNode*)node;
  if (InlineCallNodeBelongsTo(node, reconnect->owner) &&
      StringEqualString(reconnect->jump->label_name, &label->name)) {
    reconnect->jump->label = node;
  }
  return true;
}

static bool ReconnectInlineCallGoto(ASTNode* node, void* data, int child_id,
                                    VisitorMode mode) {
  (void)child_id;
  if (mode != kVisitPreChildren || node == NULL ||
      node->op != AST_OP(goto)) {
    return true;
  }
  InlineCallASTNode* owner = data;
  if (!InlineCallNodeBelongsTo(node, owner)) {
    return true;
  }
  GotoStatementASTNode* jump = (GotoStatementASTNode*)node;
  jump->label = NULL;
  jump->lca = owner->inlined;
  InlineCallGotoReconnect reconnect = {
      .owner = owner,
      .jump = jump,
  };
  ASTNodeVisit(owner->inlined, FindInlineCallGotoLabel, 0, &reconnect);
  return true;
}

static ASTNode* InlineCallASTNodeClone(const ASTNode* node,
                                       ASTNode* (*func)(ASTNode* node, void*),
                                       void* data) {
  InlineCallASTNode* from = (InlineCallASTNode*)node;
  InlineCallASTNode* to = ASTArenaAlloc(sizeof(InlineCallASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->inlined = ASTNodeClone(from->inlined, func, data, &to->base);
  to->ret_value = ASTNodeClone(from->ret_value, func, data, &to->base);
  to->cxx_receiver = from->cxx_receiver;
  ASTNodeVisit(to->inlined, ReconnectInlineCallGoto, 0, to);
  return func(&to->base, data);
}

static bool InlineCallASTNodeVisit(ASTNode* node,
                                   ASTNodeVisitFunc func,
                                   int child_id,
                                   void* data) {
  InlineCallASTNode* n = (InlineCallASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->inlined, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->ret_value, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void InlineCallASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                       void* data) {
  InlineCallASTNode* n = (InlineCallASTNode*)node;
  ASTNodeTransformChild(node, 0, n->inlined, func, data);
  ASTNodeTransformChild(node, 1, n->ret_value, func, data);
}

static ASTNodeVirtuals inline_call_vtbl = {
    InlineCallASTNodeDelete, InlineCallASTNodePrint,
    InlineCallASTNodeReplaceChild, InlineCallASTNodeClone,
    InlineCallASTNodeVisit, ValueAlwaysUsed, InlineCallASTNodeTransform};

ASTNode* NewInlineCallASTNode(TypeRecord* type, SourceLocation location,
                              ASTNode* inlined, ASTNode* ret_value) {
  InlineCallASTNode* node = ASTArenaAlloc(sizeof(InlineCallASTNode));
  ASTNodeInit(&node->base, AST_OP(inline_call), type, location,
              &inline_call_vtbl);
  node->inlined = inlined;
  inlined->parent = (ASTNode*)node;
  inlined->child_id = 0;
  node->ret_value = ret_value;
  if (ret_value != NULL) {
    ret_value->parent = (ASTNode*)node;
    ret_value->child_id = 1;
  }
  node->cxx_receiver = NULL;
  return (ASTNode*)node;
}

static void VectorASTNodeDelete(ASTNode* node) {
  VectorASTNode* vnode = (VectorASTNode*)node;
  if (vnode->left != NULL) {
    ASTNodeDelete(vnode->left);
  }
  for (size_t i = 0; i < vnode->children->length; i++) {
    ASTNode* child = (ASTNode*)vnode->children->value.p[i];
    if (child != NULL) {
      ASTNodeDelete(child);
    }
  }
  // children is heap-allocated (NewVector), so free the struct too.
  VectorDelete(vnode->children);
  TypeRecordDelete(vnode->caller_contract_function);
  ASTNodeBaseDelete(node);
}

static void VectorASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  VectorASTNode* vnode = (VectorASTNode*)node;
  if (vnode->left != NULL) {
    ASTNodePrint(vnode->left, indents + 2, fp);
  }
  ASTNodeBasePrint(node, indents, fp);
  size_t num_children = vnode->children->length;
  for (size_t i = 0; i < num_children; i++) {
    Indent(indents + 2, fp);
    fprintf(fp,"[%zd]:\n", i);
    ASTNodePrint((ASTNode*)vnode->children->value.p[i], indents + 4, fp);
  }
}

static void VectorASTNodeReplaceChild(ASTNode* parent, int child_id,
                                      ASTNode* child, bool delete_old_child) {
  VectorASTNode* node = (VectorASTNode*)parent;
  // child_id indexes `children` directly; the callee in `left` is not reachable
  // this way, so a visitor's child_id (which reserves 0 for it) must be mapped
  // before it gets here.
  assert(child_id >= 0 && (size_t)child_id < node->children->length);
  ASTNode* old = node->children->value.p[child_id];
  node->children->value.p[child_id] = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* VectorASTNodeClone(const ASTNode* node,
                                   ASTNode* (*func)(ASTNode* node, void*),
                                   void* data) {
  VectorASTNode* from = (VectorASTNode*)node;
  VectorASTNode* to = ASTArenaAlloc(sizeof(VectorASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->left = ASTNodeClone(from->left, func, data, &to->base);
  to->children = NewVector();
  for (size_t i = 0; i < from->children->length; i++) {
    ASTNode* child =
        ASTNodeClone(from->children->value.p[i], func, data, &to->base);
    VectorAppend(to->children, child);
  }
  to->caller_contract_function =
      from->caller_contract_function != NULL
          ? TypeRecordCopy(from->caller_contract_function)
          : NULL;
  return func(&to->base, data);
}

static bool VectorASTNodeVisit(ASTNode* node,
                               ASTNodeVisitFunc func,
                               int child_id,
                               void* data) {
  VectorASTNode* n = (VectorASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->left, func, 0, data)) {
    return false;
  }
  for (size_t i = 0; i < n->children->length; i++) {
    if (!ASTNodeVisit(n->children->value.p[i], func, (int)i+1, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void VectorASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                   void* data) {
  VectorASTNode* n = (VectorASTNode*)node;
  ASTNode* transformed = ASTNodeVisitAndTransform(n->left, func, data);
  if (transformed != n->left) {
    ASTNode* old = n->left;
    n->left = transformed;
    SetParent(transformed, node, 0);
    ASTNodeDelete(old);
  }
  for (size_t i = n->children->length; i > 0; i--) {
    ASTNodeTransformVectorElement(node, n->children, i - 1, func, data);
  }
}

static ASTNodeVirtuals vector_vtbl = {VectorASTNodeDelete, VectorASTNodePrint,
                                      VectorASTNodeReplaceChild,
                                      VectorASTNodeClone, VectorASTNodeVisit,
                                      ValueAlwaysUsed, VectorASTNodeTransform};

ASTNode* NewVectorASTNode(ASTOpcode op, TypeRecord* type,
                          SourceLocation location, ASTNode* left,
                          Vector* children) {
  VectorASTNode* node = ASTArenaAlloc(sizeof(VectorASTNode));
  ASTNodeInit(&node->base, op, type, location, &vector_vtbl);
  node->left = left;
  if (left != NULL) {
    left->parent = &node->base;
  }
  node->children = children;
  node->caller_contract_function = NULL;
  for (size_t i = 0; i < children->length; i++) {
    ASTNode* child = children->value.p[i];
    child->parent = (ASTNode*)node;
    child->child_id = (int)i;
  }
  return (ASTNode*)node;
}

static void RequiresExpressionASTNodePrint(ASTNode* node, int indents,
                                           FILE* fp) {
  Indent(indents, fp);
  fprintf(fp, "requires-expression\n");
  ASTNodeBasePrint(node, indents + 2, fp);
}

static void RequiresExpressionASTNodeDelete(ASTNode* node) {
  RequiresExpressionASTNode* requires_node =
      (RequiresExpressionASTNode*)node;
  ConstraintExprDelete(requires_node->constraint);
  requires_node->constraint = NULL;
  ASTNodeBaseDelete(node);
}

static ASTNode* RequiresExpressionASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*),
    void* data) {
  const RequiresExpressionASTNode* from =
      (const RequiresExpressionASTNode*)node;
  RequiresExpressionASTNode* to =
      ASTArenaAlloc(sizeof(RequiresExpressionASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->constraint = ConceptsCloneConstraint(from->constraint);
  return func(&to->base, data);
}

static ASTNodeVirtuals requires_expr_vtbl = {
    RequiresExpressionASTNodeDelete, RequiresExpressionASTNodePrint,
    NULL, RequiresExpressionASTNodeClone, NULL, NULL};

ASTNode* NewRequiresExpressionASTNode(ConstraintExpr* constraint,
                                      SourceLocation location) {
  RequiresExpressionASTNode* node =
      ASTArenaAlloc(sizeof(RequiresExpressionASTNode));
  ASTNodeInit(&node->base, AST_OP(requires_expr),
              NewTypeRecordWithSize(kTypeBool, kQualPlain), location,
              &requires_expr_vtbl);
  node->constraint = constraint;
  return (ASTNode*)node;
}

// Cast AST Node.
static void CastASTNodeDelete(ASTNode* node) {
  CastASTNode* cnode = (CastASTNode*)node;
  if (cnode->cast_type != NULL) {
    TypeRecordDelete(cnode->cast_type);
  }
  if (cnode->expr != NULL) {
    ASTNodeDelete(cnode->expr);
  }
  ASTNodeBaseDelete(node);
}

static void CastASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  CastASTNode* cnode = (CastASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, cnode->kind == kCastBit ? "bit-cast\n" : "cast\n");
  Indent(indents, fp);
  TypeRecordPrint(cnode->cast_type, fp);
  if (cnode->expr != NULL) {
    ASTNodePrint(cnode->expr, indents + 2, fp);
  }
}

static void CastASTNodeReplaceChild(ASTNode* parent, int child_id,
                                    ASTNode* child, bool delete_old_child) {
  CastASTNode* node = (CastASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* CastASTNodeClone(const ASTNode* node,
                                 ASTNode* (*func)(ASTNode* node, void*),
                                 void* data) {
  CastASTNode* from = (CastASTNode*)node;
  CastASTNode* to = ASTArenaAlloc(sizeof(CastASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->cast_type = from->cast_type;
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  to->kind = from->kind;
  to->dynamic_runtime = from->dynamic_runtime;
  to->global_scope_new = from->global_scope_new;
  TypeRecordIncRef(to->cast_type);
  return func(&to->base, data);
}

static bool CastASTNodeVisit(ASTNode* node,
                             ASTNodeVisitFunc func,
                             int child_id, void* data) {
  CastASTNode* n = (CastASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static bool CastASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  CastASTNode* n = (CastASTNode*)node;
  if (TypeIsVoid(n->cast_type)) {
    return false;
  }
  return ASTNodeUsesValue(node->parent, node);
}

static void CastASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                 void* data) {
  CastASTNode* n = (CastASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
}

static ASTNodeVirtuals cast_vtbl = {CastASTNodeDelete, CastASTNodePrint,
                                    CastASTNodeReplaceChild, CastASTNodeClone,
                                    CastASTNodeVisit,
  CastASTNodeUsesValue, CastASTNodeTransform
};

ASTNode* NewCastASTNode(TypeRecord* type, SourceLocation location,
                        ASTNode* expr) {
  CastASTNode* node = ASTArenaAlloc(sizeof(CastASTNode));
  ASTNodeInit(&node->base, AST_OP(cast), NULL, location, &cast_vtbl);
  node->cast_type = type;
  TypeRecordIncRef(type);
  node->expr = expr;
  node->kind = kCastCStyle;
  node->dynamic_runtime = false;
  node->global_scope_new = false;
  expr->parent = (ASTNode*)node;
  return (ASTNode*)node;
}

// Pointer scale AST node
static void PtrScaleASTNodeDelete(ASTNode* node) {
  PtrScaleASTNode* cnode = (PtrScaleASTNode*)node;
  if (cnode->ref_type != NULL) {
    TypeRecordDelete(cnode->ref_type);
  }
  if (cnode->expr != NULL) {
    ASTNodeDelete(cnode->expr);
  }
  ASTNodeBaseDelete(node);
}

static void PtrScaleASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  PtrScaleASTNode* cnode = (PtrScaleASTNode*)node;
  Indent(indents, fp);
  fprintf(fp,"ptr-scale\n");
  Indent(indents, fp);
  TypeRecordPrint(cnode->ref_type, fp);
  if (cnode->expr != NULL) {
    ASTNodePrint(cnode->expr, indents + 2, fp);
  }
}

static void PtrScaleASTNodeReplaceChild(ASTNode* parent, int child_id,
                                    ASTNode* child, bool delete_old_child) {
  PtrScaleASTNode* node = (PtrScaleASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* PtrScaleASTNodeClone(const ASTNode* node,
                                 ASTNode* (*func)(ASTNode* node, void*),
                                 void* data) {
  PtrScaleASTNode* from = (PtrScaleASTNode*)node;
  PtrScaleASTNode* to = ASTArenaAlloc(sizeof(PtrScaleASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->ref_type = from->ref_type;
  to->scale_op = from->scale_op;
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  TypeRecordIncRef(to->ref_type);
  return func(&to->base, data);
}

static bool PtrScaleASTNodeVisit(ASTNode* node,
                                 ASTNodeVisitFunc func,
                                 int child_id, void* data) {
  PtrScaleASTNode* n = (PtrScaleASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static bool PtrScaleASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  return ASTNodeUsesValue(node->parent, node);
}

static void PtrScaleASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                     void* data) {
  PtrScaleASTNode* n = (PtrScaleASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
}

static ASTNodeVirtuals ptr_scale_vtbl = {PtrScaleASTNodeDelete, PtrScaleASTNodePrint,
                                    PtrScaleASTNodeReplaceChild, PtrScaleASTNodeClone,
  PtrScaleASTNodeVisit,
  PtrScaleASTNodeUsesValue, PtrScaleASTNodeTransform,
};

ASTNode* NewPtrScaleASTNode(TypeRecord* type, ASTOpcode scale_op, ASTNode* expr,
                            SourceLocation location) {
  PtrScaleASTNode* node = ASTArenaAlloc(sizeof(PtrScaleASTNode));
  ASTNodeInit(&node->base, AST_OP(ptr_scale), NULL, location, &ptr_scale_vtbl);
  node->ref_type = type;
  node->scale_op = scale_op;
  TypeRecordIncRef(type);
  node->expr = expr;
  expr->parent = (ASTNode*)node;
  return (ASTNode*)node;
}


// Sizeof AST Node

void SizeofASTNodeDelete(ASTNode* node) {
  SizeofASTNode* snode = (SizeofASTNode*)node;
  if (snode->expr != NULL) {
    ASTNodeDelete(snode->expr);
  }
  if (snode->type_operand != NULL) {
    TypeRecordDelete(snode->type_operand);
  }
  ASTNodeBaseDelete(node);
}

void SizeofASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  SizeofASTNode* snode = (SizeofASTNode*)node;
  fprintf(fp, "%s ", node->op == AST_OP(sizeof) ? "sizeof" : "alignof");
  if (snode->expr != NULL) {
    ASTNodePrint(snode->expr, indents + 2, fp);
  } else {
    ConstantASTNodePrint((ASTNode*)&snode->base, indents + 2, fp);
  }
}

void SizeofASTNodeReplaceChild(ASTNode* parent, int child_id, ASTNode* child,
                               bool delete_old_child) {
  SizeofASTNode* node = (SizeofASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* SizeofASTNodeClone(const ASTNode* node,
                                   ASTNode* (*func)(ASTNode* node, void*),
                                   void* data) {
  SizeofASTNode* from = (SizeofASTNode*)node;
  SizeofASTNode* to = ASTArenaAlloc(sizeof(SizeofASTNode));
  memcpy(&to->base, &from->base, sizeof(to->base));
  TypeRecordIncRef(to->base.base.type);
  to->expr = ASTNodeClone(from->expr, func, data, &to->base.base);
  to->type_operand = from->type_operand;
  if (to->type_operand != NULL) {
    TypeRecordIncRef(to->type_operand);
  }
  to->is_pack_size = from->is_pack_size;
  return func(&to->base.base, data);
}

static bool SizeofASTNodeVisit(ASTNode* node,
                               ASTNodeVisitFunc func,
                               int child_id, void* data) {
  SizeofASTNode* n = (SizeofASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void SizeofASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                   void* data) {
  SizeofASTNode* n = (SizeofASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
}

static ASTNodeVirtuals sizeof_vtbl = {SizeofASTNodeDelete, SizeofASTNodePrint,
                                      SizeofASTNodeReplaceChild,
                                      SizeofASTNodeClone, SizeofASTNodeVisit,
                                      ValueAlwaysUsed, SizeofASTNodeTransform};

ASTNode* NewSizeofASTNodeWithKnownSize(int size, SourceLocation location) {
  SizeofASTNode* node = ASTArenaAlloc(sizeof(SizeofASTNode));
  TypeRecord* type = NewTypeRecordWithSize(kTypeInt | kTypeUnsigned, kQualConst);
  IntConstantASTNodeInit(&node->base, size, type, location);
  node->base.base.virtuals = &sizeof_vtbl;
  node->expr = NULL;
  node->type_operand = NULL;
  node->is_pack_size = false;
  node->base.base.op = AST_OP(sizeof);
  return (ASTNode*)node;
}

ASTNode* NewSizeofASTNodeWithType(TypeRecord* type, SourceLocation location) {
  SizeofASTNode* node = ASTArenaAlloc(sizeof(SizeofASTNode));
  TypeRecord* result_type =
      NewTypeRecordWithSize(kTypeInt | kTypeUnsigned, kQualConst);
  IntConstantASTNodeInit(&node->base, type != NULL ? type->size : 0,
                         result_type, location);
  node->base.base.virtuals = &sizeof_vtbl;
  node->expr = NULL;
  node->type_operand = type;
  if (type != NULL) {
    TypeRecordIncRef(type);
  }
  node->is_pack_size = false;
  node->base.base.op = AST_OP(sizeof);
  return (ASTNode*)node;
}

ASTNode* NewSizeofASTNodeWithExpression(ASTNode* expr,
                                        SourceLocation location) {
  SizeofASTNode* node = ASTArenaAlloc(sizeof(SizeofASTNode));
  TypeRecord* type = NewTypeRecordWithSize(kTypeInt | kTypeUnsigned, kQualConst);
  IntConstantASTNodeInit(&node->base, 0, type, location);
  node->base.base.virtuals = &sizeof_vtbl;
  node->base.base.op = AST_OP(sizeof);
  node->expr = expr;
  node->type_operand = NULL;
  node->is_pack_size = false;
  expr->parent = (ASTNode*)node;
  return (ASTNode*)node;
}

ASTNode* NewSizeofPackASTNode(ASTNode* expr, SourceLocation location) {
  ASTNode* node = NewSizeofASTNodeWithExpression(expr, location);
  ((SizeofASTNode*)node)->is_pack_size = true;
  return node;
}

ASTNode* NewAlignofASTNodeWithKnownAlignment(int alignment,
                                             SourceLocation location) {
  ASTNode* node = NewSizeofASTNodeWithKnownSize(alignment, location);
  node->op = AST_OP(alignof);
  return node;
}

ASTNode* NewAlignofASTNodeWithType(TypeRecord* type, SourceLocation location) {
  ASTNode* node = NewSizeofASTNodeWithType(type, location);
  node->op = AST_OP(alignof);
  return node;
}

ASTNode* NewAlignofASTNodeWithExpression(ASTNode* expr,
                                         SourceLocation location) {
  ASTNode* node = NewSizeofASTNodeWithExpression(expr, location);
  node->op = AST_OP(alignof);
  return node;
}

// typeid AST Node

static void TypeidASTNodeDelete(ASTNode* node) {
  TypeidASTNode* tnode = (TypeidASTNode*)node;
  if (tnode->expr != NULL) {
    ASTNodeDelete(tnode->expr);
  }
  TypeRecordDelete(tnode->operand_type);
  ASTNodeBaseDelete(node);
}

static void TypeidASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  TypeidASTNode* tnode = (TypeidASTNode*)node;
  fprintf(fp, "typeid ");
  if (tnode->expr != NULL) {
    ASTNodePrint(tnode->expr, indents + 2, fp);
  }
}

static void TypeidASTNodeReplaceChild(ASTNode* parent, int child_id,
                                      ASTNode* child, bool delete_old_child) {
  TypeidASTNode* node = (TypeidASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* TypeidASTNodeClone(const ASTNode* node,
                                   ASTNode* (*func)(ASTNode* node, void*),
                                   void* data) {
  TypeidASTNode* from = (TypeidASTNode*)node;
  TypeidASTNode* to = ASTArenaAlloc(sizeof(TypeidASTNode));
  memcpy(&to->base, &from->base, sizeof(to->base));
  TypeRecordIncRef(to->base.type);
  to->expr = from->expr != NULL ? ASTNodeClone(from->expr, func, data, &to->base)
                                : NULL;
  to->operand_type = from->operand_type;
  TypeRecordIncRef(to->operand_type);
  return func(&to->base, data);
}

static bool TypeidASTNodeVisit(ASTNode* node,
                               ASTNodeVisitFunc func,
                               int child_id, void* data) {
  TypeidASTNode* n = (TypeidASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (n->expr != NULL) {
    if (!ASTNodeVisit(n->expr, func, 0, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void TypeidASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                   void* data) {
  TypeidASTNode* n = (TypeidASTNode*)node;
  if (n->expr != NULL) {
    ASTNodeTransformChild(node, 0, n->expr, func, data);
  }
}

static ASTNodeVirtuals typeid_vtbl = {TypeidASTNodeDelete, TypeidASTNodePrint,
                                      TypeidASTNodeReplaceChild,
                                      TypeidASTNodeClone, TypeidASTNodeVisit,
                                      ValueAlwaysUsed, TypeidASTNodeTransform};

ASTNode* NewTypeidASTNodeWithType(TypeRecord* type, SourceLocation location) {
  TypeidASTNode* node = ASTArenaAlloc(sizeof(TypeidASTNode));
  ASTNodeInit(&node->base, AST_OP(typeid), NULL, location, &typeid_vtbl);
  node->expr = NULL;
  node->operand_type = type;
  TypeRecordIncRef(type);
  return (ASTNode*)node;
}

ASTNode* NewTypeidASTNodeWithExpression(ASTNode* expr, SourceLocation location) {
  TypeidASTNode* node = ASTArenaAlloc(sizeof(TypeidASTNode));
  ASTNodeInit(&node->base, AST_OP(typeid), NULL, location, &typeid_vtbl);
  node->expr = expr;
  node->operand_type = NULL;
  if (expr != NULL) {
    expr->parent = (ASTNode*)node;
  }
  return (ASTNode*)node;
}

// C++26 reflection and splice AST nodes.

static void ReflectionASTNodeDelete(ASTNode* node) {
  ReflectionASTNode* reflection = (ReflectionASTNode*)node;
  ASTNodeDelete(reflection->operand);
  TypeRecordDelete(reflection->operand_type);
  ASTNodeBaseDelete(node);
}

static void ReflectionASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ReflectionASTNode* reflection = (ReflectionASTNode*)node;
  Indent(indents, fp);
  if (node->op == AST_OP(reflection_constant)) {
    fprintf(fp, "<reflection>\n");
  } else if (node->op == AST_OP(token_sequence_literal)) {
    fprintf(fp, "^{...}\n");
  } else {
    fprintf(fp, "^^\n");
  }
  if (reflection->operand != NULL) {
    ASTNodePrint(reflection->operand, indents + 2, fp);
  } else if (reflection->operand_type != NULL) {
    TypeRecordPrint(reflection->operand_type, fp);
    fprintf(fp, "\n");
  } else if (reflection->value != NULL) {
    const char* name = ReflectionValueIdentifier(reflection->value);
    Indent(indents + 2, fp);
    fprintf(fp, "%s\n", name != NULL ? name : "<unnamed>");
  }
}

static void ReflectionASTNodeReplaceChild(ASTNode* parent, int child_id,
                                          ASTNode* child,
                                          bool delete_old_child) {
  ReflectionASTNode* node = (ReflectionASTNode*)parent;
  ASTNode* old = node->operand;
  node->operand = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ReflectionASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  const ReflectionASTNode* from = (const ReflectionASTNode*)node;
  ReflectionASTNode* to = ASTArenaAlloc(sizeof(*to));
  ASTNodeBaseCopy(&to->base, node);
  to->operand_kind = from->operand_kind;
  to->operand =
      ASTNodeClone(from->operand, func, data, (ASTNode*)to);
  to->operand_type = from->operand_type != NULL
                         ? TypeRecordCopy(from->operand_type)
                         : NULL;
  TypeRecordIncRef(to->operand_type);
  to->namespace_ = from->namespace_;
  to->value = from->value;
  if (node->op == AST_OP(token_sequence_literal) && from->value != NULL &&
      from->value->kind == kReflectionTokenSequence) {
    Vector pieces;
    VectorInit(&pieces);
    for (size_t i = 0; i < from->value->token_sequence.length; i++) {
      TokenSequenceToken* source = from->value->token_sequence.value.p[i];
      ASTNode* pseudo =
          source != NULL && source->pseudo_value != NULL
              ? ASTNodeClone(source->pseudo_value, func, data, NULL)
              : NULL;
      TokenSequenceToken* copy =
          source != NULL
              ? TokenSequenceTokenNew(
                    source->kind, source->spelling.value,
                    source->spelling.length, source->location, pseudo)
              : NULL;
      if (copy != NULL) {
        copy->piece_kind = source->piece_kind;
        VectorAppend(&pieces, copy);
      }
    }
    to->value =
        ReflectionCreateTokenSequence(&pieces, from->value->location);
    VectorDestructWithContents(
        &pieces, (VectorElementDestructor)TokenSequenceTokenDelete,
        /*free_element=*/false);
  }
  return func((ASTNode*)to, data);
}

static bool ReflectionASTNodeVisit(
    ASTNode* node, ASTNodeVisitFunc func,
    int child_id, void* data) {
  ReflectionASTNode* reflection = (ReflectionASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(reflection->operand, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ReflectionASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                       void* data) {
  ReflectionASTNode* reflection = (ReflectionASTNode*)node;
  ASTNodeTransformChild(node, 0, reflection->operand, func, data);
}

static ASTNodeVirtuals reflection_vtbl = {
    ReflectionASTNodeDelete,       ReflectionASTNodePrint,
    ReflectionASTNodeReplaceChild, ReflectionASTNodeClone,
    ReflectionASTNodeVisit,        ValueAlwaysUsed,
    ReflectionASTNodeTransform};

ASTNode* NewReflectionASTNode(ReflectionOperandKind operand_kind,
                              ASTNode* operand, TypeRecord* operand_type,
                              Namespace* namespace_,
                              SourceLocation location) {
  ReflectionASTNode* node = ASTArenaAlloc(sizeof(*node));
  TypeRecord* type =
      NewTypeRecordWithSize(kTypeReflection, kQualPlain);
  ASTNodeInit(&node->base, AST_OP(reflect), type, location, &reflection_vtbl);
  node->operand_kind = operand_kind;
  node->operand = operand;
  node->operand_type = operand_type;
  node->namespace_ = namespace_;
  node->value = NULL;
  SetParent(operand, (ASTNode*)node, 0);
  return (ASTNode*)node;
}

ASTNode* NewReflectionConstantASTNode(ReflectionValue* value,
                                      SourceLocation location) {
  ASTNode* node = NewReflectionASTNode(kReflectionOperandValue, NULL, NULL, NULL,
                                      location);
  node->op = AST_OP(reflection_constant);
  ((ReflectionASTNode*)node)->value = value;
  return node;
}

ASTNode* NewTokenSequenceLiteralASTNode(ReflectionValue* value,
                                        SourceLocation location) {
  ASTNode* node = NewReflectionASTNode(kReflectionOperandValue, NULL, NULL, NULL,
                                      location);
  node->op = AST_OP(token_sequence_literal);
  ((ReflectionASTNode*)node)->value = value;
  return node;
}

static void SpliceASTNodeDelete(ASTNode* node) {
  SpliceASTNode* splice = (SpliceASTNode*)node;
  ASTNodeDelete(splice->reflection);
  ASTNodeBaseDelete(node);
}

static void SpliceASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  SpliceASTNode* splice = (SpliceASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "[:\n");
  ASTNodePrint(splice->reflection, indents + 2, fp);
  Indent(indents, fp);
  fprintf(fp, ":]\n");
}

static void SpliceASTNodeReplaceChild(ASTNode* parent, int child_id,
                                      ASTNode* child,
                                      bool delete_old_child) {
  SpliceASTNode* node = (SpliceASTNode*)parent;
  ASTNode* old = node->reflection;
  node->reflection = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* SpliceASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  const SpliceASTNode* from = (const SpliceASTNode*)node;
  SpliceASTNode* to = ASTArenaAlloc(sizeof(*to));
  ASTNodeBaseCopy(&to->base, node);
  to->reflection =
      ASTNodeClone(from->reflection, func, data, (ASTNode*)to);
  to->context = from->context;
  return func((ASTNode*)to, data);
}

static bool SpliceASTNodeVisit(
    ASTNode* node, ASTNodeVisitFunc func,
    int child_id, void* data) {
  SpliceASTNode* splice = (SpliceASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(splice->reflection, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void SpliceASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                   void* data) {
  SpliceASTNode* splice = (SpliceASTNode*)node;
  ASTNodeTransformChild(node, 0, splice->reflection, func, data);
}

static ASTNodeVirtuals splice_vtbl = {
    SpliceASTNodeDelete,       SpliceASTNodePrint,
    SpliceASTNodeReplaceChild, SpliceASTNodeClone,
    SpliceASTNodeVisit,        ValueAlwaysUsed,
    SpliceASTNodeTransform};

ASTNode* NewSpliceASTNode(ASTNode* reflection, SpliceContext context,
                          SourceLocation location) {
  SpliceASTNode* node = ASTArenaAlloc(sizeof(*node));
  ASTNodeInit(&node->base, AST_OP(splice), NULL, location, &splice_vtbl);
  node->reflection = reflection;
  node->context = context;
  SetParent(reflection, (ASTNode*)node, 0);
  return (ASTNode*)node;
}

static void SpliceQualifiedASTNodeDelete(ASTNode* node) {
  SpliceQualifiedASTNode* splice = (SpliceQualifiedASTNode*)node;
  ASTNodeDelete(splice->reflection);
  ASTNodeDelete(splice->suffix);
  ASTNodeBaseDelete(node);
}
static void SpliceQualifiedASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  SpliceQualifiedASTNode* splice = (SpliceQualifiedASTNode*)node;
  Indent(indents, fp); fprintf(fp, "[: ]::\n");
  ASTNodePrint(splice->reflection, indents + 2, fp);
  ASTNodePrint(splice->suffix, indents + 2, fp);
}
static void SpliceQualifiedASTNodeReplaceChild(ASTNode* parent, int child_id,
                                               ASTNode* child, bool delete_old_child) {
  SpliceQualifiedASTNode* node = (SpliceQualifiedASTNode*)parent;
  ASTNode** slot = child_id == 0 ? &node->reflection : &node->suffix;
  ASTNode* old = *slot; *slot = child; SetParent(child, parent, child_id);
  if (delete_old_child) ASTNodeDelete(old);
}
static ASTNode* SpliceQualifiedASTNodeClone(const ASTNode* node,
    ASTNode* (*func)(ASTNode* node, void*), void* data) {
  const SpliceQualifiedASTNode* from = (const SpliceQualifiedASTNode*)node;
  SpliceQualifiedASTNode* to = ASTArenaAlloc(sizeof(*to));
  ASTNodeBaseCopy(&to->base, node);
  to->reflection = ASTNodeClone(from->reflection, func, data, (ASTNode*)to);
  to->suffix = ASTNodeClone(from->suffix, func, data, (ASTNode*)to);
  return func((ASTNode*)to, data);
}
static bool SpliceQualifiedASTNodeVisit(ASTNode* node,
    ASTNodeVisitFunc func, int child_id, void* data) {
  SpliceQualifiedASTNode* splice = (SpliceQualifiedASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(splice->reflection, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(splice->suffix, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}
static void SpliceQualifiedASTNodeTransform(ASTNode* node, ASTNodeTransformer func, void* data) {
  SpliceQualifiedASTNode* splice = (SpliceQualifiedASTNode*)node;
  ASTNodeTransformChild(node, 0, splice->reflection, func, data);
  ASTNodeTransformChild(node, 1, splice->suffix, func, data);
}
static ASTNodeVirtuals splice_qualified_vtbl = {
    SpliceQualifiedASTNodeDelete, SpliceQualifiedASTNodePrint,
    SpliceQualifiedASTNodeReplaceChild, SpliceQualifiedASTNodeClone,
    SpliceQualifiedASTNodeVisit, ValueAlwaysUsed, SpliceQualifiedASTNodeTransform};
ASTNode* NewSpliceQualifiedASTNode(ASTNode* reflection, ASTNode* suffix,
                                   SourceLocation location) {
  SpliceQualifiedASTNode* node = ASTArenaAlloc(sizeof(*node));
  ASTNodeInit(&node->base, AST_OP(splice_qualified), NULL, location, &splice_qualified_vtbl);
  node->reflection = reflection; node->suffix = suffix;
  SetParent(reflection, (ASTNode*)node, 0); SetParent(suffix, (ASTNode*)node, 1);
  return (ASTNode*)node;
}
static void ConstevalBlockASTNodeDelete(ASTNode* node) {
  ConstevalBlockASTNode* block = (ConstevalBlockASTNode*)node;
  ASTNodeDelete(block->body); ASTNodeBaseDelete(node);
}
static void ConstevalBlockASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ConstevalBlockASTNode* block = (ConstevalBlockASTNode*)node;
  Indent(indents, fp); fprintf(fp, "consteval {\n");
  ASTNodePrint(block->body, indents + 2, fp);
  Indent(indents, fp); fprintf(fp, "}\n");
}
static void ConstevalBlockASTNodeReplaceChild(ASTNode* parent, int child_id,
                                              ASTNode* child, bool delete_old_child) {
  ConstevalBlockASTNode* node = (ConstevalBlockASTNode*)parent;
  ASTNode* old = node->body; node->body = child; SetParent(child, parent, child_id);
  if (delete_old_child) ASTNodeDelete(old);
}
static ASTNode* ConstevalBlockASTNodeClone(const ASTNode* node,
    ASTNode* (*func)(ASTNode* node, void*), void* data) {
  const ConstevalBlockASTNode* from = (const ConstevalBlockASTNode*)node;
  ConstevalBlockASTNode* to = ASTArenaAlloc(sizeof(*to));
  ASTNodeBaseCopy(&to->base, node);
  to->body = ASTNodeClone(from->body, func, data, (ASTNode*)to);
  to->had_parse_errors = from->had_parse_errors;
  return func((ASTNode*)to, data);
}
static bool ConstevalBlockASTNodeVisit(ASTNode* node,
    ASTNodeVisitFunc func, int child_id, void* data) {
  ConstevalBlockASTNode* block = (ConstevalBlockASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(block->body, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}
static void ConstevalBlockASTNodeTransform(ASTNode* node, ASTNodeTransformer func, void* data) {
  ConstevalBlockASTNode* block = (ConstevalBlockASTNode*)node;
  ASTNodeTransformChild(node, 0, block->body, func, data);
}
static ASTNodeVirtuals consteval_block_vtbl = {
    ConstevalBlockASTNodeDelete, ConstevalBlockASTNodePrint,
    ConstevalBlockASTNodeReplaceChild, ConstevalBlockASTNodeClone,
    ConstevalBlockASTNodeVisit, ValueAlwaysUsed, ConstevalBlockASTNodeTransform};
ASTNode* NewConstevalBlockASTNode(ASTNode* body, SourceLocation location) {
  ConstevalBlockASTNode* node = ASTArenaAlloc(sizeof(*node));
  ASTNodeInit(&node->base, AST_OP(consteval_block), NULL, location, &consteval_block_vtbl);
  node->body = body;
  node->had_parse_errors = false;
  SetParent(body, (ASTNode*)node, 0);
  return (ASTNode*)node;
}

static void MacroNameASTNodeDelete(ASTNode* node) {
  MacroNameASTNode* mnode = (MacroNameASTNode*)node;
  StringDestruct(&mnode->macro_name);
  ASTNodeBaseDelete(node);
}

static void MacroNameASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  MacroNameASTNode* mnode = (MacroNameASTNode*)node;
  fprintf(fp,"macro: %s", mnode->macro_name.value);
}

static ASTNode* MacroNameASTNodeClone(const ASTNode* node,
                                      ASTNode* (*func)(ASTNode* node, void*),
                                      void* data) {
  MacroNameASTNode* from = (MacroNameASTNode*)node;
  MacroNameASTNode* to = ASTArenaAlloc(sizeof(MacroNameASTNode));
  ASTNodeBaseCopy(&to->base, node);
  StringInit(&to->macro_name, from->macro_name.value);
  return func(&to->base, data);
}

static ASTNodeVirtuals macro_vtbl = {
    MacroNameASTNodeDelete, MacroNameASTNodePrint, NULL, MacroNameASTNodeClone, NULL, NULL};

ASTNode* NewMacroNameASTNode(String* macro_name, SourceLocation location) {
  MacroNameASTNode* node = ASTArenaAlloc(sizeof(MacroNameASTNode));
  ASTNodeInit(&node->base, AST_OP(macro), NULL, location, &macro_vtbl);
  StringInit(&node->macro_name, macro_name->value);
  return (ASTNode*)node;
}

static void GotoStatementASTNodeDelete(ASTNode* node) {
  GotoStatementASTNode* g = (GotoStatementASTNode*)node;
  if (g->label_name != NULL) {
    StringDelete(g->label_name);
  }
  if (g->target_expr != NULL) {
    ASTNodeDelete(g->target_expr);
  }
  ASTNodeBaseDelete(node);
}

static void GotoStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  GotoStatementASTNode* g = (GotoStatementASTNode*)node;
  Indent(indents, fp);
  if (g->target_expr != NULL) {
    fprintf(fp, "*\n");
    ASTNodePrint(g->target_expr, indents + 2, fp);
  } else {
    fprintf(fp, "%s\n", g->label_name != NULL ? g->label_name->value : "<null>");
  }
  ASTNodeBasePrint(node, indents + 2, fp);
}

static void GotoStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                             ASTNode* child,
                                             bool delete_old_child) {
  GotoStatementASTNode* g = (GotoStatementASTNode*)parent;
  ASTNode* old = g->target_expr;
  g->target_expr = child;
  SetParent(child, parent, child_id);
  if (delete_old_child && old != NULL) {
    ASTNodeDelete(old);
  }
}

static ASTNode* GotoStatementASTNodeClone(const ASTNode* node,
                                 ASTNode* (*func)(ASTNode* node, void*),
                                 void* data) {
  GotoStatementASTNode* from = (GotoStatementASTNode*)node;
  GotoStatementASTNode* to = ASTArenaAlloc(sizeof(GotoStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->label_name =
      from->label_name != NULL ? NewString(from->label_name->value) : NULL;
  to->target_expr =
      from->target_expr != NULL
          ? ASTNodeClone(from->target_expr, func, data, &to->base)
          : NULL;
  if (to->target_expr != NULL) {
    SetParent(to->target_expr, &to->base, 0);
  }

  // Need to analyze this again.
  to->label = NULL;
  to->base.flags &= ~kASTAnalyzed;
  to->lca = NULL;

  return func(&to->base, data);
}

static bool GotoStatementASTNodeVisit(ASTNode* node, ASTNodeVisitFunc func,
                                      int child_id, void* data) {
  GotoStatementASTNode* g = (GotoStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (g->target_expr != NULL) {
    if (!ASTNodeVisit(g->target_expr, func, 0, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void GotoStatementASTNodeTransform(ASTNode* node,
                                          ASTNodeTransformer func, void* data) {
  GotoStatementASTNode* g = (GotoStatementASTNode*)node;
  if (g->target_expr != NULL) {
    ASTNodeTransformChild(node, 0, g->target_expr, func, data);
  }
}

static ASTNodeVirtuals goto_vtbl = {GotoStatementASTNodeDelete,
                                    GotoStatementASTNodePrint,
                                    GotoStatementASTNodeReplaceChild,
                                    GotoStatementASTNodeClone,
                                    GotoStatementASTNodeVisit,
                                    NULL,
                                    GotoStatementASTNodeTransform};

ASTNode* NewGotoStatementASTNode(String* label_name, SourceLocation location) {
  GotoStatementASTNode* node = ASTArenaAlloc(sizeof(GotoStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(goto), NULL, location, &goto_vtbl);
  node->label_name = label_name;
  node->label = NULL;
  node->lca = NULL;
  node->target_expr = NULL;
  return (ASTNode*)node;
}

ASTNode* NewComputedGotoStatementASTNode(ASTNode* target_expr,
                                         SourceLocation location) {
  GotoStatementASTNode* node = ASTArenaAlloc(sizeof(GotoStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(goto), NULL, location, &goto_vtbl);
  node->label_name = NULL;
  node->label = NULL;
  node->lca = NULL;
  node->target_expr = target_expr;
  SetParent(target_expr, (ASTNode*)node, 0);
  return (ASTNode*)node;
}

static void LabelAddressASTNodeDelete(ASTNode* node) {
  LabelAddressASTNode* la = (LabelAddressASTNode*)node;
  if (la->label_name != NULL) {
    StringDelete(la->label_name);
  }
  ASTNodeBaseDelete(node);
}

static void LabelAddressASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  LabelAddressASTNode* la = (LabelAddressASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "&&%s\n", la->label_name != NULL ? la->label_name->value : "<null>");
  ASTNodeBasePrint(node, indents + 2, fp);
}

static ASTNode* LabelAddressASTNodeClone(const ASTNode* node,
                                         ASTNode* (*func)(ASTNode* node, void*),
                                         void* data) {
  const LabelAddressASTNode* from = (const LabelAddressASTNode*)node;
  LabelAddressASTNode* to = ASTArenaAlloc(sizeof(LabelAddressASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->label_name =
      from->label_name != NULL ? NewString(from->label_name->value) : NULL;
  to->label = NULL;
  to->base.flags &= ~kASTAnalyzed;
  return func(&to->base, data);
}

static ASTNodeVirtuals label_address_vtbl = {LabelAddressASTNodeDelete,
                                             LabelAddressASTNodePrint,
                                             NULL,
                                             LabelAddressASTNodeClone,
                                             NULL,
                                             ValueAlwaysUsed};

ASTNode* NewLabelAddressASTNode(String* label_name, SourceLocation location) {
  LabelAddressASTNode* node = ASTArenaAlloc(sizeof(LabelAddressASTNode));
  ASTNodeInit(&node->base, AST_OP(label_address), NULL, location,
              &label_address_vtbl);
  node->label_name = label_name;
  node->label = NULL;
  return (ASTNode*)node;
}

//
//  Statement AST
//

static void ExpressionStatementASTNodeDelete(ASTNode* node) {
  ExpressionStatementASTNode* enode = (ExpressionStatementASTNode*)node;
  if (enode->expr != NULL) {
    ASTNodeDelete(enode->expr);
  }
  ASTNodeBaseDelete(node);
}

static void ExpressionStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ExpressionStatementASTNode* enode = (ExpressionStatementASTNode*)node;
  if (enode->expr != NULL) {
    ASTNodePrint(enode->expr, indents + 2, fp);
  }
}

static void ExpressionStatementASTNodeReplaceChild(ASTNode* parent,
                                                   int child_id, ASTNode* child,
                                                   bool delete_old_child) {
  ExpressionStatementASTNode* node = (ExpressionStatementASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, child_id);

  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ExpressionStatementASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  ExpressionStatementASTNode* from = (ExpressionStatementASTNode*)node;
  ExpressionStatementASTNode* to = ASTArenaAlloc(sizeof(ExpressionStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  return func(&to->base, data);
}

static bool ExpressionStatementASTNodeVisit(
    ASTNode* node, ASTNodeVisitFunc func,
                                            int child_id,
                                            void* data) {
  ExpressionStatementASTNode* n = (ExpressionStatementASTNode*)node;
  if (!func(node, data, child_id,  kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ExpressionStatementASTNodeTransform(ASTNode* node,
                                                ASTNodeTransformer func,
                                                void* data) {
  ExpressionStatementASTNode* n = (ExpressionStatementASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
}

static ASTNodeVirtuals expr_stmt_vtbl = {
    ExpressionStatementASTNodeDelete, ExpressionStatementASTNodePrint,
    ExpressionStatementASTNodeReplaceChild, ExpressionStatementASTNodeClone,
    ExpressionStatementASTNodeVisit, ValueNotUsed,
    ExpressionStatementASTNodeTransform};

ASTNode* NewExpressionStatementASTNode(ASTNode* expr, SourceLocation location) {
  ExpressionStatementASTNode* node = ASTArenaAlloc(sizeof(ExpressionStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(expr), NULL, location, &expr_stmt_vtbl);
  node->expr = expr;
  expr->parent = (ASTNode*)node;
  return (ASTNode*)node;
}

static void StaticAssertASTNodeDelete(ASTNode* node) {
  StaticAssertASTNode* assert_node = (StaticAssertASTNode*)node;
  ASTNodeDelete(assert_node->expr);
  ASTNodeDelete(assert_node->message_expr);
  StringDestruct(&assert_node->message);
  ASTNodeBaseDelete(node);
}

static void StaticAssertASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  StaticAssertASTNode* assert_node = (StaticAssertASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "static_assert: %s\n", assert_node->message.value);
  ASTNodePrint(assert_node->expr, indents + 2, fp);
  ASTNodePrint(assert_node->message_expr, indents + 2, fp);
  ASTNodeBasePrint(node, indents + 2, fp);
}

static void StaticAssertASTNodeReplaceChild(ASTNode* parent, int child_id,
                                            ASTNode* child,
                                            bool delete_old_child) {
  StaticAssertASTNode* assert_node = (StaticAssertASTNode*)parent;
  assert(child_id == 0 || child_id == 1);
  ASTNode* old =
      child_id == 0 ? assert_node->expr : assert_node->message_expr;
  if (child_id == 0) {
    assert_node->expr = child;
  } else {
    assert_node->message_expr = child;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* StaticAssertASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  const StaticAssertASTNode* from = (const StaticAssertASTNode*)node;
  StaticAssertASTNode* to = ASTArenaAlloc(sizeof(StaticAssertASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  to->message_expr =
      ASTNodeClone(from->message_expr, func, data, &to->base);
  if (to->message_expr != NULL) {
    to->message_expr->child_id = 1;
  }
  StringInit(&to->message, from->message.value);
  to->base.flags &= ~kASTAnalyzed;
  return func(&to->base, data);
}

static bool StaticAssertASTNodeVisit(
    ASTNode* node, ASTNodeVisitFunc func,
    int child_id, void* data) {
  StaticAssertASTNode* assert_node = (StaticAssertASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(assert_node->expr, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(assert_node->message_expr, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void StaticAssertASTNodeTransform(ASTNode* node,
                                         ASTNodeTransformer func,
                                         void* data) {
  StaticAssertASTNode* assert_node = (StaticAssertASTNode*)node;
  ASTNodeTransformChild(node, 0, assert_node->expr, func, data);
  ASTNodeTransformChild(node, 1, assert_node->message_expr, func, data);
}

static ASTNodeVirtuals static_assert_vtbl = {
    StaticAssertASTNodeDelete, StaticAssertASTNodePrint,
    StaticAssertASTNodeReplaceChild, StaticAssertASTNodeClone,
    StaticAssertASTNodeVisit, ValueNotUsed, StaticAssertASTNodeTransform};

ASTNode* NewStaticAssertASTNode(ASTNode* expr, String* message,
                                ASTNode* message_expr,
                                SourceLocation location) {
  StaticAssertASTNode* node = ASTArenaAlloc(sizeof(StaticAssertASTNode));
  ASTNodeInit(&node->base, AST_OP(static_assert), NULL, location,
              &static_assert_vtbl);
  node->expr = expr;
  SetParent(expr, (ASTNode*)node, 0);
  node->message_expr = message_expr;
  SetParent(message_expr, (ASTNode*)node, 1);
  StringInit(&node->message,
             message != NULL ? message->value : "static assertion failed");
  return (ASTNode*)node;
}

static void ContractAssertASTNodeDelete(ASTNode* node) {
  ContractAssertASTNode* assert_node = (ContractAssertASTNode*)node;
  ASTNodeDelete(assert_node->predicate);
  AttributeListDestruct(&assert_node->attributes);
  ASTNodeBaseDelete(node);
}

static void ContractAssertASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ContractAssertASTNode* assert_node = (ContractAssertASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "contract_assert\n");
  ASTNodePrint(assert_node->predicate, indents + 2, fp);
  ASTNodeBasePrint(node, indents + 2, fp);
}

static void ContractAssertASTNodeReplaceChild(ASTNode* parent, int child_id,
                                              ASTNode* child,
                                              bool delete_old_child) {
  ContractAssertASTNode* assert_node = (ContractAssertASTNode*)parent;
  assert(child_id == 0);
  ASTNode* old = assert_node->predicate;
  assert_node->predicate = child;
  SetParent(child, parent, 0);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ContractAssertASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  const ContractAssertASTNode* from = (const ContractAssertASTNode*)node;
  ContractAssertASTNode* to = ASTArenaAlloc(sizeof(ContractAssertASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->predicate = ASTNodeClone(from->predicate, func, data, &to->base);
  AttributeListClone(&to->attributes, (Vector*)&from->attributes);
  to->kind = from->kind;
  to->base.flags &= ~kASTAnalyzed;
  return func(&to->base, data);
}

static bool ContractAssertASTNodeVisit(
    ASTNode* node, ASTNodeVisitFunc func,
    int child_id, void* data) {
  ContractAssertASTNode* assert_node = (ContractAssertASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(assert_node->predicate, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ContractAssertASTNodeTransform(ASTNode* node,
                                           ASTNodeTransformer func,
                                           void* data) {
  ContractAssertASTNode* assert_node = (ContractAssertASTNode*)node;
  ASTNodeTransformChild(node, 0, assert_node->predicate, func, data);
}

static ASTNodeVirtuals contract_assert_vtbl = {
    ContractAssertASTNodeDelete, ContractAssertASTNodePrint,
    ContractAssertASTNodeReplaceChild, ContractAssertASTNodeClone,
    ContractAssertASTNodeVisit, ValueNotUsed, ContractAssertASTNodeTransform};

ASTNode* NewContractAssertASTNode(ASTNode* predicate, Vector* attributes,
                                  SourceLocation location) {
  ContractAssertASTNode* node = ASTArenaAlloc(sizeof(ContractAssertASTNode));
  ASTNodeInit(&node->base, AST_OP(contract_assert), NULL, location,
              &contract_assert_vtbl);
  node->predicate = predicate;
  node->kind = kContractAssertionStatement;
  SetParent(predicate, (ASTNode*)node, 0);
  if (attributes != NULL) {
    node->attributes = *attributes;
    memset(attributes, 0, sizeof(*attributes));
  } else {
    VectorInit(&node->attributes);
  }
  return (ASTNode*)node;
}

static void IfStatementASTNodeDelete(ASTNode* node) {
  IfStatementASTNode* enode = (IfStatementASTNode*)node;
  if (enode->cond != NULL) {
    ASTNodeDelete(enode->cond);
  }
  if (enode->if_part != NULL) {
    ASTNodeDelete(enode->if_part);
  }
  if (enode->else_part != NULL) {
    ASTNodeDelete(enode->else_part);
  }
  ASTNodeBaseDelete(node);
}

static void IfStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  IfStatementASTNode* enode = (IfStatementASTNode*)node;
  if (enode->cond != NULL) {
    ASTNodePrint(enode->cond, indents + 2, fp);
  }

  ASTNodeBasePrint(&enode->base, indents, fp);

  if (enode->if_part != NULL) {
    ASTNodePrint(enode->if_part, indents + 2, fp);
  }
  Indent(indents, fp);
  fprintf(fp,"else\n");
  if (enode->else_part != NULL) {
    ASTNodePrint(enode->else_part, indents + 2, fp);
  }
}

static void IfStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                           ASTNode* child,
                                           bool delete_old_child) {
  IfStatementASTNode* node = (IfStatementASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:  // Condition.
      old = node->cond;
      node->cond = child;
      break;
    case 1:  // If part.
      old = node->if_part;
      node->if_part = child;
      break;
    case 2:  // Else part.
      old = node->else_part;
      node->else_part = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* IfStatementASTNodeClone(const ASTNode* node,
                                        ASTNode* (*func)(ASTNode* node, void*),
                                        void* data) {
  IfStatementASTNode* from = (IfStatementASTNode*)node;
  IfStatementASTNode* to = ASTArenaAlloc(sizeof(IfStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  // Children are cloned with this node as their parent.  The constexpr flag
  // has to be set first so a discarded branch can be recognized while those
  // children are cloned.
  to->is_constexpr = from->is_constexpr;
  to->is_consteval = from->is_consteval;
  to->consteval_negated = from->consteval_negated;
  to->cond = ASTNodeClone(from->cond, func, data, &to->base);
  to->if_part = ASTNodeClone(from->if_part, func, data, &to->base);
  to->else_part = ASTNodeClone(from->else_part, func, data, &to->base);
  return func(&to->base, data);
}

static bool IfStatementASTNodeVisit(ASTNode* node,
                                    ASTNodeVisitFunc func,
                                    int child_id,
                                    void* data) {
  IfStatementASTNode* n = (IfStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->cond, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->if_part, func, 1, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->else_part, func, 2, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void IfStatementASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                        void* data) {
  IfStatementASTNode* n = (IfStatementASTNode*)node;
  ASTNodeTransformChild(node, 0, n->cond, func, data);
  ASTNodeTransformChild(node, 1, n->if_part, func, data);
  ASTNodeTransformChild(node, 2, n->else_part, func, data);
}

static bool IfStatementUsesValue(ASTNode* node, ASTNode* value) {
  IfStatementASTNode* n = (IfStatementASTNode*)node;
  if (value == n->cond) {
    return true;
  }
  return false;
}

static ASTNodeVirtuals if_stmt_vtbl = {
    IfStatementASTNodeDelete, IfStatementASTNodePrint,
    IfStatementASTNodeReplaceChild, IfStatementASTNodeClone,
    IfStatementASTNodeVisit, IfStatementUsesValue,
    IfStatementASTNodeTransform};

ASTNode* NewIfStatementASTNode(ASTNode* cond, ASTNode* if_part,
                               ASTNode* else_part, bool is_constexpr,
                               SourceLocation location) {
  IfStatementASTNode* node = ASTArenaAlloc(sizeof(IfStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(if), NULL, location, &if_stmt_vtbl);
  node->cond = cond;
  cond->parent = (ASTNode*)node;
  cond->child_id = 0;
  node->if_part = if_part;
  if (if_part != NULL) {
    if_part->parent = (ASTNode*)node;
    if_part->child_id = 1;
  }
  node->else_part = else_part;
  if (else_part != NULL) {
    else_part->parent = (ASTNode*)node;
    else_part->child_id = 2;
  }
  node->is_constexpr = is_constexpr;
  node->is_consteval = false;
  node->consteval_negated = false;
  return (ASTNode*)node;
}

static void CombinedStatementASTNodeDelete(ASTNode* node) {
  CombinedStatementASTNode* enode = (CombinedStatementASTNode*)node;
  if (enode->cond != NULL) {
    ASTNodeDelete(enode->cond);
  }
  if (enode->stmt != NULL) {
    ASTNodeDelete(enode->stmt);
  }
  ASTNodeBaseDelete(node);
}

static void CombinedStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  CombinedStatementASTNode* enode = (CombinedStatementASTNode*)node;
  if (enode->cond != NULL) {
    ASTNodePrint(enode->cond, indents + 2, fp);
  }

  ASTNodeBasePrint(&enode->base, indents, fp);

  if (enode->stmt != NULL) {
    ASTNodePrint(enode->stmt, indents + 2, fp);
  }
}

static void CombinedStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                                 ASTNode* child,
                                                 bool delete_old_child) {
  CombinedStatementASTNode* node = (CombinedStatementASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:  // Condition.
      old = node->cond;
      node->cond = child;
      break;
    case 1:  // Stmt.
      old = node->stmt;
      node->stmt = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* CombinedStatementASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  CombinedStatementASTNode* from = (CombinedStatementASTNode*)node;
  CombinedStatementASTNode* to = ASTArenaAlloc(sizeof(CombinedStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->cond = ASTNodeClone(from->cond, func, data, &to->base);
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);
  return func(&to->base, data);
}

static bool CombinedStatementASTNodeVisit(ASTNode* node,
                                          ASTNodeVisitFunc func,
                                          int child_id,
                                          void* data) {
  CombinedStatementASTNode* n = (CombinedStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->cond, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void CombinedStatementASTNodeTransform(ASTNode* node,
                                              ASTNodeTransformer func,
                                              void* data) {
  CombinedStatementASTNode* n = (CombinedStatementASTNode*)node;
  ASTNodeTransformChild(node, 0, n->cond, func, data);
  ASTNodeTransformChild(node, 1, n->stmt, func, data);
}

static bool CombinedStatementASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  CombinedStatementASTNode* n = (CombinedStatementASTNode*)node;
  return value == n->cond;
}

static ASTNodeVirtuals combined_stmt_vtbl = {
    CombinedStatementASTNodeDelete, CombinedStatementASTNodePrint,
    CombinedStatementASTNodeReplaceChild, CombinedStatementASTNodeClone,
  CombinedStatementASTNodeVisit, CombinedStatementASTNodeUsesValue,
  CombinedStatementASTNodeTransform};

ASTNode* NewCombinedStatementASTNode(ASTOpcode tok, ASTNode* cond,
                                     ASTNode* stmt, SourceLocation location) {
  CombinedStatementASTNode* node = ASTArenaAlloc(sizeof(CombinedStatementASTNode));
  ASTNodeInit(&node->base, tok, NULL, location, &combined_stmt_vtbl);
  node->cond = cond;
  node->stmt = stmt;
  if (cond != NULL) {
    cond->parent = (ASTNode*)node;
    cond->child_id = 0;
  }
  if (stmt != NULL) {
    stmt->parent = (ASTNode*)node;
    stmt->child_id = 1;
  }
  return (ASTNode*)node;
}

static void ThrowASTNodeDelete(ASTNode* node) {
  ThrowASTNode* tnode = (ThrowASTNode*)node;
  if (tnode->expr != NULL) {
    ASTNodeDelete(tnode->expr);
  }
  ASTNodeBaseDelete(node);
}

static void ThrowASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ThrowASTNode* tnode = (ThrowASTNode*)node;
  ASTNodeBasePrint(node, indents, fp);
  if (tnode->expr != NULL) {
    ASTNodePrint(tnode->expr, indents + 2, fp);
  }
}

static void ThrowASTNodeReplaceChild(ASTNode* parent, int child_id,
                                     ASTNode* child, bool delete_old_child) {
  (void)child_id;
  ThrowASTNode* node = (ThrowASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, 0);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ThrowASTNodeClone(const ASTNode* node,
                                  ASTNode* (*func)(ASTNode* node, void*),
                                  void* data) {
  ThrowASTNode* from = (ThrowASTNode*)node;
  ThrowASTNode* to = ASTArenaAlloc(sizeof(ThrowASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  return func(&to->base, data);
}

static bool ThrowASTNodeVisit(ASTNode* node,
                              ASTNodeVisitFunc func,
                              int child_id, void* data) {
  ThrowASTNode* n = (ThrowASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ThrowASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                  void* data) {
  ThrowASTNode* n = (ThrowASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
}

static ASTNodeVirtuals throw_vtbl = {
    ThrowASTNodeDelete, ThrowASTNodePrint, ThrowASTNodeReplaceChild,
    ThrowASTNodeClone, ThrowASTNodeVisit, ValueNotUsed,
    ThrowASTNodeTransform};

ASTNode* NewThrowASTNode(ASTNode* expr, SourceLocation location) {
  ThrowASTNode* node = ASTArenaAlloc(sizeof(ThrowASTNode));
  ASTNodeInit(&node->base, AST_OP(throw), NULL, location, &throw_vtbl);
  node->expr = expr;
  SetParent(expr, (ASTNode*)node, 0);
  return (ASTNode*)node;
}

static void CompoundStatementASTNodeDelete(ASTNode* node) {
  CompoundStatementASTNode* vnode = (CompoundStatementASTNode*)node;
  for (size_t i = 0; i < vnode->statements->length; i++) {
    ASTNode* stmt = (ASTNode*)vnode->statements->value.p[i];
    if (stmt != NULL) {
      ASTNodeDelete(stmt);
    }
  }
  // statements is heap-allocated (NewVector), so free the struct too.
  VectorDelete(vnode->statements);
  if (vnode->low_pc != NULL) {
    ASTNodeDelete(&vnode->low_pc->base);
    ASTNodeDelete(&vnode->high_pc->base);
  }
  ASTNodeBaseDelete(node);
}

static void CompoundStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  CompoundStatementASTNode* vnode = (CompoundStatementASTNode*)node;
  for (size_t i = 0; i < vnode->statements->length; i++) {
    ASTNode* stmt = (ASTNode*)vnode->statements->value.p[i];
    if (stmt != NULL) {
      ASTNodePrint(stmt, indents, fp);
    }
  }
}

static void CompoundStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                                 ASTNode* child,
                                                 bool delete_old_child) {
  CompoundStatementASTNode* node = (CompoundStatementASTNode*)parent;
  ASTNode* old = node->statements->value.p[child_id];
  node->statements->value.p[child_id] = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

void CompoundStatementAddDebugRange(CompoundStatementASTNode* node,
                                    SourceLocation begin, SourceLocation end) {
  node->low_pc = (LabelASTNode*)NewPCLabelASTNode(begin);
  node->high_pc = (LabelASTNode*)NewPCLabelASTNode(end);
  // Not statements of the block, so no child id names them.
  SetParent(&node->low_pc->base, &node->base, -1);
  SetParent(&node->high_pc->base, &node->base, -1);
}

static ASTNode* CompoundStatementASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  CompoundStatementASTNode* from = (CompoundStatementASTNode*)node;
  CompoundStatementASTNode* to = ASTArenaAlloc(sizeof(CompoundStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->statements = NewVector();
  for (size_t i = 0; i < from->statements->length; i++) {
    ASTNode* child =
        ASTNodeClone(from->statements->value.p[i], func, data, &to->base);
    VectorAppend(to->statements, child);
  }
  to->low_pc = NULL;
  to->high_pc = NULL;
  if (from->low_pc != NULL) {
    CompoundStatementAddDebugRange(to, from->low_pc->base.location,
                                   from->high_pc->base.location);
  }
  return func(&to->base, data);
}

static bool CompoundStatementASTNodeVisit(ASTNode* node,
                                          ASTNodeVisitFunc func,
                                          int child_id,
                                          void* data) {
  CompoundStatementASTNode* n = (CompoundStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  for (size_t i = 0; i < n->statements->length; i++) {
    if (!ASTNodeVisit(n->statements->value.p[i], func, (int)i, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void CompoundStatementASTNodeTransform(ASTNode* node,
                                              ASTNodeTransformer func,
                                              void* data) {
  CompoundStatementASTNode* n = (CompoundStatementASTNode*)node;
  for (size_t i = n->statements->length; i > 0; i--) {
    ASTNodeTransformVectorElement(node, n->statements, i - 1, func, data);
  }
}

static ASTNodeVirtuals compound_stmt_vtbl = {
    CompoundStatementASTNodeDelete, CompoundStatementASTNodePrint,
    CompoundStatementASTNodeReplaceChild, CompoundStatementASTNodeClone,
    CompoundStatementASTNodeVisit, ValueNotUsed,
    CompoundStatementASTNodeTransform};

// Compound statement.
ASTNode* NewCompoundStatementASTNode(Vector* statements,
                                     SourceLocation location) {
  CompoundStatementASTNode* node = ASTArenaAlloc(sizeof(CompoundStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(compound), NULL, location,
              &compound_stmt_vtbl);
  node->statements = statements;
  CompoundASTNodeRelinkStatements(node);
  node->low_pc = NULL;
  node->high_pc = NULL;
  return (ASTNode*)node;
}

void CompoundASTNodeRelinkStatements(CompoundStatementASTNode* node) {
  for (size_t i = 0; i < node->statements->length; i++) {
    SetParent(node->statements->value.p[i], &node->base, (int)i);
  }
}

void CompoundASTNodeInsertStatement(CompoundStatementASTNode* node,
                                    ASTNode* stmt, size_t at_index) {
  VectorInsertBefore(node->statements, at_index, stmt);
  stmt->parent = &node->base;
  stmt->child_id = (int)at_index;
  
  // The child ids for all statements have now changed.
  // Fix them.
  for (size_t i = at_index + 1; i < node->statements->length; i++) {
    ASTNode* child = node->statements->value.p[i];
    child->child_id++;
  }
}

static void CatchASTNodeDelete(ASTNode* node) {
  CatchASTNode* cnode = (CatchASTNode*)node;
  if (cnode->stmt != NULL) {
    ASTNodeDelete(cnode->stmt);
  }
  ASTNodeBaseDelete(node);
}

static void CatchASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  CatchASTNode* cnode = (CatchASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "%s\n", cnode->is_catch_all ? "catch (...)" : "catch");
  if (cnode->symbol != NULL) {
    Indent(indents + 2, fp);
    fprintf(fp, "%s\n", cnode->symbol->name.value);
  }
  if (cnode->stmt != NULL) {
    ASTNodePrint(cnode->stmt, indents + 2, fp);
  }
}

static void CatchASTNodeReplaceChild(ASTNode* parent, int child_id,
                                     ASTNode* child, bool delete_old_child) {
  (void)child_id;
  CatchASTNode* node = (CatchASTNode*)parent;
  ASTNode* old = node->stmt;
  node->stmt = child;
  SetParent(child, parent, 0);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* CatchASTNodeClone(const ASTNode* node,
                                  ASTNode* (*func)(ASTNode* node, void*),
                                  void* data) {
  CatchASTNode* from = (CatchASTNode*)node;
  CatchASTNode* to = ASTArenaAlloc(sizeof(CatchASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->symbol = from->symbol;
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);
  to->is_catch_all = from->is_catch_all;
  return func(&to->base, data);
}

static bool CatchASTNodeVisit(ASTNode* node,
                              ASTNodeVisitFunc func,
                              int child_id, void* data) {
  CatchASTNode* n = (CatchASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void CatchASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                  void* data) {
  CatchASTNode* n = (CatchASTNode*)node;
  ASTNodeTransformChild(node, 0, n->stmt, func, data);
}

static ASTNodeVirtuals catch_vtbl = {
    CatchASTNodeDelete, CatchASTNodePrint, CatchASTNodeReplaceChild,
    CatchASTNodeClone, CatchASTNodeVisit, ValueNotUsed,
    CatchASTNodeTransform};

ASTNode* NewCatchASTNode(Symbol* symbol, bool is_catch_all, ASTNode* stmt,
                         SourceLocation location) {
  CatchASTNode* node = ASTArenaAlloc(sizeof(CatchASTNode));
  ASTNodeInit(&node->base, AST_OP(catch), NULL, location, &catch_vtbl);
  node->symbol = symbol;
  node->stmt = stmt;
  node->is_catch_all = is_catch_all;
  SetParent(stmt, (ASTNode*)node, 0);
  return (ASTNode*)node;
}

static void TryASTNodeDelete(ASTNode* node) {
  TryASTNode* tnode = (TryASTNode*)node;
  if (tnode->try_stmt != NULL) {
    ASTNodeDelete(tnode->try_stmt);
  }
  for (size_t i = 0; i < tnode->catches->length; i++) {
    ASTNodeDelete(tnode->catches->value.p[i]);
  }
  VectorDelete(tnode->catches);
  ASTNodeBaseDelete(node);
}

static void TryASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  TryASTNode* tnode = (TryASTNode*)node;
  ASTNodeBasePrint(node, indents, fp);
  if (tnode->try_stmt != NULL) {
    ASTNodePrint(tnode->try_stmt, indents + 2, fp);
  }
  for (size_t i = 0; i < tnode->catches->length; i++) {
    ASTNodePrint(tnode->catches->value.p[i], indents + 2, fp);
  }
}

static void TryASTNodeReplaceChild(ASTNode* parent, int child_id,
                                   ASTNode* child, bool delete_old_child) {
  TryASTNode* node = (TryASTNode*)parent;
  ASTNode* old = NULL;
  if (child_id == 0) {
    old = node->try_stmt;
    node->try_stmt = child;
  } else {
    size_t index = (size_t)(child_id - 1);
    old = node->catches->value.p[index];
    node->catches->value.p[index] = child;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* TryASTNodeClone(const ASTNode* node,
                                ASTNode* (*func)(ASTNode* node, void*),
                                void* data) {
  TryASTNode* from = (TryASTNode*)node;
  TryASTNode* to = ASTArenaAlloc(sizeof(TryASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->try_stmt = ASTNodeClone(from->try_stmt, func, data, &to->base);
  to->catches = NewVector();
  for (size_t i = 0; i < from->catches->length; i++) {
    ASTNode* child =
        ASTNodeClone(from->catches->value.p[i], func, data, &to->base);
    VectorAppend(to->catches, child);
  }
  return func(&to->base, data);
}

static bool TryASTNodeVisit(ASTNode* node,
                            ASTNodeVisitFunc func,
                            int child_id, void* data) {
  TryASTNode* n = (TryASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->try_stmt, func, 0, data)) {
    return false;
  }
  for (size_t i = 0; i < n->catches->length; i++) {
    if (!ASTNodeVisit(n->catches->value.p[i], func, (int)i + 1, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void TryASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                void* data) {
  TryASTNode* n = (TryASTNode*)node;
  ASTNodeTransformChild(node, 0, n->try_stmt, func, data);
  for (size_t i = n->catches->length; i > 0; i--) {
    ASTNodeTransformVectorElement(node, n->catches, i - 1, func, data);
  }
  for (size_t i = 0; i < n->catches->length; i++) {
    SetParent(n->catches->value.p[i], node, (int)i + 1);
  }
}

static ASTNodeVirtuals try_vtbl = {
    TryASTNodeDelete, TryASTNodePrint, TryASTNodeReplaceChild,
    TryASTNodeClone, TryASTNodeVisit, ValueNotUsed, TryASTNodeTransform};

ASTNode* NewTryASTNode(ASTNode* try_stmt, Vector* catches,
                       SourceLocation location) {
  TryASTNode* node = ASTArenaAlloc(sizeof(TryASTNode));
  ASTNodeInit(&node->base, AST_OP(try), NULL, location, &try_vtbl);
  node->try_stmt = try_stmt;
  node->catches = catches;
  SetParent(try_stmt, (ASTNode*)node, 0);
  for (size_t i = 0; i < catches->length; i++) {
    SetParent(catches->value.p[i], (ASTNode*)node, (int)i + 1);
  }
  return (ASTNode*)node;
}

static void ForStatementASTNodeDelete(ASTNode* node) {
  ForStatementASTNode* enode = (ForStatementASTNode*)node;
  if (enode->c1 != NULL) {
    ASTNodeDelete(enode->c1);
  }
  if (enode->c2 != NULL) {
    ASTNodeDelete(enode->c2);
  }
  if (enode->c3 != NULL) {
    ASTNodeDelete(enode->c3);
  }
  if (enode->stmt != NULL) {
    ASTNodeDelete(enode->stmt);
  }
  ASTNodeBaseDelete(node);
}

static void ForStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ForStatementASTNode* enode = (ForStatementASTNode*)node;
  Indent(indents, fp);
  fprintf(fp,"for\n");
  Indent(indents + 2, fp);
  if (enode->c1 != NULL) {
    ASTNodePrint(enode->c1, indents + 2, fp);
  }
  Indent(indents, fp);
  fprintf(fp,";\n");
  if (enode->c2 != NULL) {
    ASTNodePrint(enode->c2, indents + 2, fp);
  }
  Indent(indents, fp);
  fprintf(fp,";\n");
  if (enode->c3 != NULL) {
    ASTNodePrint(enode->c3, indents + 2, fp);
  }
  if (enode->stmt != NULL) {
    ASTNodePrint(enode->stmt, indents + 4, fp);
  }
}

static void ForStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                            ASTNode* child,
                                            bool delete_old_child) {
  ForStatementASTNode* node = (ForStatementASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:  // e1.
      old = node->c1;
      node->c1 = child;
      break;
    case 1:  // e2.
      old = node->c2;
      node->c2 = child;
      break;
    case 2:  // e3.
      old = node->c3;
      node->c3 = child;
      break;
    case 3:  // stmt.
      old = node->stmt;
      node->stmt = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ForStatementASTNodeClone(const ASTNode* node,
                                         ASTNode* (*func)(ASTNode* node, void*),
                                         void* data) {
  ForStatementASTNode* from = (ForStatementASTNode*)node;
  ForStatementASTNode* to = ASTArenaAlloc(sizeof(ForStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->c1 = ASTNodeClone(from->c1, func, data, &to->base);
  to->c2 = ASTNodeClone(from->c2, func, data, &to->base);
  to->c3 = ASTNodeClone(from->c3, func, data, &to->base);
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);
  return func(&to->base, data);
}

static bool ForStatementASTNodeVisit(ASTNode* node,
                                     ASTNodeVisitFunc func,
                                     int child_id,
                                     void* data) {
  ForStatementASTNode* n = (ForStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->c1, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->c2, func, 1, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->c3, func, 2, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 3, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ForStatementASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                         void* data) {
  ForStatementASTNode* n = (ForStatementASTNode*)node;
  ASTNodeTransformChild(node, 0, n->c1, func, data);
  ASTNodeTransformChild(node, 1, n->c2, func, data);
  ASTNodeTransformChild(node, 2, n->c3, func, data);
  ASTNodeTransformChild(node, 3, n->stmt, func, data);
}

static bool ForStatementASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  ForStatementASTNode* n = (ForStatementASTNode*)node;
  return n->c2 == value;
}

static ASTNodeVirtuals for_stmt_vtbl = {
    ForStatementASTNodeDelete, ForStatementASTNodePrint,
    ForStatementASTNodeReplaceChild, ForStatementASTNodeClone,
    ForStatementASTNodeVisit, ForStatementASTNodeUsesValue,
    ForStatementASTNodeTransform};

ASTNode* NewForStatementASTNode(ASTNode* e1, ASTNode* e2, ASTNode* e3,
                                ASTNode* stmt, SourceLocation location) {
  ForStatementASTNode* node = ASTArenaAlloc(sizeof(ForStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(for), NULL, location, &for_stmt_vtbl);
  node->c1 = e1;
  if (e1 != NULL) {
    e1->parent = (ASTNode*)node;
    e1->child_id = 0;
  }
  node->c2 = e2;
  if (e2 != NULL) {
    e2->parent = (ASTNode*)node;
    e2->child_id = 1;
  }
  node->c3 = e3;
  if (e3 != NULL) {
    e3->parent = (ASTNode*)node;
    e3->child_id = 2;
  }
  node->stmt = stmt;
  if (stmt != NULL) {
    stmt->parent = (ASTNode*)node;
    stmt->child_id = 3;
  }
  return (ASTNode*)node;
}

static void ExpansionStatementASTNodeDelete(ASTNode* node) {
  ExpansionStatementASTNode* enode = (ExpansionStatementASTNode*)node;
  if (enode->init_stmt != NULL) {
    ASTNodeDelete(enode->init_stmt);
  }
  TypeRecordDelete(enode->binding_type);
  if (enode->binding_names != NULL) {
    VectorDestructWithContents(enode->binding_names,
                               (VectorElementDestructor)StringDelete,
                               /*free_element=*/false);
    VectorDelete(enode->binding_names);
  }
  if (enode->binding_symbols != NULL) {
    VectorDelete(enode->binding_symbols);
  }
  if (enode->initializer != NULL) {
    ASTNodeDelete(enode->initializer);
  }
  if (enode->stmt != NULL) {
    ASTNodeDelete(enode->stmt);
  }
  ASTNodeBaseDelete(node);
}

static void ExpansionStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ExpansionStatementASTNode* enode = (ExpansionStatementASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "template for\n");
  if (enode->init_stmt != NULL) {
    ASTNodePrint(enode->init_stmt, indents + 2, fp);
  }
  Indent(indents + 2, fp);
  if (enode->item_kind == kExpansionItemSimple) {
    SymbolPrint(enode->item_symbol, fp);
  } else {
    fprintf(fp, "structured_binding [");
    for (size_t i = 0; i < enode->binding_names->length; i++) {
      String* name = enode->binding_names->value.p[i];
      if (i > 0) {
        fprintf(fp, ", ");
      }
      if (enode->binding_pack_index == (int)i) {
        fprintf(fp, "...");
      }
      fprintf(fp, "%s", name != NULL ? name->value : "<null>");
    }
    fprintf(fp, "]\n");
  }
  Indent(indents + 2, fp);
  fprintf(fp, ":\n");
  if (enode->initializer != NULL) {
    ASTNodePrint(enode->initializer, indents + 2, fp);
  }
  if (enode->stmt != NULL) {
    ASTNodePrint(enode->stmt, indents + 4, fp);
  }
}

static void ExpansionStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                                  ASTNode* child,
                                                  bool delete_old_child) {
  ExpansionStatementASTNode* node = (ExpansionStatementASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:
      old = node->init_stmt;
      node->init_stmt = child;
      break;
    case 1:
      old = node->initializer;
      node->initializer = child;
      break;
    case 2:
      old = node->stmt;
      node->stmt = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ExpansionStatementASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  ExpansionStatementASTNode* from = (ExpansionStatementASTNode*)node;
  ExpansionStatementASTNode* to =
      ASTArenaAlloc(sizeof(ExpansionStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->init_stmt = ASTNodeClone(from->init_stmt, func, data, &to->base);
  to->item_kind = from->item_kind;
  to->item_symbol = from->item_symbol;
  to->binding_type =
      from->binding_type != NULL ? TypeRecordCopy(from->binding_type) : NULL;
  to->binding_names = NULL;
  if (from->binding_names != NULL) {
    to->binding_names = NewVector();
    for (size_t i = 0; i < from->binding_names->length; i++) {
      String* name = from->binding_names->value.p[i];
      VectorAppend(to->binding_names,
                   name != NULL ? NewString(name->value) : NULL);
    }
  }
  to->binding_symbols = NULL;
  if (from->binding_symbols != NULL) {
    to->binding_symbols = NewVector();
    for (size_t i = 0; i < from->binding_symbols->length; i++) {
      VectorAppend(to->binding_symbols, from->binding_symbols->value.p[i]);
    }
  }
  to->binding_pack_index = from->binding_pack_index;
  to->init_kind = from->init_kind;
  to->initializer = ASTNodeClone(from->initializer, func, data, &to->base);
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);
  return func(&to->base, data);
}

static bool ExpansionStatementASTNodeVisit(
    ASTNode* node, ASTNodeVisitFunc func,
    int child_id, void* data) {
  ExpansionStatementASTNode* n = (ExpansionStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->init_stmt, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->initializer, func, 1, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 2, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ExpansionStatementASTNodeTransform(ASTNode* node,
                                               ASTNodeTransformer func,
                                               void* data) {
  ExpansionStatementASTNode* n = (ExpansionStatementASTNode*)node;
  ASTNodeTransformChild(node, 0, n->init_stmt, func, data);
  ASTNodeTransformChild(node, 1, n->initializer, func, data);
  ASTNodeTransformChild(node, 2, n->stmt, func, data);
}

static bool ExpansionStatementASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  (void)node;
  (void)value;
  return false;
}

static ASTNodeVirtuals expansion_for_stmt_vtbl = {
    ExpansionStatementASTNodeDelete, ExpansionStatementASTNodePrint,
    ExpansionStatementASTNodeReplaceChild, ExpansionStatementASTNodeClone,
    ExpansionStatementASTNodeVisit, ExpansionStatementASTNodeUsesValue,
    ExpansionStatementASTNodeTransform};

ASTNode* NewExpansionStatementASTNode(
    ASTNode* init_stmt, ExpansionItemKind item_kind, Symbol* item_symbol,
    TypeRecord* binding_type, Vector* binding_names, Vector* binding_symbols,
    int binding_pack_index, ExpansionInitializerKind init_kind,
    ASTNode* initializer, ASTNode* stmt, SourceLocation location) {
  ExpansionStatementASTNode* node =
      ASTArenaAlloc(sizeof(ExpansionStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(expansion_for), NULL, location,
              &expansion_for_stmt_vtbl);
  node->init_stmt = init_stmt;
  if (init_stmt != NULL) {
    init_stmt->parent = (ASTNode*)node;
    init_stmt->child_id = 0;
  }
  node->item_kind = item_kind;
  node->item_symbol = item_symbol;
  node->binding_type = binding_type;
  node->binding_names = binding_names;
  node->binding_symbols = binding_symbols;
  node->binding_pack_index = binding_pack_index;
  node->init_kind = init_kind;
  node->initializer = initializer;
  if (initializer != NULL) {
    initializer->parent = (ASTNode*)node;
    initializer->child_id = 1;
  }
  node->stmt = stmt;
  if (stmt != NULL) {
    stmt->parent = (ASTNode*)node;
    stmt->child_id = 2;
  }
  return (ASTNode*)node;
}

static void VariableDeclarationASTNodeDelete(ASTNode* node) {
  VariableDeclarationASTNode* vnode = (VariableDeclarationASTNode*)node;
  if (vnode->initializer != NULL) {
    ASTNodeDelete(vnode->initializer);
  }
  ASTNodeBaseDelete(node);
}

static void VariableDeclarationASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  VariableDeclarationASTNode* vnode = (VariableDeclarationASTNode*)node;
  Indent(indents, fp);
  SymbolPrint(vnode->symbol, fp);
  if (vnode->initializer != NULL) {
    fprintf(fp,"\n");
    ASTNodePrint(vnode->initializer, indents + 2, fp);
  }
}

static void VariableDeclarationASTNodeReplaceChild(ASTNode* parent,
                                                   int child_id, ASTNode* child,
                                                   bool delete_old_child) {
  VariableDeclarationASTNode* node = (VariableDeclarationASTNode*)parent;
  ASTNode* old = node->initializer;
  node->initializer = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* VariableDeclarationASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  VariableDeclarationASTNode* from = (VariableDeclarationASTNode*)node;
  VariableDeclarationASTNode* to = ASTArenaAlloc(sizeof(VariableDeclarationASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->symbol = from->symbol;
  to->initializer = ASTNodeClone(from->initializer, func, data, &to->base);
  to->local_static_guard = from->local_static_guard;
  to->local_static_init_kind = from->local_static_init_kind;
  to->saved_sp = NULL;
  return func(&to->base, data);
}

static bool VariableDeclarationASTNodeVisit(ASTNode* node,
                                            ASTNodeVisitFunc func,
                                            int child_id,
                                            void* data) {
  VariableDeclarationASTNode* n = (VariableDeclarationASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->initializer, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void VariableDeclarationASTNodeTransform(ASTNode* node,
                                                ASTNodeTransformer func,
                                                void* data) {
  VariableDeclarationASTNode* n = (VariableDeclarationASTNode*)node;
  ASTNodeTransformChild(node, 0, n->initializer, func, data);
}

static ASTNodeVirtuals var_decl_vtbl = {
    VariableDeclarationASTNodeDelete, VariableDeclarationASTNodePrint,
    VariableDeclarationASTNodeReplaceChild, VariableDeclarationASTNodeClone,
    VariableDeclarationASTNodeVisit, ValueAlwaysUsed,
    VariableDeclarationASTNodeTransform};

ASTNode* NewVariableDeclarationASTNode(Symbol* symbol, ASTNode* initializer,
                                       SourceLocation location) {
  VariableDeclarationASTNode* node = ASTArenaAlloc(sizeof(VariableDeclarationASTNode));
  ASTNodeInit(&node->base, AST_OP(vardecl), symbol->type, location,
              &var_decl_vtbl);
  node->symbol = symbol;
  node->initializer = initializer;
  node->local_static_guard = NULL;
  node->local_static_init_kind = kLocalStaticInitNone;
  if (initializer != NULL) {
    initializer->parent = (ASTNode*)node;
  }
  node->saved_sp = NULL;
  return (ASTNode*)node;
}

static void StructuredBindingASTNodeDelete(ASTNode* node) {
  StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
  TypeRecordDelete(binding->declared_type);
  VectorDestructWithContents(binding->names,
                             (VectorElementDestructor)StringDelete,
                             /*free_element=*/false);
  VectorDelete(binding->names);
  VectorDelete(binding->symbols);
  if (binding->initializer != NULL) {
    ASTNodeDelete(binding->initializer);
  }
  ASTNodeBaseDelete(node);
}

static void StructuredBindingASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
  Indent(indents, fp);
  fprintf(fp, "structured_binding");
  for (size_t i = 0; i < binding->names->length; i++) {
    String* name = binding->names->value.p[i];
    fprintf(fp, "%s%s%s", i == 0 ? " [" : ", ",
            binding->pack_index == (int)i ? "..." : "",
            name != NULL ? name->value : "<null>");
  }
  fprintf(fp, "]\n");
  if (binding->initializer != NULL) {
    ASTNodePrint(binding->initializer, indents + 2, fp);
  }
}

static void StructuredBindingASTNodeReplaceChild(ASTNode* parent, int child_id,
                                                 ASTNode* child,
                                                 bool delete_old_child) {
  StructuredBindingASTNode* node = (StructuredBindingASTNode*)parent;
  ASTNode* old = node->initializer;
  assert(child_id == 0);
  node->initializer = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* StructuredBindingASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  StructuredBindingASTNode* from = (StructuredBindingASTNode*)node;
  StructuredBindingASTNode* to =
      ASTArenaAlloc(sizeof(StructuredBindingASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->declared_type = TypeRecordCopy(from->declared_type);
  to->storage = from->storage;
  to->names = NewVector();
  to->symbols = NewVector();
  for (size_t i = 0; i < from->names->length; i++) {
    String* name = from->names->value.p[i];
    VectorAppend(to->names, NewString(name != NULL ? name->value : ""));
  }
  for (size_t i = 0; i < from->symbols->length; i++) {
    VectorAppend(to->symbols, from->symbols->value.p[i]);
  }
  to->pack_index = from->pack_index;
  to->condition_symbol = from->condition_symbol;
  to->initializer = ASTNodeClone(from->initializer, func, data, &to->base);
  return func(&to->base, data);
}

static bool StructuredBindingASTNodeVisit(ASTNode* node,
                                          ASTNodeVisitFunc func,
                                          int child_id,
                                          void* data) {
  StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(binding->initializer, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void StructuredBindingASTNodeTransform(ASTNode* node,
                                              ASTNodeTransformer func,
                                              void* data) {
  StructuredBindingASTNode* binding = (StructuredBindingASTNode*)node;
  ASTNodeTransformChild(node, 0, binding->initializer, func, data);
}

static ASTNodeVirtuals structured_binding_vtbl = {
    StructuredBindingASTNodeDelete, StructuredBindingASTNodePrint,
    StructuredBindingASTNodeReplaceChild, StructuredBindingASTNodeClone,
    StructuredBindingASTNodeVisit, ValueAlwaysUsed,
    StructuredBindingASTNodeTransform};

ASTNode* NewStructuredBindingASTNode(TypeRecord* declared_type, Storage storage,
                                     Vector* names, Vector* symbols, int pack_index,
                                     ASTNode* initializer,
                                     SourceLocation location) {
  StructuredBindingASTNode* node =
      ASTArenaAlloc(sizeof(StructuredBindingASTNode));
  ASTNodeInit(&node->base, AST_OP(structured_binding), declared_type, location,
              &structured_binding_vtbl);
  node->declared_type = declared_type;
  TypeRecordIncRef(declared_type);
  node->storage = storage;
  node->names = names;
  node->symbols = symbols;
  node->pack_index = pack_index;
  node->condition_symbol = NULL;
  node->initializer = initializer;
  if (initializer != NULL) {
    initializer->parent = (ASTNode*)node;
    initializer->child_id = 0;
  }
  return (ASTNode*)node;
}

static void DeclarationListASTNodeDelete(ASTNode* node) {
  DeclarationListASTNode* vnode = (DeclarationListASTNode*)node;
  for (size_t i = 0; i < vnode->declarations->length; i++) {
    ASTNode* stmt = (ASTNode*)vnode->declarations->value.p[i];
    if (stmt != NULL) {
      ASTNodeDelete(stmt);
    }
  }
  // declarations is heap-allocated (NewVector), so free the struct too.
  VectorDelete(vnode->declarations);
  ASTNodeBaseDelete(node);
}

static void DeclarationListASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  DeclarationListASTNode* vnode = (DeclarationListASTNode*)node;
  for (size_t i = 0; i < vnode->declarations->length; i++) {
    ASTNode* stmt = (ASTNode*)vnode->declarations->value.p[i];
    if (stmt != NULL) {
      ASTNodePrint(stmt, indents, fp);
    }
  }
}

static ASTNode* DeclarationListASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  DeclarationListASTNode* from = (DeclarationListASTNode*)node;
  DeclarationListASTNode* to = ASTArenaAlloc(sizeof(DeclarationListASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->declarations = NewVector();
  for (size_t i = 0; i < from->declarations->length; i++) {
    ASTNode* child =
        ASTNodeClone(from->declarations->value.p[i], func, data, &to->base);
    VectorAppend(to->declarations, child);
  }
  return func(&to->base, data);
}

static bool DeclarationListASTNodeVisit(ASTNode* node,
                                        ASTNodeVisitFunc func,
                                        int child_id,
                                        void* data) {
  DeclarationListASTNode* n = (DeclarationListASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  for (size_t i = 0; i < n->declarations->length; i++) {
    if (!ASTNodeVisit(n->declarations->value.p[i], func, (int)i, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void DeclarationListASTNodeTransform(ASTNode* node,
                                            ASTNodeTransformer func,
                                            void* data) {
  DeclarationListASTNode* n = (DeclarationListASTNode*)node;
  for (size_t i = n->declarations->length; i > 0; i--) {
    ASTNodeTransformVectorElement(node, n->declarations, i - 1, func, data);
  }
}

static ASTNodeVirtuals decl_list_vtbl = {
    DeclarationListASTNodeDelete, DeclarationListASTNodePrint, NULL,
    DeclarationListASTNodeClone, DeclarationListASTNodeVisit, ValueNotUsed,
    DeclarationListASTNodeTransform};

// Declaration list.
ASTNode* NewDeclarationListASTNode(Vector* declarations,
                                   SourceLocation location) {
  DeclarationListASTNode* node = ASTArenaAlloc(sizeof(DeclarationListASTNode));
  ASTNodeInit(&node->base, AST_OP(decl_list), NULL, location, &decl_list_vtbl);
  node->declarations = declarations;
  for (size_t i = 0; i < declarations->length; i++) {
    ASTNode* decl = (ASTNode*)declarations->value.p[i];
    if (decl == NULL) {
      continue;
    }
    decl->parent = (ASTNode*)node;
    decl->child_id = (int)i;
  }
  return (ASTNode*)node;
}

static void CaseLabelASTNodeDelete(ASTNode* node) {
  CaseLabelASTNode* cnode = (CaseLabelASTNode*)node;
  if (cnode->expr != NULL) {
    ASTNodeDelete(cnode->expr);
  }
  if (cnode->stmt != NULL) {
    ASTNodeDelete(cnode->stmt);
  }
  ASTNodeBaseDelete(node);
}

static void CaseLabelASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  CaseLabelASTNode* cnode = (CaseLabelASTNode*)node;
  if (cnode->expr != NULL) {
    ASTNodePrint(cnode->expr, indents + 2, fp);
    ASTNodeBasePrint(&cnode->base, indents + 2, fp);
  } else {
    Indent(indents, fp);
    fprintf(fp,"default\n");
  }
  ASTNodePrint(cnode->stmt, indents + 2, fp);
}

static ASTNode* CaseLabelASTNodeClone(const ASTNode* node,
                                      ASTNode* (*func)(ASTNode* node, void*),
                                      void* data) {
  CaseLabelASTNode* from = (CaseLabelASTNode*)node;
  CaseLabelASTNode* to = ASTArenaAlloc(sizeof(CaseLabelASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->value = from->value;
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);
  to->label = from->label;
  return func(&to->base, data);
}

static bool CaseLabelASTNodeVisit(ASTNode* node,
                                  ASTNodeVisitFunc func,
                                  int child_id,
                                  void* data) {
  CaseLabelASTNode* n = (CaseLabelASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void CaseLabelASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                      void* data) {
  CaseLabelASTNode* n = (CaseLabelASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
  ASTNodeTransformChild(node, 1, n->stmt, func, data);
}

static void CaseLabelASTNodeReplaceChild(ASTNode* parent, int child_id,
                                             ASTNode* child,
                                             bool delete_old_child) {
  CaseLabelASTNode* node = (CaseLabelASTNode*)parent;
  ASTNode* old;
  switch (child_id) {
    case 0:
      old = node->expr;
      node->expr = child;
      break;
    case 1:
      old = node->stmt;
      node->stmt = child;
      break;
    default:
      assert(false);
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNodeVirtuals case_label_vtbl = {
    CaseLabelASTNodeDelete, CaseLabelASTNodePrint, CaseLabelASTNodeReplaceChild, CaseLabelASTNodeClone,
    CaseLabelASTNodeVisit, ValueAlwaysUsed, CaseLabelASTNodeTransform};

ASTNode* NewCaseLabelASTNode(ASTNode* expr, ASTNode* stmt, SourceLocation location) {
  CaseLabelASTNode* node = ASTArenaAlloc(sizeof(CaseLabelASTNode));
  ASTNodeInit(&node->base, AST_OP(case), NULL, location, &case_label_vtbl);
  node->expr = expr;
  if (expr != NULL) {
    expr->parent = &node->base;
    expr->child_id = 0;
  }
  node->stmt = stmt;
  if (node->stmt != NULL) {
    stmt->parent = &node->base;
    stmt->child_id = 1;
  }
  node->value = 0;
  node->label = NULL;
  return (ASTNode*)node;
}

static void SwitchStatementASTNodeDelete(ASTNode* node) {
  SwitchStatementASTNode* snode = (SwitchStatementASTNode*)node;
  if (snode->expr != NULL) {
    ASTNodeDelete(snode->expr);
  }
  if (snode->stmt != NULL) {
    ASTNodeDelete(snode->stmt);
  }
  // The cases vector holds non-owning pointers to case nodes (owned by the
  // statement subtree); free only the vector's backing array.
  VectorDestruct(&snode->cases);
  ASTNodeBaseDelete(node);
}

static void SwitchStatementASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  SwitchStatementASTNode* snode = (SwitchStatementASTNode*)node;
  if (snode->expr != NULL) {
    ASTNodePrint(snode->expr, indents + 2, fp);
  }
  ASTNodeBasePrint(&snode->base, indents, fp);
  if (snode->stmt != NULL) {
    ASTNodePrint(snode->stmt, indents + 2, fp);
  }
}

static void SwitchStatementASTNodeReplaceChild(ASTNode* parent, int child_id,
                                               ASTNode* child,
                                               bool delete_old_child) {
  SwitchStatementASTNode* node = (SwitchStatementASTNode*)parent;
  ASTNode* old = NULL;
  switch (child_id) {
    case 0:  // expr.
      old = node->expr;
      node->expr = child;
      break;
    case 1:  // stmt.
      old = node->stmt;
      node->stmt = child;
      break;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* SwitchStatementASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  SwitchStatementASTNode* from = (SwitchStatementASTNode*)node;
  SwitchStatementASTNode* to = ASTArenaAlloc(sizeof(SwitchStatementASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);

  VectorInit(&to->cases);
  to->default_node = NULL;
  to->density = 0;
  to->min_case_value = LLONG_MAX;
  to->max_case_value = LLONG_MIN;
  to->all_cases_covered = false;
  to->max_case_width = from->max_case_width;
  to->all_cases_positive = from->all_cases_positive;
  
  // We need to perform semantic analysis again
  to->base.flags &= ~kASTAnalyzed;
  return func(&to->base, data);
}

static bool SwitchStatementASTNodeVisit(ASTNode* node,
                                        ASTNodeVisitFunc func,
                                        int child_id,
                                        void* data) {
  SwitchStatementASTNode* n = (SwitchStatementASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void SwitchStatementASTNodeTransform(ASTNode* node,
                                            ASTNodeTransformer func,
                                            void* data) {
  SwitchStatementASTNode* n = (SwitchStatementASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
  ASTNodeTransformChild(node, 1, n->stmt, func, data);
}

static bool SwitchStatementASTNodeUsesValue(ASTNode* node, ASTNode* value) {
  SwitchStatementASTNode* n = (SwitchStatementASTNode*)node;
  return n->expr == value;
}

static ASTNodeVirtuals switch_stmt_vtbl = {
    SwitchStatementASTNodeDelete, SwitchStatementASTNodePrint,
    SwitchStatementASTNodeReplaceChild, SwitchStatementASTNodeClone,
    SwitchStatementASTNodeVisit, SwitchStatementASTNodeUsesValue,
    SwitchStatementASTNodeTransform};

ASTNode* NewSwitchStatementASTNode(ASTNode* expr, ASTNode* stmt,
                                   SourceLocation location) {
  SwitchStatementASTNode* node = ASTArenaAlloc(sizeof(SwitchStatementASTNode));
  ASTNodeInit(&node->base, AST_OP(switch), NULL, location, &switch_stmt_vtbl);
  node->expr = expr;
  expr->parent = (ASTNode*)node;
  expr->child_id = 0;

  node->stmt = stmt;
  if (stmt != NULL) {
    stmt->parent = (ASTNode*)node;
    stmt->child_id = 1;
  }

  VectorInit(&node->cases);
  node->default_node = NULL;
  node->density = 0;
  node->min_case_value = LLONG_MAX;
  node->max_case_value = LLONG_MIN;
  node->all_cases_covered = false;
  node->max_case_width = 0;
  node->all_cases_positive = false;
  return (ASTNode*)node;
}

static void LabelASTNodeDelete(ASTNode* node) {
  LabelASTNode* lnode = (LabelASTNode*)node;
  if (lnode->stmt != NULL) {
    ASTNodeDelete(lnode->stmt);
  }
  StringDestruct(&lnode->name);
  ASTNodeBaseDelete(node);
}

static void LabelASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  LabelASTNode* lnode = (LabelASTNode*)node;
  ASTNodeBasePrint(&lnode->base, indents + 2, fp);
  fprintf(fp," %s\n", lnode->name.value);
  ASTNodePrint(lnode->stmt, indents + 2, fp);
}

static ASTNode* LabelASTNodeClone(const ASTNode* node,
                                  ASTNode* (*func)(ASTNode* node, void*),
                                  void* data) {
  LabelASTNode* from = (LabelASTNode*)node;
  LabelASTNode* to = ASTArenaAlloc(sizeof(LabelASTNode));
  ASTNodeBaseCopy(&to->base, node);
  StringInit(&to->name, from->name.value);
  to->named = from->named;
  to->stmt = ASTNodeClone(from->stmt, func, data, &to->base);
  // IR labels belong to one generated function instance. A cloned AST must
  // allocate a fresh IR label when it is emitted; retaining the source label
  // leaves jumps pointing at freed IR after an already-generated inline body
  // is cloned again.
  to->label = NULL;
  return func(&to->base, data);
}

static void LabelASTNodeReplaceChild(ASTNode* parent, int child_id,
                                               ASTNode* child,
                                               bool delete_old_child) {
  LabelASTNode* node = (LabelASTNode*)parent;
  ASTNode* old = node->stmt;
  assert(child_id == 0);
  node->stmt = child;
  SetParent(child, parent, child_id);

  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static bool LabelASTNodeVisit(ASTNode* node,
                                  ASTNodeVisitFunc func,
                                  int child_id,
                                  void* data) {
  LabelASTNode* n = (LabelASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->stmt, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void LabelASTNodeTransform(ASTNode* node, ASTNodeTransformer func,
                                  void* data) {
  LabelASTNode* n = (LabelASTNode*)node;
  ASTNodeTransformChild(node, 0, n->stmt, func, data);
}

static ASTNodeVirtuals label_vtbl = {LabelASTNodeDelete, LabelASTNodePrint,
                                     LabelASTNodeReplaceChild,
                                     LabelASTNodeClone, LabelASTNodeVisit,
                                     NULL, LabelASTNodeTransform};

ASTNode* NewLabelASTNode(const char* name, ASTNode* stmt, bool named, SourceLocation location) {
  LabelASTNode* node = ASTArenaAlloc(sizeof(LabelASTNode));
  ASTNodeInit(&node->base, AST_OP(label), NULL, location, &label_vtbl);
  StringInit(&node->name, name);
  node->stmt = stmt;
  if (stmt != NULL) {
    stmt->parent = &node->base;
  }
  node->label = NULL;
  node->named = named;
  node->address_taken = false;
  node->address_symbol = NULL;
  return (ASTNode*)node;
}

// Debug info refers to these labels by name, so every label node needs a name
// of its own within the translation unit.
static int next_pc_label_id = 0;

void AssignFreshPCLabelName(LabelASTNode* label) {
  StringDestruct(&label->name);
  StringPrintf(&label->name, ".PC.%d", next_pc_label_id++);
}

ASTNode* NewPCLabelASTNode(SourceLocation location) {
  LabelASTNode* label =
      (LabelASTNode*)NewLabelASTNode(NULL, NULL, true, location);
  AssignFreshPCLabelName(label);
  return &label->base;
}

LabelASTNode* ASTNodeAsPCLabel(ASTNode* node) {
  if (node == NULL || node->op != AST_OP(label)) {
    return NULL;
  }
  // An `asm goto` target is named too, but by a user identifier.
  LabelASTNode* label = (LabelASTNode*)node;
  return label->named && label->name.value != NULL &&
                 strncmp(label->name.value, ".PC.", 4) == 0
             ? label
             : NULL;
}

static void AsmASTNodeDelete(ASTNode* node) {
  AsmASTNode* anode = (AsmASTNode*)node;
  StringDelete(anode->text);
  VectorDestructWithContents(&anode->outputs, (VectorElementDestructor)AsmOperandDelete,
                             false);
  VectorDestructWithContents(&anode->inputs, (VectorElementDestructor)AsmOperandDelete,
                             false);
  VectorDestructWithContents(&anode->clobbers, (VectorElementDestructor)StringDelete,
                             false);
  VectorDestructWithContents(&anode->labels, (VectorElementDestructor)StringDelete,
                             false);
  VectorDestruct(&anode->label_nodes);
  ASTNodeBaseDelete(node);
}

static void AsmASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  AsmASTNode* lnode = (AsmASTNode*)node;
  ASTNodeBasePrint(&lnode->base, indents + 2, fp);
  fprintf(fp," %s\n", lnode->text->value);
}

static ASTNode* AsmASTNodeClone(const ASTNode* node,
                                ASTNode* (*func)(ASTNode* node, void*),
                                void* data) {
  AsmASTNode* from = (AsmASTNode*)node;
  AsmASTNode* to = ASTArenaAlloc(sizeof(AsmASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->text = NewString(from->text->value);
  to->is_volatile = from->is_volatile;
  to->is_goto = from->is_goto;
  VectorInit(&to->outputs);
  VectorInit(&to->inputs);
  VectorInit(&to->clobbers);
  VectorInit(&to->labels);
  VectorInit(&to->label_nodes);
  for (size_t i = 0; i < from->outputs.length; i++) {
    VectorAppend(&to->outputs,
                 AsmOperandClone(from->outputs.value.p[i], func, data, &to->base));
  }
  for (size_t i = 0; i < from->inputs.length; i++) {
    VectorAppend(&to->inputs,
                 AsmOperandClone(from->inputs.value.p[i], func, data, &to->base));
  }
  for (size_t i = 0; i < from->clobbers.length; i++) {
    String* from_clobber = from->clobbers.value.p[i];
    VectorAppend(&to->clobbers, NewString(from_clobber->value));
  }
  for (size_t i = 0; i < from->labels.length; i++) {
    String* from_label = from->labels.value.p[i];
    VectorAppend(&to->labels, NewString(from_label->value));
    VectorAppend(&to->label_nodes,
                 i < from->label_nodes.length ? from->label_nodes.value.p[i] : NULL);
  }
  return func(&to->base, data);
}

static ASTNodeVirtuals asm_vtbl = {AsmASTNodeDelete, AsmASTNodePrint, NULL,
                                   AsmASTNodeClone, NULL, NULL};

ASTNode* NewAsmASTNode(String* text, bool is_volatile,
                       SourceLocation location) {
  AsmASTNode* node = ASTArenaAlloc(sizeof(AsmASTNode));
  TypeRecord* type = NewTypeRecordWithSize(kTypeVoid, kQualPlain);
  ASTNodeInit(&node->base, AST_OP(asm), type, location, &asm_vtbl);
  node->text = text;
  node->is_volatile = is_volatile;
  node->is_goto = false;
  VectorInit(&node->outputs);
  VectorInit(&node->inputs);
  VectorInit(&node->clobbers);
  VectorInit(&node->labels);
  VectorInit(&node->label_nodes);
  return (ASTNode*)node;
}

bool AsmOperandUsesMemory(const AsmOperand* operand) {
  if (operand == NULL || operand->constraint.value == NULL) {
    return false;
  }
  bool saw_memory = false;
  bool saw_register = false;
  for (const char* p = operand->constraint.value; *p != '\0'; p++) {
    switch (*p) {
      case 'm':
        saw_memory = true;
        break;
      case 'r':
      case 'g':
      case 'w':
      case 'a':
      case 'b':
      case 'c':
      case 'd':
        saw_register = true;
        break;
      default:
        break;
    }
  }
  return saw_memory && !saw_register;
}

bool AsmASTNodeClobbersMemory(const AsmASTNode* node) {
  if (node == NULL) {
    return false;
  }
  for (size_t i = 0; i < node->clobbers.length; i++) {
    String* clobber = node->clobbers.value.p[i];
    if (clobber != NULL && StringEqual(clobber, "memory")) {
      return true;
    }
  }
  return false;
}

AsmOperand* NewAsmOperand(const char* constraint, const char* name,
                          ASTNode* expr, bool is_output) {
  AsmOperand* operand = malloc(sizeof(AsmOperand));
  StringInit(&operand->constraint, constraint);
  StringInit(&operand->name, name == NULL ? "" : name);
  operand->expr = expr;
  operand->is_output = is_output;
  operand->is_readwrite = constraint != NULL && constraint[0] == '+';
  operand->is_early_clobber = constraint != NULL && strchr(constraint, '&') != NULL;
  return operand;
}

void AsmOperandDelete(AsmOperand* operand) {
  if (operand == NULL) {
    return;
  }
  StringDestruct(&operand->constraint);
  StringDestruct(&operand->name);
  ASTNodeDelete(operand->expr);
  free(operand);
}

AsmOperand* AsmOperandClone(AsmOperand* operand,
                            ASTNode* (*func)(ASTNode* node, void*),
                            void* data, ASTNode* new_parent) {
  ASTNode* expr = operand->expr == NULL ? NULL : ASTNodeClone(operand->expr, func, data,
                                                              new_parent);
  AsmOperand* clone = NewAsmOperand(operand->constraint.value,
                                    operand->name.length == 0 ? NULL : operand->name.value,
                                    expr, operand->is_output);
  clone->is_readwrite = operand->is_readwrite;
  clone->is_early_clobber = operand->is_early_clobber;
  return clone;
}

//
// Initializer AST nodes.
//

static void ExpressionInitializerASTNodeDelete(ASTNode* node) {
  ExpressionInitializerASTNode* enode = (ExpressionInitializerASTNode*)node;
  ASTNodeDelete(enode->expr);
  ASTNodeBaseDelete(node);
}

static void ExpressionInitializerASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  ExpressionInitializerASTNode* enode = (ExpressionInitializerASTNode*)node;
  Indent(indents, fp);
  fprintf(fp,"expr-init\n");
  ASTNodePrint(enode->expr, indents + 2, fp);
}

static void ExpressionInitializerASTNodeReplaceChild(ASTNode* parent,
                                                     int child_id,
                                                     ASTNode* child,
                                                     bool delete_old_child) {
  ExpressionInitializerASTNode* node = (ExpressionInitializerASTNode*)parent;
  ASTNode* old = node->expr;
  node->expr = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* ExpressionInitializerASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  ExpressionInitializerASTNode* from = (ExpressionInitializerASTNode*)node;
  ExpressionInitializerASTNode* to =
      ASTArenaAlloc(sizeof(ExpressionInitializerASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->expr = ASTNodeClone(from->expr, func, data, &to->base);
  to->is_direct_initializer = from->is_direct_initializer;
  return func(&to->base, data);
}

static bool ExpressionInitializerASTNodeVisit(ASTNode* node,
                                              ASTNodeVisitFunc func,
                                              int child_id,
                                              void* data) {
  ExpressionInitializerASTNode* n = (ExpressionInitializerASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->expr, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void ExpressionInitializerASTNodeTransform(ASTNode* node,
                                                  ASTNodeTransformer func,
                                                  void* data) {
  ExpressionInitializerASTNode* n = (ExpressionInitializerASTNode*)node;
  ASTNodeTransformChild(node, 0, n->expr, func, data);
}

static ASTNodeVirtuals expr_init_vtbl = {
    ExpressionInitializerASTNodeDelete, ExpressionInitializerASTNodePrint,
    ExpressionInitializerASTNodeReplaceChild, ExpressionInitializerASTNodeClone,
    ExpressionInitializerASTNodeVisit, ValueAlwaysUsed,
    ExpressionInitializerASTNodeTransform};

ASTNode* NewExpressionInitializerASTNode(ASTNode* expr,
                                         SourceLocation location) {
  ExpressionInitializerASTNode* node =
      ASTArenaAlloc(sizeof(ExpressionInitializerASTNode));
  ASTNodeInit(&node->base, AST_OP(expr_init), NULL, location, &expr_init_vtbl);
  node->expr = expr;
  expr->parent = (ASTNode*)node;
  return (ASTNode*)node;
}

static void BracedInitializerASTNodeDelete(ASTNode* node) {
  BracedInitializerASTNode* lnode = (BracedInitializerASTNode*)node;
  for (size_t i = 0; i < lnode->initializers->length; i++) {
    ASTNode* init = (ASTNode*)lnode->initializers->value.p[i];
    if (init != NULL) {
      ASTNodeDelete(init);
    }
  }
  VectorDelete(lnode->initializers);
  ASTNodeBaseDelete(node);
}

static void BracedInitializerASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  BracedInitializerASTNode* lnode = (BracedInitializerASTNode*)node;
  for (size_t i = 0; i < lnode->initializers->length; i++) {
    ASTNode* init = (ASTNode*)lnode->initializers->value.p[i];
    if (init != NULL) {
      ASTNodePrint(init, indents + 2, fp);
    }
  }
  Indent(indents, fp);
  fprintf(fp,"braced-init\n");
}

static void BracedInitializerASTNodeReplaceChild(ASTNode* parent, int child_id,
                                                 ASTNode* child,
                                                 bool delete_old_child) {
  BracedInitializerASTNode* lnode = (BracedInitializerASTNode*)parent;
  ASTNode* old = lnode->initializers->value.p[child_id];
  lnode->initializers->value.p[child_id] = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* BracedInitializerASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  BracedInitializerASTNode* from = (BracedInitializerASTNode*)node;
  BracedInitializerASTNode* to = ASTArenaAlloc(sizeof(BracedInitializerASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->initializers = NewVector();
  to->is_direct_list_initializer = from->is_direct_list_initializer;
  for (size_t i = 0; i < from->initializers->length; i++) {
    ASTNode* init =
        ASTNodeClone(from->initializers->value.p[i], func, data, &to->base);
    VectorAppend(to->initializers, init);
  }
  return func(&to->base, data);
}

static bool BracedInitializerASTNodeVisit(ASTNode* node,
                                          ASTNodeVisitFunc func,
                                          int child_id,
                                          void* data) {
  BracedInitializerASTNode* n = (BracedInitializerASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  for (size_t i = 0; i < n->initializers->length; i++) {
    if (!ASTNodeVisit(n->initializers->value.p[i], func, (int)i, data)) {
      return false;
    }
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void BracedInitializerASTNodeTransform(ASTNode* node,
                                              ASTNodeTransformer func,
                                              void* data) {
  BracedInitializerASTNode* n = (BracedInitializerASTNode*)node;
  for (size_t i = n->initializers->length; i > 0; i--) {
    ASTNodeTransformVectorElement(node, n->initializers, i - 1, func, data);
  }
}

static ASTNodeVirtuals braced_init_vtbl = {
    BracedInitializerASTNodeDelete, BracedInitializerASTNodePrint,
    BracedInitializerASTNodeReplaceChild, BracedInitializerASTNodeClone,
    BracedInitializerASTNodeVisit, NULL, BracedInitializerASTNodeTransform};

ASTNode* NewBracedInitializerASTNode(Vector* initializers,
                                     TypeRecord* type,
                                     SourceLocation location) {
  BracedInitializerASTNode* node = ASTArenaAlloc(sizeof(BracedInitializerASTNode));
  ASTNodeInit(&node->base, AST_OP(braced_init), type, location,
              &braced_init_vtbl);
  node->initializers = initializers;
  node->is_direct_list_initializer = false;
  for (size_t i = 0; i < node->initializers->length; i++) {
    ASTNode* init = (ASTNode*)node->initializers->value.p[i];
    init->parent = (ASTNode*)node;
    init->child_id = (int)i;
  }
  return (ASTNode*)node;
}

Designator* NewArrayDesignator(TypeRecord* type, int index) {
  Designator* d = malloc(sizeof(Designator));
  d->designator_type = kDesignatorArray;
  d->value.array_index = index;
  d->array_index_end = index;
  d->type = type;
  d->is_resolved_member = false;
  d->base_byte_offset = 0;
  TypeRecordIncRef(type);
  return d;
}

Designator* NewStructDesignator(String* member) {
  Designator* d = malloc(sizeof(Designator));
  d->designator_type = kDesignatorStruct;
  d->value.struct_member_name = member;
  d->type = NULL;
  d->is_resolved_member = false;
  d->base_byte_offset = 0;
  return d;
}

Designator* NewStructMemberDesignator(StructMember* member) {
  Designator* d = malloc(sizeof(Designator));
  d->designator_type = kDesignatorStruct;
  d->value.struct_member = member;
  d->type = NULL;
  d->is_resolved_member = true;
  d->base_byte_offset = 0;
  return d;
}

Designator* NewCXXBaseDesignator(CXXBaseSpecifier* base) {
  Designator* d = malloc(sizeof(Designator));
  d->designator_type = kDesignatorBase;
  d->value.base = base;
  // Counted, so that a clone of the designator can share it.
  d->type = base != NULL ? TypeRecordAdopt(TypeRecordCopy(base->type)) : NULL;
  d->is_resolved_member = true;
  d->base_byte_offset = base != NULL ? base->byte_offset : 0;
  return d;
}

// Frees a Designator's owned resources.  Array and base designators hold a
// reference on their type (NewArrayDesignator, NewCXXBaseDesignator, clone);
// struct designators leave it NULL so the decref is a no-op.
static void DesignatorDestruct(void* p) {
  Designator* d = (Designator*)p;
  TypeRecordDelete(d->type);
}

static void DesignatedInitializerASTNodeDelete(ASTNode* node) {
  DesignatedInitializerASTNode* dnode = (DesignatedInitializerASTNode*)node;
  VectorDeleteWithContents(dnode->designators, DesignatorDestruct,
                           /*free_element=*/true);
  ASTNodeDelete(dnode->init);
  ASTNodeBaseDelete(node);
}

static void DesignatedInitializerASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  DesignatedInitializerASTNode* dnode = (DesignatedInitializerASTNode*)node;
  Indent(indents + 2, fp);
  if (dnode->designators != NULL) {
    for (size_t i = 0; i < dnode->designators->length; i++) {
      Designator* d = (Designator*)dnode->designators->value.p[i];
      if (d->designator_type == kDesignatorArray) {
        fprintf(fp,"[%d]", d->value.array_index);
      } else if (d->designator_type == kDesignatorStruct) {
        if (d->is_resolved_member && d->value.struct_member != NULL) {
          fprintf(fp,".%s", d->value.struct_member->symbol->name.value);
        } else if (!d->is_resolved_member &&
                   d->value.struct_member_name != NULL) {
          fprintf(fp,".%s", d->value.struct_member_name->value);
        }
      } else {
        fprintf(fp, ".<base>");
      }
    }
    fprintf(fp,"\n");
  }
  Indent(indents, fp);
  fprintf(fp,"designated-initializer\n");
  ASTNodePrint(dnode->init, indents + 2, fp);
  ASTNodeBasePrint(node, indents, fp);
}

static void DesignatedInitializerASTNodeReplaceChild(ASTNode* parent,
                                                     int child_id,
                                                     ASTNode* child,
                                                     bool delete_old_child) {
  DesignatedInitializerASTNode* node = (DesignatedInitializerASTNode*)parent;
  ASTNode* old = node->init;
  node->init = child;
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* DesignatedInitializerASTNodeClone(
    const ASTNode* node, ASTNode* (*func)(ASTNode* node, void*), void* data) {
  DesignatedInitializerASTNode* from = (DesignatedInitializerASTNode*)node;
  DesignatedInitializerASTNode* to =
      ASTArenaAlloc(sizeof(DesignatedInitializerASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->designators = NewVector();
  for (size_t i = 0; i < from->designators->length; i++) {
    Designator* from_d = (Designator*)from->designators->value.p[i];
    Designator* to_d = malloc(sizeof(Designator));
    to_d->designator_type = from_d->designator_type;
    to_d->type = from_d->type;
    TypeRecordIncRef(to_d->type);
    memcpy(&to_d->value, &from_d->value, sizeof(to_d->value));
    to_d->array_index_end = from_d->array_index_end;
    to_d->is_resolved_member = from_d->is_resolved_member;
    to_d->base_byte_offset = from_d->base_byte_offset;
    VectorAppend(to->designators, to_d);
  }
  to->init = ASTNodeClone(from->init, func, data, &to->base);
  return func(&to->base, data);
}

static bool DesignatedInitializerASTNodeVisit(ASTNode* node,
                                              ASTNodeVisitFunc func,
                                              int child_id,
                                              void* data) {
  DesignatedInitializerASTNode* n = (DesignatedInitializerASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->init, func, 0, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void DesignatedInitializerASTNodeTransform(ASTNode* node,
                                                  ASTNodeTransformer func,
                                                  void* data) {
  DesignatedInitializerASTNode* n = (DesignatedInitializerASTNode*)node;
  ASTNodeTransformChild(node, 0, n->init, func, data);
}

static ASTNodeVirtuals designated_init_vtbl = {
    DesignatedInitializerASTNodeDelete, DesignatedInitializerASTNodePrint,
    DesignatedInitializerASTNodeReplaceChild, DesignatedInitializerASTNodeClone,
    DesignatedInitializerASTNodeVisit, ValueAlwaysUsed,
    DesignatedInitializerASTNodeTransform};

ASTNode* NewDesignatedInitializerASTNode(Vector* designators, ASTNode* init,
                                         SourceLocation location) {
  DesignatedInitializerASTNode* node =
      ASTArenaAlloc(sizeof(DesignatedInitializerASTNode));
  ASTNodeInit(&node->base, AST_OP(designated_init), NULL, location,
              &designated_init_vtbl);
  node->designators = designators;
  node->init = init;
  init->parent = (ASTNode*)node;
  init->child_id = 0;
  return (ASTNode*)node;
}

bool IsBitfieldReference(ASTNode* node) {
  if (node->op != AST_OP(dot) && node->op != AST_OP(arrow)) {
    return false;
  }
  BinaryASTNode* dot_or_arrow = (BinaryASTNode*)node;
  if (dot_or_arrow->right == NULL ||
      dot_or_arrow->right->op != AST_OP(structmember)) {
    return false;
  }
  StructMemberASTNode* member_node = (StructMemberASTNode*)dot_or_arrow->right;
  return member_node->member != NULL &&
         StructMemberIsBitField(member_node->member);
}


// Compound literal.
static void CompoundLiteralASTNodeDelete(ASTNode* node) {
  CompoundLiteralASTNode* cnode = (CompoundLiteralASTNode*)node;
  if (cnode->sym != NULL) {
    ASTNodeDelete(cnode->sym);
  }
  if (cnode->initializer != NULL) {
    ASTNodeDelete(cnode->initializer);
  }
  ASTNodeBaseDelete(node);
}

static void CompoundLiteralASTNodePrint(ASTNode* node, int indents, FILE* fp) {
  CompoundLiteralASTNode* cnode = (CompoundLiteralASTNode*)node;
  ASTNodeBasePrint(node, indents, fp);
  if (cnode->sym != NULL) {
    ASTNodePrint(cnode->sym, indents + 2, fp);
  }
  if (cnode->initializer != NULL) {
    ASTNodePrint(cnode->initializer, indents + 2, fp);
  }
}

static void CompoundLiteralASTNodeReplaceChild(ASTNode* parent, int child_id,
                                    ASTNode* child, bool delete_old_child) {
  CompoundLiteralASTNode* node = (CompoundLiteralASTNode*)parent;
  ASTNode* old = NULL;
  if (child_id == 0) {
    old = node->sym;
    node->sym = child;
  } else {
    old = node->initializer;
    node->initializer = child;
  }
  SetParent(child, parent, child_id);
  if (delete_old_child) {
    ASTNodeDelete(old);
  }
}

static ASTNode* CompoundLiteralASTNodeClone(const ASTNode* node,
                                 ASTNode* (*func)(ASTNode* node, void*),
                                 void* data) {
  CompoundLiteralASTNode* from = (CompoundLiteralASTNode*)node;
  CompoundLiteralASTNode* to = ASTArenaAlloc(sizeof(CompoundLiteralASTNode));
  ASTNodeBaseCopy(&to->base, node);
  to->sym = ASTNodeClone(from->sym, func, data, &to->base);
  to->initializer = ASTNodeClone(from->initializer, func, data, &to->base);
  return func(&to->base, data);
}

static bool CompoundLiteralASTNodeVisit(ASTNode* node,
                                        ASTNodeVisitFunc func,
                                        int child_id, void* data) {
  CompoundLiteralASTNode* n = (CompoundLiteralASTNode*)node;
  if (!func(node, data, child_id, kVisitPreChildren)) {
    return false;
  }
  if (!ASTNodeVisit(n->sym, func, 0, data)) {
    return false;
  }
  if (!ASTNodeVisit(n->initializer, func, 1, data)) {
    return false;
  }
  return func(node, data, child_id, kVisitPostChildren);
}

static void CompoundLiteralASTNodeTransform(ASTNode* node,
                                            ASTNodeTransformer func,
                                            void* data) {
  CompoundLiteralASTNode* n = (CompoundLiteralASTNode*)node;
  ASTNodeTransformChild(node, 0, n->sym, func, data);
  ASTNodeTransformChild(node, 1, n->initializer, func, data);
}

static ASTNodeVirtuals compound_literal_vtbl = {
    CompoundLiteralASTNodeDelete, CompoundLiteralASTNodePrint,
    CompoundLiteralASTNodeReplaceChild, CompoundLiteralASTNodeClone,
    CompoundLiteralASTNodeVisit, NULL, CompoundLiteralASTNodeTransform};

ASTNode* NewCompoundLiteralASTNode(ASTNode* sym, SourceLocation location,
                        ASTNode* initializer) {
  CompoundLiteralASTNode* node = ASTArenaAlloc(sizeof(CompoundLiteralASTNode));
  ASTNodeInit(&node->base, AST_OP(compound_literal), sym->type, location, &compound_literal_vtbl);
  node->sym = sym;
  SetParent(sym, (ASTNode*)node, 0);
  node->initializer = initializer;
  SetParent(initializer, (ASTNode*)node, 1);
  return (ASTNode*)node;
}

static ASTNode* VectorChildAt(Vector* children, int child_id) {
  return children != NULL && child_id >= 0 &&
                 (size_t)child_id < children->length
             ? children->value.p[child_id]
             : NULL;
}

// Mirrors each shape's replacer: single-slot replacers ignore child_id, and a
// vector call's callee (`left`) has no child_id of its own.
ASTNode* ASTNodeChildAt(const ASTNode* parent, int child_id) {
  if (parent == NULL) {
    return NULL;
  }
  if (parent->virtuals == &structured_binding_vtbl) {
    return ((const StructuredBindingASTNode*)parent)->initializer;
  }
  switch (ASTNodeGetShape(parent)) {
    case kASTShapeUnary:
      return ((const UnaryASTNode*)parent)->sub;
    case kASTShapeBinary: {
      const BinaryASTNode* node = (const BinaryASTNode*)parent;
      return child_id == 0 ? node->left : child_id == 1 ? node->right : NULL;
    }
    case kASTShapeInlineCall: {
      const InlineCallASTNode* node = (const InlineCallASTNode*)parent;
      return child_id == 0   ? node->inlined
             : child_id == 1 ? node->ret_value
                             : NULL;
    }
    case kASTShapeVector:
      return VectorChildAt(((const VectorASTNode*)parent)->children, child_id);
    case kASTShapeCast:
      return ((const CastASTNode*)parent)->expr;
    case kASTShapePtrScale:
      return ((const PtrScaleASTNode*)parent)->expr;
    case kASTShapeSizeof:
      return ((const SizeofASTNode*)parent)->expr;
    case kASTShapeTypeid:
      return ((const TypeidASTNode*)parent)->expr;
    case kASTShapeReflection:
      return ((const ReflectionASTNode*)parent)->operand;
    case kASTShapeSplice:
      return ((const SpliceASTNode*)parent)->reflection;
    case kASTShapeSpliceQualified: {
      const SpliceQualifiedASTNode* node =
          (const SpliceQualifiedASTNode*)parent;
      return child_id == 0 ? node->reflection : node->suffix;
    }
    case kASTShapeConstevalBlock:
      return ((const ConstevalBlockASTNode*)parent)->body;
    case kASTShapeExprStmt:
      return ((const ExpressionStatementASTNode*)parent)->expr;
    case kASTShapeStaticAssert: {
      const StaticAssertASTNode* node = (const StaticAssertASTNode*)parent;
      return child_id == 0   ? node->expr
             : child_id == 1 ? node->message_expr
                             : NULL;
    }
    case kASTShapeContractAssert:
      return ((const ContractAssertASTNode*)parent)->predicate;
    case kASTShapeIf: {
      const IfStatementASTNode* node = (const IfStatementASTNode*)parent;
      return child_id == 0   ? node->cond
             : child_id == 1 ? node->if_part
             : child_id == 2 ? node->else_part
                             : NULL;
    }
    case kASTShapeCombined: {
      const CombinedStatementASTNode* node =
          (const CombinedStatementASTNode*)parent;
      return child_id == 0 ? node->cond : child_id == 1 ? node->stmt : NULL;
    }
    case kASTShapeThrow:
      return ((const ThrowASTNode*)parent)->expr;
    case kASTShapeCompound:
      return VectorChildAt(
          ((const CompoundStatementASTNode*)parent)->statements, child_id);
    case kASTShapeCatch:
      return ((const CatchASTNode*)parent)->stmt;
    case kASTShapeTry: {
      const TryASTNode* node = (const TryASTNode*)parent;
      return child_id == 0 ? node->try_stmt
                           : VectorChildAt(node->catches, child_id - 1);
    }
    case kASTShapeFor: {
      const ForStatementASTNode* node = (const ForStatementASTNode*)parent;
      return child_id == 0   ? node->c1
             : child_id == 1 ? node->c2
             : child_id == 2 ? node->c3
             : child_id == 3 ? node->stmt
                             : NULL;
    }
    case kASTShapeExpansionFor: {
      const ExpansionStatementASTNode* node =
          (const ExpansionStatementASTNode*)parent;
      return child_id == 0   ? node->init_stmt
             : child_id == 1 ? node->initializer
             : child_id == 2 ? node->stmt
                             : NULL;
    }
    case kASTShapeVarDecl:
      return ((const VariableDeclarationASTNode*)parent)->initializer;
    case kASTShapeDeclList:
      return VectorChildAt(
          ((const DeclarationListASTNode*)parent)->declarations, child_id);
    case kASTShapeCaseLabel: {
      const CaseLabelASTNode* node = (const CaseLabelASTNode*)parent;
      return child_id == 0 ? node->expr : child_id == 1 ? node->stmt : NULL;
    }
    case kASTShapeSwitch: {
      const SwitchStatementASTNode* node =
          (const SwitchStatementASTNode*)parent;
      return child_id == 0 ? node->expr : child_id == 1 ? node->stmt : NULL;
    }
    case kASTShapeLabel:
      return ((const LabelASTNode*)parent)->stmt;
    case kASTShapeExprInit:
      return ((const ExpressionInitializerASTNode*)parent)->expr;
    case kASTShapeBracedInit:
      return VectorChildAt(
          ((const BracedInitializerASTNode*)parent)->initializers, child_id);
    case kASTShapeDesignatedInit:
      return ((const DesignatedInitializerASTNode*)parent)->init;
    case kASTShapeCompoundLiteral: {
      const CompoundLiteralASTNode* node =
          (const CompoundLiteralASTNode*)parent;
      return child_id == 0 ? node->sym : node->initializer;
    }
    case kASTShapeGoto:
      return child_id == 0
                 ? ((const GotoStatementASTNode*)parent)->target_expr
                 : NULL;
    case kASTShapeBase:
    case kASTShapeIdentifier:
    case kASTShapeStructMember:
    case kASTShapeConstant:
    case kASTShapeMacro:
    case kASTShapeLabelAddress:
    case kASTShapeAsm:
    case kASTShapeRequiresExpr:
      return NULL;
  }
  return NULL;
}

static int VectorLength(const Vector* children) {
  return children != NULL ? (int)children->length : 0;
}

// Number of child_ids ASTNodeChildAt distinguishes for `parent`.
static int ASTNodeChildSlotCount(const ASTNode* parent) {
  if (parent->virtuals == &structured_binding_vtbl) {
    return 1;
  }
  switch (ASTNodeGetShape(parent)) {
    case kASTShapeVector:
      return VectorLength(((const VectorASTNode*)parent)->children);
    case kASTShapeCompound:
      return VectorLength(
          ((const CompoundStatementASTNode*)parent)->statements);
    case kASTShapeDeclList:
      return VectorLength(
          ((const DeclarationListASTNode*)parent)->declarations);
    case kASTShapeBracedInit:
      return VectorLength(
          ((const BracedInitializerASTNode*)parent)->initializers);
    case kASTShapeTry:
      return 1 + VectorLength(((const TryASTNode*)parent)->catches);
    case kASTShapeFor:
      return 4;
    case kASTShapeIf:
    case kASTShapeExpansionFor:
      return 3;
    case kASTShapeBinary:
    case kASTShapeInlineCall:
    case kASTShapeSpliceQualified:
    case kASTShapeStaticAssert:
    case kASTShapeCombined:
    case kASTShapeCaseLabel:
    case kASTShapeSwitch:
    case kASTShapeCompoundLiteral:
      return 2;
    case kASTShapeBase:
    case kASTShapeIdentifier:
    case kASTShapeStructMember:
    case kASTShapeConstant:
    case kASTShapeMacro:
    case kASTShapeLabelAddress:
    case kASTShapeAsm:
    case kASTShapeRequiresExpr:
      return 0;
    default:
      return 1;
  }
}

bool ASTNodeReplaceInParent(ASTNode* node, ASTNode* replacement,
                            bool delete_node) {
  if (node == NULL || node->parent == NULL ||
      ASTNodeChildAt(node->parent, node->child_id) != node) {
    return false;
  }
  ASTNodeReplaceChild(node->parent, node->child_id, replacement, delete_node);
  return true;
}

ASTNode* ASTNodeMove(ASTNode* node) {
  ASTNode* parent = node->parent;
  node->parent = NULL;
  if (parent == NULL) {
    return node;
  }
  int child_id = node->child_id;
  if (ASTNodeChildAt(parent, child_id) != node) {
    // A stale child_id must not clear whichever node now holds that slot.
    child_id = -1;
    int count = ASTNodeChildSlotCount(parent);
    for (int i = 0; i < count; i++) {
      if (ASTNodeChildAt(parent, i) == node) {
        child_id = i;
        break;
      }
    }
  }
  if (child_id >= 0) {
    ASTNodeReplaceChild(parent, child_id, NULL, false);
  } else if (ASTNodeGetShape(parent) == kASTShapeVector &&
             ((VectorASTNode*)parent)->left == node) {
    ((VectorASTNode*)parent)->left = NULL;
  }
  return node;
}

ASTNodeShape ASTNodeGetShape(const ASTNode* node) {
  ASTNodeVirtuals* v = node->virtuals;
  if (v == &unary_vtbl) return kASTShapeUnary;
  if (v == &binary_vtbl) return kASTShapeBinary;
  if (v == &inline_call_vtbl) return kASTShapeInlineCall;
  if (v == &vector_vtbl) return kASTShapeVector;
  if (v == &requires_expr_vtbl) return kASTShapeRequiresExpr;
  if (v == &identifier_vtbl) return kASTShapeIdentifier;
  if (v == &struct_member_vtbl) return kASTShapeStructMember;
  if (v == &constant_vtbl) return kASTShapeConstant;
  if (v == &cast_vtbl) return kASTShapeCast;
  if (v == &sizeof_vtbl) return kASTShapeSizeof;
  if (v == &typeid_vtbl) return kASTShapeTypeid;
  if (v == &reflection_vtbl) return kASTShapeReflection;
  if (v == &splice_vtbl) return kASTShapeSplice;
  if (v == &splice_qualified_vtbl) return kASTShapeSpliceQualified;
  if (v == &consteval_block_vtbl) return kASTShapeConstevalBlock;
  if (v == &macro_vtbl) return kASTShapeMacro;
  if (v == &expr_stmt_vtbl) return kASTShapeExprStmt;
  if (v == &static_assert_vtbl) return kASTShapeStaticAssert;
  if (v == &contract_assert_vtbl) return kASTShapeContractAssert;
  if (v == &if_stmt_vtbl) return kASTShapeIf;
  if (v == &combined_stmt_vtbl) return kASTShapeCombined;
  if (v == &throw_vtbl) return kASTShapeThrow;
  if (v == &compound_stmt_vtbl) return kASTShapeCompound;
  if (v == &catch_vtbl) return kASTShapeCatch;
  if (v == &try_vtbl) return kASTShapeTry;
  if (v == &for_stmt_vtbl) return kASTShapeFor;
  if (v == &expansion_for_stmt_vtbl) return kASTShapeExpansionFor;
  if (v == &var_decl_vtbl) return kASTShapeVarDecl;
  if (v == &decl_list_vtbl) return kASTShapeDeclList;
  if (v == &case_label_vtbl) return kASTShapeCaseLabel;
  if (v == &switch_stmt_vtbl) return kASTShapeSwitch;
  if (v == &label_vtbl) return kASTShapeLabel;
  if (v == &asm_vtbl) return kASTShapeAsm;
  if (v == &goto_vtbl) return kASTShapeGoto;
  if (v == &label_address_vtbl) return kASTShapeLabelAddress;
  if (v == &ptr_scale_vtbl) return kASTShapePtrScale;
  if (v == &expr_init_vtbl) return kASTShapeExprInit;
  if (v == &braced_init_vtbl) return kASTShapeBracedInit;
  if (v == &designated_init_vtbl) return kASTShapeDesignatedInit;
  if (v == &compound_literal_vtbl) return kASTShapeCompoundLiteral;
  return kASTShapeBase;
}

ASTNode* ASTNodeAllocForShape(ASTNodeShape shape, ASTOpcode op) {
  switch (shape) {
    case kASTShapeUnary: {
      UnaryASTNode* n = ASTArenaAlloc(sizeof(UnaryASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &unary_vtbl);
      return &n->base;
    }
    case kASTShapeBinary: {
      BinaryASTNode* n = ASTArenaAlloc(sizeof(BinaryASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &binary_vtbl);
      return &n->base;
    }
    case kASTShapeInlineCall: {
      InlineCallASTNode* n = ASTArenaAlloc(sizeof(InlineCallASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &inline_call_vtbl);
      n->inlined = NULL;
      n->ret_value = NULL;
      n->cxx_receiver = NULL;
      return &n->base;
    }
    case kASTShapeVector: {
      VectorASTNode* n = ASTArenaAlloc(sizeof(VectorASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &vector_vtbl);
      n->left = NULL;
      n->children = NULL;
      n->caller_contract_function = NULL;
      return &n->base;
    }
    case kASTShapeRequiresExpr: {
      RequiresExpressionASTNode* n =
          ASTArenaAlloc(sizeof(RequiresExpressionASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &requires_expr_vtbl);
      return &n->base;
    }
    case kASTShapeIdentifier: {
      IdentifierASTNode* n = ASTArenaAlloc(sizeof(IdentifierASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &identifier_vtbl);
      return &n->base;
    }
    case kASTShapeStructMember: {
      StructMemberASTNode* n = ASTArenaAlloc(sizeof(StructMemberASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &struct_member_vtbl);
      return &n->base;
    }
    case kASTShapeConstant: {
      ConstantASTNode* n = ASTArenaAlloc(sizeof(ConstantASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &constant_vtbl);
      return &n->base;
    }
    case kASTShapeCast: {
      CastASTNode* n = ASTArenaAlloc(sizeof(CastASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &cast_vtbl);
      n->dynamic_runtime = false;
      n->global_scope_new = false;
      return &n->base;
    }
    case kASTShapeSizeof: {
      SizeofASTNode* n = ASTArenaAlloc(sizeof(SizeofASTNode));
      ASTNodeInit(&n->base.base, op, NULL, 0, &sizeof_vtbl);
      return &n->base.base;
    }
    case kASTShapeTypeid: {
      TypeidASTNode* n = ASTArenaAlloc(sizeof(TypeidASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &typeid_vtbl);
      return &n->base;
    }
    case kASTShapeReflection: {
      ReflectionASTNode* n = ASTArenaAlloc(sizeof(ReflectionASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &reflection_vtbl);
      n->operand_kind = kReflectionOperandExpression;
      return &n->base;
    }
    case kASTShapeSplice: {
      SpliceASTNode* n = ASTArenaAlloc(sizeof(SpliceASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &splice_vtbl);
      n->context = kSpliceExpression;
      return &n->base;
    }
    case kASTShapeSpliceQualified: {
      SpliceQualifiedASTNode* n = ASTArenaAlloc(sizeof(SpliceQualifiedASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &splice_qualified_vtbl);
      return &n->base;
    }
    case kASTShapeConstevalBlock: {
      ConstevalBlockASTNode* n = ASTArenaAlloc(sizeof(ConstevalBlockASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &consteval_block_vtbl);
      n->body = NULL;
      n->had_parse_errors = false;
      return &n->base;
    }
    case kASTShapeMacro: {
      MacroNameASTNode* n = ASTArenaAlloc(sizeof(MacroNameASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &macro_vtbl);
      StringInit(&n->macro_name, NULL);
      return &n->base;
    }
    case kASTShapeExprStmt: {
      ExpressionStatementASTNode* n =
          ASTArenaAlloc(sizeof(ExpressionStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &expr_stmt_vtbl);
      return &n->base;
    }
    case kASTShapeStaticAssert: {
      StaticAssertASTNode* n = ASTArenaAlloc(sizeof(StaticAssertASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &static_assert_vtbl);
      StringInit(&n->message, NULL);
      n->message_expr = NULL;
      return &n->base;
    }
    case kASTShapeContractAssert: {
      ContractAssertASTNode* n =
          ASTArenaAlloc(sizeof(ContractAssertASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &contract_assert_vtbl);
      VectorInit(&n->attributes);
      n->kind = kContractAssertionStatement;
      return &n->base;
    }
    case kASTShapeIf: {
      IfStatementASTNode* n = ASTArenaAlloc(sizeof(IfStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &if_stmt_vtbl);
      return &n->base;
    }
    case kASTShapeCombined: {
      CombinedStatementASTNode* n =
          ASTArenaAlloc(sizeof(CombinedStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &combined_stmt_vtbl);
      return &n->base;
    }
    case kASTShapeThrow: {
      ThrowASTNode* n = ASTArenaAlloc(sizeof(ThrowASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &throw_vtbl);
      return &n->base;
    }
    case kASTShapeCompound: {
      CompoundStatementASTNode* n =
          ASTArenaAlloc(sizeof(CompoundStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &compound_stmt_vtbl);
      return &n->base;
    }
    case kASTShapeCatch: {
      CatchASTNode* n = ASTArenaAlloc(sizeof(CatchASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &catch_vtbl);
      return &n->base;
    }
    case kASTShapeTry: {
      TryASTNode* n = ASTArenaAlloc(sizeof(TryASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &try_vtbl);
      return &n->base;
    }
    case kASTShapeFor: {
      ForStatementASTNode* n = ASTArenaAlloc(sizeof(ForStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &for_stmt_vtbl);
      return &n->base;
    }
    case kASTShapeExpansionFor: {
      ExpansionStatementASTNode* n =
          ASTArenaAlloc(sizeof(ExpansionStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &expansion_for_stmt_vtbl);
      n->item_kind = kExpansionItemSimple;
      n->binding_pack_index = -1;
      n->init_kind = kExpansionInitializerExpression;
      return &n->base;
    }
    case kASTShapeVarDecl: {
      VariableDeclarationASTNode* n =
          ASTArenaAlloc(sizeof(VariableDeclarationASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &var_decl_vtbl);
      n->symbol = NULL;
      n->initializer = NULL;
      n->local_static_guard = NULL;
      n->local_static_init_kind = kLocalStaticInitNone;
      n->saved_sp = NULL;
      return &n->base;
    }
    case kASTShapeDeclList: {
      DeclarationListASTNode* n =
          ASTArenaAlloc(sizeof(DeclarationListASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &decl_list_vtbl);
      return &n->base;
    }
    case kASTShapeCaseLabel: {
      CaseLabelASTNode* n = ASTArenaAlloc(sizeof(CaseLabelASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &case_label_vtbl);
      return &n->base;
    }
    case kASTShapeSwitch: {
      SwitchStatementASTNode* n =
          ASTArenaAlloc(sizeof(SwitchStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &switch_stmt_vtbl);
      VectorInit(&n->cases);
      return &n->base;
    }
    case kASTShapeLabel: {
      LabelASTNode* n = ASTArenaAlloc(sizeof(LabelASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &label_vtbl);
      StringInit(&n->name, NULL);
      return &n->base;
    }
    case kASTShapeAsm: {
      AsmASTNode* n = ASTArenaAlloc(sizeof(AsmASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &asm_vtbl);
      VectorInit(&n->outputs);
      VectorInit(&n->inputs);
      VectorInit(&n->clobbers);
      VectorInit(&n->labels);
      VectorInit(&n->label_nodes);
      return &n->base;
    }
    case kASTShapeGoto: {
      GotoStatementASTNode* n = ASTArenaAlloc(sizeof(GotoStatementASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &goto_vtbl);
      return &n->base;
    }
    case kASTShapeLabelAddress: {
      LabelAddressASTNode* n = ASTArenaAlloc(sizeof(LabelAddressASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &label_address_vtbl);
      return &n->base;
    }
    case kASTShapePtrScale: {
      PtrScaleASTNode* n = ASTArenaAlloc(sizeof(PtrScaleASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &ptr_scale_vtbl);
      return &n->base;
    }
    case kASTShapeExprInit: {
      ExpressionInitializerASTNode* n =
          ASTArenaAlloc(sizeof(ExpressionInitializerASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &expr_init_vtbl);
      return &n->base;
    }
    case kASTShapeBracedInit: {
      BracedInitializerASTNode* n =
          ASTArenaAlloc(sizeof(BracedInitializerASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &braced_init_vtbl);
      return &n->base;
    }
    case kASTShapeDesignatedInit: {
      DesignatedInitializerASTNode* n =
          ASTArenaAlloc(sizeof(DesignatedInitializerASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &designated_init_vtbl);
      return &n->base;
    }
    case kASTShapeCompoundLiteral: {
      CompoundLiteralASTNode* n =
          ASTArenaAlloc(sizeof(CompoundLiteralASTNode));
      ASTNodeInit(&n->base, op, NULL, 0, &compound_literal_vtbl);
      return &n->base;
    }
    case kASTShapeBase:
    default: {
      ASTNode* n = ASTArenaAlloc(sizeof(ASTNode));
      ASTNodeInit(n, op, NULL, 0, &base_vtbl);
      return n;
    }
  }
}

