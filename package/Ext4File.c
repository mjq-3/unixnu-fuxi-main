/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Ext4File.h"
#include <string.h>

#define ROOT_INODE 2u
#define INCOMPAT_64BIT 0x80u
/* filetype, needs recovery, extents, 64bit, flex_bg, metadata checksum seed, encrypt (per-inode flag checked on use) */
#define INCOMPAT_KNOWN (0x2u | 0x4u | 0x40u | INCOMPAT_64BIT | 0x200u | 0x2000u | 0x10000u)
#define INODE_ENCRYPTED 0x800u
#define INODE_EXTENTS 0x80000u
#define EXTENT_MAGIC 0xf30au
#define MODE_TYPE 0xf000u
#define MODE_DIRECTORY 0x4000u
#define MODE_REGULAR 0x8000u

typedef struct {
    Ext4Read read;
    void *context;
    uint64_t size;
    uint32_t block, inodes, inodes_per_group, inode_bytes, group_bytes, first_block;
    uint8_t *work;
} Volume;

typedef struct {
    uint32_t mode;
    uint64_t bytes;
    uint8_t extents[60];
} Inode;

static uint32_t le16(const uint8_t *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8;}
static uint32_t le32(const uint8_t *p) {return le16(p) | le16(p + 2) << 16;}

static int at(const Volume *v, uint64_t offset, void *to, size_t length)
{
    if (offset > v->size || length > v->size - offset) return Ext4Damaged;
    return v->read(v->context, offset, to, length) ? Ext4ReadError : Ext4Ok;
}

static int mount(Volume *v)
{
    uint8_t *s = v->work;
    int e = at(v, 1024, s, 1024);
    if (e) return e;
    if (le16(s + 56) != 0xef53u) return Ext4Unsupported;
    const uint32_t log = le32(s + 24), incompat = le32(s + 96);
    if (log > 2u || (incompat & ~INCOMPAT_KNOWN)) return Ext4Unsupported;
    v->block = 1024u << log;
    v->inodes = le32(s);
    v->first_block = le32(s + 20);
    v->inodes_per_group = le32(s + 40);
    v->inode_bytes = le16(s + 88);
    v->group_bytes = (incompat & INCOMPAT_64BIT) ? le16(s + 254) : 32u;
    if (!v->inodes_per_group || v->first_block > 1u || v->inode_bytes < 128u || v->inode_bytes > v->block || v->group_bytes < 32u ||
        v->group_bytes > v->block) return Ext4Unsupported;
    return Ext4Ok;
}

static int inode(const Volume *v, uint32_t number, Inode *n)
{
    if (!number || number > v->inodes) return Ext4Damaged;
    const uint32_t group = (number - 1u) / v->inodes_per_group, index = (number - 1u) % v->inodes_per_group;
    uint8_t d[64], b[128];
    int e = at(v, (uint64_t)(v->first_block + 1u) * v->block + (uint64_t)group * v->group_bytes, d, v->group_bytes < 64u ? 32u : 64u);
    if (e) return e;
    const uint64_t table = le32(d + 8) | (v->group_bytes >= 64u ? (uint64_t)le32(d + 40) << 32 : 0u);
    if (table > v->size / v->block) return Ext4Damaged;
    e = at(v, table * v->block + (uint64_t)index * v->inode_bytes, b, sizeof b);
    if (e) return e;
    const uint32_t flags = le32(b + 32);
    if ((flags & INODE_ENCRYPTED) || !(flags & INODE_EXTENTS)) return Ext4Unsupported;
    n->mode = le16(b) & MODE_TYPE;
    n->bytes = le32(b + 4) | (uint64_t)le32(b + 108) << 32;
    memcpy(n->extents, b + 40, sizeof n->extents);
    return Ext4Ok;
}

