# B · 内核启动与 ELF 装载接口

刘华彬，2411238。分支 `lab5`。基线 `b09448e`。

| 接口 | 约定 |
| --- | --- |
| `alloc_proc` | 分配并清零 PCB，设为 `PROC_UNINIT`，PID 为 −1，初始化两个链表节点并沿用启动页表。 |
| `proc_init` | 建立进程链表和 PID 哈希表，以 PID 0 的 idle 包装启动线程，再创建 PID 1 的 init。函数末尾保留教师创建测试的注入位置。 |
| `kernel_thread` | 把入口函数与参数放入初始帧的 `s0/s1`，写入 `kernel_thread_entry`，将传入标记与 `CLONE_VM` 合并后调用 `do_fork`。汇编入口先把活跃栈移到初始帧下方，再打开中断。 |
| `init_main` | 创建 `user_main`，使用 `do_wait(0, NULL)` 回收子进程，直到收到 `-E_BAD_PROC`。校验剩余进程和内存后进入监控器。教师脚本可在函数开头插入测试，最终以 `readline` 为观测点。 |
| `user_main` | 默认选择嵌入镜像的 `exit`，通过 `TEST/TESTSTART/TESTSIZE` 支持 `make build-<程序名>`。 |
| `kernel_execve` | 首次装载复用初始帧。成功后关闭中断，跳至 `forkrets → __trapret → sret`。失败时返回错误，随后由内核线程入口走退出路径。 |
| `do_execve` | 校验名称和 ELF 缓冲区。用户缓冲区需要合法且可读的 VMA 及有效的用户页表项。保留旧地址空间供装载阶段读取。失败返回负错误码，已有进程映像仍可继续执行。成功保留 PID、更新名称，并在切换后释放旧 `mm` 的引用。 |
| `load_icode` | 校验 RV64 小端 ET_EXEC 文件头、程序头表、段边界和可执行入口。按 PT_LOAD 映射并设置权限，清零物理页后复制文件数据。用户栈可读写，最低一页保留为空。成功时设置 `sp`、`epc`、`SPP=0`、`SPIE=1` 并切换 SATP。失败时回收新地址空间的页、页表和 VMA。 |
| 用户库 `exec` / `sys_exec` | 接收名称和 ELF 缓冲区的地址与长度，通过 `ecall` 调用内核。加载成功后保留 PID，从新入口执行，失败时原程序得到负错误码。 |

## 联调与验收

- A 的 `syscall()` 在 U 态 `ecall` 时调用 `do_execve`。成功时由现有 trap 返回路径使用新帧。首次启动时由 B 主动进入同一个返回入口。
- C 提供 `do_fork`、`do_wait` 及 `do_exit`。启动线程依赖内核线程复制路径，init 的收尾依赖 `do_wait(0, NULL)` 在无子进程时返回 `-E_BAD_PROC`。
- 验收使用 `hello`、`testbss` 和独立的 exec 探针。记录特权级、入口 PC、栈指针、SATP、页权限和回收结果。实测与联合评分见 [实验报告](../report.md)。
- `exectest` 通过用户库调用 `exec`，检查非法输入时原程序能继续执行，以及装载成功时从新入口执行并保留 PID。 [串口记录](../evidence/extensions/qemu-exectest.log)

## AB 截图采集

正式截图暂缓，等 C 合入并完成整组联调后，在现场运行的 QEMU 和 GDB 窗口采集。A 的[系统调用检查](../images/A-01-checks.png)和[双重 GDB](../images/A-02-dual-gdb.png)是实测日志摘录图，可作为辅助材料。B 的临时联调结果以原始日志保留。

| 建议文件名 | 正式运行时保留的画面 |
| --- | --- |
| `B-01a-hello.png` | QEMU 串口中的 `hello pass.` 和 `init check memory pass.`。 |
| `B-01b-testbss.png` | QEMU 串口中的 `testbss may pass.`、越界写触发的 `cause 0xf`，以及内存回收检查。 |
| `B-02-gdb.png` | GDB 实际停在首个用户入口时的 PC、SP、特权级、SATP 和 `sscratch`。 |

### C 合入后现场采集

在正式工作区依次执行两个串口用例。每个用例看到 `init check memory pass.` 后截图，再按 `Ctrl+A`，松开后按 `X` 退出 QEMU。

```bash
source /home/liu/projects/nku-os/scripts/env.sh
cd /home/liu/projects/nku-os/labs/code
make build-hello
make qemu
# 退出第一个 QEMU 后继续
make build-testbss
make qemu
```

采集 B-02 时，在同一个终端选择 `hello` 并运行 `make debug`。QEMU 等待 GDB 连接。

```bash
make build-hello
make debug
```

另开终端，连接到正在运行的 QEMU。

```bash
source /home/liu/projects/nku-os/scripts/env.sh
cd /home/liu/projects/nku-os/labs/code
make gdb
```

在 GDB 中输入以下命令。等硬件断点命中后截取终端。`0x800020` 是课程 ELF 的链接入口，`$priv=0` 表示运行在 U 态。

```gdb
hbreak *0x800020
continue
info registers pc sp
p/x $priv
p/x $satp
p/x $sscratch
```

A 的双重 GDB 如需补拍现场，按 [A 的复现步骤](A-系统调用与异常返回.md#8-复现方法)重新运行，保留来宾端的 ECALL/SRET 断点和宿主端的特权级变化。全组评分图另在正式 `make grade` 完成后采集，保留 `Total Score`。
