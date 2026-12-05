# C · 进程复制、等待与生命周期回收实现与验证

柯云超，2413575。分支：`lab5`，起点提交：`4dddef2`，日期：2026-12-05。

接口规格见 [C-spec.md](C-spec.md)，提示词与执行摘要见 [prompt.md](../prompt.md)，原始日志归档于 [evidence/C-lab5](../evidence/C-lab5/)。

## 1. 模块职责与数据流

C 负责打通 Lab 5 的后半段进程生命周期：从已有进程复制出独立子进程（模块三），到进程主动让出、被终止或正常退出（模块四），再到父进程或 `initproc` 阻塞等待并最终释放残余内核资源（模块二 `do_wait`）。

```text
fork() -> sys_fork -> do_fork
                        ├── alloc_proc / setup_kstack
                        ├── copy_mm ──(CLONE_VM)──> 共享 oldmm，mm_count++
                        │          └──(普通 fork)──> mm_create -> setup_pgdir -> dup_mmap -> copy_range
                        ├── copy_thread (子进程 tf->gpr.a0 = 0, sp = stack, context.ra = forkret)
                        └── 关中断: get_pid -> hash_proc -> set_links -> wakeup_proc -> 返回子 PID

exit()/kill() -> do_exit
                   ├── 切回 boot_pgdir_pa (Sv39 satp + sfence.vma)，mm_count 归零时 exit_mmap/put_pgdir/mm_destroy
                   ├── 关中断: state = PROC_ZOMBIE, exit_code = error_code
                   ├── 若 parent->wait_state == WT_CHILD 则 wakeup_proc(parent)
                   ├── 将全部子进程 (cptr/optr/yptr) 过继给 initproc；若遇僵尸孤儿则唤醒 initproc
                   └── schedule() (永不返回)

wait()/waitpid() -> do_wait
                      ├── 校验 code_store (user_writable_range: VMA + 保护页 + 硬件 PTE_V|U|W)
                      ├── 关中断查子进程: 命中 PROC_ZOMBIE -> unhash_proc + remove_links -> 写回 exit_code -> put_kstack + kfree(proc)
                      ├── 仅有存活子进程 -> PROC_SLEEPING + WT_CHILD -> schedule()；若带 PF_EXITING 则 do_exit(-E_KILLED)
                      └── 无子进程 -> 返回 -E_BAD_PROC
```

## 2. 核心设计要点

### 2.1 页表复制与 OOM 零泄漏回滚

1. **权限保留与栈底保护页**：`copy_range()` 在 Sv39 下读取 `*ptep & PTE_USER`，完整保留源页的 `PTE_R | PTE_W | PTE_X | PTE_U | PTE_V`（避免丢失 RISC-V 必需的读/执行权限位）。当 `get_pte(from, start, 0)` 返回 `NULL` 时直接跳过整个 `PTSIZE`（2 MiB）；当 `*ptep & PTE_V` 为 0（例如 B 在 `load_icode` 中保留的用户栈底保护页）时直接跳过，子进程自动保留同样的未映射保护页。复制可执行页后执行 `fence.i` 保证指令缓存一致性。
2. **先挂 VMA 再复制页的回滚顺序**：`dup_mmap()` 先执行 `insert_vma_struct(to, nvma)` 再执行 `copy_range()`。若 `copy_range()` 在某个 VMA 内部复制若干页后因物理内存不足返回 `-E_NO_MEM`，`copy_range()` 会立刻 `free_page(npage)` 归还刚刚分配但未能插入的页；随后 `copy_mm()` 进入 `bad_dup_cleanup_mmap`，`exit_mmap(mm)` 沿 `to->mmap_list` 遍历包括当前部分映射 VMA 在内的全部区间，将其数据页和已建中间页表页全部释放，再 `put_pgdir(mm)` 和 `mm_destroy(mm)`。因为 `mm_count_inc(mm)` 放在 `good_mm` 成功路径之后，回滚时 `mm_count(mm) == 0`，严格满足 `exit_mmap` 与 `mm_destroy` 的断言。
3. **`copy_mm` 三分支**：内核线程（`oldmm == NULL`）保持 `mm = NULL` 与 `boot_pgdir_pa`；带 `CLONE_VM` 标志的共享线程只递增 `mm_count` 并复用 `oldmm`；普通用户 `fork` 在 `lock_mm(oldmm)` 保护下执行深拷贝。`do_fork()` 在关中断临界区内复检 `nr_process < MAX_PROCESS`，再统一执行 `get_pid`、`hash_proc`、`set_links`，防止临界区外出现半初始化的 PCB。

### 2.2 `do_wait` 与 `do_exit` 的两阶段资源回收

进程结束时的资源释放被刻意拆为两个阶段，这是操作系统内核设计的必然要求：

