#include "app_mqtt.h"
#include "app_uart.h"
#include "esp_log.h"
#include "mqtt_client.h"
#include "protocol_examples_common.h"


static const char *TAG = "MQTT_APP";
static esp_mqtt_client_handle_t client;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data) {
  esp_mqtt_event_handle_t event = event_data;

  switch ((esp_mqtt_event_id_t)event_id) {
  case MQTT_EVENT_CONNECTED:
    ESP_LOGI(TAG, "MQTT 连接成功!");
    // 订阅下行主题 MOSI
    esp_mqtt_client_subscribe(client, TOPIC_MOSI, 0);
    ESP_LOGI(TAG, "已订阅主题: %s", TOPIC_MOSI);
    break;

  case MQTT_EVENT_DISCONNECTED:
    ESP_LOGW(TAG, "MQTT 断开连接");
    break;

  case MQTT_EVENT_DATA:
    ESP_LOGI(TAG, "收到云平台下发报文, Topic: %.*s", event->topic_len,
             event->topic);
    ESP_LOGI(TAG, "Payload: %.*s", event->data_len, event->data);
    // 将云平台下发的数据写入串口（因为内部自环，串口任务会马上读到并回传）
    uart_write_data((const uint8_t *)event->data, event->data_len);
    break;

  default:
    break;
  }
}

void mqtt_app_start(void) {
  esp_mqtt_client_config_t mqtt_cfg = {
      .broker.address.uri = CONFIG_EXAMPLE_MQTT_BROKER_URI,
      // 如果是连局域网无密码的服务器，不需要证书；如果有密码，可以在这里加
      // .credentials
  };

  client = esp_mqtt_client_init(&mqtt_cfg);
  esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler,
                                 NULL);
  esp_mqtt_client_start(client);
}

void mqtt_publish_uplink(const char *data, int len) {
  if (client) {
    // 发送到 MISO 主题
    esp_mqtt_client_publish(client, TOPIC_MISO, data, len, 0, 0);
  }
}