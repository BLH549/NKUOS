#include <default_pmm.h>
#include <defs.h>
#include <error.h>
#include <kmalloc.h>
#include <memlayout.h>
#include <mmu.h>
#include <pmm.h>
#include <sbi.h>
#include <dtb.h>
#include <stdio.h>
#include <string.h>
#include <sync.h>
#include <vmm.h>
#include <riscv.h>

// virtual address of physical page array
struct Page *pages;
// amount of physical memory (in pages)
size_t npage = 0;
// The kernel image is mapped at VA=KERNBASE and PA=info.base
uint_t va_pa_offset;
// memory starts at 0x80000000 in RISC-V
const size_t nbase = DRAM_BASE / PGSIZE;

// virtual address of boot-time page directory
pde_t *boot_pgdir_va = NULL;
// physical address of boot-time page directory
uintptr_t boot_pgdir_pa;

// physical memory management
const struct pmm_manager *pmm_manager;

static void check_alloc_page(void);
static void check_pgdir(void);
static void check_boot_pgdir(void);

/* 选择并初始化本实验的物理页分配策略。 */
static void init_pmm_manager(void)
{
    pmm_manager = &default_pmm_manager;
    cprintf("memory management: %s\n", pmm_manager->name);
    pmm_manager->init();
}

/* 将从 base 开始的 n 个可用页描述符登记到分配器。 */
static void init_memmap(struct Page *base, size_t n)
{
    pmm_manager->init_memmap(base, n);
}

/* 分配 n 张连续的物理页，返回块首 Page 或 NULL。关中断保护空闲块账本。 */
struct Page *alloc_pages(size_t n)
{
    struct Page *page = NULL;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        page = pmm_manager->alloc_pages(n);
    }
    local_intr_restore(intr_flag);
    return page;
}

/* 归还从 base 起的 n 张连续页，修改空闲块链表时关闭本地中断。 */
void free_pages(struct Page *base, size_t n)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        pmm_manager->free_pages(base, n);
    }
    local_intr_restore(intr_flag);
}

/* 在关中断区间内读取分配器的空闲页数，供自检和进程回收核对。 */
size_t nr_free_pages(void)
{
    size_t ret;
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        ret = pmm_manager->nr_free_pages();
    }
    local_intr_restore(intr_flag);
    return ret;
}

//lab2 请补充你在lab2中的代码
//lab2 function1 2412235: DTB bounds and Page descriptor initialization.
/* 依据设备树的 RAM 范围建立物理页描述符数组，并登记可分配的内存。 */
static void page_init(void) {
    uint64_t mem_base = get_memory_base();
    uint64_t mem_size = get_memory_size();
    if (mem_base != DRAM_BASE || mem_size == 0 ||
        mem_size > (uint64_t)-1 - mem_base) {
        panic("page_init: invalid DTB memory range");
    }

    va_pa_offset = PHYSICAL_MEMORY_OFFSET;
    uintptr_t mem_end = mem_base + mem_size;
    uintptr_t managed_end = mem_end;
    if (managed_end > PADDR(KERNTOP)) {
        managed_end = PADDR(KERNTOP);
    }
    managed_end = ROUNDDOWN(managed_end, PGSIZE);
    if (managed_end <= PADDR(KERNBASE)) {
        panic("page_init: RAM does not contain the kernel");
    }
    npage = PPN(managed_end);

    /* 内核镜像结束后按页对齐放置 Page 数组，预留数组本身占用的内存。
     * 先把所有页标为保留，再把真正可用的尾部区间交给 First-Fit。 */
    extern char end[];
    uintptr_t pages_va = ROUNDUP((uintptr_t)end, PGSIZE);
    uintptr_t pages_pa = PADDR(pages_va);
    size_t descriptor_bytes = (npage - nbase) * sizeof(struct Page);
    if (pages_pa >= managed_end ||
        descriptor_bytes > managed_end - pages_pa) {
        panic("page_init: not enough RAM for page descriptors");
    }
    pages = (struct Page *)pages_va;
    memset(pages, 0, descriptor_bytes);
    for (size_t i = 0; i < npage - nbase; i++) {
        SetPageReserved(&pages[i]);
        list_init(&pages[i].page_link);
        list_init(&pages[i].pra_page_link);
    }

    uintptr_t free_begin = ROUNDUP(pages_pa + descriptor_bytes, PGSIZE);
    cprintf("physical memory: [0x%016lx, 0x%016lx)\n", mem_base, mem_end);
    cprintf("managed memory:  [0x%016lx, 0x%016lx)\n", mem_base, managed_end);
    cprintf("page descriptors: [0x%016lx, 0x%016lx), %lu entries\n",
            pages_pa, pages_pa + descriptor_bytes, npage - nbase);
    cprintf("free memory:     [0x%016lx, 0x%016lx), %lu pages\n",
            free_begin, managed_end, (managed_end - free_begin) / PGSIZE);
    if (free_begin < managed_end) {
        init_memmap(pa2page(free_begin), (managed_end - free_begin) / PGSIZE);
    }
}


