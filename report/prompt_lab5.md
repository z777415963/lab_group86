# Lab 5 提示词汇总

> 本文件汇总本组在 Lab 5（用户程序）中实际使用的提示词。四个功能模块均由同一位成员之外的队友分别负责，提示词按"模块 → 提示词"组织，每条包含 `[PROMPT]`、`[RELY]`、`[GUARANTEE]`、`[SPECIFICATION]` 四段。
>


---

## 功能模块一：用户态系统调用功能

负责人：2413498-陈梓轩

涉及函数：

```c
void exception_handler(struct trapframe *tf);   // kern/trap/trap.c
void syscall(void);                             // kern/syscall/syscall.c
static int sys_exit(uint64_t arg[]);            // kern/syscall/syscall.c
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

### 提示词 1-1：实现系统调用分派 syscall()

```
[PROMPT]
任务：在 lab5 分支上完成"功能模块一：用户态系统调用功能"，只修改
kern/syscall/syscall.c 与 kern/trap/trap.c 中 `//lab5 function1 YOUR CODE`
标记处，不要改动其他模块已经提交的代码。

操作要求：先阅读 user/libs/syscall.c 与 libs/unistd.h，确认系统调用号与参数
寄存器约定；再阅读 kern/syscall/syscall.c 里已有的 syscalls[] 分派表与各
sys_* 包装函数；最后只补 syscall() 与 exception_handler() 中用户态 ecall 的
分支。

输出要求：直接修改实际文件，保留原有注释与标记行；用 [RELY]/[GUARANTEE]/
[SPECIFICATION] 三段约束实现，不要新增公开接口。

[RELY]
// 寄存器与现场
struct trapframe { struct pushregs gpr; uintptr_t status, epc, tval, cause; };
extern struct proc_struct *current;      // current->tf 指向当前进程现场
#define CAUSE_USER_ECALL 8               // libs/riscv.h

// 已有分派表（不要改表项）
static int (*syscalls[])(uint64_t arg[]) = { [SYS_exit] sys_exit, ... };
#define NUM_SYSCALLS ((sizeof(syscalls)) / (sizeof(syscalls[0])))

// 内核语义（只能调用，不得在本模块重复实现）
int do_exit(int error_code);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
int do_wait(int pid, int *code_store);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
int do_yield(void);
int do_kill(int pid);
void cputchar(int c);
void print_pgdir(void);
bool user_mem_check(struct mm_struct *mm, uintptr_t addr, size_t len, bool write);
#define E_INVAL 3

[GUARANTEE]
必须实现或修改的接口：
void syscall(void);
void exception_handler(struct trapframe *tf);   // 只补 CAUSE_USER_ECALL 分支

[SPECIFICATION]
syscall
- Pre-Condition：current 与 current->tf 有效；用户态已把调用号放入 a0，参数放入 a1~a5。
- Post-Condition：返回时 tf->gpr.a0 中是该系统调用的返回值；非法编号返回 -E_INVAL。
- Case 1（编号合法且表项非空）：以 a1~a5 组成 arg[5] 调用 syscalls[num](arg)。
- Case 2（编号越界或表项为空）：tf->gpr.a0 = -E_INVAL，不做任何内核动作。
- Requirements：不得直接用 num 下标访问数组而不做边界检查；不得改写 a1~a5。

exception_handler（用户态 ecall 部分）
- Pre-Condition：异常来自 U 态的 ecall，tf->cause == CAUSE_USER_ECALL。
- Post-Condition：tf->epc 已指向 ecall 的下一条指令，且系统调用已分派完毕。
- Case 1（用户态 ecall）：tf->epc += 4; syscall(); break;
- Case 2（其他异常）：沿用工程原有处理，不得把所有异常都当作系统调用。
- Requirements：ecall 是 32 位指令，epc 固定加 4；不加会导致返回后重复陷入。
```

### 提示词 1-2：把"内核态 ecall"也纳入异常入口（联调后追加）

```
[PROMPT]
现象：make qemu 输出到 "kernel_execve: pid = 2, name = badsegment." 后停住，
make grade 提示缺少 "init check memory pass."。

