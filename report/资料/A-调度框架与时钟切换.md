# A · 调度框架、时钟中断与跨模块联调实现报告

柯云超，2413575。分支：`lab6`，基线提交：`b7cc94d`（原始导入 `9941e11`），日期：2026-12-25。

接口规格见 [A-spec.md](A-spec.md)，提示词与迭代记录见 [prompt.md](../prompt.md)，截图采集步骤见 [A-截图操作指南.md](A-截图操作指南.md)，原始验证日志归档于 [evidence/A-lab6](../evidence/A-lab6/)。

---

## 1. 职责边界与源码改动清单

分工 A 独立维护 5 个文件，严守跨模块边界，未触碰 B（`proc.c`、`default_sched.c`）与 C（`kern/mm/*.c`、`default_sched_stride.c`）负责的源码文件：

| 源码路径（相对 `code/`） | 对应实验标记 | 核心改动摘要 |
| --- | --- | --- |
| `kern/schedule/sched.c` | `//lab4 请补充你在lab4中的代码` | 实现 Lab 6 调度框架版 `schedule()`；保留 `#include <default_sched.h>` 与单一 `sched_init()` 定义，兼容 `tools/inject.py` 自动注入 `test_lab6_*` |
| `kern/process/switch.S` | `//lab4 请补充你在lab4中的代码` | 实现 `switch_to`，按 `struct context` 的 14 个 XLEN 槽位保存/恢复 `ra`、`sp`、`s0`–`s11` |
| `kern/trap/trap.c` | `//lab6 function1-2 2413575 update interrupt_handler`、`//lab5 请补充你在lab5中的代码` | 实现 `interrupt_handler()`，在 `IRQ_S_TIMER` 预约下次时钟事件、递增 `ticks`、调用 `sched_class_proc_tick(current)`（不调用含 `DEBUG_GRADE` panic 的 `print_ticks()`）；补齐 `exception_handler()` 处理 `CAUSE_USER_ECALL` 与 U/S 异常 |
| `kern/trap/trapentry.S` | `#lab5`、`#lab3` | 补齐 U/S 双向换栈 `RESTORE_ALL`、`__alltraps` 调 `trap(tf)` 及兼容 `ebreak` 启动路径的 `kernel_execve_ret` |
| `kern/syscall/syscall.c` | `//lab5 请补充你在lab5中的代码` | 补齐 Lab 5 九个 `sys_*` 封装与 64 位边界校验的 `syscall()` 分发器，无缝衔接原包已提供的 `sys_gettime`（17）与 `sys_lab6_set_priority`（255） |

全部 5 个文件在 `riscv64-unknown-elf-gcc 10.2.0` 下以 `-Wall -Werror` 单独编译均零警告通过（[compile-a-5files.log](../evidence/A-lab6/compile-a-5files.log)）。

![分工 A 5 个核心文件零警告编译与文件边界检查](../images/A-01-compile-a-files.png)

*图 A-1　分工 A 5 个核心文件 `-Wall -Werror` 零告警编译、`git diff --stat` 文件边界确认及 `tools/inject.py` 锚点校验。*

---

## 2. 任务二：时钟中断处理更新（`interrupt_handler`）

### 2.1 设计思路与实现细节

在 `code/kern/trap/trap.c` 的 `//lab6 function1-2 2413575 update interrupt_handler` 处，通过 `uintptr_t cause = (tf->cause << 1) >> 1;` 剥离 `scause` 最高位中断标志，保留全部软中断、时钟中断与外部中断分支；在 `case IRQ_S_TIMER:` 中完成三项核心工作：

