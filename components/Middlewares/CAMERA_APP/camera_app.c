#include "camera_app.h"

#include "esp_log.h"
#include "esp_heap_caps.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "driver/gpio.h"

static const char *TAG = "CAMERA_APP";


/* ========================== 模块级状态 ========================== */

/**
 * @brief PSRAM 是否可用
 *
 * 在 camera_app_start() 中检测并设置。
 * 若不可用，摄像头无法正常工作（帧缓冲需要 PSRAM）。
 */
static bool s_psram_available = false;

/**
 * @brief 帧缓冲队列句柄
 *
 * 生产者：摄像头采集任务
 * 消费者：行人检测任务
 *
 * 队列元素类型：camera_fb_t*
 * 队列长度：CAMERA_FRAME_QUEUE_LEN（2）
 */
static QueueHandle_t s_frame_queue = NULL;

/**
 * @brief 摄像头采集任务句柄
 */
static TaskHandle_t s_camera_task_handle = NULL;

/**
 * @brief 摄像头是否已挂起（省电模式）
 */
static bool s_camera_suspended = false;

/**
 * @brief 摄像头配置的静态副本
 *
 * 在 camera_app_start() 中填充，供 camera_app_resume() 重新初始化使用。
 * 所有字段在头文件中定义为编译期常量，此处声明的初始值即为有效配置。
 */
static camera_config_t s_camera_config = {
    .pin_pwdn      = CAM_PIN_PWDN,
    .pin_reset     = CAM_PIN_RESET,
    .pin_xclk      = CAM_PIN_XCLK,
    .pin_sccb_sda  = CAM_PIN_SIOD,
    .pin_sccb_scl  = CAM_PIN_SIOC,

    .pin_d7     = CAM_PIN_D7,
    .pin_d6     = CAM_PIN_D6,
    .pin_d5     = CAM_PIN_D5,
    .pin_d4     = CAM_PIN_D4,
    .pin_d3     = CAM_PIN_D3,
    .pin_d2     = CAM_PIN_D2,
    .pin_d1     = CAM_PIN_D1,
    .pin_d0     = CAM_PIN_D0,
    .pin_vsync  = CAM_PIN_VSYNC,
    .pin_href   = CAM_PIN_HREF,
    .pin_pclk   = CAM_PIN_PCLK,

    .xclk_freq_hz  = CAM_XCLK_FREQ_HZ,
    .ledc_timer    = LEDC_TIMER_0,
    .ledc_channel  = LEDC_CHANNEL_0,

    .pixel_format  = CAM_PIXEL_FORMAT,
    .frame_size    = CAM_FRAME_SIZE,
    .jpeg_quality  = CAM_JPEG_QUALITY,
    .fb_count      = CAM_FB_COUNT,
    .grab_mode     = CAM_GRAB_MODE,
    .fb_location   = CAMERA_FB_IN_PSRAM,
};


/* ========================== 内部函数声明 ========================== */

static void camera_task(void *arg);


/* ========================== 公共 API ========================== */

