# Lab 6 进程调度实验报告

## 一、小组成员、分工与实验环境

本实验在 Lab 2 物理内存管理、Lab 3 异常与中断、Lab 4 虚拟内存与内核线程、Lab 5 用户程序与系统调用的基础上，引入面向接口的通用调度器框架（`struct sched_class` + `struct run_queue`），并依次接入 **Round Robin（时间片轮转）** 与 **Stride Scheduling（步进优先级调度）** 两种调度算法。

| 小组成员 | 分工 | 独立维护的文件（相对 `code/`） | 主责模块与核心内容 |
| --- | --- | --- | --- |
| 柯云超（2413575） | A | `kern/schedule/sched.c`、`kern/process/switch.S`、`kern/trap/trap.c`、`kern/trap/trapentry.S`、`kern/syscall/syscall.c` | 调度框架 `schedule()`、任务二 `interrupt_handler()` 时钟节拍更新、任务三调度框架 6 项分析与完整流程图、前序陷入/切换/系统调用适配、两轮跨模块联调与 GDB 端到端跟踪、报告最终汇总 |
| 匡航逸（2412235） | B | `kern/process/proc.c`、`kern/schedule/default_sched.c` | 任务一 `alloc_proc()` Lab 6 字段初始化、前序进程管理、功能模块二 RR 调度算法与测试 |
| 刘华彬（2411238） | C | `kern/mm/{default_pmm,pmm,vmm,kmalloc}.c`、`kern/schedule/default_sched_stride.c` | 内存管理前序补齐与自检、功能模块三 Stride 调度算法（斜堆、回绕边界、比例推导与定量对照） |

详细分工与跨模块契约见 [Lab6-任务分工.md](资料/Lab6-任务分工.md)，全组提示词与迭代记录见 [prompt.md](prompt.md)。

| 环境项 | A 联调与验证环境（2413575） | B 环境（2412235） | C 环境（2411238） |
| --- | --- | --- | --- |
| 操作系统 | WSL2 Ubuntu 22.04.5 LTS（Linux 6.6.87.2） | WSL2 Ubuntu 24.04.4 LTS（Linux 6.6.87.2） | Ubuntu 22.04.5 LTS |
| RISC-V 工具链 | `riscv64-unknown-elf-gcc 10.2.0` / `ld 2.35` | `riscv64-unknown-elf-gcc 13.2.0` | riscv64-unknown-elf-gcc 15.1.0 |
| QEMU / GDB | `make qemu` & `make grade`：QEMU 4.1.1 + GDB 10.1；CSR/切换跟踪：QEMU 6.2.0 + `gdb-multiarch 12.1` | QEMU 8.2.2 / `gdb-multiarch 15.1` | QEMU 7.0.0 / GDB 16.3.90 |

---

## 二、章节整体逻辑线

Lab 6 按照“**搭建解耦的调度框架 → 接通时钟节拍与 PCB 状态 → 实现基础轮转调度（RR）→ 无缝切换至优先级比例调度（Stride）**”的顺序逐步展开：

1. **框架与状态准备（模块一）**：在 `proc_struct` 扩展 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority` 并在 `alloc_proc()` 初始化（B）；在 `sched.h`/`sched.c` 以 `struct sched_class` 和 `struct run_queue` 抽象调度操作，把 `wakeup_proc()` 和 `schedule()` 从直接扫描 `proc_list` 改造为调用调度类接口（A）；在 `trap.c` 的 `IRQ_S_TIMER` 中将每次时钟中断通过 `sched_class_proc_tick(current)` 转发给当前调度类（A）。
2. **轮转调度验证（模块二，第一轮联调）**：在 `default_sched.c` 基于双向循环链表实现 `default_sched_class`（`"RR_scheduler"`）（B），在 `sched_init()` 绑定后验证多进程公平分时轮转与时间片耗尽抢占。
3. **优先级比例调度与切换验证（模块三，第二轮联调）**：在 `default_sched_stride.c` 基于 `libs/skew_heap.h` 斜堆与 32 位有符号差值溢出比较实现 `stride_sched_class`（`"stride_scheduler"`）（C），仅修改 `sched_init()` 一行指针绑定，即可通过 `SYS_lab6_set_priority` 与 `SYS_gettime` 验证按优先级比例分配 CPU 时间并完成 `make grade` 评分。

### 完整进程调度流程图（时钟中断 → 节拍更新 → `schedule()` → `switch_to()`）

```mermaid
flowchart LR
    T1["U 态用户进程运行"] --> T2["IRQ_S_TIMER 时钟中断<br/>__alltraps / SAVE_ALL"]
    T2 --> T3["interrupt_handler<br/>clock_set_next_event()<br/>ticks++<br/>sched_class_proc_tick(current)"]
    T3 --> T4["sched_class->proc_tick<br/>time_slice--<br/>若归零: need_resched = 1"]
    T4 --> T5["trap() 返回 U 态边界<br/>检查 need_resched == 1"]
    T5 --> T6["schedule() 关中断<br/>1. enqueue(current)<br/>2. next = pick_next()<br/>3. dequeue(next)"]
    T6 --> T7["proc_run(next)<br/>切换 Sv39 satp + sfence.vma<br/>switch_to(prev, next)"]
    T7 --> T8["__trapret / RESTORE_ALL<br/>设置 sscratch, sret<br/>进入新进程 U 态"]
