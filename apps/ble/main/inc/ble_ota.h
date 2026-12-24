#ifndef BLE_OTA_H
#define BLE_OTA_H

/*
 * OTA 帧格式常量，与原工程 ota.h 保持一致：
 *   OTA_PKT_LEN = 2B cmd/index + 16B data + 2B CRC16 = 20B
 *   CRC16/MODBUS 覆盖前 (OTA_PKT_LEN - 2) = 18 字节
 */
#define OTA_BUFF_LEN      64
#define OTA_PKT_LEN       20
#define OTA_DATA_LEN      (OTA_PKT_LEN - 4)   /* 16B 固件数据 */
#define OTA_PAGE_SIZE     256                 /* FLASH_PAGE_SIZE，每 16 包写一次 */
#define OTA_FW_MAX_SIZE   7168                /* 最大包数，7168 * 16 = 112KB */
#define OTA_TIMER_TICK_MS 3000                /* _MS(3000) */
#define OTA_MAX_TIMEOUT   1000                /* 3000s */

#define OTA_CMD_START     0xFF01
#define OTA_CMD_END       0xFF02

/* 帧 [8]：主机声明的当前运行区，决定目标 bank */
#define BANK_A_FIRMWATE   0x02                /* 当前 A 区 -> 升级 B 区 */
#define BANK_B_FIRMWATE   0x01                /* 当前 B 区 -> 升级 A 区 */

enum ota_state {
    OTA_IDLE,
    OTA_START,
    OTA_BUSY,
    OTA_ERROR,
    OTA_END,
};

enum ota_err_code {
    OTA_ERR_NONE      = 0,
    OTA_ERR_BANK_ADDR = 0x5501,
    OTA_ERR_PKT_LEN   = 0x5502,
    OTA_ERR_CRC       = 0x5504,
    OTA_ERR_FW        = 0x5508,
    OTA_ERR_TIMEOUT   = 0x5510,
    OTA_ERR_INDEX     = 0x5512,
    OTA_ERR_MAC       = 0x5514,
    OTA_ERR_FAIL      = 0x55AA,
};

void ble_ota_init(void);
void ble_ota_on_disconnect(void);

#endif /* BLE_OTA_H */
