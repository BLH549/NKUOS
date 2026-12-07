#include <riscv.h>

    .altmacro
    .align 2
    /* 保存陷入前的寄存器与 CSR，在内核栈上建立 36 个 XLEN 槽位的 trapframe。
     * 完成时 sp 指向这份帧，布局与 trap.h 中的结构体一致。 */
    .macro SAVE_ALL
    LOCAL _restore_kernel_sp
    LOCAL _save_context

    /* U 态运行时 sscratch 存内核栈顶。一次交换即可切到内核栈，
     * 同时保住用户 sp。S 态陷入时交换得到 0，须取回刚存入的内核 sp。 */
    csrrw sp, sscratch, sp
    bnez sp, _save_context

_restore_kernel_sp:
    csrr sp, sscratch
_save_context:
    addi sp, sp, -36 * REGBYTES
    /* 先保存通用寄存器，让后续读取 CSR 时可安全使用临时寄存器。
     * x2 是陷入前的 sp，值已在 sscratch 中，随后单独填进第 2 槽。 */
    STORE x0, 0*REGBYTES(sp)
    STORE x1, 1*REGBYTES(sp)
    STORE x3, 3*REGBYTES(sp)
    STORE x4, 4*REGBYTES(sp)
    STORE x5, 5*REGBYTES(sp)
    STORE x6, 6*REGBYTES(sp)
    STORE x7, 7*REGBYTES(sp)
    STORE x8, 8*REGBYTES(sp)
    STORE x9, 9*REGBYTES(sp)
    STORE x10, 10*REGBYTES(sp)
    STORE x11, 11*REGBYTES(sp)
    STORE x12, 12*REGBYTES(sp)
    STORE x13, 13*REGBYTES(sp)
    STORE x14, 14*REGBYTES(sp)
    STORE x15, 15*REGBYTES(sp)
    STORE x16, 16*REGBYTES(sp)
    STORE x17, 17*REGBYTES(sp)
    STORE x18, 18*REGBYTES(sp)
    STORE x19, 19*REGBYTES(sp)
    STORE x20, 20*REGBYTES(sp)
    STORE x21, 21*REGBYTES(sp)
    STORE x22, 22*REGBYTES(sp)
    STORE x23, 23*REGBYTES(sp)
    STORE x24, 24*REGBYTES(sp)
    STORE x25, 25*REGBYTES(sp)
    STORE x26, 26*REGBYTES(sp)
    STORE x27, 27*REGBYTES(sp)
    STORE x28, 28*REGBYTES(sp)
    STORE x29, 29*REGBYTES(sp)
    STORE x30, 30*REGBYTES(sp)
    STORE x31, 31*REGBYTES(sp)

    /* 取出原 sp 的同时清零 sscratch，使嵌套的 S 态陷入沿用当前内核栈。
     * 保存 sstatus、sepc、stval（CSR 0x143）和 scause 供 C 层判断。 */
    csrrw s0, sscratch, x0
    csrr s1, sstatus
    csrr s2, sepc
    csrr s3, 0x143
    csrr s4, scause

    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm

    /* 从 sp 指向的 trapframe 恢复通用寄存器和返回所需的 CSR。
     * 普通陷入、fork 子进程和首次启动用户程序共用这段路径。 */
    .macro RESTORE_ALL

    #lab3：填写你在lab3中实现的代码，并进行修改补充
    #lab3 function1 2412235: U/S return and sscratch stack convention.
    /* 根据帧中 SPP 选择返回路径。返回 U 态时将帧上方的内核栈顶写回
     * sscratch，供下次陷入换栈。返回 S 态时保持 sscratch 为 0。 */
    LOAD t0, 32*REGBYTES(sp)
    LOAD t1, 33*REGBYTES(sp)
    andi t2, t0, SSTATUS_SPP
    csrw sscratch, zero
    bnez t2, 1f
    addi t2, sp, 36 * REGBYTES
    csrw sscratch, t2
1:
    /* 恢复途中先保持 SIE 清零，避免使用尚未恢复完整的现场响应中断。
     * 最后的 sret 会根据 SPIE 恢复 SIE，并从 sepc 取下一条指令。 */
    andi t0, t0, ~SSTATUS_SIE
    csrw sstatus, t0
    csrw sepc, t1

    LOAD x1, 1*REGBYTES(sp)
    LOAD x3, 3*REGBYTES(sp)
    LOAD x4, 4*REGBYTES(sp)
    LOAD x5, 5*REGBYTES(sp)
    LOAD x6, 6*REGBYTES(sp)
    LOAD x7, 7*REGBYTES(sp)
    LOAD x8, 8*REGBYTES(sp)
    LOAD x9, 9*REGBYTES(sp)
    LOAD x10, 10*REGBYTES(sp)
    LOAD x11, 11*REGBYTES(sp)
    LOAD x12, 12*REGBYTES(sp)
    LOAD x13, 13*REGBYTES(sp)
    LOAD x14, 14*REGBYTES(sp)
    LOAD x15, 15*REGBYTES(sp)
    LOAD x16, 16*REGBYTES(sp)
    LOAD x17, 17*REGBYTES(sp)
    LOAD x18, 18*REGBYTES(sp)
    LOAD x19, 19*REGBYTES(sp)
    LOAD x20, 20*REGBYTES(sp)
    LOAD x21, 21*REGBYTES(sp)
    LOAD x22, 22*REGBYTES(sp)
    LOAD x23, 23*REGBYTES(sp)
    LOAD x24, 24*REGBYTES(sp)
    LOAD x25, 25*REGBYTES(sp)
    LOAD x26, 26*REGBYTES(sp)
    LOAD x27, 27*REGBYTES(sp)
    LOAD x28, 28*REGBYTES(sp)
    LOAD x29, 29*REGBYTES(sp)
    LOAD x30, 30*REGBYTES(sp)
    LOAD x31, 31*REGBYTES(sp)

    /* 前面的 load 都以当前 sp 为帧基址，因此最后才恢复被中断现场的 sp。 */
    LOAD x2, 2*REGBYTES(sp)
    .endm

    .globl __alltraps
__alltraps:
    SAVE_ALL

    #lab3:填写你在lab3中实现的代码
    #lab3 function1 2412235: 将帧地址作为第一个参数传给 trap(tf)。
    mv a0, sp
    jal trap
    /* trap 返回后，按调用约定 sp 仍指向本次帧。处理函数写入帧中的
     * a0 或 epc 将在下方恢复为用户可见的寄存器状态。 */

    .globl __trapret
__trapret:
    RESTORE_ALL
    /* 硬件根据恢复的 SPP 选择 U/S 态，并跳转到 sepc。 */
    sret
 
    .globl forkrets
forkrets:
    /* a0 指向 copy_thread 或 load_icode 准备的现场。将它用作栈顶，
     * 直接进入统一的返回入口。成功后执行流从该帧指定的入口开始。 */
    move sp, a0
    j __trapret