esp_err_t camera_app_start(void)
{
    esp_err_t ret;

    /* ---- 1. 检查 PSRAM ---- */
    size_t total_psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    size_t free_psram  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

    if (total_psram == 0)
    {
        ESP_LOGE(TAG, "PSRAM not available, camera cannot work");
        return ESP_ERR_NOT_FOUND;
    }

    s_psram_available = true;

    ESP_LOGI(TAG,
             "PSRAM available: total=%u, free=%u bytes",
             (unsigned int)total_psram,
             (unsigned int)free_psram);

    /* ---- 2. 创建帧缓冲队列 ---- */
    if (s_frame_queue == NULL)
    {
        s_frame_queue = xQueueCreate(CAMERA_FRAME_QUEUE_LEN,
                                     sizeof(camera_fb_t *));

        if (s_frame_queue == NULL)
        {
            ESP_LOGE(TAG, "create frame queue failed");
            return ESP_ERR_NO_MEM;
        }
    }

    /* ---- 3. 初始化摄像头硬件 ---- */
    /*
     * 硬件复位时序（OV5640）：
     *   PWDN=0（正常供电，低电平=工作）
     *   RESET=0（复位中，低电平=复位）
     *   → 延迟 20ms
     *   → RESET=1（退出复位）
     *   → 延迟 20ms
     *
     * 引脚映射：camera_pins.md (2026-07-02)
     *   与队友外设零冲突，直接联调。
     */
    gpio_config_t pwdn_conf = {
        .pin_bit_mask = BIT64(CAM_PIN_PWDN),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&pwdn_conf);

    gpio_config_t reset_conf = {
        .pin_bit_mask = BIT64(CAM_PIN_RESET),
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&reset_conf);

    gpio_set_level(CAM_PIN_PWDN, 0);
    gpio_set_level(CAM_PIN_RESET, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(CAM_PIN_RESET, 1);
    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 使用静态配置（与 camera_app_resume() 共享）。
     *
     * 关键配置：
     * - fb_location=CAMERA_FB_IN_PSRAM：帧缓冲放在 PSRAM
     * - fb_count=2：双缓冲，DMA 写入一个时 CPU 可读另一个
     * - grab_mode=CAMERA_GRAB_WHEN_EMPTY：仅缓冲为空时才抓取
     * - jpeg_quality=12：高质量 JPEG，保证检测精度
     */
    ret = esp_camera_init(&s_camera_config);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "camera init failed: 0x%x (%s)",
                 (unsigned int)ret,
                 esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "Camera OV5640 initialized, QVGA JPEG, fb_count=%d",
             CAM_FB_COUNT);

    /* ---- 4. 创建摄像头采集任务 ---- */
    BaseType_t task_ret = xTaskCreate(camera_task,
                                      "camera_task",
                                      CAMERA_TASK_STACK_SIZE,
                                      NULL,
                                      CAMERA_TASK_PRIORITY,
                                      &s_camera_task_handle);

    if (task_ret != pdPASS)
    {
        ESP_LOGE(TAG, "create camera task failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Camera app started, task priority=%d", CAMERA_TASK_PRIORITY);

    return ESP_OK;
}


esp_err_t camera_app_receive_frame(camera_fb_t **fb, uint32_t timeout_ms)
{
    if (fb == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_frame_queue == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    BaseType_t ret = xQueueReceive(s_frame_queue,
                                   fb,
                                   pdMS_TO_TICKS(timeout_ms));

    if (ret != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}


void camera_app_return_frame(camera_fb_t *fb)
{
    if (fb != NULL)
    {
        esp_camera_fb_return(fb);
    }
}


size_t camera_app_get_free_psram(void)
{
    if (s_psram_available)
    {
        return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    }

    return 0;
}


/* ========================== 省电：挂起 / 恢复 ========================== */

esp_err_t camera_app_suspend(void)
{
    if (s_camera_suspended)
    {
        ESP_LOGW(TAG, "camera already suspended");
        return ESP_OK;
    }

    if (s_camera_task_handle == NULL)
    {
        ESP_LOGE(TAG, "camera task not created, cannot suspend");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "suspending camera...");

    /*
     * 1. 挂起采集任务。
     *
     * 任务挂起后不再调用 esp_camera_fb_get()，
     * 确保 DMA/中断侧没有活跃的帧抓取操作。
     */
    vTaskSuspend(s_camera_task_handle);

    /*
     * 2. 反初始化摄像头。
     *
     * esp_camera_deinit() 内部：
     * - 停止 ISP/VSYNC 中断
     * - 释放 DMA 描述符和缓冲区 (~3MB PSRAM)
     * - 释放帧缓冲池
     * - 反初始化 SCCB (I2C)
     * - 释放驱动内部状态
     */
    esp_err_t ret = esp_camera_deinit();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "camera deinit failed: %s",
                 esp_err_to_name(ret));
        /*
         * 即使 deinit 失败也尝试恢复任务，
         * 避免系统卡死。
         */
        vTaskResume(s_camera_task_handle);
        return ret;
    }

    /*
     * 3. 拉高 PWDN 彻底切断传感器电源。
     *
     * OV5640 PWDN 高电平有效。
     * 传感器断电后 DVP 总线高阻，不影响其他外设。
     */
    gpio_set_level(CAM_PIN_PWDN, 1);

    s_camera_suspended = true;

    ESP_LOGI(TAG,
             "camera suspended, PSRAM free=%u",
             (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    return ESP_OK;
}


esp_err_t camera_app_resume(void)
{
    if (!s_camera_suspended)
    {
        ESP_LOGW(TAG, "camera not suspended");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "resuming camera...");

    /*
     * 1. 硬件复位时序。
     *
     * 必须先拉低 PWDN 让传感器上电，
     * 再拉低 RESET 至少 1ms（OV5640 要求），
     * 然后拉高 RESET 等待传感器内部 PLL 锁定。
     */
    gpio_set_level(CAM_PIN_PWDN, 0);
    gpio_set_level(CAM_PIN_RESET, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(CAM_PIN_RESET, 1);
    vTaskDelay(pdMS_TO_TICKS(20));

    /*
     * 2. 重新初始化摄像头。
     *
     * esp_camera_init() 内部：
     * - 重新分配 DMA 缓冲区
     * - 初始化 SCCB (I2C)
     * - 探测传感器 + 写入 OV5640 默认寄存器表
     * - 配置帧格式 / 分辨率 / JPEG 质量
     * - 启动 cam_start()
     *
     * 使用保存的静态配置 s_camera_config（与初始启动相同）。
     */
    esp_err_t ret = esp_camera_init(&s_camera_config);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "camera reinit failed: 0x%x (%s)",
                 (unsigned int)ret,
                 esp_err_to_name(ret));
        return ESP_FAIL;
    }

    /*
     * 3. 跳过预热帧。
     *
     * OV5640 上电后前几帧曝光不稳定（过暗/过亮），
     * 直接用于检测会导致误检。
     * 在此处丢弃它们，避免检测任务收到垃圾帧。
     */
    for (int i = 0; i < 5; i++)
    {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb != NULL)
        {
            esp_camera_fb_return(fb);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    /*
     * 4. 恢复采集任务。
     *
     * 采集任务从挂起点继续执行，开始正常采集帧。
     */
    vTaskResume(s_camera_task_handle);

    s_camera_suspended = false;

    ESP_LOGI(TAG,
             "camera resumed, PSRAM free=%u",
             (unsigned int)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    return ESP_OK;
}


bool camera_app_is_suspended(void)
{
    return s_camera_suspended;
}


/* ========================== 摄像头采集任务 ========================== */

/**
 * @brief 摄像头采集任务
 *
 * @note
 * 本任务只负责采集帧并推入队列，不做任何图像处理。
 * 处理工作由消费者（行人检测任务）完成。
 *
 * 优先级 4（低于检测任务 5），确保检测任务有空闲 CPU 时间处理帧。
 *
 * 帧率控制：
 * - 无主动延时，采集速度由摄像头硬件和队列反压自然控制。
 * - 当队列满时，xQueueSend 阻塞，自然形成反压。
 */
static void camera_task(void *arg)
{
    camera_fb_t *fb = NULL;

    ESP_LOGI(TAG, "Camera task started");

    /*
     * 丢弃前几帧。
     *
     * OV5640 上电后前几帧可能曝光不正确（过暗/过亮），
     * 直接用于检测会导致误检。
     */
    for (int i = 0; i < 5; i++)
    {
        fb = esp_camera_fb_get();
        if (fb != NULL)
        {
            ESP_LOGI(TAG,
                     "skip warmup frame %d: %ux%u, %u bytes",
                     i + 1,
                     (unsigned int)fb->width,
                     (unsigned int)fb->height,
                     (unsigned int)fb->len);
            esp_camera_fb_return(fb);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    ESP_LOGI(TAG, "Camera warmup done, start streaming");

    while (1)
    {
        /*
         * 从摄像头获取一帧。
         *
         * esp_camera_fb_get() 内部：
         * 1. 等待 DMA 完成当前帧传输
         * 2. 返回帧缓冲池中最新的可用缓冲区
         * 3. 若无可用缓冲区且 fb_count 个缓冲都在使用中，阻塞等待
         */
        fb = esp_camera_fb_get();

        if (fb == NULL)
        {
            ESP_LOGW(TAG, "camera capture failed, retry in 100ms");
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        /*
         * 将帧指针推入队列。
         *
         * 若队列满（消费者处理慢），此处会阻塞，
         * 形成反压——摄像头不再采集新帧，直到消费者取走当前帧。
         *
         * 超时设置为 1000ms，防止死锁。
         */
        BaseType_t send_ret = xQueueSendToBack(s_frame_queue,
                                               &fb,
                                               pdMS_TO_TICKS(1000));

        if (send_ret != pdTRUE)
        {
            ESP_LOGW(TAG, "frame queue full, dropping frame");
            esp_camera_fb_return(fb);
        }
    }
}
