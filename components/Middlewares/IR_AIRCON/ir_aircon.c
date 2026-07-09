#include "ir_aircon.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>

#include "esp_log.h"
#include "esp_timer.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

#include "uart.h"
#include "shared_uart1_bus.h"
#include "tjc_screen.h"

static const char *TAG = "IR_AIRCON";


#define IR_AIRCON_CMD_HEAD              0xE3
#define IR_AIRCON_CMD_LEN               2

#define IR_AIRCON_QUEUE_LEN             8
#define IR_AIRCON_TASK_STACK_SIZE       4096
#define IR_AIRCON_TASK_PRIORITY         6

#define IR_AIRCON_UART_LOCK_TIMEOUT_MS  1000
#define IR_AIRCON_TX_DONE_TIMEOUT_MS    100
#define IR_AIRCON_SEND_INTERVAL_MS      100

/**
 * @brief 自动控制红外发送最小间隔，毫秒
 *
 * 人数自动控制导致的红外发送间隔不得低于此值。
 * 防止检测抖动（有人/无人交替）时空调指令频繁切换闪烁。
 *
 * 语音命令不受此限制，以保证语音控制的即时响应。
 */
#define IR_AIRCON_AUTO_SEND_MIN_INTERVAL_MS  5000


typedef enum
{
    IR_AIRCON_REQ_FROM_PEOPLE = 0,
    IR_AIRCON_REQ_FROM_STRING,
    IR_AIRCON_REQ_FROM_VOICE,
} ir_aircon_req_source_t;


typedef struct
{
    ir_aircon_req_source_t source;
    ir_aircon_level_t level;
    int people_count;
    char raw_str[32];
} ir_aircon_req_t;


static QueueHandle_t s_ir_aircon_queue = NULL;
static TaskHandle_t s_ir_aircon_task_handle = NULL;

/**
 * @brief 当前红外空调控制模式
 *
 * 默认自动控制。
 */
static volatile ir_aircon_control_mode_t s_control_mode =
    IR_AIRCON_CTRL_MODE_AUTO;  /* 默认自动控制，语音命令后切手动，0x08 恢复自动 */

/**
 * @brief 最近一次人数值
 *
 * 用于从语音模式恢复自动模式时，立即按照最近人数执行一次自动控制。
 */
static volatile int s_last_people_count = 0;


static void ir_aircon_task(void *arg);
static esp_err_t ir_aircon_send_level(ir_aircon_level_t level);
static esp_err_t ir_aircon_send_raw_cmd(uint8_t cmd);
static ir_aircon_level_t ir_aircon_level_from_people(int people_count);
static esp_err_t ir_aircon_level_from_string(const char *str,
                                             ir_aircon_level_t *level);
static void ir_aircon_str_to_lower(char *dst,
                                   size_t dst_size,
                                   const char *src);
static bool ir_aircon_is_auto_string(const char *str);
static esp_err_t ir_aircon_queue_request(const ir_aircon_req_t *req,
                                         bool send_to_front);


esp_err_t ir_aircon_start(void)
{
    esp_err_t ret;

    ret = shared_uart1_bus_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG,
                 "shared UART1 init failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    if (s_ir_aircon_queue == NULL)
    {
        s_ir_aircon_queue = xQueueCreate(IR_AIRCON_QUEUE_LEN,
                                         sizeof(ir_aircon_req_t));

        if (s_ir_aircon_queue == NULL)
        {
            ESP_LOGE(TAG, "create IR aircon queue failed");
            return ESP_ERR_NO_MEM;
        }
    }

    if (s_ir_aircon_task_handle == NULL)
    {
        BaseType_t task_ret = xTaskCreate(ir_aircon_task,
                                          "ir_aircon_task",
                                          IR_AIRCON_TASK_STACK_SIZE,
                                          NULL,
                                          IR_AIRCON_TASK_PRIORITY,
                                          &s_ir_aircon_task_handle);

        if (task_ret != pdPASS)
        {
            ESP_LOGE(TAG, "create IR aircon task failed");
            return ESP_FAIL;
        }
    }

    ESP_LOGI(TAG, "IR aircon module started");

    return ESP_OK;
}


esp_err_t ir_aircon_set_control_mode(ir_aircon_control_mode_t mode)
{
    if (mode != IR_AIRCON_CTRL_MODE_AUTO &&
        mode != IR_AIRCON_CTRL_MODE_VOICE)
    {
        return ESP_ERR_INVALID_ARG;
    }

    s_control_mode = mode;

    ESP_LOGI(TAG,
             "IR aircon control mode changed to: %s",
             mode == IR_AIRCON_CTRL_MODE_AUTO ? "AUTO" : "VOICE");

    return ESP_OK;
}


