# Lab 5 用户程序 · ABC 分工

工作分支为 `lab5`。起点是课程于 2026-11-18 提供的 `materials/upstream/2026-11-18/lab5.zip`，压缩包的 `lab5_new/` 对应仓库的 `code/`。下文的源码路径均相对于 `code/`。三人先各自按函数写 spec、设计并记录提示词，再并行实现和审阅。联合运行需要进程创建、装载、异常返回和回收四条路径接通。

| 成员 | 主责 | 分配依据 |
| --- | --- | --- |
| A（匡航逸，2412235） | 模块一、Lab 2/3 的指定补全、双重 GDB 分支任务 | 系统调用分发集中在两个文件，另有汇编上下文恢复和宿主侧调试取证 |
| B（刘华彬，2411238） | 模块二的进程启动与 ELF 装载、Lab 4 的进程切换和调度 | 负责启动链、地址空间替换、首次进入 U 态及整体验收 |
| C（柯云超，2413575） | 模块三、模块四，以及模块二中的 `do_wait` | 统一负责 fork、父子关系和进程回收，补齐它们依赖的页表操作 |

## A · 陷入、系统调用与双重 GDB

- 在 `kern/trap/trap.c` 和 `kern/trap/trapentry.S` 补齐 Lab 3 标记处的中断处理和汇编入口，检查已提供的 `SAVE_ALL`，完成支持 U/S 两种返回路径的 `RESTORE_ALL`。核对 `sscratch`、用户栈与内核栈、`SSTATUS_SPP`、trapframe 布局以及 `sret` 的配合。在 `exception_handler` 处理 `CAUSE_USER_ECALL`，使保存的 `epc` 前进 4 字节后分发，并与 C 对齐用户异常及延迟退出路径。
- 在 `kern/syscall/syscall.c` 完成 `syscall` 和 `sys_exit`、`sys_fork`、`sys_wait`、`sys_exec`、`sys_yield`、`sys_kill`、`sys_getpid`、`sys_putc`、`sys_pgdir`。对照 `libs/unistd.h` 与 `user/libs/syscall.c` 核对编号和 ABI。`a0` 传调用号并接收结果，`a1–a5` 传参数。校验分发表的边界和空项，与 B/C 约定在具体进程操作中校验各自的用户指针。
- 依据本组 Lab 2 的 spec 和提示词，补齐 `kern/mm/default_pmm.c` 的物理页分配器，以及 `kern/mm/pmm.c` 的 Lab 2 内存初始化标记处。C 负责同文件的 Lab 4 页表操作与 Lab 5 页复制。
- 联调使用 `hello`、`pgdir` 核对输出、PID、页表查询及系统调用返回，用 `softint`、`badsegment`、`faultread`、`faultreadkernel` 检查异常路径。保留 Lab 2 内存自检和时钟初始化的日志。
- 双重 GDB 分支任务由 A 牵头。来宾侧使用 `make debug` 与 `make gdb`，为实际选中的用户程序加载相应 ELF 符号，例如 `add-symbol-file obj/__user_exit.out`。在用户 `ecall` 和内核返回前的 `sret` 分别停住，用宿主 GDB 跟踪带符号的 QEMU，结合本机版本的 QEMU 源码记录两条指令的 TCG 翻译和运行路径。记录来宾的 PC、实参/返回值以及特权级和 CSR 的变化，说明它与 Lab 2 双重调试的联系，并保存断点问题、排查过程和 AI 交互记录。

## B · 内核启动、程序装载与首次进入 U 态

- 在 `kern/process/proc.c` 负责 `alloc_proc`、`kernel_thread`、`proc_init`、`init_main`、`user_main`、`kernel_execve`、`do_execve`、`load_icode`，以及进程启动和调度需要的 `proc_run`、`cpu_idle`。补齐 `kern/process/switch.S` 和 `kern/schedule/sched.c` 的 Lab 4 标记处。初始化新增的进程树、退出及等待字段，使内核切换时的页表与进程地址空间一致。
- 跟通 `proc_init → init_main → user_main → kernel_execve`。用框架提供的 `KERNEL_EXECVE` / `KERNEL_EXECVE2` 对接链接进内核的用户 ELF。与 A 约定 `__trapret`、trapframe 和状态寄存器的交接。覆盖 ELF 段权限、BSS 清零、用户栈、入口 PC、旧地址空间释放和装载失败清理。由 C 实现 `do_wait`，B 在 `init_main` 调用它并负责启动阶段的收尾检查。
- 使用 `hello` 及 `testbss` 验证首次进入 U 态、用户入口、栈与 BSS 行为，记录 `init_main` 回收后的内存检查结果。回答手册的预加载问题时，用 `Makefile`、链接符号和 `load_icode` 区分构建时将 ELF 链入内核、启动时内核映像进内存、运行时将 ELF 装入用户地址空间三个阶段，再说明它和常见操作系统从文件系统执行程序的差异与原因。
- 牵头合并后的 `make grade` 和报告整合，汇总 A/C 的运行记录与未通过项。保留 `proc_init` 与 `init_main` 两个独立的函数定义，供压缩包内的 `tools/inject.py` 在评分副本中定位测试插入点。

