#ifndef __KERN_MM_PMM_H__
#define __KERN_MM_PMM_H__

#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <atomic.h>
#include <assert.h>

/* 物理页分配器的接口表，Lab 5 使用迁移来的 First-Fit 实现。 */
struct pmm_manager
{
    const char *name;                               // 分配器名称
    void (*init)(void);                             // 初始化分配器内部账本
    void (*init_memmap)(struct Page *base, size_t n); // 将从 base 开始的 n 页登记为空闲块
    struct Page *(*alloc_pages)(size_t n);           // 分配 n 张连续页，失败返回 NULL
    void (*free_pages)(struct Page *base, size_t n);  // 归还从 base 开始的 n 张连续页
    size_t (*nr_free_pages)(void);                  // 查询空闲页总数
    void (*check)(void);                            // 启动时执行分配器自检
};

extern const struct pmm_manager *pmm_manager;
extern pde_t *boot_pgdir_va;
extern const size_t nbase;
extern uintptr_t boot_pgdir_pa;

void pmm_init(void);

struct Page *alloc_pages(size_t n);
void free_pages(struct Page *base, size_t n);
size_t nr_free_pages(void);

#define alloc_page() alloc_pages(1)
#define free_page(page) free_pages(page, 1)

pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create);
struct Page *get_page(pde_t *pgdir, uintptr_t la, pte_t **ptep_store);
void page_remove(pde_t *pgdir, uintptr_t la);
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);

void load_esp0(uintptr_t esp0);
void tlb_invalidate(pde_t *pgdir, uintptr_t la);
struct Page *pgdir_alloc_page(pde_t *pgdir, uintptr_t la, uint32_t perm);
void unmap_range(pde_t *pgdir, uintptr_t start, uintptr_t end);
void exit_range(pde_t *pgdir, uintptr_t start, uintptr_t end);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
void cow_protect_range(pde_t *pgdir, uintptr_t start, uintptr_t end);

void print_pgdir(void);

/* *
 * PADDR - takes a kernel virtual address (an address that points above KERNBASE),
 * where the machine's maximum 256MB of physical memory is mapped and returns the
 * corresponding physical address.  It panics if you pass it a non-kernel virtual address.
 * */
#define PADDR(kva)                                                 \
    ({                                                             \
        uintptr_t __m_kva = (uintptr_t)(kva);                      \
        if (__m_kva < KERNBASE)                                    \
        {                                                          \
            panic("PADDR called with invalid kva %08lx", __m_kva); \
        }                                                          \
        __m_kva - va_pa_offset;                                    \
    })

/* *
 * KADDR - takes a physical address and returns the corresponding kernel virtual
 * address. It panics if you pass an invalid physical address.
 * */
#define KADDR(pa)                                                \
    ({                                                           \
        uintptr_t __m_pa = (pa);                                 \
        size_t __m_ppn = PPN(__m_pa);                            \
        if (__m_ppn >= npage)                                    \
        {                                                        \
            panic("KADDR called with invalid pa %08lx", __m_pa); \
        }                                                        \
        (void *)(__m_pa + va_pa_offset);                         \
    })

extern struct Page *pages;
extern size_t npage;
extern uint_t va_pa_offset;

/* 由 Page 在描述符数组中的索引加上 nbase，得到物理页号。 */
static inline ppn_t
page2ppn(struct Page *page)
{
    return page - pages + nbase;
}

/* 将物理页号移到地址的高位，得到该页物理基址。 */
static inline uintptr_t
page2pa(struct Page *page)
{
    return page2ppn(page) << PGSHIFT;
}

/* 按 pa 所在物理页号查找描述符。超过可管理物理页号上界时报告错误。 */
static inline struct Page *
pa2page(uintptr_t pa)
{
    if (PPN(pa) >= npage)
    {
        panic("pa2page called with invalid pa");
    }
    return &pages[PPN(pa) - nbase];
}

/* 返回物理页的内核直映地址，供 ELF 装载与 fork 复制数据使用。 */
static inline void *
page2kva(struct Page *page)
{
    return KADDR(page2pa(page));
}

/* 反查内核直映地址所在页的描述符。 */
static inline struct Page *
kva2page(void *kva)
{
    return pa2page(PADDR(kva));
}

/* 从有效叶子 PTE 提取物理地址，返回该页描述符。 */
static inline struct Page *
pte2page(pte_t pte)
{
    if (!(pte & PTE_V))
    {
        panic("pte2page called with invalid pte");
    }
    return pa2page(PTE_ADDR(pte));
}

/* 从非叶子 PDE 提取下一级页表所在物理页的描述符。 */
static inline struct Page *
pde2page(pde_t pde)
{
    return pa2page(PDE_ADDR(pde));
}

/* 读取物理页当前引用数。 */
static inline int
page_ref(struct Page *page)
{
    return page->ref;
}

/* 初始化或显式设置物理页引用数。 */
static inline void
set_page_ref(struct Page *page, int val)
{
    page->ref = val;
}

/* 增加一个引用并返回新计数。 */
static inline int
page_ref_inc(struct Page *page)
{
    page->ref += 1;
    return page->ref;
}

/* 释放一个引用并返回剩余计数，归零时由调用者按需释放物理页。 */
static inline int
page_ref_dec(struct Page *page)
{
    page->ref -= 1;
    return page->ref;
}

/* 同步页表更新并清除本 hart 缓存的地址转换。 */
static inline void flush_tlb()
{
    asm volatile("sfence.vma" ::: "memory");
}

/* 将物理页号和权限编码为有效 PTE。 */
static inline pte_t pte_create(uintptr_t ppn, int type)
{
    return (ppn << PTE_PPN_SHIFT) | PTE_V | type;
}

/* 构造有效的非叶子项，R/W/X 都为 0，地址转换继续查下一层。 */
static inline pte_t ptd_create(uintptr_t ppn)
{
    return pte_create(ppn, PTE_V);
}

extern char bootstack[], bootstacktop[];

#endif /* !__KERN_MM_PMM_H__ */
