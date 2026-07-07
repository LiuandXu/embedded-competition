#ifndef __ASRPRO_VOICE_H__
#define __ASRPRO_VOICE_H__

#include "esp_err.h"
#include "driver/i2c.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief ASRPRO 与 ESP32-S3 的 IIC 通信端口
 *
 * ESP32-S3 作为 IIC 从机。
 */
#define ASRPRO_I2C_PORT             I2C_NUM_0

/**
 * @brief ESP32-S3 IIC 从机地址
 *
 * 注意：
 * 这是 7 位地址。
 * ASRPRO 上位机中也需要配置为 0x28。
 *
 * 如果 ASRPRO 的 API 使用 8 位地址：
 * - 写地址 = 0x28 << 1 = 0x50
 * - 读地址 = 0x51
 */
#define ASRPRO_I2C_SLAVE_ADDR       0x28

/**
 * @brief ASRPRO IIC 引脚
 *
 * 用户要求：
 * - SDA 使用 GPIO6
 * - SCL 使用 GPIO5
 */
#define ASRPRO_I2C_SDA_GPIO         GPIO_NUM_6
#define ASRPRO_I2C_SCL_GPIO         GPIO_NUM_5

/**
 * @brief 启动 ASRPRO 语音控制模块
 *
 * @details
 * 内部会完成：
 * 1. 初始化 LED 控制模块；
 * 2. 启动红外空调控制模块；
 * 3. 初始化 ESP32-S3 IIC 从机；
 * 4. 创建 IIC 接收任务；
 * 5. 根据 ASRPRO 返回命令控制空调和灯光。
 */
esp_err_t asrpro_voice_start(void);

#ifdef __cplusplus
}
#endif

#endif