/* Copied into user/ only in the A verification tree. */
#include <defs.h>
#include <stdio.h>
#include <ulib.h>
#include <unistd.h>
#include <error.h>
#include "../tools/lab5_a_case.h"

extern int a_check_registers(void);

__attribute__((noinline))
static int a_call(uintptr_t number, uintptr_t x1, uintptr_t x2,
                  uintptr_t x3, uintptr_t x4, uintptr_t x5)
{
    register uintptr_t a0 asm("a0") = number;
    register uintptr_t a1 asm("a1") = x1;
    register uintptr_t a2 asm("a2") = x2;
    register uintptr_t a3 asm("a3") = x3;
    register uintptr_t a4 asm("a4") = x4;
    register uintptr_t a5 asm("a5") = x5;
    asm volatile(".globl a_probe_ecall\na_probe_ecall:\necall"
                 : "+r"(a0)
                 : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5)
                 : "memory");
    return (int)a0;
}

int a_verify_snapshot(const uintptr_t *registers, uintptr_t saved_sp)
{
    for (unsigned i = 0; i < 32; i++) {
        uintptr_t expected = 0x24122000UL + i;
        if (i == 0) expected = 0;
        if (i == 2) expected = saved_sp;
        if (i == 10) expected = 73;
        if (registers[i] != expected) return (int)i + 1;
    }
    return 0;
}

int main(void)
{
#if A_CASE == 7
    asm volatile("csrr a0, sstatus" ::: "a0", "memory");
    panic("U-mode CSR access returned");
#elif A_CASE == 8
    asm volatile("sret" ::: "memory");
    panic("U-mode sret returned");
#elif A_CASE == 9
    asm volatile("ebreak" ::: "memory");
    panic("U-mode breakpoint returned");
#elif A_CASE == 10
    volatile uintptr_t value = *(volatile uintptr_t *)0xffffffffc0200000ULL;
    (void)value;
    panic("U-mode kernel read returned");
#else
    assert(a_check_registers() == 0);
    assert(a_call(SYS_getpid, 0, 0, 0, 0, 0) == 73);
    assert(a_call(0, 0, 0, 0, 0, 0) == -E_INVAL);
    assert(a_call(SYS_clone, 0, 0, 0, 0, 0) == -E_INVAL);
    assert(a_call(32, 0, 0, 0, 0, 0) == -E_INVAL);
    assert(a_call(0x100000012ULL, 0, 0, 0, 0, 0) == -E_INVAL);
    assert(a_call((uintptr_t)-1, 0, 0, 0, 0, 0) == -E_INVAL);
    assert(a_call(SYS_fork, 0, 0, 0, 0, 0) == 4242);
    int code = 0;
    assert(a_call(SYS_wait, 4242, (uintptr_t)&code, 0, 0, 0) == 0);
    assert(code == -12345);
    assert(a_call(SYS_wait, 4242, (uintptr_t)-1, 0, 0, 0) == -E_INVAL);
    assert(a_call(SYS_exec, (uintptr_t)"probe", 5, 0, 0, 0) == -E_INVAL_ELF);
    assert(a_call(SYS_yield, 0, 0, 0, 0, 0) == 0);
    assert(a_call(SYS_kill, (uintptr_t)-1, 0, 0, 0, 0) == -E_INVAL);
    assert(a_call(SYS_putc, 'A', 0, 0, 0, 0) == 0);
    assert(a_call(SYS_pgdir, 0, 0, 0, 0, 0) == 0);
    cprintf("\n[A user] all syscall adapters, GPRs, stack and invalid IDs PASS\n");
    assert(a_call(SYS_exit, 0, 0, 0, 0, 0) != 0);
    panic("exit returned");
#endif
    return 0;
}
