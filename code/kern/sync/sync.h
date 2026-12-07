#ifndef __KERN_SYNC_SYNC_H__
#define __KERN_SYNC_SYNC_H__

#include <defs.h>
#include <intr.h>
#include <sched.h>
#include <riscv.h>
#include <assert.h>

/* 保存本 hart 的 SIE 状态并关闭中断，返回进入临界区前是否开启。 */
static inline bool __intr_save(void)
{
    if (read_csr(sstatus) & SSTATUS_SIE)
    {
        intr_disable();
        return 1;
    }
    return 0;
}

/* 恢复调用者保存的中断状态，使内层临界区不会提前打开外层关闭的中断。 */
static inline void __intr_restore(bool flag)
{
    if (flag)
    {
        intr_enable();
    }
}

#define local_intr_save(x) \
    do                     \
    {                      \
        x = __intr_save(); \
    } while (0)
#define local_intr_restore(x) __intr_restore(x);

/* 内存锁使用低位保存占用状态，供 dup_mmap 保护源地址空间。 */
typedef volatile bool lock_t;

/* 把新锁置为空闲。 */
static inline void
lock_init(lock_t *lock)
{
    *lock = 0;
}

/* 原子地置锁位，原值为空闲时获得锁并返回真。 */
static inline bool
try_lock(lock_t *lock)
{
    return !test_and_set_bit(0, lock);
}

/* 争用时调度其他进程，恢复后重试，直至获得锁。 */
static inline void
lock(lock_t *lock)
{
    while (!try_lock(lock))
    {
        schedule();
    }
}

/* 清除占用位释放锁，原值已为空闲说明调用关系异常。 */
static inline void
unlock(lock_t *lock)
{
    if (!test_and_clear_bit(0, lock))
    {
        panic("Unlock failed.\n");
    }
}

#endif /* !__KERN_SYNC_SYNC_H__ */
