#include "iot_app.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "wifi.h"
#include "cloud_mqtt.h"
#include "sht30_app.h"
#include "ir_aircon.h"
#include "pedestrian_detect_app.h"

static const char *TAG = "IOT_APP";

static TaskHandle_t s_iot_task_handle = NULL;


/**
 * @brief 构造 JSON 并上报
 */
static void iot_app_report(void)
{
    /*
     * 检查 MQTT 连接状态。
     * 如果未连接则跳过上报（MQTT 库会在后台自动重连）。
     */
    if (!cloud_mqtt_is_connected())
    {
        ESP_LOGW(TAG, "MQTT not connected, skip report");
        return;
    }

    /* 采集各模块数据 */
    int people_count = pedestrian_detect_get_last_count();
    float temperature = sht30_app_get_temperature();
    float humidity = sht30_app_get_humidity();
    ir_aircon_level_t ac_level = ir_aircon_get_current_level();

    /*
     * AC 档位转可读字符串。
     */
    const char *ac_str = "OFF";
    switch (ac_level)
    {
        case IR_AIRCON_LEVEL_1:   ac_str = "L1";  break;
        case IR_AIRCON_LEVEL_2:   ac_str = "L2";  break;
        case IR_AIRCON_LEVEL_3:   ac_str = "L3";  break;
        case IR_AIRCON_LEVEL_4:   ac_str = "L4";  break;
        case IR_AIRCON_LEVEL_OFF: ac_str = "OFF"; break;
        default:                  break;
    }

    /*
     * 构造 JSON 消息。
     *
     * 格式示例：
     * {"people":12,"temp":26.8,"humi":72.0,"ac":"L1"}
     */
    char msg[256];
    int len = snprintf(msg, sizeof(msg),
                       "{\"people\":%d,\"temp\":%.1f,\"humi\":%.1f,\"ac\":\"%s\"}",
                       people_count >= 0 ? people_count : 0,
                       temperature,
                       humidity,
                       ac_str);

    if (len < 0 || len >= (int)sizeof(msg))
    {
        ESP_LOGE(TAG, "JSON format failed, len=%d", len);
        return;
    }

    ESP_LOGI(TAG, "Report: %s", msg);

    /* 发送到巴法云 */
    esp_err_t ret = cloud_mqtt_publish(msg);
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "MQTT publish failed: %s", esp_err_to_name(ret));
    }
}


/**
 * @brief 物联网上报任务
 *
 * 每 IOT_APP_REPORT_INTERVAL_MS 执行一次数据采集和上报。
 */
static void iot_app_task(void *arg)
{
    ESP_LOGI(TAG, "IoT report task started, interval=%d ms",
             IOT_APP_REPORT_INTERVAL_MS);

    while (1)
    {
        vTaskDelay(pdMS_TO_TICKS(IOT_APP_REPORT_INTERVAL_MS));

        iot_app_report();
    }
}


esp_err_t iot_app_init(void)
{
    esp_err_t ret;

    /*
     * 1. WiFi 连接。
     *
     * wifi_init() 内部会：
     * - 初始化 NVS Flash
     * - 初始化 TCP/IP 网络栈
     * - 创建默认事件循环
     * - 连接 WiFi AP
     *
     * 注意：这是阻塞调用，连接失败会返回 ESP_FAIL。
     */
    ESP_LOGI(TAG, "Connecting WiFi...");
    ret = wifi_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "WiFi init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "WiFi connected");

    /*
     * 2. MQTT 连接。
     *
     * cloud_mqtt_init() 内部会：
     * - 创建 MQTT 客户端
     * - 连接巴法云 broker
     * - 订阅主题（接收云端下发指令）
     *
     * 注意：即使初始连接超时，也返回 ESP_OK（允许后台重连）。
     */
    ESP_LOGI(TAG, "Connecting MQTT...");
    ret = cloud_mqtt_init();
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "MQTT init warning: %s (will retry in background)",
                 esp_err_to_name(ret));
        /* 不返回失败，允许继续启动 */
    }
    else
    {
        ESP_LOGI(TAG, "MQTT connected");
    }

    ESP_LOGI(TAG, "IoT module initialized");

    return ESP_OK;
}


esp_err_t iot_app_start(void)
{
    /*
     * 创建物联网上报任务。
     *
     * 优先级设置为最低（2），确保不影响：
     * - 语音识别（7）
     * - 红外空调控制（6）
     * - 行人检测（5）
     * - SHT30 采集（5）
     * - 摄像头采集（4）
     */
    BaseType_t task_ret = xTaskCreate(iot_app_task,
                                      "iot_report",
                                      IOT_APP_TASK_STACK_SIZE,
                                      NULL,
                                      IOT_APP_TASK_PRIORITY,
                                      &s_iot_task_handle);

    if (task_ret != pdPASS)
    {
        ESP_LOGE(TAG, "create IoT report task failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "IoT report task created (prio=%d)", IOT_APP_TASK_PRIORITY);

    return ESP_OK;
}
