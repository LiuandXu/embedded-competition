#include "uart.h"

#include "esp_log.h"

static const char *TAG = "uart_user";

/**
 * @brief 初始化指定 UART
 */
esp_err_t uart_user_init(const uart_user_config_t *cfg)
{
    if (cfg == NULL)
    {
        ESP_LOGE(TAG, "uart_user_init failed: cfg is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    if (cfg->uart_num >= UART_NUM_MAX)
    {
        ESP_LOGE(TAG, "uart_user_init failed: invalid uart_num");
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * 配置 UART 通信参数。
     */
    uart_config_t uart_config = {
        .baud_rate = cfg->baud_rate,
        .data_bits = cfg->data_bits,
        .parity    = cfg->parity,
        .stop_bits = cfg->stop_bits,
        .flow_ctrl = cfg->flow_ctrl,
        .source_clk = UART_SCLK_DEFAULT,
    };

    /*
     * 配置 UART 参数。
     */
    esp_err_t ret = uart_param_config(cfg->uart_num, &uart_config);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "uart_param_config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 配置 UART 引脚。
     * 如果不使用 RTS/CTS，传入 UART_PIN_NO_CHANGE 即可。
     */
    ret = uart_set_pin(cfg->uart_num,
                       cfg->tx_pin,
                       cfg->rx_pin,
                       cfg->rts_pin,
                       cfg->cts_pin);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "uart_set_pin failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 安装 UART 驱动。
     * 
     * 注意：
     * - rx_buffer_size 是驱动层接收环形缓冲区。
     * - tx_buffer_size 是驱动层发送环形缓冲区。
     * - 这里不使用 UART 事件队列，所以 queue_size 传 0。
     */
    int rx_buf_size = cfg->rx_buffer_size > 0 ?
                      cfg->rx_buffer_size :
                      UART_DEFAULT_RX_BUF_SIZE;

    int tx_buf_size = cfg->tx_buffer_size > 0 ?
                      cfg->tx_buffer_size :
                      UART_DEFAULT_TX_BUF_SIZE;

    ret = uart_driver_install(cfg->uart_num,
                              rx_buf_size,
                              tx_buf_size,
                              0,
                              NULL,
                              0);
    if (ret != ESP_OK)
    {
        /*
         * 如果重复初始化同一个 UART，可能返回 ESP_FAIL。
         * 如果你的工程中存在重复初始化，请先 uart_driver_delete()。
         */
        ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 清空可能残留的接收数据，避免初始化后读到脏数据。
     */
    uart_flush_input(cfg->uart_num);

    ESP_LOGI(TAG,
             "UART%d init ok, baud=%d, tx=%d, rx=%d",
             cfg->uart_num,
             cfg->baud_rate,
             cfg->tx_pin,
             cfg->rx_pin);

    return ESP_OK;
}


/**
 * @brief UART 发送指定长度数据
 */
int uart_user_send_data(uart_port_t uart_num, const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0 || uart_num >= UART_NUM_MAX)
    {
        return -1;
    }

    /*
     * uart_write_bytes 返回实际写入 TX 缓冲区的字节数。
     */
    return uart_write_bytes(uart_num, (const char *)data, len);
}


/**
 * @brief UART 发送字符串
 */
int uart_user_send_string(uart_port_t uart_num, const char *str)
{
    if (str == NULL || uart_num >= UART_NUM_MAX)
    {
        return -1;
    }

    return uart_write_bytes(uart_num, str, strlen(str));
}


/**
 * @brief UART 接收数据
 */
int uart_user_receive_data(uart_port_t uart_num,
                           uint8_t *data,
                           size_t max_len,
                           uint32_t timeout_ms)
{
    if (data == NULL || max_len == 0 || uart_num >= UART_NUM_MAX)
    {
        return -1;
    }

    /*
     * 注意：
     * - max_len 必须是调用者真实缓冲区大小，防止越界。
     * - timeout_ms 转换成 FreeRTOS tick。
     */
    int len = uart_read_bytes(uart_num,
                              data,
                              max_len,
                              pdMS_TO_TICKS(timeout_ms));

    return len;
}


/**
 * @brief 按行读取 UART 数据
 */
int uart_user_read_line(uart_port_t uart_num,
                        char *line_buf,
                        size_t buf_size,
                        uint32_t timeout_ms)
{
    if (line_buf == NULL || buf_size < 2 || uart_num >= UART_NUM_MAX)
    {
        return -1;
    }

    size_t index = 0;
    uint8_t ch = 0;

    /*
     * 将总超时时间拆分为小周期读取。
     * 这样既能及时读到 '\n'，也能避免长期阻塞。
     */
    TickType_t start_tick = xTaskGetTickCount();
    TickType_t timeout_tick = pdMS_TO_TICKS(timeout_ms);

    while ((xTaskGetTickCount() - start_tick) < timeout_tick)
    {
        int ret = uart_read_bytes(uart_num,
                                  &ch,
                                  1,
                                  pdMS_TO_TICKS(20));

        if (ret > 0)
        {
            /*
             * 防止应用层 line_buf 溢出。
             * 必须给字符串结束符 '\0' 预留 1 字节。
             */
            if (index < buf_size - 1)
            {
                line_buf[index++] = (char)ch;
            }
            else
            {
                /*
                 * 缓冲区已满，立即截断。
                 * 同时返回当前数据长度。
                 */
                line_buf[buf_size - 1] = '\0';
                ESP_LOGW(TAG, "read line buffer full, data truncated");
                return (int)index;
            }

            /*
             * SHT30 串口协议以 "\r\n" 结尾。
             * 这里只要收到 '\n' 就认为一行结束。
             */
            if (ch == '\n')
            {
                line_buf[index] = '\0';
                return (int)index;
            }
        }
        else if (ret < 0)
        {
            return ret;
        }
    }

    /*
     * 超时也要补 '\0'，保证调用者可以安全当字符串处理。
     */
    line_buf[index] = '\0';

    return (int)index;
}


/**
 * @brief 清空 UART 接收缓存
 */
void uart_user_flush_input(uart_port_t uart_num)
{
    if (uart_num < UART_NUM_MAX)
    {
        uart_flush_input(uart_num);
    }
}


/**
 * @brief 等待 UART 发送完成
 */
esp_err_t uart_user_wait_tx_done(uart_port_t uart_num, uint32_t timeout_ms)
{
    if (uart_num >= UART_NUM_MAX)
    {
        return ESP_ERR_INVALID_ARG;
    }

    return uart_wait_tx_done(uart_num, pdMS_TO_TICKS(timeout_ms));
}