#include <stdio.h>
#include <ulib.h>

/* 验证首个程序已进入用户态，并可通过 getpid 和字符输出系统调用请求服务。 */
int
main(void) {
    cprintf("Hello world!!.\n");
    cprintf("I am process %d.\n", getpid());
    cprintf("hello pass.\n");
    return 0;
}

