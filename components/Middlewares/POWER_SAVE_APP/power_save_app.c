#include "power_save_app.h"

#include <stdbool.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "camera_app.h"
#include "pedestrian_detect_app.h"
#include "ir_aircon.h"
#include "led_ctrl.h"

static const char *TAG = "POWER_SAVE";


/* ========================== 模块级状态 ========================== */

/** @brief 省电监控任务句柄 */
static TaskHandle_t s_monitor_task_handle = NULL;

/** @brief 当前状态机状态 */
static power_save_state_t s_state = POWER_SAVE_STATE_NORMAL;

/** @brief 连续无人秒数（仅在 NORMAL 状态下递增） */
static uint32_t s_no_person_seconds = 0;

/** @brief 省电模式累计唤醒检查次数 */
static uint32_t s_wake_check_count = 0;

/** @brief 当前唤醒间隔（秒） */
static uint32_t s_wake_interval_s = POWER_SAVE_WAKE_SHORT_S;

/** @brief 最近一次收到的人数（0 = 无人，-1 = 尚无结果） */
static int s_last_people_count = -1;


/* ========================== 内部函数声明 ========================== */

static void power_save_monitor_task(void *arg);
static uint32_t power_save_get_wake_interval(void);
static void power_save_enter_sleep(void);
static void power_save_wake_check(void);


/* ========================== 唤醒间隔阶梯 ========================== */

/**
 * @brief 根据累计检查次数计算唤醒间隔
 *
 * 阶梯策略：
 *   第  1 ~ 4 次：30 秒（短间隔，下课可能很快有人回来）
 *   第  5 ~ 10 次：2 分钟（中间隔，基本确定没人了）
 *   第 11 次及以后：5 分钟（长间隔，长时间空教室）
 */
static uint32_t power_save_get_wake_interval(void)
{
    if (s_wake_check_count < POWER_SAVE_SHORT_CHECK_COUNT)
    {
        return POWER_SAVE_WAKE_SHORT_S;
    }
    else if (s_wake_check_count <
             POWER_SAVE_SHORT_CHECK_COUNT + POWER_SAVE_MEDIUM_CHECK_COUNT)
    {
        return POWER_SAVE_WAKE_MEDIUM_S;
    }
    else
    {
        return POWER_SAVE_WAKE_LONG_S;
    }
}


/* ========================== 公共 API ========================== */

esp_err_t power_save_app_init(void)
{
    /* ---- 1. 创建监控任务（初始挂起） ---- */
    BaseType_t task_ret = xTaskCreate(power_save_monitor_task,
                                      "power_save",
                                      POWER_SAVE_TASK_STACK_SIZE,
                                      NULL,
                                      POWER_SAVE_TASK_PRIORITY,
                                      &s_monitor_task_handle);

    if (task_ret != pdPASS)
    {
        ESP_LOGE(TAG, "create monitor task failed");
        return ESP_FAIL;
    }

    /*
     * 初始挂起监控任务，等待 power_save_app_start() 显式恢复。
     * 这是为了确保在监控任务开始运行前，所有业务模块（摄像头、
     * 行人检测）已经完成初始化。
     */
    vTaskSuspend(s_monitor_task_handle);

    ESP_LOGI(TAG,
             "power save app initialized, "
             "timeout=%ds, short=%ds, medium=%ds, long=%ds, check=%ds",
             POWER_SAVE_NO_PERSON_TIMEOUT_S,
             POWER_SAVE_WAKE_SHORT_S,
             POWER_SAVE_WAKE_MEDIUM_S,
             POWER_SAVE_WAKE_LONG_S,
             POWER_SAVE_CHECK_DURATION_S);

    return ESP_OK;
}


esp_err_t power_save_app_start(void)
{
    if (s_monitor_task_handle == NULL)
    {
        ESP_LOGE(TAG, "monitor task not created");
        return ESP_ERR_INVALID_STATE;
    }

    vTaskResume(s_monitor_task_handle);

    ESP_LOGI(TAG, "power save monitor started");

    return ESP_OK;
}


void power_save_app_notify_people_count(int stable_count)
{
    /*
     * 更新最近一次人数。
     *
     * 注意：此函数可能在任务通知/中断上下文中被调用。
     * 简单赋值是原子的（int 在 ESP32-S3 上为 32 位，单指令写入），
     * 不需要互斥保护。
     */
    s_last_people_count = stable_count;

    /*
     * 如果当前在省电/检查状态且人数 > 0，
     * 记录日志但不改变状态（状态转换由监控任务处理）。
     */
    if (stable_count > 0 && s_state != POWER_SAVE_STATE_NORMAL)
    {
        ESP_LOGI(TAG,
                 "person detected during sleep/check (count=%d), "
                 "will restore normal mode",
                 stable_count);
    }
}


