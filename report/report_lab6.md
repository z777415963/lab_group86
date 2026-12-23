# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| 实验名称 | Lab 6：进程调度 |
| 小组成员 | 2412412-郑志昊、2413498-陈梓轩、2412528-赵甫文 |
| 完成日期 | 2026-12-23 |

### 小组分工

**练习如何分工？**

| 成员 | 负责的练习/模块 |
|------|-----------------|
| 2412412-郑志昊 | 功能模块一（调度字段初始化与时钟节拍接入）|
| 2413498-陈梓轩 | 功能模块二（Round-Robin 调度类） |
| 2412528-赵甫文 | 功能模块三（Stride Scheduling 调度类） |

**实验报告如何分工？**

| 成员 | 撰写内容 |
|------|----------|
| 2412412-郑志昊 | 前序代码回填说明、功能模块一、调度框架分析、总结与问题表 |
| 2413498-陈梓轩 | 功能模块二、RR 对比分析与扩展思考 |
| 2412528-赵甫文 | 功能模块三、Stride 正确性分析与优先级比例说明 |

---

## 一、实验目的

1. 理解操作系统进程调度的基本问题：在多个就绪进程之间分配有限 CPU 时间，回答“什么时候调度、选中谁、如何切换”三个核心问题。
2. 理解 uCore 调度器“策略与机制分离”的框架设计：`sched_class` 通过函数指针封装具体策略，`schedule()` 只负责通用调度流程，新增算法无需改动公共调度代码。
3. 理解进程控制块（PCB）中与调度相关的字段，如 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority`，以及它们与就绪队列、时间片和优先级的关系。
4. 掌握 Round-Robin（RR）调度：队尾入队、队首选取、时间片递减、时间片耗尽置 `need_resched`，理解时间片大小对公平性、响应时间和上下文切换开销的影响。
5. 掌握 Stride Scheduling：用步长和优先级实现按比例分配 CPU，理解斜堆（skew heap）优先队列、有符号差值比较和 `BIG_STRIDE` 溢出处理，理解“按比例公平”与“按优先级抢占”的区别。
6. 理解时钟中断、`need_resched`、`trap` 返回用户态与 `schedule()`、`proc_run()`、`switch_to()` 之间的关系，区分用户态抢占与内核态协作式调度。
7. 练习用大模型辅助操作系统内核开发：如何用“[PROMPT] + [RELY] + [GUARANTEE] + [SPECIFICATION]”写出可执行、可验证的提示词，如何识别“代码看起来对但运行环境或边界条件不对”的情况。

---

## 二、实验环境

| 成员 | AI 编程工具 | 底层模型 | 备注 |
|------|-------------|----------|------|
| 2412412-郑志昊 | [Cline] | [DeepSeek-V4-Flash] | 无 |
| 2413498-陈梓轩 | [Codex] | [ChatGPT-5.6-sol] | 无 |
| 2412528-赵甫文 | [Pi] | [ChatGPT-6-Luna] | 无 |

---

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

Lab 5 结束时，系统已经可以运行用户程序，但调度器仍然是一个很朴素的实现：`schedule()` 直接扫描全局 `proc_list`，按链表顺序挑选下一个可运行进程。它没有独立的运行队列，没有调度策略对象，也没有时间片和优先级。Lab 6 要回答的问题是：**如何把“调度策略”从“调度机制”中抽出来，使 RR、Stride 等不同算法可以共用同一套调度框架，并按优先级分配 CPU？**

围绕这个问题，本章有三条互相咬合的链：

1. **调度框架链**：`sched_init()` 选择并初始化调度类 → `wakeup_proc()` 把就绪进程交给 `enqueue` → `schedule()` 把当前进程重新入队、调用 `pick_next` 选出下一个、调用 `dequeue` 将其移出就绪队列 → `proc_run()` 切换页表和上下文。策略通过 `struct sched_class` 的五个回调接入。
2. **时钟节拍链**：时钟中断进入 `interrupt_handler()` → `clock_set_next_event()` 重新设定下一次中段 → `ticks++` → `sched_class_proc_tick(current)` → 当前策略递减时间片 → 时间片为 0 时置 `need_resched = 1` → `trap()` 在返回用户态之前检查 `need_resched` 并调用 `schedule()`。时钟中断是抢占式调度的驱动力，但真正切换发生在安全的调度点。
3. **调度对象链**：`alloc_proc()` 为 PCB 初始化调度字段，使其能够安全地加入运行队列；`lab6_priority` 通过 `lab6_set_priority()` 设置，供 Stride 计算步长；`struct run_queue` 保存当前策略私有的就绪队列（RR 用循环链表，Stride 用斜堆）。

从操作系统原理看，这三个问题对应：

| 问题 | 本实验的回答 | 对应的 OS 原理 |
|------|--------------|----------------|
| 什么时候调度 | 时钟节拍、进程阻塞、进程唤醒、`yield`、进程退出、`fork` 后新进程就绪 | 调度时机：抢占式与非抢占式、主动让出、被动抢占 |
| 选中谁 | RR 选队首；Stride 选 `lab6_stride` 最小者 | 调度策略：公平性、优先级、比例公平 |
| 如何切换 | `schedule()` 修改 `current`，`proc_run()` 切换页表和 `switch_to()` 上下文 | 上下文切换、PCB、内核栈、地址空间切换 |
| 如何隔离策略 | `sched_class` 函数指针 + `run_queue` 私有数据 | 机制与策略分离、策略可插拔 |

**进程状态与调度的关系。** uCore 中 `enum proc_state` 主要有 `PROC_UNINIT`、`PROC_SLEEPING`、`PROC_RUNNABLE`、`PROC_ZOMBIE`。需要注意：**uCore 没有单独的 `PROC_RUNNING` 枚举**，正在运行的进程状态仍是 `PROC_RUNNABLE`，由全局 `current` 指针表示“当前占用 CPU 的线程”。因此：

- `PROC_UNINIT`：尚未完成初始化，不能入队；
- `PROC_RUNNABLE`：已就绪，可能在就绪队列中，也可能是 `current`；
- `PROC_SLEEPING`：等待事件或子进程，不在就绪队列中；
- `PROC_ZOMBIE`：已退出但尚未被父进程回收，不能调度。

**调度时机。** 本实验涉及两类：

1. **被动抢占（用户态）**：时钟中断 → `sched_class_proc_tick()` → `need_resched=1`；`trap()` 在返回用户态前检查并调用 `schedule()`。内核线程不会在任意内核指令处被抢占，uCore 采用的是“内核态协作式、用户态可抢占”的简化模型。
2. **主动让出**：`do_wait`/`do_sleep` 等阻塞后调用 `schedule()`；`do_yield` 主动调用 `schedule()`；`do_exit` 进入僵尸态后调用 `schedule()`；`wakeup_proc()` 在事件到来时把进程重新变为 `RUNNABLE` 并入队。

### 3.2 功能的逐步实现

| 步骤 | 改动内容 | 为什么先做这一步 |
|------|----------|------------------|
| 0 | 回填 Lab 2～Lab 5 代码 | 调度依赖分页（Lab 4 的 `proc_run` 切换页表）、trap/时钟（Lab 3）、系统调用（Lab 5）；不先回填，内核无法启动到用户程序 |
| 1 | 功能模块一：`alloc_proc` 初始化调度字段，`interrupt_handler` 接入 `sched_class_proc_tick` | 没有确定初值的 PCB 不能入队；没有时钟节拍，时间片无法推进，RR/Stride 都无法轮转 |
| 2 | 功能模块二：RR 调度类 | 先用最简单的 FIFO + 时间片验证调度类框架、`need_resched`、`pick_next` 与 `dequeue` 的职责边界 |
| 3 | 功能模块三：Stride 调度类，并把 `sched_init()` 切到 `stride_sched_class` | 复用同一套框架，把“轮转公平”升级为“按优先级比例分配”，并处理斜堆、溢出和零优先级 |
| 4 | 测试与对比 | 用 `tools/test_lab6.c` 检查调度类接口和边界；用 `priority.c` 观察不同优先级的运行比例 |

顺序不能随意交换：`alloc_proc` 的字段初始化要先于任何入队；时钟节拍接入要先于时间片策略；RR 是理解 `run_queue` 和 `need_resched` 的最小基线；Stride 在 RR 的框架之上替换策略，最后才切换默认调度类。这样每一步都有可检查的状态，而不是一次性把调度器全部改掉。

### 3.3 核心函数和调用关系

**`alloc_proc()`**：为新进程分配 PCB，初始化前序字段（`state`、`pid`、`pgdir`、`list_link`、`hash_link`）和调度字段（`rq=NULL`、`run_link` 空链表、`time_slice=0`、`lab6_run_pool` 空堆节点、`lab6_stride=0`、`lab6_priority=1`）。它体现的是“PCB 是进程存在的载体，调度器只能操作已经初始化的 PCB”。

**`interrupt_handler()`**：处理时钟中断时保留 `clock_set_next_event()` 和 `ticks++`，把节拍交给 `sched_class_proc_tick(current)`；当前进程为空时不解引用；其他中断分支保持不变。它体现的是“时钟中断只提供调度信号，具体策略由调度类决定”。

**`sched_init()`**：选择 `sched_class`，设置全局 `rq` 的 `max_time_slice`，调用 `sched_class->init(rq)`。Lab 5 没有这一步；Lab 6 的调度器必须先有“策略对象 + 运行队列”。

**`wakeup_proc()`**：把非就绪进程置为 `PROC_RUNNABLE`，并在 `proc != current` 时调用 `sched_class_enqueue(proc)`。如果当前进程本来就在运行，则不能把自己重复入队。

**`schedule()`**：通用调度流程。先清 `current->need_resched`；如果当前进程仍可运行，则把它重新入队；调用 `pick_next` 选择下一个；如果选到进程，则 `dequeue` 它（因为 `pick_next` 只选不删）；队列空则回退到 `idleproc`；增加 `runs` 计数；若下一个不是当前进程，则 `proc_run(next)`。

**`sched_class_proc_tick()`**：时钟节拍分发器。若 `proc != idleproc`，调用 `sched_class->proc_tick(rq, proc)`；否则直接设置 `idleproc->need_resched=1`。空闲进程没有时间片意义，但需要被调度出去。

**`proc_run()` / `switch_to()`**：真正切换 CPU 上下文。保存当前内核栈指针和寄存器，切换页表，更新 `current`，恢复下一个进程的上下文。调度器只决定“下一个是谁”，上下文切换由体系结构相关代码完成，这正是“策略”和“机制”分离的体现。

以下为 Lab 6 调度的整体流程图：

```text
用户程序运行
    │
    │ 时钟中断（或系统调用/异常）
    ▼