ir_aircon_control_mode_t ir_aircon_get_control_mode(void)
{
    return s_control_mode;
}


esp_err_t ir_aircon_enable_auto_control(void)
{
    /*
     * 收到 ASRPRO 0x08 "开启自动模式" 后调用。
     *
     * 仅切换控制模式为 AUTO，保留当前空调和灯光状态不变。
     * 实际的自动控制由下一次检测结果（process_detection_results）
     * 触发，不在此处立即发送红外指令。
     *
     * 这样设计是为了：
     * 1. 保留语音设置的当前空调档位/灯光状态
     * 2. 避免基于过时的 s_last_people_count 误发指令
     * 3. 等摄像头真实检测到人后再自动调节
     */
    ir_aircon_set_control_mode(IR_AIRCON_CTRL_MODE_AUTO);

    ESP_LOGI(TAG,
             "auto control mode enabled, waiting for detection data "
             "(last_people=%d, preserved)",
             s_last_people_count);

    return ESP_OK;
}


esp_err_t ir_aircon_control_by_people(int people_count)
{
    if (s_ir_aircon_queue == NULL)
    {
        ESP_LOGE(TAG, "IR aircon queue not created");
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * 无论当前是不是自动模式，都保存最新人数。
     * 这样从语音模式恢复自动模式时，可以立即按最新人数控制。
     */
    s_last_people_count = people_count;

    /*
     * 如果当前是语音控制模式，忽略人数自动控制。
     */
    if (ir_aircon_get_control_mode() != IR_AIRCON_CTRL_MODE_AUTO)
    {
        ESP_LOGI(TAG,
                 "people request ignored in VOICE mode, people=%d",
                 people_count);
        return ESP_OK;
    }

    ir_aircon_req_t req = {0};

    req.source = IR_AIRCON_REQ_FROM_PEOPLE;
    req.people_count = people_count;
    req.level = ir_aircon_level_from_people(people_count);

    ESP_LOGI(TAG,
             "people request queued, people=%d, level=%d",
             people_count,
             req.level);

    return ir_aircon_queue_request(&req, false);
}


esp_err_t ir_aircon_control_by_string(const char *control_str)
{
    if (control_str == NULL || control_str[0] == '\0')
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_ir_aircon_queue == NULL)
    {
        ESP_LOGE(TAG, "IR aircon queue not created");
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * 字符串中如果传入 auto / 自动，则恢复自动模式。
     */
    if (ir_aircon_is_auto_string(control_str))
    {
        return ir_aircon_enable_auto_control();
    }

    ir_aircon_level_t level;

    esp_err_t ret = ir_aircon_level_from_string(control_str, &level);
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "invalid IR control string: %s", control_str);
        return ret;
    }

    /*
     * 主动字符串控制视为语音/人工控制。
     * 进入 VOICE 模式，后续人数自动控制不会覆盖。
     */
    ir_aircon_set_control_mode(IR_AIRCON_CTRL_MODE_VOICE);

    ir_aircon_req_t req = {0};

    req.source = IR_AIRCON_REQ_FROM_STRING;
    req.level = level;
    req.people_count = -1;
    snprintf(req.raw_str, sizeof(req.raw_str), "%s", control_str);

    ESP_LOGI(TAG,
             "string request queued, str=%s, level=%d",
             control_str,
             level);

    return ir_aircon_queue_request(&req, true);
}


