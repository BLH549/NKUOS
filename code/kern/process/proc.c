#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <kmonitor.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf) __noreturn;
void switch_to(struct context *from, struct context *to);

//lab6 function1-1 2412235 update alloc_proc
/* 分配并初始化空 PCB；失败返回 NULL，PID -1 表示尚未分配身份。 */
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc == NULL)
    {
        return NULL;
    }

    /* 先清零指针与计数，再设置未分配 PID、初始状态和共享的内核页表。 */
    memset(proc, 0, sizeof(*proc));
    proc->state = PROC_UNINIT;
    proc->pid = -1;
    proc->pgdir = boot_pgdir_pa;
    list_init(&proc->list_link);
    list_init(&proc->hash_link);
    proc->rq = NULL;
    list_init(&proc->run_link);
    proc->time_slice = 0;
    proc->burst_left = MAX_TIME_SLICE;
    skew_heap_init(&proc->lab6_run_pool);
    proc->lab6_stride = 0;
    proc->lab6_priority = 1;
    return proc;
}

/* idleproc 在需要重新调度时主动调用调度器，找不到其他可运行线程时仍由它兜底。 */
void
cpu_idle(void)
{
    while (1)
    {
        /* proc_init 已设置首次调度标记，idleproc 因而主动交出 CPU。 */
        if (current->need_resched)
        {
            schedule();
        }
    }
}

/* 切换到目标线程：关中断保护 current、satp 与执行现场的更新；
 * satp 使用 Sv39 模式和页表物理页号，切换后刷新 TLB，再保存/恢复上下文。 */
void
proc_run(struct proc_struct *proc)
{
    if (proc == current)
    {
        return;
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    /* 在临界区内先更新 current，再切换页表及现场，避免中断观察到不一致状态。 */
    struct proc_struct *prev = current;
    current = proc;
    uintptr_t satp = ((uintptr_t)SATP_MODE_SV39 << 60) |
                     (proc->pgdir >> RISCV_PGSHIFT);
    write_csr(satp, satp);
    flush_tlb();
    switch_to(&prev->context, &proc->context);
    /* 此处属于旧线程：只有它以后被重新调度回来，才恢复自己之前的中断状态。 */
    local_intr_restore(intr_flag);
}

// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

/* 将初始中断帧放在新内核栈顶部，子线程返回值 a0 为 0；
 * context.ra 指向 forkret，使 switch_to 首次恢复该线程时进入中断返回路径。 */
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    /* 线程有独立内核栈；先复制构造好的 trapframe，供首次中断返回时恢复。 */
    uintptr_t stack_top = proc->kstack + KSTACKSIZE;
    /* 从栈顶向低地址预留一帧并复制：调用者的局部 tf 返回后会失效。 */
    proc->tf = (struct trapframe *)stack_top - 1;
    *proc->tf = *tf;
    /* 子进程的 fork 返回值为 0。内核线程的活动栈从帧底向下增长，
     * 保留帧上方的寄存器内容，供 kernel_execve 构造首次 U 态现场。 */
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = esp ? esp : (uintptr_t)proc->tf;

    /* switch_to 首次恢复 context 后由 ret 进入 forkret，再以 trapframe 完成首次运行。 */
    proc->context.ra = (uintptr_t)forkret;
    /* 首次切换使用新线程的栈；forkrets 随后会重新将 sp 指向这份帧。 */
    proc->context.sp = (uintptr_t)proc->tf;
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 进程创建前序代码，Lab6 适配：2412235
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;
    /* entry.S 直接调用 fn；sret 通过 SPIE 开中断，sp 已在初始帧下方。 */
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 地址空间复制前序代码，Lab6 适配：2412235
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;

    /* 内核线程没有用户地址空间，沿用 boot_pgdir_pa。 */
    if (oldmm == NULL)
    {
        return 0;
    }
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm;
        goto good_mm;
    }

    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL)
    {
        goto bad_mm;
    }
    if (setup_pgdir(mm) != 0)
    {
        goto bad_pgdir_cleanup_mm;
    }

    lock_mm(oldmm);
    {
        ret = dup_mmap(mm, oldmm);
    }
    unlock_mm(oldmm);

    if (ret != 0)
    {
        goto bad_dup_cleanup_mmap;
    }

