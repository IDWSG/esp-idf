#include "ble_prov.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <string.h>

static const char *TAG = "BLE_PROV";
static uint8_t ble_addr_type;
static uint16_t conn_handle = 0;

// 蓝牙状态变量
char wifi_ssid[32] = {0};
char wifi_pass[64] = {0};
static bool ready_to_connect = false;

// 定义我们的自定义 128 位 UUID
// 服务 UUID: 6E400001-B5A3-F393-E0A9-E50E24DCCA9E
// 特征 Write UUID (手机 -> ESP): 6E400002-B5A3-F393-E0A9-E50E24DCCA9E
// 特征 Notify UUID (ESP -> 手机): 6E400003-B5A3-F393-E0A9-E50E24DCCA9E
static const ble_uuid128_t service_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                     0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t chr_write_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                     0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t chr_notify_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                     0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e);

static uint16_t notify_handle;

// 通过 Notify 向手机发送消息
void ble_prov_notify(const char *msg) {
  if (conn_handle != 0) {
    struct os_mbuf *om = ble_hs_mbuf_from_flat(msg, strlen(msg));
    ble_gatts_notify_custom(conn_handle, notify_handle, om);
    ESP_LOGI(TAG, "发送 Notify: %s", msg);
  }
}

// GATT 访问回调函数
static int gatt_svr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg) {
  switch (ctxt->op) {
  case BLE_GATT_ACCESS_OP_WRITE_CHR:
    // 手机往 Write 特征里写了数据
    if (attr_handle == (notify_handle + 1)) { // 粗略判断写操作句柄
      char buf[128] = {0};
      uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
      if (len < sizeof(buf)) {
        ble_hs_mbuf_to_flat(ctxt->om, buf, len, NULL);
        ESP_LOGI(TAG, "收到 WiFi 信息: %s", buf);

        // 解析 "SSID,Password"
        char *comma = strchr(buf, ',');
        if (comma) {
          *comma = '\0';
          strncpy(wifi_ssid, buf, sizeof(wifi_ssid) - 1);
          strncpy(wifi_pass, comma + 1, sizeof(wifi_pass) - 1);
          ready_to_connect = true;
        }
      }
    }
    break;
  default:
    break;
  }
  return 0;
}

// 定义 GATT 服务结构
static const struct ble_gatt_svc_def gatt_svr_svcs[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &service_uuid.u,
     .characteristics =
         (struct ble_gatt_chr_def[]){
             {
                 // 写特征 (接收 WiFi 密码)
                 .uuid = &chr_write_uuid.u,
                 .access_cb = gatt_svr_access_cb,
                 .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
             },
             {
                 // 通知特征 (发送状态给手机)
                 .uuid = &chr_notify_uuid.u,
                 .access_cb = gatt_svr_access_cb,
                 .flags = BLE_GATT_CHR_F_NOTIFY,
                 .val_handle = &notify_handle,
             },
             {0} // 结束标志
         }},
    {0}};

// GAP 事件回调
static int gap_event_cb(struct ble_gap_event *event, void *arg) {
  switch (event->type) {
  case BLE_GAP_EVENT_CONNECT:
    if (event->connect.status == 0) {
      conn_handle = event->connect.conn_handle;
      ESP_LOGI(TAG, "手机已连接");
    }
    break;
  case BLE_GAP_EVENT_DISCONNECT:
    conn_handle = 0;
    ESP_LOGI(TAG, "手机已断开");
    // 重新开始广播
    ble_gap_adv_start(ble_addr_type, NULL, BLE_HS_FOREVER, NULL, gap_event_cb,
                      NULL);
    break;
  }
  return 0;
}

// 广播配置
static void ble_advertise(void) {
  struct ble_hs_adv_fields fields;
  memset(&fields, 0, sizeof(fields));

  // 1. 设置通用发现标志
  fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;

  // 2. 设置名字
  fields.name = (uint8_t *)"ESP32";
  fields.name_len = strlen("ESP32");
  fields.name_is_complete = 1;

  // 3. 声明服务 UUID
  ble_uuid128_t service_uuid128 =
      BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93,
                       0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
  uint8_t uuid128[16];
  ble_uuid_to_str(
      (ble_uuid_t *)&service_uuid128,
      (char *)uuid128); // 这里其实只是为了占位，正确的做法是直接提取字节
  // 由于 NimBLE 的 API 封装，最简单的写法是直接把 UUID 放进 fields.uuids128 里
  fields.uuids128 = &service_uuid128;
  fields.num_uuids128 = 1;
  fields.uuids128_is_complete = 1;

  // 4. 设置广播参数并开始
  int rc = ble_gap_adv_set_fields(&fields);
  if (rc != 0) {
    ESP_LOGE(TAG, "设置广播字段失败: %d", rc);
    return;
  }

  rc = ble_gap_adv_start(ble_addr_type, NULL, BLE_HS_FOREVER, NULL,
                         gap_event_cb, NULL);
  if (rc != 0) {
    ESP_LOGE(TAG, "开启广播失败: %d", rc);
  } else {
    ESP_LOGI(TAG, "蓝牙广播已开启，等待手机连接...");
  }
}
static void ble_host_task(void *param) {
  nimble_port_run();
  nimble_port_freertos_deinit();
}

static void ble_on_sync(void) {
  ble_hs_id_infer_auto(0, &ble_addr_type);
  ble_advertise();
}

void ble_prov_init(void) {
  nimble_port_init();
  ble_svc_gap_init();
  ble_svc_gatt_init();
  ble_gatts_count_cfg(gatt_svr_svcs);
  ble_gatts_add_svcs(gatt_svr_svcs);

  ble_hs_cfg.sync_cb = ble_on_sync;

  nimble_port_freertos_init(ble_host_task);
  ESP_LOGI(TAG, "BLE 配网服务已启动，等待手机连接...");
}

bool ble_prov_is_connected(void) {
  return conn_handle != 0 && ready_to_connect;
}