power_save_state_t power_save_app_get_state(void)
{
    return s_state;
}


void power_save_app_wake_by_voice(void)
{
    if (s_state == POWER_SAVE_STATE_NORMAL)
    {
        /* 已在正常模式，无需操作 */
        return;
    }

    ESP_LOGW(TAG, "=== VOICE WAKEUP ===");

    if (s_state == POWER_SAVE_STATE_SLEEP)
    {
        /*
         * 从省电模式语音唤醒：
         * 恢复摄像头采集 + 行人检测。
         */
        esp_err_t ret = camera_app_resume();
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "voice wakeup: camera resume failed: %s",
                     esp_err_to_name(ret));
            return;
        }

        ret = pedestrian_detect_app_resume();
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "voice wakeup: detect resume failed: %s",
                     esp_err_to_name(ret));
            camera_app_suspend();
            return;
        }

        ESP_LOGI(TAG, "voice wakeup: camera + detect restored");
    }
    /* CHECK 状态下摄像头和检测已在运行，无需额外恢复 */

    /*
     * 恢复 NORMAL 状态，重置计数器。
     */
    s_state = POWER_SAVE_STATE_NORMAL;
    s_no_person_seconds = 0;
    s_wake_check_count = 0;

    /*
     * 不清除当前控制模式——保留语音设置的状态。
     */

    ESP_LOGI(TAG, "voice wakeup complete, back to NORMAL mode");
}


/* ========================== 省电监控主任务 ========================== */

/**
 * @brief 省电监控任务
 *
 * @details
 * 每 1 秒轮询一次人数和状态，管理状态机转换。
 *
 * 优先级 3（低于摄像头采集 4、检测 5、空调 6、语音 7）。
 * 只做轻量级状态检查，不影响正常业务实时性。
 *
 * 状态机：
 * ```
 * NORMAL ──(无人超时)──→ SLEEP
 *   ▲                      │
 *   │                      ▼ (等待唤醒间隔)
 *   │                    CHECK
 *   │                      │
 *   ├──(有人)──────────────┘
 *   └──(无人)──→ SLEEP (递增间隔)
 * ```
 */
static void power_save_monitor_task(void *arg)
{
    ESP_LOGI(TAG, "monitor task started");

    while (1)
    {
        /*
         * 每秒检查一次。
         * 1 秒粒度对于 300 秒（5 分钟）的超时来说足够精确。
         */
        vTaskDelay(pdMS_TO_TICKS(1000));

        int people = s_last_people_count;

        switch (s_state)
        {
        /* ======================================================== */
        /* 正常模式：摄像头 + 检测全开                               */
        /* ======================================================== */
        case POWER_SAVE_STATE_NORMAL:
        {
            if (people > 0)
            {
                /*
                 * 有人 → 清零计时器。
                 */
                if (s_no_person_seconds > 0)
                {
                    ESP_LOGI(TAG,
                             "person back (count=%d), "
                             "reset no-person timer (%lus)",
                             people,
                             (unsigned long)s_no_person_seconds);
                }
                s_no_person_seconds = 0;
            }
            else
            {
                /*
                 * 无人 → 递增计时。
                 *
                 * people == -1 表示尚无检测结果（刚启动/队列空），
                 * 此时不计时，避免误判。
                 */
                if (people == 0)
                {
                    s_no_person_seconds++;

                    /*
                     * 每 60 秒打印一次进度，避免日志刷屏。
                     */
                    if ((s_no_person_seconds % 60) == 0
                        && s_no_person_seconds > 0)
                    {
                        ESP_LOGI(TAG,
                                 "no person for %lus / %ds timeout",
                                 (unsigned long)s_no_person_seconds,
                                 POWER_SAVE_NO_PERSON_TIMEOUT_S);
                    }

                    /*
                     * 超时 → 进入省电模式。
                     */
                    if (s_no_person_seconds >= POWER_SAVE_NO_PERSON_TIMEOUT_S)
                    {
                        ESP_LOGW(TAG,
                                 "no person timeout (%ds), "
                                 "entering power save mode",
                                 POWER_SAVE_NO_PERSON_TIMEOUT_S);

                        power_save_enter_sleep();
                    }
                }
                /*
                 * people == -1：无检测结果，不计时。
                 * 系统刚启动时 camera/detect 可能尚未产出结果。
                 */
            }
            break;
        }

        /* ======================================================== */
        /* 省电模式：等待唤醒间隔                                     */
        /* ======================================================== */
        case POWER_SAVE_STATE_SLEEP:
        {
            /*
             * 在 SLEEP 状态下，监控任务自己计时。
             * 不依赖 vTaskDelay 之外的机制。
             *
             * 每 sleep_tick 秒减 1，到 0 时唤醒检查。
             */
            static uint32_t sleep_timer_s = 0;

            if (sleep_timer_s == 0)
            {
                sleep_timer_s = s_wake_interval_s;

                ESP_LOGI(TAG,
                         "sleep countdown: %lus (check #%lu)",
                         (unsigned long)sleep_timer_s,
                         (unsigned long)(s_wake_check_count + 1));
            }

            sleep_timer_s--;

            if (sleep_timer_s == 0)
            {
                power_save_wake_check();
            }
            break;
        }

        /* ======================================================== */
        /* 唤醒检查：临时开启摄像头检测                               */
        /* ======================================================== */
        case POWER_SAVE_STATE_CHECK:
        {
            /*
             * CHECK 状态的计时由 wake_check 流程内部管理
             * （通过 vTaskDelay 等待 CHECK_DURATION 秒后检查结果）。
             * 此处只需轮询 people 变化，若有人在等待期间被检测到
             * 会由 notify 提前写入 s_last_people_count。
             */
            break;
        }

        default:
            break;
        }
    }
}


