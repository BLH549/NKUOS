# Lab8 文件系统 · ABC 任务分工

A 负责进程文件表和页表切换，B 负责 SFS 文件读写，C 负责 ELF 装载与 Shell 验收。以下所有源码路径相对 `code/`。

依据 [练习与 Challenge](../../../_book/lab8/lab8_2_1_exercises.html)、[SFS 读文件流程](../../../_book/lab8/lab8_3_6_file_read.html)、[execve 与 Shell](../../../_book/lab8/lab8_3_7_execve_shell.html) 和 [实验报告要求](../../../_book/lab8/lab8_4_lab_requirement.html)。起点是 `materials/upstream/2026-11-18/lab8.zip` 的 `lab8_new/`，共 160 个文件。

| 人员 | 负责的练习 | 维护范围 | 交付 |
| --- | --- | --- | --- |
| A | 模块一的三个更新点 | `kern/process/proc.c` 的进程骨架及合入，`kern/process/switch.S`、`kern/schedule/`、`kern/sync/{monitor,check_sync}.c` | 进程、调度及管程适配提交，文件表和页表测试记录 |
| B | 模块二 | `kern/fs/sfs/sfs_inode.c`、`kern/mm/{default_pmm,pmm,vmm,kmalloc}.c` | SFS 读写及内存适配提交，块边界和错误路径测试记录 |
| C | 模块三 | `kern/process/proc.c` 的 `load_icode`，`kern/trap/{trap.c,trapentry.S}`、`kern/syscall/syscall.c` | ELF 装载补丁、陷入与系统调用适配、Shell 验收和报告汇总 |

## A · PCB、切换和 fork

1. 恢复 Lab4–7 的进程、调度与管程代码。维护 `proc_init`、`init_main`、`user_main`、`kernel_execve`、`do_execve`、`copy_mm`、`copy_thread`、`do_wait` 和 `do_exit` 的衔接，保留本包文件表和 Shell 的启动路径。核对 idle 文件表创建、子进程文件表复制和退出清理。恢复默认 RR 和 Lab6 已有的 Stride 接口，并按本包版本补回 `cond_wait`、`cond_signal` 和哲学家函数。
2. 完成 `function1-1`、`function1-2`、`function1-3`。在 `alloc_proc` 中初始化 `filesp` 为 NULL。在 `proc_run` 中处理同进程快速返回及关中断期间的 `current → lsatp → flush_tlb → switch_to`。在 `do_fork` 中接入 `copy_files` 和失败后的 `put_files`，核对 `CLONE_FS` 共享、普通 fork 复制、计数及按逆序回滚。保留框架的 `copy_files`、`put_files` 和 `copy_mm` 接口。
3. 验证两个进程切换后各自页表可用，子进程能继续使用继承的 fd，父子关闭后计数与共享/复制模式相符。覆盖文件表复制失败和复制成功后地址空间复制失败，检查内核栈、文件表及 PCB 回收。报告分别记录三个更新点的 spec、完整 prompt、测试及与前序实验的关系，解释文件表、页表和 TLB 的一致性。

## B · SFS 读写与内存前置

1. 在 `function2` 留白补齐完整的 `sfs_io_nolock`。保持 `sfs_io`、`sfs_read` 和 `sfs_write` 的现有层次和锁边界。按首块非对齐区、中间整块、尾块处理，通过 `sfs_bmap_load_nolock` 找块，分别使用 `sfs_rbuf/sfs_wbuf` 和 `sfs_rblock/sfs_wblock`。检查偏移、最大文件大小、EOF、部分成功长度、错误返回和扩写后的 size/dirty。
2. 核对并补齐 Lab2–5 所需的 `default_alloc_pages`、`default_free_pages`、`page_init`、`page_insert`、`page_remove`、`copy_range`、`dup_mmap` 等内存路径。先交付页分配、映射、地址空间复制及失败回收的自检结果，供 A 的 fork 和 C 的 ELF 装载使用。
3. 交付模块二实现、三段读写及 VFS 到设备的调用链说明、完整 spec/prompt 和边界日志。补测对齐与非对齐、跨块读写、零长度、EOF、扩写和中途出错后的实际长度。用同一份小文件样本向 C 确认 ELF 装载可依赖的读取行为。

## C · ELF 装载、陷入和 Shell 验收

1. 完整实现 `static int load_icode(int fd, int argc, char **kargv)`，沿用 `load_icode_read`，与 A 确认 `do_execve` 和 fd 的释放责任。处理 ELF 头和可加载段、偏移与对齐、`p_filesz/p_memsz`、BSS 清零、VMA/PTE 权限、用户栈与 argc/argv、页表和 trapframe，以及所有失败路径的资源回收。先在个人分支维护函数补丁，由 A 合入。若需调整辅助函数或调用处，交由 A 修改。
2. 恢复 Lab3–6 的陷入和系统调用入口，核对 `__alltraps`、`RESTORE_ALL`、定时器处理、`exception_handler`、`syscall` 与本包已有文件系统调用。与 B 核对用户缓冲区和 VMA/PTE 权限，与 A 核对切换和返回用户态。
3. 验证启动 `sh` 后执行 `hello`、`exit`、`forktest`、`yield`、`testbss`，补测参数栈对齐、非对齐段、坏 ELF/短读和分配失败的回收。交付加载函数补丁、完整提示词、ELF 到返回用户态的报告说明，以及带命令和输出的整体验收记录。

## 联调与验收

- 用已验收的 Lab2–7 代码和原 spec/prompt 对照本包逐函数补回。A 先交 `proc.c` 骨架并冻结装载签名和资源约定，B 并行完成底层内存与 SFS，C 并行实现装载并在 A 的骨架上验证。A 统一合入 `proc.c`，前序补齐和新增功能各自成提交。
- 在 `code/` 运行 `make` 和 `make qemu`。保存挂载 disk0、启动 sh、运行 `exit`、`hello` 及其余回归程序的输出。Shell 能启动后，检查故障路径及父子文件表行为。
- 完整实现后串行执行 `make grade`。按 `tools/inject.py`、`tools/grade.sh` 核对 sh execve、用户 Shell、SFS Read PASS、hello、exit/forktest、yield 和无内核故障，共 100 分。官方 SFS 项覆盖读路径，写路径使用 B 的独立用例验收。
- 各人按 [课程模板](../../../materials/实验报告模板.md) 提交对应任务的 spec、实际完整 prompt、AI 工具和模型、生成问题和修复、验证结果、相关 OS 原理及其关系、差异和未覆盖点。以后在 `report/资料/` 用 A/B/C 前缀整理，C 汇入 `report/report.md` 并串起 SFS、进程文件表和 ELF 装载主线。代码保留 `lab8` 注释，填完后把 `YOUR CODE` 换成对应学号，代码和报告一起推送验收。

## Challenge

必做验收后安排两项设计题，交付内容为报告中的 C 结构体、接口语义、同步约定和验证场景。B 主责 Challenge 1 的 UNIX Pipe，查阅 Linux 资料后说明环形缓冲区、读写端引用、空满时等待及关闭唤醒，A 复核 fd 继承和释放。C 主责 Challenge 2 的软链接和硬链接，查阅 Linux 资料后说明路径解析、链接计数、环路与并发 link/unlink，B 复核 VFS 与 SFS 的落点。
