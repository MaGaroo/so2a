#!/usr/bin/env python3
"""End-to-end and differential tests for so2a."""

from __future__ import annotations

import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "tests" / "fixtures"


class TestFailure(RuntimeError):
    pass


def real_tool(name: str) -> str:
    system_tool = Path("/usr/bin") / name
    if system_tool.is_file():
        return str(system_tool)
    found = shutil.which(name)
    if found is None:
        raise TestFailure(f"required tool not found: {name}")
    return found


CC = real_tool("gcc")
CXX = real_tool("g++")
LD = real_tool("ld")
AR = real_tool("ar")
READELF = real_tool("readelf")
NM = real_tool("nm")


def run(
    arguments: list[str | Path],
    *,
    cwd: Path,
    expect: int = 0,
    env: dict[str, str] | None = None,
) -> subprocess.CompletedProcess[str]:
    command = [str(value) for value in arguments]
    process_env = os.environ.copy()
    process_env.pop("LD_LIBRARY_PATH", None)
    process_env.pop("LD_PRELOAD", None)
    process_env.pop("SO2A_DEBUG", None)
    process_env["LC_ALL"] = "C"
    if env:
        process_env.update(env)
    result = subprocess.run(
        command,
        cwd=cwd,
        env=process_env,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if result.returncode != expect:
        rendered = " ".join(command)
        raise TestFailure(
            f"command returned {result.returncode}, expected {expect}: {rendered}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def run_failure(arguments: list[str | Path], *, cwd: Path) -> subprocess.CompletedProcess[str]:
    command = [str(value) for value in arguments]
    result = subprocess.run(
        command,
        cwd=cwd,
        env={**os.environ, "LC_ALL": "C"},
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if result.returncode == 0:
        raise TestFailure(f"command unexpectedly succeeded: {' '.join(command)}")
    return result


def generate(so2a: Path, shared: Path, archive: Path, *extra: str) -> subprocess.CompletedProcess[str]:
    return run(
        [
            so2a,
            shared,
            "-o",
            archive,
            "--cc",
            CC,
            "--ld",
            LD,
            "--ar",
            AR,
            *extra,
        ],
        cwd=archive.parent,
    )


def build_shared(
    source: Path,
    output: Path,
    soname: str,
    *extra: str,
    cxx: bool = False,
) -> None:
    compiler = CXX if cxx else CC
    run(
        [compiler, "-shared", "-fPIC", "-O2", source, f"-Wl,-soname,{soname}", *extra, "-o", output],
        cwd=output.parent,
    )


def assert_contains(text: str, needle: str, context: str) -> None:
    if needle not in text:
        raise TestFailure(f"missing {needle!r} in {context}:\n{text}")


def test_basic(so2a: Path, work: Path) -> tuple[Path, Path, str]:
    shared = work / "libbasic.so.1"
    link_name = work / "libbasic.so"
    archive = work / "libbasic.a"
    build_shared(FIXTURES / "basic.c", shared, "libbasic.so.1")
    link_name.symlink_to(shared.name)
    app_object = work / "basic_app.o"
    run([CC, "-O2", "-flto", "-c", FIXTURES / "basic_app.c", "-o", app_object], cwd=work)

    reference = work / "basic-reference"
    run(
        [CC, app_object, "-L", work, "-Wl,-rpath,$ORIGIN", "-lbasic", "-o", reference],
        cwd=work,
    )
    reference_output = run([reference], cwd=work).stdout
    assert_contains(reference_output, "abi-ok", "reference output")

    inspect = run([so2a, "inspect", shared], cwd=work)
    assert_contains(inspect.stdout, "x86-64 function exports: SUPPORTED", "inspect output")
    generate(so2a, shared, archive)
    duplicate = work / "libbasic-duplicate.a"
    generate(so2a, shared, duplicate)
    if archive.read_bytes() != duplicate.read_bytes():
        raise TestFailure("repeated generation did not produce identical archives")

    manifest = run([so2a, "inspect", archive], cwd=work).stdout
    assert_contains(manifest, "so2a-manifest-v1", "archive manifest")
    match = re.search(r"^force_load_symbol=(.+)$", manifest, re.MULTILINE)
    if match is None:
        raise TestFailure("force-load symbol missing from manifest")
    force_symbol = match.group(1)

    extracted = work / "extracted.so"
    run([so2a, "extract", archive, "-o", extracted], cwd=work)
    if extracted.read_bytes() != shared.read_bytes():
        raise TestFailure("extracted DSO differs from original input")

    embedded = work / "basic-embedded"
    embedded_nopie = work / "basic-embedded-nopie"
    embedded_gc = work / "basic-embedded-gc"
    run([CC, "-flto", app_object, archive, "-ldl", "-o", embedded], cwd=work)
    run([CC, "-no-pie", app_object, archive, "-ldl", "-o", embedded_nopie], cwd=work)
    run([CC, "-Wl,--gc-sections", app_object, archive, "-ldl", "-o", embedded_gc], cwd=work)

    dynamic = run([READELF, "-d", embedded], cwd=work).stdout
    if "libbasic.so" in dynamic:
        raise TestFailure("embedded executable unexpectedly has DT_NEEDED for libbasic")
    if shared.read_bytes() not in embedded.read_bytes():
        raise TestFailure("original shared-object bytes are not present in executable")

    hidden = work / "libbasic.so.1.removed"
    shared.rename(hidden)
    for executable in (embedded, embedded_nopie, embedded_gc):
        output = run([executable], cwd=work).stdout
        if output != reference_output:
            raise TestFailure(f"differential output mismatch for {executable.name}")
    debug = run([embedded], cwd=work, env={"SO2A_DEBUG": "1"})
    assert_contains(debug.stderr, "resolved add ->", "runtime debug output")

    fork_thread = work / "fork-thread"
    run([CC, FIXTURES / "fork_thread_app.c", archive, "-ldl", "-pthread", "-o", fork_thread], cwd=work)
    assert_contains(run([fork_thread], cwd=work).stdout, "fork-thread-ok", "fork/thread output")

    address = work / "address"
    run([CC, "-rdynamic", FIXTURES / "address_app.c", archive, "-ldl", "-o", address], cwd=work)
    address_output = run([address], cwd=work).stdout
    assert_contains(address_output, "pointer-default=proxy", "function-address output")

    symbols = run([NM, "--with-symbol-versions", archive], cwd=work).stdout
    assert_contains(symbols, " add", "archive symbols")
    print("PASS basic ABI, differential, PIE/non-PIE, LTO, GC, fork/thread, extraction")
    return archive, hidden, force_symbol


def test_versions(so2a: Path, work: Path) -> None:
    shared = work / "libversioned.so.1"
    archive = work / "libversioned.a"
    build_shared(
        FIXTURES / "versioned.c",
        shared,
        "libversioned.so.1",
        f"-Wl,--version-script,{FIXTURES / 'versioned.map'}",
    )
    generate(so2a, shared, archive)
    symbols = run([NM, "--with-symbol-versions", archive], cwd=work).stdout
    assert_contains(symbols, "versioned_value@V1", "versioned archive symbols")
    assert_contains(symbols, "versioned_value@@V2", "versioned archive symbols")
    app = work / "versioned-app"
    run([CC, FIXTURES / "versioned_app.c", archive, "-ldl", "-o", app], cwd=work)
    shared.rename(work / "libversioned.so.1.removed")
    assert_contains(run([app], cwd=work).stdout, "old=101 default=202", "version output")
    print("PASS simultaneous GNU default and non-default symbol versions")


def test_unsupported(so2a: Path, work: Path) -> None:
    data = work / "libdata.so"
    tls = work / "libtls.so"
    notype = work / "libnotype.so"
    build_shared(FIXTURES / "data_export.c", data, "libdata.so")
    build_shared(FIXTURES / "tls_export.c", tls, "libtls.so")
    build_shared(FIXTURES / "notype_export.S", notype, "libnotype.so")

    result = run_failure([so2a, data, "-o", work / "bad-data.a"], cwd=work)
    assert_contains(result.stderr, "exported data cannot preserve shared storage", "data diagnostic")
    generate(so2a, data, work / "data-omitted.a", "--allow-unsupported-data-symbols")
    result = run_failure(
        [so2a, tls, "-o", work / "bad-tls.a", "--allow-unsupported-data-symbols"], cwd=work
    )
    assert_contains(result.stderr, "TLS exports require TLS-specific ABI", "TLS diagnostic")
    result = run_failure([so2a, notype, "-o", work / "bad-notype.a"], cwd=work)
    assert_contains(result.stderr, "STT_NOTYPE", "NOTYPE diagnostic")
    notype_archive = work / "notype.a"
    generate(so2a, notype, notype_archive, "--treat-symbol-as-function", "ambiguous_entry")
    app = work / "notype-app"
    run([CC, FIXTURES / "notype_app.c", notype_archive, "-ldl", "-o", app], cwd=work)
    notype.rename(work / "libnotype.so.removed")
    assert_contains(run([app], cwd=work).stdout, "notype=31", "NOTYPE override output")

    malformed = work / "malformed.so"
    malformed.write_bytes(b"\x7fELF\x02\x01\x01")
    result = run_failure([so2a, "inspect", malformed], cwd=work)
    assert_contains(result.stderr, "too small", "malformed ELF diagnostic")
    wrong_class = work / "wrong-class.so"
    wrong = bytearray(data.read_bytes())
    wrong[4] = 1
    wrong_class.write_bytes(wrong)
    result = run_failure([so2a, "inspect", wrong_class], cwd=work)
    assert_contains(result.stderr, "only ELF64", "wrong-class diagnostic")
    print("PASS explicit data/TLS/NOTYPE/platform/malformed rejection and override")


def test_semantics(so2a: Path, work: Path) -> None:
    cases = [
        ("ifunc", "ifunc.c", "ifunc_app.c", False, "ifunc=909"),
        ("weak", "weak.c", "weak_app.c", False, "weak=77 anchor=20"),
        ("visibility", "visibility.c", "visibility_app.c", False, "visibility=41/42"),
        ("cpp", "cpp.cpp", "cpp_app.cpp", True, "exception=caught"),
    ]
    for name, library_source, app_source, cxx, expected in cases:
        shared = work / f"lib{name}.so"
        archive = work / f"lib{name}.a"
        build_shared(FIXTURES / library_source, shared, f"lib{name}.so", cxx=cxx)
        generate(so2a, shared, archive)
        app = work / f"{name}-app"
        compiler = CXX if cxx else CC
        run([compiler, FIXTURES / app_source, archive, "-ldl", "-o", app], cwd=work)
        shared.rename(work / f"lib{name}.so.removed")
        assert_contains(run([app], cwd=work).stdout, expected, f"{name} output")
    print("PASS IFUNC, weak binding, visibility filtering, and C++ exception unwinding")


def test_force_and_weak_extraction(so2a: Path, work: Path) -> None:
    shared = work / "libside.so"
    archive = work / "libside.a"
    build_shared(FIXTURES / "side_effect.c", shared, "libside.so")
    generate(so2a, shared, archive)
    manifest = run([so2a, "inspect", archive], cwd=work).stdout
    force = re.search(r"^force_load_symbol=(.+)$", manifest, re.MULTILINE)
    if force is None:
        raise TestFailure("side-effect manifest has no force symbol")
    normal = work / "side-normal"
    forced = work / "side-forced"
    run([CC, FIXTURES / "no_call_app.c", archive, "-ldl", "-o", normal], cwd=work)
    run(
        [CC, FIXTURES / "no_call_app.c", archive, "-ldl", f"-Wl,-u,{force.group(1)}", "-o", forced],
        cwd=work,
    )
    shared.rename(work / "libside.so.removed")
    if run([normal], cwd=work).stdout != "":
        raise TestFailure("archive was unexpectedly extracted without a reference")
    forced_output = run([forced], cwd=work).stdout
    assert_contains(forced_output, "embedded-side-effect", "force-load output")
    assert_contains(forced_output, "embedded-destructor", "embedded DSO destructor output")

    weak_app = work / "weak-reference-only"
    run([CC, FIXTURES / "weak_reference_app.c", archive, "-ldl", "-o", weak_app], cwd=work)
    assert_contains(run([weak_app], cwd=work).stdout, "unresolved", "weak-only extraction")

    reverse = run_failure(
        [CC, archive, FIXTURES / "side_effect_app.c", "-ldl", "-o", work / "reverse"], cwd=work
    )
    assert_contains(reverse.stderr, "side_effect_anchor", "reverse archive-order failure")
    print("PASS force-load, no-reference, weak-only, and ordinary archive-order semantics")


def test_multiple(so2a: Path, work: Path) -> None:
    archives: list[Path] = []
    for name in ("x", "y"):
        shared = work / f"lib{name}.so"
        archive = work / f"lib{name}.a"
        build_shared(FIXTURES / f"lib{name}.c", shared, f"lib{name}.so")
        generate(so2a, shared, archive)
        shared.rename(work / f"lib{name}.so.removed")
        archives.append(archive)
    app = work / "multiple-app"
    run([CC, FIXTURES / "multiple_app.c", *archives, "-ldl", "-o", app], cwd=work)
    assert_contains(run([app], cwd=work).stdout, "multiple=700", "multiple archive output")
    manifests = [run([so2a, "inspect", archive], cwd=work).stdout for archive in archives]
    ids = [re.search(r"^internal_id=(.+)$", value, re.MULTILINE).group(1) for value in manifests]  # type: ignore[union-attr]
    if ids[0] == ids[1]:
        raise TestFailure("two embedded libraries received the same internal ID")
    print("PASS multiple generated archives and namespaced internals")


def test_origin_dependency(so2a: Path, work: Path) -> None:
    origin_dir = work / "origin-layout"
    private_dir = origin_dir / "private"
    private_dir.mkdir(parents=True)
    private = private_dir / "libprivate.so.1"
    build_shared(FIXTURES / "private_dep.c", private, "libprivate.so.1")
    (private_dir / "libprivate.so").symlink_to(private.name)
    shared = origin_dir / "liborigin.so"
    build_shared(
        FIXTURES / "origin.c",
        shared,
        "liborigin.so",
        "-L",
        str(private_dir),
        "-lprivate",
        "-Wl,-rpath,$ORIGIN/private",
    )
    inspection = run([so2a, "inspect", shared], cwd=work).stdout
    assert_contains(inspection, "loading from /proc/self/fd/N changes", "$ORIGIN warning")
    archive = work / "liborigin.a"
    generate(so2a, shared, archive)
    app = work / "origin-app"
    run([CC, FIXTURES / "origin_app.c", archive, "-ldl", "-o", app], cwd=work)
    shared.rename(origin_dir / "liborigin.so.removed")
    failure = run_failure([app], cwd=work)
    assert_contains(failure.stderr, "libprivate.so.1", "$ORIGIN runtime diagnostic")
    output = run([app], cwd=work, env={"LD_LIBRARY_PATH": str(private_dir)}).stdout
    assert_contains(output, "origin=515", "ordinary dependency lookup")
    print("PASS $ORIGIN warning/failure and ordinary dependency loading")


def test_reentrant_constructor_limitation(so2a: Path, work: Path) -> None:
    shared = work / "libreentrant.so"
    archive = work / "libreentrant.a"
    build_shared(FIXTURES / "reentrant_ctor.c", shared, "libreentrant.so")
    generate(so2a, shared, archive)
    normal = work / "reentrant-normal"
    exported = work / "reentrant-rdynamic"
    run([CC, FIXTURES / "reentrant_app.c", archive, "-ldl", "-o", normal], cwd=work)
    run([CC, "-rdynamic", FIXTURES / "reentrant_app.c", archive, "-ldl", "-o", exported], cwd=work)
    shared.rename(work / "libreentrant.so.removed")
    assert_contains(run([normal], cwd=work).stdout, "ctor-call=66", "normal constructor call")
    failure = run_failure([exported], cwd=work)
    assert_contains(failure.stderr, "proxy called before", "reentrant constructor diagnostic")
    print("PASS constructor reentrancy regression is deterministic and explicitly diagnosed")


def test_optional_linkers(basic_archive: Path, work: Path) -> None:
    for linker in ("lld", "gold"):
        executable = work / f"basic-{linker}"
        result = subprocess.run(
            [CC, f"-fuse-ld={linker}", FIXTURES / "basic_app.c", basic_archive, "-ldl", "-o", executable],
            cwd=work,
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        if result.returncode == 0:
            assert_contains(run([executable], cwd=work).stdout, "abi-ok", f"{linker} output")
            print(f"PASS optional final linker: {linker}")
        else:
            print(f"SKIP optional final linker: {linker} unavailable")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: run_tests.py /path/to/so2a", file=sys.stderr)
        return 2
    so2a = Path(sys.argv[1]).resolve()
    if not so2a.is_file():
        print(f"so2a executable not found: {so2a}", file=sys.stderr)
        return 2
    try:
        with tempfile.TemporaryDirectory(prefix="so2a-tests-") as directory:
            work = Path(directory)
            basic_archive, _removed_shared, _force = test_basic(so2a, work)
            test_versions(so2a, work)
            test_unsupported(so2a, work)
            test_semantics(so2a, work)
            test_force_and_weak_extraction(so2a, work)
            test_multiple(so2a, work)
            test_origin_dependency(so2a, work)
            test_reentrant_constructor_limitation(so2a, work)
            test_optional_linkers(basic_archive, work)
    except (TestFailure, OSError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("All so2a tests passed.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
