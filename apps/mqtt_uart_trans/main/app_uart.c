#include "app_uart.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"


static const char *TAG = "UART_APP";

#define UART_PORT UART_NUM_1
#define UART_TX_PIN GPIO_NUM_5
#define UART_RX_PIN GPIO_NUM_5 // 内部短接自环：发什么收什么
#define UART_BAUD_RATE 115200
#define UART_BUF_SIZE 1024

void uart_init(void) {
  uart_config_t uart_cfg = {
      .baud_rate = UART_BAUD_RATE,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };

  ESP_ERROR_CHECK(uart_param_config(UART_PORT, &uart_cfg));
  ESP_ERROR_CHECK(uart_set_pin(UART_PORT, UART_TX_PIN, UART_RX_PIN,
                               UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
  ESP_ERROR_CHECK(
      uart_driver_install(UART_PORT, UART_BUF_SIZE, UART_BUF_SIZE, 0, NULL, 0));
  ESP_LOGI(TAG, "UART1 初始化完成，引脚 TX:%d, RX:%d", UART_TX_PIN,
           UART_RX_PIN);
}

int uart_read_data(uint8_t *buf, int max_len) {
  // 最多阻塞 20ms 等待数据
  return uart_read_bytes(UART_PORT, buf, max_len, pdMS_TO_TICKS(20));
}

void uart_write_data(const uint8_t *data, int len) {
  uart_write_bytes(UART_PORT, data, len);
}