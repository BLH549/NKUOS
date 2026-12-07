#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <proc.h>
#include <sync.h>
#include <sbi.h>

#define TICK_NUM 100

/* 打印定时中断的周期性计数提示。 */
static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
}

/* 安装 S 态 trap 的入口并初始化内核访问用户数据所需的状态。 */
void idt_init(void)
{
    extern void __alltraps(void);
    /* 内核执行期间用 sscratch=0 表示下次陷入沿用当前内核栈。 */
    write_csr(sscratch, 0);
    /* stvec 指向统一的汇编入口，先保存现场，再根据 scause 分发。 */
    write_csr(stvec, &__alltraps);
    /* SUM 允许 S 态读写有相应权限的用户页，供系统调用检查后访问缓冲区。 */
    set_csr(sstatus, SSTATUS_SUM);
}

/* 检查帧中的 SPP，判断陷入前是 S 态还是 U 态。
 * 进入处理函数时 CPU 已在 S 态，须以保存的现场为准。 */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

/* 输出整份 trapframe，供异常定位与 GDB 观测交叉核对。 */
void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    // cprintf("trapframe at 0x%x\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

/* 逐个输出保存的通用寄存器，尤其便于检查用户 sp 和系统调用参数。 */
void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}

extern struct mm_struct *check_mm_struct;

//lab3 请补充你在lab3中的代码
/* 根据保存的中断原因分发异步事件。时钟路径预约下一次 tick 并请求调度。 */
static void interrupt_handler(struct trapframe *tf)
{
    uintptr_t cause = tf->cause & ~((uintptr_t)1 << (sizeof(uintptr_t) * 8 - 1));
    /* 各非时钟分支仅打印类型，并不确认或清除设备中断。 */
    switch (cause) {
    case IRQ_U_SOFT:
        cprintf("User software interrupt\n");
        break;
    case IRQ_S_SOFT:
        cprintf("Supervisor software interrupt\n");
        break;
    case IRQ_H_SOFT:
        cprintf("Hypervisor software interrupt\n");
        break;
    case IRQ_M_SOFT:
        cprintf("Machine software interrupt\n");
        break;
    case IRQ_U_TIMER:
        cprintf("User timer interrupt\n");
        break;
    case IRQ_S_TIMER:
        clock_set_next_event(); /* SBI 定时事件是一次性的，须预约下一次。 */
        /* 时钟中断只提交调度请求。外层用户陷入处理在返回前决定何时切换。 */
        if (current != NULL) {
            current->need_resched = 1;
        }
        if (++ticks % TICK_NUM == 0) {
            print_ticks();
        }
        break;
    case IRQ_H_TIMER:
        cprintf("Hypervisor timer interrupt\n");
        break;
    case IRQ_M_TIMER:
        cprintf("Machine timer interrupt\n");
        break;
    case IRQ_U_EXT:
        cprintf("User external interrupt\n");
        break;
    case IRQ_S_EXT:
        cprintf("Supervisor external interrupt\n");
        break;
    case IRQ_H_EXT:
        cprintf("Hypervisor external interrupt\n");
        break;
    case IRQ_M_EXT:
        cprintf("Machine external interrupt\n");
        break;
    case IRQ_COP:
        cprintf("Coprocessor interrupt\n");
        break;
    case IRQ_HOST:
        cprintf("Host interrupt\n");
        break;
    default:
        cprintf("Unknown interrupt: cause %lu\n", (unsigned long)cause);
        print_trapframe(tf);
        break;
    }
}

//lab5 function1 2412235
/* 处理 tf 描述的同步异常。用户 ecall 交给 syscall，其他异常根据来源
 * 决定继续执行、标记用户进程退出或报告内核错误。 */
void exception_handler(struct trapframe *tf)
{
    if (tf->cause == CAUSE_USER_ECALL) {
        /* sepc 保存 ecall 自身的地址。必须先推进 4 字节再分发，
         * 否则 sret 会重复执行这条指令，fork 子进程也会继承错误的返回地址。
         * 启用压缩指令时 ecall 仍固定为 32 位。 */
        tf->epc += 4;
        syscall();
        return;
    }

    if (!trap_in_kernel(tf) && tf->cause == CAUSE_STORE_PAGE_FAULT &&
        current != NULL && cow_handle_fault(current->mm, tf->tval) == 0) {
        /* stval 给出写入地址。映射修复后保持 epc，sret 会重试同一条写指令。 */
        return;
    }

    if (trap_in_kernel(tf) &&
        (tf->cause == CAUSE_ILLEGAL_INSTRUCTION || tf->cause == CAUSE_BREAKPOINT)) {
        cprintf("%s at 0x%016lx\n",
                tf->cause == CAUSE_BREAKPOINT ? "Breakpoint" : "Illegal instruction",
                (unsigned long)tf->epc);
        /* 保留 Lab 3 内核测试路径。低两位用于区分压缩指令与 32 位指令，
         * 因此跳过这类指令时需要按实际长度推进。 */
        unsigned short insn = *(const unsigned short *)tf->epc;
        tf->epc += (insn & 3) == 3 ? 4 : 2;
        return;
    }

    print_trapframe(tf);
    if (!trap_in_kernel(tf) && current != NULL) {
        /* 未处理的用户异常只先标记退出，
         * 由外层 trap 在返回用户态的边界统一调用 do_exit。 */
        current->flags |= PF_EXITING;
        return;
    }
    panic("unhandled exception");
}


/* scause 的最高位区分异步中断和同步异常，低位给出具体原因。 */
static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0)
    {
        // interrupts
        interrupt_handler(tf);
    }
    else
    {
        // exceptions
        exception_handler(tf);
    }
}

/* 汇编入口传入内核栈上的 trapframe。函数返回后，__trapret 按这份帧
 * 恢复现场并执行 sret。处理函数可以修改帧，从而改变用户返回值或执行入口。 */
void trap(struct trapframe *tf)
{
    if (current == NULL)
    {
        /* 启动早期还没有 current，直接分发，无进程现场需要登记。 */
        trap_dispatch(tf);
    }
    else
    {
        /* 暂时让 current->tf 指向本次陷入，供 syscall 和进程管理使用。
         * 保留外层的指针，避免嵌套的 S 态陷入覆盖它。 */
        struct trapframe *otf = current->tf;
        current->tf = tf;

        /* 在分发前记下陷入来源，exec 可能在处理中改写这份帧的 SPP。 */
        bool in_kernel = trap_in_kernel(tf);

        trap_dispatch(tf);

        current->tf = otf;
        /* 仅在原先来自 U 态的外层陷入准备返回时处理延迟退出与调度。
         * S 态嵌套处理先返回其内核调用点，避免打断尚未完成的内核操作。 */
        if (!in_kernel)
        {
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            if (current->need_resched)
            {
                schedule();
            }
        }
    }
}