1. **持续预约时钟事件**：调用 `clock_set_next_event()`，通过 `sbi_set_timer(get_cycles() + timebase)` 预约下一次 S 态时钟中断（`timebase = 100000`，约 10 ms/tick）。
2. **更新全局时钟计数**：执行 `ticks++`，为 Lab 6 新增系统调用 `sys_gettime()`（返回 `(int)ticks * 10` ms）提供单调递增的时间基准，支撑 `user/priority.c` 的 `MAX_TIME = 2000 ms` 计时退出判断。
3. **向调度框架转发节拍**：在 `current != NULL` 时调用 `sched_class_proc_tick(current)`，由通用框架进一步分派：
   - 若 `current != idleproc`，调用 `sched_class->proc_tick(rq, current)`，由当前绑定的调度算法（RR 或 Stride）扣减 `current->time_slice`，在归零时置位 `current->need_resched = 1`；
   - 若 `current == idleproc`，直接置位 `idleproc->need_resched = 1`，促使 `cpu_idle()` 尽快再次尝试调度。

### 2.2 关键陷阱：`print_ticks()` 与 `-DDEBUG_GRADE` 的冲突

Lab 6 原包 `kern/trap/trap.c` 第 22–29 行保留了 Lab 3 遗留的 `print_ticks()`：

```c
static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}
```

而 `tools/grade.sh` 在编译 `priority` 时固定传入 `DEFS+=-DDEBUG_GRADE`，且 `user/priority.c` 需要运行到 `gettime_msec() > 2000`（即 `ticks >= 201`）才会让 5 个子进程依次汇报 `acc` 并退出。如果在 `IRQ_S_TIMER` 中沿用 Lab 3/5 的 `if (ticks % TICK_NUM == 0) print_ticks();`，内核将在第 100 个 tick（1000 ms）直接触发 `panic("EOT: kernel seems ok.")`，导致 `make grade` 必然失败。因此在 Lab 6 的 `IRQ_S_TIMER` 中明确不调用 `print_ticks()`，既消除了评分崩溃风险，也与实验手册示例输出完全一致。

---

## 3. 任务三：深入理解调度器框架的实现（六项分析）

### 3.1 调度类结构体 `struct sched_class` 分析

`code/kern/schedule/sched.h` 定义了调度类接口：

| 成员 | 作用 | 调用时机 |
| --- | --- | --- |
| `const char *name` | 记录调度器名称（如 `"RR_scheduler"`、`"stride_scheduler"`） | `sched_init()` 打印当前启用的调度类，以及 `test_lab6.c` 单元测试校验 |
| `void (*init)(struct run_queue *rq)` | 初始化运行队列内部容器（清空链表/斜堆、`proc_num = 0`、`max_time_slice`） | `sched_init()` 启动初始化阶段调用一次 |
| `void (*enqueue)(struct run_queue *rq, struct proc_struct *proc)` | 将可运行进程插入运行队列，必要时重置有效 `time_slice`，绑定 `proc->rq` 并递增 `rq->proc_num` | `wakeup_proc()` 唤醒非当前进程，以及 `schedule()` 将仍为 `PROC_RUNNABLE` 的当前进程重新放回队列时（均经 `sched_class_enqueue` 过滤掉 `idleproc`） |
| `void (*dequeue)(struct run_queue *rq, struct proc_struct *proc)` | 将指定进程从运行队列移除并递减 `rq->proc_num` | `schedule()` 在 `sched_class_pick_next()` 选中非空 `next` 后立即调用，维持“正在运行的进程不在 `rq` 中”的不变式 |
| `struct proc_struct *(*pick_next)(struct run_queue *rq)` | 按策略挑选下一个待运行进程（Stride 还会同步更新其 `lab6_stride`）；队列空则返回 `NULL` | `schedule()` 选择切换目标时调用 |
| `void (*proc_tick)(struct run_queue *rq, struct proc_struct *proc)` | 响应时钟节拍：递减当前进程剩余 `time_slice`，耗尽时置位 `proc->need_resched = 1` | `interrupt_handler(IRQ_S_TIMER)` → `sched_class_proc_tick(current)`，仅对非 `idleproc` 进程调用 |

