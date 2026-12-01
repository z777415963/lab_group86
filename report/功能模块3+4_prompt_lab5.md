# Lab 5 提示词汇总

## 功能模块三

负责人：2412412-郑志昊

[PROMPT]

任务：修改以下三个文件中的四个函数，实现“从父进程复制出子进程”的完整链路：
kern/process/proc.c：实现 do_fork 与 copy_mm；
kern/mm/vmm.c：实现 dup_mmap；
kern/mm/pmm.c：实现 copy_range。

do_fork 是总入口，负责创建子进程控制块、分配内核栈、复制地址空间、复制执行上下文、接入进程树并唤醒；copy_mm 决定共享还是复制地址空间；dup_mmap 按 vma 粒度复制虚拟内存区间；copy_range 按页粒度复制页面内容并建立新页表映射。

操作要求：你必须在项目中修改实际文件，而不是仅展示代码。保留文件中现有代码，只在标有 //lab5 function3 YOUR CODE、//lab5 function4 YOUR CODE 的标记位置补全，不要删除或改写既有逻辑。alloc_proc、kernel_thread、copy_thread、setup_kstack、get_pid、set_links、hash_proc、wakeup_proc 属于其他功能模块，你只能调用，不得修改其定义。kernel_thread 属于模块二，它调用 do_fork，你实现 do_fork 时不要改动 kernel_thread。

输出要求：直接进行文件操作，使用下面 [RELY]、[GUARANTEE]、[SPECIFICATION] 中的信息。以工程真实代码为准，不要引入无关功能，不要新增公开接口。


[RELY]

// 进程状态与标志（kern/process/proc.h）
enum proc_state { PROC_UNINIT, PROC_SLEEPING, PROC_RUNNABLE, PROC_ZOMBIE };
#define PF_EXITING 0x00000001
#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000
#define MAX_PID (MAX_PROCESS * 2)   // MAX_PROCESS = 4096

struct proc_struct {
    enum proc_state state;
    int pid;
    int runs;
    uintptr_t kstack;
    volatile bool need_resched;
    struct proc_struct *parent;
    struct mm_struct *mm;
    struct context context;
    struct trapframe *tf;
    uintptr_t pgdir;
    uint32_t flags;
    char name[PROC_NAME_LEN + 1];
    list_entry_t list_link;
    list_entry_t hash_link;
    int exit_code;
    uint32_t wait_state;
    struct proc_struct *cptr, *yptr, *optr;
};

// 虚拟内存（kern/mm/vmm.h）
struct vma_struct {
    struct mm_struct *vm_mm;
    uintptr_t vm_start;
    uintptr_t vm_end;
    uint32_t vm_flags;
    list_entry_t list_link;
};
#define VM_READ 0x1
#define VM_WRITE 0x2
#define VM_EXEC 0x4
#define VM_STACK 0x8

struct mm_struct {
    list_entry_t mmap_list;
    struct vma_struct *mmap_cache;
    pde_t *pgdir;
    int map_count;
    void *sm_priv;
    int mm_count;
    lock_t mm_lock;
};
// 内联辅助：mm_count(mm)、set_mm_count(mm,val)、mm_count_inc(mm)、mm_count_dec(mm)、
//           lock_mm(mm)、unlock_mm(mm)

// 页描述符（kern/mm/memlayout.h）
struct Page { int ref; uint64_t flags; ... };
// 宏：PGSIZE、KSTACKPAGE、KSTACKSIZE、USER_ACCESS(start,end)

// 可用函数（均已实现，只能调用）
struct proc_struct *alloc_proc(void);                 // 模块二，返回已初始化的 proc 或 NULL
int setup_kstack(struct proc_struct *proc);           // 0 或 -E_NO_MEM
void put_kstack(struct proc_struct *proc);
void copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf); // 模块二/基础
int get_pid(void);
void set_links(struct proc_struct *proc);             // 建立 parent/cptr/yptr/optr 并加入 proc_list
void hash_proc(struct proc_struct *proc);
void unhash_proc(struct proc_struct *proc);
void wakeup_proc(struct proc_struct *proc);
struct proc_struct *find_proc(int pid);