```

---

## 三、A · 调度框架、时钟中断与跨模块联调（柯云超，2413575）

详细接口规格、代码分析与实测日志见 [A-spec.md](资料/A-spec.md) 与 [A-调度框架与时钟切换.md](资料/A-调度框架与时钟切换.md)，提示词与 bug 迭代见 [prompt.md](prompt.md)，原始日志见 [evidence/A-lab6](evidence/A-lab6/)。

### 3.1 任务二：`interrupt_handler()` 时钟更新与核心前序适配

- **时钟节拍转发（`code/kern/trap/trap.c`，标记 `//lab6 function1-2 2413575 update interrupt_handler`）**：保留所有 `IRQ_*` 分支，在 `IRQ_S_TIMER` 中依次执行 `clock_set_next_event()`、`ticks++`，以及在 `current != NULL` 时调用 `sched_class_proc_tick(current)`。同时明确不在 `IRQ_S_TIMER` 中调用 `print_ticks()`，避免 `-DDEBUG_GRADE` 在第 100 tick 触发 `panic` 而打断需运行 >200 ticks 的 `priority` 评分测试。
- **通用调度器 `schedule()`（`code/kern/schedule/sched.c`）**：在 `local_intr_save` 临界区内清除 `need_resched`，仅对 `PROC_RUNNABLE` 且非 `idleproc` 的 `current` 调用 `sched_class_enqueue()`，经 `sched_class_pick_next()` 选中 `next` 后立即 `sched_class_dequeue(next)`（维持“当前运行进程不在 `rq` 中”的不变式），空队列回退 `idleproc`，递增 `runs` 并在目标变化时调用 `proc_run(next)`。保留 `#include <default_sched.h>` 与单一 `sched_init()` 定义，完全兼容 `tools/inject.py` 注入。
- **上下文切换、陷入恢复与系统调用（`switch.S`、`trapentry.S`、`trap.c`、`syscall.c`）**：`switch_to` 按 `struct context` 14 槽位保存/恢复 `ra`、`sp`、`s0`–`s11`；`RESTORE_ALL` 依据 `SSTATUS_SPP` 维护 `sscratch`（返 U 态写回内核栈顶，返 S 态清零）并补充重叠安全的 `kernel_execve_ret`；`exception_handler` 对 `CAUSE_USER_ECALL` 先推进 `tf->epc += 4` 再分发；`syscall()` 按完整 64 位检查边界并衔接 Lab 5 九个调用与 Lab 6 的 `SYS_gettime(17)`、`SYS_lab6_set_priority(255)`。

![分工 A 5 个核心文件零警告编译与边界核对](images/A-01-compile-a-files.png)

*图 1　分工 A 维护的 5 个核心文件 `-Wall -Werror` 零告警编译、`git diff --stat` 文件边界核对及 `tools/inject.py` 锚点校验。*

### 3.2 任务三：调度器框架六项核心分析摘要

