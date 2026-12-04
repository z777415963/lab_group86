# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| 实验名称 | Lab 5: 用户程序 |
| 小组成员 | 2412412-郑志昊、2413498-陈梓轩、2412528-赵甫文 |
| 完成日期 | 2026-12-04 |

### 小组分工

**练习如何分工？**

| 成员 | 负责的练习/模块 |
|------|-----------------|
| 2412412-郑志昊 | 功能模块三、功能模块四，分支任务 GDB 调试 |
| 2413498-陈梓轩 | 功能模块一 |
| 2412528-赵甫文 | 功能模块二 |

**实验报告如何分工？**

| 成员 | 撰写内容 |
|------|----------|
| 2412412-郑志昊 | 前序代码回填说明、功能模块三/四、分支任务 |
| 2413498-陈梓轩 | 功能模块一的实现说明 |
| 2412528-赵甫文 | 功能模块二的实现说明 |

---

## 一、实验目的

1. 理解操作系统如何创建第一个用户进程：内核线程 `init_main` → `user_main` → `kernel_execve` → `do_execve` → `load_icode`，最终通过 `sret` 从 S 态进入 U 态执行用户程序。
2. 理解用户态与内核态之间的系统调用机制：用户库把调用号与参数放进约定寄存器后执行 `ecall`，内核经 `__alltraps → trap → exception_handler → syscall → sys_* → do_*` 完成服务，返回值再写回 trapframe，由 `__trapret` 恢复现场后 `sret` 返回用户态。
3. 理解进程生命周期的闭环：`fork` 复制地址空间与执行上下文、`exec` 替换进程映像、`exit` 回收资源并进入僵尸态、`wait` 由父进程完成最终回收，以及调度器在其中的作用。
4. 通过分支任务，借助双重 GDB（ucore 侧 + QEMU 侧）观测一次完整的 U→S→U 切换，理解 `ecall` 与 `sret` 在硬件/模拟器层面的处理过程。
5. 练习用大模型辅助操作系统内核开发：如何写出可执行、可验证的提示词，如何识别 AI 生成的"看起来对但跑不通"的代码。

---

## 二、实验环境

|成员|AI 编程工具|底层模型|备注|
|-|-|-|-|
|2412412-郑志昊|[Cline]|[DeepSeek-V4-Flash]|[无]|
|2413498-陈梓轩|[Codex]|[ChatGPT-5.6-sol]|[无]|
|2412528-赵甫文|[Pi]|[ChatGPT-6-Luna]|[无]|

---

## 三、实验整体逻辑分析

### 2.1 本章节的逻辑主线

Lab 4 结束时，系统里只有内核线程：它们共享内核地址空间，运行在 S 态，靠 `switch_to` 在内核栈之间切换。Lab 5 要回答的问题是：**怎样让一个运行在 U 态、拥有独立地址空间的用户程序跑起来，并且在用户态与内核态之间安全地来回穿梭？**

围绕这个问题，本章实际上有三条互相咬合的链：

1. **第一次进入用户态**：`proc_init` 创建 `idleproc`，再通过 `kernel_thread(init_main, ...)` 创建 `initproc`；`init_main` 创建 `user_main`；`user_main` 调用 `kernel_execve` 把内嵌在镜像里的用户程序装进当前进程；`do_execve`/`load_icode` 建好新的 `mm`、页表和 trapframe；最后经 `forkrets → __trapret → sret` 落到用户程序入口。
2. **用户态请求进入内核**：用户库 `syscall()` 把调用号放入 `a0`、参数放入 `a1~a5`，执行 `ecall`；CPU 保存现场进入 `__alltraps`；`trap()` 判断是异常后交给 `exception_handler()`；识别出 `CAUSE_USER_ECALL` 后 `epc += 4` 并调用 `syscall()`；`syscall()` 从 `current->tf` 取号取参，查表调用 `sys_exit/sys_fork/...`；包装函数再调到 `do_exit/do_fork/...`；返回值写回 `a0`，`__trapret` 恢复现场后 `sret`。
3. **进程生命周期的闭环**：`fork` 复制出一个可被调度的子进程；`exec` 在同一进程里换掉地址空间与映像；`exit` 释放地址空间、变成僵尸并唤醒父进程；`wait` 回收僵尸、释放内核栈与 `proc_struct`。调度器 `schedule()` 在每次 `trap` 返回用户态前根据 `need_resched` 决定是否切换。

把三条链放在一起看，本章的主线就是：**先让第一个用户进程出生（模块二），再给它一条进出内核的安全通道（模块一），然后用 fork 让它能自我复制（模块三），最后用 exit/yield/kill 让它能体面地结束（模块四）。**

### 2.2 功能的逐步实现

