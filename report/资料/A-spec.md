# A：陷入与系统调用接口约定

匡航逸，2412235。分支：`lab5`。日期：2026-12-05。

代码路径从仓库根目录起算。实现说明见 [A-系统调用与异常返回.md](A-系统调用与异常返回.md)，提示词和迭代见 [A-prompts.md](A-prompts.md)。

## 1. 调用链与寄存器约定

```text
user/libs/syscall.c：a0=编号，a1～a5=参数，执行 ecall
  → kern/trap/trapentry.S：换栈并保存 36 个 XLEN 槽位
  → kern/trap/trap.c：识别 U 态 ECALL，保存的 epc += 4
  → kern/syscall/syscall.c：检查编号，调用 sys_*，将结果写入 a0
  → trap()：恢复外层 tf，处理 PF_EXITING 和 need_resched
  → __trapret：恢复 CSR、通用寄存器和 sp，执行 sret
```

采用框架已有 ABI：`a0` 同时作为调用号和返回值，`a1～a5` 作为五个参数槽。编号来源为 `code/libs/unistd.h`。所有指针和长度先按 RV64 宽度传递，接口中的 PID、字符和退出码再转换为 `int`。

## 2. syscall 与九个适配函数

源码：`code/kern/syscall/syscall.c`。

| 函数 | 输入与调用 | 返回和状态约定 |
| --- | --- | --- |
| `syscall()` | `current`、`current->tf` 有效；从保存的 a0 读取完整 64 位编号 | 检查编号小于表长且槽位非空；非法编号写回 `-E_INVAL`；正常结果按有符号 `int` 扩展到 XLEN，仅改写 tf 的 a0 |
| `sys_exit(arg)` | `arg[0]` 转为退出码，调用 `do_exit(code)` | 正常退出沿进程模块完成，调用者不再返回用户代码；保留底层返回类型 |
| `sys_fork(arg)` | 调用 `do_fork(0, current->tf->gpr.sp, current->tf)` | 原样传回父进程取得的 PID 或错误码；子进程返回值由复制现场的实现设置 |
| `sys_wait(arg)` | `arg[0]` 转 PID，`arg[1]` 转 `int *`，调用 `do_wait` | 底层检查目标进程及退出码存储区；适配层不解引用该指针 |
| `sys_exec(arg)` | 名称、名称长度、ELF 地址、ELF 长度依次取 `arg[0～3]` | 原样交给 `do_execve`；成功时新的现场决定执行入口，失败时传回错误码 |
| `sys_yield(arg)` | 调用 `do_yield()` | 返回其结果；调度请求由 trap 返回路径处理 |
| `sys_kill(arg)` | PID 取 `arg[0]`，调用 `do_kill` | 原样传回结果；目标进程的退出标记与唤醒由进程模块处理 |
| `sys_getpid(arg)` | 读取 `current->pid` | 返回当前 PID |
| `sys_putc(arg)` | 将 `arg[0]` 转字符参数交给 `cputchar` | 返回 0 |
| `sys_pgdir(arg)` | 调用 `print_pgdir()` | 打印当前活动页表，返回 0 |

分发表使用常量函数指针数组和指定下标初始化。支持的编号是 1、2、3、4、10、12、18、30、31。表内的 `SYS_clone=5` 等空项与表外编号均返回 `-E_INVAL`。先检查 64 位编号，再访问数组，避免 `0x100000012` 截断后误调用 `SYS_getpid=18`。

## 3. exception_handler 与 trap 返回路径

源码：`code/kern/trap/trap.c`、`code/kern/trap/trap.h`。

| 情况 | 处理约定 |
| --- | --- |
| `CAUSE_USER_ECALL` | ECALL 固定占 4 字节；先将保存的 epc 加 4，再调用 `syscall()`。即使编号非法，也从下一条用户指令继续 |
| S 态断点、非法指令 | 沿用 Lab3 调试分支；读取指令低两位区分 16/32 位，分别前进 2/4 字节 |
| 其他 U 态异常 | 输出现场，设置 `PF_EXITING`；外层 `trap()` 恢复 `current->tf` 后调用 `do_exit(-E_KILLED)` |
| 其他 S 态异常 | 输出现场并 panic，保留内核故障位置 |
| S 态定时中断 | 预约下一次时钟事件，增加 ticks，设置调度请求；每 100 ticks 输出计数并继续执行 |

