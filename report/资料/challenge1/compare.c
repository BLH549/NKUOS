// Link the actual kernel callbacks. Only the clock and workload are simulated.
#include <default_sched.h>
#include <proc.h>
#include <assert.h>
#include <clock.h>
#include <string.h>

volatile size_t ticks;
extern int printf(const char *, ...);
extern int puts(const char *);
extern void exit(int) __attribute__((noreturn));

void __panic(const char *file, int line, const char *fmt, ...)
{
    printf("FAIL %s:%d\n", file, line);
    exit(1);
}

enum { N = 4 };
struct job { int arrival, service, weight; };
struct workload { const char *name; struct job jobs[N]; };
static const struct workload loads[] = {
    {"batch",   {{0,12,1}, {0,2,3}, {0,6,4}, {0,4,2}}},
    {"late",    {{0,16,1}, {2,3,2}, {4,1,4}, {7,2,3}}},
    {"aging",   {{0,10,2}, {1,6,1}, {8,2,3}, {9,1,4}}},
};
static struct sched_class *classes[] = {
    &fifo_sched_class, &sjf_sched_class, &srtf_sched_class, &hrrn_sched_class,
    &priority_sched_class, &default_sched_class, &stride_sched_class,
};

static void arrive(struct sched_class *s, struct run_queue *rq, struct proc_struct *p,
                   const struct job *jobs)
{
    for (int i = 0; i < N; i++) {
        if (jobs[i].arrival == ticks) {
            p[i].burst_left = jobs[i].service;
            p[i].lab6_priority = jobs[i].weight;
            list_init(&p[i].run_link);
            skew_heap_init(&p[i].lab6_run_pool);
            s->enqueue(rq, &p[i]);
        }
    }
}

static void compare(struct sched_class *s, const struct workload *load)
{
    struct run_queue rq = {.max_time_slice = MAX_TIME_SLICE};
    struct proc_struct p[N] = {0}, *cur = NULL;
    const struct job *jobs = load->jobs;
    int used[N] = {0}, first[N] = {0}, end[N] = {0};
    int done = 0, switches = 0, previous = -1;
    char trace[128] = {0};
    ticks = 0;
    s->init(&rq);
    assert(s->pick_next(&rq) == NULL);
    arrive(s, &rq, p, jobs);
    while (done < N) {
        assert(ticks < sizeof(trace) - 1);
        if (!cur) {
            cur = s->pick_next(&rq);
            if (!cur) {
                trace[ticks++] = '-';
                previous = -1;
                arrive(s, &rq, p, jobs);
                continue;
            }
            assert(cur->rq == &rq);
            s->dequeue(&rq, cur);
            assert(!cur->rq);
        }
        int i = cur - p;
        assert(i >= 0 && i < N && !end[i] && ticks >= jobs[i].arrival);
        if (!used[i])
            first[i] = ticks;
        if (previous != -1 && previous != i)
            switches++;
        previous = i;
        trace[ticks++] = 'A' + i;
        // New arrivals at a tick boundary are visible before the preemption check.
        arrive(s, &rq, p, jobs);
        s->proc_tick(&rq, cur);
        if (++used[i] == jobs[i].service) {
            end[i] = ticks;
            done++;
            cur = NULL;
        } else if (cur->need_resched) {
            cur->need_resched = 0;
            s->enqueue(&rq, cur);
            cur = NULL;
        }
    }
    assert(!rq.proc_num && !s->pick_next(&rq));
    // Independently hand-derived checks for ordering and preemption.
    if (load == &loads[0]) {
        if (s == &fifo_sched_class)
            assert(first[0] == 0 && first[1] == 12 && first[2] == 14 && first[3] == 20);
        if (s == &sjf_sched_class)
            assert(first[1] == 0 && first[3] == 2 && first[2] == 6 && first[0] == 12);
        if (s == &priority_sched_class)
            assert(first[2] == 0 && first[1] == 6 && first[3] == 8 && first[0] == 12);
    }
    if (load == &loads[1] && s == &srtf_sched_class)
        assert(first[1] == 2 && end[1] == 5 && first[2] == 5 && first[3] == 7);
    if (load == &loads[2] && s == &hrrn_sched_class)
        assert(first[1] == 10 && first[3] == 16 && first[2] == 17);
    int wait = 0, turn = 0, response = 0, worst = 0;
    for (int i = 0; i < N; i++) {
        int t = end[i] - jobs[i].arrival, w = t - jobs[i].service;
        int r = first[i] - jobs[i].arrival;
        assert(used[i] == jobs[i].service && w >= r && r >= 0);
        wait += w;
        turn += t;
        response += r;
        if (w > worst)
            worst = w;
    }
    printf("%s,%s,%s,%.2f,%.2f,%.2f,%d,%d\n", load->name, s->name, trace,
           (double)wait/N, (double)turn/N, (double)response/N, worst, switches);
}

static void edges(struct sched_class *s)
{
    struct run_queue rq = {0};
    struct proc_struct a = {0}, b = {0};
    list_init(&a.run_link);
    list_init(&b.run_link);
    ticks = 10;
    s->init(&rq);
    a.burst_left = b.burst_left = 10;
    s->enqueue(&rq, &a);
    s->enqueue(&rq, &b);
    assert(s->pick_next(&rq) == &a); // ties are FIFO
    s->dequeue(&rq, &a);
    b.burst_left = 1;
    s->proc_tick(&rq, &a);
    assert(a.need_resched == (s == &srtf_sched_class));
    s->dequeue(&rq, &b);
    assert(!rq.proc_num && !s->pick_next(&rq));
}

int main(void)
{
    for (int i = 0; i < 5; i++)
        edges(classes[i]);
    puts("load,policy,trace,wait,turnaround,response,max_wait,switches");
    for (size_t i = 0; i < sizeof(loads)/sizeof(*loads); i++)
        for (size_t j = 0; j < sizeof(classes)/sizeof(*classes); j++)
            compare(classes[j], &loads[i]);
    return 0;
}
