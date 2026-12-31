# Lab9 页面置换与内存映射 · ABC 任务分工

A 负责 Clock 和物理页/交换基础，B 负责 mmap 和文件缺页链路，C 负责 munmap、进程适配和整体验收。以下所有源码路径相对 `code/`。

依据 [练习与 Challenge](../../../_book/lab9/lab9_2_1_exercises.html)、[缺页处理](../../../_book/lab9/lab9_3_2_page_fault_handler.html)、[页面置换](../../../_book/lab9/lab9_3_4_page_swapping_principles.html)、[内存映射](../../../_book/lab9/lab9_4_mmap.html) 和 [实验报告要求](../../../_book/lab9/lab9_5_labs_requirement.html)。起点是 `materials/upstream/2026-11-18/lab9.zip` 的 `lab9_new/`，共 166 个文件。

| 人员 | 负责的练习 | 维护范围 | 交付 |
| --- | --- | --- | --- |
| A | 模块一 Clock | `kern/mm/swap_clock.c`、交换和物理页相关的 `kern/mm/{swap,default_pmm,pmm,kmalloc}.c` | Clock 实现和内存适配、换入换出与第二次机会测试记录 |
| B | 模块二 mmap | `kern/mm/vmm.c` 的 mmap、VMA 和缺页路径并负责合入，`kern/fs/sfs/sfs_inode.c`、`kern/sync/{monitor,check_sync}.c` | mmap 实现及 SFS/同步适配、Best-Fit 与按需加载测试记录 |
| C | 模块三 munmap | `kern/mm/vmm.c` 的 munmap，`kern/process/{proc.c,switch.S}`、`kern/schedule/`、`kern/trap/{trap.c,trapentry.S}`、`kern/syscall/syscall.c` | munmap 补丁和进程适配、释放与回归测试记录、最终报告汇总 |

## A · Clock 页面置换与物理内存

1. 实现 `_clock_init_mm`、`_clock_map_swappable`、`_clock_swap_out_victim`。明确 `mm->sm_priv` 的初始化和清理、`Page.pra_page_link`、`visited` 与扫描指针的语义。覆盖第二次机会、移除后继续扫描、空队列失败、不同 mm 隔离和重复入队。与 B 核对页失效或释放时何时从可换出集合摘除。
2. 按 Lab2–8 已验收的提交恢复所需的物理分配、页表映射和 `copy_range`。保留 Lab9 的 swap entry、`swapfs`、Ramdisk/IDE 和换入换出接口。和 B 对齐 `do_pgfault → swap_in/swap_map_swappable`，和 C 对齐 `unmap_range`、页表和 swap 状态的回收。以框架默认 FIFO 先跑自检，再按需在验证配置中绑定 `swap_manager_clock` 验证真实换出。
3. 交付代码、Clock 扫描指针/访问标记说明、与 FIFO 的对照，以及空队列、全为已访问、跨 mm 和内存压力下换出再读回的结果。说明软件 `visited` 与硬件 PTE 访问位的关系，并记录本包实际如何更新访问状态。

## B · mmap 与文件缺页

1. 实现 `do_mmap(mm, addr, len, vm_flags, file, offset)`。核对半开区间、页对齐、加法溢出和 `USER_ACCESS`，检查 flags、文件偏移及映射重叠。自动选址时遍历全部候选空洞，按 Best-Fit 选择。建立 VMA、设置 `vm_pgoff/vm_file` 并维护文件引用、链表和 `map_count`。验证失败路径状态保持一致，建立映射后由缺页路径按需填页。
2. 按需补回 `dup_mmap`、Lab7 的 `cond_wait/cond_signal` 与哲学家函数，以及 Lab8 的 `sfs_io_nolock`，逐函数保留 Lab9 新接口。与 C 明确文件引用计数在建立、失败、退出和解除映射时的对称关系，核对 `do_pgfault` 的文件偏移换算、文件游标、零填充及权限。必做阶段使用已有系统调用入口。
3. 交付代码、Best-Fit 与延迟分配说明、对应 spec/prompt 和测试记录。覆盖较小空洞在后、首尾空洞、多页、未对齐固定地址、非法区间/标志、文件偏移、建立时 PTE 未填充以及首次访问。用 `user/testmmap.c` 验证匿名、多页、文件和只读映射，并与 C 一起检查文件引用的生命周期。

## C · munmap、进程前置和总验收

1. 实现 `do_munmap(mm, addr, len)`。按页对齐后核对区间与一个完整 VMA 匹配，处理非法地址、零长度、越界、空洞、部分覆盖和重复解除。先处理页表及关联页，再清理文件引用、链表节点和 VMA 缓存，维护 `map_count`。只交付该函数及其专用辅助逻辑的补丁，由 B 合入。共用辅助接口由 B 与 C 先约定。
2. 补回 Lab3–8 的陷入、定时器、调度、进程文件表和 ELF 装载链路。核对 `interrupt_handler`、`pgfault_handler`、`schedule`、`alloc_proc`、`proc_run`、`do_fork`、`do_execve`、`load_icode`、`do_exit`。保留 Lab9 的页故障分发和 mmap/munmap 系统调用，先用 `sh`、`hello` 和 `forktest` 确认 Lab8 继承路径。
3. 交付 munmap 补丁、对应 spec/prompt 和释放日志。覆盖对齐后完整解除、相邻 VMA 仍有效、缓存清除、文件引用减一、PTE 和物理页引用回收。部分解除应返回失败，验证原 VMA、PTE 和引用计数继续有效。

## 联调与验收

- 用本组已提交、已验证的 Lab2–8 代码和 spec/prompt 逐函数恢复所需的前置实现。Lab7/8 以各自的实现提交为继承来源，保留 Lab9 的页交换和文件映射接口。前序补齐、新练习和 Challenge 各自成提交。
- A 先与 B/C 对齐可换出页的登记、摘除和页表释放边界。B/C 先约定区间对齐和文件引用规则，B 先合基础 VMA 和 mmap，C 在独立分支补 munmap，再由 B 合入同一文件。C 负责把启动、Shell、换页和映射串成一轮回归。
- 在 `code/` 运行 `make`、`make qemu`，进入 sh 后运行 `testmmap` 及 Lab8 回归程序。再串行运行 `make grade`，按 `tools/inject.py`、`tools/test_lab9.c`、`tools/grade.sh` 核对 Clock 40 分、mmap 30 分、munmap 30 分。注入评分和启动时的 `check_pgfault`、`check_swap` 都保留结果，额外用例补足真实进程、文件映射和资源释放覆盖。
- 各人交付实现提交、测试命令及原始输出、每项练习的 spec 和实际完整 prompt、AI 工具和模型、生成问题及修复、核心函数说明、实验知识与 OS 原理的关系和差异、未覆盖点。之后资料使用 A/B/C 前缀，C 按 [课程模板](../../../materials/实验报告模板.md) 汇入 `report/report.md`，说明缺页与置换、映射与回收两条主线。实现时保留 `lab9` 注释，以实际学号替换对应 `YOUR CODE`，代码和报告一起推送验收。

## Challenge

- Challenge 1 由 A 主责，必做通过后实现精确 LRU，和 FIFO、Clock 使用相同访问序列与页框数比较 victim 顺序和缺页次数。交付独立实现、复现实验和开销分析。
- Challenge 2 由 B 主责 mmap/VMA 和缺页端，C 负责解除映射和进程生命周期，A 复核页引用与置换交互。必做通过后共同约定共享页标识、共享写入可见性及写回、私有映射 COW 和引用计数。B 统一合入 `vmm.c`，交付独立扩展提交、双进程共享可见性、文件写回、私有写隔离及最后引用释放的用例和设计报告。
