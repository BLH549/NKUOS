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
#include <sync.h>
#include <sbi.h>
#include <proc.h>

#define TICK_NUM 100

static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
#ifdef DEBUG_GRADE
    cprintf("End of Test.\n");
    panic("EOT: kernel seems ok.");
#endif
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S */
void idt_init(void)
{
    extern void __alltraps(void);
    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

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

//lab6 function1-2 2413575 update interrupt_handler
void interrupt_handler(struct trapframe *tf)
{
    uintptr_t cause = (tf->cause << 1) >> 1;
    switch (cause)
    {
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
        /* 1) 预约下一次 SBI 定时事件，保证时钟节拍持续触发；
         * 2) 递增全局 ticks（供 sys_gettime 以 ticks * 10 ms 返回）；
         * 3) 若 current 有效，统一经 sched_class_proc_tick(current) 交由当前
         *    调度类（RR 或 Stride）扣减时间片并在耗尽时置位 need_resched。
         * 注意：此处不调用 print_ticks()，避免 -DDEBUG_GRADE 下在 100 ticks 时
         * 触发 panic 而中断需要 >200 ticks 的 priority 调度测试。 */
        clock_set_next_event();
        ticks++;
        if (current != NULL)
        {
            sched_class_proc_tick(current);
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
        print_trapframe(tf);
        break;
    }
}

void kernel_execve_ret(struct trapframe *tf, uintptr_t kstacktop);


//lab5 请补充你在lab5中的代码
void exception_handler(struct trapframe *tf)
{
    switch (tf->cause)
    {
    case CAUSE_USER_ECALL:
        /* ecall 固定为 32 位指令；先推进 epc 再分发系统调用，
         * 保证父进程与 fork 子进程返回用户态后都从下一条指令继续执行。 */
        tf->epc += 4;
        syscall();
        break;
    case CAUSE_BREAKPOINT:
        if (trap_in_kernel(tf))
        {
            /* 兼容 S 态经 ebreak（a7=10, a0=SYS_exec）触发的 kernel_execve 路径 */
            if (tf->gpr.a7 == 10 && tf->gpr.a0 == SYS_exec && current != NULL)
            {
                tf->epc += 4;
                syscall();
                kernel_execve_ret(tf, current->kstack + KSTACKSIZE);
            }
            cprintf("Exception type: breakpoint\n");
            cprintf("ebreak caught at 0x%016lx\n", (unsigned long)tf->epc);
            unsigned short insn = *(const unsigned short *)tf->epc;
            tf->epc += (insn & 3) == 3 ? 4 : 2;
        }
        else
        {
            cprintf("Exception type: breakpoint\n");
            print_trapframe(tf);
            if (current != NULL)
            {
                current->flags |= PF_EXITING;
            }
        }
        break;
    case CAUSE_ILLEGAL_INSTRUCTION:
        cprintf("Exception type: Illegal instruction\n");
        if (trap_in_kernel(tf))
        {
            cprintf("Illegal instruction caught at 0x%016lx\n", (unsigned long)tf->epc);
            unsigned short insn = *(const unsigned short *)tf->epc;
            tf->epc += (insn & 3) == 3 ? 4 : 2;
        }
        else
        {
            print_trapframe(tf);
            if (current != NULL)
            {
                current->flags |= PF_EXITING;
            }
        }
        break;
    case CAUSE_MISALIGNED_FETCH:
        cprintf("Instruction address misaligned\n");
        goto unhandled_exc;
    case CAUSE_FETCH_ACCESS:
        cprintf("Instruction access fault\n");
        goto unhandled_exc;
    case CAUSE_MISALIGNED_LOAD:
        cprintf("Load address misaligned\n");
        goto unhandled_exc;
    case CAUSE_LOAD_ACCESS:
        cprintf("Load access fault\n");
        goto unhandled_exc;
    case CAUSE_MISALIGNED_STORE:
        cprintf("Store/AMO address misaligned\n");
        goto unhandled_exc;
    case CAUSE_STORE_ACCESS:
        cprintf("Store/AMO access fault\n");
        goto unhandled_exc;
    case CAUSE_SUPERVISOR_ECALL:
        cprintf("Environment call from S-mode\n");
        goto unhandled_exc;
    case CAUSE_HYPERVISOR_ECALL:
        cprintf("Environment call from H-mode\n");
        goto unhandled_exc;
    case CAUSE_MACHINE_ECALL:
        cprintf("Environment call from M-mode\n");
        goto unhandled_exc;
    case CAUSE_FETCH_PAGE_FAULT:
        cprintf("Instruction page fault\n");
        goto unhandled_exc;
    case CAUSE_LOAD_PAGE_FAULT:
        cprintf("Load page fault\n");
        goto unhandled_exc;
    case CAUSE_STORE_PAGE_FAULT:
        cprintf("Store/AMO page fault\n");
        goto unhandled_exc;
    default:
        cprintf("Unknown exception: cause %lu\n", (unsigned long)tf->cause);
    unhandled_exc:
        print_trapframe(tf);
        if (!trap_in_kernel(tf) && current != NULL)
        {
            current->flags |= PF_EXITING;
        }
        else
        {
            panic("unhandled exception");
        }
        break;
    }
}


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

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap() returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 * */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //    cputs("some trap");
    if (current == NULL)
    {
        trap_dispatch(tf);
    }
    else
    {
        struct trapframe *otf = current->tf;
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf);

        trap_dispatch(tf);

        current->tf = otf;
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