good_mm:
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

bad_dup_cleanup_mmap:
    exit_mmap(mm);
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm);
bad_mm:
    return ret;
}



//lab5 ELF 装载前序代码，Lab6 适配：2412235
/* ELF 标识取值与 Lab6 的 elfhdr 对齐，限定为 RV64 小端静态可执行文件。 */
enum {
    ELF_CLASS64 = 2,
    ELF_DATA_LSB = 1,
    ELF_VERSION_CURRENT = 1,
    ELF_ET_EXEC = 2,
    ELF_EM_RISCV = 243,
};

static int
map_elf_segment(struct mm_struct *mm, const unsigned char *binary,
                size_t size, const struct proghdr *ph)
{
    uintptr_t start = ph->p_va;
    if (ph->p_filesz > ph->p_memsz || ph->p_offset > size ||
        ph->p_filesz > size - ph->p_offset || start < USERBASE ||
        start >= USTACKTOP - USTACKSIZE ||
        ph->p_memsz > USTACKTOP - USTACKSIZE - start) {
        return -E_INVAL_ELF;
    }

    uint32_t flags = 0, perm = PTE_U;
    if (ph->p_flags & (ELF_PF_R | ELF_PF_W)) {
        flags |= VM_READ;
        perm |= PTE_R;
    }
    if (ph->p_flags & ELF_PF_W) {
        flags |= VM_WRITE;
        perm |= PTE_W;
    }
    if (ph->p_flags & ELF_PF_X) {
        flags |= VM_EXEC;
        perm |= PTE_X;
    }
    if (flags == 0) {
        return -E_INVAL_ELF;
    }
    int ret = mm_map(mm, start, ph->p_memsz, flags, NULL);
    if (ret != 0) {
        return ret == -E_INVAL ? -E_INVAL_ELF : ret;
    }

    uintptr_t file_end = start + ph->p_filesz;
    uintptr_t end = start + ph->p_memsz;
    for (uintptr_t va = ROUNDDOWN(start, PGSIZE); va < end; va += PGSIZE) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
        if (page == NULL) {
            return -E_NO_MEM;
        }
        unsigned char *dst = page2kva(page);
        memset(dst, 0, PGSIZE);
        uintptr_t from = va < start ? start : va;
        uintptr_t to = file_end < va + PGSIZE ? file_end : va + PGSIZE;
        if (from < to) {
            memcpy(dst + (from - va), binary + ph->p_offset + (from - start),
                   to - from);
        }
    }
    return 0;
}