**为何使用函数指针组织接口而非固定调度函数？**
这本质上是 C 语言实现的**面向接口多态（策略模式 / 虚函数表）**，借鉴了 Linux 内核 `struct sched_class` 的设计思想：
- **机制与策略分离**：`sched.c` 只维护通用的调度时机、关中断同步、状态不变式和上下文切换触发（机制），具体排队数据结构与进程挑选规则全部封装在 `default_sched.c` / `default_sched_stride.c`（策略）中。
- **消除分支耦合**：若在 `schedule()`、`wakeup_proc()`、`trap.c` 中用 `#ifdef` 或 `if/else` 直接调用固定调度函数，每新增一种算法都要侵入式修改多处核心文件，极易引入状态不一致；通过函数指针表，上层只依赖统一契约，切换算法只需替换一个全局指针。

### 3.2 运行队列结构体 `struct run_queue` 分析（Lab 5 vs Lab 6）

- **Lab 5 的状态**：Lab 5 尚未引入 `struct run_queue` 与 `struct sched_class`，`schedule()` 直接在全局所有进程构成的循环链表 `proc_list` 上线性扫描下一个 `PROC_RUNNABLE` 进程，时间复杂度为 $O(N)$（$N$ 为系统总进程数，含大量 `PROC_SLEEPING`/`PROC_ZOMBIE` 进程），且无法按优先级排序。
- **Lab 6 的 `struct run_queue`**：

```c
struct run_queue {
    list_entry_t run_list;            // 双向循环链表头（供 RR 等 FIFO/列表型调度器使用）
    unsigned int proc_num;            // 当前就绪队列中的进程数量（不含正在运行者与 idleproc）
    int max_time_slice;               // 单个进程单次最多连续占用的时间片上限（MAX_TIME_SLICE = 5）
    skew_heap_entry_t *lab6_run_pool; // 斜堆优先队列根节点（供 Stride 等按序取最值的调度器使用）
};
```

**为何 Lab 6 的 `struct run_queue` 需要同时支持链表和斜堆两种数据结构？**
1. **算法访问特征不同**：RR 是先进先出轮转，入队（尾插）、取队首、出队在双向链表上均为严格 $O(1)$；而 Stride 每次 `pick_next()` 必须找出当前 `lab6_stride` 最小的进程——若仅用无序链表每次扫描需 $O(n)$，而用斜堆（Skew Heap）优先队列，`pick_next()` 读取堆顶仅 $O(1)$，插入与删除均摊 $O(\log n)$。
2. **统一队列载体以实现零侵入切换**：全局仅有一个静态实例 `static struct run_queue __rq;` 由通用框架 `sched.c` 持有并传递给各调度类接口。在 `struct run_queue`（以及 `struct proc_struct` 的 `run_link` 和 `lab6_run_pool`）中同时预留链表与斜堆容器入口，使得不同调度算法共享同一套函数签名与运行队列对象，切换调度类时无需改动 `sched.c` 的数据结构分配与接口原型。

### 3.3 调度器框架函数分析与 Lab 5 / Lab 6 同名函数对比

| 函数 | Lab 5 实现 | Lab 6 实现 | 改动原因及不修改的后果 |
| --- | --- | --- | --- |
| `sched_init()` | 无该函数 | 初始化 `timer_list`，绑定 `sched_class`，设置 `rq = &__rq` 与 `rq->max_time_slice = MAX_TIME_SLICE`，调用 `sched_class->init(rq)` 并打印调度类名称 | 建立运行队列与策略绑定；若缺失，则后续 `wakeup_proc()` 调用 `sched_class->enqueue()` 时会触发空指针解引用崩溃 |
| `wakeup_proc(proc)` | 关中断下仅设置 `proc->state = PROC_RUNNABLE`、`wait_state = 0` | 除更新状态外，新增 `if (proc != current) sched_class_enqueue(proc);` | Lab 6 的 `schedule()` 只从 `rq` 选进程，不再扫描 `proc_list`；若不入队，新建或被唤醒的进程永远不会被调度执行，系统死等在 `idleproc` |
| `schedule()` | 遍历全局 `proc_list` 找下一个 `PROC_RUNNABLE` 进程 | 关中断内清 `need_resched`；若 `current` 仍可运行则 `sched_class_enqueue(current)`；经 `sched_class_pick_next()` 选出 `next` 后立即 `sched_class_dequeue(next)`；空队列回退 `idleproc`；递增 `next->runs` 并 `proc_run(next)` | 将调度决策完全委派给 `sched_class` 函数指针，避免与特定排队结构耦合；若不改回框架调用，RR/Stride 调度模块完全不会生效 |
| `interrupt_handler()` (`IRQ_S_TIMER`) | 每次时钟中断直接设置 `current->need_resched = 1`（每 1 tick 强制重调度） | 调用 `sched_class_proc_tick(current)`，交由调度类按 `time_slice` 递减并在耗尽时置位 `need_resched` | 引入时间片语义与策略解耦；若沿用 Lab 5 每次 tick 都设 `need_resched = 1`，则 `MAX_TIME_SLICE = 5` 与 `proc_tick()` 均形同虚设，进程切换频率放大 5 倍 |

