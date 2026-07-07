#ifndef __IR_AIRCON_H__
#define __IR_AIRCON_H__

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 红外空调档位定义
 */
typedef enum
{
    IR_AIRCON_LEVEL_1 = 1,   /*!< E3 01 */
    IR_AIRCON_LEVEL_2 = 2,   /*!< E3 02 */
    IR_AIRCON_LEVEL_3 = 3,   /*!< E3 03 */
    IR_AIRCON_LEVEL_4 = 4,   /*!< E3 04 */
    IR_AIRCON_LEVEL_OFF = 5, /*!< E3 05 */
} ir_aircon_level_t;

/**
 * @brief 红外空调控制模式
 */
typedef enum
{
    IR_AIRCON_CTRL_MODE_AUTO = 0,  /*!< 自动控制模式：允许人数控制 */
    IR_AIRCON_CTRL_MODE_VOICE,     /*!< 语音控制模式：忽略人数控制 */
} ir_aircon_control_mode_t;

/**
 * @brief 启动红外空调控制模块
 */
esp_err_t ir_aircon_start(void);

/**
 * @brief 设置红外空调控制模式
 */
esp_err_t ir_aircon_set_control_mode(ir_aircon_control_mode_t mode);

/**
 * @brief 获取当前红外空调控制模式
 */
ir_aircon_control_mode_t ir_aircon_get_control_mode(void);

/**
 * @brief 获取最近一次发送的空调档位
 *
 * @return 空调档位（IR_AIRCON_LEVEL_1~OFF），若从未发送则返回 IR_AIRCON_LEVEL_OFF
 */
ir_aircon_level_t ir_aircon_get_current_level(void);

/**
 * @brief 恢复自动控制模式
 *
 * @details
 * 收到 ASRPRO 指令 0x08 时调用。
 * 恢复后，人数控制重新生效。
 */
esp_err_t ir_aircon_enable_auto_control(void);

/**
 * @brief 按人数请求空调控制
 *
 * @details
 * 仅在 AUTO 模式下生效。
 * 如果当前是 VOICE 模式，则该请求会被忽略。
 */
esp_err_t ir_aircon_control_by_people(int people_count);

/**
 * @brief 通过字符串主动控制空调
 *
 * @details
 * 该接口会进入 VOICE 控制模式，避免后续自动控制覆盖。
 */
esp_err_t ir_aircon_control_by_string(const char *control_str);

/**
 * @brief 通过 ASRPRO 返回的语音命令控制空调
 *
 * @param voice_code ASRPRO 命令：
 *        0x01 -> E3 01
 *        0x02 -> E3 02
 *        0x03 -> E3 03
 *        0x04 -> E3 04
 *        0x05 -> E3 05
 */
esp_err_t ir_aircon_control_by_voice_code(uint8_t voice_code);

/**
 * @brief 通用空调控制接口
 *
 * @details
 * 如果 control_str 非空，则进入语音/主动控制模式；
 * 否则按人数自动控制。
 */
esp_err_t ir_aircon_control_request(int people_count, const char *control_str);

#ifdef __cplusplus
}
#endif

#endif