static int
load_icode(unsigned char *binary, size_t size)
{
    struct elfhdr elf;
    if (size < sizeof(elf)) {
        return -E_INVAL_ELF;
    }
    memcpy(&elf, binary, sizeof(elf));
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != ELF_CLASS64 ||
        elf.e_elf[1] != ELF_DATA_LSB || elf.e_elf[2] != ELF_VERSION_CURRENT ||
        elf.e_type != ELF_ET_EXEC || elf.e_machine != ELF_EM_RISCV ||
        elf.e_version != ELF_VERSION_CURRENT || elf.e_ehsize != sizeof(elf) ||
        elf.e_phentsize != sizeof(struct proghdr) ||
        elf.e_phoff > size || elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr) ||
        (elf.e_entry & 1)) {
        return -E_INVAL_ELF;
    }

    struct mm_struct *mm = mm_create();
    if (mm == NULL) {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0) {
        mm_destroy(mm);
        return ret;
    }

    bool entry_executable = 0;
    const unsigned char *header = binary + elf.e_phoff;
    for (size_t i = 0; i < elf.e_phnum; i++, header += sizeof(struct proghdr)) {
        struct proghdr ph;
        memcpy(&ph, header, sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD || (ph.p_memsz == 0 && ph.p_filesz == 0)) {
            continue;
        }
        ret = map_elf_segment(mm, binary, size, &ph);
        if (ret != 0) {
            goto failed;
        }
        if ((ph.p_flags & ELF_PF_X) &&
            ph.p_va <= elf.e_entry && elf.e_entry < ph.p_va + ph.p_memsz) {
            entry_executable = 1;
        }
    }
    if (!entry_executable) {
        ret = -E_INVAL_ELF;
        goto failed;
    }

    uintptr_t stack_bottom = USTACKTOP - USTACKSIZE;
    ret = mm_map(mm, stack_bottom, USTACKSIZE, VM_READ | VM_WRITE | VM_STACK, NULL);
    if (ret != 0) {
        goto failed;
    }
    /* Leave the lowest page unmapped as a guard. */
    for (uintptr_t va = stack_bottom + PGSIZE; va < USTACKTOP; va += PGSIZE) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R | PTE_W);
        if (page == NULL) {
            ret = -E_NO_MEM;
            goto failed;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    /* Commit the new image once all reads from the old image are complete. */
    struct trapframe *tf = current->tf;
    uintptr_t status = tf->status;
    memset(tf, 0, sizeof(*tf));
    tf->status = (status & ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE | SSTATUS_SUM;
    tf->epc = elf.e_entry;
    tf->gpr.sp = USTACKTOP;

    mm_count_inc(mm);
    bool intr_flag;
    local_intr_save(intr_flag);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | PPN(current->pgdir));
    flush_tlb();
    asm volatile("fence.i" ::: "memory");
    local_intr_restore(intr_flag);
    return 0;

failed:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

/* A readable VMA alone can still contain an unmapped page, such as a guard. */
static bool
exec_buffer_readable(struct mm_struct *mm, const void *buffer, size_t size)
{
    uintptr_t addr = (uintptr_t)buffer;
    if (!user_mem_check(mm, addr, size, 0)) {
        return 0;
    }
    if (mm != NULL) {
        for (uintptr_t va = ROUNDDOWN(addr, PGSIZE); va < addr + size; va += PGSIZE) {
            pte_t *pte = get_pte(mm->pgdir, va, 0);
            uint32_t required = PTE_V | PTE_U | PTE_R;
            if (pte == NULL || (*pte & required) != required) {
                return 0;
            }
        }
    }
    return 1;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    struct mm_struct *old_mm = current->mm;
    if (!exec_buffer_readable(old_mm, name, len)) {
        return -E_INVAL;
    }
    if (size < sizeof(struct elfhdr)) {
        return -E_INVAL_ELF;
    }
    if (!exec_buffer_readable(old_mm, binary, size)) {
        return -E_INVAL;
    }

    char proc_name[PROC_NAME_LEN + 1] = {0};
    memcpy(proc_name, name, len < PROC_NAME_LEN ? len : PROC_NAME_LEN);
    int ret = load_icode(binary, size);
    if (ret != 0) {
        return ret;
    }
    if (old_mm != NULL && mm_count_dec(old_mm) == 0) {
        exit_mmap(old_mm);
        put_pgdir(old_mm);
        mm_destroy(old_mm);
    }
    set_proc_name(current, proc_name);
    return 0;
}

static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret != 0) {
        return ret;
    }
    intr_disable();
    forkrets(current->tf);
}


//lab5 fork 前序代码，Lab6 适配：2412235
static int
fork_with_hints(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf,
                uint32_t burst, uint32_t weight)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    if (nr_process >= MAX_PROCESS)
    {
        goto fork_out;
    }

    ret = -E_NO_MEM;
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
    // Install hints before wakeup_proc publishes the child to the scheduler.
    proc->burst_left = burst;
    proc->lab6_priority = weight;
    proc->parent = current;
    assert(current->wait_state == 0);
    set_proc_name(proc, current->name);

    if ((ret = setup_kstack(proc)) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    if ((ret = copy_mm(clone_flags, proc)) != 0)
    {
        goto bad_fork_cleanup_kstack;
    }
    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (nr_process >= MAX_PROCESS)
        {
            local_intr_restore(intr_flag);
            ret = -E_NO_FREE_PROC;
            goto bad_fork_cleanup_mm;
        }
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc);
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);
    ret = proc->pid;

