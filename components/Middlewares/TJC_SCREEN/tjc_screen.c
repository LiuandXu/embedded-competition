#include "tjc_screen.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "driver/uart.h"
#include "uart.h"

static const char *TAG = "TJC_SCREEN";

/**
 * @brief 串口屏命令结束符
 */
static const uint8_t s_tjc_cmd_end[3] = {0xFF, 0xFF, 0xFF};

/**
 * @brief UART2 发送互斥锁
 */
static SemaphoreHandle_t s_tjc_mutex = NULL;

/**
 * @brief 串口屏是否已初始化
 */
static bool s_tjc_screen_inited = false;

/**
 * @brief 空调状态缓存
 *
 * 默认 AC:OFF。
 */
static char s_aircon_state_cache[16] = "OFF";

/**
 * @brief 灯光状态缓存
 *
 * 默认 LED:OFF。
 */
static char s_light_state_cache[16] = "OFF";


static esp_err_t tjc_screen_refresh_aircon_cached(void);
static esp_err_t tjc_screen_refresh_light_cached(void);


esp_err_t tjc_screen_init(void)
{
    if (s_tjc_screen_inited)
    {
        return ESP_OK;
    }

    if (s_tjc_mutex == NULL)
    {
        s_tjc_mutex = xSemaphoreCreateMutex();
        if (s_tjc_mutex == NULL)
        {
            ESP_LOGE(TAG, "create TJC mutex failed");
            return ESP_ERR_NO_MEM;
        }
    }

    uart_user_config_t cfg = {
        .uart_num = TJC_SCREEN_UART_NUM,

        .tx_pin = TJC_SCREEN_TX_PIN,
        .rx_pin = TJC_SCREEN_RX_PIN,
        .rts_pin = UART_PIN_NO_CHANGE,
        .cts_pin = UART_PIN_NO_CHANGE,

        .baud_rate = TJC_SCREEN_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .stop_bits = UART_STOP_BITS_1,
        .parity = UART_PARITY_DISABLE,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,

        .rx_buffer_size = TJC_SCREEN_RX_BUF_SIZE,
        .tx_buffer_size = TJC_SCREEN_TX_BUF_SIZE,
    };

    esp_err_t ret = uart_user_init(&cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "TJC UART init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 串口屏上电后需要启动时间。
     */
    vTaskDelay(pdMS_TO_TICKS(500));

    /*
     * 标记已初始化。
     *
     * 注意：
     * tjc_screen_send_cmd() 会检查 s_tjc_screen_inited，
     * 所以必须先置 true，再发送初始化命令。
     */
    s_tjc_screen_inited = true;

    /*
     * 先切换到主页面。
     *
     * 如果你的主页面不是 page0，请修改 tjc_screen.h 里的：
     * TJC_SCREEN_MAIN_PAGE
     */
    char page_cmd[32] = {0};
    snprintf(page_cmd, sizeof(page_cmd), "page %s", TJC_SCREEN_MAIN_PAGE);
    tjc_screen_send_cmd(page_cmd);

    vTaskDelay(pdMS_TO_TICKS(100));

    /*
     * 初始化温湿度显示。
     */
    tjc_screen_set_text(TJC_SCREEN_TEMP_OBJ, "T:--.-C");
    tjc_screen_set_text(TJC_SCREEN_HUMI_OBJ, "H:--.-%");

    /*
     * 初始化人数显示。
     */
    tjc_screen_set_text(TJC_SCREEN_PEOPLE_OBJ, "P:--");

    /*
     * 初始化并刷新 t2 / t3。
     *
     * t2: AC:OFF
     * t3: LED:OFF
     */
    tjc_screen_refresh_status();

    ESP_LOGI(TAG, "TJC screen init success");

    return ESP_OK;
}


esp_err_t tjc_screen_send_cmd(const char *cmd)
{
    if (cmd == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_tjc_screen_inited)
    {
        /*
         * 屏幕未初始化时不发送。
         */
        ESP_LOGW(TAG, "screen not inited, drop cmd: %s", cmd);
        return ESP_ERR_INVALID_STATE;
    }

    if (s_tjc_mutex == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_tjc_mutex, pdMS_TO_TICKS(300)) != pdTRUE)
    {
        ESP_LOGW(TAG, "take TJC mutex timeout");
        return ESP_ERR_TIMEOUT;
    }

    /*
     * 打印实际发送的命令。
     * 用于排查 t2/t3 是否真的被发送。
     */
    ESP_LOGI(TAG, "send cmd: %s", cmd);

    int len = uart_user_send_string(TJC_SCREEN_UART_NUM, cmd);
    if (len <= 0)
    {
        xSemaphoreGive(s_tjc_mutex);
        ESP_LOGE(TAG, "send TJC command body failed");
        return ESP_FAIL;
    }

    len = uart_user_send_data(TJC_SCREEN_UART_NUM,
                              s_tjc_cmd_end,
                              sizeof(s_tjc_cmd_end));

    if (len != sizeof(s_tjc_cmd_end))
    {
        xSemaphoreGive(s_tjc_mutex);
        ESP_LOGE(TAG, "send TJC command end failed");
        return ESP_FAIL;
    }

    esp_err_t ret = uart_user_wait_tx_done(TJC_SCREEN_UART_NUM, 100);

    xSemaphoreGive(s_tjc_mutex);

    /*
     * 给串口屏一点解析时间。
     * 连续多条文本刷新时更稳定。
     */
    vTaskDelay(pdMS_TO_TICKS(20));

    return ret;
}


