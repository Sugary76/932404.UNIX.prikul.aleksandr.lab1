#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/highmem.h>
#include <linux/module.h>
#include <linux/version.h>

#define DRV_NAME "zero_dev"

static unsigned int size_mb = 64;
module_param(size_mb, uint, 0444);
MODULE_PARM_DESC(size_mb, "Capacity in MiB (default: 64)");

static struct {
	int major;
	sector_t sectors;
	bool major_ready;
	bool tag_set_ready;
	bool disk_added;
	struct blk_mq_tag_set tag_set;
	struct gendisk *disk;
} zdev;

static blk_status_t zero_queue_rq(struct blk_mq_hw_ctx *hctx,
				  const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct req_iterator iter;
	struct bio_vec bvec;
	sector_t pos = blk_rq_pos(rq);
	sector_t len = blk_rq_sectors(rq);
	blk_status_t st = BLK_STS_OK;

	(void)hctx;
	blk_mq_start_request(rq);

	if (blk_rq_is_passthrough(rq) || rq_data_dir(rq) != READ) {
		st = BLK_STS_NOTSUPP;
		goto done;
	}
	if (pos >= zdev.sectors || len > zdev.sectors - pos) {
		st = BLK_STS_IOERR;
		goto done;
	}

	rq_for_each_segment(bvec, rq, iter) {
		void *p = bvec_kmap_local(&bvec);

		memset(p, 0, bvec.bv_len);
		kunmap_local(p);
	}

done:
	blk_mq_end_request(rq, st);
	return BLK_STS_OK;
}

static const struct blk_mq_ops zdev_mq_ops = {
	.queue_rq = zero_queue_rq,
};

static const struct block_device_operations zdev_fops = {
	.owner = THIS_MODULE,
};

static void zero_dev_cleanup(void)
{
	if (zdev.disk_added) {
		del_gendisk(zdev.disk);
		zdev.disk_added = false;
	}
	if (zdev.disk && !IS_ERR(zdev.disk)) {
		put_disk(zdev.disk);
		zdev.disk = NULL;
	}
	if (zdev.tag_set_ready) {
		blk_mq_free_tag_set(&zdev.tag_set);
		zdev.tag_set_ready = false;
	}
	if (zdev.major_ready) {
		unregister_blkdev(zdev.major, DRV_NAME);
		zdev.major_ready = false;
		zdev.major = 0;
	}
}

static void __exit zero_dev_exit(void)
{
	zero_dev_cleanup();
}

static int __init zero_dev_init(void)
{
	int err;

	if (!size_mb || size_mb > (U64_MAX / SZ_1M))
		return -EINVAL;

	err = register_blkdev(0, DRV_NAME);
	if (err < 0)
		return err;
	zdev.major = err;
	zdev.major_ready = true;
	zdev.sectors = (sector_t)size_mb * (SZ_1M / SECTOR_SIZE);

	zdev.tag_set = (struct blk_mq_tag_set){
		.ops = &zdev_mq_ops,
		.nr_hw_queues = 1,
		.queue_depth = 128,
		.numa_node = NUMA_NO_NODE,
	};
	err = blk_mq_alloc_tag_set(&zdev.tag_set);
	if (err)
		goto fail;
	zdev.tag_set_ready = true;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 9, 0)
	{
		struct queue_limits lim = {
			.logical_block_size = SECTOR_SIZE,
			.physical_block_size = SECTOR_SIZE,
		};
		zdev.disk = blk_mq_alloc_disk(&zdev.tag_set, &lim, &zdev);
	}
#else
	zdev.disk = blk_mq_alloc_disk(&zdev.tag_set, &zdev);
	if (!IS_ERR(zdev.disk))
		blk_queue_logical_block_size(zdev.disk->queue, SECTOR_SIZE);
#endif
	if (IS_ERR(zdev.disk)) {
		err = PTR_ERR(zdev.disk);
		zdev.disk = NULL;
		goto fail;
	}

	zdev.disk->major = zdev.major;
	zdev.disk->first_minor = 0;
	zdev.disk->minors = 1;
	zdev.disk->flags |= GENHD_FL_NO_PART;
	zdev.disk->fops = &zdev_fops;
	snprintf(zdev.disk->disk_name, DISK_NAME_LEN, "%s0", DRV_NAME);
	set_capacity(zdev.disk, zdev.sectors);
	set_disk_ro(zdev.disk, true);

	err = add_disk(zdev.disk);
	if (err)
		goto fail;
	zdev.disk_added = true;
	return 0;

fail:
	zero_dev_cleanup();
	return err;
}

module_init(zero_dev_init);
module_exit(zero_dev_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only blk-mq zero block device");