## C · 进程复制、退出、让出与等待回收

- 在 `kern/process/proc.c` 负责 `do_fork`、`copy_mm` 及 `copy_thread`，在 `kern/mm/vmm.c`、`kern/mm/pmm.c` 分别负责 `dup_mmap`、`copy_range`。补全 `pmm.c` 的 Lab 4 页表标记处，核对 `get_pte`、`get_page`、`page_insert`、`page_remove` 与已提供辅助函数的配合。确保普通 fork 复制用户页、父子返回值正确，并覆盖内核线程、共享地址空间、页权限/引用计数、进程树登记及失败回滚。
- 在同一个 `proc.c` 负责 `do_exit`、`do_yield`、`do_kill` 和手册模块二中的 `do_wait`，对齐睡眠、唤醒、僵尸态、孤儿进程重新挂接、退出码检查及最终资源回收。与 A 对齐 `trap()` 返回路径上的 `PF_EXITING` / `need_resched`，与 B 对齐 `alloc_proc` 的字段初值、`kernel_thread → do_fork` 和 `init_main → do_wait`。
- 使用 `forktest`、`exit`、`badarg`、`yield`、`spin` 验证多子进程、父子返回值、非法等待参数、退出码、调度与 kill 后的回收。可加跑包内的 `forktree` 和 `waitkill`，补查进程树与等待唤醒。在报告中分别解释退出时释放的资源，以及父进程 wait 时才能回收的内核栈与 PCB。
- 手册将 COW 列为扩展练习。小组决定开展时，由 C 牵头、A 审查缺页处理接口，另行记录实现、隔离回归用例，以及共享只读、写入后私有化、失败与释放等状态的转换。COW 的工作量单独计算。

## 合并与提交

1. 三人的工作可分别从 Lab 5 原始导入提交 `993870a` 开始。按上面的函数归属编辑，先约定 `do_*` 的参数、错误码和用户指针校验，以及进程树和 trapframe 的接口。B/C 按函数分别提交 `proc.c`，A/C 按 Lab 2/4/5 标记区分 `pmm.c` 中的改动。
2. 合并后在 `code/` 中运行 `make`、`make qemu` 和 `make grade`。手动切换用例时，可用 `make build-<程序名>` 选择镜像，再用 `make qemu` 或 `make debug`。记录实际命令、工具版本、结果及日志。整套评分串行执行，原始 Makefile 使用固定的 `/tmp/lab5_grade`。如果评分启动失败，先比对评分路径和 `make qemu` 的启动参数，再判断是否涉及实现。
3. 交付前保留已有的 `lab5` 标记，把各人所负责的 `YOUR CODE` 按手册要求替换为对应学号。每人提供本组练习的 spec、实际 prompt、生成代码遇到的 bug 与修复、验证记录和核心函数说明。B 汇总为 `report/report.md`，补齐实验整体逻辑线、与 OS 原理的对应关系和差异，以及本实验未涉及的重要原理。小组按课程要求提交代码和 Markdown 报告。

## 联调后补充的截图

等 C 合入并跑通整组实验后，从实际运行的 QEMU、GDB 和评分终端现场截图，保存到 `report/images/`。图注写明测试程序、截图对应的调试步骤和观察结果。

- **A** 补拍双重 GDB 的关键停止点，保留来宾端的 `ecall`、`sret` 和返回地址，以及宿主端观测到的 U/S 态切换。已有两张日志摘录图可作为辅助材料。
- **B** 补拍 `hello` 和 `testbss` 的 QEMU 输出，保留测试结果和 init 的内存回收检查。再拍一张 GDB 停在首个用户入口的画面，显示 PC、SP、特权级和 SATP。命令见 [现场截图步骤](B-spec.md#ab-截图采集)。
- **全组** 由 B 在正式 `make grade` 完成后采集评分图，画面保留 `Total Score`。

## 手册依据

- [练习、四个功能模块与扩展题](../../../_book/lab5/lab5_2_1_exercises.html)
- [用户进程创建](../../../_book/lab5/lab5_3_2_create_user_process.html)、[系统调用](../../../_book/lab5/lab5_3_3_syscall.html)、[第一次进入用户态](../../../_book/lab5/lab5_3_4_first_user.html)、[中断处理](../../../_book/lab5/lab5_3_5_trap_process.html)、[进程退出](../../../_book/lab5/lab5_3_6_process_exit.html)
- [双重 GDB 调试](../../../_book/lab5/lab5_4_gdb_ecall.html)、[实验报告及提交要求](../../../_book/lab5/lab5_5_lab_requirement.html)
