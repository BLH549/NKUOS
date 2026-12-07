#include <error.h>
#include <stdio.h>
#include <ulib.h>

asm(".pushsection .rodata\n"
    "exec_image_start:\n"
    ".incbin \"obj/__user_execimage.out\"\n"
    "exec_image_end:\n"
    ".popsection\n");
extern const unsigned char exec_image_start[], exec_image_end[];

int main(void)
{
    static const char name[] = "execimage";
    static const unsigned char malformed[128];
    size_t size = (uintptr_t)exec_image_end - (uintptr_t)exec_image_start;

    /* 验证非法地址和 ELF 被拒绝时，当前程序仍能继续执行。 */
    int pid = getpid();
    assert(exec(name, sizeof(name) - 1, NULL, size) == -E_INVAL);
    assert(exec(name, sizeof(name) - 1, malformed, sizeof(malformed)) == -E_INVAL_ELF);
    assert(getpid() == pid);

    int child = fork();
    assert(child >= 0);
    if (child == 0) {
        int ret = exec(name, sizeof(name) - 1, exec_image_start, size);
        panic("exec returned to the old program: %d", ret);
    }

    /* 新程序把自己的 PID 作为退出码交回，父进程可据此检查身份未变。 */
    int status = 0;
    assert(waitpid(child, &status) == 0 && status == child);
    cprintf("exectest pass.\n");
    return 0;
}
