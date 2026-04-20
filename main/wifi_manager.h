#pragma once

#include <stdbool.h>
#include <stdint.h>

// 初始化并启动 Wi-Fi STA
void wifi_manager_start(void);

// 等待 Wi-Fi 连通，超时返回 false
bool wifi_manager_wait_connected(uint32_t timeout_ms);

// 查询当前 Wi-Fi 连接状态
bool wifi_manager_is_connected(void);

// 等待 NTP 同步完成，超时返回 false
bool wifi_manager_wait_time_ready(uint32_t timeout_ms);

// 获取当前 Unix 毫秒时间戳
bool wifi_manager_get_unix_time_ms(uint64_t *out_unix_ms);
