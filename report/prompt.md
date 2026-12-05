# Lab 5 提示词与执行记录

## Lab 2/3/4 前置代码迁移与 U/S 态异常返回

**最终提示词**

```text
[PROMPT]
在 labs 仓库当前的 lab5 分支中，参考本组 lab2、lab3、lab4 分支的实现，补齐 Lab 5 框架中标有 lab2、lab3、lab4 的前置代码。将 Lab 3 的 RESTORE_ALL 扩展为支持返回 U 态和 S 态的完整上下文恢复宏。使用 RISC-V 工具链验证本次修改的代码能够编译。

[RELY]
- 工作目录为 labs/，源码位于 code/。Lab 5 基线来自课程压缩包 materials/upstream/2026-11-18/lab5.zip，原始导入提交为 993870a。
- 对照本地 Lab 5 指导手册的练习、中断处理和第一次进入用户态章节，以及前几次实验分支中的物理页管理、Trap 入口和线程调度实现。
- 核对 Lab 5 已有的 SAVE_ALL、struct trapframe、struct context、页表接口以及 __alltraps、__trapret、forkrets 的调用约定。

[SPEC]
1. 保留课程标记。按 Lab 5 的数据结构和接口迁移指定位置的实现，兼顾前置模块的必要衔接。Lab 2 部分补齐物理页初始化、空闲页分配和启动页表切换。Lab 4 部分补齐页映射与撤销、PCB 和初始线程现场、调度及上下文切换。
2. Lab 3 部分接通 __alltraps 到 C 层 trap(tf)，迁移时钟续订与内核态断点、非法指令的处理。保留 16/32 位指令长度判断，并让定时中断能继续运行和触发调度请求。
3. RESTORE_ALL 与 SAVE_ALL 使用相同的 Trap frame 布局。根据保存的 sstatus.SPP 选择返回路径：返 U 态前把内核栈顶存入 sscratch，返 S 态前清零 sscratch。恢复 sstatus、sepc 和通用寄存器，最后恢复 sp，再由 sret 返回。恢复现场期间保持 SIE 清零，交由 sret 从 SPIE 恢复中断状态。
4. Lab 5 新增练习按分工继续完成。前置代码仍需使用现有的源码入口和函数签名，便于后续系统调用、进程装载与复制模块对接。

[CHECK]
1. 使用课程 RISC-V 工具链编译每个受影响的目标文件，再运行整树 make，记录实际结果。若框架中尚未实现的 Lab 5 模块阻塞整树编译，指出具体位置。
2. 在 QEMU 中检查物理页分配、页表自检及线程切换，并验证 S 态断点和时钟中断返回。
3. 在 QEMU 中检查 U 态连续两次 ecall，核对返回值、用户 sp 和再次陷入时使用的内核栈。处理 U 态陷入时再触发一次 S 态断点，确认嵌套返回沿用原内核栈。
```

**AI 回复摘要**

按课程标记移植前置实现，并根据 Lab 5 的 Trap frame 扩展 `RESTORE_ALL`。编译时发现 Lab 2 的 `free_area` 定义和 Lab 5 头文件的声明冲突，改为与框架声明一致。还补齐了 `kmalloc` 中传给 `kva2page()` 的指针转换。首次 QEMU 验证时，裸镜像需要通过 `-kernel` 告知本机 OpenSBI 启动地址。内核入口随后复用旧分支的临时恒等映射，在写入 `satp` 后先跳到内核高地址，再撤销恒等映射。

**执行结果**

本次修改涉及的 9 个目标文件均通过交叉编译。临时 QEMU 测试副本通过了物理页与页表自检、线程切换、S 态断点与时钟中断返回、U 态连续两次 `ecall` 和嵌套 S 态异常返回。U 态测试在临时副本中接入测试处理函数。正式源码的整树 `make` 仍停在 `kern/syscall/syscall.c`，其中分发表引用了九个待完成的 Lab 5 系统调用处理函数。

[Lab 5 分工与验收范围](资料/Lab5-任务分工.md)

## A：模块一与双重 GDB

日期：2026-12-05。匡航逸，2412235。

完成九个系统调用适配、完整编号检查、U 态 ECALL 分发和用户异常延迟退出，接通当前 Sv39 页表输出。复用并验证前置内存管理及 U/S 汇编恢复，执行宿主检查、11 组 QEMU 用例和 ECALL/SRET 双 GDB 调试。

