# Lab 6 进程调度实验报告

**最终结果为 [60/60](evidence/C-lab6/grade.log)，提交版本启用 Stride。** 在相同的五个计算任务上，RR 让各进程获得近似相同的执行机会，Stride 让权重大的进程更常被选中。原版两秒测试能看出趋势，延长观察和固定权重测试进一步验证了长期比例。

## 一、实验目标、分工与验收

实验先让进程控制块和时钟中断接入统一调度框架，再用 RR 验证轮转，最后换成 Stride，观察优先级如何影响 CPU 分配。三个模块共用进程创建、唤醒和上下文切换代码。

| 成员 | 手册任务 | 主要实现 |
| --- | --- | --- |
| A 柯云超（2413575） | 模块一任务二、三 | [时钟中断](../code/kern/trap/trap.c)、[调度框架](../code/kern/schedule/sched.c)、上下文切换与 GDB 跟踪 |
| B 匡航逸（2412235） | 模块一任务一、模块二 | [进程控制块与生命周期](../code/kern/process/proc.c)、[RR](../code/kern/schedule/default_sched.c) |
| C 刘华彬（2411238） | 模块三、集成验证 | [内存管理](../code/kern/mm/)、[Stride](../code/kern/schedule/default_sched_stride.c)、比例测试 |

[完整提示词与执行记录](prompt.md) 按 A、B、C 排列。每份提示词先列任务和依赖，再写函数应维护的状态，最后给出可以检查的结果。第二至四节按[手册练习](../../_book/lab6/lab6_2_1_exercises.html)顺序回答，第五节给出两种算法的实测数据。

### 最终评分

在 `labs/code/` 中执行 `make grade`，输出如下。

```text
lab6 injection complete
priority:                (3.2s)
  -check result:                               -RR Scheduler:                             OK
  -Stride Scheduler:                         OK
OK
  -check output:                             OK
Total Score: 60/60
```

[评分脚本](../code/tools/grade.sh) 在临时副本中运行两种调度类的接口测试、原版 `priority` 和内存自检。评分不直接检查 CPU 份额比例，因此另做第五节的对照实验。为适配本机 OpenSBI，评分脚本只修改了 QEMU 启动参数，测试断言和分值保持原样。

## 二、模块一 · 调度器准备与框架分析

### 任务一 · 新进程何时入队

B 在 `alloc_proc()` 里保留原有进程控制块（PCB）字段的初始化，另设六个调度字段。

| 字段 | 初值与用途 |
| --- | --- |
| `rq`、`run_link` | 队列指针为空，链表节点自环，表示尚未排队。 |
| `time_slice` | 初值为 0，第一次入队时由策略分配。 |
| `lab6_run_pool` | 用 `skew_heap_init` 清空斜堆节点，避免指向旧节点。 |
| `lab6_stride`、`lab6_priority` | 累计值为 0，初始权重为 1。 |

内核栈、地址空间和初始现场准备好后，`do_fork()` 调用 `wakeup_proc()`。这样调度器只会选到已经准备好的进程。退出时，`do_exit()` 释放用户映像，父进程通过 `do_wait()` 回收内核栈和 PCB。

### 任务二 · 时钟如何驱动调度

[A 的提示词](prompt.md)要求时钟处理与具体策略分开。A 在 `interrupt_handler()` 的 `IRQ_S_TIMER` 分支中调用 `clock_set_next_event()` 预约下次中断，递增 `ticks`。当 `current` 有效时，调用 `sched_class_proc_tick(current)`。普通进程由当前策略扣减时间片，空闲进程直接请求重调度。其他中断沿用原有处理路径。

### 任务三 · 调度框架六问

**1. 五个函数指针分别在什么时候调用？**

| 接口 | 调用时机 | 职责 |
| --- | --- | --- |
| `init` | `sched_init` 绑定策略后 | 初始化队列 |
| `enqueue` | 唤醒进程，或当前进程仍可运行并让出 CPU 时 | 将进程加入等待队列 |
| `pick_next` | 每次调度时 | 选出候选进程，空队列返回 NULL |
| `dequeue` | 选中候选进程后 | 把它移出队列，避免运行时重复排队 |
| `proc_tick` | 普通进程收到时钟节拍时 | 消耗时间片，必要时置位 `need_resched` |

