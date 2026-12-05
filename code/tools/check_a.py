#!/usr/bin/env python3
"""Check Lab5 A using real syscall/trap code and an explicit temporary launch driver."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

CODE = Path(__file__).resolve().parents[1]
EVIDENCE = CODE.parent / "report/evidence/A-lab5"
CASES = [
    ("probe", 0, "lab5_a_probe", 0),
    ("hello", 1, "hello", 0),
    ("pgdir", 2, "pgdir", 0),
    ("softint", 3, "softint", 0),
    ("badsegment", 4, "badsegment", -10),
    ("faultread", 5, "faultread", -9),
    ("faultreadkernel", 6, "faultreadkernel", -9),
    ("badcsr", 7, "lab5_a_probe", -9),
    ("usersret", 8, "lab5_a_probe", -9),
    ("userbreak", 9, "lab5_a_probe", -9),
    ("kernelread64", 10, "lab5_a_probe", -9),
]


def run(command, log, cwd=CODE, timeout=90, check=True):
    result = subprocess.run(list(map(str, command)), cwd=cwd, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            errors="replace", timeout=timeout)
    (EVIDENCE / log).write_text("$ " + " ".join(map(str, command)) + "\n" +
                                result.stdout + "\n[exit %d]\n" % result.returncode)
    if check and result.returncode:
        raise RuntimeError(f"{log}: exit {result.returncode}\n{result.stdout[-5000:]}")
    return result


def configure_case(work, case):
    name, number, image, exit_code = case
    (work / "tools/lab5_a_case.h").write_text(
        f'#define A_CASE {number}\n#define A_CASE_NAME "{name}"\n'
        f'#define A_IMAGE {image}\n#define A_EXPECTED_EXIT ({exit_code})\n')


def prepare(work):
    shutil.copytree(CODE, work, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns("obj", "bin", ".gdb.in", ".qemu.out", "__pycache__"))
    shutil.copyfile(CODE / "tools/lab5_a_fixture.c", work / "kern/process/proc.c")
    shutil.copyfile(CODE / "tools/lab5_a_user.c", work / "user/lab5_a_probe.c")
    shutil.copyfile(CODE / "tools/lab5_a_user.S", work / "user/libs/lab5_a_registers.S")
    tests = work / "kern/test"
    tests.mkdir(exist_ok=True)
    for name in ["test_lab5.c", "test_lab5.h"]:
        shutil.copyfile(CODE / "tools" / name, tests / name)
    makefile = work / "Makefile"
    text = makefile.read_text()
    marker = "$(call add_files_cc,$(call listf_cc,$(KSRCDIR)),kernel,$(KCFLAGS))"
    assert text.count(marker) == 1
    text = text.replace(marker, "KSRCDIR += kern/test\nKCFLAGS += -Ikern/test\n" + marker)
    text += "\nLDFLAGS += --wrap=trap --wrap=schedule\n"
    makefile.write_text(text)


def symbol(path, name):
    text = subprocess.check_output(["riscv64-unknown-elf-nm", "-n", path], text=True)
    for line in text.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[2] == name:
            return int(fields[0], 16)
    raise RuntimeError("symbol not found: " + name)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--case", choices=[x[0] for x in CASES], action="append")
    parser.add_argument("--skip-host", action="store_true")
    parser.add_argument("--skip-integration", action="store_true")
    parser.add_argument("--qemu", default="qemu-system-riscv64")
    args = parser.parse_args()
    EVIDENCE.mkdir(parents=True, exist_ok=True)
    cache = Path.home() / ".cache/nkuos-lab5/runs"
    cache.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="a-", dir=cache))
    results = []
    if not args.skip_host:
        include = ["libs", "kern/debug", "kern/mm", "kern/process", "kern/trap", "kern/syscall"]
        command = ["gcc", "-D__riscv_xlen=64", "-g", "-O1", "-fno-builtin",
                   "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                   "-Wall", "-Wextra", "-Werror"]
        command += ["-I" + x for x in include]
        command += ["tools/lab5_a_host.c", "kern/syscall/syscall.c", "-o", str(work / "host")]
        run(command, "host-build.log")
        run([work / "host"], "host-check.log")
    if not args.skip_integration:
        build = run(["make", "-j4"], "integration-build.log", check=False)
        (EVIDENCE / "integration.json").write_text(json.dumps({
            "returncode": build.returncode,
            "undefined_symbols": sorted(set(re.findall(r"undefined reference to [`']([^'`]+)'", build.stdout))),
            "scope": "unmodified B/C process implementation is required for the complete kernel"
        }, indent=2) + "\n")
    prepare(work)
    for case in CASES:
        if args.case and case[0] not in args.case:
            continue
        configure_case(work, case)
        run(["make", "-j4", "DEFS=-DDEBUG_GRADE"], f"build-{case[0]}.log", work)
        result = run([args.qemu, "-machine", "virt", "-m", "128M", "-nographic",
                      "-bios", "/usr/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin",
                      "-kernel", "bin/ucore.img"], f"qemu-{case[0]}.log", work, timeout=20)
        expected = f"[A case {case[0]}] exit={case[3]}"
        assert expected in result.stdout and "[Test Syscall] PASS" in result.stdout, result.stdout[-5000:]
        assert "kernel panic at" not in result.stdout, result.stdout[-5000:]
        if case[0] == "probe":
            assert "[A nested]" in result.stdout and "[A timer]" in result.stdout
        if case[0] == "pgdir":
            assert "Sv39 pgdir at" in result.stdout and "L2 [0xffffffffc0000000" in result.stdout
        results.append({"case": case[0], "passed": True, "exit": case[3]})
        print(case[0] + " PASS", flush=True)
    configure_case(work, CASES[0])
    run(["make", "-j4", "DEFS=-DDEBUG_GRADE"], "build-trace-image.log", work)
    user = work / "obj/__user_lab5_a_probe.out"
    kernel = work / "bin/kernel"
    disassembly = subprocess.check_output(["riscv64-unknown-elf-objdump", "-d", kernel], text=True)
    srets = re.findall(r"^\s*([0-9a-f]+):\s+[0-9a-f]+\s+sret\b", disassembly, re.M)
    assert len(srets) == 1, srets
    source_paths = ["kern/syscall/syscall.c", "kern/trap/trap.c", "kern/trap/trapentry.S",
                    "kern/mm/pmm.c", "kern/mm/default_pmm.c", "tools/lab5_a_fixture.c"]
    summary = {"date_utc": datetime.now(timezone.utc).isoformat(), "work": str(work),
               "cases": results, "kernel": str(kernel), "user_elf": str(user),
               "user_ecall": symbol(user, "a_register_ecall"), "kernel_sret": int(srets[0], 16),
               "kernel_entry": symbol(kernel, "__alltraps"),
               "source_sha256": {x: hashlib.sha256((CODE / x).read_bytes()).hexdigest() for x in source_paths},
               "kernel_sha256": hashlib.sha256(kernel.read_bytes()).hexdigest(),
               "fixture_scope": "test-only launch/ELF driver and B/C observation callbacks; real A syscall/trap/restore code"}
    (EVIDENCE / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print("A checks PASS; trace tree: " + str(work), flush=True)


if __name__ == "__main__":
    main()
