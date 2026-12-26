# Lab6 B · PCB 初始化与 RR 调度

负责人：匡航逸，2412235。日期：2026-12-26。源码基线为 `27e9d0f`，进程管理参照 Lab5 的 `c78dbb8`。

[实现约定](B-spec.md) · [完整提示词](B-prompts.md) · [验证汇总](../evidence/B-lab6/summary.json)

## 一、实现顺序与接口约定

调度器需要先取得初值确定的 PCB，再把可运行进程组织为运行队列，最后由时钟节拍驱动时间片消耗。`alloc_proc()` 负责初始化，`wakeup_proc()` 负责将新就绪进程入队，`schedule()` 负责当前进程重新入队、选择和出队，`proc_run()` 负责切换页表与执行上下文。RR 通过五个回调决定队列顺序和时间片规则。

实现分两步进行。先从 Lab5 迁移创建、装载、退出和等待路径，按 Lab6 的线程入口和头文件调整接口；再实现 RR，验证进程状态、队列归属和时间片变化。源码改动集中在 `code/kern/process/proc.c` 与 `code/kern/schedule/default_sched.c`。

spec 先约定三个状态关系：新 PCB 尚未入队；等待 CPU 的可运行进程只在一个队列中；当前运行进程已经出队。随后按函数写明输入、状态变化、错误返回和清理顺序。提示词将这些约束逐项展开，并明确 `pick_next()` 只选择、由框架出队，防止接口重复删除节点。

## 二、PCB 初始化与进程管理

### 2.1 `alloc_proc()` 的字段初值

函数在 `code/kern/process/proc.c` 的 `//lab6 function1-1 2412235 update alloc_proc` 处实现。分配后先清零整个 PCB，再设置非零初值和各类节点。

| 字段 | 初值 | 含义 |
| --- | --- | --- |
| `state`、`pid` | `PROC_UNINIT`、`-1` | 尚未登记的进程 |
| `pgdir` | `boot_pgdir_pa` | 初始使用内核页表 |
| `list_link`、`hash_link` | 自环 | 尚未挂接进程表和 PID 哈希 |
| `rq`、`run_link` | `NULL`、自环 | 尚未加入运行队列 |
| `time_slice` | `0` | 首次入队时取得完整时间片 |
| `lab6_run_pool` | 父、左、右指针均为空 | 独立的斜堆节点 |
| `lab6_stride`、`lab6_priority` | `0`、`1` | 确定的初始记账值与有效默认优先级 |
| 其他指针、计数和标志 | 零 | 空地址空间、空进程树和空执行现场 |

链表节点需要显式 `list_init()`。全零的 `next` 和 `prev` 无法满足循环双向链表的空节点约定。斜堆节点通过 `skew_heap_init()` 初始化。此时不调用调度器，避免未建好内核栈或地址空间的进程被选中。

### 2.2 创建与首次运行

`proc_init()` 建立进程链表和 PID 哈希，将启动栈包装为 PID 0 的 idle，再通过 `kernel_thread()` 创建 PID 1 的 init。init 创建 PID 2 的用户程序装载线程，并循环等待子进程退出。

`do_fork()` 依次分配 PCB、建立独立内核栈、复制或共享地址空间、复制 trapframe，最后在关中断区间分配 PID、登记哈希和父子关系，再调用 `wakeup_proc()`。失败路径按取得资源的逆序清理。尚未登记的失败进程不消耗 PID，也不进入运行队列。

`copy_thread()` 把 trapframe 放在 `kstack + KSTACKSIZE - sizeof(struct trapframe)`，将子进程 `a0` 置零，设置 `context.ra = forkret`、`context.sp = proc->tf`。内核线程的初始 `sp` 同样指向帧底，后续调用栈向低地址增长，保留帧内容；用户 fork 使用父进程提供的用户栈地址。

Lab6 的 `code/kern/process/entry.S` 直接调用线程函数，初始 `sstatus` 因此设置 `SPP = 1`、`SPIE = 1`、`SIE = 0`。`sret` 恢复到 S 态并从 `SPIE` 开中断。首次运行关系为：

