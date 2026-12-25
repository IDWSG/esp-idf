#ifndef BLE_GATT_H
#define BLE_GATT_H

#include <stdbool.h>
#include <stdint.h>

/* 与原工程 prf_otas.c 一致的 16 位 UUID */
#define OTA_SVC_UUID      0xFF50
#define OTA_CHAR_TXD_NOTIFY 0xFF51   /* Server -> Client，Notify/Indicate */
#define OTA_CHAR_RXD_WRITE  0xFF52   /* Client -> Server，Write/Write Command */
#define OTA_CHAR_VAL_READ   0xFF53   /* Server -> Client，Read 版本字符串 */
#define OTA_RXD_MAX_LEN   20
#define OTA_VERS_STR      "bleOTA v1.0"

/* BLE 配网服务：与 OTA 服务独立的第二个自定义 GATT 服务 */
#define PROV_SVC_UUID        0xFF60
#define PROV_CHAR_TXD_NOTIFY 0xFF61   /* Server -> Client，Notify：响应/状态上报 */
#define PROV_CHAR_RXD_WRITE  0xFF62   /* Client -> Server，Write/Write Command */
#define PROV_CHAR_VAL_READ   0xFF63   /* Server -> Client，Read：状态 + SSID */
#define PROV_RXD_MAX_LEN     20

/* 收到一包写入数据时回调，在 NimBLE Host 任务上下文执行，返回 0 表示接受 */
typedef int (*ota_ble_write_cb_t)(const uint8_t *data, uint16_t len);
typedef int (*prov_ble_write_cb_t)(const uint8_t *data, uint16_t len);

/* 读 0xFF63 时回调，返回写入 buf 的字节数 */
typedef int (*prov_ble_read_cb_t)(uint8_t *buf, uint16_t max_len);

struct ble_gatt_register_ctxt;

int app_ble_gatt_init(void);
void app_ble_gatt_register_cb(struct ble_gatt_register_ctxt *ctxt, void *arg);

/* 由 ble_gap 模块在对应 GAP 事件里转发 */
void app_ble_gatt_on_connect(uint16_t conn_handle);
void app_ble_gatt_on_disconnect(uint16_t conn_handle);
void app_ble_gatt_on_subscribe(uint16_t conn_handle, uint16_t attr_handle, bool cur_notify);

void ota_ble_set_write_cb(ota_ble_write_cb_t cb);
void prov_ble_set_write_cb(prov_ble_write_cb_t cb);
void prov_ble_set_read_cb(prov_ble_read_cb_t cb);

int app_ble_gatt_notify_data(uint16_t conn_handle, const uint8_t *data, uint16_t len);
int app_ble_gatt_notify_prov(uint16_t conn_handle, const uint8_t *data, uint16_t len);

#endif /* BLE_GATT_H */