这四个函数共同维护了**核心框架不变式**：任意时刻，`idleproc` 和当前正在 CPU 上执行的 `current` 都**不在** `rq` 中；只有“就绪但等待被选中的普通进程”位于 `rq` 中。这一不变式使 `sched.c` 完全无需关心队列内部是链表还是斜堆。

### 3.4 调度类初始化流程

从内核入口 `kern_init()`（`code/kern/init/init.c`）到调度系统开始工作的完整启动顺序如下：

1. `cons_init()` → `print_kerninfo()` → `dtb_init()`：初始化串口并解析设备树物理内存范围。
2. `pmm_init()`：建立物理页分配器、页表与 SLOB 内核小对象分配器（`kmalloc` 可用）。
3. `pic_init()` → `idt_init()`：设置 `sscratch = 0`、`stvec = __alltraps`、开启 `SSTATUS_SUM`。
4. `vmm_init()`：完成虚拟内存自检。
5. **`sched_init()`**（`init.c:40`）：
   - `list_init(&timer_list)`；
   - `sched_class = &default_sched_class;`（第二轮切为 `&stride_sched_class`），通过全局指针将具体调度策略对象与框架绑定；
   - `rq = &__rq; rq->max_time_slice = MAX_TIME_SLICE;`；
   - 调用 `sched_class->init(rq)`（即 `RR_init` 或 `stride_init`）初始化队列，输出 `sched class: <name>`。
6. **`proc_init()`**（`init.c:41`）：创建 `idleproc`（PID 0）并通过 `kernel_thread(init_main, ...)` 创建 `initproc`（PID 1），其尾部调用 `wakeup_proc(initproc)` → `sched_class_enqueue(initproc)` 将 `initproc` 放入已初始化好的 `rq`。**因此 `sched_init()` 必须严格早于 `proc_init()`**。
7. `clock_init()` → `intr_enable()`：使能 `SIE.STIE`、预约首个 SBI 定时事件并开启全局 S 态中断。
8. `cpu_idle()`：PID 0 循环检测 `current->need_resched`，在首次时钟中断或初始化置位后调用 `schedule()` 切入 `initproc` → `user_main` → 用户进程。

### 3.5 完整进程调度流程图与 `need_resched` 的作用

