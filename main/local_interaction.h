#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    LOCAL_ALARM_STATE_NORMAL = 0,
    LOCAL_ALARM_STATE_ALARM = 1,
    LOCAL_ALARM_STATE_MUTED = 2,
    LOCAL_ALARM_STATE_ACKED = 3,
} local_alarm_state_t;

typedef struct {
    local_alarm_state_t state;
    bool raw_alarm_active;
    bool output_active;
    bool acked;
    uint32_t mute_remaining_s;
} local_interaction_snapshot_t;

void local_interaction_init(void);
void local_interaction_reset(void);
void local_interaction_update(bool raw_alarm_active,
                              int64_t now_ms,
                              local_interaction_snapshot_t *out);
bool local_interaction_request_mute(uint32_t duration_s, int64_t now_ms);
bool local_interaction_request_ack(int64_t now_ms);
void local_interaction_get_snapshot(int64_t now_ms, local_interaction_snapshot_t *out);
const char *local_interaction_state_to_string(local_alarm_state_t state);
