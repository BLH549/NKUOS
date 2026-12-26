/* 主机直接链接真实 default_sched.c，使用真实 proc.h/sched.h/list.h。 */
#include <proc.h>
#include <sched.h>
#include <default_sched.h>
#include <assert.h>
#include <string.h>
#include <stdarg.h>

extern int puts(const char *);
extern int printf(const char *, ...);
extern int vprintf(const char *, va_list);
extern void exit(int) __attribute__((noreturn));

void __panic(const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("ASSERT %s:%d: ", file, line);
    vprintf(fmt, ap);
    puts("");
    exit(77);
}

static void init_proc(struct proc_struct *p, int pid, int slice)
{
    memset(p, 0, sizeof(*p));
    list_init(&p->run_link);
    p->pid = pid;
    p->time_slice = slice;
}

int main(int argc, char **argv)
{
    struct sched_class *s = &default_sched_class;
    struct run_queue rq = {0}, other = {0};
    struct proc_struct a, b;
    init_proc(&a, 10, 0);
    init_proc(&b, 20, 2);
    s->init(&rq);
    s->init(&other);

    if (argc > 1) {
        if (strcmp(argv[1], "duplicate") == 0) {
            s->enqueue(&rq, &a);
            s->enqueue(&rq, &a);
        } else if (strcmp(argv[1], "wrong-queue") == 0) {
            s->enqueue(&rq, &a);
            s->dequeue(&other, &a);
        } else if (strcmp(argv[1], "double-dequeue") == 0) {
            s->enqueue(&rq, &a);
            s->dequeue(&rq, &a);
            s->dequeue(&rq, &a);
        } else {
            return 2;
        }
        return 3;
    }

    assert(strcmp(s->name, "RR_scheduler") == 0);
    assert(rq.max_time_slice == MAX_TIME_SLICE && rq.proc_num == 0);
    assert(list_empty(&rq.run_list) && rq.lab6_run_pool == NULL);
    assert(s->pick_next(&rq) == NULL);
    other.max_time_slice = 7;
    s->init(&other);
    assert(other.max_time_slice == 7);
    puts("PASS init: empty queue, default and configured quantum");

    s->enqueue(&rq, &a);
    s->enqueue(&rq, &b);
    assert(rq.proc_num == 2 && a.rq == &rq && b.rq == &rq);
    assert(a.time_slice == MAX_TIME_SLICE && b.time_slice == 2);
    assert(s->pick_next(&rq) == &a && s->pick_next(&rq) == &a);
    assert(rq.proc_num == 2);
    s->dequeue(&rq, &a);
    assert(a.rq == NULL && list_empty(&a.run_link) && rq.proc_num == 1);
    assert(s->pick_next(&rq) == &b);
    s->enqueue(&rq, &a);
    assert(s->pick_next(&rq) == &b);
    s->dequeue(&rq, &b);
    assert(s->pick_next(&rq) == &a);
    s->dequeue(&rq, &a);
    assert(s->pick_next(&rq) == NULL && rq.proc_num == 0);
    puts("PASS FIFO: A,B -> B,A; pick_next leaves queue intact");

    for (int i = 0; i < 4; i++) {
        int slices[] = {0, -2, MAX_TIME_SLICE + 1, 2};
        a.time_slice = slices[i];
        s->enqueue(&rq, &a);
        assert(a.time_slice == (i == 3 ? 2 : MAX_TIME_SLICE));
        s->dequeue(&rq, &a);
    }
    puts("PASS enqueue: zero, negative, oversized and valid remaining slices");

    a.time_slice = 2;
    a.need_resched = 0;
    s->proc_tick(&rq, &a);
    assert(a.time_slice == 1 && !a.need_resched);
    s->proc_tick(&rq, &a);
    assert(a.time_slice == 0 && a.need_resched);
    s->proc_tick(&rq, &a);
    assert(a.time_slice == 0 && a.need_resched);
    a.time_slice = -1;
    a.need_resched = 0;
    s->proc_tick(&rq, &a);
    assert(a.time_slice == -1 && a.need_resched);
    a.time_slice = 2;
    a.need_resched = 1;
    s->proc_tick(&rq, &a);
    assert(a.time_slice == 1 && a.need_resched);
    puts("PASS ticks: last tick, exhausted slice, existing reschedule request");
    return 0;
}
