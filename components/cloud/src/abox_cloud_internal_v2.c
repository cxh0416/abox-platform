#include "abox_cloud_internal_v2.h"
#include "abox_mqtt_device_ca.h"

#include <string.h>

int ABoxCloudRequestId_Valid(const char *value, size_t capacity)
{
    size_t i;
    if (!value || !capacity || value[0] == '\0') return 0;
    for (i = 0U; i < capacity; ++i) {
        uint8_t ch = (uint8_t)value[i];
        if (ch == '\0') return 1;
        if (ch < 0x21U || ch > 0x7EU) return 0;
    }
    return 0;
}

void ABoxCloudRequestId_ExtractRaw(const char *payload, size_t length,
                                   char *output, size_t capacity)
{
    static const char key[] = "\"requestId\"";
    size_t i;
    if (!output || !capacity) return;
    output[0] = '\0';
    if (!payload || length < sizeof(key)) return;
    for (i = 0U; i + sizeof(key) - 1U < length; ++i) {
        size_t pos, used = 0U;
        if (memcmp(payload + i, key, sizeof(key) - 1U) != 0) continue;
        pos = i + sizeof(key) - 1U;
        while (pos < length && (payload[pos] == ' ' || payload[pos] == '\t' ||
               payload[pos] == '\r' || payload[pos] == '\n' || payload[pos] == ':')) ++pos;
        if (pos >= length || payload[pos++] != '"') return;
        while (pos < length && payload[pos] != '"' && used < capacity - 1U) {
            if (payload[pos] == '\\') {
                output[0] = '\0';
                return;
            }
            output[used++] = payload[pos++];
        }
        output[used] = '\0';
        if (!ABoxCloudRequestId_Valid(output, capacity)) output[0] = '\0';
        return;
    }
}

ABoxCloudInternalV2Status ABoxCloudInternalV2_Read(cJSON *root,
    const char *expected_product, size_t request_id_capacity,
    ABoxCloudInternalV2Policy policy, ABoxCloudInternalV2Fields *fields)
{
    cJSON *version, *timestamp, *data, *product, *id;
    cJSON *(*item)(const cJSON *, const char *) =
        policy == ABOX_INTERNAL_V2_TYPED_TIMESTAMP_COMPAT ?
        cJSON_GetObjectItem : cJSON_GetObjectItemCaseSensitive;
    if (!fields) return ABOX_INTERNAL_V2_INVALID_DATA;
    memset(fields, 0, sizeof(*fields));
    data = item(root, "data");
    if (!cJSON_IsObject(data)) return ABOX_INTERNAL_V2_INVALID_DATA;
    id = item(data, "requestId");
    if (!request_id_capacity || !cJSON_IsString(id) || !id->valuestring ||
        (policy == ABOX_INTERNAL_V2_TYPED_TIMESTAMP_COMPAT ?
         strlen(id->valuestring) >= request_id_capacity :
         !ABoxCloudRequestId_Valid(id->valuestring, request_id_capacity)))
        return ABOX_INTERNAL_V2_INVALID_ID;
    fields->request_id = id->valuestring;
    version = item(root, "version");
    timestamp = item(root, "timestamp");
    if (!cJSON_IsString(version) || strcmp(version->valuestring, "2.0") ||
        (policy == ABOX_INTERNAL_V2_TYPED_TIMESTAMP_COMPAT && !cJSON_IsNumber(timestamp)))
        return ABOX_INTERNAL_V2_INVALID_VERSION_TIMESTAMP;
    fields->command = item(data, "command");
    fields->params = item(data, "params");
    if (!cJSON_IsString(fields->command)) return ABOX_INTERNAL_V2_INVALID_COMMAND;
    if (policy == ABOX_INTERNAL_V2_STRICT && !cJSON_IsObject(fields->params))
        return ABOX_INTERNAL_V2_INVALID_PARAMS;
    product = item(data, "product");
    if (expected_product && product &&
        (!cJSON_IsString(product) || strcmp(product->valuestring, expected_product)))
        return ABOX_INTERNAL_V2_INVALID_PRODUCT;
    return ABOX_INTERNAL_V2_OK;
}

int ABoxCloudInternalV2_Open(const char *payload, size_t length,
                             const char *expected_product,
                             size_t request_id_capacity,
                             ABoxCloudInternalV2Envelope *envelope)
{
    ABoxCloudInternalV2Fields fields;
    if (!envelope) return 0;
    memset(envelope, 0, sizeof(*envelope));
    if (!payload || !request_id_capacity) return 0;
    envelope->root = cJSON_ParseWithLength(payload, length);
    if (!envelope->root) return 0;
    if (ABoxCloudInternalV2_Read(envelope->root, expected_product, request_id_capacity,
            ABOX_INTERNAL_V2_STRICT, &fields) != ABOX_INTERNAL_V2_OK) {
        ABoxCloudInternalV2_Close(envelope);
        return 0;
    }
    envelope->params = fields.params;
    envelope->request_id = fields.request_id;
    envelope->command = fields.command;
    return 1;
}

void ABoxCloudInternalV2_Close(ABoxCloudInternalV2Envelope *envelope)
{
    if (!envelope) return;
    cJSON_Delete(envelope->root);
    memset(envelope, 0, sizeof(*envelope));
}

