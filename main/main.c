#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "iot_app.h"
#include "sht30_app.h"
#include "ir_aircon.h"
#include "led_ctrl.h"
#include "asrpro_voice.h"
#include "camera_app.h"
#include "pedestrian_detect_app.h"
#include "power_save_app.h"

static const char *TAG = "MAIN";


void app_main(void)
{
    esp_err_t ret;

    ESP_LOGI(TAG, "app_main start");

    /*
     * 0. 物联网模块（WiFi + 巴法云 MQTT）。
     *
     * 必须最先初始化，因为 wifi_init() 内部会：
     * - 初始化 NVS Flash
     * - 初始化 TCP/IP 网络栈
     * - 创建默认事件循环
     *
     * 这是阻塞调用，WiFi 和 MQTT 连接成功后返回。
     */
    ESP_LOGI(TAG, "init IOT_APP (WiFi + MQTT)...");
    ret = iot_app_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "IOT_APP init failed: %s (continuing without cloud)",
                 esp_err_to_name(ret));
        /*
         * 即使物联网连接失败，也继续启动其他模块。
         * 核心功能（检测、空调、屏幕）不依赖云端。
         */
    }
    else
    {
        ESP_LOGI(TAG, "IOT_APP init ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 1. LED 控制模块。
     */
    ESP_LOGI(TAG, "init LED_CTRL...");
    ret = led_ctrl_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "LED_CTRL init failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "LED_CTRL init ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 2. 启动红外空调模块。
     */
    ESP_LOGI(TAG, "start IR_AIRCON...");
    ret = ir_aircon_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "IR_AIRCON start failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "IR_AIRCON start ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 3. 启动 SHT30 温湿度采集和串口屏显示。
     */
    ESP_LOGI(TAG, "start SHT30_APP...");
    ret = sht30_app_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "SHT30_APP start failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "SHT30_APP start ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 4. 启动 ASRPRO 语音控制模块。
     *
     * ESP32-S3 作为 IIC 从机：
     * SDA = GPIO6
     * SCL = GPIO5
     */
    ESP_LOGI(TAG, "start ASRPRO_VOICE...");
    ret = asrpro_voice_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "ASRPRO_VOICE start failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "ASRPRO_VOICE start ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 5. 启动摄像头模块。
     *
     * OV5640 DVP 摄像头，camera_pins.md 引脚映射 (2026-07-02)。
     * 数据总线 D0-D7 全部集中在 ESP32 右侧。
     * 内部创建采集任务（优先级 4），持续将帧推入队列。
     *
     * 与队友外设零冲突（已避开 GPIO 5,6,10,11,12,13,14,15,16,17）
     * GPIO4(RESET) 在 BSP 中定义为 I2C1 SCL 但 I2C_NUM_1 从未初始化
     */
    ESP_LOGI(TAG, "start CAMERA_APP...");
    ret = camera_app_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "CAMERA_APP start failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "CAMERA_APP start ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 6. 启动行人检测模块。
     *
     * 使用 ESP-DL PICO_S8_V1 模型进行端侧推理。
     * 内部创建检测任务（优先级 5），从摄像头队列取帧，
     * 检测结果自动发送给红外空调控制模块和串口屏。
     *
     * 注意：
     * - 必须在 camera_app_start() 之后调用
     * - 必须在 ir_aircon_start() 之后调用（检测结果需要发送给空调模块）
     * - 模型从 Flash 加载，首次加载可能耗时 1-3 秒
     */
    ESP_LOGI(TAG, "start PEDESTRIAN_DETECT_APP...");
    ret = pedestrian_detect_app_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "PEDESTRIAN_DETECT_APP start failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "PEDESTRIAN_DETECT_APP start ok");
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 7. 初始化并启动省电模块。
     *
     * 省电模块监控行人检测结果：
     * - 连续无人 5 分钟 → 挂起摄像头+检测（省电）
     * - 每隔 30s/2min/5min 唤醒检查
     * - 有人 → 恢复正常运行
     *
     * 注意：
     * - 必须在 camera_app_start() 和 pedestrian_detect_app_start() 之后
     * - 内部监控任务初始挂起，start 时恢复
     * - 优先级 3，低于所有业务模块
     */
    ESP_LOGI(TAG, "init POWER_SAVE_APP...");
    ret = power_save_app_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "POWER_SAVE_APP init failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "POWER_SAVE_APP init ok");
        ret = power_save_app_start();
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG,
                     "POWER_SAVE_APP start failed: %s",
                     esp_err_to_name(ret));
        }
        else
        {
            ESP_LOGI(TAG, "POWER_SAVE_APP start ok");
        }
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 8. 启动物联网数据上报任务。
     *
     * 必须在所有数据源模块（行人检测、SHT30、红外空调）启动之后调用。
     * 优先级最低（2），确保不影响核心检测和控制功能。
     *
     * 即使前面 iot_app_init() 失败，仍然尝试创建上报任务——
     * MQTT 库会在后台自动重连，连接恢复后即可正常上报。
     */
    ESP_LOGI(TAG, "start IOT_APP report task...");
    ret = iot_app_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "IOT_APP start failed: %s",
                 esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "IOT_APP start ok");
    }

    ESP_LOGI(TAG, "system init finished");
}
