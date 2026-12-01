#include "abox_ec800_cert_clock.h"
#include "abox_clock.h"
#include <string.h>

void ABoxEc800CertClock_Start(ABoxEc800CertClock *c)
{
    *c = (ABoxEc800CertClock){.step = ABOX_CERT_CLOCK_MODE, .next = ABOX_CERT_CLOCK_ERROR};
}

const char *ABoxEc800CertClock_Command(const ABoxEc800CertClock *c,
                                       char buffer[ABOX_CERT_CLOCK_COMMAND_SIZE])
{
    switch (c->step) {
    case ABOX_CERT_CLOCK_MODE: return "AT+CTZU?";
    case ABOX_CERT_CLOCK_READ:
    case ABOX_CERT_CLOCK_WAIT_NETWORK:
    case ABOX_CERT_CLOCK_VERIFY: return "AT+CCLK?";
    case ABOX_CERT_CLOCK_SET: {
        static const char format[ABOX_CERT_CLOCK_COMMAND_SIZE] = "AT+CCLK=\"00/00/00,00:00:00+00\"";
        char *date = buffer + sizeof("AT+CCLK=\"") - 1U;
        memcpy(buffer, format, sizeof(format));
        for (unsigned i = 0; i < sizeof(c->calendar); ++i) {
            date[3U * i] = (char)('0' + c->calendar[i] / 10U);
            date[3U * i + 1U] = (char)('0' + c->calendar[i] % 10U);
        }
        return buffer;
    }
    default: return NULL;
    }
}

void ABoxEc800CertClock_Observe(ABoxEc800CertClock *c, const char *line, uint32_t now)
{
    uint64_t utc;
    if (c->step == ABOX_CERT_CLOCK_MODE && !strncmp(line, "+CTZU:", 6U)) {
        const char *mode = line + 6;
        while (*mode == ' ') ++mode;
        c->next = ABOX_CERT_CLOCK_ERROR;
        if (!strcmp(mode, "0") || !strcmp(mode, "1") || !strcmp(mode, "3")) {
            c->mode = (uint8_t)(*mode - '0');
            c->next = ABOX_CERT_CLOCK_READ;
        }
        return;
    }
    if ((c->step != ABOX_CERT_CLOCK_READ && c->step != ABOX_CERT_CLOCK_WAIT_NETWORK &&
         c->step != ABOX_CERT_CLOCK_VERIFY) || strncmp(line, "+CCLK: \"", 8U)) return;
    c->next = c->step == ABOX_CERT_CLOCK_VERIFY ? ABOX_CERT_CLOCK_ERROR : ABOX_CERT_CLOCK_WAIT_NETWORK;
    if (!ABoxClock_ParseCCLK(line, c->mode == 3U, &utc)) return;
    const char *date = line + 8;
    uint32_t seconds = (uint32_t)(utc / 1000U);
    int zero_offset = !strcmp(date + 17, "+00\"");
    if (c->step == ABOX_CERT_CLOCK_VERIFY) {
        /* Allow the RTC to tick, including across midnight and a tick wrap. */
        if (zero_offset && seconds >= c->utc_seconds &&
            seconds - c->utc_seconds <= (uint32_t)(now - c->sample_ms) / 1000U + 1U)
            c->next = ABOX_CERT_CLOCK_READY;
    } else if (zero_offset || c->mode == 3U) {
        c->next = ABOX_CERT_CLOCK_READY;
    } else if (c->mode == 1U) {
        /* In mode 1 the six calendar fields already express UTC. Only the
         * suffix changes. Mode 3 supplies local fields with their offset. */
        for (unsigned i = 0; i < sizeof(c->calendar); ++i)
            c->calendar[i] = (uint8_t)((date[3U * i] - '0') * 10 + (date[3U * i + 1U] - '0'));
        c->utc_seconds = seconds;
        c->sample_ms = now;
        c->next = ABOX_CERT_CLOCK_SET;
    } else {
        c->next = ABOX_CERT_CLOCK_ERROR; /* Manual clock with ambiguous offset. */
    }
}

ABoxCertClockStep ABoxEc800CertClock_Advance(ABoxEc800CertClock *c)
{
    c->step = c->step == ABOX_CERT_CLOCK_SET ? ABOX_CERT_CLOCK_VERIFY : c->next;
    c->next = c->step == ABOX_CERT_CLOCK_READ || c->step == ABOX_CERT_CLOCK_WAIT_NETWORK
                  ? ABOX_CERT_CLOCK_WAIT_NETWORK : ABOX_CERT_CLOCK_ERROR;
    return (ABoxCertClockStep)c->step;
}
