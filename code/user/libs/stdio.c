#include <defs.h>
#include <stdio.h>
#include <syscall.h>

/* 格式化器的逐字符回调。通过 sys_putc 进入内核输出 c，同时累计字符数。 */
static void
cputch(int c, int *cnt) {
    sys_putc(c);
    (*cnt) ++;
}

/* 根据 fmt 和已取出的可变参数 ap 格式化文本，逐字符发给 cputch，返回输出计数。 */
int
vcprintf(const char *fmt, va_list ap) {
    int cnt = 0;
    vprintfmt((void*)cputch, &cnt, fmt, ap);
    return cnt;
}

/* 用户程序的格式化输出入口，将可变参数交给 vcprintf 并返回输出计数。 */
int
cprintf(const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    int cnt = vcprintf(fmt, ap);
    va_end(ap);

    return cnt;
}

/* 逐字符输出 str，追加换行，返回包含换行的输出计数。 */
int
cputs(const char *str) {
    int cnt = 0;
    char c;
    while ((c = *str ++) != '\0') {
        cputch(c, &cnt);
    }
    cputch('\n', &cnt);
    return cnt;
}