1. **`struct sched_class` 函数指针设计**：封装 `name`、`init`、`enqueue`、`dequeue`、`pick_next`、`proc_tick` 六成员，以策略模式实现机制与策略分离，避免核心代码硬编码特定算法。
2. **`struct run_queue` 链表与斜堆双容器**：相比 Lab 5 线性扫描全进程链表 `proc_list`（$O(N)$），Lab 6 仅组织就绪进程；`run_list` 保障 RR 的 $O(1)$ 队尾插/队首取，`lab6_run_pool` 保障 Stride 的 $O(1)$ 取最小 stride 与均摊 $O(\log n)$ 增删，共享同一队列载体即可零侵入切换算法。
3. **`sched_init()` / `wakeup_proc()` / `schedule()` 的解耦演进**：`wakeup_proc()` 新增 `if (proc != current) sched_class_enqueue(proc)`；`schedule()` 全面改为通过 `sched_class_*` 调度；`IRQ_S_TIMER` 由 Lab 5 每 tick 置 `need_resched=1` 演进为 `sched_class_proc_tick(current)`，确保 `MAX_TIME_SLICE=5` 真正生效。
4. **调度类初始化流程**：`kern_init()` 中 `sched_init()` 必须早于 `proc_init()`（因 `proc_init()` 创建 `initproc` 后立刻 `wakeup_proc` 入队），完成 `sched_class` 指针绑定、`rq->max_time_slice = MAX_TIME_SLICE` 与 `sched_class->init(rq)`。
5. **进程调度流程与 `need_resched`**：详见第二节流程图；`need_resched` 将异步时钟中断与真正切换解耦，确保不可抢占内核不会在持有内核数据结构临界区时被中断强行切走，仅在 `trap()` 返回用户态边界或 `cpu_idle()` 统一调度。
6. **调度算法切换机制**：新增算法只需实现 5 个静态回调、导出 `struct sched_class` 并在 `sched_init()` 修改一行指针赋值即可生效，无需改动其他核心模块。

### 3.3 端到端 GDB 跟踪与两轮联调摘要

在独立验证沙箱中合入前序内存/进程与 RR/Stride 调度模块（正式仓库不修改 B/C 文件），完成从时钟中断到进程切换的 GDB 跟踪与两轮联调：

- **独立模拟调度类验证（ASan+UBSan）**：直接编译真实 `code/kern/schedule/sched.c` 接入 `mock_scheduler`，通过 6 组回调顺序校验（`sched_init`、空队列回退 `idleproc`、重复 `wakeup_proc` 防二次入队、当前进程再次当选不调 `proc_run`、5 拍时间片耗尽 `PID 1→2` 且记录 `need_resched`/`runs`、阻塞与再唤醒），日志见 [mock-sched-callbacks.log](evidence/A-lab6/mock-sched-callbacks.log)。
- **第一轮（`RR_scheduler`）**：`priority` 5 个子进程均约获 `868000`–`900000` 次迭代（`sched result: 1 1 1 1 1`），`matrix` 21 子进程交替完成（`matrix pass.`），`hello`/`pgdir`/`yield`/`exit`/`badarg`/`forktest`/`waitkill` 7 项回归全部 `[PASS]` 且 `init check memory pass.`。
- **GDB 完整链路实测（[round1-rr-gdb-clock-to-switch.log](evidence/A-lab6/round1-rr-gdb-clock-to-switch.log)）**：
  - `sched_init` 绑定 `default_sched_class`，`rq->max_time_slice = 5`；
  - `interrupt_handler` 捕获 U 态 PID 3 的 `IRQ_S_TIMER`（`cause = 0x8000000000000005`、`epc = 0x8006da`、`ticks = 7`），经 `sched_class_proc_tick` 后 `time_slice: 1 → 0`、`need_resched: 0 → 1`；
  - `trap()` 返回边界调用 `schedule()`（`rq->proc_num = 4`），`proc_run()` 将 `current` 从 PID 3（`pgdir = 0x805d5000`）切至 PID 4（`pgdir = 0x806dd000`），`switch_to` 在 Sv39 `$satp = 0x80000000000806dd` 下将 `$sp` 从 `0xffffffffc05d4e80` 切至 `0xffffffffc06dcee0`、`$ra` 切至 `forkret`（`0xffffffffc020420c`）；
  - 随后在 PID 4 中验证 `SYS_gettime`（`a0 = 17`，`ticks = 8` → 返回 `a0 = 80` ms）。
