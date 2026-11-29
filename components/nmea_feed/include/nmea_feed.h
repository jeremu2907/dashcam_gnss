#pragma once

void push_nmea_to_queue(const char* nmea, size_t size);

void task_nmea_processor(void* pvParameters);