esp_err_t ir_aircon_control_by_voice_code(uint8_t voice_code)
{
    if (s_ir_aircon_queue == NULL)
    {
        ESP_LOGE(TAG, "IR aircon queue not created");
        return ESP_ERR_INVALID_STATE;
    }

    ir_aircon_level_t level;

    /*
     * ASRPRO 语音命令 → 空调档位映射（2026-07-06 修正）
     *
     * ASRPRO 实际配置（来自淘晶驰上位机）：
     *   ID 1 "打开空调" → I2C 0x01 → E3 01（默认1档开机）
     *   ID 2 "一档"     → I2C 0x02 → E3 01
     *   ID 3 "二档"     → I2C 0x03 → E3 02
     *   ID 4 "三档"     → I2C 0x04 → E3 03
     *   ID 5 "关闭空调" → I2C 0x05 → E3 05
     *
     * 注意：ID 1 "打开空调" 和 ID 2 "一档" 都发送 E3 01。
     * 因为 E3 协议不支持"按上次设置开机"，统一以1档作为默认开机档位。
     */
    switch (voice_code)
    {
        case 0x01:  /* "打开空调" → 默认1档开机 */
        case 0x02:  /* "一档" */
            level = IR_AIRCON_LEVEL_1;
            break;

        case 0x03:  /* "二档" */
            level = IR_AIRCON_LEVEL_2;
            break;

        case 0x04:  /* "三档" */
            level = IR_AIRCON_LEVEL_3;
            break;

        case 0x05:  /* "关闭空调" */
            level = IR_AIRCON_LEVEL_OFF;
            break;

        default:
            return ESP_ERR_INVALID_ARG;
    }

    /*
     * 语音控制空调后，进入语音控制模式。
     * 后续人数自动控制会被忽略，直到收到 0x08 "开启自动模式"。
     */
    ir_aircon_set_control_mode(IR_AIRCON_CTRL_MODE_VOICE);

    ir_aircon_req_t req = {0};

    req.source = IR_AIRCON_REQ_FROM_VOICE;
    req.level = level;
    req.people_count = -1;
    snprintf(req.raw_str, sizeof(req.raw_str), "voice_code=0x%02X", voice_code);

    ESP_LOGI(TAG,
             "voice aircon request queued, code=0x%02X, level=%d",
             voice_code,
             level);

    return ir_aircon_queue_request(&req, true);
}


esp_err_t ir_aircon_control_request(int people_count, const char *control_str)
{
    if (control_str != NULL && control_str[0] != '\0')
    {
        return ir_aircon_control_by_string(control_str);
    }

    return ir_aircon_control_by_people(people_count);
}