__alltraps → trap()
    │
    ├─ 时钟中断：interrupt_handler()
    │     ├─ clock_set_next_event()
    │     ├─ ticks++
    │     └─ sched_class_proc_tick(current)
    │           └─ proc_tick：time_slice--；为 0 时 need_resched=1
    │
    └─ trap 返回用户态前检查 current->need_resched
          │
          ▼
       schedule()
          ├─ current->need_resched = 0
          ├─ 若 current 仍为 RUNNABLE：sched_class_enqueue(current)
          ├─ next = sched_class_pick_next()  ← RR 取队首 / Stride 取最小 stride
          ├─ 若 next != NULL：sched_class_dequeue(next)
          ├─ 若 next == NULL：next = idleproc
          ├─ next->runs++
          └─ 若 next != current：proc_run(next)
                ├─ 切换页表
                ├─ current = next
                └─ switch_to(...) 保存/恢复上下文
```

由此可见，**时钟中断只负责“打断”，调度类只负责“选谁”，`schedule()` 负责“切换流程”，`switch_to()` 负责“保存和恢复现场”**。四者职责清晰，缺一不可。

---

## 四、实验内容与实现

### 4.0 前序实验代码回填

在完成 Lab 6 之前，需要把之前实验留在不同分支或文件夹的代码回填到 Lab 6 的 `kern/mm`、`kern/trap`、`kern/syscall`、`kern/process`、`kern/schedule` 等目录。回填原则是：

- 按实验目录中的 `//lab2`、`//lab3`、`//lab4`、`//lab5` 标记定位空缺，从 `lab5` 文件夹中找对应实现，只补空缺，不重写 Lab 6 的新增接口；
- 保留 Lab 6 的 `//lab6 function...` 标记，不能因为回填 Lab 4/5 的 `schedule()`、`trap.c` 就把 Lab 6 需要的新调用覆盖掉；
- 对 Lab 6 已经依赖的公共接口（如 `struct sched_class`、`struct run_queue`、`sched_class_proc_tick()`）必须保持原有声明；
- 回填完成后先保证内核能够启动到 `initproc`，再实现 Lab 6 的调度字段和策略。

本实验所需的回填主要包括：`kern/mm` 的物理页分配、页表和虚拟内存（Lab 2）；`kern/trap` 的异常/中断处理和时钟初始化（Lab 3）；`kern/schedule` 的 FIFO 调度和进程唤醒（Lab 4）；`kern/syscall` 与 `kern/process` 的系统调用、进程创建、`fork/exec/wait/exit`（Lab 5）。这些代码是 Lab 6 正常编译和运行的前提，尤其是 Lab 4 的 `schedule()` 与 Lab 5 的 `proc_run()`，它们决定了调度器能否完成上下文切换。

---

### 4.1 功能模块一：进程调度初始化与时钟节拍接入

**负责人：** 2412412-郑志昊

#### 4.1.1 模块功能描述

本模块做两件事：

1. 在 `alloc_proc()` 中初始化 Lab 6 调度器依赖的 PCB 字段；
2. 在 `interrupt_handler()` 中把时钟节拍交给 `sched_class_proc_tick(current)`，而不是在中断处理函数里直接写死 `need_resched`。

**核心函数与接口：**

```c
static struct proc_struct *
alloc_proc(void);

void interrupt_handler(struct trapframe *tf);
```

**`alloc_proc()` 的调度字段：**

```c
proc->rq = NULL;
list_init(&proc->run_link);
proc->time_slice = 0;
skew_heap_init(&proc->lab6_run_pool);
proc->lab6_stride = 0;
proc->lab6_priority = 1;
```

**字段含义与 OS 原理：**

| 字段 | 含义 | 为什么必须初始化 |
|------|------|------------------|
| `rq` | 进程当前所在的运行队列指针 | 未入队应为 `NULL`；如果保留垃圾值，`RR_enqueue`/`stride_enqueue` 的断言和重复入队检查会失败 |
| `run_link` | 进程在循环链表运行队列中的结点 | RR 使用 `run_link` 链接；必须先初始化为空结点，否则 `list_empty` 和 `list_add_before` 行为不可靠 |
| `time_slice` | 当前进程剩余时间片 | 初值为 0，入队时按 `rq->max_time_slice` 重置；如果初值是负数或垃圾值，第一次 tick 就会异常触发调度 |
| `lab6_run_pool` | Stride 斜堆中的结点 | `skew_heap_init` 把 `left/right/parent` 置空；未初始化就插入会导致堆指针悬空 |
| `lab6_stride` | 当前虚拟步数（累计服务量） | Stride 选最小者，初值必须为 0；否则新进程可能永远得不到 CPU 或立刻抢占 |
| `lab6_priority` | 优先级权重 | 初值必须为 1，不能为 0；`BIG_STRIDE / priority` 会除零，且优先级为 0 不满足“最小权重”约定 |

**`interrupt_handler()` 的改动：**

```c
if (cause == IRQ_S_TIMER) {
    clock_set_next_event();
    ticks++;
    if (current != NULL) {
        sched_class_proc_tick(current);
    }
    if (ticks % TICK_NUM == 0) {
        if (ticks == EOT_TICKS) {
            print_ticks();
        } else {
            cprintf("ticks=%d\n", (int)ticks);
        }
    }
    return;
}
```

**为什么不能直接设置 `need_resched = 1`：** 直接设置只适用于 RR 这种“时间片到期就换人”的策略；Stride 需要在时钟节拍中递减时间片，也仍然通过 `proc_tick` 处理。更一般地，时钟中断不应知道具体算法。`sched_class_proc_tick()` 才是策略的入口，空闲进程则单独处理（`idleproc` 没有时间片语义）。

**与其他模块的交互：**

- `alloc_proc()` 被 `kernel_thread()`、`do_fork()` 等调用，初始化后的 PCB 才能被 `wakeup_proc()` 入队；
- `interrupt_handler()` 依赖 `sched_class` 已经被 `sched_init()` 初始化；
- `trap()` 在返回用户态前检查 `current->need_resched`，并调用 `schedule()`；
- `proc_tick` 的具体实现由模块二或模块三提供。

#### 4.1.2 最终提示词

本模块的完整提示词见同目录 `prompt_lab6.md` 的“功能模块一”（第 18～130 行、第 132～241 行）。核心写法如下：

```text
[PROMPT]
任务：修改 kern/process/proc.c，在
`//lab6 function1-1 YOUR CODE update alloc_proc` 对应位置完成 Lab 6 对
alloc_proc() 的更新，为新建进程初始化调度器使用的 rq、run_link、time_slice、
lab6_run_pool、lab6_stride 和 lab6_priority 字段。

操作要求：必须改动实际文件；保留 alloc_proc() 中前序实验的全部初始化代码；
只补全调度字段，不得删除或改写前序字段的初始化逻辑；不得在初始化阶段将进程
加入运行队列；将标记中的 `YOUR CODE` 替换为 `2412412`。

注意：标记位于函数声明附近，而 proc 变量只在 alloc_proc() 函数体内可见；
因此实际字段初始化必须写在函数体内原有 `list_init(&proc->hash_link);` 之后，
同时保留原标记位置并把其中的 `YOUR CODE` 替换为 `2412412`。

[RELY]
给出 struct sched_class / run_queue / proc_struct 的相关字段、MAX_TIME_SLICE、
skew_heap_init/list_init 的用法，以及 alloc_proc() 原有代码片段。

[GUARANTEE]
只允许修改 alloc_proc()，不得改动其他公开接口；辅助函数若存在必须是 static。

