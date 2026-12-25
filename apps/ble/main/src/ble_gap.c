#include <assert.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "ble_gap.h"
#include "ble_gatt.h"
#include "ble_ota.h"

static const char *TAG = "BLE_GAP";
static uint8_t own_addr_type;
static int gap_event_cb(struct ble_gap_event *event, void *arg);

void ble_store_config_init(void);

static void ble_advertise(void)
{
    struct ble_hs_adv_fields fields = {0};
    struct ble_gap_adv_params adv_params = {0};
    int rc;

    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.tx_pwr_lvl_is_present = 1;
    fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;

    fields.name = (uint8_t *)BLE_DEVICE_NAME;
    fields.name_len = strlen(BLE_DEVICE_NAME);
    fields.name_is_complete = 1;

    static const ble_uuid16_t adv_uuids16[] = {
        BLE_UUID16_INIT(OTA_SVC_UUID),
        BLE_UUID16_INIT(PROV_SVC_UUID)
    };
    fields.uuids16 = adv_uuids16;
    fields.num_uuids16 = 2;
    fields.uuids16_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_set_fields failed: %d", rc);
        return;
    }

    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, gap_event_cb, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gap_adv_start failed: %d", rc);
        return;
    }
    ESP_LOGI(TAG, "advertising started");
}

static void ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_util_ensure_addr failed: %d", rc);
        return;
    }

    rc = ble_hs_id_infer_auto(0, &own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_id_infer_auto failed: %d", rc);
        return;
    }

    uint8_t addr_val[6] = {0};
    rc = ble_hs_id_copy_addr(own_addr_type, addr_val, NULL);
    if (rc == 0) {
        ESP_LOGI(TAG, "BLE address %02X:%02X:%02X:%02X:%02X:%02X (type=%d)",
                 addr_val[5], addr_val[4], addr_val[3],
                 addr_val[2], addr_val[1], addr_val[0], own_addr_type);
    }

    ble_advertise();
}

static void ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE host reset, reason=%d", reason);
}

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        ESP_LOGI(TAG, "connect %s, status=%d, conn_handle=%d",
                 event->connect.status == 0 ? "ok" : "failed",
                 event->connect.status, event->connect.conn_handle);
        if (event->connect.status == 0) {
            app_ble_gatt_on_connect(event->connect.conn_handle);
        } else {
            ble_advertise();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnect, reason=0x%x", event->disconnect.reason);
        app_ble_gatt_on_disconnect(event->disconnect.conn.conn_handle);
        ble_ota_on_disconnect();
        ble_advertise();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        ble_advertise();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        ESP_LOGI(TAG, "subscribe, conn_handle=%d attr_handle=%d notify=%d",
                 event->subscribe.conn_handle, event->subscribe.attr_handle,
                 event->subscribe.cur_notify);
        app_ble_gatt_on_subscribe(event->subscribe.conn_handle,
                              event->subscribe.attr_handle,
                              event->subscribe.cur_notify != 0);
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "mtu updated, conn_handle=%d mtu=%d",
                 event->mtu.conn_handle, event->mtu.value);
        return 0;

    case BLE_GAP_EVENT_CONN_UPDATE:
        ESP_LOGI(TAG, "conn params updated, status=%d", event->conn_update.status);
        return 0;

    default:
        return 0;
    }
}

static void ble_host_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "BLE host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void app_ble_gap_init(void)
{
    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(ret));
        assert(false);
    }

    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_hs_cfg.gatts_register_cb = app_ble_gatt_register_cb;
    ble_hs_cfg.store_status_cb = NULL;

    ble_svc_gap_init();

    int rc = ble_svc_gap_device_name_set(BLE_DEVICE_NAME);
    assert(rc == 0);
}

void app_ble_gap_start(void)
{
    ble_store_config_init();
    nimble_port_freertos_init(ble_host_task);
    ESP_LOGI(TAG, "GAP started, device name: %s", BLE_DEVICE_NAME);
}

esp_err_t app_ble_gap_get_addr(uint8_t addr[6])
{
    return ble_hs_id_copy_addr(own_addr_type, addr, NULL) == 0 ? ESP_OK : ESP_FAIL;
}
