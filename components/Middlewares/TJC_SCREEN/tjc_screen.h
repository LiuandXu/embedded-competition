#ifndef __TJC_SCREEN_H__
#define __TJC_SCREEN_H__

#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "driver/uart.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 陶晶驰串口屏使用 UART2
 */
#define TJC_SCREEN_UART_NUM        UART_NUM_2

/**
 * @brief 串口屏波特率
 */
#define TJC_SCREEN_BAUD_RATE       115200

/**
 * @brief 串口屏 UART 引脚
 *
 * ESP32-S3 TX -> 串口屏 RX
 * ESP32-S3 RX -> 串口屏 TX
 */
#define TJC_SCREEN_TX_PIN          GPIO_NUM_15
#define TJC_SCREEN_RX_PIN          GPIO_NUM_14

#define TJC_SCREEN_RX_BUF_SIZE     256
#define TJC_SCREEN_TX_BUF_SIZE     512

/**
 * @brief 页面名称
 *
 * 如果 t2/t3 在 page0，则保持 page0。
 * 如果你的页面名称不是 page0，需要改这里。
 */
#define TJC_SCREEN_MAIN_PAGE       "page0"

/**
 * @brief 控件名称
 */
#define TJC_SCREEN_TEMP_OBJ        "t_temp"
#define TJC_SCREEN_HUMI_OBJ        "t_humi"
#define TJC_SCREEN_AC_OBJ          "t2"
#define TJC_SCREEN_LED_OBJ         "t3"
#define TJC_SCREEN_PEOPLE_OBJ      "t_people"

/**
 * @brief 初始化串口屏
 */
esp_err_t tjc_screen_init(void);

/**
 * @brief 发送一条串口屏命令
 *
 * @param cmd 不包含 0xFF 0xFF 0xFF
 */
esp_err_t tjc_screen_send_cmd(const char *cmd);

/**
 * @brief 设置文本控件内容
 *
 * @param obj_name 控件名称，例如 "t2"
 * @param text 文本内容，例如 "AC:OFF"
 */
esp_err_t tjc_screen_set_text(const char *obj_name, const char *text);

/**
 * @brief 更新温湿度
 */
esp_err_t tjc_screen_update_sht30(float temperature, float humidity);

/**
 * @brief 更新空调状态字符串
 *
 * @param state 示例：
 *        "OFF"
 *        "L1"
 *        "L2"
 *        "L3"
 *        "L4"
 */
esp_err_t tjc_screen_update_aircon_state(const char *state);

/**
 * @brief 根据空调档位更新 t2
 *
 * @param level
 *        1 -> AC:L1
 *        2 -> AC:L2
 *        3 -> AC:L3
 *        4 -> AC:L4
 *        5 -> AC:OFF
 */
esp_err_t tjc_screen_update_aircon_level(uint8_t level);

/**
 * @brief 更新灯光状态字符串
 *
 * @param state 示例：
 *        "OFF"
 *        "ON"
 *        "PART"
 */
esp_err_t tjc_screen_update_light_state(const char *state);

/**
 * @brief 根据开关状态更新灯光
 */
esp_err_t tjc_screen_update_light(bool on);

/**
 * @brief 更新串口屏人数显示
 *
 * @param count 检测到的人数
 *
 * @details
 * 将人数写入 t_people 控件。
 * 显示格式：P:XX
 * 当 count < 0 时显示 P:--（无效/未知）。
 *
 * @note
 * 由行人检测任务在每次推理完成后调用。
 * 使用 UART2 互斥锁保护，可与 SHT30 屏幕更新安全并发。
 */
esp_err_t tjc_screen_update_people_count(int count);

/**
 * @brief 缓存四区域人数，收到串口屏 'A' 时推送到 page1 的 n0~n4
 *
 * @param zone_people[4]  {左后, 右后, 左前, 右前} 各区域人数
 *
 * @details
 * 每帧仅更新模块级缓存，不发送 UART（不切页、不刷屏）。
 * 用户切到 page1 查人界面时屏幕回传 0x09，本函数非阻塞检测，
 * 收到后持锁一次性推送 n0.val=… n1.val=… n2.val=… n3.val=… n4.val=…
 * 用户已在 page1，无需切换页面，无闪烁。
 */
esp_err_t tjc_screen_update_zone_people(const int zone_people[4]);

/**
 * @brief 强制刷新 t2/t3 状态
 *
 * @details
 * 用于串口屏初始化完成后，把缓存状态重新写入 t2/t3。
 */
esp_err_t tjc_screen_refresh_status(void);

#ifdef __cplusplus
}
#endif

#endif