[SPECIFICATION]
Pre-Condition：kmalloc 可用；调度字段已定义；前序初始化逻辑存在。
Post-Condition：kmalloc 成功时返回非空 PCB，前序字段保持原值，调度字段初值为
rq=NULL、run_link 空链表、time_slice=0、lab6_run_pool 空堆、lab6_stride=0、
lab6_priority=1，且尚未入队。
Case 1（kmalloc 成功）：先执行原有 memset/state/pid/pgdir/list_link/hash_link，
再补调度字段。
Case 2（kmalloc 失败）：直接返回 NULL，不做字段初始化。
Requirements：不得删除前序初始化；不得使用不存在的字段名；run_link 和
lab6_run_pool 必须显式初始化为空；不得调用 enqueue；priority 不得为 0；
保留 lab6 标记并把 YOUR CODE 替换为 2412412。
```

计时器部分的提示词采用同样的结构：

```text
[PROMPT]
修改 kern/trap/trap.c 的 IRQ_S_TIMER 分支：保留 clock_set_next_event()、ticks++、
ticks % TICK_NUM 打印逻辑以及其他中断分支；把直接设置
current->need_resched = 1 改为调用 sched_class_proc_tick(current)。
[RELY]
给出 interrupt_handler() 原代码、TICK_NUM、sched_class_proc_tick() 的声明。
[GUARANTEE]
只改 interrupt_handler()，不改变其他中断处理行为；current 可能为 NULL。
[SPECIFICATION]
Case 1：cause==IRQ_S_TIMER 且 current!=NULL：重设时钟、ticks++、调用
sched_class_proc_tick(current)、按原逻辑打印、return。
Case 2：current==NULL：只做时钟和计数，不解引用空指针。
Case 3：其他中断：保持原 switch 分支不变。
```

**提示词写法说明：**

- `[PROMPT]` 说明“改哪个文件、哪个标记、做什么”，同时给出“操作要求”和“输出要求”，避免 AI 只输出代码片段而不真正修改文件；
- `[RELY]` 把结构体字段、宏、函数声明和原有代码贴给模型，避免模型凭记忆编造 `lab6_run_pool_size` 之类的字段；
- `[GUARANTEE]` 限定可修改范围，防止 AI 越界改队友模块或删除前序代码；
- `[SPECIFICATION]` 用 `Pre-Condition / Post-Condition / Case / Requirements` 把“正确的标准”写清楚，尤其是 `priority=1`、`current==NULL`、`time_slice=0` 这些边界。

#### 4.1.3 实现迭代过程

| 阶段 | 提示词/实现变化 | 发现的问题 | 解决方式 |
|------|-----------------|------------|----------|
| 第一版 | 只写“初始化 rq、run_link、time_slice、lab6_run_pool、lab6_stride、lab6_priority” | 原始工程中标记位于函数声明附近，不在函数体内；直接替换会出现 `proc` 未声明。AI 也可能把 `priority` 留成 0 或把新进程直接入队 | 增加“注意”段落，明确写在 `list_init(&proc->hash_link);` 之后；在规格中写死 `priority=1`、`rq=NULL`、不得调用 enqueue |
| 第二版 | 增加 `[RELY]` 和 `[GUARANTEE]` | 模型可能删除前序的 `memset/state/pid/pgdir` 初始化，或改动其他模块 | 在 `[GUARANTEE]` 中只允许修改 `alloc_proc`，并明确“保留前序字段”；在 `[SPECIFICATION]` 的 Case 1 中列出原有初始化顺序 |
| 第三版 | 时钟部分补充 `current` 可能为 NULL 的情况 | 若直接调用 `sched_class_proc_tick(current)`，启动早期 `current` 为空会崩溃 | 增加 `if (current != NULL)`；明确空闲进程、非时钟中断分支保持原逻辑 |
| 最终检查 | 对照 `kern/process/proc.c:165-185`、`kern/trap/trap.c:120-136` | 标记、初值、分支保留均符合规格 | 静态检查通过；运行测试见第五章 |

**AI 输出中需要特别警惕的“看起来对”的写法：**

- `proc->time_slice = rq->max_time_slice;` 写在 `alloc_proc` 中——这不是初始化，而是入队动作；此时进程还没有加入任何队列，且 `rq` 可能为 `NULL`；
- 把 `skew_heap_init(&proc->lab6_run_pool)` 写成 `proc->lab6_run_pool = NULL`——斜堆结点是结构体，不是指针，必须用 `skew_heap_init`；
- 在 `interrupt_handler` 中既调用 `sched_class_proc_tick(current)`，又直接设置 `need_resched=1`；RR 下看似无害，但会绕过 Stride 的 `time_slice` 逻辑，属于策略混入机制。

#### 4.1.4 与操作系统原理的对应

- **PCB 与进程生命周期**：`alloc_proc` 是进程的“出生登记”，调度字段必须在这一刻确定，否则进程在后续状态转换中会携带未定义状态。
- **中断与抢占**：时钟中断是时间片调度的硬件基础；中断处理函数只记录“需要调度”，不直接切换，避免在中断上下文破坏现场。
- **策略与机制分离**：`interrupt_handler` 不判断 RR/Stride，只调用统一的 `sched_class_proc_tick`，这是操作系统内核可扩展性的体现。
- **延迟调度**：`need_resched` 是“调度请求标志”，真正的调度发生在 `trap` 返回用户态或显式 `schedule()` 处，保证切换发生在安全点。

---

### 4.2 练习一：调度器框架与运行队列理解（手册任务三）

#### 4.2.1 `struct sched_class` 五个回调的调用点、职责与前置/后置条件

| 回调 | 调用点 | 职责 | 前置条件 | 后置条件 |
|------|--------|------|----------|----------|
| `init` | `sched_init()` | 初始化具体策略的私有运行队列 | `rq` 已分配，`sched_class` 已指向目标策略，`max_time_slice` 已设置 | 运行队列的私有字段为空，`proc_num=0` |
| `enqueue` | `wakeup_proc()`、`schedule()` | 把就绪进程插入运行队列，并重置时间片 | 进程为 `RUNNABLE`、尚未在队列中；调用者已关中断 | 进程在队列中，`rq` 指向运行队列，`proc_num++` |
| `dequeue` | `schedule()` | 把被选中的进程从运行队列删除 | 进程确实在 `rq` 中；调用者已关中断 | 结点被摘除，`proc->rq=NULL`，`proc_num--` |
| `pick_next` | `schedule()` | 选出下一个进程，但**不删除** | `rq` 已初始化；调用者已关中断 | 返回最小/队首进程，或空队列返回 `NULL` |
| `proc_tick` | `sched_class_proc_tick()` | 消耗一个时钟节拍；时间片用尽时请求调度 | `proc` 非空；时钟中断上下文 | 时间片减一；归零时 `need_resched=1` |

**为什么 `pick_next` 不删除？** 因为“选择”和“出队”是两个可独立验证的步骤：测试可以直接调用 `pick_next` 检查选中者，再决定是否 `dequeue`；`schedule()` 只有在确认选中后才将其移出队列。这样 RR 的 `pick_next` 可以保持只读，Stride 也可以在 `pick_next` 中更新被选中者的 `stride`（更新不等于出队），职责边界更清晰。

**为什么 `enqueue`/`dequeue`/`pick_next` 不需要自己关中断？** 它们由 `schedule()`、`wakeup_proc()` 在 `local_intr_save` 保护下调用。调度类应假设运行队列操作是原子的，避免在回调内部重复关中断造成语义混乱。`proc_tick` 在时钟中断上下文中调用，此时中断已关闭。

#### 4.2.2 Lab 5 与 Lab 6 的 `run_queue` 差异

需要说明的是，本仓库的 Lab 5 并没有独立的 `struct run_queue`；它直接扫描全局 `proc_list`，按 FIFO 顺序挑选进程。Lab 6 才引入 `struct run_queue`：

| 项目 | Lab 5 | Lab 6 |
|------|-------|-------|
| 就绪队列 | 没有独立结构，使用全局 `proc_list` | `struct run_queue`，作为调度类私有数据 |
| 选择方式 | `schedule()` 扫描 `proc_list` | `sched_class->pick_next(rq)` |
| 队列操作 | 扫描/插入 `proc_list` | `enqueue/dequeue` 回调操作 `run_list` 或 `lab6_run_pool` |
| 时间片 | 无 | `max_time_slice`、`proc->time_slice`、`proc_tick` |
| 策略对象 | 无 | `struct sched_class *sched_class` |
| Lab 6 新增字段 | — | `run_list`、`proc_num`、`max_time_slice`、`lab6_run_pool` |

**为什么同时保留 `run_list` 和 `lab6_run_pool`？** 它们是同一个 `run_queue` 中为不同策略准备的两套“挂载点”：RR 只使用 `run_link` 组成的循环链表；Stride 只使用 `lab6_run_pool` 组成的斜堆。保留两套字段可以让 `struct run_queue` 和 `struct proc_struct` 成为所有调度类共享的数据结构，避免为每种策略重定义 PCB。对某个具体策略而言，另一个字段即使未使用也应初始化为空，防止调试或切换策略时出现悬空指针。

#### 4.2.3 `sched_init()`、`wakeup_proc()`、`schedule()` 的改动

| 函数 | Lab 5 行为 | Lab 6 行为 | 不改会出现什么问题 |
|------|------------|------------|--------------------|
| `sched_init()` | 无独立调度类初始化（或只初始化时钟列表） | 选择 `sched_class`、设置 `rq`、设置 `max_time_slice`、调用 `init` | 没有运行队列和策略对象，`schedule()` 无法选择 |
| `wakeup_proc()` | 只把进程状态改为 `RUNNABLE` | 状态改为 `RUNNABLE` 后，若 `proc != current`，调用 `enqueue` | 被唤醒的进程不会进入就绪队列，永远得不到 CPU |
| `schedule()` | 扫描 `proc_list` 选择下一个 | 把当前进程重新入队 → `pick_next` → `dequeue` → 必要时 `proc_run` | 如果仍用 Lab 5 的扫描逻辑，RR/Stride 的队列、时间片和优先级全部失效；`run_queue` 永远不会被使用 |

具体来说，`wakeup_proc()` 不能把当前进程重新入队：当前进程正在运行，如果此时入队，`schedule()` 又会把它入队一次，导致同一进程在队列中出现两次。`schedule()` 在把当前进程入队后才调用 `pick_next`，因此当前进程仍有公平竞争下一轮的机会；但如果它在 `schedule()` 之前已经变成 `SLEEPING` 或 `ZOMBIE`，就不应再入队。

#### 4.2.4 初始化流程

```text
kern_init()
  ├─ vmm_init()                 // 建立内核页表、物理页管理
  ├─ sched_init()
  │    ├─ list_init(&timer_list)
  │    ├─ sched_class = &stride_sched_class;   // 模块三完成后切换；模块二阶段可为 &default_sched_class
  │    ├─ rq = &__rq
  │    ├─ rq->max_time_slice = MAX_TIME_SLICE
  │    └─ sched_class->init(rq)
  ├─ proc_init()
  │    ├─ alloc_proc() 创建 idleproc
  │    ├─ wakeup_proc(idleproc)
  │    ├─ kernel_thread(init_main, ...) 创建 initproc
  │    └─ wakeup_proc(initproc)
  ├─ clock_init()
  ├─ intr_enable()
  └─ 进入 idle 调度循环
