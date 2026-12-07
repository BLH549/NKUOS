#include <stdio.h>
#include <ulib.h>

/* 从虚拟地址 0 读取，验证未映射用户页引起的读缺页及退出处理。 */
int
main(void) {
    cprintf("I read %8x from 0.\n", *(unsigned int *)0);
    panic("FAIL: T.T\n");
}

