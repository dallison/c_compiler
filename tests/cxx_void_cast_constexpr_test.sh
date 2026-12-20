#!/bin/bash
set -euo pipefail

DAVECC="$1"
ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/cxx-void-cast.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

compile() {
  local name="$1"
  local std="$2"
  local source="$3"
  local src="$WORK/$name.cc"
  printf '%s\n' "$source" > "$src"
  "$ROOT/$DAVECC" -target aarch64 -std="$std" -fsyntax-only "$src" \
      >"$WORK/$name.out" 2>&1
}

expect_ok() {
  local name="$1"
  local std="$2"
  local source="$3"
  if ! compile "$name" "$std" "$source"; then
    echo "$name: expected compilation success" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
}

expect_fail() {
  local name="$1"
  local std="$2"
  local pattern="$3"
  local source="$4"
  if compile "$name" "$std" "$source"; then
    echo "$name: expected compilation failure" >&2
    exit 1
  fi
  if ! grep -Fq "$pattern" "$WORK/$name.out"; then
    echo "$name: missing expected diagnostic: $pattern" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
}

# C++ static initialization may convert a constant address through void*.
expect_ok static_void_cast c++17 '
static int x = 1;
static int *p = (int *)(void *)&x;
static int *n = (int *)((void *)0);
int main() { return p == 0 || n != 0; }
'

# Before C++26, that conversion is not a core constant expression.
expect_fail cxx17_constexpr_void_cast c++17 \
    "constexpr conversion from void pointer requires an object of similar type" '
constexpr int x = 1;
constexpr int *p = (int *)(void *)&x;
int main() { return *p - 1; }
'

expect_fail cxx17_constexpr_null_void_cast c++17 \
    "constexpr conversion from void pointer requires an object of similar type" '
constexpr int *p = (int *)((void *)0);
int main() { return p != 0; }
'

# C++26 allows the conversion for a null pointer and for a similar object type.
expect_ok cxx26_similar_and_null c++26 '
constexpr int x = 1;
constexpr const int *p = (const int *)(const void *)&x;
constexpr int *n = (int *)(void *)0;
static_assert(p == &x);
static_assert(n == nullptr);
int main() { return *p - 1; }
'

expect_fail cxx26_dissimilar c++26 \
    "constexpr conversion from void pointer requires an object of similar type" '
constexpr int x = 1;
constexpr double *p = (double *)(void *)&x;
int main() { return p != 0; }
'

# A constexpr function is a core constant expression context too.
expect_fail cxx17_constexpr_function c++17 \
    "constexpr conversion from void pointer requires an object of similar type" '
constexpr int *cast_void(void *p) { return (int *)p; }
constexpr int x = 1;
constexpr int *p = cast_void((void *)&x);
int main() { return p == 0; }
'
