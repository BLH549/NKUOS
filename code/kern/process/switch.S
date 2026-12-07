#include <riscv.h>

//lab4 请补充你在lab4中的代码
    .text
    .globl switch_to
    .type switch_to, @function
switch_to:
    # a0/a1 分别指向旧/新 context；调用约定要求保留 s0-s11，ra 和 sp 决定返回位置与栈。
    # 恢复新线程后 ret 跳到其 ra；首次运行的 ra 由 copy_thread 设为 forkret。
    /* 槽位与 proc.h 中的 context 对应。这里发生在常规函数调用边界，
     * 由调用约定处理 caller-saved 寄存器，完整用户现场另存在 trapframe。 */
    # 保存调用点的返回地址与栈；旧线程再次被选中时会从 switch_to 调用后继续。
    STORE ra,  0*REGBYTES(a0)
    STORE sp,  1*REGBYTES(a0)
    STORE s0,  2*REGBYTES(a0)
    STORE s1,  3*REGBYTES(a0)
    STORE s2,  4*REGBYTES(a0)
    STORE s3,  5*REGBYTES(a0)
    STORE s4,  6*REGBYTES(a0)
    STORE s5,  7*REGBYTES(a0)
    STORE s6,  8*REGBYTES(a0)
    STORE s7,  9*REGBYTES(a0)
    STORE s8, 10*REGBYTES(a0)
    STORE s9, 11*REGBYTES(a0)
    STORE s10, 12*REGBYTES(a0)
    STORE s11, 13*REGBYTES(a0)

    # 保存完成后恢复目标现场；sp 切换到目标内核栈，ret 使用恢复的 ra。
    LOAD ra,  0*REGBYTES(a1)
    LOAD sp,  1*REGBYTES(a1)
    LOAD s0,  2*REGBYTES(a1)
    LOAD s1,  3*REGBYTES(a1)
    LOAD s2,  4*REGBYTES(a1)
    LOAD s3,  5*REGBYTES(a1)
    LOAD s4,  6*REGBYTES(a1)
    LOAD s5,  7*REGBYTES(a1)
    LOAD s6,  8*REGBYTES(a1)
    LOAD s7,  9*REGBYTES(a1)
    LOAD s8, 10*REGBYTES(a1)
    LOAD s9, 11*REGBYTES(a1)
    LOAD s10, 12*REGBYTES(a1)
    LOAD s11, 13*REGBYTES(a1)
    # 新线程首次切入时 ra 指向 forkret；运行过的线程则返回它之前的调用点。
    ret
    .size switch_to, .-switch_to
