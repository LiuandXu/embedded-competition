#include "iic.h"

#include "esp_log.h"

static const char *TAG = "IIC";

i2c_obj_t iic_master[I2C_NUM_MAX] = {
    [I2C_NUM_0] = {
        .port = I2C_NUM_0,
        .init_flag = ESP_ERR_INVALID_STATE,
    },
    [I2C_NUM_1] = {
        .port = I2C_NUM_1,
        .init_flag = ESP_ERR_INVALID_STATE,
    },
};

/**
 * @brief 记录 I2C 驱动是否已经安装
 */
static bool s_i2c_driver_installed[I2C_NUM_MAX] = {false};


esp_err_t iic_init(i2c_port_t iic_port)
{
    if (iic_port == I2C_NUM_0)
    {
        return iic_init_custom(I2C_NUM_0,
                               IIC0_SDA_GPIO_PIN,
                               IIC0_SCL_GPIO_PIN,
                               IIC_FREQ);
    }
    else if (iic_port == I2C_NUM_1)
    {
        return iic_init_custom(I2C_NUM_1,
                               IIC1_SDA_GPIO_PIN,
                               IIC1_SCL_GPIO_PIN,
                               IIC_FREQ);
    }

    return ESP_ERR_INVALID_ARG;
}


esp_err_t iic_init_custom(i2c_port_t iic_port,
                          gpio_num_t sda,
                          gpio_num_t scl,
                          uint32_t clk_speed)
{
    if (iic_port >= I2C_NUM_MAX || clk_speed == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_config_t iic_config_struct = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = sda,
        .scl_io_num = scl,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = clk_speed,
    };

    esp_err_t ret = i2c_param_config(iic_port, &iic_config_struct);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "i2c_param_config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = i2c_driver_install(iic_port,
                             I2C_MODE_MASTER,
                             I2C_MASTER_RX_BUF_DISABLE,
                             I2C_MASTER_TX_BUF_DISABLE,
                             0);

    /*
     * 如果重复安装，ESP-IDF 会返回 ESP_ERR_INVALID_STATE。
     * 这里可以视情况认为已经初始化。
     */
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE)
    {
        ESP_LOGE(TAG, "i2c_driver_install failed: %s", esp_err_to_name(ret));
        return ret;
    }

    iic_master[iic_port].port = iic_port;
    iic_master[iic_port].sda = sda;
    iic_master[iic_port].scl = scl;
    iic_master[iic_port].clk_speed = clk_speed;
    iic_master[iic_port].init_flag = ESP_OK;

    ESP_LOGI(TAG,
             "I2C%d init ok, SDA=%d, SCL=%d, freq=%lu",
             iic_port,
             sda,
             scl,
             (unsigned long)clk_speed);

    return ESP_OK;
}


