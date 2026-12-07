#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <assert.h>

/* 让新建进程或睡眠进程成为可调度状态。置 PROC_RUNNABLE 和清 wait_state
 * 在同一个关中断区间内完成。僵尸只由 do_wait 回收。 */
void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 请补充你在lab4中的代码
/* 在关中断的临界区内，从当前线程之后循环查找可运行线程；
 * idleproc 从表头开始，找不到时以 idleproc 兜底，再调用 proc_run 切换。 */
void
schedule(void) {
    /* 保存进入前 SIE 状态并关本地中断，避免调度过程中状态被中断处理打断。 */
    bool intr_flag;
    local_intr_save(intr_flag);

    /* 本次调度已开始处理请求；idle 从表头搜索，普通线程从自身之后搜索。 */
    current->need_resched = 0;
    list_entry_t *head = &proc_list;
    list_entry_t *start = current == idleproc ? head : &current->list_link;
    list_entry_t *entry = start;
    struct proc_struct *next = idleproc;

    /* 扫描最多一圈，跳过链表头与非 RUNNABLE 项；默认候选 idleproc 负责兜底。 */
    // Walk one full cycle, including the current thread on wraparound.
    do {
        entry = list_next(entry);
        if (entry != head) {
            struct proc_struct *proc = le2proc(entry, list_link);
            if (proc->state == PROC_RUNNABLE) {
                next = proc;
                break;
            }
        }
    } while (entry != start);

    /* 只在目标与当前线程不同时切换；被切走的线程以后恢复时继续执行本函数。 */
    next->runs++;
    if (next != current) {
        proc_run(next);
    }
    local_intr_restore(intr_flag);
}