| 回收阶段 | 执行者 | 释放的资源 | 原因说明 |
| --- | --- | --- | --- |
| **阶段一：`do_exit()`** | 即将退出的进程自身 | 用户态物理数据页（`unmap_range`）、各级用户页表页（`exit_range`）、根页表页（`put_pgdir`）、所有 `vma_struct` 与 `mm_struct`（`mm_destroy`） | 这些均属于用户地址空间；在切回内核共享根页表 `boot_pgdir_pa` 后，内核执行流不再依赖用户映射，因此可立即释放大部分内存（共享 `mm` 仅在最后一个引用者退出时释放）。 |
| **阶段二：`do_wait()`** | 父进程（或接管孤儿后的 `initproc`） | 进程哈希表与进程树节点（`unhash_proc`/`remove_links`）、2 页内核栈（`put_kstack`）、PCB 本身（`kfree(proc)`） | 子进程在执行 `do_exit()` 和最后一次 `schedule() → proc_run() → switch_to()` 离开 CPU 的瞬间，仍在使用自己的内核栈保存函数调用帧，并需要借助 PCB 里的 `context` 和 `exit_code` 完成上下文切换与退出状态传递。进程不能“站在梯子上把梯子拆掉”，只能先转为 `PROC_ZOMBIE`，待完全切走后由父进程在 `do_wait()` 中安全回收。 |

### 2.3 同步、中断与安全防御细节

- **消除 `do_wait` 的 Lost Wakeup**：从查找子进程状态到将自身置为 `PROC_SLEEPING`、`wait_state = WT_CHILD` 并调用 `schedule()` 全程位于 `local_intr_save` 临界区内，防止检查完毕后、入睡前发生时钟中断切换导致错过子进程唤醒。
- **支持 `waitkill` 可中断睡眠**：`WT_CHILD` 包含 `WT_INTERRUPTED` 位。`do_kill()` 置位目标 `PF_EXITING` 后检测到 `wait_state & WT_INTERRUPTED` 即刻调用 `wakeup_proc()`；目标从 `do_wait()` 的 `schedule()` 醒来后立即检测 `current->flags & PF_EXITING`，直接调用 `do_exit(-E_KILLED)` 退出，不再返回用户态触发 `waitpid` 之后的异常逻辑。
- **双重校验 `code_store`**：`user_writable_range()` 先调用 `user_mem_check(mm, addr, sizeof(int), 1)` 校验用户区间、VMA 写权限和栈保护页，再逐页查硬件 PTE 确认 `PTE_V | PTE_U | PTE_W` 均有效，杜绝内核代用户写只读页、保护页或内核地址。写入使用 `memcpy` 避免非对齐访问未定义行为。
- **保护核心进程**：`do_exit` 禁止 `idleproc`/`initproc` 退出；`do_kill` 拒绝杀 `idleproc`（PID 0）和 `initproc`（PID 1）并返回 `-E_INVAL`。

## 3. 开发与调试过程中遇到的问题与解决

1. **RV64 切换回内核启动页表不能沿用 `lsatp()`**
   - **现象/隐患**：课程框架中历史遗留的 `lsatp()` 宏按 Sv32 编码构造 `satp`，在 RV64 Sv39 模式下直接调用会写入错误模式位导致访存崩溃。
   - **解决**：在 `do_exit()` 释放 `mm` 前，在关中断临界区内显式将 `current->mm = NULL`、`current->pgdir = boot_pgdir_pa`，并写入 `((uintptr_t)SATP_MODE_SV39 << 60) | PPN(boot_pgdir_pa)` 后调用 `flush_tlb()`，与 B 在 `proc_run()`、`load_icode()` 中的编码完全统一。
2. **本地工具链 QEMU 6.2.0 与 SiFive GDB 10.1 联合执行 `make grade` 时报 `no $qemu_out`**
   - **现象**：首次手动指定 `QEMU=/usr/bin/qemu-system-riscv64`（6.2.0）运行 `make grade` 时，13 个用例全部耗时 1.0 s 并报 `no $qemu_out`。
   - **定位**：直接运行 `gdb -batch -nx -x .gdb.in` 复现，发现在 QEMU 6.2.0 `-S` 刚启动于 `0x1000`（尚未开启 Sv39 分页）时，SiFive GDB 10.1 执行脚本中的 `break *0xffffffffc02000bc` 试图访问高地址内存被 QEMU 拒绝（`Cannot access memory at address 0xffffffffc02000bc`），导致 GDB 批处理脚本中止退出、`grade.sh` 立即 `kill $pid`，QEMU 从未继续运行。
   - **解决**：对比四组本地环境组合后确认：本机默认环境（QEMU 4.1.1 + `riscv64-unknown-elf-gdb` 10.1）原生兼容 `grade.sh` 零改动通过 130/130；进行交互式 CSR 调试（`$priv`/`$satp`/`$sscratch`）时使用 QEMU 6.2.0 + `gdb-multiarch` 12.1 可完整查看特权级与硬件断点。