```mermaid
flowchart TD
    A["用户进程 P1 在 U 态执行<br/>(sscratch = P1 内核栈顶, SPP = 0)"] --> B["SBI 定时器到期触发 IRQ_S_TIMER"]
    B --> C["__alltraps / SAVE_ALL<br/>csrrw 切换至内核栈, sscratch=0, 压栈 288B trapframe"]
    C --> D["trap(tf) 保存外层 otf, 记录 in_kernel = 0"]
    D --> E["trap_dispatch(tf): cause 最高位为 1"]
    E --> F["interrupt_handler(tf): IRQ_S_TIMER<br/>1. clock_set_next_event()<br/>2. ticks++<br/>3. sched_class_proc_tick(current)"]
    F --> G{"current == idleproc ?"}
    G -- 是 --> H["idleproc->need_resched = 1"]
    G -- 否 --> I["sched_class->proc_tick(rq, P1)<br/>(RR_proc_tick / stride_proc_tick)<br/>time_slice--"]
    I --> J{"time_slice == 0 ?"}
    J -- 否 --> K["保持 need_resched = 0, 返回 trap()"]
    J -- 是 --> L["置位 P1->need_resched = 1, 返回 trap()"]
    H --> M["trap() 恢复 current->tf = otf<br/>检查 !in_kernel 返回用户态边界"]
    K --> M
    L --> M
    M --> N{"P1->flags & PF_EXITING ?"}
    N -- 是 --> O["do_exit(-E_KILLED) 永不返回"]
    N -- 否 --> P{"P1->need_resched == 1 ?"}
    P -- 否 --> Z["__trapret / RESTORE_ALL<br/>sscratch = 内核栈顶, sret 回到 P1 用户态"]
    P -- 是 --> Q["schedule() (local_intr_save 关中断)"]
    Q --> R["P1->need_resched = 0<br/>若 P1 为 RUNNABLE: sched_class_enqueue(P1)"]
    R --> S["next = sched_class_pick_next()"]
    S --> T{"next != NULL ?"}
    T -- 是 --> U["sched_class_dequeue(next)"]
    T -- 否 --> V["next = idleproc"]
    U --> W["next->runs++; 若 next != P1 调用 proc_run(next)"]
    V --> W
    W --> X["proc_run(P2): current=P2, 写 Sv39 satp + sfence.vma<br/>switch_to(&P1->context, &P2->context)"]
    X --> Y["P2 恢复内核栈与 ra (forkret 或上次 schedule 返回点)<br/>local_intr_restore 恢复中断"]
    Y --> Z2["__trapret / RESTORE_ALL<br/>sscratch = P2 内核栈顶, sret 进入 P2 用户态"]
```

**`need_resched` 标志在调度过程中的关键作用**：
1. **延迟调度与不可抢占内核安全**：uCore 采用**不可抢占内核**模型。当进程在内核态执行页表操作、持有 `mm_lock` 或修改全局进程链表时，如果此时发生了时钟中断，`interrupt_handler()` 仅通过 `proc_tick()` 置位 `current->need_resched = 1`，而**不在中断处理函数内直接调用 `schedule()`**。随后 `trap()` 检测到 `in_kernel == true`，不会触发切换，直到该进程安全完成内核临界区操作、准备返回用户态（`!in_kernel`）或主动调用 `schedule()` 时才真正切换。
2. **统一汇聚多种调度诱因**：无论是时钟时间片耗尽（`RR_proc_tick`/`stride_proc_tick`）、用户主动让出（`sys_yield` → `do_yield` 置 `need_resched = 1`），还是 `idleproc` 收到时钟节拍，最终都归一化为 `need_resched` 布尔标志，由 `trap()` 返回边界或 `cpu_idle()` 统一驱动 `schedule()`，极大简化了并发控制。

### 3.6 调度算法切换机制

以从 RR 切换到 Stride（或未来接入 FIFO/SJF/CFS）为例，在当前框架下仅需三步：
1. **新建算法实现文件**（如 `kern/schedule/default_sched_stride.c`）：实现 `init`、`enqueue`、`dequeue`、`pick_next`、`proc_tick` 五个静态函数，并导出一个 `struct sched_class stride_sched_class` 实例。
2. **在头文件声明外部符号**：在 `kern/schedule/default_sched.h` 添加 `extern struct sched_class stride_sched_class;`（原包已预留）。
3. **单行切换绑定**：在 `kern/schedule/sched.c` 的 `sched_init()` 中将 `sched_class = &default_sched_class;` 改为 `sched_class = &stride_sched_class;`。

整个过程中，`trap.c`、`trapentry.S`、`switch.S`、`syscall.c`、`proc.c` 以及 `sched.c` 中的 `wakeup_proc()`、`schedule()`、`sched_class_proc_tick()` **全部无需修改**，充分体现了开闭原则（对扩展开放、对修改关闭）。此外，课程评分注入器 `tools/inject.py` 会定位 `sched.c` 的 `#include <default_sched.h>` 与 `sched_init()` 尾部并同时注入 `test_lab6_rr_scheduler()` 和 `test_lab6_stride_scheduler()`，因此保留这两个锚点即可在同一份代码上同时接受两种调度类的单元测试。