fork_out:
    return ret;

bad_fork_cleanup_mm:
    if (proc->mm != NULL && mm_count_dec(proc->mm) == 0)
    {
        exit_mmap(proc->mm);
        put_pgdir(proc->mm);
        mm_destroy(proc->mm);
    }
bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}


int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    return fork_with_hints(clone_flags, stack, tf, MAX_TIME_SLICE, 1);
}

int do_fork_job(uintptr_t stack, struct trapframe *tf, uint32_t burst, uint32_t weight)
{
    if (!burst || !weight)
        return -E_INVAL;
    return fork_with_hints(0, stack, tf, burst, weight);
}

//lab5 wait 前序代码，Lab6 适配：2412235
static bool
user_writable_range(struct mm_struct *mm, uintptr_t addr, size_t len)
{
    if (!user_mem_check(mm, addr, len, 1))
    {
        return 0;
    }
    if (mm != NULL && len > 0)
    {
        uintptr_t end = addr + len;
        for (uintptr_t va = ROUNDDOWN(addr, PGSIZE); va < end; va += PGSIZE)
        {
            pte_t *ptep = get_pte(mm->pgdir, va, 0);
            uint32_t required = PTE_V | PTE_U | PTE_W;
            if (ptep == NULL || (*ptep & required) != required)
            {
                return 0;
            }
        }
    }
    return 1;
}

int
do_wait(int pid, int *code_store)
{
    struct mm_struct *mm = current->mm;
    if (code_store != NULL)
    {
        if (!user_writable_range(mm, (uintptr_t)code_store, sizeof(int)))
        {
            return -E_INVAL;
        }
    }

    struct proc_struct *proc;
    bool intr_flag, haskid;
repeat:
    haskid = 0;
    local_intr_save(intr_flag);
    if (pid != 0)
    {
        proc = find_proc(pid);
        if (proc != NULL && proc->parent == current)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE)
            {
                goto found;
            }
        }
    }
    else
    {
        proc = current->cptr;
        for (; proc != NULL; proc = proc->optr)
        {
            haskid = 1;
            if (proc->state == PROC_ZOMBIE)
            {
                goto found;
            }
        }
    }
    if (haskid)
    {
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
        if (current->flags & PF_EXITING)
        {
            do_exit(-E_KILLED);
        }
        goto repeat;
    }
    local_intr_restore(intr_flag);
    return -E_BAD_PROC;

found:
    if (proc == idleproc || proc == initproc)
    {
        panic("wait idleproc or initproc.\n");
    }
    assert(proc->rq == NULL && list_empty(&proc->run_link));
    int exit_code = proc->exit_code;
    unhash_proc(proc);
    remove_links(proc);
    local_intr_restore(intr_flag);
    if (code_store != NULL)
    {
        memcpy(code_store, &exit_code, sizeof(int));
    }
    put_kstack(proc);
    kfree(proc);
    return 0;
}


//lab5 退出、让出与终止前序代码，Lab6 适配：2412235
int
do_exit(int error_code)
{
    if (current == idleproc)
    {
        panic("idleproc exit.\n");
    }
    if (current == initproc)
    {
        panic("initproc exit.\n");
    }
    assert(current->rq == NULL && list_empty(&current->run_link));

    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        {
            current->mm = NULL;
            current->pgdir = boot_pgdir_pa;
            write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | PPN(boot_pgdir_pa));
            flush_tlb();
        }
        local_intr_restore(intr_flag);
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }

    bool intr_flag;
    struct proc_struct *proc;
    local_intr_save(intr_flag);
    {
        current->state = PROC_ZOMBIE;
        current->exit_code = error_code;

        proc = current->parent;
        if (proc->wait_state == WT_CHILD)
        {
            wakeup_proc(proc);
        }
        while (current->cptr != NULL)
        {
            proc = current->cptr;
            current->cptr = proc->optr;

            proc->yptr = NULL;
            if ((proc->optr = initproc->cptr) != NULL)
            {
                initproc->cptr->yptr = proc;
            }
            proc->parent = initproc;
            initproc->cptr = proc;
            if (proc->state == PROC_ZOMBIE)
            {
                if (initproc->wait_state == WT_CHILD)
                {
                    wakeup_proc(initproc);
                }
            }
        }
        schedule();
    }
    local_intr_restore(intr_flag);
    panic("do_exit will not return!! %d.\n", current->pid);
}

