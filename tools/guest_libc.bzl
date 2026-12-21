"""Shared (PIC) guest libc for interpreter-profile targets that support DSOs."""

def _script_cmd(target, extra_args):
    return """
set -euo pipefail
davecc="$$(pwd)/$(execpath :davecc)"
archivist="$$(pwd)/$(execpath :archivist)"
script="$$(pwd)/$(execpath tools/build_guest_libc.sh)"
out="$$(pwd)/$@"
"$$script" --davecc "$$davecc" --archivist "$$archivist" --output "$$out" \
  --target %s %s
""" % (target, extra_args)

def guest_libc_shared(
        name,
        target,
        output,
        cflags,
        runtime_srcs,
        libc_srcs,
        libc_cxx_srcs,
        extra_c = [],
        exclude = [],
        crt_srcs = [],
        crt_cxx_srcs = [],
        crt_runtime_srcs = [],
        no_cxx = False,
        # Compile crt_srcs into the shared object too (the DSO then provides
        # malloc/errno/threads for Linux-linked programs; the main's own CRT
        # still wins for DaveOS programs because the main is searched first).
        shared_keep_crt = False,
        # TLS model for the shared object.  initial-exec lets ld-daveos place
        # the DSO's TLS in the static block after the main's.
        shared_tls_model = "local-exec",
        needed = [],
        soname = None):
    extra_flags = " ".join(['--cflags "%s"' % flag for flag in cflags])
    # libc's own syscall() must not be rewritten to the guest wrapper.
    extra_flags += ' --cflags "-D__DAVECC_LIBC_BUILD__"'
    runtime_flags = " ".join(['--runtime "%s"' % src for src in runtime_srcs])
    source_flags = " ".join([
        '--source "%s"' % src
        for src in libc_srcs + extra_c
        if src.endswith(".c")
    ])
    cxx_flags = "--no-cxx"
    if not no_cxx and libc_cxx_srcs:
        cxx_flags = " ".join(['--cxx-source "%s"' % src for src in libc_cxx_srcs])
    shared_excludes = exclude if shared_keep_crt else exclude + crt_srcs + crt_cxx_srcs
    exclude_flags = " ".join([
        '--exclude "%s"' % pattern
        for pattern in shared_excludes
    ])
    native.genrule(
        name = name,
        srcs = depset(direct = libc_srcs + libc_cxx_srcs + extra_c + runtime_srcs + needed + [
            ":libc_headers",
            "c_compiler/support/fp_extended.c",
            "c_compiler/support/fp_extended.h",
            "tools/build_guest_libc.sh",
        ]).to_list(),
        outs = [output],
        tools = [":davecc", ":archivist"],
        # DaveOS/interpreter shared libc keeps errno/TLS in the CRT archive
        # (local-exec) linked into the main binary.  DSO code must not bake
        # TPIDR+offset for errno — those offsets disagree with the executable
        # (sigaction wrote EINVAL at TPIDR+16; StageZero read TPIDR+88 →
        # "Unknown error: 0").  Use errno-via-location only; full
        # __DAVECC_DYNAMIC_LIBC__ also expects __davecc_shared_init from CRT
        # and breaks DaveOS init (call through unresolved PLT → pc=0).
        cmd = _script_cmd(
            target,
            ("--shared %s --cflags \"-ftls-model=" + shared_tls_model + "\" " +
             "--cflags \"-D__DAVECC_SHARED_LIBC_ERRNO_INDIRECT__\" %s %s %s %s %s %s") % (
                extra_flags, runtime_flags, source_flags, cxx_flags, exclude_flags,
                ('--soname "%s"' % soname) if soname != None else "",
                " ".join(['--needed "$(location %s)"' % dep for dep in needed]),
            ),
        ),
    )
    if crt_srcs or crt_cxx_srcs or crt_runtime_srcs:
        crt_output = output.replace(".so", "_crt.a")
        crt_cflags = extra_flags + ' --cflags "-fPIC" --cflags "-ftls-model=local-exec"'
        crt_source_flags = " ".join([
            '--source "%s"' % src for src in crt_srcs if src.endswith(".c")
        ])
        crt_runtime_flags = " ".join([
            '--runtime "%s"' % src for src in crt_runtime_srcs
        ])
        crt_cxx_flags = "--no-cxx"
        if crt_cxx_srcs:
            crt_cxx_flags = " ".join([
                '--cxx-source "%s"' % src for src in crt_cxx_srcs
            ])
        native.genrule(
            name = name + "_crt",
            srcs = depset(direct = crt_srcs + crt_cxx_srcs + crt_runtime_srcs + [
                ":libc_headers",
                "tools/build_guest_libc.sh",
            ]).to_list(),
            outs = [crt_output],
            tools = [":davecc", ":archivist"],
            cmd = _script_cmd(
                target,
                "%s %s %s %s" % (
                    crt_cflags, crt_runtime_flags, crt_source_flags, crt_cxx_flags,
                ),
            ),
        )
