#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

//lab6 function1-1 2412412 update alloc_proc

// ========== lab4 代码（自 lab4 平移）：init_main / proc_init ==========
// alloc_proc() 的函数体按 lab5 要求在下面 "//lab5 function2 YOUR CODE update
// alloc_proc" 处补写，这里先给出声明，避免 proc_init() 在它的定义之前调用时
// 出现隐式声明。
static struct proc_struct *alloc_proc(void);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);

// init_main - the second kernel thread used to create user_main kernel threads
static int
init_main(void *arg)
{
    bool cleanup_reported = 0;
    int pid = kernel_thread(user_main, NULL, 0);
    if (pid < 0) {
        panic("cannot create user_main: %d\n", pid);
    }
    for (;;) {
        if (do_wait(0, NULL) == -E_BAD_PROC) {
            bool intr_flag, no_children = 0;
            local_intr_save(intr_flag);
            if (current->cptr == NULL) {
                current->state = PROC_SLEEPING;
                current->wait_state = WT_CHILD;
                no_children = 1;
            }
            local_intr_restore(intr_flag);
            if (no_children && !cleanup_reported) {
                assert(nr_process == 2);
                cprintf("all user-mode processes have quit.\n");
                cprintf("init check memory pass.\n");
                cleanup_reported = 1;
                panic("initproc exit.\n");
            }
            schedule();
        }
    }
}

// proc_init - initialize the process table and create the first kernel thread
void
proc_init(void)
{
    int i;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc.\n");
    }
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process = 1;
    current = idleproc;

    int pid = kernel_thread(init_main, "Hello world!!", 0);
    if (pid <= 0)
    {
        panic("cannot alloc initproc.\n");
    }
    initproc = find_proc(pid);
    if (initproc == NULL)
    {
        panic("cannot find initproc.\n");
    }
    set_proc_name(initproc, "init");
    assert(initproc->pid == 1);
    assert(nr_process == 2);
}

static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc != NULL) {
        memset(proc, 0, sizeof(*proc));
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->pgdir = boot_pgdir_pa;
        list_init(&proc->list_link);
        list_init(&proc->hash_link);
        //lab6 function1-1 2412412 update alloc_proc
        proc->rq = NULL;
        list_init(&proc->run_link);
        proc->time_slice = 0;
        skew_heap_init(&proc->lab6_run_pool);
        proc->lab6_stride = 0;
        proc->lab6_priority = 1;
    }
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    if (fn == NULL) return -E_INVAL;
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.status = read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE;
    tf.epc = (uintptr_t)kernel_thread_entry;
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}

void
proc_run(struct proc_struct *proc)
{
    if (proc != current) {
        bool intr_flag;
        local_intr_save(intr_flag);
        struct proc_struct *prev = current;
        current = proc;
        lsatp(proc->pgdir);
        asm volatile ("sfence.vma" ::: "memory");
        switch_to(&prev->context, &proc->context);
        local_intr_restore(intr_flag);
    }
}

void
cpu_idle(void)
{
    for (;;) {
        if (current->need_resched) schedule();
    }
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 YOUR CODE update copy_mm
// copy_mm - decide whether the child shares or duplicates the address space
//   - kernel threads (current->mm == NULL) run on the boot address space
//   - CLONE_VM children (kernel_thread) share the parent's mm
//   - a normal fork gets a brand new mm with a copied vma set and copied pages
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;
    bool intr_flag;

    // kernel thread: it has no address space of its own, keep proc->mm NULL
    if (oldmm == NULL)
    {
        proc->mm = NULL;
        return 0;
    }

    // shared address space: only take one more reference, never copy pages
    if (clone_flags & CLONE_VM)
    {
        local_intr_save(intr_flag);
        {
            proc->mm = oldmm;
            mm_count_inc(oldmm);
        }
        local_intr_restore(intr_flag);
        // keep the physical page directory address in sync with the shared mm
        proc->pgdir = PADDR(oldmm->pgdir);
        return 0;
    }

    // normal fork: build a new mm and duplicate the mappings of the parent
    if ((mm = mm_create()) == NULL)
    {
        return -E_NO_MEM;
    }
    // mm_destroy() and exit_mmap() both assert mm_count == 0, so the new mm is
    // kept with one temporary reference until it is either given to the child
    // or rolled back below
    mm_count_inc(mm);
    if (setup_pgdir(mm) != 0)
    {
        mm_count_dec(mm);
        mm_destroy(mm);
        return -E_NO_MEM;
    }

    lock_mm(oldmm);
    int ret = dup_mmap(mm, oldmm);
    unlock_mm(oldmm);

    if (ret != 0)
    {
        // drop the temporary reference first: exit_mmap() and mm_destroy()
        // both require mm_count == 0
        mm_count_dec(mm);
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
        return ret;
    }

    proc->mm = mm;
    // keep the physical page directory address in sync with the new mm
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}