/* ========================== 进入省电模式 ========================== */

/**
 * @brief 执行进入省电模式的硬件操作
 *
 * @details
 * 1. 挂起行人检测任务（停止推理）
 * 2. 挂起摄像头 + deinit + PWDN 断电
 *
 * 注意：两个挂起的顺序是先检测后摄像头。
 * 如果先挂起摄像头，检测任务可能在取帧时阻塞。
 * 先挂起检测确保它不会在取帧时被挂起（取帧是阻塞操作）。
 */
static void power_save_enter_sleep(void)
{
    ESP_LOGI(TAG, "=== ENTER POWER SAVE ===");

    /*
     * 0. 关闭所有灯光。
     *
     * 空调由自动控制链路在无人检测到后自动关闭
     * （stable→0 → ir_aircon_control_by_people(0) → E3 05）。
     * 休眠时只需关灯即可。
     */
    led_ctrl_all_off();

    /*
     * 1. 挂起行人检测任务。
     *
     * 检测任务挂起后停止：
     * - 从摄像头队列接收帧
     * - JPEG 软件解码
     * - ESP-DL 模型推理
     * - 结果分发（空调/屏幕/省电通知）
     *
     * 注意：必须在摄像头挂起之前执行，
     * 否则检测任务可能阻塞在 camera_app_receive_frame() 中。
     */
    esp_err_t ret = pedestrian_detect_app_suspend();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "detect suspend failed: %s",
                 esp_err_to_name(ret));
        return;
    }

    /*
     * 2. 挂起摄像头 + 断电。
     *
     * camera_app_suspend() 内部：
     * - 挂起采集任务
     * - esp_camera_deinit() 释放 DMA 缓冲区 (~3MB PSRAM)
     * - 拉高 PWDN 切断 OV5640 电源
     */
    ret = camera_app_suspend();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "camera suspend failed: %s",
                 esp_err_to_name(ret));
        /*
         * 摄像头挂起失败 → 恢复检测任务，
         * 避免系统卡在半挂起状态。
         */
        pedestrian_detect_app_resume();
        return;
    }

    /*
     * 3. 更新状态。
     */
    s_wake_check_count = 0;
    s_wake_interval_s = POWER_SAVE_WAKE_SHORT_S;
    s_state = POWER_SAVE_STATE_SLEEP;

    ESP_LOGI(TAG,
             "power save active: camera off, detect suspended, "
             "wake in %lus",
             (unsigned long)s_wake_interval_s);
}


/* ========================== 唤醒检查 ========================== */

/**
 * @brief 执行一次唤醒检查
 *
 * @details
 * 1. 恢复摄像头（PWDN LOW → reset → esp_camera_init() → warmup）
 * 2. 恢复行人检测任务（重置时序滤波）
 * 3. 等待 POWER_SAVE_CHECK_DURATION_S 秒
 * 4. 判断结果：
 *    - 有人 → 恢复正常模式
 *    - 无人 → 重新进入省电（递增唤醒间隔）
 */
