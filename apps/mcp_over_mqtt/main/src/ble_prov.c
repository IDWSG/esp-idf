#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "ble_gatt.h"
#include "ble_prov.h"
#include "app_wifi.h"

#define PROV_QUEUE_LEN   8
#define PROV_TASK_STACK  4096

static const char *TAG = "BLE_PROV";

typedef struct {
    uint8_t data[PROV_MAX_LEN];
    uint16_t len;
} prov_frame_t;

static QueueHandle_t s_prov_queue;

/* 发送纯 ASCII 文本通知（0xFF61） */
static void prov_notify_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    int rc = app_ble_gatt_notify_prov(BLE_HS_CONN_HANDLE_NONE,
                                      (const uint8_t *)text, (uint16_t)strlen(text));
    if (rc != 0) {
        ESP_LOGW(TAG, "notify '%s' failed: %d", text, rc);
    }
}

/* WiFi 状态变化上报，运行在系统 event loop 任务 */
void ble_prov_on_wifi_evt(app_wifi_state_t state, uint8_t reason, const char *ip)
{
    char msg[64];

    switch (state) {
    case APP_WIFI_STATE_CONNECTING:
        prov_notify_text("CONNECTING");
        break;
    case APP_WIFI_STATE_CONNECTED:
        snprintf(msg, sizeof(msg), "CONNECTED:%s", ip ? ip : "");
        prov_notify_text(msg);
        break;
    case APP_WIFI_STATE_FAILED:
        snprintf(msg, sizeof(msg), "FAILED:%u", reason);
        prov_notify_text(msg);
        break;
    default:
        break;
    }
}

/* 解析一次写入的凭据：[ssid_len][ssid][password] */
static void prov_handle_cred(const uint8_t *data, uint16_t len)
{
    /* 单字节 0x00：清除已保存的凭据 */
    if (len == 1 && data[0] == 0) {
        esp_err_t err = app_wifi_forget();
        ESP_LOGI(TAG, "forget credentials: %s", esp_err_to_name(err));
        prov_notify_text(err == ESP_OK ? "OK:FORGOT" : "ERR:NVS");
        return;
    }

    if (len < 2 || len > PROV_MAX_LEN) {
        ESP_LOGW(TAG, "invalid cred len=%u", len);
        prov_notify_text("ERR:PARAM");
        return;
    }

    uint8_t sl = data[0];
    uint16_t pl = (uint16_t)(len - 1 - sl);
    if (sl == 0 || sl > APP_WIFI_SSID_MAX || pl > APP_WIFI_PASS_MAX) {
        ESP_LOGW(TAG, "invalid lengths ssid=%u pwd=%u", sl, pl);
        prov_notify_text("ERR:PARAM");
        return;
    }

    char ssid[APP_WIFI_SSID_MAX + 1] = {0};
    char pwd[APP_WIFI_PASS_MAX + 1] = {0};
    memcpy(ssid, data + 1, sl);
    memcpy(pwd, data + 1 + sl, pl);
    ESP_LOGI(TAG, "ssid %s pwd %s (pwd_len=%u) -> %s", ssid, pwd, pl, esp_err_to_name(err));

    esp_err_t err = app_wifi_connect(ssid, pwd);
    // memset(pwd, 0, sizeof(pwd));
    prov_notify_text(err == ESP_OK ? "OK:CONNECTING" : "ERR:NVS");
}

static void ble_prov_task(void *arg)
{
    (void)arg;
    prov_frame_t frame;

    for (;;) {
        if (xQueueReceive(s_prov_queue, &frame, portMAX_DELAY) == pdTRUE) {
            prov_handle_cred(frame.data, frame.len);
        }
    }
}

/* GATT 写回调：在 NimBLE Host 任务上下文，仅入队 */
static int ble_prov_on_write(const uint8_t *data, uint16_t len)
{
    if (data == NULL || len == 0 || len > PROV_MAX_LEN) {
        ESP_LOGW(TAG, "write len=%u, max=%u", len, PROV_MAX_LEN);
        return -1;
    }
    prov_frame_t frame = {0};
    frame.len = len;
    memcpy(frame.data, data, len);
    if (xQueueSend(s_prov_queue, &frame, 0) != pdTRUE) {
        ESP_LOGW(TAG, "queue full, drop frame");
        return -1;
    }
    return 0;
}

/* GATT 读回调：返回可读状态文本 */
static int ble_prov_read_value(uint8_t *buf, uint16_t max_len)
{
    if (buf == NULL || max_len < 2) {
        return 0;
    }
    static const char *const state_str[] = {
        "IDLE", "CONNECTING", "CONNECTED", "FAILED"
    };
    app_wifi_state_t st = app_wifi_get_state();
    const char *name = (st <= APP_WIFI_STATE_FAILED) ? state_str[st] : "UNKNOWN";
    char ip[16] = {0};
    app_wifi_get_ip(ip, sizeof(ip));

    int n = snprintf((char *)buf, max_len, "STATE:%s IP:%s", name, ip);
    if (n < 0) {
        return 0;
    }
    return (n >= (int)max_len) ? (int)(max_len - 1) : n;
}

void ble_prov_init(void)
{
    s_prov_queue = xQueueCreate(PROV_QUEUE_LEN, sizeof(prov_frame_t));
    assert(s_prov_queue != NULL);

    prov_ble_set_write_cb(ble_prov_on_write);
    prov_ble_set_read_cb(ble_prov_read_value);

    BaseType_t rc = xTaskCreate(ble_prov_task, "ble_prov", PROV_TASK_STACK, NULL, 4, NULL);
    assert(rc == pdPASS);
}
