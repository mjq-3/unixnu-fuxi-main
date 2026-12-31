/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Reads one small file from an ext4 partition by path, read only and without mounting: enough to take factory calibration from the
 * device's persist partition in place. Follows the on-disk layout of the Linux ext4 documentation (Documentation/filesystems/ext4):
 * extent-mapped files and directories, block size up to 4 KiB. The journal is not replayed. All metadata is untrusted: every block
 * number, record length and tree depth is bounds checked. */
#ifndef EXT4_FILE_H
#define EXT4_FILE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Reads length bytes at offset (from the partition start) into to; returns 0 on success. */
typedef int (*Ext4Read)(void *context, uint64_t offset, void *to, size_t length);

enum {
    Ext4Ok = 0,
    Ext4ReadError = -1,
    Ext4Unsupported = -2,   /* no ext4 superblock, or a layout this reader does not know */
    Ext4NotFound = -3,
    Ext4Damaged = -4,
};

/* path: names separated by '/', relative to the file system root ("audio/crus_calr.bin"). Reads up to capacity bytes from the start of
 * the file; *length gets the count. work: 4096 bytes of scratch. */
int ext4_read_file(Ext4Read read, void *context, uint64_t size, const char *path, void *to, size_t capacity, size_t *length,
                   uint8_t work[4096]);

#ifdef __cplusplus
}
#endif
#endif
