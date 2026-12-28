#ifndef BLE_GAP_H
#define BLE_GAP_H

#include "esp_err.h"

#define BLE_DEVICE_NAME CONFIG_MCP_BLE_DEVICE_NAME

void app_ble_gap_init(void);
void app_ble_gap_start(void);
esp_err_t app_ble_gap_get_addr(uint8_t addr[6]);

#endif /* BLE_GAP_H */
