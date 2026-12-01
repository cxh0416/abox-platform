#ifndef ABOX_EC800_CERT_CLOCK_H
#define ABOX_EC800_CERT_CLOCK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ABOX_CERT_CLOCK_MODE, ABOX_CERT_CLOCK_READ, ABOX_CERT_CLOCK_SET,
    ABOX_CERT_CLOCK_VERIFY, ABOX_CERT_CLOCK_READY, ABOX_CERT_CLOCK_WAIT_NETWORK,
    ABOX_CERT_CLOCK_ERROR
} ABoxCertClockStep;

#define ABOX_CERT_CLOCK_COMMAND_SIZE 32U
typedef struct {
    uint32_t utc_seconds, sample_ms;
    uint8_t calendar[6];
    uint8_t step : 3, next : 3, mode : 2;
    uint8_t invalid_reads;
} ABoxEc800CertClock;

/* Each caller serializes commands on its own AT owner. Observe only lines
 * from that owner's active command and advance only after its terminal OK. */
void ABoxEc800CertClock_Start(ABoxEc800CertClock *clock);
const char *ABoxEc800CertClock_Command(const ABoxEc800CertClock *clock,
                                       char buffer[ABOX_CERT_CLOCK_COMMAND_SIZE]);
void ABoxEc800CertClock_Observe(ABoxEc800CertClock *clock, const char *line, uint32_t now_ms);
ABoxCertClockStep ABoxEc800CertClock_Advance(ABoxEc800CertClock *clock);

#ifdef __cplusplus
}
#endif
#endif
