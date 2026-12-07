#include <vmm.h>
#include <sync.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#include <error.h>
#include <pmm.h>
#include <riscv.h>
#include <kmalloc.h>

/*
  vmm design include two parts: mm_struct (mm) & vma_struct (vma)
  mm is the memory manager for the set of continuous virtual memory
  area which have the same PDT. vma is a continuous virtual memory area.
  There a linear link list for vma & a redblack link list for vma in mm.
---------------
  mm related functions:
   golbal functions
     struct mm_struct * mm_create(void)
     void mm_destroy(struct mm_struct *mm)
     int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);

/* 创建空地址空间，成功返回 mm，分配失败返回 NULL。
 * 根页表由调用方建立，mm_count 在有进程接管前保持为 0。 */
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

/* 创建描述 [vm_start, vm_end) 和访问权限的 VMA。返回新对象或 NULL。
 * 调用者通过 insert_vma_struct 将它挂入地址空间。 */
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

/* 查找覆盖 addr 的 VMA，优先使用最近命中的缓存，查找失败返回 NULL。 */
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

/* 断言两个相邻 VMA 都有非空区间，且前一个的末端不越过后一个的起点。 */
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

/* 按 vm_start 将 vma 插入 mm 的有序链表，记录所属 mm 并增加区间数。 */
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* 链表已按起点排序，只需验证新区域与前后邻居的边界。 */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

/* 销毁没有使用者的 mm 元数据和所含 VMA。映射与根页表由调用者提前回收。 */
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

/* 登记 [addr, addr + len) 所覆盖的页范围和 VMA 权限。
 * 成功返回 0，并可通过 vma_store 交回新 VMA。非法或重叠区间返回 -E_INVAL，
 * 分配失败返回 -E_NO_MEM。实际物理页由调用者另行分配。 */
int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end))
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    /* VMA 按起始地址排序。对齐后的区间须与已有区间完全错开，
     * 否则同一虚拟页会有互相冲突的归属或权限。 */
    list_entry_t *list = &mm->mmap_list;
    for (list_entry_t *le = list_next(list); le != list; le = list_next(le)) {
        struct vma_struct *existing = le2vma(le, list_link);
        if (existing->vm_start >= end) {
            break;
        }
        if (start < existing->vm_end) {
            return -E_INVAL;
        }
    }

    struct vma_struct *vma = vma_create(start, end, vm_flags);
    if (vma == NULL)
    {
        return -E_NO_MEM;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    return 0;
}

//lab5 function3 2413575
/* 为子地址空间 to 复制 VMA，并建立指向父进程物理页的映射。
 * 调用者持有 from 的 mm 锁。成功返回 0，失败返回负错误码并由调用者回滚。 */
int dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    assert(to != NULL && from != NULL);
    list_entry_t *list = &(from->mmap_list), *le = list;
    while ((le = list_prev(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        struct vma_struct *nvma = vma_create(vma->vm_start, vma->vm_end, vma->vm_flags);
        if (nvma == NULL)
        {
            return -E_NO_MEM;
        }
        /* 先将新 VMA 挂入目标 mm，再复制页映射，确保中途 OOM 时 exit_mmap 可完整回收。 */
        insert_vma_struct(to, nvma);
        int ret = copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, 1);
        if (ret != 0)
        {
            return ret;
        }
    }
    return 0;
}

/* 在发布普通 fork 的子进程前统一保护父页表。刷新 TLB 后，
 * 父进程再次写入时才会看到新的只读权限。 */
void cow_protect_mmap(struct mm_struct *mm)
{
    list_entry_t *list = &mm->mmap_list;
    for (list_entry_t *le = list_next(list); le != list; le = list_next(le))
    {
        struct vma_struct *vma = le2vma(le, list_link);
        cow_protect_range(mm->pgdir, vma->vm_start, vma->vm_end);
    }
    flush_tlb();
}

/* 撤销一个已无人使用的 mm 的用户映射。根页表和 VMA 对象分别由
 * put_pgdir 和 mm_destroy 回收。 */
