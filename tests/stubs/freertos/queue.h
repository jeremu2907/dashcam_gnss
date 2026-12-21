#pragma once

typedef void *QueueHandle_t;
unsigned uxQueueMessagesWaiting(QueueHandle_t queue);
int xQueueReceive(QueueHandle_t queue, void *data, unsigned wait);
