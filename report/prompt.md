# Lab 6 进程调度 · 提示词与迭代记录

## A · 调度框架、时钟中断与陷入/系统调用（柯云超，2413575）

分支：`lab6` · 基线提交：`b7cc94d`（原始导入 `9941e11`） · 日期：2026-12-25 · 辅助工具：Antigravity（Gemini）。

---

### 1. 任务二（`interrupt_handler` 更新）与前序补全完整 Prompt

```text
[ROLE & CONTEXT]
你正在参与 NKU OS Lab 6（RISC-V64 uCore 进程调度）的团队开发，负责分工 A（调度框架和时钟），
学号 2413575。你仅可修改以下 5 个独立维护的文件（路径相对 code/）：
  1. kern/schedule/sched.c
  2. kern/process/switch.S
  3. kern/trap/trap.c
  4. kern/trap/trapentry.S
  5. kern/syscall/syscall.c
不得修改 B（proc.c、default_sched.c）与 C（kern/mm/*.c、default_sched_stride.c）的文件。

[SPEC & REQUIREMENTS]
1. kern/trap/trap.c：
   - 在 `//lab6 function1-2 YOUR CODE update interrupt_handler` 处保留 lab6 注释并将 YOUR CODE
     替换为 2413575，实现 `void interrupt_handler(struct trapframe *tf)`。
   - 保留所有 RISC-V 中断原因（IRQ_U/S/H/M_SOFT、TIMER、EXT、COP、HOST 与 default）的处理分支。
   - 在 `IRQ_S_TIMER` 分支中：
     (a) 调用 `clock_set_next_event()` 预约下一次 SBI 定时事件；
     (b) 递增全局时钟计数 `ticks++`（供 `sys_gettime` 返回 `ticks * 10` ms）；
     (c) 当 `current != NULL` 时调用调度框架统一接口 `sched_class_proc_tick(current)`，
         严禁在中断处理函数内写死 RR 或 Stride 算法逻辑；
     (d) 注意原包 `print_ticks()` 在 `-DDEBUG_GRADE` 下会主动 `panic("EOT: kernel seems ok.")`，
         而 `priority.c` 需要运行超过 2000 ms（>200 ticks），因此 `IRQ_S_TIMER` 不得调用 `print_ticks()`。
   - 在 `//lab5 请补充你在lab5中的代码` 处实现 `void exception_handler(struct trapframe *tf)`：
     (a) `CAUSE_USER_ECALL` 先 `tf->epc += 4` 再调用 `syscall()`；
     (b) `CAUSE_BREAKPOINT` 兼容 S 态 `a7==10 && a0==SYS_exec` 的 `kernel_execve_ret` 路径与 Lab 3
         16/32 位指令推进；U 态异常打印 trapframe 并置位 `current->flags |= PF_EXITING` 延迟退出；
     (c) 不得引用 Lab 5 扩展中的 `cow_handle_fault`（Lab 6 原包 `vmm.h` 未定义该符号）。

2. kern/schedule/sched.c：
   - 保留原包已有的 `#include <default_sched.h>`、`sched_init()`（单一定义，供 `tools/inject.py`
     锚定注入 `test_lab6_rr_scheduler()` 和 `test_lab6_stride_scheduler()`）、`wakeup_proc()` 与
     `sched_class_*` 辅助函数。
   - 在 `//lab4 请补充你在lab4中的代码` 处实现 Lab 6 框架版 `void schedule(void)`：
     关中断临界区内清零 `current->need_resched`；若 `current->state == PROC_RUNNABLE` 则经
     `sched_class_enqueue(current)` 重入队（`idleproc` 自动跳过）；调用 `sched_class_pick_next()`
     选出下一进程并立即 `sched_class_dequeue(next)`；若为空则回退 `idleproc`；递增 `next->runs`，
     当 `next != current` 时调用 `proc_run(next)`，最后恢复中断状态。

