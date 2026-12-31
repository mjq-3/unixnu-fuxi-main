/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Charging thermal level of Xiaomi 13 (fuxi) as the vendor daemon mi_thermald sets it: a virtual shell temperature picks a level, and
 * the charger DSP turns the level into its own current limit. Tables and formula are fuxi's odm/etc/thermal-normal.conf
 * (OS2.0.213.0.VMCCNXM, the default scene of vendor/etc/thermal-map.conf); "0x..." are offsets in vendor/bin/mi_thermald of the
 * SM8550 phones (sm8550-common OS2.0.212.VMKCNXM).
 * The configuration has no battery current table, so the board writes levels only.
 *
 * Freestanding C11/C++17: integer arithmetic, no allocation. */
#ifndef SHENG_CHARGE_THERMAL_H
#define SHENG_CHARGE_THERMAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(__APPLE__) && defined(KERNEL)
#define SHENG_CT_RO_CONST __attribute__((section("__DATA_CONST,__const")))
#else
#define SHENG_CT_RO_CONST
#endif

enum {
    SHENG_CT_POLL_MS         = 1000,  /* polling */
    SHENG_CT_GLITCH_DELTA_MC = 10001, /* 0xe01c */
    SHENG_CT_GLITCH_RETRIES  = 3,     /* 0xe034 */
    SHENG_CT_BATTERY_STEPS   = 10,
    SHENG_CT_WIRELESS_STEPS  = 12
};

/* target: the level with the screen on in the hundreds, with it off in the rest (generic_set_level, 0xfa2c..0xfa5c). */
typedef struct {
    int32_t trig_mc, clr_mc;
    uint16_t target;
} ShengCtStep;

/* [NORMAL-MONITOR-BAT], device battery: BATT_CHG_CTRL_LIM. */
static const ShengCtStep kShengCtBattery[SHENG_CT_BATTERY_STEPS] SHENG_CT_RO_CONST = {
    {34000, 32000,  500}, {36000, 34200,  702}, {37500, 36200, 1103}, {38500, 38000, 1204}, {39500, 39200, 1205},
    {40500, 39500, 1406}, {41500, 41000, 1408}, {43000, 42000, 1411}, {44000, 43200, 1414}, {45000, 44200, 1515},
};
/* [NORMAL-MONITOR-WIRELESS], device wireless_charge: XM_PROP_WLSCHARGE_CONTROL_LIMIT. */
static const ShengCtStep kShengCtWireless[SHENG_CT_WIRELESS_STEPS] SHENG_CT_RO_CONST = {
    {36800, 36000,  301}, {37900, 36800,  402}, {38600, 37900,  503}, {39300, 38600,  604}, {40000, 39300,  705}, {40700, 40000,  806},
    {41300, 40700, 1008}, {41900, 41300, 1210}, {42500, 41900, 1311}, {43100, 42500, 1412}, {43700, 43100, 1413}, {44500, 43700, 1515},
};

/* The sensors of [VIRTUAL-SENSOR0], in thousandths of a degree. */
typedef struct {
    int32_t pa0_mc;      /* pa_therm0: pm8550_pa_therm_1 (0x147) */
    int32_t quiet_mc;    /* quiet_therm: pm8550_msm_therm (0x144) */
    int32_t charger0_mc; /* charger_therm0: pm8550_charger_therm0 (0x149) */
    int32_t cpu_mc;      /* cpu_therm: pm8550_wlan_therm (0x146) */
    int32_t battery_mc;  /* battery: XM_PROP_THERMAL_TEMP * 100 */
} ShengCtInput;

typedef struct {
    int32_t virtual_mc;
    uint8_t has_virtual, glitches;
    uint16_t battery_flags, wireless_flags;
} ShengChargeThermal;

static inline int32_t sheng_ct_virtual_mc(const ShengCtInput *in)
{
    return (134 * in->pa0_mc + 79 * in->quiet_mc - 76 * in->charger0_mc + 238 * in->cpu_mc + 510 * in->battery_mc) / 1000 + 3268;
}

/* Hysteresis of the monitor algorithm (0x11b38..0x11bbc); returns the target of the highest step in force, 0 below the first. */
static inline uint32_t sheng_ct_monitor(const ShengCtStep *steps, unsigned count, uint16_t *flags, int32_t temp_mc)
{
    for (unsigned i = count; i-- > 0;) {
        if (temp_mc >= steps[i].trig_mc) *flags |= (uint16_t)(1u << i);
        if (temp_mc <= steps[i].clr_mc) *flags &= (uint16_t)~(1u << i);
    }
    unsigned set = 0;
    while (set < count && (*flags >> set & 1u)) set++;
    return set ? steps[set - 1].target : 0u;
}

static inline uint32_t sheng_ct_level(uint32_t target, int screen_on)
{
    return target < 100u ? target : screen_on ? target / 100u : target % 100u;
}

/* One poll. A jump of more than 10 C has to repeat before it counts. */
static inline void sheng_ct_step(ShengChargeThermal *st, const ShengCtInput *in, int screen_on, uint32_t *battery, uint32_t *wireless)
{
    const int32_t next = sheng_ct_virtual_mc(in);
    const int32_t delta = next > st->virtual_mc ? next - st->virtual_mc : st->virtual_mc - next;
    if (st->has_virtual && delta >= SHENG_CT_GLITCH_DELTA_MC && st->glitches < SHENG_CT_GLITCH_RETRIES) {
        st->glitches++;
    } else {
        st->virtual_mc = next; st->has_virtual = 1; st->glitches = 0;
    }
    *battery = sheng_ct_level(sheng_ct_monitor(kShengCtBattery, SHENG_CT_BATTERY_STEPS, &st->battery_flags, st->virtual_mc), screen_on);
    *wireless = sheng_ct_level(sheng_ct_monitor(kShengCtWireless, SHENG_CT_WIRELESS_STEPS, &st->wireless_flags, st->virtual_mc), screen_on);
}

#ifdef __cplusplus
}
#endif
#endif