struct mm_struct *mm_create(void);                    // mm_count 初始为 0
void mm_destroy(struct mm_struct *mm);                // 断言 mm_count == 0
int setup_pgdir(struct mm_struct *mm);                // 0 或 -E_NO_MEM
void put_pgdir(struct mm_struct *mm);
struct vma_struct *vma_create(uintptr_t start, uintptr_t end, uint32_t flags);
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma);
struct vma_struct *find_vma(struct mm_struct *mm, uintptr_t addr);
void exit_mmap(struct mm_struct *mm);                 // 断言 mm_count == 0

pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create); // create=0 不分配页表
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);
// page_insert 内部先 page_ref_inc，旧映射有效则 page_remove_pte；成功返回 0，失败 -E_NO_MEM
struct Page *alloc_page(void);
void free_page(struct Page *page);
void *page2kva(struct Page *page);
struct Page *pte2page(pte_t pte);
uintptr_t page2pa(struct Page *page);
void *memset(void *s, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);

// 全局
extern struct proc_struct *current, *idleproc, *initproc;
extern list_entry_t proc_list;
// 临界区：local_intr_save(intr_flag) / local_intr_restore(intr_flag)

// 错误码：-E_NO_MEM、-E_INVAL、-E_KILLED（error.h）


[GUARANTEE]

必须实现或修改的接口：
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);   // kern/process/proc.c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);         // kern/process/proc.c
int dup_mmap(struct mm_struct *to, struct mm_struct *from);                 // kern/mm/vmm.c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share); // kern/mm/pmm.c

你可以根据需要添加：
辅助函数（建议设为 static，仅本模块内部使用）；
内部使用的宏定义；
模块内部的静态变量。

不得修改 alloc_proc、kernel_thread、copy_thread、setup_kstack、get_pid、set_links、hash_proc、wakeup_proc、mm_create、setup_pgdir、exit_mmap、get_pte、page_insert 的已有定义。


[SPECIFICATION]

do_fork

Pre-Condition：
tf 指向当前进程（current）的用户态 trapframe，或为内核线程路径传入的合法 trapframe；
clone_flags 为 0 表示普通 fork（复制地址空间），非 0（含 CLONE_VM 语义）表示内核线程/共享地址空间路径；
调用者已持有必要的锁或处于可睡眠上下文；current 非 NULL。

Post-Condition：
成功时返回新子进程的 pid（> 0），子进程已处于 PROC_RUNNABLE，已加入 proc_list 与 hash_list，父子/兄弟链已建立，内核栈与 trapframe 已就绪；
失败时返回负错误码，且不泄漏内核栈、proc_struct、页表或页帧。

Case 1（分配 proc 失败）：
alloc_proc() 返回 NULL，直接返回 -E_NO_MEM，不修改任何全局状态。

Case 2（内核栈分配失败）：
setup_kstack 返回非 0，释放已分配的 proc（按其分配方式回收），返回 -E_NO_MEM。

Case 3（地址空间复制失败）：
copy_mm 返回负错误码，调用 put_kstack 释放内核栈，释放 proc，返回该错误码；若 copy_mm 内部已创建 mm，由 copy_mm 负责回滚，do_fork 不重复释放。

Case 4（正常路径）：
依次完成 alloc_proc、setup_kstack、copy_mm、copy_thread；在临界区内完成 proc->pid = get_pid()、hash_proc(proc)、set_links(proc)；临界区外或临界区内调用 wakeup_proc(proc) 使子进程可调度；返回 proc->pid。
子进程的 tf 由 copy_thread 基于 tf 构造，do_fork 不直接改写 tf。

Requirements：
get_pid、hash_proc、set_links 必须在同一临界区内完成，避免并发插入相同 pid 或破坏进程树；
wakeup_proc 不得在子进程尚未接入进程树之前调用；
失败路径必须与成功路径的资源分配严格配对，不得泄漏。


copy_mm

Pre-Condition：
proc 是刚由 alloc_proc 创建、尚未接入进程树的子进程；
current 非 NULL；clone_flags 已由 do_fork 传入。

Post-Condition：
成功时 proc->mm 已指向合法 mm_struct（共享路径与 current->mm 相同且引用计数已增；复制路径为新建 mm 且页表与 vma 已复制），返回 0；
失败时 proc->mm 保持 NULL 或已回滚，返回负错误码，不泄漏 mm、页目录或页帧。

Case 1（内核线程路径）：
current->mm == NULL，将 proc->mm 置 NULL，返回 0；不创建 mm，不复制页表。

