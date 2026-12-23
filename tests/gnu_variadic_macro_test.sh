#!/bin/bash
# GNU named variadic macros, comma deletion before an empty ## operand, and
# -E spelling of a string literal that follows a number.
set -uo pipefail

if [ "$#" -lt 1 ]; then
  echo "usage: $0 <davecc>" >&2
  exit 2
fi

davecc=$1
work=$(mktemp -d "${TMPDIR:-/tmp}/gnu_variadic_macro.XXXXXX")
trap 'rm -rf "$work"' EXIT

fail=0

expect_contains() {
  local name=$1
  local haystack=$2
  local needle=$3
  if [[ "$haystack" == *"$needle"* ]]; then
    echo "PASS $name"
  else
    echo "FAIL $name"
    echo "expected to find: $needle"
    echo "output:"
    echo "$haystack"
    fail=1
  fi
}

expect_absent() {
  local name=$1
  local haystack=$2
  local needle=$3
  if [[ "$haystack" == *"$needle"* ]]; then
    echo "FAIL $name"
    echo "did not expect: $needle"
    echo "output:"
    echo "$haystack"
    fail=1
  else
    echo "PASS $name"
  fi
}

cat > "$work/literal.c" << 'EOF'
0
"hi"
'x'
EOF
literal_out=$("$davecc" -nostdinc -E "$work/literal.c")
expect_contains literal_string "$literal_out" '"hi"'
expect_contains literal_char "$literal_out" "'x'"
expect_absent literal_not_number "$literal_out" $'\n0\n0'

cat > "$work/named.c" << 'EOF'
#define SNDMSG(args...) snd_err_msg(__FILE__, __LINE__, __func__, 0, ##args)
void snd_err_msg(const char *file, int line, const char *func, int err, const char *fmt, ...);
void g(void) {
  SNDMSG("Cannot open the associated CTL");
  SNDMSG("x %d", 1);
  SNDMSG();
}
EOF
named_out=$("$davecc" -nostdinc -E "$work/named.c")
expect_contains named_string "$named_out" '"Cannot open the associated CTL"'
expect_contains named_format "$named_out" '"x %d"'
expect_absent named_empty_comma "$named_out" '0 , )'
expect_absent named_stale_number "$named_out" '0 , 0'

cat > "$work/va.c" << 'EOF'
#define F(...) f(0, ##__VA_ARGS__)
void f(int, ...);
void g(void) { F(); F(1); F("hi"); }
EOF
va_out=$("$davecc" -nostdinc -E "$work/va.c")
expect_contains va_empty "$va_out" 'f(0)'
expect_contains va_one "$va_out" 'f(0,1)'
expect_contains va_string "$va_out" 'f(0,"hi")'

# Non-empty `, ## __VA_ARGS__` must keep the comma as a separator so a
# following macro call sees distinct arguments (wasm3's M3_OPER uses this).
cat > "$work/va_argsplit.c" << 'EOF'
#define SHOW(a, b, c, d) a | b | c | d
#define F(...) SHOW(_r0, 1, 2, ##__VA_ARGS__)
F(==)
#define NAMED(a, args...) SHOW(a, 1, 2, ##args)
NAMED(_r0, ==)
EOF
split_out=$("$davecc" -nostdinc -E "$work/va_argsplit.c")
expect_contains va_split "$split_out" '_r0|1|2| =='
expect_absent va_split_joined "$split_out" '2,=='
expect_contains named_split "$split_out" '_r0|1|2| =='

# `, ## args` must not rescan the substituted argument as macro parameters.
# ALSA `tplg_log(..., va->type)` uses a parameter named `type`.
cat > "$work/va_member.c" << 'EOF'
#define LOG(type, args...) log(type, ##args)
LOG('A', va->type)
EOF
member_out=$("$davecc" -nostdinc -E "$work/va_member.c")
expect_contains va_member "$member_out" "va->type"
expect_absent va_member_param "$member_out" "va->'A'"

cat > "$work/gnucond.c" << 'EOF'
const char *pick(const char *dir) {
  return dir ?: "";
}
EOF
if "$davecc" -nostdinc -c "$work/gnucond.c" -o "$work/gnucond.o" 2>"$work/gnucond.err"; then
  echo "PASS gnu_omitted_conditional"
else
  echo "FAIL gnu_omitted_conditional"
  cat "$work/gnucond.err"
  fail=1
fi

exit "$fail"
