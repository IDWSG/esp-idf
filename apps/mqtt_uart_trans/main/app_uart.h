#pragma once
#include <stdint.h>
#include "esp_err.h"

void uart_init(void);
// 从 UART 读取数据，返回读取到的字节数，超时时间在内部定义
int uart_read_data(uint8_t *buf, int max_len);
// 向 UART 写入数据
void uart_write_data(const uint8_t *data, int len);