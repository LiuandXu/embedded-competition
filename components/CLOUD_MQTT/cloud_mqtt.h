#ifndef __CLOUD_MQTT_H_
#define __CLOUD_MQTT_H_

#include "esp_err.h"

/* 巴法云 MQTT 配置 */
#define MQTT_BROKER_URI     "mqtt://bemfa.com:9501"
#define MQTT_CLIENT_ID      "5bc73203c70e4d5a8e5696f6ddbe965d"    /* 巴法云控制台的用户私钥 */
#define MQTT_TOPIC          "classroom4"                            /* 主题名称 */

/**
 * @brief 初始化 MQTT 客户端并连接巴法云
 * @return ESP_OK 成功
 */
esp_err_t cloud_mqtt_init(void);

/**
 * @brief 发送消息到云端
 * @param msg 要发送的消息字符串
 * @return ESP_OK 成功
 */
esp_err_t cloud_mqtt_publish(const char *msg);

/**
 * @brief 检查 MQTT 是否已连接
 * @return 1 已连接, 0 未连接
 */
int cloud_mqtt_is_connected(void);

#endif