esp_err_t tjc_screen_set_text(const char *obj_name, const char *text)
{
    if (obj_name == NULL || text == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_tjc_screen_inited)
    {
        return ESP_ERR_INVALID_STATE;
    }

    char cmd[128] = {0};

    /*
     * 方案 A：使用当前页面控件名。
     *
     * 要求：
     * 当前页面上必须存在 obj_name。
     */
    int ret = snprintf(cmd,
                       sizeof(cmd),
                       "%s.txt=\"%s\"",
                       obj_name,
                       text);

    /*
     * 如果你确认 t2/t3 在 page0，但当前页面可能不是 page0，
     * 可以改用下面这种写法：
     *
     * "%s.%s.txt=\"%s\""
     * TJC_SCREEN_MAIN_PAGE, obj_name, text
     *
     * 不过部分屏幕型号对跨页面控件访问有限制，
     * 所以这里默认先通过 page 命令切到主页面，再用 obj_name。
     */

    if (ret < 0 || ret >= (int)sizeof(cmd))
    {
        ESP_LOGE(TAG, "TJC command buffer overflow");
        return ESP_ERR_NO_MEM;
    }

    return tjc_screen_send_cmd(cmd);
}


esp_err_t tjc_screen_update_sht30(float temperature, float humidity)
{
    char temp_text[32] = {0};
    char humi_text[32] = {0};

    /*
     * 使用 ASCII，避免中文编码问题。
     */
    int ret1 = snprintf(temp_text,
                        sizeof(temp_text),
                        "T:%.1fC",
                        temperature);

    int ret2 = snprintf(humi_text,
                        sizeof(humi_text),
                        "H:%.1f%%",
                        humidity);

    if (ret1 < 0 || ret1 >= (int)sizeof(temp_text) ||
        ret2 < 0 || ret2 >= (int)sizeof(humi_text))
    {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t ret = tjc_screen_set_text(TJC_SCREEN_TEMP_OBJ, temp_text);
    if (ret != ESP_OK)
    {
        return ret;
    }

    return tjc_screen_set_text(TJC_SCREEN_HUMI_OBJ, humi_text);
}


esp_err_t tjc_screen_update_aircon_state(const char *state)
{
    if (state == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * 缓存状态。
     */
    int ret = snprintf(s_aircon_state_cache,
                       sizeof(s_aircon_state_cache),
                       "%s",
                       state);

    if (ret < 0 || ret >= (int)sizeof(s_aircon_state_cache))
    {
        return ESP_ERR_NO_MEM;
    }

    /*
     * 如果屏幕还没初始化，只缓存，不发送。
     */
    if (!s_tjc_screen_inited)
    {
        return ESP_OK;
    }

    return tjc_screen_refresh_aircon_cached();
}


esp_err_t tjc_screen_update_aircon_level(uint8_t level)
{
    switch (level)
    {
        case 1:
            return tjc_screen_update_aircon_state("L1");

        case 2:
            return tjc_screen_update_aircon_state("L2");

        case 3:
            return tjc_screen_update_aircon_state("L3");

        case 4:
            return tjc_screen_update_aircon_state("L4");

        case 5:
            return tjc_screen_update_aircon_state("OFF");

        default:
            return tjc_screen_update_aircon_state("--");
    }
}


esp_err_t tjc_screen_update_light_state(const char *state)
{
    if (state == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    int ret = snprintf(s_light_state_cache,
                       sizeof(s_light_state_cache),
                       "%s",
                       state);

    if (ret < 0 || ret >= (int)sizeof(s_light_state_cache))
    {
        return ESP_ERR_NO_MEM;
    }

    if (!s_tjc_screen_inited)
    {
        return ESP_OK;
    }

    return tjc_screen_refresh_light_cached();
}


esp_err_t tjc_screen_update_light(bool on)
{
    return tjc_screen_update_light_state(on ? "ON" : "OFF");
}


esp_err_t tjc_screen_update_people_count(int count)
{
    char text[16] = {0};

    if (count >= 0)
    {
        snprintf(text, sizeof(text), "P:%d", count);
    }
    else
    {
        snprintf(text, sizeof(text), "P:--");
    }

    return tjc_screen_set_text(TJC_SCREEN_PEOPLE_OBJ, text);
}


/* ---- 区域人数缓存（模块级，跨帧持久）---- */
static int  s_zone_cache[4] = {0, 0, 0, 0};
static int  s_total_cache   = 0;
static bool s_cache_valid   = false;   /* 是否已有有效缓存数据 */


esp_err_t tjc_screen_update_zone_people(const int zone_people[4])
{
    if (zone_people == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_tjc_screen_inited)
    {
        /* 屏幕未就绪，只更新缓存 */
        for (int i = 0; i < 4; i++) s_zone_cache[i] = zone_people[i];
        s_total_cache = zone_people[0] + zone_people[1] +
                        zone_people[2] + zone_people[3];
        s_cache_valid = true;
        return ESP_OK;
    }

    /* ---- 1. 更新模块级缓存 ---- */
    int total = zone_people[0] + zone_people[1] + zone_people[2] + zone_people[3];

    for (int i = 0; i < 4; i++) s_zone_cache[i] = zone_people[i];
    s_total_cache = total;
    s_cache_valid = true;

    /* ---- 2. 非阻塞检测串口屏回传 0x09（用户切到查人界面 page1）---- */
    uint8_t rx_buf[8];
    int rx_len = uart_read_bytes(TJC_SCREEN_UART_NUM, rx_buf, sizeof(rx_buf),
                                 pdMS_TO_TICKS(5));

    bool page1_active = false;
    if (rx_len > 0)
    {
        for (int i = 0; i < rx_len; i++)
        {
            if (rx_buf[i] == 0x09)
            {
                page1_active = true;
                break;
            }
        }

        if (page1_active)
        {
            ESP_LOGI(TAG, "page1 activated (recv 0x09), pushing cache");
        }
        else
        {
            ESP_LOGI(TAG, "UART RX %d bytes (no 0x09): %02X %02X %02X %02X ...",
                     rx_len,
                     rx_buf[0],
                     rx_len > 1 ? rx_buf[1] : 0,
                     rx_len > 2 ? rx_buf[2] : 0,
                     rx_len > 3 ? rx_buf[3] : 0);
        }
    }

    if (!page1_active)
    {
        return ESP_OK;
    }

    uart_user_flush_input(TJC_SCREEN_UART_NUM);

    /* ---- 3. 收到 'A'：持锁一次性推送全部 n0~n4 ---- */
    if (xSemaphoreTake(s_tjc_mutex, pdMS_TO_TICKS(500)) != pdTRUE)
    {
        ESP_LOGW(TAG, "take mutex timeout for zone push");
        return ESP_ERR_TIMEOUT;
    }

    /*
     * 用户已处于 page1，直接用控件名发送，无需切页。
     */
    for (int i = 0; i < 4; i++)
    {
        char cmd[32];
        snprintf(cmd, sizeof(cmd), "n%d.val=%d", i, s_zone_cache[i]);

        uart_user_send_string(TJC_SCREEN_UART_NUM, cmd);
        uart_user_send_data(TJC_SCREEN_UART_NUM, s_tjc_cmd_end, sizeof(s_tjc_cmd_end));
        uart_user_wait_tx_done(TJC_SCREEN_UART_NUM, 50);
    }

    {
        char cmd[32];
        snprintf(cmd, sizeof(cmd), "n4.val=%d", s_total_cache);

        uart_user_send_string(TJC_SCREEN_UART_NUM, cmd);
        uart_user_send_data(TJC_SCREEN_UART_NUM, s_tjc_cmd_end, sizeof(s_tjc_cmd_end));
        uart_user_wait_tx_done(TJC_SCREEN_UART_NUM, 50);
    }

    xSemaphoreGive(s_tjc_mutex);

    ESP_LOGI(TAG, "zone push done: [%d,%d,%d,%d] total=%d",
             s_zone_cache[0], s_zone_cache[1], s_zone_cache[2], s_zone_cache[3],
             s_total_cache);

    vTaskDelay(pdMS_TO_TICKS(20));

    return ESP_OK;
}

esp_err_t tjc_screen_refresh_status(void)
{
    esp_err_t ret1 = tjc_screen_refresh_aircon_cached();
    esp_err_t ret2 = tjc_screen_refresh_light_cached();

    if (ret1 != ESP_OK)
    {
        return ret1;
    }

    return ret2;
}


static esp_err_t tjc_screen_refresh_aircon_cached(void)
{
    char text[32] = {0};

    /*
     * t2 显示：
     * AC:OFF / AC:L1 / AC:L2 / AC:L3 / AC:L4
     */
    int ret = snprintf(text,
                       sizeof(text),
                       "AC:%s",
                       s_aircon_state_cache);

    if (ret < 0 || ret >= (int)sizeof(text))
    {
        return ESP_ERR_NO_MEM;
    }

    return tjc_screen_set_text(TJC_SCREEN_AC_OBJ, text);
}


static esp_err_t tjc_screen_refresh_light_cached(void)
{
    char text[32] = {0};

    /*
     * t3 显示：
     * LED:OFF / LED:ON / LED:PART
     */
    int ret = snprintf(text,
                       sizeof(text),
                       "LED:%s",
                       s_light_state_cache);

    if (ret < 0 || ret >= (int)sizeof(text))
    {
        return ESP_ERR_NO_MEM;
    }

    return tjc_screen_set_text(TJC_SCREEN_LED_OBJ, text);
}