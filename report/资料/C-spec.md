# C · 进程复制、等待与进程控制接口规格

柯云超，2413575。分支：`lab5`。基线：`4dddef2`。日期：2026-12-05。

源码路径相对于仓库根目录下的 `code/`。详细设计与调试记录见 [C-进程复制与回收.md](C-进程复制与回收.md)，提示词记录见 [prompt.md](../prompt.md)。

## 1. 接口约定总表

| 函数 | 源码位置 | 输入与前置条件 | 输出、状态转换与失败语义 |
| --- | --- | --- | --- |
| `copy_range(to, from, start, end, share)` | `kern/mm/pmm.c` | `start/end` 按 `PGSIZE` 对齐且满足 `USER_ACCESS(start, end)` | 遍历 `[start, end)`：源 L0 页表缺失时按 `PTSIZE` 跳过；有效页按 `(*ptep & PTE_USER)` 保留 `R/W/X/U/V` 权限。`share==0` 时分配新物理页、整页复制并 `page_insert`，若 `page_insert` 失败立即释放新页并返回错误码；若复制了可执行页在返回前执行 `fence.i`。未映射页（如栈底保护页）跳过不分配。`share!=0` 时共享物理页并递增引用计数。 |
| `dup_mmap(to, from)` | `kern/mm/vmm.c` | `to`、`from` 均非空，调用方已持有 `from->mm_lock` | 沿 `from->mmap_list` 遍历每个 VMA，创建相同区间与权限的 `nvma`。**先**调用 `insert_vma_struct(to, nvma)` 挂入目标 `mm`，**再**调用 `copy_range(..., share=0)`，保证任一页 OOM 失败时上层 `exit_mmap(to)` 能扫描到已部分映射的 VMA 并零泄漏回收。 |
| `copy_mm(clone_flags, proc)` | `kern/process/proc.c` | `proc` 为新建 PCB，已分配内核栈 | `current->mm == NULL`（内核线程）直接返回 0 并沿用 `boot_pgdir_pa`；`clone_flags & CLONE_VM` 时共享 `oldmm` 并递增 `mm_count`；普通用户 fork 创建新 `mm` 与根页表，在 `lock_mm(oldmm)` 保护下执行 `dup_mmap`。成功后再 `mm_count_inc(mm)` 并更新 `proc->mm/pgdir`；失败按 `exit_mmap → put_pgdir → mm_destroy` 逆序回滚并返回负错误码。 |
| `copy_thread(proc, esp, tf)` | `kern/process/proc.c` | 复用并核对前置实现；`proc->kstack` 已分配 | 在新内核栈顶预留 `sizeof(struct trapframe)` 并复制 `*tf`；置 `proc->tf->gpr.a0 = 0`，`proc->tf->gpr.sp = esp ? esp : stack_top`；置 `context.ra = forkret`、`context.sp = (uintptr_t)proc->tf`。 |
| `do_fork(clone_flags, stack, tf)` | `kern/process/proc.c` | `current->wait_state == 0` | 校验 `nr_process < MAX_PROCESS`，依次执行 `alloc_proc`、`set_proc_name`、`setup_kstack`、`copy_mm`、`copy_thread`；在关中断临界区内复检容量上限、分配 PID、调用 `hash_proc` 与 `set_links`；随后 `wakeup_proc(proc)` 并返回子进程 PID。任一步失败按 `mm → kstack → PCB` 严格逆序回收，返回 `-E_NO_FREE_PROC` 或 `-E_NO_MEM`。 |
| `do_wait(pid, code_store)` | `kern/process/proc.c` | `pid == 0` 等任意子进程，`pid != 0` 等指定子进程；`code_store` 可为空 | `code_store != NULL` 时通过 `user_writable_range()` 校验 VMA 可写性、栈保护页与硬件 PTE `PTE_V\|PTE_U\|PTE_W`，非法返回 `-E_INVAL`。在关中断临界区内查找目标子进程：若为 `PROC_ZOMBIE` 则记录 `exit_code`、执行 `unhash_proc` 与 `remove_links`，开中断后用 `memcpy` 写回 `*code_store`，释放 `kstack` 与 PCB 并返回 0；若存在存活子进程则置 `PROC_SLEEPING` 与 `WT_CHILD` 并 `schedule()`，醒来若带 `PF_EXITING` 立即 `do_exit(-E_KILLED)`；若无匹配子进程返回 `-E_BAD_PROC`。 |
| `do_exit(error_code)` | `kern/process/proc.c` | 禁止 `idleproc` / `initproc` 调用（触发 panic） | 若持有 `mm`，先关中断将 `current->mm` 清空、`current->pgdir` 切回 `boot_pgdir_pa` 并写 Sv39 `satp` 与 `flush_tlb()`；再递减 `mm_count`，归零时执行 `exit_mmap → put_pgdir → mm_destroy`。随后在关中断临界区内设 `PROC_ZOMBIE`、记录 `exit_code`，若父进程处于 `WT_CHILD` 则唤醒之，将全部子进程过继到 `initproc->cptr`（遇僵尸孤儿且 `initproc` 在等则唤醒），最后调用 `schedule()` 永不返回。 |
| `do_yield()` | `kern/process/proc.c` | 当前进程在内核路径中调用 | 置 `current->need_resched = 1` 并返回 0；由外层 `trap()` 在返回用户态边界触发 `schedule()`。 |
| `do_kill(pid)` | `kern/process/proc.c` | 任意整型 PID | 在关中断临界区内按 `find_proc(pid)` 查找：未找到或目标为 `idleproc`/`initproc` 返回 `-E_INVAL`；若目标尚未带 `PF_EXITING`，置位 `PF_EXITING`，若 `wait_state & WT_INTERRUPTED` 则立刻 `wakeup_proc(proc)` 并返回 0；若已带 `PF_EXITING` 返回 `-E_KILLED`。 |

