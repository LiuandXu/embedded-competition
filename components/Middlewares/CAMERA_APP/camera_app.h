#ifndef __CAMERA_APP_H__
#define __CAMERA_APP_H__

#include <stdint.h>
#include "esp_err.h"
#include "esp_camera.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ========================== OV5640 摄像头引脚定义 ==========================
 *
 * 🔵 最终版引脚映射 — camera_pins.md (2026-07-02)
 *
 * 设计目标：数据总线 D0-D7 全部集中在 ESP32 右侧，消除数据线交叉。
 * 所有引脚已避开队友外设占用 GPIO: 5,6,10,11,12,13,14,15,16,17
 *
 * 淘宝链接: https://e.tb.cn/h.ROFFghNqpTOuC0x?tk=buqIgV1eb1b
 * OV5640 500W像素自动对焦模组，18pin非标FFC排线。
 * 模块自带24MHz晶振，ESP32侧XCLK=NC。
 *
 * SCCB 端口：I2C_NUM_1（由 esp32-camera 驱动内部管理）
 *   SDA=GPIO39, SCL=GPIO38
 *
 * Strapping 引脚注意：
 *   GPIO3(HREF): JTAG strap，摄像头初始化前 PWDN 拉高→HREF 浮空，不干扰启动
 *   GPIO45(PCLK): VDD_SPI strap，同上
 */

/** @brief 摄像头掉电引脚（高电平有效） */
#define CAM_PIN_PWDN     GPIO_NUM_8

/** @brief 摄像头复位引脚（低电平有效） */
#define CAM_PIN_RESET    GPIO_NUM_4

/** @brief 摄像头外部时钟引脚（模组自带晶振，ESP32不提供） */
#define CAM_PIN_XCLK     GPIO_NUM_NC

/** @brief SCCB 数据引脚（I2C SDA） */
#define CAM_PIN_SIOD     GPIO_NUM_39

/** @brief SCCB 时钟引脚（I2C SCL） */
#define CAM_PIN_SIOC     GPIO_NUM_38

/** @brief 像素时钟（VDD_SPI Strapping 引脚） */
#define CAM_PIN_PCLK     GPIO_NUM_45

/** @brief 行同步（JTAG Strapping 引脚） */
#define CAM_PIN_HREF     GPIO_NUM_3

/** @brief 帧同步 */
#define CAM_PIN_VSYNC    GPIO_NUM_21

/** @brief 数据总线 D0-D7（从低位到高位，全部右侧排列） */
#define CAM_PIN_D0       GPIO_NUM_1
#define CAM_PIN_D1       GPIO_NUM_2
#define CAM_PIN_D2       GPIO_NUM_42
#define CAM_PIN_D3       GPIO_NUM_41
#define CAM_PIN_D4       GPIO_NUM_40
#define CAM_PIN_D5       GPIO_NUM_48
#define CAM_PIN_D6       GPIO_NUM_47
#define CAM_PIN_D7       GPIO_NUM_18

/* ========================== GPIO 冲突分析 ==========================
 *
 * 队友外设（Intelligence_QianSai/components/ 实际代码）:
 *   GPIO 0,5,6,10,11,12,13,14,15,16,17
 *
 * 摄像头引脚:
 *   GPIO 1,2,3,4,8,18,21,38,39,40,41,42,45,47,48
 *
 * 交集: ∅ (空集) — 零硬冲突！
 *
 * ┌────────┬──────────┬──────────────────────────┬──────┐
 * │ GPIO   │ 摄像头    │ 队友占用                  │ 冲突? │
 * ├────────┼──────────┼──────────────────────────┼──────┤
 * │ GPIO1  │ D0       │ —                        │ ✅   │
 * │ GPIO2  │ D1       │ —                        │ ✅   │
 * │ GPIO42 │ D2       │ —                        │ ✅   │
 * │ GPIO41 │ D3       │ —                        │ ✅   │
 * │ GPIO40 │ D4       │ —                        │ ✅   │
 * │ GPIO48 │ D5       │ —                        │ ✅   │
 * │ GPIO47 │ D6       │ —                        │ ✅   │
 * │ GPIO18 │ D7       │ —                        │ ✅   │
 * │ GPIO45 │ PCLK     │ —                        │ ✅   │
 * │ GPIO3  │ HREF     │ —                        │ ✅   │
 * │ GPIO21 │ VSYNC    │ —                        │ ✅   │
 * │ GPIO4  │ RESET    │ I2C1 SCL (未初始化,BSP)   │ △   │
 * │ GPIO8  │ PWDN     │ —                        │ ✅   │
 * │ GPIO39 │ SIOD     │ —                        │ ✅   │
 * │ GPIO38 │ SIOC     │ —                        │ ✅   │
 * └────────┴──────────┴──────────────────────────┴──────┘
 *
 * △ 唯一注意点：
 *   GPIO4(RESET) 在 BSP/iic.h 中定义为 I2C1_SCL，
 *   但 iic_init(I2C_NUM_1) 从未被任何中间件调用，
 *   因此摄像头 RESET 可安全使用 GPIO4。
 *
 * 结论：队友无需修改任何外设引脚，直接编译联调。
 */

/* ========================== 摄像头配置参数 ========================== */

/** @brief 外部时钟频率，20MHz */
#define CAM_XCLK_FREQ_HZ       20000000

/** @brief 图像格式：JPEG */
#define CAM_PIXEL_FORMAT       PIXFORMAT_JPEG

