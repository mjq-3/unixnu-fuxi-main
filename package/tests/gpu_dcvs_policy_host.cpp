// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host unit tests for package/GpuDcvsPolicy.h: the governor's thresholds, boosts, poll intervals and the temperature limit.
// clang++ -std=c++17 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Ipackage \
//   package/tests/gpu_dcvs_policy_host.cpp -o gpu_dcvs_policy_host && ./gpu_dcvs_policy_host
#include <cassert>
#include <cstdint>
#include <cstdio>

#include "../GpuDcvsPolicy.h"

namespace {

constexpr uint64_t kMs = 1000000ull;

unsigned level(unsigned cur, uint64_t busyMs) {
    ShengGpuDevfreq d = {};
    return sheng_gpu_devfreq_update(&d, cur, 100ull * kMs, busyMs * kMs);
}

void test_devfreq() {
    assert(level(1u, 51u) == SHENG_GPU_TOP);
    assert(level(4u, 45u) == 4u);
    assert(level(8u, 17u) == 2u);   // 680 x 0.17 / 0.45 = 257 MHz
    assert(level(8u, 0u) == 1u);
    // Nothing changes before 50 ms are complete.
    ShengGpuDevfreq d = {};
    assert(sheng_gpu_devfreq_update(&d, 3u, 16ull * kMs, 16ull * kMs) == 3u);
    assert(sheng_gpu_devfreq_update(&d, 3u, 16ull * kMs, 16ull * kMs) == 3u);
    assert(sheng_gpu_devfreq_update(&d, 3u, 18ull * kMs, 18ull * kMs) == SHENG_GPU_TOP);
}

void test_limits_and_boost() {
    assert(sheng_gpu_dcvs_poll_ms(false, false, false) == 16u);
    assert(sheng_gpu_dcvs_poll_ms(false, true, false) == 100u);
    assert(sheng_gpu_dcvs_poll_ms(true, true, false) == 250u);
    const ShengGpuDcvsConfig base = sheng_gpu_dcvs_make_config(1u, 95u);
    const ShengGpuDcvsConfig cfg = sheng_gpu_dcvs_effective_config(&base, SHENG_GPU_PM_AUTO, false, 0u);
    const ShengGpuDcvsInput in = {1u, 1u, 440u};
    const ShengGpuDcvsDecision dec = sheng_gpu_dcvs_decide(&cfg, &in, 0u);
    assert(dec.want == 5u && dec.reason == 6u);
}

} // namespace

int main() {
    test_devfreq();
    test_limits_and_boost();
    std::printf("gpu_dcvs_policy_host: ok\n");
    return 0;
}
