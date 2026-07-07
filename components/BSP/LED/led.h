/**
 * @file led.h
 * @brief LED驱动头文件 - 提供ESP32 GPIO引脚控制LED的接口
 * 
 * @details 本模块封装了ESP32的GPIO控制功能，用于驱动LED指示灯。
 *          提供了初始化、状态设置、电平翻转等常用操作。
 * 
 * @author Intelligence_QianSai Team
 * @date 2026
 */

#ifndef __LED_H__
#define __LED_H__

#include "driver/gpio.h"

/**
 * @brief LED连接的GPIO引脚编号
 * @note 根据实际硬件连接修改此宏定义
 */
#define LED_GPIO_PIN GPIO_NUM_10

/**
 * @brief GPIO输出状态枚举
 */
enum GPIO_OUTPUT_STATE { 
    PIN_RESET = 0,   /**< 低电平（0）- LED熄灭 */
    PIN_SET   = 1    /**< 高电平（1）- LED点亮 */
};

/**
 * @brief LED控制宏函数
 * 
 * @param X 控制参数：非0值点亮LED，0值熄灭LED
 * 
 * @example 
 *   LED(1);  // 点亮LED
 *   LED(0);  // 熄灭LED
 */
#define LED(X) do { \
    (X) ? gpio_set_level(LED_GPIO_PIN, PIN_SET) : gpio_set_level(LED_GPIO_PIN, PIN_RESET); \
} while(0)

/**
 * @brief LED状态翻转宏函数
 * 
 * @details 读取当前LED状态并取反，实现闪烁效果
 * 
 * @example
 *   LED_TOGGLE();  // 如果当前亮则灭，如果当前灭则亮
 */
#define LED_TOGGLE() do { \
    gpio_set_level(LED_GPIO_PIN, !gpio_get_level(LED_GPIO_PIN)); \
} while(0)

/**
 * @brief LED初始化函数
 * 
 * @details 配置LED对应的GPIO引脚为推挽输出模式，并使能上拉电阻
 *          初始化完成后默认点亮LED
 * 
 * @return 无
 * 
 * @example
 *   led_init();  // 在使用LED前必须先调用此函数
 */
void led_init(void);

#endif /* __LED_H__ */