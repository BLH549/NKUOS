# Lab6 B 提示词与实现记录

负责人：匡航逸，2412235。日期：2026-12-26。接口约定见 [B-spec.md](B-spec.md)。

## 进程管理与 RR 实现提示词

```text
完成 RISC-V64 uCore Lab6 的分工 B，姓名匡航逸，学号 2412235。
仅修改 code/kern/process/proc.c 与 code/kern/schedule/default_sched.c。
保留其他成员的实现和分工，保留 lab6 注释，将 B 的 YOUR CODE 替换为 2412235。
先读取 Lab6 练习、RR 章节、proc.h、sched.h、entry.S、trapentry.S、sched.c 和教师测试。
进程管理参考本组 Lab5 提交 c78dbb8，按当前接口逐项迁移，不携带 COW 扩展。

1. alloc_proc 保留所有原 PCB 字段初始化。新增 rq=NULL、自环 run_link、time_slice=0，
   使用 skew_heap_init 清空斜堆节点，lab6_stride=0、lab6_priority=1，不提前入队。
2. 补齐 idle/init、内核线程、首次 trapframe、proc_run、fork、地址空间复制、ELF 装载、
   exec、wait、exit、yield、kill 与 cpu_idle。保留 KERNEL_EXECVE2 和 lab6_set_priority。
3. 当前 entry.S 直接调用线程函数。为内核线程设置位于初始 trapframe 下方的活动栈，
   通过 SPIE 恢复中断，避免 C 调用和定时中断覆盖初始帧。用户 fork 保留用户栈并返回 0。
4. proc_run 关中断更新 current、Sv39 satp 和上下文；刷新 TLB。
   创建成功后由 wakeup_proc 入队；创建失败清理全部已取得资源，保持 PID/父子链不变。
5. 校验 ELF 与用户缓冲区，按权限映射段、清零 BSS，栈底保留保护页。
   新地址空间准备成功再提交，装载失败保留旧地址空间。
6. wait 支持任意/指定子进程、退出码校验、睡眠和重查。exit 释放用户映像、置僵尸态、
   唤醒父进程、将孤儿交给 init；wait 再释放内核栈和 PCB。kill 采用延迟退出。
   回收检查只使用当前头文件提供的接口，不引用 kmalloc_arena_pages。
7. RR_init 初始化链表、计数和斜堆根，未设置有效最大时间片时使用 MAX_TIME_SLICE。
   RR_enqueue 尾插，断言节点未入队和 rq 为空；无效时间片补足，有效剩余值保留。
   RR_dequeue 校验归属，list_del_init，清空 rq，维护 proc_num。
   RR_pick_next 只选择队首，空队列返回 NULL，由框架负责随后出队。
   RR_proc_tick 只减少正时间片，耗尽置 need_resched，保留已有请求。
   导出名称为 RR_scheduler 的 default_sched_class。
8. 用真实源码验证字段初始化、分配失败、双进程轮转、时间片边界和错误队列操作。
   B 的两个源文件以 -Wall -Werror 编译。在临时副本补入测试依赖，运行用户程序和教师评分。
   保存环境、实际命令、依赖补丁、日志和原始 RR 数据；区分正式目录与临时副本结果。
9. 文档参照 Lab2 的接口与机制说明方式，使用客观理工科表述，避免第一人称和人物叙述。
   补齐 B 的 spec、实现分析、完整提示词、实际问题与修复、验证和手册六问。
   不修改答辩准备材料，不增加工具或模型元数据。
```

## 验证与修复记录

Lab6 的 ELF 常量、首次线程栈和队列默认时间片已按当前接口适配。两个源文件通过严格编译，RR 主机检查、PCB 与 fork 故障注入、11 个用户程序、GDB 时间片跟踪和页数守恒检查均通过。

QEMU 8.2 的启动过渡映射与前序内存实现作为临时集成依赖保存，原始评分记录了缺少 `stride_sched_class` 的链接错误。完整问题分析、命令和输出见 [B-PCB与RR调度.md](B-PCB与RR调度.md)。
