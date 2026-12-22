#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2413498

/*
 * Round-Robin scheduler.
 *
 * The runnable processes are linked in rq->run_list. New processes are
 * appended at the tail and pick_next always selects the head, therefore a
 * process whose time slice expires is put behind all processes that were
 * already waiting. This is exactly the FIFO rotation required by RR.
 */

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
    /* A process may occur in at most one run queue. */
    assert(list_empty(&(proc->run_link)));
    assert(proc->rq == NULL);

    /* Insert immediately before the sentinel, i.e. at the queue tail. */
    list_add_before(&(rq->run_list), &(proc->run_link));

    /* A newly runnable process receives one legal, complete time slice. */
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

static void
RR_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(!list_empty(&(proc->run_link)));
    assert(proc->rq == rq);

    list_del_init(&(proc->run_link));
    proc->rq = NULL;
    assert(rq->proc_num > 0);
    rq->proc_num--;
}

static struct proc_struct *
RR_pick_next(struct run_queue *rq)
{
    if (list_empty(&(rq->run_list)))
    {
        return NULL;
    }
    /* The first entry after the sentinel is the oldest waiting process. */
    list_entry_t *le = list_next(&(rq->run_list));
    return le2proc(le, run_link);
}

static void
RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice == 0)
    {
        proc->need_resched = 1;
    }
}

struct sched_class default_sched_class = {
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};
