# Lab 6 提示词汇总

> 本文件汇总本组在 Lab 6（调度器）中实际使用的提示词。Lab 6 工程中的 lab2~lab5 前序代码已经平移补齐；本文件记录在此基础上，按 lab6 更新标记完成调度框架接入的两项任务。提示词按“模块 → 提示词”组织，每条包含 `[PROMPT]`、`[RELY]`、`[GUARANTEE]`、`[SPECIFICATION]` 四段。

---

## 功能模块一：进程调度初始化与时钟节拍接入

负责人：2412412-郑志昊

涉及函数：

```c
static struct proc_struct *alloc_proc(void);   // kern/process/proc.c
void interrupt_handler(struct trapframe *tf);  // kern/trap/trap.c
```

### 提示词 1-1：补全 alloc_proc() 的调度字段初始化

```
[PROMPT]
任务：修改 kern/process/proc.c，在
`//lab6 function1-1 YOUR CODE update alloc_proc` 对应位置完成 Lab 6 对
alloc_proc() 的更新，为新建进程初始化调度器使用的 rq、run_link、time_slice、
lab6_run_pool、lab6_stride 和 lab6_priority 字段。

操作要求：你必须在项目中修改实际文件，而不是仅展示代码。保留 alloc_proc() 中
前序实验已有的全部初始化代码（memset、state、pid、pgdir、list_link、hash_link），
只在 lab6 更新位置补全调度字段的初始化，不得删除或改写前序字段的初始化逻辑，
不得在初始化阶段将进程加入运行队列。将标记中的 `YOUR CODE` 替换为 `2412412`，
不要改动其他模块已经提交的代码。

注意：当前工程中该标记位于函数声明附近，而 `proc` 变量只在 alloc_proc() 函数体内
可见；因此实际字段初始化必须写在 alloc_proc() 函数体内、原有
`list_init(&proc->hash_link);` 之后，同时保留原标记位置并把其中的 `YOUR CODE`
替换为 `2412412`。

输出要求：直接进行文件操作，以工程真实代码为准，不要引入无关功能，不要新增
公开接口。

[RELY]
// 宏定义
#define MAX_TIME_SLICE 5
#define PROC_NAME_LEN 15
#define MAX_PROCESS 4096
#define MAX_PID (MAX_PROCESS * 2)

// 调度相关数据结构
struct skew_heap_entry {
    struct skew_heap_entry *parent, *left, *right;
};
typedef struct skew_heap_entry skew_heap_entry_t;

struct run_queue {
    list_entry_t run_list;
    unsigned int proc_num;
    int max_time_slice;
    skew_heap_entry_t *lab6_run_pool;
};

// proc_struct 中与调度相关的字段（其余字段省略）
struct proc_struct {
    // ...
    struct run_queue *rq;                // 所在运行队列
    list_entry_t run_link;               // 运行队列链表节点
    int time_slice;                      // 当前时间片
    skew_heap_entry_t lab6_run_pool;     // Stride 调度斜堆节点
    uint32_t lab6_stride;                // Stride 值
    uint32_t lab6_priority;              // 优先级
};

// 可用函数
static inline void skew_heap_init(skew_heap_entry_t *a);
// 将 a->left、a->right、a->parent 均置为 NULL
void list_init(list_entry_t *elm);
// 初始化链表节点，使 next/prev 指向自身
void *kmalloc(size_t n);
void *memset(void *s, int c, size_t n);

// 相关约定
// sched_init() 中设置 rq->max_time_slice = MAX_TIME_SLICE（值为 5）
// lab6_set_priority() 中 priority 为 0 时映射为 1，优先级至少为 1
// alloc_proc() 现有代码（保留，不删除）：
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
    }
    return proc;
}

[GUARANTEE]
必须实现或修改的接口：
static struct proc_struct *alloc_proc(void);

不得修改其他函数的公开接口；如需辅助函数，应设为 static，且仅限 proc.c 内部使用。

[SPECIFICATION]
alloc_proc
- Pre-Condition：调用者已进入内核态，kmalloc 可用；struct proc_struct 中已定义
  rq、run_link、time_slice、lab6_run_pool、lab6_stride、lab6_priority 字段；
  前序实验的初始化逻辑存在且应被保留。
