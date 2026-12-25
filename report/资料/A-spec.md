# A · 调度框架、时钟中断与陷入/系统调用接口规格

柯云超，2413575。分支：`lab6`。基线：`b7cc94d`（原始导入 `9941e11`）。日期：2026-12-25。

源码路径相对于仓库根目录下的 `code/`。详细设计与联调验证见 [A-调度框架与时钟切换.md](A-调度框架与时钟切换.md)，提示词与迭代记录见 [prompt.md](../prompt.md)，截图采集步骤见 [A-截图操作指南.md](A-截图操作指南.md)。

## 1. 端到端控制流契约

```text
[时钟硬件到期 / 用户 ecall]
  → kern/trap/trapentry.S: __alltraps / SAVE_ALL
      U 态: csrrw sp, sscratch, sp 原子切至内核栈；清零 sscratch；压栈 36×8=288B trapframe
      S 态: sscratch==0，沿当前内核栈继续压栈
  → kern/trap/trap.c: trap(tf) → trap_dispatch(tf)
      ├─ (intptr_t)tf->cause < 0 → interrupt_handler(tf)
      │    └─ IRQ_S_TIMER:
      │         1) clock_set_next_event()       预约下一次 SBI 定时事件
      │         2) ticks++                      更新全局节拍（sys_gettime = ticks * 10 ms）
      │         3) if (current) sched_class_proc_tick(current)
      │              ├─ current != idleproc → sched_class->proc_tick(rq, current)
      │              │    (扣减 time_slice；耗尽时置 current->need_resched = 1)
      │              └─ current == idleproc → current->need_resched = 1
      └─ (intptr_t)tf->cause >= 0 → exception_handler(tf)
           ├─ CAUSE_USER_ECALL: tf->epc += 4; syscall()
           │    └─ kern/syscall/syscall.c: 64 位边界校验 → syscalls[num](arg) → tf->gpr.a0
           │       (含 Lab 5 九个调用 + SYS_gettime(17) + SYS_lab6_set_priority(255))
           ├─ S 态 ebreak/非法指令: 兼容 ebreak kernel_execve (a7=10,a0=SYS_exec) 及 16/32 位推进
           └─ 其他 U 态异常: 打印 trapframe，置 current->flags |= PF_EXITING
  → kern/trap/trap.c: trap() 返回边界（仅当 !in_kernel）
      ├─ if (current->flags & PF_EXITING) do_exit(-E_KILLED)
      └─ if (current->need_resched) schedule()
           └─ kern/schedule/sched.c: schedule()（local_intr_save 临界区）
                1) current->need_resched = 0
                2) if (current->state == PROC_RUNNABLE) sched_class_enqueue(current)
                3) if ((next = sched_class_pick_next()) != NULL) sched_class_dequeue(next)
                4) if (next == NULL) next = idleproc
                5) next->runs++; if (next != current) proc_run(next)
                     └─ kern/process/switch.S: switch_to(&prev->context, &next->context)
                          保存旧 ra/sp/s0..s11，加载新 ra/sp/s0..s11，ret 切入新内核栈
  → kern/trap/trapentry.S: __trapret / RESTORE_ALL → sret
      返回 U 态: sscratch = sp + 36*REGBYTES；恢复 sstatus(清 SIE)/sepc/x1,x3..x31/x2；sret
      返回 S 态: sscratch = 0；恢复现场并 sret
```

## 2. 分工 A 维护的 5 个文件接口总表

