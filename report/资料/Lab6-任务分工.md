# Lab6 进程调度 · ABC 任务分工

**A 负责调度框架和时钟，B 负责进程创建和时间片轮转（RR），C 负责内存和 Stride。** 三人各自完成实现、测试和对应报告，字母供组内认领。按前序代码适配、新算法难度、调试和报告合计，每人目标约占三分之一。

指定的 [Lab4 手册](../../../_book/lab4/lab4_2_1_exercises.html) 与 `lab6.zip` 属于不同章节。本表按压缩包对应的 [Lab6 练习](../../../_book/lab6/lab6_2_1_exercises.html) 安排本次新增任务，同时将 Lab4 三个模块作为前置任务分配。下文的源码路径均相对 `labs/code/`。

| 分工 | 独立维护的文件 | 主要验收 | 工作量安排 |
| --- | --- | --- | --- |
| A | `kern/schedule/sched.c`、`kern/process/switch.S`、`kern/trap/trap.c`、`kern/trap/trapentry.S`、`kern/syscall/syscall.c` | 从时钟中断跟到进程切换，完成两轮联调 | 负责跨模块调试、框架流程图和最终汇总 |
| B | `kern/process/proc.c`、`kern/schedule/default_sched.c` | 首次启动、父子等待回收、RR 轮转 | 进程相关的前序代码最多，配套实现较简单的链表调度 |
| C | `kern/mm/{default_pmm,pmm,vmm,kmalloc}.c`、`kern/schedule/default_sched_stride.c` | 内存自检、斜堆顺序、按优先级分配 CPU | 负责回绕边界、比例推导和定量对照 |

### Lab4 手册中的三项任务如何验收

| 手册模块 | 主责 | 在本次框架中的检查点 |
| --- | --- | --- |
| 一 · [页映射](../../../_book/lab4/lab4_3_3_multilevel_page_tables.html) | C | 用 `check_pgdir`、`check_boot_pgdir` 核对映射与权限。另测分配失败返回 `-E_NO_MEM`、同页改权限不多计引用、重复撤销无副作用。 |
| 二 · [内核线程创建](../../../_book/lab4/lab4_4_2_2_create_kthread_initproc.html) | B | 确认 `idleproc` 复用启动栈，`initproc` 有独立内核栈和正确的父进程。检查 `context.ra/sp`、中断帧和线程参数，以及创建失败后的资源回收。 |
| 三 · [调度与切换](../../../_book/lab4/lab4_4_2_3_sched_run_kthread.html) | A | 跟踪 `cpu_idle → schedule → proc_run → switch_to`。B 在 `proc.c` 内实现首尾交接所需的 `cpu_idle` 和 `proc_run`。A 检查空闲回退、关中断保护及切换前后的 `current`、Sv39 `satp`、栈和寄存器。 |

## 起点与协作约定

- `lab6` 分支的 `9941e11` 是原始导入。压缩包 `materials/upstream/2026-11-18/lab6.zip` 中的 `lab6_new/` 对应 `code/`，共 113 个文件。当前保留全部教学占位，以下均为后续任务。可用 `git diff 9941e11 -- code/` 查看后续改动。
- 三人从同一基线并行开始。各自沿用本组 Lab2–5 的 spec 和提示词，按当前接口补齐前置实现。可用 `git show c78dbb8:code/kern/process/proc.c` 等命令对照本组 Lab5 加入写时复制扩展前的版本。按函数核对差异，保留 Lab6 新字段、系统调用、宏和评分工具。
- **只有 B 写 `proc.c`，只有 A 写 `sched.c`。** A 和 B 以 `wakeup_proc`、`schedule`、`proc_run` 和 `struct context` 交接，B 和 C 以 `copy_mm → dup_mmap → copy_range` 交接。A 的 `sys_pgdir` 需要 C 补齐 `pmm.h` 已声明的 `print_pgdir`。
- 两种策略共用 [sched.h](../../code/kern/schedule/sched.h) 的五个接口。策略的 `pick_next` 只选中进程并按需记账，框架随后调用一次 `dequeue`。空队列返回 `NULL`，由框架选择 `idleproc`。

## A · 调度框架、时钟中断和切换

