# Lab 6 提示词与执行记录

每人只列一份最终提示词。`[PROMPT]` 保留任务原文，`[RELY]` 列出依据，`[SPEC]` 说明实现要求，`[CHECK]` 给出验收条件。A、B 按组员留存的提示词重新分段，A 的依赖清单按原文整理。C 的 [PROMPT] 保留两次任务指令原文，后三段按分工和手册整理。

## A · 调度框架与时钟中断（柯云超，2413575）

**最终提示词**

```text
[PROMPT]
你正在参与 NKU OS Lab 6（RISC-V64 uCore 进程调度）的团队开发，负责分工 A（调度框架和时钟），
学号 2413575。你仅可修改以下 5 个独立维护的文件（路径相对 code/）：
  1. kern/schedule/sched.c
  2. kern/process/switch.S
  3. kern/trap/trap.c
  4. kern/trap/trapentry.S
  5. kern/syscall/syscall.c
不得修改 B（proc.c、default_sched.c）与 C（kern/mm/*.c、default_sched_stride.c）的文件。

[RELY]
以 lab6 分支的 b7cc94d 为基线。对照 proc.h、sched.h、trap.h、libs/riscv.h 和 tools/inject.py，
沿用现有 PCB、trapframe、调度类和系统调用表的接口。

[SPEC]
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

**AI 回复摘要**

时钟中断只续订、计数并转发节拍。调度类决定何时请求调度，框架负责入队、选取、出队和切换。对照本版 riscv.h 修正了三个访存异常宏，避开评分模式下会提前停机的 print_ticks 调用。

**实际执行结果**

[5 个文件严格编译通过](evidence/A-lab6/compile-a-5files.log)，[6 组模拟调度测试通过](evidence/A-lab6/mock-sched-callbacks.log)。在临时副本中，[GDB](evidence/A-lab6/round1-rr-gdb-clock-to-switch.log) 观察到 PID 3 的时间片归零后切到 PID 4。两轮联调完成，Stride 副本[评分 60/60](evidence/A-lab6/round2-make-grade.log)。

## B · PCB 初始化与 RR（匡航逸，2412235）

**最终提示词**

```text
[PROMPT]
完成 RISC-V64 uCore Lab6 的分工 B，姓名匡航逸，学号 2412235。
仅修改 code/kern/process/proc.c 与 code/kern/schedule/default_sched.c。
保留其他成员的实现和分工，保留 lab6 注释，将 B 的 YOUR CODE 替换为 2412235。

[RELY]
先读取 Lab6 练习、RR 章节、proc.h、sched.h、entry.S、trapentry.S、sched.c 和教师测试。
进程管理参考本组 Lab5 提交 c78dbb8，按当前接口逐项迁移，不携带 COW 扩展。

[SPEC]
1. alloc_proc 保留所有原 PCB 字段初始化。新增 rq=NULL、自环 run_link、time_slice=0，
   使用 skew_heap_init 清空斜堆节点，lab6_stride=0、lab6_priority=1，不提前入队。
2. 补齐 idle/init、内核线程、首次 trapframe、proc_run、fork、地址空间复制、ELF 装载、
   exec、wait、exit、yield、kill 与 cpu_idle。保留 KERNEL_EXECVE2 和 lab6_set_priority。
3. 当前 entry.S 直接调用线程函数。为内核线程设置位于初始 trapframe 下方的活动栈，
   通过 SPIE 恢复中断，避免 C 调用和定时中断覆盖初始帧。用户 fork 保留用户栈并返回 0。
4. proc_run 关中断更新 current、Sv39 satp 和上下文；刷新 TLB。
   创建成功后由 wakeup_proc 入队；创建失败清理全部已取得资源，保持 PID/父子链不变。
5. 校验 ELF 与用户缓冲区，按权限映射段、清零 BSS，栈底保留保护页。
   新地址空间准备成功再提交，装载失败保留旧地址空间。
6. wait 支持任意/指定子进程、退出码校验、睡眠和重查。exit 释放用户映像、置僵尸态、
   唤醒父进程、将孤儿交给 init；wait 再释放内核栈和 PCB。kill 采用延迟退出。
   回收检查只使用当前头文件提供的接口，不引用 kmalloc_arena_pages。
7. RR_init 初始化链表、计数和斜堆根，未设置有效最大时间片时使用 MAX_TIME_SLICE。
   RR_enqueue 尾插，断言节点未入队和 rq 为空；无效时间片补足，有效剩余值保留。
   RR_dequeue 校验归属，list_del_init，清空 rq，维护 proc_num。
   RR_pick_next 只选择队首，空队列返回 NULL，由框架负责随后出队。
   RR_proc_tick 只减少正时间片，耗尽置 need_resched，保留已有请求。
   导出名称为 RR_scheduler 的 default_sched_class。

[CHECK]
1. 用真实源码验证字段初始化、分配失败、双进程轮转、时间片边界和错误队列操作。
   B 的两个源文件以 -Wall -Werror 编译。在临时副本补入测试依赖，运行用户程序和教师评分。
   保存环境、实际命令、依赖补丁、日志和原始 RR 数据；区分正式目录与临时副本结果。
2. 文档参照 Lab2 的接口与机制说明方式，使用客观理工科表述，避免第一人称和人物叙述。
   补齐 B 的 spec、实现分析、完整提示词、实际问题与修复、验证和手册六问。
   不修改答辩准备材料，不增加工具或模型元数据。
