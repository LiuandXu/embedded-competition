#ifndef _GPTIM_H_
#define _GPTIM_H_
#include "freertos/FreeRTOS.h"
#include "driver/timer.h"
#include "esp_clk_tree.h"

typedef struct {
    timer_src_clk_t clk_src;
    int  timer_group;           // 定时器组 (0或1)
    int  timer_idx;             // 定时器索引 (0或1)
    uint64_t timing_time;       // 定时时间(微秒)
    uint64_t alarm_value;       // 报警值
    timer_autoreload_t auto_reload; // 是否自动重载
    uint64_t timer_count_value; // 当前计数值
} timg_config_t;

/**
 * @brief 定时器初始化函数
 * @param timg_config 定时器配置结构体指针
 * @note 调用前需确保配置结构体已正确填充
 */
void timing_init(timg_config_t *timg_config);

#endif