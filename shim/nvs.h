#pragma once
#include <stddef.h>
typedef int nvs_handle_t;
enum { ESP_OK=0, NVS_READWRITE=1 };
static inline int nvs_open(const char *name, int mode, nvs_handle_t *out)
{ (void)name; (void)mode; *out=1; return ESP_OK; }
int nvs_get_blob(nvs_handle_t h, const char *name, void *data, size_t *size);
int nvs_set_blob(nvs_handle_t h, const char *name, const void *data, size_t size);
static inline int nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }