#ifndef APP_WIFI_H
#define APP_WIFI_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define APP_WIFI_SSID_MAX 32
#define APP_WIFI_PASS_MAX 64

typedef enum {
    APP_WIFI_STATE_IDLE = 0,      /* 未配置或已清除凭据 */
    APP_WIFI_STATE_CONNECTING,    /* 正在连接/重试中 */
    APP_WIFI_STATE_CONNECTED,     /* 已拿到 IP */
    APP_WIFI_STATE_FAILED,        /* 重试耗尽，连接失败 */
} app_wifi_state_t;

/* 状态变化回调，在系统 event loop 任务上下文执行 */
typedef void (*app_wifi_evt_cb_t)(app_wifi_state_t state, uint8_t reason, const char *ip);

void app_wifi_init(void);
void app_wifi_set_evt_cb(app_wifi_evt_cb_t cb);

/* 保存凭据到 NVS 并发起连接（非阻塞，结果走回调） */
esp_err_t app_wifi_connect(const char *ssid, const char *pass);

/* 清除已保存凭据并断开 */
esp_err_t app_wifi_forget(void);

app_wifi_state_t app_wifi_get_state(void);

/* 当前 SSID，返回写入长度（不含结尾 NUL），无则返回 0 */
uint16_t app_wifi_get_ssid(char *buf, uint16_t buflen);

/* 当前 IP 字符串，未连接返回空串 */
void app_wifi_get_ip(char *buf, uint16_t buflen);

#endif /* APP_WIFI_H */
