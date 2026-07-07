#include "sht30_app.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"

#include "driver/uart.h"
#include "driver/gpio.h"

#include "uart.h"
#include "tjc_screen.h"
#include "shared_uart1_bus.h"


static const char *TAG = "SHT30_APP";


/* ========================== SHT30 配置 ========================== */

/**
 * @brief SHT30 使用共享 UART1
 *
 * 注意：
 * UART1 不再由 SHT30_APP 单独初始化，
 * 而是由 shared_uart1_bus_init() 统一初始化。
 */
#define SHT30_UART_NUM              SHARED_UART1_NUM

/**
 * @brief SHT30 单行数据缓冲区大小
 *
 * 传感器回复示例：
 * R:070.0RH 032.4C\r\n
 *
 * 64 字节足够，并且 uart_user_read_line() 内部会防止越界。
 */
#define SHT30_LINE_BUF_SIZE         64

/**
 * @brief SHT30 读取超时时间
 */
#define SHT30_READ_TIMEOUT_MS       500

/**
 * @brief UART1 总线锁等待时间
 *
 * SHT30 和红外模块共用 UART1。
 * SHT30 读取前必须先获取总线锁。
 */
#define SHT30_UART_LOCK_TIMEOUT_MS  1000

/**
 * @brief 软件定时器周期，1 秒
 */
#define SHT30_TIMER_PERIOD_MS       1000

#define SHT30_TASK_STACK_SIZE       4096
#define SHT30_TASK_PRIORITY         5

/**
 * @brief 手动模式设置重试次数和间隔
 */
#define SHT30_MANUAL_MODE_RETRY         3
#define SHT30_MANUAL_MODE_RETRY_DELAY_MS 300

/**
 * @brief 连续超时多少次后尝试重新设置手动模式
 */
#define SHT30_CONSECUTIVE_TIMEOUT_RECOVERY 3


static TaskHandle_t s_sht30_task_handle = NULL;
static TimerHandle_t s_sht30_timer_handle = NULL;

/** @brief 最近一次温度读数（线程安全：仅 sht30_task 写入，其他任务只读） */
static float s_temperature = -999.0f;

/** @brief 最近一次湿度读数（线程安全：仅 sht30_task 写入，其他任务只读） */
static float s_humidity = -999.0f;


static esp_err_t sht30_uart_init(void);
static esp_err_t sht30_set_manual_mode(void);
static esp_err_t sht30_read_once(float *temperature, float *humidity);
static int sht30_parse_data(const char *line, float *humidity, float *temperature);

static void sht30_task(void *arg);
static void sht30_timer_callback(TimerHandle_t xTimer);


/**
 * @brief 初始化 SHT30 所使用的 UART
 *
 * @details
 * 当前 SHT30 与红外模块共用 UART1。
 * UART1 的初始化由 shared_uart1_bus_init() 统一完成。
 * 这样可以避免多个模块重复调用 uart_driver_install()。
 */
static esp_err_t sht30_uart_init(void)
{
    esp_err_t ret = shared_uart1_bus_init();

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "shared UART1 init for SHT30 failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "SHT30 use shared UART1 bus");

    return ESP_OK;
}


/**
 * @brief 将 SHT30 设置为手动模式
 *
 * @details
 * SHT30 上电默认自动上报。
 * 这里发送 Hand\r\n，使其进入手动读取模式。
 *
 * 因为 UART1 与红外模块共用，所以整个命令事务期间必须加锁：
 * 1. 获取 UART1 锁；
 * 2. 清空缓存；
 * 3. 发送 Hand\r\n；
 * 4. 等待 OK\r\n；
 * 5. 释放 UART1 锁。
 */
