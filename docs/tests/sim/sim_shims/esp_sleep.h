#pragma once
#include <stdint.h>
typedef int gpio_num_t;
static const gpio_num_t GPIO_NUM_0 = 0;
int esp_sleep_enable_ext0_wakeup(gpio_num_t pin, int level);
void esp_deep_sleep_start();
