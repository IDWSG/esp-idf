#pragma once
#include <stdbool.h>
#include "esp_err.h"

// 传入 WiFi 名称和密码的格式，我们约定为 "SSID,Password" 字符串
// 例如： "MyPhoneHotspot,12345678"
void ble_prov_init(void);
bool ble_prov_is_connected(void);