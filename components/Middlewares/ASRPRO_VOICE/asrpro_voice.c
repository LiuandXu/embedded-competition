#include "asrpro_voice.h"

#include <stdint.h>
#include <stdbool.h>

#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "iic.h"
#include "ir_aircon.h"
#include "led_ctrl.h"
#include "power_save_app.h"
#include "pedestrian_detect_app.h"


static const char *TAG = "ASRPRO_VOICE";


#define ASRPRO_I2C_RX_BUF_SIZE          128
#define ASRPRO_I2C_TX_BUF_SIZE          128

/**
 * @brief 单次从 IIC RX buffer 中读取的最大数据长度
 *
 * ASRPRO 正常只发送 1 字节命令。
 * 这里设置为 16，是为了兼容一次写入多个命令的情况。
 */
#define ASRPRO_I2C_READ_BUF_SIZE        16

#define ASRPRO_I2C_READ_TIMEOUT_MS      200

#define ASRPRO_TASK_STACK_SIZE          4096
#define ASRPRO_TASK_PRIORITY            7


static TaskHandle_t s_asrpro_task_handle = NULL;
static bool s_asrpro_started = false;


static void asrpro_voice_task(void *arg);
static void asrpro_voice_handle_cmd(uint8_t cmd);
static uint8_t asrpro_voice_normalize_cmd(uint8_t raw_cmd);


esp_err_t asrpro_voice_start(void)
{
    if (s_asrpro_started)
    {
        return ESP_OK;
    }

    esp_err_t ret;

    /*
     * 1. 初始化灯光控制模块。
     */
    ret = led_ctrl_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "LED ctrl init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 2. 启动红外空调控制模块。
     *
     * 如果 main 中已经启动过，ir_aircon_start() 会安全返回。
     */
    ret = ir_aircon_start();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "IR aircon start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 3. 初始化 ESP32-S3 为 IIC 从机。
     *
     * SDA = GPIO6
     * SCL = GPIO5
     *
     * IIC 总线要求开漏输出和上拉。
     * ESP-IDF I2C 驱动会按 I2C 模式配置开漏特性。
     * 这里启用内部上拉。
     *
     * 工程实物中建议外接 4.7k~10k 上拉电阻到 3.3V，
     * 内部上拉较弱，仅适合短线和低速场景。
     */
    ret = iic_slave_init_custom(ASRPRO_I2C_PORT,
                                ASRPRO_I2C_SDA_GPIO,
                                ASRPRO_I2C_SCL_GPIO,
                                ASRPRO_I2C_SLAVE_ADDR,
                                ASRPRO_I2C_RX_BUF_SIZE,
                                ASRPRO_I2C_TX_BUF_SIZE,
                                true);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "ASRPRO I2C slave init failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    /*
     * 4. 创建 ASRPRO IIC 接收任务。
     */
    BaseType_t task_ret = xTaskCreate(asrpro_voice_task,
                                      "asrpro_voice_task",
                                      ASRPRO_TASK_STACK_SIZE,
                                      NULL,
                                      ASRPRO_TASK_PRIORITY,
                                      &s_asrpro_task_handle);

    if (task_ret != pdPASS)
    {
        ESP_LOGE(TAG, "create ASRPRO voice task failed");
        return ESP_FAIL;
    }

    s_asrpro_started = true;

    ESP_LOGI(TAG,
             "ASRPRO voice module started, I2C slave addr=0x%02X, SDA=%d, SCL=%d",
             ASRPRO_I2C_SLAVE_ADDR,
             ASRPRO_I2C_SDA_GPIO,
             ASRPRO_I2C_SCL_GPIO);

    return ESP_OK;
}


static void asrpro_voice_task(void *arg)
{
    uint8_t rx_buf[ASRPRO_I2C_READ_BUF_SIZE] = {0};

    ESP_LOGI(TAG, "ASRPRO voice task started");

    while (1)
    {
        /*
         * ESP32-S3 作为 IIC 从机，
         * 等待 ASRPRO 主机写入命令数据。
         */
        int len = iic_slave_read_bytes(&iic_master[ASRPRO_I2C_PORT],
                                       rx_buf,
                                       sizeof(rx_buf),
                                       ASRPRO_I2C_READ_TIMEOUT_MS);

        if (len > 0)
        {
            for (int i = 0; i < len; i++)
            {
                uint8_t cmd = asrpro_voice_normalize_cmd(rx_buf[i]);

                ESP_LOGI(TAG,
                         "ASRPRO raw=0x%02X, cmd=0x%02X",
                         rx_buf[i],
                         cmd);

                asrpro_voice_handle_cmd(cmd);
            }
        }
        else if (len < 0)
        {
            ESP_LOGW(TAG, "ASRPRO I2C read error");
            vTaskDelay(pdMS_TO_TICKS(100));
        }

        /*
         * len == 0 表示超时未收到数据，不需要处理。
         */
    }
}


