#include <stdio.h>
#include <ulib.h>

static volatile int new_bss;

/* exectest 嵌入此 ELF。换入后检查新映像的 BSS 并返回当前 PID。 */
int main(void)
{
    assert(new_bss == 0);
    cprintf("execimage: running at the new ELF entry.\n");
    return getpid();
}
