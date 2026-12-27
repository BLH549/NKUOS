// Lab6 Challenge 1: shared ready list, stable ties in enqueue order.
#include <default_sched.h>
#include <proc.h>
#include <clock.h>
#include <assert.h>

static void queue_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->lab6_run_pool = NULL;
}

static void enqueue(struct run_queue *rq, struct proc_struct *p)
{
    assert(!p->rq && list_empty(&p->run_link));
    p->ready_since = ticks;
    list_add_before(&rq->run_list, &p->run_link);
    p->rq = rq;
    rq->proc_num++;
}

static void dequeue(struct run_queue *rq, struct proc_struct *p)
{
    assert(p->rq == rq && rq->proc_num && !list_empty(&p->run_link));
    list_del_init(&p->run_link);
    p->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *fifo_pick(struct run_queue *rq)
{
    list_entry_t *head = &rq->run_list;
    return list_empty(head) ? NULL : le2proc(list_next(head), run_link);
}

// An underestimated job still has at least one tick of service left.
static uint32_t remaining(const struct proc_struct *p)
{
    return p->burst_left ? p->burst_left : 1;
}

enum policy { SHORTEST, PRIORITY, RESPONSE_RATIO };

static struct proc_struct *best_job(struct run_queue *rq, enum policy policy)
{
    struct proc_struct *best = fifo_pick(rq);
    if (!best)
        return NULL;

    size_t now = ticks;
    list_entry_t *head = &rq->run_list;
    for (list_entry_t *it = list_next(&best->run_link); it != head; it = list_next(it)) {
        struct proc_struct *p = le2proc(it, run_link);
        bool better;
        if (policy == SHORTEST)
            better = remaining(p) < remaining(best);
        else if (policy == PRIORITY)
            better = p->lab6_priority > best->lab6_priority;
        else {
            // HRRN: compare 1 + wait/service without floating point.
            __uint128_t a = now - p->ready_since;
            __uint128_t b = now - best->ready_since;
            better = a * remaining(best) > b * remaining(p);
        }
        if (better)
            best = p;
    }
    return best;
}

static struct proc_struct *shortest_pick(struct run_queue *rq)
{
    return best_job(rq, SHORTEST);
}

static struct proc_struct *priority_pick(struct run_queue *rq)
{
    return best_job(rq, PRIORITY);
}

static struct proc_struct *hrrn_pick(struct run_queue *rq)
{
    return best_job(rq, RESPONSE_RATIO);
}

static void account_tick(struct run_queue *rq, struct proc_struct *p)
{
    if (p->burst_left > 1)
        p->burst_left--;
}

static void srtf_tick(struct run_queue *rq, struct proc_struct *p)
{
    account_tick(rq, p);
    struct proc_struct *candidate = shortest_pick(rq);
    if (candidate && remaining(candidate) < remaining(p))
        p->need_resched = 1;
}

#define BASIC_CLASS(id, pick, tick)                         \
    struct sched_class id##_sched_class = {                 \
        .name = #id "_scheduler", .init = queue_init,       \
        .enqueue = enqueue, .dequeue = dequeue,             \
        .pick_next = pick, .proc_tick = tick,               \
    }

BASIC_CLASS(fifo, fifo_pick, account_tick);
BASIC_CLASS(sjf, shortest_pick, account_tick);
BASIC_CLASS(priority, priority_pick, account_tick);
BASIC_CLASS(hrrn, hrrn_pick, account_tick);
BASIC_CLASS(srtf, shortest_pick, srtf_tick);
