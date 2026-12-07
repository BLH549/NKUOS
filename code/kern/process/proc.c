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

//lab4 请补充你在lab4中的代码
//lab5 function2 2411238 update alloc_proc
/* 分配并初始化一个尚未进入进程表的 PCB。成功返回 PCB，空间不足返回 NULL。 */
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc == NULL)
    {
        return NULL;
    }

    /* 清零 mm、父子关系和执行现场等字段。PID 为 -1 表示尚未登记，
     * PROC_UNINIT 使调度器无法选中它。内核线程可直接沿用启动页表。 */
    memset(proc, 0, sizeof(*proc));
    proc->state = PROC_UNINIT;
    proc->pid = -1;
    proc->pgdir = boot_pgdir_pa;
    list_init(&proc->list_link);
    list_init(&proc->hash_link);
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
    /* 在临界区内先更新 current，再切换页表及现场，避免中断观察到不一致状态。
     * PCB 的 pgdir 存物理地址，satp 接收物理页号。各进程页表都继承内核映射，
     * 因此更换 satp 后，正在执行的切换代码和内核栈仍可访问。 */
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

/* 清空旧名后复制固定长度的名称字段，返回 PCB 中的名称缓冲区。 */
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

/* 将 PCB 的名字复制到临时静态缓冲区供调用者阅读，下次调用会覆盖。 */
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

/* 将已分配 PID 的子进程加入全局链表，并头插到父进程的子进程链。
 * cptr 指向最年轻的子进程，optr/yptr 分别连接年长/年幼的兄弟。
 * 调用者在关中断的临界区中同步维护进程总数。 */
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

/* 回收时从全局链表和兄弟链摘除 PCB。若它是最年轻的子进程，
 * 同步移动父进程的 cptr。调用者负责关闭本地中断。 */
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

/* 分配一个当前进程表中未使用的正 PID，调用方须保护进程表。 */
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    /* 在上次扫描得到的空闲区间里顺序分配。达到 next_safe 或回绕时重扫，
     * 碰到占用的编号就继续向后搜索。尚未回收的僵尸仍占有 PID。 */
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






/* 新进程第一次被 switch_to 选中时，ret 从这里开始运行。
 * forkrets 使用构造好的 trapframe 恢复寄存器，返回哪一级由帧内的 SPP 决定。 */
static void
forkret(void)
{
    forkrets(current->tf);
}

/* 根据模板 tf 和目标栈指针 esp 构造子进程的首次执行现场。
 * trapframe 保存异常返回所需的完整现场，context 保存调度切换所需的内核现场。 */
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    /* 线程有独立内核栈；先复制构造好的 trapframe，供首次中断返回时恢复。 */
    uintptr_t stack_top = proc->kstack + KSTACKSIZE;
    /* 从栈顶向低地址预留一帧并复制：调用者的局部 tf 返回后会失效。 */
    proc->tf = (struct trapframe *)stack_top - 1;
    *proc->tf = *tf;
    /* 普通 fork 在进入 syscall 分发前已推进 epc，子进程沿用下一条指令的地址，
     * 并将 a0 设为 0。用户子进程沿用父进程保存的用户 sp 数值，其映射由自己的
     * 页表提供。内核线程传 esp=0，首次恢复后使用自己的内核栈顶。 */
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = esp ? esp : stack_top;

    /* switch_to 首次恢复 context 后由 ret 进入 forkret，再以 trapframe 完成首次运行。 */
    proc->context.ra = (uintptr_t)forkret;
    /* 首次切换使用新线程的栈；forkrets 随后会重新将 sp 指向这份帧。 */
    proc->context.sp = (uintptr_t)proc->tf;
}

/* 按已分配的 PID 将 PCB 插入对应哈希桶，随后可由 find_proc 查询。 */
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

/* 从哈希表摘除 PCB，最终回收前停止接受对该 PID 的查询。 */
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

/* 查询指定正 PID。只扫描对应桶，未找到或 PID 非法时返回 NULL。 */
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

