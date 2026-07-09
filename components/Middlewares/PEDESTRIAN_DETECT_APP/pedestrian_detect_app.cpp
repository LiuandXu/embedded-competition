#include "pedestrian_detect_app.h"

#include <stdio.h>
#include <stdlib.h>

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "pedestrian_detect.hpp"
#include "dl_image_jpeg.hpp"

#include "camera_app.h"
#include "ir_aircon.h"
#include "led_ctrl.h"
#include "tjc_screen.h"
#include "power_save_app.h"

static const char *TAG = "PED_DETECT";


/* ========================== 测试桩 ========================== */

#ifdef PED_DETECT_TEST_MODE

/**
 * @brief 生成测试用假检测结果
 *
 * 每 PED_DETECT_TEST_CYCLE_S 秒切换场景（共 4 场景，80 秒一循环）。
 *
 * MANUAL 模式（语音控制中）：数据流冻结在当前场景不变。
 * AUTO 模式：正常循环，恢复时从冻结点继续，不跳变。
 */
static std::list<dl::detect::result_t> generate_test_results(void)
{
    std::list<dl::detect::result_t> results;

    static int64_t s_cycle_start_us = 0;
    static int64_t s_frozen_elapsed_s = 0;
    static bool s_was_manual = false;

    if (s_cycle_start_us == 0)
    {
        s_cycle_start_us = esp_timer_get_time();
    }

    bool auto_mode = led_ctrl_get_auto_mode();
    int64_t elapsed_s;

    if (!auto_mode)
    {
        /* MANUAL 模式：冻结时间，场景不再循环 */
        if (!s_was_manual)
        {
            s_frozen_elapsed_s = (esp_timer_get_time() - s_cycle_start_us) / 1000000;
            s_was_manual = true;
            ESP_LOGI(TAG, "test stub: FROZEN at elapsed=%llds (MANUAL mode)",
                     (long long)s_frozen_elapsed_s);
        }
        elapsed_s = s_frozen_elapsed_s;
    }
    else
    {
        /* AUTO 模式：正常循环 */
        if (s_was_manual)
        {
            /* 刚从 MANUAL 恢复：调整计时器，从冻结点继续，不跳变 */
            s_cycle_start_us = esp_timer_get_time() - s_frozen_elapsed_s * 1000000;
            s_was_manual = false;
            ESP_LOGI(TAG, "test stub: RESUMED from frozen (AUTO mode)");
        }
        elapsed_s = (esp_timer_get_time() - s_cycle_start_us) / 1000000;
    }

    int cycle_s = (int)(elapsed_s % (PED_DETECT_TEST_CYCLE_S * 4));

    if (cycle_s < PED_DETECT_TEST_CYCLE_S)
    {
        /* 场景 A: 3人分别在区域 1,2,3 */
        dl::detect::result_t p1, p2, p3;

        p1.category = 0; p1.score = 0.85f;
        p1.box = {180, 40, 220, 100};   /* 右后 zone 1 */

        p2.category = 0; p2.score = 0.80f;
        p2.box = {40, 130, 100, 200};   /* 左前 zone 2 */

        p3.category = 0; p3.score = 0.75f;
        p3.box = {180, 140, 230, 210};  /* 右前 zone 3 */

        results.push_back(p1);
        results.push_back(p2);
        results.push_back(p3);
    }
    else if (cycle_s < PED_DETECT_TEST_CYCLE_S * 2)
    {
        /* 场景 B: 2人都在区域 1 */
        dl::detect::result_t p1, p2;

        p1.category = 0; p1.score = 0.82f;
        p1.box = {170, 30, 210, 90};    /* 右后 zone 1 */

        p2.category = 0; p2.score = 0.78f;
        p2.box = {200, 50, 240, 110};   /* 右后 zone 1 */

        results.push_back(p1);
        results.push_back(p2);
    }
    else if (cycle_s < PED_DETECT_TEST_CYCLE_S * 3)
    {
        /* 场景 C: 2人都在区域2（总人数不变=2，灯光换区验证） */
        dl::detect::result_t p1, p2;

        p1.category = 0; p1.score = 0.82f;
        p1.box = {40, 140, 100, 200};   /* 左前 zone 2 */

        p2.category = 0; p2.score = 0.78f;
        p2.box = {90, 150, 150, 210};   /* 左前 zone 2 */

        results.push_back(p1);
        results.push_back(p2);
    }
    else
    {
        /* 场景 D: 无人 — 空列表 */
    }

    return results;
}