/**
 * @brief 兼容原始 0x01 和 ASCII '1'
 *
 * 正常情况下 ASRPRO 发送的是 0x01 ~ 0x08。
 * 如果后续上位机误发 ASCII '1' ~ '8'，
 * 这里也可以自动转换。
 */
static uint8_t asrpro_voice_normalize_cmd(uint8_t raw_cmd)
{
    if (raw_cmd >= '1' && raw_cmd <= '8')
    {
        return raw_cmd - '0';
    }

    return raw_cmd;
}


static void asrpro_voice_handle_cmd(uint8_t cmd)
{
    esp_err_t ret = ESP_OK;

    /*
     * 任何语音命令都唤醒省电系统。
     * 若系统处于省电休眠（SLEEP/CHECK），立即恢复。
     */
    power_save_app_wake_by_voice();

    switch (cmd)
    {
        case 0x01:
        case 0x02:
        case 0x03:
        case 0x04:
        case 0x05:
            /*
             * 空调语音命令（ASRPRO 实际配置 2026-07-06）。
             *
             * 0x01 → "打开空调" → E3 01（默认1档开机）
             * 0x02 → "一档"     → E3 01
             * 0x03 → "二档"     → E3 02
             * 0x04 → "三档"     → E3 03
             * 0x05 → "关闭空调" → E3 05
             *
             * 调用后红外模块进入 VOICE 模式，
             * 同时灯光模块进入 MANUAL 模式，
             * 系统进入全手动控制状态：
             * - 空调：仅响应语音，忽略人数自动控制
             * - 灯光：仅响应语音，忽略人数自动控制
             * - 摄像头：持续监测无人状态（省电休眠不受影响）
             *
             * 恢复自动：省电休眠→唤醒→检测到人 后自动恢复，
             * 或通过 0x08 "开启自动模式" 语音命令手动恢复。
             */
            ret = ir_aircon_control_by_voice_code(cmd);
            if (ret != ESP_OK)
            {
                ESP_LOGW(TAG,
                         "voice aircon control failed, cmd=0x%02X, err=%s",
                         cmd,
                         esp_err_to_name(ret));
            }
            /*
             * 空调语音控制同时将灯光也切到手动模式。
             * 确保整个系统状态一致：语音触发 → 全部手动。
             */
            led_ctrl_set_auto_mode(false);
            break;

        case 0x06:
            /*
             * "灯光开启" — 开启所有灯光。
             *
             * 语音灯光命令触发系统进入全手动控制模式：
             * - 灯光切到 MANUAL 模式（忽略人数自动控制）
             * - 空调切到 VOICE 模式（忽略人数自动控制）
             * - 摄像头持续监测无人状态
             *
             * ASRPRO 同时写 PB_5 为高（硬件层面也控制灯）。
             */
            ret = led_ctrl_all_on();
            if (ret != ESP_OK)
            {
                ESP_LOGW(TAG,
                         "turn all LEDs on failed: %s",
                         esp_err_to_name(ret));
            }
            ir_aircon_set_control_mode(IR_AIRCON_CTRL_MODE_VOICE);
            led_ctrl_set_auto_mode(false);
            break;

        case 0x07:
            /*
             * "灯光关闭" — 关闭所有灯光。
             *
             * 同 0x06：语音触发 → 全系统进入手动模式。
             * ASRPRO 同时写 PB_5 为低。
             */
            ret = led_ctrl_all_off();
            if (ret != ESP_OK)
            {
                ESP_LOGW(TAG,
                         "turn all LEDs off failed: %s",
                         esp_err_to_name(ret));
            }
            ir_aircon_set_control_mode(IR_AIRCON_CTRL_MODE_VOICE);
            led_ctrl_set_auto_mode(false);
            break;

        case 0x08:
            /*
             * "开启自动模式" — 恢复自动控制（空调 + 灯光）。
             *
             * 收到该命令后：
             * - 空调恢复 AUTO 模式，人数自动控制重新生效
             * - 灯光恢复 AUTO 模式，分区人数自动控制重新生效
             *
             * 注意：省电休眠→唤醒→检测到人 也会自动恢复 AUTO，
             * 0x08 提供手动恢复的快捷方式。
             */
            ret = ir_aircon_enable_auto_control();
            if (ret != ESP_OK)
            {
                ESP_LOGW(TAG,
                         "enable auto aircon control failed: %s",
                         esp_err_to_name(ret));
            }
            led_ctrl_set_auto_mode(true);

            /*
             * 强制下一帧检测结果立即应用当前状态。
             * 避免因 stable_people 未变化导致空调/灯光不更新。
             */
            pedestrian_detect_force_update();
            break;

        default:
            ESP_LOGW(TAG, "unknown ASRPRO command: 0x%02X", cmd);
            break;
    }
}