//lab5 function2 2411238 update kernel_thread
/* 创建从 fn(arg) 开始运行的 S 态线程。clone_flags 是附加创建标志，
 * 本路径总请求 CLONE_VM。成功返回子线程 PID，失败返回 do_fork 的负错误码。 */
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    /* 构造一份可交给通用异常返回代码的初始帧。汇编入口从 s0 取函数、
     * 从 s1 取参数，所以第一次 sret 会进入入口桩，再由它调用 fn(arg)。 */
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;
    /* SPP=1 让首次 sret 留在 S 态。清除 SPIE 使入口先以关中断状态运行，
     * 等汇编把活跃栈移到初始帧下方，再打开中断。 */
    tf.status = (read_csr(sstatus) | SSTATUS_SPP) & ~(SSTATUS_SIE | SSTATUS_SPIE);
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


/* 给 proc 分配 KSTACKPAGE 张连续物理页，保存栈基址。成功返回 0，
 * 分配失败返回 -E_NO_MEM。帧放在栈的高地址一端。 */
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

/* 归还 proc 的整个内核栈，调用者须确保该栈已无需执行或切换现场。 */
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

/* 为 mm 分配 Sv39 根页表并继承启动页表的内核映射。
 * 成功返回 0，分配失败返回 -E_NO_MEM。用户映射随后由装载或复制路径建立。 */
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

/* 只释放根页表页。用户映射和下级页表应由 exit_mmap 先回收。 */
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 2413575 update copy_mm
/* 根据 clone_flags 为尚未发布的子进程 proc 设置地址空间。
 * 成功返回 0，失败返回负错误码并回收本次创建的地址空间资源。 */
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;

    /* 内核线程没有用户地址空间，沿用 boot_pgdir_pa。 */
    if (oldmm == NULL)
    {
        return 0;
    }
    /* CLONE_VM 让子进程复用同一个 mm 和根页表，页表中某个映射的修改对双方可见。 */
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm;
        goto good_mm;
    }

    /* 普通 fork 先建立独立的 mm 和根页表，再锁住源 mm 建立共享页映射。
     * 这一步只改子页表，父页表的写权限稍后在 do_fork 中统一更新。 */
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
    /* 在全部映射建立后才增加 mm 的使用者计数并交给子进程。
     * 这里统计共享该地址空间的进程数，物理页的映射引用由各 PTE 单独维护。 */
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

bad_dup_cleanup_mmap:
    /* 复制中途失败时，已挂入的新 VMA 记录了需要撤销的映射区间。 */
    exit_mmap(mm);
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm);
bad_mm:
    return ret;
}



//lab5 function2 2411238
/* 将 ph 指定的一个 PT_LOAD 段装入目标 mm，binary/size 给出源 ELF 的边界。
 * 成功返回 0。失败返回负错误码，由 load_icode 统一回滚已建立的映射。 */
