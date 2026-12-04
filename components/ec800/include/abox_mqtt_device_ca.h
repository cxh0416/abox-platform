#ifndef ABOX_MQTT_DEVICE_CA_H
#define ABOX_MQTT_DEVICE_CA_H

#include <string.h>

#define ABOX_MQTT_DEVICE_CA_PROFILE "broker-rsa-v1"
#define ABOX_MQTT_DEVICE_HOST "mqtt-device.zxwl.ntiov.com"
#define ABOX_MQTT_DEVICE_PRIMARY_HOST "mqtt.abox.ntiov.com"
#define ABOX_MQTT_DEVICE_FORMER_PRIMARY_HOST "abox-mqtt.zxwl.ntiov.com"
#define ABOX_MQTT_DEVICE_PORT 19688U
#define ABOX_MQTT_DEVICE_CA_FILE "UFS:mqtt_device_ca_v1.pem"

static inline int ABoxMqttDeviceCa_IsHost(const char *host)
{
    return host && (!strcmp(host, ABOX_MQTT_DEVICE_HOST) ||
                    !strcmp(host, ABOX_MQTT_DEVICE_FORMER_PRIMARY_HOST) ||
                    !strcmp(host, ABOX_MQTT_DEVICE_PRIMARY_HOST));
}

#endif