- Post-Condition：若内存分配成功，返回非空 proc_struct，前序实验字段（state、
  pid、pgdir、list_link、hash_link）保持原有初始化结果；调度相关字段具有确定
  初值：rq 为 NULL，run_link 为已初始化的空链表节点，lab6_run_pool 的
  left/right/parent 均为 NULL，time_slice 为 0，lab6_stride 为 0，
  lab6_priority 为 1；新建进程尚未加入任何运行队列。
- Case 1（kmalloc 成功）：先执行原有的 memset、state=PROC_UNINIT、pid=-1、
  pgdir=boot_pgdir_pa、list_init(&proc->list_link)、
  list_init(&proc->hash_link)；再在原有初始化之后补全调度字段：
  proc->rq = NULL;
  list_init(&proc->run_link);
  proc->time_slice = 0;
  skew_heap_init(&proc->lab6_run_pool);
  proc->lab6_stride = 0;
  proc->lab6_priority = 1;
- Case 2（kmalloc 失败）：不进行任何字段初始化，直接返回 NULL。
- Requirements：不得删除或改写前序实验对 state、pid、pgdir、list_link、
  hash_link 的初始化；不得使用不存在的字段名或错误类型；run_link 与
  lab6_run_pool 必须显式初始化为空节点；初始化阶段不得调用 enqueue，也不得将
  rq 指向有效运行队列；lab6_priority 初值不得为 0；time_slice 初值取 0，入队时
  按 rq->max_time_slice 重置；保留 lab6 标记并将 `YOUR CODE` 替换为 `2412412`。
```

### 提示词 1-2：更新 interrupt_handler() 的定时器节拍处理

```
[PROMPT]
任务：修改 kern/trap/trap.c，在
`//lab6 function1-2 YOUR CODE update interrupt_handler` 对应位置完成 Lab 6 对
interrupt_handler() 的更新，使 IRQ_S_TIMER 分支在保留实验三定时器处理逻辑的
基础上，将时钟节拍通过 sched_class_proc_tick(current) 交给当前调度类处理。

操作要求：保留 interrupt_handler() 中实验三已有的定时器处理代码
（clock_set_next_event()、ticks++、ticks % TICK_NUM 打印逻辑）以及其他中断原因的
switch 分支，只在 IRQ_S_TIMER 分支中将直接设置 current->need_resched = 1 的做法
改为调用 sched_class_proc_tick(current)。不得删除其他 case 分支，不得在中断处理
函数中直接实现 RR 或 Stride 的调度算法。将标记中的 `YOUR CODE` 替换为
`2412412`。

输出要求：直接进行文件操作，以工程真实代码为准，不要引入无关功能。

[RELY]
// 宏定义
#define TICK_NUM 100

// 相关结构体与全局变量（只列本任务需要的字段/声明）
struct trapframe {
    struct pushregs gpr;
    uintptr_t status;
    uintptr_t epc;
    uintptr_t tval;
    uintptr_t cause;
};

struct proc_struct {
    // ...
    volatile bool need_resched;
    // ...
};

extern volatile int ticks;
extern struct proc_struct *current;

// 可用函数
void clock_set_next_event(void);
void sched_class_proc_tick(struct proc_struct *proc);
// 若 proc != idleproc，则调用当前 sched_class->proc_tick(rq, proc)；
// 若 proc == idleproc，则置 proc->need_resched = 1。
// 具体时间片更新和 need_resched 设置由当前调度类决定。
void print_ticks(void);
void cprintf(const char *fmt, ...);

// trap.c 已包含 <sched.h>、<proc.h>、<clock.h>。
// interrupt_handler() 现有代码（保留，仅修改 IRQ_S_TIMER 分支）：
void interrupt_handler(struct trapframe *tf) {
    uintptr_t cause = trap_cause_code(tf);

    if (cause == IRQ_S_TIMER) {
        clock_set_next_event();
        ticks++;
        if (current != NULL) {
            current->need_resched = 1;
        }

        if (ticks % TICK_NUM == 0) {
            if (ticks == TICK_NUM) {
                print_ticks();
            } else {
                cprintf("ticks=%d\n", (int)ticks);
            }
        }
        return;
    }

    switch (cause) {
    // ... 其他 case 分支保持不变 ...
    default:
        cprintf("Unknown interrupt: cause %d\n", (int)cause);
        print_trapframe(tf);
        break;
    }
}

