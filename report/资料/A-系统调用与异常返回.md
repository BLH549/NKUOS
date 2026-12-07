# A：系统调用、异常返回与双重 GDB

匡航逸，2412235。日期：2026-12-05。分支：`lab5`，起点提交 `0b776e1`。

完成模块一的系统调用分发、用户异常处理、页表查询，以及 ECALL/SRET 的双重 GDB 调试。Lab2 的内存初始化与 First-Fit、Lab3 的汇编现场恢复已在分支中迁移，本次结合实际 U 态程序核对并复用。

接口约定见 [A-spec.md](A-spec.md)，提示词和修正过程见 [A-prompts.md](A-prompts.md)。源码路径从仓库根目录起算，运行命令在 `code/` 目录执行。

## 1. 从用户指令到内核服务

Lab5 将 Lab4 的内核线程扩展到用户进程。用户代码位于独立地址空间，普通函数调用无法直接取得内核服务，需要通过 ECALL 进入 S 态，再从保存的现场取出调用号和参数。服务处理完成后，返回值写入现场，SRET 根据现场恢复用户程序。

这一过程包含三层约定：CPU 负责记录异常 PC、原因和原特权级；汇编入口负责栈和通用寄存器；C 层负责异常分类、参数解释与进程操作。CPU 陷入时不会自动切换 sp，也不会自动保存全部寄存器，因此用户栈、内核栈和 trapframe 必须由软件衔接。

```text
用户程序
  → user/libs/syscall.c：准备 a0～a5，ecall
  → __alltraps / SAVE_ALL：切换栈，保存现场，清零 sscratch
  → trap：暂存原 tf，将本次现场挂到 current->tf
  → exception_handler：epc += 4
  → syscall → sys_* → do_* / 输出接口
  → trap：恢复原 tf，检查退出与调度请求
  → __trapret / RESTORE_ALL：恢复状态和寄存器
  → sret：返回用户 PC
```

正式进程启动、ELF 装载和调度由 B 负责，复制、等待、退出和回收由 C 负责。A 在这些接口上完成参数适配和异常现场交接，分工沿用 [Lab5-任务分工.md](Lab5-任务分工.md)。

## 2. 系统调用分发

### 2.1 从用户 ABI 写出 spec

首先对照 `code/libs/unistd.h` 的编号、`code/user/libs/syscall.c` 的寄存器绑定，以及 `code/kern/process/proc.h` 的函数声明。框架把编号放在 a0，参数放在 a1～a5，返回时复用 a0。这里需要沿用实验自己的约定，不能直接套用其他系统以 a7 传编号的接口。

spec 将分发过程拆成四步：读取完整编号、验证表项、复制参数、写回结果。这样可以分别检查非法调用、64 位参数和负返回值。具体进程操作取得用户指针后，由相应的 `do_*` 检查用户地址和访问权限，适配函数只转换参数类型。

源码位于 `code/kern/syscall/syscall.c`。九个 `sys_*` 定义在分发表之前，函数指针表使用指定下标初始化，保留编号之间的空项。

| 编号 | 适配函数 | 主要操作 |
| --- | --- | --- |
| 1 | `sys_exit` | 退出码转 int，调用 `do_exit` |
| 2 | `sys_fork` | 将当前用户 sp 和整个 trapframe 交给 `do_fork(0, sp, tf)` |
| 3 | `sys_wait` | 传入 PID 和退出码存储指针 |
| 4 | `sys_exec` | 传入名称、名称长度、ELF 地址及长度 |
| 10 | `sys_yield` | 调用 `do_yield` |
| 12 | `sys_kill` | 传入目标 PID |
| 18 | `sys_getpid` | 返回 `current->pid` |
| 30 | `sys_putc` | 调用控制台字符输出，返回 0 |
| 31 | `sys_pgdir` | 输出当前活动页表，返回 0 |

### 2.2 编号、参数与返回值