按依赖关系，我们的实现顺序是"先地基、再入口、再主体、最后收尾"：

1. **第 0 步：回填 lab2/lab3/lab4 的代码（不实现新功能，只是让内核能启动）。**
   lab5 模板把前几章的实现整段删掉、只留标记，而 lab5 的启动路径依赖它们：`pmm_init → page_init → init_memmap`（lab2）、`idt_init → __alltraps → trap_dispatch`（lab3）、`proc_init → kernel_thread → schedule → switch_to`（lab4）。没有这些，内核连 `check_alloc_page()` 都过不去。我们按"只平移、不改语义"的原则从 lab4 回填，详见第四章第 0 节。
2. **第 1 步：功能模块一（系统调用入口）。**
   它是最小可自测的一环：`kern/test/test_lab5.c` 在 `proc_init`/`init_main` 前后插入了 `[Test Syscall]` 等自测，只要分派表与 `exception_handler` 正确，就能在不依赖用户程序的情况下得到反馈。先做它的另一个原因是：后面模块二、三、四的所有用户态行为最终都要经过这条入口，入口不对，后面的现象都会"看起来像别的模块的 bug"。
3. **第 2 步：功能模块二（创建并加载第一个用户进程）。**
   这是本章的核心难点：`kernel_execve` 必须在"内核态无法直接借 ecall 返回"的约束下，构造出一个合法的 trapframe 并主动走 `__trapret`。只有这一步通了，`exit` 程序才能跑起来，`make qemu` 才会打印 `exit pass`，评分脚本才会出现 `init check memory pass`。
4. **第 3 步：功能模块三（复制用户进程）。**
   `fork` 依赖模块二已经能创建用户进程，也依赖 lab4 的 `copy_thread`/`setup_kstack`。它把"一个用户进程"扩展为"一棵进程树"，是 `forktest`、`forktree`、`exit` 等测试的前提。
5. **第 4 步：功能模块四（退出、让出、终止）。**
   它让进程树能够收敛：`exit` 释放资源并唤醒父进程，`wait` 回收僵尸，`kill` 把退出意图转成 `PF_EXITING` 由 `trap()` 消费。做完这一步，`exit`/`waitkill`/`yield`/`spin` 等测试才全部闭环。
6. **第 5 步：分支任务（GDB 调试）。**
   放在最后，是因为它需要一份能稳定跑起来的镜像；反过来，它又帮助我们确认了 `ecall`/`sret` 的实现确实按预期工作，而不是"碰巧通过测试"。

---

## 四、实验内容与实现

### 第 0 节：实验准备——回填 lab2/lab3/lab4 代码

lab5 的模板只保留函数标记（如 `//lab2 请补充你在lab2中的代码`），而 `kern_init` 的启动顺序是：

```text
memset(edata..end) → dtb_init → cons_init → print_kerninfo → pmm_init
→ pic_init → idt_init → vmm_init → proc_init → clock_init → intr_enable → cpu_idle
```

其中任何一环缺实现都无法启动。我们从工作区的 `lab4/` 平移了以下内容（保持函数名与语义，只在必要处适配 lab5 的新接口）：

| 文件 | 回填内容 | 适配说明 |
|------|----------|----------|
| `kern/mm/default_pmm.c` | lab2 的 best_fit 分配器：`free_area`、`free_list/nr_free` 宏、`best_fit_insert_block/merge/init/init_memmap/alloc_pages/free_pages/nr_free_pages`，以及 `default_pmm_manager` | lab5 的 `default_pmm.h` 声明了 `extern free_area_t free_area`，故 `free_area` 不能照抄 lab4 的 `static`；manager 的 `.check` 指向 lab5 自带的 `default_check`，没有重复引入 lab4 的检查函数；`name` 保持 `default_pmm_manager`，与模板打印一致 |
| `kern/mm/pmm.c` | `page_init()`（lab2 function1）；`page_remove()`、`page_insert()`（lab4） | `page_init` 用 `get_memory_base()/get_memory_size()` 取代 lab4 的 `mem_base/mem_size` 全局变量；`page_insert` 复用 lab5 已改写的 `page_remove_pte`（先减引用再按需释放） |
| `kern/trap/trap.c` | lab3 的 `trap_cause_code()`、`advance_epc()`、`interrupt_handler()`、`exception_handler()` 骨架 | lab5 自带 `trap_in_kernel()`，未重复定义；`print_trapframe` 使用 lab5 的 `tf->tval` 字段 |
| `kern/trap/trapentry.S` | `RESTORE_ALL` 宏、`__alltraps` 中的 `mv a0, sp; jal trap` | lab5 的 `SAVE_ALL` 会把旧 `sp` 存入 trapframe 第 2 槽，因此 `RESTORE_ALL` 必须以 `LOAD sp, 2*REGBYTES(sp)` 收尾，并在返回用户态时把内核栈顶写回 `sscratch` |
| `kern/process/proc.c` | lab4 的 `init_main`、`alloc_proc`、`proc_init`、`kernel_thread`、`copy_thread`、`proc_run`、`cpu_idle` | `copy_thread` 的 `gpr.sp` 改为 `stack ? stack : proc->kstack + KSTACKSIZE`；`proc_run` 用 `lsatp(proc->pgdir) + sfence.vma` 切换页表 |
| `kern/process/switch.S` | lab4 的 `switch_to`（保存/恢复 `ra, sp, s0~s11`） | 整文件替换，保留 `switch_to` 符号 |
| `kern/schedule/sched.c` | lab4 的 `schedule()` | 保留 lab5 已有的 `wakeup_proc()`（带临界区、清 `wait_state`），未覆盖 |

