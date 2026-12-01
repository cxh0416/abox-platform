#include "abox_ec800_diagnostics.h"
#include <stdio.h>
#include <string.h>

enum { CHECK_SIM, CHECK_REGISTRATION, ENABLE_CME, CHECK_FIRMWARE, CHECK_PDP };

void ABoxEc800Diagnostics_OnModemReset(ABoxEc800Diagnostics *d)
{
    if (!d) return;
    d->pending = d->step = d->observed = d->sim = d->registration_valid = 0U;
    d->firmware = d->firmware_candidate = ABOX_EC800_FIRMWARE_UNKNOWN;
    d->pdp_observed = 0U;
    d->step = d->firmware_probe_enabled ? CHECK_FIRMWARE : ENABLE_CME;
    d->due_ms = d->firmware_due_ms = 0U;
    memset(&d->snapshot, 0, sizeof(d->snapshot));
}
static void line(ABoxEc800Event event, const uint8_t *data, uint16_t length, void *user)
{
    ABoxEc800Diagnostics *d = user;
    const char *s = (const char *)data;
    unsigned code, mode, status;
    if (event != ABOX_EC800_EVENT_LINE) return;
    if (length == 3U && !memcmp(data, "RDY", 3U)) {
        ABoxEc800Diagnostics_OnModemReset(d);
        return;
    }
    if (!d->pending || !ABoxEc800At_IsActive(d->at, d->owner)) return;
    if (d->step == CHECK_FIRMWARE) {
        if (!strcmp(s, "EC800ECNLCR01A10M04"))
            d->firmware_candidate = ABOX_EC800_FIRMWARE_A10;
        else if (!strcmp(s, "EC800ECNLCR01A18M04"))
            d->firmware_candidate = ABOX_EC800_FIRMWARE_A18;
    } else if (d->step == CHECK_SIM && !strncmp(s, "+CPIN:", 6U)) {
        s += 6; while (*s == ' ') ++s;
        if (!strcmp(s, "READY")) d->sim = ABOX_EC800_DIAG_SIM_READY;
        else if (!strcmp(s, "SIM PIN") || !strcmp(s, "SIM PUK"))
            d->sim = ABOX_EC800_DIAG_SIM_PIN_REQUIRED;
        else return; /* NOT READY and unknown strings do not establish absence. */
        d->observed = 1U;
    } else if (d->step == CHECK_SIM && !strncmp(s, "+CME ERROR:", 11U)) {
        s += 11; while (*s == ' ') ++s;
        code = 0U;
        if (sscanf(s, "%u", &code) != 1) {
            if (!strcmp(s, "SIM not inserted")) code = 10U;
            else if (!strcmp(s, "SIM PIN required")) code = 11U;
            else if (!strcmp(s, "SIM PUK required")) code = 12U;
            else if (!strcmp(s, "SIM failure")) code = 13U;
        }
        d->snapshot.last_cme = (uint16_t)code;
        if (code == 10U) d->sim = ABOX_EC800_DIAG_SIM_NOT_INSERTED;
        else if (code == 11U || code == 12U) d->sim = ABOX_EC800_DIAG_SIM_PIN_REQUIRED;
        else if (code == 13U || code == 15U) d->sim = ABOX_EC800_DIAG_SIM_ERROR;
        else return;
        d->observed = 1U;
    } else if (d->step == CHECK_REGISTRATION && sscanf(s, "+CEREG: %u,%u", &mode, &status) == 2 &&
               mode <= 5U && status <= 10U) {
        d->snapshot.registration = (uint8_t)status;
        d->observed = 1U;
    } else if (d->step == CHECK_PDP &&
               sscanf(s, "+QIACT: %u,%u", &mode, &status) == 2 && mode == 1U) {
        d->pdp_observed = (uint8_t)(status == 1U);
    }
}
static void done(ABoxEc800Result result, void *user)
{
    ABoxEc800Diagnostics *d = user;
    uint32_t now = d->at->port.tick_ms(d->at->port.context);
    d->pending = 0U;
    if (d->step == CHECK_FIRMWARE) {
        d->firmware = result == ABOX_EC800_RESULT_OK ? d->firmware_candidate : ABOX_EC800_FIRMWARE_UNKNOWN;
        d->firmware_candidate = ABOX_EC800_FIRMWARE_UNKNOWN;
        d->step = ENABLE_CME;
        d->firmware_due_ms = now + ABOX_EC800_DIAG_RETRY_MS;
        d->due_ms = now;
        return;
    }
    d->snapshot.last_result = (uint8_t)result;
    d->snapshot.updated_at_ms = d->checked_at_ms = now;
    if (d->step == CHECK_SIM) ++d->snapshot.sim_check;
    if (d->step == ENABLE_CME && result != ABOX_EC800_RESULT_TIMEOUT) {
        d->step = CHECK_SIM;
        d->due_ms = now;
        return;
    }
    if (d->step == CHECK_PDP) {
        d->snapshot.pdp_valid = (uint8_t)(result == ABOX_EC800_RESULT_OK);
        d->snapshot.pdp_active = d->snapshot.pdp_valid && d->pdp_observed;
    } else if (result == ABOX_EC800_RESULT_TIMEOUT) {
        d->snapshot.pdp_valid = d->snapshot.pdp_active = 0U;
        d->snapshot.state = ABOX_EC800_DIAG_MODEM_NO_RESPONSE;
        d->snapshot.valid = 1U;
        d->sim = d->registration_valid = 0U;
    } else if (d->step == CHECK_SIM) {
        d->snapshot.state = d->observed ? (ABoxEc800DiagState)d->sim : ABOX_EC800_DIAG_UNKNOWN;
        d->snapshot.valid = d->observed;
        if (result == ABOX_EC800_RESULT_OK && d->sim == ABOX_EC800_DIAG_SIM_READY && d->observed) {
            d->step = CHECK_REGISTRATION;
            d->due_ms = now;
            return;
        }
        d->snapshot.pdp_valid = d->snapshot.pdp_active = 0U;
    } else if (d->step == CHECK_REGISTRATION) {
        d->registration_valid = result == ABOX_EC800_RESULT_OK && d->observed;
        d->snapshot.valid = 1U; /* CPIN READY remains established. */
        d->snapshot.state = d->registration_valid ? ABOX_EC800_DIAG_NETWORK_NOT_REGISTERED :
                                                   ABOX_EC800_DIAG_SIM_READY;
        if (d->pdp_probe_enabled && d->registration_valid &&
            (d->snapshot.registration == 1U || d->snapshot.registration == 5U)) {
            d->step = CHECK_PDP;
            d->pdp_observed = 0U;
            d->due_ms = now;
            return;
        }
        d->snapshot.pdp_valid = d->snapshot.pdp_active = 0U;
    }
    d->step = CHECK_SIM;
    d->due_ms = now + ABOX_EC800_DIAG_RETRY_MS;
}
int ABoxEc800Diagnostics_Init(ABoxEc800Diagnostics *d, ABoxEc800At *at, ABoxEc800Owner owner)
{
    if (!d || !at || !at->port.tick_ms || !owner) return 0;
    memset(d, 0, sizeof(*d)); d->at = at; d->owner = owner;
    d->step = ENABLE_CME;
    if (!ABoxEc800At_Register(at, owner, line, d)) {
        d->at = NULL;
        return 0;
    }
    return 1;
}
void ABoxEc800Diagnostics_EnableFirmwareProbe(ABoxEc800Diagnostics *d)
{
    if (!d || !d->at || d->pending) return;
    d->firmware_probe_enabled = 1U;
    ABoxEc800Diagnostics_OnModemReset(d);
}
void ABoxEc800Diagnostics_EnablePdpProbe(ABoxEc800Diagnostics *d)
{
    if (d) d->pdp_probe_enabled = 1U;
}
ABoxEc800Firmware ABoxEc800Diagnostics_Firmware(const ABoxEc800Diagnostics *d)
{
    return d ? (ABoxEc800Firmware)d->firmware : ABOX_EC800_FIRMWARE_UNKNOWN;
}
void ABoxEc800Diagnostics_Poll(ABoxEc800Diagnostics *d, uint32_t now,
    uint8_t may_query, uint8_t attached, uint8_t pdp_active, uint8_t mqtt_ready)
{
    if (!d || !d->at) return;
    if (d->snapshot.valid && (uint32_t)(now - d->checked_at_ms) >= ABOX_EC800_DIAG_VALID_MS) {
        d->snapshot.valid = d->sim = d->registration_valid = 0U;
        d->snapshot.state = ABOX_EC800_DIAG_UNKNOWN;
        d->snapshot.pdp_valid = d->snapshot.pdp_active = 0U;
    }
    if (d->sim == ABOX_EC800_DIAG_SIM_READY) {
        if (mqtt_ready) d->snapshot.state = ABOX_EC800_DIAG_MQTT_READY;
        else if (d->registration_valid) {
            if (d->snapshot.registration != 1U && d->snapshot.registration != 5U)
                d->snapshot.state = ABOX_EC800_DIAG_NETWORK_NOT_REGISTERED;
            else {
                const int have_data = d->pdp_probe_enabled ?
                    (!d->snapshot.pdp_valid || d->snapshot.pdp_active) : (attached && pdp_active);
                d->snapshot.state = have_data ? ABOX_EC800_DIAG_SIM_READY : ABOX_EC800_DIAG_DATA_NOT_READY;
            }
        } else d->snapshot.state = ABOX_EC800_DIAG_SIM_READY;
    } else if (mqtt_ready && !d->snapshot.valid) {
        d->snapshot.state = ABOX_EC800_DIAG_MQTT_READY;
    }
    if (!may_query || d->pending || ABoxEc800At_IsBusy(d->at) ||
        (d->due_ms && (int32_t)(now - d->due_ms) < 0)) return;
    if (d->step == CHECK_SIM && d->firmware_probe_enabled &&
        d->firmware == ABOX_EC800_FIRMWARE_UNKNOWN &&
        (int32_t)(now - d->firmware_due_ms) >= 0) d->step = CHECK_FIRMWARE;
    d->observed = 0U;
    if (d->step == CHECK_SIM) {
        d->sim = d->registration_valid = 0U;
        d->snapshot.last_cme = 0U;
    }
    static const char *const commands[] = {
        [CHECK_SIM] = "AT+CPIN?", [CHECK_REGISTRATION] = "AT+CEREG?",
        [ENABLE_CME] = "AT+CMEE=1", [CHECK_FIRMWARE] = "AT+QGMR", [CHECK_PDP] = "AT+QIACT?"
    };
    if (ABoxEc800At_Submit(d->at, commands[d->step], d->owner,
        ABOX_EC800_PRIORITY_NORMAL, ABOX_EC800_DIAG_QUERY_TIMEOUT_MS, done, d)) d->pending = 1U;
}
void ABoxEc800Diagnostics_Get(const ABoxEc800Diagnostics *d, ABoxEc800DiagSnapshot *out)
{ if (d && out) *out = d->snapshot; }
