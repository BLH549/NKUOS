#!/usr/bin/env python3
"""复用 run.py 的临时镜像，记录真实时间片与包含 SLOB 缓存的页数守恒。"""
import json
from pathlib import Path
import socket
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / "report/evidence/B-lab6"
summary = json.loads((OUT / "summary.json").read_text())
CODE = Path(summary["workspace"]) / "code"
ARCH = "-march=rv64imac_zicsr_zifencei -mabi=lp64"

tick_commands = """
break RR_proc_tick if proc->pid == 3 && proc->time_slice == 1
continue
set $watched = proc
set $queue = &__rq
printf "[tick before] pid=%d slice=%d need=%d queue=%u\\n", $watched->pid, $watched->time_slice, $watched->need_resched, $queue->proc_num
bt 4
finish
printf "[tick after] pid=%d slice=%d need=%d\\n", $watched->pid, $watched->time_slice, $watched->need_resched
if $watched->time_slice != 0 || $watched->need_resched != 1
  quit 2
end
break RR_enqueue if proc == $watched
continue
printf "[enqueue before] slice=%d queue=%u\\n", $watched->time_slice, $queue->proc_num
finish
printf "[enqueue after] slice=%d queue=%u owner=%d\\n", $watched->time_slice, $queue->proc_num, $watched->rq == $queue
if $watched->time_slice != 5 || $watched->rq != $queue
  quit 3
end
break RR_pick_next
continue
finish
set $selected = (struct proc_struct *)$a0
printf "[pick] pid=%d queue=%u\\n", $selected->pid, $queue->proc_num
break RR_dequeue if proc == $selected
continue
finish
printf "[dequeue] pid=%d queue=%u owner_null=%d\\n", $selected->pid, $queue->proc_num, $selected->rq == 0
if $selected->rq != 0
  quit 4
end
break proc_run if proc == $selected
continue
printf "[switch] from=%d to=%d next_slice=%d\\n", current->pid, proc->pid, proc->time_slice
delete breakpoints
"""

for program in ("priority", "matrix"):
    subprocess.run(["make", "-j4", "build-" + program, "DEFS=" + ARCH], cwd=CODE,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    commands = f"""set pagination off
set confirm off
set remotetimeout 10
file bin/kernel
target remote :{port}
break init_main
continue
set $free_before = free_area.nr_free
set $arena_before = arena_pages
printf "[memory before] free=%u arenas=%u total=%u\\n", $free_before, $arena_before, $free_before + $arena_before
delete breakpoints
"""
    if program == "priority":
        commands += tick_commands
    commands += """
break kmonitor
continue
printf "[memory after] free=%u arenas=%u total=%u\\n", free_area.nr_free, arena_pages, free_area.nr_free + arena_pages
if free_area.nr_free + arena_pages != $free_before + $arena_before
  quit 5
end
printf "[B memory] free pages plus SLOB arenas conserved: PASS\\n"
detach
quit
"""
    command_file = OUT / ("gdb-" + program + ".gdb")
    command_file.write_text(commands)
    with (OUT / ("gdb-" + program + "-serial.log")).open("wb") as serial:
        qemu = subprocess.Popen(["qemu-system-riscv64", "-machine", "virt",
                                 "-nographic", "-bios", "default", "-kernel",
                                 "bin/ucore.img", "-S", "-gdb",
                                 f"tcp:127.0.0.1:{port}"], cwd=CODE,
                                stdin=subprocess.PIPE, stdout=serial,
                                stderr=subprocess.STDOUT)
        try:
            result = subprocess.run(["gdb-multiarch", "-q", "-nx", "-batch", "-x",
                                     str(command_file)], cwd=CODE, text=True,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                    timeout=60)
            (OUT / ("gdb-" + program + ".log")).write_text(result.stdout)
            assert result.returncode == 0, result.stdout
            assert "[B memory] free pages plus SLOB arenas conserved: PASS" in result.stdout
            print("PASS GDB", program, flush=True)
        finally:
            qemu.terminate()
            qemu.wait(timeout=5)
    summary["checks"]["gdb_" + program] = "PASS"
    (OUT / "summary.json").write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n")
