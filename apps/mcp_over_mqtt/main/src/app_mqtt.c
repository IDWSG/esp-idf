#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "mqtt_client.h"

#include "app_config.h"
#include "app_mqtt.h"
#include "app_uart.h"

static const char *TAG = "APP_MQTT";
static esp_mqtt_client_handle_t s_client;
static volatile bool s_connected;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        s_connected = true;
        ESP_LOGI(TAG, "UART MQTT bridge connected");
        int msg_id = esp_mqtt_client_subscribe(s_client, APP_TOPIC_UART_DOWN, 1);
        ESP_LOGI(TAG, "subscribed %s, msg_id=%d", APP_TOPIC_UART_DOWN, msg_id);
        break;

    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        ESP_LOGW(TAG, "UART MQTT bridge disconnected");
        break;

    case MQTT_EVENT_DATA:
        if (event->topic_len == strlen(APP_TOPIC_UART_DOWN) &&
            strncmp(event->topic, APP_TOPIC_UART_DOWN, event->topic_len) == 0) {
            ESP_LOGI(TAG, "MQTT -> UART1 (%d bytes)", event->data_len);
            app_uart_write((const uint8_t *)event->data, event->data_len);
            /* 保证终端换行可读 */
            if (event->data_len == 0 ||
                event->data[event->data_len - 1] != '\n') {
                const uint8_t nl[2] = {'\r', '\n'};
                app_uart_write(nl, sizeof(nl));
            }
        }
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT error type=%d", event->error_handle->error_type);
        break;

    default:
        break;
    }
}

void app_mqtt_bridge_init(const char *device_id)
{
    char client_id[APP_DEVICE_ID_LEN + 16];
    snprintf(client_id, sizeof(client_id), "%s_uart", device_id);

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = APP_BROKER_URI,
        .session.protocol_ver = MQTT_PROTOCOL_V_5,
        .session.keepalive = 30,
        .credentials.client_id = client_id,
    };
    if (APP_MQTT_USER[0] != '\0') {
        cfg.credentials.username = APP_MQTT_USER;
    }
    if (APP_MQTT_PASS[0] != '\0') {
        cfg.credentials.authentication.password = APP_MQTT_PASS;
    }

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "esp_mqtt_client_init failed");
        return;
    }
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                                   mqtt_event_handler, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_client));
    ESP_LOGI(TAG, "connecting to %s as %s", APP_BROKER_URI, client_id);
}

bool app_mqtt_bridge_is_connected(void)
{
    return s_connected;
}

esp_err_t app_mqtt_bridge_publish_uart(const char *line, int len)
{
    if (s_client == NULL || !s_connected) {
        return ESP_ERR_INVALID_STATE;
    }
    int msg_id = esp_mqtt_client_publish(s_client, APP_TOPIC_UART_UP,
                                         line, len, 1, 0);
    if (msg_id < 0) {
        ESP_LOGE(TAG, "publish %s failed: %d", APP_TOPIC_UART_UP, msg_id);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "UART1 -> MQTT %s (%d bytes)", APP_TOPIC_UART_UP, len);
    return ESP_OK;
}