- **第二轮（`stride_scheduler`）**：仅切换 `sched_init()` 一行指针，`priority` 输出 `sched class: stride_scheduler`，PID 3–7（优先级 1–5）的 `acc` 为 `308000 / 476000 / 652000 / 804000 / 956000`（`sched result: 1 2 2 3 3`）；官方 `make grade`（含 `tools/inject.py`）得分 **60/60**。

![第一轮联调 RR 下 priority 与 matrix 输出](images/A-02-round1-rr-priority-matrix.png)

*图 2　第一轮联调（`RR_scheduler`，独立验证沙箱）下 `priority`（`1 1 1 1 1`）、`matrix`（`matrix pass.`）及 7 项前序回归全通过实测输出。*

![GDB 跟踪前半段：时钟中断与时间片耗尽](images/A-03-gdb-clock-to-tick.png)

*图 3　GDB 观测到 `sched_init` 绑定 `RR_scheduler`，`IRQ_S_TIMER`（`cause = 0x8000000000000005`）经 `sched_class_proc_tick` 消耗 `time_slice`（1→0）并置位 `need_resched`（0→1）。*

![GDB 跟踪后半段：schedule 到 switch_to 切换](images/A-04-gdb-schedule-to-switch.png)

*图 4　GDB 观测到 `schedule()` → `proc_run()` → `switch_to()` 切换 PID（3→4）、`$satp`、`$sp` 与 `$ra` 及 `SYS_gettime` 返回 `ticks * 10 = 80 ms`。*

![第二轮联调 Stride 下 priority 输出](images/A-05-round2-stride-priority.png)

*图 5　第二轮联调（`stride_scheduler`）下 `priority` 按优先级递增分配 CPU 时间（`sched result: 1 2 2 3 3`）及 Stride 模式下 GDB 斜堆与上下文切换核验。*

---

## 四、B · PCB 初始化与 Round Robin 调度（匡航逸，2412235）

实现范围为 `code/kern/process/proc.c` 与 `code/kern/schedule/default_sched.c`。接口约定见 [B-spec.md](资料/B-spec.md)，完整提示词见 [B-prompts.md](资料/B-prompts.md)，核心函数、六项分析和验证记录见 [B-PCB与RR调度.md](资料/B-PCB与RR调度.md)。

### 4.1 PCB 与进程生命周期

`alloc_proc()` 保留原 PCB 初始化，设置 `rq = NULL`、自环 `run_link`、`time_slice = 0`、空斜堆节点、`lab6_stride = 0` 和 `lab6_priority = 1`。新进程在完成内核栈、地址空间和初始现场之后，经 `wakeup_proc()` 入队。

进程路径沿用 Lab5 的普通页复制实现，补齐 idle/init、内核线程、fork、ELF 装载、exec、wait、exit、yield 和 kill。Lab6 的 `kernel_thread_entry` 直接调用线程函数，初始 `sp` 因此指向 trapframe 底部，C 调用栈向低地址增长，保留栈顶帧；`sret` 通过 `SPIE` 恢复中断。`proc_run()` 在关中断区间切换 `current`、Sv39 页表和执行上下文。`KERNEL_EXECVE2` 与 `lab6_set_priority()` 保留原接口。

`do_exit()` 释放用户映像并进入僵尸态，`do_wait()` 再释放内核栈和 PCB。init 回收全部后核对父子链、PID 哈希、进程总数、运行队列归属与堆对象计数，并记录可用物理页。SLOB 保留的缓存页在独立 GDB 检查中与 PMM 空闲页相加，验证两者总数守恒。

### 4.2 RR 接口与运行队列

`RR_init()` 建立空队列，最大时间片未配置时设置为 `MAX_TIME_SLICE = 5`。`RR_enqueue()` 用 `list_add_before()` 尾插，保留有效剩余时间片，失效时补足，并同步 `rq` 与 `proc_num`。`RR_dequeue()` 用 `list_del_init()` 移除节点、清空所属队列并减计数。`RR_pick_next()` 只返回队首，框架随后统一出队。`RR_proc_tick()` 将正时间片减一，耗尽时置 `need_resched`。重复入队、错误队列出队和重复出队由断言拒绝。

Lab5 的 `proc_list` 保存全部已登记进程，唤醒只改变状态；Lab6 的运行队列只保存就绪且等待 CPU 的进程，`wakeup_proc()` 还要将新就绪进程交给当前调度类入队。若保留旧版唤醒逻辑，`schedule()` 将看不到已经唤醒的进程。