// boot_map_segment - setup&enable the paging mechanism
// parameters
//  la:   linear address of this memory need to map (after x86 segment map)
//  size: memory size
//  pa:   physical address of this memory
//  perm: permission of this memory
static void boot_map_segment(pde_t *pgdir, uintptr_t la, size_t size,
                             uintptr_t pa, uint32_t perm)
{
    assert(PGOFF(la) == PGOFF(pa));
    size_t n = ROUNDUP(size + PGOFF(la), PGSIZE) / PGSIZE;
    la = ROUNDDOWN(la, PGSIZE);
    pa = ROUNDDOWN(pa, PGSIZE);
    for (; n > 0; n--, la += PGSIZE, pa += PGSIZE)
    {
        pte_t *ptep = get_pte(pgdir, la, 1);
        assert(ptep != NULL);
        *ptep = pte_create(pa >> PGSHIFT, PTE_V | perm);
    }
}

// boot_alloc_page - allocate one page using pmm->alloc_pages(1)
// return value: the kernel virtual address of this allocated page
// note: this function is used to get the memory for PDT(Page Directory
// Table)&PT(Page Table)
static void *boot_alloc_page(void)
{
    struct Page *p = alloc_page();
    if (p == NULL)
    {
        panic("boot_alloc_page failed.\n");
    }
    return page2kva(p);
}

/* 启动物理内存管理，接管汇编建立的 Sv39 根页表，运行自检并初始化内核堆。 */
void pmm_init(void)
{
    // We need to alloc/free the physical memory (granularity is 4KB or other
    // size).
    // So a framework of physical memory manager (struct pmm_manager)is defined
    // in pmm.h
    // First we should init a physical memory manager(pmm) based on the
    // framework.
    // Then pmm can alloc/free the physical memory.
    // Now the first_fit/best_fit/worst_fit/buddy_system pmm are available.
    init_pmm_manager();

    // detect physical memory space, reserve already used memory,
    // then use pmm->init_memmap to create free page list
    page_init();

    // use pmm->check to verify the correctness of the alloc/free function in a
    // pmm
    check_alloc_page();

    // create boot_pgdir, an initial page directory(Page Directory Table, PDT)
    extern char boot_page_table_sv39[];
    boot_pgdir_va = (pte_t *)boot_page_table_sv39;
    boot_pgdir_pa = PADDR(boot_pgdir_va);

    check_pgdir();

    static_assert(KERNBASE % PTSIZE == 0 && KERNTOP % PTSIZE == 0);

    // now the basic virtual memory map(see memalyout.h) is established.
    // check the correctness of the basic virtual memory map.
    check_boot_pgdir();

    kmalloc_init();
}

/* 从根页表的内核虚拟地址 pgdir 出发，查找 la 对应的 Sv39 L0 页表项。
 * create 允许创建缺失的下级页表。返回 PTE 的内核地址，无法到达 L0 时返回 NULL。
 * 返回的 PTE 槽位本身仍可能无效，是否已映射要检查 PTE_V。 */
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create)
{
    /* 每级使用虚拟页号中的 9 位索引。新建的页表页先清零，
     * 再把物理页号写入上一级非叶子项，防止未初始化的槽位被当成有效映射。 */
    pde_t *pdep1 = &pgdir[PDX1(la)];
    if (!(*pdep1 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep1 = ptd_create(page2ppn(page));
        flush_tlb();
    }

    /* 非叶子项保存下一级的物理地址，内核经 KADDR 转换后才能遍历。 */
    pde_t *pdep0 = &((pde_t *)KADDR(PDE_ADDR(*pdep1)))[PDX0(la)];
    if (!(*pdep0 & PTE_V))
    {
        struct Page *page;
        if (!create || (page = alloc_page()) == NULL)
        {
            return NULL;
        }
        set_page_ref(page, 1);
        uintptr_t pa = page2pa(page);
        memset(KADDR(pa), 0, PGSIZE);
        *pdep0 = ptd_create(page2ppn(page));
        flush_tlb();
    }
    return &((pte_t *)KADDR(PDE_ADDR(*pdep0)))[PTX(la)];
}

/* 只读查询 la 映射的物理页描述符。ptep_store 可选，用来同时取得 PTE。
 * 未映射时返回 NULL。 */
struct Page *get_page(pde_t *pgdir, uintptr_t la, pte_t **ptep_store)
{
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep_store != NULL)
    {
        *ptep_store = ptep;
    }
    if (ptep != NULL && *ptep & PTE_V)
    {
        return pte2page(*ptep);
    }
    return NULL;
}

