struct BoolAbiLayoutC {
  _Bool value;
  char next;
};
typedef char BoolAbiSizeCheck[sizeof(_Bool) == 1 ? 1 : -1];
typedef char BoolAbiLayoutCheck[sizeof(struct BoolAbiLayoutC) == 2 ? 1 : -1];

volatile int volatile_value = 3;
int loop_update;
static int induction_values[6] = {2, 3, 5, 7, 11, 13};
static int induction_output[6];
static int alias_read = 7;
static int alias_write;
static int sccp_global;
static int checkpoint_value;

__attribute__((noinline)) int update_loop_value(void) {
  return ++loop_update;
}

__attribute__((noinline)) int signed_arithmetic(int value) {
  if (value / 8 != -2 || value % 8 != -1) {
    return 1;
  }
  return 0;
}

__attribute__((noinline)) int unsigned_arithmetic(unsigned value) {
  return value / 8 == 2 && value % 8 == 1 ? 0 : 2;
}

__attribute__((noinline)) int phi_loop(int limit) {
  int sum = 0;
  int alternate = 1;
  for (int i = 0; i < limit; ++i) {
    if (i & 1) {
      sum += alternate;
    } else {
      alternate += 2;
    }
  }
  return sum + alternate;
}

__attribute__((noinline)) int short_circuit_and_copy(int left, int right) {
  int copied = left;
  int copied_again = copied;
  return copied_again && (right + 0);
}

__attribute__((noinline)) int loop_with_call(int count) {
  int result = 0;
  while (count-- != 0) {
    result += update_loop_value();
  }
  return result;
}

__attribute__((noinline)) int dead_expression(int value) {
  (void)((value + 17) * 9);
  return value;
}

__attribute__((noinline)) int licm_invariant(int value, int count) {
  int result = 0;
  for (int i = 0; i < count; ++i) {
    result += value * 9 + 7;
  }
  return result;
}

static int memopt_global;

__attribute__((noinline)) int nested_licm(int value) {
  int result = 0;
  for (int i = 0; i < 2; ++i) {
    for (int j = 0; j < 3; ++j) {
      result += value * 7 + 1;
    }
  }
  return result;
}

__attribute__((noinline)) int store_forward_global(void) {
  memopt_global = 11;
  return memopt_global;
}

__attribute__((noinline)) int load_cse_global(void) {
  return memopt_global + memopt_global;
}

__attribute__((noinline)) int dead_store_global(int value) {
  memopt_global = 1;
  memopt_global = value;
  return memopt_global;
}

typedef struct {
  union {
    struct {
      unsigned int c : 1;
      unsigned int z : 1;
      unsigned int i : 1;
      unsigned int d : 1;
      unsigned int b : 1;
      unsigned int x : 1;
      unsigned int v : 1;
      unsigned int s : 1;
    } bits;
    int value;
  } flags;
} MemoptFlags;

// Consecutive bitfield stores to the same word must DSE to one store.  setbit
// is a register op; treating it as a memory clobber used to keep both stores.
__attribute__((noinline)) int dead_store_bitfields(MemoptFlags* cpu,
                                                   unsigned char v) {
  cpu->flags.bits.z = (v == 0);
  cpu->flags.bits.s = (v & 0x80) != 0;
  return cpu->flags.value;
}

typedef struct {
  int owed;
  int pad;
} MemoptField;

// Reloads of the same field across dominated successors must collapse to one
// load when nothing in between can clobber it.
__attribute__((noinline)) int load_cse_field(MemoptField* object, int step) {
  if (object->owed > step) {
    if (object->owed + step < 1024) {
      return object->owed + step;
    }
  }
  return object->owed;
}

typedef struct {
  int flag;
  MemoptField* child;
} MemoptParent;

__attribute__((noinline)) int peek_child_flag(const MemoptField* child) {
  return child != 0 ? child->owed : 0;
}

// A call that only receives a child pointer must not force a reload of the
// parent's fields.
__attribute__((noinline)) int load_survive_child_call(MemoptParent* parent) {
  int before = parent->flag;
  if (peek_child_flag(parent->child) > 0) {
    return parent->flag + before;
  }
  return parent->flag;
}

