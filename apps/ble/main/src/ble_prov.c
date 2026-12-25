#include <assert.h>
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

#define PROV_QUEUE_LEN   16
#define PROV_TASK_STACK  4096

static const char *TAG = "BLE_PROV";

typedef struct {
    uint8_t data[PROV_PKT_LEN];
    uint16_t len;
} prov_frame_t;

typedef enum {
    PROV_PHASE_IDLE = 0,
    PROV_PHASE_RECV,   /* START 之后，正在接收 SSID+PASSWORD 分包 */
} prov_phase_t;

static QueueHandle_t s_prov_queue;
static prov_phase_t s_phase = PROV_PHASE_IDLE;
static uint16_t s_ssid_len;
static uint16_t s_pwd_len;
static uint16_t s_total_len;
static uint16_t s_rx_len;
static uint16_t s_expect_seq;
static uint8_t s_cred[APP_WIFI_SSID_MAX + APP_WIFI_PASS_MAX];

/* CRC-16/MODBUS: poly 0x8005, init 0xFFFF, refin/refout true, xorout 0 */
static uint16_t crc16_modbus(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFF;
    while (length--) {
        crc ^= *data++;
        for (uint8_t i = 0; i < 8; ++i) {
            if (crc & 1) {
                crc = (uint16_t)((crc >> 1) ^ 0xA001);
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

/* 组装并发送统一格式的响应/事件帧（20 字节，CRC 覆盖前 18 字节） */
static void prov_send(uint16_t cmd, uint8_t result, uint8_t state,
                      uint8_t reason, const char *ascii)
{
    uint8_t frame[PROV_PKT_LEN] = {0};
    frame[0] = (uint8_t)(cmd >> 8);
    frame[1] = (uint8_t)(cmd & 0xFF);
    frame[2] = result;
    frame[3] = state;
    frame[4] = reason;
    if (ascii != NULL) {
        size_t n = strlen(ascii);
        if (n > 13) {
            n = 13;
        }
        memcpy(frame + 5, ascii, n);
    }
    uint16_t crc = crc16_modbus(frame, PROV_PKT_LEN - 2);
    frame[PROV_PKT_LEN - 2] = (uint8_t)(crc & 0xFF);
    frame[PROV_PKT_LEN - 1] = (uint8_t)(crc >> 8);

    int rc = app_ble_gatt_notify_prov(BLE_HS_CONN_HANDLE_NONE, frame, PROV_PKT_LEN);
    if (rc != 0) {
        ESP_LOGW(TAG, "notify failed: %d", rc);
    }
}

/* WiFi 状态变化上报，运行在系统 event loop 任务 */
static void prov_wifi_evt_cb(app_wifi_state_t state, uint8_t reason, const char *ip)
{
    switch (state) {
    case APP_WIFI_STATE_CONNECTING:
        prov_send(PROV_EVT_WIFI, PROV_OK, (uint8_t)state, 0, NULL);
        break;
    case APP_WIFI_STATE_CONNECTED:
        prov_send(PROV_EVT_WIFI, PROV_OK, (uint8_t)state, 0, ip);
        break;
    case APP_WIFI_STATE_FAILED:
        prov_send(PROV_EVT_WIFI, PROV_ERR_WIFI, (uint8_t)state, reason, NULL);
        break;
    default:
        break;
    }
}

static void prov_handle_start(const uint8_t *data)
{
    uint8_t sl = data[2];
    uint8_t pl = data[3];
    if (sl == 0 || sl > APP_WIFI_SSID_MAX || pl > APP_WIFI_PASS_MAX) {
        ESP_LOGW(TAG, "start: invalid lengths ssid=%u pwd=%u", sl, pl);
        prov_send(PROV_CMD_START, PROV_ERR_PARAM, (uint8_t)app_wifi_get_state(), 0, NULL);
        return;
    }
    s_ssid_len = sl;
    s_pwd_len = pl;
    s_total_len = (uint16_t)(sl + pl);
    s_rx_len = 0;
    s_expect_seq = 0;
    memset(s_cred, 0, sizeof(s_cred));
    s_phase = PROV_PHASE_RECV;
    ESP_LOGI(TAG, "start: ssid_len=%u pwd_len=%u", sl, pl);
    prov_send(PROV_CMD_START, PROV_OK, (uint8_t)app_wifi_get_state(), 0, NULL);
}

static void prov_handle_data(const uint8_t *data)
{
    if (s_phase != PROV_PHASE_RECV) {
        prov_send(PROV_CMD_DATA, PROV_ERR_STATE, (uint8_t)app_wifi_get_state(), 0, NULL);
        return;
    }
    uint16_t seq = ((uint16_t)data[2] << 8) | data[3];
    if (seq != s_expect_seq) {
        ESP_LOGW(TAG, "seq mismatch: got %u expect %u", seq, s_expect_seq);
        prov_send(PROV_CMD_DATA, PROV_ERR_SEQ, (uint8_t)app_wifi_get_state(), 0, NULL);
        return;
    }
    uint16_t remain = s_total_len - s_rx_len;
    uint16_t take = remain > PROV_DATA_PER_FRAME ? PROV_DATA_PER_FRAME : remain;
    memcpy(s_cred + s_rx_len, data + 4, take);
    s_rx_len += take;
    s_expect_seq++;
    prov_send(PROV_CMD_DATA, PROV_OK, (uint8_t)app_wifi_get_state(), 0, NULL);
}

static void prov_handle_end(void)
{
    if (s_phase != PROV_PHASE_RECV || s_rx_len != s_total_len) {
        ESP_LOGW(TAG, "end: invalid state phase=%d rx=%u total=%u",
                 s_phase, s_rx_len, s_total_len);
        prov_send(PROV_CMD_END, PROV_ERR_STATE, (uint8_t)app_wifi_get_state(), 0, NULL);
        return;
    }

    char ssid[APP_WIFI_SSID_MAX + 1] = {0};
    char pwd[APP_WIFI_PASS_MAX + 1] = {0};
    memcpy(ssid, s_cred, s_ssid_len);
    memcpy(pwd, s_cred + s_ssid_len, s_pwd_len);

    s_phase = PROV_PHASE_IDLE;
    s_rx_len = 0;
    memset(s_cred, 0, sizeof(s_cred));

    esp_err_t err = app_wifi_connect(ssid, pwd);
    memset(pwd, 0, sizeof(pwd));
    ESP_LOGI(TAG, "end: connect %s -> %s", ssid, esp_err_to_name(err));
    prov_send(PROV_CMD_END, err == ESP_OK ? PROV_OK : PROV_ERR_NVS,
              (uint8_t)app_wifi_get_state(), 0, NULL);
}

static void prov_handle_reset(void)
{
    s_phase = PROV_PHASE_IDLE;
    s_rx_len = 0;
    memset(s_cred, 0, sizeof(s_cred));
    esp_err_t err = app_wifi_forget();
    ESP_LOGI(TAG, "reset: %s", esp_err_to_name(err));
    prov_send(PROV_CMD_RESET, err == ESP_OK ? PROV_OK : PROV_ERR_NVS,
              (uint8_t)app_wifi_get_state(), 0, NULL);
}

static void prov_handle_status(void)
{
    char ip[16] = {0};
    app_wifi_get_ip(ip, sizeof(ip));
    prov_send(PROV_CMD_STATUS, PROV_OK, (uint8_t)app_wifi_get_state(), 0, ip);
}

static void prov_proc_frame(const prov_frame_t *frame)
{
    if (frame->len != PROV_PKT_LEN) {
        ESP_LOGW(TAG, "drop frame len=%u", frame->len);
        return;
    }
    uint16_t peer_crc = (uint16_t)frame->data[PROV_PKT_LEN - 2]
                      | ((uint16_t)frame->data[PROV_PKT_LEN - 1] << 8);
    uint16_t local_crc = crc16_modbus(frame->data, PROV_PKT_LEN - 2);
    uint16_t cmd = ((uint16_t)frame->data[0] << 8) | frame->data[1];
    if (peer_crc != local_crc) {
        ESP_LOGW(TAG, "crc mismatch: peer=0x%04x local=0x%04x", peer_crc, local_crc);
        prov_send(cmd, PROV_ERR_CRC, (uint8_t)app_wifi_get_state(), 0, NULL);
        return;
    }

    switch (cmd) {
    case PROV_CMD_START:
        prov_handle_start(frame->data);
        break;
    case PROV_CMD_DATA:
        prov_handle_data(frame->data);
        break;
    case PROV_CMD_END:
        prov_handle_end();
        break;
    case PROV_CMD_RESET:
        prov_handle_reset();
        break;
    case PROV_CMD_STATUS:
        prov_handle_status();
        break;
    default:
        ESP_LOGW(TAG, "unknown cmd 0x%04x", cmd);
        prov_send(cmd, PROV_ERR_UNKNOWN_CMD, (uint8_t)app_wifi_get_state(), 0, NULL);
        break;
    }
}

static void ble_prov_task(void *arg)
{
    (void)arg;
    prov_frame_t frame;

    for (;;) {
        if (xQueueReceive(s_prov_queue, &frame, portMAX_DELAY) == pdTRUE) {
            prov_proc_frame(&frame);
        }
    }
}

/* GATT 写回调：在 NimBLE Host 任务上下文，仅入队 */
static int ble_prov_on_write(const uint8_t *data, uint16_t len)
{
    if (len != PROV_PKT_LEN) {
        ESP_LOGW(TAG, "write len=%u, expect %u", len, PROV_PKT_LEN);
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

/* GATT 读回调：返回 [state, ssid_len, ssid...] */
static int ble_prov_read_value(uint8_t *buf, uint16_t max_len)
{
    if (buf == NULL || max_len < 2) {
        return 0;
    }
    buf[0] = (uint8_t)app_wifi_get_state();
    uint16_t n = app_wifi_get_ssid((char *)buf + 2, (uint16_t)(max_len - 2));
    buf[1] = (uint8_t)n;
    return (int)(2 + n);
}

void ble_prov_init(void)
{
    s_prov_queue = xQueueCreate(PROV_QUEUE_LEN, sizeof(prov_frame_t));
    assert(s_prov_queue != NULL);

    prov_ble_set_write_cb(ble_prov_on_write);
    prov_ble_set_read_cb(ble_prov_read_value);
    app_wifi_set_evt_cb(prov_wifi_evt_cb);

    BaseType_t rc = xTaskCreate(ble_prov_task, "ble_prov", PROV_TASK_STACK, NULL, 4, NULL);
    assert(rc == pdPASS);
}
