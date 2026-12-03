#pragma once
#include "FreeRTOS.h"
void vTaskDelay(TickType_t ticks);
void vTaskDelete(void *task);
TickType_t xTaskGetTickCount(void);
void xTaskDelayUntil(TickType_t *previous, TickType_t ticks);