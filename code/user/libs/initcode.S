.text
.globl _start
_start:
    /* ELF 默认入口。内核已设置用户 sp，经 sret 到此后进入 C 运行入口 umain。 */
    call umain
1:  j 1b
