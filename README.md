# so2a

`so2a` packages an existing Linux shared library into a static archive. The
archive satisfies ordinary function references at static link time while the
original DSO implementation is loaded from embedded memory at runtime.

```text
                    so2a libfoo.so -o libfoo.a

  libfoo.so ──┬── exact byte-for-byte blob ──┐
              ├── ELF export/version analysis ├── one ET_REL ── libfoo.a
              └── x86-64 proxy generation ───┘

  app.o + libfoo.a
          │
          ├── embedded libfoo.so bytes
          ├── foo: endbr64; jmp *target(%rip)
          └── early loader: memfd_create -> dlopen -> dlsym/dlvsym
```

This is deliberately **not** a conversion from shared PIC machine code into a
traditional static implementation. It does not recover original object files,
disassemble the DSO, or infer C prototypes.

```text
the .so is no longer an external file dependency
    != no dynamic loading occurs
    != a fully static executable
```

## Quick Start

Requirements are Linux, glibc, x86-64, a C++17 compiler for `so2a`, and GNU
binutils plus a GCC/Clang-compatible C compiler for generated objects.

```bash
make
build/so2a libfixture.so -o libfixture.a
cc app.o ./libfixture.a -ldl -o app
mv libfixture.so libfixture.so.not-present
./app
```

The resulting executable has no `DT_NEEDED` entry for `libfixture.so`. Its
ordinary dependencies, such as libc, libm, or private DSOs, are still loaded by
glibc in the normal way.

Install with:

```bash
sudo make install
```

CMake is also supported:

```bash
cmake -S . -B build-cmake
cmake --build build-cmake
ctest --test-dir build-cmake
```

## Commands

```bash
so2a libfoo.so -o libfoo.a
so2a libfoo.so -o libfoo.a --verbose
so2a inspect libfoo.so
so2a inspect libfoo.a
so2a extract libfoo.a -o recovered.so
```

`inspect` reports the SONAME, SHA-256, build ID, dependencies, search paths,
dynamic flags, constructors, TLS, GNU versions, and the decision made for every
dynamic symbol. Archive inspection reads the embedded manifest. Extraction is
byte-for-byte; it does not invoke `ar`, `objcopy`, or a shell.

Useful conversion overrides are:

```bash
--exclude-symbol NAME
--treat-symbol-as-function NAME
--allow-unsupported-data-symbols
--cc PATH --ld PATH --ar PATH
```

`--allow-unsupported-data-symbols` only omits `STT_OBJECT` proxies. It does not
make direct references to those objects work and never creates duplicate fake
storage.

Set `SO2A_DEBUG=1` when running an embedded executable to print the memfd path,
DSO size, versions, target addresses, and proxy addresses.

## Support Status

| Feature | Status |
| --- | --- |
| Linux/glibc ELF64 x86-64 | Supported |
| Default-visible global/weak functions | Supported |
| SysV ABI integer, FP/vector, struct, variadic calls | Supported by tail jump |
| GNU `foo@V1` and `foo@@V2` versions | Supported |
| PIE and non-PIE executables | Supported |
| C++ mangled functions and exception unwinding | Supported |
| GNU IFUNC | Experimental; resolved eagerly once |
| Protected function visibility | Supported with known preemption differences |
| Exported `STT_OBJECT` data | Unsupported; rejected by default |
| Exported `STT_TLS` | Unsupported; always rejected |
| `STT_NOTYPE` | Rejected unless explicitly classified |
| Fully static/static-PIE, musl, non-x86-64 | Unsupported |
| Embedding recursively discovered dependencies | Not implemented |
| Linking the generated archive into another DSO | Unsupported in v1 |

## Runtime Design

Any strong function reference extracts the archive's single ET_REL member, so
the proxy, target slots, loader, manifest, and blob cannot be separated by
normal archive extraction. The final linker also retains the early init entry
and blob under `--gc-sections`.

