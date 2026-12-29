#include <assert.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "nvs.h"
#include "app_wifi.h"

static const char *TAG = "APP_WIFI";

#define WIFI_NVS_NS     "wifi_cfg"
#define WIFI_NVS_SSID   "ssid"
#define WIFI_NVS_PWD    "pwd"
#define WIFI_MAX_RETRY  5

static app_wifi_state_t s_state = APP_WIFI_STATE_IDLE;
static app_wifi_evt_cb_t s_evt_cb;
static bool s_driver_started;
static bool s_pending_connect;
static bool s_suppress_disconnect;
static uint8_t s_fail_cnt;
static char s_ssid[APP_WIFI_SSID_MAX + 1];
static char s_ip[16];

static void wifi_state_set(app_wifi_state_t st, uint8_t reason, bool notify)
{
    s_state = st;
    if (notify && s_evt_cb != NULL) {
        s_evt_cb(st, reason, s_ip);
    }
}

static esp_err_t wifi_nvs_save(const char *ssid, const char *pwd)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(WIFI_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, WIFI_NVS_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, WIFI_NVS_PWD, pwd);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static esp_err_t wifi_nvs_load(char *ssid, size_t ssid_sz, char *pwd, size_t pwd_sz)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(WIFI_NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    size_t sl = ssid_sz;
    size_t pl = pwd_sz;
    err = nvs_get_str(h, WIFI_NVS_SSID, ssid, &sl);
    if (err == ESP_OK) {
        err = nvs_get_str(h, WIFI_NVS_PWD, pwd, &pl);
    }
    nvs_close(h);
    return err;
}

static esp_err_t wifi_nvs_clear(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(WIFI_NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    esp_err_t e1 = nvs_erase_key(h, WIFI_NVS_SSID);
    esp_err_t e2 = nvs_erase_key(h, WIFI_NVS_PWD);
    (void)e1;
    (void)e2;
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static esp_err_t wifi_apply_config(const char *ssid, const char *pass)
{
    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, ssid, strlen(ssid));
    memcpy(cfg.sta.password, pass, strlen(pass));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    memset(&cfg, 0, sizeof(cfg));
    return err;
}

static void wifi_start_connect(void)
{
    if (!s_driver_started) {
        s_pending_connect = true;
        return;
    }
    s_pending_connect = false;
    s_fail_cnt = 0;
    wifi_state_set(APP_WIFI_STATE_CONNECTING, 0, true);

    esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        s_driver_started = true;
        if (s_pending_connect) {
            s_pending_connect = false;
            s_fail_cnt = 0;
            wifi_state_set(APP_WIFI_STATE_CONNECTING, 0, true);
            esp_err_t err = esp_wifi_connect();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
            }
        }
        return;
    }

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
        s_ip[0] = '\0';
        if (s_suppress_disconnect) {
            s_suppress_disconnect = false;
            return;
        }
        if (s_state != APP_WIFI_STATE_CONNECTING && s_state != APP_WIFI_STATE_CONNECTED) {
            return;
        }
        s_fail_cnt++;
        ESP_LOGW(TAG, "disconnected, reason=%d, retry %u/%u",
                 ev->reason, (unsigned)s_fail_cnt, (unsigned)WIFI_MAX_RETRY);
        if (s_fail_cnt <= WIFI_MAX_RETRY) {
            wifi_state_set(APP_WIFI_STATE_CONNECTING, 0, false);
            esp_wifi_connect();
        } else {
            wifi_state_set(APP_WIFI_STATE_FAILED, (uint8_t)ev->reason, true);
        }
        return;
    }

    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        s_fail_cnt = 0;
        esp_ip4addr_ntoa(&ev->ip_info.ip, s_ip, sizeof(s_ip));
        ESP_LOGI(TAG, "got ip %s, ssid %s", s_ip, s_ssid);
        wifi_state_set(APP_WIFI_STATE_CONNECTED, 0, true);
        return;
    }
}

