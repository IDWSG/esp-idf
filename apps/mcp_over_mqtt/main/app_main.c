#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "nvs_flash.h"

#include "mcp_server.h"

#include "app_config.h"
#include "app_mqtt.h"
#include "app_uart.h"
#include "app_wifi.h"
#include "ble_gap.h"
#include "ble_gatt.h"
#include "ble_prov.h"

static const char *TAG = "APP_MAIN";

static char s_device_id[APP_DEVICE_ID_LEN];
static char s_mcp_client_id[APP_DEVICE_ID_LEN + 8];
static bool s_services_started;

/* ---- MCP Tools ---- */

static const char *tool_uart_send(int n_args, property_t *args)
{
    static char resp[96];
    if (n_args != 1 || args[0].type != PROPERTY_STRING || args[0].value.string_value == NULL) {
        return "Invalid argument: text (string) required";
    }
    const char *text = args[0].value.string_value;
    int len = (int)strlen(text);
    int written = app_uart_write((const uint8_t *)text, len);
    if (written < 0) {
        return "Failed to write UART1";
    }
    snprintf(resp, sizeof(resp), "Sent %d bytes to UART1", written);
    return resp;
}

static const char *tool_get_status(int n_args, property_t *args)
{
    (void)n_args;
    (void)args;
    static char resp[256];
    char ip[16] = {0};
    app_wifi_get_ip(ip, sizeof(ip));
    snprintf(resp, sizeof(resp),
             "{\"device_id\":\"%s\",\"wifi_ip\":\"%s\",\"uart_baud\":%d,"
             "\"mqtt_bridge\":%s,\"free_heap\":%u}",
             s_device_id, ip, app_uart_get_baud(),
             app_mqtt_bridge_is_connected() ? "connected" : "disconnected",
             (unsigned)esp_get_free_heap_size());
    return resp;
}

static const char *tool_set_uart_baud(int n_args, property_t *args)
{
    static char resp[96];
    if (n_args != 1 || args[0].type != PROPERTY_INTEGER) {
        return "Invalid argument: baud (integer) required";
    }
    int baud = (int)args[0].value.integer_value;
    esp_err_t err = app_uart_set_baud(baud);
    if (err != ESP_OK) {
        return "Unsupported baud rate (9600..921600)";
    }
    snprintf(resp, sizeof(resp), "UART1 baud rate set to %d", baud);
    return resp;
}

static mcp_tool_t s_tools[] = {
    {
        .name = (char *)"uart_send",
        .description = (char *)"Send text to ESP32 UART1 serial port",
        .property_count = 1,
        .properties = (property_t[]) {
            {
                .name = (char *)"text",
                .description = (char *)"Text to send to UART1",
                .type = PROPERTY_STRING,
                .value.string_value = NULL,
            },
        },
        .call = tool_uart_send,
    },
    {
        .name = (char *)"get_status",
        .description = (char *)"Get device IP, UART baud, MQTT status and free heap",
        .property_count = 0,
        .properties = NULL,
        .call = tool_get_status,
    },
    {
        .name = (char *)"set_uart_baud",
        .description = (char *)"Change UART1 baud rate (9600..921600)",
        .property_count = 1,
        .properties = (property_t[]) {
            {
                .name = (char *)"baud",
                .description = (char *)"Baud rate, e.g. 115200",
                .type = PROPERTY_INTEGER,
                .value.integer_value = 115200,
            },
        },
        .call = tool_set_uart_baud,
    },
};

/* ---- UART line -> MQTT ---- */

static void on_uart_line(const char *line, int len)
{
    esp_err_t err = app_mqtt_bridge_publish_uart(line, len);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "uart line dropped (mqtt not ready): %.*s", len, line);
    }
}

/* ---- WiFi event -> BLE notify + start MQTT services once ---- */

static void on_wifi_evt(app_wifi_state_t state, uint8_t reason, const char *ip)
{
    ble_prov_on_wifi_evt(state, reason, ip);

    if (state == APP_WIFI_STATE_CONNECTED && !s_services_started) {
        s_services_started = true;
        ESP_LOGI(TAG, "WiFi connected (%s), starting MQTT/MCP services", ip);

        app_mqtt_bridge_init(s_device_id);

        const char *user = APP_MQTT_USER[0] ? APP_MQTT_USER : NULL;
        const char *pass = APP_MQTT_PASS[0] ? APP_MQTT_PASS : NULL;
        mcp_server_t *server = mcp_server_init(
            APP_MCP_SERVER_NAME,
            "ESP32 serial chat MCP server over MQTT 5.0",
            APP_BROKER_URI,
            s_mcp_client_id,
            user, pass, NULL);
        if (server == NULL) {
            ESP_LOGE(TAG, "mcp_server_init failed");
            return;
        }
        mcp_server_register_tool(server, sizeof(s_tools) / sizeof(s_tools[0]), s_tools);
        mcp_server_run(server);
    }
}

static void nvs_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);
}

void app_main(void)
{
    nvs_init();

    uint8_t mac[6] = {0};
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
    snprintf(s_device_id, sizeof(s_device_id), "mcp_over_mqtt_%02X%02X%02X",
             mac[3], mac[4], mac[5]);
    snprintf(s_mcp_client_id, sizeof(s_mcp_client_id), "%s_mcp", s_device_id);
    ESP_LOGI(TAG, "device_id=%s, broker=%s", s_device_id, APP_BROKER_URI);

    app_uart_init();
    app_uart_set_line_cb(on_uart_line);

    app_ble_gap_init();
    app_ble_gatt_init();
    ble_prov_init();
    app_ble_gap_start();

    app_wifi_set_evt_cb(on_wifi_evt);
    app_wifi_init();

    ESP_LOGI(TAG, "MCP over MQTT UART bridge started");
}
