/* 仅在临时测试副本插入；与真实 proc.c 同一翻译单元，直接检查静态函数。 */
static int b_fail_alloc;
static int b_fail_kind;

static void *b_test_kmalloc(size_t size)
{
    if (b_fail_kind == 1 && --b_fail_alloc == 0) {
        return NULL;
    }
    return kmalloc(size);
}

static struct Page *b_test_alloc_pages(size_t count)
{
    if (b_fail_kind == 2 && --b_fail_alloc == 0) {
        return NULL;
    }
    return alloc_pages(count);
}

static struct mm_struct *b_test_mm_create(void)
{
    if (b_fail_kind == 3) {
        return NULL;
    }
    return mm_create();
}

static int b_test_dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    if (b_fail_kind == 4) {
        int ret = mm_map(to, UTEXT, PGSIZE, VM_READ | VM_WRITE, NULL);
        assert(ret == 0);
        assert(pgdir_alloc_page(to->pgdir, UTEXT, PTE_U | PTE_R | PTE_W));
        return -E_NO_MEM;
    }
    return dup_mmap(to, from);
}

static void b_test_proc(void)
{
    struct proc_struct *p = alloc_proc();
    assert(p != NULL && p->state == PROC_UNINIT && p->pid == -1);
    assert(p->runs == 0 && p->kstack == 0 && !p->need_resched);
    assert(p->parent == NULL && p->mm == NULL && p->tf == NULL);
    assert(p->pgdir == boot_pgdir_pa && p->flags == 0);
    struct context empty_context = {0};
    char empty_name[PROC_NAME_LEN + 1] = {0};
    assert(memcmp(&p->context, &empty_context, sizeof(empty_context)) == 0);
    assert(memcmp(p->name, empty_name, sizeof(empty_name)) == 0);
    assert(list_empty(&p->list_link) && list_empty(&p->hash_link));
    assert(p->exit_code == 0 && p->wait_state == 0);
    assert(p->cptr == NULL && p->yptr == NULL && p->optr == NULL);
    assert(p->rq == NULL && list_empty(&p->run_link) && p->time_slice == 0);
    assert(p->lab6_run_pool.parent == NULL && p->lab6_run_pool.left == NULL &&
           p->lab6_run_pool.right == NULL);
    assert(p->lab6_stride == 0 && p->lab6_priority == 1);
    kfree(p);
    cprintf("[B PCB] all fields initialized, detached queue and heap nodes: PASS\n");

    b_fail_kind = 1;
    b_fail_alloc = 1;
    assert(alloc_proc() == NULL);
    b_fail_kind = 0;
    cprintf("[B PCB] allocation failure: PASS\n");

    /* 不创建成功的子进程，不消耗 PID；测试在 idle 建立后、init 创建前运行。 */
    assert(current == idleproc && nr_process == 1 && list_empty(&proc_list));
    size_t before_pages = nr_free_pages(), before_heap = kallocated();
    struct mm_struct *mm = mm_create();
    assert(mm != NULL && setup_pgdir(mm) == 0);
    mm_count_inc(mm);
    current->mm = mm;
    struct trapframe tf = {0};
    for (int kind = 1; kind <= 4; kind++) {
        b_fail_kind = kind;
        b_fail_alloc = 1;
        assert(do_fork(0, 0, &tf) == -E_NO_MEM);
        b_fail_kind = 0;
        assert(nr_process == 1 && current->cptr == NULL && list_empty(&proc_list));
        assert(mm_count(mm) == 1);
        cprintf("[B fork] rollback stage %d: PASS\n", kind);
    }
    /* 第一次页面分配为内核栈，第二次为新 mm 的根页表。 */
    b_fail_kind = 2;
    b_fail_alloc = 2;
    assert(do_fork(0, 0, &tf) == -E_NO_MEM);
    b_fail_kind = 0;
    current->mm = NULL;
    assert(mm_count_dec(mm) == 0);
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    assert(nr_free_pages() == before_pages && kallocated() == before_heap);
    cprintf("[B fork] page table failure, partial-copy cleanup, resource balance: PASS\n");

    p = alloc_proc();
    assert(p != NULL && setup_kstack(p) == 0);
    tf.status = SSTATUS_SPP | SSTATUS_SPIE;
    tf.gpr.a0 = 99;
    copy_thread(p, 0, &tf);
    assert(p->tf == (struct trapframe *)(p->kstack + KSTACKSIZE) - 1);
    assert(p->context.sp == (uintptr_t)p->tf && p->tf->gpr.sp == (uintptr_t)p->tf);
    assert(p->tf->gpr.a0 == 0 && p->context.ra == (uintptr_t)forkret);
    copy_thread(p, USTACKTOP - 32, &tf);
    assert(p->tf->gpr.sp == USTACKTOP - 32 && p->tf->gpr.a0 == 0);
    put_kstack(p);
    kfree(p);
    cprintf("[B thread] protected kernel frame and inherited user stack: PASS\n");
}
