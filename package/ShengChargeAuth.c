/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ShengChargeAuth.h"
#include <string.h>

/* Property numbers are those of the HyperOS OS3.0.310.0 qti_battery_charger.ko, which matches the ADSP firmware this board boots.
 * The MiCode fuxi-t-oss enum has the same names at other numbers (verify_process 0x08, pd_verifed 0x14). */
enum {Owner = 32778, Get = 0x50, Set = 0x51,
      VerifyDigest = 0x01, Authentic = 0x03, VerifyProcess = 0x0c, VdmBase = 0x0c, VdmAuthentication = 0x11,
      CurrentState = 0x15, AdapterId = 0x16, AdapterSvid = 0x17, PdVerified = 0x18, Pdo2 = 0x19, UvdmState = 0x1a};
/* enum uvdm_state, MiCode fuxi-t-oss qti_battery_charger.c:73. */
enum {VdmSessionSeed = 4, VdmAuthenticate = 5, VdmVerified = 6, VdmRemoveCompensation = 7};
/* XM_PROP_CURRENT_STATE as current_state_show decodes it (qti_battery_charger.c:4586). */
enum {SinkStartup = 25, SinkReady = 31};
/* Counts and delays of the vendor daemon the SM8550 phones share (vendor/bin/batterysecret, sm8550-common OS2.0.212.VMKCNXM, SHA-256
 * 71016e31..ee70daa); addresses are its offsets. */
enum {
    GaugeTries = 4,           /* 0x3834..0x3874 */
    GaugeDigestMs = 1400,     /* 0x41d8 */
    SwapTries = 4,            /* 0x601c..0x6054 */
    SwapNotReadyMs = 100,     /* 0x55e4 */
    SwapSettleMs = 70,        /* 0x567c */
    SwapTimeoutMs = 5000,     /* UCSI_SWAP_TIMEOUT_MS, MiCode fuxi-t-oss drivers/usb/typec/ucsi/ucsi.c:37 */
    VdmReadyMs = 20,          /* 0x4c24 */
    VdmPollMs = 10,           /* 0x52d8 */
    ReassertMs = 30000        /* CHARGING_PERIOD_S, qti_battery_charger.c:4911 */
};
/* The daemon's command list at 0x86b8 with the polls it allows each command, for a device without reverse authentication:
 * 0x3188..0x3250 selects that for every product except nuwa, socrates, vermeer, babylon and sheng. */