static int
map_elf_segment(struct mm_struct *mm, const unsigned char *binary,
                size_t size, const struct proghdr *ph)
{
    /* 文件数据必须完全在 ELF 内，目标区间必须在用户区且不能占用用户栈。
     * 比较剩余长度，避免直接用偏移加长度做边界检查时发生整数回绕。 */
    uintptr_t start = ph->p_va;
    if (ph->p_filesz > ph->p_memsz || ph->p_offset > size ||
        ph->p_filesz > size - ph->p_offset || start < USERBASE ||
        start >= USTACKTOP - USTACKSIZE ||
        ph->p_memsz > USTACKTOP - USTACKSIZE - start) {
        return -E_INVAL_ELF;
    }

    /* VMA 标志供软件校验区间，PTE 权限交给硬件检查实际访存。
     * Sv39 的可写叶子项还必须可读，PTE_U 表示用户态可访问。 */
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
    /* 先登记段的整个内存区间并检查页对齐后的重叠，再分配物理页。
     * 即使后续只映射了一部分，失败清理也能按这段 VMA 找到已分配的页。 */
    int ret = mm_map(mm, start, ph->p_memsz, flags, NULL);
    if (ret != 0) {
        return ret == -E_INVAL ? -E_INVAL_ELF : ret;
    }

    /* 每个物理页经内核直映地址写入。先整页清零，再复制本页与文件内容的
     * 交集。这样 BSS（p_memsz 超出 p_filesz 的部分）和页内空隙自然保持为 0。 */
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

/* 把 binary/size 描述的静态 RV64 ELF 装入当前进程。
 * 成功返回 0 并安装新地址空间和返回现场。失败释放临时映像并返回负错误码。 */
static int
load_icode(unsigned char *binary, size_t size)
{
    /* 先检查 ELF 类型、机器架构、版本、程序头表范围及入口对齐，
     * 避免后续按不可信的偏移和数量遍历程序头。 */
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

    /* 在独立的 mm 中构造新映像。此时 CPU 仍用旧页表，
     * 因此可以读取从原用户地址空间传入的 ELF 字节。 */
    struct mm_struct *mm = mm_create();
    if (mm == NULL) {
        return -E_NO_MEM;
    }
    int ret = setup_pgdir(mm);
    if (ret != 0) {
        mm_destroy(mm);
        return ret;
    }

    /* 程序头描述运行时布局。只装载非空的 PT_LOAD 段，
     * 同时确认 ELF 入口落在已装载的可执行段内。 */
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
    /* 栈向低地址增长。最低一页保留在栈 VMA 中但不建立 PTE，越界触及
     * 保护页时会产生缺页异常。其余栈页预先分配并清零。 */
    for (uintptr_t va = stack_bottom + PGSIZE; va < USTACKTOP; va += PGSIZE) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R | PTE_W);
        if (page == NULL) {
            ret = -E_NO_MEM;
            goto failed;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    /* 所有可能失败的装载步骤已结束。原地重建当前 trapframe，
     * 令 sret 从 ELF 入口取指并使用新用户栈。SPP=0 选择 U 态，
     * SPIE=1 供 sret 恢复中断使能，SUM 允许后续陷入时内核访问用户数据。 */
    struct trapframe *tf = current->tf;
    uintptr_t status = tf->status;
    memset(tf, 0, sizeof(*tf));
    tf->status = (status & ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE | SSTATUS_SUM;
    tf->epc = elf.e_entry;
    tf->gpr.sp = USTACKTOP;

    /* 在关中断区间内同步切换 PCB 中的 mm/pgdir 和硬件 satp。sfence.vma 清除旧地址转换，
     * fence.i 保证用户入口取指能看到之前写入新页的指令字节。 */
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
    /* 先撤销新 mm 的用户映射和下级页表，再释放根页表与 VMA。
     * 失败路径尚未安装新映像，旧 mm 与 trapframe 仍可继续使用。 */
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

/* 检查当前地址空间中的 [buffer, buffer + size) 是否可读。
 * 用户缓冲区同时需要 VMA 许可和实际可读的用户映射。mm 为空时按内核地址检查。 */
static bool
exec_buffer_readable(struct mm_struct *mm, const void *buffer, size_t size)
{
    uintptr_t addr = (uintptr_t)buffer;
    if (!user_mem_check(mm, addr, size, 0)) {
        return 0;
    }
    /* 例如栈保护页虽然属于可读的栈 VMA，页表仍没有给它建立有效映射。 */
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

/* 替换 current 的程序映像并保留其 PID 与父子关系。
 * name/len 指定进程名，binary/size 指定内存中的 ELF 字节。
 * 装载成功返回 0 给调用层，失败返回负错误码并保留原映像。 */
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

    /* 名称可能也位于旧用户空间，先拷贝到内核栈。
     * load_icode 完成 ELF 读取后才切换页表，随后可以安全放掉旧 mm 的引用。 */
    char proc_name[PROC_NAME_LEN + 1] = {0};
    memcpy(proc_name, name, len < PROC_NAME_LEN ? len : PROC_NAME_LEN);
    int ret = load_icode(binary, size);
    if (ret != 0) {
        return ret;
    }
    /* 若还有其他 CLONE_VM 线程使用旧地址空间，只减少引用计数。 */
    if (old_mm != NULL && mm_count_dec(old_mm) == 0) {
        exit_mmap(old_mm);
        put_pgdir(old_mm);
        mm_destroy(old_mm);
    }
    set_proc_name(current, proc_name);
    return 0;
}

/* 内核线程用镜像内嵌的 ELF 启动首个用户程序。失败返回负错误码，
 * 成功时经异常返回入口开始执行新程序。 */
static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret != 0) {
        return ret;
    }
    /* 当前调用来自 S 态内核线程，需主动把控制流交给 forkrets。
     * 关闭中断以安全换到准备好的 trapframe，再由 sret 完成特权级切换。 */
    intr_disable();
    forkrets(current->tf);
}


//lab5 function3 2413575
/* 从 current 派生新进程。clone_flags 决定地址空间的处理方式，stack 和 tf
 * 提供子进程首次恢复的栈与寄存器现场。父进程得到子 PID，失败得到负错误码，
 * 子进程的返回值由 copy_thread 在它自己的 trapframe 中设为 0。 */
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    if (nr_process >= MAX_PROCESS)
    {
        goto fork_out;
    }

    /* 按依赖顺序建立 PCB、内核栈、地址空间和执行现场。
     * 构造期间子进程保持 PROC_UNINIT，调度器还看不到它。 */
    ret = -E_NO_MEM;
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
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

    /* 关中断后复核进程数上限，再一次完成 PID 分配、哈希登记和父子链更新，
     * 避免调度或中断处理观察到尚未完整登记的进程。 */
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (nr_process >= MAX_PROCESS)
        {
            local_intr_restore(intr_flag);
            ret = -E_NO_FREE_PROC;
            goto bad_fork_cleanup_mm;
        }
        /* 在所有可能失败的步骤完成后再降级父页表，失败时父映射仍保持原状。
         * Lab 5 单核且内核不抢占，从复制完成到这里没有调度点。 */
        if (proc->mm != NULL && !(clone_flags & CLONE_VM))
        {
            cow_protect_mmap(current->mm);
        }
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc);
    }
    local_intr_restore(intr_flag);

    /* 资源与进程关系均已就绪，设置 PROC_RUNNABLE 后才允许调度器选中它。 */
    wakeup_proc(proc);
    ret = proc->pid;

