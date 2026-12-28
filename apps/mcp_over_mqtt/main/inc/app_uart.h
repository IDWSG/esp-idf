#ifndef APP_UART_H
#define APP_UART_H

#include <stdint.h>
#include "esp_err.h"

typedef void (*uart_line_cb_t)(const char *line, int len);

void app_uart_init(void);
void app_uart_set_line_cb(uart_line_cb_t cb);
int  app_uart_write(const uint8_t *data, int len);
esp_err_t app_uart_set_baud(int baud);
int  app_uart_get_baud(void);

#endif /* APP_UART_H */