void exit_mmap(struct mm_struct *mm)
{
    assert(mm != NULL && mm_count(mm) == 0);
    pde_t *pgdir = mm->pgdir;
    list_entry_t *list = &(mm->mmap_list), *le = list;
    /* 先移除所有 VMA 的叶子映射并释放物理页引用。 */
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        unmap_range(pgdir, vma->vm_start, vma->vm_end);
    }
    /* 再释放已经空的下级页表。多个 VMA 可以共享这些页表页。 */
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        exit_range(pgdir, vma->vm_start, vma->vm_end);
    }
}

/* 校验 src 的 len 字节后复制到 dst。writable 指明源区间是否也需要可写。
 * 校验失败返回 0，复制完成返回 1。调用者需保证实际映射可以访问。 */
bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable)
{
    if (!user_mem_check(mm, (uintptr_t)src, len, writable))
    {
        return 0;
    }
    memcpy(dst, src, len);
    return 1;
}

/* 拆分一份已经通过 VMA 和 PTE 检查的 COW 映射。
 * 调用者在当前单核的关中断区间中保持映射和引用计数稳定。 */
static int cow_make_writable(struct mm_struct *mm, uintptr_t va, pte_t pte)
{
    struct Page *shared = pte2page(pte);
    uint32_t perm = (pte & PTE_USER) | PTE_W;
    if (page_ref(shared) == 1)
    {
        /* 其他映射已退出或拆分，可以继续使用原物理页。 */
        return page_insert(mm->pgdir, shared, va, perm);
    }

    /* 先分配并复制，再替换当前地址空间中的映射。
     * 分配失败时保留原映射和引用数。 */
    struct Page *private = alloc_page();
    if (private == NULL)
    {
        return -E_NO_MEM;
    }
    memcpy(page2kva(private), page2kva(shared), PGSIZE);
    int ret = page_insert(mm->pgdir, private, va, perm);
    if (ret != 0)
    {
        free_page(private);
        return ret;
    }
    if (perm & PTE_X)
    {
        asm volatile("fence.i" ::: "memory");
    }
    return 0;
}

/* 只处理用户指令对 COW 页的写缺页。VMA 的写许可和 PTE 标记必须同时有效。 */
int cow_handle_fault(struct mm_struct *mm, uintptr_t addr)
{
    if (mm == NULL || !user_mem_check(mm, addr, 1, 1))
    {
        return -E_INVAL;
    }
    uintptr_t va = ROUNDDOWN(addr, PGSIZE);
    pte_t *ptep = get_pte(mm->pgdir, va, 0);
    uint32_t required = PTE_V | PTE_U | PTE_COW;
    if (ptep == NULL || (*ptep & (required | PTE_W)) != required)
    {
        return -E_INVAL;
    }
    return cow_make_writable(mm, va, *ptep);
}

/* 检查供内核写回的完整区间。prepare 为真时，先把每张 COW 页变为可写，
 * 调用者须在同一关中断区间完成写回。普通只读页与保护页始终拒绝。 */
int user_write_range(struct mm_struct *mm, uintptr_t addr, size_t len, bool prepare)
{
    if (!user_mem_check(mm, addr, len, 1))
    {
        return -E_INVAL;
    }
    if (mm == NULL)
    {
        return 0;
    }
    uint32_t required = PTE_V | PTE_U;
    for (uintptr_t va = ROUNDDOWN(addr, PGSIZE); va < addr + len; va += PGSIZE)
    {
        pte_t *ptep = get_pte(mm->pgdir, va, 0);
        if (ptep == NULL || (*ptep & required) != required ||
            !(*ptep & (PTE_W | PTE_COW)))
        {
            return -E_INVAL;
        }
        if (prepare && (*ptep & PTE_COW))
        {
            int ret = cow_make_writable(mm, va, *ptep);
            if (ret != 0)
            {
                return ret;
            }
        }
    }
    return 0;
}

