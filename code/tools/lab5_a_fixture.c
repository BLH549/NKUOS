/* Test-only launch driver and B/C callback observations, copied over proc.c in a temporary tree. */
#include <defs.h>
#include <assert.h>
#include <clock.h>
#include <elf.h>
#include <error.h>
#include <intr.h>
#include <pmm.h>
#include <proc.h>
#include <riscv.h>
#include <sbi.h>
#include <stdio.h>
#include <string.h>
#include <trap.h>
#include <unistd.h>
#include <vmm.h>
#include <test_lab5.h>
#include "../../tools/lab5_a_case.h"

list_entry_t proc_list;
static struct proc_struct process;
struct proc_struct *current, *idleproc, *initproc;
static struct trapframe sentinel;
static unsigned user_calls, nested_traps, reschedules;
static uintptr_t last_user_cause, last_user_tval, last_user_epc;
static unsigned adapters;

void forkrets(struct trapframe *tf) __attribute__((noreturn));
void __real_trap(struct trapframe *tf);

void proc_init(void)
{
    memset(&process, 0, sizeof(process));
    process.pid = 73;
    process.state = PROC_RUNNABLE;
    process.pgdir = boot_pgdir_pa;
    process.kstack = (uintptr_t)bootstack;
    process.tf = &sentinel;
    list_init(&process.list_link);
    list_init(&process.hash_link);
    list_init(&proc_list);
    current = idleproc = &process;
    initproc = NULL;
}

void __wrap_trap(struct trapframe *tf)
{
    struct trapframe *old = current->tf;
    uintptr_t old_epc = tf->epc;
    bool user = !trap_in_kernel(tf);
    assert(read_csr(sscratch) == 0);
    if (user) {
        assert((uintptr_t)tf >= current->kstack);
        assert((uintptr_t)(tf + 1) <= current->kstack + KSTACKSIZE);
        last_user_cause = tf->cause;
        last_user_tval = tf->tval;
        last_user_epc = tf->epc;
        if (tf->cause == CAUSE_USER_ECALL) user_calls++;
    } else if (tf->cause == CAUSE_BREAKPOINT || tf->cause == CAUSE_ILLEGAL_INSTRUCTION) {
        nested_traps++;
    }
    __real_trap(tf);
    assert(current->tf == old);
    if (user && tf->cause == CAUSE_USER_ECALL) assert(tf->epc == old_epc + 4);
}

void __wrap_schedule(void)
{
    assert(current->tf == &sentinel);
    current->need_resched = 0;
    reschedules++;
}

int do_fork(uint32_t flags, uintptr_t sp, struct trapframe *tf)
{
    assert(flags == 0 && tf == current->tf && tf->gpr.a0 == SYS_fork);
    assert(sp == tf->gpr.sp && USER_ACCESS(sp - 1, sp));
    adapters |= 1;
    return 4242;
}

int do_wait(int pid, int *store)
{
    assert(pid == 4242);
    adapters |= 2;
    if (!user_mem_check(current->mm, (uintptr_t)store, sizeof(*store), 1)) return -E_INVAL;
    *store = -12345;
    return 0;
}

int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    assert(len == 5 && binary == NULL && size == 0);
    assert(user_mem_check(current->mm, (uintptr_t)name, len, 0));
    assert(memcmp(name, "probe", len) == 0);
    adapters |= 4;
    return -E_INVAL_ELF;
}

int do_yield(void)
{
    struct trapframe *outer = current->tf;
    asm volatile(".option push\n.option rvc\nc.ebreak\n"
                 ".option norvc\nebreak\n.2byte 0\n.4byte 0xb\n.option pop" ::: "memory");
    assert(current->tf == outer && read_csr(sscratch) == 0);
    current->need_resched = 1;
    adapters |= 8;
    return 0;
}

int do_kill(int pid)
{
    assert(pid == -1);
    adapters |= 16;
    return -E_INVAL;
}

int do_exit(int code)
{
    if (code == -E_KILLED) {
        assert(current->tf == &sentinel && (current->flags & PF_EXITING));
    } else {
        assert(current->tf != &sentinel && current->tf->cause == CAUSE_USER_ECALL);
        assert(current->tf->gpr.a0 == SYS_exit && current->tf->epc == last_user_epc + 4);
    }
    assert(code == A_EXPECTED_EXIT);
#if A_CASE == 0
    assert(adapters == 31 && nested_traps == 4 && reschedules >= 1 && user_calls >= 16);
    cprintf("[A callbacks] fork/wait/exec/yield/kill arguments PASS\n");
    cprintf("[A nested] 16/32-bit S exceptions, outer tf and sscratch PASS\n");
#elif A_CASE == 5
    assert(last_user_cause == CAUSE_LOAD_PAGE_FAULT && last_user_tval == 0);
#elif A_CASE == 6
    assert(last_user_cause == CAUSE_LOAD_PAGE_FAULT && last_user_tval == 0xfac00000UL);
#elif A_CASE == 7 || A_CASE == 8
    assert(last_user_cause == CAUSE_ILLEGAL_INSTRUCTION);
#elif A_CASE == 9
    assert(last_user_cause == CAUSE_BREAKPOINT);
#elif A_CASE == 10
    assert(last_user_cause == CAUSE_LOAD_PAGE_FAULT && last_user_tval == KERNBASE);
#endif
    if (code == -E_KILLED) assert(current->flags & PF_EXITING);
    cprintf("[A case %s] exit=%d calls=%u cause=%lu PASS\n",
            A_CASE_NAME, code, user_calls, last_user_cause);
    sbi_shutdown();
    panic("shutdown returned");
}