---

## 4. 两轮跨模块联调与 GDB 端到端跟踪验证

为了在不污染仓库中 B/C 独立维护文件的前提下完成分工 A 的充分验证，我在独立临时沙箱 `/tmp/lab6_a_verify` 中将本分支分工 A 的 5 个真实文件与前序内存/进程实现及 RR/Stride 调度模块组合，完整执行了两轮联调与 GDB 跟踪（正式仓库 `code/` 仅保留分工 A 的 5 个文件改动）。

### 4.0 独立模拟调度类回调顺序验证（宿主机 ASan + UBSan）

按分工文档要求，在宿主机使用 `gcc -Wall -Wextra -Werror -fsanitize=address,undefined` 直接包含真实的 `code/kern/schedule/sched.c` 并接入 `mock_scheduler`，完整验证了 6 组框架回调顺序（日志见 [mock-sched-callbacks.log](../evidence/A-lab6/mock-sched-callbacks.log)）：

| 用例 | 实测回调序列与状态 | 验证点 |
| --- | --- | --- |
| Case 1 `sched_init` | `init(max=5);` | 初始化 `rq->max_time_slice = 5` 并调用策略 `init` |
| Case 2 空队列 | `pick_next(NULL);` · `idle.runs=1, need_resched=0` | `idleproc` 不入队，空队列回退 `idleproc` 且不调 `proc_run` |
| Case 3 唤醒与防重入 | `enqueue(pid=1,num=1);` · 重复唤醒输出 `warn` 且 `rq.proc_num=1` | 避免 `PROC_RUNNABLE` 进程二次入队破坏链表/斜堆 |
| Case 4 当前进程再次当选 | `enqueue(pid=1,num=1); pick_next(pid=1); dequeue(pid=1,num=0);` · `p1.runs=2` | 仅有一可运行进程时仍维护出/入队语义，因 `next == current` 不调用 `proc_run` |
| Case 5 时间片耗尽切换 | 5 次 `proc_tick(slice=4..0, resched=0..1)` → `enqueue(1); pick_next(2); dequeue(2); proc_run(1->2);` | 验证耗尽前后 `PID`（1→2）、`need_resched`（1→0）与 `runs`（`p1=2, p2=1`） |
| Case 6 阻塞与再唤醒 | `P2/P1` 置 `PROC_SLEEPING` 后均不入队，退回 `idleproc`（`runs=2`）；`sched_class_proc_tick(idleproc)` 仅置 `need_resched=1`；再 `wakeup_proc(P2)` 后 `proc_run(0->2)` | 覆盖阻塞、空闲节拍与重新唤醒全路径，中断保存深度最终归零 |

### 4.1 第一轮联调（RR 调度器）

保持 `sched_init()` 绑定 `default_sched_class`（`RR_scheduler`）：

- **`priority` 测试**（[round1-rr-priority.log](../evidence/A-lab6/round1-rr-priority.log)）：
  - 启动输出 `sched class: RR_scheduler`、`++ setup timer interrupts`；
  - 5 个子进程（PID 3–7）尽管依次调用 `SYS_lab6_set_priority` 设置优先级 1–5，但在 RR 轮转下于 `time = 2010 ms` 各自累计的 `acc` 高度接近（`868000`、`888000`、`892000`、`892000`、`900000`），最终输出 `sched result: 1 1 1 1 1`、`all user-mode processes have quit.`、`init check memory pass.`。
- **`matrix` 并发测试**（[round1-rr-matrix.log](../evidence/A-lab6/round1-rr-matrix.log)）：
  - 21 个矩阵乘法子进程（PID 3–23）在时间片耗尽后交替抢占运行，长任务（如 PID 9/10/13/15/17/19/22）与短任务交错完成，最终输出 `matrix pass.` 与 `init check memory pass.`。