#endif /* PED_DETECT_TEST_MODE */


/* ========================== 模块级状态 ========================== */

/**
 * @brief 行人检测器实例
 *
 * 使用 ESP-DL PedestrianDetect 封装类。
 * 模型类型：PICO_S8_V1（专为 ESP32-S3 优化）。
 * lazy_load=true：构造时不立即加载模型，由 start 函数显式加载。
 */
static PedestrianDetect *s_detector = NULL;

/**
 * @brief 检测任务句柄
 */
static TaskHandle_t s_detect_task_handle = NULL;

/**
 * @brief 最近一次检测结果的互斥锁
 *
 * 保护 s_last_result 的读写。
 * 检测任务写入，外部 API 读取。
 */
static SemaphoreHandle_t s_result_mutex = NULL;

/**
 * @brief 最近一次检测结果
 */
static ped_detect_result_t s_last_result = {};

/**
 * @brief 模型是否已加载
 */
static bool s_model_loaded = false;

/**
 * @brief 检测任务是否已挂起（省电模式）
 */
static bool s_detect_suspended = false;

/*
 * ======== 时序滤波器状态 ========
 *
 * 定义在此处（模块级）而非 process_detection_results 内部，
 * 方便 pedestrian_detect_app_resume() 在唤醒时清零滤波状态。
 */
static int s_stable_people = 0;       /* 稳定后的人数（实际输出给空调/屏幕） */
static int s_consecutive_with = 0;    /* 连续"有人"帧计数 */
static int s_consecutive_without = 0; /* 连续"无人"帧计数 */
static int s_max_in_burst = 0;        /* 当前检测脉冲中的最大人数 */

/*
 * ======== 四区域统计 ========
 *
 * zone[0]=左后 zone[1]=右后 zone[2]=左前 zone[3]=右前
 * 每帧重新清零计数，process_detection_results 中根据
 * 每个检测框的中心坐标归属到对应区域。
 */
static int s_zone_people[4] = {0};              /* 最近一帧各区域人数 */
static int s_stable_zone_people[4] = {0};       /* 时序滤波后的各区域人数 */
static int s_zone_split_x = PED_DETECT_ZONE_SPLIT_X_DEFAULT;
static int s_zone_split_y = PED_DETECT_ZONE_SPLIT_Y_DEFAULT;

/**
 * @brief 强制更新标志
 *
 * 由 pedestrian_detect_force_update() 置位，
 * process_detection_results 消费后清零。
 * 用于 0x08 开启自动模式后立即应用当前检测状态。
 */
static bool s_force_update = false;


/* ========================== 内部函数声明 ========================== */

static void detect_task(void *arg);
static void detect_task_init(void);
static void process_detection_results(
    std::list<dl::detect::result_t> &results,
    uint32_t inference_time_ms,
    uint32_t frame_id);


/* ========================== 公共 API ========================== */

