#ifndef BLE_GAP_H
#define BLE_GAP_H

#include <stdint.h>
#include "esp_err.h"

#define BLE_DEVICE_NAME "ESP32S3-OTA"

/* 初始化 NimBLE Host 与 GAP 参数（设备名、回调），不启动 Host 任务 */
void app_ble_gap_init(void);

/* 启动 Host 任务；host sync 后自动推导地址并开始广播 */
void app_ble_gap_start(void);

/* 获取当前广播使用的 6 字节地址（低字节在前） */
esp_err_t app_ble_gap_get_addr(uint8_t addr[6]);

#endif /* BLE_GAP_H */