请分析：如果内核线程在 S 态执行 ecall（模块二的 kernel_execve），会进入
CAUSE_USER_ECALL 吗？exception_handler 应不应该同时处理
CAUSE_SUPERVISOR_ECALL？在不破坏用户态系统调用语义的前提下，给出最小修改。

约束：仍然只改 kern/trap/trap.c 与 kern/syscall/syscall.c；不要通过"在 S 态
直接调用 do_execve"来绕开异常入口，那样会掩盖问题。

[RELY]
// 相关宏（libs/riscv.h）
#define CAUSE_USER_ECALL 8
#define CAUSE_SUPERVISOR_ECALL 9

[GUARANTEE]
void exception_handler(struct trapframe *tf);

[SPECIFICATION]
- Case 1（U 态 ecall）：epc += 4，syscall()。
- Case 2（S 态 ecall）：同样 epc += 4 后 syscall()；S 态 ecall 不应被下发到
  OpenSBI，否则会被当成 SBI 调用而无法返回用户态。
- Requirements：两个分支共用同一段"跳过 ecall + 分派"逻辑，避免复制粘贴。
```

---

## 功能模块二：创建加载第一个用户进程功能

负责人：2413498-陈梓轩

涉及函数：

```c
static int init_main(void *arg);                                   // kern/process/proc.c
static struct proc_struct *alloc_proc(void);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);
int do_wait(int pid, int *code_store);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
```

### 提示词 2-1：8 个函数的整体实现（单轮大提示词）

```
[PROMPT]
任务：修改 kern/process/proc.c，实现从内核线程过渡到第一个用户进程的完整
启动流程，涉及 alloc_proc、kernel_thread、init_main、user_main、
kernel_execve、do_execve、load_icode 和 do_wait。

操作要求：先去工程里确认真实的结构体字段、宏名和函数签名，再直接修改实际
文件，保留现有有效代码，只在对应位置补全或修正。

输出要求：直接修改文件并简单说明改动要点，按 [RELY]/[GUARANTEE]/
[SPECIFICATION] 执行。

[RELY]
- 结构体：proc_struct、mm_struct、vma_struct、trapframe、elfhdr、proghdr。
- 内存与页表：mm_create、mm_destroy、mm_map、dup_mmap、exit_mmap、
  pgdir_alloc_page、page_insert、lsatp、user_mem_check。
- 进程与系统调用：set_proc_name、wakeup_proc、schedule、proc_run、do_exit、
  KERNEL_EXECVE、KERNEL_EXECVE2，以及链接进内核的用户程序二进制符号。
- 常量：KSTACKSIZE、USTACKTOP、USTACKSIZE、SSTATUS_SPP、SSTATUS_SPIE、
  PTE_U/R/W/X/V。

[GUARANTEE]
1. alloc_proc：初始化新的 proc_struct 各字段为安全初值。
2. kernel_thread：创建内核线程，搭好 tf 与 context（指向 forkret）并唤醒。
3. init_main：拉起 user_main，并通过 do_wait 等待并回收退出的子进程。
4. user_main：作为过渡内核线程，调用 kernel_execve 切入用户程序。
5. kernel_execve：走 KERNEL_EXECVE / KERNEL_EXECVE2 陷入并经 trap 返回切到
   用户态，不能只在内核态直接调 do_execve 就完事。
6. do_execve：处理用户空间内存合法性，回收旧 mm，调用 load_icode 装入新程序
   并更新进程名。
7. load_icode：解析 ELF、建新 mm 与页表、映射并拷贝各 LOAD 段、建用户栈、
   设好用户态 trapframe。
8. do_wait：查找目标子进程，回收 PROC_ZOMBIE 子进程并返回退出码；若子进程还在
   运行则让当前进程睡眠并让出 CPU。

允许新增 static 辅助函数，但仅限 proc.c 内部使用，不改公开接口。

[SPECIFICATION]
- alloc_proc：kmalloc + 清零；state=PROC_UNINIT、pid=-1、mm=NULL、tf=NULL、
   kstack=0、context 清零、pgdir=boot_pgdir_pa、初始化两条链表。
