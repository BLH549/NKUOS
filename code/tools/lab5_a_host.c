/* A-only adapter checks. Process operations are observation stubs, not B/C implementations. */
#include <defs.h>
#include <proc.h>
#include <trap.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <string.h>
#include <assert.h>

extern int puts(const char *);
extern void abort(void) __attribute__((noreturn));

static struct proc_struct process;
struct proc_struct *current = &process;
static struct trapframe frame;
static unsigned calls, characters, directories;
static int expected;

void __panic(const char *file, int line, const char *format, ...) {
    (void)file; (void)line;
    puts(format);
    abort();
}

int do_exit(int code) { assert(expected == SYS_exit && code == -12345); calls++; return -211; }
int do_fork(uint32_t flags, uintptr_t sp, struct trapframe *tf) {
    assert(expected == SYS_fork && flags == 0 && sp == frame.gpr.sp && tf == &frame);
    calls++;
    return 4242;
}
int do_wait(int pid, int *store) {
    assert(expected == SYS_wait && pid == -17 && (uintptr_t)store == 0x1234567887654320ULL);
    calls++;
    return -E_BAD_PROC;
}
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size) {
    assert(expected == SYS_exec && (uintptr_t)name == 0x1234567887654320ULL);
    assert(len == 0x100000003ULL && (uintptr_t)binary == 0x2345678998765430ULL);
    assert(size == 0x200000005ULL);
    calls++;
    return -E_INVAL_ELF;
}
int do_yield(void) { assert(expected == SYS_yield); calls++; return 37; }
int do_kill(int pid) { assert(expected == SYS_kill && pid == -19); calls++; return -E_INVAL; }
void cputchar(int ch) { assert(expected == SYS_putc && ch == 'A'); characters++; }
void print_pgdir(void) { assert(expected == SYS_pgdir); directories++; }

static void check(uint64_t number, uint64_t a1, uint64_t a2,
                  uint64_t a3, uint64_t a4, int result) {
    unsigned char *bytes = (unsigned char *)&frame;
    for (unsigned i = 0; i < sizeof(frame); i++) {
        bytes[i] = (unsigned char)i;
    }
    frame.gpr.a0 = number;
    frame.gpr.a1 = a1; frame.gpr.a2 = a2; frame.gpr.a3 = a3; frame.gpr.a4 = a4;
    struct trapframe original = frame;
    syscall();
    assert(frame.gpr.a0 == (uintptr_t)(intptr_t)result);
    original.gpr.a0 = frame.gpr.a0;
    assert(memcmp(&original, &frame, sizeof(frame)) == 0);
    assert(current->tf == &frame);
}

int main(void) {
    process.pid = 73;
    process.tf = &frame;
    expected = SYS_exit; check(SYS_exit, (uint64_t)-12345, 0, 0, 0, -211);
    expected = SYS_fork; check(SYS_fork, 0, 0, 0, 0, 4242);
    expected = SYS_wait; check(SYS_wait, (uint64_t)-17, 0x1234567887654320ULL, 0, 0, -E_BAD_PROC);
    expected = SYS_exec; check(SYS_exec, 0x1234567887654320ULL, 0x100000003ULL,
                              0x2345678998765430ULL, 0x200000005ULL, -E_INVAL_ELF);
    expected = SYS_yield; check(SYS_yield, 0, 0, 0, 0, 37);
    expected = SYS_kill; check(SYS_kill, (uint64_t)-19, 0, 0, 0, -E_INVAL);
    expected = SYS_getpid; check(SYS_getpid, 0, 0, 0, 0, 73);
    expected = SYS_putc; check(SYS_putc, 'A', 0, 0, 0, 0);
    expected = SYS_pgdir; check(SYS_pgdir, 0, 0, 0, 0, 0);
    assert(calls == 6 && characters == 1 && directories == 1);

    expected = -1;
    for (uint64_t n = 0; n < 1024; n++) {
        if (n == 1 || n == 2 || n == 3 || n == 4 || n == 10 || n == 12 ||
            n == 18 || n == 30 || n == 31) continue;
        check(n, 0, 0, 0, 0, -E_INVAL);
    }
    const uint64_t invalid[] = {0xffffffffffffffffULL, 0x8000000000000000ULL,
                               0x100000012ULL, 0xffffffff00000012ULL};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        check(invalid[i], 0, 0, 0, 0, -E_INVAL);
    }
    assert(calls == 6 && characters == 1 && directories == 1);
    puts("[A host] nine adapters, 1019 invalid IDs, 64-bit args, signed returns, frame preservation PASS");
    return 0;
}
