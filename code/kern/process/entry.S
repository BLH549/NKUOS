#include <riscv.h>

.text
.globl kernel_thread_entry
kernel_thread_entry:        # void kernel_thread(void)
	# Keep the initial trapframe at the top of the kernel stack intact.
	addi sp, sp, -36 * REGBYTES
	csrsi sstatus, SSTATUS_SIE
	move a0, s1
	jalr s0

	jal do_exit
