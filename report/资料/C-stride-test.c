#include <proc.h>
#include <default_sched.h>
#include <assert.h>
extern int printf(const char *, ...);
void __panic(const char *file, int line, const char *fmt, ...)
{
    printf("assertion failed at %s:%d\n", file, line);
    __builtin_trap();
}

int main(void)
{
    struct sched_class *s = &stride_sched_class;
    struct run_queue q = {0};
    struct proc_struct p[5] = {0};
    s->init(&q);
    assert(!s->pick_next(&q) && q.max_time_slice == MAX_TIME_SLICE);
    p[0].lab6_stride = 0xfffffffeU;
    p[0].time_slice = 2;
    p[1].lab6_stride = 3;
    p[1].lab6_priority = 0xffffffffU;
    s->enqueue(&q, p);
    s->enqueue(&q, p + 1);
    assert(p->time_slice == 2 && s->pick_next(&q) == p);
    assert(p->lab6_stride == (1U << 24) - 2);
    s->dequeue(&q, p);
    s->proc_tick(&q, p);
    assert(!p->need_resched);
    s->proc_tick(&q, p);
    assert(p->need_resched && !p->time_slice);
    assert(s->pick_next(&q) == p + 1 && p[1].lab6_stride == 4);
    s->dequeue(&q, p + 1);
    unsigned count[5] = {0};
    for (int i = 0; i < 5; ++i) {
        p[i].lab6_priority = i + 1;
        p[i].lab6_stride = 0;
        s->enqueue(&q, &p[i]);
    }
    for (int i = 0; i < 150000; ++i) {
        struct proc_struct *next = s->pick_next(&q);
        assert(next && next->rq == &q && q.proc_num == 5);
        count[next - p]++;
        s->dequeue(&q, next);
        assert(!next->rq && q.proc_num == 4);
        s->enqueue(&q, next);
    }
    for (int i = 0; i < 5; ++i) {
        unsigned target = 10000 * (i + 1);
        printf("weight %d: %u selections\n", i + 1, count[i]);
        assert(count[i] >= target - 1 && count[i] <= target + 1);
        s->dequeue(&q, &p[i]);
    }
    assert(!q.proc_num && !q.lab6_run_pool && !s->pick_next(&q));
    printf("PASS\n");
    return 0;
}
