#include "led_ctrl.h"

#include <stdbool.h>

#include "sdkconfig.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "tjc_screen.h"
static const char *TAG = "LED_CTRL";

/**
 * @brief LED 使用的 GPIO 引脚
 *
 * 默认不再使用 GPIO37，避免 ESP32-S3 OPI Flash/PSRAM 板子复位。
 */
static const gpio_num_t s_led_pins[LED_CTRL_ID_MAX] = {
    LED_CTRL_GPIO_1,
    LED_CTRL_GPIO_2,
    LED_CTRL_GPIO_3,
    LED_CTRL_GPIO_4,
};

 
static bool s_led_state[LED_CTRL_ID_MAX] = {false};


/**
 * @brief 刷新串口屏 t3
 *
 * 显示规则：
 * - 全关：LED:OFF
 * - 全开：LED:ON
 * - 部分开：LED:PART
 */
static void led_ctrl_refresh_screen(void)
{
    int on_count = 0;

    for (int i = 0; i < LED_CTRL_ID_MAX; i++)
    {
        if (s_led_state[i])
        {
            on_count++;
        }
    }

    if (on_count == 0)
    {
        tjc_screen_update_light_state("OFF");
    }
    else if (on_count == LED_CTRL_ID_MAX)
    {
        tjc_screen_update_light_state("ON");
    }
    else
    {
        tjc_screen_update_light_state("PART");
    }
}

/**
 * @brief 灯光控制模式
 *
 * true  = 自动模式（默认）：行人检测结果控制分区灯光
 * false = 手动模式：只有语音命令（0x06/0x07）能控制灯光
 *
 * 任一语音命令（含空调 0x01-0x05 和灯光 0x06-0x07）触发后进入手动模式。
 * 省电休眠→唤醒→检测到人 后恢复自动模式。
 */
static bool s_led_auto_mode = true;   /* 默认自动，语音命令后切手动，0x08 恢复自动 */

static bool s_led_ctrl_inited = false;


/**
 * @brief 判断 GPIO 是否属于 ESP32-S3 Flash/PSRAM 高风险引脚
 *
 * @note
 * 你的日志显示当前板子使用 OPI Flash / PSRAM。
 * 在这种硬件配置下，不应使用 GPIO26~GPIO37 作为普通 IO。
 *
 * 其中 GPIO37 尤其容易导致刚进入 app_main 后 WDT 复位。
 */
static bool led_ctrl_is_reserved_gpio(gpio_num_t gpio)
{
#if CONFIG_IDF_TARGET_ESP32S3
    if (gpio >= GPIO_NUM_26 && gpio <= GPIO_NUM_37)
    {
        return true;
    }
#endif

    return false;
}


