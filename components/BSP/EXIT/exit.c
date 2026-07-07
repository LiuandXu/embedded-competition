#include "exit.h"

#include <stdint.h>
#include <stdbool.h>

#include "esp_log.h"
#include "esp_attr.h"

static const char *TAG = "EXIT";

/**
 * @brief 用户注册的外部中断回调函数
 */
static exit_callback_t s_exit_callback = NULL;

/**
 * @brief 用户传入的自定义参数
 */
static void *s_exit_user_data = NULL;

/**
 * @brief GPIO ISR 服务是否已经安装
 *
 * @note
 * gpio_install_isr_service() 是全局服务，只需要安装一次。
 * 如果重复安装，会返回 ESP_ERR_INVALID_STATE。
 */
static bool s_gpio_isr_service_installed = false;


/**
 * @brief GPIO 中断服务函数
 *
 * @param arg gpio_isr_handler_add() 注册时传入的参数
 *
 * @note
 * 该函数运行在 ISR 中断上下文中。
 * 中断中不要调用 printf、ESP_LOG、vTaskDelay 等阻塞或非 ISR 安全函数。
 */
static void IRAM_ATTR exit_gpio_isr_handler(void *arg)
{
    gpio_num_t gpio_num = (gpio_num_t)(uint32_t)arg;

    /*
     * 如果用户注册了回调函数，则执行用户回调。
     *
     * 注意：
     * 用户回调本身也运行在 ISR 上下文中。
     */
    if (s_exit_callback != NULL)
    {
        s_exit_callback(gpio_num, s_exit_user_data);
    }
}


/**
 * @brief 初始化指定 GPIO 为外部中断输入
 */
esp_err_t exit_init(gpio_num_t gpio_num,
                    gpio_int_type_t intr_type,
                    bool pull_up,
                    bool pull_down)
{
    /*
     * 参数检查。
     */
    if (!GPIO_IS_VALID_GPIO(gpio_num))
    {
        ESP_LOGE(TAG, "invalid gpio_num: %d", gpio_num);
        return ESP_ERR_INVALID_ARG;
    }

    gpio_config_t gpio_init_struct = {
        .intr_type = intr_type,
        .mode = GPIO_MODE_INPUT,
        .pin_bit_mask = 1ULL << gpio_num,
        .pull_down_en = pull_down ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .pull_up_en = pull_up ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
    };

    esp_err_t ret = gpio_config(&gpio_init_struct);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "gpio_config failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /*
     * GPIO ISR 服务全局只需要安装一次。
     */
    if (!s_gpio_isr_service_installed)
    {
        ret = gpio_install_isr_service(0);

        if (ret == ESP_OK || ret == ESP_ERR_INVALID_STATE)
        {
            /*
             * ESP_ERR_INVALID_STATE 表示 ISR 服务已经被安装。
             * 这种情况不视为严重错误。
             */
            s_gpio_isr_service_installed = true;
        }
        else
        {
            ESP_LOGE(TAG,
                     "gpio_install_isr_service failed: %s",
                     esp_err_to_name(ret));
            return ret;
        }
    }

    /*
     * 注册该 GPIO 的中断处理函数。
     */
    ret = gpio_isr_handler_add(gpio_num,
                               exit_gpio_isr_handler,
                               (void *)(uint32_t)gpio_num);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "gpio_isr_handler_add failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG,
             "GPIO %d exit init success, intr_type=%d",
             gpio_num,
             intr_type);

    return ESP_OK;
}


/**
 * @brief 反初始化指定 GPIO 的外部中断
 */
esp_err_t exit_deinit(gpio_num_t gpio_num)
{
    if (!GPIO_IS_VALID_GPIO(gpio_num))
    {
        ESP_LOGE(TAG, "invalid gpio_num: %d", gpio_num);
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * 移除该 GPIO 的 ISR 处理函数。
     */
    esp_err_t ret = gpio_isr_handler_remove(gpio_num);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "gpio_isr_handler_remove failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    /*
     * 复位 GPIO。
     * 复位后该 GPIO 会恢复为默认状态。
     */
    ret = gpio_reset_pin(gpio_num);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "gpio_reset_pin failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    /*
     * 当前版本只维护一个全局回调。
     * 如果你后续需要多个 GPIO 拥有不同回调，需要改成回调表。
     */
    s_exit_callback = NULL;
    s_exit_user_data = NULL;

    ESP_LOGI(TAG, "GPIO %d exit deinitialized", gpio_num);

    return ESP_OK;
}


/**
 * @brief 注册用户外部中断回调
 */
void exit_register_callback(exit_callback_t cb, void *user_data)
{
    s_exit_callback = cb;
    s_exit_user_data = user_data;
}