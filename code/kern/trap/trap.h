#ifndef __KERN_TRAP_TRAP_H__
#define __KERN_TRAP_TRAP_H__

#include <defs.h>

/* 按 x0 到 x31 的硬件编号保存通用寄存器，与汇编中的槽位一一对应。 */
struct pushregs
{
    uintptr_t zero; // x0 的固定零值，占位以便按编号索引
    uintptr_t ra;   // 函数返回地址
    uintptr_t sp;   // 被打断现场的栈指针
    uintptr_t gp;   // 全局数据寻址基准
    uintptr_t tp;   // 线程指针
    /* t0 至 t2 是调用者保存的临时寄存器。 */
    uintptr_t t0;
    uintptr_t t1;
    uintptr_t t2;
    uintptr_t s0;   // 被调用者保存，可作帧指针或新内核线程的入口
    uintptr_t s1;   // 被调用者保存，新内核线程用它暂存入口参数
    uintptr_t a0;   // Lab 5 系统调用号和返回值
    uintptr_t a1;   // 系统调用参数 1
    uintptr_t a2;   // 系统调用参数 2
    uintptr_t a3;   // 系统调用参数 3
    uintptr_t a4;   // 系统调用参数 4
    uintptr_t a5;   // 系统调用参数 5
    uintptr_t a6;   // 普通函数参数寄存器
    uintptr_t a7;   // 普通函数参数寄存器
    /* s2 至 s11 是被调用者保存的寄存器。 */
    uintptr_t s2;
    uintptr_t s3;
    uintptr_t s4;
    uintptr_t s5;
    uintptr_t s6;
    uintptr_t s7;
    uintptr_t s8;
    uintptr_t s9;
    uintptr_t s10;
    uintptr_t s11;
    /* t3 至 t6 同样是调用者保存的临时寄存器。 */
    uintptr_t t3;
    uintptr_t t4;
    uintptr_t t5;
    uintptr_t t6;
};

/* 陷入和异常返回共用的 36 槽现场。新进程也可用它构造首次执行状态。 */
struct trapframe
{
    struct pushregs gpr; // 陷入时的全部通用寄存器
    uintptr_t status;    // sstatus 快照，SPP/SPIE 决定返回特权级与中断状态
    uintptr_t epc;       // sepc 快照，恢复后 sret 从此地址执行
    uintptr_t tval;      // stval 快照，缺页时通常记录故障虚拟地址
    uintptr_t cause;     // scause 快照，最高位区分中断和异常
};

void trap(struct trapframe *tf);
void exception_handler(struct trapframe *tf);
void idt_init(void);
void print_trapframe(struct trapframe *tf);
void print_regs(struct pushregs *gpr);
bool trap_in_kernel(struct trapframe *tf);

#endif /* !__KERN_TRAP_TRAP_H__ */
