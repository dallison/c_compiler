# AdAstra on DaveCC — handoff

Goal: build AdAstra (`~/adastra`, https://github.com/dallison/adastra) with DaveCC as the DaveOS userland process launcher, then boot it under QEMU. Not done. Sources are still compiled one file at a time. Nothing is linked, installed on a rootfs, or launched.

This file lives in `~/c_compiler` on purpose. DaveOS edits, when they start, go in the `adastra` worktree, not the main `~/daveos` checkout.

## Rules that already burned us

- A DaveCC bug (rejected valid program, wrong codegen, crash, missing language or library feature the program is written to use) is fixed in this repo. Do not rewrite AdAstra, protobuf, abseil, `~/co`, `~/cpp_toolbelt`, or `~/retro` to dodge it. No extra casts, `volatile`, copies, split functions, dropped C++26, weakened tests, or a vendored DaveCC.
- DaveOS kernel bugs stay in DaveOS. This task is userland only. Do not touch `kernel/userimg.cc` or any other kernel file. Ship binaries through the rootfs (`//:rootfs_img`, `//user/bin:elfs`).
- DaveOS edits go in the worktree on branch `adastra` (`/Users/dallison/worktrees/daveos-adastra` on this machine). The main checkout `/Users/dallison/daveos` is clean and is not the place to edit.
- Rebuild the compiler with `bazel build //:davecc` from `~/c_compiler`. Do not run `make` here. Then:

  ```sh
  codesign --force --sign - bazel-bin/davecc
  ```

  `bin/davecc` is a wrapper script that runs `bazel-bin/davecc` via `davecc-common.sh`. Do not `cp` over `bin/davecc`. An ad-hoc-signed Mach-O copied without re-sign dies later with `cs_invalid_page` / exit 137. Always re-sign `bazel-bin/davecc` after every rebuild.
- QEMU boot wait is 10 seconds (`make run`, `make smoke`, or `qemu-system-aarch64 -kernel …`). Stop sooner when the serial log shows the boot finished. A longer wait is only for a named reason. After 10 seconds with no such reason, the boot failed. Do not leave QEMU up and poll.
- Do not revert pre-existing dirty files that are unrelated to AdAstra (`BUILD.bazel`, aarch64 assembler/disassembler, `elfdump`, `tests/asm_disasm_sweep_test.sh`, etc.). Those include `dc`/`sys` mnemonic work from another agent. Do not commit them as part of this work unless asked.
- Do not commit unless asked.
- Temporary `fprintf` DBG for names like `"socket"` / `"f"` was used and **removed**. Do not leave new DBG in the tree.

## What was committed earlier

On `master` in this repo:

- `33930118` — friend attrs, ctor attrs, variable-template specialization, `decltype` of inherited members, `linux/version.h`, DaveOS host triple selection.
- `54ab1c72` — uncommitted DaveOS driver / libc / C++ frontend land.
- `a6825930` — “DaveCC: fix C++ bugs blocking the AdAstra build” (tests 1060–1071). Last sweep after that was about `pass=39 fail=5`.

Protobuf / abseil compile largely works now. The remaining failures are real DaveCC bugs in templates, CTAD, and overload resolution — not missing includes of the old protobuf era.

## Uncommitted AdAstra-related fixes already in the working tree

Keep these. Rebuild and re-sign before trusting results.

### 1. CRTP / `enable_shared_from_this` init-captures — fixed

**Symptom:** `[v = this->f()]` or `[client = this->shared_from_this()]` inside a class-template member failed with `No matching overload` / `Derived* → Base*` or left dependent calls. Statement form `this->f();` worked. Non-CRTP init-capture worked.

**Cause:** `AddLambdaCaptureFields` eagerly `AnalyzeExpression`’d the init-capture. `this->f()` returns a concrete type (`int` / `shared_ptr<…>`), so the field was not marked `auto`. The call locked onto the **pattern** base (`Base` / `enable_shared_from_this` pattern) instead of the specialization. On instantiation the receiver became `Derived<int>*` while the callee’s `this` stayed primary `Base*`.

**Fix:** `c_compiler/frontend/syntax/expr_parser_lambda.c` — when the enclosing class is a class-template pattern (`is_template` / `defining_template_scope_count`), skip analyzing the initializer and keep the capture field as `auto` so each instantiation rebinds it.

Also present (keep): `ReceiverBaseMatchingTemplatePattern` in `expr_semantics_call.c` so `ConvertReceiverToFunctionBase` can remap a pattern `this` to the specialized base that the receiver actually inherits.

**Repro (passes with current tree):** `/tmp/dep_call17.cc`, `/tmp/dep_call17b.cc`.

### 2. Materialize before overloaded `operator->` — partial / keep

In `expr_semantics_member.c` `PrepareMemberReferenceReceiver`, class-template materialization was moved **before** the overloaded `operator->` loop (and after each hop). That is correct for primary+args cases, but it does **not** fix the current CTAD bug: the type never gets `template_arguments` at all (see below).

## Current blocker (fix this next)

### CTAD of a class template inside a function / member template

**Symptom (AdAstra):**

```cpp
// common/tcp_client_handler.h, inside TCPClientHandler<...>::Init lambda body
absl::StatusOr socket = listen_socket.Accept(c2);
socket->SetCloseOnExec();   // unresolved dependent call reached code generation
client->SetEventSocket(std::move(*socket));  // same for operator*
```

After the init-capture fix, `shared_from_this` / `GetLogger` are no longer the first failures. `stagezero/client_handler.cc` fails on the StatusOr CTAD + `operator->` / `operator*` lines above. Same shape in `process.cc` and other handlers.

**Minimal repro (fails today):** `/tmp/ctad17.cc`

```cpp
template <typename U>
struct Box {
  U* operator->() { return &val; }
  U val{};
  void g() {}
};
struct Sock { void f() {} };
template <typename T>
void Run() {
  Box socket = Box<Sock>{};
  socket.g();   // OK
  socket->f();  // Internal error: unresolved dependent call reached code generation
}
template void Run<int>();
```

Also fails: `/tmp/ctad1.cc`, `/tmp/ctad3.cc`, `/tmp/ctad7.cc`, `/tmp/statusor_nolambda.cc` (StatusOr CTAD in a class-template method, no lambda).

**Works:**

- Same CTAD **outside** any template (`/tmp/ctad19.cc` / non-template `Run`).
- Explicit type: `Box<Sock> socket; socket->f();`
- `auto socket = Box<Sock>{}; socket->f();`
- Direct member on CTAD object: `socket.g();`

**Root cause (confirmed with DBG, now removed):**

Inside a template, parsing the type name `Box` (no `<…>`) takes the `SymbolIsTagSymbol` branch in `type_parse.c` (~3343) and does `TypeRecordCopy(symbol->type)` **without** setting `template_origin`. Then:

- `TypeIsClassTemplatePlaceholder(sym->type)` is false (`placeholder=0`).
- `ResolveCXXClassTemplateArgumentDeduction` is a no-op.
- The local stays typed as the **primary** `Box` (`is_template=1`, `template_arguments=NULL`).
- `socket->f()` binds `operator->` on the primary (`U*`), stays dependent, and dies at codegen.

Outside a template, the class-template path (~3348) sets `template_origin`, CTAD runs, type becomes `Box<Sock>`, arrow works.

There is already a correct CTAD-placeholder path later in the same function (`symbol->flags.is_template && TypeIsStructOrUnion`, sets `template_origin`). The tag-symbol branch runs first and steals class-template tags.

**Fix already in the working tree (unverified — apply/rebuild was interrupted):**
`type_parse.c` ~3343 now skips the plain tag copy when the symbol is a class template, so control falls through to the `is_template` path that sets `template_origin`:

```c
} else if (CompilerIsCXX() && SymbolIsTagSymbol(symbol) &&
           !(symbol->flags.is_template &&
             TypeIsStructOrUnion(symbol->type))) {
  // plain tag copy only for non-template tags
} else if (symbol->flags.is_template && …) {
  // sets template_origin for CTAD / dependent ids
```

**First action for the next agent:** rebuild + codesign, then run `/tmp/ctad17.cc`. If it still fails, check whether `absl::StatusOr` is reached via a **typedef/alias** path that still has `!parsing_template_declaration` guards at ~3107 and ~3306; those may need the same CTAD-inside-templates treatment.

```sh
cd ~/c_compiler
bazel build //:davecc && codesign --force --sign - bazel-bin/davecc
./bin/davecc -target aarch64-unknown-daveos-davecc -std=c++26 -c /tmp/ctad17.cc -o /tmp/t.o
# also: /tmp/statusor_nolambda.cc with -I/tmp/absl_compat -I$ABS
# then: ~/adastra/stagezero/client_handler.cc with the sweep flags below
```

Expect `ctad17` and StatusOr arrow/star to compile. Then re-sweep.

## How to compile / sweep

Includes that worked on this machine. Bazel cache hashes differ elsewhere. Worktree pins: abseil `20250814.1`, protobuf `34.1`.

```text
ABS=/Users/dallison/Library/Caches/bazel/_bazel_dallison/d17158849f73724e38d0200cb3f78124/external/abseil-cpp+
PB=/Users/dallison/Library/Caches/bazel/_bazel_dallison/d17158849f73724e38d0200cb3f78124/external/protobuf+
```

Generated protos: `/tmp/adastra_gen/proto/*.pb.{h,cc}` from that tree’s `protoc` + `~/adastra/proto/*.proto`. Overlay: `/tmp/absl_compat`. Sweep helper: `/tmp/sweep.sh`.

```sh
DAVECC=~/c_compiler/bin/davecc
$DAVECC -target aarch64-unknown-daveos-davecc -std=c++26 -c "$file" -o /tmp/sweep.o \
  -I/tmp/absl_compat -I"$ABS" -I"$PB/src" -I"$PB/third_party/utf8_range" \
  -I/tmp/adastra_gen -I"$HOME/adastra" -I"$HOME/retro" \
  -I"$HOME/cpp_toolbelt" -I"$HOME/co"
```

Sweep `common`, `stagezero`, `capcom`, `flight`, and `/tmp/adastra_gen/proto`. Skip `*_test.cc`, `test/`, `testdata`, `benchmark`. One sweep at a time. Last summary before the CTAD chase: `pass=39 fail=5` in `/tmp/sweep_adastra.summary` (log `/tmp/sweep_adastra.log`) — those five were mostly the dependent-call / handler files now narrowed to StatusOr CTAD.

## After CTAD compiles

Likely still open (fix in DaveCC / libc, not AdAstra):

- Abseil `FormatConvertImpl(float)` ambiguous overload (`absl/strings/internal/str_format/arg.h`) — seen in earlier sweeps on some files.
- Linux-only names under `__linux__` (keep `__linux__`; add headers/macros in `libc/include`): `pidfd_open` / `__NR_pidfd_open` / `__WALL`, `__NR_clone3` / `clone_args`, `CLONE_NEWNET` / `CLONE_NEWIPC`, termios `ONLRET` / `OLCUC` / `OCRNL`. `LINUX_VERSION_CODE` stays below 5.3 on purpose so pidfd stays compiled out.
- Possible remaining overload issues (`WriteFile` optional, `filesystem::is_directory`).
- `fido` not in the sweep yet (`~/retro`, ncurses/panel shim, DaveOS Subspace client).

## Not started (DaveOS worktree)

Only after objects exist:

- Bazel targets in `/Users/dallison/worktrees/daveos-adastra` for `/bin/stagezero`, `/bin/capcom`, `/bin/flight_director`, `/bin/flight`, `/bin/fido` (pattern: `user/bin/BUILD.bazel`).
- `/etc/flight` configs; `init.cc` launching stagezero / capcom / flight_director instead of only `rcS`.
- QEMU boot (10s cap). Do not start QEMU until a binary is on the rootfs.

## Dirty tree notes

AdAstra-relevant dirty files right now:

- `c_compiler/frontend/syntax/expr_parser_lambda.c` — init-capture deferral (keep)
- `c_compiler/frontend/semantic/expr_semantics_call.c` — `ReceiverBaseMatchingTemplatePattern` (keep)
- `c_compiler/frontend/semantic/expr_semantics_member.c` — materialize-before-`operator->` (keep; extend as needed)
- `c_compiler/frontend/syntax/type_parse.c` — CTAD placeholder fix for class-template tags (in tree; **verify**)
- `syntax_initializer.c` / `syntax_local_decl.c` — DBG removed only

Unrelated dirty (do not revert, do not mix into AdAstra commits unless asked): `BUILD.bazel`, `aarch64_assembler.c`, `disassembler_aarch64.c`, `elfdump/main.c`, `tests/asm_disasm_sweep_test.sh`, untracked `c_compiler/main.c`, `x86_target.c.bak`, `games/build/`.

## Suggested next step

1. `bazel build //:davecc && codesign --force --sign - bazel-bin/davecc`.
2. Confirm `/tmp/ctad17.cc` (and `/tmp/statusor_nolambda.cc`). If StatusOr still fails, fix the typedef/alias `!parsing_template_declaration` guards in `type_parse.c`.
3. Compile `stagezero/client_handler.cc`; chase the next error in DaveCC.
4. Re-run one AdAstra sweep; drive fail count to zero.
5. Only then wire binaries into the `adastra` DaveOS worktree and boot QEMU.