static int unroll_values[4] = {1, 2, 3, 4};
static int vectorize_left[8] = {1, 2, 3, 4, 5, 6, 7, 8};
static int vectorize_right[8] = {0, 2, 4, 6, 8, 10, 12, 14};
static int vectorize_out[8];
static int slp_left[4] = {1, 2, 3, 4};
static int slp_right[4] = {5, 6, 7, 8};
static int slp_out[4];

typedef struct {
  int x;
  int y;
} SroaPoint;

__attribute__((noinline)) int sroa_point(int a, int b) {
  SroaPoint p;
  p.x = a;
  p.y = b;
  return p.x + p.y;
}

__attribute__((noinline)) int sroa_pair(int a, int b) {
  int v[2];
  v[0] = a;
  v[1] = b;
  return v[0] + v[1];
}

// A shared unrolled mix.  GVN used to recompute each operand key by walking
// the operand tree, which made a function like this take minutes at -O2.
__attribute__((noinline)) unsigned gvn_shared_mix(unsigned seed) {
  unsigned w[16];
  for (int i = 0; i < 16; i++) {
    w[i] = seed + (unsigned)i * 0x9e3779b9u;
  }
  unsigned a = seed, b = seed ^ 1u, c = seed ^ 2u, d = seed ^ 3u, e = seed ^ 4u;
  for (int t = 0; t < 64; t++) {
    unsigned temp = w[(t - 3) & 15] ^ w[(t - 8) & 15] ^ w[(t - 14) & 15] ^
                    w[t & 15];
    w[t & 15] = (temp << 1) | (temp >> 31);
    unsigned f = (b & c) | (~b & d);
    unsigned next = ((a << 5) | (a >> 27)) + f + e + w[t & 15];
    e = d;
    d = c;
    c = (b << 30) | (b >> 2);
    b = a;
    a = next;
  }
  return a ^ b ^ c ^ d ^ e;
}

volatile long long gvn_volatile_dividend = -17;

// Both divisions take the volatile operand's type; GVN must still tell them
// apart by their divisors.
__attribute__((noinline)) int gvn_volatile_divisions(void) {
  if (gvn_volatile_dividend / 8 != -2) {
    return 1;
  }
  if (gvn_volatile_dividend / -8 != 2) {
    return 2;
  }
  return 0;
}

// The named return value is built in the caller's slot, so it must stay an
// aggregate even though this function never loads it.
__attribute__((noinline)) SroaPoint sroa_named_return(int a) {
  SroaPoint r;
  r.x = a + 500;
  r.y = a;
  return r;
}

__attribute__((noinline)) int dense_switch(int selector) {
  switch (selector) {
    case 0:
      return 17;
    case 1:
      return 19;
    case 2:
      return 23;
    case 3:
      return 29;
    case 4:
      return 31;
    case 5:
      return 37;
    case 6:
      return 41;
    case 7:
      return 43;
    default:
      return 71;
  }
}

__attribute__((noinline)) int unroll_sum4(int *a) {
  int s = 0;
  for (int i = 0; i < 4; i++) {
    s += a[i];
  }
  return s;
}

__attribute__((noinline)) int vectorize_add8(void) {
  for (int i = 0; i < 8; i++) {
    vectorize_out[i] = vectorize_left[i] + vectorize_right[i];
  }
  return vectorize_out[0] + vectorize_out[7];
}

__attribute__((noinline)) int vectorize_add1(void) {
  for (int i = 0; i < 8; i++) {
    vectorize_out[i] = vectorize_left[i] + 1;
  }
  return vectorize_out[0] + vectorize_out[7];
}

__attribute__((noinline)) int slp_add4(void) {
  slp_out[0] = slp_left[0] + slp_right[0];
  slp_out[1] = slp_left[1] + slp_right[1];
  slp_out[2] = slp_left[2] + slp_right[2];
  slp_out[3] = slp_left[3] + slp_right[3];
  return slp_out[0] + slp_out[3];
}

__attribute__((noinline)) int slp_add1(void) {
  slp_out[0] = slp_left[0] + 1;
  slp_out[1] = slp_left[1] + 1;
  slp_out[2] = slp_left[2] + 1;
  slp_out[3] = slp_left[3] + 1;
  return slp_out[0] + slp_out[3];
}

