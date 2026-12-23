#!/bin/bash
# A non-void function whose only exits are returns must not be diagnosed as
# reaching its end when the remaining path is an infinite loop.  `while (1)`
# keeps a conditional branch in the CFG, and the untaken edge used to be
# treated as a path to the function exit.
set -uo pipefail

if [ "$#" -lt 1 ]; then
  echo "usage: $0 <davecc>" >&2
  exit 2
fi

davecc=$1
work=$(mktemp -d "${TMPDIR:-/tmp}/return_type_loop.XXXXXX")
trap 'rm -rf "$work"' EXIT

fail=0

compile() {
  local name=$1
  local expect=$2
  local src="$work/$name.c"
  local err="$work/$name.err"
  cat > "$src"
  set +e
  "$davecc" -nostdinc -Werror=return-type -c "$src" -o "$work/$name.o" 2>"$err"
  local status=$?
  set -e
  if [ "$expect" = accept ] && [ "$status" -eq 0 ]; then
    echo "PASS $name"
    return 0
  fi
  if [ "$expect" = reject ] && [ "$status" -ne 0 ] &&
     grep -q "Control reaches the end of non-void function" "$err"; then
    echo "PASS $name"
    return 0
  fi
  echo "FAIL $name (expected $expect, status $status)"
  cat "$err"
  fail=1
}

compile while_true accept <<'EOF'
int f(void) {
  while (1) {
    return 0;
  }
}
EOF

compile for_ever accept <<'EOF'
int f(void) {
  for (;;) {
    return 0;
  }
}
EOF

compile do_while_true accept <<'EOF'
int f(void) {
  do {
    return 0;
  } while (1);
}
EOF

compile while_true_no_return accept <<'EOF'
int f(void) {
  while (1) {
  }
}
EOF

compile while_false reject <<'EOF'
int f(void) {
  while (0) {
    return 0;
  }
}
EOF

compile falls_off reject <<'EOF'
int f(void) {
}
EOF

compile loop_can_exit reject <<'EOF'
int f(int x) {
  while (x) {
    return 0;
  }
}
EOF

compile break_out reject <<'EOF'
int f(int x) {
  while (1) {
    if (x) {
      break;
    }
    return 0;
  }
}
EOF

exit "$fail"
