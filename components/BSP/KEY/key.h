#ifndef __KEY_H__
#define __KEY_H__ 
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define BOOT_GPIO_PIN GPIO_NUM_0
#define BOOT  gpio_get_level(BOOT_GPIO_PIN)
#define BOOT_PRES 1

#endif