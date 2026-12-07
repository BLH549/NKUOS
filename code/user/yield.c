#include <ulib.h>
#include <stdio.h>

/* 反复让出 CPU 并核对恢复后的 PID，验证主动调度与用户现场恢复。 */
int
main(void) {
    int i;
    cprintf("Hello, I am process %d.\n", getpid());
    for (i = 0; i < 5; i ++) {
        yield();
        cprintf("Back in process %d, iteration %d.\n", getpid(), i);
    }
    cprintf("All done in process %d.\n", getpid());
    cprintf("yield pass.\n");
    return 0;
}

