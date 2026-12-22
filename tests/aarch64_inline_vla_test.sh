#!/usr/bin/env bash
# Inlining a VLA must keep the bound expression. The bound lives on the type,
# not in the statement tree, so a clone that only remaps statements leaves it
# naming the callee's formal. Codegen then reads that formal as the caller's
# first argument and allocates a pointer-sized stack frame.
set -euo pipefail

DAVECC=${1:?davecc}

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat >"$tmp/vla.c" <<'EOF'
static void hash_prefix(unsigned char *out, int b, const unsigned char *in,
                         int inlen) {
  unsigned char x[inlen + 1];
  int i;
  x[0] = (unsigned char)b;
  for (i = 0; i < inlen; ++i) x[i + 1] = in[i];
  out[0] = x[0];
  out[1] = x[inlen];
}
int keypair(unsigned char *pk, unsigned char *sk) {
  hash_prefix(sk, 4, pk, 1158);
  return pk[0];
}
EOF

"$DAVECC" -target aarch64 -O2 -S "$tmp/vla.c" -o "$tmp/vla.s"

# 1158 + 1, the inlined VLA length. The broken compiler used the pk pointer.
if ! grep -E 'movz[[:space:]]+w[0-9]+,[[:space:]]+#0x487' "$tmp/vla.s" >/dev/null; then
  echo "inlined VLA did not allocate the constant 0x487 bytes:" >&2
  cat "$tmp/vla.s" >&2
  exit 1
fi

echo ok