Case 2（共享地址空间路径）：
clone_flags 表示共享（如含 CLONE_VM），将 proc->mm 指向 current->mm，在临界区内递增 mm_count，返回 0；不得调用 dup_mmap。

Case 3（复制地址空间路径）：
mm_create() 失败返回 -E_NO_MEM；成功后递增 mm_count，setup_pgdir 失败则回滚 mm 并返回 -E_NO_MEM；在 lock_mm(current->mm) 保护下调用 dup_mmap(mm, current->mm)，失败则依次 exit_mmap(mm)、put_pgdir(mm)、递减并 mm_destroy(mm)，返回错误码；成功则 proc->mm = mm，返回 0。

Requirements：
共享路径只增引用计数，绝不复制页表；
复制路径中 mm_count 的递增与失败回滚必须配对，mm_destroy 只能在 mm_count 归零后调用；
若实验要求 proc->pgdir 与 proc->mm->pgdir 同步，应在 proc->mm 确定后显式赋值并注释。


dup_mmap

Pre-Condition：
to 是新建的 mm_struct，to->pgdir 已由 setup_pgdir 建立，to->mmap_list 为空；
from 是父进程的 mm_struct，from->pgdir 有效，from->mmap_list 中 vma 按 vm_start 升序排列且互不重叠；
调用者已持有 from 的 mm_lock（由 copy_mm 保证）。

Post-Condition：
成功时 to 拥有与 from 一一对应的 vma（区间、权限一致、按序插入），且 [vm_start, vm_end) 内所有已映射页已复制到 to->pgdir，返回 0；
失败时返回负错误码，to 中已插入的 vma 与已映射页由 copy_mm 统一回滚，dup_mmap 不自行回滚。

Case 1（vma 创建失败）：
vma_create 返回 NULL，返回 -E_NO_MEM。

Case 2（页复制失败）：
copy_range 返回非 0，直接返回该错误码，不再处理后续 vma。

Case 3（正常路径）：
遍历 from->mmap_list，对每个 vma 创建新 vma 并 insert_vma_struct(to, new_vma)，随后以 share = false 调用 copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, false)；全部成功后返回 0。

Requirements：
必须通过 vma_create + insert_vma_struct 插入，不得手动操作链表；
share 在普通 fork 路径恒为 false；
不得在 dup_mmap 内加锁或解锁，锁由 copy_mm 持有。


copy_range

Pre-Condition：
to、from 为合法页目录；[start, end) 页对齐且 start < end，落在 USER_ACCESS 范围内；
share 在本实验普通 fork 路径为 false。

Post-Condition：
成功时 [start, end) 内 from 中所有有效映射页均已在 to 中建立对应映射，内容与权限一致，返回 0；
失败时返回负错误码，已插入的页由调用者（copy_mm 的 exit_mmap）统一回收，copy_range 只负责释放本次失败时刚分配的页。

Case 1（源页未映射）：
get_pte(from, la, 0) 返回 NULL 或 *src_pte 无效，跳过该页，继续下一页。

Case 2（分配目标页失败）：
alloc_page() 返回 NULL，返回 -E_NO_MEM。

Case 3（建立映射失败）：
page_insert 返回非 0，释放刚分配的 dst_page，返回 -E_NO_MEM。

Case 4（正常复制）：
对每个有效源页，分配目标页，用 page2kva 取得源/目标内核虚拟地址并 memcpy 整页；从源 PTE 提取权限位（用户/读/写/执行位，与源页语义一致）作为 page_insert 的 perm；page_insert 成功后继续下一页；全部成功返回 0。

Case 5（share 为 true，保留分支）：
仅将源页通过 page_insert 映射到 to 并递增引用计数，不分配新页；本实验普通 fork 不走到该分支，但分支需保留并注释说明。

Requirements：
必须使用 page2kva 做内核虚拟地址拷贝，不得用物理地址直接 memcpy；
perm 必须从源 PTE 提取，不得硬编码；
page_insert 失败时只释放本次新分配的页，不得触碰源页；
不得在 copy_range 内加锁或解锁。

## 功能模块四

负责人：2412412-郑志昊

[PROMPT]

任务：修改 kern/process/proc.c，实现三个函数：
int do_exit(int error_code)：当前进程退出、资源回收、进入僵尸态、通知父进程、过继子进程，最后调度走；
int do_yield(void)：当前进程主动让出 CPU；
int do_kill(int pid)：向目标进程发送退出意图。

