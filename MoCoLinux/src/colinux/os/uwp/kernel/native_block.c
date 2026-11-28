// SPDX-License-Identifier: GPL-2.0-or-later
/* Built into the LKL architecture. Synchronous I/O to a bounded UWP image. */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/blkdev.h>
#include <linux/bio.h>
#include <linux/highmem.h>

extern unsigned long long moco_uwp_disk_capacity(void);
extern int moco_uwp_disk_transfer(unsigned long long offset, void *buffer,
                                 unsigned int bytes, int write);
extern int moco_uwp_disk_flush(void);
int moco_disk_major;

static void moco_submit_bio(struct bio *bio)
{
    struct bio_vec vec;
    struct bvec_iter iter;
    unsigned long long offset = (unsigned long long)bio->bi_iter.bi_sector << 9;
    unsigned int operation = bio_op(bio);
    int error = 0;

    if (bio->bi_opf & REQ_PREFLUSH)
        error = moco_uwp_disk_flush();
    if (!error && operation == REQ_OP_FLUSH) {
        error = moco_uwp_disk_flush();
    } else if (!error && (operation == REQ_OP_READ || operation == REQ_OP_WRITE)) {
        bio_for_each_segment(vec, bio, iter) {
            void *page = kmap_local_page(vec.bv_page);
            error = moco_uwp_disk_transfer(offset, (char *)page + vec.bv_offset,
                                           vec.bv_len, operation == REQ_OP_WRITE);
            kunmap_local(page);
            if (error)
                break;
            offset += vec.bv_len;
        }
        if (!error && (bio->bi_opf & REQ_FUA))
            error = moco_uwp_disk_flush();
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
    struct gendisk *disk;
    unsigned long long bytes = moco_uwp_disk_capacity();
    struct queue_limits limits = {
        .logical_block_size = 512,
        .physical_block_size = 4096,
        .features = BLK_FEAT_SYNCHRONOUS | BLK_FEAT_WRITE_CACHE | BLK_FEAT_FUA,
    };
    int error;

    if (!bytes)
        return 0;
    moco_disk_major = register_blkdev(0, "moco_uwp");
    if (moco_disk_major < 0)
        return moco_disk_major;
    disk = blk_alloc_disk(&limits, NUMA_NO_NODE);
    if (IS_ERR(disk)) {
        error = PTR_ERR(disk);
        goto unregister;
    }
    disk->major = moco_disk_major;
    disk->minors = 1;
    disk->fops = &moco_disk_ops;
    strscpy(disk->disk_name, "mocodisk", DISK_NAME_LEN);
    set_capacity(disk, bytes >> 9);
    error = add_disk(disk);
    if (!error) {
        pr_info("moco_uwp: native image disk, %llu bytes\n", bytes);
        return 0;
    }
    put_disk(disk);
unregister:
    unregister_blkdev(moco_disk_major, "moco_uwp");
    moco_disk_major = 0;
    return error;
}
device_initcall(moco_disk_init);
