#include "app_mqtt.h"
#include "app_uart.h"
#include "ble_prov.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <string.h>


static const char *TAG = "MAIN";

// 假设 WiFi 连上后要通知 BLE 手机
extern void ble_prov_notify(const char *msg);
extern char wifi_ssid[32];
extern char wifi_pass[64];

// 连接WiFi
static void wifi_init_sta(void) {
  esp_netif_create_default_wifi_sta();
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  esp_wifi_init(&cfg);

  wifi_config_t wifi_config = {0};
  strncpy((char *)wifi_config.sta.ssid, wifi_ssid,
          sizeof(wifi_config.sta.ssid));
  strncpy((char *)wifi_config.sta.password, wifi_pass,
          sizeof(wifi_config.sta.password));

  esp_wifi_set_mode(WIFI_MODE_STA);
  esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
  esp_wifi_start();

  ESP_LOGI(TAG, "正在连接 WiFi: %s ...", wifi_ssid);
  esp_wifi_connect();
}

static void uart_rx_task(void *pvParameters) {
  uint8_t rx_buf[128];
  while (1) {
    int rx_len = uart_read_data(rx_buf, sizeof(rx_buf) - 1);
    if (rx_len > 0) {
      rx_buf[rx_len] = '\0';
      ESP_LOGI(TAG, "UART 收到: %s", rx_buf);
      mqtt_publish_uplink((const char *)rx_buf, rx_len);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

void app_main(void) {
  ESP_LOGI(TAG, "启动系统...");

  // 1. 初始化 NVS
  esp_err_t ret = nvs_flash_init();
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
      ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }
  ESP_ERROR_CHECK(ret);

  // 2. 初始化硬件串口
  uart_init();

  // 3. 启动 BLE 配网服务
  ble_prov_init();

  // 4. 阻塞等待手机通过蓝牙发来 WiFi 密码
  ESP_LOGI(TAG, "等待蓝牙接收 WiFi 信息...");
  while (!ble_prov_is_connected()) {
    vTaskDelay(pdMS_TO_TICKS(500));
  }
  ESP_LOGI(TAG, "收到 WiFi 信息，准备连接!");

  // 5. 连接 WiFi
  wifi_init_sta();

  // 等 WiFi 连接成功
  vTaskDelay(pdMS_TO_TICKS(5000));

  // 6. 通知手机连接成功
  ble_prov_notify("WiFi Connected! Config Success.");

  // 7. 启动 MQTT 和 UART 任务
  mqtt_app_start("mqtt://192.168.43.1:1883");
  xTaskCreatePinnedToCore(uart_rx_task, "uart_rx_task", 4096, NULL, 5, NULL, 1);
}