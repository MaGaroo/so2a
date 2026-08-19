# Compatibility and Limitations

This document is the explicit v1 contract. `so2a inspect` should identify
blocking input features before conversion, and generation fails rather than
silently emitting known-broken proxies.

## Supported

- Linux, glibc, little-endian ELF64, `EM_X86_64`, and `ET_DYN` inputs.
- Defined `STB_GLOBAL` and `STB_WEAK` `STT_FUNC` exports with default or
  protected visibility.
- GNU symbol definitions and simultaneous default/non-default versions.
- Arbitrary System V AMD64 function signatures through a tail jump, including
  variadics, floating-point values, vectors, and register/stack aggregates.
- PIE and non-PIE dynamically linked executables.
- C/C++ symbol names and exceptions crossing a proxy without an artificial
  wrapper frame.
- Multiple generated archives, each with hash-namespaced internals and a stable
  distinct memfd pathname.
- Ordinary DSO dependencies discoverable by glibc without relying on the
  original top-level DSO path.
- Calls after `fork`, eager startup followed by threads, callbacks, section GC,
  and LTO callers.

## Experimental

`STT_GNU_IFUNC` is resolved once by `dlsym`/`dlvsym` during early initialization.
This executes the original resolver and stores its selected implementation. A
resolver error, recursive proxy result, or NULL result is fatal. IFUNC symbols
legitimately resolving to address zero cannot be called through a proxy and are
therefore rejected at runtime.

## Unsupported Inputs and Outputs

- Public `STT_OBJECT` exports are rejected. Application references require the
  same storage as the loaded DSO, including initial contents, relocations,
  preemption, aliases, and copy-relocation behavior. Allocating a second object
  would be incorrect. An explicit option may omit these exports only when the
  caller does not reference them.
- Public `STT_TLS` exports are rejected. TLS access models and relocations cannot
  be represented by an ordinary object proxy.
- Defined public `STT_NOTYPE` exports are rejected unless named with
  `--treat-symbol-as-function`.
- ELF32, big-endian ELF, non-x86-64 machines, non-`ET_DYN` inputs, musl, and
  other libcs are unsupported.
- Fully static and static-PIE final programs are unsupported because this design
  requires glibc's dynamic loader and `dlopen`.
- Linking a generated archive into another shared object is unsupported. The
  early initialization mechanism is designed for an executable.
- Recursive dependency embedding, alternate `dlmopen` namespaces, compression,
  and disk tempfile fallback are not implemented.
- Privileged/setuid execution is unsupported. Secure-execution loader rules may
  differ and environment-based diagnostics/interposition are intentionally not
  part of the core mechanism.

## Known Differences

### Initialization

The embedded DSO is absent from the initial `DT_NEEDED` graph. Its dependencies'
constructors and its own constructors run during the generated executable's
`.init_array.00099` callback. This is after constructors for ordinary
`DT_NEEDED` objects and before normal application constructors, but is not the
same topological ordering as direct linkage.

Application constructors with a numerically earlier init priority can call a
still-uninitialized proxy and get a deterministic fatal diagnostic.

A DSO constructor calling one of its own default-visible exports normally binds
inside the DSO because main-executable proxies are not exported to `.dynsym` by
default. If the final executable uses `-rdynamic`, the proxy can preempt that
call while `dlopen` is still running. Its slot cannot be resolved until
`dlopen` returns, so v1 terminates with `proxy called before embedded DSO
initialization completed`. Dependency constructors calling back into the DSO
have the same limitation when executable symbol export enables preemption.

### Symbol Preemption

Generated proxies are definitions in the main executable. If visible in the
dynamic symbol table, they have executable lookup precedence and can preempt
references from the loaded DSO. Internal calls may travel through a proxy and
back to the implementation. Protected visibility and DSOs built with
`-Bsymbolic` can take different paths.

Direct application calls are statically bound to executable proxies, so
`LD_PRELOAD` generally cannot interpose them as it could an unresolved dynamic
reference. `RTLD_DEEPBIND` is not used as a workaround because it would cause a
different, broader semantic change.

### Function Identity and Introspection

`&foo` is a proxy address, not the implementation address. Independent proxies
for original aliases can compare unequal even if the DSO symbols share one
`st_value`. `dladdr(foo)` generally names the main executable. Depending on
`-rdynamic`, `dlsym(RTLD_DEFAULT, "foo")` can return the proxy; otherwise the
globally loaded DSO implementation may be returned. Callbacks work, but pointer
equality must not be used to assume ordinary dynamic-link identity.

Backtraces and profilers may show the executable proxy or jump directly into
the DSO. The tail jump adds no unwind frame. Sanitizer and CET behavior depends
on the original DSO and final toolchain; proxy entries always emit `endbr64` and
never allocate writable/executable memory.

### Search Paths and Dependencies

The DSO is loaded as `/proc/self/fd/N` (or `/dev/fd/N`). Therefore `$ORIGIN` in
`DT_RPATH`/`DT_RUNPATH` no longer denotes the input file's original directory.
Private sibling dependencies may fail. `so2a inspect` and conversion warn when
`$ORIGIN` appears.

Only the requested DSO is embedded. Its `DT_NEEDED` closure must still be
available. Dynamic tags such as `DT_AUDIT`, `DT_DEPAUDIT`, `DF_1_NODEFLIB`, and
secure-execution behavior are left to glibc, but the memfd pathname can make
their observations differ.

Direct `dlopen` identity is pathname/link-map based, not simply SONAME based.
An already-loaded system DSO with the same SONAME, or two distinct embedded
DSOs with one SONAME, can be loaded as separate objects. Every generated DSO
keeps a unique fd pathname alive to avoid accidental pathname reuse; exact
deduplication equivalence is not promised.

### Archive Extraction

Strong undefined references extract the single archive member. Weak undefined
references generally do not, and a DSO needed only for constructors has no
reference at all. Use `--whole-archive` or the generated force-load symbol.
Standard archive order is preserved; placing an archive before the caller can
fail.

### Lifetime

The DSO is loaded with `RTLD_NODELETE` and never explicitly closed, because
target slots must remain valid. One sealed `MFD_CLOEXEC` descriptor per
generated archive remains open until process exit to preserve unique loader
pathname identity. Memory mappings and targets survive `fork`; `exec` starts a
new process image normally.

## Runtime Requirements

`memfd_create` and a usable `/proc/self/fd` or `/dev/fd` path are required.
There is no silent extraction into `/tmp`. Failures to create/write/seal/load,
missing ordinary dependencies, symbol lookup errors, recursive proxy targets,
and calls before initialization produce an error on stderr and exit status 127.
Sealing failure alone is non-fatal because older kernels/filesystems may not
support all seals; debug mode reports it.