1. **恢复陷入和切换路径。** 补齐 Lab3/5 的 `__alltraps`、`RESTORE_ALL`、`exception_handler` 和系统调用处理函数及 `syscall` 分发，保留 `sys_gettime`、`sys_lab6_set_priority` 两项。补齐 Lab4 的 `switch_to`，按 `context` 布局保存恢复 `ra`、`sp`、`s0–s11`。与 B 检查首次切换能否从 `forkret` 到达线程入口。
2. **完成模块一的 `function1-2` 和通用调度。** 在 `IRQ_S_TIMER` 中安排下一次时钟事件、累加 `ticks`，在 `current` 有效时调用 `sched_class_proc_tick(current)`。保留其他中断分支和 `trap` 返回用户态前的调度检查。检查旧版 `print_ticks` 在 `DEBUG_GRADE` 下是否会提前终止 `priority`。
3. **补上 `schedule()`。** 包内 [sched.c](../../code/kern/schedule/sched.c) 末尾只有 Lab4 占位。临界区内清除重调度请求，让仍可运行的非空闲进程重新入队，选出并移除下一进程，处理空队列、累计 `runs`，必要时调用 `proc_run`，恢复原中断状态。保留现有 `wakeup_proc` 的入队逻辑，避免二次入队。Lab4 扫描 `proc_list` 的做法会绕过两种新策略。
4. **独立验证与报告。** 用模拟调度类记录回调顺序，覆盖空队列、当前进程再次当选、阻塞和唤醒。联调时记录一次时间片耗尽前后的 PID、`need_resched` 和 `runs`。主笔模块一理解题中的函数指针、框架三函数变化、启动绑定和调度流程图。图中标明时钟、`proc_tick`、返回用户态时的判断、入队、选择、出队和切换。整合 B 的运行队列比较和 C 的算法切换说明，共覆盖六问。

## B · 进程创建、PCB 初始化和 RR

1. **恢复进程路径。** [proc.c](../../code/kern/process/proc.c) 只保留了一个 Lab6 待填标记，仍需按头文件和调用关系补齐下列函数。
   - 创建与切换包括 `proc_init`、`kernel_thread`、`do_fork`、`copy_thread`、`copy_mm`、`cpu_idle`、`proc_run`。检查 PID、内核栈、失败回滚、首次运行现场和 Sv39 页表切换。内核线程可以共享内核映射，用户进程还需要 Lab5 的地址空间复制。
   - 装载与回收包括 `init_main`、`user_main`、`kernel_execve`、`do_execve`、`load_icode`、`do_wait`、`do_exit`、`do_yield`、`do_kill`。保留 `KERNEL_EXECVE2` 的测试程序选择路径以及 `lab6_set_priority`。和 C 核对回收检查所用接口，当前包没有本组在 Lab5 添加的 `kmalloc_arena_pages()`。