static const struct {uint8_t command; uint16_t polls;} vdm_steps[] = {
    {1, 5}, {2, 5}, {3, 5}, {VdmSessionSeed, 500}, {VdmAuthenticate, 500}, {VdmRemoveCompensation, 5}, {VdmVerified, 5}
};
enum {VdmSteps = sizeof vdm_steps / sizeof *vdm_steps};
static const uint8_t diagnostic_properties[ChargeDiagnosticCount] = {
    AdapterSvid, Pdo2, AdapterId, 0x32, 0x33, 0x2b, 0xde, 0x1b, 0x1d, 0x20, 0x23,
    0x8f, 0x0d, 0x0e, 0x0f, CurrentState, UvdmState, VerifyProcess
};
/* Public protocol constants from xiaomi-mipps-auth / SharkyWoA qcom_battmgr_mipps.c. */
static const char *const gauge_keys[] = {
    "45f0f5a023b09a7437d9b85a6ea2033539321d5437b9543f3f2292e0c966d675",
    "02b3a85ea4c1a6db6fbd1fd5767c1a42314f37ba7c9460c9ed79a12bb2b5d99c"
};
static const char *const session_seeds[] = {
    "d6e9770506c7f5f4df7a40008c7467b8", "09604eb9ad37e17bd6b2a4f2a3515984",
    "f6295ce3bde8678c9ffeab616098aba0", "ae0c8ee9b05ba233799badcb9fa22b41",
    "56b7470c9d6f22ca003e40326fa77eb5", "6019b457cd77fd5fedffdc3d0ed06106",
    "09e47c32760fb2facfc5843df0716465", "a601934c1403bfd955ebd77f509ba17f",
    "3e02b44e19dc24f438e62f026ade4aa7", "343d6b41b900beb4c8bf0e8fa7df8c13"
};
static const char *const adapter_keys[] = {
    "5c4d4179da1501ed11747492e26083d96b8fbc73c82e7bdf5d3255c2a036a1dc",
    "4554ea907fc3250d2078bd6277d6cf0cb823e62258d087378af29c466b101026",
    "83d30625cb0f7ce6d49649ff4cfcf9cebe62469b57e31ba62d01de2810ff621a",
    "a1447305166b4a786df5ddd707a8360a7328ced7038487607fa21128a15d1864",
    "e4fb00afd15186af1a44502005d3d1b0b1e9d1a636a51c26349422e7dbadc273",
    "46b8cae9a46a3254ee551282cf07b7bb6b2ef12bf615463c239bb63b984e42a9",
    "eaf45b6ff3ccce769e82bd0b007b69c406a66b98f427a2bbe455d1ffcb1ecdcc",
    "e787db568b7d704d29cc50a2bb1e971f6f1fd7fe9604deb4d4a1a7a72c63ff42",
    "b5f704a75d0db54a0b5e731779949b321105adc9d5c0858c50efc9bf92892cf4",
    "df47cc3249833bdefeb4a04a257489fc7500d827b2b66b2689bded7ffe49465e"
};
static uint32_t get32(const uint8_t *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}
static void put32(uint8_t *p, uint32_t v) {p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);}
static unsigned nibble(char c) {return c <= '9' ? (unsigned)(c - '0') : (unsigned)(c - 'a' + 10);}
static void unhex(uint8_t *out, const char *hex, unsigned count) {
    for (unsigned i = 0; i < count; ++i) out[i] = (uint8_t)(nibble(hex[2*i]) << 4 | nibble(hex[2*i+1]));
}
static int equal(const uint8_t *a, const uint8_t *b, unsigned count) {
    uint8_t difference = 0;
    for (unsigned i = 0; i < count; ++i) difference |= a[i] ^ b[i];
    return difference == 0;
}
static uint32_t request(ShengChargeAuth *a, uint8_t *out, uint32_t opcode, uint32_t property, unsigned bytes) {
    memset(out, 0, SHENG_CHARGE_REQUEST_BYTES);
    put32(out, Owner); put32(out + 4, 1); put32(out + 8, opcode);
    put32(out + (bytes == 24 ? 16 : 12), property);
    a->pending = 1; a->opcode = opcode; a->property = property; a->pending_bytes = bytes;
    if (opcode == Get) a->reads++; else a->writes++;
    return bytes;
}
static uint32_t scalar(ShengChargeAuth *a, uint8_t *out, uint32_t opcode, uint32_t property, uint32_t value) {
    request(a, out, opcode, property, 24); put32(out + 20, value); return 24;
}
/* VDM words are little endian integers whose hex spelling is the wire octets. */
static void vdm_words(uint8_t *out, const uint8_t *bytes) {
    for (unsigned i = 0; i < 16; i += 4)
        for (unsigned j = 0; j < 4; ++j) out[i+j] = bytes[i+3-j];
}
static void diagnostics(ShengChargeAuth *a) {
    a->state = ChargeDiagnostics; a->diagnostic_cursor = 0; a->diagnostic_due = 0;
    memset(a->challenge, 0, sizeof a->challenge);
    memset(a->expected, 0, sizeof a->expected);
}
/* The session's end, whatever the outcome: verify_process back to 0, then the result in pd_verifed (batterysecret 0x6080..0x60dc). */
static void finish(ShengChargeAuth *a, int result) {
    a->result = result; a->state = ChargeVerifyEnd;
}
static void gauge_done(ShengChargeAuth *a) {
    if (a->session_done) diagnostics(a); else a->state = ChargeCheckProcess;
}
static void gauge_retry(ShengChargeAuth *a) {
    if (a->tries < GaugeTries) {a->retries++; a->state = ChargeGaugeChallenge;} else gauge_done(a);
}
static void swap_retry(ShengChargeAuth *a, int result) {
    a->swap_tries++;
    if (a->swap_tries < SwapTries) {a->retries++; a->state = ChargeSwapState;} else finish(a, result);
}
static void vdm_begin(ShengChargeAuth *a) {a->polls = 0; a->state = ChargeVdmReady;}
static void vdm_next(ShengChargeAuth *a) {
    if (++a->vdm_step < VdmSteps) vdm_begin(a); else finish(a, a->result);
}
/* An unanswered or refused request. The daemon ignores a failed write; a failed read ends the step it belongs to. */
static void failure(ShengChargeAuth *a, int result) {
    a->errors++; a->last_result = result;
    switch (a->state) {
    case ChargeGaugeCheck: case ChargeGaugeChallenge: case ChargeGaugeDigest: gauge_retry(a); break;
    case ChargeGaugeMark: gauge_done(a); break;
    case ChargeCheckProcess: case ChargeCheckPdVerified: a->state = ChargeVerifyStart; break;
    case ChargeVerifyStart: a->state = ChargePdo2Check; break;
    case ChargePdo2Check: a->state = ChargeSwapState; break;
    case ChargeSwapState: swap_retry(a, result); break;
    case ChargeVdmWrite: a->polls = 0; a->state = ChargeVdmPoll; break;
    case ChargeVdmReady: case ChargeVdmSvid: case ChargeVdmPoll: case ChargeVdmDigest: finish(a, result); break;
    case ChargeAdapterIdRead: a->result = result; vdm_next(a); break;
    case ChargeVerifyEnd: a->state = ChargePdMark; break;
    default: diagnostics(a); break;
    }
}
void sheng_charge_auth_init(ShengChargeAuth *a, const ShengChargeCrypto *crypto) {
    memset(a, 0, sizeof *a);
    if (crypto) {a->crypto = *crypto; a->authenticate = crypto->random && crypto->hmac;}
}
void sheng_charge_auth_reconnect(ShengChargeAuth *a, uint64_t now) {
    const ShengChargeCrypto crypto = a->crypto;
    const uint32_t generation = a->generation, pending = a->pending, opcode = a->opcode,
                   property = a->property, bytes = a->pending_bytes;
    /* A cable pulled mid-session still gets the session's two closing writes. */
    const uint8_t closing = a->closing ? a->closing : a->session_open ? 2 : 0;
    sheng_charge_auth_init(a, &crypto);
    a->generation = generation; a->due_ms = now; a->closing = closing;
    if (pending) {
        a->pending = a->cancelled = 1;
        a->opcode = opcode; a->property = property; a->pending_bytes = bytes;
    }
}
void sheng_charge_auth_observe(ShengChargeAuth *a, int online, int usb_type, uint64_t now) {
    /* real_type PD (6) or PD_PPS (8): the two names the daemon starts a session for (0x7030, entries 10 and 11). */
    const int pd = usb_type == 6 || usb_type == 8;
    /* The type can change for a moment while the roles swap; an open session runs to its end. */
    if (!online || (!pd && a->online && !a->session_open)) {
        sheng_charge_auth_reconnect(a, now);
        return;
    }
    if (!pd) return;
    if (!a->online) {
        a->online = 1; a->generation++; a->due_ms = now;
        if (a->authenticate) a->state = ChargeGaugeCheck; else diagnostics(a);
    } else if (a->state == ChargeDone || a->state == ChargeFailed) {
        a->diagnostic_due = 1;
    }
}
uint32_t sheng_charge_auth_next(ShengChargeAuth *a, uint64_t now, uint8_t out[SHENG_CHARGE_REQUEST_BYTES]) {
    if (a->pending) return 0;
    if (a->closing) {
        scalar(a, out, Set, a->closing-- == 2 ? VerifyProcess : PdVerified, 0);
        a->cancelled = 1;
        return 24;
    }
    if (!a->online || now < a->due_ms) return 0;
    if ((a->state == ChargeDone || a->state == ChargeFailed) && a->diagnostic_due) {
        /* xm_charger_debug_info_print_work (qti_battery_charger.c:5004): every 30 s of charging, set authentic again if the DSP
         * lost it. A gauge that has not passed yet gets one more try, as the daemon gives it on a USB event (0x36dc). */
        if (a->authenticate) {a->tries = GaugeTries - 1; a->state = ChargeGaugeCheck;} else diagnostics(a);
    }
    const uint8_t command = a->vdm_step < VdmSteps ? vdm_steps[a->vdm_step].command : 0;
    switch (a->state) {
    case ChargeGaugeCheck:
        return scalar(a, out, Get, Authentic, 0);
    case ChargeGaugeChallenge:
        a->crypto.random(a->challenge, 32); a->tries++;
        request(a, out, Set, VerifyDigest, 52); memcpy(out + 16, a->challenge, 32); return 52;
    case ChargeGaugeDigest:
        return request(a, out, Get, VerifyDigest, 52);
    case ChargeGaugeMark:
        return scalar(a, out, Set, Authentic, 1);
    case ChargeCheckProcess:
        return scalar(a, out, Get, VerifyProcess, 0);
    case ChargeCheckPdVerified:
        return scalar(a, out, Get, PdVerified, 0);
    case ChargeVerifyStart:
        a->session_open = 1;
        return scalar(a, out, Set, VerifyProcess, 1);
    case ChargePdo2Check:
        return scalar(a, out, Get, Pdo2, 0);
    case ChargeSwapState:
        return scalar(a, out, Get, CurrentState, 0);
    case ChargeHostRole:
        if (a->host_ready > 0) {
            a->vdm_step = 0; vdm_begin(a); a->due_ms = now;
            return sheng_charge_auth_next(a, now, out);
        }
        if (a->host_ready == -16) {
            /* A computer is on the other end: leave the data role alone. */
            finish(a, -16);
            return sheng_charge_auth_next(a, now, out);
        }
        if (a->host_ready < 0 || now >= a->deadline_ms) {
            swap_retry(a, a->host_ready < 0 ? a->host_ready : -60);
            return sheng_charge_auth_next(a, now, out);
        }
        a->due_ms = now + 50; return 0;
    case ChargeVdmReady:
    case ChargeVdmPoll:
        return scalar(a, out, Get, UvdmState, 0);
    case ChargeVdmSvid:
        return scalar(a, out, Get, AdapterSvid, 0);
    case ChargeVdmWrite:
        if (command == VdmSessionSeed) {
            uint8_t seed; a->crypto.random(&seed, 1); a->seed_index = seed % 10;
            uint8_t words[16]; unhex(words, session_seeds[a->seed_index], 16);
            request(a, out, Set, VdmBase + command, 32); vdm_words(out + 16, words); return 32;
        }
        if (command == VdmAuthenticate) {
            a->crypto.random(a->challenge, 16);
            request(a, out, Set, VdmBase + command, 32); vdm_words(out + 16, a->challenge); return 32;
        }
        return scalar(a, out, Set, VdmBase + command, command >= VdmVerified ? a->adapter_verified : 0);
    case ChargeVdmDigest:
        return request(a, out, Get, VdmAuthentication, 32);
    case ChargeAdapterIdRead:
        return scalar(a, out, Get, AdapterId, 0);
    case ChargeVerifyEnd:
        return scalar(a, out, Set, VerifyProcess, 0);
    case ChargePdMark:
        a->session_open = 0;
        return scalar(a, out, Set, PdVerified, a->adapter_verified);
    case ChargeDiagnostics:
        if (a->diagnostic_cursor < ChargeDiagnosticCount)
            return scalar(a, out, Get, diagnostic_properties[a->diagnostic_cursor], 0);
        a->session_done = 1;
        a->state = a->result ? ChargeFailed : ChargeDone;
        a->due_ms = now + ReassertMs;
        return 0;
    default:
        return 0;
    }
}
int sheng_charge_auth_receive(ShengChargeAuth *a, const uint8_t *data, uint32_t bytes, uint64_t now) {
    if (!a->pending || bytes < 16 || get32(data) != Owner || get32(data+4) != 1 ||
        get32(data+8) != a->opcode || get32(data+12) != a->property) return 0;
    a->pending = 0;
    if (a->cancelled) {a->cancelled = 0; return 1;}
    const int scalar_reply = bytes == 24;
    const int32_t result = scalar_reply ? (int32_t)get32(data+20) : 0;
    a->last_result = result; a->due_ms = now;
    if ((!scalar_reply && bytes < 16 + (a->pending_bytes == 52 ? 32u : 16u)) ||
        (a->opcode == Get && a->pending_bytes > 24 && scalar_reply && !result)) {
        failure(a, -61); return 1;
    }
    if (result) {
        if (a->state == ChargeDiagnostics) {
            a->diagnostic_valid &= ~(1u << a->diagnostic_cursor); a->diagnostic_cursor++; a->errors++;
        } else failure(a, result);
        return 1;
    }
    const uint32_t value = get32(data + 16);
    switch (a->state) {
    case ChargeGaugeCheck:
        if (value == 1) {a->gauge_verified = 1; gauge_done(a);}
        else a->state = a->gauge_verified ? ChargeGaugeMark : ChargeGaugeChallenge;
        break;
    case ChargeGaugeChallenge:
        a->state = ChargeGaugeDigest; a->due_ms = now + GaugeDigestMs;
        break;
    case ChargeGaugeDigest: {
        uint8_t key[32], digest[32]; int matched = 0;
        for (unsigned i = 0; i < sizeof gauge_keys / sizeof *gauge_keys; ++i) {
            unhex(key, gauge_keys[i], 32); a->crypto.hmac(key, 32, a->challenge, 32, digest);
            matched |= equal(digest, data + 16, 32);
        }
        memset(key, 0, sizeof key); memset(digest, 0, sizeof digest);
        if (matched) a->state = ChargeGaugeMark; else failure(a, -74);
        break;
    }
    case ChargeGaugeMark:
        a->gauge_verified = 1; gauge_done(a);
        break;
    case ChargeCheckProcess:
        a->state = value ? ChargeVerifyStart : ChargeCheckPdVerified;
        break;
    case ChargeCheckPdVerified:
        if (value == 1) {a->adapter_verified = 1; diagnostics(a);}
        else a->state = ChargeVerifyStart;
        break;
    case ChargeVerifyStart:
        a->state = ChargePdo2Check;
        break;
    case ChargePdo2Check:
        /* No second PDO: a phone or a computer, not a fast charger (batterysecret 0x5a24). */
        if (value) a->state = ChargeSwapState; else finish(a, 0);
        break;
    case ChargeSwapState:
        if (value == SinkReady) {
            a->state = ChargeHostRole; a->host_ready = 0;
            a->due_ms = now + SwapSettleMs; a->deadline_ms = a->due_ms + SwapTimeoutMs;
        } else if (value == SinkStartup) a->due_ms = now + SwapNotReadyMs;
        else swap_retry(a, -22);
        break;
    case ChargeVdmReady:
        if (value) a->state = ChargeVdmSvid;
        else if (++a->polls < (a->vdm_step ? 4u : 20u)) a->due_ms = now + VdmReadyMs;
        else finish(a, -22);
        break;
    case ChargeVdmSvid:
        if (value == 0x2717) a->state = ChargeVdmWrite; else finish(a, 0);
        break;
    case ChargeVdmWrite:
        a->polls = 0; a->state = ChargeVdmPoll;
        break;
    case ChargeVdmPoll:
        if (!value) finish(a, -107);
        else if (value == vdm_steps[a->vdm_step].command) {
            if (value == VdmAuthenticate) a->state = ChargeVdmDigest; else vdm_next(a);
        } else if (++a->polls < vdm_steps[a->vdm_step].polls) a->due_ms = now + VdmPollMs;
        else {a->timeouts++; a->due_ms = now + VdmPollMs; vdm_next(a);}
        break;
    case ChargeVdmDigest:
        vdm_words(a->expected, data + 16); a->state = ChargeAdapterIdRead;
        break;
    case ChargeAdapterIdRead: {
        uint8_t key[32], message[20], digest[32];
        a->diagnostic[ChargeAdapterIdValue] = (int32_t)value; a->diagnostic_valid |= 1u << ChargeAdapterIdValue;
        memcpy(message, a->challenge, 16);
        for (unsigned i = 0; i < 4; ++i) message[16+i] = (uint8_t)(value >> (24-8*i));
        unhex(key, adapter_keys[a->seed_index], 32); a->crypto.hmac(key, 32, message, 20, digest);
        a->adapter_verified = (uint32_t)equal(a->expected, digest, 16);
        memset(key, 0, sizeof key); memset(message, 0, sizeof message); memset(digest, 0, sizeof digest);
        if (!a->adapter_verified) {a->result = -74; a->errors++;}
        vdm_next(a);
        break;
    }
    case ChargeVerifyEnd:
        a->state = ChargePdMark;
        break;
    case ChargePdMark:
        diagnostics(a);
        break;
    case ChargeDiagnostics:
        a->diagnostic[a->diagnostic_cursor] = (int32_t)value;
        a->diagnostic_valid |= 1u << a->diagnostic_cursor; a->diagnostic_cursor++;
        break;
    default:
        break;
    }
    return 1;
}
void sheng_charge_auth_timeout(ShengChargeAuth *a, uint64_t now) {
    if (!a->pending) return;
    a->pending = 0; a->timeouts++; a->due_ms = now;
    if (a->cancelled) {a->cancelled = 0; return;}
    if (a->state == ChargeDiagnostics) {a->diagnostic_valid &= ~(1u << a->diagnostic_cursor); a->diagnostic_cursor++; return;}
    failure(a, -60);
}
uint32_t sheng_charge_auth_wait_ms(const ShengChargeAuth *a, uint64_t now) {
    if (a->pending) return 0;
    if (a->closing) return 1;
    if (!a->online || a->state == ChargeIdle || a->state == ChargeDone || a->state == ChargeFailed) return 0;
    return a->due_ms > now ? (uint32_t)(a->due_ms - now) : 1;
}
