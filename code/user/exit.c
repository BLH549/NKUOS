#include <stdio.h>
#include <ulib.h>

int magic = -0x10384;

/* 验证 fork 的父子返回值、子进程退出码传递，以及 waitpid 只回收一次。 */
int
main(void) {
    int pid, code;
    cprintf("I am the parent. Forking the child...\n");
    /* 返回 0 的一侧是子进程，通过多次 yield 让父进程有机会先进入等待。 */
    if ((pid = fork()) == 0) {
        cprintf("I am the child.\n");
        yield();
        yield();
        yield();
        yield();
        yield();
        yield();
        yield();
        exit(magic);
    }
    else {
        cprintf("I am parent, fork a child pid %d\n",pid);
    }
    assert(pid > 0);
    cprintf("I am the parent, waiting now..\n");

    /* 父进程读取退出码，重复等待同一 PID 应失败。 */
    assert(waitpid(pid, &code) == 0 && code == magic);
    assert(waitpid(pid, &code) != 0 && wait() != 0);
    cprintf("waitpid %d ok.\n", pid);

    cprintf("exit pass.\n");
    return 0;
}

