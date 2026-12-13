#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/printk.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/time.h>
#include <linux/timekeeping.h>
#include <linux/version.h>

#define TOMSK_UTC_OFFSET (7 * 3600)

static struct proc_dir_entry *proc_file;
static time64_t session_start;

static ssize_t procfile_read(struct file *file, char __user *buffer,
			     size_t buffer_length, loff_t *offset)
{
	char message[128];
	time64_t left = session_start - ktime_get_real_seconds();
	size_t length, chunk;

	if (left < 0)
		left = 0;

	length = scnprintf(message, sizeof(message),
			   "seconds_left: %lld\ndays_left: %lld\n",
			   (long long)left, (long long)(left / 86400));

	if (*offset >= (loff_t)length)
		return 0;
	chunk = length - (size_t)*offset;
	if (buffer_length > chunk)
		buffer_length = chunk;
	if (copy_to_user(buffer, message + *offset, buffer_length))
		return -EFAULT;

	*offset += buffer_length;
	return buffer_length;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 6, 0)
static const struct proc_ops proc_file_ops = {
	.proc_read = procfile_read,
};
#else
static const struct file_operations proc_file_ops = {
	.read = procfile_read,
};
#endif

static int __init tsulab_init(void)
{
	session_start = mktime64(2027, 1, 11, 0, 0, 0) - TOMSK_UTC_OFFSET;

	proc_file = proc_create("tsulab", 0444, NULL, &proc_file_ops);
	if (!proc_file)
		return -ENOMEM;

	pr_info("Welcome to the Tomsk State University\n");
	return 0;
}

static void __exit tsulab_exit(void)
{
	proc_remove(proc_file);
	pr_info("Tomsk State University forever!\n");
}

module_init(tsulab_init);
module_exit(tsulab_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Creates /proc/tsulab with seconds left until the session");