# Lab 5 用户程序实验报告

## 一、小组成员、分工与实验环境

本实验在 Lab 2 物理内存管理、Lab 3 异常与中断、Lab 4 虚拟内存与内核线程的基础上，建立完整的用户态进程执行环境，打通“内核启动与首个用户 ELF 装载 → U/S 态异常切换与系统调用分发 → 进程复制（`fork`）→ 让出、终止、退出与等待回收（`yield`/`kill`/`exit`/`wait`）”全生命周期链路。三部分代码合入后，正式镜像一次性通过 `make grade` 全部 13 组官方用户用例与 3 项教师注入内核单元测试，得分 **130/130**，并额外通过 `forktree`、`waitkill` 及深度边界/OOM 回滚探针验证。

| 小组成员 | 分工 | 主责模块与核心内容 |
| --- | --- | --- |
| 匡航逸（2412235） | A | 模块一（`exception_handler`、`syscall` 与九个 `sys_*`）、Lab 2/3 前置核对与 U/S 态 `RESTORE_ALL`、Sv39 `print_pgdir`、`ecall`/`sret` 双重 GDB 调试 |
| 刘华彬（2411238） | B | 模块二启动与装载链（`alloc_proc`、`proc_init`、`init_main`、`user_main`、`kernel_thread`、`kernel_execve`、`do_execve`、`load_icode`）、Lab 4 进程切换与调度、预加载机制分析 |
| 柯云超（2413575） | C | 模块三（`copy_range`、`dup_mmap`、`copy_mm`、`do_fork` 及 `copy_thread`/页表核对）、模块二 `do_wait`、模块四（`do_exit`、`do_yield`、`do_kill`）、全组集成评分与报告整合 |

详细分工与接口约定见 [Lab5-任务分工.md](资料/Lab5-任务分工.md)，全组提示词与执行记录见 [prompt.md](prompt.md)。

| 环境项 | A（2412235） | B（2411238） | C 与全组集成验收（2413575） |
| --- | --- | --- | --- |
| 操作系统 | WSL2 Ubuntu 24.04 | WSL2 Ubuntu 22.04 | WSL2 Ubuntu 22.04.5 LTS（Linux 6.6.87.2） |
| RISC-V 工具链 | `riscv64-unknown-elf-gcc` | `riscv64-unknown-elf-gcc 15.1.0` | `riscv64-unknown-elf-gcc 10.2.0` / `ld 2.35` |
| QEMU / GDB | QEMU 8.x / GDB 15.x | QEMU 7.0.0 / GDB 16.3 | `make grade`：QEMU 4.1.1 + GDB 10.1；CSR 调试：QEMU 6.2.0 + `gdb-multiarch 12.1` |

---

## 二、章节整体逻辑线

Lab 5 沿着“**先搭通道，再启首进程，再横向复制，最后纵向收尾**”的递进顺序构建起完整的用户进程管理子系统：

```text
kern_init
  ├─► pmm_init / idt_init / vmm_init        建立物理页分配器、Trap 向量(__alltraps)与 VMA 机制
  └─► proc_init (B)
        ├─ 登记 idleproc (PID 0, 复用 bootstack)
        └─ kernel_thread → do_fork (C) 创建 initproc (PID 1)
             └─ cpu_idle → schedule → proc_run → switch_to → forkret → forkrets → sret
                  └─► init_main (B)
                        ├─ kernel_thread 创建 user_main (PID 2)
                        │    └─ kernel_execve → do_execve → load_icode (B)
                        │         ├─ 校验并解析静态 RV64 ELF，建独立 Sv39 页表与 VMA，清零 BSS，留栈底保护页
                        │         └─ forkrets → __trapret → RESTORE_ALL(SPP=0, sscratch=内核栈顶) → sret 首次进入 U 态
                        │              │
                        │              ▼ [用户态 U-mode 执行]
                        │         ecall (a0=调用号, a1~a5=参数)
                        │              └─► __alltraps/SAVE_ALL → trap → exception_handler(epc+=4) → syscall (A)
                        │                   ├─ SYS_fork  → do_fork → copy_mm → dup_mmap → copy_range + copy_thread (C)
                        │                   ├─ SYS_exec  → do_execve → load_icode (B)
                        │                   ├─ SYS_yield → do_yield → trap() 返回边界 schedule() (C + A)
                        │                   ├─ SYS_kill  → do_kill (PF_EXITING + 唤醒可中断睡眠) (C)
                        │                   ├─ SYS_wait  → do_wait (阻塞等待 / 回收僵尸内核栈与 PCB) (C)
                        │                   ├─ SYS_exit  → do_exit (释放用户 mm / 置 ZOMBIE / 过继孤儿 / 唤醒父进程) (C)
                        │                   └─ SYS_getpid / SYS_putc / SYS_pgdir (A)
                        │
                        └─ 循环 do_wait(0, NULL) (C) 回收全部用户进程与过继孤儿，返回 -E_BAD_PROC 后校验内存零泄漏
```

