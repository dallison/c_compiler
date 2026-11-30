#include <stdbool.h>

static int alias_read = 7;
static int alias_write;
static int sccp_global;

struct SccpBitType {
  int declarator;
  struct {
    bool a : 1;
    bool b : 1;
    bool definition : 1;
  } fn;
};

struct SccpBitSym {
  struct SccpBitType* type;
  struct {
    bool x : 1;
    bool is_inline_defn : 1;
  } flags;
};

static inline bool sccp_type_is_fn(struct SccpBitType* t) {
  if (!t) return false;
  return t->declarator == 6;
}

static inline bool sccp_type_is_fn_def(struct SccpBitType* t) {
  if (!sccp_type_is_fn(t)) return false;
  return t->fn.definition;
}

__attribute__((noinline)) bool sccp_bitfield_short_circuit(
    struct SccpBitSym* sym) {
  return sccp_type_is_fn_def(sym->type) ||
         (sccp_type_is_fn(sym->type) && sym->flags.is_inline_defn);
}

struct SccpPackedBits {
  unsigned int low : 3;
  unsigned int mid : 5;
};

__attribute__((noinline)) unsigned int sccp_setbit_phi(int branch,
                                                       unsigned int v) {
  struct SccpPackedBits p = {0, 0};
  if (branch) {
    p.mid = v;
  }
  return p.mid;
}

__attribute__((noinline)) int sccp_executable_phi(void) {
  int selector = 6;
  int value;
  if ((selector & 3) == 2) {
    value = 11;
  } else {
    value = selector * 99;
  }
  return value + 5;
}

__attribute__((noinline)) int sccp_equal_phi(int selector) {
  int value;
  if (selector) {
    value = 9;
  } else {
    value = 9;
  }
  return value + 2;
}

__attribute__((noinline)) void sccp_mutate_global(void) {
  sccp_global = 7;
}

__attribute__((noinline)) int sccp_call_clobber(void) {
  sccp_global = 3;
  sccp_mutate_global();
  return sccp_global;
}

__attribute__((noinline)) int sccp_integer_extensions(void) {
  unsigned short narrow = 5;
  unsigned long long wide = 12;
  unsigned short truncated =
      (unsigned short)((unsigned long long)narrow - wide);
  signed char truthy = 4;
  return (truncated & 255) + !!truthy;
}

__attribute__((noinline)) int alias_distinct_globals(int count) {
  int result = 0;
  alias_write = 0;
  for (int i = 0; i < count; ++i) {
    alias_write = i;
    result += alias_read;
  }
  return result + alias_write;
}

__attribute__((noinline)) int alias_may_alias(int count, int* left,
                                              int* right) {
  int result = 0;
  *right = 10;
  for (int i = 0; i < count; ++i) {
    *left = i;
    result += *right;
  }
  return result;
}

int main(void) {
  int result = 0;
  if (sccp_executable_phi() != 16 ||
      sccp_equal_phi(0) != 11 || sccp_equal_phi(1) != 11 ||
      sccp_call_clobber() != 7 || sccp_integer_extensions() != 250) {
    result |= 1;
  }
  if (alias_distinct_globals(4) != 31 ||
      alias_distinct_globals(0) != 0) {
    result |= 2;
  }
  struct SccpBitType fn_def = {6, {false, false, true}};
  struct SccpBitType fn_decl = {6, {false, false, false}};
  struct SccpBitType var_t = {1, {true, true, true}};
  struct SccpBitSym sym_def = {&fn_def, {false, false}};
  struct SccpBitSym sym_inline = {&fn_decl, {false, true}};
  struct SccpBitSym sym_decl = {&fn_decl, {true, false}};
  struct SccpBitSym sym_var = {&var_t, {true, true}};
  struct SccpBitSym sym_null = {0, {true, true}};
  if (!sccp_bitfield_short_circuit(&sym_def) ||
      !sccp_bitfield_short_circuit(&sym_inline) ||
      sccp_bitfield_short_circuit(&sym_decl) ||
      sccp_bitfield_short_circuit(&sym_var) ||
      sccp_bitfield_short_circuit(&sym_null) ||
      sccp_setbit_phi(1, 19) != 19 ||
      sccp_setbit_phi(0, 19) != 0) {
    result |= 4;
  }
  return result;
}
