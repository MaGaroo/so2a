# Architecture

## Generator Pipeline

The `so2a` executable is dependency-free C++17 code. It reads the input bytes,
validates ELF structures directly through `<elf.h>`, and computes SHA-256
without scraping `readelf`, `nm`, or `objdump` output.

1. Validate ELF magic, ELF64 little-endian encoding, `ET_DYN`, and
   `EM_X86_64`.
2. Bounds-check every section/program header and all referenced file ranges.
3. Parse `.dynsym`, its linked string table, `.gnu.version`,
   `.gnu.version_d`, dynamic tags, notes, TLS segments, and constructors.
4. Classify every symbol by definition, binding, type, and visibility.
5. Reject unsupported public exports before invoking the toolchain.
6. Generate x86-64 assembly, C runtime metadata, the DSO blob, and a manifest.
7. Compile the three generated translation units and combine them with `ld -r`.
8. Put that one ET_REL member into deterministic `ar crD` output.
9. Reopen the archive, locate custom ELF sections, and verify the blob SHA-256
   and manifest ID before atomically publishing the output.

No filename is interpolated into a shell command. A secure temporary directory
contains a fixed-name copy used by `.incbin`, preventing assembler syntax from
depending on the original pathname.

## Generated ET_REL

Every internal global starts with a deterministic ID derived from the input
SHA-256, such as `__so2a_h0123456789abcdef_slot_0`. This lets independent
generated archives coexist. Public proxy symbols retain exact ELF names.

Important sections are:

```text
.text.so2a.<id>       endbr64 + indirect-jump trampolines
.data.so2a.<id>       writable eager-resolution target slots
.init_array.00099     early executable initialization entry
.so2a.blob.<id>       exact input DSO bytes, SHF_ALLOC/read-only
.so2a.manifest.<id>   non-allocated inspection metadata
```

The runtime object refers to every slot and both blob boundary symbols. The
final `ld -r` merge makes the archive contain one member, eliminating the usual
failure mode where extracting `foo.o` does not extract a separate loader/blob
member.

## Trampolines and Versions

The x86-64 backend emits this shape for every logical export:

```asm
foo:
    endbr64
    jmp *__so2a_<id>_slot_N(%rip)
```

The tail jump adds no call frame and preserves `%rsp`, the red zone, integer
and vector argument registers, hidden structure-return pointers, `%al` variadic
state, and return behavior. Function metadata uses `.type` and `.size`.

GNU versioned exports get distinct safe internal labels and `.symver` aliases.
For example, `foo@V1` and `foo@@V2` have independent slots. Runtime metadata
uses `dlvsym(handle, "foo", "V1")` and `dlvsym(handle, "foo", "V2")`; an
unversioned symbol uses `dlsym`.

Weak source definitions produce weak proxies. Protected functions are marked
protected, but their cross-object preemption semantics remain a known
difference. Hidden/internal and undefined dynamic symbols never become public
proxies.

## Runtime Sequence

```text
glibc initializes ordinary DT_NEEDED dependencies
              |
              v
generated .init_array.00099 entry
              |
              +-- memfd_create(MFD_CLOEXEC | MFD_ALLOW_SEALING)
              +-- EINTR/partial-write loop over exact blob
              +-- apply shrink/grow/write/seal seals when supported
              +-- choose /proc/self/fd/N, then /dev/fd/N fallback
              +-- dlopen(RTLD_NOW | RTLD_GLOBAL | RTLD_NODELETE)
              +-- DSO/dependency constructors execute inside dlopen
              +-- clear dlerror; dlsym/dlvsym; read dlerror
              +-- reject errors, NULL call targets, and proxy loops
              +-- publish every target slot
              |
              v
remaining application constructors and main
```

`RTLD_GLOBAL` most closely resembles a normal global dependency. `RTLD_DEEPBIND`
is intentionally absent because it changes preemption. A new `dlmopen`
namespace is intentionally absent because it changes symbol/dependency sharing.
Resolution is eager, so ordinary proxy calls perform no lookup or locking.

Slots initially reference a namespaced fatal function. A call during unsafe
initialization exits with status 127 instead of jumping through zero. There is
no generic lazy resolver because preserving an unknown ABI while invoking C is
not generally possible.

The successful memfd remains open. This is required for stable pathname
identity across several archives: closing descriptor 3 and reopening another
DSO as descriptor 3 can make glibc reuse the first `/proc/self/fd/3` loader
object. `MFD_CLOEXEC` prevents leakage across `exec`; one descriptor remains
open until process exit. The `RTLD_NODELETE` handle is never passed to
`dlclose`, so all published function targets remain valid.

## Initialization Choice

An executable `.preinit_array` entry initially appeared closest to a normal
dependency. Differential testing showed that reentrant `dlopen` during glibc's
preinit traversal can map and initialize the nested DSO and then crash startup
after the preinit callback returns. The production path therefore uses sorted
`.init_array.00099`, a loader-safe phase.

This means embedded constructors run after constructors of already present
`DT_NEEDED` DSOs, but before ordinary application constructors. It is not an
exact reproduction of the dependency graph's constructor topological order.

## Adding Architectures

ELF compatibility checks and generated code are separated conceptually from
the x86-64 assembly emitter. A new backend must define its own transparent
branch sequence, relocation model, function-entry requirements, and ABI tests.
The parser rejects every machine other than `EM_X86_64`; there is no fallback
that pretends an unknown architecture works.
