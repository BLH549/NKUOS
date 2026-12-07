#include <ulib.h>
#include <stdio.h>

/* 多次让出 CPU，给测试中的其他进程推进状态的机会。 */
void
do_yield(void) {
    yield();
    yield();
    yield();
    yield();
    yield();
    yield();
}

int parent, pid1, pid2;

/* child 1 保持运行，便于父进程进入等待状态。 */
void
loop(void) {
    cprintf("child 1.\n");
    while (1);
}

/* child 2 先终止等待中的父进程，再终止 child 1。 */
void
work(void) {
    cprintf("child 2.\n");
    do_yield();
    if (kill(parent) == 0) {
        cprintf("kill parent ok.\n");
        do_yield();
        if (kill(pid1) == 0) {
            cprintf("kill child1 ok.\n");
            exit(0);
        }
    }
    exit(-1);
}

/* 验证正在 waitpid 中睡眠的父进程可被 kill 唤醒并退出，其子进程由 init 接管。 */
int
main(void) {
    parent = getpid();
    if ((pid1 = fork()) == 0) {
        loop();
    }

    assert(pid1 > 0);

    if ((pid2 = fork()) == 0) {
        work();
    }
    if (pid2 > 0) {
        cprintf("wait child 1.\n");
        /* 父进程等待仍在运行的 child 1，child 2 会向它提交退出请求。 */
        waitpid(pid1, NULL);
        panic("waitpid %d returns\n", pid1);
    }
    else {
        kill(pid1);
    }
    panic("FAIL: T.T\n");
}