## 2. 前置 Lab 4 页表与跨模块契约核对

- **与 A 对接（`trap.c` / `syscall.c`）**：
  - `sys_fork` 传入 `do_fork(0, current->tf->gpr.sp, current->tf)`，`exception_handler` 已在调用 `syscall()` 前将 `tf->epc += 4`，因此父子进程返回后均从 `ecall` 下一条指令继续执行。
  - `trap()` 在用户态返回边界依次检查 `current->flags & PF_EXITING`（调用 `do_exit(-E_KILLED)`）与 `current->need_resched`（调用 `schedule()`），与 `do_kill` 和 `do_yield` 形成闭环。
- **与 B 对接（`proc_init` / `init_main` / `load_icode`）**：
  - `alloc_proc` 已将 `state=PROC_UNINIT`、`pid=-1`、`pgdir=boot_pgdir_pa` 及 `parent/cptr/yptr/optr/wait_state/flags/exit_code` 清零，满足 `do_fork` 与 `set_links` 的初值要求。
  - `init_main` 持续调用 `do_wait(0, NULL)` 直到返回 `-E_BAD_PROC`，再核对 `nr_process == 2`、`nr_free_pages() + kmalloc_arena_pages()` 与 `kallocated()`；这要求 C 的所有正常回收与失败回滚都保持物理页与 SLOB 堆严格零泄漏。
  - 核对 `pmm.c` 中的 `get_pte`、`get_page`、`page_insert`、`page_remove`、`unmap_range`、`exit_range`：`page_insert` 先增新页引用再处理旧映射并刷 TLB；`exit_range` 扫描整页目录避免误删多 VMA 共用中间表，与 `copy_range` 配合无误。

## 3. 验证清单

| 类别 | 用例 / 探针 | 验证目标 | 证据文件 |
| --- | --- | --- | --- |
| 官方全套评分 | `make grade`（13 组用户用例 + 3 项教师注入内核测试） | 全组集成后 130/130 满分通过 | [make-grade.log](../evidence/C-lab5/make-grade.log) |
| 核心单测 | `exit`、`badarg`、`yield`、`spin`、`forktest` | 32 子进程并发 fork、退出码传回、非法 wait 指针/PID、让出与 kill 终止回收 | `report/evidence/C-lab5/qemu-*.log` |
| 扩展测试 | `forktree`、`waitkill` | 4 层 31 节点进程树孤儿过继、阻塞 `waitpid` 被 kill 唤醒并退出 | [qemu-forktree.log](../evidence/C-lab5/qemu-forktree.log)、[qemu-waitkill.log](../evidence/C-lab5/qemu-waitkill.log) |
| 边界与故障注入 | 临时副本 C 深度探针（8 项） | `CLONE_VM` 引用计数、7 档剩余页预算 OOM 回滚零泄漏、只读/保护页 `code_store` 拒绝、idle/init 防 kill、僵尸孤儿过继 | [c-probe.log](../evidence/C-lab5/c-probe.log) |
| GDB 实测 | `exit` 生命周期跟踪、`hello` 首次入 U 态 | 独立根页表、`a0=0`、`PROC_ZOMBIE` 态 `mm=0` 与 `kstack` 存活、`do_wait` 写回退出码 | [gdb-c-lifecycle.log](../evidence/C-lab5/gdb-c-lifecycle.log)、[gdb-first-user.log](../evidence/C-lab5/gdb-first-user.log) |
