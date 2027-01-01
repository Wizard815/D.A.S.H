#pragma once
#include <cstdio>
#define ESP_LOGI(t, ...) ((void)(t), fprintf(stderr, __VA_ARGS__), fputc(10, stderr))
#define ESP_LOGW(t, ...) ESP_LOGI(t, __VA_ARGS__)
#define ESP_LOGE(t, ...) ESP_LOGI(t, __VA_ARGS__)
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