`struct sched_class` 还包含用于打印策略名的 `name`。通过函数指针，框架能用同一组调用完成不同算法的队列操作，时钟和唤醒路径都无需判断算法名称。

**2. Lab6 为什么同时提供链表和斜堆？**

本组 Lab5 没有独立的 `run_queue`，每次调度都要扫描包含睡眠进程等在内的 `proc_list`。Lab6 保留全进程表，另用运行队列管理等待 CPU 的就绪进程。RR 用 `run_list` 在队尾插入、从队首选取。Stride 用 `lab6_run_pool` 直接读取最小累计值。两种策略共用计数和最大时间片，各自维护一种容器。

**3. 三个框架函数如何分工？**

`sched_init()` 选择算法并初始化队列。`wakeup_proc()` 把进程改为就绪态、清除等待原因，并将新唤醒的非当前普通进程入队。`schedule()` 关本地中断，清除本次调度请求，重新安排可运行的当前进程，选出下一进程并增加其 `runs`。只有目标改变时才调用 `proc_run()`，最后恢复原中断状态。

**4. 启动时如何绑定默认算法？**

[内核入口](../code/kern/init/init.c) 在物理内存、中断入口和虚拟内存初始化后调用 `sched_init()`。第一轮将 `sched_class` 指向 RR 的 `default_sched_class`，让 `rq` 指向全局队列 `__rq`，设置 `max_time_slice = 5`，再调用 `init(rq)`。随后 `proc_init()` 创建并唤醒 init 进程，此时队列必须已经可用。最后启动时钟、开中断并进入 `cpu_idle()`。

**5. 时间片耗尽后，CPU 如何交给下一进程？**

```mermaid
flowchart TD
    T[时钟中断 IRQ_S_TIMER] --> I[续订时钟并增加 ticks]
    I --> K{current 有效吗}
    K -->|否| R[返回原执行流]
    K -->|是| P[sched_class_proc_tick]
    P --> Q[普通进程调用 proc_tick 扣减时间片<br/>耗尽或处于 idle 时置 need_resched]
    Q --> D{返回用户态且有调度请求吗}
    D -->|否| R
    D -->|是| S[schedule 关中断并清除请求]
    A[idle 检测到请求或进程主动等待、退出] --> S
    S --> E{当前是可运行的非空闲进程吗}
    E -->|是| B[enqueue 当前进程]
    E -->|否| N[pick_next]
    B --> N
    N --> F{有候选进程吗}
    F -->|是| G[dequeue 候选进程]
    F -->|否| H[选择 idleproc]
    G --> J[增加 next.runs]
    H --> J
    J --> L{next 与 current 不同吗}
    L -->|否| M[恢复中断状态并继续运行]
    L -->|是| X[proc_run 更新 current 和页表<br/>switch_to 恢复目标上下文]
```

`need_resched` 记录请求，让内核在合适的位置切换。时钟打断内核态时，内核先继续原来的工作。用户进程在返回用户态前检查标志，等待和退出也可以主动调用 `schedule()`。

A 在 RR 临时副本中用 [GDB 跟踪](evidence/A-lab6/round1-rr-gdb-clock-to-switch.log)看到，PID 3 的剩余时间片从 1 变为 0，调度标志从 0 变为 1。随后 `proc_run()` 将当前进程切到 PID 4，更新 Sv39 页表并刷新 TLB。`switch_to()` 保存和恢复 `ra`、`sp`、`s0–s11`，PID 4 从 `forkret` 首次运行。见[时钟断点](images/A-03-gdb-clock-to-tick.png)和[切换断点](images/A-04-gdb-schedule-to-switch.png)。

**6. 如何切换到 Stride？**