static esp_err_t ir_aircon_queue_request(const ir_aircon_req_t *req,
                                         bool send_to_front)
{
    if (req == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_ir_aircon_queue == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    BaseType_t ret;

    if (send_to_front)
    {
        ret = xQueueSendToFront(s_ir_aircon_queue,
                                req,
                                pdMS_TO_TICKS(20));
    }
    else
    {
        ret = xQueueSendToBack(s_ir_aircon_queue,
                               req,
                               pdMS_TO_TICKS(20));
    }

    if (ret != pdTRUE)
    {
        ESP_LOGW(TAG, "IR aircon queue full, request dropped");
        return ESP_ERR_TIMEOUT;
    }

    return ESP_OK;
}


static void ir_aircon_task(void *arg)
{
    ir_aircon_req_t req;

    ESP_LOGI(TAG, "IR aircon task started");

    while (1)
    {
        if (xQueueReceive(s_ir_aircon_queue,
                          &req,
                          portMAX_DELAY) == pdTRUE)
        {
            ir_aircon_control_mode_t mode = ir_aircon_get_control_mode();

            /*
             * 防止旧的自动请求在语音模式下被执行。
             */
            if (req.source == IR_AIRCON_REQ_FROM_PEOPLE &&
                mode != IR_AIRCON_CTRL_MODE_AUTO)
            {
                ESP_LOGI(TAG, "skip stale people request in VOICE mode");
                continue;
            }

            /*
             * 防止旧的语音请求在恢复自动模式后被执行。
             */
            if ((req.source == IR_AIRCON_REQ_FROM_STRING ||
                 req.source == IR_AIRCON_REQ_FROM_VOICE) &&
                mode != IR_AIRCON_CTRL_MODE_VOICE)
            {
                ESP_LOGI(TAG, "skip stale voice/string request in AUTO mode");
                continue;
            }

            /*
             * 自动控制红外发送频率限制。
             *
             * 人数自动控制（PEOPLE 来源）的发送间隔不得低于
             * IR_AIRCON_AUTO_SEND_MIN_INTERVAL_MS（默认 5 秒）。
             * 防止检测抖动导致空调指令频繁切换闪烁。
             *
             * 语音/字符串命令（VOICE/STRING 来源）不受此限制，
             * 保证语音控制的即时响应。
             */
            if (req.source == IR_AIRCON_REQ_FROM_PEOPLE)
            {
                static int64_t s_last_auto_send_time_us = 0;

                int64_t now = esp_timer_get_time();
                if (s_last_auto_send_time_us > 0)
                {
                    int64_t elapsed_ms =
                        (now - s_last_auto_send_time_us) / 1000;

                    if (elapsed_ms < IR_AIRCON_AUTO_SEND_MIN_INTERVAL_MS)
                    {
                        ESP_LOGI(TAG,
                                 "auto IR rate limited, "
                                 "elapsed=%lldms < %dms, skip",
                                 elapsed_ms,
                                 IR_AIRCON_AUTO_SEND_MIN_INTERVAL_MS);
                        continue;
                    }
                }
                s_last_auto_send_time_us = now;
            }

            ESP_LOGI(TAG,
                     "process IR request, source=%d, level=%d",
                     req.source,
                     req.level);

            esp_err_t ret = ir_aircon_send_level(req.level);

if (ret != ESP_OK)
{
    ESP_LOGW(TAG,
             "send IR aircon command failed: %s",
             esp_err_to_name(ret));
}
else
{
    /*
     * 红外命令发送成功后更新串口屏 t2。
     *
     * t2 显示：
     * AC:OFF / AC:L1 / AC:L2 / AC:L3 / AC:L4
     */
    esp_err_t screen_ret = tjc_screen_update_aircon_level((uint8_t)req.level);
    if (screen_ret != ESP_OK)
    {
        ESP_LOGW(TAG,
                 "update aircon state to screen failed: %s",
                 esp_err_to_name(screen_ret));
    }
}
            vTaskDelay(pdMS_TO_TICKS(IR_AIRCON_SEND_INTERVAL_MS));
        }
    }
}


static esp_err_t ir_aircon_send_level(ir_aircon_level_t level)
{
    uint8_t cmd = 0x00;

    switch (level)
    {
        case IR_AIRCON_LEVEL_1:
            cmd = 0x01;
            break;

        case IR_AIRCON_LEVEL_2:
            cmd = 0x02;
            break;

        case IR_AIRCON_LEVEL_3:
            cmd = 0x03;
            break;

        case IR_AIRCON_LEVEL_4:
            cmd = 0x04;
            break;

        case IR_AIRCON_LEVEL_OFF:
            cmd = 0x05;
            break;

        default:
            return ESP_ERR_INVALID_ARG;
    }

    return ir_aircon_send_raw_cmd(cmd);
}


/**
 * @brief 最近一次实际发送的红外命令字节
 *
 * 用于去重：同一命令连续发送时跳过，
 * 减少 UART1 争用和对 SHT30 数据的误删。
 */
static uint8_t s_last_sent_cmd = 0xFF;

/**
 * @brief 最近一次发送的空调档位
 *
 * 供 IOT_APP 等模块读取当前空调状态上报云端。
 */
static volatile ir_aircon_level_t s_current_level = IR_AIRCON_LEVEL_OFF;


static esp_err_t ir_aircon_send_raw_cmd(uint8_t cmd)
{
    /*
     * 去重：与上一次发送的命令相同时跳过。
     *
     * 优势：
     * 1. 减少 UART1 锁争用（每秒可减少数十次锁竞争）；
     * 2. 减少 uart_user_flush_input() 调用次数，
     *    避免误删 SHT30 自动上报数据；
     * 3. 降低红外模块的指令处理负担。
     *
     * 注意：上电后第一次 s_last_sent_cmd=0xFF，
     * 确保第一条命令一定会发送。
     */
    if (cmd == s_last_sent_cmd)
    {
        return ESP_OK;
    }

    uint8_t frame[IR_AIRCON_CMD_LEN] = {
        IR_AIRCON_CMD_HEAD,
        cmd,
    };

    esp_err_t ret = shared_uart1_bus_lock(
        pdMS_TO_TICKS(IR_AIRCON_UART_LOCK_TIMEOUT_MS));

    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "get UART1 bus lock timeout");
        return ret;
    }

    uart_user_flush_input(shared_uart1_bus_get_uart_num());

    int send_len = uart_user_send_data(shared_uart1_bus_get_uart_num(),
                                       frame,
                                       sizeof(frame));

    if (send_len != sizeof(frame))
    {
        shared_uart1_bus_unlock();

        ESP_LOGE(TAG,
                 "send IR frame failed, send_len=%d",
                 send_len);

        return ESP_FAIL;
    }

    ret = uart_user_wait_tx_done(shared_uart1_bus_get_uart_num(),
                                 IR_AIRCON_TX_DONE_TIMEOUT_MS);

    shared_uart1_bus_unlock();

    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG,
                 "wait IR tx done failed: %s",
                 esp_err_to_name(ret));
        return ret;
    }

    /*
     * 发送成功后才记录，防止发送失败时也被去重跳过。
     */
    s_last_sent_cmd = cmd;

    /*
     * 同时更新当前档位，供 IOT_APP 等模块读取。
     */
    switch (cmd)
    {
        case 0x01: s_current_level = IR_AIRCON_LEVEL_1;   break;
        case 0x02: s_current_level = IR_AIRCON_LEVEL_2;   break;
        case 0x03: s_current_level = IR_AIRCON_LEVEL_3;   break;
        case 0x04: s_current_level = IR_AIRCON_LEVEL_4;   break;
        case 0x05: s_current_level = IR_AIRCON_LEVEL_OFF; break;
        default:   break;
    }

    ESP_LOGI(TAG,
             "IR command sent: %02X %02X",
             IR_AIRCON_CMD_HEAD,
             cmd);

    return ESP_OK;
}