3. **GDB 跟踪 `exit` 时区分第一次与第二次 `do_wait` 断点**
   - **现象**：首次对 `do_wait` 使用符号名断点时，由于编译器 `-O2` 优化产生了多处位置且父进程在子进程退出前已阻塞在第一次 `do_wait` 内，退出后命中的是 `exit.c` 第二次 `waitpid`（返回 `-E_BAD_PROC`）。
   - **解决**：改用函数入口硬件断点 `*do_fork`、用户返回地址 `*0x800108`、`do_exit` 调度前精确行号（`proc.c:855`）与 `do_wait` 回收前精确行号（`proc.c:777`），完整捕获到父子独立 `pgdir`、`a0=0`、`PROC_ZOMBIE` 态 `mm=0 / kstack!=0` 与 `do_wait` 写回 `0xfffefc7c` 的全过程。

## 4. 验证与取证汇总

在 WSL2 Ubuntu 22.04（`riscv64-unknown-elf-gcc 10.2.0`、`QEMU 4.1.1 / 6.2.0`、`GDB 10.1 / gdb-multiarch 12.1`，完整版本见 [environment.log](../evidence/C-lab5/environment.log)）下完成全部验证：

- **官方完整评分 `make grade`**：13 组官方用例（`badsegment`、`divzero`、`softint`、`faultread`、`faultreadkernel`、`hello`、`testbss`、`pgdir`、`yield`、`badarg`、`exit`、`spin`、`forktest`）及 3 项注入内核单元测试（`Process Create`、`Syscall`、`Process Control`）全部 OK，**Total Score: 130/130**（[make-grade.log](../evidence/C-lab5/make-grade.log)）。
- **扩展用例 `forktree` 与 `waitkill`**：
  - `forktree` 递归生成深度 4 的完全二叉树共 31 个用户进程（`''` 至 `'1111'`），父进程未 `wait` 即退出，全部孤儿正确过继给 `initproc` 回收，通过 `init check memory pass.`（[qemu-forktree.log](../evidence/C-lab5/qemu-forktree.log)）。
  - `waitkill` 中父进程阻塞在 `waitpid(pid1)`，`child 2` 调用 `kill(parent)` 唤醒并终止父进程，随后 `kill(pid1)` 并正常退出，全部进程经 `initproc` 回收并通过内存检查（[qemu-waitkill.log](../evidence/C-lab5/qemu-waitkill.log)）。
- **独立临时副本深度边界与故障注入探针（8 项全过）**（[c-probe.log](../evidence/C-lab5/c-probe.log)）：
  1. `do_wait` 拒绝用户只读代码页、用户栈底保护页、内核地址 `0xC0000000`、低地址 `0x100` 及非子进程 PID；
  2. `do_kill` 拒绝 `-1`、`0`（idle）、`1`（init）与不存在 PID；
  3. `CLONE_VM` 共享 `mm` 时 `mm_count` 由 1→2→1，共享子线程退出后父进程映射完好；
  4. 在 7 档剩余物理页预算（0、1、2、3、4、6、8 页）下反复触发 `do_fork`/`copy_mm`/`dup_mmap`/`copy_range` 逐层 OOM，均返回 `-E_NO_MEM`，且空闲物理页与 SLOB 堆字节零泄漏；
  5. `dup_mmap`/`copy_range` 保留 `PTE_U|PTE_R|PTE_X`、保持栈底保护页未映射、子进程写栈页不污染父进程物理页；
  6. 重复 `do_kill` 返回 `-E_KILLED`，存活孤儿与已变为 `PROC_ZOMBIE` 的僵尸孤儿均正确过继 `initproc` 并零泄漏回收。
- **GDB 生命周期取证**（[gdb-c-lifecycle.log](../evidence/C-lab5/gdb-c-lifecycle.log)）：
  - `do_fork` 前父进程 PID 2 根页表 `0x804b1000`，返回子进程 PID 3 后 `nr_process` 3→4，子进程独立根页表 `0x805b9000`、`tf->gpr.a0 = 0`；
  - 子进程于 U 态（`$priv=0`）`0x800108` 恢复，`$satp = 0x80000000000805b9`、`a0 = 0`；
  - 子进程在 `do_exit(-0x10384)` 调度前处于 `PROC_ZOMBIE`、`exit_code = 0xfffefc7c`、`mm = 0x0`、`pgdir = 0x8020a000`（`boot_pgdir_pa`），`kstack = 0xffffffffc05b7000` 仍存活；
  - 父进程在 `do_wait` 中回收子进程并返回 0，`nr_process` 4→3、`current->cptr = 0x0`，用户栈 `*(int *)0x7fffffdc = 0xfffefc7c`。