整条链路依赖前置实验与三人模块的精确契约：A 打通 U/S 态双向换栈、系统调用分发与用户异常延迟退出；B 建立启动线程链与静态 ELF 装载并触发首次 `sret` 入 U 态；C 通过页表深拷贝与进程状态机把单用户进程扩展为支持并发多子进程、主动让出、外部终止、僵尸等待和孤儿过继的完整进程生命周期。

---

## 三、A · 系统调用与异常返回（匡航逸，2412235）

A 完成了模块一的九个系统调用适配、完整 64 位编号校验、U 态 `CAUSE_USER_ECALL` 分发、用户异常延迟退出与 Sv39 页表输出，核对并复用了 Lab 2 物理页初始化与 First-Fit 以及 Lab 3 扩展版 U/S 双向 `RESTORE_ALL`，并牵头完成 `ecall`/`sret` 双重 GDB 调试。详细接口、调试分析与提示词见 [A-spec.md](资料/A-spec.md)、[A-系统调用与异常返回.md](资料/A-系统调用与异常返回.md) 和 [A-prompts.md](资料/A-prompts.md)。

### 3.1 核心机制摘要

- **双向陷入与换栈**：用户态运行时 `sscratch` 存放该进程内核栈顶，`SAVE_ALL` 通过 `csrrw sp, sscratch, sp` 原子切栈并清零 `sscratch`（作为嵌套 S 态陷入的判据）。`RESTORE_ALL` 依据保存的 `sstatus.SPP` 分支：返回 U 态时将 `sp + 36 * REGBYTES` 写回 `sscratch`，返回 S 态时保持 `sscratch = 0`；恢复寄存器期间保持 `SIE = 0`，交由 `sret` 从 `SPIE` 恢复中断使能。
- **系统调用分发与 ABI**：沿用框架约定（`a0` 传调用号与返回值，`a1~a5` 传参），`syscall()` 先按完整 64 位检查 `number < NUM_SYSCALLS && syscalls[number] != NULL`，防止高 32 位非零的非法编号截断误命中；结果按有符号 `int` 符号扩展写回 `tf->gpr.a0`。`exception_handler()` 对 `CAUSE_USER_ECALL` 先将 `tf->epc += 4` 再分发，保证父子进程返回后都从 `ecall` 下一条指令继续。
- **用户异常延迟退出与嵌套保护**：`trap()` 暂存外层 `current->tf`，保证系统调用内嵌套 S 态调试异常不会破坏外层用户现场；非法用户访存/指令等异常打印现场后置位 `PF_EXITING`，由外层 `trap()` 在返回 U 态边界统一调用 `do_exit(-E_KILLED)`。

![A 的系统调用、异常与探针验证结果](images/A-01-checks.png)

*图 1　A 模块宿主侧适配检查（1019 个非法编号、64 位参数与寄存器现场保持）及 11 组 QEMU 异常/系统调用用例验证汇总。*

![A 的 ECALL 与 SRET 双重 GDB 翻译与执行轨迹](images/A-02-dual-gdb.png)

*图 2　双重 GDB 观测到的 `ecall`（U→S，PC `0x8000fe` → `0xffffffffc0200df8`）与 `sret`（S→U，返回 `0x800102`、`a0=73`）的 TCG 翻译与运行态状态变迁。*

---

## 四、B · 内核启动、ELF 装载与首次进入 U 态（刘华彬，2411238）

实现基于 `b09448e`，规格见 [B-spec.md](资料/B-spec.md)，提示词见 [prompt.md](prompt.md)。

### 4.1 启动、切换与首次入 U 态

`proc_init` 以 PID 0 的 `idleproc` 包装启动栈，并创建 PID 1 的 `initproc`。`init_main` 创建 PID 2 的 `user_main` 后循环调用 C 实现的 `do_wait(0, NULL)` 等待子进程退出。Lab 4 的 `schedule`、`proc_run` 和 `switch_to` 负责选择及切换线程。首次运行经 `forkret → forkrets → sret` 进入 S 态的 `kernel_thread_entry`，汇编入口先将活跃栈移到初始 Trap frame 下方，再启用中断，防止普通函数调用或中断覆盖首次进入 U 态要复用的帧。

