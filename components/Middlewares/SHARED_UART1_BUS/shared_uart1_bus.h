#ifndef __SHARED_UART1_BUS_H__
#define __SHARED_UART1_BUS_H__

#include "esp_err.h"
#include "driver/uart.h"
#include "driver/gpio.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 共享 UART1 总线编号
 *
 * 当前 UART1 同时被以下设备复用：
 * 1. 串口 SHT30 温湿度传感器
 * 2. 红外空调控制模块
 */
#define SHARED_UART1_NUM              UART_NUM_1

/**
 * @brief UART1 引脚配置
 * ESP32-S3 TX -> SHT30 RX / 红外模块 RX
 * ESP32-S3 RX -> SHT30 TX
 *
 * 如果红外模块只需要接收控制指令，通常只需要连接 ESP32 TX 到红外模块 RX。
 */
#define SHARED_UART1_TX_PIN           GPIO_NUM_17
#define SHARED_UART1_RX_PIN           GPIO_NUM_16

/**
 * @brief UART1 通信参数
 */
#define SHARED_UART1_BAUD_RATE        9600

#define SHARED_UART1_RX_BUF_SIZE      256
#define SHARED_UART1_TX_BUF_SIZE      256

/**
 * @brief 初始化共享 UART1 总线
 *
 * @details
 * 该函数是幂等的，可以被 SHT30_APP 和 IR_AIRCON 多次调用。
 * 第一次调用会真正初始化 UART1，后续调用直接返回 ESP_OK。
 *
 * @return
 *      - ESP_OK 成功
 *      - 其他值 初始化失败
 */
esp_err_t shared_uart1_bus_init(void);

/**
 * @brief 获取共享 UART1 总线互斥锁
 *
 * @param ticks_to_wait 等待时间，FreeRTOS tick
 *
 * @return
 *      - ESP_OK 获取成功
 *      - ESP_ERR_TIMEOUT 获取超时
 *      - ESP_FAIL 互斥锁不存在
 */
esp_err_t shared_uart1_bus_lock(TickType_t ticks_to_wait);

/**
 * @brief 释放共享 UART1 总线互斥锁
 */
void shared_uart1_bus_unlock(void);

/**
 * @brief 获取共享 UART1 编号
 *
 * @return UART 端口号
 */
uart_port_t shared_uart1_bus_get_uart_num(void);

#ifdef __cplusplus
}
#endif

#endif