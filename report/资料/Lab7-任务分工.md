# Lab7 同步互斥 · ABC 任务分工

A 负责条件变量，B 负责管程版哲学家就餐及进程接入，C 负责同步基础设施理解题、内存依赖与整体验收。沿用 Lab6 的 A/B/C 分工方式。以下源码路径相对 `code/`。

依据 [练习与 Challenge](../../../_book/lab7/lab7_2_1_exercises.html)、[信号量](../../../_book/lab7/lab7_4_semaphore.html)、[管程](../../../_book/lab7/lab7_5_monitor.html) 和 [实验报告要求](../../../_book/lab7/lab7_6_lab_requirement.html)。起点是 `materials/upstream/2026-11-18/lab7.zip` 的 `lab7_new/`，共 112 个文件。

| 人员 | 负责的练习 | 维护范围 | 交付 |
| --- | --- | --- | --- |
| A | 模块一、陷入和时钟调度 | `kern/sync/monitor.c`、`kern/trap/{trap.c,trapentry.S}`、`kern/syscall/syscall.c`、`kern/process/switch.S`、`kern/schedule/sched.c` | 条件变量及前序适配提交、交接时序和测试记录 |
| B | 模块二、进程和调度策略 | `kern/sync/check_sync.c`、`kern/process/proc.c`、`kern/schedule/default_sched*.c` | 哲学家和进程适配提交、状态转换说明和并发测试记录 |
| C | 模块三、内存和验收 | `kern/mm/{default_pmm,pmm,vmm,kmalloc}.c`，阅读 `kern/sync/{sem,wait}.c` | 内存适配提交、理解题五问、整体验收记录和最终报告汇总 |

## A · 条件变量与调度链

1. 实现 `cond_wait(condvar_t *cv)` 和 `cond_signal(condvar_t *cv)`。确定管程执行权在等待者、发信者与新进入者之间的交接规则。用现有的 `cv->sem`、`cv->count`、`owner->mutex`、`owner->next`、`owner->next_count`，明确无等待者、单次唤醒和发信者恢复条件。和 B 对齐管程入口、出口及优先恢复等待交接者的约定。
2. 按 Lab3–6 已验收实现和提示词恢复 `__alltraps`、`RESTORE_ALL`、`interrupt_handler`、`exception_handler`、系统调用分发、`switch_to` 和 `schedule`。结合本包 `run_timer_list` 核对下一次时钟事件、`ticks`、睡眠定时器和调度 tick 之间的关系，保证 `do_sleep` 能按时唤醒且每个 tick 只记账一次。与 B 核对 `wakeup_proc` 入队、阻塞后切换和 `proc_run` 接口。
3. 用注入评分和独立跟踪检查无等待者时计数及信号量不变、有多个等待者时单次通知只交接一人、等待者先运行、发信者随后恢复、退出后计数归零。报告画出一次 wait/signal 交接时序，记录对应 spec、实际完整提示词和测试输出。

## B · 哲学家与进程路径

1. 实现 `phi_test_condvar(i32_t i)`、`phi_take_forks_condvar(i32_t i)`、`phi_put_forks_condvar(i32_t i)`。用 `state_condvar[]`、`mtp->cv[]` 管理五个哲学家的状态与等待。检查首尾邻居、共享状态的保护、HUNGRY 阻塞和释放后对两个邻居的检查。保留框架的信号量版和已有线程创建、回收逻辑。
2. 补回 `alloc_proc`、`proc_run`、`copy_mm`、`copy_thread`、`do_fork`、`do_wait`、`do_exit`、`proc_init`、`cpu_idle` 等所需进程流程。对照本包 `proc.h` 和 Lab7 的睡眠接口接入 `do_sleep`、定时器和 `check_sync`，检查测试在可调度的内核线程上下文运行。恢复 Lab6 默认 RR 及已有 Stride 接口，先用本包默认 RR 联调。
3. 验证左右邻居分别阻塞、释放后恢复、首尾相邻互斥、五线程多轮全部完成和子线程可回收。以信号量版输出为对照，报告解释 THINKING、HUNGRY、EATING 的转换、管程如何保证互斥，以及观察范围内的推进性。交付代码、测试日志和模块二报告材料。

## C · 基础设施理解题、内存适配与验收

1. 回答模块三五问，沿 `sem_init`、`try_down`、`down/__down`、`wait_current_set`、`schedule`、`up/__up`、`wakeup_wait` 和 `wakeup_proc` 追踪阻塞到重新上 CPU。结合实际头文件解释 `wait_queue_init`、`wakeup_first` 和唤醒标志，说明信号量计数、等待队列与就绪队列各自的职责。本题只阅读 `sem.c` 和 `wait.c`。
2. 核对并按需恢复 Lab2–5 的分配器、页表映射和用户地址空间复制，包括 `default_init_memmap`、`default_alloc_pages`、`default_free_pages`、`page_init`、`get_pte`、`page_insert`、`page_remove`、`copy_range`、`dup_mmap`。验证分配器及页表/VMA 自检，与 B 对齐 `copy_mm → dup_mmap → copy_range` 及回收约定。
3. 保存启动、同步测试、进程回收及评分原始日志，按 [课程模板](../../../materials/实验报告模板.md) 汇总报告，串起时钟与调度、信号量与等待队列、条件变量、哲学家应用这条主线。

## 联调与验收

- 从各自分支的原始导入开始。对照已提交的 Lab6 实现及前序 spec/prompt，逐函数补齐 Lab2–6，保留 Lab7 已有的定时器和同步接口。前序适配与本实验新增功能分开提交。
- A/B 先确定条件变量交接协议，B/C 先确定页表复制和失败回滚契约。基础启动通过后，先验证信号量版及睡眠唤醒，再合入条件变量和管程版。各文件由表中负责人合入。
- 在 `code/` 运行 `make`、`make qemu` 和 `make grade`。核对五个哲学家在两版测试中均能完成，评分包含 `Condition Variable: PASS` 与 `Philosopher Monitor: PASS`，各 50 分。官方注入由 `tools/inject.py` 和 `tools/test_lab7.c` 提供，同一实验的评分串行运行。
- 每人保留对应 spec、实际完整 prompt、AI 工具和模型、生成问题及修复、核心函数说明、带命令的真实输出，以及实验知识与 OS 原理的关系、差异和未覆盖知识点。后续按 A/B/C 前缀整理到 `report/资料/`，C 汇入 `report/report.md`。实现提交保留 `lab7` 注释，将对应 `YOUR CODE` 换成实现者学号，代码和报告一起推送验收。

## Challenge

必做验收通过后再开展。B 主责 Challenge 1，设计死锁条件和临界区重入探测，在独立扩展提交中定义采集范围和诊断入口。A 配合确定同步钩子，C 验证正常、死锁条件和重入三类场景，B 交付检测代码、monitor 诊断输出及报告。A 主责 Challenge 2，设计简化 RCU 的读侧临界区、更新发布和宽限期回收，C 协助检查对象释放，A 交付实现、并发读写及延迟回收用例和设计说明。
