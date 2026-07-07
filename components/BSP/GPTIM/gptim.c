#include "gptim.h"

/**
 * @brief 定时器中断回调函数（在中断上下文中执行）
 * 
 * @param args 用户自定义参数指针，实际类型为 timg_config_t*
 * @return true 表示需要唤醒高优先级任务（如果有的话）
 * @return false 表示不需要唤醒任务
 * 
 * @note 此函数运行在中断上下文（ISR），必须满足以下要求：
 *       1. 使用 IRAM_ATTR 修饰，确保代码驻留在IRAM中（中断时可访问）
 *       2. 执行时间尽可能短，避免阻塞其他中断
 *       3. 不能使用阻塞性API（如vTaskDelay、printf等）
 *       4. 只能调用带 "_in_isr" 后缀的ESP-IDF API
 */
static bool IRAM_ATTR timer_config_callback(void *args)
{
    // 将void指针转换为实际的配置结构体指针
    timg_config_t *user_data = (timg_config_t *)args;
    
    // 获取当前定时器的计数值（使用中断安全的API）
    user_data->timer_count_value = timer_group_get_counter_value_in_isr(
        user_data->timer_group,   // 定时器组编号（0或1）
        user_data->timer_idx      // 定时器索引（0或1）
    );
    
    // ==================== 用户自定义功能区域 ====================
    // 在此处添加定时器触发时需要执行的功能
    // 示例应用场景：
    // 1. 读取传感器数据（温度、湿度、加速度等）
    // 2. 通过消息队列将数据发送到主任务处理
    // 3. 控制GPIO输出（如LED闪烁、继电器开关）
    // 4. 更新系统状态标志
    // 
    // 重要提示：
    // - 如果需要使用FreeRTOS API，必须使用 "FromISR" 版本
    //   例如：xQueueSendFromISR() 而不是 xQueueSend()
    // - 避免执行耗时操作，复杂处理应交给主任务完成
    // ==========================================================
    
    // 判断定时器是否设置为非自动重载模式（单次触发模式）
    if (!user_data->auto_reload) {
        // 在非自动重载模式下，手动更新下一次触发的闹钟值
        // 累加定时时间，实现周期性触发效果
        user_data->alarm_value += user_data->timing_time;
        
        // 设置新的闹钟值（使用中断安全的API）
        timer_group_set_alarm_value_in_isr(
            user_data->timer_group,   // 定时器组编号
            user_data->timer_idx,     // 定时器索引
            user_data->alarm_value    // 新的闹钟触发值
        );
    }
    
    // 返回false表示不需要唤醒任务
    // 如果在回调中使用了 xTaskNotifyGiveFromISR 等API并唤醒了任务，
    // 应该根据返回值决定是否返回true
    return false;
}

/**
 * @brief 定时器初始化函数
 * @param timg_config 定时器配置结构体指针
 * @note 调用前需确保配置结构体中的以下字段已正确设置：
 *       - clk_src: 时钟源
 *       - timer_group: 定时器组号 (0或1)
 *       - timer_idx: 定时器索引 (0或1)
 *       - timing_time: 定时时间(微秒)
 *       - auto_reload: 是否自动重载
 *       - timer_count_value: 初始计数值(通常为0)
 */
void timing_init(timg_config_t *timg_config)
{
    // 1. 定义局部变量
    uint32_t clk_src_hz = 0;                // 存储定时器时钟源的实际频率（单位：Hz）
    timer_config_t timer_config = {0};      // ESP-IDF官方定时器配置结构体，清零初始化

    // 2. 获取定时器时钟源的实际频率
    esp_clk_tree_src_get_freq_hz(
        timg_config->clk_src,               // 时钟源（来自自定义配置）
        ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED, // 获取缓存的频率值（效率高）
        &clk_src_hz                         // 输出：把频率值存入变量
    );

    // 3. 填充官方定时器配置参数（核心！）
    timer_config.alarm_en = TIMER_ALARM_EN;         // 使能定时器闹钟（中断触发功能）
    timer_config.auto_reload = timg_config->auto_reload; // 自动重加载（循环/单次计数）
    timer_config.clk_src = timg_config->clk_src;    // 时钟源（与自定义配置一致）
    timer_config.counter_dir = TIMER_COUNT_UP;      // 计数方向：向上计数（0→递增）
    timer_config.counter_en = TIMER_PAUSE;          // 初始化时先暂停计数器（配置完成再启动）
    timer_config.divider = clk_src_hz / 1000000;     // 分频系数：把时钟源分频为 1MHz

    // 4. 初始化定时器硬件
    timer_init(
        timg_config->timer_group,  // 定时器组号（ESP32有2组：0/1）
        timg_config->timer_idx,    // 定时器索引（每组2个：0/1）
        &timer_config              // 传入配置参数
    );

    // 5. 设置计数器初始值
    timer_set_counter_value(
        timg_config->timer_group,
        timg_config->timer_idx,
        timg_config->timer_count_value  // 初始计数值（如0）
    );

    // 6. 设置闹钟值（定时时间转换为计数值）
    // 由于分频后是1MHz，1微秒对应1个计数值
    timg_config->alarm_value = timg_config->timing_time;
    timer_set_alarm_value(
        timg_config->timer_group,
        timg_config->timer_idx,
        timg_config->alarm_value
    );

    // 7. 使能定时器中断
    timer_enable_intr(timg_config->timer_group, timg_config->timer_idx);

    // 8. 注册定时器中断回调函数
    timer_isr_callback_add(
        timg_config->timer_group,
        timg_config->timer_idx,
        timer_config_callback,    // 中断触发时执行的回调函数
        (void *)timg_config,      // 传给回调函数的参数（自定义配置结构体）
        0                         // 中断优先级（0为默认）
    );

    // 9. 启动定时器（开始计数）
    timer_start(timg_config->timer_group, timg_config->timer_idx);
}
