#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include "sdkconfig.h"

#define APP_BROKER_URI      CONFIG_MCP_MQTT_BROKER_URI
#define APP_MQTT_USER       CONFIG_MCP_MQTT_USERNAME
#define APP_MQTT_PASS       CONFIG_MCP_MQTT_PASSWORD
#define APP_MCP_SERVER_NAME CONFIG_MCP_DEVICE_NAME
#define APP_BLE_NAME        CONFIG_MCP_BLE_DEVICE_NAME

#define APP_UART_TX_PIN     CONFIG_MCP_UART_TX_PIN
#define APP_UART_RX_PIN     CONFIG_MCP_UART_RX_PIN
#define APP_UART_BAUD       CONFIG_MCP_UART_BAUD

/* 串口透传主题 */
#define APP_TOPIC_UART_UP   "mcp_over_mqtt/uart/up"
#define APP_TOPIC_UART_DOWN "mcp_over_mqtt/uart/down"

/* 设备唯一 ID：mcp_over_mqtt_<MAC后6位> */
#define APP_DEVICE_ID_LEN   32
void app_get_device_id(char *buf, int len);

#endif /* APP_CONFIG_H */