`trap()` 用局部变量保存原 `current->tf`。嵌套 S 态异常返回时恢复外层用户现场；从 U 态返回前先处理退出标记，再处理调度请求。`exception_handler` 具有外部链接，与框架 `tools/test_lab5.c` 的调用方式一致。

## 4. 汇编保存与恢复

源码：`code/kern/trap/trapentry.S`。`struct trapframe` 位于 `code/kern/trap/trap.h`。

| 槽位 | 内容 |
| --- | --- |
| 0～31 | x0～x31，其中槽位 2 保存陷入前的 sp |
| 32 | sstatus |
| 33 | sepc |
| 34 | stval |
| 35 | scause |

RV64 下总大小为 `36 × 8 = 288` 字节，保持 16 字节栈对齐。

进入 U 态前，`sscratch` 保存该进程的内核栈顶。陷入时交换 `sp` 与 `sscratch`，取得内核栈并保存用户 sp；保存之后清零 `sscratch`。S 态运行期间 `sscratch=0`，再次陷入沿当前内核栈向下建立新现场。

`RESTORE_ALL` 读取保存的 `sstatus.SPP`：返回 U 态时，将 `tf + sizeof(*tf)` 写入 `sscratch`；返回 S 态时保持 `sscratch=0`。先恢复 sstatus 和 sepc，并清除 SIE，再恢复通用寄存器，最后恢复 sp。`sret` 从 SPIE 恢复 SIE，并依据 SPP 选择返回特权级。

## 5. 页分配前置与页表输出

`code/kern/mm/pmm.c::page_init()` 复用已迁移的 Lab2 实现：从 DTB 读取 RAM，检查基址、长度和溢出，截断管理上界，保留固件、内核及 Page 数组，将剩余完整页交给分配器。`npage` 为物理页号上界，描述符数量为 `npage-nbase`。

`code/kern/mm/default_pmm.c` 复用地址有序的 First-Fit：找到首个足够大的块，拆出所需页；释放时按地址插入，合并相邻前后块。链表尾部插入后结束遍历，空闲计数与链表总页数一致。`basic_check()`、`default_check()` 沿用原检查。

`code/kern/mm/pmm.c::print_pgdir()` 读取当前 satp。Sv39 模式下提取根表 PPN，按 L2、L1、L0 递归读取有效项。R/W/X 任一位存在时按叶子输出映射范围、物理基址和 `rwxu` 权限；非叶子继续下降。高半区地址按 bit38 符号扩展，支持当前根层 1 GiB 内核映射。遍历只读取页表。

## 6. 验证安排

| 层次 | 检查内容 |
| --- | --- |
| 宿主适配检查 | 九个系统调用、64 位指针与长度、负返回值、1019 个非法编号、除 a0 外的完整 trapframe 保持；启用 ASan/UBSan |
| 教师系统调用检查 | 使用原 `test_lab5_syscall()` 验证 getpid、epc 加 4、非法编号 |
| QEMU U 态检查 | 原包 hello、pgdir、softint、badsegment、faultread、faultreadkernel，以及寄存器、CSR、SRET、断点和高地址权限探针 |
| 嵌套与时钟 | U 态调用处理中触发四种 16/32 位 S 态异常；核对外层 tf 和 sscratch；带 DEBUG_GRADE 执行超过 100 次时钟中断 |
| 双 GDB | 来宾加载实际用户 ELF；宿主观察 ECALL/SRET 的 TCG 翻译与 helper 执行；核对 U→S→U、PC、sepc、a0 和 sp |

临时运行驱动位于 `code/tools/lab5_a_fixture.c`，由脚本复制到独立构建目录。其进程入口和 `do_*` 回调用于观察 A 的参数及返回边界。正式进程启动、ELF 替换、复制、调度和资源回收仍使用 B/C 的实现接口，整体验收记录写入独立日志。
