# AdAstra on DaveCC — handoff

Goal: build AdAstra (`~/adastra`, https://github.com/dallison/adastra) with DaveCC as the DaveOS userland process launcher, then boot it under QEMU. Not done. Sources are still compiled one file at a time. Nothing is linked, installed on a rootfs, or launched.

This file lives in `~/c_compiler` on purpose. DaveOS edits, when they start, go in the `adastra` worktree, not in the main `~/daveos` checkout.

## Rules that already burned us

- A DaveCC bug (rejected valid program, wrong codegen, crash, missing language or library feature the program is written to use) is fixed in this repo. Do not rewrite AdAstra, protobuf, abseil, `~/co`, `~/cpp_toolbelt`, or `~/retro` to dodge it. No extra casts, `volatile`, copies, split functions, dropped C++26, weakened tests, or a vendored DaveCC.
- DaveOS kernel bugs stay in DaveOS. This task is userland only. Do not touch `kernel/userimg.cc` or any other kernel file. Ship binaries through the rootfs (`//:rootfs_img`, `//user/bin:elfs`).
- DaveOS edits go in the worktree on branch `adastra` (`/Users/dallison/worktrees/daveos-adastra` on this machine). The main checkout `/Users/dallison/daveos` is clean and is not the place to edit.
- Rebuild the compiler with `bazel build //:davecc` from `~/c_compiler`. Do not run `make` here. Then:

  ```sh
  cp -f bazel-bin/davecc bin/davecc
  codesign --force --sign - bin/davecc
  ```

  A plain `cp` of the ad-hoc-signed Mach-O taints the signature. Later launches die with `cs_invalid_page`, exit 137. The first exec after `cp` can succeed. Always re-sign immediately after `cp`.
- QEMU boot wait is 10 seconds (`make run`, `make smoke`, or `qemu-system-aarch64 -kernel …`). Stop sooner when the serial log shows the boot finished. A longer wait is only for a named reason (a sleep, a network handshake, a boot that is already printing). After 10 seconds with no such reason, the boot failed. Do not leave QEMU up and poll.
- Do not revert the dirty files already in this tree. They were dirty before this AdAstra push. Do not commit them as part of this work. `bin/davecc` is a tracked binary and is dirty because it was rebuilt from this working tree; do not commit it unless asked.
- Do not commit unless asked.

## What was committed

`33930118` on `master` in this repo: “Fix DaveCC C++ parsing that blocks protobuf and AdAstra.”

That commit is what the current opt `bin/davecc` is built from, plus the pre-existing dirty tree. A temporary `fprintf` in `expr_semantics_overload.c` (lines tagged `DBG call`) was used to see the `RepeatedPtrField` arguments and has been removed. The installed `bin/davecc` was rebuilt and re-signed after that removal.

The commit covers:

- `decltype(T::member)` of a non-static data member, including a member that exists only on a base, is the member’s declared type. Protobuf’s `InternalMetadataOffset::Build` does `std::is_same_v<std::remove_const_t<decltype(T::_internal_metadata_)>, InternalMetadata>`. Before the fix, a dependent `T::member` was typed as `T`, so the assert fired on every generated `.pb.cc`.
- An explicit specialization of a static member variable template may change the type and omit an initializer: `template<> Traits Impl::value<int>;`. `decltype` of that specialization is the specialized type, not the primary and not `T&`. Protobuf’s `EnumTraitsImpl::value<E>` needs this. The member is a variable template only when the member symbol is the class tag; `static Undefined value;` was being classified as a nested class template because `Undefined`’s lexical parent is the enclosing class.
- `[[nodiscard]]` / `[[gnu::warn_unused]]` may precede `friend` inside a class.
- Attributes may sit between decl-specifiers and a constructor name, in-class and out-of-line, including when the qualified name is on the next line. `PROTOBUF_ALWAYS_INLINE` is `inline __attribute__((always_inline))` because `__GNUC__` is defined. Without this, `: offset` on a constructor was parsed as a bitfield.
- After the incomplete-class member-body retry, `g_incomplete_class_wait_over` stays true so codegen can still instantiate. `TypeBeginIncompleteClassWait()` clears it at the start of each translation unit. This fixed `shared_ptr<Impl>` members whose `Impl` is never defined (`/tmp/pimpl.cc`, filesystem, test 0825).
- `<string>` and `<ios>` include `<cctype>`. libc++ exposes `isalnum` from those headers. DaveCC’s `<locale>` does not declare `isalnum`.
- `libc/include/linux/version.h` reports `LINUX_VERSION_CODE` as 4.19. The DaveOS triple defines `__linux__` on purpose (`DefineLinuxUserspaceMacros` in `preprocessor.c`, “Real aarch64 kernel ABI”). AdAstra includes `<linux/version.h>` under `__linux__` to set `HAVE_PIDFD`. Staying below 5.3 keeps the pidfd path compiled out. Do not turn `__linux__` off to skip that include.
- A DaveOS host (`uname` sysname `DaveOS`, or `__DAVECC_DAVEOS__`) selects `aarch64-unknown-daveos-davecc` instead of the Linux triple.

Repros that pass with the installed compiler, target `aarch64-unknown-daveos-davecc`, `-std=c++26`:

- `/tmp/vt.cc`: `template<> Traits Impl::value<int>;` and `static_assert(decltype(Impl::value<int>)::n == 3)`.
- `/tmp/meta.cc` and `/tmp/meta2.cc`: `decltype(T::_internal_metadata_)` with the field on the class and on a base, compared after `remove_const_t`.
- `/tmp/friend_attr.cc`, `/tmp/ctor.cc`, `/tmp/out.cc` for the attribute forms.
- `/tmp/pimpl.cc`.

`/tmp/rep.cc` is a reduced constinit/`Build<T, offsetof(T, _impl_.field)>` sketch. It compiles. It does not reproduce the current protobuf failure, so the real failure needs more of the generated constructor than that sketch has.

## Current blocker

Generated protobuf sources still do not compile. Last full sweep, after the variable-template and `decltype` fixes and before the inherited-member `decltype` fix was the only remaining protobuf-header issue:

`pass=15 fail=29` in about 8 minutes. Log was `/tmp/sweep_adastra.log`, summary `/tmp/sweep_adastra.summary`. Those `/tmp` files are on this machine only.

After the inherited-member fix, `capcom.pb.cc` no longer fails the `_internal_metadata_` static assert. It still fails, and the failure is now the one to chase. Compiling just that file takes about 10 seconds:

```text
error: .../capcom.pb.h:238: No matching overload for RepeatedPtrField<std::string>
    extern RestartProcessesRequestDefaultTypeInternal _RestartProcessesRequest_default_instance_;
note: RepeatedPtrField() not viable: requires 0 arguments, but 1 was provided
note: RepeatedPtrField(InternalVisibility, InternalMetadataOffset) not viable: requires 2 arguments, but 1 was provided
note: RepeatedPtrField(const RepeatedPtrField&) not viable: no known conversion from 'void*' ...
note: RepeatedPtrField(InternalMetadataOffset) not viable: no known conversion from 'void*' to 'InternalMetadataOffset'
error: .../capcom.pb.h:238: Expression is not a compile-time constant
```

The `(void)` in the summary line is just how the first candidate, the default constructor, is printed. It is not the call signature. The notes are the call: one argument.

A one-off debug print (removed) showed the synthesized call is attributed to that `extern` line and the single argument is a numeric constant (`AST` op value 1) whose type is `void*`, then the same pattern again with `int` and `unsigned int`. Same shape at the other default-instance externs (`capcom.pb.h` lines 206, 198, 154, …).

The source that should be running is the constexpr default-instance constructor in `capcom.pb.cc`, not a one-argument call:

```cpp
processes_{visibility, ::_pbi::InternalMetadataOffset::Build<
    ::adastra::capcom::proto::RestartProcessesRequest,
    PROTOBUF_FIELD_OFFSET(::adastra::capcom::proto::RestartProcessesRequest,
                          _impl_.processes_)>()}
```

`PROTOBUF_INTERNAL_REMOVE_ARENA_PTRS_REPEATED_PTR_FIELD` is 1, so `RepeatedPtrField`’s public constructor is `(InternalVisibility, InternalMetadataOffset)` and it delegates to `(InternalMetadataOffset)`. `PROTOBUF_FIELD_OFFSET` is `__builtin_offsetof` here: DaveCC defines `__GNUC__` 12 and does not define `__clang__`. Clang’s own preprocess of the same file takes the `__clang__` branch and inserts `_Pragma` inside the template argument list. Do not debug the clang-preprocessed text. DaveCC does not see those pragmas.

The constinit variable has no initializer. `SupplyConstexprDefaultInitializer` in `syntax_external_decl.c` synthesizes a default-constructor call at the symbol’s location, which is the first declaration in the header. That is why the diagnostic points at the `extern` and not at `processes_`. The user constructor is:

```cpp
constexpr RestartProcessesRequestDefaultTypeInternal()
    : _instance(::_pbi::ConstantInitialized{}) {}
```

which calls `RestartProcessesRequest(ConstantInitialized)`, which calls `Impl_(visibility, ConstantInitialized)`, which should call the two-argument `RepeatedPtrField` constructor. Something in that chain is instead attempting a one-argument constructor from a null pointer constant and from `0` / `0u`.

`/tmp/arena_field.cc` (a `FieldWithArena<Dummy>` constructed with `nullptr`) does compile. The simple `Build<T, __builtin_offsetof(...)>()` form in `/tmp/off.cc` and `/tmp/rep.cc` also compiles. The bug shows up on the real generated message, which has a union member, a base `Message` / `MessageLite` with `_internal_metadata_`, and `ArenaStringPtr` initialized from `&fixed_address_empty_string`.

## Other sweep failures, once protobuf compiles

These were the non-protobuf failures in the 15/29 sweep. They are real and still open. Fix them in this repo.

- `TCPClient::Init` (`stagezero/client/client.cc:31`, `flight/client/client.cc:29`). `Client` derives from `adastra::TCPClient<control::Request, control::Response, …>` (`~/adastra/common/tcp_client.h`, `stagezero/client/client.h`). The call is the injected-class-name of that base. `TCPClient` is not a name in `~/cpp_toolbelt`.
- `TCPClientHandler::shared_from_this` (`stagezero/client_handler.h:73`, `capcom/client_handler.h:55`, `flight/client_handler.h:46`). Same kind of qualified call into a base class template. `TCPClientHandler` is `~/adastra/common/tcp_client_handler.h`.
- Linux-only names, taken because `__linux__` is defined. Add the headers or the macros in `libc/include`. Do not edit AdAstra and do not undefine `__linux__`.
  - `stagezero/zygote/zygote_core.cc`: `__NR_pidfd_open`, `pidfd_open` redeclared with different linkage, `__WALL`.
  - `stagezero/process.cc`: `__NR_clone3`, incomplete type `clone_args`.
  - `common/namespace.cc`: `CLONE_NEWNET`, `CLONE_NEWIPC`.
  - `flight/command/flight.cc:305`: `ONLRET`, `OLCUC`, `OCRNL` (termios).
- `stagezero/cgroup.cc`: `WriteFile` overload is ambiguous (`optional<string>` vs the other candidates). This may be a real overload-resolution bug. Confirm before changing either side.
- `flight/flight_director.cc:237`: `std::filesystem::is_directory` — no match for the `file_status` overload.

`fido` was not in the sweep. It needs `~/retro`, an ncurses/panel shim, and the DaveOS Subspace client in `user/lib/subspace` (`client/client.h`).

## How to compile one file

Includes that worked on this machine. The bazel cache hashes will differ on another machine. Use the externals pinned by the `adastra` worktree, not an older protobuf. Wrong tree last time was protobuf 29 (`PROTOBUF_VERSION` 5029000) against gencode that checks `7034001`.

From the worktree `MODULE.bazel`: abseil `20250814.1`, protobuf `34.1`. On this machine those were:

```text
/Users/dallison/Library/Caches/bazel/_bazel_dallison/d17158849f73724e38d0200cb3f78124/external/abseil-cpp+
/Users/dallison/Library/Caches/bazel/_bazel_dallison/d17158849f73724e38d0200cb3f78124/external/protobuf+
```

Generated sources were `/tmp/adastra_gen/proto/*.pb.{h,cc}`, produced by that tree’s `protoc` from `~/adastra/proto/*.proto`. Regenerate them on the other machine. A compatibility overlay of abseil headers is `/tmp/absl_compat` (includes `absl/utility/internal/if_constexpr.h`, which still needs to be vendored properly).

```sh
DAVECC=~/c_compiler/bin/davecc
$DAVECC -target aarch64-unknown-daveos-davecc -std=c++26 -c "$file" -o /tmp/sweep.o \
  -I/tmp/absl_compat -I"$ABS" -I"$PB/src" -I"$PB/third_party/utf8_range" \
  -I/tmp/adastra_gen -I"$HOME/adastra" -I"$HOME/retro" \
  -I"$HOME/cpp_toolbelt" -I"$HOME/co"
```

Sweep only `common`, `stagezero`, `capcom`, `flight`, and the generated protos. Skip `*_test.cc`, `test/`, `testdata`, and `benchmark`. One sweep at a time: they share `/tmp/sweep.o` and the log. `pkill -f /tmp/sweep.sh` also matches the shell whose command line contains that path. Keep the first three error lines per file. `timeout 300` per file is enough. Last full sweep was about 8 minutes.

## Not started

- Bazel targets in the `adastra` worktree for `/bin/stagezero`, `/bin/capcom`, `/bin/flight_director`, `/bin/flight`, `/bin/fido`. The pattern is `user/bin/BUILD.bazel`: `davecc_compile`, static, `-nostdlib`, `-std=c++26`, `-fno-exceptions`, `-O2`, crt0, `link_libc.ld`, then `//user/bin:elfs`.
- `/etc/flight` configs that replace rcS steps (`insmod virtio_net.ko`, dhcp/ifconfig, ping, telnetd, getty).
- `user/bin/init.cc` in the worktree still runs `/etc/init.d/rcS` via `/bin/sh`. It should launch stagezero, capcom, and flight_director.
- eh_frame in the linker script, ncurses shim, Subspace for fido, vendoring `if_constexpr.h`.
- QEMU boot. Do not start one until a binary is actually on the rootfs.

## Tests already known

Full `bazel test //...` was compared before the friend, constructor-attribute, variable-template, and `decltype` fixes. It has not been re-run since. At that snapshot, exec suites on every arch failed only the six cases that also fail at HEAD `f384ac65`: 0708, 0846, 0949, 0962, 0964, 1054 (1054 also fails at HEAD under `-O2`).

HEAD baseline log was `/tmp/all_tests_head.log` (163 pass, 5 fail to build, 18 fail locally). The then-current tree was `/tmp/all_tests_now.log` (166 pass, 2 fail to build, 18 fail locally). Those logs are local to this machine. Non-exec local failures included 6502, wasm32, esp32, dwarf, c11/c23 core mode, disassembler, and `interpreter_shared_libc`. Fail-to-build at that snapshot included `macos_native_object_test` and `native_ld_driver_test`.

Untracked repros under `tests/` (`constexpr_aggregate_offsetof.cc`, `incomplete_implicit_move.cc`, and the other `?? tests/*.cc` files) compiled clean earlier and were not re-run after the parser fixes. Leave them untracked unless you are asked to add them.

Pre-existing dirty tests, do not revert: `tests/davecc_driver_defaults_test.sh`, `tests/daveos_target_test.sh`, `tests/sccp_alias_execution_cases.c`.

Still open and not required to unblock the sweep: cu_5 p-code union pointer read, most-vexing-parse (`constinit A a(U("x"));` reported as “Missing close parenthesis”), and an undeclared call diagnosed as “No matching overload” because the ADL placeholder is scored non-viable (`FunctionCallScore` returns -1 for `unknown_args`).

A detached HEAD worktree of the compiler may still be at `/tmp/cc_head` (baseline `f384ac65`). Its `bin/davecc` is a wrapper. Remove it with `git worktree remove /tmp/cc_head` when it is no longer needed. There was also a bazel sandbox symlink dir under `~/Library/Caches/bazel/_bazel_dallison/8b98b408d34ba9363a7969de89cbe903/sandbox/darwin-sandbox/329`.

## Suggested next step

Keep the installed compiler. Compile `/tmp/adastra_gen/proto/capcom.pb.cc` with the command above and fix, in this repo, why constexpr initialization of `_RestartProcessesRequest_default_instance_` tries to construct `RepeatedPtrField<std::string>` from one `void*` / `int` / `unsigned int` constant. When that file compiles, rerun one sweep, then the injected-class-name calls (`TCPClient::Init`, `shared_from_this`) and the missing Linux macros. Only after the objects exist, add the worktree bazel targets, rootfs, `/etc/flight`, and `init.cc`, and boot QEMU with the 10 second cap.