3. kern/process/switch.S：
   - 在 `//lab4 请补充你在lab4中的代码` 处实现 `switch_to`，严格按 `proc.h` 中 `struct context`
     的 14 个 XLEN 槽位保存旧线程 `ra, sp, s0..s11` 至 `a0`，再从 `a1` 恢复新线程对应寄存器并 `ret`。

4. kern/trap/trapentry.S：
   - 在 `RESTORE_ALL` 的 `#lab5` 标记处实现 U/S 双向恢复逻辑：读取 `sstatus` 与 `sepc`，
     按 `SSTATUS_SPP` 设置 `sscratch`（返 U 态写入 `sp + 36*REGBYTES`，返 S 态置 0），
     清除 `SSTATUS_SIE` 后写入 CSR，恢复 `x1, x3..x31`，最后恢复 `x2(sp)`。
   - 在 `__alltraps` 的 `#lab3` 标记处传入 `mv a0, sp; jal trap`。
   - 补充 `kernel_execve_ret` 符号以兼容 `trap.c` 第 100 行声明及 S 态 `ebreak` 启动路径。

5. kern/syscall/syscall.c：
   - 补充 `#include <error.h>` 及 Lab 5 九个 `sys_*` 封装函数；保留原包 `sys_gettime`、
     `sys_lab6_set_priority` 与 `syscalls[]`（11 项，含 `SYS_gettime=17` 和 `SYS_lab6_set_priority=255`）。
   - 实现 `void syscall(void)`：按完整 64 位无符号编号校验 `num < NUM_SYSCALLS && syscalls[num] != NULL`，
     非法编号返回 `(intptr_t)(-E_INVAL)` 写回 `tf->gpr.a0`。

[CHECK]
- 使用 `riscv64-unknown-elf-gcc -Wall -Werror` 单独编译全部 5 个文件，零告警通过。
- 在独立临时沙箱合入前序内存/进程代码与 RR/Stride 调度模块（绝不污染正式仓库 B/C 文件），
  完成第一轮（RR）与第二轮（Stride）联调：运行 `priority`、`matrix` 与回归用例，
  使用 GDB 从 `IRQ_S_TIMER` 跟踪到 `switch_to`，并运行官方 `make grade`（含 `tools/inject.py`）核验满分。
```

---

### 2. 开发与调试过程中遇到的 Bug 与解决记录

| 编号 | 现象 / 报错 | 根因定位 | 解决方法与验证 |
| --- | --- | --- | --- |
| Bug 1 | 编译 `kern/trap/trap.c` 时报错 `CAUSE_FAULT_FETCH` / `CAUSE_FAULT_LOAD` / `CAUSE_FAULT_STORE` undeclared | 不同版本 `riscv.h` 的访存异常宏命名存在差异，Lab 6 原包 `libs/riscv.h` 中定义为 `CAUSE_FETCH_ACCESS`、`CAUSE_LOAD_ACCESS`、`CAUSE_STORE_ACCESS` | 对照 `code/libs/riscv.h` L993–L1007 修正 3 处宏名，`-Wall -Werror` 零警告通过（见 [compile-a-5files.log](evidence/A-lab6/compile-a-5files.log)） |
| Bug 2（预防排查） | 若沿用 Lab 3/5 时钟中断分支调用 `print_ticks()`，在 `make grade` 下运行 `priority` 会在第 100 个 tick 提前崩溃 | `lab6_new/kern/trap/trap.c` 中的 `print_ticks()` 保留了 `#ifdef DEBUG_GRADE` 触发 `panic("EOT: kernel seems ok.")`；而 `tools/grade.sh` 编译时强制注入 `-DDEBUG_GRADE`，且 `user/priority.c` 需要运行超过 `MAX_TIME = 2000 ms`（即 `ticks > 200`） | `IRQ_S_TIMER` 分支仅执行 `clock_set_next_event()`、`ticks++` 和 `if (current != NULL) sched_class_proc_tick(current)`，不调用 `print_ticks()`；同时与手册示例输出无 `100 ticks` 保持一致 |
| Bug 3（预防排查） | 直接迁移 Lab 5 最终版 `trap.c` 会报 `cow_handle_fault` 未定义 | Lab 5 扩展练习新增的写时复制函数 `cow_handle_fault()` 不存在于 Lab 6 原始 `kern/mm/vmm.h` | 按分工要求仅补齐运行与验证 Lab 6 所需的前序逻辑，去除 COW 钩子并保留标准 U 态缺页延迟退出路径 |
| Bug 4（兼容性排查） | `lab6_new/kern/trap/trap.c` 第 100 行预声明了 `void kernel_execve_ret(struct trapframe *tf, uintptr_t kstacktop);`，但原包 `trapentry.S` 未定义该符号 | 若 B 同学在 `proc.c` 中复用 Lab 5 的 `forkrets(current->tf)` 不会引用它，但若采用教材 `ebreak` 路径则会链接失败 | 在 `trapentry.S` 补充带重叠安全拷贝的 `kernel_execve_ret`，并在 `exception_handler` 的 S 态 `CAUSE_BREAKPOINT` 仅对 `a7==10 && a0==SYS_exec` 精确放行，实现双路径兼容 |