`kernel_execve` 装载成功后关中断并跳至 `forkrets`。此时 Trap frame 中 `SPP = 0`、`SPIE = 1`、`SUM = 1`，`epc` 和 `sp` 分别指向 ELF 入口与新用户栈顶 `USTACKTOP`，执行 `sret` 即切入 U 态。已有用户进程通过 `SYS_exec` 装载新程序时，系统调用结束后直接沿 A 的 Trap 返回路径切入新映像。

### 4.2 ELF 装载、权限隔离与失败清理

`do_execve` 校验名称和 ELF 缓冲区（要求合法且可读的 VMA 及有效用户页表项）并保存进程名。`load_icode` 校验 RV64 小端 `ET_EXEC` 文件头、程序头边界、段不重叠和可执行入口，建立独立 Sv39 根页表与 VMA，按 `PT_LOAD` 权限映射代码及数据页。每个新页先清零再复制与文件段相交的字节，从而自然完成 BSS 清零与页内余量清零；用户栈最低一页保留为未映射保护页。

装载过程中保留旧地址空间以便读取用户态传入的 ELF，所有段与栈就绪后才切换 `satp`、刷新 TLB 与指令缓存（`fence.i`），并在旧 `mm` 的引用计数归零时回收原映像；若装载失败仅回收临时构造的新 `mm`，原进程映像保持完好。用户程序全部退出后，`init_main` 核对 `nr_process == 2`、可用物理页加 SLOB arena 页总量以及 SLOB 已分配小对象字节数。

### 4.3 用户程序何时被预先加载到内存中？与常见 OS 的区别与原因

该过程分为三个阶段：
1. **构建阶段（链接进内核）**：`Makefile` 先按 `tools/user.ld` 将 `user/*.c` 与用户库链接为独立用户 ELF（`obj/__user_*.out`），再通过 `ld --format=binary` 把这些 ELF 字节流直接嵌入内核镜像，生成 `_binary_obj___user_*_out_start` 与 `_size` 符号。
2. **启动阶段（内核镜像进物理内存）**：QEMU 与 OpenSBI 将包含上述二进制数据的 `ucore.img` 载入物理内存 `0x80200000` 附近；此时用户 ELF 仅是内核数据段中的只读原始字节，尚未建立用户地址空间。
3. **运行阶段（按进程装入用户地址空间）**：`user_main` 依据链接符号选中目标程序并调用 `kernel_execve → do_execve → load_icode`，才真正解析 ELF 程序头、分配用户物理页、复制代码与数据段、清零 BSS、建立用户栈并切换 `satp` 执行。

**与常见操作系统的区别及原因**：现代通用操作系统（如 Linux）在 `execve` 时通过虚拟文件系统（VFS）与块设备驱动从磁盘打开可执行文件，仅建立文件映射 VMA，随后借助**按需调页（Demand Paging）**在首次访存缺页时按页从磁盘读入并支持动态链接器装载共享库。Lab 5 尚未引入文件系统（Lab 8）与磁盘换页机制，将样例程序直接链入内核镜像并在 `load_icode` 时一次性分配映射，既剥离了存储栈复杂度，又完整保留了 ELF 解析、独立页表隔离和特权级切换等核心机理。

### 4.4 联调合入后的正式运行取证

合入 C 后，在正式工作区实测 `hello`、`testbss` 及 GDB 首次用户入口（原始日志见 [qemu-hello.log](evidence/C-lab5/qemu-hello.log)、[qemu-testbss.log](evidence/C-lab5/qemu-testbss.log)、[gdb-first-user.log](evidence/C-lab5/gdb-first-user.log)，B 阶段独立探针见 [evidence/B-lab5](evidence/B-lab5/)）：

![合入 C 后正式运行 hello 的 QEMU 串口输出](images/B-01a-hello.png)

*图 3　`make build-hello && make qemu` 正式运行输出：PMM/VMM/SLOB 自检通过，PID 2 输出 `hello pass.`，退出后 `init_main` 完成回收并通过 `init check memory pass.`。*

![合入 C 后正式运行 testbss 的 QEMU 串口输出](images/B-01b-testbss.png)

*图 4　`make build-testbss && make qemu` 正式运行输出：4 MiB BSS 清零与读写校验通过，随后越界写入 `0x00c02000` 触发 U 态存储缺页（`cause = 0x0000000f`），内核终止该进程并由 `init_main` 完整回收内存。*

![GDB 停在首个用户程序入口 0x800020 的现场](images/B-02-gdb.png)

*图 5　GDB 硬件断点命中 `hello` 首个用户入口 `0x800020`：`sp = 0x80000000`（`USTACKTOP`）、`$priv = 0x0`（U 态）、`$satp = 0x80000000000804b1`（Sv39 用户独立根页表）、`$sscratch = 0xffffffffc04b1000`（内核栈顶）。*

---

## 五、C · 进程复制、控制与等待回收（柯云超，2413575）