这一步只做"平移"，不改 lab5 的新功能；`make qemu` 能打印出 `memory management: default_pmm_manager`、`check_alloc_page() succeeded!`、`check_pgdir() succeeded!` 等，说明前序实验的代码已经接上。

### 功能模块一：用户态系统调用功能

**负责人：** 2413498-陈梓轩

#### 模块功能描述

```c
void exception_handler(struct trapframe *tf);   // kern/trap/trap.c
void syscall(void);                             // kern/syscall/syscall.c
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

本模块是用户态与内核态之间的"接线盒"，由三段组成：

- **`exception_handler()`**：异常入口的分拣员。用户态执行 `ecall` 后，`tf->cause` 为 `CAUSE_USER_ECALL`；它必须先把 `tf->epc += 4`（`ecall` 固定 4 字节，不跳过就会在返回后重复陷入），再调用 `syscall()`。非法指令与断点仍按 lab3 的逻辑打印并前移 `epc`，其余异常打印 trapframe，不能"一律当系统调用"。
- **`syscall()`**：分派器。从 `current->tf->gpr.a0` 取调用号，从 `a1~a5` 取最多 5 个参数；用 `NUM_SYSCALLS` 做上界检查并确认表项非空，然后调用 `syscalls[num](arg)`，把返回值写回 `tf->gpr.a0`；越界或空表项一律返回 `-E_INVAL`。
- **`sys_*` 包装函数**：语义翻译层。`sys_exit` → `do_exit`，`sys_fork` → `do_fork(0, current->tf->gpr.sp, current->tf)`，`sys_wait` → `do_wait`，`sys_exec` → `do_execve`，`sys_yield` → `do_yield`，`sys_kill` → `do_kill`，`sys_getpid` → `current->pid`，`sys_putc` → `cputchar`，`sys_pgdir` → `print_pgdir`。它们本身不实现进程管理，只负责把寄存器里的参数翻译成内核函数签名。

与其他模块的交互：`sys_fork/sys_wait/sys_exit/sys_exec` 分别落到模块二、三、四实现的 `do_*` 上；`exception_handler` 又依赖 lab3 的 `trap()` 在返回用户态前检查 `PF_EXITING` 与 `need_resched`。

#### 最终提示词

```text
任务：在 lab5 分支上完成"功能模块一：用户态系统调用功能"，只修改
kern/syscall/syscall.c 与 kern/trap/trap.c 中 `//lab5 function1 YOUR CODE`
标记处，不要改动其他模块已经提交的代码。

操作要求：先阅读 user/libs/syscall.c 与 libs/unistd.h，确认系统调用号与参数
寄存器约定；再阅读 syscalls[] 分派表与各 sys_* 包装函数；最后只补 syscall()
与 exception_handler() 中用户态 ecall 的分支。

约束（节选）：
- syscall()：从 current->tf 取号取参，做边界与空表项检查，返回值写回 a0，
  非法编号返回 -E_INVAL；不得改写 a1~a5。
- exception_handler()：CAUSE_USER_ECALL → epc += 4 后 syscall()；其他异常沿用
  原有处理；不得把所有异常都当作系统调用。
