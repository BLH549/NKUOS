#ifndef __KERN_MM_VMM_H__
#define __KERN_MM_VMM_H__

#include <defs.h>
#include <list.h>
#include <memlayout.h>
#include <sync.h>

// pre define
struct mm_struct;

/* 一段连续的用户虚拟区间 [vm_start, vm_end) 及其软件权限。 */
struct vma_struct
{
    struct mm_struct *vm_mm; // 所属地址空间
    uintptr_t vm_start;      // 起始地址，包含本地址
    uintptr_t vm_end;        // 结束地址，区间不包含本地址
    uint32_t vm_flags;       // VM_READ/WRITE/EXEC 权限及 VM_STACK 类型
    list_entry_t list_link;  // 按 vm_start 排序的链表节点
};

#define le2vma(le, member) \
    to_struct((le), struct vma_struct, member)

#define VM_READ 0x00000001
#define VM_WRITE 0x00000002
#define VM_EXEC 0x00000004
#define VM_STACK 0x00000008

/* 一个用户地址空间的 VMA 集合及其根页表，可由多个线程共享。 */
struct mm_struct
{
    list_entry_t mmap_list;        // 地址有序的 VMA 链表头
    struct vma_struct *mmap_cache; // 最近命中的 VMA，加速连续地址检查
    pde_t *pgdir;                  // 根页表的内核虚拟地址
    int map_count;                 // VMA 对象数
    void *sm_priv;                 // 为换页管理器保留，本实验初始化为空
    int mm_count;                  // 使用此地址空间的进程数
    lock_t mm_lock;                // 复制源地址空间期间使用的互斥锁
};

struct vma_struct *find_vma(struct mm_struct *mm, uintptr_t addr);
struct vma_struct *vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags);
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma);

struct mm_struct *mm_create(void);
void mm_destroy(struct mm_struct *mm);

void vmm_init(void);
int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store);
int mm_unmap(struct mm_struct *mm, uintptr_t addr, size_t len);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
void cow_protect_mmap(struct mm_struct *mm);
int cow_handle_fault(struct mm_struct *mm, uintptr_t addr);
void exit_mmap(struct mm_struct *mm);
uintptr_t get_unmapped_area(struct mm_struct *mm, size_t len);
int mm_brk(struct mm_struct *mm, uintptr_t addr, size_t len);

extern volatile unsigned int pgfault_num;
extern struct mm_struct *check_mm_struct;

bool user_mem_check(struct mm_struct *mm, uintptr_t start, size_t len, bool write);
int user_write_range(struct mm_struct *mm, uintptr_t addr, size_t len, bool prepare);
bool copy_from_user(struct mm_struct *mm, void *dst, const void *src, size_t len, bool writable);
bool copy_to_user(struct mm_struct *mm, void *dst, const void *src, size_t len);

/* 读取地址空间的使用者计数。 */
static inline int
mm_count(struct mm_struct *mm)
{
    return mm->mm_count;
}

/* 初始化或显式设置使用者计数。 */
static inline void
set_mm_count(struct mm_struct *mm, int val)
{
    mm->mm_count = val;
}

/* 新增一个使用者并返回增加后的计数。 */
static inline int
mm_count_inc(struct mm_struct *mm)
{
    mm->mm_count += 1;
    return mm->mm_count;
}

/* 移除一个使用者并返回剩余计数，归零时由调用者决定回收。 */
static inline int
mm_count_dec(struct mm_struct *mm)
{
    mm->mm_count -= 1;
    return mm->mm_count;
}

/* 对存在的地址空间获取锁，保护复制期间的元数据。 */
static inline void
lock_mm(struct mm_struct *mm)
{
    if (mm != NULL)
    {
        lock(&(mm->mm_lock));
    }
}

/* 释放对应 mm 的锁，空 mm 无需处理。 */
static inline void
unlock_mm(struct mm_struct *mm)
{
    if (mm != NULL)
    {
        unlock(&(mm->mm_lock));
    }
}

#endif /* !__KERN_MM_VMM_H__ */