课程在 [default_sched.h](../code/kern/schedule/default_sched.h) 中已声明两种调度类。实现五个回调后，在策略文件中导出 `stride_sched_class`。在 `sched_init()` 中把 `&default_sched_class` 改为 `&stride_sched_class`，重新构建后检查启动输出 `sched class: stride_scheduler`。通用调度和中断代码保持不变。

## 三、模块二 · RR 时间片轮转

**提示词与实现。** [B 的最终提示词](prompt.md)规定队列操作顺序和边界条件。[RR 实现](../code/kern/schedule/default_sched.c)逐项对应如下。

- `RR_init` 建立空链表，计数清零。最大时间片未设置或无效时取 5。
- `RR_enqueue` 用 `list_add_before` 插到表头节点之前，即队尾。保留有效剩余时间片，耗尽或超出上限才补足。断言检查重复入队。
- `RR_pick_next` 读取首个节点，空队列返回 NULL。`RR_dequeue` 检查归属后用 `list_del_init` 摘下节点并恢复自环。两次队列修改都同步更新 `rq` 和 `proc_num`。
- `RR_proc_tick` 只递减正数，耗尽时设置调度请求。仍可运行的进程在下一次调度时排到队尾。

**同名函数比较。** Lab5 的 `wakeup_proc()` 只需改状态，因为调度器会扫描全进程表。Lab6 还要把新就绪进程入队。若沿用旧实现，进程即使已经是 `PROC_RUNNABLE`，也可能一直无法被选中。

**运行现象与取舍。** [QEMU 输出](evidence/C-lab6/rr-priority.log)显示五个不同权重的子进程各完成约 76 万次循环。RR 的队列操作为常数时间，持续就绪的进程能轮流运行，但高优先级任务也要排队。每个节拍约 10 ms，当前时间片约 50 ms。缩短时间片可改善响应，却会增加切换成本和缓存干扰。时间片过长时，队尾任务等待更久。完整评分输出见第一节。

**拓展提示词。** 优先级版可增加“按优先级分队列，同级轮转，优先选择最高非空队列。说明优先级调整后如何移队，并用老化机制防止低优先级进程长期等待”。当前实现只支持单核，关本地中断无法保护其他核的并发访问。多核版应增加“每核维护 current 和就绪队列，用锁保护共享状态，规定迁移锁顺序，测试负载均衡、跨核唤醒与重复入队”。

## 四、模块三 · Stride 比例调度

### 4.1 提示词与实现核对

[C 的最终提示词](prompt.md)要求用斜堆选择累计值最小的进程，并把选取、记账和出队的顺序写清楚。[实现](../code/kern/schedule/default_sched_stride.c)中，权重越大，每次记入的步长越小，因此该进程更快再次成为最小值。每次可用的最大时间片仍是 5 个节拍。

| 接口 | 实现与检查点 |
| --- | --- |
| `stride_init` | 初始化链表、空堆、计数，保留有效的最大时间片。 |
| `stride_enqueue` | 检查进程尚未入队，必要时补足时间片，插入斜堆并更新堆根、归属与计数。重新入队保留累计值。 |
| `proc_stride_comp_f` | 由堆节点反查 PCB，按无符号差的最高位判断先后，归一化为 −1、0、1，满足斜堆对 −1 的精确判断。 |
| `stride_pick_next` | 空堆返回 NULL。选中根后只增加一次步长，随后框架立即出队，期间没有其他堆操作。 |
| `stride_dequeue` | 保存删除后的新堆根，清空节点指针和队列归属，递减计数。 |
| `stride_proc_tick` | 消耗剩余时间片，到零置 `need_resched`，由返回路径决定何时调度。 |

### 4.2 累计值回绕后如何比较

代码取 `BIG_STRIDE` 为 $B=2^{24}$，有效权重 $w=\max(1,priority)$，步长 $d=\max(1,\lfloor B/w\rfloor)$。两个下限分别防止除零和大权重导致步长停在零。对初值相同、持续就绪的固定集合，假设本轮最小累计值是 $m$，全部累计值都在 $[m,m+B]$。只把最小值增加至多 $B$，更新后仍在区间内。由归纳法，最大差始终不超过 $B<2^{31}$，所以即便跨过 32 位零点，模差最高位仍能判断先后。长期睡眠或很晚加入的进程可能超出这个范围，当前算法未补偿这类历史差距。