实现基于 `4dddef2`，涉及 [pmm.c](../code/kern/mm/pmm.c)、[vmm.c](../code/kern/mm/vmm.c) 与 [proc.c](../code/kern/process/proc.c)，所负责位置已保留 `lab5` 注释并将全部 `YOUR CODE` 替换为学号 `2413575`。详细接口约定见 [C-spec.md](资料/C-spec.md)，实现与调试细节见 [C-进程复制与回收.md](资料/C-进程复制与回收.md)，提示词见 [prompt.md](prompt.md)。

### 5.1 模块三：进程复制与页表深拷贝

模块三由四层协作完成从父进程到子进程的地址空间与执行现场复制，同时兼顾内核线程和共享地址空间线程：

1. **`copy_range(to, from, start, end, share)`**（`kern/mm/pmm.c`）：
   - 按页遍历对齐的合法用户区间 `[start, end)`；若 `get_pte(from, start, 0)` 返回 `NULL`，说明整个 2 MiB L0 页表未分配，直接按 `PTSIZE` 步进跳过；若 `*ptep & PTE_V` 为 0（如用户栈底保护页），跳过不分配，子进程自动保留保护页。
   - 有效页通过 `perm = (*ptep & PTE_USER)` 完整保留 Sv39 的 `PTE_R | PTE_W | PTE_X | PTE_U | PTE_V` 权限位。普通 `fork`（`share == 0`）下分配新物理页 `npage`，`memcpy` 整页内容后调用 `page_insert(to, npage, start, perm)`；若 `page_insert` 因中间页表 OOM 失败，立即 `free_page(npage)` 防止泄漏；若复制了含 `PTE_X` 的代码页，返回前执行 `fence.i` 保证指令缓存一致。若 `share != 0`，则直接共享源物理页并递增其引用计数。
   - 同步核对了同文件 Lab 4 的 `get_pte`、`get_page`、`page_insert`、`page_remove`、`unmap_range` 与 `exit_range`：`page_insert` 先增新页引用再处理旧映射并按地址 `sfence.vma`，`exit_range` 扫描整张页目录避免误释放多 VMA 共用的中间页表。
2. **`dup_mmap(to, from)`**（`kern/mm/vmm.c`）：
   - 沿 `from->mmap_list` 遍历每个 VMA，创建相同起止地址与标志的新 `nvma`。设计上**先调用 `insert_vma_struct(to, nvma)` 再调用 `copy_range()`**：这样一旦某个 VMA 复制到一半因内存不足失败，`nvma` 已登记在 `to->mmap_list` 中，上层 `exit_mmap(to)` 能完整扫回已映射的数据页和中间页表，杜绝半途 OOM 导致的内存泄漏。
3. **`copy_mm(clone_flags, proc)`**（`kern/process/proc.c`）：
   - **内核线程（`oldmm == NULL`）**：直接返回 0，保持 `proc->mm = NULL` 和 `proc->pgdir = boot_pgdir_pa`。
   - **共享地址空间（`clone_flags & CLONE_VM`）**：复用 `oldmm`，直接进入 `good_mm` 递增 `mm_count` 并设置 `proc->mm/pgdir`。
   - **普通用户 `fork`**：依次执行 `mm_create`、`setup_pgdir`，在 `lock_mm(oldmm)` 互斥保护下调用 `dup_mmap(mm, oldmm)`。仅在全部成功后才调用 `mm_count_inc(mm)`；任一步失败按 `exit_mmap → put_pgdir → mm_destroy` 严格逆序释放（此时 `mm_count == 0` 满足释放断言）。
4. **`copy_thread` 与 `do_fork`**（`kern/process/proc.c`）：
   - 核对前置 `copy_thread()`：将父进程 `tf` 拷贝到子进程 8 KiB 内核栈顶部，置 `proc->tf->gpr.a0 = 0` 使子进程从 `fork()` 返回 0，`proc->tf->gpr.sp = esp ? esp : stack_top` 兼容用户栈与内核栈，`context.ra = forkret`、`context.sp = (uintptr_t)proc->tf`。
   - `do_fork()` 校验 `nr_process < MAX_PROCESS`，依次 `alloc_proc`、`set_proc_name`、`setup_kstack`、`copy_mm`、`copy_thread`；随后在 `local_intr_save` 临界区内复检进程数上限、调用 `get_pid()`、`hash_proc()`、`set_links()`（挂载父子/兄弟双向链并 `nr_process++`），退出临界区后调用 `wakeup_proc(proc)` 并返回子进程 PID。任一步失败均按 `mm → kstack → PCB` 逆序清理。

### 5.2 模块二 `do_wait` 与模块四 `do_exit` / `do_yield` / `do_kill`