- kernel_thread：memset(&tf,0)；tf.gpr.s0=fn；tf.gpr.s1=arg；
  tf.status = read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE；
  tf.epc = kernel_thread_entry；do_fork(clone_flags | CLONE_VM, 0, &tf)。
- init_main：kernel_thread(user_main, NULL, 0) 后循环 do_wait(0, NULL) 回收；
  当已无子进程时打印 "all user-mode processes have quit." 与
  "init check memory pass."（评分脚本依赖这两行）。
- user_main：TEST 宏存在时 KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE)，
  否则 KERNEL_EXECVE(hello)；失败 panic。
- kernel_execve：不能只在内核态调用 do_execve。必须构造一个能被 sret 返回的
  上下文：准备新 mm 与页表、把 name/binary 映射进新地址空间、设置 tf 的
  epc/status/sp，然后 forkrets(tf) 进入用户态，由用户态的 ecall 走 sys_exec。
- do_execve：校验 name/binary 与 user_mem_check；用户态传入的 binary 先
  kmalloc 拷贝，再回收旧 mm（mm_count_dec，归零才 exit_mmap/put_pgdir/
  mm_destroy），set_proc_name 后 load_icode。
- load_icode：校验 ELF 魔数/位数/字节序/e_machine/e_phentsize/e_phoff；逐
  PT_LOAD 段按 p_flags 设 VM_* 与 PTE_*，mm_map 后逐页 pgdir_alloc_page 并
  拷贝文件内容（bss 部分清零）；映射 USTACKTOP-USTACKSIZE..USTACKTOP 并逐页
  清零；mm_count_inc、current->mm=mm、current->pgdir=PADDR(mm->pgdir)、
  lsatp；tf->gpr.sp=USTACKTOP、tf->epc=e_entry、status 清 SSTATUS_SPP 并置
  SSTATUS_SPIE。
- do_wait：先对 code_store 做 user_mem_check；在临界区内遍历 current->cptr；
  找到僵尸就从 hash/proc_list 摘除、put_kstack、kfree 并返回 0；pid 无匹配返回
  -E_BAD_PROC；仍有子进程则 state=PROC_SLEEPING、wait_state=WT_CHILD、
  schedule()，醒来后检查 PF_EXITING 返回 -E_KILLED。
- Requirements：旧 mm 必须在 load_icode 之前清理；do_wait 的"检查—睡眠"必须
  在同一临界区内完成，避免丢失唤醒；失败路径不得泄漏 mm/页表/内核栈。
```

### 提示词 2-2：`kernel_execve()` 如何"第一次"回到用户态（迭代追问）

```
[PROMPT]
我按上面的方案写了 kernel_execve，但如果在 S 态直接执行 ecall，OpenSBI 会把它
当成 SBI 调用；直接调用 do_execve 又不会真正 sret 到用户态。请给出在现有工程
约束下可行的方案，并说明 trapframe 里哪三个字段决定"从用户入口开始执行"。

约束：只能改 proc.c；不能改 trapentry.S 的 SAVE_ALL/RESTORE_ALL；不能依赖
测试专用的 ebreak 技巧。

[RELY]
void forkrets(struct trapframe *tf);   // move sp,a0; j __trapret
#define SSTATUS_SPP 0x100
#define SSTATUS_SPIE 0x20
#define SSTATUS_SUM  0x40000

[GUARANTEE]
static int kernel_execve(const char *name, unsigned char *binary, size_t size);

[SPECIFICATION]
- Post-Condition：控制流已进入 U 态，随后由用户态 ecall 完成 sys_exec；
  失败时返回负错误码，不悬挂在内核态。
- 方案：在 USERBASE 处放一段用户态"蹦床"指令（ecall SYS_exec；
  mv a1,a0；li a0,SYS_exit；ecall），把 name/binary 映射到用户地址空间，
  令 tf->epc=USERBASE、tf->gpr.sp=USTACKTOP、tf->status=SSTATUS_SPIE|
  SSTATUS_SUM（清除 SPP），再 forkrets(tf)。
- Requirements：若 exec 成功，蹦床不会返回；若失败，蹦床用 SYS_exit 把错误码
  带出，而不是让内核 panic。
