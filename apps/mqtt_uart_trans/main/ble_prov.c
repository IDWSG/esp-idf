#include "ble_prov.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <string.h>

static const char *TAG = "BLE_PROV";
static uint8_t ble_addr_type;
static uint16_t conn_handle = 0;

// 全局变量，供外部获取 WiFi 信息
char wifi_ssid[32] = {0};
char wifi_pass[64] = {0};
static bool ready_to_connect = false;

// 自定义的 128 位 UUID
static const ble_uuid128_t service_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                     0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t chr_write_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                     0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t chr_notify_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, 0x93, 0xf3,
                     0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e);

static uint16_t notify_handle = 0;

void ble_prov_notify(const char *msg) {
  if (conn_handle != 0 && notify_handle != 0) {
    struct os_mbuf *om = ble_hs_mbuf_from_flat(msg, strlen(msg));
    ble_gatts_notify_custom(conn_handle, notify_handle, om);
    ESP_LOGI(TAG, "发送 Notify 到手机: %s", msg);
  }
}

static int gatt_svr_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg) {
  switch (ctxt->op) {
  case BLE_GATT_ACCESS_OP_WRITE_CHR:
    if (attr_handle == (notify_handle - 1)) { // Write 句柄通常在 Notify 之前
      // 扩大到 256 字节，防止密码过长导致栈溢出
      char buf[256] = {0};
      uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
      if (len < sizeof(buf)) {
        ble_hs_mbuf_to_flat(ctxt->om, buf, len, NULL);
        ESP_LOGI(TAG, "收到写入数据: %s", buf);

        // 解析 "SSID,Password"
        char *comma = strchr(buf, ',');
        if (comma) {
          *comma = '\0';
          strncpy(wifi_ssid, buf, sizeof(wifi_ssid) - 1);
          strncpy(wifi_pass, comma + 1, sizeof(wifi_pass) - 1);
          ready_to_connect = true;
          ESP_LOGI(TAG, "解析成功: SSID=%s, PASS=%s", wifi_ssid, wifi_pass);
        } else {
          ESP_LOGW(TAG, "格式错误，请使用 'SSID,Password' 格式");
        }
      }
    }
    break;
  default:
    break;
  }
  return 0;
}

static const struct ble_gatt_svc_def gatt_svr_svcs[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY,
     .uuid = &service_uuid.u,
     .characteristics =
         (struct ble_gatt_chr_def[]){
             {
                 .uuid = &chr_write_uuid.u,
                 .access_cb = gatt_svr_access_cb,
                 .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
             },
             {
                 .uuid = &chr_notify_uuid.u,
                 .access_cb = gatt_svr_access_cb,
                 .flags = BLE_GATT_CHR_F_NOTIFY,
                 .val_handle = &notify_handle,
             },
             {0}}},
    {0}};

static int gap_event_cb(struct ble_gap_event *event, void *arg) {
  switch (event->type) {
  case BLE_GAP_EVENT_CONNECT:
    if (event->connect.status == 0) {
      conn_handle = event->connect.conn_handle;
      ESP_LOGI(TAG, "✅ 手机已连接，句柄: %d", conn_handle);
    } else {
      ESP_LOGE(TAG, "❌ 连接失败，状态: %d", event->connect.status);
      // 连接失败重新开启广播
      struct ble_gap_adv_params adv_params = {0};
      adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
      adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
      ble_gap_adv_start(ble_addr_type, NULL, BLE_HS_FOREVER, &adv_params,
                        gap_event_cb, NULL);
    }
    break;
  case BLE_GAP_EVENT_DISCONNECT:
    conn_handle = 0;
    ESP_LOGI(TAG, "手机已断开连接，重新开启广播");
    // 断开后重新广播
    struct ble_gap_adv_params adv_params = {0};
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    ble_gap_adv_start(ble_addr_type, NULL, BLE_HS_FOREVER, &adv_params,
                      gap_event_cb, NULL);
    break;
  case BLE_GAP_EVENT_ADV_COMPLETE:
    ESP_LOGI(TAG, "广播结束 (超时或被停止)");
    break;
  default:
    break;
  }
  return 0;
}

// 广播核心函数
static void ble_advertise(void) {
  struct ble_hs_adv_fields fields;
  memset(&fields, 0, sizeof(fields));
  fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  fields.name = (uint8_t *)"ESP-Config";
  fields.name_len = strlen("ESP-Config");
  fields.name_is_complete = 1;

  int rc = ble_gap_adv_set_fields(&fields);
  if (rc != 0) {
    ESP_LOGE(TAG, "设置广播字段失败: %d", rc);
    return;
  }

  // 把 128 位 UUID 放到 scan response（扫描响应包）里，避开广播包长度限制
  struct ble_hs_adv_fields rsp_fields;
  memset(&rsp_fields, 0, sizeof(rsp_fields));
  rsp_fields.uuids128 = &service_uuid;
  rsp_fields.num_uuids128 = 1;
  rsp_fields.uuids128_is_complete = 1;
  rc = ble_gap_adv_rsp_set_fields(&rsp_fields);
  if (rc != 0) {
    ESP_LOGE(TAG, "设置扫描响应字段失败: %d", rc);
    return;
  }

  // 显式配置广播参数（解决底层默认配置分配内存失败的问题）
  struct ble_gap_adv_params adv_params = {0};
  adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
  adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;

  rc = ble_gap_adv_start(ble_addr_type, NULL, BLE_HS_FOREVER, &adv_params,
                         gap_event_cb, NULL);
  if (rc == 0) {
    ESP_LOGI(TAG, " 蓝牙广播开启成功");
  } else {
    ESP_LOGE(TAG, " 开启广播失败: %d", rc);
  }
}

static void ble_host_task(void *param) {
  nimble_port_run();
  nimble_port_freertos_deinit();
}

static void ble_on_sync(void) {
  // 1. 获取并打印蓝牙 MAC 地址
  ble_addr_type = BLE_OWN_ADDR_PUBLIC; // 使用公共地址
  uint8_t addr_val[6] = {0};
  int rc = ble_hs_id_copy_addr(ble_addr_type, addr_val, NULL);
  if (rc == 0) {
    ESP_LOGI(TAG, "蓝牙 MAC 地址: %02x:%02x:%02x:%02x:%02x:%02x", addr_val[5],
             addr_val[4], addr_val[3], addr_val[2], addr_val[1], addr_val[0]);
  } else {
    // 如果公共地址没就绪，尝试推断自动地址
    ble_hs_id_infer_auto(0, &ble_addr_type);
    ble_hs_id_copy_addr(ble_addr_type, addr_val, NULL);
    ESP_LOGI(TAG, "蓝牙 MAC 地址(自动): %02x:%02x:%02x:%02x:%02x:%02x",
             addr_val[5], addr_val[4], addr_val[3], addr_val[2], addr_val[1],
             addr_val[0]);
  }

  // 2. 发起广播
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
  ESP_LOGI(TAG, "BLE 协议栈初始化完毕");
}

bool ble_prov_is_connected(void) { return ready_to_connect; }