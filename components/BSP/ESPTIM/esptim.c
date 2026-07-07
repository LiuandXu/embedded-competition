#include "esptim.h"

void esptim_init(uint64_t tps)
{ 
    esp_timer_handle_t esp_tim_handle; 
    esp_timer_create_args_t esp_tim_args = { 
        .callback = esptim_callback, 
        .arg = NULL,
    };
    esp_timer_create(&esp_tim_args, &esp_tim_handle);
    esp_timer_start_periodic(esp_tim_handle, tps);
}

void IRAM_ATTR esptim_callback(void *args)
{
    // 定时器中断触发后，执行你需要的代码
    // 例：翻转GPIO、计数、标志位等
    // 必须返回true
}