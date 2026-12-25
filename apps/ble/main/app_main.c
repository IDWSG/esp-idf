#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "ble_gap.h"
#include "ble_gatt.h"
#include "ble_ota.h"
#include "ble_prov.h"
#include "app_wifi.h"

static const char *TAG = "OTA_APP";

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    app_ble_gap_init();    /* NimBLE Host 配置 + GAP 设备名 */
    app_ble_gatt_init();   /* 注册自定义 GATT 服务（须在 Host 任务启动前） */
    ble_ota_init();       /* 绑定写回调并启动 OTA 写 Flash 任务 */
    ble_prov_init();      /* 绑定配网写/读回调 + WiFi 事件回调，启动配网任务 */
    app_ble_gap_start();   /* 启动 Host 任务，同步后开始广播 */
    app_wifi_init();      /* WiFi STA 初始化，有保存凭据则自动重连 */

    ESP_LOGI(TAG, "BLE OTA + WiFi provisioning server started");
}