- 不得在本模块重复实现 do_* 的内核语义。
```

完整版见 `prompt_lab5.md` 的"功能模块一"。

### 功能模块二：创建加载第一个用户进程功能

**负责人：** 2412528-赵甫文

#### 模块功能描述

```c
static int init_main(void *arg);
static struct proc_struct *alloc_proc(void);
int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);
int do_wait(int pid, int *code_store);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
```

本模块把系统从"只有内核线程"推进到"第一个用户程序真正执行"：

- **`alloc_proc()`**：从 `kmalloc` 取一块 `proc_struct` 并整体清零，置 `PROC_UNINIT`、`pid = -1`、`pgdir = boot_pgdir_pa`，初始化 `list_link`/`hash_link`。清零保证 `cptr/yptr/optr`、`wait_state`、`exit_code` 等 lab5 新字段天然为安全初值。
- **`kernel_thread()`**：在栈上构造 trapframe：`gpr.s0 = fn`、`gpr.s1 = arg`、`status` 置 `SSTATUS_SPP | SSTATUS_SPIE`、`epc = kernel_thread_entry`，再调用 `do_fork(clone_flags | CLONE_VM, 0, &tf)`。`kernel_thread_entry` 的 `mv a0,s1; jalr s0; jal do_exit` 保证线程函数返回后走 `do_exit`。
- **`init_main()`**：创建 `user_main` 内核线程，然后循环 `do_wait(0, NULL)` 回收；当已无子进程时打印 `all user-mode processes have quit.` 与 `init check memory pass.`，作为评分脚本的收尾标志。
- **`user_main()`**：根据是否定义 `TEST` 选择 `KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE)` 或 `KERNEL_EXECVE(hello)`，把内嵌二进制交给 `kernel_execve`。
- **`kernel_execve()`**：本章最"绕"的函数。它不能只调 `do_execve`（那样执行流仍停在 S 态），也不能在 S 态直接 `ecall`（会被 OpenSBI 当成 SBI 调用）。实现上它先 `mm_create/setup_pgdir/mm_map` 建好新地址空间，在 `USERBASE` 处放一段用户态"蹦床"指令：
  ```text
  ecall            # SYS_exec
  mv a1, a0        # 保留 exec 的错误码
  li a0, SYS_exit
  ecall            # 失败则带着错误码退出
  ```
  把 `name`/`binary` 映射到 `USERBASE + PGSIZE` 与 `USERBASE + 2*PGSIZE`，然后设置 trapframe：`a0 = SYS_exec`、`a1..a4` 为四个参数、`sp = USTACKTOP`、`epc = USERBASE`、`status = SSTATUS_SPIE | SSTATUS_SUM`（清 `SPP`），最后 `forkrets(tf)` 直接 `sret` 到 U 态。这样 `exec` 是由用户态 `ecall` 正常触发 `sys_exec → do_execve` 的，S 态 ecall 的问题被彻底绕开。
- **`do_execve()`**：校验参数；若当前已有旧的 `mm`，先把用户传入的 `binary` 拷贝到内核缓冲区，再回收旧 `mm`（`mm_count_dec` 归零才 `exit_mmap/put_pgdir/mm_destroy`），`set_proc_name` 后调用 `load_icode`。
- **`load_icode()`**：校验 ELF（魔数、64 位、小端、`e_machine == 243`、`e_phentsize`、`e_phoff` 边界），逐 `PT_LOAD` 段建立 vma 并逐页 `pgdir_alloc_page`，按"页与段的交集"拷贝文件内容、其余清零；映射 `[USTACKTOP-USTACKSIZE, USTACKTOP)` 用户栈并清零；最后 `mm_count_inc`、切换 `current->mm/pgdir`、`lsatp`，把 trapframe 设为 `sp = USTACKTOP`、`epc = e_entry`、`status` 清 `SPP` 置 `SPIE`。
- **`do_wait()`**：先对 `code_store` 做 `user_mem_check`；在临界区内遍历 `current->cptr`，遇到僵尸就 `unhash_proc + remove_links + put_kstack + kfree` 并返回退出码；`pid` 无匹配返回 `-E_BAD_PROC`；仍有子进程则置 `PROC_SLEEPING`、`wait_state = WT_CHILD` 后 `schedule()`，醒来检查 `PF_EXITING` 返回 `-E_KILLED`。

#### 最终提示词

```text
任务：修改 kern/process/proc.c，实现从内核线程过渡到第一个用户进程的完整
启动流程，涉及 alloc_proc、kernel_thread、init_main、user_main、
kernel_execve、do_execve、load_icode 和 do_wait。

约束（节选）：
- alloc_proc：清零后置 PROC_UNINIT、pid=-1、pgdir=boot_pgdir_pa、初始化两条链表。
- kernel_thread：tf.gpr.s0=fn、s1=arg、status 置 SPP|SPIE、epc=kernel_thread_entry，
  再 do_fork(clone_flags|CLONE_VM, 0, &tf)。
- kernel_execve：不能只在内核态调 do_execve，必须构造能被 sret 返回的上下文，
  由用户态 ecall 走 sys_exec。
- load_icode：校验 ELF、逐 PT_LOAD 映射拷贝、建用户栈、设置 tf 的
  sp/epc/status（清 SPP）。