void app_wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }

    esp_netif_t *sta_netif = esp_netif_create_default_wifi_sta();
    assert(sta_netif != NULL);
    (void)sta_netif;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    /* 凭据由本模块自己存 NVS，WiFi 驱动不再重复落盘 */
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    char ssid[APP_WIFI_SSID_MAX + 1] = {0};
    char pwd[APP_WIFI_PASS_MAX + 1] = {0};
    if (wifi_nvs_load(ssid, sizeof(ssid), pwd, sizeof(pwd)) == ESP_OK && ssid[0] != '\0') {
        ESP_LOGI(TAG, "found saved ssid: %s, auto connect", ssid);
        memcpy(s_ssid, ssid, strlen(ssid) + 1);
        err = wifi_apply_config(ssid, pwd);
        if (err == ESP_OK) {
            wifi_start_connect();
        } else {
            ESP_LOGE(TAG, "apply saved wifi config failed: %s", esp_err_to_name(err));
            wifi_state_set(APP_WIFI_STATE_IDLE, 0, false);
        }
    } else {
        ESP_LOGI(TAG, "no saved wifi credentials, state=IDLE");
        wifi_state_set(APP_WIFI_STATE_IDLE, 0, false);
    }
    memset(pwd, 0, sizeof(pwd));
}

void app_wifi_set_evt_cb(app_wifi_evt_cb_t cb)
{
    s_evt_cb = cb;
}

esp_err_t app_wifi_connect(const char *ssid, const char *pass)
{
    if (ssid == NULL) {
        ESP_LOG_ERROR("ssid is null");
        return ESP_ERR_INVALID_ARG;
    }
    size_t sl = strlen(ssid);
    if (sl == 0 || sl > APP_WIFI_SSID_MAX) {
        ESP_LOG_ERROR("ssid length is %d, over max length %d", sl, APP_WIFI_SSID_MAX);
        return ESP_ERR_INVALID_ARG;
    }
    if (pass == NULL) {
        pass = "";
    }
    size_t pl = strlen(pass);
    ESP_LOGE("pass length is %d, pass: %s", pl, pass);
    if (pl > APP_WIFI_PASS_MAX) {
        ESP_LOG_ERROR("pass length is over max length");
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = wifi_nvs_save(ssid, pass);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save wifi creds failed: %s", esp_err_to_name(err));
        return err;
    }

    if (s_state == APP_WIFI_STATE_CONNECTED || s_state == APP_WIFI_STATE_CONNECTING) {
        s_suppress_disconnect = true;
        esp_wifi_disconnect();
    }

    memcpy(s_ssid, ssid, sl + 1);
    s_ip[0] = '\0';
    s_state = APP_WIFI_STATE_IDLE;
    s_pending_connect = false;

    err = wifi_apply_config(ssid, pass);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "apply wifi config failed: %s", esp_err_to_name(err));
        return err;
    }

    wifi_start_connect();
    ESP_LOGI(TAG, "connecting to ssid %s", ssid);
    return ESP_OK;
}

esp_err_t app_wifi_forget(void)
{
    if (s_state == APP_WIFI_STATE_CONNECTED || s_state == APP_WIFI_STATE_CONNECTING) {
        s_suppress_disconnect = true;
        esp_wifi_disconnect();
    }
    s_ssid[0] = '\0';
    s_ip[0] = '\0';
    s_fail_cnt = 0;
    s_pending_connect = false;
    wifi_state_set(APP_WIFI_STATE_IDLE, 0, true);
    return wifi_nvs_clear();
}

app_wifi_state_t app_wifi_get_state(void)
{
    return s_state;
}

uint16_t app_wifi_get_ssid(char *buf, uint16_t buflen)
{
    if (buf == NULL || buflen == 0) {
        return 0;
    }
    size_t n = strlen(s_ssid);
    if (n > buflen - 1) {
        n = buflen - 1;
    }
    memcpy(buf, s_ssid, n);
    buf[n] = '\0';
    return (uint16_t)n;
}

void app_wifi_get_ip(char *buf, uint16_t buflen)
{
    if (buf == NULL || buflen == 0) {
        return;
    }
    strlcpy(buf, s_ip, buflen);
}