- **前序回归测试**（[round1-rr-regression.log](../evidence/A-lab6/round1-rr-regression.log)）：
  - `hello`、`pgdir`、`yield`、`exit`、`badarg`、`forktest`、`waitkill` 共 7 项全部 `[PASS]` 且通过 `init check memory pass.`，验证了 A 补全的 `trap.c`、`trapentry.S`、`syscall.c`、`switch.S` 与 `sched.c` 与前序全部路径兼容。

![第一轮联调 RR 调度器下 priority 与 matrix 运行结果](../images/A-02-round1-rr-priority-matrix.png)

*图 A-2　第一轮联调（`RR_scheduler`）下 `priority`（`sched result: 1 1 1 1 1`）、`matrix`（`matrix pass.`）及 7 项回归的 QEMU 串口输出与 `init check memory pass.`。*

### 4.2 GDB 从时钟中断到进程切换的端到端跟踪（第一轮 RR）

使用 QEMU 6.2.0（`-kernel bin/ucore.img -gdb tcp::12345 -S`）配合 `gdb-multiarch 12.1` 对 `priority` 进行 7 阶段全链路观测（完整日志见 [round1-rr-gdb-clock-to-switch.log](../evidence/A-lab6/round1-rr-gdb-clock-to-switch.log)）：

| 阶段 | 断点位置 | 实测关键状态 | 结论验证 |
| --- | --- | --- | --- |
| 1. 调度器初始化 | `sched_init` 结束 | `sched_class = &default_sched_class`（`"RR_scheduler"`），`rq->max_time_slice = 5`，`rq->proc_num = 0` | 框架正确绑定 RR 调度类并初始化空队列 |
| 2. Lab 6 优先级系统调用 | `syscall` | `current->pid = 2`，`a0 = 255`（`SYS_lab6_set_priority`），`a1 = 6`，`epc = 0x800108` | `exception_handler` 已先推进 `epc += 4`，`syscall()` 正确识别 255 号调用 |
| 3. 时钟中断进入 | `interrupt_handler` | `tf->cause = 0x8000000000000005`（`IRQ_S_TIMER`），`tf->status = 0x8000000000046020`（`SPP=0` U 态），`tf->epc = 0x8006da`，`ticks = 7`，`current->pid = 3`，`time_slice = 1`，`need_resched = 0` | 成功捕获 U 态子进程最后 1 个时间片到期瞬间 |
| 4. 节拍递减与标记 | `sched_class_proc_tick` 前/后 | 执行前 `time_slice = 1, need_resched = 0`；执行 `RR_proc_tick` 后 **`time_slice = 0, need_resched = 1`** | 时钟中断通过框架统一接口准确触发重调度请求 |
| 5. 返回边界进入调度 | `schedule` | 回溯来自 `trap()` 返回边界；`current->pid = 3`，`state = PROC_RUNNABLE`，`need_resched = 1`，`rq->proc_num = 4` | 验证“运行中进程不在 `rq` 中”（5 个子进程中 4 个在队列） |
| 6. 切换页表与上下文 | `proc_run` → `switch_to` | `prev->pid = 3`（`pgdir = 0x805d5000`）→ `next->pid = 4`（`pgdir = 0x806dd000`）；`switch_to` 入口 `$a0 = 0xffffffffc04c7570`、`$a1 = 0xffffffffc04c77e0`、`$satp = 0x80000000000806dd`、`$sp = 0xffffffffc05d4e80`、`$ra = 0xffffffffc02042ee`；执行 28 条 `sd/ld` 至 `ret` 前：**`$sp = 0xffffffffc06dcee0`**（PID 4 内核栈）、**`$ra = 0xffffffffc020420c`**（`forkret`） | 完整验证从 `IRQ_S_TIMER` 到 Sv39 `satp` 切换与 `switch_to` 内核栈/返回地址切换的闭环 |
| 7. Lab 6 时钟系统调用 | `syscall` (`a0=17`) | `current->pid = 4`，`a0 = 17`（`SYS_gettime`），`ticks = 8`，返回后 `tf->gpr.a0 = 80` | 验证 `sys_gettime = ticks * 10` ms 精确返回 |

