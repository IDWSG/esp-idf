#ifndef BLE_PROV_H
#define BLE_PROV_H

#include <stdint.h>
#include "app_wifi.h"

/*
 * BLE 配网协议（GATT 服务注册与 UUID 见 ble_gatt.h 的 0xFF60 服务）：
 *   0xFF61 Notify : 命令响应 + WiFi 连接状态上报
 *   0xFF62 Write  : 配网命令/数据（Client -> Server）
 *   0xFF63 Read   : 当前状态 [state, ssid_len, ssid...]
 *
 * 帧格式与 OTA 保持一致：20 字节定长
 *   [0..1]   cmd / evt（大端）
 *   [2..17]  payload（各命令自行解释）
 *   [18..19] CRC16/MODBUS（小端），覆盖前 18 字节
 *
 * 响应/事件帧 payload 统一布局：
 *   [2]      result（0=OK，非 0 为 PROV_ERR_* 或 WiFi 失败原因）
 *   [3]      WiFi 状态（app_wifi_state_t）
 *   [4]      reason（断开原因，或 0）
 *   [5..17]  附加 ASCII（IP 字符串或 SSID，0 填充）
 */

#define PROV_PKT_LEN           20
#define PROV_DATA_PER_FRAME    14   /* 20 - 2(cmd) - 2(seq) - 2(crc) */

/* 请求命令（帧 [0..1]，大端） */
#define PROV_CMD_START         0xFF21 /* payload[0]=ssid_len, [1]=pwd_len */
#define PROV_CMD_DATA          0xFF22 /* payload[0..1]=seq, [2..15]=14B 数据 */
#define PROV_CMD_END           0xFF23 /* 结束分包并触发连接 */
#define PROV_CMD_RESET         0xFF24 /* 清除已保存凭据并断开 */
#define PROV_CMD_STATUS        0xFF25 /* 查询当前状态 */

/* 设备主动上报（Notify）事件 */
#define PROV_EVT_WIFI          0xFF26 /* WiFi 状态变化（连接中/已连接/失败） */

/* result 错误码（与 pro 协议层约定，0 表示成功） */
#define PROV_OK                0x00
#define PROV_ERR_CRC           0x01
#define PROV_ERR_PKT_LEN       0x02
#define PROV_ERR_STATE         0x03
#define PROV_ERR_PARAM         0x04
#define PROV_ERR_SEQ           0x05
#define PROV_ERR_NVS           0x06
#define PROV_ERR_WIFI          0x07
#define PROV_ERR_UNKNOWN_CMD   0x08

/* 初始化：注册 GATT 写/读回调并创建处理任务 */
void ble_prov_init(void);

/* 由 app_main 的 WiFi 事件回调转发，用于 BLE Notify 上报配网状态 */
void ble_prov_on_wifi_evt(app_wifi_state_t state, uint8_t reason, const char *ip);

#endif /* BLE_PROV_H */