[边界测试](资料/C-stride-test.c) 将两个累计值设为 `0xfffffffe` 和 `3`。前者在回绕前，累计值少 5，测试确认先选前者。它的权重为 0，按权重 1 记账。另一个进程取最大无符号权重，步长仍为 1。

### 4.3 为什么长期分配接近权重比

经过 $n_i$ 次选择，进程 $i$ 的累计增量为 $n_i d_i$。各进程累计值之差有界，运行足够久时 $n_i/n_j$ 趋近 $d_j/d_i$，在取整误差较小时约为 $w_i/w_j$。当各进程都用满等长时间片时，调度次数比例也近似 CPU 时间比例。主动让出、阻塞和极大权重下的步长截断会影响该近似。

## 五、QEMU 同机对照

下表按子进程优先级列出 `acc / time(ms)`。时间取子进程打印的系统时钟，`acc` 是忙循环次数，可用于对比相同负载的执行进度。

| 权重 | [RR 原版](evidence/C-lab6/rr-priority.log) | [Stride 原版](evidence/C-lab6/stride-priority.log) | [Stride 延长观察](evidence/C-lab6/stride-priority-20s.log) |
| --- | ---: | ---: | ---: |
| 1 | 768000 / 2010 | 368000 / 2010 | 2712000 / 20010 |
| 2 | 756000 / 2010 | 588000 / 2020 | 5264000 / 20010 |
| 3 | 780000 / 2010 | 764000 / 2020 | 7764000 / 20010 |
| 4 | 784000 / 2020 | 964000 / 2010 | 10240000 / 20010 |
| 5 | 756000 / 2010 | 1148000 / 2010 | 12776000 / 20010 |
| 相对权重 1 的次数比 | 1 / 0.98 / 1.02 / 1.02 / 0.98 | 1 / 1.60 / 2.08 / 2.62 / 3.12 | 1 / 1.94 / 2.86 / 3.78 / 4.71 |

**原版结果。** RR 输出 `1 1 1 1 1`，Stride 输出 `1 2 2 3 3`。原版两秒内只有约 40 个完整时间片，各子进程第一次被选中时按默认权重 1 记账，运行后才设置各自权重。首轮、结束时刻以及整片粒度都会影响短时比例。

**延长观察。** 仅在临时副本将 `priority.c` 的 `MAX_TIME` 从 2000 改为 20000 后重新构建，取整结果由 `1 2 2 3 3` 变为 `1 2 3 4 5`。另用 [主机测试](资料/C-stride-test.c) 连续选择 150000 次，五个固定权重的[实测次数](evidence/C-lab6/host.log)为 10000、20000、30000、40000、50000。

[RR](evidence/C-lab6/rr-matrix.log) 和 [Stride](evidence/C-lab6/stride-matrix.log) 均完成 21/21 个矩阵子任务，堆占用均从 704 字节回到 704 字节。两次空闲物理页都减少 2 页。在临时副本的 `kallocated` 入口打印 `arena_pages`，[复测](evidence/C-lab6/cache-matrix.log) 显示 SLOB 持有页从 2 增至 4，恰好解释这两页差额。

## 六、实现中遇到的问题与验证

