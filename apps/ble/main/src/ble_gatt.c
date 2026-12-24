#include <string.h>

#include "esp_log.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ble_gatt.h"

static const char *TAG = "BLE_GATT";

static const ble_uuid16_t ota_svc_uuid    = BLE_UUID16_INIT(OTA_SVC_UUID);
static const ble_uuid16_t ota_txd_uuid    = BLE_UUID16_INIT(OTA_CHAR_TXD_NOTIFY);
static const ble_uuid16_t ota_rxd_uuid    = BLE_UUID16_INIT(OTA_CHAR_RXD_WRITE);
static const ble_uuid16_t ota_read_uuid   = BLE_UUID16_INIT(OTA_CHAR_VAL_READ);

static uint16_t ota_write_handle;
static uint16_t ota_notify_handle;
static uint16_t ota_sub_conn = BLE_HS_CONN_HANDLE_NONE;
static ota_ble_write_cb_t ota_write_cb;

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR && attr_handle == ota_write_handle) {
        uint8_t buf[OTA_RXD_MAX_LEN];
        uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
        if (len > sizeof(buf)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        int rc = ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf), &len);
        if (rc != 0) {
            return BLE_ATT_ERR_UNLIKELY;
        }

        if (ota_write_cb != NULL) {
            return ota_write_cb(buf, len) == 0 ? 0 : BLE_ATT_ERR_UNLIKELY;
        }
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        /* 只挂了 0xFF53 一个可读特征，返回版本号字符串 */
        int rc = os_mbuf_append(ctxt->om, OTA_VERS_STR, sizeof(OTA_VERS_STR) - 1);
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &ota_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &ota_txd_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_INDICATE,
                .val_handle = &ota_notify_handle,
            }, {
                .uuid = &ota_rxd_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                .val_handle = &ota_write_handle,
            }, {
                .uuid = &ota_read_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ,
            }, {
                0, /* No more characteristics in this service. */
            }
        },
    }, {
        0, /* No more services. */
    }
};

void app_ble_gatt_register_cb(struct ble_gatt_register_ctxt *ctxt, void *arg)
{
    char buf[BLE_UUID_STR_LEN];
    (void)arg;

    switch (ctxt->op) {
    case BLE_GATT_REGISTER_OP_SVC:
        ESP_LOGI(TAG, "registered service %s handle=%d",
                 ble_uuid_to_str(ctxt->svc.svc_def->uuid, buf), ctxt->svc.handle);
        break;
    case BLE_GATT_REGISTER_OP_CHR:
        ESP_LOGI(TAG, "registered chr %s def_handle=%d val_handle=%d",
                 ble_uuid_to_str(ctxt->chr.chr_def->uuid, buf),
                 ctxt->chr.def_handle, ctxt->chr.val_handle);
        break;
    case BLE_GATT_REGISTER_OP_DSC:
        ESP_LOGI(TAG, "registered dsc %s handle=%d",
                 ble_uuid_to_str(ctxt->dsc.dsc_def->uuid, buf), ctxt->dsc.handle);
        break;
    default:
        break;
    }
}

int app_ble_gatt_init(void)
{
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed: %d", rc);
        return rc;
    }
    rc = ble_gatts_add_svcs(gatt_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        return rc;
    }
    return 0;
}

void ota_ble_set_write_cb(ota_ble_write_cb_t cb)
{
    ota_write_cb = cb;
}

void app_ble_gatt_on_connect(uint16_t conn_handle)
{
    (void)conn_handle;
}

void app_ble_gatt_on_disconnect(uint16_t conn_handle)
{
    if (conn_handle == ota_sub_conn) {
        ota_sub_conn = BLE_HS_CONN_HANDLE_NONE;
    }
}

void app_ble_gatt_on_subscribe(uint16_t conn_handle, uint16_t attr_handle, bool cur_notify)
{
    if (attr_handle != ota_notify_handle) {
        return;
    }
    ota_sub_conn = cur_notify ? conn_handle : BLE_HS_CONN_HANDLE_NONE;
    ESP_LOGI(TAG, "notify %s (conn_handle=%d)", cur_notify ? "enabled" : "disabled", conn_handle);
}

int app_ble_gatt_notify_data(uint16_t conn_handle, const uint8_t *data, uint16_t len)
{
    if (conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        conn_handle = ota_sub_conn;
    }
    if (conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        return BLE_HS_ENOTCONN;
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(data, len);
    if (om == NULL) {
        return BLE_HS_ENOMEM;
    }
    return ble_gatts_notify_custom(conn_handle, ota_notify_handle, om);
}