/* 撤销 la 的一个有效映射。先清 PTE 并使缓存的地址转换失效，
 * 再减少物理页引用，避免仍有其他映射时提前释放物理页。 */
static inline void page_remove_pte(pde_t *pgdir, uintptr_t la, pte_t *ptep)
{
    if (*ptep & PTE_V)
    {
        struct Page *page = pte2page(*ptep);
        *ptep = 0;
        tlb_invalidate(pgdir, la);
        if (page_ref_dec(page) == 0)
        {
            free_page(page);
        }
    }
}

/* 撤销页对齐区间 [start, end) 的叶子映射，下级页表页留给 exit_range。 */
void unmap_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    do
    {
        pte_t *ptep = get_pte(pgdir, start, 0);
        if (ptep == NULL)
        {
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }
        if (*ptep != 0)
        {
            page_remove_pte(pgdir, start, ptep);
        }
        start += PGSIZE;
    } while (start != 0 && start < end);
}

/* 用户叶子映射已撤销后，回收与 [start, end) 相交且已经空的 L0/L1 页表页。
 * 根页表由调用方负责释放。 */
void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    uintptr_t d1start, d0start;
    int free_pt;
    pde_t *pd0, *pt, pde1, pde0;
    d1start = ROUNDDOWN(start, PDSIZE);
    d0start = ROUNDDOWN(start, PTSIZE);
    do
    {
        /* 从 L2 根项进入 L1，再遍历覆盖目标区间的 L0 页表。 */
        pde1 = pgdir[PDX1(d1start)];
        if (pde1 & PTE_V)
        {
            pd0 = page2kva(pde2page(pde1));
            do
            {
                pde0 = pd0[PDX0(d0start)];
                if (pde0 & PTE_V)
                {
                    pt = page2kva(pde2page(pde0));
                    /* 多个 VMA 可能共用一张 L0 页表，须检查整张表是否已空。 */
                    free_pt = 1;
                    for (int i = 0; i < NPTEENTRY; i++)
                        if (pt[i] & PTE_V)
                        {
                            free_pt = 0;
                            break;
                        }
                    if (free_pt)
                    {
                        free_page(pde2page(pde0));
                        pd0[PDX0(d0start)] = 0;
                    }
                }
                d0start += PTSIZE;
            } while (d0start != 0 && d0start < d1start + PDSIZE && d0start < end);
            /* L1 页表也要整表扫描。当前区间之外仍可能有其他 VMA 的映射。 */
            size_t i = 0;
            while (i < NPDEENTRY && !(pd0[i] & PTE_V)) {
                i++;
            }
            if (i == NPDEENTRY)
            {
                free_page(pde2page(pde1));
                pgdir[PDX1(d1start)] = 0;
            }
        }
        d1start += PDSIZE;
        d0start = d1start;
    } while (d1start != 0 && d1start < end);
}