```text
wakeup_proc → RR_enqueue
cpu_idle → schedule → RR_pick_next → RR_dequeue
  → proc_run → switch_to → forkret → forkrets → sret
  → kernel_thread_entry → init_main / user_main
```

`proc_run()` 在关中断区间更新 `current`，以目标页表物理页号构造 Sv39 `satp`，刷新 TLB，再调用 `switch_to()`。旧线程以后恢复时，才继续执行该调用之后的中断恢复语句。

### 2.3 地址空间与 ELF 装载

`copy_mm()` 分三种情况处理：内核线程沿用内核页表；`CLONE_VM` 增加原 mm 的引用计数；普通 fork 新建 mm 和根页表，经 `dup_mmap()` 复制用户映射。复制失败时先释放已建立的映射，再释放根页表和 mm。

`load_icode()` 校验 ELF 标识、RV64、小端、RISC-V 架构、可执行文件类型、程序头范围和入口。每个 `PT_LOAD` 段检查 `filesz <= memsz`、文件范围、用户地址范围和权限，建立 VMA，分配并清零页面后复制文件字节，因此 BSS 与页内余量初始为零。用户栈最低一页保留为未映射保护页。

新映像准备成功后才替换 `current->mm` 和页表，并刷新 TLB 与指令缓存。`do_execve()` 随后释放旧映像并更新进程名。装载失败只回收临时映像，原地址空间保留。`KERNEL_EXECVE2` 继续支持 `make build-<程序名>` 选择测试程序。

### 2.4 等待、退出和回收

`do_wait()` 校验退出码写入范围及页表权限，查找指定子进程或任意僵尸子进程。有子进程尚未退出时，设置 `PROC_SLEEPING` 与 `WT_CHILD` 后调度；被唤醒后重新检查。找到僵尸进程后移除 PID 哈希和父子链，再释放其内核栈和 PCB。

`do_exit()` 先切回内核页表，减少 mm 引用并按需释放用户映像，再记录退出码和僵尸态、唤醒父进程、将子进程交给 init。当前运行进程已经出队，僵尸态也使框架不会再次把它入队。`do_yield()` 只置重调度标志；`do_kill()` 置 `PF_EXITING`，并唤醒可中断等待，由返回用户态的路径执行退出。

init 回收后检查仅剩 idle 和 init、父子链为空、PID 哈希仅有 init、init 地址空间为空且处于出队状态，同时比较堆对象计数并记录物理页数。`matrix` 的 GDB 记录中，PMM 空闲页从 `31564` 变为 `31562`，SLOB 缓存页从 `2` 变为 `4`，两者总和均为 `31566`。缓存扩容占用了两页，进程映射和内核栈已经释放。 [GDB 内存检查](../evidence/B-lab6/gdb-matrix.log)

## 三、RR 的五个接口

实现位于 `code/kern/schedule/default_sched.c`，保留 `//lab6 function2 2412235`，导出名称为 `RR_scheduler` 的 `default_sched_class`。

| 接口 | 状态变化与边界 |
| --- | --- |
| `RR_init()` | `run_list` 自环，`proc_num = 0`，斜堆根为空。传入最大时间片无效时设置为 `MAX_TIME_SLICE`，保留有效配置。 |
| `RR_enqueue()` | 断言 `proc->rq == NULL` 且节点为空，使用 `list_add_before(&rq->run_list, &proc->run_link)` 尾插，更新归属和计数。 |
| `RR_dequeue()` | 断言队列归属正确、节点非空且计数大于零，`list_del_init()` 后清空归属并减计数。 |
| `RR_pick_next()` | 空队列返回 `NULL`；非空时以 `list_next()` 取队首，经 `le2proc()` 取得 PCB。选择不修改链表和计数。 |
| `RR_proc_tick()` | 正时间片减一；归零或已无有效时间片时设置 `need_resched`，保留已有重调度请求。 |

