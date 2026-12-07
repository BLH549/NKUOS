#include <stdio.h>
#include <ulib.h>

/* 尝试读取用户范围之外的地址，验证非法用户访存由 trap 路径处理。 */
int
main(void) {
    cprintf("I read %08x from 0xfac00000!\n", *(unsigned *)0xfac00000);
    panic("FAIL: T.T\n");
}

