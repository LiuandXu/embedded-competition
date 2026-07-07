#ifndef __IOT_APP_H__
#define __IOT_APP_H__

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 物联网上报间隔，毫秒
 */
#define IOT_APP_REPORT_INTERVAL_MS      5000

/**
 * @brief 物联网上报任务栈大小
 */
#define IOT_APP_TASK_STACK_SIZE         4096

/**
 * @brief 物联网上报任务优先级（最低优先级，不影响核心功能）
 */
#define IOT_APP_TASK_PRIORITY           2

/**
 * @brief 初始化物联网模块（WiFi + MQTT 连接）
 *
 * @details
 * 内部完成：
 * 1. WiFi STA 连接
 * 2. 巴法云 MQTT 连接
 *
 * @note
 * 必须在所有其他模块之前调用（需要 NVS/网络栈最先初始化）。
 * 这是一个阻塞调用；WiFi 和 MQTT 连接成功后返回。
 *
 * @return
 *      - ESP_OK 连接成功
 *      - ESP_FAIL WiFi 或 MQTT 连接失败
 */
esp_err_t iot_app_init(void);

/**
 * @brief 启动物联网数据上报任务
 *
 * @details
 * 创建 FreeRTOS 任务，定期采集各模块数据并通过 MQTT 上报巴法云。
 *
 * 上报数据包括：
 * - 人数（来自 pedestrian_detect_app）
 * - 温度、湿度（来自 sht30_app）
 * - 空调档位（来自 ir_aircon）
 *
 * @note
 * 必须在所有数据源模块启动之后调用。
 *
 * @return
 *      - ESP_OK 任务创建成功
 *      - ESP_FAIL 任务创建失败
 */
esp_err_t iot_app_start(void);

#ifdef __cplusplus
}
#endif

#endif /* __IOT_APP_H__ */