实现过程中分别处理了缺少的页表输出、教师检查需要的函数链接方式、第 100 tick 的旧结束逻辑，以及用户单步和宿主 helper 返回跟踪的问题。完整提示词、实际反馈与证据索引见 [A-prompts.md](资料/A-prompts.md)，接口约定见 [A-spec.md](资料/A-spec.md)，实现和验证见 [A-系统调用与异常返回.md](资料/A-系统调用与异常返回.md)。

正式源码的整树构建停在 B/C 进程函数的链接处，评分注入停在 `proc_init` 定位处，原始输出随 A 的验证材料保存。

## B · 内核启动、ELF 装载与首次进入 U 态

刘华彬，2411238。日期为 2026-12-05。

**最终提示词**

```text
[PROMPT]
在已合入 A 的 lab5 分支上完成 B。接通 idle、init、首个用户程序和 exec 映像替换。补齐启动及装载函数，验证 hello、testbss 和异常输入，并撰写装载原理、提示词和实测结果。

[RELY]
使用 b09448e 作为基线。参考 Lab 5 指导书的用户进程创建、首次进入用户态和报告要求，以及 report/资料/Lab5-任务分工.md。复用 A 的 trap、syscall、__trapret 和 Lab 4 调度。按 proc.h 与 C 的 do_fork、do_wait、do_exit 接口对接。

[SPEC]
1. 初始化 idleproc 和 initproc，构造内核线程的初始帧。init_main 创建 user_main、等待其退出并检查进程表和内存，proc_init 与 init_main 保持教师脚本可定位的独立定义。
2. 处理课程中的静态 RV64 ELF。检查用户输入、程序头边界、段权限和入口，分配页并清零 BSS，设置用户栈及保护页。先构造新地址空间，成功后才切换页表并释放旧地址空间的引用。失败应保留原映像并回收临时资源。
3. kernel_execve 通过 forkrets 和 sret 进入 U 态，SYS_exec 从 A 的 Trap 返回路径进入新程序。说明 ELF 链入内核、启动时进内存、运行时映射到进程这三个阶段。

[CHECK]
1. 交叉编译受影响目标，运行正式 make grade 并记录结果。C 未合入时，以临时的启动和回收接口验证 B，记录测试范围。
2. 运行 hello、testbss 和 exec 探针。检查错误缓冲区、重叠段、内存不足回滚、成功替换及 init 回收检查。
3. 用 GDB 比较首次入口和替换后入口的特权级、页表、栈、PC、PID 及保护页。
```

**AI 回复摘要**

接通 B 的启动与装载路径。初始 Trap frame 位于内核栈顶，线程入口将活跃栈移到该帧下方后再启用中断。还修正了 mmap 对前端交叠的检查，以及回收页表时误把单个 VMA 的检查范围当作整个目录的问题。QEMU 7 的裸镜像通过 `-kernel` 传入 OpenSBI。GDB 停在 U 态入口时首次读取内核高地址失败，改用 QEMU 的物理内存访问模式并换算根页表与 PCB 的物理地址。

**执行结果**

`hello`、`testbss` 及 exec 探针在临时副本中通过。教师脚本选跑的两项为 20/20，正式整套评分已通过测试注入，链接仍缺少 C 的进程管理实现。细节见 [B spec](资料/B-spec.md)和 [实验报告](report.md)。

## C · 进程复制、退出、让出与等待回收

柯云超，2413575。日期：2026-12-05。

**最终提示词**