__attribute__((noinline)) int combine_nested_add(int value) {
  return (value + 3) + 4;
}

__attribute__((noinline)) int combine_and_zero(int value) {
  return (value & 0) + (value | 0);
}

__attribute__((noinline)) unsigned udiv_const10(unsigned value) {
  return value / 10u;
}

__attribute__((noinline)) unsigned udiv_const7(unsigned value) {
  return value / 7u;
}

__attribute__((noinline)) int sdiv_const10(int value) {
  return value / 10;
}

__attribute__((noinline)) int induction_reload(int count) {
  int result = 0;
  for (int i = 0; i < count; ++i) {
    result += i;
  }
  return result;
}

__attribute__((noinline)) int induction_array_sum(int count) {
  int result = 0;
  for (int i = 0; i < count; ++i) {
    result += induction_values[i];
  }
  return result;
}

__attribute__((noinline)) int induction_array_store(int count) {
  for (int i = 0; i < count; ++i) {
    induction_output[i] = i * 3 + 1;
  }
  return induction_output[0] + induction_output[count - 1];
}

__attribute__((noinline)) int induction_reverse_sum(int count) {
  int result = 0;
  for (int i = count - 1; i >= 0; --i) {
    result = result * 10 + induction_values[i];
  }
  return result;
}

__attribute__((noinline)) int induction_nonunit_sum(int count) {
  int result = 0;
  for (int i = 0; i < count; i += 2) {
    result += induction_values[i];
  }
  return result;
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

__attribute__((noinline)) int checkpoint_order(int* pointer) {
  checkpoint_value = 31;
  __builtin_observable_checkpoint();
  return checkpoint_value + *pointer;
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

__attribute__((noinline)) int jump_thread_short_circuit(int a, int b,
                                                        int c, int d) {
  if ((a && (b & 4)) || (c && (d & 8))) {
    return 19;
  }
  return 7;
}

__attribute__((noinline)) int cross_block_store_and_inc_forward(
    MemoptField* f, int flag) {
  f->owed = 10;
  ++f->owed;
  if (flag) {
    f->pad = f->owed + 2;
  } else {
    f->pad = f->owed + 5;
  }
  return f->pad;
}

__attribute__((noinline)) void fast_tail_slow_mutate(MemoptParent* p) {
  p->child->owed += 3;
}

__attribute__((noinline)) int fast_tail_duplicate(MemoptParent* p, int slow) {
  int before = p->child->owed;
  if (slow) {
    fast_tail_slow_mutate(p);
  }
  int after = p->child->owed;
  p->flag = before + after;
  return p->flag;
}

// `if (cond) { goto label; ... }` is not a single goto.  The label can sit
// inside a later statement of the same compound, which Vim's xdiff does.
__attribute__((noinline)) int goto_into_following_loop(int flags, int n) {
  int i = 0;
  if (flags) {
    goto skip;
    while (i < n) {
    skip:
      i++;
    }
  }
  return i;
}

struct chained_assign_pair {
  long a;
  long b;
};

__attribute__((noinline)) int chained_struct_assignment(void) {
  struct chained_assign_pair cursor;
  struct chained_assign_pair pos;
  struct chained_assign_pair orig;
  cursor.a = 3;
  cursor.b = 4;
  orig = pos = cursor;
  pos.a = 9;
  if (orig.a != 3 || orig.b != 4 || pos.a != 9 || pos.b != 4) {
    return 1;
  }
  return 0;
}

__attribute__((noinline)) int assigned_pointer_index(const char *cmd) {
  const char *p = cmd;
  return (p = cmd + 1)[0] == 'x' && p[1] == 'y' ? 1 : 0;
}

__attribute__((noinline)) int rotated_while_ascii_upper(unsigned char *p) {
  unsigned char *p2 = p;
  int c;
  while ((c = *p2) != 0) {
    if (c >= 'a' && c <= 'z') {
      *p2 = (unsigned char)(c - ('a' - 'A'));
    }
    p2++;
  }
  return (int)(p2 - p);
}

static unsigned long preheader_hoist_bits[16];

__attribute__((noinline)) int preheader_hoist_step(int maxfd,
                                                   unsigned long *bits,
                                                   long *tvp,
                                                   int *retries) {
  if (*retries > 0) {
    (*retries)--;
    return -1;
  }
  long bonus = tvp != 0 ? tvp[0] + tvp[1] : 0;
  return maxfd + (int)(bits[0] & 0xffUL) + (int)bonus;
}

__attribute__((noinline)) int fallthrough_preheader_hoist(int fd, long wait_ms,
                                                          int retries) {
  long tv[2];
  long *tvp;
  if (wait_ms >= 0) {
    tv[0] = wait_ms / 1000;
    tv[1] = (wait_ms % 1000) * 1000;
    tvp = tv;
  } else {
    tvp = 0;
  }
retry:
  for (int i = 0; i < 16; i++) {
    preheader_hoist_bits[i] = 0;
  }
  if (fd >= 0 && fd < 1024) {
    preheader_hoist_bits[fd / 64] |= 1UL << (fd % 64);
  }
  int r = preheader_hoist_step(fd + 1, preheader_hoist_bits, tvp, &retries);
  if (r == -1) {
    goto retry;
  }
  return r;
}

static int sparse_unsigned_ioctl_switch(unsigned long long req) {
  switch (req) {
    case 0x5401ULL: return 1;
    case 0x5402ULL: return 2;
    case 0x5403ULL: return 3;
    case 0x5404ULL: return 4;
    case 0x5409ULL: return 5;
    case 0x540aULL: return 6;
    case 0x540bULL: return 7;
    case 0x540eULL: return 8;
    case 0x540fULL: return 9;
    case 0x5410ULL: return 10;
    case 0x5413ULL: return 11;
    case 0x5414ULL: return 12;
    case 0x541bULL: return 13;
    case 0x5422ULL: return 14;
    case 0x40045431ULL: return 15;
    case 0x80045430ULL: return 16;
    case 0x8000000000000001ULL: return 17;
    default: return -1;
  }
}

static int sparse_signed64_switch(long long v) {
  switch (v) {
    case -0x100000001LL: return 1;
    case -100LL: return 2;
    case -1LL: return 3;
    case 0LL: return 4;
    case 1LL: return 5;
    case 2LL: return 6;
    case 3LL: return 7;
    case 4LL: return 8;
    case 5LL: return 9;
    case 6LL: return 10;
    case 7LL: return 11;
    case 8LL: return 12;
    case 9LL: return 13;
    case 10LL: return 14;
    case 0x7fffffffLL: return 15;
    case 0x80045430LL: return 16;
    case 0x100000001LL: return 17;
    default: return -1;
  }
}

int main(void) {
  int result = 0;
  int checkpoint_input = 31;
  if (signed_arithmetic(-17) != 0) {
    result |= 1;
  }
  if (unsigned_arithmetic(17u) != 0) {
    result |= 2;
  }
  if (phi_loop(6) != 22) {
    result |= 4;
  }
  if (short_circuit_and_copy(1, 7) != 1 ||
      short_circuit_and_copy(0, 7) != 0) {
    result |= 8;
  }
  if (loop_with_call(3) != 6) {
    result |= 16;
  }
  if (volatile_value != 3 || dead_expression(5) != 5) {
    result |= 32;
  }
  if (licm_invariant(3, 4) != 136 || licm_invariant(3, 0) != 0 ||
      nested_licm(3) != 132) {
    result |= 64;
  }
  if (induction_reload(5) != 10) {
    result |= 128;
  }
  if (induction_array_sum(6) != 41 || induction_array_sum(0) != 0 ||
      induction_nonunit_sum(6) != 18) {
    result |= 64;
  }
  if (induction_array_store(4) != 11) {
    result |= 32;
  }
  if (induction_reverse_sum(4) != 7532 || induction_reverse_sum(0) != 0) {
    result |= 16;
  }
  memopt_global = 9;
  MemoptField field = {20, 0};
  MemoptParent parent = {3, &field};
  MemoptFlags flags = {{0}};
  if (store_forward_global() != 11 || load_cse_global() != 22 ||
      dead_store_global(13) != 13 || memopt_global != 13 ||
      dead_store_bitfields(&flags, 0) != 2 ||
      dead_store_bitfields(&flags, 0x80) != 0x80 ||
      load_cse_field(&field, 5) != 25 || load_cse_field(&field, 30) != 20 ||
      load_survive_child_call(&parent) != 6 ||
      combine_nested_add(5) != 12 || combine_and_zero(7) != 7 ||
      udiv_const10(100u) != 10u || udiv_const10(9u) != 0u ||
      udiv_const7(0xffffffffu) != (0xffffffffu / 7u) ||
      sdiv_const10(-17) != -1 || sdiv_const10(99) != 9 ||
      unroll_sum4(unroll_values) != 10 || vectorize_add8() != 23 ||
      vectorize_add1() != 11 || slp_add4() != 18 || slp_add1() != 7 ||
      sroa_point(3, 4) != 7 ||
      sroa_pair(5, 6) != 11 || sroa_named_return(7).x != 507 ||
      sroa_named_return(7).y != 7 || dense_switch(5) != 37 ||
      dense_switch(0) != 17 || dense_switch(11) != 71 ||
      gvn_volatile_divisions() != 0 || gvn_shared_mix(1) != gvn_shared_mix(1)) {
    result |= 8;
  } else if (checkpoint_order(&checkpoint_input) != 62) {
    result |= 8;
  }
  if (jump_thread_short_circuit(0, 4, 0, 8) != 7 ||
      jump_thread_short_circuit(1, 4, 0, 0) != 19 ||
      jump_thread_short_circuit(1, 2, 1, 8) != 19 ||
      jump_thread_short_circuit(1, 2, 1, 2) != 7) {
    result |= 64;
  }
  field.owed = 0;
  field.pad = 0;
  if (cross_block_store_and_inc_forward(&field, 1) != 13 ||
      cross_block_store_and_inc_forward(&field, 0) != 16) {
    result |= 64;
  }
  field.owed = 20;
  if (fast_tail_duplicate(&parent, 0) != 40 ||
      fast_tail_duplicate(&parent, 1) != 43 ||
      field.owed != 23) {
    result |= 64;
  }
  if (goto_into_following_loop(0, 3) != 0 ||
      goto_into_following_loop(1, 0) != 1 ||
      goto_into_following_loop(1, 1) != 1 ||
      goto_into_following_loop(1, 3) != 3) {
    result |= 16;
  }
  if (chained_struct_assignment() != 0) {
    result |= 32;
  }
  if (assigned_pointer_index("axyz") != 1 ||
      assigned_pointer_index("abc") != 0) {
    result |= 4;
  }
  unsigned char upper_buf[8] = "term";
  if (rotated_while_ascii_upper(upper_buf) != 4 ||
      upper_buf[0] != 'T' || upper_buf[1] != 'E' ||
      upper_buf[2] != 'R' || upper_buf[3] != 'M' || upper_buf[4] != 0) {
    result |= 2;
  }
  if (fallthrough_preheader_hoist(3, 1002, 1) != (4 + 8 + 1 + 2000) ||
      fallthrough_preheader_hoist(3, -1, 1) != (4 + 8)) {
    result |= 1;
  }
  if (sparse_unsigned_ioctl_switch(0x5401ULL) != 1 ||
      sparse_unsigned_ioctl_switch(0x540fULL) != 9 ||
      sparse_unsigned_ioctl_switch(0x40045431ULL) != 15 ||
      sparse_unsigned_ioctl_switch(0x80045430ULL) != 16 ||
      sparse_unsigned_ioctl_switch(0x8000000000000001ULL) != 17 ||
      sparse_unsigned_ioctl_switch(0x80045431ULL) != -1 ||
      sparse_signed64_switch(-0x100000001LL) != 1 ||
      sparse_signed64_switch(-1LL) != 3 ||
      sparse_signed64_switch(0x80045430LL) != 16 ||
      sparse_signed64_switch(0x100000001LL) != 17 ||
      sparse_signed64_switch(42LL) != -1) {
    result |= 128;
  }
  return result;
}
