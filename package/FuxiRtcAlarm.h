// SPDX-License-Identifier: BSD-2-Clause-Patent
// The PMK8550 RTC alarm and the SPMI interrupt line's wake sources, FuxiButtonProbe.cpp to FuxiSleep.cpp.
#ifndef FUXI_RTC_ALARM_H
#define FUXI_RTC_ALARM_H
#include <stdint.h>

enum {FuxiButtonsWakeNone = 0, FuxiButtonsWakePower = 1, FuxiButtonsWakeAlarm = 2};

#ifdef __cplusplus
extern "C" {
#endif
extern volatile int32_t fuxi_rtc_alarm_stats[8];
extern volatile uint32_t fuxi_power_key_edges;
// The alarm fires when the RTC's seconds counter reaches now + seconds. 0 when armed; also called on the boot core with interrupts
// masked and the other cores off. One alarm at a time: arming replaces the one before.
int fuxi_rtc_alarm_arm(uint32_t seconds);
void fuxi_rtc_alarm_disarm(void);
// 1 once the SPMI interrupt line is attached.
int fuxi_buttons_sleep_ready(void);
// Which source holds the line (FuxiButtonsWake...); other peripherals' statuses are cleared.
int fuxi_buttons_sleep_should_wake(void);
#ifdef __cplusplus
}
#endif
#endif