- **`do_exit(error_code)`**：
  - 禁止 `idleproc` 和 `initproc` 退出。若当前进程持有用户 `mm`，先关中断将 `current->mm = NULL`、`current->pgdir = boot_pgdir_pa`，并显式按 Sv39 格式写入 `satp` 与 `flush_tlb()`；再递减 `mm_count`，仅在最后一个共享者退出（归零）时执行 `exit_mmap → put_pgdir → mm_destroy`。
  - 在 `local_intr_save` 临界区内将 `current->state` 置为 `PROC_ZOMBIE`、记录 `exit_code`；若父进程正处于 `WT_CHILD` 则调用 `wakeup_proc(parent)`；遍历 `current->cptr` 将全部子进程逐个头插过继到 `initproc->cptr` 并维护 `parent`/`yptr`/`optr` 双向兄弟链（若过继的孤儿本身已是 `PROC_ZOMBIE` 且 `initproc` 在等待则立刻唤醒 `initproc`）；最后调用 `schedule()` 永不返回。
- **`do_wait(pid, code_store)`**：
  - 当 `code_store != NULL` 时，通过 `user_writable_range()` 校验目标地址：先用 `user_mem_check(mm, addr, sizeof(int), 1)` 排除内核地址、未映射区、只读区和用户栈底保护页，再逐页查硬件 PTE 确认 `PTE_V | PTE_U | PTE_W` 有效，非法一律返回 `-E_INVAL`。
  - 在 `local_intr_save` 临界区内查找目标子进程（`pid != 0` 按 `find_proc(pid)` 并校验 `proc->parent == current`；`pid == 0` 遍历 `current->cptr` 链表）。将“检查无僵尸子进程”与“设置 `PROC_SLEEPING`、`wait_state = WT_CHILD` 并调用 `schedule()`”置于同一关中断临界区内，彻底消除单核抢占引起的 **Lost Wakeup**。
  - 从 `schedule()` 醒来后，若检测到 `current->flags & PF_EXITING`（例如 `waitkill` 中阻塞等待的父进程被其他进程 `kill` 唤醒），立刻调用 `do_exit(-E_KILLED)` 而非返回用户态；否则跳转 `repeat` 重新扫描。若命中 `PROC_ZOMBIE` 子进程，在关中断内读取 `exit_code`、调用 `unhash_proc` 和 `remove_links`，恢复中断后通过 `memcpy` 安全写回 `*code_store`，最后调用 `put_kstack(proc)` 与 `kfree(proc)` 返回 0。无匹配子进程时返回 `-E_BAD_PROC`。
- **`do_yield()` 与 `do_kill(pid)`**：
  - `do_yield()` 置 `current->need_resched = 1` 返回 0，由外层 `trap()` 在返回用户态边界调用 `schedule()`。
  - `do_kill(pid)` 在关中断临界区内查找目标：不存在或目标为 `idleproc`/`initproc` 返回 `-E_INVAL`；若尚未置位 `PF_EXITING`，置位并在 `proc->wait_state & WT_INTERRUPTED` 时立即 `wakeup_proc(proc)` 返回 0；若已处于退出中则返回 `-E_KILLED`。目标进程随后在 `trap()` 返回用户态边界或从可中断睡眠醒来时进入 `do_exit(-E_KILLED)`。

### 5.3 关键机制解析：退出时释放的资源 vs 父进程 `wait` 时才能回收的资源

进程销毁必须分成 `do_exit()` 与 `do_wait()` 两个阶段完成，而不能在 `do_exit()` 中一次性释放全部资源：

1. **退出时（`do_exit`）释放的资源**：用户态地址空间的全部资源——包括所有用户数据/代码/栈物理页（`unmap_range`）、L0/L1 中间页表页（`exit_range`）、L2 根页表页（`put_pgdir`）以及全部 `vma_struct` 和 `mm_struct`（`mm_destroy`）。只要先将 `satp` 和 `current->pgdir` 安全切回共享内核根页表 `boot_pgdir_pa`，内核代码执行便不再依赖用户页表，这些占据进程绝大部分内存的资源可以立即释放（共享 `mm` 仅在引用计数归零时释放）。
2. **必须留待父进程 `wait`（`do_wait`）回收的资源**：**2 页内核栈（`kstack`）与进程控制块（`proc_struct`）**，以及进程表登记（`hash_list`/`proc_list`/父子兄弟链）。根本原因在于：
   - 子进程运行 `do_exit()` 及最后一次 `schedule() → proc_run() → switch_to(&prev->context, &next->context)` 时，仍依赖自己的内核栈保存函数调用栈帧，且 `switch_to` 仍需向 `prev->context`（位于 PCB 内）写入寄存器上下文——进程无法在自身仍在执行时销毁当前所用的栈和 PCB。
   - PCB 还承担着向父进程传递退出状态（`exit_code`）与维持进程树关系的职责。因此子进程必须先进入 `PROC_ZOMBIE`（僵尸态）保留极小的 PCB 与内核栈，等彻底切离 CPU 后，由父进程（或接管孤儿后的 `initproc`）在 `do_wait()` 中读取 `exit_code`、摘除哈希与进程树链表，最终执行 `put_kstack(proc)` 和 `kfree(proc)` 完成彻底回收。

