#!/bin/bash
set -euo pipefail

DAVECC="$1"
ROOT="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
WORK="$(mktemp -d "${TEST_TMPDIR:-/tmp}/c-char-array-string.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

compile_asm() {
  local name="$1"
  local source="$2"
  local src="$WORK/$name.c"
  printf '%s\n' "$source" > "$src"
  if ! "$ROOT/$DAVECC" -target aarch64 -std=c11 -S "$src" -o "$WORK/$name.s" \
      >"$WORK/$name.out" 2>&1; then
    echo "$name: expected compilation success" >&2
    sed 's/^/  /' "$WORK/$name.out" >&2
    exit 1
  fi
}

# Collect the .byte values emitted for one object, stopping at the next label.
object_bytes() {
  local asm="$1"
  local symbol="$2"
  awk -v symbol="$symbol" '
    $0 == symbol ":" { in_obj = 1; next }
    in_obj && $0 ~ /^[A-Za-z_.$][A-Za-z0-9_.$]*:/ { exit }
    in_obj && $0 ~ /^\t\.byte / {
      line = $0
      sub(/^\t\.byte /, "", line)
      sub(/\t.*$/, "", line)
      n = split(line, parts, /,/)
      for (i = 1; i <= n; i++) {
        gsub(/ /, "", parts[i])
        printf "%s", parts[i]
      }
    }
    in_obj && $0 ~ /^\t\.space / {
      count = $2
      for (i = 0; i < count; i++) printf "0x00"
    }
  ' "$asm"
}

expect_bytes() {
  local name="$1"
  local symbol="$2"
  local expected="$3"
  local got
  got="$(object_bytes "$WORK/$name.s" "$symbol")"
  if [[ "$got" != "$expected" ]]; then
    echo "$name: $symbol bytes were '$got', expected '$expected'" >&2
    sed 's/^/  /' "$WORK/$name.s" >&2
    exit 1
  fi
}

expect_size() {
  local name="$1"
  local symbol="$2"
  local expected="$3"
  if ! grep -q "\.size[[:space:]]*$symbol, $expected" "$WORK/$name.s"; then
    echo "$name: $symbol size is not $expected" >&2
    sed 's/^/  /' "$WORK/$name.s" >&2
    exit 1
  fi
}

# C drops the terminating NUL when the literal exactly fills the array.
compile_asm exact_fit '
char finished[8] = "finished";
char derived[7] = "derived";
char abc[3] = "abc";
'
expect_size exact_fit finished 8
expect_size exact_fit derived 7
expect_size exact_fit abc 3
expect_bytes exact_fit finished '0x660x690x6e0x690x730x680x650x64'
expect_bytes exact_fit derived '0x640x650x720x690x760x650x64'
expect_bytes exact_fit abc '0x610x620x63'

# A longer array keeps the NUL and zero-fills the rest.
compile_asm room_for_nul '
char padded[5] = "abc";
char deduced[] = "abc";
'
expect_size room_for_nul padded 5
expect_size room_for_nul deduced 4
expect_bytes room_for_nul padded '0x610x620x630x000x00'
expect_bytes room_for_nul deduced '0x610x620x630x00'

# Adjacent exact-fit members must stay packed.  TLS 1.3 labels use this form.
compile_asm packed_labels '
struct Labels {
  unsigned char finished[8];
  unsigned char derived[7];
  unsigned char traffic[12];
  unsigned char prefix[6];
} labels = {
  "finished",
  "derived",
  "c hs traffic",
  "tls13 ",
};
'
expect_size packed_labels labels 33
expect_bytes packed_labels labels \
  '0x660x690x6e0x690x730x680x650x640x640x650x720x690x760x650x640x630x200x680x730x200x740x720x610x660x660x690x630x740x6c0x730x310x330x20'

# A literal longer than the array plus the optional NUL is still rejected.
src="$WORK/too_long.c"
printf '%s\n' 'char too_long[2] = "abc";' > "$src"
if "$ROOT/$DAVECC" -target aarch64 -std=c11 -fsyntax-only "$src" \
    >"$WORK/too_long.out" 2>&1; then
  echo "too_long: expected compilation failure" >&2
  exit 1
fi

echo "c_char_array_string_init_test: ok"