`list_add_before()` 将节点插到表头之前，即循环链表的队尾。`list_del_init()` 在删除后恢复自环，满足再次入队的前置条件。入队和出队、取队首及每拍处理均为 $O(1)$。

入队时，`time_slice <= 0` 或大于队列上限才补足时间片。主动 yield 后若还剩 2 ticks，再次入队仍保留 2 ticks；耗尽到零后再次入队则补为 5 ticks。`proc_tick()` 只请求重新调度，实际切换由框架在适当位置完成。idle 由框架过滤，空队列由框架回退到 idle。

## 四、手册问题分析

### 4.1 完整提示词

完整文本保存在 [B-prompts.md](B-prompts.md)。提示词明确数据结构、节点归属、时间片补足条件和框架调用顺序；验证部分使用真实源码，并将正式目录与临时集成副本的结果分别记录。

### 4.2 Lab5 与 Lab6 同名函数为什么需要调整？

以 `code/kern/schedule/sched.c` 的 `wakeup_proc()` 为例。Lab5 将目标状态改为 `PROC_RUNNABLE` 并清空等待原因，旧调度器随后扫描 `proc_list` 即可找到它。Lab6 通过当前调度类的 `pick_next()` 选择进程，因此还要把新就绪且非当前运行的进程加入运行队列。

沿用旧版唤醒函数时，进程虽然已标记就绪，队列中却没有其节点，调度器会跳过它。对仍在运行的 `current` 直接入队又会使同一进程同时处于运行和排队状态，因此框架只对 `proc != current` 的目标入队，并对已经就绪的重复唤醒发出提示。

Lab5 没有 Lab6 这套 `struct run_queue`，`proc_list` 保存已登记的进程，包括睡眠和僵尸进程。Lab6 的 `run_list` 组织等待 CPU 的就绪进程，`lab6_run_pool` 为 Stride 斜堆提供入口。进程总表负责生命周期，运行队列负责调度，两者用途分开。

### 4.3 关键链表操作和边界如何处理？

尾插与队首选取形成 FIFO 顺序。框架在当前进程仍可运行时把它重新放入队尾，再选出队首并统一出队，因此两个 CPU 密集型进程可形成 `A,B → B,A → A,B` 的轮转。

空队列返回 `NULL`；有效剩余时间片保留；零、负值和超过上限的值补足；最后一拍将 `1` 减为 `0` 并置位重调度。再次处理零时间片不会继续减为负数。断言在链表修改前检查归属，错误调用不会先破坏队列再报错。主机测试分别检查了重复入队、跨队列出队和重复出队。

### 4.4 评分与 QEMU 中观察到什么？

教师 RR 用例输出 `[Test RR Scheduler] PASS`。11 个用户程序均运行到 init 回收检查，`matrix` 的 21 个子进程交替开始、完成并输出 `matrix pass.`；`spin` 和 `waitkill` 验证忙循环可被时钟抢占、kill 可终止进程并唤醒等待者。`testbss` 先验证数组清零与读写，再故意越界触发用户存储缺页异常，最终由 init 回收。

GDB 在 PID 3 的最后一个 tick 记录：

```text
[tick before] pid=3 slice=1 need=0 queue=3
[tick after] pid=3 slice=0 need=1
[enqueue before] slice=0 queue=3
[enqueue after] slice=5 queue=4 owner=1
[pick] pid=4 queue=4
[dequeue] pid=4 queue=3 owner_null=1
[switch] from=3 to=4 next_slice=5
```

记录表明：时钟只先置重调度请求；框架将原进程重新入队并补足时间片；`pick_next()` 选中 PID 4 时计数仍为 4；出队后计数降为 3，随后 `proc_run()` 切换到 PID 4。 [完整 GDB 日志](../evidence/B-lab6/gdb-priority.log)

本轮原始评分输出为：

```text
lab6 injection complete
priority:                gmake build-priority failed
make: *** [Makefile:272: grade] Error 1
```

