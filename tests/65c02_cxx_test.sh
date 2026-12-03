#!/bin/bash
set -euo pipefail

if [[ $# -ne 5 ]]; then
  echo "usage: $0 davecc interpreter rom source ranges_math_test" >&2
  exit 2
fi

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
INTERPRETER="$ROOT/$2"
ROM="$ROOT/$3"
SOURCE="$ROOT/$4"
RANGES_MATH_TEST="$ROOT/$5"
WORK="${TEST_TMPDIR:-/tmp}/65c02-cxx"
mkdir -p "$WORK"

# The source dispatches through a secondary base and therefore requires a
# non-zero `this`-adjustor thunk. The driver must also infer static linkage for
# this static-only target.
"$DAVECC" -target 65c02 "$SOURCE" -o "$WORK/test.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/test.exe"
if grep -aq '__davecc_tls_' "$WORK/test.exe"; then
  echo "thread-local runtime linked into a threadless 65C02 program" >&2
  exit 1
fi
for symbol in AlignSize ExpandHeap InitFreeList TakeStartOfFreeBlock \
              exit_functions exit_lock; do
  if strings "$WORK/test.exe" | grep -x "$symbol" >/dev/null; then
    echo "internal runtime symbol exported: $symbol" >&2
    exit 1
  fi
done

cat >"$WORK/hello_iostream.cpp" <<'SRC'
#include <iostream>

int main() {
  for (int i = 0; i < 10; i++) {
    std::cout << "hello world" << std::endl;
  }
  return 0;
}
SRC

"$DAVECC" -target 65c02 "$WORK/hello_iostream.cpp" -o "$WORK/hello_iostream.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/hello_iostream.exe"

# resulta must return the referent address, not a load of the object.
# Otherwise use_facet / cout << int jump through a wild vptr.
cat >"$WORK/reference_return.cpp" <<'SRC'
int value = 42;
int& get_ref() { return value; }
int* pointer = &value;
int*& get_ptr_ref() { return pointer; }

int main() {
  if (get_ref() != 42) {
    return 1;
  }
  if (get_ptr_ref() != &value) {
    return 2;
  }
  return 0;
}
SRC

"$DAVECC" -target 65c02 "$WORK/reference_return.cpp" -o "$WORK/reference_return.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/reference_return.exe"

# A named local class reference must keep the storea that binds it, or a
# later virtual call reads an uninitialized register.
cat >"$WORK/named_ref_virtual.cpp" <<'SRC'
struct Base {
  virtual int f() const { return 1; }
};
struct Derived : Base {
  int f() const override { return 7; }
};

int main() {
  Derived derived;
  Base& ref = derived;
  if (ref.f() != 7) {
    return 1;
  }
  const Base& cref = derived;
  if (cref.f() != 7) {
    return 2;
  }
  return 0;
}
SRC

"$DAVECC" -target 65c02 "$WORK/named_ref_virtual.cpp" -o "$WORK/named_ref_virtual.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/named_ref_virtual.exe"

cat >"$WORK/cout_int.cpp" <<'SRC'
#include <iostream>

int main() {
  std::cout << 42 << '\n';
  return 0;
}
SRC

"$DAVECC" -target 65c02 "$WORK/cout_int.cpp" -o "$WORK/cout_int.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/cout_int.exe"

cat >"$WORK/atoi_vector.cpp" <<'SRC'
#include <cstdlib>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>

int main() {
  if (atoi("5") != 5) {
    return 1;
  }
  if (!((unsigned char)'5' <= (unsigned char)'9') ||
      ((unsigned char)'9' <= (unsigned char)'5') || !(-1 <= 0) || (1 <= 0)) {
    return 2;
  }
  std::vector<std::string> values;
  for (int i = 0; i < 10; i++) {
    values.push_back("hello world " + std::to_string(i));
  }
  for (size_t i = 0; i < values.size(); i++) {
    std::cout << values[i] << std::endl;
  }
  _Exit(0);
}
SRC

"$DAVECC" -target 65c02 "$WORK/atoi_vector.cpp" -o "$WORK/atoi_vector.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/atoi_vector.exe"

cat >"$WORK/map_stream.cpp" <<'SRC'
#include <iostream>
#include <map>
#include <string>

int main() {
  std::map<std::string, int> values;
  auto it = values.begin();
  std::cout << it->second << std::endl;
}
SRC

# The nested operator-> call and member load route the loaded value into a
# forward temporary. Verify that 65C02 lowering handles that destination.
"$DAVECC" -target 65c02 -S "$WORK/map_stream.cpp" -o "$WORK/map_stream.s"
if grep -q 'bad_exception' "$WORK/map_stream.s"; then
  echo "unused std::bad_exception RTTI/vtable emitted for <map>" >&2
  exit 1
fi

cat >"$WORK/init_array_alignment.cpp" <<'SRC'
unsigned char marker = 1;

struct Initializer {
  Initializer() { marker = 7; }
};

Initializer initializer;

int main() {
  return marker == 7 ? 0 : 1;
}
SRC

# Keep an odd-sized .data payload before the pointer-aligned .init_array.  Both
# the section virtual address and PT_LOAD file span must include the padding.
"$DAVECC" -target 65c02 "$WORK/init_array_alignment.cpp" \
  -o "$WORK/init_array_alignment.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/init_array_alignment.exe"

cat >"$WORK/aggregate_reference_frame.cpp" <<'SRC'
#include <map>
#include <ranges>
#include <vector>

int main() {
  std::vector<double> values;
  std::map<int, double> by_key;
  std::ranges::iota_view<int, int> source(0, 13);
  std::ranges::iota_view<int, int> target;
  target = static_cast<std::ranges::iota_view<int, int>&&>(source);
  if (target.begin() == target.end() || *target.begin() != 0) {
    return 1;
  }
  return values.empty() && by_key.empty() ? 0 : 2;
}
SRC

# References occupy pointer-sized frame slots even when their aggregate
# referents have a different size.
"$DAVECC" -target 65c02 -O2 "$WORK/aggregate_reference_frame.cpp" \
  -o "$WORK/aggregate_reference_frame.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/aggregate_reference_frame.exe"

cat >"$WORK/aggregate_reference_load.cpp" <<'SRC'
#include <vector>

// Points into itself, so a relocation that reads the wrong source shows up as
// a wrong payload rather than as a wrong pointer.
struct Holder {
  char buf[8];
  char* data;
  unsigned size;
  Holder(char c) { data = buf; buf[0] = c; size = 1; }
  Holder(Holder&& other) {
    data = buf;
    size = other.size;
    buf[0] = other.buf[0];
  }
  Holder(const Holder& other) {
    data = buf;
    size = other.size;
    buf[0] = other.buf[0];
  }
  Holder& operator=(const Holder&) = default;
};

int main() {
  std::vector<Holder> values;
  values.push_back(Holder('x'));
  values.push_back(Holder('y'));  // Reallocates, relocating the first element.
  if (values.size() != 2) return 1;
  if (values[0].data != values[0].buf) return 2;
  if (values[0].size != 1 || values[0].buf[0] != 'x') return 3;
  if (values[1].size != 1 || values[1].buf[0] != 'y') return 4;
  return 0;
}
SRC

# Reading a reference whose referent is an aggregate must load the pointer the
# reference holds.  Taking the address of the reference's own slot instead fed
# vector's relocation a stack cell as the element to move from.
"$DAVECC" -target 65c02 -O2 "$WORK/aggregate_reference_load.cpp" \
  -o "$WORK/aggregate_reference_load.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/aggregate_reference_load.exe"

cat >"$WORK/transform_pipe_return.cpp" <<'SRC'
#include <map>
#include <ranges>
#include <vector>

int main() {
  std::vector<double> values;
  std::map<int, double> by_key;
  auto samples = std::views::iota(0, 13) |
                 std::views::transform([](int step) { return step * 15; });
  int count = 0;
  int sum = 0;
  for (int value : samples) {
    ++count;
    sum += value;
  }
  if (!values.empty() || !by_key.empty()) return 1;
  return count == 13 && sum == 1170 ? 0 : 2;
}
SRC

# Keep the transform view's concrete return type through the pipe operator;
# auto deduction previously produced a view whose copied base had a zero bound.
"$DAVECC" -target 65c02 -O2 "$WORK/transform_pipe_return.cpp" \
  -o "$WORK/transform_pipe_return.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/transform_pipe_return.exe"

# Run the same ranges and floating-point regression used by every other
# executable backend.
"$DAVECC" -target 65c02 -O2 "$RANGES_MATH_TEST" \
  -o "$WORK/ranges_math.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/ranges_math.exe"

cat >"$WORK/printf_local_labels.cpp" <<'SRC'
#include <cstdio>

int main() {
  std::printf("%d", 1);
  std::printf("%zu", sizeof(int));
  std::printf("%f", 0.5);
  return 0;
}
SRC

# Specialized printf archive members contain identically named internal
# control-flow labels. Those labels must remain local to each object.
"$DAVECC" -target 65c02 -O2 "$WORK/printf_local_labels.cpp" \
  -o "$WORK/printf_local_labels.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/printf_local_labels.exe"

cat >"$WORK/class_by_invisible_reference.cpp" <<'SRC'
int ctor, dtor;

// A class with a non-trivial copy is declared by value but passed as the
// address of a copy, so the caller and callee must agree that it travels as a
// pointer: in a register, ahead of the scalars that follow it.
struct Small {
  int value;
  Small(int v) : value(v) { ++ctor; }
  Small(const Small& other) : value(other.value) { ++ctor; }
  ~Small() { ++dtor; }
};

struct Big {
  int a, b, c;
  Big(int x) : a(x), b(x + 1), c(x + 2) { ++ctor; }
  Big(const Big& other) : a(other.a), b(other.b), c(other.c) { ++ctor; }
  ~Big() { ++dtor; }
};

struct Plain {
  int x, y;
};

int take_small(Small s) { return s.value; }

long mix(char c, Big big, long l, Plain p, int i) {
  return c + big.a + big.b * 2 + big.c * 3 + l + p.x + p.y * 2 + i;
}

int main() {
  if (take_small(Small(7)) != 7) return 1;
  Plain p = {5, 6};
  // 1 + 10 + 22 + 36 + 100 + 5 + 12 + 7
  if (mix(1, Big(10), 100L, p, 7) != 193) return 2;
  return ctor == dtor ? 0 : 3;
}
SRC

# Declared parameter types alone say "struct" for these, which would put them on
# the stack while the callee reads a register.
"$DAVECC" -target 65c02 -O2 "$WORK/class_by_invisible_reference.cpp" \
  -o "$WORK/class_by_invisible_reference.exe"
"$INTERPRETER" -rom "$ROM" "$WORK/class_by_invisible_reference.exe"

cat >"$WORK/array_plus_global_index.cpp" <<'SRC'
static unsigned char pool[96];
static unsigned used;
static int ints[8];
static int slot;

__attribute__((noinline)) void* grab(unsigned n) {
  void* p = pool + used;
  used += n;
  return p;
}

int main() {
  used = 3;
  if (grab(4) != pool + 3 || used != 7) return 1;
  if (grab(2) != pool + 7 || used != 9) return 2;
  slot = 5;
  return (ints + slot == &ints[5] && slot + ints == &ints[5]) ? 0 : 3;
}
SRC

# `array + variable` scales by 1 and used to type the variable's value as the
# array, which the 6502 backend then read as an address.
for opt in -O0 -O2; do
  "$DAVECC" -target 65c02 $opt "$WORK/array_plus_global_index.cpp" \
    -o "$WORK/array_plus_global_index.exe"
  "$INTERPRETER" -rom "$ROM" "$WORK/array_plus_global_index.exe"
done

cat >"$WORK/pinned_params.cpp" <<'SRC'
__attribute__((noinline)) int add(int a, int b) { return a + b; }
__attribute__((noinline)) int leaf(int a, int b, unsigned char c) {
  return a * 2 + b + c;
}
// The parameter is read after a call, so it cannot stay in its register.
__attribute__((noinline)) int after_call(int a, int b) {
  int t = add(b, 1);
  return t + a + b;
}
// The loop's back edge returns to the first block after the call.
__attribute__((noinline)) int loop(int n, int step) {
  int sum = 0;
  while (n > 0) {
    sum = add(sum, step);
    n--;
  }
  return sum + n;
}
// Everything is used before the call.
__attribute__((noinline)) int before_call(int a, int b) {
  int x = a * 3 + b;
  return add(x, x);
}
__attribute__((noinline)) long wide(long a, int b, long c) {
  return a + b + c + after_call(b, 2);
}

int main() {
  if (leaf(3, 4, 5) != 15) return 1;
  if (after_call(10, 20) != 10 + 20 + 21) return 2;
  if (loop(5, 7) != 35) return 3;
  if (before_call(2, 1) != 14) return 4;
  return wide(100000L, 3, 7L) == 100018L ? 0 : 5;
}
SRC

# Parameters stay in their argument registers only while nothing overwrites them.
for opt in -O0 -O1 -O2 -Os; do
  "$DAVECC" -target 65c02 $opt "$WORK/pinned_params.cpp" \
    -o "$WORK/pinned_params.exe"
  "$INTERPRETER" -rom "$ROM" "$WORK/pinned_params.exe"
done

cat >"$WORK/setarg_hint.cpp" <<'SRC'
__attribute__((noinline)) int sub(int a, int b) { return a - b; }
__attribute__((noinline)) long mix(long a, int b, unsigned char c, int d) {
  return a * 100 + b * 10 + c - d;
}
// The arguments are computed in an order different from their registers, with
// values that stay live across the call.
__attribute__((noinline)) int swapped(int x, int y) {
  int r = sub(x + 1, y ^ 0x55);
  return r + x + y;
}
__attribute__((noinline)) long wide_args(int x, int y, unsigned char z) {
  long r = mix(x + 7L, y * 2, z + 1, x - y);
  return r + x + y + z;
}

int main() {
  if (swapped(10, 3) != (11 - (3 ^ 0x55)) + 13) return 1;
  if (wide_args(4, 2, 5) != 1100L + 40 + 6 - 2 + 11) return 2;
  return 0;
}
SRC

# A value computed straight into the register a call takes it in must still
# survive the other arguments being set.
for opt in -O0 -O1 -O2 -Os; do
  "$DAVECC" -target 65c02 $opt "$WORK/setarg_hint.cpp" -o "$WORK/setarg_hint.exe"
  "$INTERPRETER" -rom "$ROM" "$WORK/setarg_hint.exe"
done
