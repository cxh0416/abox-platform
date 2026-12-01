#include "abox_enrollment_service.h"
#include "abox_mqtt_device_ca.h"
#include "abox_mqtt_device_ca_pem.h"
#include <string.h>

int ABoxEnrollmentService_RequirePsk(ABoxEnrollmentService *s,
                                    const uint8_t *ca_pem, uint32_t length)
{
    if (!s || !s->initialized) return 0;
    if (ABoxEnrollmentEc800Http_SetCaPem(&s->http, ca_pem, length) &&
        ABoxEnrollment_RequirePsk(&s->enrollment)) return 1;
    (void)ABoxEc800At_Register(s->http.at, s->http.owner, NULL, NULL);
    s->http.at = NULL;
    s->initialized = 0U;
    return 0;
}

int ABoxEnrollmentService_UseDeviceCa(ABoxEnrollmentService *s, const uint8_t *pem, uint32_t length)
{
    if (!s || !s->initialized || s->enrollment.have_request ||
        s->enrollment.state != ABOX_ENROLLMENT_WAITING ||
        !strcmp(s->http.ca_file, ABOX_MQTT_DEVICE_CA_FILE) ||
        !ABoxEnrollmentEc800Http_SetCaPem(&s->http, pem, length)) return 0;
    s->enrollment_ca_file = s->http.ca_file;
    s->enrollment_ca_pem = pem;
    s->enrollment_ca_length = (uint16_t)length;
    s->enrollment.require_psk = 0U;
    s->enrollment.device_ca = 1U;
    return 1;
}

static uint8_t finish_device_ca(ABoxEnrollmentService *s)
{
    if (!s->http.ca_verified || s->http.state != ABOX_ENROLL_HTTP_IDLE) return 0;
    s->http.ca_file = s->enrollment_ca_file;
    if (!ABoxEnrollmentEc800Http_SetCaPem(&s->http, s->enrollment_ca_pem,
                                          s->enrollment_ca_length)) {
        s->http.blocked = 1U;
        return 0;
    }
    s->checking_device_ca = 0U;
    s->http.device_ca_verified = 1U;
    return 1;
}

uint8_t ABoxEnrollmentService_PrepareDeviceCa(ABoxEnrollmentService *s)
{
    if (!s || !s->initialized || !s->enrollment_ca_file || s->http.blocked) return 0;
    if (s->http.device_ca_verified) return 1;
    if (!s->checking_device_ca) {
        if (s->http.state != ABOX_ENROLL_HTTP_IDLE || ABoxEc800At_IsBusy(s->http.at) ||
            s->http.ca_file != s->enrollment_ca_file) return 0;
        s->http.ca_file = ABOX_MQTT_DEVICE_CA_FILE;
        if (!ABoxEnrollmentEc800Http_SetCaPem(&s->http, abox_mqtt_device_ca_pem,
                                              sizeof(abox_mqtt_device_ca_pem) - 1U)) {
            s->http.ca_file = s->enrollment_ca_file;
            return 0;
        }
        s->checking_device_ca = 1U;
    }
    if (finish_device_ca(s)) return 1;
    ABoxEnrollmentEc800Http_PrepareCa(&s->http);
    return 0;
}