### 4.3 验证与 RR 对照数据

两个源文件通过 `-Wall -Werror` 编译，真实 RR 源码通过 ASan/UBSan 主机检查。临时集成副本通过教师 RR 用例、PCB 全字段初始化、分配失败和五条 fork 失败回滚检查，以及 `hello`、`exit`、`testbss`、`forktest`、`badarg`、`yield`、`matrix`、`spin`、`waitkill`、`forktree`、`priority`。依赖来源和原始日志见 [验证汇总](evidence/B-lab6/summary.json)。

`priority` 的五个子进程优先级为 1–5，`acc` 分别为 `1040000 / 1084000 / 1076000 / 1056000 / 932000`，相对优先级 1 的比值为 `1.000 / 1.042 / 1.035 / 1.015 / 0.896`，原程序输出 `sched result: 1 1 1 1 1`。RR 使用相同时间片，优先级字段不改变 CPU 份额。进程启动、结束时间与 QEMU 宿主调度造成有限运行区间内的差异。 [原始输出](evidence/B-lab6/rr-priority.log)

### 4.4 时间片与拓展分析

RR 的链表入队、出队和选取均为 $O(1)$，等时间片有利于响应公平；它不区分紧急程度和计算需求。当前时钟间隔约 10 ms，5 ticks 对应约 50 ms。时间片缩短会降低等待下一轮的时间，同时增加上下文切换和缓存失效开销；时间片增大可减少切换，但交互响应变慢，足够大时趋近先来先服务。

优先级 RR 的提示词需补充优先级范围、各优先级内的轮转规则、跨队列选择、动态调整和防饥饿策略。多核版本还需每核运行队列、自旋锁、每核 `current`、迁移锁序、跨核重调度与竞争测试。当前实现采用单 hart 和关本地中断的同步方式。

---

## 五、C · 内存前序与 Stride Scheduling（刘华彬，2411238）

### 5.1 实现与接口

内存部分按本组 `c78dbb8` 的普通页复制版本适配，沿用 First-Fit 分配器。根据 DTB 初始化可分配页，使用 Sv39 非叶目录项连接下级页表，叶项负责用户权限。fork 通过 `dup_mmap → copy_range` 复制用户页，回收时确认整张下级表已空才释放。SLOB 用持有页容量减去空闲块容量统计占用，避免原占位函数恒返回零。分配、页表、内核映射、kmalloc、VMA 和 VMM 六项启动自检均通过。

调度策略只需在 `sched_init` 中把 `&default_sched_class` 换成 `&stride_sched_class`。本次先运行 RR，再切换并保留 Stride。两者共用 A 的时钟与调度路径，进程的优先级决定被选中的频率，每次可用的最大时间片仍是 5 ticks。

| 接口 | 实现与检查点 |
| --- | --- |
| `stride_init` | 初始化链表、空堆、计数，保留有效的最大时间片。 |
| `stride_enqueue` | 检查进程尚未入队，必要时补足时间片，插入斜堆并更新堆根、归属与计数。重新入队保留累计值。 |
| `proc_stride_comp_f` | 由堆节点反查 PCB，按无符号差的最高位判断先后，归一化为 −1、0、1，满足斜堆对 −1 的精确判断。 |
| `stride_pick_next` | 空堆返回 NULL。选中根后只增加一次步长，随后框架立即出队，期间没有其他堆操作。 |
| `stride_dequeue` | 保存删除后的新堆根，清空节点指针和队列归属，递减计数。 |
| `stride_proc_tick` | 消耗剩余时间片，到零置 `need_resched`，由返回路径决定何时调度。 |

### 5.2 回绕与比例推导

令 $B=2^{24}$，有效权重 $w=\max(1,priority)$，步长 $d=\max(1,\lfloor B/w\rfloor)$。两个下限分别防止除零和大权重导致步长停在零。对初值相同、持续就绪的固定集合，假设本轮最小累计值是 $m$，全部累计值都在 $[m,m+B]$。只把最小值增加至多 $B$，更新后仍在区间内。由归纳法，最大差始终不超过 $B<2^{31}$，所以即便跨过 32 位零点，模差最高位仍能判断先后。长期睡眠或很晚加入的进程可能超出这个范围，当前算法未补偿这类历史差距。