### 5.4 C 模块实测验证与 GDB 生命周期取证

| 验证项 | 测试覆盖点 | 实际结果 | 原始日志 |
| --- | --- | --- | --- |
| `exit` | `fork` 返回值、7 次 `yield`、`exit(-0x10384)`、父进程 `waitpid` 回收与二次 `wait` 返回错误 | `waitpid 3 ok.`、`exit pass.`、`init check memory pass.` | [qemu-exit.log](evidence/C-lab5/qemu-exit.log) |
| `badarg` | `waitpid(-1, NULL)` 与非法内核指针 `waitpid(pid, 0xC0000000)` 拒绝，随后正常回收 `0xbeaf` | `fork ok.`、`badarg pass.`、`init check memory pass.` | [qemu-badarg.log](evidence/C-lab5/qemu-badarg.log) |
| `yield` | 连续 5 轮 `SYS_yield` 触发 `need_resched` 调度返回 | 迭代 0~4 全完成、`yield pass.`、`init check memory pass.` | [qemu-yield.log](evidence/C-lab5/qemu-yield.log) |
| `spin` | 子进程死循环被时钟中断打断、父进程 `kill(pid)` 置 `PF_EXITING` 并在返回边界终止回收 | `kill returns 0`、`wait returns 0`、`spin may pass.`、`init check memory pass.` | [qemu-spin.log](evidence/C-lab5/qemu-spin.log) |
| `forktest` | 连续创建 32 个子进程并发运行、逐一 `wait` 回收并确认无多余子进程 | `child 0..31` 全部输出、`forktest pass.`、`init check memory pass.` | [qemu-forktest.log](evidence/C-lab5/qemu-forktest.log) |
| `forktree`（扩展） | 深度 4 二叉树共 31 个进程，父进程先退触发多层孤儿过继给 `initproc` | 31 个节点全部输出，`init check memory pass.` | [qemu-forktree.log](evidence/C-lab5/qemu-forktree.log) |
| `waitkill`（扩展） | 父进程阻塞在 `waitpid(pid1)` 时被 `child 2` 杀死唤醒并退出，孤儿 `child 1/2` 过继回收 | `kill parent ok.`、`kill child1 ok.`、`init check memory pass.` | [qemu-waitkill.log](evidence/C-lab5/qemu-waitkill.log) |
| C 深度边界与故障注入探针（8 项） | `CLONE_VM` 引用计数、7 档剩余页预算（0~8 页）OOM 回滚零泄漏、只读/保护页 `code_store` 拒绝、idle/init 防 kill、僵尸孤儿过继 | 8 项全部 PASS，空闲物理页与 SLOB 堆字节零泄漏 | [c-probe.log](evidence/C-lab5/c-probe.log) |
| GDB 生命周期跟踪 | 实时观察 `exit` 中父子独立 `pgdir`、子进程 `a0=0`、`PROC_ZOMBIE` 时 `mm=0/kstack!=0` 与 `do_wait` 回收 | 父 `pgdir=0x804b1000` / 子 `pgdir=0x805b9000`，僵尸态 `pgdir=0x8020a000`、`kstack=0xffffffffc05b7000`，回收后 `*0x7fffffdc=0xfffefc7c` | [gdb-c-lifecycle.log](evidence/C-lab5/gdb-c-lifecycle.log) |

![C 模块五组核心用户程序实测串口输出](images/C-01-fork-exit-spin.png)

*图 6　C 模块核心五组用例（`exit`、`badarg`、`yield`、`spin`、`forktest`）在 QEMU 中的实际运行输出，均通过 `init check memory pass.`。*

![C 模块扩展用例 forktree、waitkill 与深度边界探针输出](images/C-02-tree-waitkill-probe.png)

*图 7　扩展用例 `forktree`（31 节点进程树与孤儿回收）、`waitkill`（睡眠等待被 kill 中断退出）及临时副本 8 项深度边界/OOM 回滚探针实测通过画面。*

![GDB 跟踪 exit 进程复制、僵尸态与父进程回收全过程](images/C-03-gdb-lifecycle.png)

