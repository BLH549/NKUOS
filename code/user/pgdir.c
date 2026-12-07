#include <stdio.h>
#include <ulib.h>

/* 从用户态请求输出当前活动页表，验证 SYS_pgdir 的分发与页表遍历。 */
int
main(void) {
    cprintf("I am %d, print pgdir.\n", getpid());
    print_pgdir();
    cprintf("pgdir pass.\n");
    return 0;
}