/* Reject duplicate fields and unsafe modem command strings before staging. */
static const cJSON *unique_item(const cJSON *object, const char *name)
{
    const cJSON *item, *found = NULL;
    if (!cJSON_IsObject(object)) return NULL;
    for (item = object->child; item; item = item->next) {
        if (item->string && strcmp(item->string, name) == 0) {
            if (found) return NULL;
            found = item;
        }
    }
    return found;
}
static int mqtt_text(const cJSON *item, size_t max, int vid)
{
    size_t n = 0U;
    const unsigned char *p;
    if (!cJSON_IsString(item) || !item->valuestring) return 0;
    for (p = (const unsigned char *)item->valuestring; *p; ++p) {
        if (++n > max || *p < 33U || *p > 126U || *p == '"' || *p == '\\' ||
            (vid && !((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
                      (*p >= '0' && *p <= '9') || *p == '_' || *p == '-'))) return 0;
    }
    return n != 0U;
}
static int mqtt_candidate(const cJSON *params, ABoxCloudMqttTlsCandidate *out, int device_ca)
{
    const cJSON *vid, *host, *user, *password, *port, *tls, *profile;
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    vid = unique_item(params, "vid"); host = unique_item(params, "host");
    user = unique_item(params, "username"); password = unique_item(params, "password");
    port = unique_item(params, "port"); tls = unique_item(params, "tlsEnabled");
    profile = unique_item(params, "tlsProfileId");
    if (!device_ca || cJSON_GetObjectItemCaseSensitive(params, "vid") ||
        cJSON_GetObjectItemCaseSensitive(params, "username") ||
        cJSON_GetObjectItemCaseSensitive(params, "password")) {
        if (!mqtt_text(vid, 31U, 1) || !mqtt_text(user, 31U, 0) ||
            !mqtt_text(password, 63U, 0)) return 0;
    }
    if (!mqtt_text(host, 63U, 0) ||
        !cJSON_IsTrue(tls) || !cJSON_IsNumber(port) ||
        port->valuedouble < 1 || port->valuedouble > 65535 ||
        port->valuedouble != (double)(uint16_t)port->valuedouble ||
        !cJSON_IsNumber(profile) || profile->valuedouble < 0 || profile->valuedouble > 255 ||
        profile->valuedouble != (double)(uint8_t)profile->valuedouble) return 0;
    if (device_ca) {
        const cJSON *ca = unique_item(params, "mqttCaProfile");
        if (!cJSON_IsString(ca) || strcmp(ca->valuestring, ABOX_MQTT_DEVICE_CA_PROFILE) ||
            strcmp(host->valuestring, ABOX_MQTT_DEVICE_HOST) || port->valuedouble != ABOX_MQTT_DEVICE_PORT ||
            cJSON_GetObjectItemCaseSensitive(params, "psk") ||
            cJSON_GetObjectItemCaseSensitive(params, "pskSecret") ||
            cJSON_GetObjectItemCaseSensitive(params, "pskIdentity") ||
            cJSON_GetObjectItemCaseSensitive(params, "pskGeneration")) return 0;
    } else if (cJSON_GetObjectItemCaseSensitive(params, "mqttCaProfile") ||
               !strcmp(host->valuestring, ABOX_MQTT_DEVICE_HOST)) return 0;
    out->vid = vid ? vid->valuestring : NULL;
    out->host = host->valuestring;
    out->username = user ? user->valuestring : NULL;
    out->password = password ? password->valuestring : NULL;
    out->device_ca = (uint8_t)device_ca;
    out->port = (uint16_t)port->valuedouble; out->tls_profile_id = (uint8_t)profile->valuedouble;
    return 1;
}

int ABoxCloudInternalV2_MqttTlsCandidate(const cJSON *params, ABoxCloudMqttTlsCandidate *out)
{
    return mqtt_candidate(params, out, 0);
}

int ABoxCloudInternalV2_DeviceCaCandidate(const cJSON *params, ABoxCloudMqttTlsCandidate *out)
{
    return mqtt_candidate(params, out, 1);
}

int ABoxCloudInternalV2_BindDeviceCaIdentity(ABoxCloudMqttTlsCandidate *candidate,
    const char *vid, const char *username, const char *password)
{
    if (!candidate || !candidate->device_ca || !vid || !*vid || !username || !*username ||
        !password || !*password) return 0;
    if (candidate->vid || candidate->username || candidate->password) {
        if (!candidate->vid || !candidate->username || !candidate->password ||
            strcmp(candidate->vid, vid) || strcmp(candidate->username, username) ||
            strcmp(candidate->password, password)) return 0;
    }
    candidate->vid = vid;
    candidate->username = username;
    candidate->password = password;
    return 1;
}

int ABoxCloudInternalV2_PskCredentials(const cJSON *params, ABoxTlsCredentials *output)
{
    const cJSON *identity = cJSON_GetObjectItemCaseSensitive(params, "identity");
    const cJSON *secret = cJSON_GetObjectItemCaseSensitive(params, "secret");
    const cJSON *generation = cJSON_GetObjectItemCaseSensitive(params, "generation");
    memset(output, 0, sizeof(*output));
    if (!cJSON_IsString(identity) || strlen(identity->valuestring) >= sizeof(output->identity) ||
        !cJSON_IsString(secret) || strlen(secret->valuestring) != 32U ||
        !cJSON_IsNumber(generation) || generation->valuedouble < 1 ||
        generation->valuedouble > 4294967295.0 ||
        generation->valuedouble != (uint32_t)generation->valuedouble) return 0;
    output->mode = ABOX_TLS_AUTH_PSK;
    output->generation = (uint32_t)generation->valuedouble;
    strcpy(output->identity, identity->valuestring);
    strcpy(output->secret, secret->valuestring);
    if (ABoxTlsCredentials_Valid(output)) return 1;
    memset(output, 0, sizeof(*output));
    return 0;
}