```

关键顺序是 **`sched_init()` 早于 `proc_init()`**，而 `proc_init()` 中创建和唤醒进程时已经会调用 `enqueue`。因此 `sched_init()` 必须先完成 `sched_class` 和 `rq` 的初始化；否则第一次 `wakeup_proc()` 就会解引用空的 `sched_class` 或 `rq`。

#### 4.2.5 调度流程与 `need_resched` 的作用

```text
时钟中断
  → interrupt_handler()
  → sched_class_proc_tick(current)
  → proc_tick(current)
       └─ time_slice--
       └─ time_slice == 0 → current->need_resched = 1
  → trap() 检查 current->need_resched
       └─ 若为 1 且即将返回用户态，调用 schedule()
             └─ schedule() 内部把 need_resched 清零
```

`need_resched` 的作用是“延迟调度请求”：

- 不在中断处理函数中直接 `schedule()`，因为此时可能持有中断上下文相关状态，且 `trap()` 的统一返回路径更适合做恢复；
- 不在 `proc_tick` 中直接切换，因为策略只负责“发现时间片耗尽”，切换应由通用调度流程完成；
- `trap()` 在返回用户态之前检查，保证切换发生在用户态边界；内核态线程则在主动调用 `schedule()` 或阻塞点时切换。

这体现了操作系统中的**抢占点（preemption point）**概念：并非每条指令后都能切换，而是在安全边界检查调度标志。

#### 4.2.6 切换调度算法的机制

新增调度算法只需要做三件事：

1. 在 `default_sched.h` / `default_sched_stride.c` 中定义新的 `struct sched_class`，实现五个回调并绑定函数指针；
2. 在 `sched_init()` 中把全局 `sched_class` 指向新对象；
3. 如有需要，调整 `run_queue` 的私有结构初始化（如 `lab6_run_pool`）。

不需要改 `schedule()`、`wakeup_proc()`、`interrupt_handler()` 的通用流程，因为：

- 策略对象通过函数指针调用，`schedule()` 只依赖 `struct sched_class` 的接口；
- 就绪队列以 `struct run_queue` 统一表示，具体策略只解释自己的私有字段；
- 调度结果通过 `proc_run()` 执行，与策略选择无关。

这对应操作系统设计中的**机制与策略分离**：机制（保存/恢复上下文、维护进程状态、切换页表）由内核统一提供；策略（先选谁、时间片多长、优先级如何折算）由调度类实现。这样可以在不修改机制的情况下替换策略，也便于测试和比较不同算法。对于多核系统，这一抽象还可以扩展为每 CPU 一个 `sched_class` 和运行队列，并增加负载均衡接口；但本实验只实现了单核版本。

---

### 4.3 功能模块二：Round-Robin 调度类

**负责人：** 2413498-陈梓轩

#### 4.3.1 模块功能描述

Round-Robin（轮转）是最经典的时间片调度算法：所有就绪进程按到达/入队顺序排成一个循环队列，每次从队首取一个进程运行，时间片用完后把它放回队尾，再取下一个。它不区分优先级，所有 `RUNNABLE` 进程平等竞争 CPU，目标是**公平性和响应时间**。

本模块需要在 `kern/schedule/default_sched.c` 中实现 `RR_init`、`RR_enqueue`、`RR_dequeue`、`RR_pick_next`、`RR_proc_tick` 五个回调，并导出 `default_sched_class`。它不改公共的 `sched.c`，只通过 `sched_class` 接口接入调度框架。

**核心接口：**

```c
static void RR_init(struct run_queue *rq);
static void RR_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void RR_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *RR_pick_next(struct run_queue *rq);
static void RR_proc_tick(struct run_queue *rq, struct proc_struct *proc);

struct sched_class default_sched_class = {
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};
```

**与其他模块的交互：**

- `RR_enqueue` 由 `wakeup_proc()` 和 `schedule()` 调用；`wakeup_proc()` 负责状态转换，RR 负责入队；
- `RR_pick_next` 由 `schedule()` 调用，它只返回队首，不摘除；`schedule()` 随后调用 `RR_dequeue` 把选中的进程移出；
- `RR_proc_tick` 由 `sched_class_proc_tick()` 在时钟中断中调用，只递减时间片并设置 `need_resched`；
- `RR_init` 由 `sched_init()` 调用，必须在任何 `enqueue` 之前完成。

#### 4.3.2 最终提示词与规格

本模块分三步提示（完整内容见 `prompt_lab6.md` 第 245～350 行）：

| 提示词 | 目的 | 关键约束 |
|--------|------|----------|
| 2-1 分析 | 先不写代码，阅读 `sched.h`、`sched.c`、`proc.h`、`default_sched.h`、`default_sched.c`，列出五个回调的调用链和前置/后置条件 | 明确队尾入队、队首选取；`pick_next` 不删除；时间片耗尽只置 `need_resched`；处理空队列、重复入队、计数下溢 |
| 2-2 实现 | 在 `default_sched.c` 的 `//lab6 function2 YOUR CODE` 处实现五个函数并导出调度类 | 只改模块二；使用 `list_init/list_empty/list_add_before/list_del_init/list_next/le2proc/assert`；`MAX_TIME_SLICE` 是默认时间片；`run_link` 链接、`proc->rq` 记录队列；`YOUR CODE` 替换为 `2413498` |
| 2-3 验证 | 审查空队列、单进程、多进程 FIFO、时间片重置、耗尽、重复入队、出队计数、函数指针；用 `tools/test_lab6.c` 检查 | 记录每个检查项预期值/实际值；工具链不可用要明确写“未实际运行”，不得伪造通过 |

**关键提示词摘录：**

```text
[PROMPT]
请严格依据上述分析，在 code/lab6/kern/schedule/default_sched.c 的
`//lab6 function2 YOUR CODE` 位置实现 Round-Robin 调度类。必须实现
RR_init、RR_enqueue、RR_dequeue、RR_pick_next、RR_proc_tick，并完整导出
default_sched_class。仅修改模块二文件，不修改模块一、模块三或公共接口。

[RELY]
可使用 list_init、list_empty、list_add_before、list_del_init、list_next、
le2proc 与 assert；MAX_TIME_SLICE 是默认时间片上限；进程通过 run_link 链入
rq->run_list，proc->rq 记录所在队列。

[GUARANTEE]
只实现模块二私有函数和 default_sched_class，不新增或修改公共接口。

