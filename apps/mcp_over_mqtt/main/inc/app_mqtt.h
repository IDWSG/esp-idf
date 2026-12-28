#ifndef APP_MQTT_H
#define APP_MQTT_H

#include <stdbool.h>
#include "esp_err.h"

void app_mqtt_bridge_init(const char *device_id);
bool app_mqtt_bridge_is_connected(void);
esp_err_t app_mqtt_bridge_publish_uart(const char *line, int len);

#endif /* APP_MQTT_H */
