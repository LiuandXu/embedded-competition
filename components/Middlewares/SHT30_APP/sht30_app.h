#ifndef __SHT30_APP_H__
#define __SHT30_APP_H__

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 启动 SHT30 温湿度读取与陶晶驰串口屏显示功能
 *
 * @details
 * 内部会完成：
 * 1. 初始化 SHT30 使用的 UART1；
 * 2. 初始化陶晶驰串口屏使用的 UART2；
 * 3. 将 SHT30 设置为手动模式；
 * 4. 创建 SHT30 处理任务；
 * 5. 创建 1 秒周期软件定时器；
 * 6. 每秒读取一次温湿度并更新到串口屏。
 */
esp_err_t sht30_app_start(void);

/**
 * @brief 获取最近一次温度读数
 *
 * @return 温度值（摄氏度），若无数据则返回 -999.0f
 */
float sht30_app_get_temperature(void);

/**
 * @brief 获取最近一次湿度读数
 *
 * @return 湿度值（%RH），若无数据则返回 -999.0f
 */
float sht30_app_get_humidity(void);

#ifdef __cplusplus
}
#endif

#endif