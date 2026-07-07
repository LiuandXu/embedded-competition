#ifndef __IIC_H__
#define __IIC_H__

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "driver/gpio.h"
#include "driver/i2c.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _i2c_obj_t {
    i2c_port_t port;
    gpio_num_t scl;
    gpio_num_t sda;
    uint32_t clk_speed;
    /**
     * @brief 当前 I2C 工作模式
     *
     * 可以是：
     * - I2C_MODE_MASTER
     * - I2C_MODE_SLAVE
     */
    i2c_mode_t mode;
    /**
     * @brief 从机地址，仅从机模式使用
     */
    uint16_t slave_addr;
    /**
     * @brief 从机 RX/TX 缓冲区大小
     */
    size_t rx_buf_len;
    size_t tx_buf_len;
    esp_err_t init_flag;
} i2c_obj_t;

typedef struct _i2c_buf_t {
    size_t len;
    uint8_t *buf;
} i2c_buf_t;

extern i2c_obj_t iic_master[I2C_NUM_MAX];

#define I2C_FLAG_READ       (0x01)
#define I2C_FLAG_STOP       (0x02)
#define I2C_FLAG_WRITE      (0x04)

#define IIC0_SDA_GPIO_PIN   GPIO_NUM_19
#define IIC0_SCL_GPIO_PIN   GPIO_NUM_20

#define IIC1_SDA_GPIO_PIN   GPIO_NUM_5
#define IIC1_SCL_GPIO_PIN   GPIO_NUM_4

#define IIC_FREQ            400000

#define I2C_MASTER_TX_BUF_DISABLE  0
#define I2C_MASTER_RX_BUF_DISABLE  0

#define ACK_CHECK_EN        0x1

/**
 * @brief 初始化默认 I2C 端口
 */
esp_err_t iic_init(i2c_port_t iic_port);

/**
 * @brief 使用自定义引脚和频率初始化 I2C
 */
esp_err_t iic_init_custom(i2c_port_t iic_port,
                          gpio_num_t sda,
                          gpio_num_t scl,
                          uint32_t clk_speed);

/**
 * @brief I2C 组合传输
 */
esp_err_t i2c_transfer(i2c_obj_t *self,
                       uint16_t addr,
                       size_t n,
                       i2c_buf_t *bufs,
                       unsigned int flags);

/**
 * @brief I2C 写数据
 */
esp_err_t i2c_write_bytes(i2c_obj_t *self,
                          uint16_t addr,
                          const uint8_t *data,
                          size_t len);

/**
 * @brief I2C 读数据
 */
esp_err_t i2c_read_bytes(i2c_obj_t *self,
                         uint16_t addr,
                         uint8_t *data,
                         size_t len);

/**
 * @brief I2C 写寄存器后读数据
 */
esp_err_t i2c_write_read(i2c_obj_t *self,
                         uint16_t addr,
                         const uint8_t *write_data,
                         size_t write_len,
                         uint8_t *read_data,
                         size_t read_len);

 /**
 * @brief 使用自定义引脚初始化 I2C 从机
 *
 * @param iic_port I2C 端口号，例如 I2C_NUM_0
 * @param sda SDA 引脚
 * @param scl SCL 引脚
 * @param slave_addr 7 位 I2C 从机地址
 * @param rx_buf_len 从机接收缓冲区大小
 * @param tx_buf_len 从机发送缓冲区大小
 * @param enable_internal_pullup 是否启用内部上拉
 *
 * @return ESP_OK 表示初始化成功
 */
esp_err_t iic_slave_init_custom(i2c_port_t iic_port,
                                gpio_num_t sda,
                                gpio_num_t scl,
                                uint16_t slave_addr,
                                size_t rx_buf_len,
                                size_t tx_buf_len,
                                bool enable_internal_pullup);

/**
 * @brief I2C 从机读取主机写入的数据
 *
 * @param self I2C 对象
 * @param data 接收缓冲区
 * @param len 最大读取长度
 * @param timeout_ms 超时时间，单位 ms
 *
 * @return
 *      - >0 实际读取字节数
 *      - 0 超时未读到数据
 *      - <0 参数或状态错误
 */
int iic_slave_read_bytes(i2c_obj_t *self,
                         uint8_t *data,
                         size_t len,
                         uint32_t timeout_ms);

/**
 * @brief I2C 从机预写数据，供主机读取
 *
 * 当前 ASRPRO 只向 ESP32 写数据，本接口暂时可不用。
 */
int iic_slave_write_bytes(i2c_obj_t *self,
                          const uint8_t *data,
                          size_t len,
                          uint32_t timeout_ms);                        

#ifdef __cplusplus
}
#endif

#endif