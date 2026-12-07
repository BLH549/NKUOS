#include <stdio.h>
#include <ulib.h>

/* 保留的软中断样例，当前 RISC-V 路径以 exit(0) 验证正常进程退出。 */
int
main(void) {
	// Never mind
    // asm volatile("int $14");
    exit(0);
    panic("FAIL: T.T\n");
}

