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

/* 收到一包写入数据时回调，在 NimBLE Host 任务上下文执行，返回 0 表示接受 */
typedef int (*ota_ble_write_cb_t)(const uint8_t *data, uint16_t len);

struct ble_gatt_register_ctxt;

int app_ble_gatt_init(void);
void app_ble_gatt_register_cb(struct ble_gatt_register_ctxt *ctxt, void *arg);

/* 由 ble_gap 模块在对应 GAP 事件里转发 */
void app_ble_gatt_on_connect(uint16_t conn_handle);
void app_ble_gatt_on_disconnect(uint16_t conn_handle);
void app_ble_gatt_on_subscribe(uint16_t conn_handle, uint16_t attr_handle, bool cur_notify);

void ota_ble_set_write_cb(ota_ble_write_cb_t cb);
int app_ble_gatt_notify_data(uint16_t conn_handle, const uint8_t *data, uint16_t len);

#endif /* BLE_GATT_H */
