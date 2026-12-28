#include <assert.h>
#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"
#include "app_uart.h"

#define UART_PORT       UART_NUM_1
#define UART_BUF_SIZE   2048
#define UART_LINE_MAX   1024
#define UART_TASK_STACK 4096

static const char *TAG = "APP_UART";
static uart_line_cb_t s_line_cb;
static int s_baud = APP_UART_BAUD;

static void uart_rx_task(void *arg)
{
    (void)arg;
    static uint8_t rx_buf[512];
    static char line[UART_LINE_MAX];
    int line_len = 0;

    for (;;) {
        int len = uart_read_bytes(UART_PORT, rx_buf, sizeof(rx_buf), pdMS_TO_TICKS(20));
        if (len <= 0) {
            continue;
        }
        for (int i = 0; i < len; i++) {
            uint8_t ch = rx_buf[i];
            if (ch == '\n' || ch == '\r') {
                if (ch == '\r' && i + 1 < len && rx_buf[i + 1] == '\n') {
                    continue; /* 跳过 CRLF 中的 \r */
                }
                while (line_len > 0 && (line[line_len - 1] == '\r' || line[line_len - 1] == ' ')) {
                    line_len--;
                }
                if (line_len > 0) {
                    line[line_len] = '\0';
                    if (s_line_cb != NULL) {
                        s_line_cb(line, line_len);
                    }
                }
                line_len = 0;
                continue;
            }
            if (line_len >= UART_LINE_MAX - 1) {
                /* 超长行：先输出已有内容，避免缓冲区溢出 */
                line[line_len] = '\0';
                if (s_line_cb != NULL) {
                    s_line_cb(line, line_len);
                }
                line_len = 0;
            }
            line[line_len++] = (char)ch;
        }
    }
}

void app_uart_init(void)
{
    uart_config_t cfg = {
        .baud_rate = s_baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(uart_param_config(UART_PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(UART_PORT, APP_UART_TX_PIN, APP_UART_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(UART_PORT, UART_BUF_SIZE, UART_BUF_SIZE, 0, NULL, 0));

    BaseType_t rc = xTaskCreate(uart_rx_task, "uart_rx", UART_TASK_STACK, NULL, 4, NULL);
    assert(rc == pdPASS);

    ESP_LOGI(TAG, "UART1 ready: TX=%d RX=%d baud=%d (line buffered)",
             APP_UART_TX_PIN, APP_UART_RX_PIN, s_baud);
}

void app_uart_set_line_cb(uart_line_cb_t cb)
{
    s_line_cb = cb;
}

int app_uart_write(const uint8_t *data, int len)
{
    if (data == NULL || len <= 0) {
        return 0;
    }
    return uart_write_bytes(UART_PORT, (const char *)data, len);
}

esp_err_t app_uart_set_baud(int baud)
{
    if (baud < 9600 || baud > 921600) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = uart_set_baudrate(UART_PORT, baud);
    if (err == ESP_OK) {
        s_baud = baud;
        ESP_LOGI(TAG, "baudrate changed to %d", baud);
    }
    return err;
}

int app_uart_get_baud(void)
{
    return s_baud;
}