[GUARANTEE]
必须实现或修改的接口：
void interrupt_handler(struct trapframe *tf);

可以添加 static 辅助函数或文件内宏，但不得修改其他中断处理分支的行为，不得新增
公开接口。

[SPECIFICATION]
interrupt_handler
- Pre-Condition：系统已初始化时钟中断与调度框架，sched_class 已指向当前调度类
  （RR 或 Stride）；tf 指向当前陷阱帧，tf->cause 已由 trap_cause_code() 去除
  中断位；current 可能为 NULL（早期启动阶段）或指向当前进程。
- Post-Condition：对于 IRQ_S_TIMER，下一次时钟事件已重新设置，ticks 已递增，
  当 current != NULL 时时钟节拍已通过 sched_class_proc_tick(current) 交给当前
  调度类处理；ticks % TICK_NUM == 0 时的打印行为保持不变；其他中断原因的处理
  保持不变。
- Case 1（cause == IRQ_S_TIMER 且 current != NULL）：调用
  clock_set_next_event()；ticks++；调用 sched_class_proc_tick(current)；若
  ticks % TICK_NUM == 0，则按原有逻辑打印 tick 信息；随后 return。
- Case 2（cause == IRQ_S_TIMER 且 current == NULL）：调用
  clock_set_next_event()；ticks++；不调用 sched_class_proc_tick()，不得解引用
  空指针；若 ticks % TICK_NUM == 0，仍按原有逻辑打印；随后 return。
- Case 3（cause != IRQ_S_TIMER）：保持原有 switch(cause) 各分支行为不变。
- Requirements：不得删除其他中断原因的处理逻辑；不得在 interrupt_handler() 中
  直接操作 RR 的 time_slice 或 Stride 的 lab6_stride 等字段；IRQ_S_TIMER 分支
  必须调用 clock_set_next_event() 以保持时钟持续触发；current != NULL 时必须
  调用 sched_class_proc_tick(current)，不得再直接设置
  current->need_resched = 1；保留 ticks 递增与 ticks % TICK_NUM 打印逻辑；
  保留 lab6 标记并将 `YOUR CODE` 替换为 `2412412`。
```

## 功能模块二：Round-Robin 调度类（2413498）

### 提示词 2-1：分析 RR 调度框架和实现边界

[PROMPT]

请先阅读 `code/lab6/kern/schedule/sched.h`、`sched.c`、`proc.h`、
`default_sched.h` 和 `default_sched.c`，分析 uCore Lab 6 中调度类的调用链、
`run_queue` 与 `proc_struct` 中 RR 所依赖的字段，并确定队首、队尾、
时间片重置和 `need_resched` 的语义。不要先写代码，先列出五个回调
函数的前置条件、后置条件和与 `schedule()` 的配合方式。

[RELY]

- `struct sched_class` 提供 `init`、`enqueue`、`dequeue`、`pick_next`、
  `proc_tick` 五个回调。
- `struct run_queue` 含 `run_list`、`proc_num`、`max_time_slice`。
- `struct proc_struct` 含 `rq`、`run_link`、`time_slice`、`need_resched`。
- `schedule()` 会先将仍可运行的当前进程重新入队，然后选取并出队
  下一个进程。

[GUARANTEE]

本步只输出实现约束和调用链分析，不修改任何文件。

[SPECIFICATION]

- 明确 RR 采用“队尾入队、队首选取”保证 FIFO 轮转。
- 明确 `pick_next()` 只选取，不在函数内出队。
- 明确时间片归零时只置 `need_resched=1`，不直接调用 `schedule()`。
- 明确空队列、重复入队和计数下溢的处理。

### 提示词 2-2：实现默认 RR 调度器

[PROMPT]

请严格依据上述分析，在
`code/lab6/kern/schedule/default_sched.c` 的
`//lab6 function2 YOUR CODE` 位置实现 Round-Robin 调度类。必须实现
`RR_init`、`RR_enqueue`、`RR_dequeue`、`RR_pick_next`、`RR_proc_tick`，
并完整导出 `default_sched_class`。仅修改模块二文件，不修改模块一、
模块三或公共接口。