[SPECIFICATION]
RR_init：初始化循环链表，proc_num=0，max_time_slice=MAX_TIME_SLICE。
RR_enqueue：断言进程不在任何队列；插入队尾；time_slice 为 0 或超过上限时重置；
设置 proc->rq；proc_num 加一。
RR_dequeue：断言进程属于当前队列；list_del_init 摘除并重新初始化；
proc->rq=NULL；proc_num 减一且不下溢。
RR_pick_next：空队列返回 NULL；否则返回队首。
RR_proc_tick：时间片大于零时递减；归零后设置 proc->need_resched=1。
```

**五个函数的规格（Pre/Post/Case）：**

| 函数 | 前置条件 | 后置条件 | 边界与要求 |
|------|----------|----------|------------|
| `RR_init` | `rq` 非空，`sched_init` 已设置 `max_time_slice` | `run_list` 为空循环链表，`proc_num=0`，`max_time_slice=MAX_TIME_SLICE` | 必须在任何入队前调用 |
| `RR_enqueue` | `rq`、`proc` 非空；`proc` 不在任何队列；`proc->rq==NULL` | `run_link` 在队尾；`proc->rq=rq`；`proc_num++`；必要时重置时间片 | 时间片 `==0` 或 `>max` 时重置为 `max_time_slice`；重复入队要断言失败 |
| `RR_dequeue` | `rq`、`proc` 非空；`proc` 在当前队列 | `run_link` 恢复为空结点；`proc->rq=NULL`；`proc_num--` | 断言 `!list_empty`、`proc->rq==rq`、`proc_num>0`，避免下溢 |
| `RR_pick_next` | `rq` 已初始化 | 返回队首进程；空队列返回 `NULL` | **只选不删**；由 `schedule()` 负责 `dequeue` |
| `RR_proc_tick` | `rq`、`proc` 非空；时钟中断上下文 | `time_slice` 减一；归零时 `need_resched=1` | 不直接调用 `schedule()`；时间片为 0 时不递减为负数 |

#### 4.3.3 实现细节

核心代码：

```c
static void
RR_init(struct run_queue *rq)
{
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
RR_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(list_empty(&(proc->run_link)));
    assert(proc->rq == NULL);

    list_add_before(&(rq->run_list), &(proc->run_link));

    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice) {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

static struct proc_struct *
RR_pick_next(struct run_queue *rq)
{
    if (list_empty(&(rq->run_list))) {
        return NULL;
    }
    list_entry_t *le = list_next(&(rq->run_list));
    return le2proc(le, run_link);
}

static void
RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    if (proc->time_slice > 0) {
        proc->time_slice--;
    }
    if (proc->time_slice == 0) {
        proc->need_resched = 1;
    }
}
```

**`RR_dequeue` 的关键点：**

```c
assert(!list_empty(&(proc->run_link)));
assert(proc->rq == rq);
list_del_init(&(proc->run_link));
proc->rq = NULL;
assert(rq->proc_num > 0);
rq->proc_num--;
```

`list_del_init` 会把结点恢复为空链表结点，而不是留下指向旧队列的悬空指针；`assert(rq->proc_num > 0)` 防止重复出队导致计数器下溢。这两个细节在测试中会直接暴露：如果 `dequeue` 不恢复空结点，第二次 `enqueue` 的 `list_empty` 断言就失败；如果 `pick_next` 已经删除而 `schedule()` 又删除一次，也会触发下溢或断言。

**为什么 `pick_next` 不删除？** 从 OS 原理看，“选择下一个”是可单独测试的纯查询操作；把删除放在 `schedule()` 中，可以保证“选中但尚未切换”的阶段仍然有一条明确的队列记录。如果 `pick_next` 自己删除，那么 `schedule()` 在调用 `proc_run` 之前若失败、或测试只调用 `pick_next`，队列状态就会改变，职责边界也不清楚。Stride 的 `pick_next` 还需要在选中时更新 `stride`，这进一步说明“更新虚拟步数”和“从队列移除”是两个独立动作。

#### 4.3.4 与 Lab 5 调度实现的对比

| 函数 | Lab 5 的做法 | Lab 6 的做法 | 不做修改的后果 |
|------|--------------|--------------|----------------|
| `wakeup_proc` | 只把状态从 `SLEEPING` 改为 `RUNNABLE`，不主动入队 | 状态改为 `RUNNABLE` 后，若 `proc != current`，调用 `sched_class_enqueue(proc)` | 进程状态是就绪，但不在运行队列中，调度器永远看不见它，表现为“睡眠后醒不来” |
| `schedule` | 遍历全局 `proc_list`，从中找 `RUNNABLE` 进程 | 先入队当前进程，再 `pick_next`，再 `dequeue` 选中的进程，最后 `proc_run` | 如果仍扫描 `proc_list`，就完全绕过了 `run_queue`：时间片、优先级、队列顺序统统失效，`sched_class` 成为摆设 |
| `sched_init` | 没有独立策略初始化 | 选择策略、设置 `rq`、调用 `init` | `sched_class` 和 `rq` 为空，第一次 `wakeup_proc` 或 `schedule` 就会崩溃 |
| `alloc_proc` | 没有调度字段 | 初始化 `rq/run_link/time_slice/lab6_run_pool/stride/priority` | 入队时断言失败，或时间片/步长取到垃圾值 |

**更本质的区别：** Lab 5 的“就绪队列”隐含在 `proc_list` 中，调度器每次都要扫描所有进程；Lab 6 把“哪些进程在等待 CPU”显式建模为 `run_queue`，`enqueue/dequeue` 维护这个集合，`pick_next` 只在这个集合中做选择。这对应操作系统中的**就绪队列抽象**：进程状态是“是否拥有 CPU 资格”，就绪队列是“有资格且等待 CPU 的集合”，两者不能混淆。`wakeup_proc` 负责前者（状态转换），调度类负责后者（入队/出队），`schedule` 负责二者之间的衔接。

#### 4.3.5 迭代过程与问题

| 阶段 | 发现的问题 | 修正 |
|------|------------|------|
| 分析阶段 | 容易把 `pick_next` 写成“选出并删除” | 在 2-1 的规格中明确“只选不删”，并在 `schedule()` 中配对 `dequeue` |
| 实现阶段 | 时间片只判断 `==0`，对 `time_slice > max_time_slice` 的非法值没有重置 | `enqueue` 中补 `|| proc->time_slice > rq->max_time_slice` |
| 实现阶段 | 在 `RR_proc_tick` 中直接调用 `schedule()`，造成中断上下文重入风险 | 改为只递减并设置 `need_resched`，由 `trap()` 的统一返回路径调用 `schedule()` |
| 反复入队 | 当前进程在 `wakeup_proc` 中被重复入队，`proc_num` 虚增 | `wakeup_proc` 只在 `proc != current` 时入队；`RR_enqueue` 用 `list_empty` 和 `proc->rq==NULL` 断言防重复 |
| 测试 | 只运行 `make qemu` 默认输出，误以为 RR 测试已经执行 | 明确 `make qemu` 运行默认用户程序，`make grade` 才通过 `TEST` 注入 RR/Stride 单元测试；RR 单元测试直接调用 `default_sched_class` |

#### 4.3.6 RR 的优缺点与时间片分析

**优点：**

- 实现简单，只需要一个循环队列和 `run_list` 链表操作；
- 对就绪进程公平：每个进程在队首获得一个时间片，不会因为长期等待而饿死（只要它持续处于 `RUNNABLE`）；
- 响应时间可预期：一个进程最多等待“队列中其他进程各运行一个时间片”的时间；
- 抢占式，CPU 密集型进程不会永久占用 CPU，适合分时系统。

**缺点：**

- 不区分优先级：交互式进程和后台 CPU 密集型进程获得相同的时间片；
- 时间片大小敏感：太小会频繁上下文切换，增加调度开销、破坏 cache/TLB 局部性；太大则退化为 FCFS，响应时间变差；
- 对所有进程一视同仁，无法体现“急迫程度”或“权重差异”；
- 队列长度大时，等待时间随进程数线性增长；如果时间片固定，CPU 密集型进程可能长期占用完整个时间片，而 I/O 密集型进程的短 CPU 突发仍要排到队尾；
- 统计公平不等于实际 CPU 时间严格相等：进程可能阻塞、唤醒、退出，实际获得的 CPU 时间取决于运行历史。

**时间片大小的取舍：** 时间片本质上是用“上下文切换开销”换取“响应时间”和“公平性”。当时间片 T 远大于上下文切换开销 C 时，CPU 利用率接近 `T/(T+C)`；T 越小，响应越快，但 C 占比越高。本实验 `MAX_TIME_SLICE = 5`，表示一个进程最多连续获得 5 个时钟 tick；一个 tick 的具体毫秒数由时钟初始化时写入的定时器间隔决定。这个值不是绝对的“最优”，而是 uCore 在模拟环境中平衡切换频率和可观察性的选择。

#### 4.3.7 扩展思考：优先级 RR 与多核

**如何修改提示词，使 RR 支持优先级？**

可以在提示词中增加以下需求，而不是只说“加优先级”：

1. **数据字段**：在 PCB 中增加或复用 `lab6_priority`，明确“数值越大优先级越高”还是相反；给出取值范围和默认值；
2. **入队策略**：按优先级插入有序链表，或者使用多级就绪队列（每个优先级一个队列），同优先级内仍 FIFO；
3. **选择策略**：`pick_next` 选最高优先级队列的队首；空队列返回 NULL；明确“只选不删”；
4. **时间片**：高优先级可获得更大时间片或更多次选中；说明是否按权重分配，避免“高优先级一次跑很久”导致响应变差；
5. **防饥饿**：引入老化（aging）或最低保留份额，防止低优先级长期得不到 CPU；
6. **优先级反转**：如果存在锁资源，考虑优先级继承，而不是简单抢占；
7. **接口与测试**：提供 `set_priority` 系统调用或测试入口，明确越界/非法优先级处理；增加“高优先级先运行”“同优先级 FIFO”“长时间运行低优先级不被饿死”的测试。

“提示词层面”的关键是把上述内容写成可验证的 `[SPECIFICATION]`，例如：“优先级为 `p` 的进程每次入队插入第 `p` 级队列尾部；`pick_next` 返回最高非空队列的队首；若 1000 个 tick 内低优先级一次未运行，则提升其优先级”。否则模型只会给出“按优先级排序链表”的表面实现。

**多核（SMP）需要什么？**

当前 uCore 实验是单核模型：`sched_class` 和 `rq` 是全局唯一定义（`sched.c` 中的 `static struct run_queue __rq;`），`current` 也是全局的；`local_intr_save/restore` 只保证单核上的关中断，不能保护另一个 CPU 并发访问。`sched.h` 第 31～37 行还注释了未来的 `load_balance` 和 `get_proc`，说明多核支持是预留方向，但本实验没有实现。要支持多核，至少需要：

- **每 CPU 数据结构**：每个 CPU 有自己的 `current`、`run_queue`、`sched_class` 实例或至少每 CPU 的私有队列（per-CPU rq），避免全局锁竞争；
- **锁与内存屏障**：运行队列操作需要 spinlock 或其他同步原语，不能只用关中断；需要正确的 memory barrier 保证队列修改对其他 CPU 可见；
- **负载均衡**：周期性地把繁忙 CPU 上的可运行进程迁移到空闲 CPU（`load_balance`），同时考虑 cache 亲和性（CPU affinity），避免“乒乓迁移”；
- **IPI 与重调度**：一个 CPU 唤醒/迁移进程时，用核间中断通知目标 CPU 重新调度；
- **进程状态与迁移**：迁移时必须安全地摘除/插入运行队列，不能与 `schedule()` 并发；需要保证 `proc->rq`、`run_link` 的迁移原子性；
- **CPU 热插拔与电源管理**：CPU 上电/下线时迁移任务、停止本地调度；多核下还需考虑 big.LITTLE、NUMA、频率调节等，但这不是本实验范围。

这部分的 OS 原理是：**调度器的“策略”在单核和多核中可能相同，但“机制”必须处理并发、缓存和负载均衡**。本实验的 `sched_class` 抽象为多核预留了策略接口，但真正实现还需要大量与体系结构相关的机制。

---

### 4.4 功能模块三：Stride Scheduling 调度算法

**负责人：** 2412528-赵甫文

#### 4.4.1 模块功能描述

Stride Scheduling 是一种按权重分配 CPU 的调度算法，核心思想是：每个进程有一个“步长”（stride），优先级越高，步长越小；每次选择当前 `stride` 最小的进程运行，并让它的 `stride` 增加自己的步长。经过足够长的时间，优先级高的进程被选中的次数更多，从而获得更高比例的 CPU。

它和 RR 的区别是：RR 只按“等待先后”轮转，不区分权重；Stride 按“累计虚拟服务量”选择，优先级是权重，而不是“严格抢占”的优先级。低优先级进程不会被永久饿死，只是获得的 CPU 比例更低。

**核心接口：**

```c
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
```

还要修改 `sched_init()`：

```c
sched_class = &stride_sched_class;
```

**与其他模块的交互：**

- `stride_init` 初始化 `rq->lab6_run_pool = NULL` 和 `proc_num=0`；
- `stride_enqueue/dequeue` 通过斜堆 `skew_heap_insert/skew_heap_remove` 操作 `lab6_run_pool`；
- `stride_pick_next` 从堆顶取最小 `stride` 的进程，并累加它的 `stride`；
- `stride_proc_tick` 只处理时间片，不修改 `stride`；
- `lab6_priority` 由 `lab6_set_priority()` 设置，`set_priority` 测试通过系统调用修改它；
- `sched_init()` 必须在 `proc_init()` 之前切换到 Stride，否则系统仍使用 RR。

#### 4.4.2 最终提示词与规格

完整提示词见 `prompt_lab6.md` 第 354～446 行。提示词的 `[PROMPT]` 部分：

```text
任务：在 uCore 工程中实现 Stride Scheduling 调度算法，补全
kern/schedule/default_sched_stride.c 中的 `//lab6 function3 YOUR CODE` 标记处，
并在 sched_init() 中将当前调度类切换为 stride_sched_class。

