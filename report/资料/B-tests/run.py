#!/usr/bin/env python3
"""在 WSL/Linux 验证 B 的真实源码，所有集成补丁仅应用到临时副本。"""
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile
import time
import difflib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / "report/evidence/B-lab6"
OUT.mkdir(parents=True, exist_ok=True)
CACHE = Path.home() / ".cache/nkuos-lab6-b"
CACHE.mkdir(parents=True, exist_ok=True)
WORK = Path(tempfile.mkdtemp(prefix="run-", dir=CACHE))
CODE = WORK / "code"
ARCH = "-march=rv64imac_zicsr_zifencei -mabi=lp64"
KINCLUDES = ["libs", *["kern/" + x for x in
             ("debug", "driver", "trap", "mm", "libs", "sync", "fs",
              "process", "schedule", "syscall")]]
summary = {"workspace": str(WORK), "checks": {}, "base": None}


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args])


def run(cmd, log, cwd=CODE, allowed=(0,)):
    print("RUN", log, flush=True)
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True)
    (OUT / log).write_text("$ " + " ".join(map(str, cmd)) + "\n" + p.stdout)
    assert p.returncode in allowed, f"{log}: exit {p.returncode}"
    return p


def boot(name, expected, log=None):
    log = log or f"rr-{name}.log"
    run(["make", "-j4", f"build-{name}", f"DEFS={ARCH}"], f"build-{name}.log")
    cmd = ["qemu-system-riscv64", "-machine", "virt", "-m", "128M",
           "-nographic", "-bios", "default", "-kernel", "bin/ucore.img"]
    path = OUT / log
    with path.open("wb") as stream:
        p = subprocess.Popen(cmd, cwd=CODE, stdout=stream, stderr=subprocess.STDOUT,
                             stdin=subprocess.PIPE)
        try:
            deadline = time.monotonic() + 75
            while time.monotonic() < deadline:
                text = path.read_text(errors="replace")
                if "kernel panic at" in text or "user panic at" in text:
                    raise AssertionError(f"{log}: panic")
                if "init check memory pass." in text:
                    assert all(x in text for x in expected), log
                    assert "sched class: RR_scheduler" in text
                    assert "[Test RR Scheduler] PASS" in text
                    summary["checks"][name] = "PASS"
                    print("PASS", name, flush=True)
                    return text
                if p.poll() is not None:
                    raise AssertionError(f"{log}: QEMU exited {p.returncode}")
                time.sleep(0.15)
            raise AssertionError(f"{log}: timeout")
        finally:
            if p.poll() is None:
                p.terminate()
            try:
                p.wait(timeout=3)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()


