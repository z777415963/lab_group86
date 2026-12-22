#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>
#include <stdio.h>

//lab6 function3 YOUR CODE
// Keep the stride difference within the signed range so subtraction can be
// compared correctly across uint32_t wraparound.
#ifndef BIG_STRIDE
#define BIG_STRIDE 0x7FFFFFFFU
#endif

static int
proc_stride_comp_f(void *a, void *b)
{
    struct proc_struct *proc_a = le2proc(a, lab6_run_pool);
    struct proc_struct *proc_b = le2proc(b, lab6_run_pool);
    int32_t diff = (int32_t)(proc_a->lab6_stride - proc_b->lab6_stride);

    if (diff < 0)
    {
        return -1;
    }
    return diff > 0 ? 1 : 0;
}

static uint32_t
stride_step(uint32_t priority)
{
    uint32_t step;

    if (priority == 0)
    {
        priority = 1;
    }
    step = BIG_STRIDE / priority;
    return step == 0 ? 1 : step;
}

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

    if (proc->time_slice <= 0)
    {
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

static struct proc_struct *
stride_pick_next(struct run_queue *rq)
{
    struct proc_struct *proc;

    assert(rq != NULL);
    if (rq->lab6_run_pool == NULL)
    {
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
    if (proc->time_slice <= 0)
    {
        proc->need_resched = 1;
    }
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