```

---

## 功能模块三：复制用户进程功能

负责人：2412412-郑志昊

涉及函数：

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);   // kern/process/proc.c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);         // kern/process/proc.c
int dup_mmap(struct mm_struct *to, struct mm_struct *from);                 // kern/mm/vmm.c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share); // kern/mm/pmm.c
```

### 提示词 3-1：do_fork / copy_mm / dup_mmap / copy_range

```
[PROMPT]
任务：修改以下三个文件中的四个函数，实现"从父进程复制出子进程"的完整链路：
kern/process/proc.c：实现 do_fork 与 copy_mm；
kern/mm/vmm.c：实现 dup_mmap；
kern/mm/pmm.c：实现 copy_range。

do_fork 是总入口，负责创建子进程控制块、分配内核栈、复制地址空间、复制执行
上下文、接入进程树并唤醒；copy_mm 决定共享还是复制地址空间；dup_mmap 按 vma
粒度复制虚拟内存区间；copy_range 按页粒度复制页面内容并建立新页表映射。

操作要求：你必须在项目中修改实际文件，而不是仅展示代码。保留文件中现有代码，
只在标有 `//lab5 function3 YOUR CODE` 的标记位置补全，不要删除或改写既有逻辑。
alloc_proc、kernel_thread、copy_thread、setup_kstack、get_pid、set_links、
hash_proc、wakeup_proc 属于其他功能模块，你只能调用，不得修改其定义。
kernel_thread 属于模块二，它调用 do_fork，你实现 do_fork 时不要改动
kernel_thread。

输出要求：直接进行文件操作。以工程真实代码为准，不要引入无关功能，不要新增
公开接口。

[RELY]
// 进程状态与标志（kern/process/proc.h）
enum proc_state { PROC_UNINIT, PROC_SLEEPING, PROC_RUNNABLE, PROC_ZOMBIE };
#define PF_EXITING 0x00000001
#define MAX_PID (MAX_PROCESS * 2)   // MAX_PROCESS = 4096

struct proc_struct {
    enum proc_state state; int pid; int runs; uintptr_t kstack;
    volatile bool need_resched; struct proc_struct *parent;
    struct mm_struct *mm; struct context context; struct trapframe *tf;
    uintptr_t pgdir; uint32_t flags; char name[PROC_NAME_LEN + 1];
    list_entry_t list_link, hash_link; int exit_code; uint32_t wait_state;
    struct proc_struct *cptr, *yptr, *optr;
};

// 虚拟内存（kern/mm/vmm.h）
struct vma_struct { struct mm_struct *vm_mm; uintptr_t vm_start, vm_end;
                    uint32_t vm_flags; list_entry_t list_link; };
#define VM_READ 0x1
#define VM_WRITE 0x2
#define VM_EXEC 0x4
#define VM_STACK 0x8
struct mm_struct { list_entry_t mmap_list; struct vma_struct *mmap_cache;
                   pde_t *pgdir; int map_count; void *sm_priv;
                   int mm_count; lock_t mm_lock; };
// 内联辅助：mm_count(mm)、mm_count_inc(mm)、mm_count_dec(mm)、
//           lock_mm(mm)、unlock_mm(mm)

// 可用函数（均已实现，只能调用）
struct proc_struct *alloc_proc(void);            // 模块二
int setup_kstack(struct proc_struct *proc);      // 0 或 -E_NO_MEM
void put_kstack(struct proc_struct *proc);
void copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf);
int get_pid(void);
void set_links(struct proc_struct *proc);        // 建 parent/cptr/yptr/optr 并入 proc_list
void hash_proc(struct proc_struct *proc);
void wakeup_proc(struct proc_struct *proc);
struct mm_struct *mm_create(void);               // mm_count 初始为 0
void mm_destroy(struct mm_struct *mm);           // 断言 mm_count == 0
int setup_pgdir(struct mm_struct *mm);
void put_pgdir(struct mm_struct *mm);
struct vma_struct *vma_create(uintptr_t start, uintptr_t end, uint32_t flags);
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma);
void exit_mmap(struct mm_struct *mm);            // 断言 mm_count == 0
pte_t *get_pte(pde_t *pgdir, uintptr_t la, bool create);
int page_insert(pde_t *pgdir, struct Page *page, uintptr_t la, uint32_t perm);
struct Page *alloc_page(void); void free_page(struct Page *page);
void *page2kva(struct Page *page); struct Page *pte2page(pte_t pte);
// 全局：current、proc_list；临界区 local_intr_save/local_intr_restore
// 错误码：-E_NO_MEM、-E_INVAL

