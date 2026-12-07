#include <defs.h>
#include <syscall.h>
#include <stdio.h>
#include <ulib.h>

/* 把 error_code 交给内核，退出后由父进程回收。
 * 下方的报错与循环用于处理系统调用意外返回的情况。 */
void
exit(int error_code) {
    sys_exit(error_code);
    cprintf("BUG: exit failed.\n");
    while (1);
}

/* 派生当前进程，父子从同一调用点继续，并按返回值区分各自身份。 */
int
fork(void) {
    return sys_fork();
}

/* 回收任意一个退出的子进程，省略退出码存储。 */
int
wait(void) {
    return sys_wait(0, NULL);
}

/* 回收指定子进程，store 非空时接收退出码。结果由内核返回。 */
int
waitpid(int pid, int *store) {
    return sys_wait(pid, store);
}

/* 以 binary/size 指定的内存 ELF 替换当前映像。成功后直接执行新程序，
 * 失败时原程序收到负错误码。name/len 指定新进程名。 */
int
exec(const char *name, size_t len, const unsigned char *binary, size_t size) {
    return sys_exec(name, len, binary, size);
}

/* 主动请求重新调度，恢复运行后从调用点继续。 */
void
yield(void) {
    sys_yield();
}

/* 向目标 PID 提交退出请求，返回 0 或内核错误码。 */
int
kill(int pid) {
    return sys_kill(pid);
}

/* 获取本进程的 PID。 */
int
getpid(void) {
    return sys_getpid();
}

/* 请求内核输出当前活动页表，用于观察地址空间和权限。 */
void
print_pgdir(void) {
    sys_pgdir();
}