经过 $n_i$ 次选择，进程 $i$ 的累计增量为 $n_i d_i$。各进程累计值之差有界，运行足够久时 $n_i/n_j$ 趋近 $d_j/d_i$，在取整误差较小时约为 $w_i/w_j$。当各进程都用满等长时间片时，调度次数比例也近似 CPU 时间比例。主动让出、阻塞和极大权重下的步长截断会影响该近似。

### 5.3 同机对照

下表按子进程优先级列出 `acc / time(ms)`。时间取子进程打印的系统时钟，`acc` 是忙循环次数，可用于对比相同负载的执行进度。

| 权重 | [RR 原版](evidence/C-lab6/rr-priority.log) | [Stride 原版](evidence/C-lab6/stride-priority.log) | [Stride 延长观察](evidence/C-lab6/stride-priority-20s.log) |
| --- | ---: | ---: | ---: |
| 1 | 768000 / 2010 | 368000 / 2010 | 2712000 / 20010 |
| 2 | 756000 / 2010 | 588000 / 2020 | 5264000 / 20010 |
| 3 | 780000 / 2010 | 764000 / 2020 | 7764000 / 20010 |
| 4 | 784000 / 2020 | 964000 / 2010 | 10240000 / 20010 |
| 5 | 756000 / 2010 | 1148000 / 2010 | 12776000 / 20010 |
| 相对权重 1 的次数比 | 1 / 0.98 / 1.02 / 1.02 / 0.98 | 1 / 1.60 / 2.08 / 2.62 / 3.12 | 1 / 1.94 / 2.86 / 3.78 / 4.71 |

原版两秒内只有约 40 个完整时间片，各子进程第一次被选中时按默认权重 1 记账，运行后才设置各自权重。首轮、结束时刻以及整片粒度都会影响短时比例。仅在临时副本将 `priority.c` 的 `MAX_TIME` 从 2000 改为 20000 后重新构建，取整结果由 `1 2 2 3 3` 变为 `1 2 3 4 5`。另用 [主机测试](资料/C-stride-test.c) 连续选择 150000 次，五个固定权重的[实测次数](evidence/C-lab6/host.log)为 10000、20000、30000、40000、50000。

[RR](evidence/C-lab6/rr-matrix.log) 和 [Stride](evidence/C-lab6/stride-matrix.log) 均完成 21/21 个矩阵子任务，堆占用均从 704 字节回到 704 字节。两次空闲物理页都减少 2 页。在临时副本的 `kallocated` 入口打印 `arena_pages`，[复测](evidence/C-lab6/cache-matrix.log) 显示 SLOB 持有页从 2 增至 4，恰好解释这两页差额。

---

## 六、全组集成验收与 `make grade`

A 的独立临时副本曾完成双轮联调并得到 **60/60**，日志见 [round2-make-grade.log](evidence/A-lab6/round2-make-grade.log)。当前进程与 RR 实现在临时副本接入 Lab5 内存和 QEMU 8.2 启动依赖，通过教师 RR 用例和 11 个用户程序。原始评分在链接阶段报 `undefined reference to stride_sched_class`，见 [评分输出](evidence/B-lab6/official-grade.log) 与 [链接诊断](evidence/B-lab6/official-grade-build.log)。合并 C 的实现后，在正式目录执行 `make grade` 得到 [60/60](evidence/C-lab6/grade.log)。本机 QEMU 7 的 OpenSBI 在原 loader 参数下显示下一跳为零，因此统一使用 `-kernel` 启动，评分项、断言和分值均保持原样。

![官方 make grade 60/60 满分结果](images/A-06-make-grade-60.png)

*图 6　A 的临时集成副本评分输出：`lab6 injection complete`、`RR Scheduler: OK`、`Stride Scheduler: OK`、`priority: OK`、`Total Score: 60/60`。可按 [A-截图操作指南.md](资料/A-截图操作指南.md) 复跑正式目录评分。*

---

## 七、重要知识点与 OS 原理对照

### 7.1 本实验重要知识点与 OS 原理的对应、关系与差异

