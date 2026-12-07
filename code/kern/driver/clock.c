#include <clock.h>
#include <defs.h>
#include <sbi.h>
#include <stdio.h>
#include <riscv.h>

volatile size_t ticks;

/* 读取硬件时间计数器。RV64 可一次读取完整值，RV32 要确认两次读取的高位一致。 */
static inline uint64_t get_cycles(void) {
#if __riscv_xlen == 64
    uint64_t n;
    __asm__ __volatile__("rdtime %0" : "=r"(n));
    return n;
#else
    uint32_t lo, hi, tmp;
    __asm__ __volatile__(
        "1:\n"
        "rdtimeh %0\n"
        "rdtime %1\n"
        "rdtimeh %2\n"
        "bne %0, %2, 1b"
        : "=&r"(hi), "=&r"(lo), "=&r"(tmp));
    return ((uint64_t)hi << 32) | lo;
#endif
}

static uint64_t timebase;

/* 按 QEMU 的 10 MHz timebase 预约首个定时事件，并启用 S 态定时中断。 */
void clock_init(void) {
    // divided by 500 when using Spike(2MHz)
    // divided by 100 when using QEMU(10MHz)
    timebase = 1e7 / 100;
    clock_set_next_event();
    set_csr(sie, MIP_STIP);

    // initialize time counter 'ticks' to zero
    ticks = 0;

    cprintf("++ setup timer interrupts\n");
}

/* 通过 SBI 预约下一次单次事件，定时中断处理每次都要重新预约。 */
void clock_set_next_event(void) { sbi_set_timer(get_cycles() + timebase); }
