/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/vnode.h>
#include <sys/uio.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <IOKit/IOLib.h>
#include "AudioFirmware.h"
#include "Ext4File.h"

extern volatile int native_gpu_addon_stage;
extern int native_ufs_part_find(const char *name, uint32_t *lun, uint64_t *first, uint64_t *blocks) __attribute__((weak_import));
extern int native_ufs_part_read(uint32_t lun, uint64_t lba, uint32_t blocks, void *dst) __attribute__((weak_import));

static int read_file(const char *name, QcomCs35l41Blob *blob)
{
    char path[160];
    snprintf(path, sizeof path, "/private/var/ngpu/" FUXI_AUDIO_FIRMWARE_PREFIX "/%s", name);
    vfs_context_t ctx = vfs_context_kernel();
    vnode_t vp = NULL;
    uint8_t *buffer = NULL;
    size_t length = 0;
    int error = vnode_open(path, FREAD, 0, 0, &vp, ctx);
    if (error) return error;
    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_WANTED(&va, va_data_size);
    error = vnode_getattr(vp, &va, ctx);
    if (!error && (vnode_vtype(vp) != VREG || !va.va_data_size || va.va_data_size > 1024u * 1024u)) error = EINVAL;
    if (!error) {
        int resid = 0;
        length = (size_t)va.va_data_size;
        buffer = IOMallocData(length);
        error = !buffer ? ENOMEM : vn_rdwr(UIO_READ, vp, (caddr_t)buffer, (int)length, 0, UIO_SYSSPACE, IO_NOAUTH,
                                           vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
        if (!error && resid) error = EIO;
    }
    vnode_close(vp, FREAD, ctx);
    if (error) {
        if (buffer) IOFreeData(buffer, length);
        return error;
    }
    blob->data = buffer;
    blob->size = (uint32_t)length;
    return 0;
}

struct persist {
    uint32_t lun;
    uint64_t first;
    uint64_t cached;   /* block held in data; UINT64_MAX: none */
    uint8_t data[4096];
    uint8_t work[4096];
};

static int persist_read(void *context, uint64_t offset, void *to, size_t length)
{
    struct persist *p = context;
    uint8_t *out = to;
    while (length) {
        const uint64_t block = offset / sizeof p->data;
        const size_t within = (size_t)(offset % sizeof p->data);
        const size_t take = sizeof p->data - within < length ? sizeof p->data - within : length;
        if (p->cached != block) {
            p->cached = UINT64_MAX;
            if (!native_ufs_part_read(p->lun, p->first + block, 1, p->data)) return EIO;
            p->cached = block;
        }
        memcpy(out, p->data + within, take);
        out += take; offset += take; length -= take;
    }
    return 0;
}

/* /mnt/vendor/persist/audio/crus_calr.bin, written by the factory calibration in odm lib64/libcrussp.so (cirrus_default_fwrite): one
 * little-endian 32-bit resistance per amplifier, "T" first, then "B". */
static int read_calibration(uint32_t cal_r[QCOM_CS35L41_AMP_COUNT])
{
    uint64_t blocks = 0;
    uint8_t raw[4 * QCOM_CS35L41_AMP_COUNT];
    size_t length = 0;
    if (!&native_ufs_part_find || !&native_ufs_part_read) return ENOTSUP;
    struct persist *p = IOMallocType(struct persist);
    if (!p) return ENOMEM;
    p->cached = UINT64_MAX;
    int error = 0;
    if (!native_ufs_part_find("persist", &p->lun, &p->first, &blocks)) error = ENXIO;
    else error = ext4_read_file(persist_read, p, blocks * sizeof p->data, "audio/crus_calr.bin", raw, sizeof raw, &length, p->work);
    IOFreeType(p, struct persist);
    if (!error && length != sizeof raw) error = EINVAL;
    if (error) return error;
    for (unsigned i = 0; i < QCOM_CS35L41_AMP_COUNT; ++i) {
        const uint32_t v = (uint32_t)raw[4 * i] | (uint32_t)raw[4 * i + 1] << 8 | (uint32_t)raw[4 * i + 2] << 16 | (uint32_t)raw[4 * i + 3] << 24;
        /* the stock driver takes positive values only (cs35l41-cal.c:341) */
        if ((int32_t)v <= 0) error = ERANGE;
        else cal_r[i] = v;
    }
    return error;
}

int fuxi_audio_firmware_load(QcomCs35l41Protection *p, int *calibration)
{
    bzero(p, sizeof *p);
    if (native_gpu_addon_stage < 1) return EAGAIN;
    int error = read_file("cs35l41-dsp1-spk-prot.wmfw", &p->firmware);
    if (!error) error = read_file("T-cs35l41-dsp1-spk-prot.bin", &p->tuning[QCOM_CS35L41_AMP_TOP]);
    if (!error) error = read_file("B-cs35l41-dsp1-spk-prot.bin", &p->tuning[QCOM_CS35L41_AMP_BOTTOM]);
    if (error) {
        fuxi_audio_firmware_release(p);
        return error;
    }
    *calibration = read_calibration(p->cal_r);
    return 0;
}

static void release(QcomCs35l41Blob *blob)
{
    if (blob->data) IOFreeData((void *)(uintptr_t)blob->data, blob->size);
    blob->data = NULL;
    blob->size = 0;
}

void fuxi_audio_firmware_release(QcomCs35l41Protection *p)
{
    release(&p->firmware);
    for (unsigned i = 0; i < QCOM_CS35L41_AMP_COUNT; ++i) release(&p->tuning[i]);
}
