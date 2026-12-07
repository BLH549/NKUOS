#include <stdio.h>
#include <ulib.h>

/* try to load the kernel's TSS selector into the DS register */

/* 保留的异常退出用例。当前 RISC-V 路径经用户 panic 验证退出和回收。 */
int
main(void) {
	// There is no such thing as TSS in RISC-V
    // asm volatile("movw $0x28,%ax; movw %ax,%ds");
    panic("FAIL: T.T\n");
}

