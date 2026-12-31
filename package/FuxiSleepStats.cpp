// SPDX-License-Identifier: BSD-2-Clause-Patent
// What the SoC itself counts about its low power states, read only (kern.unixnu_soc_sleep): the always-on processor's records for AOSS
// sleep (aosd), CX collapse (cxsd) and DDR self-refresh, and each subsystem's own record in shared memory. Times are ticks of the
// 19.2 MHz counter. A subsystem whose count stands still never lets CX collapse, whatever the application processor does.
// Sources (MiCode fuxi-t-oss): kalama.dtsi:2612 soc-sleep-stats@c3f0000 "qcom,rpmh-sleep-stats" and its ss-name list;
// drivers/soc/qcom/soc_sleep_stats.c rpmh_data (offset at +0x4, three records), struct sleep_stats, subsystems[] (item and host).
#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <sys/errno.h>
#include "QcomRpmh.h"
#include "QcomSmem.h"

extern "C" int fuxi_soc_sleep_text(char *text, unsigned capacity);

namespace {
constexpr uint64_t kStats = 0xc3f0000, kStatsSize = 0x400, kSmem = 0x81d00000, kSmemSize = 0x200000;
constexpr uint32_t kRecordBytes = 32, kRecords = 3;

struct Subsystem {char name[8]; uint16_t item, host;};
// ss-name = "modem", "adsp", "adsp_island", "cdsp", "apss"
const Subsystem kSubsystems[] __attribute__((section("__DATA_CONST,__const"))) = {
    {"modem", 605, 1}, {"adsp", 606, 2}, {"adsp_is", 613, 2}, {"cdsp", 607, 5}, {"apss", 631, QCOM_SMEM_HOST_GLOBAL},
};

IOMemoryMap *map(uint64_t base, uint64_t size) {
    IODeviceMemory *memory = IODeviceMemory::withRange(base, size);
    IOMemoryMap *m = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (memory) memory->release();
    return m;
}

struct Record {uint32_t count; uint64_t entered, exited, accumulated;};
Record record(const volatile uint32_t *r) {
    const auto pair = [r](unsigned i) {return static_cast<uint64_t>(r[i + 1]) << 32 | r[i];};
    return {r[1], pair(2), pair(4), pair(6)};
}
uint64_t counterNow() {
    uint64_t v;
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(v));
    return v;
}
void put(char *text, unsigned capacity, unsigned &at, const char *name, const Record &r) {
    if (at >= capacity) return;
    uint64_t total = r.accumulated;
    if (r.entered > r.exited) total += counterNow() - r.entered;   // asleep now
    const int n = snprintf(text + at, capacity - at, "%s n=%u in=%llu out=%llu total_ms=%llu\n", name, r.count,
                           static_cast<unsigned long long>(r.entered), static_cast<unsigned long long>(r.exited),
                           static_cast<unsigned long long>(total / 19200));
    if (n > 0) at += static_cast<unsigned>(n);
}
}  // namespace

extern "C" int fuxi_soc_sleep_text(char *text, unsigned capacity) {
    if (!text || !capacity) return EINVAL;
    text[0] = 0;
    unsigned at = 0;
    IOMemoryMap *head = map(kStats, kStatsSize);
    if (!head) return ENOMEM;
    const uint32_t offset = reinterpret_cast<const volatile uint32_t *>(head->getVirtualAddress())[1];
    head->release();
    if (offset < 0x10000 && !(offset & 7)) {
        if (IOMemoryMap *records = map(kStats | offset, kStatsSize)) {
            const volatile uint32_t *base = reinterpret_cast<const volatile uint32_t *>(records->getVirtualAddress());
            for (uint32_t i = 0; i < kRecords; ++i) {
                const volatile uint32_t *r = base + i * kRecordBytes / 4;
                const uint32_t type = r[0];
                char name[5];
                for (unsigned c = 0; c < 4; ++c) {
                    const char ch = static_cast<char>(type >> (8 * c));
                    name[c] = ch > ' ' && ch < 0x7f ? ch : 0;
                }
                name[4] = 0;
                put(text, capacity, at, name, record(r));
            }
            records->release();
        }
    }
    // The sleep (3, 4) and wake (5, 6) command sets of the application processor's RSC: enabled commands and the first one's address and
    // data. Nothing in this system writes them; anything here is the boot loader's and runs when a shared power state is entered.
    if (IOMemoryMap *rsc = map(0x17a20000, 0x10000)) {
        const volatile uint32_t *base = reinterpret_cast<const volatile uint32_t *>(rsc->getVirtualAddress());
        const QcomRscLayout l = qcom_rsc_layout(base[0]);
        for (uint32_t t = 3; t < 7 && at < capacity; ++t) {
            const uint32_t tcs = 0xd00 + l.tcs_stride * t;
            const int n = snprintf(text + at, capacity - at, "tcs%u en=0x%x cmd0=0x%x:0x%x\n", t, base[(tcs + l.cmd_enable) / 4],
                                   base[(tcs + l.cmd_addr) / 4], base[(tcs + l.cmd_data) / 4]);
            if (n > 0) at += static_cast<unsigned>(n);
        }
        rsc->release();
    }
    IOMemoryMap *shared = map(kSmem, kSmemSize);
    if (!shared) return 0;
    const QcomSmem smem = {reinterpret_cast<volatile uint8_t *>(shared->getVirtualAddress()), static_cast<uint32_t>(kSmemSize)};
    for (const Subsystem &s : kSubsystems) {
        QcomSmemPartition part;
        uint32_t offsetInSmem = 0, bytes = 0;
        const uint16_t host = s.host == QCOM_SMEM_HOST_GLOBAL ? static_cast<uint16_t>(QCOM_SMEM_HOST_GLOBAL)
                                                              : static_cast<uint16_t>(QCOM_SMEM_HOST_APPS);
        int rc = qcom_smem_partition(&smem, host, s.host, &part);
        if (!rc) rc = qcom_smem_find(&smem, &part, s.item, &offsetInSmem, &bytes);
        if (!rc && bytes >= kRecordBytes && !(offsetInSmem & 7)) {
            put(text, capacity, at, s.name, record(reinterpret_cast<const volatile uint32_t *>(smem.base + offsetInSmem)));
        } else if (at < capacity) {
            const int n = snprintf(text + at, capacity - at, "%s none rc=%d bytes=%u\n", s.name, rc, bytes);
            if (n > 0) at += static_cast<unsigned>(n);
        }
    }
    shared->release();
    return 0;
}