/* 先确保目标页可写，再通过当前页表写回用户缓冲区。 */
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    int ret = user_write_range(mm, (uintptr_t)dst, len, 1);
    if (ret == 0)
    {
        memcpy(dst, src, len);
    }
    local_intr_restore(intr_flag);
    return ret == 0;
}

/* 启动时初始化虚拟内存管理，本阶段通过自检确认 VMA 基本操作。 */
void vmm_init(void)
{
    check_vmm();
}

/* 运行本阶段的虚拟内存自检。 */
static void
check_vmm(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    check_vma_struct();
    // check_pgfault();

    cprintf("check_vmm() succeeded.\n");
}

/* 以不同顺序插入 VMA，检查链表顺序、区间查找和回收。 */
static void
check_vma_struct(void)
{
    // size_t nr_free_pages_store = nr_free_pages();

    struct mm_struct *mm = mm_create();
    assert(mm != NULL);

    int step1 = 10, step2 = step1 * 10;

    int i;
    for (i = step1; i >= 1; i--)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    for (i = step1 + 1; i <= step2; i++)
    {
        struct vma_struct *vma = vma_create(i * 5, i * 5 + 2, 0);
        assert(vma != NULL);
        insert_vma_struct(mm, vma);
    }

    list_entry_t *le = list_next(&(mm->mmap_list));

    for (i = 1; i <= step2; i++)
    {
        assert(le != &(mm->mmap_list));
        struct vma_struct *mmap = le2vma(le, list_link);
        assert(mmap->vm_start == i * 5 && mmap->vm_end == i * 5 + 2);
        le = list_next(le);
    }

    for (i = 5; i <= 5 * step2; i += 5)
    {
        struct vma_struct *vma1 = find_vma(mm, i);
        assert(vma1 != NULL);
        struct vma_struct *vma2 = find_vma(mm, i + 1);
        assert(vma2 != NULL);
        struct vma_struct *vma3 = find_vma(mm, i + 2);
        assert(vma3 == NULL);
        struct vma_struct *vma4 = find_vma(mm, i + 3);
        assert(vma4 == NULL);
        struct vma_struct *vma5 = find_vma(mm, i + 4);
        assert(vma5 == NULL);

        assert(vma1->vm_start == i && vma1->vm_end == i + 2);
        assert(vma2->vm_start == i && vma2->vm_end == i + 2);
    }

    for (i = 4; i >= 0; i--)
    {
        struct vma_struct *vma_below_5 = find_vma(mm, i);
        if (vma_below_5 != NULL)
        {
            cprintf("vma_below_5: i %x, start %x, end %x\n", i, vma_below_5->vm_start, vma_below_5->vm_end);
        }
        assert(vma_below_5 == NULL);
    }

    mm_destroy(mm);

    cprintf("check_vma_struct() succeeded!\n");
}
/* 检查 [addr, addr + len) 的地址范围与 VMA 权限。write 选择检查写或读。
 * mm 为空时检查内核地址范围。这里检查软件描述的区间，exec/wait
 * 在直接访问前还会确认实际 PTE。 */
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write)
{
    if (mm != NULL)
    {
        if (!USER_ACCESS(addr, addr + len))
        {
            return 0;
        }
        /* 区间可以跨越多个相邻 VMA。按 VMA 末端推进，
         * 中间存在空洞或其中一个 VMA 权限不足都会失败。 */
        struct vma_struct *vma;
        uintptr_t start = addr, end = addr + len;
        while (start < end)
        {
            if ((vma = find_vma(mm, start)) == NULL || start < vma->vm_start)
            {
                return 0;
            }
            if (!(vma->vm_flags & ((write) ? VM_WRITE : VM_READ)))
            {
                return 0;
            }
            /* 栈最低页留作溢出保护，写入检查也遵循这项约定。 */
            if (write && (vma->vm_flags & VM_STACK))
            {
                if (start < vma->vm_start + PGSIZE)
                { // check stack start & size
                    return 0;
                }
            }
            start = vma->vm_end;
        }
        return 1;
    }
    return KERN_ACCESS(addr, addr + len);
}