[RELY]

- 可使用 `list_init`、`list_empty`、`list_add_before`、`list_del_init`、
  `list_next`、`le2proc` 与 `assert`。
- `MAX_TIME_SLICE` 是默认时间片上限。
- 进程通过 `run_link` 链入 `rq->run_list`，`proc->rq` 记录所在队列。

[GUARANTEE]

只实现以下模块二私有函数和调度类对象，不新增或修改公共接口：

```c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);
struct sched_class default_sched_class;
```

[SPECIFICATION]

- `RR_init`：初始化循环链表，令 `proc_num=0`，并设置
  `max_time_slice=MAX_TIME_SLICE`。
- `RR_enqueue`：断言进程当前不在任何运行队列；将 `run_link` 插到队尾；
  当 `time_slice==0` 或超过上限时重置；设置 `proc->rq`；`proc_num`
  加一。
- `RR_dequeue`：断言进程确实属于当前队列；用 `list_del_init` 摘除并
  重新初始化链表结点；清空 `proc->rq`；`proc_num` 减一且不得下溢。
- `RR_pick_next`：空队列返回 `NULL`；否则返回队首进程。
- `RR_proc_tick`：时间片大于零时递减；减到零后设置
  `proc->need_resched=1`。
- `default_sched_class.name` 为 `"RR_scheduler"`，五个函数指针全部绑定。
- 将标记中的 `YOUR CODE` 替换为 `2413498`。

### 提示词 2-3：边界检查与单元验证

[PROMPT]

请审查模块二 RR 实现，不修改其他模块。重点检查空队列、单进程、
多进程 FIFO、时间片重置、时间片耗尽、重复入队、出队计数和调度类函数指针。
根据当前仓库的 `tools/test_lab6.c` 执行或补充最小验证，报告每个检查项的
预期值与实际值；若工具链不可用，必须明确标注“未实际运行”，不得伪造
通过结果。

[RELY]

- `code/lab6/tools/test_lab6.c` 已检查调度类名称、五个函数指针、初始化、
  入队、选取、时钟节拍和出队。
- 系统集成时 `sched_init()` 可能切换到 Stride；RR 单元验证仍应直接通过
  `default_sched_class` 执行。

[GUARANTEE]

只允许修复模块二代码或模块二测试；不覆盖队友的模块一和模块三。

[SPECIFICATION]

- 初始化后：链表为空，`proc_num==0`，时间片上限正确。
- 入队后：进程位于队尾，`proc->rq==rq`，计数增加，非法时间片被重置。
- 多进程时：`pick_next()` 始终选择最早等待的队首进程。
- 时钟节拍后：时间片正确减一，归零时 `need_resched==1`。
- 出队后：链表结点恢复为空结点，`proc->rq==NULL`，计数减少。
- 最终说明编译、单元测试与 QEMU 运行中哪些已执行、哪些待 Linux
  工具链验证。

---

## 功能模块三：Stride Scheduling 调度算法

[PROMPT]

**任务**：在 uCore 工程中实现 Stride Scheduling 调度算法，补全 `kern/schedule/default_sched_stride.c` 中的 `//lab6 function3 YOUR CODE` 标记处，并在 `sched_init()` 中将当前调度类切换为 `stride_sched_class`。

**操作要求**：直接修改项目实际文件，保留现有框架与注释；仅在目标位置实现调度算法及必要的调度类切换，不修改无关模块。允许新增 `static` 辅助函数（如步长计算），不得改变对外接口签名。

**输出要求**：按以下 `[RELY]`、`[GUARANTEE]`、`[SPECIFICATION]` 完成代码修改与编译验证；完成后说明修改点及 `priority.c` 测试下的调度比例观察结果。

[RELY]

- **头文件与宏**：`sched.h`、`proc.h`、`skew_heap.h`、`defs.h`、`assert.h`；`BIG_STRIDE`（若本仓库未定义，需核对现有定义后再使用，典型值为 `0x7FFFFFFF` 或 `INT_MAX` 级有符号差值兼容常量）。

