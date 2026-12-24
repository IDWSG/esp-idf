#include <assert.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "host/ble_hs.h"
#include "ble_gap.h"
#include "ble_gatt.h"
#include "ble_ota.h"

#define OTA_FRAME_MAX OTA_BUFF_LEN
#define OTA_QUEUE_LEN 4
#define OTA_TASK_STACK 4096

typedef struct {
    uint8_t data[OTA_FRAME_MAX];
    uint16_t len;
    uint16_t conn_handle;
} ota_frame_t;

static const char *TAG = "BLE_OTA";
static QueueHandle_t s_ota_queue;
static enum ota_state s_state = OTA_IDLE;
static uint16_t s_err_info = OTA_ERR_NONE;
static uint16_t s_local_data_idx = 0;
static uint16_t s_peer_data_idx = 0xFFFF;
static uint16_t s_tcnt = 0;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static esp_ota_handle_t s_ota_handle = 0;
static const esp_partition_t *s_update_part = NULL;
static uint8_t s_page_buf[OTA_PAGE_SIZE];
static uint8_t s_fw_bank;              /* 帧 [8] 声明的当前运行区 */

static inline uint16_t read16p(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint16_t co_bswap16(uint16_t val16)
{
    return (uint16_t)((val16 << 8) | (val16 >> 8));
}

/* CRC-16/MODBUS: poly 0x8005, init 0xFFFF, refin/refout true, xorout 0 */
static uint16_t crc16_modbus(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFF;
    while (length--) {
        crc ^= *data++;
        for (uint8_t i = 0; i < 8; ++i) {
            if (crc & 1) {
                crc = (crc >> 1) ^ 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc;
}

static void ota_send(uint16_t conn_handle, const uint8_t *data, uint16_t len)
{
    int rc = app_ble_gatt_notify_data(conn_handle, data, len);
    if (rc != 0) {
        ESP_LOGW(TAG, "notify failed: %d", rc);
    }
}

static void ota_reset(void)
{
    if (s_ota_handle != 0) {
        esp_ota_abort(s_ota_handle);
        s_ota_handle = 0;
    }
    s_update_part = NULL;
    s_state = OTA_IDLE;
    s_err_info = OTA_ERR_NONE;
    s_local_data_idx = 0;
    s_peer_data_idx = 0xFFFF;
    s_tcnt = 0;
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
}

static void ota_fail(uint16_t err_code)
{
    s_state = OTA_ERROR;
    s_err_info = err_code;
    ESP_LOGE(TAG, "OTA_ERROR: 0x%04x", err_code);

    uint8_t err_buf[4] = {
        (uint8_t)(err_code & 0xFF), (uint8_t)(err_code >> 8),
        (uint8_t)(OTA_ERR_FAIL & 0xFF), (uint8_t)(OTA_ERR_FAIL >> 8),
    };
    /* 与原流程一致：先发错误码，再发 0x55AA */
    ota_send(s_conn_handle, err_buf, 2);
    ota_send(s_conn_handle, err_buf + 2, 2);

    ota_reset();
    esp_restart();
}

static void ota_flush_page(void)
{
    if (s_ota_handle == 0 || s_update_part == NULL) {
        return;
    }
    uint32_t wr_addr = (s_peer_data_idx / OTA_DATA_LEN) * OTA_PAGE_SIZE;
    esp_err_t err = esp_ota_write(s_ota_handle, s_page_buf, OTA_PAGE_SIZE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_write @0x%x failed: %s", wr_addr, esp_err_to_name(err));
        ota_fail(OTA_ERR_FW);
    }
}

static void ota_handle_start(const ota_frame_t *frame)
{
    uint16_t peer_crc16 = read16p(frame->data + OTA_PKT_LEN - 2);
    uint16_t local_crc16 = crc16_modbus(frame->data, OTA_PKT_LEN - 2);
    if (local_crc16 != peer_crc16) {
        ota_fail(OTA_ERR_CRC);
        return;
    }

    /* 帧 [2..7] 为正序 BLE MAC，本机地址数组为小端存储 */
    uint8_t addr[6] = {0};
    if (app_ble_gap_get_addr(addr) != ESP_OK) {
        ota_fail(OTA_ERR_MAC);
        return;
    }
    for (uint8_t i = 0; i < 6; i++) {
        if (frame->data[2 + i] != addr[5 - i]) {
            ota_fail(OTA_ERR_MAC);
            return;
        }
    }

    s_update_part = esp_ota_get_next_update_partition(NULL);
    if (s_update_part == NULL) {
        ota_fail(OTA_ERR_BANK_ADDR);
        return;
    }

    /* 帧 [8] 表示主机认定的当前运行区：
     *   BANK_A_FIRMWATE(0x02) -> 当前 A 区（factory/ota_0），应升级到 B 区
     *   BANK_B_FIRMWATE(0x01) -> 当前 B 区（ota_1），应升级到 A 区
     */
    const esp_partition_t *running = esp_ota_get_running_partition();
    bool running_is_bank_b = (running != NULL && strcmp(running->label, "ota_1") == 0);
    uint8_t expect_bank = running_is_bank_b ? BANK_B_FIRMWATE : BANK_A_FIRMWATE;
    s_fw_bank = frame->data[8];
    if (s_fw_bank != expect_bank) {
        ESP_LOGE(TAG, "bank mismatch: frame=0x%02x expect=0x%02x", s_fw_bank, expect_bank);
        ota_fail(OTA_ERR_BANK_ADDR);
        return;
    }

    esp_err_t err = esp_ota_begin(s_update_part, OTA_SIZE_UNKNOWN, &s_ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
        s_ota_handle = 0;
        ota_fail(OTA_ERR_FW);
        return;
    }

    memset(s_page_buf, 0xFF, sizeof(s_page_buf));
    s_local_data_idx = 0;
    s_peer_data_idx = 0xFFFF;
    s_tcnt = 0;
    s_conn_handle = frame->conn_handle;
    s_state = OTA_START;
    ESP_LOGI(TAG, "OTA start, target=%s, bank=0x%02x", s_update_part->label, s_fw_bank);

    /* 回显前 2 字节（0xFF01）作为 ACK */
    ota_send(frame->conn_handle, frame->data, 2);
}

static void ota_handle_end(const ota_frame_t *frame)
{
    uint16_t peer_crc16 = read16p(frame->data + OTA_PKT_LEN - 2);
    uint16_t local_crc16 = crc16_modbus(frame->data, OTA_PKT_LEN - 2);
    if (local_crc16 != peer_crc16) {
        ota_fail(OTA_ERR_CRC);
        return;
    }

    if (s_local_data_idx > OTA_FW_MAX_SIZE) {
        ota_fail(OTA_ERR_FW);
        return;
    }

    uint16_t index_check = (uint16_t)~co_bswap16(read16p(frame->data + 4));
    uint16_t peer_idx = co_bswap16(read16p(frame->data + 2));
    if (index_check != peer_idx || s_local_data_idx != peer_idx + 1) {
        ota_fail(OTA_ERR_INDEX);
        return;
    }

    /* 最后不足一页的数据补写 */
    s_peer_data_idx = peer_idx;
    if ((s_local_data_idx % OTA_DATA_LEN) != 0) {
        ota_flush_page();
    }

    esp_err_t err = esp_ota_end(s_ota_handle);
    s_ota_handle = 0;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
        ota_fail(OTA_ERR_FW);
        return;
    }

    err = esp_ota_set_boot_partition(s_update_part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        ota_fail(OTA_ERR_FW);
        return;
    }

    s_state = OTA_END;
    ESP_LOGI(TAG, "OTA success, switch to %s, rebooting", s_update_part->label);
    ota_send(frame->conn_handle, frame->data, 2); /* 回显 0xFF02 */
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

static void ota_handle_data(const ota_frame_t *frame)
{
    uint16_t peer_crc16 = read16p(frame->data + OTA_PKT_LEN - 2);
    uint16_t local_crc16 = crc16_modbus(frame->data, OTA_PKT_LEN - 2);
    if (local_crc16 != peer_crc16) {
        ota_fail(OTA_ERR_CRC);
        return;
    }

    uint16_t peer_idx = co_bswap16(read16p(frame->data));
    if (peer_idx != s_local_data_idx) {
        ESP_LOGE(TAG, "index mismatch: peer=%u local=%u", peer_idx, s_local_data_idx);
        ota_fail(OTA_ERR_INDEX);
        return;
    }

    s_peer_data_idx = peer_idx;
    uint8_t page_pos = (uint8_t)((s_local_data_idx % OTA_DATA_LEN) * OTA_DATA_LEN);
    memcpy(s_page_buf + page_pos, frame->data + 2, OTA_DATA_LEN);

    if ((s_local_data_idx % OTA_DATA_LEN) == (OTA_DATA_LEN - 1)) {
        ota_flush_page();
        ESP_LOGI(TAG, "OTA progress %u packets", s_local_data_idx + 1);
    }
    s_local_data_idx++;
}

static void ota_proc_frame(const ota_frame_t *frame)
{
    if (frame->len != OTA_PKT_LEN) {
        ota_fail(OTA_ERR_PKT_LEN);
        return;
    }

    uint16_t cmd = co_bswap16(read16p(frame->data));

    switch (s_state) {
    case OTA_IDLE:
        if (cmd == OTA_CMD_START) {
            ota_handle_start(frame);
        }
        return;

    case OTA_BUSY:
        if (cmd == OTA_CMD_END) {
            ota_handle_end(frame);
        } else {
            ota_handle_data(frame);
        }
        return;

    default:
        return;
    }
}

static void ble_ota_task(void *arg)
{
    (void)arg;
    ota_frame_t frame;

    for (;;) {
        /* START 状态立即转入 BUSY，与主机收到 ACK 后发首包数据对齐 */
        if (s_state == OTA_START) {
            s_state = OTA_BUSY;
            s_local_data_idx = 0;
            s_peer_data_idx = 0xFFFF;
            s_tcnt = 0;
        }

        TickType_t wait = (s_state == OTA_BUSY) ? pdMS_TO_TICKS(OTA_TIMER_TICK_MS)
                                                : portMAX_DELAY;

        if (xQueueReceive(s_ota_queue, &frame, wait) == pdTRUE) {
            if (s_state == OTA_BUSY) {
                s_tcnt = 0;
            }
            ota_proc_frame(&frame);
            continue;
        }

        if (s_state == OTA_BUSY) {
            if (++s_tcnt > OTA_MAX_TIMEOUT) {
                ESP_LOGE(TAG, "OTA_TIMEOUT");
                ota_fail(OTA_ERR_TIMEOUT);
            }
        }
    }
}

static int ble_ota_on_write(const uint8_t *data, uint16_t len)
{
    ota_frame_t frame = {
        .conn_handle = BLE_HS_CONN_HANDLE_NONE,
        .len = len > OTA_FRAME_MAX ? OTA_FRAME_MAX : len,
    };
    memcpy(frame.data, data, frame.len);

    if (xQueueSend(s_ota_queue, &frame, 0) != pdTRUE) {
        return -1;
    }
    return 0;
}

void ble_ota_on_disconnect(void)
{
    if (s_state == OTA_START || s_state == OTA_BUSY) {
        ESP_LOGW(TAG, "disconnected during OTA, abort");
        ota_reset();
    }
}

void ble_ota_init(void)
{
    s_ota_queue = xQueueCreate(OTA_QUEUE_LEN, sizeof(ota_frame_t));
    assert(s_ota_queue != NULL);

    ota_ble_set_write_cb(ble_ota_on_write);

    BaseType_t rc = xTaskCreate(ble_ota_task, "ble_ota", OTA_TASK_STACK,
                                NULL, 5, NULL);
    assert(rc == pdPASS);
}