- do_wait：检查—睡眠必须在同一临界区内完成，避免丢失唤醒。
```

完整版见 `prompt_lab5.md` 的"功能模块二"。

### 功能模块三：复制用户进程功能

**负责人：** 2412412-郑志昊

#### 模块功能描述

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);   // proc.c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);         // proc.c
int dup_mmap(struct mm_struct *to, struct mm_struct *from);                 // vmm.c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share); // pmm.c
```

这是"从一个进程复制出一棵进程树"的链路，四个函数分别负责四个层次：

- **`do_fork()`** 是总入口：检查 `nr_process >= MAX_PROCESS` → `alloc_proc()` → 设 `parent` → `setup_kstack()` → `copy_mm()` → `copy_thread()` → 在**同一临界区**内完成 `pid = get_pid()`、`hash_proc()`、`set_links()`（`set_links` 会维护 `cptr/yptr/optr` 并 `nr_process++`）→ `wakeup_proc()` → 返回 `pid`。失败路径严格配对：`setup_kstack` 失败 `kfree(proc)`；`copy_mm` 失败 `put_kstack + kfree`，且 mm 由 `copy_mm` 自己回滚，`do_fork` 不重复释放。
- **`copy_mm()`** 决定"共享还是复制"：`current->mm == NULL`（内核线程）→ `proc->mm = NULL`；`clone_flags & CLONE_VM`（内核线程/共享地址空间）→ 临界区内 `proc->mm = oldmm; mm_count_inc(oldmm)`，并同步 `proc->pgdir`；普通 fork → `mm_create()` + `mm_count_inc()` 保留临时引用 + `setup_pgdir()`，然后在 `lock_mm(oldmm)` 保护下 `dup_mmap()`。
- **`dup_mmap()`** 按 vma 粒度复制：遍历父进程 `mmap_list`，对每个 vma `vma_create + insert_vma_struct`，再 `copy_range(to->pgdir, from->pgdir, vm_start, vm_end, 0)`；失败直接返回，不自行回滚（由 `copy_mm` 统一回滚），也不加锁（锁由 `copy_mm` 持有）。
- **`copy_range()`** 按页粒度复制：`get_pte(from, start, 0)` 为 NULL 说明该 2MB 区间没有页表，直接按 `PTSIZE` 跳过；对有效源页，从源 PTE 取 `perm = *ptep & (PTE_U|PTE_R|PTE_W|PTE_X)`，`share` 为真时只 `page_insert` 同一页（引用计数 +1），否则 `alloc_page` + `page2kva` 双地址 `memcpy` 整页后 `page_insert`；`page_insert` 失败只释放本次新分配的页。

与其他模块的交互：`do_fork` 依赖模块二的 `alloc_proc`/`kernel_thread` 与 lab4 的 `setup_kstack`/`copy_thread`/`set_links`；`copy_mm` 依赖 lab4/vmm 的 `mm_create`、`setup_pgdir`、`exit_mmap`、`put_pgdir`、`mm_destroy`；`copy_range` 依赖 lab4 的 `page_insert`、`get_pte`、`page2kva`。

#### 最终提示词

```text
任务：修改以下三个文件中的四个函数，实现"从父进程复制出子进程"的完整链路：
kern/process/proc.c：实现 do_fork 与 copy_mm；
kern/mm/vmm.c：实现 dup_mmap；
kern/mm/pmm.c：实现 copy_range。

操作要求：只在 `//lab5 function3 YOUR CODE` 标记处补全，保留现有代码；
alloc_proc、kernel_thread、copy_thread、setup_kstack、get_pid、set_links、
hash_proc、wakeup_proc 只能调用，不得修改其定义；kernel_thread 属于模块二，
不要改动它。

约束（节选）：
- do_fork：get_pid/hash_proc/set_links 必须在同一临界区内完成；wakeup_proc 不得
  在子进程入链之前调用；失败路径不得泄漏内核栈/proc/页表/页帧。
- copy_mm：共享路径只增引用计数、绝不复制页表；复制路径先 mm_count_inc 保留
  临时引用，失败按 mm_count_dec → exit_mmap → put_pgdir → mm_destroy 回滚。
