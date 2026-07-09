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
#include "led_ctrl.h"

static const char *TAG = "IOT_APP";

/* 设备标识 */
#define IOT_DEVICE_ID   "classroom_1"

static TaskHandle_t s_iot_task_handle = NULL;


/**
 * @brief 构造 JSON 并上报，每 5 秒一次。
 *
 * people_count / temperature / humidity / light_status / ac_level
 */
static void iot_app_report(void)
{
    int people_count = pedestrian_detect_get_last_count();
    int light_status = led_ctrl_get_light_status();
    float temperature = sht30_app_get_temperature();
    float humidity    = sht30_app_get_humidity();

    if (people_count < 0) people_count = 0;
    if (temperature < -40.0f || temperature > 125.0f) temperature = 0.0f;
    if (humidity < 0.0f || humidity > 100.0f) humidity = 0.0f;

#ifdef PED_DETECT_TEST_MODE
    /*
     * 测试模式：空调档位按人数映射。
     *   0人→OFF  2人(少人)→一档  3人(多人)→二档
     */
    const char *ac_level;
    if (people_count >= 4)       ac_level = "L3";
    else if (people_count >= 3)  ac_level = "L2";
    else if (people_count >= 2)  ac_level = "L1";
    else if (people_count >= 1)  ac_level = "L1";
    else                         ac_level = "OFF";
#else
    const char *ac_level = "OFF";
    ir_aircon_level_t level = ir_aircon_get_current_level();
    switch (level) {
        case IR_AIRCON_LEVEL_1:   ac_level = "L1";  break;
        case IR_AIRCON_LEVEL_2:   ac_level = "L2";  break;
        case IR_AIRCON_LEVEL_3:   ac_level = "L3";  break;
        case IR_AIRCON_LEVEL_4:   ac_level = "L4";  break;
        default:                  ac_level = "OFF"; break;
    }
#endif

    char msg[256];
    int len = snprintf(msg, sizeof(msg),
        "{\"deviceId\":\"%s\",\"people_count\":%d,\"temperature\":%.1f,\"humidity\":%.1f,\"light_status\":%d,\"ac_level\":\"%s\"}",
        IOT_DEVICE_ID,
        people_count,
        temperature,
        humidity,
        light_status,
        ac_level);

    if (len < 0 || len >= (int)sizeof(msg))
    {
        ESP_LOGE(TAG, "JSON format failed, len=%d", len);
        return;
    }

    esp_err_t ret = cloud_mqtt_publish(msg);
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "publish failed (%s), will retry in %d ms",
                 esp_err_to_name(ret), IOT_APP_REPORT_INTERVAL_MS);
    }
    else
    {
        ESP_LOGI(TAG, "Report: %s", msg);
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
