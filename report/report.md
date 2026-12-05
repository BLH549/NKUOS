# Lab 5 用户程序实验报告

## 实验主线

内核启动后由 idle 创建 init，init 再创建负责装载 ELF 的内核线程。装载完成后，`sret` 进入用户态。用户程序通过 `ecall` 请求内核服务，内核从 Trap frame 读取系统调用号和参数，然后沿统一返回路径恢复用户态。进程复制、让出、终止以及父进程等待把这条路径扩展为完整的进程生命周期。

## A · 系统调用与异常返回

A 完成了 U/S 态换栈、系统调用分发、异常返回和双重 GDB 调试。接口、实际调试记录和提示词见 [A 实现与验证](资料/A-系统调用与异常返回.md)、[A spec](资料/A-spec.md)和 [A 提示词](资料/A-prompts.md)。

## B · 内核启动、ELF 装载与首次进入 U 态

刘华彬，2411238。实现基于 `b09448e`。规格和生成过程见 [B spec](资料/B-spec.md)及 [提示词记录](prompt.md)。

### 启动与切换

`proc_init` 以 PID 0 的 idle 包装启动栈，并创建 PID 1 的 init。`init_main` 创建 PID 2 的 `user_main` 后等待子进程。Lab 4 的 `schedule`、`proc_run` 和 `switch_to` 负责选择及切换线程。首次运行经 `forkret → forkrets → sret` 进入 S 态的 `kernel_thread_entry`，汇编入口先在初始 Trap frame 下方建立活跃栈，再启用中断，防止普通调用或中断覆盖首次进 U 态要复用的帧。

`kernel_execve` 装载成功后再次进入 `forkrets`。这次 Trap frame 的 `SPP=0` 指定 `sret` 返回 U 态，`epc` 和 `sp` 分别指向 ELF 入口和新用户栈。已有用户进程通过 `SYS_exec` 装载时，系统调用结束后直接走 A 提供的 Trap 返回路径。

### ELF 装载与回收

`do_execve` 校验来源缓冲区并保存进程名。`load_icode` 建立独立的页表和 VMA，按 PT_LOAD 权限映射代码及数据页。每个新页先清零，再复制该页与文件段相交的字节，因此页内余量、BSS 及初始用户栈均为零。最低栈页保留为未映射的保护页。程序头越界、段范围重叠、入口没有执行权限等情况会返回错误。当前装载器面向课程的静态 RV64 ELF 布局，装载段的页范围需互不重叠。

装载过程中仍可从旧地址空间读取 ELF。所有段和栈准备好后才切换 SATP、刷新 TLB 和指令缓存，并在最后一个旧 `mm` 引用消失时回收原映像。失败时只回收装载中的地址空间。页表回收扫描完整的下级目录，避免在多 VMA 共用目录时提前释放，也能收回部分分配成功的空目录。

用户程序退出后，`init_main` 检查进程树和物理页账目。SLOB 会保留已申请的 arena 页供小对象复用，因此分别核对可用物理页加 SLOB arena 页的总量，以及小对象占用的 arena 字节数。

### 用户程序何时被预加载

构建时，Makefile 先按 `tools/user.ld` 把 `user/*.c` 与用户库链接为 ELF，再将这些 ELF 作为二进制输入链接到内核，产生 `_binary_obj___user_*_out_start/size` 等符号。启动时，QEMU 和 OpenSBI 把带这些字节的内核镜像送入内存。此时用户 ELF 只是镜像中的数据。运行时，`user_main` 通过链接符号选取其中一个 ELF，`load_icode` 才把段复制到该进程的用户页并建立栈。

常见操作系统通常在 `execve` 时从文件系统解析可执行文件，并可在首次访问时通过缺页机制装入对应的页。Lab 5 直接从内核镜像取得样例程序，并在 exec 时分配并填充用户页，以便在尚无文件系统和按需调页实现时验证 ELF 装载、地址空间隔离及特权级切换。

### 验证结果

| 验证 | 实际结果 |
| --- | --- |
| `hello` | PID 2 输出 `hello pass.`，正常退出，init 的回收检查通过。[串口记录](evidence/B-lab5/qemu-hello.log) |
| `testbss` | 4 MiB BSS 的清零和读写检查通过。随后程序按设计越界写入，触发 U 态存储缺页，回收检查通过。[串口记录](evidence/B-lab5/qemu-testbss.log) |
| exec 探针 | 非法指针、保护页、短 ELF、错误魔数和重叠段被拒绝。部分装载分配耗尽后返回 `-E_NO_MEM`，原程序仍可执行，之后成功替换并以退出码 37 结束。[串口记录](evidence/B-lab5/qemu-execprobe.log) |
| GDB | 两次入口均为 U 态、PID 2，PC 从 `0x800020` 变为 `0x900000`，SATP 改变。文本页为 U/R/X，栈页为 U/R/W，保护页和替换后的旧文本页均未映射。[GDB 记录](evidence/B-lab5/gdb-exec.log) |
| 教师脚本两项验收 | 临时副本用仅支持启动和单个用户进程回收的 C 接口验证，`hello`、`testbss` 两项合计 20/20。[评分记录](evidence/B-lab5/fixture-grade.log) |
| 正式 `make grade` | 测试成功插入 `proc_init` 和 `init_main`。链接阶段缺少 C 的五个进程管理入口，尚无全组分数。[构建记录](evidence/B-lab5/official-grade.log) |

临时副本使用正式 A/B 代码和仅供验证的 C 接口，表中的独立运行结果以该范围为准。合入 C 后，可按下列命令重跑，工具版本见 [环境记录](evidence/B-lab5/environment.log)。

A 的系统调用检查和双重 GDB 已有实测日志摘录图。正式 QEMU、GDB 和全组评分截图待 C 合入后在运行现场采集。采集命令见 [AB 截图采集](资料/B-spec.md#ab-截图采集)。

```bash
source ../scripts/env.sh
cd code
make build-hello
make qemu
# 退出 QEMU 后继续
make build-testbss
make qemu
# 退出 QEMU 后运行全套评分
make grade
```

## C · 进程复制、控制与回收

待补录 C 的实现、验证结果及全组评分。B 已接入 `do_fork` 和 `do_wait`。正式镜像仍需要 C 提供 `do_fork`、`do_wait`、`do_exit`、`do_yield` 和 `do_kill` 实现。

## 与操作系统原理的对应

- 用户态与内核态通过 Trap frame 交接，体现特权隔离与受控服务入口。Lab 5 的调用号及参数使用课程 ABI。
- ELF 段权限、用户栈保护页和独立根页表对应地址空间隔离。VMA 表示逻辑权限与范围，PTE 提供实际硬件访问权限。
- 阻塞等待与退出回收体现资源所有权和进程状态转换。init 在最后一个子进程回收后验证进程表和内存账目。
- Lab 5 的样例仍未覆盖文件系统上的可执行文件查找、动态链接、按需调页与换出。COW 属于扩展练习。
