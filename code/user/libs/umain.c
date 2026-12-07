#include <ulib.h>

int main(void);

/* 用户入口桩交给 C 的启动函数。main 的返回值经 exit 变为父进程可取的退出码。 */
void
umain(void) {
    int ret = main();
    exit(ret);
}