esp_err_t pedestrian_detect_app_start(void)
{
    /* ---- 1. 创建结果互斥锁 ---- */
    if (s_result_mutex == NULL)
    {
        s_result_mutex = xSemaphoreCreateMutex();
        if (s_result_mutex == NULL)
        {
            ESP_LOGE(TAG, "create result mutex failed");
            return ESP_ERR_NO_MEM;
        }
    }

    /* ---- 2. 创建检测任务 ---- */
    if (s_detect_task_handle == NULL)
    {
        BaseType_t task_ret = xTaskCreate(detect_task,
                                          "ped_detect",
                                          PED_DETECT_TASK_STACK_SIZE,
                                          NULL,
                                          PED_DETECT_TASK_PRIORITY,
                                          &s_detect_task_handle);

        if (task_ret != pdPASS)
        {
            ESP_LOGE(TAG, "create detect task failed");
            return ESP_FAIL;
        }
    }

    ESP_LOGI(TAG,
             "Pedestrian detect app started, task priority=%d",
             PED_DETECT_TASK_PRIORITY);

    return ESP_OK;
}


esp_err_t pedestrian_detect_get_last_result(ped_detect_result_t *result)
{
    if (result == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_result_mutex == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(100)) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    *result = s_last_result;

    xSemaphoreGive(s_result_mutex);

    return ESP_OK;
}


int pedestrian_detect_get_last_count(void)
{
    int count = -1;

    if (s_result_mutex != NULL &&
        xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(100)) == pdTRUE)
    {
        count = s_last_result.people_count;
        xSemaphoreGive(s_result_mutex);
    }

    return count;
}


esp_err_t pedestrian_detect_set_score_threshold(float score_thr)
{
    if (score_thr < 0.0f || score_thr > 1.0f)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_detector != NULL)
    {
        s_detector->set_score_thr(score_thr, 0);

        ESP_LOGI(TAG, "score threshold set to %.2f", (double)score_thr);

        return ESP_OK;
    }

    ESP_LOGW(TAG, "detector not loaded, threshold will apply on next init");

    return ESP_ERR_INVALID_STATE;
}


esp_err_t pedestrian_detect_set_nms_threshold(float nms_thr)
{
    if (nms_thr < 0.0f || nms_thr > 1.0f)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_detector != NULL)
    {
        s_detector->set_nms_thr(nms_thr, 0);

        ESP_LOGI(TAG, "NMS threshold set to %.2f", (double)nms_thr);

        return ESP_OK;
    }

    ESP_LOGW(TAG, "detector not loaded, threshold will apply on next init");

    return ESP_ERR_INVALID_STATE;
}


/* ========================== 省电：挂起 / 恢复 ========================== */

esp_err_t pedestrian_detect_app_suspend(void)
{
    if (s_detect_suspended)
    {
        ESP_LOGW(TAG, "detect already suspended");
        return ESP_OK;
    }

    if (s_detect_task_handle == NULL)
    {
        ESP_LOGE(TAG, "detect task not created, cannot suspend");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "suspending pedestrian detect...");

    /*
     * 挂起检测任务。
     *
     * 任务挂起后不再从摄像头队列取帧、不再解码 JPEG、
     * 不再运行模型推理，CPU 完全不消耗在此模块上。
     */
    vTaskSuspend(s_detect_task_handle);

    s_detect_suspended = true;

    ESP_LOGI(TAG, "pedestrian detect suspended");

    return ESP_OK;
}


esp_err_t pedestrian_detect_app_resume(void)
{
    if (!s_detect_suspended)
    {
        ESP_LOGW(TAG, "detect not suspended");
        return ESP_OK;
    }

    if (s_detect_task_handle == NULL)
    {
        ESP_LOGE(TAG, "detect task handle is NULL");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "resuming pedestrian detect...");

    /*
     * 重置时序滤波器状态（模块级静态变量，直接访问）。
     *
     * 省电期间摄像头断电，不存在"检测"行为，
     * 因此休眠前累积的 consecutive_with/without 计数器已无意义。
     * 清零从干净状态开始，重新累积 TEMPORAL_ON_FRAMES。
     */
    s_stable_people = 0;
    s_consecutive_with = 0;
    s_consecutive_without = 0;
    s_max_in_burst = 0;

    /*
     * 重置区域统计。
     * 休眠期间无检测，区域统计清零。
     */
    for (int i = 0; i < 4; i++)
    {
        s_zone_people[i] = 0;
        s_stable_zone_people[i] = 0;
    }

    /*
     * 恢复检测任务。
     *
     * 任务从挂起点继续执行（detect_task 主循环体内），
     * 开始正常接收帧、解码、推理。
     */
    vTaskResume(s_detect_task_handle);

    s_detect_suspended = false;

    ESP_LOGI(TAG, "pedestrian detect resumed, filter state reset");

    return ESP_OK;
}