| 文件 | 核心函数 / 符号 | 输入与前置条件 | 输出、状态转换与不变式 |
| --- | --- | --- | --- |
| `kern/schedule/sched.c` | `sched_init()`、`wakeup_proc()`、`sched_class_proc_tick()`、`schedule()` | `sched_init()` 需在 `proc_init()` 之前由 `kern_init()` 调用；`schedule()` 可由 `trap()`、`cpu_idle()`、`do_wait()`、`do_exit()` 调用 | 维护全局唯一不变式：**当前运行进程（`current`）与 `idleproc` 永不同时位于 `rq` 中**。`schedule()` 全程关中断；仅将 `PROC_RUNNABLE` 且非 `idleproc` 的 `current` 重新入队；选中 `next` 后立即出队；空队列回退 `idleproc`。保留 `#include <default_sched.h>` 与单一 `sched_init()` 定义供 `tools/inject.py` 注入 `test_lab6_*`。 |
| `kern/process/switch.S` | `switch_to(from, to)` | `a0 = &prev->context`，`a1 = &next->context`，须在关中断下由 `proc_run()` 调用 | 按 `struct context` 14 槽位（`ra, sp, s0..s11`）原位保存与恢复，最终执行 `ret`。新进程首次调度跳入 `forkret`，已运行进程返回其上次 `switch_to` 调用后一条指令。 |
| `kern/trap/trap.c` | `interrupt_handler(tf)`（`//lab6 function1-2 2413575`） | 由 `trap_dispatch()` 在 `(intptr_t)tf->cause < 0` 时调用 | 剥离最高位中断标志；保留全部 `IRQ_*` 分支；`IRQ_S_TIMER` 依次完成 `clock_set_next_event()`、`ticks++`、以及 `current != NULL` 时的 `sched_class_proc_tick(current)`。不调用 `print_ticks()`，避免 `-DDEBUG_GRADE` 下在 100 ticks 时误 `panic` 中断 `priority` 测试（需 >200 ticks）。 |
| `kern/trap/trap.c` | `exception_handler(tf)` | 由 `trap_dispatch()` 在 `(intptr_t)tf->cause >= 0` 时调用 | `CAUSE_USER_ECALL` 先 `tf->epc += 4` 再调用 `syscall()`；兼容 S 态 `ebreak`（`a7=10, a0=SYS_exec`）的 `kernel_execve_ret` 与 Lab 3 压缩/32 位指令推进；其余 U 态异常置 `PF_EXITING` 延迟退出，未处理 S 态异常 `panic`。 |
| `kern/trap/trapentry.S` | `SAVE_ALL`、`RESTORE_ALL`、`__alltraps`、`__trapret`、`forkrets`、`kernel_execve_ret` | `stvec = __alltraps`；进入 U 态前 `sscratch = kstacktop`，S 态运行时 `sscratch = 0` | `trapframe` 固定 36×8 = 288 字节（16 字节对齐）。`RESTORE_ALL` 依 `SSTATUS_SPP` 维护 `sscratch`，恢复寄存器期间清 `SIE`，最后恢复 `x2(sp)`。`kernel_execve_ret` 自高向低安全搬移 36 槽至 `kstacktop - 288` 后跳 `__trapret`。 |
| `kern/syscall/syscall.c` | `sys_*`（11 项）与 `syscall()` | `current != NULL && current->tf != NULL`；`a0` 为 64 位编号，`a1~a5` 为参数 | 保留原包 `sys_gettime`（返回 `(int)ticks * 10`）与 `sys_lab6_set_priority`（调用 `lab6_set_priority(arg[0])`），补齐 Lab 5 九个适配函数；`syscall()` 先按完整 `uint64_t` 校验 `num < NUM_SYSCALLS && syscalls[num] != NULL`，越界或空项写回 `(intptr_t)(-E_INVAL)`，不 panic 内核。 |

## 3. 跨模块联调契约与验收计划

1. **A 侧独立静态/编译核对**：确保仅修改分工 A 的 5 个文件，零改动 B/C 独立维护的文件；验证 5 个目标文件在 `riscv64-unknown-elf-gcc -Wall` 下零警告编过。
2. **第一轮联调（RR 调度闭环）**：在独立临时沙箱合入前序内存/进程实现与 `default_sched_class`（`sched_class = &default_sched_class`），验证：
   - 启动输出 `sched class: RR_scheduler`、`++ setup timer interrupts`；
   - 运行 `priority`（验证 5 个子进程在 RR 下获得相近的 `acc`，比例接近 `1 1 1 1 1`）、`matrix`（21 个矩阵乘法子进程交替运行并输出 `matrix pass.`）、`yield`/`forktest`/`exit`/`badarg`/`spin`/`waitkill` 全部通过且 `init check memory pass.`；
   - 使用 GDB 从 `interrupt_handler` (`IRQ_S_TIMER`) 单步/断点跟到 `sched_class_proc_tick` → `RR_proc_tick`（观测 `time_slice` 由 5 递减至 0 并置位 `need_resched=1`）→ `trap()` → `schedule()` → `RR_enqueue`/`RR_pick_next`/`RR_dequeue` → `proc_run()` → `switch_to()`，完整记录进程 PID、寄存器、栈顶与 `satp` 切换。
3. **第二轮联调（Stride 调度切换与 `make grade` 全套评分）**：仅将 `sched_init()` 中调度类切为 `&stride_sched_class`，验证：
   - 启动输出 `sched class: stride_scheduler`；
   - 运行 `priority`，观测 5 个不同优先级（1~5）子进程按比例获得 CPU 时间（`sched result: 1 2 3 4 5` 或相近递增比例）；
   - 运行 `tools/inject.py` + `tools/grade.sh`（即官方 `make grade` 流程），验证 `[Test RR Scheduler] PASS`、`[Test Stride Scheduler] PASS`、`priority` 全部检查项及内存自检输出，达到 **60/60 满分**。