esp_err_t i2c_transfer(i2c_obj_t *self,
                       uint16_t addr,
                       size_t n,
                       i2c_buf_t *bufs,
                       unsigned int flags)
{
    if (self == NULL || bufs == NULL || n == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (self->init_flag != ESP_OK)
    {
        return ESP_ERR_INVALID_STATE;
    }

    i2c_cmd_handle_t cmd = i2c_cmd_link_create();
    if (cmd == NULL)
    {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = ESP_OK;
    size_t data_len = 0;

    bool do_write = flags & I2C_FLAG_WRITE;
    bool do_read = flags & I2C_FLAG_READ;

    /*
     * 情况一：先写
     */
    if (do_write)
    {
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_WRITE, ACK_CHECK_EN);

        /*
         * 如果是写后读，则默认第一个 buf 是写数据。
         * 如果是纯写，则所有 buf 都是写数据。
         */
        size_t write_count = do_read ? 1 : n;

        for (size_t i = 0; i < write_count; i++)
        {
            if (bufs[i].len > 0 && bufs[i].buf != NULL)
            {
                i2c_master_write(cmd, bufs[i].buf, bufs[i].len, ACK_CHECK_EN);
                data_len += bufs[i].len;
            }
        }

        /*
         * 如果是纯写，到这里就结束。
         */
        if (!do_read)
        {
            if (flags & I2C_FLAG_STOP)
            {
                i2c_master_stop(cmd);
            }

            ret = i2c_master_cmd_begin(self->port,
                                       cmd,
                                       pdMS_TO_TICKS(100 + data_len * 2));
            i2c_cmd_link_delete(cmd);
            return ret;
        }

        /*
         * 如果是写后读，后续从 bufs[1] 开始读。
         */
        bufs++;
        n--;
    }

    /*
     * 情况二：读，或者写后读
     */
    if (do_read)
    {
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, (addr << 1) | I2C_MASTER_READ, ACK_CHECK_EN);

        for (size_t i = 0; i < n; i++)
        {
            if (bufs[i].len > 0 && bufs[i].buf != NULL)
            {
                i2c_master_read(cmd,
                                bufs[i].buf,
                                bufs[i].len,
                                i == (n - 1) ? I2C_MASTER_LAST_NACK : I2C_MASTER_ACK);
                data_len += bufs[i].len;
            }
        }
    }

    if (flags & I2C_FLAG_STOP)
    {
        i2c_master_stop(cmd);
    }

    ret = i2c_master_cmd_begin(self->port,
                               cmd,
                               pdMS_TO_TICKS(100 + data_len * 2));

    i2c_cmd_link_delete(cmd);

    return ret;
}


