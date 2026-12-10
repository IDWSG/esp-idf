#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>

static const char *TAG = "UART_TEST"; // 补上 TAG

#define UART_PORT UART_NUM_1    // 使用 UART1
#define UART_TX_PIN GPIO_NUM_5  // UART1 TX
#define UART_RX_PIN GPIO_NUM_5  // 修改：直接借用 TX 引脚进行内部自环，不需要接线
#define UART_BAUD_RATE 115200
#define UART_BUF_SIZE 1024

static void uart_init(void) {
  uart_config_t uart_cfg = {
      .baud_rate = UART_BAUD_RATE,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };

  ESP_ERROR_CHECK(uart_param_config(UART_PORT, &uart_cfg));

  // 注意这里：RX_PIN 也填了 TX 的引脚，实现内部短接自环
  ESP_ERROR_CHECK(uart_set_pin(UART_PORT, UART_TX_PIN, UART_TX_PIN,
                               UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

  ESP_ERROR_CHECK(
      uart_driver_install(UART_PORT, UART_BUF_SIZE, UART_BUF_SIZE, 0, NULL, 0));
}

void app_main(void) {
  uart_init(); 

  ESP_LOGI(TAG, "hello, ESP32-S3-N16R8!");

  uint8_t rx_buf[128];
  int counter = 0;

  while (1) {
    char tx_msg[32];
    int tx_len = snprintf(tx_msg, sizeof(tx_msg), "Hello UART #%d\n", counter++);

    uart_write_bytes(UART_PORT, tx_msg, tx_len);
    ESP_LOGI(TAG, "TX (%d bytes): %.*s", tx_len, tx_len - 1, tx_msg);

    // 等待最多 200ms 看是否能收到自己刚发出去的
    int rx_len = uart_read_bytes(UART_PORT, rx_buf, sizeof(rx_buf) - 1, pdMS_TO_TICKS(200));
    if (rx_len > 0) {
      rx_buf[rx_len] = '\0';
      ESP_LOGI(TAG, "RX (%d bytes): %s", rx_len, (char *)rx_buf);
    } else {
      ESP_LOGW(TAG, "RX timeout (没有收到数据)");
    }

    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}