static void
copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf)
{
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = stack ? stack : proc->kstack + KSTACKSIZE;
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

//lab5 function3 YOUR CODE
// do_fork - create a child from "current": proc_struct, kernel stack, address
// space and trap frame, then make it runnable
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc;
    bool intr_flag;

    if (nr_process >= MAX_PROCESS)
    {
        goto fork_out;
    }

    ret = -E_NO_MEM;
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
    proc->parent = current;

    if (setup_kstack(proc) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    if (copy_mm(clone_flags, proc) != 0)
    {
        goto bad_fork_cleanup_kstack;
    }
    copy_thread(proc, stack, tf);

    // pid allocation and insertion into the hash list and the process tree
    // must be atomic, otherwise two children could get the same pid
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc);
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);
    ret = proc->pid;

fork_out:
    return ret;

bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}

//lab5 function4 YOUR CODE
// ========== lab5 function4：进程退出 / 让出 CPU / 发送退出信号 ==========

/* Move children to initproc using the same sibling ordering as set_links. */
static void
reparent_children(struct proc_struct *proc)
{
    assert(proc != NULL && initproc != NULL);

    while (proc->cptr != NULL) {
        struct proc_struct *child = proc->cptr;
        proc->cptr = child->optr;
        if (proc->cptr != NULL) proc->cptr->yptr = NULL;
        child->parent = initproc;
        child->yptr = NULL;
        child->optr = initproc->cptr;
        if (child->optr != NULL) child->optr->yptr = child;
        initproc->cptr = child;
    }
}

/* *
 * do_exit - terminate the current process.
 *
 * The user address space is released first (a shared mm is destroyed only by
 * its last owner), then the current process turns into a zombie, its children
 * are adopted by initproc and its parent, if it is waiting, is woken up.
 * Finally the CPU is handed over to another process, so this function never
 * returns.
 * */
int
do_exit(int error_code)
{
    if (current == idleproc || current == initproc)
    {
        panic("do_exit(): cannot exit the kernel thread %d.\n", current->pid);
    }

    bool intr_flag;

    // Case 2/3: release the user address space of the current process
    if (current->mm != NULL)
    {
        struct mm_struct *mm = current->mm;
        bool last = 0;      // 1: this process is the last owner of the mm

        local_intr_save(intr_flag);
        {
            last = (mm_count_dec(mm) == 0);
        }
        local_intr_restore(intr_flag);

        lsatp(boot_pgdir_pa);
        asm volatile ("sfence.vma" ::: "memory");

        // only the last owner destroys the address space; the pages of a
        // shared mm survive until the last process releases it
        if (last)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }

        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
    }

    local_intr_save(intr_flag);
    {
        current->state = PROC_ZOMBIE;
        current->exit_code = error_code;
        current->flags |= PF_EXITING;

        // Case 5: wake up the parent, it may be waiting for this zombie
        if (current->parent != NULL && (current->parent->wait_state & WT_CHILD))
        {
            wakeup_proc(current->parent);
        }

        // Case 6: our children are handed over to initproc
        if (current->cptr != NULL)
        {
            reparent_children(current);
            if (initproc->wait_state & WT_CHILD)
            {
                wakeup_proc(initproc);
            }
        }
    }
    local_intr_restore(intr_flag);

    schedule();

    panic("do_exit(): zombie process %d was scheduled again.\n", current->pid);
}