[GUARANTEE]
必须实现或修改的接口：
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);

可以添加 static 辅助函数，不得修改上面列出的既有函数定义。

[SPECIFICATION]
do_fork
- Pre-Condition：tf 是当前进程的用户态 trapframe 或内核线程传入的合法
  trapframe；clone_flags 为 0 表示普通 fork，含 CLONE_VM 表示共享地址空间。
- Post-Condition：成功返回子进程 pid（>0），子进程已 PROC_RUNNABLE、已入
  proc_list/hash_list、父子兄弟链已建立、内核栈与 trapframe 就绪；失败返回负
  错误码且不泄漏任何资源。
- Case 1（nr_process >= MAX_PROCESS）：返回 -E_NO_FREE_PROC。
- Case 2（alloc_proc 失败）：返回 -E_NO_MEM，不改任何全局状态。
- Case 3（setup_kstack 失败）：kfree(proc) 后返回 -E_NO_MEM。
- Case 4（copy_mm 失败）：put_kstack(proc)、kfree(proc)，返回该错误码；
  copy_mm 内部已回滚 mm，do_fork 不重复释放。
- Case 5（正常）：copy_thread 之后在**同一临界区**内完成
  proc->pid = get_pid()、hash_proc(proc)、set_links(proc)，再 wakeup_proc、
  返回 proc->pid。
- Requirements：get_pid/hash_proc/set_links 必须原子完成，否则两个孩子可能
  拿到同一 pid；wakeup_proc 不得在子进程入链之前调用。

copy_mm
- Pre-Condition：proc 是刚 alloc_proc 出来、尚未入树的子进程。
- Post-Condition：成功时 proc->mm 指向合法 mm（共享路径与 current->mm 相同且
  引用计数 +1；复制路径是新 mm 且 vma 与页已复制），返回 0。
- Case 1（current->mm == NULL）：proc->mm = NULL，返回 0。
- Case 2（clone_flags & CLONE_VM）：临界区内 proc->mm = oldmm、
  mm_count_inc(oldmm)，同步 proc->pgdir = PADDR(oldmm->pgdir)，返回 0。
- Case 3（普通 fork）：mm_create 失败返回 -E_NO_MEM；mm_count_inc(mm) 保留
  临时引用；setup_pgdir 失败则 mm_count_dec + mm_destroy；成功后在
  lock_mm(oldmm) 保护下 dup_mmap(mm, oldmm)；失败按
  mm_count_dec → exit_mmap → put_pgdir → mm_destroy 回滚；成功则
  proc->mm = mm、proc->pgdir = PADDR(mm->pgdir)。
- Requirements：共享路径绝不复制页表；mm_destroy/exit_mmap 要求 mm_count==0，
  回滚必须先递减；不得在 dup_mmap 内部加锁。

dup_mmap
- Pre-Condition：to 的 pgdir 已建立、mmap_list 为空；from 的 vma 按 vm_start
  升序且互不重叠；调用者已持有 from 的 mm_lock。
- Post-Condition：to 拥有与 from 一一对应的 vma（区间/权限一致），且
  [vm_start, vm_end) 内已映射页全部复制，返回 0。
- Case 1（vma_create 失败）：返回 -E_NO_MEM。
- Case 2（copy_range 失败）：直接返回其错误码，剩余 vma 不再处理。
- Case 3（正常）：逐 vma 执行 vma_create + insert_vma_struct（不得手改链表），
  再 copy_range(to->pgdir, from->pgdir, vm_start, vm_end, 0)。
- Requirements：函数内不加锁/解锁；不自行回滚（由 copy_mm 统一回滚）。

copy_range
- Pre-Condition：to/from 合法；[start,end) 页对齐且位于 USER_ACCESS；普通 fork
  下 share 为 0。