重新显示构建诊断后，链接器报 `undefined reference to stride_sched_class`。当前 `code/kern/schedule/default_sched_stride.c` 仍保留 C 的占位，完整评分需要两个调度类同时存在。教师 RR 用例在独立集成副本运行，完整评分日志单独保存。 [评分输出](../evidence/B-lab6/official-grade.log) · [链接诊断](../evidence/B-lab6/official-grade-build.log)

### 4.5 RR 的优缺点与时间片大小

RR 的规则简单，队列操作为常数时间；在可运行进程数有限、时钟持续触发的条件下，每个排队进程都能获得运行机会，适合分时交互场景。它采用相同时间片，不能直接反映任务紧急程度，也不根据 CPU burst 长度优化周转时间。

当前时钟每约 10 ms 到来一次，最大时间片为 5 ticks，即约 50 ms。忽略切换开销且有 $N$ 个始终就绪的进程时，等待下一轮的时间约为 $(N-1)q$。减小 $q$ 可改善响应，但会增加切换次数、TLB 刷新和缓存失效；增大 $q$ 可以减少切换开销，却会延长等待，足够大时趋近 FCFS。

有效剩余时间片保留，使主动 yield 只改变执行顺序，不会凭空获得一个新的完整时间片。进程阻塞后重新被唤醒，也沿用同一补足规则。

### 4.6 支持优先级和多核时如何修改提示词？

优先级 RR 需要先定义优先级的含义。采用多级队列时，可将提示词扩展为：

```text
实现单核多级优先级 RR。明确合法优先级范围和零值处理，为每个优先级维护独立 FIFO 队列，
同级按相同时间片轮转，跨级优先选择有效优先级较高的非空队列。
等待达到指定阈值时按老化规则提升有效优先级，运行后恢复基础优先级，限制长期饥饿。
修改优先级时，在同一关中断区间移出旧队列并加入目标队列，保持唯一归属和总计数。
保留 sched_class 的五个接口；补充同级公平、跨级顺序、动态调整和老化边界测试。
```

当前 `lab6_priority` 供 Stride 使用，RR 不读取该字段。若希望 CPU 份额按权重分配，还需要在提示词中另行规定加权轮转和时间片记账规则。

多核版本需要增加每核运行队列与 `current`、自旋锁及中断状态保护。跨核迁移按固定 CPU 编号顺序锁住两队列，保持一个进程最多被一个 CPU 运行或被一个队列持有；唤醒其他 CPU 上的任务时发送重调度 IPI。还应规定负载均衡、CPU 亲和性、共享字段的内存可见性和页表相关的 TLB 同步，并测试同时唤醒、选择、退出与迁移的交错执行。单纯关闭本地中断只能阻止本核中断，无法阻止其他 CPU 修改共享队列。

## 五、验证命令与数据

在 WSL Ubuntu 中执行：

```bash
cd /mnt/e/NKUOS
python3 report/资料/B-tests/run.py
python3 report/资料/B-tests/trace.py
```

`run.py` 将当前分支源码导出到 `~/.cache/nkuos-lab6-b/run-*`，复制当前两个 B 源文件。临时集成所需的内存前序代码和启动入口取自 `c78dbb8`，对应补丁保存在日志目录。原始评分保持原测试流程；单独运行教师 RR 用例时，仅在临时副本移除 Stride 测试调用。PCB 测试也只在副本中插入故障注入接口。

| 检查 | 实际结果 |
| --- | --- |
| 两个源文件 `-Wall -Werror` 编译 | 通过 |
| RR 真实源码，ASan + UBSan | 初始化、FIFO、计数与时间片边界通过 |
| 三项错误队列调用 | 均触发预期断言 |
| PCB 初始化与分配失败 | 全字段和失败返回通过 |
| fork 五条失败路径 | PCB、内核栈、mm、根页表、部分复制均清理成功 |
| 首次线程现场 | 内核帧保留、用户栈继承与子进程返回值通过 |
| 教师 RR 用例 | `[Test RR Scheduler] PASS` |
| 11 个用户程序 | 均通过预期行为与回收检查 |
| GDB 时间片与队列顺序 | `1 → 0`、请求调度、补为 5、选择、出队、切换均吻合 |
| priority / matrix 的 PMM 与 SLOB 总页数 | 前后均为 `31566` |
| 完整原始评分 | 链接缺少 C 的 `stride_sched_class` |