/* The physical block of a file block; 0 for a hole. Uses the scratch block for tree nodes. */
static int map(const Volume *v, const Inode *n, uint32_t logical, uint64_t *physical)
{
    const uint8_t *node = n->extents;
    uint32_t room = sizeof n->extents, depth = le16(node + 6);
    if (depth > 5u) return Ext4Damaged;
    *physical = 0;
    for (;;) {
        const uint32_t entries = le16(node + 2);
        if (le16(node) != EXTENT_MAGIC || le16(node + 6) != depth || 12u + 12u * entries > room) return Ext4Damaged;
        const uint8_t *hit = 0;
        for (uint32_t i = 0; i < entries && le32(node + 12u + 12u * i) <= logical; ++i) hit = node + 12u + 12u * i;
        if (!hit) return Ext4Ok;
        if (!depth) {
            const uint32_t count = le16(hit + 4), offset = logical - le32(hit);
            /* above 32768: allocated but never written, which reads as zeros */
            if (count <= 32768u && offset < count) *physical = (le32(hit + 8) | (uint64_t)le16(hit + 6) << 32) + offset;
            return Ext4Ok;
        }
        const uint64_t child = le32(hit + 4) | (uint64_t)le16(hit + 8) << 32;
        if (!child || child >= v->size / v->block) return Ext4Damaged;
        const int e = at(v, child * v->block, v->work, v->block);
        if (e) return e;
        node = v->work;
        room = v->block;
        --depth;
    }
}

/* One file block into the scratch block. */
static int block(const Volume *v, const Inode *n, uint32_t logical)
{
    uint64_t physical;
    const int e = map(v, n, logical, &physical);
    if (e) return e;
    if (!physical) {memset(v->work, 0, v->block); return Ext4Ok;}
    return physical < v->size / v->block ? at(v, physical * v->block, v->work, v->block) : Ext4Damaged;
}

/* Hashed directories keep valid linear records in every block, so one scan serves both forms. */
static int lookup(const Volume *v, const Inode *dir, const char *name, size_t length, uint32_t *number)
{
    if (dir->mode != MODE_DIRECTORY) return Ext4NotFound;
    if (dir->bytes > 16u * 1024u * 1024u) return Ext4Unsupported;
    for (uint32_t b = 0; b < dir->bytes / v->block; ++b) {
        const int e = block(v, dir, b);
        if (e) return e;
        for (uint32_t o = 0; o + 8u <= v->block;) {
            const uint8_t *r = v->work + o;
            const uint32_t record = le16(r + 4);
            if (record < 8u || (record & 3u) || record > v->block - o || 8u + (uint32_t)r[6] > record) return Ext4Damaged;
            if (le32(r) && r[6] == length && !memcmp(r + 8, name, length)) {*number = le32(r); return Ext4Ok;}
            o += record;
        }
    }
    return Ext4NotFound;
}

int ext4_read_file(Ext4Read read, void *context, uint64_t size, const char *path, void *to, size_t capacity, size_t *length,
                   uint8_t work[4096])
{
    Volume v = {.read = read, .context = context, .size = size, .work = work};
    Inode n;
    uint32_t number = ROOT_INODE;
    *length = 0;
    int e = mount(&v);
    if (!e) e = inode(&v, number, &n);
    while (!e && *path) {
        size_t part = 0;
        while (path[part] && path[part] != '/') ++part;
        e = lookup(&v, &n, path, part, &number);
        if (!e) e = inode(&v, number, &n);
        path += part;
        if (*path) ++path;
    }
    if (e) return e;
    if (n.mode != MODE_REGULAR) return Ext4NotFound;
    const size_t want = n.bytes < capacity ? (size_t)n.bytes : capacity;
    while (*length < want) {
        e = block(&v, &n, (uint32_t)(*length / v.block));
        if (e) return e;
        const size_t take = want - *length < v.block ? want - *length : v.block;
        memcpy((uint8_t *)to + *length, work, take);
        *length += take;
    }
    return Ext4Ok;
}
