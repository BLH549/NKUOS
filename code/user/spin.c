#include <stdio.h>
#include <ulib.h>

/* 用不主动让出的子进程验证时钟调度、kill 的延迟退出和 waitpid 回收。 */
int
main(void) {
    int pid, ret;
    cprintf("I am the parent. Forking the child...\n");
    /* 子进程不调用 yield，父进程重新运行依赖时钟中断。 */
    if ((pid = fork()) == 0) {
        cprintf("I am the child. spinning ...\n");
        while (1);
    }
    cprintf("I am the parent. Running the child...\n");

    yield();
    yield();
    yield();

    cprintf("I am the parent.  Killing the child...\n");

    /* kill 提交退出意图，waitpid 等到子进程实际退出后完成回收。 */
    assert((ret = kill(pid)) == 0);
    cprintf("kill returns %d\n", ret);

    assert((ret = waitpid(pid, NULL)) == 0);
    cprintf("wait returns %d\n", ret);

    cprintf("spin may pass.\n");
    return 0;
}

