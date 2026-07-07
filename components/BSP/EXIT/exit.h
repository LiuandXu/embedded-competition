#ifndef __EXIT_H__
#define __EXIT_H__

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 外部中断回调函数类型
 *
 * @param gpio_num 触发中断的 GPIO 编号
 * @param user_data 用户自定义参数
 *
 * @note
 * 该回调函数在 ISR 中断上下文中执行。
 * 因此回调内部不要执行阻塞操作，例如：
 * - vTaskDelay()
 * - printf()
 * - ESP_LOGx()
 * - 普通队列发送函数
 *
 * 如果要通知任务，应使用：
 * - xTaskNotifyFromISR()
 * - xTaskNotifyGiveFromISR()
 * - xQueueSendFromISR()
 */
typedef void (*exit_callback_t)(gpio_num_t gpio_num, void *user_data);

/**
 * @brief 初始化指定 GPIO 为外部中断输入
 *
 * @param gpio_num GPIO 编号
 * @param intr_type 中断触发方式，例如 GPIO_INTR_NEGEDGE
 * @param pull_up 是否使能内部上拉
 * @param pull_down 是否使能内部下拉
 *
 * @return
 *      - ESP_OK 初始化成功
 *      - 其他值 初始化失败
 */
esp_err_t exit_init(gpio_num_t gpio_num,
                    gpio_int_type_t intr_type,
                    bool pull_up,
                    bool pull_down);

/**
 * @brief 注册外部中断回调函数
 *
 * @param cb 用户回调函数
 * @param user_data 用户自定义参数
 */
void exit_register_callback(exit_callback_t cb, void *user_data);

/**
 * @brief 反初始化外部中断，释放指定 GPIO 的中断资源
 *
 * @param gpio_num 需要移除中断的 GPIO 编号
 *
 * @return
 *      - ESP_OK 反初始化成功
 *      - 其他值 反初始化失败
 */
esp_err_t exit_deinit(gpio_num_t gpio_num);

#ifdef __cplusplus
}
#endif

#endif