- Post-Condition：成功时 from 中所有有效页在 to 中都有内容与权限一致的映射，
  返回 0。
- Case 1（源页未映射）：get_pte(from, start, 0) 为 NULL 时按 2MB（PTSIZE）
  跳过该区间，继续下一页。
- Case 2（目标页分配失败）：alloc_page 返回 NULL，返回 -E_NO_MEM。
- Case 3（page_insert 失败）：释放刚分配的 npage 后返回 -E_NO_MEM，绝不碰源页。
- Case 4（正常复制）：perm 从源 PTE 取 (PTE_U|PTE_R|PTE_W|PTE_X)；用
  page2kva 取源/目的内核虚拟地址后 memcpy 整页；page_insert 建立映射。
- Case 5（share 为真，保留分支）：只 page_insert 同一页（引用计数 +1），不分配。
- Requirements：必须用 page2kva 拷贝，不能用物理地址直接 memcpy；perm 不得
  硬编码；函数内不加锁。
```

---

## 功能模块四：其余系统调用功能

负责人：2412412-郑志昊

涉及函数：

```c
int do_exit(int error_code);   // kern/process/proc.c
int do_yield(void);
int do_kill(int pid);
```

### 提示词 4-1：do_exit / do_yield / do_kill

```
[PROMPT]
任务：修改 kern/process/proc.c，实现三个函数：
int do_exit(int error_code)：当前进程退出、资源回收、进入僵尸态、通知父进程、
过继子进程，最后调度走；
int do_yield(void)：当前进程主动让出 CPU；
int do_kill(int pid)：向目标进程发送退出意图。

do_exit 与模块二的 do_wait 共同构成进程生命周期的闭环；do_yield 与调度器
schedule() 协同；do_kill 只设置退出标志，真正的退出由 trap() 在返回用户态前
触发 do_exit。

操作要求：你必须在项目中修改实际文件，而不是仅展示代码。保留文件中现有代码，
只在标有 `//lab5 function4 YOUR CODE` 的标记位置补全，不要删除或改写既有逻辑。
do_wait、sys_exit、sys_yield、sys_kill 属于其他功能模块，你只能依赖其语义，
不得修改其定义。

输出要求：直接进行文件操作。以工程真实代码为准，不要引入无关功能，不要新增
公开接口。

[RELY]
#define PF_EXITING 0x00000001
#define WT_CHILD (0x00000001 | WT_INTERRUPTED)
#define WT_INTERRUPTED 0x80000000
#define MAX_PID (MAX_PROCESS * 2)
// struct proc_struct 同模块三

void schedule(void);                          // 清 need_resched，轮转选择
void wakeup_proc(struct proc_struct *proc);   // 置 PROC_RUNNABLE 并清 wait_state
void exit_mmap(struct mm_struct *mm);         // 断言 mm_count == 0
void put_pgdir(struct mm_struct *mm);
void mm_destroy(struct mm_struct *mm);        // 断言 mm_count == 0
void unhash_proc(struct proc_struct *proc);
void remove_links(struct proc_struct *proc);  // 摘链并 nr_process--
struct proc_struct *find_proc(int pid);
// 临界区：local_intr_save / local_intr_restore；panic(fmt, ...)

补充语义（来自现有代码，必须对齐）：
- trap() 在用户态返回前检查 current->flags & PF_EXITING，置位则 do_exit(-E_KILLED)；
  随后检查 need_resched 调用 schedule()。
- schedule() 内部清 current->need_resched，从 current 之后轮转，跳过 idleproc，
  无候选时选 idleproc，仅当 next != current 时 proc_run。
- do_wait 以 WT_CHILD 睡眠等待子进程；子进程退出时若父进程 wait_state 含
  WT_CHILD，应唤醒父进程。
- remove_links 会递减 nr_process；过继子进程不应改变 nr_process。

[GUARANTEE]
int do_exit(int error_code);
int do_yield(void);
int do_kill(int pid);
可以添加 static 辅助函数（例如"把 current 的子进程过继给 initproc"）。

