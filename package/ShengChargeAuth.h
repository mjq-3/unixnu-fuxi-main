/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef SHENG_CHARGE_AUTH_H
#define SHENG_CHARGE_AUTH_H
#include <stdint.h>

/* The session Xiaomi's vendor daemon (batterysecret) runs on this phone with the charger DSP over PMIC GLINK: battery gauge authentication, then
 * for a PD source with a second PDO a data role swap and the vendor messages 1, 2, 3, 4, 5, 7, 6 to the adapter, then the result in
 * pd_verifed. The DSP owns the PD/PPS contract, the charge pump, the current limits and the battery's protection.
 * Without the crypto hooks nothing is written and an attachment only reads the diagnostic properties. */
#define SHENG_CHARGE_REQUEST_BYTES 52u
enum {
    ChargeIdle, ChargeGaugeCheck, ChargeGaugeChallenge, ChargeGaugeDigest, ChargeGaugeMark,
    ChargeCheckProcess, ChargeCheckPdVerified, ChargeVerifyStart, ChargePdo2Check, ChargeSwapState, ChargeHostRole,
    ChargeVdmReady, ChargeVdmSvid, ChargeVdmWrite, ChargeVdmPoll, ChargeVdmDigest, ChargeAdapterIdRead,
    ChargeVerifyEnd, ChargePdMark, ChargeDiagnostics, ChargeDone, ChargeFailed
};
enum {
    ChargeAdapterSvid, ChargePdo2, ChargeAdapterIdValue, ChargeApdoMax, ChargePowerMax,
    ChargeFastMode, ChargePpsPtf, ChargePump1Ok,
    ChargePump1Current, ChargePumpVoltage, ChargePumpBatteryVoltage,
    ChargeGaugeFast, ChargeVdmVersion, ChargeVdmVoltage, ChargeVdmTemperature,
    ChargePdState, ChargeUvdmState, ChargeVerifyProcess, ChargeDiagnosticCount
};
typedef struct {
    void (*random)(void *, uint32_t);
    void (*hmac)(const uint8_t *, uint32_t, const uint8_t *, uint32_t, uint8_t[32]);
} ShengChargeCrypto;
typedef struct {
    ShengChargeCrypto crypto;
    uint32_t state, pending, opcode, property, pending_bytes;
    uint64_t due_ms, deadline_ms;
    uint32_t generation, reads, writes, errors, timeouts, retries;
    uint32_t gauge_verified, adapter_verified, diagnostic_valid;
    int32_t diagnostic[ChargeDiagnosticCount];
    int32_t result, last_result, host_ready;
    uint32_t polls;
    uint8_t online, authenticate, tries, swap_tries, seed_index, vdm_step, diagnostic_cursor, diagnostic_due, cancelled;
    uint8_t session_open, session_done, closing;
    uint8_t challenge[32], expected[32];
} ShengChargeAuth;

void sheng_charge_auth_init(ShengChargeAuth *, const ShengChargeCrypto *);
/* Retire an attachment. An outstanding exchange keeps its queue slot until its reply or timeout, so the reply cannot advance a
 * replacement attachment. */
void sheng_charge_auth_reconnect(ShengChargeAuth *, uint64_t now_ms);
/* Called after a battery refresh with the DSP's real_type. A session runs once per PD attachment. */
void sheng_charge_auth_observe(ShengChargeAuth *, int online, int usb_type, uint64_t now_ms);
/* All requests share the battery manager's serialized GLINK queue. In ChargeHostRole the caller keeps host_ready current. */
uint32_t sheng_charge_auth_next(ShengChargeAuth *, uint64_t now_ms, uint8_t out[SHENG_CHARGE_REQUEST_BYTES]);
int sheng_charge_auth_receive(ShengChargeAuth *, const uint8_t *, uint32_t, uint64_t now_ms);
void sheng_charge_auth_timeout(ShengChargeAuth *, uint64_t now_ms);
uint32_t sheng_charge_auth_wait_ms(const ShengChargeAuth *, uint64_t now_ms);

#endif