- dup_mmap：必须 vma_create + insert_vma_struct，不得手改链表；不加锁、不自行回滚。
- copy_range：perm 从源 PTE 提取；用 page2kva 拷贝；page_insert 失败只释放新页。
```

完整版见 `prompt_lab5.md` 的"功能模块三"。

### 功能模块四：其余系统调用功能

**负责人：** 2412412-郑志昊

#### 模块功能描述

```c
int do_exit(int error_code);   // kern/process/proc.c
int do_yield(void);
int do_kill(int pid);
```

这三个函数构成进程生命周期的"收尾线"：

- **`do_exit()`**：先拦截 `idleproc`/`initproc`（panic），再回收地址空间：临界区内 `mm_count_dec`，只有最后持有者才 `exit_mmap → put_pgdir → mm_destroy`；随后 `lsatp(boot_pgdir_pa)` 切回内核页表，`current->mm = NULL`、`current->pgdir = boot_pgdir_pa`。然后在临界区内置 `state = PROC_ZOMBIE`、`exit_code = error_code`、`flags |= PF_EXITING`；若父进程 `wait_state & WT_CHILD` 则唤醒父进程；若有子进程，`reparent_children()` 把子进程按兄弟顺序过继给 `initproc`（不改 `nr_process`），并在 `initproc` 等待时唤醒它；最后 `schedule()` 交出 CPU，之后只留一条 `panic` 作防御。
- **`do_yield()`**：只在临界区内置 `current->need_resched = 1` 后返回 0。它不调用 `proc_run`、不改 `state`、也不在此处 `schedule()`——真正的切换由 `trap()` 在返回用户态前统一触发，否则会双重调度。
- **`do_kill()`**：`pid` 越界、目标不存在、目标为 `idleproc`/`initproc` 均返回 `-E_INVAL`；否则在临界区内置 `proc->flags |= PF_EXITING`，若目标在睡眠则 `wakeup_proc` 唤醒它，让它在回到内核时被 `trap()` 消费并转到 `do_exit(-E_KILLED)`。它不直接调用 `do_exit`，也不直接把目标置为 `PROC_ZOMBIE`。

与其他模块的交互：`do_exit` 与模块二的 `do_wait` 构成"僵尸回收"闭环；`do_yield`/`do_kill` 与 lab4 的 `schedule()`、lab5 的 `trap()`（检查 `PF_EXITING` 与 `need_resched`）协同；`reparent_children` 维护 `cptr/yptr/optr`，与 `set_links/remove_links` 的顺序保持一致。

#### 最终提示词

```text
任务：修改 kern/process/proc.c，实现三个函数：
do_exit：退出、资源回收、进入僵尸态、通知父进程、过继子进程，最后调度走；
do_yield：主动让出 CPU；
do_kill：向目标进程发送退出意图。

操作要求：只在 `//lab5 function4 YOUR CODE` 标记处补全；do_wait、sys_exit、
sys_yield、sys_kill 只能依赖其语义，不得修改其定义。

约束（节选）：
- do_exit：mm 回收必须在置 ZOMBIE 之前；只有最后持有者才销毁 mm；子进程过继
  不得改变 nr_process；schedule() 之后不得留可执行代码。
- do_yield：只置 need_resched，不 proc_run、不改 state、不 schedule。
- do_kill：不直接 do_exit、不直接置 ZOMBIE；flags/state 修改必须在临界区内。
```

完整版见 `prompt_lab5.md` 的"功能模块四"。

### 分支任务：GDB 调试系统调用以及返回

**负责人：** 2412412-郑志昊

#### 模块功能描述

任务是"温故而知新"：沿用 lab2 的双重 GDB 方案（ucore 侧 + QEMU 侧），观测一次完整的 U→S→U 系统调用。具体做法是：在用户态 `sys_exit` 处下断点 → 单步到 `ecall` → 在 QEMU 侧对 `riscv_cpu_do_interrupt` 下条件断点（`exception_index == 8`）→ 观察 ecall 如何进入内核 → 再在 `sret` 前下断点、在 QEMU 侧对 `helper_sret` 下条件断点 → 观察如何回到用户态。

为此我们先整理了一份 `GDB_Debug_Guide.md`（三终端、逐步命令、观察点、排错表），再按手册在真实环境里完整走了一遍。

#### 最终提示词

```text
任务：把 lab5 分支任务的"双重 GDB 观测一次系统调用"写成面向新手的手册，
从"打开三个终端"开始，每一步给出可直接复制粘贴的命令，并解释每一步为什么；
给出常见错误排查表与关键地址/断点速查表。

约束：
- 环境固定为 Ubuntu + QEMU 4.1 + riscv64-unknown-elf-gdb 10.1；
- 必须覆盖 make build-exit、add-symbol-file obj/__user_exit.out 0x800020、
  si 找到 ecall、QEMU 侧 break riscv_cpu_do_interrupt if cs->exception_index == 8、
  disassemble __trapret 找 sret、QEMU 侧 break helper_sret if
  (env->mstatus & 0x100) == 0、以及收尾的 delete/detach；
- 解释 trans_ecall/trans_sret 是翻译期函数，运行期应断在
  riscv_cpu_do_interrupt/helper_sret。