int
do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

int
do_kill(int pid)
{
    struct proc_struct *proc;
    bool intr_flag;
    local_intr_save(intr_flag);
    if ((proc = find_proc(pid)) != NULL)
    {
        if (proc == idleproc || proc == initproc)
        {
            local_intr_restore(intr_flag);
            return -E_INVAL;
        }
        if (!(proc->flags & PF_EXITING))
        {
            proc->flags |= PF_EXITING;
            if (proc->wait_state & WT_INTERRUPTED)
            {
                wakeup_proc(proc);
            }
            local_intr_restore(intr_flag);
            return 0;
        }
        local_intr_restore(intr_flag);
        return -E_KILLED;
    }
    local_intr_restore(intr_flag);
    return -E_INVAL;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 启动与回收前序代码，Lab6 适配：2412235
static int
user_main(void *arg)
{
    (void)arg;
#ifdef TEST
    return KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    return KERNEL_EXECVE(exit);
#endif
}

static int
init_main(void *arg)
{
    (void)arg;
    size_t available_pages = nr_free_pages();
    size_t heap_bytes = kallocated();
    int pid = kernel_thread(user_main, NULL, 0);
    if (pid < 0) {
        panic("cannot create user process: %e", pid);
    }

    int ret;
    while ((ret = do_wait(0, NULL)) == 0) {
    }
    assert(ret == -E_BAD_PROC && current == initproc);
    assert(initproc->cptr == NULL && nr_process == 2);
    assert(initproc->mm == NULL && initproc->pgdir == boot_pgdir_pa);
    assert(initproc->rq == NULL && list_empty(&initproc->run_link));
    assert(list_next(&proc_list) == &initproc->list_link &&
           list_next(&initproc->list_link) == &proc_list);
    for (size_t i = 0; i < HASH_LIST_SIZE; i++) {
        list_entry_t *head = &hash_list[i];
        if (i == pid_hashfn(initproc->pid)) {
            assert(list_next(head) == &initproc->hash_link &&
                   list_next(&initproc->hash_link) == head);
        } else {
            assert(list_empty(head));
        }
    }
    cprintf("all user-mode processes have quit.\n");
    assert(kallocated() == heap_bytes);
    /* SLOB 保留空闲小对象页；物理页数单独记录，避免把缓存页当作进程泄漏。 */
    cprintf("init memory: free pages %u -> %u, heap bytes %u -> %u\n",
            (unsigned)available_pages, (unsigned)nr_free_pages(),
            (unsigned)heap_bytes, (unsigned)kallocated());
    cprintf("init check memory pass.\n");
    kmonitor(NULL);
    return 0;
}

void
proc_init(void)
{
    static const char idle_name[PROC_NAME_LEN] = "idle";
    static const char init_name[PROC_NAME_LEN] = "init";

    list_init(&proc_list);
    for (size_t i = 0; i < HASH_LIST_SIZE; i++) {
        list_init(&hash_list[i]);
    }
    idleproc = alloc_proc();
    if (idleproc == NULL) {
        panic("cannot allocate idle process");
    }
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, idle_name);
    nr_process++;
    current = idleproc;

    int pid = kernel_thread(init_main, NULL, 0);
    if (pid < 0) {
        panic("cannot create init process: %e", pid);
    }
    initproc = find_proc(pid);
    assert(initproc != NULL);
    set_proc_name(initproc, init_name);
}

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    current->lab6_priority = priority == 0 ? 1 : priority;
}