*图 8　GDB 实测 `user/exit` 完整生命周期：父进程 `pgdir=0x804b1000` 调用 `do_fork` 创建独立 `pgdir=0x805b9000`、`a0=0` 的子进程；子进程在 `do_exit` 中释放 `mm`（`0x0`）并切回 `boot_pgdir_pa`（`0x8020a000`）进入 `PROC_ZOMBIE` 且保留 `kstack`；父进程在 `do_wait` 中回收内核栈与 PCB，并将退出码 `0xfffefc7c` 写回用户栈 `0x7fffffdc`。*

---

## 六、全组集成验收与 `make grade` 评分结果

三部分代码合入后，在 `code/` 目录执行正式 `make grade`，`tools/inject.py` 自动注入 `test_lab5_process_create()`、`test_lab5_syscall()` 与 `test_lab5_process_control()`，并串行运行全部 13 组官方测试程序：

```bash
cd code
make clean && make grade
```

全部 13 组用例的 `-check result` 与 `-check output` 均返回 `OK`，总分 **130/130**（完整日志见 [make-grade.log](evidence/C-lab5/make-grade.log)）：

![全组集成后正式 make grade 满分 130/130 截图](images/grade-total-score.png)

*图 9　合入 A、B、C 全部代码后执行正式 `make grade` 的评分现场：13 组官方用例与 3 项教师注入单元测试全部 OK，`Total Score: 130/130`。*

---

## 七、AI 辅助生成与联调中的问题及修复汇总

| 阶段 / 成员 | 遇到的问题与 Bug | 定位与修复方案 |
| --- | --- | --- |
| 前置迁移 | Lab 2 的 `free_area` 定义与 Lab 5 头文件声明冲突；`kmalloc` 传入 `kva2page()` 缺少指针转换；裸镜像需 `-kernel` 告知 OpenSBI 入口 | 统一 `free_area` 声明并补齐类型转换；启动入口沿用临时恒等映射，切高地址后再撤除恒等映射 |
| A（2412235） | 缺少 Sv39 `print_pgdir`；`exception_handler` 需外部链接供教师 `test_lab5.c` 调用；Lab 3 遗留第 100 tick `DEBUG_GRADE` panic 会中断长运行用户程序；宿主 GDB 在 `helper_sret` 返回前采样 `cpu_pc` 尚未更新 | 补齐递归 Sv39 页表打印；改为外部链接并声明于 `trap.h`；移除第 100 tick panic；结合来宾目标地址断点交叉确认 `sret` 后 PC |
| B（2411238） | `mm_map` 对 VMA 前端交叠校验遗漏；`exit_range` 回收下级页目录时仅检查当前 VMA 范围而非完整目录，存在误释放多 VMA 共用目录的风险；GDB 在 U 态入口直读高地址内核页失败 | 补全 `mm_map` 区间交叠遍历；修改 `exit_range` 扫描全部 `NPDEENTRY` 项全空后才释放目录页；GDB 改用物理内存访问模式或内核符号换算读取 |
| C（2413575） | 框架遗留 `lsatp()` 为 Sv32 编码，在 `do_exit` 切回 `boot_pgdir_pa` 时不能直接调用；`do_wait` 若先释放中断再置睡眠存在单核抢占 Lost Wakeup，醒来不检 `PF_EXITING` 会导致 `waitkill` 误返用户态；本地同时存在 QEMU 6.2.0 与 SiFive GDB 10.1 时，未开分页前软件断点 `break *0xffffffffc02000bc` 报错导致 `make grade` 秒退报 `no $qemu_out` | 在 `do_exit` 关中断显式写 Sv39 `satp` + `flush_tlb()`；将 `do_wait` 查子进程与设睡眠合入同一关中断临界区并在醒来后检测 `PF_EXITING` 立即 `do_exit(-E_KILLED)`；交叉比对工具链确认使用默认 QEMU 4.1.1 + GDB 10.1 原生通过 `make grade`（130/130），使用 QEMU 6.2.0 + `gdb-multiarch` 12.1 采集 CSR 与生命周期断点 |

---

## 八、与操作系统原理的对应关系、差异及未覆盖知识点

### 8.1 核心知识点与 OS 原理对照