do_exit 与模块二的 do_wait 共同构成进程生命周期的闭环；do_yield 与调度器 schedule() 协同；do_kill 只设置退出标志，真正的退出由 trap() 在返回用户态前触发 do_exit。

操作要求：你必须在项目中修改实际文件，而不是仅展示代码。保留文件中现有代码，只在标有 //lab5 function4 YOUR CODE 的标记位置补全，不要删除或改写既有逻辑。do_wait、sys_exit、sys_yield、sys_kill 属于其他功能模块，你只能依赖其语义，不得修改其定义。

输出要求：直接进行文件操作，使用下面 [RELY]、[GUARANTEE]、[SPECIFICATION] 中的信息。以工程真实代码为准，不要引入无关功能，不要新增公开接口。


[RELY]

// 进程状态与标志（kern/process/proc.h）
enum proc_state { PROC_UNINIT, PROC_SLEEPING, PROC_RUNNABLE, PROC_ZOMBIE };
#define PF_EXITING 0x00000001
#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000
#define MAX_PID (MAX_PROCESS * 2)   // MAX_PROCESS = 4096

struct proc_struct {
    enum proc_state state;
    int pid;
    uintptr_t kstack;
    volatile bool need_resched;
    struct proc_struct *parent;
    struct mm_struct *mm;
    struct context context;
    struct trapframe *tf;
    uintptr_t pgdir;
    uint32_t flags;
    list_entry_t list_link;
    list_entry_t hash_link;
    int exit_code;
    uint32_t wait_state;
    struct proc_struct *cptr, *yptr, *optr;
};

// mm 引用计数（kern/mm/vmm.h）
int mm_count(struct mm_struct *mm);
int mm_count_dec(struct mm_struct *mm);

// 可用函数（均已实现，只能调用）
void schedule(void);                          // 清 current->need_resched，轮转选择，必要时 proc_run
void wakeup_proc(struct proc_struct *proc);   // 置 PROC_RUNNABLE 并清 wait_state，带临界区
void exit_mmap(struct mm_struct *mm);         // 断言 mm_count == 0，释放页映射
void put_pgdir(struct mm_struct *mm);
void mm_destroy(struct mm_struct *mm);        // 断言 mm_count == 0
void unhash_proc(struct proc_struct *proc);   // 从 hash_list 摘除
void remove_links(struct proc_struct *proc);  // 从 proc_list 与兄弟链摘除，nr_process--
struct proc_struct *find_proc(int pid);
// 临界区：local_intr_save(intr_flag) / local_intr_restore(intr_flag)
// 错误码：-E_INVAL、-E_KILLED（error.h）

// 全局
extern struct proc_struct *current, *idleproc, *initproc;
extern list_entry_t proc_list;
extern void panic(const char *fmt, ...);      // 不可恢复错误

补充语义（来自现有代码，必须对齐）：
trap() 在用户态返回前检查 current->flags & PF_EXITING，若置位则调用 do_exit(-E_KILLED)；随后检查 current->need_resched 调用 schedule()。
schedule() 内部会清 current->need_resched，从 current 之后轮转，跳过 idleproc，无候选时选 idleproc，仅当 next != current 时 proc_run。
do_wait（模块二）在父进程中以 WT_CHILD 睡眠等待子进程；子进程退出时若父进程 wait_state 含 WT_CHILD，应唤醒父进程。
remove_links 会递减 nr_process；过继子进程不应改变 nr_process。


[GUARANTEE]

必须实现或修改的接口：
int do_exit(int error_code);   // kern/process/proc.c
int do_yield(void);            // kern/process/proc.c
int do_kill(int pid);          // kern/process/proc.c

你可以根据需要添加：
辅助函数（建议设为 static，仅本模块内部使用，例如“把 current 的子进程过继给 initproc”的辅助函数）；
内部使用的宏定义；
模块内部的静态变量。

不得修改 do_wait、schedule、wakeup_proc、exit_mmap、put_pgdir、mm_destroy、unhash_proc、remove_links、find_proc 的已有定义。


[SPECIFICATION]

do_exit

Pre-Condition：
current 非 NULL，且 current 不是 idleproc 或 initproc；
调用发生在内核态，可安全调用 schedule()。

