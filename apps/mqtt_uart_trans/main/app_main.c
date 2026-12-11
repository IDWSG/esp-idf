#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <stdio.h>
#include <string.h>


// 引入你自己的模块
#include "app_mqtt.h"
#include "app_uart.h"
#include "ble_prov.h"

static const char *TAG = "MAIN";

// 外部变量声明
extern char wifi_ssid[32];
extern char wifi_pass[64];
extern void ble_prov_notify(const char *msg);

// WiFi 连接状态标志位
static EventGroupHandle_t wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1

// WiFi 事件回调函数
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data) {
  if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (event_base == WIFI_EVENT &&
             event_id == WIFI_EVENT_STA_DISCONNECTED) {
    ESP_LOGW(TAG, "WiFi 断开或连接失败，稍后重试...");
    esp_wifi_connect();
    xEventGroupClearBits(wifi_event_group, WIFI_CONNECTED_BIT);
  } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    ESP_LOGI(TAG, "成功获取 IP 地址: " IPSTR, IP2STR(&event->ip_info.ip));
    xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
  }
}

// 初始化网络底层
static void network_init(void) {
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  wifi_event_group = xEventGroupCreate();

  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(
      IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));
}

// 连接 WiFi
static bool wifi_connect_sta(void) {
  esp_netif_t *netif = esp_netif_create_default_wifi_sta();
  if (netif == NULL) {
    ESP_LOGE(TAG, "创建网络接口失败");
    return false;
  }

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));

  wifi_config_t wifi_config = {0};
  strncpy((char *)wifi_config.sta.ssid, wifi_ssid,
          sizeof(wifi_config.sta.ssid));
  strncpy((char *)wifi_config.sta.password, wifi_pass,
          sizeof(wifi_config.sta.password));
  wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
  ESP_ERROR_CHECK(esp_wifi_start());

  ESP_LOGI(TAG, "正在连接 WiFi: %s ...", wifi_ssid);

  EventBits_t bits =
      xEventGroupWaitBits(wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                          pdFALSE, pdFALSE, pdMS_TO_TICKS(15000));

  if (bits & WIFI_CONNECTED_BIT) {
    ESP_LOGI(TAG, "WiFi 连接成功！");
    return true;
  } else {
    ESP_LOGE(TAG, "WiFi 连接超时或失败");
    return false;
  }
}

// UART 接收任务：不断读取串口，发给云端
static void uart_rx_task(void *pvParameters) {
  uint8_t rx_buf[128];
  while (1) {
    int rx_len = uart_read_data(rx_buf, sizeof(rx_buf) - 1);
    if (rx_len > 0) {
      rx_buf[rx_len] = '\0';
      ESP_LOGI(TAG, "UART 收到: %s，准备上报", rx_buf);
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

  // 2. 初始化网络底层
  network_init();

  // 3. 初始化硬件串口 (UART1 内部自环)
  uart_init();

  // 4. 启动 BLE 配网服务
  ble_prov_init();
  ESP_LOGI(TAG, "等待蓝牙接收 WiFi 信息...");
  while (!ble_prov_is_connected()) {
    vTaskDelay(pdMS_TO_TICKS(500));
  }

  ESP_LOGI(TAG, "收到 WiFi 信息，准备连接!");

  // 5. 连接 WiFi
  if (wifi_connect_sta()) {
    // 连接成功，通知手机
    ble_prov_notify("WiFi Connected! Config Success.");

    // 6. 启动 MQTT 客户端 (填你真实的 MQTT 服务器地址)
    ESP_LOGI(TAG, "启动 MQTT 客户端...");
    mqtt_app_start(
        "mqtt://192.168.43.1:1883"); //

    // 7. 启动 UART 接收任务，实现串口->MQTT的透传
    ESP_LOGI(TAG, "启动 UART 任务...");
    xTaskCreatePinnedToCore(uart_rx_task, "uart_rx_task", 4096, NULL, 5, NULL,
                            1);

    ESP_LOGI(TAG, "所有任务已启动，系统进入透传模式!");
  } else {
    ble_prov_notify("WiFi Connect Failed! Please reset.");
    ESP_LOGE(TAG, "系统挂起，请按 RST 重启重试。");
  }
}