static void power_save_wake_check(void)
{
    esp_err_t ret;

    s_wake_check_count++;

    ESP_LOGI(TAG,
             "=== WAKE CHECK #%lu ===",
             (unsigned long)s_wake_check_count);

    s_state = POWER_SAVE_STATE_CHECK;

    /*
     * 1. 恢复摄像头。
     *
     * camera_app_resume() 内部：
     * - PWDN LOW → RESET 脉冲 → esp_camera_init()
     * - 跳过 5 帧 warmup
     * - 恢复采集任务
     *
     * 耗时约 2-3 秒。
     */
    ret = camera_app_resume();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "camera resume failed: %s, back to sleep",
                 esp_err_to_name(ret));
        /*
         * 恢复失败 → 放弃本次检查，回睡。
         * 不递增 wake_check_count（已经是失败状态），
         * 使用相同间隔再试。
         */
        s_state = POWER_SAVE_STATE_SLEEP;
        return;
    }

    /*
     * 2. 恢复行人检测任务。
     *
     * pedestrian_detect_app_resume() 内部：
     * - 清零时序滤波器（s_stable_people 等）
     * - 恢复检测任务
     *
     * 注意：检测任务恢复后立即开始取帧、解码、推理。
     * 时序滤波器从零开始，需要 TEMPORAL_ON_FRAMES=2 帧才能确认有人。
     */
    ret = pedestrian_detect_app_resume();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "detect resume failed: %s",
                 esp_err_to_name(ret));
        /*
         * 检测恢复失败 → 重新挂起摄像头 → 回睡。
         */
        camera_app_suspend();
        s_state = POWER_SAVE_STATE_SLEEP;
        return;
    }

    ESP_LOGI(TAG,
             "camera + detect resumed, checking for %ds...",
             POWER_SAVE_CHECK_DURATION_S);

    /*
     * 3. 等待检查窗口。
     *
     * 在此时间内：
     * - 摄像头持续采集帧
     * - 检测任务持续推理
     * - 若检测到人，process_detection_results 会调用
     *   power_save_app_notify_people_count() 更新 s_last_people_count
     */
    for (int i = 0; i < POWER_SAVE_CHECK_DURATION_S; i++)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));

        /*
         * 提前退出：在等待期间检测到人。
         *
         * s_last_people_count > 0 表示时序滤波器已确认有人
         * （经过 TEMPORAL_ON_FRAMES=2 帧的累积）。
         */
        if (s_last_people_count > 0)
        {
            ESP_LOGI(TAG,
                     "person detected during wake check! "
                     "(count=%d, after %ds of %ds)",
                     s_last_people_count,
                     i + 1,
                     POWER_SAVE_CHECK_DURATION_S);
            break;
        }
    }

    /*
     * 4. 判断结果。
     */
    if (s_last_people_count > 0)
    {
        /*
         * 有人！→ 恢复正常模式。
         *
         * 摄像头和检测已在运行，无需额外操作。
         * 只需重置状态机即可。
         */
        ESP_LOGW(TAG, "=== RESTORE NORMAL MODE ===");

        s_state = POWER_SAVE_STATE_NORMAL;
        s_no_person_seconds = 0;
        s_wake_check_count = 0;

        /*
         * 恢复自动控制模式。
         *
         * 省电休眠之前可能处于手动模式（语音控制触发）。
         * 休眠→唤醒→检测到人 意味着新一轮教室使用周期开始，
         * 此时应该恢复到默认的自动控制状态：
         * - 空调：AUTO 模式，按人数自动调节
         * - 灯光：AUTO 模式，按分区人数自动控制
         */
        ir_aircon_set_control_mode(IR_AIRCON_CTRL_MODE_AUTO);
        led_ctrl_set_auto_mode(true);

        /*
         * 强制下一帧检测结果立即应用当前状态。
         */
        pedestrian_detect_force_update();

        ESP_LOGI(TAG,
                 "normal mode restored, "
                 "camera + detect running, "
                 "control mode: AUTO, "
                 "people=%d",
                 s_last_people_count);
    }
    else
    {
        /*
         * 无人 → 重新进入省电。
         *
         * 先挂起检测（停止推理），再挂起摄像头（断电）。
         */
        ESP_LOGI(TAG,
                 "no person after %ds check, going back to sleep",
                 POWER_SAVE_CHECK_DURATION_S);

        pedestrian_detect_app_suspend();
        camera_app_suspend();

        /*
         * 计算下次唤醒间隔（阶梯递增）。
         */
        s_wake_interval_s = power_save_get_wake_interval();

        s_state = POWER_SAVE_STATE_SLEEP;

        ESP_LOGI(TAG,
                 "back to sleep, check #%lu done, "
                 "next wake in %lus",
                 (unsigned long)s_wake_check_count,
                 (unsigned long)s_wake_interval_s);
    }
}