```

**AI 回复摘要**

为新进程初始化两种队列节点，按当前入口汇编调整首次内核栈和中断状态。RR 使用尾插、队首选取和独立出队。清零的测试队列缺少最大时间片，初始化时回退到 MAX_TIME_SLICE。

**实际执行结果**

[严格编译、主机测试、11 个用户程序和 GDB 跟踪通过](evidence/B-lab6/summary.json)。用户程序在补入内存和启动依赖的临时副本中运行。此阶段[完整评分链接失败](evidence/B-lab6/official-grade-build.log)，当时尚未定义 stride_sched_class。最终合并结果见 C。

## C · 内存管理、Stride 与 Challenge 1（刘华彬，2411238）

**最终提示词**

```text
[PROMPT]
我负责C部分，我的队友已经把相关的部分都写好。请你拉取最新的代码简单测试一下，然后并完成我对应的C部分。确保实现没有问题

阅读/home/liu/projects/nku-os/\_book/lab6/lab6_2_1_exercises.html 。完成challenge1，进行测试，然后更新实验报告与对应的提示词。部分缺失内容也一并完成

[RELY]
以 labs 的 lab6 分支为工作目录，先同步队友提交并测试基线。
按 Lab6 练习和 ABC 分工完成 C。参考本组 c78dbb8 的普通页复制代码，
核对 proc.h、sched.h、sched.c、libs/skew_heap.h、tools/test_lab6.c 和 user/priority.c。
扩展练习沿用现有 sched_class 和 run_queue 接口，对照 Lab5 的调度框架并核查报告缺项。

[SPEC]
1. 补齐物理页管理、页表映射与撤销、print_pgdir、copy_range、dup_mmap。
   修复 kva2page 参数类型，统计 SLOB 实际占用，支持进程退出后的内存检查。
2. 在 default_sched_stride.c 保留 lab6 function3 标记，填写学号 2411238。
   导出 stride_sched_class，名称为 stride_scheduler，实现比较器和五个调度回调。
3. 使用斜堆，入队和出队同步更新堆根、rq 和 proc_num。保留有效剩余时间片。
   选取累计值最小的进程，按优先级反比增加步长，随后由 schedule 统一出队。
   空堆返回 NULL。处理零权重、步长取整为零和 32 位回绕。时间片耗尽置 need_resched。
4. 先验证 RR，再在 sched_init 切换到 Stride。保留原有用户测试、评分断言和分值。
5. Challenge 1 新增 FIFO、SJF、SRTF、HRRN 和非抢占式静态优先级调度。
   允许创建子进程时提交预计服务时间和权重，保留普通 fork。相同排序条件按就绪顺序处理。
   通过构建参数切换七种策略，默认使用 Stride。
6. 在报告中比较 Lab5 和 Lab6 的三个框架函数，逐项核对 Stride 规格与实现，
   使用 PASS_MAX 证明累计值差的上界，并说明适用条件。

[CHECK]
1. 编译并启动内核，检查物理页、页表和虚拟内存自检，运行 make grade 并保存实际输出。
2. 单独验证空堆、单节点、多进程出入队、时间片边界、极端权重和跨回绕的选择顺序。
3. 同机运行 RR 与 Stride 的 priority 和 matrix。记录五个子进程的 acc、time 和归一化比例。
   对比短时观测和长期分配，解释取整、初始权重和时间片粒度的影响，说明比例成立的条件。
4. 用相同的三组到达时刻、服务时间和权重调用真实调度回调。记录运行顺序、等待时间、
   周转时间、首次响应时间和切换次数。检查同值顺序、空队列和短任务抢占，分析适用场景。
5. 在 QEMU 下分别启动七种策略，检查策略名、四个子进程的执行与回收。
   区分主机模拟节拍与 QEMU 输出，提供复现命令，再运行默认 make grade。
```

**AI 回复摘要**

从队友提交 14d8865 开始，补齐内存管理，修复 GCC 15 的指针类型错误和 OpenSBI 启动问题。斜堆按累计值排序，使用无符号模差比较，按权重更新步长。用固定权重测试核对长期比例，并保留原版短测结果。

扩展部分复用链表入队和出队，按不同规则选取下一进程。使用 fork_job 在首次入队前传入作业估计值，避免子进程开始运行后才设置参数。主机测试控制到达时刻，QEMU 测试实际切换和进程回收。

**实际执行结果**

[正式目录评分 60/60](evidence/C-lab6/grade.log)。[主机测试](evidence/C-lab6/host.log) 经 15 万轮选择得到 10000、20000、30000、40000、50000 次。原版两秒的 RR 与 Stride 分别输出 `1 1 1 1 1` 和 `1 2 2 3 3`，临时副本延长至 20 秒后 Stride 输出 `1 2 3 4 5`。两种策略都完成了 21 个矩阵子任务。详见[实验报告](report.md)。

Challenge 1 的[七种策略和三组负载](evidence/challenge1/results.csv)共 21 组。短任务后到时，SRTF 的平均首次响应为 0.25 拍，SJF 为 9.75 拍。七次 [QEMU 测试](evidence/challenge1/)均通过，加入扩展后[重新评分 60/60](evidence/challenge1/grade.log)。复现命令为 `bash report/资料/challenge1/run.sh`，在 `labs/` 执行。