调用号使用 `uint64_t`。先判断 `number < NUM_SYSCALLS`，再检查对应函数指针非空。两步都通过后，才读取 a1～a5 并执行处理函数。`SYS_clone=5` 虽然小于表长，槽位仍为空；32 已越过表尾；`0x100000012` 的低 32 位恰好是 getpid，但完整编号非法。这些情况统一返回 `-E_INVAL`。

参数数组使用 64 位元素，名称指针、ELF 指针和 size_t 长度保留完整宽度。PID、退出码和字符按目标函数的 int 类型转换。返回值经 `intptr_t` 符号扩展后写入 a0，例如 `-E_INVAL=-3` 在 RV64 中保存为 `0xfffffffffffffffd`。宿主检查同时比较整个 trapframe，确认其余寄存器、epc 和状态字段保持原值。

`sys_fork` 取得的是陷入前保存的用户 sp。当前 CPU 的 sp 已指向内核栈，直接取当前 sp 会把内核地址交给子进程。`sys_exec` 可能成功替换当前现场，因此分发函数保存本次 tf 指针后，再将底层结果写回该现场；进程模块据此组织成功路径和失败返回。

## 3. 异常分类与退出时机

### 3.1 ECALL 的 PC

`code/kern/trap/trap.c::exception_handler()` 先处理 `CAUSE_USER_ECALL`，将保存的 epc 加 4，再进入 `syscall()`。ECALL 本身是 32 位指令，即使启用压缩指令也固定前进 4 字节。

硬件保存的 sepc 指向触发异常的指令。若直接恢复它，用户程序会再次执行 ECALL，重复同一次服务。提前修改 trapframe 的 epc，也让 fork 复制的现场指向 ECALL 之后，子进程可以从下一条指令开始运行。

教师的 `code/tools/test_lab5.c` 从外部调用 `exception_handler()`，检查 epc 和 getpid 返回值。本次将该函数改为外部链接，并在 `trap.h` 声明，保留原教师检查内容。

### 3.2 用户异常与嵌套现场

普通用户异常输出现场并设置 `PF_EXITING`。`trap()` 完成分发后恢复原 `current->tf`，随后在返回用户态的边界调用 `do_exit(-E_KILLED)`。这样，用户异常退出和 kill 的延迟退出沿同一条返回路径处理。