static ir_aircon_level_t ir_aircon_level_from_people(int people_count)
{
    if (people_count <= 0)
    {
        return IR_AIRCON_LEVEL_OFF;
    }

    if (people_count <= 10)
    {
        return IR_AIRCON_LEVEL_1;
    }

    if (people_count <= 20)
    {
        return IR_AIRCON_LEVEL_2;
    }

    if (people_count <= 30)
    {
        return IR_AIRCON_LEVEL_3;
    }

    return IR_AIRCON_LEVEL_4;
}


static esp_err_t ir_aircon_level_from_string(const char *str,
                                             ir_aircon_level_t *level)
{
    if (str == NULL || level == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    char lower[32] = {0};

    ir_aircon_str_to_lower(lower, sizeof(lower), str);

    if (strcmp(lower, "off") == 0 ||
        strcmp(lower, "close") == 0 ||
        strcmp(lower, "shutdown") == 0 ||
        strcmp(lower, "stop") == 0 ||
        strcmp(lower, "05") == 0 ||
        strcmp(str, "关闭") == 0 ||
        strcmp(str, "关闭空调") == 0)
    {
        *level = IR_AIRCON_LEVEL_OFF;
        return ESP_OK;
    }

    if (strcmp(lower, "level1") == 0 ||
        strcmp(lower, "level_1") == 0 ||
        strcmp(lower, "1") == 0 ||
        strcmp(lower, "01") == 0 ||
        strcmp(str, "开启空调") == 0 ||
        strcmp(str, "一档") == 0 ||
        strcmp(str, "1档") == 0)
    {
        *level = IR_AIRCON_LEVEL_1;
        return ESP_OK;
    }

    if (strcmp(lower, "level2") == 0 ||
        strcmp(lower, "level_2") == 0 ||
        strcmp(lower, "2") == 0 ||
        strcmp(lower, "02") == 0 ||
        strcmp(str, "二档") == 0 ||
        strcmp(str, "2档") == 0)
    {
        *level = IR_AIRCON_LEVEL_2;
        return ESP_OK;
    }

    if (strcmp(lower, "level3") == 0 ||
        strcmp(lower, "level_3") == 0 ||
        strcmp(lower, "3") == 0 ||
        strcmp(lower, "03") == 0 ||
        strcmp(str, "三档") == 0 ||
        strcmp(str, "3档") == 0)
    {
        *level = IR_AIRCON_LEVEL_3;
        return ESP_OK;
    }

    if (strcmp(lower, "level4") == 0 ||
        strcmp(lower, "level_4") == 0 ||
        strcmp(lower, "4") == 0 ||
        strcmp(lower, "04") == 0 ||
        strcmp(str, "四档") == 0 ||
        strcmp(str, "4档") == 0)
    {
        *level = IR_AIRCON_LEVEL_4;
        return ESP_OK;
    }

    return ESP_ERR_INVALID_ARG;
}


static bool ir_aircon_is_auto_string(const char *str)
{
    if (str == NULL)
    {
        return false;
    }

    char lower[32] = {0};

    ir_aircon_str_to_lower(lower, sizeof(lower), str);

    if (strcmp(lower, "auto") == 0 ||
        strcmp(lower, "automatic") == 0 ||
        strcmp(str, "自动") == 0 ||
        strcmp(str, "自动模式") == 0 ||
        strcmp(str, "恢复自动") == 0)
    {
        return true;
    }

    return false;
}


static void ir_aircon_str_to_lower(char *dst,
                                   size_t dst_size,
                                   const char *src)
{
    if (dst == NULL || src == NULL || dst_size == 0)
    {
        return;
    }

    size_t i = 0;

    for (; i < dst_size - 1 && src[i] != '\0'; i++)
    {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }

    dst[i] = '\0';
}

ir_aircon_level_t ir_aircon_get_current_level(void)
{
    return s_current_level;
}