Post-Condition：
current 的用户地址空间（若独占）已释放，current->mm 置 NULL；
current->state == PROC_ZOMBIE，current->exit_code == error_code；
current 的子进程已过继给 initproc，父子/兄弟链保持一致；
若父进程在等待，父进程已被唤醒；initproc 若在等待，也已唤醒；
函数不返回，控制流通过 schedule() 交给其他进程。

Case 1（非法退出目标）：
current == idleproc 或 current == initproc，调用 panic 终止系统，不进行任何资源回收。

Case 2（独占 mm 的退出）：
current->mm != NULL，在临界区内递减 mm_count；若归零，依次 exit_mmap、put_pgdir、mm_destroy；无论是否归零，均将 current->mm 置 NULL。

Case 3（共享 mm 的退出）：
current->mm != NULL 但 mm_count 递减后仍大于 0，只递减并置 NULL，不调用 exit_mmap/put_pgdir/mm_destroy。

Case 4（内核线程退出）：
current->mm == NULL，跳过 mm 回收，直接进入状态切换。

Case 5（父进程等待中）：
current->parent != NULL 且 current->parent->wait_state & WT_CHILD，调用 wakeup_proc(current->parent) 唤醒父进程回收僵尸。

Case 6（子进程过继）：
current->cptr != NULL，将每个子进程的 parent 改为 initproc，从 current 的子链摘除并加入 initproc 的子链，保持 optr/yptr/cptr 一致；过继过程不得改变 nr_process；若 initproc->wait_state & WT_CHILD，唤醒 initproc。

Case 7（进入调度）：
完成上述处理后调用 schedule()，不得在 schedule() 之后留下可执行代码。

Requirements：
资源释放（mm 回收）必须在设置 PROC_ZOMBIE 之前完成；
mm_count 递减与 exit_mmap/put_pgdir/mm_destroy 必须严格配对；
进程状态、flags、父子链的修改必须在 local_intr_save/local_intr_restore 临界区内完成；
过继子进程不得破坏兄弟链，不得错误改变 nr_process；
不得在 do_exit 中调用 do_wait。


do_yield

Pre-Condition：
current 非 NULL。

Post-Condition：
current->need_resched == 1，返回 0；
current->state 保持 PROC_RUNNABLE，不进入睡眠或僵尸态。

Case 1（正常让出）：
在临界区内设置 current->need_resched = 1，返回 0；实际调度由 trap() 在返回用户态前或系统调用返回路径统一触发。

Case 2（若实验要求立即调度）：
若调用方要求 do_yield 内立即切换，可在设置 need_resched 后调用 schedule()，但必须在注释中说明与 trap() 的衔接，避免双重调度；默认按 Case 1 实现。

Requirements：
不得直接调用 proc_run；
不得修改 current->state；
对 need_resched 的写操作应在临界区内完成。


do_kill

Pre-Condition：
pid 由用户态传入，可能非法；current 非 NULL。

Post-Condition：
成功时目标进程的 flags 置 PF_EXITING，若目标在睡眠则已被唤醒，返回 0；
失败时返回负错误码，不修改任何进程状态。

Case 1（pid 越界）：
pid <= 0 或 pid >= MAX_PID，返回 -E_INVAL。

Case 2（目标不存在）：
find_proc(pid) 返回 NULL，返回 -E_INVAL（按实验约定可为 -ESRCH，但需与模块一 sys_kill 的返回值约定一致）。

Case 3（保护进程）：
目标为 idleproc 或 initproc，返回 -E_INVAL，不修改其状态。

Case 4（目标睡眠）：
目标 state == PROC_SLEEPING，在临界区内置 PF_EXITING，调用 wakeup_proc(proc) 使其尽快返回内核并触发 do_exit，返回 0。

Case 5（目标可运行或正在运行）：
在临界区内置 PF_EXITING，返回 0；目标会在下一次 trap() 返回用户态时被 do_exit(-E_KILLED) 消费。

Requirements：
不得直接调用 do_exit(proc)，do_exit 只处理 current；
不得直接设置 proc->state = PROC_ZOMBIE；
对 proc->flags 和 proc->state 的修改必须在临界区内完成；
wakeup_proc 会清 wait_state，若目标正在 do_wait 中睡眠，需与模块二 do_wait 对 WT_INTERRUPTED 的处理保持一致。