[SPECIFICATION]
do_exit
- Pre-Condition：current 非 NULL 且不是 idleproc/initproc；处于可调用 schedule() 的内核态。
- Post-Condition：独占的 mm 已释放、current->mm=NULL；state=PROC_ZOMBIE、
  exit_code=error_code；子进程已过继给 initproc；父进程/initproc 若在等待已被
  唤醒；函数不返回，控制流经 schedule() 交出 CPU。
- Case 1（idleproc/initproc）：panic，不做任何回收。
- Case 2（独占 mm）：临界区内 mm_count_dec，归零才
  exit_mmap → put_pgdir → mm_destroy；随后 current->mm=NULL、
  current->pgdir=boot_pgdir_pa。
- Case 3（共享 mm）：只递减计数并置 NULL，不销毁 mm。
- Case 4（内核线程）：mm==NULL 直接进入状态切换。
- Case 5（父进程等待）：parent->wait_state & WT_CHILD 时 wakeup_proc(parent)。
- Case 6（有子进程）：逐个 child->parent=initproc，从 current 子链摘下并按
  set_links 的兄弟顺序挂到 initproc 子链，cptr/yptr/optr 保持一致；不改
  nr_process；若 initproc 在等待则唤醒。
- Case 7：schedule() 之后不得留可执行代码（最多一条 panic 作防御）。
- Requirements：mm 回收必须在置 PROC_ZOMBIE 之前；状态/标志/父子链修改在
  同一临界区内；不得在 do_exit 中调用 do_wait。

do_yield
- Post-Condition：current->need_resched=1，返回 0；state 保持 PROC_RUNNABLE。
- Case 1（默认）：临界区内置 need_resched 后返回，实际切换由 trap() 统一触发。
- Requirements：不得直接 proc_run、不得改 state、不得在此处 schedule。

do_kill
- Post-Condition：成功时目标 flags 置 PF_EXITING，睡眠目标已唤醒，返回 0；
  失败返回负错误码且不改进程状态。
- Case 1（pid<=0 或 >=MAX_PID）：-E_INVAL。
- Case 2（find_proc 为 NULL）：-E_INVAL。
- Case 3（idleproc/initproc）：-E_INVAL。
- Case 4（目标睡眠）：临界区内置 PF_EXITING 后 wakeup_proc。
- Case 5（目标可运行）：只置 PF_EXITING，由 trap() 在返回用户态前消费。
- Requirements：不得直接调用 do_exit(proc)、不得直接置 PROC_ZOMBIE、修改
  flags/state 必须在临界区内。
```

---


## 附录 A：小组统一提示词模板

```text
[PROMPT]
任务：<一句话说明要改哪个文件、实现哪些函数、达成什么语义>
操作要求：必须在项目中修改实际文件；保留现有代码与标记行；只在指定标记处补全；
不得修改 <其他模块的函数/公开接口>；如需辅助函数设为 static。
输出要求：直接修改文件并说明改动要点。

[RELY]
<只写工程中真实存在的结构体字段、宏、函数签名；不确定就要求 AI 先核对>

[GUARANTEE]
必须实现或修改的接口：<完整签名>
可以添加：<static 辅助函数 / 文件内宏>

[SPECIFICATION]
<逐函数写 Pre-Condition / Post-Condition / Case 1..n / Requirements>
```

## 附录 B：提示词使用经验

1. **先给约束，再给代码。** 把"不得修改的定义"写在 `[PROMPT]` 最前面，比事后 review 有效得多——本实验里 `copy_thread`、`set_links`、`wakeup_proc` 都曾被 AI 顺手改动。
2. **`[RELY]` 只写真实符号。** 一旦让 AI 猜宏名，就会出现 `false`、`lsatp`、`enable_paging` 这类工程里不存在的写法。
3. **把 bug 写回提示词。** 例如"mm_count 必须归零后才能 exit_mmap/mm_destroy"，写进 `[SPECIFICATION]` 后，后续重写不再复发。
4. **要求 AI 报告"改了哪些文件/哪些行"。** 便于人工核对是否越界修改。
5. **对 AI 的结论做二次验证。** 本实验所有结论都以 `make grade`、`make qemu` 输出与 GDB 实测为准，不以 AI 的断言为准。
