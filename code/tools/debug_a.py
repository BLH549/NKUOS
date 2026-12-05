#!/usr/bin/env python3
"""Drive make debug / make gdb to trace QEMU translation and U->S->U execution."""
import json
import os
from pathlib import Path
import re
import select
import signal
import socket
import subprocess
import time

EVIDENCE = Path(__file__).resolve().parents[2] / "report/evidence/A-lab5"


class Debugger:
    def __init__(self, command, log_name, work, env=None, pidfile=None):
        self.log = (EVIDENCE / log_name).open("w")
        self.log.write("$ " + " ".join(map(str, command)) + "\n")
        self.log.flush()
        self.process = subprocess.Popen(command, cwd=work, env=env, stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        start_new_session=True)
        self.buffer = b""
        self.prompt = b"(gdb) "
        self.pidfile = pidfile
        self.wait()
        self.command("set pagination off")
        self.command("set confirm off")
        self.command("set print thread-events off")

    def send(self, command):
        self.log.write("\n(gdb) " + command + "\n")
        self.log.flush()
        self.process.stdin.write((command + "\n").encode())
        self.process.stdin.flush()

    def wait(self, timeout=35):
        deadline = time.monotonic() + timeout
        while self.prompt not in self.buffer:
            if time.monotonic() > deadline:
                raise TimeoutError("GDB prompt timeout; see " + self.log.name)
            ready, _, _ = select.select([self.process.stdout], [], [], 0.2)
            if ready:
                chunk = os.read(self.process.stdout.fileno(), 65536)
                if not chunk:
                    raise RuntimeError("GDB exited: " + self.buffer.decode(errors="replace"))
                self.buffer += chunk
        before, self.buffer = self.buffer.split(self.prompt, 1)
        text = before.decode(errors="replace")
        self.log.write(text + "(gdb) ")
        self.log.flush()
        return text

    def command(self, command):
        self.send(command)
        return self.wait()

    def value(self, expression):
        output = self.command("p/x " + expression)
        match = re.search(r"\$\d+ = (0x[0-9a-fA-F]+|[0-9]+)", output)
        if not match:
            raise RuntimeError("Cannot parse GDB value: " + output)
        return int(match[1], 0)

    def interrupt(self):
        pid = int(self.pidfile.read_text())
        os.kill(pid, signal.SIGINT)
        return self.wait()

    def stop(self):
        if self.process.poll() is None:
            try:
                os.killpg(self.process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        self.process.wait(timeout=5)
        self.log.close()


def guest_state(gdb):
    return {name: gdb.value("$" + name)
            for name in ["pc", "sp", "a0", "a1", "sstatus", "sepc", "scause", "sscratch"]}


def host_state(gdb):
    return {name: gdb.value("$a_env->" + name)
            for name in ["pc", "priv", "mstatus", "sepc", "scause", "sscratch"]} | {
                "a0": gdb.value("$a_env->gpr[10]"), "sp": gdb.value("$a_env->gpr[2]")}


def main():
    summary = json.loads((EVIDENCE / "summary.json").read_text())
    qemu = json.loads((EVIDENCE / "qemu-debug.json").read_text())
    work = Path(summary["work"])
    user_pc, sret_pc = summary["user_ecall"], summary["kernel_sret"]
    host_pid = work / "host-gdb.pid"
    wrapper = work / "tools/a-host-qemu"
    wrapper.write_text('''#!/usr/bin/python3
import os, sys
from pathlib import Path
Path(%r).write_text(str(os.getpid()))
args = []; original = sys.argv[1:]; index = 0
while index < len(original):
    arg = original[index]
    if arg == '-device' and original[index + 1].startswith('loader,'):
        fields = dict(x.split('=', 1) for x in original[index + 1].split(',')[1:])
        args += ['-kernel', fields['file']]; index += 2
    elif arg == '-bios' and original[index + 1] == 'default':
        args += ['-bios', '/usr/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin']; index += 2
    else:
        args.append(arg); index += 1
os.execvp('gdb', ['gdb', '-q', '-nx', '--args', %r] + args)
''' % (str(host_pid), qemu["binary"]))
    wrapper.chmod(0o755)
    bindir = work / "tools/a-gdb-bin"
    bindir.mkdir(exist_ok=True)
    link = bindir / "riscv64-unknown-elf-gdb"
    if not link.exists():
        link.symlink_to("/usr/bin/gdb-multiarch")
    environment = os.environ.copy()
    environment["PATH"] = str(bindir) + os.pathsep + environment["PATH"]
    with socket.socket() as check:
        check.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        check.bind(("127.0.0.1", 1234))
    host = guest = None
    stages = {}
    try:
        host = Debugger(["make", "--no-print-directory", "debug", "DEFS=-DDEBUG_GRADE",
                         "QEMU=" + str(wrapper)], "gdb-host.log", work, pidfile=host_pid)
        for signame in ["SIGUSR1", "SIGUSR2", "SIGPIPE"]:
            host.command("handle " + signame + " nostop noprint pass")
        host.send("run")
        for _ in range(100):
            listening = any(line.split()[1].endswith(":04D2") and line.split()[3] == "0A"
                            for line in Path("/proc/net/tcp").read_text().splitlines()[1:])
            if listening:
                break
            time.sleep(0.1)
        else:
            raise RuntimeError("QEMU GDB stub did not listen on port 1234")
        guest = Debugger(["make", "--no-print-directory", "gdb"], "gdb-guest.log", work,
                         env=environment)
        missing = guest.command("info address a_register_ecall")
        assert "No symbol" in missing, missing
        guest.command("add-symbol-file " + summary["user_elf"] + " 0x800020")
        guest.command(f"hbreak *0x{user_pc:x}")
        guest.send("continue")
        guest.wait()
        stages["user_before_ecall"] = guest_state(guest)
        assert stages["user_before_ecall"]["pc"] == user_pc
        assert stages["user_before_ecall"]["a0"] == 18
        print("guest at user ECALL", flush=True)

        host.interrupt()
        host.command(f"break trans_ecall if ctx->base.pc_next == 0x{user_pc:x}")
        host.command(f"break riscv_raise_exception if exception == 8 && env->priv == 0 && env->pc == 0x{user_pc:x}")
        host.command("break riscv_cpu_do_interrupt if cs->exception_index == 8 && ((RISCVCPU *)cs)->env.priv == 0")
        host.send("continue")
        guest.command("delete breakpoints")
        # QEMU/GDB single-step may cross an entire synchronous trap. Stop at
        # its architectural destination instead of assuming si stops there.
        guest.command(f"hbreak *0x{summary['kernel_entry']:x} if $scause == 8")
        guest.send("continue")

        output = host.wait()
        assert "trans_ecall" in output, output
        stages["ecall_translation_pc"] = host.value("ctx->base.pc_next")
        host.command("bt 5")
        host.command("step")
        host.command("bt 5")
        host.command("finish")
        host.command("finish")
        host.send("continue")
        output = host.wait()
        assert "riscv_raise_exception" in output, output
        host.command("set $a_env = env")
        stages["ecall_runtime_before"] = host_state(host)
        host.command("bt 6")
        host.send("continue")
        output = host.wait()
        assert "riscv_cpu_do_interrupt" in output, output
        host.command("finish")
        stages["ecall_runtime_after"] = host_state(host)
        assert stages["ecall_runtime_after"]["priv"] == 1
        assert stages["ecall_runtime_after"]["sepc"] == user_pc
        assert stages["ecall_runtime_after"]["pc"] == summary["kernel_entry"]
        host.send("continue")
        guest.wait()
        stages["guest_trap_entry"] = guest_state(guest)
        assert stages["guest_trap_entry"]["pc"] == summary["kernel_entry"]
        assert stages["guest_trap_entry"]["scause"] == 8
        assert stages["guest_trap_entry"]["sepc"] == user_pc

        guest.command("delete breakpoints")
        guest.command(f"hbreak *0x{sret_pc:x}")
        guest.send("continue")
        guest.wait()
        stages["guest_before_sret"] = guest_state(guest)
        assert stages["guest_before_sret"]["pc"] == sret_pc
        assert stages["guest_before_sret"]["sepc"] == user_pc + 4
        assert stages["guest_before_sret"]["a0"] == 73
        print("guest at SRET with syscall result 73", flush=True)

        host.interrupt()
        host.command("delete breakpoints")
        host.command(f"break trans_sret if ctx->base.pc_next == 0x{sret_pc:x}")
        host.command(f"break helper_sret if env->priv == 1 && env->sepc == 0x{user_pc+4:x}")
        host.send("continue")
        guest.command("delete breakpoints")
        guest.command(f"hbreak *0x{user_pc+4:x}")
        guest.send("continue")
        output = host.wait()
        assert "trans_sret" in output, output
        stages["sret_translation_pc"] = host.value("ctx->base.pc_next")
        host.command("bt 5")
        host.command("finish")
        host.send("continue")
        output = host.wait()
        assert "helper_sret" in output, output
        host.command("set $a_env = env")
        stages["sret_runtime_before"] = host_state(host)
        host.command("bt 5")
        # A helper returns through generated TCG code, whose frame is not a
        # reliable target for GDB finish. Stop at the helper's own return line.
        helper_source = Path(qemu["source"]) / "target/riscv/op_helper.c"
        source_lines = helper_source.read_text().splitlines()
        helper_start = next(i for i, line in enumerate(source_lines)
                            if line.startswith("target_ulong helper_sret("))
        return_line = next(i + 1 for i in range(helper_start, len(source_lines))
                           if source_lines[i].strip() == "return retpc;")
        host.command(f"tbreak {helper_source}:{return_line}")
        host.send("continue")
        output = host.wait()
        assert "return retpc" in output, output
        stages["sret_helper_target"] = host.value("retpc")
        stages["sret_helper_return_line"] = return_line
        stages["sret_runtime_after"] = host_state(host)
        assert stages["sret_runtime_after"]["priv"] == 0
        assert stages["sret_helper_target"] == user_pc + 4
        host.command("delete breakpoints")
        host.send("continue")
        guest.wait()
        stages["user_after_sret"] = guest_state(guest)
        assert stages["user_after_sret"]["pc"] == user_pc + 4
        assert stages["user_after_sret"]["a0"] == 73
        assert stages["user_after_sret"]["sp"] == stages["user_before_ecall"]["sp"]
        stages["result"] = "PASS"
        (EVIDENCE / "dual-gdb.json").write_text(json.dumps(stages, indent=2) + "\n")
        print("ECALL/SRET translation and runtime U->S->U PASS", flush=True)
    finally:
        if host is not None:
            try:
                host.interrupt()
                host.command("kill")
            except (TimeoutError, RuntimeError, ProcessLookupError):
                pass
        if guest is not None:
            guest.stop()
        if host is not None:
            host.stop()


if __name__ == "__main__":
    main()
