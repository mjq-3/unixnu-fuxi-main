/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The speaker amplifiers' Protection firmware and tuning (installed below /private/var/ngpu by scripts/stage-audio-firmware.py) and the
 * unit's speaker calibration (read in place from the device's persist partition). */
#ifndef FUXI_AUDIO_FIRMWARE_H
#define FUXI_AUDIO_FIRMWARE_H
#include "QcomCs35l41.h"
/* scripts/stage-audio-firmware.py consumes this exact addon-relative prefix. */
#define FUXI_AUDIO_FIRMWARE_PREFIX "firmware/qcom/sm8550/fuxi/cs35l41"
#ifdef __cplusplus
extern "C" {
#endif
/* Fills p; returns 0 or an errno (EAGAIN while the volume that holds the files is not mounted). A missing calibration is not an error:
 * cal_r stays 0 and *calibration gets the reason (0 when both values were read). */
int fuxi_audio_firmware_load(QcomCs35l41Protection *p, int *calibration);
void fuxi_audio_firmware_release(QcomCs35l41Protection *p);
#ifdef __cplusplus
}
#endif
#endif