RR 的原始定量数据如下。`time` 是程序读取的全局毫秒计数，`acc` 是在该段时间内完成的计数循环，不能直接换算为精确的 CPU 毫秒数。

| PID | 优先级 | acc | time（ms） | acc / acc[0] |
| --- | --- | --- | --- | --- |
| 3 | 1 | 1040000 | 2040 | 1.000 |
| 4 | 2 | 1084000 | 2050 | 1.042 |
| 5 | 3 | 1076000 | 2070 | 1.035 |
| 6 | 4 | 1056000 | 2080 | 1.015 |
| 7 | 5 | 932000 | 2010 | 0.896 |

原程序输出 `sched result: 1 1 1 1 1`。有限测试中，各进程启动、退出与计数检查时刻不同，QEMU 也受宿主调度影响，因此计数有波动；数据没有随优先级递增，符合 RR 等时间片轮转的规则。 [原始日志](../evidence/B-lab6/rr-priority.log)

## 六、问题与接口适配

| 项目 | 原因与处理 | 验证 |
| --- | --- | --- |
| ELF 常量 | Lab6 的 `elf.h` 未包含 Lab5 新增的类别、端序和架构常量，在 `proc.c` 局部定义并沿用原校验规则。 | 两个目标文件编译通过，ELF 用户程序实际启动。 |
| 初始线程栈 | 当前入口没有移动栈或显式开中断，初始 `sp` 设到帧底，`SPIE` 置位。 | `copy_thread` 检查、hello 首次进入用户态和时钟驱动抢占通过。 |
| 最大时间片 | 教师测试先清零局部队列再调用 `init()`，需要在未配置时设置默认上限。 | 默认 5 ticks 和显式配置 7 ticks 均通过主机检查。 |
| SLOB 缓存 | 小对象页释放后仍由分配器保留，不能仅凭 PMM 页数减少判定进程泄漏。生产代码使用现有计数接口，GDB 将缓存页计入总量。 | matrix 中 `31564 + 2 = 31562 + 4 = 31566`，堆对象计数恢复为 `704`。 |
| QEMU 8.2 启动 | 原始启动页表只有高地址映射，写入 `satp` 后的低地址取指缺少恒等映射。临时副本接入 Lab5 的过渡映射，并在跳到高地址后移除。 | 原启动停在固件之后；接入过渡映射后全部用户程序启动。补丁见 [boot-prerequisite.patch](../evidence/B-lab6/boot-prerequisite.patch)。 |
| 完整评分链接 | 注入同时测试 RR 与 Stride，C 的导出对象尚未定义。 | 保留原评分失败日志，教师 RR 独立用例通过。 |

正式目录的 C 内存实现与 Stride 占位、A 的源码和启动入口保持原样。测试依赖的补丁与实际源码哈希见 [验证目录](../evidence/B-lab6/)。Lab6 原始 `kallocated()` 返回零；本轮临时内存依赖采用 Lab5 的实际对象计数，因此可以同时核对对象数与缓存页总量。

## 七、与 OS 原理的联系

RR 队列对应就绪队列，`time_slice` 对应时间配额，`need_resched` 将中断中的计时与安全位置的上下文切换衔接起来。`sched_class` 的函数指针将选择规则和通用调度流程分开；切换算法时，创建、退出和陷入路径继续调用同一接口。

实验使用单 hart、固定时间片和一个全局运行队列。用户态可由时钟触发抢占，内核态在指定位置主动调度。实际多核系统还需要队列锁、CPU 亲和性、迁移和负载均衡；实时任务还涉及截止期、准入控制和优先级反转处理。本模块没有实现这些机制。