esp_err_t i2c_write_bytes(i2c_obj_t *self,
                          uint16_t addr,
                          const uint8_t *data,
                          size_t len)
{
    if (data == NULL || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_buf_t buf = {
        .len = len,
        .buf = (uint8_t *)data,
    };

    return i2c_transfer(self,
                        addr,
                        1,
                        &buf,
                        I2C_FLAG_WRITE | I2C_FLAG_STOP);
}


esp_err_t i2c_read_bytes(i2c_obj_t *self,
                         uint16_t addr,
                         uint8_t *data,
                         size_t len)
{
    if (data == NULL || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_buf_t buf = {
        .len = len,
        .buf = data,
    };

    return i2c_transfer(self,
                        addr,
                        1,
                        &buf,
                        I2C_FLAG_READ | I2C_FLAG_STOP);
}


esp_err_t i2c_write_read(i2c_obj_t *self,
                         uint16_t addr,
                         const uint8_t *write_data,
                         size_t write_len,
                         uint8_t *read_data,
                         size_t read_len)
{
    if (write_data == NULL || write_len == 0 ||
        read_data == NULL || read_len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    i2c_buf_t bufs[2] = {
        {
            .len = write_len,
            .buf = (uint8_t *)write_data,
        },
        {
            .len = read_len,
            .buf = read_data,
        },
    };

    return i2c_transfer(self,
                        addr,
                        2,
                        bufs,
                        I2C_FLAG_WRITE | I2C_FLAG_READ | I2C_FLAG_STOP);
}
esp_err_t iic_slave_init_custom(i2c_port_t iic_port,
                                gpio_num_t sda,
                                gpio_num_t scl,
                                uint16_t slave_addr,
                                size_t rx_buf_len,
                                size_t tx_buf_len,
                                bool enable_internal_pullup)
{
    if (iic_port >= I2C_NUM_MAX)
    {
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * I2C 7 位地址范围是 0x00 ~ 0x7F。
     */
    if (slave_addr > 0x7F)
    {
        ESP_LOGE(TAG, "invalid I2C slave addr: 0x%X", slave_addr);
        return ESP_ERR_INVALID_ARG;
    }

    if (!GPIO_IS_VALID_GPIO(sda) || !GPIO_IS_VALID_GPIO(scl))
    {
        ESP_LOGE(TAG, "invalid I2C gpio, SDA=%d, SCL=%d", sda, scl);
        return ESP_ERR_INVALID_ARG;
    }

    if (rx_buf_len == 0)
    {
        rx_buf_len = 128;
    }

    if (tx_buf_len == 0)
    {
        tx_buf_len = 128;
    }

    /*
     * 如果该 I2C 端口已经被安装，则检查是否是相同的从机配置。
     * 避免一个端口同时被配置成 master 和 slave。
     */
    if (s_i2c_driver_installed[iic_port])
    {
        if (iic_master[iic_port].mode == I2C_MODE_SLAVE &&
            iic_master[iic_port].sda == sda &&
            iic_master[iic_port].scl == scl &&
            iic_master[iic_port].slave_addr == slave_addr)
        {
            return ESP_OK;
        }

        ESP_LOGE(TAG, "I2C%d already used by another config", iic_port);
        return ESP_ERR_INVALID_STATE;
    }

    i2c_config_t iic_config_struct = {0};

    iic_config_struct.mode = I2C_MODE_SLAVE;
    iic_config_struct.sda_io_num = sda;
    iic_config_struct.scl_io_num = scl;
    iic_config_struct.sda_pullup_en = enable_internal_pullup ?
                                      GPIO_PULLUP_ENABLE :
                                      GPIO_PULLUP_DISABLE;
    iic_config_struct.scl_pullup_en = enable_internal_pullup ?
                                      GPIO_PULLUP_ENABLE :
                                      GPIO_PULLUP_DISABLE;

    /*
     * 7 位从机地址。
     *
     * 注意：
     * ASRPRO 上位机中也要配置同样的 7 位地址。
     */
    iic_config_struct.slave.addr_10bit_en = 0;
    iic_config_struct.slave.slave_addr = slave_addr;

    esp_err_t ret = i2c_param_config(iic_port, &iic_config_struct);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "i2c slave param config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = i2c_driver_install(iic_port,
                             I2C_MODE_SLAVE,
                             rx_buf_len,
                             tx_buf_len,
                             0);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "i2c slave driver install failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_i2c_driver_installed[iic_port] = true;

    iic_master[iic_port].port = iic_port;
    iic_master[iic_port].sda = sda;
    iic_master[iic_port].scl = scl;
    iic_master[iic_port].clk_speed = 0;
    iic_master[iic_port].mode = I2C_MODE_SLAVE;
    iic_master[iic_port].slave_addr = slave_addr;
    iic_master[iic_port].rx_buf_len = rx_buf_len;
    iic_master[iic_port].tx_buf_len = tx_buf_len;
    iic_master[iic_port].init_flag = ESP_OK;

    ESP_LOGI(TAG,
             "I2C%d slave init ok, SDA=%d, SCL=%d, addr=0x%02X",
             iic_port,
             sda,
             scl,
             slave_addr);

    return ESP_OK;
}


int iic_slave_read_bytes(i2c_obj_t *self,
                         uint8_t *data,
                         size_t len,
                         uint32_t timeout_ms)
{
    if (self == NULL || data == NULL || len == 0)
    {
        return -1;
    }

    if (self->init_flag != ESP_OK || self->mode != I2C_MODE_SLAVE)
    {
        return -1;
    }

    return i2c_slave_read_buffer(self->port,
                                 data,
                                 len,
                                 pdMS_TO_TICKS(timeout_ms));
}


int iic_slave_write_bytes(i2c_obj_t *self,
                          const uint8_t *data,
                          size_t len,
                          uint32_t timeout_ms)
{
    if (self == NULL || data == NULL || len == 0)
    {
        return -1;
    }

    if (self->init_flag != ESP_OK || self->mode != I2C_MODE_SLAVE)
    {
        return -1;
    }

    return i2c_slave_write_buffer(self->port,
                                  data,
                                  len,
                                  pdMS_TO_TICKS(timeout_ms));
}