---

## B · PCB 初始化与 RR（匡航逸，2412235）

完整提示词见 [B-prompts.md](资料/B-prompts.md)，实现约定见 [B-spec.md](资料/B-spec.md)。提示词先约束两个源码文件及前序迁移范围，再规定 PCB 新字段初值、首次线程栈、进程回收与 RR 的五个接口，最后列出故障注入、教师用例和用户程序验证。

本轮补充 Lab6 缺少的 ELF 标识常量，按现有线程入口调整初始 `sp` 和 `SPIE`，并使 `RR_init()` 满足清零队列的默认时间片约定。测试中记录了 QEMU 8.2 启动所需的临时恒等映射，以及尚未实现 `stride_sched_class` 导致的评分链接失败。具体分析与日志见 [问题与接口适配](资料/B-PCB与RR调度.md#六问题与接口适配)。

## C · 内存前序与 Stride

本轮使用 Codex。用户原始提示词如下，C 的范围来自 [分工文件](资料/Lab6-任务分工.md) 和 Lab6 手册。

> 我负责C部分，我的队友已经把相关的部分都写好。请你拉取最新的代码简单测试一下，然后并完成我对应的C部分。确保实现没有问题

**实现规格与核对。** 以队友提交 14d8865 为起点，沿用本组普通页复制方案，保持 PCB 和调度类接口不变。按最小累计值选择，斜堆维护进程集合，按优先级反比累加步长。由框架统一出队。用模差处理回绕，并检查零权重、极大权重、空队列、时间片耗尽和多轮出入队。对应实现、比较前提和实验数据见 [主报告第五节](report.md)。

**调试记录。** 首次编译缺少空闲链表定义，GCC 15 还拒绝把整数直接传给 kva2page。补齐分配器并转换为指针后完成链接。原 QEMU 启动停在 OpenSBI，改用 -kernel 指明入口，沿用本组启动页表的临时恒等映射，跳到高地址后撤销。原版短测与理论比例有差距，另做延长观察和固定进程集合测试，保留两种结果。正式评分使用原版用户程序。

**复现主机检查。** 在 code 目录使用 Bash 执行以下命令。

```bash
gcc -O1 -g -fno-builtin -nostdinc -Wall -Werror -Wno-unused -D__riscv_xlen=64 -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie -Ilibs -Ikern/{debug,driver,trap,mm,libs,sync,process,schedule,syscall} ../report/资料/C-stride-test.c kern/schedule/default_sched_stride.c -o /tmp/lab6-stride-test
/tmp/lab6-stride-test
```
