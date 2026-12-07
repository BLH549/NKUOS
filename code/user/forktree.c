#include <ulib.h>
#include <stdio.h>
#include <string.h>

#define DEPTH 4

void forktree(const char *cur);

/* 为当前路径派生一个分支。达到深度上限时结束递归。 */
void
forkchild(const char *cur, char branch) {
    char nxt[DEPTH + 1];

    if (strlen(cur) >= DEPTH)
        return;

    snprintf(nxt, DEPTH + 1, "%s%c", cur, branch);
    if (fork() == 0) {
        forktree(nxt);
        yield();
        exit(0);
    }
}

/* 输出当前节点的 PID 和路径，并分别尝试派生左右子树。 */
void
forktree(const char *cur) {
    cprintf("%04x: I am '%s'\n", getpid(), cur);

    forkchild(cur, '0');
    forkchild(cur, '1');
}

/* 从空路径开始构造测试进程树，观察父进程先退出时的孤儿过继。 */
int
main(void) {
    forktree("");
    return 0;
}