![GDB 跟踪前半段：sched_init、IRQ_S_TIMER 与 time_slice 耗尽置位 need_resched](../images/A-03-gdb-clock-to-tick.png)

*图 A-3　GDB 观测到 `sched_init` 绑定 `RR_scheduler`，`interrupt_handler` 捕获 `IRQ_S_TIMER`（`cause = 0x8000000000000005`），经 `sched_class_proc_tick` 后 `time_slice` 由 1 减为 0 且 `need_resched` 由 0 变为 1。*

![GDB 跟踪后半段：schedule、proc_run 与 switch_to 上下文及页表切换](../images/A-04-gdb-schedule-to-switch.png)

*图 A-4　GDB 观测到 `schedule()` → `proc_run()`（PID 3→4，`pgdir 0x805d5000 → 0x806dd000`）→ `switch_to` 执行前后 `$sp`、`$ra` 与 `$satp` 的切换，以及 `SYS_gettime` 返回 `ticks * 10`。*

### 4.3 第二轮联调（Stride 调度器切换与官方 `make grade`）

仅修改 `sched.c` 中 `sched_init()` 的一行（`sched_class = &stride_sched_class;`），其余所有模块零改动：

- **`priority` 测试**（[round2-stride-priority.log](../evidence/A-lab6/round2-stride-priority.log)）：
  - 启动输出 `sched class: stride_scheduler`；
  - 5 个子进程在 `time = 2010~2020 ms` 退出，按优先级 1–5 获得的 `acc` 呈明显线性递增：`308000`（PID 3, prio 1）、`476000`（PID 4, prio 2）、`652000`（PID 5, prio 3）、`804000`（PID 6, prio 4）、`956000`（PID 7, prio 5），相邻档位差约 `162000`，输出 `sched result: 1 2 2 3 3`（与指导书参考结果 `1 1 2 2 3` 高度吻合），且 `init check memory pass.`。
- **`matrix` 测试**（[round2-stride-matrix.log](../evidence/A-lab6/round2-stride-matrix.log)）：21 个子进程全部完成，输出 `matrix pass.` 与 `init check memory pass.`。
- **Stride 模式下 GDB 切换验证**（[round2-stride-gdb-switch.log](../evidence/A-lab6/round2-stride-gdb-switch.log)）：观测到 `sched_class = &stride_sched_class`，PID 7（`lab6_priority = 5`）经 `stride_proc_tick` 将 `time_slice` 从 1 减至 0、`need_resched` 置 1；进入 `schedule()` 时 `rq->lab6_run_pool = 0xffffffffc04c7db8`（非空斜堆根）；随后 `proc_run` + `switch_to` 切换至 PID 6（`pgdir: 0x809f5000 → 0x808ed000`，`$satp = 0x80000000000808ed`，`$sp: 0xffffffffc09f4e80 → 0xffffffffc08ecee0`）。
- **官方评分脚本 `make grade`**（[round2-make-grade.log](../evidence/A-lab6/round2-make-grade.log)）：
  - `tools/inject.py` 成功定位分工 A 维护的 `sched.c` 锚点并输出 `lab6 injection complete`；
  - `[Test RR Scheduler] PASS`（10/10）、`[Test Stride Scheduler] PASS`（10/10）、`priority` 行为检查（30/30）、内存与时钟自检输出（10/10）全部 `OK`，**Total Score: 60/60**。

![第二轮联调 Stride 调度器下 priority 按优先级分配 CPU 结果](../images/A-05-round2-stride-priority.png)

*图 A-5　第二轮联调（`stride_scheduler`）下 `priority` 的 QEMU 串口输出：`sched class: stride_scheduler`，各子进程 `acc` 随优先级 1→5 显著递增，最终通过 `init check memory pass.`。*

![官方 make grade 评分 60/60 满分输出](../images/A-06-make-grade-60.png)

*图 A-6　运行 `make grade` 的完整终端输出：展示 `lab6 injection complete`、`RR Scheduler: OK`、`Stride Scheduler: OK`、`priority` 校验通过及 `Total Score: 60/60`。*
