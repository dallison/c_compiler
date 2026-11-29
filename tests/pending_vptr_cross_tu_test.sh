#!/bin/sh
# Regression: deferred __vptr initializer queue entries must not survive
# across CompileTranslationUnit.  Before SyntaxReleasePendingVPtrInitializers,
# an unflushed PendingVPtrInit held Struct*/TypeRecord* into the previous TU's
# arenas; a later TU that reused the same Struct* address could match that
# dangling owner in SyntaxFlushPendingVPtrInitializers and UAF.
set -eu

root="${TEST_SRCDIR:-$(pwd)}/${TEST_WORKSPACE:-}"
davecc="$root/$1"
work="$(mktemp -d "${TMPDIR:-/tmp}/pending-vptr-cross-tu.XXXXXX")"
trap 'rm -rf "$work"' EXIT

# Inline ctors on polymorphic classes queue pending __vptr stores until
# vtables are registered (and nested classes keep enclosing entries alive
# across the inner flush).
cat >"$work/a.cpp" <<'EOF'
struct ABase {
  virtual void f();
  ABase() {}
};
void ABase::f() {}

struct ADerived : ABase {
  struct Nested {
    virtual void g();
    Nested() {}
  };
  virtual void h();
  ADerived() {}
};
void ADerived::Nested::g() {}
void ADerived::h() {}

int use_a() {
  ADerived d;
  ADerived::Nested n;
  return 0;
}
EOF

cat >"$work/b.cpp" <<'EOF'
struct BBase {
  virtual void f();
  BBase() {}
};
void BBase::f() {}

struct BDerived : BBase {
  struct Nested {
    virtual void g();
    Nested() {}
  };
  virtual void h();
  BDerived() {}
};
void BDerived::Nested::g() {}
void BDerived::h() {}

int use_b() {
  BDerived d;
  BDerived::Nested n;
  return 0;
}
EOF

cat >"$work/main.cpp" <<'EOF'
int use_a();
int use_b();
int main() { return use_a() + use_b(); }
EOF

# Multi-TU compile in one driver invocation.  -fsyntax-only avoids the
# linker; we only need the frontend not to UAF.  Repeat: the bug depended
# on Struct* address reuse across TUs.
i=0
while [ "$i" -lt 8 ]; do
  i=$((i + 1))
  "$davecc" -std=c++20 -O0 -nostdinc -fsyntax-only \
    "$work/a.cpp" "$work/b.cpp" "$work/main.cpp"
done
