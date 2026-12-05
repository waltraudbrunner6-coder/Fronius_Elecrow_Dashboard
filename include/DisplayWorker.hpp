#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

bool startDisplayWorker(QueueHandle_t views);
