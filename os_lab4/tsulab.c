#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/random.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#define PROC_NAME "tsulab"
#define WQ_NAME "tsulab_queue"
#define WORK_COUNT 5U
#define MAX_ACTIVE 2U

enum work_state {
	ST_QUEUED,
	ST_RUNNING,
	ST_DONE,
	ST_CANCELLED,
};

struct lab_work {
	struct work_struct work;
	struct list_head list;
	unsigned int id;
	unsigned int stages;
	unsigned int done_stages;
	unsigned int delay_ms;
	enum work_state state;
};

static struct workqueue_struct *tsulab_wq;
static struct proc_dir_entry *tsulab_proc;
static LIST_HEAD(works_list);
static DEFINE_MUTEX(works_lock);
static atomic_t stopping = ATOMIC_INIT(0);

static const char *state_name(enum work_state st)
{
	switch (st) {
	case ST_QUEUED:    return "queued";
	case ST_RUNNING:   return "running";
	case ST_DONE:      return "completed";
	case ST_CANCELLED: return "cancelled";
	default:           return "unknown";
	}
}

static void lab_work_handler(struct work_struct *work)
{
	struct lab_work *w = container_of(work, struct lab_work, work);
	unsigned int s;

	mutex_lock(&works_lock);
	if (atomic_read(&stopping)) {
		w->state = ST_CANCELLED;
		mutex_unlock(&works_lock);
		pr_info("work %u cancelled before start\n", w->id);
		return;
	}
	w->state = ST_RUNNING;
	mutex_unlock(&works_lock);

	pr_info("work %u started: stages=%u delay=%ums\n",
		w->id, w->stages, w->delay_ms);

	for (s = 1; s <= w->stages; ++s) {
		if (atomic_read(&stopping)) {
			mutex_lock(&works_lock);
			w->state = ST_CANCELLED;
			pr_info("work %u cancelled (%u/%u stages done)\n",
				w->id, w->done_stages, w->stages);
			mutex_unlock(&works_lock);
			return;
		}

		pr_info("work %u: stage %u/%u\n", w->id, s, w->stages);
		msleep(w->delay_ms);

		mutex_lock(&works_lock);
		w->done_stages = s;
		mutex_unlock(&works_lock);
	}

	mutex_lock(&works_lock);
	w->state = (w->done_stages == w->stages) ? ST_DONE : ST_CANCELLED;
	pr_info("work %u %s (%u/%u stages)\n",
		w->id, state_name(w->state), w->done_stages, w->stages);
	mutex_unlock(&works_lock);
}

static int tsulab_show(struct seq_file *m, void *v)
{
	struct lab_work *w;

	mutex_lock(&works_lock);
	seq_printf(m, "queue=%s max_active=%u stopping=%d\n",
		   WQ_NAME, MAX_ACTIVE, atomic_read(&stopping));
	list_for_each_entry(w, &works_list, list) {
		seq_printf(m, "id=%u state=%s progress=%u/%u delay=%ums\n",
			   w->id, state_name(w->state), w->done_stages,
			   w->stages, w->delay_ms);
	}
	mutex_unlock(&works_lock);
	return 0;
}

static void free_all_works(bool log_summary)
{
	struct lab_work *w, *tmp;
	unsigned int total = 0, done = 0, cancelled = 0;

	mutex_lock(&works_lock);
	list_for_each_entry_safe(w, tmp, &works_list, list) {
		++total;
		if (w->state == ST_DONE)
			++done;
		else
			++cancelled;
		list_del(&w->list);
		kfree(w);
	}
	mutex_unlock(&works_lock);

	if (log_summary)
		pr_info("unloaded: total=%u, completed=%u, cancelled=%u\n",
			total, done, cancelled);
}

static void teardown_resources(bool log_summary)
{
	atomic_set(&stopping, 1);

	if (tsulab_proc) {
		proc_remove(tsulab_proc);
		tsulab_proc = NULL;
	}

	if (tsulab_wq) {
		flush_workqueue(tsulab_wq);
		free_all_works(log_summary);
		destroy_workqueue(tsulab_wq);
		tsulab_wq = NULL;
	}
}

static int __init tsulab_init(void)
{
	unsigned int i;

	tsulab_wq = alloc_workqueue(WQ_NAME, WQ_UNBOUND, MAX_ACTIVE);
	if (!tsulab_wq)
		return -ENOMEM;

	tsulab_proc = proc_create_single(PROC_NAME, 0444, NULL, tsulab_show);
	if (!tsulab_proc) {
		destroy_workqueue(tsulab_wq);
		tsulab_wq = NULL;
		return -ENOMEM;
	}

	for (i = 0; i < WORK_COUNT; ++i) {
		struct lab_work *w = kzalloc(sizeof(*w), GFP_KERNEL);

		if (!w) {
			teardown_resources(false);
			return -ENOMEM;
		}

		w->id = i + 1;
		w->stages = get_random_u32_inclusive(2, 5);
		w->delay_ms = get_random_u32_inclusive(1000, 2000);
		w->state = ST_QUEUED;
		INIT_WORK(&w->work, lab_work_handler);

		mutex_lock(&works_lock);
		list_add_tail(&w->list, &works_list);
		mutex_unlock(&works_lock);

		if (!queue_work(tsulab_wq, &w->work)) {
			teardown_resources(false);
			return -EIO;
		}
	}

	pr_info("loaded with %u works (berserk /proc/%s enabled)\n",
		WORK_COUNT, PROC_NAME);
	return 0;
}

static void __exit tsulab_exit(void)
{
	teardown_resources(true);
	pr_info("unloaded: workqueue destroyed and all resources freed\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Aleksandr Prikul, group 932404");
MODULE_DESCRIPTION("TSU OS lab 4: workqueue with long staged works and /proc/tsulab status");