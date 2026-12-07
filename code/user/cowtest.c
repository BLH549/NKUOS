#include <stdio.h>
#include <ulib.h>
#include <error.h>

/* 数据和退出码使用独立的页，便于分别观察用户写入和内核写回。 */
static volatile int cow_value __attribute__((aligned(4096))) = 11;
static volatile int last_value __attribute__((aligned(4096))) = 17;
static int exit_status __attribute__((aligned(4096))) = -1;
static const int readonly_value = 53;

static void check_fork_isolation(void)
{
    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        assert(cow_value == 11);
        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0) {
            assert(cow_value == 11);
            cow_value = 33;
            exit(cow_value);
        }
        cow_value = 22;
        int status = 0;
        assert(waitpid(grandchild, &status) == 0 && status == 33);
        assert(cow_value == 22);
        exit(cow_value);
    }

    cow_value = 44;
    int status = 0;
    assert(waitpid(child, &status) == 0 && status == 22);
    assert(cow_value == 44);
    cprintf("cowtest: parent, child and grandchild writes are isolated.\n");
}

static void check_wait_writeback(void)
{
    int observer = fork();
    assert(observer >= 0);
    if (observer == 0) {
        for (int i = 0; i < 32; i++) {
            assert(*(volatile int *)&exit_status == -1);
            yield();
        }
        exit(0);
    }

    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        yield();
        exit(79);
    }
    assert(waitpid(child, &exit_status) == 0 && exit_status == 79);
    assert(waitpid(observer, &exit_status) == 0 && exit_status == 0);
    cprintf("cowtest: waitpid writes into the parent's page only.\n");
}

static void check_last_reference(void)
{
    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        assert(last_value == 17);
        exit(0);
    }

    /* 子进程释放映射后，父进程再次写入可以继续使用原物理页。 */
    assert(waitpid(child, NULL) == 0);
    last_value = 68;
    assert(last_value == 68);
    cprintf("cowtest: write after the other mapping is released.\n");
}

static void check_readonly(void)
{
    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        /* 用真实存储指令检查硬件权限，避开 C 对写 const 对象的优化。 */
        asm volatile("sw zero, 0(%0)" : : "r"(&readonly_value) : "memory");
        exit(-1);
    }
    assert(waitpid(child, (int *)(uintptr_t)&readonly_value) == -E_INVAL);
    int status = 0;
    assert(waitpid(child, &status) == 0 && status == -E_KILLED);
    assert(*(volatile const int *)&readonly_value == 53);
    cprintf("cowtest: original read-only mapping is protected.\n");
}

int main(void)
{
    check_fork_isolation();
    check_last_reference();
    check_wait_writeback();
    check_readonly();
    cprintf("cowtest pass.\n");
    return 0;
}
