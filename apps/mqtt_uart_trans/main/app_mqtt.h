#pragma once
#include <stdint.h>
#include "esp_err.h"

#define TOPIC_MOSI "/topic/mosi" // 云平台下发 (下行报文)
#define TOPIC_MISO "/topic/miso" // ESP32 上报 (上行报文)

void mqtt_app_start(const char *broker_uri);
// 供 UART 任务调用，把串口数据发到云端
void mqtt_publish_uplink(const char *data, int len);