bool pedestrian_detect_app_is_suspended(void)
{
    return s_detect_suspended;
}


esp_err_t pedestrian_detect_get_zone_people(int zone_people[4])
{
    if (zone_people == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    /*
     * 读取最近一帧的区域统计。
     * 不需要互斥锁——单个 int 值（4字节）在 ESP32-S3 上是原子读取。
     */
    for (int i = 0; i < 4; i++)
    {
        zone_people[i] = s_zone_people[i];
    }

    return ESP_OK;
}


void pedestrian_detect_set_zone_splits(int split_x, int split_y)
{
    /*
     * 限制在有效范围内。
     * 画面为 QVGA 320×240，分界线不能超出画面边缘。
     */
    if (split_x < 1)  split_x = 1;
    if (split_x > 319) split_x = 319;
    if (split_y < 1)  split_y = 1;
    if (split_y > 239) split_y = 239;

    s_zone_split_x = split_x;
    s_zone_split_y = split_y;

    ESP_LOGI(TAG,
             "zone splits updated: X=%d, Y=%d",
             s_zone_split_x,
             s_zone_split_y);
}


void pedestrian_detect_force_update(void)
{
    s_force_update = true;
    ESP_LOGI(TAG, "force update requested for next frame");
}


/* ========================== 检测任务初始化 ========================== */

/**
 * @brief 在检测任务上下文中初始化模型
 *
 * @note
 * 模型加载必须在检测任务中完成（而非 pedestrian_detect_app_start），
 * 原因：
 * 1. ESP-DL 模型加载可能需要从 PSRAM 分配大量内存
 * 2. 在任务上下文中加载可以正确追踪堆栈使用
 * 3. 避免阻塞 app_main 的启动流程
 */
static void detect_task_init(void)
{
    /*
     * 创建检测器实例。
     *
     * PICO_S8_V1 模型：
     * - 针对 ESP32-S3 的向量指令集优化
     * - 输入：RGB 图像（由 ImagePreprocessor 自动从 JPEG 解码）
     * - 输出：检测框 + 置信度
     * - 默认 score_thr=0.7, nms_thr=0.5
     *
     * lazy_load=false：构造时立即加载模型。
     */
    s_detector = new PedestrianDetect(
        PedestrianDetect::PICO_S8_V1,
        false  /* lazy_load = false，立即加载模型 */
    );

    if (s_detector == NULL)
    {
        ESP_LOGE(TAG, "create PedestrianDetect failed");
        return;
    }

    /*
     * 设置置信度阈值。
     *
     * 微调模型 mAP50=0.613，实测 score 0.71~0.77。
     * 使用 0.55 留出余量，配合时序滤波消除闪烁。
     */
    s_detector->set_score_thr(PED_DETECT_DEFAULT_SCORE_THR, 0);

    s_model_loaded = true;

    ESP_LOGI(TAG,
             "PICO_S8_V1 model loaded, score_thr=%.2f, nms_thr=%.2f",
             (double)PED_DETECT_DEFAULT_SCORE_THR,
             0.5   /* pedestrian_detect::Pico::default_nms_thr */
    );
}


/* ========================== 检测任务 ========================== */

/**
 * @brief 行人检测主任务
 *
 * @details
 * 任务循环：
 * 1. 从摄像头队列接收一帧 JPEG 图像
 * 2. 调用 ESP-DL 推理引擎检测行人
 * 3. 将检测结果（人数）发送给红外空调控制模块
 * 4. 更新串口屏显示人数
 * 5. 释放帧缓冲
 *
 * 优先级：5
 * - 高于摄像头采集任务（4），确保帧被及时处理
 * - 低于红外空调任务（6），确保空调命令优先发送
 * - 低于语音任务（7），确保语音命令最快响应
 */
static void detect_task(void *arg)
{
    uint32_t frame_id = 0;

    ESP_LOGI(TAG, "Detect task started, loading model...");

    /*
     * 在任务上下文中加载模型。
     *
     * 注意：模型加载可能耗时 1-3 秒（从 Flash 读取 + 解析 espdl 格式）。
     */
    detect_task_init();

    if (!s_model_loaded)
    {
        ESP_LOGE(TAG, "model load failed, task exit");
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Detect task entering main loop");

    while (1)
    {
#ifdef PED_DETECT_TEST_MODE
        /*
         * ======== 测试桩模式 ========
         * 跳过摄像头+模型，用假数据每 250ms 生成一帧。
         */
        {
            int64_t t_start = esp_timer_get_time();
            std::list<dl::detect::result_t> results = generate_test_results();
            int64_t t_end = esp_timer_get_time();
            uint32_t inference_time_ms = (uint32_t)((t_end - t_start) / 1000);
            frame_id++;
            process_detection_results(results, inference_time_ms, frame_id);
            vTaskDelay(pdMS_TO_TICKS(250));
        }
#else
        /* ---- 1. 从摄像头队列接收帧 ---- */
        camera_fb_t *fb = NULL;
        esp_err_t ret = camera_app_receive_frame(&fb,
                                                 PED_DETECT_FRAME_TIMEOUT_MS);

        if (ret != ESP_OK)
        {
            if (ret == ESP_ERR_TIMEOUT)
            {
                ESP_LOGW(TAG,
                         "no frame received in %d ms, waiting...",
                         PED_DETECT_FRAME_TIMEOUT_MS);
            }
            else
            {
                ESP_LOGE(TAG,
                         "receive frame error: %s",
                         esp_err_to_name(ret));
                vTaskDelay(pdMS_TO_TICKS(500));
            }
            continue;
        }

        frame_id++;

        /*
         * 检查帧数据是否有效。
         *
         * OV5640 偶尔会产生 0 字节帧（传感器初始化期间的异常），
         * 跳过这类帧避免 PedestrianDetect::run() 内部崩溃。
         */
        if (fb == NULL || fb->buf == NULL || fb->len == 0)
        {
            ESP_LOGW(TAG, "invalid frame (id=%lu), skip", (unsigned long)frame_id);
            camera_app_return_frame(fb);
            continue;
        }

        /* ---- 2. JPEG 解码 ---- */
        /*
         * OV5640 输出 JPEG 压缩帧，需要先软件解码为 RGB888。
         * ESP-DL v3.3.5 用 sw_decode_jpeg() 完成此步骤。
         * 解码后必须 free(img.data) 释放堆内存。
         */
        dl::image::jpeg_img_t jpeg_img;
        jpeg_img.data     = fb->buf;
        jpeg_img.data_len = fb->len;
        dl::image::img_t img = dl::image::sw_decode_jpeg(
            jpeg_img, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
        if (!img.data) {
            ESP_LOGE(TAG, "JPEG decode failed (frame=%lu)", (unsigned long)frame_id);
            camera_app_return_frame(fb);
            continue;
        }

        /* ---- 3. 运行行人检测 ---- */
        /*
         * 记录推理开始时间。
         * 使用 esp_timer_get_time() 获取微秒级时间戳。
         */
        int64_t t_start = esp_timer_get_time();

        /*
         * PedestrianDetect::run() 内部流程：
         * 1. 图像预处理（缩放/归一化到模型输入尺寸）
         * 2. 模型前向推理（ESP-DL + esp-nn 加速）
         * 3. PicoPostprocessor 后处理（锚点解码 + NMS）
         *
         * 返回：std::list<dl::detect::result_t>
         * 每个 result_t 包含：category, score, box[x1,y1,x2,y2]
         */
        std::list<dl::detect::result_t> &results = s_detector->run(img);

        /*
         * 记录推理结束时间并计算耗时。
         */
        int64_t t_end = esp_timer_get_time();
        uint32_t inference_time_ms = (uint32_t)((t_end - t_start) / 1000);

        /* ---- 4. 处理检测结果 ---- */
        process_detection_results(results, inference_time_ms, frame_id);

        /* ---- 5. 释放资源 ---- */
        /*
         * 先释放解码后的 RGB 图像（堆内存），
         * 再归还 JPEG 帧缓冲给摄像头驱动。
         * 顺序不能颠倒：img.data 是独立分配的堆内存，与 fb 无关。
         */
        free(img.data);
        camera_app_return_frame(fb);

        /* ---- 5. 喂狗 & 间隔控制 ---- */
        /*
         * 必须 yield CPU，否则 IDLE0 任务饿死 → TWDT 触发。
         * PED_DETECT_INTERVAL_MS=0 时最小延迟 1 tick (10ms@100Hz)，
         * 仅增加 ~6% 帧间隔 (170→180ms)，完全可接受。
         */
        vTaskDelay(pdMS_TO_TICKS(
            PED_DETECT_INTERVAL_MS > 0 ? PED_DETECT_INTERVAL_MS : 10));
#endif  /* PED_DETECT_TEST_MODE */
    }
}


/* ========================== 检测结果处理 ========================== */

/**
 * @brief 处理检测结果
 *
 * @param results ESP-DL 返回的检测结果列表
 * @param inference_time_ms 单次推理耗时
 * @param frame_id 帧序号
 *
 * @details
 * 处理流程：
 * 1. 统计人数（即检测框数量）
 * 2. 更新最近结果（互斥锁保护）
 * 3. 发送给红外空调控制模块（通过 ir_aircon_control_by_people）
 * 4. 更新串口屏显示（通过 tjc_screen_update_people_count）
 *
 * @note
 * 红外空调模块内部：
 * - 自动模式下：根据人数自动调整空调档位
 * - 语音模式下：忽略人数控制，保留语音设置
 * - 使用队列驱动，本函数调用 ir_aircon_control_by_people 不会阻塞
 */
/**
 * @brief 时序滤波器状态
 *
 * 解决单帧检测闪烁问题：
 * - 检测到人但 score 在阈值附近时，可能每帧在 0/1 之间跳变
 * - 通过开/关双阈值去抖，空调和屏幕只在稳定变化时才更新
 *
 * 注：时序滤波状态变量（s_stable_people 等）已提升到模块级，
 * 见第 68-71 行定义处。
 */


static void process_detection_results(
    std::list<dl::detect::result_t> &results,
    uint32_t inference_time_ms,
    uint32_t frame_id)
{
    int raw_people = (int)results.size();
    float max_score = 0.0f;

    /*
     * 统计最高置信度，用于调试和日志。
     */
    for (auto &r : results)
    {
        if (r.score > max_score)
        {
            max_score = r.score;
        }
    }

    /*
     * ==== 四区域人数统计 ====
     *
     * 遍历每个检测框，根据框中心坐标归属到对应区域：
     *   - 左后 (zone 0): cx < split_x  && cy < split_y
     *   - 右后 (zone 1): cx >= split_x && cy < split_y
     *   - 左前 (zone 2): cx < split_x  && cy >= split_y
     *   - 右前 (zone 3): cx >= split_x && cy >= split_y
     *
     * 注意：检测框坐标空间取决于模型后处理输出。
     *       若坐标超出画面范围（0~320, 0~240），limit_box 会裁剪。
     */
    int zone_raw[4] = {0, 0, 0, 0};

    for (auto &r : results)
    {
        int cx = (r.box[0] + r.box[2]) / 2;
        int cy = (r.box[1] + r.box[3]) / 2;

        if (cx < s_zone_split_x)
        {
            if (cy < s_zone_split_y)
                zone_raw[0]++;   // 左后
            else
                zone_raw[2]++;   // 左前
        }
        else
        {
            if (cy < s_zone_split_y)
                zone_raw[1]++;   // 右后
            else
                zone_raw[3]++;   // 右前
        }
    }

    /*
     * 更新最近一帧的原始区域统计。
     */
    for (int i = 0; i < 4; i++)
    {
        s_zone_people[i] = zone_raw[i];
    }

    /*
     * ==== 时序滤波 ====
     *
     * 双阈值去抖逻辑：
     *
     * 开（ON）：连续 TEMPORAL_ON_FRAMES 帧检测到人 → 报告有人
     *         累计期间的最大人数作为输出值
     *
     * 关（OFF）：连续 TEMPORAL_OFF_FRAMES 帧未检测到人 → 报告无人
     *
     * 原理类似按键去抖：短暂的信号变化不触发输出变化。
     */
    int prev_stable = s_stable_people;
    bool changed = false;

    if (raw_people > 0)
    {
        s_consecutive_without = 0;
        s_consecutive_with++;

#ifdef PED_DETECT_TEST_MODE
        /*
         * 测试模式：数据流场景切换时人数可能从 3→2（无人为 0），
         * s_max_in_burst 的"只升不降"策略会导致 stable 卡在峰值。
         * 测试数据是干净的，直接取当前帧人数即可。
         */
        s_max_in_burst = raw_people;
        s_stable_people = raw_people;       /* 跳过时序滤波 */
        s_consecutive_with = 0;             /* 复位，下一场景不继承 */
#else
        if (raw_people > s_max_in_burst)
        {
            s_max_in_burst = raw_people;
        }

        if (s_consecutive_with >= PED_DETECT_TEMPORAL_ON_FRAMES)
        {
            s_stable_people = s_max_in_burst;
        }
#endif
    }
    else
    {
        s_consecutive_with = 0;
        s_max_in_burst = 0;
        s_consecutive_without++;

#ifdef PED_DETECT_TEST_MODE
        s_stable_people = 0;                /* 跳过时序滤波 */
        s_consecutive_without = 0;
#else
        if (s_consecutive_without >= PED_DETECT_TEMPORAL_OFF_FRAMES)
        {
            s_stable_people = 0;
        }
#endif
    }

    changed = (s_stable_people != prev_stable);

    /*
     * 强制更新：语音 0x08 开启自动模式后立即应用当前检测状态。
     *
     * 正常情况下 changed 只在 stable_people 变化时为 true，
     * 但刚进入 AUTO 时人数可能未变，导致空调/灯光不更新。
     * 此标志位确保进入 AUTO 后的第一帧必定触发控制动作。
     */
    if (s_force_update)
    {
        changed = true;
        s_force_update = false;
        ESP_LOGI(TAG, "force update: applying current detection state");
    }

    /*
     * 更新检测结果（互斥锁保护）。
     *
     * 注意：s_last_result.people_count 存的是稳定后的人数，
     * 不是原始 raw_people。外部 API 调用者拿到的是去抖后的值。
     */
    if (xSemaphoreTake(s_result_mutex, pdMS_TO_TICKS(50)) == pdTRUE)
    {
        s_last_result.people_count      = s_stable_people;
        s_last_result.max_score         = max_score;
        s_last_result.inference_time_ms = inference_time_ms;
        s_last_result.frame_id          = frame_id;

        for (int i = 0; i < 4; i++)
        {
            s_last_result.zone_people[i] = zone_raw[i];
        }

        xSemaphoreGive(s_result_mutex);
    }

    /*
     * 日志输出。
     *
     * 打印原始值、稳定值、分区统计、滤波状态，方便调试。
     */
    ESP_LOGI(TAG,
             "frame=%lu, raw=%d, stable=%d, zones=[%d,%d,%d,%d], "
             "max_score=%.2f, inference=%lu ms, with=%d, without=%d, free_psram=%u",
             (unsigned long)frame_id,
             raw_people,
             s_stable_people,
             zone_raw[0], zone_raw[1], zone_raw[2], zone_raw[3],
             (double)max_score,
             (unsigned long)inference_time_ms,
             s_consecutive_with,
             s_consecutive_without,
             (unsigned int)camera_app_get_free_psram());

    /*
     * 只在稳定人数变化时才通知空调和屏幕。
     *
     * 好处：
     * 1. 避免单帧闪烁导致空调 E3 01/E3 05 反复切换
     * 2. 大幅减少 ir_aircon_queue 的无效请求
     * 3. 屏幕显示更稳定
     */
    if (changed)
    {
        ESP_LOGI(TAG,
                 "stable people changed: %d -> %d, zones=[%d,%d,%d,%d]",
                 prev_stable,
                 s_stable_people,
                 zone_raw[0], zone_raw[1], zone_raw[2], zone_raw[3]);

        /*
         * 更新稳定分区人数。
         * 当有人时使用当前帧的分区统计；无人时清零。
         */
        for (int i = 0; i < 4; i++)
        {
            s_stable_zone_people[i] = s_stable_people > 0 ? zone_raw[i] : 0;
        }

        /*
         * 通知省电模块。
         *
         * 省电模块根据稳定人数决策：
         * - stable==0 → 开始计时，超时后进入省电
         * - stable>0 → 取消计时，若在省电中则唤醒
         */
        power_save_app_notify_people_count(s_stable_people);

        /*
         * 通知红外空调控制模块（始终调用，保持 s_last_people_count 最新）。
         *
         * 多层防护确保语音控制优先级：
         * 第1道：ir_aircon_control_by_people 内部检查模式，VOICE→直接返回
         * 第2道：ir_aircon_task 消费前跳过 VOICE 模式下的过时 PEOPLE 请求
         * 第3道：自动控制红外发送 ≥5 秒间隔，防止检测抖动导致闪烁
         *
         * 始终调用（不在此处检查模式）的原因：
         * ir_aircon_control_by_people 会更新 s_last_people_count，
         * 确保 0x08 "开启自动模式" 恢复时使用最新的人数而非过时数据。
         */
        esp_err_t ac_ret = ir_aircon_control_by_people(s_stable_people);

        if (ac_ret != ESP_OK && ac_ret != ESP_ERR_TIMEOUT)
        {
            ESP_LOGW(TAG,
                     "send people count to AC failed: %s",
                     esp_err_to_name(ac_ret));
        }

        /*
         * 更新串口屏人数显示。
         */
        esp_err_t screen_ret = tjc_screen_update_people_count(s_stable_people);

        if (screen_ret != ESP_OK)
        {
            ESP_LOGW(TAG,
                     "update people count to screen failed: %s",
                     esp_err_to_name(screen_ret));
        }
    }

    /*
     * 分区灯光自动控制 — 每帧都调用（不依赖 changed 标志）。
     *
     * 为什么不能放在 if (changed) 内：
     * changed 只看 s_stable_people（总人数）是否变化。
     * 但人在区域内移动时（如从 Zone 0 走到 Zone 2），总人数不变，
     * changed=false，灯光不会跟随人移动。
     *
     * 因此改为每帧用当前帧的 zone_raw 调用 LED 更新。
     * led_ctrl_update_by_zones 内部有 s_led_state 状态跟踪，
     * 仅在 LED GPIO 状态实际需要变化时才写引脚，不会产生无效操作。
     * MANUAL 模式下函数直接返回 ESP_OK，语音控制优先级不受影响。
     */
    led_ctrl_update_by_zones(zone_raw);

    /*
     * 更新串口屏 page1 四区域人数 n0~n3，每帧调用。
     * tjc_screen_update_zone_people 内部有 s_last_zone 缓存，
     * 仅值变化时才会通过 UART 发送命令，不会重复写入。
     */
    tjc_screen_update_zone_people(zone_raw);
}
