#include <defs.h>
#include <assert.h>
#include <error.h>
#include <proc.h>
#include <trap.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <riscv.h>

extern void exception_handler(struct trapframe *tf);

/* 输出评分脚本识别的通过标记。 */
static void lab5_pass(const char *name)
{
    cprintf("[Test %s] PASS\n", name);
}

/* 在 proc_init 末尾核对 idle/init 的身份、亲缘、状态和初始调度现场。 */
void test_lab5_process_create(void)
{
    assert(current == idleproc);
    assert(idleproc != NULL && idleproc->pid == 0);
    assert(idleproc->state == PROC_RUNNABLE);
    assert(idleproc->mm == NULL && idleproc->tf == NULL);
    assert(initproc != NULL && initproc->pid == 1);
    assert(initproc->parent == idleproc);
    assert(initproc->state == PROC_RUNNABLE);
    assert(initproc->context.ra != 0 && initproc->context.sp != 0);
    lab5_pass("Process Create");
}

/* 在 init_main 开头模拟用户 ecall，检查 PC 推进、a0 返回值和非法调用号。 */
void test_lab5_syscall(void)
{
    /* 保存 init 的真实现场指针，用临时帧模拟系统调用，测试结束后恢复。 */
    struct trapframe tf;
    struct trapframe *old = current->tf;
    memset(&tf, 0, sizeof(tf));
    tf.cause = CAUSE_USER_ECALL;
    tf.epc = 0x1000;
    tf.gpr.a0 = SYS_getpid;
    current->tf = &tf;
    exception_handler(&tf);
    assert(tf.epc == 0x1004);
    assert((int)tf.gpr.a0 == current->pid);
    tf.gpr.a0 = 0;
    exception_handler(&tf);
    assert((int)tf.gpr.a0 == -E_INVAL);
    current->tf = old;
    lab5_pass("Syscall");
}

/* 检查主动调度标志，以及无效 kill 和无匹配子进程的 wait 返回码。 */
void test_lab5_process_control(void)
{
    current->need_resched = 0;
    assert(do_yield() == 0 && current->need_resched);
    current->need_resched = 0;

    assert(do_kill(-1) == -E_INVAL);
    assert(do_wait(-1, NULL) == -E_BAD_PROC);
    lab5_pass("Process Control");
}
