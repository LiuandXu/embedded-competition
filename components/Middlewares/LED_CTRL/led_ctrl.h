#ifndef __LED_CTRL_H__
#define __LED_CTRL_H__

#include <stdbool.h>

#include "esp_err.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief LED 引脚配置
 *
 * 注意：
 * 原计划使用 GPIO37、GPIO38、GPIO39、GPIO40。
 *
 * 但是你的启动日志显示当前板子使用 OPI Flash / PSRAM：
 * - Octal Flash Mode Enabled
 * - flash io: opi_str
 * - Found 16MB PSRAM device
 *
 * 在 ESP32-S3 OPI Flash / PSRAM 板子上，GPIO37 属于 Flash/PSRAM 相关引脚，
 * 不能作为普通 LED 输出，否则会导致 WDT 复位或系统异常。
 *
 * 因此这里默认改成：
 * GPIO38、GPIO39、GPIO40、GPIO41
 *
 * 如果你实际硬件使用其他安全 GPIO，可以直接修改下面四个宏。
 */
#define LED_CTRL_GPIO_1        GPIO_NUM_13
#define LED_CTRL_GPIO_2        GPIO_NUM_12
#define LED_CTRL_GPIO_3        GPIO_NUM_11
#define LED_CTRL_GPIO_4        GPIO_NUM_10

/**
 * @brief LED 编号
 */
typedef enum
{
    LED_CTRL_ID_1 = 0,
    LED_CTRL_ID_2,
    LED_CTRL_ID_3,
    LED_CTRL_ID_4,
    LED_CTRL_ID_MAX,
} led_ctrl_id_t;

/**
 * @brief 初始化 LED 控制模块
 *
 * 高电平：开灯
 * 低电平：关灯
 */
esp_err_t led_ctrl_init(void);

/**
 * @brief 控制单个 LED
 */
esp_err_t led_ctrl_set(led_ctrl_id_t id, bool on);

/**
 * @brief 打开所有灯
 */
esp_err_t led_ctrl_all_on(void);

/**
 * @brief 关闭所有灯
 */
esp_err_t led_ctrl_all_off(void);

/**
 * @brief 设置所有灯状态
 */
esp_err_t led_ctrl_set_all(bool on);

/**
 * @brief 设置灯光控制模式
 *
 * @param auto_mode  true = 自动模式（人数控制灯光），false = 手动模式（仅语音控制）
 *
 * @details
 * 自动模式下，行人检测结果会控制分区灯光。
 * 手动模式下，只有语音命令（0x06/0x07）能控制灯光，自动控制被屏蔽。
 */
void led_ctrl_set_auto_mode(bool auto_mode);

/**
 * @brief 获取当前灯光控制模式
 *
 * @return true = 自动模式，false = 手动模式
 */
bool led_ctrl_get_auto_mode(void);

/**
 * @brief 获取灯光总体状态
 *
 * @return 0 = 全关，1 = 至少一盏亮
 */
int led_ctrl_get_light_status(void);

/**
 * @brief 按区域人数更新 LED 状态
 *
 * @param zone_people 四区域人数数组 {左后, 右后, 左前, 右前}
 *                    与 LED_1~LED_4 一一对应
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_STATE LED 模块未初始化
 *
 * @details
 * 仅在 AUTO 模式下生效：
 *   - zone_people[i] > 0 → LED i 打开
 *   - zone_people[i] == 0 → LED i 关闭
 *
 * MANUAL 模式下（语音控制中），此函数不做任何操作，
 * 灯光仅由语音命令 0x06/0x07 控制。
 *
 * @note
 * 由检测任务 process_detection_results 在 stable_people 变化时调用。
 */
esp_err_t led_ctrl_update_by_zones(const int zone_people[4]);

#ifdef __cplusplus
}
#endif

#endif