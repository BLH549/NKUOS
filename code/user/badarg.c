#include <stdio.h>
#include <ulib.h>

/* 验证 waitpid 对非法 PID 和退出码地址的检查，再用合法参数回收子进程。 */
int
main(void) {
    int pid, exit_code;
    if ((pid = fork()) == 0) {
        cprintf("fork ok.\n");
        int i;
        for (i = 0; i < 10; i ++) {
            yield();
        }
        exit(0xbeaf);
    }
    assert(pid > 0);
    /* 先尝试非法 PID 和非法输出地址，随后仍应能用合法地址取得退出码。 */
    assert(waitpid(-1, NULL) != 0);
    assert(waitpid(pid, (void *)0xC0000000) != 0);
    assert(waitpid(pid, &exit_code) == 0 && exit_code == 0xbeaf);
    cprintf("badarg pass.\n");
    return 0;
}

