#include <riscv.h>

.text
.globl kernel_thread_entry
kernel_thread_entry:        # void kernel_thread(void)
	/* kernel_thread 将 fn 和 arg 分别保存在 s0、s1，首次 sret 后从这里取出。
	 * 先把活跃栈移到初始帧下方，再开中断，保留栈顶供首次 exec 重建现场。 */
	addi sp, sp, -36 * REGBYTES
	csrsi sstatus, SSTATUS_SIE
	move a0, s1
	jalr s0

	/* fn 的返回值留在 a0，直接作为当前内核线程的退出码。 */
	jal do_exit
