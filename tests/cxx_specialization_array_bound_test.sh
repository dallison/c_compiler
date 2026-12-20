#!/bin/bash
set -euo pipefail

DAVECC="$1"
ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/cxx-spec-array.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

compile() {
  local name="$1"
  local source="$2"
  local src="$WORK/$name.cc"
  printf '%s\n' "$source" > "$src"
  "$ROOT/$DAVECC" -target aarch64 -std=c++26 -fsyntax-only "$src" \
      >"$WORK/$name.out" 2>&1
}

expect_ok() {
  local name="$1"
  local source="$2"
  if ! compile "$name" "$source"; then
    echo "$name: expected compilation success" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
}

# Block-scope deduced arrays are complete before later constant uses.
expect_ok local_constexpr '
void f() {
  static constexpr char k[] = "abc";
  static_assert(sizeof(k) == 4);
}
'

# An explicit function specialization has a concrete body. The empty
# template parameter list must not skip bound completion.
expect_ok specialization_constexpr '
template <class T>
void Get();
template <>
void Get<int>() {
  static constexpr char k[] = "abc";
  static_assert(sizeof(k) == 4);
}
'

expect_ok specialization_deduced '
template <class T>
void Get();
template <>
void Get<int>() {
  char k[] = "abc";
  static_assert(sizeof(k) == 4);
}
'

expect_ok specialization_string_view '
#include <string_view>
template <class T>
std::string_view Get();
template <>
inline std::string_view Get<int>() {
  static constexpr char k[] = "abc";
  return k;
}
std::string_view g() { return Get<int>(); }
'

# Primary templates still accept a deduced local array in the pattern.
expect_ok primary_template '
template <class T>
void Get() {
  static constexpr char k[] = "abc";
}
'

expect_ok file_scope '
static constexpr char k[] = "abc";
static_assert(sizeof(k) == 4);
'