static int ready(void *user)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    return s->port.network_ready(s->port.user) &&
           ABoxEnrollmentEc800Http_Ready(&s->http);
}
static int identity(void *user, ABoxEnrollmentIdentity *out)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    return s->port.identity(s->port.user, out);
}
static int post(void *user, const char *url, const char *body,
                char *response, size_t capacity)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    s->port.mqtt_pause(s->port.user, 1U);
    return ABoxEnrollmentEc800Http_Post(&s->http, url, body, response, capacity);
}
static void http_done(void *user, uint16_t status, size_t length, int cleanup_ok)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    ABoxEnrollment_OnHttp(&s->enrollment, status, length, cleanup_ok,
                          s->port.now_ms(s->port.user));
}
static void cancel_http(void *user)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    ABoxEnrollmentEc800Http_Cancel(&s->http);
}
static int start_trial(void *user, const ABoxEnrollmentCredential *credential)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    return s->port.start_trial(s->port.user, credential);
}
static void cancel_trial(void *user)
{
    ABoxEnrollmentService *s = (ABoxEnrollmentService *)user;
    s->port.cancel_trial(s->port.user);
}
int ABoxEnrollmentService_Init(ABoxEnrollmentService *s, ABoxEc800At *at,
                               ABoxEc800Owner owner, const char *ca_file,
                               const char *origin,
                               const ABoxEnrollmentBuffers *buffers,
                               uint8_t tls_profile_id,
                               const ABoxEnrollmentServicePort *port)
{
    ABoxEnrollmentPort p;
    if (!s || !at || !ca_file || !origin || !buffers || !port ||
        !port->now_ms || !port->network_ready || !port->needs_enrollment ||
        !port->identity || !port->mqtt_pause || !port->start_trial ||
        !port->trial_result || !port->cancel_trial) return 0;
    memset(s, 0, sizeof(*s));
    s->port = *port;
    p = (ABoxEnrollmentPort){s, ready, identity, post, cancel_http,
                             start_trial, cancel_trial};
    /* Validate the local contract before claiming an AT event slot. */
    if (!ABoxEnrollment_Init(&s->enrollment, &p, buffers, origin) ||
        !ABoxEnrollment_SetExpectedTlsProfile(&s->enrollment,
                                               tls_profile_id) ||
        !ABoxEnrollmentEc800Http_Init(&s->http, at, owner, ca_file,
                                       http_done, s)) return 0;
    s->initialized = 1U;
    if (port->needs_enrollment(port->user)) port->mqtt_pause(port->user, 1U);
    return 1;
}
void ABoxEnrollmentService_Poll(ABoxEnrollmentService *s)
{
    int result;
    if (!s || !s->initialized) return;
    /* Unproven HTTP cleanup/CA IO cannot be retried on the same wire.
     * Signal the existing owner recovery instead of waiting forever behind
     * Http_Ready. Physical reset clears the block and preserves request ID. */
    if (s->http.blocked) {
        if (!s->http.at->quarantined) ABoxEc800At_Quarantine(s->http.at);
        return;
    }
    /* Never POST using an MQTT anchor, including on a failed trial or reset. */
    if (s->checking_device_ca) {
        if (!finish_device_ca(s)) {
            if (s->http.state == ABOX_ENROLL_HTTP_IDLE && s->port.network_ready(s->port.user))
                ABoxEnrollmentEc800Http_PrepareCa(&s->http);
            return;
        }
    }
    if (ABoxEnrollment_State(&s->enrollment) == ABOX_ENROLLMENT_TRIAL) {
        result = s->port.trial_result(s->port.user);
        if (result >= 0)
            ABoxEnrollment_TrialResult(&s->enrollment, result != 0,
                s->port.now_ms(s->port.user));
        return;
    }
    if (!s->port.needs_enrollment(s->port.user)) return;
    s->port.mqtt_pause(s->port.user, 1U);
    if (s->port.network_ready(s->port.user))
        ABoxEnrollmentEc800Http_PrepareCa(&s->http);
    ABoxEnrollment_Poll(&s->enrollment, s->port.now_ms(s->port.user));
}
ABoxEnrollmentState ABoxEnrollmentService_State(const ABoxEnrollmentService *s)
{
    return s ? ABoxEnrollment_State(&s->enrollment) : ABOX_ENROLLMENT_WAITING;
}
void ABoxEnrollmentService_Cancel(ABoxEnrollmentService *s)
{
    if (s && s->initialized) ABoxEnrollment_Cancel(&s->enrollment);
}
void ABoxEnrollmentService_AfterModemReset(ABoxEnrollmentService *s)
{
    if (!s || !s->initialized) return;
    ABoxEnrollmentEc800Http_AfterModemReset(&s->http);
    if (s->checking_device_ca) {
        s->checking_device_ca = 0U;
        s->http.ca_file = s->enrollment_ca_file;
        if (!ABoxEnrollmentEc800Http_SetCaPem(&s->http, s->enrollment_ca_pem, s->enrollment_ca_length))
            s->http.blocked = 1U;
    }
    /* Covers an HTTP state whose AT operation had already disappeared. This
     * is inert after http_done and preserves the existing request binding. */
    ABoxEnrollment_OnHttp(&s->enrollment, 0U, 0U, 1,
                          s->port.now_ms(s->port.user));
}

int ABoxEnrollmentMigration_Request(ABoxEnrollmentMigration *m, ABoxEnrollmentService *s,
    char *pending, size_t cap, const char *id, uint32_t now)
{
    size_t n;
    if (!m || !s || !s->initialized || !pending || !cap || !id ||
        m->waiting || m->active || s->http.state != ABOX_ENROLL_HTTP_IDLE || s->http.blocked) return 0;
    n = strlen(id);
    if (!n || n >= cap) return 0;
    memmove(pending, id, n + 1U);
    m->started_ms = now; m->waiting = 1U;
    return 1;
}
int ABoxEnrollmentMigration_Confirm(ABoxEnrollmentMigration *m, ABoxEnrollmentService *s,
    char *pending, size_t cap, const char *id, uint8_t admitted, uint32_t now)
{
    ABoxEnrollmentPort port;
    ABoxEnrollmentBuffers buffers;
    const char *origin;
    uint8_t profile;
    if (!m || !s || !pending || !cap || !id || !m->waiting || strcmp(pending, id)) return 0;
    m->waiting = 0U;
    memset(pending, 0, cap);
    if (!admitted || !s->initialized || s->http.blocked ||
        s->http.state != ABOX_ENROLL_HTTP_IDLE) return 0;
    port = s->enrollment.port; buffers = s->enrollment.buffers;
    origin = s->enrollment.origin; profile = s->enrollment.expected_tls_profile_id;
    if (!ABoxEnrollment_Init(&s->enrollment, &port, &buffers, origin) ||
        !ABoxEnrollment_SetExpectedTlsProfile(&s->enrollment, profile) ||
        !ABoxEnrollment_RequirePsk(&s->enrollment)) return 0;
    m->active = 1U; m->started_ms = now;
    return 1;
}
int ABoxEnrollmentMigration_Poll(ABoxEnrollmentMigration *m, ABoxEnrollmentService *s,
    char *pending, size_t cap, uint8_t trial_active, uint32_t now)
{
    uint32_t elapsed;
    if (!m || !s || !pending || !cap) return 0;
    elapsed = now - m->started_ms;
    if (m->waiting && elapsed >= ABOX_ENROLLMENT_MIGRATION_RESPONSE_MS) {
        m->waiting = 0U; memset(pending, 0, cap); return 1;
    }
    if (m->active && elapsed >= ABOX_ENROLLMENT_MIGRATION_APPROVAL_MS &&
        !trial_active && s->http.state == ABOX_ENROLL_HTTP_IDLE) {
        ABoxEnrollmentService_Cancel(s); m->active = 0U;
        s->port.mqtt_pause(s->port.user, 0U); return 2;
    }
    return 0;
}
void ABoxEnrollmentMigration_Finish(ABoxEnrollmentMigration *m)
{ if (m) m->active = 0U; }
