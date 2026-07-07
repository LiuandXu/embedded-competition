#ifndef __POWER_SAVE_APP_H__
#define __POWER_SAVE_APP_H__

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========================== 省电配置参数 ========================== */

/**
 * @brief 无人连续超时时间，秒
 *
 * 连续检测到 stable_people==0 超过此时长后，进入省电模式。
 * 默认 5 分钟（300 秒），可根据实际场景调整。
 */
#define POWER_SAVE_NO_PERSON_TIMEOUT_S   999999  /* 测试模式禁用休眠，生产改回300 */

/**
 * @brief 短唤醒间隔，秒
 *
 * 省电模式后前几次检查用较短间隔，因为刚下课可能有人回来。
 */
#define POWER_SAVE_WAKE_SHORT_S          30

/**
 * @brief 中唤醒间隔，秒
 */
#define POWER_SAVE_WAKE_MEDIUM_S         120

/**
 * @brief 长唤醒间隔，秒
 *
 * 长时间无人后进入深度省电，拉大检查间隔。
 */
#define POWER_SAVE_WAKE_LONG_S           300

/**
 * @brief 唤醒后检查持续时间，秒
 *
 * 唤醒摄像头后持续检测的时长，在此时间内检测到人则恢复正常。
 * 考虑摄像头初始化 ~3s + 时序滤波开阈值 2 帧(~0.4s)，10 秒足够检测。
 */
#define POWER_SAVE_CHECK_DURATION_S      10

/**
 * @brief 短间隔检查次数上限
 *
 * 前 N 次唤醒检查使用短间隔（30s），之后用中间隔。
 */
#define POWER_SAVE_SHORT_CHECK_COUNT     4

/**
 * @brief 中间隔检查次数上限
 *
 * 短间隔用完后，再用中间隔（2min）检查 N 次，之后用长间隔。
 * 注意：这里的 N 是中间隔的次数，不含前面的短间隔。
 */
#define POWER_SAVE_MEDIUM_CHECK_COUNT    6

/**
 * @brief 省电监控任务栈大小
 */
#define POWER_SAVE_TASK_STACK_SIZE       3072

/**
 * @brief 省电监控任务优先级
 *
 * 优先级 3，低于所有业务模块：
 * - 语音 7 > 红外空调 6 > 检测 5 > 摄像头采集 4 > 省电监控 3
 * 只在系统空闲时执行状态检查，不影响正常业务。
 */
#define POWER_SAVE_TASK_PRIORITY         3


/* ========================== 状态定义 ========================== */

/**
 * @brief 省电状态机
 */
typedef enum
{
    POWER_SAVE_STATE_NORMAL = 0,  /*!< 正常运行，摄像头 + 检测全开 */
    POWER_SAVE_STATE_SLEEP,       /*!< 省电模式，摄像头 deinit + 检测挂起 */
    POWER_SAVE_STATE_CHECK,       /*!< 唤醒检查中，摄像头临时开启 */
} power_save_state_t;


/* ========================== API ========================== */

/**
 * @brief 初始化省电模块
 *
 * @details
 * 创建省电监控任务（优先级 3），初始化状态机。
 * 必须在 camera_app_start() 和 pedestrian_detect_app_start() 之后调用。
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_FAIL 任务创建失败
 */
esp_err_t power_save_app_init(void);

/**
 * @brief 启动省电监控
 *
 * @details
 * 恢复监控任务的执行（任务在 init 时处于挂起状态，等待所有模块就绪后启动）。
 *
 * @return
 *      - ESP_OK 成功
 */
esp_err_t power_save_app_start(void);

/**
 * @brief 通知省电模块当前稳定人数
 *
 * @param stable_count 时序滤波后的稳定人数（0 = 无人）
 *
 * @details
 * 由行人检测模块在 stable_people 变化时调用。
 * 省电模块内部：
 * - stable_count == 0: 开始计时，超时后进入省电模式
 * - stable_count > 0:  取消计时，若在省电中则恢复正常
 *
 * @note
 * 可在任务上下文中调用（由检测任务在 process_detection_results 中调用）。
 * 内部通过简单赋值写入 s_last_people_count（32位原子操作），非阻塞。
 * 不在中断上下文中调用。
 */
void power_save_app_notify_people_count(int stable_count);

/**
 * @brief 获取当前省电状态
 *
 * @return 当前状态机状态
 */
power_save_state_t power_save_app_get_state(void);

/**
 * @brief 语音唤醒省电系统
 *
 * @details
 * 当收到任何语音命令时调用此函数。
 * 如果系统处于省电休眠状态（SLEEP/CHECK），立即唤醒：
 * - 恢复摄像头采集
 * - 恢复行人检测
 * - 恢复 NORMAL 状态
 * - 保持当前的控制模式（AUTO/VOICE）
 *
 * 如果系统已在 NORMAL 状态，不做任何操作。
 */
void power_save_app_wake_by_voice(void);

#ifdef __cplusplus
}
#endif

#endif /* __POWER_SAVE_APP_H__ */