//lab5 function3 2413575
/* 将 from 页表在 [start, end) 中的有效用户映射复制到 to。
 * 范围必须页对齐。share=1 时共享物理页，可写页在子页表中改用只读 COW 映射。
 * share=0 时立即复制页内容，已标记 COW 的源页在目标中恢复写权限。
 * 成功返回 0，分配失败返回负错误码，先前已插入的映射交给上层回滚。 */
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    bool copied_exec = 0;
    do
    {
        pte_t *ptep = get_pte(from, start, 0);
        if (ptep == NULL)
        {
            /* 缺少整张 L0 页表时跳到下一段 2 MiB。若只是一个 PTE 无效，
             * 则只跳过该页，子进程保留父进程的空洞和栈底保护页。 */
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }
        if (*ptep & PTE_V)
        {
            /* 保留源页的 U/R/W/X/V 权限。Sv39 取指、读和写分别检查对应权限位。 */
            uint32_t perm = (*ptep & PTE_USER);
            struct Page *page = pte2page(*ptep);
            int ret;
            if (share)
            {
                /* 真正的只读页保留原权限。已经标记 COW 的页再次 fork 时，
                 * 新映射也要继承该标记。父页表等到创建成功后才修改。 */
                if ((*ptep & PTE_COW) || (perm & PTE_W))
                {
                    perm = (perm & ~PTE_W) | PTE_COW;
                }
                ret = page_insert(to, page, start, perm);
            }
            else
            {
                /* 子进程在相同虚拟地址获得独立物理页，双方随后可以各自修改数据。
                 * 映射失败时这张新页尚未被页表接管，可以直接释放。 */
                struct Page *npage = alloc_page();
                if (npage == NULL)
                {
                    return -E_NO_MEM;
                }
                if (*ptep & PTE_COW)
                {
                    perm |= PTE_W;
                }
                memcpy(page2kva(npage), page2kva(page), PGSIZE);
                ret = page_insert(to, npage, start, perm);
                if (ret != 0)
                {
                    free_page(npage);
                    return ret;
                }
                if (perm & PTE_X)
                {
                    copied_exec = 1;
                }
            }
            if (ret != 0)
            {
                return ret;
            }
        }
        start += PGSIZE;
    } while (start != 0 && start < end);

    if (copied_exec)
    {
        /* 同步通过数据访存写入的代码，使后续取指看到新页内容。 */
        asm volatile("fence.i" ::: "memory");
    }
    return 0;
}

/* 子进程映射与登记所需资源已备齐。将父进程的可写用户页标记为只读 COW。
 * 这里不分配内存，调用者负责在全部区间处理完毕后刷新 TLB。 */
void cow_protect_range(pde_t *pgdir, uintptr_t start, uintptr_t end)
{
    while (start < end)
    {
        pte_t *ptep = get_pte(pgdir, start, 0);
        if (ptep == NULL)
        {
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }
        uint32_t writable = PTE_V | PTE_U | PTE_W;
        if ((*ptep & writable) == writable)
        {
            *ptep = (*ptep & ~(pte_t)PTE_W) | PTE_COW;
        }
        start += PGSIZE;
    }
}

//lab4 请补充你在lab4中的代码
/* 将 la 所在虚拟页映射到 page，perm 指定权限；成功返回 0，页表分配失败返回 -E_NO_MEM。
 * 先增加新页引用：若原映射为同一页则抵消增量，否则撤销旧映射；最后更新 PTE 并刷新 TLB。 */
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm)
{
    /* 插入允许分配中间页表；拿不到 PTE 时不修改目标页的引用计数。 */
    pte_t *ptep = get_pte(pgdir, la, 1);
    if (ptep == NULL)
    {
        return -E_NO_MEM;
    }

    /* 先增加引用，避免同页重映射时先减到零而误释放；同页抵消增量，异页撤销旧映射。 */
    // Take the new reference before releasing an existing mapping.
    page_ref_inc(page);
    if (*ptep & PTE_V)
    {
        if (pte2page(*ptep) == page)
        {
            page_ref_dec(page);
        }
        else
        {
            page_remove_pte(pgdir, la, ptep);
        }
    }
    /* PTE 写入物理页号和权限后使旧 TLB 项失效，确保后续访问看到新映射。 */
    *ptep = pte_create(page2ppn(page), perm);
    tlb_invalidate(pgdir, la);
    return 0;
}

/* 删除 la 所在页的映射；不创建页表，映射不存在时直接返回。 */
void page_remove(pde_t *pgdir, uintptr_t la)
{
    /* 删除不能创建页表；不存在中间页表或有效映射时直接返回。 */
    pte_t *ptep = get_pte(pgdir, la, 0);
    if (ptep != NULL)
    {
        page_remove_pte(pgdir, la, ptep);
    }
}



/* 使本 hart 的 la 地址转换缓存失效。此处按虚拟地址执行 sfence.vma，
 * 切换整个地址空间还会执行全量刷新。 */
void tlb_invalidate(pde_t *pgdir, uintptr_t la)
{
    asm volatile("sfence.vma %0" : : "r"(la) : "memory");
}

/* 分配一张物理页并按 perm 映射到 pgdir 的 la。成功返回页描述符。
 * 若无法建立映射，释放尚未接管的物理页并返回 NULL。 */