| 本实验实现 | 对应 OS 原理知识点 | 含义、关系与实现差异 |
| --- | --- | --- |
| `ecall` / `sret`、`SAVE_ALL` / `RESTORE_ALL`、`sscratch` 换栈、`syscall()` | 特权级隔离、陷入机制与系统调用 ABI | 原理上用户态通过受控异常入口请求内核服务并隔离内核栈与用户栈。差异在于 Lab 5 使用课程自定义 ABI（`a0` 传调用号与返回值、`a1~a5` 传参），而标准 RISC-V Linux ABI 使用 `a7` 传调用号、`a0~a5` 传参。 |
| `mm_struct`、`vma_struct`、Sv39 三级页表、`PTE_U/R/W/X`、栈底保护页 | 进程独立虚拟地址空间与硬件页保护 | VMA 描述逻辑内存区段属性，页表 PTE 供 MMU 强制执行读写执行与 U/S 权限检查，栈底留空页用于捕获栈溢出。差异在于 Lab 5 在 `load_icode` 与 `fork` 时预分配并映射全部页面，尚无按需分配。 |
| `Makefile` 嵌入 ELF + `do_execve`/`load_icode` | 可执行文件装载与进程映像替换 | 原理上 `exec` 保留原 PID 替换地址空间并初始化入口 PC 与用户栈。差异在于 Lab 5 从内核内置符号读取静态 RV64 ELF，跳过文件系统解析、命令行参数 `argv/envp` 压栈与动态链接器。 |
| `do_fork` → `copy_mm` → `dup_mmap` → `copy_range` + `copy_thread` | 进程派生（`fork`）与父子进程隔离 | 经典 UNIX `fork` 语义“一次调用、两次返回”（父得子 PID、子得 0）且地址空间互不干扰。差异在于基础版采用立即整页深拷贝，而现代 OS 普遍采用写时复制（COW）。 |
| `PROC_UNINIT/RUNNABLE/SLEEPING/ZOMBIE`、`do_exit`、`do_wait`、`initproc` 过继 | 进程五态/多态模型、僵尸进程与孤儿进程回收 | 精确体现了“退出时释放用户态资源、等待时由父进程回收内核栈与 PCB”的所有权边界，并通过 `init` 领养孤儿避免僵尸泄漏。差异在于 `PROC_RUNNABLE` 同时涵盖就绪态与运行态（靠 `current` 区分）。 |
| `do_kill` 置 `PF_EXITING` + 唤醒 `WT_INTERRUPTED` + `trap()` 返回边界退出 | 异步进程终止与延迟信号递送 | 避免强行在目标正持有内核锁或修改全局数据结构时直接销毁目标，改为标记退出意图并在安全边界（用户返回点或可中断睡眠点）由目标自行执行 `do_exit`。 |
| `local_intr_save` 保护 `do_wait` 查表与入睡、`lock_mm` 保护 `dup_mmap` | 临界区同步与 Lost Wakeup 防护 | 在单核无内核抢占环境下通过关中断实现原子检查与阻塞，防止唤醒信号在入睡前丢失。 |

### 8.2 OS 原理中重要但本实验尚未覆盖的知识点

1. **写时复制（Copy-on-Write, COW）与并发缺页竞争**：本实验基础版 `fork` 立即深拷贝全部用户页，内存和拷贝开销大；现代 OS 将父子页表均置为只读共享，在写缺页（Store Page Fault）时按页私有化，并需处理类似 Dirty COW（CVE-2016-5195）的“缺页写回与并发解除映射/页面换出”竞态问题（本实验将 COW 列为扩展练习）。
2. **基于文件系统的按需调页（Demand Paging）、页面置换与内存映射文件（`mmap`）**：本实验没有文件系统和交换区，ELF 静态链入内核且一次性装入全部物理页，未涉及缺页从磁盘按需读入、LRU/Clock 页面置换与文件页缓存（Page Cache）。
3. **动态链接、位置无关代码（PIC/PIE）与地址空间随机化（ASLR）**：所有用户程序均为固定基址 `0x800000` 的静态 `ET_EXEC`，不含 `.got`/`.plt` 运行时重定位、共享库（`.so`）跨进程物理页复用以及防攻击的 ASLR。
4. **多核 SMP 并行调度与细粒度锁机制**：本实验运行在单核（HART 0）且内核不可抢占，仅依赖关中断与简单自旋/让出锁；真实多核系统需要每核运行队列、核间中断（IPI）远程 TLB 刷新（TLB Shootdown）、RCU、读写锁以及避免优先级反转的睡眠互斥锁。
5. **完整调度策略与优先级/公平调度**：本实验采用简单轮询（Round-Robin）扫描 `proc_list`，未覆盖多级反馈队列（MLFQ）、完全公平调度（CFS/EEVDF）、实时调度（EDF/FIFO）与进程亲和性。
6. **完整 POSIX 信号、进程组/会话、IPC 与安全权限模型**：本实验仅用单个 `PF_EXITING` 位模拟终止信号，没有用户自定义信号处理函数（Signal Handler）、信号掩码、管道/共享内存/消息队列/套接字等进程间通信（IPC），也缺少 UID/GID、能力集（Capabilities）与命名空间隔离。
