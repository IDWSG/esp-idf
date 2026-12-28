#ifndef BLE_PROV_H
#define BLE_PROV_H

#include <stdint.h>
#include "app_wifi.h"

/*
 * BLE WiFi 配网协议（GATT 服务 0xFF60，UUID 与 apps/ble 保持一致）：
 *   0xFF61 Notify : 配网结果与 WiFi 状态（纯 ASCII 文本）
 *   0xFF62 Write  : 一次写入 WiFi 凭据（Client -> Server）
 *   0xFF63 Read   : 当前状态文本 "STATE:<状态> IP:<IP>"
 *
 * 写 0xFF62 数据格式（无 CRC、无分包，直接发）：
 *   [0]       ssid_len (1..32)
 *   [1..sl]   ssid ASCII
 *   [sl+1..]  password ASCII (0..64 字节，由剩余长度推出)
 *
 * 特例：单字节 0x00 表示清除已保存的 WiFi 凭据并断开。
 * 提示：默认 BLE ATT MTU=23 时单包有效载荷最多 20 字节，
 *       SSID+密码过长时需手机端先协商更大 MTU 或使用 Write Long。
 */

#define PROV_MAX_LEN (1 + APP_WIFI_SSID_MAX + APP_WIFI_PASS_MAX) /* 97 */

/* 初始化：注册 GATT 写/读回调并创建处理任务 */
void ble_prov_init(void);

/* 由 app_main 的 WiFi 事件回调转发，用于 BLE Notify 上报配网状态 */
void ble_prov_on_wifi_evt(app_wifi_state_t state, uint8_t reason, const char *ip);

#endif /* BLE_PROV_H */
