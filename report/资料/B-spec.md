# Lab6 B 实现约定

负责人：匡航逸，2412235。基线：`27e9d0f`。日期：2026-12-26。

源码范围为 `code/kern/process/proc.c` 和 `code/kern/schedule/default_sched.c`。进程管理以 Lab5 的 `c78dbb8` 为参照，按 Lab6 的头文件、线程入口和调度接口适配。实现结果、运行数据和问题记录见 [B-PCB与RR调度.md](B-PCB与RR调度.md)。

## 进程控制块与首次运行

`alloc_proc()` 分配失败返回 `NULL`。原有字段先清零，再设置 `PROC_UNINIT`、PID `-1` 和 `boot_pgdir_pa`，初始化进程链表与 PID 哈希节点。Lab6 字段满足：`rq = NULL`、`run_link` 为自环、`time_slice = 0`、斜堆节点的三个指针为空、`lab6_stride = 0`、`lab6_priority = 1`。初始化阶段不入队。

每个新进程拥有独立内核栈，初始 trapframe 放在栈顶下方，`context.ra` 指向 `forkret`，`context.sp` 指向该帧。内核线程首次恢复的 `sp` 指向帧底，使后续 C 函数的栈向低地址增长，保留帧内容。现有 `kernel_thread_entry` 直接调用线程函数，因此通过初始 `sstatus.SPIE` 开中断。用户 fork 使用调用者给出的用户栈地址，子进程 `a0 = 0`。

`proc_run()` 在关中断区间内同步更新 `current`、Sv39 `satp` 和执行上下文，并刷新 TLB。`proc_init()` 先建立 PID 0 的 idle，再创建 PID 1 的 init；`wakeup_proc()` 负责新进程入队，创建路径不重复入队。

## 装载、复制与回收

`copy_mm()` 区分内核线程、`CLONE_VM` 和独立用户地址空间。独立复制经 `dup_mmap()` 完成，失败后依次释放映射、根页表、mm、内核栈和 PCB。完成全部初始化后才分配 PID、挂接父子链和唤醒。

ELF 装载校验 RV64、小端、RISC-V 可执行文件、程序头范围、文件段长度、用户地址范围和入口权限。按段权限建 VMA 与页表，每页清零后复制文件内容，完成 BSS 清零；用户栈最低一页保留为保护页。新地址空间构造成功后再替换旧映像，失败时保留原映像。保留 `KERNEL_EXECVE2` 的测试程序选择路径。

`do_wait()` 校验退出码目标地址，支持指定子进程和任意子进程，睡眠前设置 `WT_CHILD`，唤醒后重新检查。`do_exit()` 先切回内核页表并释放用户地址空间，再置僵尸态、唤醒等待者并将子进程交给 init。内核栈和 PCB 在 wait 时回收。`do_yield()` 设置重调度标志，`do_kill()` 设置延迟退出标志并唤醒可中断等待。

回收检查使用 Lab6 已有的 `nr_free_pages()` 与 `kallocated()`，核对父子链、PID 哈希、进程总数、运行队列归属和 init 地址空间。记录物理页数前后值；SLOB 保留的小对象页与进程持有的映射分别核对，不引入 Lab5 专用的 `kmalloc_arena_pages()` 接口。

## Round Robin

导出 `default_sched_class`，名称为 `RR_scheduler`，注册五个接口：

- `RR_init()` 建立空链表，进程数归零，清空斜堆根；当传入最大时间片无效时设置为 `MAX_TIME_SLICE`，保留有效配置。
- `RR_enqueue()` 使用 `list_add_before()` 尾插。要求节点为空且 `rq == NULL`，通过断言拒绝重复入队。时间片小于等于零或大于上限时补足；有效剩余时间片保留。同步设置 `proc->rq` 并递增 `proc_num`。
- `RR_dequeue()` 校验所属队列和非空节点，使用 `list_del_init()` 移除，清空 `proc->rq` 并递减 `proc_num`。
- `RR_pick_next()` 返回队首，空队列返回 `NULL`；不删除节点，不修改进程数。
- `RR_proc_tick()` 仅对正时间片减一；归零或已无有效时间片时置 `need_resched`，不把时间片减为负数，不清除已有重调度请求。

队列操作由框架在关中断区间调用。idle 由框架过滤，不进入 RR 运行队列。

## 验证

1. 以 Lab6 原有头文件单独编译 B 的两个目标文件，开启 `-Wall -Werror`。
2. 主机直接编译 RR 实现，验证空队列、双进程 FIFO 顺序、选择与出队分离、有效时间片保留、无效时间片补足、最后一拍、重复入队和错误出队。
3. 直接验证真实 `alloc_proc()` 的全部字段及分配失败；对进程创建的 PCB、内核栈、mm 和复制失败分别注入故障，核对回滚与队列状态。
4. 在临时副本补入已完成的 Lab5 内存依赖，运行 `hello`、`exit`、`forktest`、`badarg`、`yield`、`matrix`、`priority`、`spin`、`waitkill` 等程序，保存输出和 RR 的原始 `acc`、`time` 与比例。
5. 运行原始评分流程，保留完整输出及依赖来源。C 的 Stride 尚未合入时，正式目录与临时集成副本的结果分别记录。
6. 核对函数、Lab6 学号标记、文档链接及变更范围。报告采用机制、接口和观测结果的陈述方式。
