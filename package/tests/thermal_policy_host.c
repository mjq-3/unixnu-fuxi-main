/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host ASan/UBSan test for ThermalPolicy.h and GpuDcvsPolicy.h
 * (xo-therm 78/8 & 80/10 hysteresis, GPU step_wise from 95 C). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "ThermalPolicy.h"
#include "GpuDcvsPolicy.h"

static void test_xo_tier(void)
{
    assert(FUXI_THERM_BOOST_MAX_MC == 95000);

    /* Stateful pmk8550_xo_therm hysteresis (MiCode kalama-thermal.dtsi: 78 C/8 C hyst & 80 C/10 C hyst). */
    uint8_t xo_tier = 0u;
    assert(fuxi_thermal_xo_update(&xo_tier, 77999) == 0u && xo_tier == 0u);
    assert(fuxi_thermal_xo_update(&xo_tier, 78000) == 1u && xo_tier == 1u);
    assert(fuxi_thermal_xo_update(&xo_tier, 70000) == 1u && xo_tier == 1u);
    assert(fuxi_thermal_xo_update(&xo_tier, 69999) == 0u && xo_tier == 0u);
    assert(fuxi_thermal_xo_update(&xo_tier, 78000) == 1u && xo_tier == 1u);
    assert(fuxi_thermal_xo_update(&xo_tier, 80000) == 2u && xo_tier == 2u);
    assert(fuxi_thermal_xo_update(&xo_tier, 75000) == 2u && xo_tier == 2u);
    assert(fuxi_thermal_xo_update(&xo_tier, 70000) == 2u && xo_tier == 2u);
    assert(fuxi_thermal_xo_update(&xo_tier, 69999) == 0u && xo_tier == 0u);
    assert(fuxi_thermal_xo_update(&xo_tier, 80000) == 2u && xo_tier == 2u);
    assert(fuxi_thermal_xo_update(&xo_tier, THERMAL_NONE) == 0u && xo_tier == 0u);

}

static void test_gpu_thermal_and_dcvs(void)
{
    /* Single-source-of-truth GpuDcvsPolicy.h: MiCode kalama-thermal.dtsi gpuss-0..7 (95 C). */
    const ShengGpuDcvsConfig base = sheng_gpu_dcvs_make_config(3u, 95u);
    const ShengGpuDcvsConfig eff = sheng_gpu_dcvs_effective_config(&base, SHENG_GPU_PM_AUTO, false, 0u);
    const ShengGpuDcvsInput in = { .cur = 8u, .want = 8u, .boost_mhz = 0u };
    ShengGpuCooling c = {0};
    /* step_wise: one level per rising sample from 95 C, one back per falling sample below it. */
    const int32_t mc[] = {94000, 95000, 95000, 96000, 95500, 94900, 94900, 94000};
    const unsigned want[] = {8u, 7u, 7u, 6u, 6u, 7u, 7u, 8u};
    for (unsigned i = 0; i < 8u; ++i) {
        sheng_gpu_cooling_update(&c, i + 1u, mc[i], eff.max_mc);
        assert(sheng_gpu_dcvs_decide(&eff, &in, c.state).want == want[i]);
    }
    /* xo-therm limits the GPU to 348 MHz. */
    const ShengGpuDcvsConfig eff_xo = sheng_gpu_dcvs_effective_config(&base, SHENG_GPU_PM_AUTO, false, 1u);
    assert(sheng_gpu_dcvs_decide(&eff_xo, &in, 0u).want == 3u);
}

static void test_snapshot_freshness(void)
{
    /* Exact / age <= max_age: fresh. */
    assert(sheng_thermal_snapshot_fresh(1, 5000000000ull, 5000000000ull, 2000000000ull) == 1);
    assert(sheng_thermal_snapshot_fresh(1, 5000000000ull, 7000000000ull, 2000000000ull) == 1);
    /* Stale (> max_age): rejected. */
    assert(sheng_thermal_snapshot_fresh(1, 5000000000ull, 7000000001ull, 2000000000ull) == 0);
    /* Small forward timestamp skew (sampler published concurrently after reader read clock): fresh <= 100 ms, rejected > 100 ms. */
    assert(sheng_thermal_snapshot_fresh(1, 5050000000ull, 5000000000ull, 2000000000ull) == 1);
    assert(sheng_thermal_snapshot_fresh(1, 5100000000ull, 5000000000ull, 2000000000ull) == 1);
    assert(sheng_thermal_snapshot_fresh(1, 5100000001ull, 5000000000ull, 2000000000ull) == 0);
    /* Missing sample_count or sample_ns: rejected. */
    assert(sheng_thermal_snapshot_fresh(0, 5000000000ull, 5000000000ull, 2000000000ull) == 0);
    assert(sheng_thermal_snapshot_fresh(1, 0ull, 5000000000ull, 2000000000ull) == 0);
}

int main(void)
{
    test_xo_tier();
    test_gpu_thermal_and_dcvs();
    test_snapshot_freshness();
    printf("PASS: thermal_policy_host (xo-therm 78/8 & 80/10, GPU step_wise)\n");
    return 0;
}