/* *
 * do_yield - give up the CPU voluntarily.
 *
 * Only need_resched is set: the actual context switch is done by trap() when
 * the system call returns to user mode, so scheduling here would be a double
 * schedule.  The state of the current process stays PROC_RUNNABLE.
 * */
int
do_yield(void)
{
    bool intr_flag;

    local_intr_save(intr_flag);
    {
        current->need_resched = 1;
    }
    local_intr_restore(intr_flag);

    return 0;
}

/* *
 * do_kill - ask the process "pid" to exit.
 *
 * do_exit() only handles the current process, therefore this function just
 * raises PF_EXITING on the target: the flag is consumed by trap() when the
 * target returns to user mode (a sleeping target is woken up first so that it
 * comes back to the kernel to be killed).
 * */
int
do_kill(int pid)
{
    if (pid <= 0 || pid >= MAX_PID)
    {
        return -E_INVAL;
    }

    struct proc_struct *proc = find_proc(pid);
    if (proc == NULL)
    {
        return -E_INVAL;
    }

    if (proc == idleproc || proc == initproc)
    {
        return -E_INVAL;
    }

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->flags |= PF_EXITING;

        if (proc->state == PROC_SLEEPING)
        {
            wakeup_proc(proc);
        }
    }
    local_intr_restore(intr_flag);

    return 0;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}


//lab5 function2 YOUR CODE





static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    const uintptr_t code = USERBASE;
    const uintptr_t name_va = USERBASE + PGSIZE;
    const uintptr_t binary_va = USERBASE + 2 * PGSIZE;
    size_t name_len;
    struct mm_struct *mm;
    int ret = -E_NO_MEM;

    if (name == NULL || binary == NULL || size == 0 || current->mm != NULL ||
        !KERN_ACCESS((uintptr_t)name, (uintptr_t)name + strlen(name) + 1) ||
        !KERN_ACCESS((uintptr_t)binary, (uintptr_t)binary + size)) {
        return -E_INVAL;
    }
    name_len = strlen(name) + 1;
    if (binary_va + size < binary_va || !USER_ACCESS(code, binary_va + size)) {
        return -E_TOO_BIG;
    }
    if ((mm = mm_create()) == NULL) return -E_NO_MEM;
    if ((ret = setup_pgdir(mm)) != 0) goto failed;
    if ((ret = mm_map(mm, code, PGSIZE, VM_READ | VM_EXEC, NULL)) != 0 ||
        (ret = mm_map(mm, name_va, PGSIZE, VM_READ, NULL)) != 0 ||
        (ret = mm_map(mm, binary_va, size, VM_READ, NULL)) != 0) goto failed;

    struct Page *page = pgdir_alloc_page(mm->pgdir, code, PTE_U | PTE_R | PTE_X);
    if (page == NULL) { ret = -E_NO_MEM; goto failed; }
    memset(page2kva(page), 0, PGSIZE);
    uint32_t *trampoline = page2kva(page);
    trampoline[0] = 0x00000073; // ecall SYS_exec
    trampoline[1] = 0x00050593; // mv a1, a0 (preserve exec error)
    trampoline[2] = 0x00100513; // li a0, SYS_exit
    trampoline[3] = 0x00000073; // ecall SYS_exit

    for (uintptr_t va = name_va; va < name_va + PGSIZE; va += PGSIZE) {
        page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R);
        if (page == NULL) { ret = -E_NO_MEM; goto failed; }
        memset(page2kva(page), 0, PGSIZE);
        memcpy(page2kva(page), name, name_len);
    }
    uintptr_t end = binary_va + size;
    for (uintptr_t va = ROUNDDOWN(binary_va, PGSIZE); va < end; va += PGSIZE) {
        page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R);
        if (page == NULL) { ret = -E_NO_MEM; goto failed; }
        memset(page2kva(page), 0, PGSIZE);
        uintptr_t start = va < binary_va ? binary_va : va;
        uintptr_t limit = va + PGSIZE < end ? va + PGSIZE : end;
        memcpy((char *)page2kva(page) + start - va,
               binary + start - binary_va, limit - start);
    }

    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    asm volatile ("sfence.vma\n .word 0x0000100f" ::: "memory");
    memset(current->tf, 0, sizeof(*current->tf));
    current->tf->gpr.a0 = SYS_exec;
    current->tf->gpr.a1 = name_va;
    current->tf->gpr.a2 = name_len - 1;
    current->tf->gpr.a3 = binary_va;
    current->tf->gpr.a4 = size;
    current->tf->gpr.sp = USTACKTOP;
    current->tf->epc = code;
    current->tf->status = SSTATUS_SPIE | SSTATUS_SUM;
    forkrets(current->tf);
    panic("kernel_execve: unexpected return from user trampoline\n");