2. **完成模块一的 `function1-1`。** 在 `alloc_proc` 中保留原 PCB 字段初始化，补全 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority`。初始化链表和斜堆节点，约定默认有效优先级为 1，新 PCB 暂不入队。
3. **完成模块二的 `function2`。** 在 [default_sched.c](../../code/kern/schedule/default_sched.c) 实现 `RR_init`、`RR_enqueue`、`RR_dequeue`、`RR_pick_next`、`RR_proc_tick`，注册 `default_sched_class`，名称为 `RR_scheduler`。尾插、取队首，保持 `run_link`、`rq`、`proc_num` 一致。保留有效剩余时间片，失效时补足，耗尽时置 `need_resched`。
4. **独立验证与报告。** 用清零的队列和两个模拟 PCB 验证初始化后 `max_time_slice == MAX_TIME_SLICE`、空队列、重复入队防护、轮转及最后一拍。联调跑 `yield`、`matrix`、`priority`，保存 RR 对照数据和评分输出。说明 Lab5 直接扫描进程链表与 Lab6 专用运行队列的差异，选 `wakeup_proc` 等同名函数解释沿用旧版的后果。分析链表操作、RR 优缺点、时间片大小，以及支持优先级和多核时如何改写提示词。

## C · 内存依赖和 Stride

1. **恢复内存依赖。** 补齐 Lab2 分配器和 `page_init`、Lab4 的 `page_insert` 与 `page_remove`、Lab5 的 `copy_range` 与 `dup_mmap`。检查同页改权限、换页、重复删除、引用计数、TLB 失效和分配失败。原包在本机 GCC 15.1 下还会报告 `kmalloc.c:92` 的 `kva2page` 参数类型错误，由 C 在实现阶段处理并验证。
2. **完成模块三的 `function3`。** 在 [default_sched_stride.c](../../code/kern/schedule/default_sched_stride.c) 实现 `proc_stride_comp_f`、`stride_init`、`stride_enqueue`、`stride_dequeue`、`stride_pick_next`、`stride_proc_tick`，注册 `stride_sched_class`，名称为 `stride_scheduler`。维护斜堆根、节点、`rq`、`proc_num` 和时间片。选中最小 stride 后按优先级累加步长，处理零优先级和 32 位回绕。注意 [skew_heap.h](../../code/libs/skew_heap.h) 用 `comp(a, b) == -1` 判断先后。
3. **独立验证与报告。** 构造空堆、单节点、不同优先级、接近回绕的两个进程和多轮出入队。验证最小值选取、步长、耗尽置位和最终空堆。说明更换调度类的入口、提示词对数据结构与溢出的约束、生成结果是否符合预期，并解释最大步长与比较范围、长期调度次数和优先级的关系。
4. **量化对照。** 用同一环境的两次 [priority.c](../../code/user/priority.c) 输出，按五个子进程的优先级 1–5 列出 `acc`、`time` 和 `acc[i] / acc[0]`。RR 下各进程应大致均分，Stride 下观察比例是否接近 1∶2∶3∶4∶5。说明计时和取整误差，保留原始数据。评分脚本没有直接判定比例。

## 联调与交付

1. **先并行自测。** 在 `code/` 下，A、B、C 可分别运行 `make obj/kern/schedule/sched.o`、`make obj/kern/schedule/default_sched.o`、`make obj/kern/schedule/default_sched_stride.o`，先检查各自模块能否编译，再用上述模拟用例验证行为。各自把前序补齐和新增功能分开提交。三人合并后，由 A 检查启动、内存自检、idle → init → 用户程序、等待及回收。
2. **先 RR 后 Stride。** 在 `code/` 中执行 `make`，再用 `make build-priority` 和 `make qemu`。B 保留默认 RR 的输出，A 在 `sched_init()` 中将 `&default_sched_class` 切到 `&stride_sched_class`，重新构建并由 C 采集同一用例。两轮均记录实际的 `sched class`。其他程序用 `make build-yield`、`make build-matrix` 后分别运行 `make qemu`。
3. **评分。** A 在两种调度类均已实现后串行执行 `make grade`，保存完整结果。根目录 [tools/inject.py](../../code/tools/inject.py) 在临时副本的 `sched_init` 末尾同时注入 [两类测试](../../code/tools/test_lab6.c)。按 [tools/grade.sh](../../code/tools/grade.sh) 核对两项 PASS、`priority`、启动自检和内存回收。评分共用 `/tmp/lab6_grade`，以 `code/tools/` 为准，包内另有 `kern/process/tools/`。
4. **报告。** 每人交付本模块的 spec、实际完整提示词、AI 工具和模型、关键函数说明、问题及修复、验证命令和真实输出、与 OS 原理的联系和差异、未覆盖知识点。材料分别用 A/B/C 前缀放在 `report/资料/`，A 按 [报告要求](../../../_book/lab6/lab6_5_labs_requirement.html) 和 [课程模板](../../../materials/实验报告模板.md) 汇入 `report/report.md`。实现提交时保留 `lab6` 注释，将所负责的 `YOUR CODE` 换为实际学号。

**扩展练习单列。** Lab6 Challenge 1 如开展，A 定义统一负载和等待、响应、周转时间指标，B 实现 FIFO，C 实现 SJF，三人比较适用场景。Challenge 2 的 CFS 为兴趣题，手册注明不计分。复习 Lab4 扩展时，A 解释 `local_intr_save/restore`，C 结合 Sv32/Sv39/Sv48 分析 `get_pte` 的重复遍历以及查找与分配能否拆分。
