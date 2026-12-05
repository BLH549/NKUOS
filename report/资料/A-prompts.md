# A：提示词与迭代记录

匡航逸，2412235。日期：2026-12-05。

## 1. 任务输入

```text
切到lab5然后完成模块a，和之前的要求一致，名字学号以及文字要求不变，答辩准备手册不需要
```

随任务提供的分工图将 A 的工作列为模块一、Lab2/3 指定补全和双重 GDB。姓名学号沿用匡航逸 2412235，文档采用 Lab2 的技术叙述方式。仓库分工保持原文。

## 2. 实现约定与检查步骤

```text
[RELY]
切换并同步 lab5。阅读 report/资料/Lab5-任务分工.md、现有前置迁移记录，
对照本地 Lab5 手册、Lab2 的 A 部分报告，以及实际 trapframe 和用户 syscall ABI。
核对 kern/trap/trap.c、trapentry.S、kern/syscall/syscall.c、libs/unistd.h。
名字学号为匡航逸 2412235。

[SPEC]
1. 完成九个 sys_* 与 syscall。a0 为编号和返回值，a1～a5 为参数。
   编号按完整 64 位检查，分别处理越界和空项；负返回值保持符号。
2. U 态 ECALL 保存的 epc 加 4。用户异常沿 PF_EXITING 延迟退出，
   保持 trap() 的外层 tf 恢复顺序。
3. 核对 SAVE_ALL/RESTORE_ALL 的 U/S 换栈、SPP、sscratch、288 字节布局，
   覆盖嵌套 S 态异常和 sp 最后恢复。
4. 核对并复用已迁移的 Lab2 初始化和 First-Fit。实现 SYS_pgdir 所需的
   当前 Sv39 页表输出，保持页表操作的原有分工。
5. 文档写清输入、状态变化、源码位置和实测结果，避免第一人称和第三人称叙述。

[CHECK]
运行真实 syscall.c 的宿主适配检查，启用 ASan/UBSan。
在临时目录接入启动驱动，执行原包程序和实际 U 态寄存器/异常探针。
保持正式 proc.c、sched.c、switch.S 和教师测试原文。
构建带符号的 QEMU，使用 make debug / make gdb 观察两条指令的翻译与执行。
记录整树 make / make grade 的实际结果，保存日志与调试中失败的原因。
```

## 3. 代码与测试迭代

| 检查与反馈 | 调整 | 结果与证据 |
| --- | --- | --- |
| 分发表引用的九个 `sys_*` 尚无定义，`syscall()` 仍为待实现标记 | 先定义九个适配函数，再建立只读分发表；补充完整编号检查和结果写回 | [baseline-build.log](../evidence/A-lab5/baseline-build.log)、[host-check.log](../evidence/A-lab5/host-check.log) |
| `SYS_pgdir` 需要的函数只有头文件声明 | 在 pmm.c 增加只读 Sv39 递归输出，从当前 satp 选择根表 | [qemu-pgdir.log](../evidence/A-lab5/qemu-pgdir.log) |
| 教师检查从外部调用 `exception_handler()`，原函数为 static | 导出函数并在 trap.h 声明 | 原 `test_lab5_syscall()` 输出 PASS |
| Lab3 的 DEBUG_GRADE 分支在第 100 tick 主动 panic | 保留 tick 输出，删除实验结束 panic | probe 在 101 次时钟中断后进入用户态 |
| 首次将 `faultreadkernel` 当作当前高地址访问，断言失败 | 对照原包源码，确认实际地址为 `0xfac00000`；按原输入检查，并增加访问 `0xffffffffc0200000` 的独立用例 | [首次预期错误](../evidence/A-lab5/faultreadkernel-first-expectation.log)、[64 位高地址检查](../evidence/A-lab5/qemu-kernelread64.log) |
| 用户单步 ECALL 越过整条陷入路径，随后命中的 SRET 可能来自时钟返回 | 在 `__alltraps` 和用户下一条指令设置目的地址断点；入口断点限定 scause=8 | 最终 [gdb-guest.log](../evidence/A-lab5/gdb-guest.log) 记录同一次调用 |
| 宿主 GDB 对 `helper_sret` 执行 finish，停到 `cpu_exec_setjmp`，没有返回值记录 | 在 helper 内 `return retpc` 行设临时断点，检查 retpc 和特权级，再由来宾断点检查实际 PC | [首次 finish 记录](../evidence/A-lab5/gdb-host-first-finish.log)、[dual-gdb.json](../evidence/A-lab5/dual-gdb.json) |
| 宿主保留的 trans_sret 断点再次命中，使来宾等待返回地址 | 记录 helper 状态后删除宿主断点，再继续运行 | 双 GDB 驱动输出 PASS |

## 4. 调试环境处理

WSL 重启后 `/tmp` 中的 QEMU 源码消失，构建缓存改到 `~/.cache/nkuos-lab5/`。QEMU 8.2.2 源码归档中的 EDK2 子目录包含绝对符号链接，Python 的 data filter 拒绝解包；提取时跳过该固件源码目录，RISC-V 启动继续使用系统安装的 OpenSBI 镜像。

本机 OpenSBI 需要 QEMU 明确传入内核加载地址。临时运行脚本使用 `-kernel bin/ucore.img`。双 GDB 包装脚本将 `make debug` 的 loader 参数转换为 `-kernel`，并指定实际固件路径。源码仓库的 Makefile 保持原内容。

调试端口的复查遇到 TCP TIME_WAIT 时，端口探测启用 `SO_REUSEADDR`；实际监听仍由 QEMU 创建。启动过程中通过 `/proc/net/tcp` 检查 LISTEN，避免探测连接占用 GDB stub。

## 5. 最终执行结果

宿主检查通过九个适配函数和 1019 个非法编号。11 组 QEMU 用例通过，双 GDB 记录完成 ECALL/SRET 的翻译与执行观察。整树 `make` 在链接阶段报告缺少七个 B/C 函数，`make grade` 的注入器在 `proc_init` 定位处停止。源码、命令与结果见 [实现报告](A-系统调用与异常返回.md) 和 [summary.json](../evidence/A-lab5/summary.json)。