#define IMAGE_START_(name) _binary_obj___user_##name##_out_start
#define IMAGE_START(name) IMAGE_START_(name)
#define IMAGE_SIZE_(name) _binary_obj___user_##name##_out_size
#define IMAGE_SIZE(name) IMAGE_SIZE_(name)
extern unsigned char IMAGE_START(A_IMAGE)[], IMAGE_SIZE(A_IMAGE)[];

static struct Page *map_page(struct mm_struct *mm, uintptr_t address, uint32_t perm)
{
    struct Page *page = get_page(mm->pgdir, address, NULL);
    if (page == NULL) {
        page = alloc_page();
        assert(page != NULL);
        memset(page2kva(page), 0, PGSIZE);
        assert(page_insert(mm->pgdir, page, address, perm | PTE_U) == 0);
        struct vma_struct *vma = vma_create(address, address + PGSIZE,
                                          VM_READ | (perm & PTE_W ? VM_WRITE : 0) |
                                          (perm & PTE_X ? VM_EXEC : 0));
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }
    return page;
}

static void launch_image(void)
{
    const unsigned char *image = IMAGE_START(A_IMAGE);
    size_t size = (size_t)IMAGE_SIZE(A_IMAGE);
    const struct elfhdr *elf = (const void *)image;
    assert(size >= sizeof(*elf) && elf->e_magic == ELF_MAGIC);
    struct mm_struct *mm = mm_create();
    struct Page *root = alloc_page();
    assert(mm != NULL && root != NULL);
    mm->pgdir = page2kva(root);
    memcpy(mm->pgdir, boot_pgdir_va, PGSIZE);
    for (unsigned i = 0; i < elf->e_phnum; i++) {
        const struct proghdr *ph = (const void *)(image + elf->e_phoff + i * elf->e_phentsize);
        if (ph->p_type != ELF_PT_LOAD) continue;
        assert(ph->p_filesz <= ph->p_memsz && ph->p_offset + ph->p_filesz <= size);
        assert(USER_ACCESS(ph->p_va, ph->p_va + ph->p_memsz));
        uint32_t perm = (ph->p_flags & ELF_PF_R ? PTE_R : 0) |
                        (ph->p_flags & ELF_PF_W ? PTE_R | PTE_W : 0) |
                        (ph->p_flags & ELF_PF_X ? PTE_X : 0);
        for (uintptr_t va = ROUNDDOWN(ph->p_va, PGSIZE);
             va < ROUNDUP(ph->p_va + ph->p_memsz, PGSIZE); va += PGSIZE) {
            struct Page *page = map_page(mm, va, perm);
            uintptr_t begin = va > ph->p_va ? va : ph->p_va;
            uintptr_t end = va + PGSIZE;
            if (end > ph->p_va + ph->p_filesz) end = ph->p_va + ph->p_filesz;
            if (begin < end) memcpy((char *)page2kva(page) + begin - va,
                                     image + ph->p_offset + begin - ph->p_va, end - begin);
        }
    }
    map_page(mm, USTACKTOP - PGSIZE, PTE_R | PTE_W);
    map_page(mm, USTACKTOP - 2 * PGSIZE, PTE_R | PTE_W);
    struct Page *stack = alloc_pages(KSTACKPAGE);
    assert(stack != NULL);
    current->kstack = (uintptr_t)page2kva(stack);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    struct trapframe *tf = (void *)(current->kstack + KSTACKSIZE - sizeof(*tf));
    memset(tf, 0, sizeof(*tf));
    tf->gpr.sp = USTACKTOP;
    tf->epc = elf->e_entry;
    tf->status = (read_csr(sstatus) | SSTATUS_SUM | SSTATUS_SPIE) &
                 ~(SSTATUS_SPP | SSTATUS_SIE);
    intr_disable();
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | (current->pgdir >> 12));
    flush_tlb();
    cprintf("[A launch] %s entry=0x%lx user_sp=0x%lx kernel_sp=0x%lx\n",
            A_CASE_NAME, tf->epc, tf->gpr.sp, (uintptr_t)(tf + 1));
    forkrets(tf);
}

void cpu_idle(void)
{
    test_lab5_syscall();
    current->tf = &sentinel;
#if A_CASE == 0
    size_t start = ticks;
    while (ticks - start < 101) asm volatile("wfi");
    assert(current->need_resched);
    current->need_resched = 0;
    cprintf("[A timer] 101 interrupts with DEBUG_GRADE returned PASS\n");
#endif
    launch_image();
    panic("launch returned");
}