操作要求：直接修改项目实际文件，保留现有框架与注释；仅在目标位置实现调度算法
及必要的调度类切换，不修改无关模块。允许新增 static 辅助函数（如步长计算），
不得改变对外接口签名。

输出要求：按 [RELY]、[GUARANTEE]、[SPECIFICATION] 完成代码修改与编译验证；
完成后说明修改点及 priority.c 测试下的调度比例观察结果。
```

**`[SPECIFICATION]` 中每个函数的规格：**

| 函数 | 前置条件 | 后置条件 | 边界/要求 |
|------|----------|----------|-----------|
| `proc_stride_comp_f` | `a`、`b` 指向 `proc_struct` 的 `lab6_run_pool` | 返回有符号比较结果，使斜堆按 `lab6_stride` 升序 | 用 `(int32_t)(p->lab6_stride - q->lab6_stride)` 兼容无符号绕回 |
| `stride_init` | `rq` 非空 | `run_list` 初始化，`lab6_run_pool=NULL`，`proc_num=0` | 必须在任何入队前调用 |
| `stride_enqueue` | `rq`、`proc` 非空；`proc` 未入队 | 插入斜堆，`proc->rq=rq`，`proc_num++`，非法时间片重置 | `priority==0` 时按最小优先级处理，不能除零 |
| `stride_dequeue` | `proc` 已在 `rq` 中 | 从斜堆移除，`proc->rq=NULL`，`proc_num--` | 计数不能下溢 |
| `stride_pick_next` | `rq` 非空 | 空堆返回 NULL；否则返回 `stride` 最小者，并按 `BIG_STRIDE/priority` 更新 `stride` | 注意溢出和零优先级保护 |
| `stride_proc_tick` | `rq`、`proc` 非空 | `time_slice--`；`<=0` 时 `need_resched=1` | 不直接切换 |
| `sched_init` | 调度器初始化阶段 | `sched_class=&stride_sched_class` | 系统运行 Stride；`priority.c` 的比例与优先级大致一致 |

**提示词中需要特别说明“不是这样”的点：**

- `pick_next` 必须更新被选中进程的 `stride`，但**不能**把进程从堆中删除；删除仍由 `dequeue` 完成；
- `stride` 的初值由 `alloc_proc` 设为 0，`enqueue` 不再重置 `stride`；
- `priority` 为 0 时必须钳位，不能直接 `BIG_STRIDE / 0`；
- 不能用普通 `<` 直接比较 `uint32_t stride`；必须使用有符号差值或等价的绕回安全比较；
- 步长计算要处理 `priority > BIG_STRIDE` 导致整除为 0 的情况（本实现钳位为 1）。

#### 4.4.3 实现细节

**比较函数与步长：**

```c
static int
proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *proc_a = le2proc(a, lab6_run_pool);
    struct proc_struct *proc_b = le2proc(b, lab6_run_pool);
    int32_t diff = (int32_t)(proc_a->lab6_stride - proc_b->lab6_stride);

    if (diff < 0) return -1;
    return diff > 0 ? 1 : 0;
}

static uint32_t
stride_step(uint32_t priority)
{
    uint32_t step;

    if (priority == 0) {
        priority = 1;
    }
    step = BIG_STRIDE / priority;
    return step == 0 ? 1 : step;
}
```

**初始化与入队/出队：**

```c
static void
stride_init(struct run_queue *rq)
{
    assert(rq != NULL);
    list_init(&(rq->run_list));
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
}

static void
stride_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(rq != NULL && proc != NULL);
    assert(proc->rq == NULL);

    if (proc->time_slice <= 0) {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &(proc->lab6_run_pool),
                                         proc_stride_comp_f);
    rq->proc_num++;
}

static void
stride_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(rq != NULL && proc != NULL);
    assert(proc->rq == rq && rq->proc_num > 0);

    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &(proc->lab6_run_pool),
                                         proc_stride_comp_f);
    proc->rq = NULL;
    rq->proc_num--;
}
```

**选择与时钟节拍：**

```c
static struct proc_struct *
stride_pick_next(struct run_queue *rq)
{
    struct proc_struct *proc;

    assert(rq != NULL);
    if (rq->lab6_run_pool == NULL) {
        return NULL;
    }
    proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    proc->lab6_stride += stride_step(proc->lab6_priority);
    return proc;
}