- **数据结构**：

  - `struct sched_class`（含 `name`、`init`、`enqueue`、`dequeue`、`pick_next`、`proc_tick`）。

  - `struct run_queue`（含 `run_list`、`proc_num`、`lab6_run_pool`、`lab6_run_pool_size` 等字段，以本仓库实际声明为准）。

  - `struct proc_struct`（含 `rq`、`time_slice`、`need_resched`、`lab6_run_pool`、`lab6_stride`、`lab6_priority` 等字段，以本仓库实际声明为准）。

- **已有函数与工具**：`skew_heap_init()`、`skew_heap_insert()`、`skew_heap_remove()`、`le2proc(le, member)`、`assert()`、`sched_init()`（需核对所在文件并切换调度类）。

[GUARANTEE]

- 必须实现（位于 `kern/schedule/default_sched_stride.c`）：

  - `static int proc_stride_comp_f(void *a, void *b)`

  - `static void stride_init(struct run_queue *rq)`

  - `static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc)`

  - `static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc)`

  - `static struct proc_struct *stride_pick_next(struct run_queue *rq)`

  - `static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)`

  - `struct sched_class stride_sched_class`（绑定上述 5 项调度操作：`init`、`enqueue`、`dequeue`、`pick_next`、`proc_tick`）。

- 必须修改：

  - `sched_init()`：将调度类指针指向 `&stride_sched_class`，替代默认 RR 调度类。

- 允许新增：模块内 `static` 辅助函数（如根据 `lab6_priority` 计算 `stride_step`）。

[SPECIFICATION]

- `proc_stride_comp_f(void *a, void *b)`

  - Pre-Condition：`a`、`b` 指向 `struct proc_struct` 内嵌的 `skew_heap_entry`（`lab6_run_pool`）。

  - Post-Condition：返回有符号比较结果，使斜堆按 `lab6_stride` 升序排列；使用有符号差值 `(int32_t)(p->lab6_stride - q->lab6_stride)` 兼容无符号绕回溢出。

- `stride_init(struct run_queue *rq)`

  - Pre-Condition：`rq` 非空。

  - Post-Condition：`list_init(&(rq->run_list))`、`rq->lab6_run_pool = NULL`、`rq->proc_num = 0`。

- `stride_enqueue(struct run_queue *rq, struct proc_struct *proc)`

  - Pre-Condition：`rq`、`proc` 非空；若 `proc->time_slice` 非法或为 0，按框架约定重置（需核对 `sched.h` / `default_sched.c` 惯例）。

  - Post-Condition：`proc->lab6_run_pool` 插入 `rq->lab6_run_pool`，`proc->rq = rq`，`rq->proc_num` 加 1。

  - Case 1（`lab6_priority == 0`）：视为最小优先级处理（如钳位为 `1` 或 `MAX_PRIORITY` 对应步长），避免除零。

- `stride_dequeue(struct run_queue *rq, struct proc_struct *proc)`

  - Pre-Condition：`rq`、`proc` 非空且已在 `rq` 中。

  - Post-Condition：从 `rq->lab6_run_pool` 移除 `proc->lab6_run_pool`，`proc->rq = NULL`，`rq->proc_num` 减 1。

- `stride_pick_next(struct run_queue *rq)`

  - Pre-Condition：`rq` 非空。

  - Post-Condition：若 `rq->lab6_run_pool == NULL`，返回 `NULL`；否则取出 `lab6_stride` 最小的进程 `p`，按 `BIG_STRIDE / priority` 更新 `p->lab6_stride`（注意无符号溢出与零优先级保护），返回 `p`。

- `stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)`

  - Pre-Condition：`rq`、`proc` 非空。

  - Post-Condition：`proc->time_slice` 递减；当 `proc->time_slice <= 0` 时设置 `proc->need_resched = 1`。

- `sched_init()` 切换

  - Pre-Condition：调度器初始化阶段。

  - Post-Condition：系统使用 `stride_sched_class`；编译通过且运行 `priority.c` 时，各优先级进程获得的时间片比例与优先级大致一致。