struct Page *pgdir_alloc_page(pde_t *pgdir, uintptr_t la, uint32_t perm)
{
    struct Page *page = alloc_page();
    if (page != NULL)
    {
        if (page_insert(pgdir, page, la, perm) != 0)
        {
            free_page(page);
            return NULL;
        }
        // swap_map_swappable(check_mm_struct, la, page, 0);
        page->pra_vaddr = la;
        assert(page_ref(page) == 1);
        // cprintf("get No. %d  page: pra_vaddr %x, pra_link.prev %x,
        // pra_link_next %x in pgdir_alloc_page\n", (page-pages),
        // page->pra_vaddr,page->pra_page_link.prev,
        // page->pra_page_link.next);
    }

    return page;
}

/* 调用当前物理页分配器的自检回调。 */
static void check_alloc_page(void)
{
    pmm_manager->check();
    cprintf("check_alloc_page() succeeded!\n");
}

/* 启动自检，验证页表创建、重映射、引用增减和回收。 */
static void check_pgdir(void)
{
    // assert(npage <= KMEMSIZE / PGSIZE);
    // The memory starts at 2GB in RISC-V
    // so npage is always larger than KMEMSIZE / PGSIZE
    size_t nr_free_store;

    nr_free_store = nr_free_pages();

    assert(npage <= KERNTOP / PGSIZE);
    assert(boot_pgdir_va != NULL && (uint32_t)PGOFF(boot_pgdir_va) == 0);
    assert(get_page(boot_pgdir_va, 0x0, NULL) == NULL);

    struct Page *p1, *p2;
    p1 = alloc_page();
    assert(page_insert(boot_pgdir_va, p1, 0x0, 0) == 0);

    pte_t *ptep;
    assert((ptep = get_pte(boot_pgdir_va, 0x0, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert(page_ref(p1) == 1);

    ptep = (pte_t *)KADDR(PDE_ADDR(boot_pgdir_va[0]));
    ptep = (pte_t *)KADDR(PDE_ADDR(ptep[0])) + 1;
    assert(get_pte(boot_pgdir_va, PGSIZE, 0) == ptep);

    p2 = alloc_page();
    assert(page_insert(boot_pgdir_va, p2, PGSIZE, PTE_U | PTE_R | PTE_W) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(*ptep & PTE_U);
    assert(*ptep & PTE_W);
    assert(PTE_TABLE(boot_pgdir_va[0]) && !(boot_pgdir_va[0] & PTE_U));
    assert(page_ref(p2) == 1);

    assert(page_insert(boot_pgdir_va, p1, PGSIZE, 0) == 0);
    assert(page_ref(p1) == 2);
    assert(page_ref(p2) == 0);
    assert((ptep = get_pte(boot_pgdir_va, PGSIZE, 0)) != NULL);
    assert(pte2page(*ptep) == p1);
    assert((*ptep & PTE_U) == 0);

    page_remove(boot_pgdir_va, 0x0);
    assert(page_ref(p1) == 1);
    assert(page_ref(p2) == 0);

    page_remove(boot_pgdir_va, PGSIZE);
    assert(page_ref(p1) == 0);
    assert(page_ref(p2) == 0);

    assert(page_ref(pde2page(boot_pgdir_va[0])) == 1);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_pgdir() succeeded!\n");
}

/* 验证启动页表的内核直映，并确认同一物理页的两个映射可见相同内容。 */
static void check_boot_pgdir(void)
{
    size_t nr_free_store;
    pte_t *ptep;
    int i;

    nr_free_store = nr_free_pages();

    for (i = ROUNDDOWN(KERNBASE, PGSIZE); i < npage * PGSIZE; i += PGSIZE)
    {
        assert((ptep = get_pte(boot_pgdir_va, (uintptr_t)KADDR(i), 0)) != NULL);
        assert(PTE_ADDR(*ptep) == i);
    }

    assert(boot_pgdir_va[0] == 0);

    struct Page *p;
    p = alloc_page();
    assert(page_insert(boot_pgdir_va, p, 0x100, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 1);
    assert(page_insert(boot_pgdir_va, p, 0x100 + PGSIZE, PTE_W | PTE_R) == 0);
    assert(page_ref(p) == 2);

    const char *str = "ucore: Hello world!!";
    strcpy((void *)0x100, str);
    assert(strcmp((void *)0x100, (void *)(0x100 + PGSIZE)) == 0);

    *(char *)(page2kva(p) + 0x100) = '\0';
    assert(strlen((const char *)0x100) == 0);

    pde_t *pd1 = boot_pgdir_va, *pd0 = page2kva(pde2page(boot_pgdir_va[0]));
    free_page(p);
    free_page(pde2page(pd0[0]));
    free_page(pde2page(pd1[0]));
    boot_pgdir_va[0] = 0;
    flush_tlb();

    assert(nr_free_store == nr_free_pages());

    cprintf("check_boot_pgdir() succeeded!\n");
}

// perm2str - use string 'u,r,w,-' to present the permission
static const char *perm2str(int perm)
{
    static char str[4];
    str[0] = (perm & PTE_U) ? 'u' : '-';
    str[1] = 'r';
    str[2] = (perm & PTE_W) ? 'w' : '-';
    str[3] = '\0';
    return str;
}

// get_pgtable_items - In [left, right] range of PDT or PT, find a continuous
// linear addr space
//                  - (left_store*X_SIZE~right_store*X_SIZE) for PDT or PT
//                  - X_SIZE=PTSIZE=4M, if PDT; X_SIZE=PGSIZE=4K, if PT
// paramemters:
//  left:        no use ???
//  right:       the high side of table's range
//  start:       the low side of table's range
//  table:       the beginning addr of table
//  left_store:  the pointer of the high side of table's next range
//  right_store: the pointer of the low side of table's next range
//  return value: 0 - not a invalid item range, perm - a valid item range with
//  perm permission
static int get_pgtable_items(size_t left, size_t right, size_t start,
                             uintptr_t *table, size_t *left_store,
                             size_t *right_store)
{
    if (start >= right)
    {
        return 0;
    }
    while (start < right && !(table[start] & PTE_V))
    {
        start++;
    }
    if (start < right)
    {
        if (left_store != NULL)
        {
            *left_store = start;
        }
        int perm = (table[start++] & PTE_USER);
        while (start < right && (table[start] & PTE_USER) == perm)
        {
            start++;
        }
        if (right_store != NULL)
        {
            *right_store = start;
        }
        return perm;
    }
    return 0;
}

//lab5 function1 2412235: read the active Sv39 table for SYS_pgdir.
/* 递归打印叶子映射。base 是该表覆盖区间的起点，level 从 L2 降到 L0。
 * R/W/X 全为 0 的有效中间项指向下一级，根层还须按虚拟地址 bit 38 做符号扩展。 */
static void print_sv39_table(const pte_t *table, uintptr_t base, int level)
{
    unsigned shift = PGSHIFT + 9 * level;
    uintptr_t span = (uintptr_t)1 << shift;
    for (unsigned i = 0; i < NPTEENTRY; i++) {
        pte_t pte = table[i];
        if (!(pte & PTE_V)) {
            continue;
        }
        uintptr_t start = base | ((uintptr_t)i << shift);
        if (level == 2 && (start & ((uintptr_t)1 << 38))) {
            start |= ~(((uintptr_t)1 << 39) - 1);
        }
        if (pte & (PTE_R | PTE_W | PTE_X)) {
            cprintf("L%d [0x%016lx,0x%016lx] -> 0x%016lx %c%c%c%c\n",
                    level, start, start + span - 1, PTE_ADDR(pte),
                    pte & PTE_R ? 'r' : '-', pte & PTE_W ? 'w' : '-',
                    pte & PTE_X ? 'x' : '-', pte & PTE_U ? 'u' : '-');
        } else if (level > 0) {
            print_sv39_table((const pte_t *)KADDR(PTE_ADDR(pte)), start,
                             level - 1);
        } else {
            cprintf("L0 invalid leaf at 0x%016lx: 0x%016lx\n", start, pte);
        }
    }
}

/* 从硬件 satp 读取活动的 Sv39 根页号，打印映射区间和权限。 */
void print_pgdir(void)
{
    uintptr_t satp_value = read_csr(satp);
    if ((satp_value >> 60) != SATP_MODE_SV39) {
        cprintf("pgdir: unsupported satp 0x%016lx\n", satp_value);
        return;
    }
    uintptr_t root_pa = (satp_value & (((uintptr_t)1 << 44) - 1)) << PGSHIFT;
    cprintf("Sv39 pgdir at 0x%016lx\n", root_pa);
    print_sv39_table((const pte_t *)KADDR(root_pa), 0, 2);
}