fork_out:
    return ret;

bad_fork_cleanup_mm:
    /* 根据失败位置逆序撤销资源。共享 mm 只在最后一个引用释放时销毁。 */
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


//lab5 function2 2413575
/* 等待并回收一个直接子进程。pid=0 表示任意子进程，非零表示指定 PID。
 * code_store 为可选的退出码地址。回收成功返回 0，没有匹配的子进程返回
 * -E_BAD_PROC，写回地址非法或准备写回失败时返回相应错误码。 */
int
do_wait(int pid, int *code_store)
{
    struct mm_struct *mm = current->mm;
    /* 等待前检查地址，直到真正有退出码可写时才拆分 COW 页。 */
    if (code_store != NULL &&
        user_write_range(mm, (uintptr_t)code_store, sizeof(int), 0) != 0)
    {
        return -E_INVAL;
    }

    struct proc_struct *proc;
    bool intr_flag, haskid;
repeat:
    haskid = 0;
    /* 查找僵尸与将自己设为睡眠必须在同一关中断区间内完成。
     * 否则子进程可能在两步之间退出，通知发生时父进程尚未开始等待。 */
    local_intr_save(intr_flag);
    if (pid != 0)
    {
        /* PID 哈希表可找到任意进程，因此必须再检查目标与当前进程的父子关系。 */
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
        /* 有符合条件的子进程，但尚无僵尸可回收。记录 WT_CHILD，
         * 由子进程退出时唤醒，再交出 CPU。 */
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
        /* 被 kill 唤醒的等待者需要自行退出。正常唤醒则重新扫描子进程状态。 */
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
    /* 睡醒后用当前映射重新检查，必要时拆分 COW 页。确认退出码写入后再摘链，
     * 内存不足时保留僵尸以便调用者重试。 */
    if (code_store != NULL)
    {
        int ret = user_write_range(mm, (uintptr_t)code_store, sizeof(int), 1);
        if (ret != 0)
        {
            local_intr_restore(intr_flag);
            return ret;
        }
        memcpy(code_store, &proc->exit_code, sizeof(int));
    }
    unhash_proc(proc);
    remove_links(proc);
    local_intr_restore(intr_flag);

    /* 子进程已切离 CPU，父进程可以释放其内核栈与 PCB。 */
    put_kstack(proc);
    kfree(proc);
    return 0;
}


//lab5 function4 2413575
/* 结束当前进程并记录 error_code，供父进程通过 do_wait 获取。
 * 完成地址空间清理、僵尸状态转换及子进程过继后交给调度器。正常路径不返回。 */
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

    /* 先切回启动页表，再释放旧用户地址空间的引用。
     * CPU 必须先停止使用旧根页表，最后一个使用者才能安全销毁它。 */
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
        /* 先公布退出状态和退出码，再唤醒等待中的父进程。
         * PCB 与当前内核栈仍用于退出代码和最后一次上下文切换，交给父进程回收。 */
        current->state = PROC_ZOMBIE;
        current->exit_code = error_code;

        proc = current->parent;
        if (proc->wait_state == WT_CHILD)
        {
            wakeup_proc(proc);
        }
        /* 将子进程逐个接到 initproc 的子链表头，更新 parent 与双向兄弟链。
         * 已是僵尸的子进程也要过继，并唤醒正在等待的 initproc 负责回收。 */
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
        /* 当前进程已成僵尸，调度器将跳过它，执行流转到其他可运行进程。 */
        schedule();
    }
    local_intr_restore(intr_flag);
    panic("do_exit will not return!! %d.\n", current->pid);
}

