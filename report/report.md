# Lab 5 用户程序实验报告

## 一、小组成员、分工与实验环境

本实验在 Lab 2 物理内存管理、Lab 3 异常与中断、Lab 4 虚拟内存与内核线程的基础上，启动首个用户程序，并实现系统调用、进程复制、程序替换和退出回收。用户程序通过 `fork` 创建使用写时复制的子进程，也可以通过 `exec` 替换自身运行的程序。`make grade` 的 13 组官方用例与 3 项教师注入测试均通过，得分 **130/130**。

| 小组成员 | 分工 | 主责模块与核心内容 |
| --- | --- | --- |
| 匡航逸（2412235） | A | 模块一（`exception_handler`、`syscall` 与九个 `sys_*`）、Lab 2/3 前置核对与 U/S 态 `RESTORE_ALL`、Sv39 `print_pgdir`、`ecall`/`sret` 双重 GDB 调试 |
| 刘华彬（2411238） | B | 模块二启动与装载链（`alloc_proc`、`proc_init`、`init_main`、`user_main`、`kernel_thread`、`kernel_execve`、`do_execve`、`load_icode`）、Lab 4 进程切换与调度、预加载机制分析、用户库 `exec` / `sys_exec`、写时复制（COW）扩展 |
| 柯云超（2413575） | C | 模块三（`copy_range`、`dup_mmap`、`copy_mm`、`do_fork` 及 `copy_thread`/页表核对）、模块二 `do_wait`、模块四（`do_exit`、`do_yield`、`do_kill`）、全组集成评分与报告整合 |

详细分工与接口约定见 [Lab5-任务分工.md](资料/Lab5-任务分工.md)，全组提示词与执行记录见 [prompt.md](prompt.md)。

| 环境项 | A（2412235） | B（2411238） | C 与全组集成验收（2413575） |
| --- | --- | --- | --- |
| 操作系统 | WSL2 Ubuntu 24.04 | WSL2 Ubuntu 22.04 | WSL2 Ubuntu 22.04.5 LTS（Linux 6.6.87.2） |
| RISC-V 工具链 | `riscv64-unknown-elf-gcc` | `riscv64-unknown-elf-gcc 15.1.0` | `riscv64-unknown-elf-gcc 10.2.0` / `ld 2.35` |
| QEMU / GDB | QEMU 8.x / GDB 15.x | QEMU 7.0.0 / GDB 16.3 | `make grade`：QEMU 4.1.1 + GDB 10.1；CSR 调试：QEMU 6.2.0 + `gdb-multiarch 12.1` |

本报告中的终端截图在 WSL Ubuntu 中重新构建并运行提交 `7ee4f2f`，使用 QEMU 8.2.2 和 GDB 采集。双 GDB 截图左侧调试 QEMU，右侧调试 QEMU 中运行的 uCore。其他截图左侧是 QEMU 输出，右侧是调试 uCore 的 GDB。

---

## 二、章节整体逻辑线

Lab 5 先让内核启动首个用户程序。用户程序可以请求内核创建子进程、换成另一个程序，或退出并由父进程回收。代码的调用关系如下。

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
                        │                   ├─ SYS_exec  → 内核 sys_exec → do_execve → load_icode (B)
                        │                   ├─ SYS_yield → do_yield → trap() 返回边界 schedule() (C + A)
                        │                   ├─ SYS_kill  → do_kill (PF_EXITING + 唤醒可中断睡眠) (C)
                        │                   ├─ SYS_wait  → do_wait (阻塞等待 / 回收僵尸内核栈与 PCB) (C)
                        │                   ├─ SYS_exit  → do_exit (释放用户 mm / 置 ZOMBIE / 过继孤儿 / 唤醒父进程) (C)
                        │                   └─ SYS_getpid / SYS_putc / SYS_pgdir (A)
                        │
                        └─ 循环 do_wait(0, NULL) (C) 回收全部用户进程与过继孤儿，返回 -E_BAD_PROC 后校验内存零泄漏
