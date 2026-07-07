#include "shared_uart1_bus.h"

#include <stdbool.h>

#include "esp_log.h"
#include "uart.h"
static const char *TAG = "SHARED_UART1";

/**
 * @brief UART1 总线互斥锁
 *
 * 所有访问 UART1 的模块都必须先获取该锁。
 */
static SemaphoreHandle_t s_uart1_mutex = NULL;

/**
 * @brief UART1 是否已经初始化
 */
static bool s_uart1_inited = false;


esp_err_t shared_uart1_bus_init(void)
{
    /*
     * 如果互斥锁还未创建，则先创建互斥锁。
     */
    if (s_uart1_mutex == NULL)
    {
        s_uart1_mutex = xSemaphoreCreateMutex();
        if (s_uart1_mutex == NULL)
        {
            ESP_LOGE(TAG, "create UART1 mutex failed");
            return ESP_ERR_NO_MEM;
        }
    }

    /*
     * UART1 已经初始化时直接返回。
     * 这样 SHT30_APP 和 IR_AIRCON 都可以安全调用本函数。
     */
    if (s_uart1_inited)
    {
        return ESP_OK;
    }

    uart_user_config_t cfg = {
        .uart_num = SHARED_UART1_NUM,

        .tx_pin = SHARED_UART1_TX_PIN,
        .rx_pin = SHARED_UART1_RX_PIN,
        .rts_pin = UART_PIN_NO_CHANGE,
        .cts_pin = UART_PIN_NO_CHANGE,

        .baud_rate = SHARED_UART1_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .stop_bits = UART_STOP_BITS_1,
        .parity = UART_PARITY_DISABLE,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,

        .rx_buffer_size = SHARED_UART1_RX_BUF_SIZE,
        .tx_buffer_size = SHARED_UART1_TX_BUF_SIZE,
    };

    esp_err_t ret = uart_user_init(&cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "shared UART1 init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_uart1_inited = true;

    ESP_LOGI(TAG,
             "shared UART1 init success, tx=%d, rx=%d, baud=%d",
             SHARED_UART1_TX_PIN,
             SHARED_UART1_RX_PIN,
             SHARED_UART1_BAUD_RATE);

    return ESP_OK;
}


esp_err_t shared_uart1_bus_lock(TickType_t ticks_to_wait)
{
    if (s_uart1_mutex == NULL)
    {
        return ESP_FAIL;
    }

    if (xSemaphoreTake(s_uart1_mutex, ticks_to_wait) == pdTRUE)
    {
        return ESP_OK;
    }

    return ESP_ERR_TIMEOUT;
}


void shared_uart1_bus_unlock(void)
{
    if (s_uart1_mutex != NULL)
    {
        xSemaphoreGive(s_uart1_mutex);
    }
}


uart_port_t shared_uart1_bus_get_uart_num(void)
{
    return SHARED_UART1_NUM;
}