Initialization uses a sorted `.init_array.00099` entry. On glibc, ordinary
`DT_NEEDED` constructors run first; then `so2a` creates and seals a memfd, loads
the embedded DSO with `RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE`, lets its
constructors run, eagerly resolves every target with `dlsym`/`dlvsym`, and only
then allows normal application constructors to continue. A `.preinit_array`
prototype was tested and rejected because re-entering `dlopen` from glibc's
preinit processing crashed startup after the nested load completed.

Target slots initially point to a deterministic fatal stub, never NULL. Each
proxy consists only of `endbr64` and a RIP-relative indirect tail jump, so it
does not disturb the stack, argument registers, vector registers, red zone, or
variadic ABI state. The memfd remains open for process lifetime: this prevents
descriptor/path reuse from making glibc return the wrong object when multiple
generated archives are loaded. It is `MFD_CLOEXEC`, sealed when supported, and
the DSO is never explicitly `dlclose`d.

## Archive Inclusion

Static archives are demand-extracted. A weak-only reference, or a library used
only for constructor side effects, may not extract `libfoo.a`. Force inclusion
with either standard whole-archive flags or the namespaced symbol printed by
`so2a --verbose` and stored in the archive manifest:

```bash
cc app.o -Wl,--whole-archive libfoo.a -Wl,--no-whole-archive -ldl -o app

# Example; use the exact hash-derived name reported for your archive.
cc app.o libfoo.a -Wl,-u,__so2a_h0123456789abcdef_force_load -ldl -o app
```

Normal Unix archive ordering still applies: place `libfoo.a` after objects that
refer to its symbols.

## Semantic Differences

The useful function-oriented subset is broad, but it cannot be identical to an
ordinary `DT_NEEDED` dependency:

- `&foo` is the proxy address. `dladdr(foo)` normally reports the executable,
  and function aliases may no longer compare equal.
- `dlsym(RTLD_DEFAULT, "foo")` can return either the proxy or the loaded DSO
  implementation depending on whether executable symbols were exported (for
  example with `-rdynamic`). Pointer identity therefore differs.
- A proxy definition in the main executable changes ELF preemption and often
  prevents `LD_PRELOAD` from replacing direct application calls.
- A DSO constructor that calls an exported interposable function works in the
  usual non-`-rdynamic` executable, because proxies are not in `.dynsym`.
  With `-rdynamic`, the constructor can reach a not-yet-initialized proxy; v1
  terminates with a clear diagnostic. Application constructors sorted before
  `.init_array.00099` have the same limitation.
- Loading from `/proc/self/fd/N` changes `$ORIGIN`. A DSO whose private
  dependencies depend on its original directory can fail to load.
- Directly loaded objects with duplicate SONAMEs and objects already present in
  the process may not be deduplicated exactly as pathname-linked dependencies
  are. Each generated archive uses a stable, distinct memfd pathname.

See [docs/LIMITATIONS.md](docs/LIMITATIONS.md) for the detailed compatibility
contract and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for implementation
details.

## Tests

```bash
make test
```

The suite builds real fixture DSOs and differential reference executables. It
tests ABI-diverse signatures, variadics, structs, constructors, callbacks,
fork/threads, GNU versions, weak/protected/hidden symbols, IFUNC, C++ exceptions,
data/TLS/NOTYPE rejection, malformed ELF, exact extraction, reproducibility,
PIE/non-PIE, LTO callers, section GC, multiple archives, force loading, and
gold/lld when installed. Before each embedded run, the original DSO is renamed;
the final ELF is checked for absence of its `DT_NEEDED` entry.

## Security and Licensing

`so2a` treats input as untrusted while generating: offsets and arithmetic are
bounds-checked, malformed ELF produces diagnostics, temporary names are secure,
and external tools are invoked with argv arrays rather than shell strings. The
embedded DSO itself is trusted at runtime. Privileged/setuid use is not
supported.

Embedding a library does not remove its copyright or redistribution terms. The
license obligations of the original DSO still apply; this is not legal advice.

`so2a` itself is available under the MIT license.