```

A 负责用户态与内核态之间的换栈和系统调用分发。B 负责 ELF 装载和用户库的 `exec`。C 负责创建、调度和回收进程。普通 `fork` 使用的写时复制由刘华彬负责，设计和测试见第九节。

---

## 三、A · 系统调用与异常返回（匡航逸，2412235）

A 完成了模块一的九个系统调用适配、完整 64 位编号校验、U 态 `CAUSE_USER_ECALL` 分发、用户异常延迟退出与 Sv39 页表输出，核对并复用了 Lab 2 物理页初始化与 First-Fit 以及 Lab 3 扩展版 U/S 双向 `RESTORE_ALL`，并牵头完成 `ecall`/`sret` 双重 GDB 调试。详细接口、调试分析与提示词见 [A-spec.md](资料/A-spec.md)、[A-系统调用与异常返回.md](资料/A-系统调用与异常返回.md) 和 [A-prompts.md](资料/A-prompts.md)。

### 3.1 核心机制摘要

- **双向陷入与换栈**：用户态运行时 `sscratch` 存放该进程内核栈顶，`SAVE_ALL` 通过 `csrrw sp, sscratch, sp` 原子切栈并清零 `sscratch`（作为嵌套 S 态陷入的判据）。`RESTORE_ALL` 依据保存的 `sstatus.SPP` 分支：返回 U 态时将 `sp + 36 * REGBYTES` 写回 `sscratch`，返回 S 态时保持 `sscratch = 0`；恢复寄存器期间保持 `SIE = 0`，交由 `sret` 从 `SPIE` 恢复中断使能。
- **系统调用分发与 ABI**：沿用框架约定（`a0` 传调用号与返回值，`a1~a5` 传参），`syscall()` 先按完整 64 位检查 `number < NUM_SYSCALLS && syscalls[number] != NULL`，防止高 32 位非零的非法编号截断误命中；结果按有符号 `int` 符号扩展写回 `tf->gpr.a0`。`exception_handler()` 对 `CAUSE_USER_ECALL` 先将 `tf->epc += 4` 再分发，保证父子进程返回后都从 `ecall` 下一条指令继续。
- **用户异常延迟退出与嵌套保护**：`trap()` 暂存外层 `current->tf`，保证系统调用内嵌套 S 态调试异常不会破坏外层用户现场；非法用户访存/指令等异常打印现场后置位 `PF_EXITING`，由外层 `trap()` 在返回 U 态边界统一调用 `do_exit(-E_KILLED)`。

A 模块另验证了 1019 个非法系统调用编号、64 位参数与寄存器现场保持，以及 11 组 QEMU 异常和系统调用用例。 [验证记录](evidence/A-lab5/verification.json)

![hello 的 ECALL 和 SRET 双 GDB 实际停点](images/A-02-dual-gdb.png)

*图 1　`hello` 第一次调用 `putc` 的双 GDB 现场。执行 `ecall` 前，右侧显示 `pc=0x8000a8`、`priv=0`（用户态），`a0=30` 是系统调用号，`a1=72` 是字符 `H`。进入 `__alltraps` 后，`priv=1`（内核态）、`scause=8`（用户态环境调用），`sepc` 保存 `ecall` 地址。执行 `sret` 后，`priv` 回到 `0`，`pc=0x8000ac` 指向下一条用户指令，`a0=0` 是内核返回值。*

QEMU 的 TCG 翻译在 `target/riscv/insn_trans/trans_privileged.c.inc` 将 `ecall` 转成触发异常的操作，将 `sret` 转成对 `helper_sret` 的调用。运行时，图中左侧先停在 `cpu_helper.c:1781` 的 `riscv_cpu_do_interrupt`。QEMU 将用户 PC 保存到 `sepc`，设置 `scause` 和 `sstatus`，然后切到 S 态并跳到 `stvec` 指定的入口。uCore 完成调用后把返回地址推进 4 字节，左侧第二次停在 `op_helper.c:269` 的 `helper_sret`。该函数按 `sstatus.SPP` 恢复特权级，并将 `sepc` 作为返回 PC。 [翻译阶段的断点与源码位置](资料/A-系统调用与异常返回.md) · [早期双 GDB 调试记录](evidence/A-lab5/dual-gdb.json)

---

## 四、B · 内核启动、ELF 装载与首次进入 U 态（刘华彬，2411238）

实现基于 `b09448e`，规格见 [B-spec.md](资料/B-spec.md)，提示词见 [prompt.md](prompt.md)。

### 4.1 启动、切换与首次入 U 态

`proc_init` 以 PID 0 的 `idleproc` 包装启动栈，并创建 PID 1 的 `initproc`。`init_main` 创建 PID 2 的 `user_main` 后循环调用 C 实现的 `do_wait(0, NULL)` 等待子进程退出。Lab 4 的 `schedule`、`proc_run` 和 `switch_to` 负责选择及切换线程。首次运行经 `forkret → forkrets → sret` 进入 S 态的 `kernel_thread_entry`，汇编入口先将活跃栈移到初始 Trap frame 下方，再启用中断，防止普通函数调用或中断覆盖首次进入 U 态要复用的帧。

`kernel_execve` 装载成功后关中断并跳至 `forkrets`。此时 Trap frame 中 `SPP = 0`、`SPIE = 1`、`SUM = 1`，`epc` 和 `sp` 分别指向 ELF 入口与新用户栈顶 `USTACKTOP`，执行 `sret` 即切入 U 态。

已有用户进程调用 `exec(name, len, binary, size)` 时，用户库的 `sys_exec` 将名称地址、名称长度、ELF 地址和字节数分别放入 `a1` 到 `a4`，再执行 `ecall`。内核的 `sys_exec` 将请求交给 `do_execve`。成功后 PID 保持原值，`sret` 从新 ELF 的入口继续。失败时原程序从 `ecall` 的下一条指令继续，`a0` 带回负错误码。 [用户库 exec](../code/user/libs/ulib.c) · [用户库 sys_exec](../code/user/libs/syscall.c)

### 4.2 ELF 装载、权限隔离与失败清理

`do_execve` 校验名称和 ELF 缓冲区（要求合法且可读的 VMA 及有效用户页表项）并保存进程名。`load_icode` 校验 RV64 小端 `ET_EXEC` 文件头、程序头边界、段不重叠和可执行入口，建立独立 Sv39 根页表与 VMA，按 `PT_LOAD` 权限映射代码及数据页。每个新页先清零再复制与文件段相交的字节，从而自然完成 BSS 清零与页内余量清零；用户栈最低一页保留为未映射保护页。

装载过程中保留旧地址空间以便读取用户态传入的 ELF，所有段与栈就绪后才切换 `satp`、刷新 TLB 与指令缓存（`fence.i`），并在旧 `mm` 的引用计数归零时回收原映像；若装载失败仅回收临时构造的新 `mm`，原进程映像保持完好。用户程序全部退出后，`init_main` 核对 `nr_process == 2`、可用物理页加 SLOB arena 页总量以及 SLOB 已分配小对象字节数。

### 4.3 用户程序何时被预先加载到内存中？与常见 OS 的区别与原因

该过程分为三个阶段：
1. **构建阶段（链接进内核）**：`Makefile` 先按 `tools/user.ld` 将 `user/*.c` 与用户库链接为独立用户 ELF（`obj/__user_*.out`），再通过 `ld --format=binary` 把这些 ELF 字节流直接嵌入内核镜像，生成 `_binary_obj___user_*_out_start` 与 `_size` 符号。
2. **启动阶段（内核镜像进物理内存）**：QEMU 与 OpenSBI 将包含上述二进制数据的 `ucore.img` 载入物理内存 `0x80200000` 附近。此时用户 ELF 的原始字节在内核数据段中，用户地址空间在运行阶段建立。
3. **运行阶段（按进程装入用户地址空间）**：`user_main` 依据链接符号选中目标程序并调用 `kernel_execve → do_execve → load_icode`，才真正解析 ELF 程序头、分配用户物理页、复制代码与数据段、清零 BSS、建立用户栈并切换 `satp` 执行。

**与常见操作系统的区别及原因**：现代通用操作系统（如 Linux）在 `execve` 时通过虚拟文件系统（VFS）与块设备驱动从磁盘打开可执行文件，仅建立文件映射 VMA，随后借助**按需调页（Demand Paging）**在首次访存缺页时按页从磁盘读入并支持动态链接器装载共享库。Lab 5 尚未引入文件系统（Lab 8）与磁盘换页机制，将样例程序直接链入内核镜像并在 `load_icode` 时一次性分配映射，既剥离了存储栈复杂度，又完整保留了 ELF 解析、独立页表隔离和特权级切换等核心机理。

### 4.4 联调合入后的正式运行取证

分别构建 `hello` 和 `testbss`，用 QEMU 运行并在 GDB 中停在内核监控器 `kmonitor`，保留此前的串口输出。另一次运行在 `hello` 的用户入口暂停，检查特权级和寄存器。 [hello 日志](evidence/C-lab5/qemu-hello.log) · [testbss 日志](evidence/C-lab5/qemu-testbss.log) · [首次进入用户态记录](evidence/C-lab5/gdb-first-user.log)

![合入 C 后正式运行 hello 的 QEMU 串口输出](images/B-01a-hello.png)

*图 2　QEMU 实际运行 `hello`。PID 2 输出 `hello pass.`，退出后 `init_main` 完成回收并输出 `init check memory pass.`。*

![合入 C 后正式运行 testbss 的 QEMU 串口输出](images/B-01b-testbss.png)

*图 3　QEMU 实际运行 `testbss`。4 MiB BSS 清零与读写校验通过后，越界写入 `0x00c02000` 触发用户态存储缺页（`cause=0xf`）。内核终止进程，`init_main` 的回收检查通过。*

![GDB 停在首个用户程序入口 0x800020 的现场](images/B-02-gdb.png)

*图 4　GDB 硬件断点命中 `hello` 的用户入口 `0x800020`。`priv=0` 确认 CPU 已进入用户态，`sp=0x80000000` 指向用户栈顶，`satp` 指向 Sv39 用户页表，`sscratch` 保存内核栈顶。*

`make build-exectest` 后运行 `make qemu`，验证用户库的 `exec` 能拒绝非法地址和畸形 ELF，且原程序可以继续。传入合法 ELF 时，子进程从新入口执行，检查 BSS 已清零，并用退出码把自己的 PID 交回父进程。父进程确认该 PID 和 `fork` 返回的一致。 [exec 测试源码](../code/user/exectest.c) · [串口日志](evidence/extensions/qemu-exectest.log)

---

## 五、C · 进程复制、控制与等待回收（柯云超，2413575）

实现基于 `4dddef2`，涉及 [pmm.c](../code/kern/mm/pmm.c)、[vmm.c](../code/kern/mm/vmm.c) 与 [proc.c](../code/kern/process/proc.c)，所负责位置已保留 `lab5` 注释并将全部 `YOUR CODE` 替换为学号 `2413575`。详细接口约定见 [C-spec.md](资料/C-spec.md)，实现与调试细节见 [C-进程复制与回收.md](资料/C-进程复制与回收.md)，提示词见 [prompt.md](prompt.md)。

### 5.1 模块三：进程复制与页表处理

模块三由四层协作完成从父进程到子进程的地址空间与执行现场复制，同时兼顾内核线程和共享地址空间线程：

1. **`copy_range(to, from, start, end, share)`**（`kern/mm/pmm.c`）：
   - 按页遍历对齐的合法用户区间 `[start, end)`；若 `get_pte(from, start, 0)` 返回 `NULL`，说明整个 2 MiB L0 页表未分配，直接按 `PTSIZE` 步进跳过；若 `*ptep & PTE_V` 为 0（如用户栈底保护页），跳过不分配，子进程自动保留保护页。
   - 普通 `fork` 传入 `share = 1`。`page_insert` 让子进程的页表指向同一物理页，并增加该页的引用数。原本可写的页在子页表中清除 `PTE_W`，并设置软件标记 `PTE_COW`。已有 COW 标记的页在再次 `fork` 时传递该标记。原本只读的代码页和常量页继续按原权限共享。
   - 同步核对了同文件 Lab 4 的 `get_pte`、`get_page`、`page_insert`、`page_remove`、`unmap_range` 与 `exit_range`：`page_insert` 先增新页引用再处理旧映射并按地址 `sfence.vma`，`exit_range` 扫描整张页目录避免误释放多 VMA 共用的中间页表。
2. **`dup_mmap(to, from)`**（`kern/mm/vmm.c`）：
   - 沿 `from->mmap_list` 遍历每个 VMA，创建相同起止地址和权限的新 `nvma`。先用 `insert_vma_struct(to, nvma)` 登记该区域，再用 `copy_range()` 建立子页表的共享映射。内存不足时，`exit_mmap(to)` 可以按已登记的区域撤销已建立的映射，释放子页表并减少共享页的引用数。
3. **`copy_mm(clone_flags, proc)`**（`kern/process/proc.c`）：
   - **内核线程（`oldmm == NULL`）**：直接返回 0，保持 `proc->mm = NULL` 和 `proc->pgdir = boot_pgdir_pa`。
   - **共享地址空间（`clone_flags & CLONE_VM`）**：复用 `oldmm`，直接进入 `good_mm` 递增 `mm_count` 并设置 `proc->mm/pgdir`。
   - **普通用户 `fork`**：依次执行 `mm_create`、`setup_pgdir`，在 `lock_mm(oldmm)` 互斥保护下调用 `dup_mmap(mm, oldmm)`。仅在全部成功后才调用 `mm_count_inc(mm)`；任一步失败按 `exit_mmap → put_pgdir → mm_destroy` 严格逆序释放（此时 `mm_count == 0` 满足释放断言）。
4. **`copy_thread` 与 `do_fork`**（`kern/process/proc.c`）：
   - 核对前置 `copy_thread()`：将父进程 `tf` 拷贝到子进程 8 KiB 内核栈顶部，置 `proc->tf->gpr.a0 = 0` 使子进程从 `fork()` 返回 0，`proc->tf->gpr.sp = esp ? esp : stack_top` 兼容用户栈与内核栈，`context.ra = forkret`、`context.sp = (uintptr_t)proc->tf`。
   - `do_fork()` 先检查进程数上限，再准备 PCB、进程名、内核栈、地址空间和寄存器现场。关中断后再次检查进程数上限。确认所有可能失败的步骤都已经完成后，`cow_protect_mmap` 才把父进程的可写用户页设为只读 COW，并刷新 TLB（CPU 缓存的地址转换和权限）。随后分配 PID、登记父子关系，最后用 `wakeup_proc` 让子进程可运行。创建如果失败，父页表保持原样，已经为子进程分配的资源按逆序释放。

### 5.2 模块二 `do_wait` 与模块四 `do_exit` / `do_yield` / `do_kill`

- **`do_exit(error_code)`**：
  - 禁止 `idleproc` 和 `initproc` 退出。若当前进程持有用户 `mm`，先关中断将 `current->mm = NULL`、`current->pgdir = boot_pgdir_pa`，并显式按 Sv39 格式写入 `satp` 与 `flush_tlb()`；再递减 `mm_count`，仅在最后一个共享者退出（归零）时执行 `exit_mmap → put_pgdir → mm_destroy`。
  - 在 `local_intr_save` 临界区内将 `current->state` 置为 `PROC_ZOMBIE`、记录 `exit_code`；若父进程正处于 `WT_CHILD` 则调用 `wakeup_proc(parent)`；遍历 `current->cptr` 将全部子进程逐个头插过继到 `initproc->cptr` 并维护 `parent`/`yptr`/`optr` 双向兄弟链（若过继的孤儿本身已是 `PROC_ZOMBIE` 且 `initproc` 在等待则立刻唤醒 `initproc`）；最后调用 `schedule()` 永不返回。
- **`do_wait(pid, code_store)`**：
  - 当 `code_store != NULL` 时，通过 `user_write_range()` 检查目标地址是否位于允许写入的用户区间，并逐页检查有效映射。页表项可以是可写页或暂时只读的 COW 页。非法地址、原本只读的页和栈底保护页返回 `-E_INVAL`。
  - 在关中断期间查找目标。指定 PID 时用 `find_proc(pid)` 并核对父子关系。PID 为 0 时遍历 `current->cptr` 链表。如果子进程还活着，父进程在同一关中断区间设为 `PROC_SLEEPING` 和 `WT_CHILD`，再调用 `schedule()`。这样，唤醒通知不会落在父进程查完状态、尚未入睡的间隙。
  - 从 `schedule()` 醒来后，若检测到 `PF_EXITING`，调用 `do_exit(-E_KILLED)`。例如，`waitkill` 中正在等待的父进程会在被唤醒后退出。其余情况重新扫描子进程。找到僵尸子进程后，内核在关中断期间重新检查退出码地址，必要时拆分 COW 页，再写入退出码并从进程表摘除子进程。准备写回时如果内存不足，保留退出记录，父进程可以重试。成功后释放内核栈和 PCB，返回 0。无匹配子进程时返回 `-E_BAD_PROC`。
- **`do_yield()` 与 `do_kill(pid)`**：
  - `do_yield()` 置 `current->need_resched = 1` 返回 0，由外层 `trap()` 在返回用户态边界调用 `schedule()`。
  - `do_kill(pid)` 在关中断临界区内查找目标：不存在或目标为 `idleproc`/`initproc` 返回 `-E_INVAL`；若尚未置位 `PF_EXITING`，置位并在 `proc->wait_state & WT_INTERRUPTED` 时立即 `wakeup_proc(proc)` 返回 0；若已处于退出中则返回 `-E_KILLED`。目标进程随后在 `trap()` 返回用户态边界或从可中断睡眠醒来时进入 `do_exit(-E_KILLED)`。

### 5.3 关键机制解析：退出时释放的资源 vs 父进程 `wait` 时才能回收的资源

进程销毁必须分成 `do_exit()` 与 `do_wait()` 两个阶段完成，而不能在 `do_exit()` 中一次性释放全部资源：

1. **退出时（`do_exit`）释放的资源**：先把 `satp` 和 `current->pgdir` 切回内核根页表 `boot_pgdir_pa`。当 `mm` 的最后一个使用者退出后，用 `unmap_range` 撤销用户数据、代码、栈的映射，再用 `exit_range`、`put_pgdir` 和 `mm_destroy` 回收页表、VMA 和 `mm_struct`。物理页在最后一个映射撤销时才归还，所以仍被其他进程共享的页可以继续使用。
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
| GDB 生命周期跟踪 | 实时观察 `exit` 中父子页表、子进程的 `fork` 返回值、僵尸态及父进程回收 | 父子 `pgdir` 不同，子进程的 `a0=0`。进入 `PROC_ZOMBIE` 时 `mm=0` 且仍有内核栈。父进程 `do_wait` 成功后读回 `0xfffefc7c` | [gdb-c-lifecycle.log](evidence/C-lab5/gdb-c-lifecycle.log) |

![GDB 跟踪 exit 进程复制、僵尸态与父进程回收全过程](images/C-03-gdb-lifecycle.png)

*图 5　`exit` 的 GDB 生命周期现场。`do_fork` 返回子进程 PID 3，父子 `pgdir` 不同，子进程保存的 `a0=0`。子进程在 `do_exit` 中进入 `PROC_ZOMBIE`，此时 `mm` 已清空，内核栈仍在。父进程 `do_wait` 返回 0，子进程从父进程的子链表摘除，用户栈中的退出码为 `0xfffefc7c`。*

---

## 六、全组集成验收与 `make grade` 评分结果

三部分代码合入后，在 `code/` 目录执行正式 `make grade`，`tools/inject.py` 自动注入 `test_lab5_process_create()`、`test_lab5_syscall()` 与 `test_lab5_process_control()`，并串行运行全部 13 组官方测试程序：

```bash
cd code
make clean && make grade
```

13 组官方用例及 3 项教师注入单元测试通过。评分脚本记录 `Total Score: 130/130`。 [完整评分日志](evidence/C-lab5/make-grade.log)

包含 COW 与用户态 `exec` 的代码通过了同一评分脚本，得分 **130/130**。该次验证使用 QEMU 7.0.0 的指令计时模式，避免 `forktest` 中多个子进程逐字符输出时交错影响文本匹配。除 `divzero.c` 使用 GCC 11.4 生成硬件除法指令外，其余文件使用 GCC 15.1。 [评分日志](evidence/extensions/grade.log)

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
| `mm_struct`、`vma_struct`、Sv39 三级页表、`PTE_U/R/W/X`、栈底保护页 | 进程独立虚拟地址空间与硬件页保护 | VMA 记录虚拟区间和允许的访问，页表项决定硬件此时允许的读、写、执行和特权级。栈底留空页用于捕获栈溢出。加载 ELF 时分配程序段和栈所需的物理页，普通 `fork` 可以共享这些页。 |
| `Makefile` 嵌入 ELF、用户库 `exec`、`do_execve` 与 `load_icode` | 可执行文件装载与进程映像替换 | `exec` 保留 PID，替换地址空间并设置新入口与用户栈。首次启动从内核镜像读取 ELF，用户态 `exec` 从调用者提供的内存缓冲区读取 ELF。 |
| `do_fork` → `copy_mm` → `dup_mmap` → `copy_range` + `copy_thread` | 进程派生（`fork`）与父子进程隔离 | 父进程得到子 PID，子进程得到 0。父子各有页表，初始共享物理页。写入仍在共享的页时，内核只为写入方复制该页。 |
| `PROC_UNINIT/RUNNABLE/SLEEPING/ZOMBIE`、`do_exit`、`do_wait`、`initproc` 过继 | 进程五态/多态模型、僵尸进程与孤儿进程回收 | 精确体现了“退出时释放用户态资源、等待时由父进程回收内核栈与 PCB”的所有权边界，并通过 `init` 领养孤儿避免僵尸泄漏。差异在于 `PROC_RUNNABLE` 同时涵盖就绪态与运行态（靠 `current` 区分）。 |
| `do_kill` 置 `PF_EXITING` + 唤醒 `WT_INTERRUPTED` + `trap()` 返回边界退出 | 异步进程终止与延迟信号递送 | 避免强行在目标正持有内核锁或修改全局数据结构时直接销毁目标，改为标记退出意图并在安全边界（用户返回点或可中断睡眠点）由目标自行执行 `do_exit`。 |
| `local_intr_save` 保护 `do_wait` 查表与入睡、`lock_mm` 保护 `dup_mmap` | 临界区同步与 Lost Wakeup 防护 | 在单核无内核抢占环境下通过关中断实现原子检查与阻塞，防止唤醒信号在入睡前丢失。 |

### 8.2 OS 原理中重要但本实验尚未覆盖的知识点

1. **基于文件系统的按需调页（Demand Paging）、页面置换与内存映射文件（`mmap`）**：本实验没有文件系统和交换区，ELF 静态链入内核且一次性装入全部物理页，未涉及缺页从磁盘按需读入、LRU/Clock 页面置换与文件页缓存（Page Cache）。
2. **动态链接、位置无关代码（PIC/PIE）与地址空间随机化（ASLR）**：所有用户程序均为固定基址 `0x800000` 的静态 `ET_EXEC`，不含 `.got`/`.plt` 运行时重定位、共享库（`.so`）跨进程物理页复用以及防攻击的 ASLR。
3. **多核 SMP 并行调度与细粒度锁机制**：本实验运行在单核（HART 0）且内核不可抢占，仅依赖关中断与简单自旋/让出锁；真实多核系统需要每核运行队列、核间中断（IPI）远程 TLB 刷新（TLB Shootdown）、RCU、读写锁以及避免优先级反转的睡眠互斥锁。
4. **完整调度策略与优先级/公平调度**：本实验采用简单轮询（Round-Robin）扫描 `proc_list`，未覆盖多级反馈队列（MLFQ）、完全公平调度（CFS/EEVDF）、实时调度（EDF/FIFO）与进程亲和性。
5. **完整 POSIX 信号、进程组/会话、IPC 与安全权限模型**：本实验仅用单个 `PF_EXITING` 位模拟终止信号，没有用户自定义信号处理函数（Signal Handler）、信号掩码、管道/共享内存/消息队列/套接字等进程间通信（IPC），也缺少 UID/GID、能力集（Capabilities）与命名空间隔离。

---

## 九、扩展练习：写时复制（刘华彬，2411238）

普通 `fork` 给子进程建立自己的页表，父子页表暂时指向同一张物理页。对原本允许写入的页，两边去掉写权限并设置 `PTE_COW`，用来标记它们只是暂时只读。只读代码和常量页保留原权限。子进程所需的资源全部分配成功后，才更新父页表并刷新地址转换缓存。

进程第一次向 COW 页写入时，CPU 报告写缺页。内核同时检查该虚拟内存区域是否允许写入，以及页表项是否带有 COW 标记。处理成功后保留原 `epc`，让 `sret` 回去重试同一条写指令。内核替用户写入时也要遵守这条规则，例如 `waitpid` 先准备退出码所在的页，确认可以写入后才回收子进程。

| 页面当前状态 | 发生的操作 | 处理结果 |
| --- | --- | --- |
| 可写页 | `fork` 成功 | 父子共享物理页，双方页表项暂时只读并设置 COW 标记 |
| 仍有多个映射的 COW 页 | 任一进程写入 | 分配新页、复制内容，只让写入方改用新页并恢复写权限 |
| 只剩一个映射的 COW 页 | 剩余进程写入 | 沿用原物理页，恢复写权限并清除 COW 标记 |
| 原本只读的页或未映射的保护页 | 用户程序写入 | 按非法访存处理 |
| 仍有多个映射的 COW 页 | 写入时分配新页失败 | 保留原映射和引用数，未修复的用户写缺页进入异常退出路径 |
| 进程持有共享页 | 退出或 `exec` 释放旧映像 | 撤销映射并减少引用数，最后一个映射撤销时归还物理页 |

Linux 的 Dirty COW 说明，写权限检查与实际更新的页表项如果因并发而不一致，原本只读的映射也可能被写入。本实验在单核上让权限检查、页表更新和内核写回在同一关中断区间内完成。测试检查了原只读页权限和父子进程的数据隔离。 [NVD 漏洞说明](https://nvd.nist.gov/vuln/detail/cve-2016-5195)

运行 `make build-cowtest` 和 `make qemu` 可复现用户态用例。用 `make debug` 启动时，可按 [GDB 检查脚本](../code/tools/cowtest.gdb) 中的命令查看页表。

![cowtest 的实际 QEMU 输出与 GDB 页表检查](images/COW-01-gdb.png)

*图 6　`cowtest` 的 QEMU 和 GDB 现场。`fork` 后父子共享物理页号（PPN）`0x804d8`，写权限 `W=0`、`COW=1`。父进程首次写入该页后，PPN 变为 `0x805e9`，`W=1`、`COW=0`。只剩一个映射时，另一处写入沿用原页 `0x804d7`。`waitpid` 写回退出码时，也为父进程的写入目标换到新页。串口最终输出 `cowtest pass.` 和 `init check memory pass.`。*

| 验证项 | 观察结果 |
| --- | --- |
| 父子写入隔离与只读保护 | 父、子、孙进程对同一虚拟地址写入不同的值，分别读回各自的值。原本只读的页拒绝用户写指令和 `waitpid` 写入。程序输出 `cowtest pass.` 和 `init check memory pass.`。 [串口日志](evidence/extensions/qemu-cowtest.log) |
| 页表与退出码写回 | `fork` 后父子指向同一物理页且均为只读。写共享页会更换物理页号，只剩一个映射时则沿用原页。内核写回共享页上的退出码时，先为父进程复制该页。 [GDB 页表记录](evidence/extensions/gdb-cowtest.log) |
| 页分配失败 | 建立子进程映射中途失败后，父页表项、物理页引用数和可用页数保持原值。写缺页时如果分配失败，原映射及其引用数也保持原值。 [GDB 分配失败记录](evidence/extensions/gdb-allocation-failure.log) |