/** @brief 图像分辨率：QVGA (320x240) */
#define CAM_FRAME_SIZE         FRAMESIZE_QVGA

/**
 * @brief JPEG 压缩质量
 *
 * 范围 0-63，值越小质量越高。
 * 12 在保证检测精度的同时控制帧大小。
 */
#define CAM_JPEG_QUALITY       12

/**
 * @brief 帧缓冲数量
 *
 * 2 个帧缓冲实现双缓冲：
 * 摄像头硬件 DMA 写入一个，CPU 读取另一个。
 */
#define CAM_FB_COUNT           2

/**
 * @brief 帧缓冲抓取模式
 *
 * CAMERA_GRAB_WHEN_EMPTY：仅当缓冲为空时才抓取新帧。
 * 这提供了自然反压——如果 CPU 还没处理完上一帧，
 * 摄像头不会覆盖它。适合检测管道场景。
 *
 * 注意：这是 classroom_core v5.6 验证过的配置。
 */
#define CAM_GRAB_MODE          CAMERA_GRAB_WHEN_EMPTY

/* ========================== 任务配置 ========================== */

/** @brief 摄像头采集任务堆栈大小 */
#define CAMERA_TASK_STACK_SIZE   4096

/** @brief 摄像头采集任务优先级（低于检测任务） */
#define CAMERA_TASK_PRIORITY     4

/* ========================== 队列配置 ========================== */

/**
 * @brief 帧缓冲队列长度
 *
 * 匹配 CAM_FB_COUNT=2 的双缓冲设计。
 * 队列满时摄像头任务阻塞，等待检测任务取走帧。
 */
#define CAMERA_FRAME_QUEUE_LEN   2

/* ========================== API ========================== */

/**
 * @brief 启动摄像头模块
 *
 * @details
 * 内部完成：
 * 1. 检查 PSRAM 可用性
 * 2. 初始化 OV5640 摄像头（DVP 接口 + SCCB via I2C_NUM_1）
 * 3. 创建摄像头采集任务
 * 4. 创建帧缓冲队列
 *
 * @note
 * 摄像头采集任务会持续运行，将帧推入队列。
 * 消费者（行人检测模块）通过 camera_app_receive_frame() 获取帧。
 *
 * @return
 *      - ESP_OK 成功
 *      - ESP_ERR_NOT_FOUND PSRAM 不可用
 *      - 其他值 初始化失败
 */
esp_err_t camera_app_start(void);

/**
 * @brief 从队列接收一帧图像
 *
 * @param fb 输出参数，指向帧缓冲区的指针
 * @param timeout_ms 等待超时，单位毫秒
 *
 * @return
 *      - ESP_OK 接收到帧
 *      - ESP_ERR_TIMEOUT 等待超时
 *      - ESP_ERR_INVALID_ARG 参数无效
 */
esp_err_t camera_app_receive_frame(camera_fb_t **fb, uint32_t timeout_ms);

/**
 * @brief 释放帧缓冲，归还给摄像头驱动
 *
 * @param fb 帧缓冲区指针
 *
 * @note
 * 消费者必须在处理完帧后调用此函数，
 * 否则帧缓冲池耗尽将导致摄像头停止采集。
 */
void camera_app_return_frame(camera_fb_t *fb);

/**
 * @brief 获取当前剩余 PSRAM 大小
 *
 * @return 可用 PSRAM 字节数，如果 PSRAM 不可用则返回 0
 */
size_t camera_app_get_free_psram(void);

/**
 * @brief 挂起摄像头采集并关闭传感器电源（省电模式）
 *
 * @details
 * 内部流程：
 * 1. 挂起摄像头采集任务（vTaskSuspend）
 * 2. 调用 esp_camera_deinit() 释放 DMA 缓冲区、关闭中断、释放 PSRAM
 * 3. 拉高 PWDN 引脚切断 OV5640 传感器电源
 *
 * 调用后摄像头停止工作，需调用 camera_app_resume() 恢复。
 *
 * @note
 * 可反复调用 suspend/resume，esp32-camera 测试代码已验证 deinit→init 循环可用。
 * 若摄像头已挂起，重复调用无副作用。
 *
 * @return
 *      - ESP_OK 挂起成功
 *      - ESP_ERR_INVALID_STATE 摄像头未初始化
 */
esp_err_t camera_app_suspend(void);

/**
 * @brief 恢复摄像头采集（从省电模式唤醒）
 *
 * @details
 * 内部流程：
 * 1. 拉低 PWDN → 硬件复位脉冲（20ms）→ 传感器上电
 * 2. 调用 esp_camera_init() 重新初始化 DVP 接口、DMA、SCCB、传感器寄存器
 * 3. 跳过 5 帧 warmup（让传感器曝光稳定）
 * 4. 恢复摄像头采集任务（vTaskResume）
 *
 * 初始化耗时约 2-3 秒（含传感器 PLL 锁定和寄存器配置）。
 *
 * @return
 *      - ESP_OK 恢复成功
 *      - ESP_FAIL 摄像头重新初始化失败
 */
esp_err_t camera_app_resume(void);

/**
 * @brief 查询摄像头是否处于挂起状态
 *
 * @return true 已挂起，false 正常运行
 */
bool camera_app_is_suspended(void);

#ifdef __cplusplus
}
#endif

#endif /* __CAMERA_APP_H__ */