```text
[PROMPT]
在已合入 A 和 B 的 lab5 分支（基线 4dddef2）上完成分工 C：实现模块三（copy_range、dup_mmap、copy_mm、do_fork）、模块二中的 do_wait 和模块四（do_exit、do_yield、do_kill），核对 copy_thread 与 Lab 4 页表接口，替换所负责处的 YOUR CODE 为学号 2413575，完成全套评分、扩展用例、深度边界探针、GDB 跟踪、现场截图与实验报告汇总。

[RELY]
- 以 NKUOS-lab5 的 lab5 分支（4dddef2）为基线，参考本地 Lab 5 指导书（练习、进程退出、实验报告要求）及 report/资料/Lab5-任务分工.md、A-spec.md、B-spec.md。
- 对齐 A 的 trap() 延迟退出与调度边界（PF_EXITING / need_resched）、syscall.c 参数适配，以及 B 的 alloc_proc 初值、load_icode 栈底保护页、init_main 循环 do_wait(0, NULL) 和内存账目检查。
- 保留 proc_init 与 init_main 独立定义，确保 tools/inject.py 正常注入。

[SPEC]
1. copy_range 按 PAGE 遍历源页表，缺失 L0 表按 PTSIZE 跳过，跳过未映射的栈保护页；有效页以 (*ptep & PTE_USER) 保留 RV64 R/W/X/U/V 权限，深拷贝时分配新页并复制内容，page_insert 失败立即释放新页；复制可执行页后执行 fence.i；支持 share 标志的共享映射路径。
2. dup_mmap 遍历父进程 VMA，先 insert_vma_struct 再 copy_range，确保中途 OOM 时上层 exit_mmap 能回收已部分映射的页与中间页表。
3. copy_mm 区分内核线程（mm==NULL）、共享地址空间（CLONE_VM，仅增 mm_count）和普通用户 fork（lock_mm 保护下 dup_mmap，成功后再 mm_count_inc，失败按 exit_mmap -> put_pgdir -> mm_destroy 回滚）。
4. do_fork 校验进程上限，按 alloc_proc -> setup_kstack -> copy_mm -> copy_thread 构造子进程，在关中断临界区内复检上限、分配 PID、hash_proc 与 set_links，再 wakeup_proc 返回子 PID；任一步失败按逆序完整释放已分配资源。
5. do_wait 对非空 code_store 通过 VMA（含栈保护页）与硬件 PTE_V|PTE_U|PTE_W 双重校验，非法返回 -E_INVAL；在关中断临界区内查找目标子进程，找到僵尸态即摘链并在开中断后写回退出码、释放 kstack 与 PCB；仅有存活子进程时置 PROC_SLEEPING 与 WT_CHILD 并 schedule()，醒来若带 PF_EXITING 立即 do_exit(-E_KILLED)；无匹配子进程返回 -E_BAD_PROC。
6. do_exit 禁止 idleproc/initproc 退出；持有 mm 时先关中断切回 Sv39 boot_pgdir_pa 并 flush_tlb()，mm_count 归零时销毁地址空间；关中断置 PROC_ZOMBIE、记录退出码、唤醒等待中的父进程、将子进程过继给 initproc（遇僵尸孤儿唤醒 initproc），最后 schedule() 永不返回。
7. do_yield 置 current->need_resched = 1 返回 0；do_kill 在关中断内查找目标，拒绝不存在 PID 及 idle/init（返回 -E_INVAL），置 PF_EXITING 并唤醒带 WT_INTERRUPTED 的睡眠目标，重复 kill 返回 -E_KILLED。

[CHECK]
1. 核对源码无残留 YOUR CODE，交叉编译通过，运行正式 make grade 验证 13 组官方用例与 3 项教师注入单元测试全绿（130/130）。
2. 单独运行 exit、badarg、yield、spin、forktest 及扩展用例 forktree、waitkill，以及联调用例 hello、testbss，核对每次均通过 init check memory pass.。
3. 在独立临时副本中运行深度边界与故障注入探针，验证 CLONE_VM、7 档预算 OOM 回滚零泄漏、非法 code_store、idle/init 防 kill 及僵尸孤儿过继。
4. 使用 GDB 实际跟踪 exit 的 do_fork -> 子进程 U 态 -> PROC_ZOMBIE -> do_wait 完整生命周期，并采集 hello 首次入 U 态及全组评分截图，汇总完整实验报告。
```

**AI 回复摘要**

按规格在 `pmm.c`、`vmm.c` 和 `proc.c` 补齐分工 C 的 8 个核心函数并替换为学号 `2413575`，核对 `copy_thread` 与 Lab 4 页表操作无误。实现时显式构造 RV64 Sv39 `satp` 切回 `boot_pgdir_pa`（避开旧版 Sv32 `lsatp()`），将 `do_wait` 查表与入睡合并进同一关中断临界区消除 Lost Wakeup，并在醒来后检测 `PF_EXITING` 保证 `waitkill` 语义正确。评分排查中定位到本地 QEMU 6.2.0 与 SiFive GDB 10.1 无法对未开分页的高地址设软件断点，使用本机默认 QEMU 4.1.1 + GDB 10.1 原生跑通 `make grade`，使用 QEMU 6.2.0 + `gdb-multiarch` 12.1 完成 CSR 与生命周期调试取证。

**执行结果**

正式 `make grade` 13 组官方用例与 3 项教师注入测试全部通过，得分 **130/130**；扩展用例 `forktree`、`waitkill` 及临时副本 8 项深度边界与 OOM 回滚探针全部通过且零物理页/堆字节泄漏；GDB 生命周期与首用户入口跟踪及全部终端截图均已归档。详情见 [C spec](资料/C-spec.md)、[C 实现与验证](资料/C-进程复制与回收.md)及 [实验报告](report.md)。
