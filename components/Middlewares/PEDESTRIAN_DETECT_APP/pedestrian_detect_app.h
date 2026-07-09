#ifndef __PEDESTRIAN_DETECT_APP_H__
#define __PEDESTRIAN_DETECT_APP_H__

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========================== 检测配置参数 ========================== */

/**
 * @brief 行人检测任务堆栈大小
 *
 * ESP-DL 推理在栈上进行部分计算，需要较大的栈空间。
 */
#define PED_DETECT_TASK_STACK_SIZE   8192

/**
 * @brief 行人检测任务优先级
 *
 * 优先级 5，与 SHT30 同级。
 * 高于摄像头采集任务（优先级 4），低于红外空调任务（优先级 6）。
 *
 * 这样安排可以：
 * 1. 优先处理已采集的帧（检测 > 采集）
 * 2. 不阻塞红外空调控制（空调 > 检测）
 * 3. 不阻塞语音控制（语音 7 > 一切）
 */
#define PED_DETECT_TASK_PRIORITY     5

/**
 * @brief 队列等待帧的超时时间，毫秒
 *
 * 若超时仍未收到帧，检测任务继续循环（打印警告）。
 */
#define PED_DETECT_FRAME_TIMEOUT_MS  2000

/**
 * @brief 检测间隔，毫秒
 *
 * 连续检测模式下的最小间隔。
 * 0 = 最小延迟 10ms（保证 IDLE 任务不被饿死以避免 TWDT 触发）。
 * 如需降低 CPU 占用，可设置为 500-1000ms。
 *
 * 注意：值越大 TWDT 越安全但检测频率越低。
 */
#define PED_DETECT_INTERVAL_MS       0

/**
 * @brief 默认置信度阈值
 *
 * 微调模型 mAP50=0.613，实测单人 score 在 0.71~0.77 之间。
 * 0.70 太高导致每帧在阈值边界振荡（检测→丢失→检测）。
 * 降到 0.55 留出余量，配合时序滤波消除闪烁。
 */
#define PED_DETECT_DEFAULT_SCORE_THR 0.55f

/**
 * @brief 时序滤波器 — 开阈值（帧数）
 *
 * 连续检测到人的帧数达到此值时，才向空调/屏幕报告"有人"。
 * 作用：过滤偶发的单帧误检，要求确认 N 帧后才输出。
 */
#define PED_DETECT_TEMPORAL_ON_FRAMES   2

/**
 * @brief 时序滤波器 — 关阈值（帧数）
 *
 * 连续未检测到人的帧数达到此值时，才向空调/屏幕报告"无人"。
 * 作用：避免人短暂转身/遮挡时空调立刻关闭。
 */
#define PED_DETECT_TEMPORAL_OFF_FRAMES  5

/* ========================== 测试桩配置 ========================== */

/**
 * @brief 启用测试数据桩
 *
 * 定义后，摄像头和模型推理被跳过，改用预设的循环测试数据。
 * 测试数据每 10 秒切换一次场景（共 4 场景，40 秒一循环）：
 *   A: 3人分在区域1,2,3  → zones=[0,1,1,1]  AC=L2
 *   B: 2人同在区域1      → zones=[0,2,0,0]  AC=L1
 *   C: 2人在区域2        → zones=[0,0,2,0]  AC=L1 (总人数不变,验证灯光跟随)
 *   D: 无人              → zones=[0,0,0,0]  AC=OFF
 *
 * 生产环境注释掉此行即可恢复真实检测。
 */
// #define PED_DETECT_TEST_MODE  /* 生产环境：注释掉以启用真实摄像头检测 */

/**
 * @brief 测试场景切换间隔，秒
 */
#define PED_DETECT_TEST_CYCLE_S  10

/**
 * @brief 四区域分界线（可动态调整）
 *
 * 摄像头画面为 QVGA 320×240，横轴 X（宽320）、纵轴 Y（高240）。
 * 画面被 X 分界线和 Y 分界线均分为四象限：
 *
 *   左后 (zone 0)  │  右后 (zone 1)
 *   ───────────────┼───────────────  ← Y 分界线（上半/下半）
 *   左前 (zone 2)  │  右前 (zone 3)
 *        ↑ X 分界线（左半/右半）
 *
 * 默认值：X=160（左右均分），Y=120（上下均分）。
 */
#define PED_DETECT_ZONE_SPLIT_X_DEFAULT   160
#define PED_DETECT_ZONE_SPLIT_Y_DEFAULT   120

/* ========================== 检测结果结构体 ========================== */

/**
 * @brief 单次检测结果
 */