esp_err_t led_ctrl_init(void)
{
    if (s_led_ctrl_inited)
    {
        return ESP_OK;
    }

    uint64_t pin_mask = 0;

    for (int i = 0; i < LED_CTRL_ID_MAX; i++)
    {
        gpio_num_t pin = s_led_pins[i];

        /*
         * 先检查是否为普通可输出 GPIO。
         */
        if (!GPIO_IS_VALID_OUTPUT_GPIO(pin))
        {
            ESP_LOGE(TAG, "GPIO %d is not valid output GPIO", pin);
            return ESP_ERR_INVALID_ARG;
        }

        /*
         * 检查是否为 ESP32-S3 OPI Flash/PSRAM 高风险引脚。
         * 如果检测到 GPIO37 这类引脚，直接返回错误，不继续 gpio_config。
         * 这样可以避免系统 WDT 复位。
         */
        if (led_ctrl_is_reserved_gpio(pin))
        {
            ESP_LOGE(TAG,
                     "GPIO %d is reserved for Flash/PSRAM on ESP32-S3 OPI board, "
                     "do not use it as LED output",
                     pin);
            return ESP_ERR_INVALID_ARG;
        }

        pin_mask |= (1ULL << pin);
    }

    gpio_config_t cfg = {
        .pin_bit_mask = pin_mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t ret = gpio_config(&cfg);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "gpio_config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * 默认关闭所有灯。
     */
    /*
 * 默认关闭所有灯。
 */
    for (int i = 0; i < LED_CTRL_ID_MAX; i++)
    {
        gpio_set_level(s_led_pins[i], 0);
        s_led_state[i] = false;
    }

/*
 * 更新串口屏 t3。
 * 如果串口屏尚未初始化，会先缓存状态。
 */
led_ctrl_refresh_screen();

    s_led_ctrl_inited = true;

    ESP_LOGI(TAG,
             "LED ctrl init success, pins: %d %d %d %d",
             s_led_pins[0],
             s_led_pins[1],
             s_led_pins[2],
             s_led_pins[3]);

    return ESP_OK;
}


esp_err_t led_ctrl_set(led_ctrl_id_t id, bool on)
{
    if (id < 0 || id >= LED_CTRL_ID_MAX)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_led_ctrl_inited)
    {
        esp_err_t ret = led_ctrl_init();
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

    esp_err_t ret = gpio_set_level(s_led_pins[id], on ? 1 : 0);

if (ret == ESP_OK)
{
    s_led_state[id] = on;
    led_ctrl_refresh_screen();
}

return ret;
}


esp_err_t led_ctrl_set_all(bool on)
{
    if (!s_led_ctrl_inited)
    {
        esp_err_t ret = led_ctrl_init();
        if (ret != ESP_OK)
        {
            return ret;
        }
    }

   esp_err_t final_ret = ESP_OK;

for (int i = 0; i < LED_CTRL_ID_MAX; i++)
{
    esp_err_t ret = gpio_set_level(s_led_pins[i], on ? 1 : 0);

    if (ret != ESP_OK)
    {
        final_ret = ret;
    }
    else
    {
        s_led_state[i] = on;
    }
}

/*
 * 更新串口屏 t3。
 */
led_ctrl_refresh_screen();

ESP_LOGI(TAG, "all LEDs %s", on ? "ON" : "OFF");

return final_ret;
}


esp_err_t led_ctrl_all_on(void)
{
    return led_ctrl_set_all(true);
}


esp_err_t led_ctrl_all_off(void)
{
    return led_ctrl_set_all(false);
}

void led_ctrl_set_auto_mode(bool auto_mode)
{
    s_led_auto_mode = auto_mode;
    ESP_LOGI(TAG, "LED control mode: %s", auto_mode ? "AUTO" : "MANUAL");
}

bool led_ctrl_get_auto_mode(void)
{
    return s_led_auto_mode;
}

int led_ctrl_get_light_status(void)
{
    for (int i = 0; i < LED_CTRL_ID_MAX; i++)
    {
        if (s_led_state[i])
        {
            return 1;   /* 至少一盏亮 */
        }
    }
    return 0;   /* 全关 */
}

esp_err_t led_ctrl_update_by_zones(const int zone_people[4])
{
    if (zone_people == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_led_ctrl_inited)
    {
        ESP_LOGW(TAG, "LED ctrl not inited, skip zone update");
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * MANUAL 模式（语音控制中）：不做任何操作。
     * 灯光仅由语音命令 0x06/0x07 控制。
     */
    if (!s_led_auto_mode)
    {
        return ESP_OK;
    }

    /*
     * AUTO 模式：按各区域是否有人独立开关 LED。
     *
     * zone 0 (左后) → LED_1, zone 1 (右后) → LED_2
     * zone 2 (左前) → LED_3, zone 3 (右前) → LED_4
     */
    bool any_changed = false;

    for (int i = 0; i < LED_CTRL_ID_MAX; i++)
    {
        bool should_on = (zone_people[i] > 0);

        if (s_led_state[i] != should_on)
        {
            gpio_set_level(s_led_pins[i], should_on ? 1 : 0);
            s_led_state[i] = should_on;
            any_changed = true;
        }
    }

    if (any_changed)
    {
        led_ctrl_refresh_screen();

        ESP_LOGI(TAG,
                 "zone update: zones=[%d,%d,%d,%d] → LEDs=[%d,%d,%d,%d]",
                 zone_people[0], zone_people[1], zone_people[2], zone_people[3],
                 s_led_state[0], s_led_state[1], s_led_state[2], s_led_state[3]);
    }

    return ESP_OK;
}