| 实验中的机制 / 数据结构 | 对应的 OS 原理概念 | 含义、关系与差异 |
| --- | --- | --- |
| `struct sched_class` 函数指针表 | 调度机制与调度策略分离（Linux `sched_class`） | **关系**：二者均通过抽象接口隔离核心调度流程与具体算法。**差异**：Linux 支持多调度类按优先级级联（`stop` → `dl` → `rt` → `fair/CFS` → `idle`），不同进程可分属不同调度类；uCore 全局仅激活单一 `sched_class`。 |
| `IRQ_S_TIMER` + `time_slice` + `need_resched` | 抢占式分时调度与延迟抢占点 | **关系**：利用硬件周期时钟中断保证 CPU 控制权回到内核，防止用户进程无限占用 CPU。**差异**：现代 OS（如 Linux `PREEMPT`）允许在内核非原子区直接抢占；uCore 为不可抢占内核，仅在 `trap()` 返回 U 态边界检查 `need_resched`。 |
| `struct run_queue`（`run_list` + `lab6_run_pool`） | 就绪队列（Ready Queue）与优先队列 | **关系**：只维护可运行进程集合，将选进程开销与总进程数解耦。**差异**：uCore 为单核全局唯一 `__rq`，无锁竞争（仅靠关本地中断保护）；现代多核 OS 为每核维护独立 `per-CPU rq` 并使用细粒度自旋锁。 |
| `RR_scheduler`（`MAX_TIME_SLICE = 5`） | 时间片轮转调度（Round Robin） | **关系**：完全对应教材 RR 模型，追求响应时间公平与防饥饿。**差异**：实验使用固定 5 ticks（约 50 ms）静态时间片，未根据交互性或就绪队列长度动态调整。 |
| `stride_scheduler`（`BIG_STRIDE` + 斜堆） | 比例份额调度（Proportional-Share / Stride Scheduling） | **关系**：用确定性步长替代彩票调度的随机性，使 CPU 份额正比于权重/优先级；斜堆与 Linux CFS 用红黑树维护最小 `vruntime` 的核心思想高度相通。**差异**：uCore 以 32 位回绕整数简化实现，且未处理新进程加入或长期睡眠进程唤醒时的 `stride` 追赶/补偿问题（CFS 会用 `min_vruntime` 限制睡眠进程醒来后过度垄断 CPU）。 |
| `switch_to` + `proc_run`（`satp` + `sfence.vma`） | 上下文切换（Context Switch） | **关系**：同时切换内核执行流寄存器上下文与虚拟地址空间。**差异**：uCore 未启用 RISC-V ASID（地址空间标识符），每次切页表全量 `sfence.vma` 刷新 TLB；生产级内核结合 ASID 减少 TLB 失效开销，并在切至内核线程时采用 Lazy TLB 借用上一用户页表。 |

### 7.2 OS 原理中重要但本实验未涉及的知识点

1. **多核 SMP 调度与负载均衡（Load Balancing）**：虽然 `sched.h` 注释中预留了 `load_balance`/`get_proc` 设想，但实验仅支持单核，未涉及 `per-CPU` 运行队列、CPU 亲和性（Affinity）、工作窃取（Work Stealing）、核间中断（IPI Reschedule）以及 NUMA 感知调度。
2. **多级反馈队列（MLFQ）与 I/O 交互式感知**：本实验只有纯计算型用户负载，没有磁盘/网络阻塞 I/O，未实现按进程阻塞行为动态升降优先级（防 I/O 密集型任务被 CPU 密集型任务饿死）及老化防饥饿机制。
3. **实时调度算法（EDF、RMS）与优先级反转处理**：未涉及硬/软实时任务的截止期（Deadline）约束与准入控制，也未涉及高优先级任务等待低优先级任务持有的互斥锁时触发的**优先级反转（Priority Inversion）**及其解决方案（优先级继承 PIP、优先级天花板 PCP）。
4. **内核抢占与睡眠/唤醒补偿**：uCore 内核线程不可被时钟中断抢占；同时 Stride 算法未处理进程长期睡眠后 `lab6_stride` 远落后于当前活跃进程而导致醒来后长时间独占 CPU 的“睡眠补偿/限幅”问题（如 Linux CFS 的 `min_vruntime` 钳制与 EEVDF 虚拟截止期）。
5. **调度器与能源/异构架构协同（EAS / big.LITTLE）**：现代操作系统调度器还需结合 CPU 频率调节（DVFS）与大小核能效模型协同决策，这在当前教学内核中尚未覆盖。