typedef struct
{
    /** @brief 检测到的行人数量 */
    int people_count;

    /** @brief 四区域人数 {左后, 右后, 左前, 右前} */
    int zone_people[4];

    /** @brief 最高置信度（百分比，0.0 ~ 1.0） */
    float max_score;

    /** @brief 推理耗时，单位毫秒 */
    uint32_t inference_time_ms;

    /** @brief 帧序号（从 1 开始递增） */
    uint32_t frame_id;
} ped_detect_result_t;

/* ========================== API ========================== */

/**
 * @brief 启动行人检测模块
 *
 * @details
 * 内部完成：
 * 1. 加载 PICO_S8_V1 行人检测模型（从 Flash 或 SD 卡）
 * 2. 初始化 ESP-DL 推理引擎
 * 3. 创建行人检测任务
 * 4. 检测结果自动发送给红外空调控制模块和串口屏
 *
 * @note
 * 必须在 camera_app_start() 之后调用。
 * 检测任务通过 camera_app_receive_frame() 从摄像头模块获取帧。
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_FAIL 模型加载或任务创建失败
 *      - ESP_ERR_INVALID_STATE 摄像头模块未启动
 */
esp_err_t pedestrian_detect_app_start(void);

/**
 * @brief 获取最近一次检测结果
 *
 * @param result 输出参数，指向结果结构体
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_ARG 参数无效
 *      - ESP_ERR_INVALID_STATE 尚无检测结果
 */
esp_err_t pedestrian_detect_get_last_result(ped_detect_result_t *result);

/**
 * @brief 获取最近一次检测的人数
 *
 * @return 人数，若无结果则返回 -1
 */
int pedestrian_detect_get_last_count(void);

/**
 * @brief 设置检测置信度阈值
 *
 * @param score_thr 置信度阈值，范围 0.0 ~ 1.0
 *                  默认 0.7，越低检出越多（可能误检增加）
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_ARG 值无效
 */
esp_err_t pedestrian_detect_set_score_threshold(float score_thr);

/**
 * @brief 设置 NMS 阈值
 *
 * @param nms_thr NMS IoU 阈值，范围 0.0 ~ 1.0
 *                默认 0.5，越高保留越多重叠框
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_ARG 值无效
 */
esp_err_t pedestrian_detect_set_nms_threshold(float nms_thr);

/**
 * @brief 挂起行人检测任务（省电模式）
 *
 * @details
 * 挂起检测任务（vTaskSuspend），停止推理和帧处理。
 * 摄像头应在本函数之前或之后挂起（由省电模块统一协调）。
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_STATE 任务尚未创建
 */
esp_err_t pedestrian_detect_app_suspend(void);

/**
 * @brief 恢复行人检测任务（从省电模式唤醒）
 *
 * @details
 * 重置时序滤波器的所有内部状态（清零计数器），
 * 然后恢复检测任务（vTaskResume）。
 *
 * 时序滤波器重置确保唤醒后从干净状态开始检测，
 * 不会继承休眠前的滤波累积值。
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_STATE 任务尚未创建
 */
esp_err_t pedestrian_detect_app_resume(void);

/**
 * @brief 查询检测任务是否处于挂起状态
 *
 * @return true 已挂起，false 正常运行
 */
bool pedestrian_detect_app_is_suspended(void);

/**
 * @brief 获取最近一次四区域人数统计
 *
 * @param zone_people 输出参数，长度为 4 的数组
 *                    {左后, 右后, 左前, 右前}
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_INVALID_ARG 参数无效
 *      - ESP_ERR_INVALID_STATE 尚无检测结果
 */
esp_err_t pedestrian_detect_get_zone_people(int zone_people[4]);

/**
 * @brief 动态调整四区域分界线
 *
 * @param split_x X 轴分界线（0 ~ 320），默认 160
 * @param split_y Y 轴分界线（0 ~ 240），默认 120
 *
 * @note
 * 可在运行时通过串口/UART 调试命令调用此接口调整分区。
 * 该调用线程安全（仅修改静态变量，原子写入）。
 */
void pedestrian_detect_set_zone_splits(int split_x, int split_y);

/**
 * @brief 强制下一帧检测结果触发控制更新
 *
 * @details
 * 当语音 0x08 "开启自动模式" 或省电唤醒恢复 AUTO 时调用。
 * 设置内部标志位，使 process_detection_results 在下一帧
 * 强制 treated as changed=true，立即应用当前检测状态到
 * 空调和灯光控制。
 */
void pedestrian_detect_force_update(void);

#ifdef __cplusplus
}
#endif

#endif /* __PEDESTRIAN_DETECT_APP_H__ */