failed:
    if (mm->pgdir != NULL) {
        exit_mmap(mm);
        put_pgdir(mm);
    }
    mm_destroy(mm);
    return ret;
}

static int
user_main(void *arg)
{
#ifdef TEST
    int ret = KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    int ret = KERNEL_EXECVE(priority);
#endif
    panic("kernel_execve failed: %d\n", ret);
}

static bool
mapping_overlaps(struct mm_struct *mm, uintptr_t start, uintptr_t end)
{
    list_entry_t *le = &mm->mmap_list;
    while ((le = list_next(le)) != &mm->mmap_list) {
        struct vma_struct *vma = le2vma(le, list_link);
        if (start < vma->vm_end && end > vma->vm_start) return 1;
    }
    return 0;
}

static int
load_icode(unsigned char *binary, size_t size)
{
    if (current->mm != NULL || size < sizeof(struct elfhdr)) return -E_INVAL_ELF;
    struct elfhdr *elf = (struct elfhdr *)binary;
    if (elf->e_magic != ELF_MAGIC || elf->e_elf[0] != 2 || elf->e_elf[1] != 1 ||
        elf->e_machine != 243 || elf->e_phentsize != sizeof(struct proghdr) ||
        (elf->e_phoff & (sizeof(uint64_t) - 1)) != 0 || elf->e_phoff > size || elf->e_phnum > (size - elf->e_phoff) / sizeof(struct proghdr))
        return -E_INVAL_ELF;

    struct mm_struct *mm = mm_create();
    if (mm == NULL) return -E_NO_MEM;
    int ret = setup_pgdir(mm);
    if (ret != 0) { mm_destroy(mm); return ret; }
    bool entry_ok = 0;
    for (size_t i = 0; i < elf->e_phnum; i++) {
        struct proghdr *ph = (struct proghdr *)(binary + elf->e_phoff + i * sizeof(*ph));
        if (ph->p_type != ELF_PT_LOAD) continue;
        if (ph->p_filesz > ph->p_memsz || ph->p_offset > size ||
            ph->p_filesz > size - ph->p_offset || ph->p_va + ph->p_memsz < ph->p_va ||
            (ph->p_memsz && !USER_ACCESS(ph->p_va, ph->p_va + ph->p_memsz))) {
            ret = -E_INVAL_ELF; goto bad;
        }
        if (!ph->p_memsz) continue;
        uint32_t vm = 0, perm = PTE_U;
        if (ph->p_flags & ELF_PF_R) { vm |= VM_READ; perm |= PTE_R; }
        if (ph->p_flags & ELF_PF_W) { vm |= VM_WRITE; perm |= PTE_R | PTE_W; }
        if (ph->p_flags & ELF_PF_X) { vm |= VM_EXEC; perm |= PTE_X; }
        if (!(perm & (PTE_R | PTE_X))) { ret = -E_INVAL_ELF; goto bad; }
        if (mapping_overlaps(mm, ROUNDDOWN(ph->p_va, PGSIZE), ROUNDUP(ph->p_va + ph->p_memsz, PGSIZE))) {
            ret = -E_INVAL_ELF; goto bad;
        }
        if ((ret = mm_map(mm, ph->p_va, ph->p_memsz, vm, NULL)) != 0) goto bad;
        uintptr_t end = ph->p_va + ph->p_memsz;
        for (uintptr_t va = ROUNDDOWN(ph->p_va, PGSIZE); va < end; va += PGSIZE) {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (page == NULL) { ret = -E_NO_MEM; goto bad; }
            memset(page2kva(page), 0, PGSIZE);
            uintptr_t start = va < ph->p_va ? ph->p_va : va;
            uintptr_t file_end = ph->p_va + ph->p_filesz;
            uintptr_t limit = va + PGSIZE < file_end ? va + PGSIZE : file_end;
            if (start < limit)
                memcpy((char *)page2kva(page) + (start - va), binary + ph->p_offset + (start - ph->p_va), limit - start);
        }
        if ((ph->p_flags & ELF_PF_X) && elf->e_entry >= ph->p_va && elf->e_entry < end) entry_ok = 1;
    }
    if (!entry_ok) { ret = -E_INVAL_ELF; goto bad; }
    if (mapping_overlaps(mm, USTACKTOP - USTACKSIZE, USTACKTOP)) { ret = -E_INVAL_ELF; goto bad; }
    if ((ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE, VM_READ | VM_WRITE | VM_STACK, NULL)) != 0) goto bad;
    for (uintptr_t va = USTACKTOP - USTACKSIZE; va < USTACKTOP; va += PGSIZE) {
        struct Page *page = pgdir_alloc_page(mm->pgdir, va, PTE_U | PTE_R | PTE_W);
        if (page == NULL) { ret = -E_NO_MEM; goto bad; }
        memset(page2kva(page), 0, PGSIZE);
    }
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    asm volatile ("sfence.vma\n .word 0x0000100f" ::: "memory");
    uintptr_t status = current->tf->status;
    memset(current->tf, 0, sizeof(*current->tf));
    current->tf->gpr.sp = USTACKTOP;
    current->tf->epc = elf->e_entry;
    current->tf->status = (status & ~SSTATUS_SPP) | SSTATUS_SPIE;
    return 0;