用户写缺页会先检查是否符合写时复制条件。成功处理后保留 `epc`，用户态返回时重试原写指令。设计与测试见 [写时复制扩展](../report.md#九扩展练习写时复制刘华彬2411238)。

嵌套时，外层 tf 保存用户现场，内层 tf 保存内核现场。每次进入 `trap()` 都暂存原 tf，返回时再恢复，因此系统调用处理中触发的 S 态异常不会覆盖外层用户现场。实际探针在 `do_yield` 观察回调中执行压缩断点、普通断点、16 位非法指令和 32 位非法指令，四次返回后检查原 tf 和 `sscratch=0`。

Lab3 的 S 态调试异常仍按指令低两位区分长度，分别跳过 2 或 4 字节。用户态的断点和非法指令进入退出路径。内核其他未处理异常保留 panic，便于定位内核故障。

### 3.3 时钟继续运行

时钟中断继续预约下一次 SBI 定时事件、增加 ticks，并设置 `need_resched`。原 Lab3 的 `DEBUG_GRADE` 分支在 100 ticks 后主动 panic，这会使 Lab5 的进程执行在固定时间结束。本次保留计数输出，去掉结束 panic。探针带 `DEBUG_GRADE` 等待 101 次中断，再进入用户程序，实际输出为：

```text
++ setup timer interrupts
[Test Syscall] PASS
100 ticks
[A timer] 101 interrupts with DEBUG_GRADE returned PASS
```

## 4. 用户栈、内核栈与 SRET

### 4.1 保存现场

`code/kern/trap/trapentry.S::SAVE_ALL` 使用 288 字节的现场：32 个通用寄存器槽位和 sstatus、sepc、stval、scause 四个 CSR 槽位。槽位 2 保存陷入前的 sp，实际汇编栈指针指向整个 trapframe 的起点。

用户态运行时，sscratch 保存该进程的内核栈顶。入口的 `csrrw sp, sscratch, sp` 交换两个栈指针，随后在内核栈分配现场。内核态运行时 sscratch 为 0，交换后先从 sscratch 取回原内核 sp，再在原栈继续建立现场。保存完成后清零 sscratch，为嵌套异常保留 S 态标记。

### 4.2 恢复现场

`RESTORE_ALL` 从保存的 sstatus 判断 SPP。返回用户态时，`sp + 288` 就是这次用户陷入前使用的内核栈顶，将它写入 sscratch，供下一次用户陷入使用。返回内核态时将 sscratch 保持为 0。

恢复过程中先写 sstatus 和 sepc，并清除 SIE，避免现场恢复到一半时再次响应 S 态中断。之后恢复全部通用寄存器，最后恢复 sp，再执行 SRET。SRET 根据 SPP 选择 U/S，令 SIE 取得 SPIE 的值，并将 SPIE 置 1、SPP 清 0。

本次直接复用分支已提供的这套恢复逻辑，补充对应学号标记。用户汇编探针将每个可写通用寄存器设置为不同值，在 ECALL 后立即保存 32 个槽位；比较结果显示，a0 变为返回值 73，sp 保持原值，其余通用寄存器与预置值一致。

## 5. 物理页前置与 pgdir

`code/kern/mm/pmm.c::page_init()` 已迁移 DTB 边界检查与保留区计算。默认 128 MiB 的本轮运行记录为：

```text
physical memory: [0x0000000080000000, 0x0000000088000000)
managed memory:  [0x0000000080000000, 0x0000000088000000)
page descriptors: [0x000000008029c000, 0x000000008049c000), 32768 entries
free memory:     [0x000000008049c000, 0x0000000088000000), 31588 pages
check_alloc_page() succeeded!
check_pgdir() succeeded!
check_boot_pgdir() succeeded!
```

Lab5 的 Page 包含更多管理字段，本轮 32768 个描述符占 `0x200000` 字节，即每项 64 字节。描述符数量、物理页号上界和空闲页数是三个不同的量，不能沿用 Lab2 镜像的空闲页数作为当前预期。

`code/kern/mm/default_pmm.c` 继续使用 First-Fit，空闲块按地址排序，申请时取首个足够块并拆分，释放时合并前后邻块。原 `basic_check()` 和 `default_check()` 均参与上述内存自检。

原框架声明了 `print_pgdir()`，实现尚为空缺。为接通 `SYS_pgdir`，在 pmm.c 增加只读 Sv39 遍历。从当前 satp 取得活动根表，逐级识别叶子，输出虚拟范围、物理基址和权限；高半区根据 bit38 做符号扩展。原包 pgdir 的实际输出包含：

```text
Sv39 pgdir at 0x000000008049e000
L0 [0x0000000000800000,0x0000000000800fff] -> 0x000000008049f000 r-xu
L0 [0x000000007fffe000,0x000000007fffefff] -> 0x00000000804a5000 rw-u
L0 [0x000000007ffff000,0x000000007fffffff] -> 0x00000000804a2000 rw-u
L2 [0xffffffffc0000000,0xffffffffffffffff] -> 0x0000000080000000 rwx-
pgdir pass.
```

这里的用户代码和栈是 4 KiB 叶子，内核直接映射在 L2 终止，对应 1 GiB。打印函数识别当前实际叶子层级，不固定假设遍历一定到 L0。

## 6. 验证环境与结果

### 6.1 环境

| 项目 | 本轮环境 |
| --- | --- |
| 宿主 | Windows，WSL2 Ubuntu 24.04.4 LTS，x86-64 |
| 交叉工具链 | RISC-V GCC 13.2.0，binutils 2.42 |
| 宿主编译器 | GCC 13.3.0 |
| Make / Python | GNU Make 4.3 / Python 3.12 |
| QEMU | 系统 QEMU 8.2.2；另构建同版本带符号调试镜像 |
| GDB | 宿主 GDB 15.1，来宾 gdb-multiarch 15.1 |
| 固件 | `/usr/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin`，启动输出 OpenSBI 1.3 |
| 运行配置 | virt、单 hart、128 MiB、RV64 |

完整版本输出见 [environment.log](../evidence/A-lab5/environment.log)。QEMU 构建选项与源码归档 SHA-256 见 [qemu-debug.json](../evidence/A-lab5/qemu-debug.json)。

### 6.2 分层检查

`code/tools/check_a.py` 将源码复制到 `~/.cache/nkuos-lab5/runs/a-*`，在副本中接入 `lab5_a_fixture.c`，装入实际用户 ELF，并运行正式 syscall、trap 和恢复汇编。驱动中的 `do_fork/do_wait/do_execve/do_yield/do_kill/do_exit` 用于观察参数和退出边界；它们的返回值预先约定，进程复制、地址空间替换与资源回收仍待正式进程模块联调。

| 检查 | 结果 |
| --- | --- |
| 宿主九个适配函数 | ASan/UBSan 通过；覆盖 64 位指针和长度、负值及整个现场保持 |
| 非法编号 | 0～1023 中的 1015 个未实现编号，加 4 个高位边界输入，共 1019 项通过 |
| 教师 `test_lab5_syscall()` | 每组 QEMU 启动均输出 `[Test Syscall] PASS` |
| PMM 与 VMM 启动自检 | 分配、页表、VMA 与 VMM 检查通过 |
| 时钟 | DEBUG_GRADE 下经过 101 次中断，随后进入用户程序 |
| 嵌套 S 态异常 | 四种 16/32 位指令返回，外层 tf 与 sscratch 检查通过 |
| 双 GDB | 同一次 getpid 完成 ECALL/SRET 翻译和执行取证，结果 PASS |

| QEMU 用例 | 观察内容 | 退出码 |
| --- | --- | --- |
| `probe` | 全部通用寄存器、用户栈、九个适配函数、空项/越界编号、嵌套异常 | 0 |
| `hello` | 原用户库输出、getpid、退出 | 0 |
| `pgdir` | 当前用户页表和内核大页输出 | 0 |
| `softint` | 原包程序执行并退出 | 0 |
| `badsegment` | 原包 panic 的输出和退出调用 | -10 |
| `faultread` | 用户读地址 0，load page fault，延迟退出 | -9 |
| `faultreadkernel` | 用户读原包常量 `0xfac00000`，缺页退出 | -9 |
| `badcsr` | 用户读 sstatus，illegal instruction，退出 | -9 |
| `usersret` | 用户执行 SRET，illegal instruction，退出 | -9 |
| `userbreak` | 用户执行 EBREAK，breakpoint，退出 | -9 |
| `kernelread64` | 用户读当前内核地址 `0xffffffffc0200000`，权限缺页，退出 | -9 |

原包 `softint.c` 的中断指令已注释；`badsegment.c` 的 x86 段寄存器代码也已注释，随后直接调用用户 panic。因此，这两项分别验证正常退出和 panic 的系统调用链。CSR、SRET 和 EBREAK 三个独立探针补充了实际用户异常检查。

首次运行 `faultreadkernel` 时按当前内核高地址设置了断言，实际读到源码中的旧地址 `0xfac00000`，断言随即失败。修正预期后继续运行原包测试，并增加当前高地址用例。高地址页表项存在但没有 U 权限，该用例把“未映射地址缺页”和“用户访问内核映射被拒绝”分别检查。

实际结果见 [summary.json](../evidence/A-lab5/summary.json)、[宿主日志](../evidence/A-lab5/host-check.log)、[probe 串口日志](../evidence/A-lab5/qemu-probe.log)。

![A 的宿主与 QEMU 检查日志摘录](../images/A-01-checks.png)

### 6.3 整树状态

正式源码 `make -j4` 已经过编译阶段，在链接时报告以下符号缺少定义：

```text
proc_init
do_exit  do_fork  do_wait  do_execve  do_yield  do_kill
```

这些函数位于 B/C 的进程模块。`make grade` 在注入检查定位 `proc_init` 时停止，退出码为 2。当前记录包含 A 的独立验证结果及整树失败位置；全组验收将在正式进程函数接通后继续。原始输出见 [integration-build.log](../evidence/A-lab5/integration-build.log) 和 [grade.log](../evidence/A-lab5/grade.log)。

对照手册的练习、系统调用、中断处理、双重 GDB 和报告要求复核了调用号、参数宽度、epc、现场布局、U/S 返回与退出顺序。宿主检查、11 组 QEMU 用例和双 GDB 再次通过，逐项记录见 [manual-review.json](../evidence/A-lab5/manual-review.json)。

## 7. 双重 GDB：ECALL 与 SRET

### 7.1 两个调试器与用户符号

`code/tools/prepare_a_qemu.py` 将 QEMU 8.2.2 源码和调试二进制放在仓库外的持久缓存目录，启用 TCG、调试符号并关闭 strip。`code/tools/debug_a.py` 通过实际 `make debug` 启动宿主 GDB，通过 `make gdb` 启动来宾 GDB。来宾连接 QEMU 的 1234 端口，宿主直接调试 QEMU 进程。

内核 ELF 没有用户函数的符号。驱动先查询 `a_register_ecall`，确认尚未加载，再添加实际探针 ELF：

```gdb
add-symbol-file /home/khy/.cache/nkuos-lab5/runs/a-htorkwul/obj/__user_lab5_a_probe.out 0x800020
hbreak *0x8000fe
continue
```

`0x800020` 对应本次用户 ELF 的 `.text` 起点，`0x8000fe` 是探针 ECALL。内核入口为 `0xffffffffc0200df8`，SRET 为 `0xffffffffc0200eca`。驱动每次从本次 ELF 和反汇编中重新取得地址，避免沿用旧镜像断点。

### 7.2 ECALL 的翻译与执行

在来宾停到目标 ECALL 后暂停宿主，设置三个条件断点：

```gdb
break trans_ecall if ctx->base.pc_next == 0x8000fe
break riscv_raise_exception if exception == 8 && env->priv == 0 && env->pc == 0x8000fe
break riscv_cpu_do_interrupt if cs->exception_index == 8 && ((RISCVCPU *)cs)->env.priv == 0
```

翻译断点的栈为 `translator_loop → riscv_tr_translate_insn → decode_opc → decode_insn32 → trans_ecall`。`target/riscv/insn_trans/trans_privileged.c.inc:21` 调用 `generate_exception(ctx, RISCV_EXCP_U_ECALL)`。后者位于 `target/riscv/translate.c:238`，生成保存当前 PC 和调用异常 helper 的 TCG 操作，并结束当前翻译路径。

运行时从生成代码进入 `helper_raise_exception → riscv_raise_exception`，将 `exception_index` 置为 8，退出当前 CPU 执行循环。随后 `target/riscv/cpu_helper.c::riscv_cpu_do_interrupt()` 根据委托和原特权级处理异常，设置 scause、sepc、状态位及入口 PC，切到 S 态。

翻译函数负责生成将来执行的操作；实际 CSR 和特权级变化发生在运行路径。宿主条件断点同时核对 `ctx->base.pc_next` 与运行时 `env->pc`，将两者对应到同一条用户指令。

### 7.3 SRET 的翻译与执行

在同一次调用返回前，来宾停到 SRET，保存的 sepc 已变为 `0x800102`，a0 为 `0x49=73`。宿主设置：

```gdb
break trans_sret if ctx->base.pc_next == 0xffffffffc0200eca
break helper_sret if env->priv == 1 && env->sepc == 0x800102
```

`target/riscv/insn_trans/trans_privileged.c.inc:75` 的 `trans_sret` 生成 `gen_helper_sret(cpu_pc, tcg_env)`，并以不链接的方式退出当前 TB。`target/riscv/op_helper.c:264` 的 helper 检查特权条件，读取 sepc，依据 SPP 改变特权级，将 SPIE 复制到 SIE，更新状态，返回目标 PC。

在 helper 的 `return retpc` 行，实测 `retpc=0x800102`、`priv=0`。此时 `env->pc` 仍是内核 SRET 地址，因为返回值尚未交给生成代码中的 `cpu_pc`。继续执行后，来宾在 `0x800102` 的硬件断点停住，完成实际用户 PC 的核对。

### 7.4 本次现场

| 观察位置 | PC | 特权级 | sepc | a0 | sp |
| --- | --- | --- | --- | --- | --- |
| 用户 ECALL 前 | `0x8000fe` | U=0 | 上一次值 | 18 | `0x7ffffdc0` |
| CPU 陷入完成、SAVE_ALL 前 | `0xffffffffc0200df8` | S=1 | `0x8000fe` | 18 | `0x7ffffdc0` |
| RESTORE_ALL 完成、SRET 前 | `0xffffffffc0200eca` | S=1 | `0x800102` | 73 | `0x7ffffdc0` |
| helper_sret 的 return 行 | `0xffffffffc0200eca` | U=0 | `0x800102` | 73 | `0x7ffffdc0` |
| 用户返回断点 | `0x800102` | 已返回 U 态 | `0x800102` | 73 | `0x7ffffdc0` |

陷入入口的 sp 仍是用户值，换栈发生在随后执行的 SAVE_ALL。入口及返回前的 sscratch 均为 `0xffffffffc04a9000`，分别用于取得内核栈和准备下次陷入。

宿主记录的 mstatus 从 ECALL 前 `0xa000460a2` 变为陷入后 `0xa000460a0`，SRET helper 更新后恢复为 `0xa000460a2`。来宾 sstatus 对应从 `0x8000000200046022` 变为 `0x8000000200046020`，最终恢复前值。这里 SPP 为 0，表示原执行级别和返回目标都是 U 态；当前特权级以宿主 `env->priv` 另行观察。

宿主暂停期间时钟仍可积累待处理事件。最终用户断点的 scause 为 `0x8000000000000005`，而本次 ECALL 入口和 SRET helper 的 scause 均为 8。scause 保存最近一次陷入原因，SRET 不清空它，因此最终断点还记录了其间发生的定时中断。完整原始状态保存在 [dual-gdb.json](../evidence/A-lab5/dual-gdb.json)。

下图是另一次使用 `hello` 重新采集的双 GDB 窗口。右侧显示 `ecall` 前在 `0x8000a8` 的用户态、进入 `__alltraps` 后的内核态，以及返回 `0x8000ac` 后的用户态。左侧显示 QEMU 运行时的异常处理和 `helper_sret` 停点。上文的翻译断点和地址对应原先的探针用例。

![hello 的 ECALL 与 SRET 双 GDB 现场](../images/A-02-dual-gdb.png)

### 7.5 调试中遇到的问题

第一次通过来宾 `si` 执行 ECALL，停止位置已经是用户下一条指令，越过了整条异常处理链。随后在固定 SRET 地址停住时，scause 显示为时钟中断。改为在 `__alltraps` 设置 `scause==8` 的条件断点，并在目标用户返回地址设置断点，才能把入口、处理和返回连到同一次调用。

宿主对 `helper_sret` 使用 `finish` 时，停到了 `cpu_exec_setjmp`，没有打印 helper 返回值。调用栈包含 `code_gen_buffer`，继续依靠跨生成代码的返回跟踪无法取得所需现场。改为在 helper 自身的 `return retpc` 行设置临时断点，直接读取局部返回目标和 CPU 状态。原失败日志见 [gdb-host-first-finish.log](../evidence/A-lab5/gdb-host-first-finish.log)。

最后一段继续运行前，需要删除宿主翻译断点。否则再次翻译同一个 SRET 地址时，宿主会重新停下，来宾则持续等待返回断点。驱动按“来宾停指令、宿主设断点、来宾运行、宿主记录、清理断点”的次序推进。

本轮双 GDB 日志为 [gdb-host.log](../evidence/A-lab5/gdb-host.log)、[gdb-guest.log](../evidence/A-lab5/gdb-guest.log)。对应版本的带行号源码摘录见 [qemu-source.log](../evidence/A-lab5/qemu-source.log)。

### 7.6 与 Lab2 双重调试的联系

Lab2 沿一次访存观察 TCG 生成代码、软件 TLB 和页表遍历；Lab5 沿一次 ECALL/SRET 观察生成异常操作、CPU 主循环和特权状态。两者都要区分翻译阶段与运行阶段，并将来宾 PC 对应到宿主的模拟 CPU 状态。

Lab2 的地址翻译可能在缓存命中后直接由生成代码完成，重复访存不再进入页表慢路径。ECALL 和 SRET 则涉及特权状态与控制流变化，翻译代码会调用对应 helper 并结束当前执行路径。本轮在 `trans_*` 处观察如何生成这些操作，再在 helper 和中断入口观察 CSR 的实际修改。

## 8. 复现方法

在 WSL Ubuntu 中安装 RISC-V 编译器、QEMU、OpenSBI、GDB 和 Python。构建调试版 QEMU 还需要 GCC、pkg-config、GLib、pixman、zlib、libfdt、Ninja、Meson、Python venv 和 packaging 开发环境。本轮使用系统软件包提供这些依赖。

```sh
cd /mnt/e/NKUOS/code
python3 tools/check_a.py
python3 tools/prepare_a_qemu.py
python3 tools/debug_a.py
```

第一步同时记录正式源码的链接结果、宿主检查和 11 组 QEMU 结果，并准备最后一个 probe 镜像。第二步构建或复用仓库外的调试 QEMU。第三步从前两步的 JSON 读取实际镜像路径，自动完成两个 GDB 的操作。调试依赖这些临时 ELF；清除缓存后按上述顺序重新生成。

原始整套评分另行执行：

```sh
make grade
```

Makefile 使用固定 `/tmp/lab5_grade`，评分串行运行。QEMU 运行脚本使用明确的 `-kernel` 和固件路径，以适配本机 OpenSBI。正式 Makefile 保持原启动配置，参数转换集中在独立验证脚本。

WSL 重启会清理 `/tmp`，本轮首次下载的 QEMU 源包因此丢失；随后将源码、构建产物和临时 ELF 统一放到 `~/.cache/nkuos-lab5/`。解包时跳过包含绝对符号链接的 EDK2 固件源码目录，RISC-V 固件仍使用上述系统安装路径。构建记录见 [qemu-debug-build.log](../evidence/A-lab5/qemu-debug-build.log)。

## 9. 与操作系统原理的对应

| 实验内容 | 原理含义 | 本轮具体表现 |
| --- | --- | --- |
| ECALL / SRET | 受控进入内核和恢复执行 | CPU 记录原 PC、原特权级；内核分发服务，再恢复到下一条用户指令 |
| 系统调用 ABI | 用户程序与内核间的二进制接口 | a0 复用为编号和结果，a1～a5 为参数，接口固定寄存器和类型宽度 |
| 内核栈与现场 | 特权边界内保存可恢复执行状态 | sscratch 引导换栈，288 字节现场保存 GPR 和 CSR |
| 嵌套异常 | 内核执行期间仍可能再次陷入 | 独立内层现场，返回时恢复外层 current->tf |
| 用户权限隔离 | 用户程序不能直接访问内核映射或特权操作 | 高地址读触发权限缺页，用户读 CSR 和执行 SRET 触发非法指令 |
| 延迟退出 | 在统一执行边界处理异步退出请求 | PF_EXITING 在外层用户返回处检查并调用 do_exit |
| 时钟与调度请求 | 周期事件驱动处理器分配 | 中断续订并设置 need_resched，返回用户态前进入调度接口 |
| TCG helper | 模拟器实现指令语义的一种方式 | 翻译生成 helper 调用，执行阶段修改 CPURISCVState 中的状态 |

本轮使用单 hart，并在 trap 返回边界发出调度和退出操作。一般操作系统还需要处理中断并发、内核抢占、等待队列、跨核可见性和更完整的异常恢复。用户指针检查最终需要结合具体服务的读写语义、长度和进程地址空间，A 的分发表校验只处理调用号本身。

本实验尚未展开的原理还包括文件描述符与文件系统执行程序、完整信号机制、可重启系统调用、基于文件的按需调页与页面置换、多核调度及跨核 TLB 刷新、进程凭据和访问控制。
