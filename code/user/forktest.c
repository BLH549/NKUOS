#include <ulib.h>
#include <stdio.h>

const int max_child = 32;

/* 连续派生多个短命子进程，随后逐个等待，验证创建、调度和回收的数量一致。 */
int
main(void) {
    int n, pid;
    /* 只有父进程继续循环创建，子进程在各自分支直接退出。 */
    for (n = 0; n < max_child; n ++) {
        if ((pid = fork()) == 0) {
            cprintf("I am child %d\n", n);
            exit(0);
        }
        assert(pid > 0);
    }

    if (n > max_child) {
        panic("fork claimed to work %d times!\n", n);
    }

    /* 按创建数量回收，最后再检查无额外子进程。 */
    for (; n > 0; n --) {
        if (wait() != 0) {
            panic("wait stopped early\n");
        }
    }

    if (wait() == 0) {
        panic("wait got too many\n");
    }

    cprintf("forktest pass.\n");
    return 0;
}

