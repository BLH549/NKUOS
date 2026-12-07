#ifndef __KERN_PROCESS_PROC_H__
#define __KERN_PROCESS_PROC_H__

#include <defs.h>
#include <list.h>
#include <trap.h>
#include <memlayout.h>

/* 进程生命周期。是否正在本 hart 执行由 current 判断。 */
enum proc_state
{
    PROC_UNINIT = 0, // PCB 已初始化，尚未发布给调度器
    PROC_SLEEPING,   // 等待事件，wait_state 记录原因
    PROC_RUNNABLE,   // 可被调度或已经在运行
    PROC_ZOMBIE,     // 已退出，保留退出码、内核栈和 PCB 等待回收
};

/* switch_to 保存的 S 态调度现场。布局须与 switch.S 中的槽位一致。 */
struct context
{
    uintptr_t ra; // 恢复后的继续地址，新进程首次进入 forkret
    uintptr_t sp; // 对应进程的内核栈指针
    /* s0 至 s11 是 RISC-V 调用约定要求跨调用保留的寄存器。 */
    uintptr_t s0;
    uintptr_t s1;
    uintptr_t s2;
    uintptr_t s3;
    uintptr_t s4;
    uintptr_t s5;
    uintptr_t s6;
    uintptr_t s7;
    uintptr_t s8;
    uintptr_t s9;
    uintptr_t s10;
    uintptr_t s11;
};

#define PROC_NAME_LEN 15
#define MAX_PROCESS 4096
#define MAX_PID (MAX_PROCESS * 2)

extern list_entry_t proc_list;

/* 进程控制块。关联调度现场、地址空间、进程树与退出信息。 */
struct proc_struct
{
    enum proc_state state;                 // 生命周期状态
    int pid;                               // 进程标识，未登记时为 -1
    int runs;                              // 被调度器选中的次数
    uintptr_t kstack;                      // 内核栈基址，栈向低地址增长
    volatile bool need_resched;            // 时钟中断或 yield 提交的调度请求
    struct proc_struct *parent;            // 父进程，过继后指向接管本进程的 init
    struct mm_struct *mm;                  // 用户地址空间，启动阶段的内核线程为空
    struct context context;                // switch_to 使用的内核现场
    struct trapframe *tf;                  // 当前陷入帧，初次运行前指向构造好的初始帧
    uintptr_t pgdir;                       // Sv39 根页表物理地址，用来构造 satp
    uint32_t flags;                        // 进程标志，例如 PF_EXITING
    char name[PROC_NAME_LEN + 1];          // 进程名，最后一字节为字符串终止符预留
    list_entry_t list_link;                // 全局进程链表节点，供调度遍历
    list_entry_t hash_link;                // PID 哈希桶节点，供 find_proc 查找
    int exit_code;                         // 僵尸保留的退出码，父进程通过 wait 读取
    uint32_t wait_state;                   // 等待原因及是否允许被 kill 唤醒
    struct proc_struct *cptr, *yptr, *optr; // 最年轻的子进程、年幼兄弟、年长兄弟
};

#define PF_EXITING 0x00000001 // 已请求退出，目标在合适的边界自行退出

#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000 // 此等待允许被退出请求唤醒

#define le2proc(le, member) \
    to_struct((le), struct proc_struct, member)

extern struct proc_struct *idleproc, *initproc, *current;

void proc_init(void);
void proc_run(struct proc_struct *proc);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);

char *set_proc_name(struct proc_struct *proc, const char *name);
char *get_proc_name(struct proc_struct *proc);
void cpu_idle(void) __attribute__((noreturn));

struct proc_struct *find_proc(int pid);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int do_exit(int error_code);
int do_yield(void);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_wait(int pid, int *code_store);
int do_kill(int pid);
#endif /* !__KERN_PROCESS_PROC_H__ */
