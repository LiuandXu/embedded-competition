#ifndef __UART_H_
#define __UART_H_

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "esp_err.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/**
 * @brief UART 默认缓冲区大小
 * 
 * 说明：
 * - RX 缓冲区不能太小，否则传感器自动上报时可能丢数据
 * - 对于 SHT30 ASCII 字符串来说，256 字节已经足够
 */
#define UART_DEFAULT_RX_BUF_SIZE      256
#define UART_DEFAULT_TX_BUF_SIZE      256

/**
 * @brief UART 接收超时时间，单位 ms
 */
#define UART_DEFAULT_READ_TIMEOUT_MS  100

/**
 * @brief UART 通用配置结构体
 * 
 * 通过这个结构体，可以让 uart 初始化函数适配 UART0 / UART1 / UART2，
 * 也可以适配不同波特率、不同 GPIO 引脚和不同数据格式。
 */
typedef struct
{
    uart_port_t uart_num;          /*!< UART 编号，例如 UART_NUM_1 */
    int tx_pin;                    /*!< UART TX 引脚 */
    int rx_pin;                    /*!< UART RX 引脚 */
    int rts_pin;                   /*!< UART RTS 引脚，不使用填 UART_PIN_NO_CHANGE */
    int cts_pin;                   /*!< UART CTS 引脚，不使用填 UART_PIN_NO_CHANGE */

    int baud_rate;                 /*!< 波特率，例如 9600 */
    uart_word_length_t data_bits;  /*!< 数据位，例如 UART_DATA_8_BITS */
    uart_stop_bits_t stop_bits;    /*!< 停止位，例如 UART_STOP_BITS_1 */
    uart_parity_t parity;          /*!< 校验位，例如 UART_PARITY_DISABLE */
    uart_hw_flowcontrol_t flow_ctrl; /*!< 硬件流控，一般为 UART_HW_FLOWCTRL_DISABLE */

    int rx_buffer_size;            /*!< 驱动层 RX 环形缓冲区大小 */
    int tx_buffer_size;            /*!< 驱动层 TX 环形缓冲区大小 */
} uart_user_config_t;


/**
 * @brief 初始化指定 UART
 * 
 * @param cfg UART 配置结构体指针
 * @return
 *      - ESP_OK 初始化成功
 *      - 其他值 初始化失败
 */
esp_err_t uart_user_init(const uart_user_config_t *cfg);


/**
 * @brief UART 发送指定长度数据
 * 
 * @param uart_num UART 编号
 * @param data 待发送数据指针
 * @param len 待发送数据长度
 * @return
 *      - >=0 实际写入字节数
 *      - <0 发送失败
 */
int uart_user_send_data(uart_port_t uart_num, const uint8_t *data, size_t len);


/**
 * @brief UART 发送字符串
 * 
 * @param uart_num UART 编号
 * @param str 待发送字符串，必须以 '\0' 结尾
 * @return
 *      - >=0 实际写入字节数
 *      - <0 发送失败
 */
int uart_user_send_string(uart_port_t uart_num, const char *str);


/**
 * @brief UART 接收数据
 * 
 * @param uart_num UART 编号
 * @param data 接收缓冲区
 * @param max_len 接收缓冲区最大长度
 * @param timeout_ms 超时时间，单位 ms
 * @return
 *      - >0 实际接收到的字节数
 *      - 0 超时未收到数据
 *      - <0 接收错误
 */
int uart_user_receive_data(uart_port_t uart_num,
                           uint8_t *data,
                           size_t max_len,
                           uint32_t timeout_ms);


/**
 * @brief 按行读取 UART 数据
 * 
 * @details
 * 读取直到遇到 '\n'，或者缓冲区满，或者超时。
 * 该函数会自动在末尾添加 '\0'，方便当作字符串处理。
 * 
 * @param uart_num UART 编号
 * @param line_buf 行缓冲区
 * @param buf_size 行缓冲区大小
 * @param timeout_ms 总超时时间，单位 ms
 * @return
 *      - >0 实际读取到的字符数，不包含末尾 '\0'
 *      - 0 超时未读到完整或有效数据
 *      - <0 参数错误或读取错误
 */
int uart_user_read_line(uart_port_t uart_num,
                        char *line_buf,
                        size_t buf_size,
                        uint32_t timeout_ms);


/**
 * @brief 清空 UART 接收缓存
 * 
 * @param uart_num UART 编号
 */
void uart_user_flush_input(uart_port_t uart_num);


/**
 * @brief 等待 UART 发送完成
 * 
 * @param uart_num UART 编号
 * @param timeout_ms 超时时间，单位 ms
 * @return ESP_OK 表示发送完成
 */
esp_err_t uart_user_wait_tx_done(uart_port_t uart_num, uint32_t timeout_ms);

#endif