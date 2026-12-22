#include "esp_log.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "OTA_BLE";

// OTA特征和服务 uuid
static const ble_uuid16_t ota_svc_uuid   = BLE_UUID16_INIT(0xFF00);
static const ble_uuid16_t ota_write_uuid = BLE_UUID16_INIT(0xFF01);
static const ble_uuid16_t ota_notify_uuid = BLE_UUID16_INIT(0xFF02);

// GATT服务表
static const struct ble_gatt_svc_def gatt_svcs[] = {};