```

## 五、测试与验证

### 5.1 内核启动与用户程序执行

`make qemu` 的完整输出见下图。可以确认：物理内存 128MB、空闲页 31573、`check_alloc_page()/check_pgdir()/check_boot_pgdir()/kmalloc_init()/check_vma_struct()/check_vmm()` 全部通过；`kernel_execve: pid = 2, name = "exit"` 之后，`exit` 程序完成 fork、waitpid，打印 `exit pass`，随后 `all user-mode processes have quit.`、`init check memory pass.`，并继续输出时钟中断计数。

![make qemu 运行结果](./images/make_qemu.png)

### 5.2 自动评分

`make grade` 运行 13 个用户程序：badsegment、divzero、softint、faultread、faultreadkernel、hello、testbss、pgdir、yield、badarg、exit、spin、forktest，每项 `check result` 与 `check output` 均为 OK，**总分 130/130**。

![make grade 评分结果](./images/make_grade.png)

### 5.3 双重 GDB 观测系统调用

**(1) 用户态断点命中 `sys_exit`，单步到 `ecall` 之前**

在 `sys_exit`（`0x800112`）命中后，`a0 = -66436`（即 `-0x10384`，`exit(magic)` 的 magic）；`si` 三次进入 `syscall`，`x/40i $pc` 可以看到内联汇编把 `a0~a5` 装好后在 `0x800104` 执行 `ecall`。

![用户态 sys_exit 与 ecall 地址](./images/gdb1.png)

**(2) QEMU 侧命中异常入口，确认是 U 态 ecall**

在 `riscv_cpu_do_interrupt` 的条件断点处，`cs->exception_index = 0x8`（用户态 ecall），`((RISCVCPU *)cs)->env.priv = 0`（U 态），`env.pc = 0x800104`（正是 `ecall` 指令地址）。

![QEMU 侧 ecall 异常入口](./images/gdb2.png)

**(3) ucore 侧确认 `sret` 的位置与返回现场**

`disassemble __trapret` 显示 `RESTORE_ALL` 的真实展开：先恢复 `sstatus/sepc/stval/scause`，再按 `SPP` 决定是否把内核栈顶写入 `sscratch`，随后恢复 `x1, x3~x31`，最后 `ld sp, 16(sp)`，在 `0xffffffffc0200f0a` 执行 `sret`。此时 `sepc = 0x800108`（`ecall` 的下一条指令），`sstatus = 0x40020`（`SPP = 0`，即返回 U 态）。

![ucore 侧 __trapret 与 sret](./images/gdb3.png)

**(4) QEMU 侧观测 `sret` 的特权级回退**

在 `helper_sret` 处，`env->priv = 1`（当前在 S 态），`env->sepc = 0x800108`，`env->mstatus = 0x40020`（`SPP = 0`），`env->pc = 0xffffffffc0200f0a`（`sret` 指令）。继续执行后返回用户态。

![QEMU 侧 sret 返回用户态](./images/gdb4.png)

完整的终端记录见工作区 `temp/ucore终端B.txt` 与 `temp/qemu终端C.txt`。

### 5.4 关于"代码是否真的在跑"的旁证

`disassemble __trapret` 的输出中，`sret` 之后紧跟着 `forkrets`，再往后是 `best_fit_merge`——后者是第 0 节从 lab4 平移过来的 lab2 best_fit 分配器函数。这说明调试的镜像确实是本次修改后的镜像，而不是旧的构建产物。

---

## 六、实验总结与收获

### 对操作系统的理解

#### 1. 本实验重要知识点与 OS 原理知识点的对应

| 本实验的知识点 | OS 原理中的对应概念 | 含义与关系 | 差异/补充 |
|----------------|--------------------|------------|-----------|
| `ecall` + `sret` + `__alltraps/__trapret` | 陷入/中断机制、特权级切换 | 用户态通过 `ecall` 主动陷入内核，硬件保存现场并由内核分发；`sret` 恢复现场返回低特权级 | 原理课多讲 x86 的 `int 0x80/sysret` 或通用"trap"概念；RISC-V 用 `scause/sepc/sstatus/sscratch` 四个 CSR 完成同样的事，且多了"两套栈"的细节 |
| `exception_handler` 识别 `CAUSE_USER_ECALL` | 系统调用入口 | 系统调用是"受控的异常"，不是普通函数调用 | 实验里要显式 `epc += 4`，原理课通常只提"返回地址要修正" |
| `syscall()` 查表分派 | 系统调用分派表/中断向量 | 调用号 → 内核服务函数的映射 | 实验中的表是 C 数组 + 包装函数，原理课常讲"系统调用表 + 陷入处理程序" |
| `trapframe` 保存 `a0~a5` | 系统调用参数传递 | 用户态与内核态通过约定寄存器传参 | 原理课的 ABI 更复杂（栈传参、寄存器传参混合），实验简化为 5 个参数 |
| `alloc_proc`/`kernel_thread`/`proc_init` | 进程控制块（PCB）与进程创建 | PCB 保存进程状态、上下文、地址空间、父子关系 | 实验的 `proc_struct` 是教学简化版，没有文件表、信号、记账信息 |
| `fork` + `copy_mm`/`dup_mmap`/`copy_range` | 进程复制、地址空间复制 | fork 复制 PCB 与地址空间，子进程从 `fork()` 返回 0 | 真实 OS 用写时复制（COW）避免全量拷贝；本实验是"立即复制"，所以 `copy_range` 要逐页 `memcpy` |
| `do_exit` 置 `PROC_ZOMBIE` + `do_wait` 回收 | 僵尸进程、孤儿进程、wait 语义 | 退出者释放能释放的，PCB 与内核栈留给父进程最后回收 | 实验用 `initproc` 收养孤儿；真实系统还有 `SIGCHLD`、进程组、会话等 |
| `schedule`/`proc_run`/`switch_to` | 调度与上下文切换 | 保存当前上下文、选择下一个可运行进程、切换栈与页表 | 实验只有轮转 + idle，真实系统有多级反馈队列、优先级、SMP 负载均衡 |

#### 2. OS 原理中很重要、但本实验没有对应上的知识点

1. **文件系统与文件描述符**：lab5 的用户程序是"链接进内核"的镜像，没有 `open/read/write`，也没有 inode、目录、块设备缓存。真实的 `exec` 需要从文件系统读 ELF，本实验直接从内存符号取。
2. **写时复制（COW）与按需分页**：`fork` 在真实系统中先共享页、写时再复制；本实验 `copy_range` 立即复制。按需分页、页换入换出在 ucore 中也未实现。
3. **信号机制**：`do_kill` 只是置 `PF_EXITING`，没有信号排队、信号处理函数、信号屏蔽字；真实 `kill` 是"发信号"，不是"直接杀进程"。
4. **线程与共享地址空间**：本实验用 `CLONE_VM` 走共享 mm 路径，但没有用户态线程库、TLS、线程组的概念。
5. **多核（SMP）与并发控制**：实验用关中断做临界区，没有自旋锁、原子指令、内存屏障、每 CPU 变量；真实内核的 `fork/exit` 需要考虑多核竞争。
6. **权限与安全**：实验只做了 `user_mem_check` 的边界检查，没有 capability、`setuid`、地址空间隔离的完整模型（如 KPTI）。
7. **性能与可扩展性**：`get_pid` 线性扫描、`find_proc` 哈希但实现简单、调度 O(n) 轮转，这些在真实系统中都要换成更可扩展的结构。

---

## 七、实验过程中遇到的问题与解决方法

| 问题 | 现象 | 原因 | 解决方法 |
|------|------|------|----------|
| `undefined reference to 'print_pgdir'` | 链接失败 | 分派表引用了尚未实现的跨模块函数 | 先临时屏蔽表项验证模块一，最终由对应模块补齐 |
| `no $qemu_out`、0 分 | 评分脚本没有任何输出 | 评分脚本的 QEMU 参数与当前 OpenSBI 不匹配，内核未真正加载 | 修正 `-device loader` 的加载地址 |
| 启动停在 `kernel_execve: pid = 2` | 无用户态输出 | S 态 `ecall` 被 OpenSBI 当作 SBI 调用 | 改为"用户态蹦床 + `forkrets`"方案；异常入口同时处理 `CAUSE_SUPERVISOR_ECALL` |
| `'false' undeclared` | 编译失败 | lab5 的 `bool` 是 `typedef long long`，无 `stdbool.h` | 传 `0`，注释说明 |
| `assert(mm_count == 0)` 失败 | `copy_mm` 失败回滚时 panic | 新 mm 提前 `mm_count_inc`，回滚前未递减 | 先 `mm_count_dec` 再 `exit_mmap/put_pgdir/mm_destroy` |
| 子进程写内存影响父进程 | 父子变量联动 | `copy_range` 只 `page_insert` 源页，实际共享 | 普通 fork 分支 `alloc_page + memcpy` |
| 子进程第一次调度崩溃 | `sp = 0` | 新 `RESTORE_ALL` 从 trapframe 第 2 槽恢复 sp，lab4 的 `copy_thread` 在 `stack == 0` 时不设置 | `gpr.sp = stack ? stack : kstack + KSTACKSIZE` |
| `nr_process` 少 1 | 收尾 `assert(nr_process == 2)` 失败 | 过继子进程时误用 `remove_links()` | 单独实现 `reparent_children()`，只改指针 |
| GDB `p/x cs->pc` 报错 | 结构体无此成员 | QEMU 4.1 的 `CPUState` 无通用 `pc` | 用 `((RISCVCPU *)cs)->env.pc` |
| GDB `"on" or "off" expected` | 条件断点命令报错 | 命令与上一行粘连 | 逐行粘贴 |