static esp_err_t sht30_set_manual_mode(void)
{
    char line[SHT30_LINE_BUF_SIZE] = {0};

    esp_err_t lock_ret = shared_uart1_bus_lock(
        pdMS_TO_TICKS(SHT30_UART_LOCK_TIMEOUT_MS));

    if (lock_ret != ESP_OK)
    {
        ESP_LOGW(TAG,
                 "SHT30 get UART1 lock failed when set manual mode: %s",
                 esp_err_to_name(lock_ret));
        return lock_ret;
    }

    /*
     * 清空可能残留的自动上报数据，避免误判为命令回复。
     */
    uart_user_flush_input(SHT30_UART_NUM);

    /*
     * 进入手动模式命令。
     */
    int send_len = uart_user_send_string(SHT30_UART_NUM, "Hand\r\n");
    if (send_len <= 0)
    {
        shared_uart1_bus_unlock();

        ESP_LOGE(TAG, "send Hand command failed");
        return ESP_FAIL;
    }

    /*
     * 等待命令发送完成。
     */
    uart_user_wait_tx_done(SHT30_UART_NUM, 100);

    /*
     * 期望回复：
     * OK\r\n
     */
    int len = uart_user_read_line(SHT30_UART_NUM,
                                  line,
                                  sizeof(line),
                                  SHT30_READ_TIMEOUT_MS);

    /*
     * 事务结束，必须释放 UART1 锁。
     */
    shared_uart1_bus_unlock();

    if (len > 0)
    {
        ESP_LOGI(TAG, "SHT30 manual reply: %s", line);

        if (strstr(line, "OK") != NULL)
        {
            return ESP_OK;
        }
    }

    return ESP_FAIL;
}


/**
 * @brief 读取一次 SHT30 温湿度
 *
 * @param temperature 保存温度
 * @param humidity 保存湿度
 *
 * @return
 *      - ESP_OK 读取和解析成功
 *      - ESP_ERR_TIMEOUT 读取超时
 *      - ESP_FAIL 发送或解析失败
 */
