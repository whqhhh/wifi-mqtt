#include "local_interaction.h"

#include <string.h>

#include "freertos/FreeRTOS.h"

typedef struct {
    local_alarm_state_t state;
    bool raw_alarm_active;
    bool acked;
    int64_t muted_until_ms;
} local_interaction_ctx_t;

static local_interaction_ctx_t s_ctx = {
    .state = LOCAL_ALARM_STATE_NORMAL,
};
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

static uint32_t remaining_seconds_locked(int64_t now_ms)
{
    if (s_ctx.muted_until_ms <= now_ms) {
        return 0;
    }

    int64_t delta_ms = s_ctx.muted_until_ms - now_ms;
    return (uint32_t)((delta_ms + 999) / 1000);
}

static void refresh_state_locked(int64_t now_ms)
{
    if (!s_ctx.raw_alarm_active) {
        s_ctx.state = LOCAL_ALARM_STATE_NORMAL;
        s_ctx.acked = false;
        s_ctx.muted_until_ms = 0;
        return;
    }

    if (s_ctx.acked) {
        s_ctx.state = LOCAL_ALARM_STATE_ACKED;
        return;
    }

    if (s_ctx.muted_until_ms > now_ms) {
        s_ctx.state = LOCAL_ALARM_STATE_MUTED;
        return;
    }

    s_ctx.muted_until_ms = 0;
    s_ctx.state = LOCAL_ALARM_STATE_ALARM;
}

static void fill_snapshot_locked(int64_t now_ms, local_interaction_snapshot_t *out)
{
    if (!out) {
        return;
    }

    out->state = s_ctx.state;
    out->raw_alarm_active = s_ctx.raw_alarm_active;
    out->output_active = (s_ctx.state == LOCAL_ALARM_STATE_ALARM);
    out->acked = s_ctx.acked;
    out->mute_remaining_s = remaining_seconds_locked(now_ms);
}

void local_interaction_init(void)
{
    local_interaction_reset();
}

void local_interaction_reset(void)
{
    taskENTER_CRITICAL(&s_lock);
    memset(&s_ctx, 0, sizeof(s_ctx));
    s_ctx.state = LOCAL_ALARM_STATE_NORMAL;
    taskEXIT_CRITICAL(&s_lock);
}

void local_interaction_update(bool raw_alarm_active,
                              int64_t now_ms,
                              local_interaction_snapshot_t *out)
{
    taskENTER_CRITICAL(&s_lock);
    s_ctx.raw_alarm_active = raw_alarm_active;
    refresh_state_locked(now_ms);
    fill_snapshot_locked(now_ms, out);
    taskEXIT_CRITICAL(&s_lock);
}

bool local_interaction_request_mute(uint32_t duration_s, int64_t now_ms)
{
    bool accepted = false;

    taskENTER_CRITICAL(&s_lock);
    refresh_state_locked(now_ms);
    if (s_ctx.raw_alarm_active && duration_s > 0U) {
        s_ctx.acked = false;
        s_ctx.muted_until_ms = now_ms + ((int64_t)duration_s * 1000);
        s_ctx.state = LOCAL_ALARM_STATE_MUTED;
        accepted = true;
    }
    taskEXIT_CRITICAL(&s_lock);

    return accepted;
}

bool local_interaction_request_ack(int64_t now_ms)
{
    bool accepted = false;

    taskENTER_CRITICAL(&s_lock);
    refresh_state_locked(now_ms);
    if (s_ctx.raw_alarm_active) {
        s_ctx.acked = true;
        s_ctx.muted_until_ms = 0;
        s_ctx.state = LOCAL_ALARM_STATE_ACKED;
        accepted = true;
    }
    taskEXIT_CRITICAL(&s_lock);

    return accepted;
}

void local_interaction_get_snapshot(int64_t now_ms, local_interaction_snapshot_t *out)
{
    taskENTER_CRITICAL(&s_lock);
    refresh_state_locked(now_ms);
    fill_snapshot_locked(now_ms, out);
    taskEXIT_CRITICAL(&s_lock);
}

const char *local_interaction_state_to_string(local_alarm_state_t state)
{
    switch (state) {
    case LOCAL_ALARM_STATE_NORMAL:
        return "normal";
    case LOCAL_ALARM_STATE_ALARM:
        return "alarm";
    case LOCAL_ALARM_STATE_MUTED:
        return "muted";
    case LOCAL_ALARM_STATE_ACKED:
        return "acked";
    default:
        return "unknown";
    }
}