bad:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    if (name == NULL || binary == NULL || size == 0 || len == 0) return -E_INVAL;
    if (len > PROC_NAME_LEN) len = PROC_NAME_LEN;
    struct mm_struct *oldmm = current->mm;
    if (oldmm != NULL && !user_mem_check(oldmm, (uintptr_t)name, len, 0)) return -E_FAULT;
    char local_name[PROC_NAME_LEN + 1] = {0};
    memcpy(local_name, name, len);
    unsigned char *copy = NULL;
    if (oldmm != NULL) {
        if (!USER_ACCESS((uintptr_t)binary, (uintptr_t)binary + size) ||
            !user_mem_check(oldmm, (uintptr_t)binary, size, 0)) return -E_FAULT;
        if ((copy = kmalloc(size)) == NULL) return -E_NO_MEM;
        memcpy(copy, binary, size);
        binary = copy;
    } else if (!KERN_ACCESS((uintptr_t)binary, (uintptr_t)binary + size)) {
        return -E_FAULT;
    }
    if (oldmm != NULL) {
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        asm volatile ("sfence.vma" ::: "memory");
        if (mm_count_dec(oldmm) == 0) {
            exit_mmap(oldmm);
            put_pgdir(oldmm);
            mm_destroy(oldmm);
        }
    }
    set_proc_name(current, local_name);
    int ret = load_icode(binary, size);
    if (copy != NULL) kfree(copy);
    return ret;
}

int
do_wait(int pid, int *code_store)
{
    if (code_store != NULL && !user_mem_check(current->mm, (uintptr_t)code_store, sizeof(*code_store), 1)) return -E_FAULT;
    for (;;) {
        bool intr_flag, found = 0;
        local_intr_save(intr_flag);
        struct proc_struct *child = current->cptr;
        while (child != NULL) {
            if (pid == 0 || child->pid == pid) {
                found = 1;
                if (child->state == PROC_ZOMBIE) {
                    int code = child->exit_code;
                    unhash_proc(child);
                    remove_links(child);
                    local_intr_restore(intr_flag);
                    put_kstack(child);
                    kfree(child);
                    if (code_store != NULL) *code_store = code;
                    return 0;
                }
            }
            child = child->optr;
        }
        if (!found) { local_intr_restore(intr_flag); return -E_BAD_PROC; }
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        local_intr_restore(intr_flag);
        schedule();
        if (current->flags & PF_EXITING) return -E_KILLED;
    }
}