| 现象 | 原因与处理 | 验证 |
| --- | --- | --- |
| A 编译时找不到三个访存异常宏 | 对照本版 riscv.h 改用 `CAUSE_FETCH_ACCESS`、`CAUSE_LOAD_ACCESS`、`CAUSE_STORE_ACCESS` | [5 个文件编译通过](evidence/A-lab6/compile-a-5files.log)，[6 组回调测试通过](evidence/A-lab6/mock-sched-callbacks.log) |
| B 的测试队列清零后时间片为 0 | 单独调用 RR_init 时未经过框架赋值，增加默认值 5 | [RR 主机测试和 11 个用户程序通过](evidence/B-lab6/summary.json) |
| B 阶段完整评分链接失败 | [链接日志](evidence/B-lab6/official-grade-build.log)显示缺少 stride_sched_class。注入测试同时引用两种策略，C 补齐后重新评分 | [最终评分 60/60](evidence/C-lab6/grade.log) |
| C 编译时缺少内存实现，GCC 15 拒绝整数实参 | 参考本组 `c78dbb8` 补齐 First-Fit、页表操作、普通页复制和 SLOB 占用统计。将传给 `kva2page` 的地址转为指针 | [分配器、页表、kmalloc、VMA 和 VMM 自检通过](evidence/C-lab6/stride-priority.log) |
| 本机 QEMU 7 停在 OpenSBI | 原 loader 参数下下一跳地址为零。改用 `-kernel`，启用分页时临时保留恒等映射，跳至内核高地址后撤销 | [用户程序启动并完成回收](evidence/C-lab6/stride-exit.log) |

## 七、实验与操作系统原理

| 原理 | 本实验如何体现 | 适用范围 |
| --- | --- | --- |
| 调度机制与策略分离 | 框架决定何时调度，调度类决定选谁 | 全局只启用一种策略 |
| 抢占式分时 | 时钟收回控制权，时间片耗尽后请求切换 | 内核态不会因时间片耗尽立即被抢占 |
| 就绪队列 | RR 按排队顺序选取，Stride 按累计值选取 | 单核共用一个运行队列 |
| 比例公平 | 固定权重、用满时间片时，长期 CPU 份额接近权重比 | 主动让出、阻塞及整数取整会造成偏差 |
| 上下文切换 | `proc_run` 切换地址空间，`switch_to` 切换执行现场 | 内核切换只需保存部分寄存器，陷入帧还要保存异常返回所需的状态 |

本实验没有实现多核负载均衡、实时任务的截止期保证、按交互行为调整优先级的多级反馈队列，也未处理长期睡眠进程唤醒后的份额补偿。扩展练习中的其他调度算法和 CFS 未纳入本次测试。

## 附录 · 环境与复现

| 环境项 | A 联调与验证环境（2413575） | B 环境（2412235） | C 环境（2411238） |
| --- | --- | --- | --- |
| 操作系统 | WSL2 Ubuntu 22.04.5 LTS（Linux 6.6.87.2） | WSL2 Ubuntu 24.04.4 LTS（Linux 6.6.87.2） | Ubuntu 22.04.5 LTS |
| RISC-V 工具链 | `riscv64-unknown-elf-gcc 10.2.0` / `ld 2.35` | `riscv64-unknown-elf-gcc 13.2.0` | riscv64-unknown-elf-gcc 15.1.0 |
| QEMU / GDB | `make qemu` & `make grade`：QEMU 4.1.1 + GDB 10.1；CSR/切换跟踪：QEMU 6.2.0 + `gdb-multiarch 12.1` | QEMU 8.2.2 / `gdb-multiarch 15.1` | QEMU 7.0.0 / GDB 16.3.90 |

在 `code/` 下运行 `make build-priority` 和 `make qemu`。将构建目标换为 `build-matrix` 可复测矩阵任务。按第二节第六问切换调度类后重新构建，再运行相同用例。最终评分执行 `make grade`。A、B 的早期验证使用各自的临时副本，第五节的同机数据来自 C 的环境。

A 的临时副本截图可用于复核[编译](images/A-01-compile-a-files.png)、[RR](images/A-02-round1-rr-priority-matrix.png)、[Stride](images/A-05-round2-stride-priority.png) 和[副本评分](images/A-06-make-grade-60.png)。正式评分见第一节。

主机端回绕和比例检查在 `code/` 下用 Bash 运行。

```bash
gcc -O1 -g -fno-builtin -nostdinc -Wall -Werror -Wno-unused -D__riscv_xlen=64 -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie -Ilibs -Ikern/{debug,driver,trap,mm,libs,sync,process,schedule,syscall} ../report/资料/C-stride-test.c kern/schedule/default_sched_stride.c -o /tmp/lab6-stride-test
/tmp/lab6-stride-test
```
