#ifndef __WIFI_H_
#define __WIFI_H_

#include "esp_err.h"

#define WIFI_SSID       "iQOO 12"
#define WIFI_PASSWORD   "12345678"

/**
 * @brief 初始化并连接 WiFi (STA 模式)
 * @return ESP_OK 连接成功
 */
esp_err_t wifi_init(void);

#endif
