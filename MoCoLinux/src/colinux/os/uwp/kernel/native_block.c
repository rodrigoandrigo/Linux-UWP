// SPDX-License-Identifier: GPL-2.0-or-later
/* Built into the LKL architecture. Synchronous I/O to a bounded UWP image. */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/blkdev.h>
#include <linux/bio.h>
#include <linux/highmem.h>

extern unsigned long long moco_uwp_disk_capacity(unsigned int disk);
extern int moco_uwp_disk_readonly(unsigned int disk);
extern int moco_uwp_disk_transfer(unsigned int disk, unsigned long long offset, void *buffer,
                                 unsigned int bytes, int write);
extern int moco_uwp_disk_flush(unsigned int disk);
int moco_disk_major;

static void moco_submit_bio(struct bio *bio)
{
    struct bio_vec vec;
    struct bvec_iter iter;
    unsigned long long offset = (unsigned long long)bio->bi_iter.bi_sector << 9;
    unsigned int operation = bio_op(bio);
    unsigned int disk = (unsigned long)bio->bi_bdev->bd_disk->private_data;
    int error = 0;

    if (bio->bi_opf & REQ_PREFLUSH)
        error = moco_uwp_disk_flush(disk);
    if (!error && operation == REQ_OP_FLUSH) {
        error = moco_uwp_disk_flush(disk);
    } else if (!error && (operation == REQ_OP_READ || operation == REQ_OP_WRITE)) {
        bio_for_each_segment(vec, bio, iter) {
            void *page = kmap_local_page(vec.bv_page);
            error = moco_uwp_disk_transfer(disk, offset, (char *)page + vec.bv_offset,
                                           vec.bv_len, operation == REQ_OP_WRITE);
            kunmap_local(page);
            if (error)
                break;
            offset += vec.bv_len;
        }
        if (!error && (bio->bi_opf & REQ_FUA))
            error = moco_uwp_disk_flush(disk);
    } else if (!error) {
        bio->bi_status = BLK_STS_NOTSUPP;
        bio_endio(bio);
        return;
    }
    if (error)
        bio_io_error(bio);
    else
        bio_endio(bio);
}

static const struct block_device_operations moco_disk_ops = {
    .owner = THIS_MODULE,
    .submit_bio = moco_submit_bio,
};

static int __init moco_disk_init(void)
{
    struct gendisk *disk, *attached[2] = {NULL, NULL};
    unsigned long long bytes;
    struct queue_limits limits = {
        .logical_block_size = 512,
        .physical_block_size = 4096,
        .features = BLK_FEAT_SYNCHRONOUS | BLK_FEAT_WRITE_CACHE | BLK_FEAT_FUA,
    };
    int error, index;

    if (!moco_uwp_disk_capacity(0) && !moco_uwp_disk_capacity(1))
        return 0;
    moco_disk_major = register_blkdev(0, "moco_uwp");
    if (moco_disk_major < 0)
        return moco_disk_major;
    for (index = 0; index < 2; ++index) {
    bytes = moco_uwp_disk_capacity(index);
    if (!bytes)
        continue;
    disk = blk_alloc_disk(&limits, NUMA_NO_NODE);
    if (IS_ERR(disk)) {
        error = PTR_ERR(disk);
        goto unregister;
    }
    disk->major = moco_disk_major;
    disk->first_minor = index;
    disk->minors = 1;
    disk->private_data = (void *)(unsigned long)index;
    disk->fops = &moco_disk_ops;
    strscpy(disk->disk_name, index ? "mocodata" : "mocodisk", DISK_NAME_LEN);
    set_capacity(disk, bytes >> 9);
    set_disk_ro(disk, moco_uwp_disk_readonly(index));
    error = add_disk(disk);
    if (!error) {
        attached[index] = disk;
        pr_info("moco_uwp: native image disk %u, %llu bytes, ro=%u\n", index, bytes, moco_uwp_disk_readonly(index));
        continue;
    }
    put_disk(disk);
    goto unregister;
    }
    return 0;
unregister:
    for (index = 0; index < 2; ++index)
        if (attached[index]) {
            del_gendisk(attached[index]);
            put_disk(attached[index]);
        }
    unregister_blkdev(moco_disk_major, "moco_uwp");
    moco_disk_major = 0;
    return error;
}
device_initcall(moco_disk_init);
