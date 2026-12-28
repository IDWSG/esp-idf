#ifndef BLE_GATT_H
#define BLE_GATT_H

#include <stdbool.h>
#include <stdint.h>

/* 与 apps/ble 配网服务保持一致的 16 位 UUID */
#define PROV_SVC_UUID        0xFF60
#define PROV_CHAR_TXD_NOTIFY 0xFF61
#define PROV_CHAR_RXD_WRITE  0xFF62
#define PROV_CHAR_VAL_READ   0xFF63
#define PROV_RXD_MAX_LEN     64

typedef int (*prov_ble_write_cb_t)(const uint8_t *data, uint16_t len);
typedef int (*prov_ble_read_cb_t)(uint8_t *buf, uint16_t max_len);

struct ble_gatt_register_ctxt;

int app_ble_gatt_init(void);
void app_ble_gatt_register_cb(struct ble_gatt_register_ctxt *ctxt, void *arg);

void app_ble_gatt_on_connect(uint16_t conn_handle);
void app_ble_gatt_on_disconnect(uint16_t conn_handle);
void app_ble_gatt_on_subscribe(uint16_t conn_handle, uint16_t attr_handle, bool cur_notify);

void prov_ble_set_write_cb(prov_ble_write_cb_t cb);
void prov_ble_set_read_cb(prov_ble_read_cb_t cb);

int app_ble_gatt_notify_prov(uint16_t conn_handle, const uint8_t *data, uint16_t len);

#endif /* BLE_GATT_H */