def main():
    summary["base"] = git("rev-parse", "HEAD").decode().strip()
    archive = git("archive", "HEAD", "code")
    with tarfile.open(fileobj=io.BytesIO(archive)) as source:
        source.extractall(WORK, filter="data")
    b_files = ["kern/process/proc.c", "kern/schedule/default_sched.c"]
    summary["source_sha256"] = {}
    for name in b_files:
        text = (ROOT / "code" / name).read_text()
        (CODE / name).write_text(text)
        summary["source_sha256"][name] = hashlib.sha256(text.encode()).hexdigest()

    env_cmd = ["bash", "-lc", "uname -sr; cat /etc/os-release; "
               "riscv64-unknown-elf-gcc --version | head -n 1; "
               "qemu-system-riscv64 --version | head -n 1; "
               "gdb-multiarch --version | head -n 1; gcc --version | head -n 1"]
    run(env_cmd, "environment.log")
    for name in b_files:
        cmd = ["riscv64-unknown-elf-gcc", "-mcmodel=medany", "-O2", "-std=gnu99",
               "-fno-builtin", "-Wall", "-Werror", "-Wno-unused", "-nostdinc",
               *ARCH.split(), "-g", *["-I" + x for x in KINCLUDES],
               "-c", name, "-o", str(WORK / (Path(name).stem + ".o"))]
        run(cmd, "compile-" + Path(name).stem + ".log")
    summary["checks"]["compile_b"] = "PASS"

    host = WORK / "rr-test"
    run(["gcc", "-O1", "-g", "-fno-builtin", "-nostdinc", "-Wall", "-Werror",
         "-Wno-unused", "-D__riscv_xlen=64", "-fsanitize=address,undefined",
         "-fno-omit-frame-pointer", "-no-pie", *["-I" + x for x in KINCLUDES],
         str(HERE / "rr_test.c"), "kern/schedule/default_sched.c", "-o", str(host)],
        "host-build.log")
    run([str(host)], "host-rr.log")
    for mode in ("duplicate", "wrong-queue", "double-dequeue"):
        run([str(host), mode], f"host-{mode}.log", allowed=(77,))
    summary["checks"]["host_rr"] = "PASS"

    # C 的源码在正式目录保持原样；集成依赖取本组已经完成的普通页复制版本。
    patch = []
    mm_names = [f"kern/mm/{x}.c" for x in ("default_pmm", "pmm", "vmm", "kmalloc")]
    for name in mm_names:
        target = CODE / name
        before = target.read_text()
        after = git("show", f"c78dbb8:code/{name}").decode()
        target.write_text(after)
        patch.extend(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
                                         fromfile="a/" + name, tofile="b/" + name))
    (OUT / "memory-prerequisites.patch").write_text("".join(patch))
    summary["temporary_dependencies"] = {"commit": "c78dbb8", "files": mm_names}
    # QEMU 8.2 在写入 satp 后立即按新页表取指，需要启动阶段的临时恒等映射。
    entry = CODE / "kern/init/entry.S"
    before = entry.read_text()
    after = git("show", "c78dbb8:code/kern/init/entry.S").decode()
    entry.write_text(after)
    (OUT / "boot-prerequisite.patch").write_text("".join(difflib.unified_diff(
        before.splitlines(True), after.splitlines(True),
        fromfile="a/kern/init/entry.S", tofile="b/kern/init/entry.S")))
    summary["temporary_dependencies"]["files"].append("kern/init/entry.S")

    # 原始评分不改测试或断言，记录尚未实现 Stride 时的实际结果。
    p = run(["make", "grade", "GDB=gdb-multiarch", f"DEFS={ARCH}"],
            "official-grade.log", allowed=(0, 2))
    summary["official_grade_pass"] = p.returncode == 0
    if p.returncode != 0:
        diagnostic = run(["make", "-j4", "build-priority", f"DEFS={ARCH}"],
                         "official-grade-build.log", cwd=Path("/tmp/lab6_grade"),
                         allowed=(2,))
        assert "undefined reference to `stride_sched_class'" in diagnostic.stdout
        summary["official_grade_dependency"] = "stride_sched_class is not implemented"

    # 教师 RR 用例单独运行；明确不计作完整 make grade 的成绩。
    run(["python3", "tools/inject.py", str(CODE)], "inject-rr.log")
    sched = CODE / "kern/schedule/sched.c"
    sched.write_text(sched.read_text().replace("test_lab6_stride_scheduler();", ""))
    proc = CODE / "kern/process/proc.c"
    normal_proc = proc.read_text()
    wrapper, tests = (HERE / "proc_test.inc").read_text().split("static void b_test_proc(void)", 1)
    test_proc = normal_proc
    for real, mock in (("kmalloc", "b_test_kmalloc"),
                       ("alloc_pages", "b_test_alloc_pages"),
                       ("mm_create", "b_test_mm_create"),
                       ("dup_mmap", "b_test_dup_mmap")):
        test_proc = re.sub(r"\b" + real + r"\(", mock + "(", test_proc)
    test_proc = test_proc.replace("alloc_page()", "b_test_alloc_pages(1)")
    test_proc = test_proc.replace("//lab6 function1-1", wrapper +
                                  "\nstatic void b_test_proc(void);\n//lab6 function1-1", 1)
    test_proc = test_proc.replace("    current = idleproc;", "    current = idleproc;\n    b_test_proc();", 1)
    test_proc += "\nstatic void b_test_proc(void)" + tests
    proc.write_text(test_proc)
    boot("hello", ["Hello world!!", "[B PCB] allocation failure: PASS",
                   "[B fork] page table failure, partial-copy cleanup, resource balance: PASS",
                   "[B thread] protected kernel frame and inherited user stack: PASS"],
         "pcb-and-failure-injection.log")
    proc.write_text(normal_proc)
    for name, expected in (
        ("exit", "exit pass."), ("testbss", "testbss may pass."),
        ("forktest", "forktest pass."), ("badarg", "badarg pass."),
        ("yield", "yield pass."), ("matrix", "matrix pass."),
        ("spin", "spin may pass."), ("waitkill", "kill child1 ok."),
        ("forktree", "I am '1111'"), ("priority", "sched result:")
    ):
        text = boot(name, [expected])
        if name == "priority":
            rows = re.findall(r"child pid (\d+), acc (\d+), time (\d+)", text)
            rows = sorted((int(pid), int(acc), int(ms)) for pid, acc, ms in rows)
            assert len(rows) == 5
            summary["rr_priority"] = [{"pid": p, "priority": i + 1, "acc": a,
                                       "time_ms": t, "ratio": a / rows[0][1]}
                                      for i, (p, a, t) in enumerate(rows)]
    (OUT / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n")
    print(json.dumps(summary, ensure_ascii=False, indent=2), flush=True)


if __name__ == "__main__":
    try:
        main()
    finally:
        (OUT / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n")
