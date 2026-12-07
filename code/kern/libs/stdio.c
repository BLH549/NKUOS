#include <defs.h>
#include <stdio.h>
#include <console.h>

/* HIGH level console I/O */

/* 内核格式化器的字符回调，向控制台输出 c 并累计字符数。 */
static void
cputch(int c, int *cnt)
{
    cons_putc(c);
    (*cnt)++;
}

/* 按 fmt 和可变参数列表 ap 输出到内核控制台，返回字符数。 */
int vcprintf(const char *fmt, va_list ap)
{
    int cnt = 0;
    vprintfmt((void *)cputch, &cnt, fmt, ap);
    return cnt;
}

/* 内核可变参数格式化输出入口，将参数列表交给 vcprintf。 */
int cprintf(const char *fmt, ...)
{
    va_list ap;
    int cnt;
    va_start(ap, fmt);
    cnt = vcprintf(fmt, ap);
    va_end(ap);
    return cnt;
}

/* 向控制台输出一个字符，用户 SYS_putc 的内核处理函数也调用此入口。 */
void cputchar(int c)
{
    cons_putc(c);
}

/* 输出字符串 str 并追加换行，返回输出的字符总数。 */
int cputs(const char *str)
{
    int cnt = 0;
    char c;
    while ((c = *str++) != '\0')
    {
        cputch(c, &cnt);
    }
    cputch('\n', &cnt);
    return cnt;
}

/* 轮询控制台直到得到非零字符，供内核监控器读取输入。 */
int getchar(void)
{
    int c;
    while ((c = cons_getc()) == 0)
        /* do nothing */;
    return c;
}