/* 请求重新调度并返回 0。系统调用的外层 trap 在返回用户态前检查 need_resched。 */
int
do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

/* 向 PID 对应的进程提交退出请求。首次设置成功返回 0，
 * 目标不存在或受保护时返回 -E_INVAL，重复请求返回 -E_KILLED。 */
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
        /* 这里仅置 PF_EXITING。目标在返回用户态前，或从可中断等待醒来后，
         * 用自己的栈进入 do_exit。唤醒可中断睡眠者，使其有机会检查退出标志。 */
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


/* 用户 ELF 在构建时作为原始字节链入内核，镜像启动时随内核进入内存。
 * _start 指向字节起始处，链接器绝对符号 _size 的值是字节数。
 * 下列宏只选择字节来源，实际用户页表和段映射由 load_icode 建立。 */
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


//lab5 function2 2411238
/* 首个用户程序的过渡内核线程。选择内嵌 ELF，成功时当前线程进入 U 态，
 * 装载失败时把错误码交回 kernel_thread_entry 的退出路径。arg 未使用。 */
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

/* init 内核线程负责启动 user_main，并回收直接子进程及过继来的孤儿。
 * arg 未使用。完成回收和内存检查后进入内核监控器。 */
static int
init_main(void *arg)
{
    (void)arg;
    /* 记录创建前的内存基线。SLOB 可以保留空闲 arena 页，
     * 因此同时核对物理页加 arena 页总量和仍在使用的堆对象字节数。 */
    size_t available_pages = nr_free_pages() + kmalloc_arena_pages();
    size_t heap_bytes = kallocated();
    int pid = kernel_thread(user_main, NULL, 0);
    if (pid < 0) {
        panic("cannot create user process: %e", pid);
    }

    /* 以 pid=0 循环等待任意子进程。返回 -E_BAD_PROC 表示子链已空，
     * 此时系统应只剩 idle 和 init。 */
    int ret;
    while ((ret = do_wait(0, NULL)) == 0) {
    }
    assert(ret == -E_BAD_PROC && current == initproc);
    assert(initproc->cptr == NULL && nr_process == 2);
    cprintf("all user-mode processes have quit.\n");
    assert(nr_free_pages() + kmalloc_arena_pages() == available_pages);
    assert(kallocated() == heap_bytes);
    cprintf("init check memory pass.\n");
    kmonitor(NULL);
    return 0;
}

/* 初始化进程表，用 idleproc 包装现有启动线程，并创建运行 init_main 的 initproc。
 * 初始化失败时停止启动，成功时由后续 cpu_idle/schedule 触发首次切换。 */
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
    /* idle 复用启动内核栈与启动页表，作为无其他可运行线程时的兜底。
     * 先把它设为 current，创建 init 时 do_fork 才能设置父进程。 */
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, idle_name);
    nr_process++;
    current = idleproc;

    /* 此时 idle 的 mm 为空，init 也是 S 态内核线程，首次被调度才运行 init_main。 */
    int pid = kernel_thread(init_main, NULL, 0);
    if (pid < 0) {
        panic("cannot create init process: %e", pid);
    }
    initproc = find_proc(pid);
    assert(initproc != NULL);
    set_proc_name(initproc, init_name);
}

