#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <assert.h>
#include <error.h>

//lab5 function1 2412235
/* arg[0] 是用户退出码。do_exit 记录退出码并交出 CPU，正常情况下不会返回。 */
static int sys_exit(uint64_t arg[]) {
    return do_exit((int)arg[0]);
}

/* 普通 fork 无用户参数。传入陷入时保存的用户 sp 和 trapframe，
 * 内核此时正在使用内核栈。父进程得到子 PID 或负错误码。 */
static int sys_fork(uint64_t arg[]) {
    (void)arg;
    return do_fork(0, current->tf->gpr.sp, current->tf);
}

/* arg[0] 是目标 PID，0 表示任意子进程。arg[1] 是可选的退出码存储地址，
 * 交给 do_wait 校验和写回。返回 0 或负错误码。 */
static int sys_wait(uint64_t arg[]) {
    return do_wait((int)arg[0], (int *)arg[1]);
}

/* arg[0..3] 依次是名称地址、名称长度、ELF 缓冲区地址和字节数。
 * do_execve 校验地址并装载。成功时本次陷入的返回现场已经指向新程序，
 * 失败时负错误码会经原现场传回调用者。 */
static int sys_exec(uint64_t arg[]) {
    return do_execve((const char *)arg[0], (size_t)arg[1],
                     (unsigned char *)arg[2], (size_t)arg[3]);
}

/* 请求在返回用户态前重新调度，无用户参数，返回 0。 */
static int sys_yield(uint64_t arg[]) {
    (void)arg;
    return do_yield();
}

/* arg[0] 是目标 PID，do_kill 提交退出请求并返回 0 或负错误码。 */
static int sys_kill(uint64_t arg[]) {
    return do_kill((int)arg[0]);
}

/* 无用户参数，直接返回当前 PCB 的 PID。 */
static int sys_getpid(uint64_t arg[]) {
    (void)arg;
    return current->pid;
}

/* arg[0] 是要写入控制台的字符，输出后返回 0。 */
static int sys_putc(uint64_t arg[]) {
    cputchar((int)arg[0]);
    return 0;
}

/* 无用户参数，打印 satp 指向的活动页表，完成后返回 0。 */
static int sys_pgdir(uint64_t arg[]) {
    (void)arg;
    print_pgdir();
    return 0;
}

/* 以系统调用号为下标的稀疏表，值为空的槽位表示本实验未接入的接口。 */
static int (*const syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

/* 从 current->tf 取系统调用号和参数。Lab 5 ABI 用 a0 传调用号，
 * a1 至 a5 传参数，返回值通过 trapframe 的 a0 交给用户程序。 */
void syscall(void) {
    assert(current != NULL && current->tf != NULL);
    struct trapframe *tf = current->tf;
    uint64_t number = tf->gpr.a0;
    int result = -E_INVAL;

    /* 先按完整 64 位检查表边界，再确认槽位有效。提前转成 int 可能截掉
     * 调用号的高位，把非法编号误识别为有效调用。 */
    if (number < NUM_SYSCALLS && syscalls[number] != NULL) {
        uint64_t arg[] = {tf->gpr.a1, tf->gpr.a2, tf->gpr.a3,
                          tf->gpr.a4, tf->gpr.a5};
        result = syscalls[number](arg);
    }
    /* 按 XLEN 对有符号 int 结果做符号扩展。exec 成功时 tf 指向同一块
     * 已重写的 trapframe，写入 a0 后将按其中的新 epc 和 sp 返回。 */
    tf->gpr.a0 = (intptr_t)result;
}