static void
stride_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    assert(rq != NULL && proc != NULL);
    proc->time_slice--;
    if (proc->time_slice <= 0) {
        proc->need_resched = 1;
    }
}
```

**为什么用斜堆？** 斜堆是一种自调整的二叉堆，`skew_heap_insert` 和 `skew_heap_remove` 通过合并操作维护堆序，均摊时间复杂度为 `O(log n)`。在“每次选最小、再更新其 stride”的模式下，使用堆比每次线性扫描 `run_list` 更符合调度器对性能的要求；同时 `lab6_run_pool` 直接嵌入 PCB，不需要额外分配结点，体现了“数据结构与 PCB 结合”的内核设计方式。相比之下，RR 的 `run_list` 是循环链表，`O(1)` 入队/出队，但只能表达 FIFO，不能按 stride 排序。

**关于 `stride_init` 不设置 `max_time_slice`：** 按框架约定，`sched_init()` 在调用 `init` 之前已经设置 `rq->max_time_slice = MAX_TIME_SLICE`，策略的 `init` 只初始化自己的私有字段。`tools/test_lab6.c` 直接调用 `stride_sched_class.init(&test_rq)` 时只检查 `proc_num` 和 `lab6_run_pool`，没有检查时间片上限，因此测试里 `memset` 后的 `max_time_slice=0` 不影响这些断言；但在真实运行路径中，必须先经过 `sched_init()`。这是“框架初始化”和“策略初始化”的职责划分，不能在策略的 `init` 里重复依赖一个未保证已设置的字段。

**关于 `stride_enqueue` 的时间片检查：** 当前实现判断 `proc->time_slice <= 0`，而 RR 的判断是 `==0 || > max`。在正常调度路径中，Stride 的时间片来自 `max_time_slice`，每次 `proc_tick` 只减一，不会出现 `> max` 的合法情况，因此该差异不影响正常运行。如果按最严格的规格，应该在 `stride_enqueue` 中补上 `|| proc->time_slice > rq->max_time_slice`，这样即使外部把时间片改大也能恢复。这一点在“问题与改进”中保留。

#### 4.4.4 Stride 的正确性分析

**（1）为什么按 stride 最小选择能按比例分配 CPU？**

设进程 `i` 的优先级为 `p_i`，步长为 `P_i = BIG_STRIDE / p_i`（忽略整数取整）。每次进程 `i` 被选中运行一个时间片，它的 `stride` 增加 `P_i`。调度器总是选择当前 `stride` 最小的进程。

把所有可运行进程的 `stride` 看成一条“虚拟时间轴”上的位置：每运行一次，就把该进程的位置向右推 `P_i`。这等价于让每个进程的虚拟完成时间以 `P_i` 为步长前进，总是服务虚拟时间最小的进程。由于 `P_i` 与 `p_i` 成反比，优先级越高的进程每次前进得越少，因而在相同虚拟时间区间内被选中的次数越多。

更形式化地，设在一段所有进程都持续可运行的时间内，进程 `i` 被选中 `n_i` 次，虚拟时间推进为 `n_i P_i`。算法保持所有可运行进程的 `stride` 落在一个宽度不超过 `max_i P_i` 的区间内（每次把最小值加上一个不超过 `P_max` 的步长，其他值不变）。因此任意两个进程的虚拟时间差有界，`n_i P_i` 与 `n_j P_j` 的差有界，所以长期来看：

```text
n_i / n_j  →  (1/P_i) / (1/P_j)  =  p_i / p_j
```

即进程被选中的次数（进而 CPU 时间）与优先级成正比。**注意这是长期比例，不是每个时间片都严格按比例**；短时间内会受到取整、初始 stride 和进程阻塞/唤醒的影响。

**（2）为什么用 `BIG_STRIDE = 0x7FFFFFFF`？**

`lab6_stride` 是 `uint32_t`，会无符号回绕。如果直接写 `if (a->stride < b->stride)`，当 `a` 接近 `UINT32_MAX`、`b` 很小（刚回绕）时，会错误地认为 `a` 更小。Stride 的比较需要的是“模 `2^32` 意义下的有符号差”，所以用：

```c
int32_t diff = (int32_t)(proc_a->lab6_stride - proc_b->lab6_stride);
```

只要两个 stride 的差不超过 `INT32_MAX`，转成 `int32_t` 后符号就是正确的。`BIG_STRIDE = 0x7FFFFFFF` 保证单次增加的步长不超过 `INT32_MAX`，因此任意两个 stride 的差也不会超过 `INT32_MAX`，不会出现“差为 `0x80000000`，转成 `int32_t` 变成负数”的歧义。反过来，如果用 `INT32_MAX` 作为 `BIG_STRIDE`，也要保证 `BIG_STRIDE / priority <= INT32_MAX`；这里的定义 `0x7FFFFFFFU` 与 `INT32_MAX` 一致。

**（3）优先级为 0 和步长为 0 的处理：**

- `priority == 0`：`stride_step` 将其钳位为 1，避免除零；`alloc_proc` 初值也设为 1，双保险；
- `priority` 过大：`BIG_STRIDE / priority` 可能整除为 0，若不处理，进程的 stride 永远不增加，会一直占据 CPU，因此 `step == 0 ? 1 : step` 保证步长至少为 1；
- `priority` 取负？`lab6_priority` 是 `uint32_t`，系统调用设置时需要注意范围；本实验的 `set_priority` 测试使用 1～6 的正值，不会出现负数。提示词要求明确“优先级为 0 的最小处理”，但没有要求支持负数；若扩展接口，应在系统调用层校验。

**（4）时间片与 stride 的关系：**

Stride 负责“选中谁”，时间片负责“选中后连续运行多久”。本实验中每个被选中的进程运行 `MAX_TIME_SLICE` 个 tick，然后 `stride_proc_tick` 设置 `need_resched`；由于每次选中只增加一次 `stride`，一个时间片对应一次“服务次数”。若时间片固定，选中次数比例就是 CPU 时间比例。如果将来让不同优先级使用不同时间片，那么“选中次数比例”与“CPU 时间比例”就不再相同，此时应把 `stride` 的增量与实际运行时间挂钩，或者把时间片权重纳入步长；这是 Stride 实现中需要注意的设计点。

**（5）与“严格优先级调度”的区别：**

严格优先级调度（priority scheduling）每次总选最高优先级就绪进程，低优先级进可能饥饿；Stride 中低优先级进程仍然会运行，只是频率低，因为它每次运行后 `stride` 增加得更多（`BIG/priority` 更大），会更快地变成“较大者”而让出 CPU。它更接近于**比例公平（proportional share）**，与 Linux CFS 的 `vruntime` 思想有相似之处：都是维护一个虚拟时间量，选最小者，并通过权重控制增长速度；但 CFS 用红黑树和更精细的权重映射，Stride 用斜堆和线性步长，二者不是同一种算法。

#### 4.4.5 迭代过程与问题

| 阶段 | 发现的问题 | 修正 |
|------|------------|------|
| 初版提示词 | 只提到 `run_queue` 中的 `lab6_run_pool`，并列出不存在的 `lab6_run_pool_size` 字段 | 在 `[RELY]` 中明确“以本仓库实际声明为准”，核对 `sched.h` 后只使用 `run_list`、`proc_num`、`max_time_slice`、`lab6_run_pool`；把不存在的字段从依赖中删除 |
| 初版实现 | 直接用无符号 `<` 比较 `lab6_stride`，在回绕时顺序错误 | 改为 `(int32_t)(a-b)`；用 `BIG_STRIDE=0x7FFFFFFF` 保证差值在 `INT32_MAX` 内 |
| 初版实现 | 未处理 `priority==0` 和 `BIG_STRIDE/priority==0` | 增加 `stride_step`：0 钳位为 1，整除为 0 时取 1 |
| 初版提示词 | 只要求实现 `default_sched_stride.c`，没有明确要求修改 `sched_init()` | 在 `[GUARANTEE]` 中增加“必须修改 `sched_init()` 指向 `&stride_sched_class`”；否则运行时仍用 RR，`priority.c` 的比例永远不会出现 |
| 初版实现 | 把 `pick_next` 写成“取出并更新 stride”，又调用 `skew_heap_remove`，导致 `schedule()` 再次 `dequeue` 时重复删除 | 明确 `pick_next` 只更新 stride、不删除；删除交给 `dequeue` |
| 测试 | `make qemu` 默认运行 `priority` 时，若 WSL 副本没有同步，可能看到旧的 `hello` 输出 | 明确“运行输出必须对应正在运行的代码副本”；测试前重新同步工作区，不能用旧输出代替当前源码的验证 |

**关于提示词里的 `lab6_run_pool_size`：** 这是一个典型的“模型凭经验补字段”风险：真实 `struct run_queue` 只有 `run_list`、`proc_num`、`max_time_slice`、`lab6_run_pool`，没有 `lab6_run_pool_size`。在 `[RELY]` 中加入“以本仓库实际声明为准”并核对 `sched.h` 后，提示词不再依赖虚构字段。这个问题的教训是：**结构体字段必须从仓库原文抄给模型，不能只给概念描述**。

**关于 `YOUR CODE` 标记：** 模块二的标记已按提示词替换为 `2413498`；模块三文件中仍保留 `//lab6 function3 YOUR CODE` 文本。它不影响编译和运行（只是注释），但如果是提交规范要求，需要把 `YOUR CODE` 替换成负责人编号。建议提交前统一清理。

#### 4.4.6 与操作系统原理的对应

- **比例公平（proportional share）**：Stride 用步长与优先级成反比，把“选最小虚拟时间”转化为“按权重分配 CPU”。这是操作系统调度中“公平性”的一种可度量化实现，区别于 RR 的“机会均等”。
- **虚拟时间与权重**：`lab6_stride` 可看作进程的虚拟服务时间；优先级是权重。CFS、WFQ、公平队列调度都使用类似的虚拟时间思想。
- **优先队列与数据结构**：斜堆让 `pick_next` 在 `O(log n)` 均摊时间内找到最小 stride；调度器的性能不仅取决于策略，也取决于就绪队列的实现。
- **模运算溢出**：内核中的计数器经常无符号回绕；比较“先后”时必须使用有符号差值或“时间序列比较”技巧，否则会出现明明新值更大却判断为更小的错误。这是 Stride 实现中最容易被忽略的边界。
- **防饥饿**：Stride 不保证绝对优先级，但长期按比例服务，低优先级不会完全饿死；相比之下，严格优先级调度需要 aging/优先级继承来防饥饿。这体现了“公平”与“优先级”之间的折中。
- **系统调用与策略接口**：`set_priority` 测试通过系统调用修改 `lab6_priority`，说明调度策略需要用户态可配置接口；接口层应做范围校验，不能把非法值直接交给内核除法。

---

## 五、测试与验证

### 5.1 测试层次与各练习的验收规格

本实验的验证分为三层，不能互相替代：

| 层次 | 入口 | 检查对象 | 通过标准 |
|------|------|----------|----------|
| 编译 | `make`（WSL2） | 整个内核、用户程序、调度类文件 | 无编译错误；仅有不阻断链接的警告 |
| 调度类单元测试 | `make grade` 中注入的 `tools/test_lab6.c` | RR/Stride 的名称、五个回调、队列状态、时间片与 `need_resched` | `[Test RR Scheduler] PASS`、`[Test Stride Scheduler] PASS` |
| 系统集成测试 | `make qemu` / `make run-priority` | 用户程序 `priority`、时钟中断、上下文切换、`set_priority` 与调度结果 | 出现 `kernel_execve ... priority`、`main: fork ok`、`sched result:` 等正常输出；无 `user panic`；`all user-mode processes have quit.` 与 `init check memory pass.` |