static esp_err_t sht30_read_once(float *temperature, float *humidity)
{
    if (temperature == NULL || humidity == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    char line[SHT30_LINE_BUF_SIZE] = {0};

    /*
     * SHT30 的读取是一个完整 UART 事务。
     *
     * 期间不能让红外模块插入 E3 xx 控制帧，
     * 否则可能导致：
     * 1. SHT30 命令被干扰；
     * 2. 返回数据解析失败；
     * 3. 红外模块误收字符串命令。
     */
    esp_err_t lock_ret = shared_uart1_bus_lock(
        pdMS_TO_TICKS(SHT30_UART_LOCK_TIMEOUT_MS));

    if (lock_ret != ESP_OK)
    {
        ESP_LOGW(TAG,
                 "SHT30 get UART1 lock timeout: %s",
                 esp_err_to_name(lock_ret));
        return lock_ret;
    }

    /*
     * 读取前清空缓存。
     * 防止旧数据、自动上报残留或其他异常数据影响本次解析。
     */
    uart_user_flush_input(SHT30_UART_NUM);

    /*
     * SHT30 手动读取命令。
     */
    int send_len = uart_user_send_string(SHT30_UART_NUM, "Read\r\n");
    if (send_len <= 0)
    {
        shared_uart1_bus_unlock();

        ESP_LOGE(TAG, "send Read command failed");
        return ESP_FAIL;
    }

    /*
     * 等待命令发送完成。
     */
    uart_user_wait_tx_done(SHT30_UART_NUM, 100);

    /*
     * 读取 SHT30 返回的一行 ASCII 数据。
     *
     * 示例：
     * R:070.0RH 032.4C\r\n
     */
    int len = uart_user_read_line(SHT30_UART_NUM,
                                  line,
                                  sizeof(line),
                                  SHT30_READ_TIMEOUT_MS);

    /*
     * SHT30 一次完整 UART 事务结束，释放总线。
     */
    shared_uart1_bus_unlock();

    if (len <= 0)
    {
        ESP_LOGW(TAG, "SHT30 read timeout");
        return ESP_ERR_TIMEOUT;
    }

    ESP_LOGI(TAG, "SHT30 raw: %s", line);

    /*
     * 解析温湿度。
     */
    if (sht30_parse_data(line, humidity, temperature) != 0)
    {
        ESP_LOGW(TAG, "SHT30 parse failed: %s", line);
        return ESP_FAIL;
    }

    return ESP_OK;
}


/**
 * @brief 解析 SHT30 返回字符串
 *
 * @param line 原始字符串
 * @param humidity 保存湿度
 * @param temperature 保存温度
 *
 * @return
 *      - 0 解析成功
 *      - -1 解析失败
 */
static int sht30_parse_data(const char *line, float *humidity, float *temperature)
{
    if (line == NULL || humidity == NULL || temperature == NULL)
    {
        return -1;
    }

    /*
     * SHT30 回复格式：
     *
     * R:xxx.xRH yyy.yC\r\n
     *
     * 示例：
     * R:070.0RH 032.4C
     */
    int ret = sscanf(line, "R:%fRH %fC", humidity, temperature);

    if (ret == 2)
    {
        return 0;
    }

    return -1;
}


/**
 * @brief SHT30 软件定时器回调
 *
 * @note
 * 软件定时器回调中不要直接读 UART，也不要刷新屏幕。
 * 这里只通知 SHT30 任务执行一次采集。
 */
static void sht30_timer_callback(TimerHandle_t xTimer)
{
    if (s_sht30_task_handle != NULL)
    {
        xTaskNotifyGive(s_sht30_task_handle);
    }
}


/**
 * @brief SHT30 任务
 */
static void sht30_task(void *arg)
{
    float temperature = 0.0f;
    float humidity = 0.0f;
    int consecutive_timeouts = 0;

    ESP_LOGI(TAG, "SHT30 task started");

    while (1)
    {
        /*
         * 等待软件定时器每秒通知一次。
         */
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        esp_err_t ret = sht30_read_once(&temperature, &humidity);

        if (ret == ESP_OK)
        {
            consecutive_timeouts = 0;

            /* 保存最新读数，供 IOT_APP 等模块读取 */
            s_temperature = temperature;
            s_humidity = humidity;

            ESP_LOGI(TAG,
                     "Temperature: %.1f C, Humidity: %.1f %%RH",
                     temperature,
                     humidity);

            /*
             * 更新陶晶驰串口屏两个文本控件。
             * 注意：串口屏使用 UART2，不与 UART1 冲突。
             */
            ret = tjc_screen_update_sht30(temperature, humidity);
            if (ret != ESP_OK)
            {
                ESP_LOGW(TAG,
                         "update TJC screen failed: %s",
                         esp_err_to_name(ret));
            }
        }
        else
        {
            consecutive_timeouts++;

            ESP_LOGW(TAG,
                     "SHT30 read failed (%d consecutive): %s",
                     consecutive_timeouts,
                     esp_err_to_name(ret));

            /*
             * 连续超时达到阈值时，尝试重新设置手动模式。
             *
             * 原因：
             * SHT30 可能因上电时序问题未成功进入手动模式，
             * 导致后续 Read 命令被忽略。
             * 此时重新发送 Hand 命令有可能恢复。
             */
            if (consecutive_timeouts >= SHT30_CONSECUTIVE_TIMEOUT_RECOVERY)
            {
                ESP_LOGW(TAG,
                         "%d consecutive timeouts, "
                         "re-attempt manual mode...",
                         consecutive_timeouts);

                esp_err_t mode_ret = sht30_set_manual_mode();
                if (mode_ret == ESP_OK)
                {
                    ESP_LOGI(TAG,
                             "manual mode recovery OK, "
                             "resetting timeout counter");
                    consecutive_timeouts = 0;
                }
                else
                {
                    ESP_LOGW(TAG,
                             "manual mode recovery failed: %s",
                             esp_err_to_name(mode_ret));
                    /*
                     * 避免每次超时都重试 Hand 命令。
                     * 这里不清零计数器，后续超时将继续触发重试。
                     * 但如果超过 2 倍阈值仍然失败，
                     * 说明可能不是模式问题，而是硬件问题。
                     */
                    if (consecutive_timeouts >=
                        SHT30_CONSECUTIVE_TIMEOUT_RECOVERY * 2)
                    {
                        ESP_LOGE(TAG,
                                 "SHT30 unrecoverable after %d retries, "
                                 "will keep trying",
                                 consecutive_timeouts);
                    }
                }
            }
        }
    }
}


/**
 * @brief 启动 SHT30 应用
 */
esp_err_t sht30_app_start(void)
{
    esp_err_t ret;

    /*
     * 1. 初始化共享 UART1。
     */
    ret = sht30_uart_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    /*
     * 2. 初始化陶晶驰串口屏 UART2。
     */
    ret = tjc_screen_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    /*
     * 3. 将 SHT30 设置为手动模式（带重试）。
     *
     * 原因：
     * SHT30 模块上电后需要一段时间稳定，
     * 立即发送 Hand 命令可能无响应。
     * 这里加入启动延时和重试机制。
     */
    for (int retry = 0; retry < SHT30_MANUAL_MODE_RETRY; retry++)
    {
        if (retry > 0)
        {
            vTaskDelay(pdMS_TO_TICKS(SHT30_MANUAL_MODE_RETRY_DELAY_MS));
        }

        ret = sht30_set_manual_mode();
        if (ret == ESP_OK)
        {
            ESP_LOGI(TAG,
                     "SHT30 manual mode set OK (attempt %d)",
                     retry + 1);
            break;
        }

        ESP_LOGW(TAG,
                 "set SHT30 manual mode attempt %d/%d failed: %s",
                 retry + 1,
                 SHT30_MANUAL_MODE_RETRY,
                 esp_err_to_name(ret));
    }

    if (ret != ESP_OK)
    {
        /*
         * 所有重试都失败时，仍然继续启动。
         *
         * 原因：
         * 1. 有些模块可能已处于手动模式；
         * 2. 后续 sht30_task 中还有连续超时恢复机制，
         *    会在运行中再次尝试设置手动模式。
         */
        ESP_LOGW(TAG,
                 "SHT30 manual mode failed after %d retries, "
                 "will try recovery in task later",
                 SHT30_MANUAL_MODE_RETRY);
    }

    /*
     * 4. 创建 SHT30 处理任务。
     */
    BaseType_t task_ret = xTaskCreate(sht30_task,
                                      "sht30_task",
                                      SHT30_TASK_STACK_SIZE,
                                      NULL,
                                      SHT30_TASK_PRIORITY,
                                      &s_sht30_task_handle);

    if (task_ret != pdPASS)
    {
        ESP_LOGE(TAG, "create SHT30 task failed");
        return ESP_FAIL;
    }

    /*
     * 5. 创建 1 秒周期软件定时器。
     */
    s_sht30_timer_handle = xTimerCreate("sht30_timer",
                                        pdMS_TO_TICKS(SHT30_TIMER_PERIOD_MS),
                                        pdTRUE,
                                        NULL,
                                        sht30_timer_callback);

    if (s_sht30_timer_handle == NULL)
    {
        ESP_LOGE(TAG, "create SHT30 software timer failed");
        return ESP_FAIL;
    }

    /*
     * 6. 启动软件定时器。
     */
    if (xTimerStart(s_sht30_timer_handle, pdMS_TO_TICKS(100)) != pdPASS)
    {
        ESP_LOGE(TAG, "start SHT30 software timer failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "SHT30 app start success");

    return ESP_OK;
}

float sht30_app_get_temperature(void)
{
    return s_temperature;
}

float sht30_app_get_humidity(void)
{
    return s_humidity;
}