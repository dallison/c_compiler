#!/usr/bin/env bash
# A GNU version script keeps every semicolon-terminated pattern in a
# global: or local: list.  Stopping at the first semicolon hid ALSA
# internals such as _snd_safe_strtol_base.
set -euo pipefail

ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
DAVECC="$ROOT/$1"
export DAVECC_INCLUDE_DIR="$ROOT/libc/include"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/gnu-version-script.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

fail() {
  echo "gnu_version_script_test: $*" >&2
  exit 1
}

cat >"$WORK/t.c" <<'SRC'
extern int dependency(void);
extern void profiler(void);
#pragma weak profiler
void snd_trace(void) { if (profiler) profiler(); }
int snd_foo(void) { return dependency(); }
int _snd_pcm_plug_open(void) { return 2; }
int _snd_safe_strtol_base(void) { return 3; }
int hidden_local(void) { return 4; }
int snd_later(void) { return 5; }
SRC

cat >"$WORK/v.map" <<'SRC'
ALSA_0.9 {
  global:
    snd_*;
    _snd_*_open;
  local:
    *;
};
ALSA_1.2.6 {
  global:
    _snd_safe_strto*;
} ALSA_0.9;
ALSA_1.2.9 {
  global:
    snd_later;
} ALSA_1.2.6;
SRC

# A node that ends with `}PARENT;` must not stop the parser.  Later
# global lists, including the ALSA_1.2.6 internals, still apply.


echo 'int dependency(void) { return 1; }' >"$WORK/dep.c"
"$DAVECC" -target aarch64-unknown-daveos-davecc -shared -fPIC \
  "$WORK/dep.c" -o "$WORK/libdep.so" || fail "dependency build failed"
"$DAVECC" -target aarch64-unknown-daveos-davecc -fPIC -c -o "$WORK/t.o" \
  "$WORK/t.c" || fail "compile failed"
"$DAVECC" -target aarch64-unknown-daveos-davecc -shared -fPIC "$WORK/t.o" \
  -L"$WORK" -ldep -Wl,--version-script="$WORK/v.map" -o "$WORK/t.so" || fail "link failed"

syms="$(nm -D "$WORK/t.so" 2>/dev/null || nm "$WORK/t.so")"
echo "$syms" | grep -q ' U dependency$' || fail "local: * hid an import"
echo "$syms" | grep -q ' w profiler$' || fail "optional import is not weak"
echo "$syms" | grep -q ' snd_foo$' || fail "snd_foo was not exported"
echo "$syms" | grep -q ' _snd_pcm_plug_open$' ||
  fail "_snd_pcm_plug_open was not exported"
echo "$syms" | grep -q ' _snd_safe_strtol_base$' ||
  fail "_snd_safe_strtol_base was not exported"
echo "$syms" | grep -q ' snd_later$' || fail "snd_later was not exported"
if echo "$syms" | grep -q ' hidden_local$'; then
  fail "hidden_local was exported"
fi

echo TEST_OK