本实验中真正使用过的提示词及 `[PROMPT]/[RELY]/[GUARANTEE]/[SPECIFICATION]` 原文见 `temp/prompt_lab6.md`，正文的 4.1.2、4.3.2、4.4.2 也保留了最终版本和迭代说明。

---

## 六、实验总结

### 6.1 主要收获

1. **机制与策略分离。** `schedule()` 只负责“当前进程是否可运行、选谁、何时切换”的通用流程，RR/Stride 通过 `sched_class` 的五个函数指针接入。这样新增算法不改公共调度代码，也让单元测试可以直接调用策略函数。
2. **调度的时机比算法更重要。** 时间片递减本身不切换，只有设置 `need_resched`，并由 `trap()` 在返回用户态前调用 `schedule()`，才真正进入上下文切换。理解了“时钟中断 → 时间片 → 调度标记 → 调度点”的链路，才能解释为什么有时输出顺序与直觉不同。
3. **`pick_next` 只选，`dequeue` 才删。** 这个职责边界既让 `test_lab6.c` 能单独测试“选中谁”，也避免了 `schedule()` 中重复删除。Stride 在 `pick_next` 中更新 `stride`，但不改变“仍在队列中”的事实，正好说明了“更新状态”和“移除元素”是两件事。
4. **优先级比例公平的量化。** Stride 用 `BIG_STRIDE / priority` 作为虚拟时间步长，让高优先级进程每次前进更少，从而在长期获得更多调度次数；RR 的“机会均等”和 Stride 的“按权重分配”是两种不同的公平观。
5. **边界条件决定实现质量。** `priority==0`、步长整除为 0、`uint32_t` 回绕、空队列、重复入队、计数下溢、时间片非法值等，都不是“正常路径”能覆盖的；它们需要在提示词规格和测试中显式出现。
6. **提示词要落到仓库事实。** 最初提示词中曾出现不存在的 `lab6_run_pool_size` 字段，模型会按照概念“补”结构体；把真实头文件中的字段抄进 `[RELY]`，并加上“以本仓库实际声明为准”，比反复描述算法更有效。
7. **测试输出必须绑定源码版本。** `hello` 与 `priority` 的错位说明“命令执行成功”不等于“当前代码通过”。先同步，再编译，再截图，是实验记录可信的前提。

### 6.2 遇到的问题与解决过程汇总

| 问题 | 根因或现象 | 解决方法 |
|------|------------|----------|
| `alloc_proc` 的标记在函数声明附近 | `proc` 只在函数体内可见，不能在声明处初始化 | 保留标记并替换编号，把字段初始化放进 `alloc_proc()` 函数体原有 `list_init(&proc->hash_link)` 之后 |
| `interrupt_handler` 出现两个可插入位置 | 前序实验已有定时器代码，Lab 6 只应改 `IRQ_S_TIMER` 分支 | 保留其他 `case`，只把定时器分支的 `need_resched` 直接赋值改为 `sched_class_proc_tick(current)`，并处理 `current==NULL` |
| 提示词提到 `lab6_run_pool_size` | 生成模型按经验“补字段”，但真实 `struct run_queue` 没有该字段 | 在 `[RELY]` 中给出真实结构体并注明“以本仓库实际声明为准”，删除虚构字段 |
| Stride 用无符号 `<` 比较 | `lab6_stride` 回绕后大小关系错误 | 改用 `int32_t diff = (int32_t)(a->lab6_stride - b->lab6_stride)`，并用 `BIG_STRIDE=0x7FFFFFFF` 限制差值 |
| `priority==0` 或 `BIG_STRIDE/priority==0` | 除零或步长为 0，进程永远不被“推远” | 增加 `stride_step()`：优先级 0 钳位为 1，步长为 0 时取 1 |
| `pick_next` 内删除进程 | `schedule()` 还会再次 `dequeue`，导致重复删除或计数下溢 | `pick_next` 只更新 stride / 返回指针，删除统一交给 `dequeue` |
| 忘记切换 `sched_init()` | 代码实现的是 Stride，但系统仍使用 RR | 在 `sched_init()` 中把 `sched_class` 指向 `&stride_sched_class` |


这些问题可以归纳为三类：

1. **代码位置的 bug**：标记在函数外、同一文件有多个可替换位置；
2. **规格理解的 bug**：`pick_next` 是否删除、是否必须改 `sched_init()`、优先级 0 的处理；
3. **验证环境的 bug**：WSL 副本与工作区不同步、`make qemu` 与 `make grade` 的测试入口混淆。

第三类最容易被忽略，因为它会让人误以为“算法改错了”，实际上只是运行了旧二进制。

### 6.3 对提示词和大模型使用的反思

- **提示词是契约，不是“许愿”。** `[RELY]` 负责给模型提供真实的类型、字段、宏和已有代码；`[GUARANTEE]` 限定它能改哪些文件、必须保留哪些接口；`[SPECIFICATION]` 把前置条件、后置条件和边界情况写成可检查的条款。三部分缺少任何一部分，模型就可能在“看起来合理”的地方自由发挥。
- **先让模型分析，再让它实现。** 例如 RR 的提示词 2-1 先要求列出五个回调的调用点、队首/队尾语义和 `need_resched` 时机，确认理解后再写代码。这样比直接生成代码更容易发现“`pick_next` 是否出队”这种关键分歧。
- **对模型声称的字段和接口要回查仓库。** `lab6_run_pool_size` 是典型例子：模型会按照常见的“堆大小”概念补字段，但当前 `run_queue` 只维护 `proc_num`。让模型先抄真实声明，再写代码，能减少编译错误和运行时越界。


### 6.4 代码中未覆盖或需要继续学习的操作系统原理

本实验只实现了单核、基于时钟中断的 RR/Stride 调度，以下内容没有在代码中完整展开：

1. **多核调度（SMP）**：真实多核系统需要 per-CPU runqueue、负载均衡、CPU 亲和性、跨 CPU 唤醒、核间中断和锁保护。本实验的 `sched_class` 是全局单例，`run_queue` 也只有一份，无法直接扩展到多核。
2. **实时调度**：Rate-Monotonic、Earliest Deadline First、截止时间保证、可调度性分析；本实验的 Stride 是比例公平，不提供硬实时保证。
3. **优先级反转与优先级继承**：当低优先级进程持有高优先级进程需要的锁时，可能发生优先级反转；本实验没有锁，也没有优先级继承协议。
4. **更复杂的公平调度器**：Linux CFS 使用红黑树和 `vruntime`，MLFQ 使用多级队列和反馈，O(1) 调度器使用位图和活动/过期队列；本实验只实现了斜堆 Stride 和链表 RR，未覆盖这些工程优化。
5. **内核态抢占**：本实验主要依赖 `trap` 返回用户态时的调度点，内核线程不是任意指令处都可抢占；完整内核抢占需要抢占计数、锁和中断关闭/恢复等机制。
6. **上下文切换的完整细节**：`switch_to()` 保存/恢复哪些通用寄存器、内核栈如何切换、`satp`/页表切换后的 TLB 刷新、ASID、浮点/向量状态等，本实验主要使用已有 `switch.S`，没有展开硬件细节。
7. **调度统计与公平性度量**：如何衡量响应时间、周转时间、吞吐量、等待时间、饥饿和公平性，如何做负载均衡、CPU 时间隔离（cgroup）和能耗感知调度。
8. **睡眠/唤醒的完整状态机**：`do_sleep`、`do_wait`、信号、超时、唤醒后重新入队等与调度器交互的路径，本实验主要通过 `priority` 和 `wakeup_proc` 观察，未覆盖全部异常路径。
9. **测试覆盖的局限**：`test_lab6.c` 是接口级单元测试，不能验证长时间运行的比例误差、极端优先级、多进程饥饿、嵌套中断和并发竞争；需要更多压力测试和运行时观测。

### 6.5 后续改进

1. **先完成可复现的测试闭环**：在 WSL2 中同步当前源码，执行 `make clean && make`、`make qemu`、`make grade`，补齐第五章截图；如果 `priority` 输出与手册示例不一致，先确认是当前 `priority.c` 的正常行为还是调度比例异常。
2. **清理提交标记**：把 `default_sched_stride.c` 的 `YOUR CODE` 替换为负责人编号；检查所有 `//lab6` 标记是否都已处理。
3. **补强边界检查**：在 `stride_enqueue` 中补充 `time_slice > rq->max_time_slice` 的重置条件，使 Stride 与 RR 的时间片策略一致；同时保持 `stride_step` 对 0 优先级和 0 步长的保护。
4. **扩充测试**：为 RR 增加多进程 FIFO、重复入队、非法时间片、计数下溢测试；为 Stride 增加优先级 0、极大优先级、stride 回绕、空堆、连续 `pick_next` 不删除等测试。
5. **对比实验**：在同一 `priority` 输入下分别运行 RR 和 Stride，记录各子进程 `acc` 与调度次数，验证“RR 近似均匀、Stride 按优先级比例”的差异；这也是本实验最有说服力的运行时证据。
6. **进一步阅读**：将本实验的 Stride 与 Linux CFS 的 `vruntime`、WFQ 的虚拟时间、MLFQ 的多级反馈进行对比，理解“比例公平”和“响应性”之间的工程折中。

---



