#include "demo_source.h"
#include "utf8.h"
#include "cJSON.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define SOURCE_FILE_LIMIT (128L * 1024L)

typedef struct { agent_state_t state; const char *action, *detail; } demo_step_t;
static const demo_step_t steps[] = {
    { AGENT_IDLE, "等待输入", "" },
    { AGENT_THINKING, "分析项目结构", "simulator/CMakeLists.txt" },
    { AGENT_WORKING, "运行测试", "cmake --build simulator/build --parallel 4 && ctest --test-dir simulator/build --output-on-failure" },
    { AGENT_WAITING, "请回到终端处理", "git push --set-upstream origin feature/codex-lvgl-simulator" },
    { AGENT_WORKING, "继续检查显示", "simulator/build/agent-buddy-sim --headless --state working --snapshot simulator/screenshots/working.ppm" },
    { AGENT_DONE, "本轮回复结束", "" },
    { AGENT_THINKING, "检查测试结果", "" },
    { AGENT_WORKING, "运行工具检查", "ctest --test-dir simulator/build --output-on-failure" },
    { AGENT_ERROR, "工具返回错误", "ctest --test-dir simulator/build --output-on-failure" },
    { AGENT_WORKING, "修复后重新测试", "cmake --build simulator/build && ctest --test-dir simulator/build --output-on-failure" },
    { AGENT_OFFLINE, "实时状态未知", "" },
    { AGENT_WORKING, "重新连接，继续执行", "ctest --test-dir simulator/build --output-on-failure" },
    { AGENT_DONE, "本轮回复结束", "" }
};
#define STEP_COUNT (sizeof(steps) / sizeof(steps[0]))

static bool read_string(const cJSON *object, const char *name, char *out, size_t capacity, bool required)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    if (!item) { if (required) return false; out[0] = '\0'; return true; }
    if (!cJSON_IsString(item) || strlen(item->valuestring) >= capacity || !agent_utf8_valid(item->valuestring)) return false;
    agent_utf8_copy(out, capacity, item->valuestring);
    return !required || out[0];
}

bool agent_source_load_file(agent_model_t *out, const char *path, uint64_t now,
                            bool live, uint64_t *generated_at_ms, char *error, size_t cap)
{
    FILE *file = fopen(path, "rb");
    if (!file) { snprintf(error, cap, "Cannot open fixture: %s", path); return false; }
    long length = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    if (length <= 0 || length > SOURCE_FILE_LIMIT || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        snprintf(error, cap, "Invalid source file: %s", path);
        return false;
    }
    char *buffer = malloc((size_t)length + 1);
    if (!buffer) { fclose(file); snprintf(error, cap, "Out of memory"); return false; }
    size_t size = fread(buffer, 1, (size_t)length, file);
    bool failed = size != (size_t)length || fgetc(file) != EOF || ferror(file);
    fclose(file);
    buffer[size] = '\0';
    bool valid = false;
    if (failed || memchr(buffer, '\0', size)) snprintf(error, cap, "Invalid source file: %s", path);
    else valid = agent_source_parse_json(out, buffer, now, live, generated_at_ms, error, cap);
    free(buffer);
    return valid;
}

bool agent_source_parse_json(agent_model_t *out, const char *json_text, uint64_t now,
                             bool live, uint64_t *generated_at_ms, char *error, size_t cap)
{
    cJSON *json = cJSON_ParseWithOpts(json_text, NULL, 1);
    const cJSON *sessions = live ? cJSON_GetObjectItemCaseSensitive(json, "sessions") : json;
    const cJSON *overflow = live ? cJSON_GetObjectItemCaseSensitive(json, "overflow_sessions") : NULL;
    const cJSON *timestamp = live ? cJSON_GetObjectItemCaseSensitive(json, "generated_at_ms") : NULL;
    int extra = cJSON_GetArraySize(overflow);
    bool valid = cJSON_IsArray(sessions) && cJSON_GetArraySize(sessions) == AGENT_SESSION_COUNT;
    if (overflow) valid = valid && cJSON_IsArray(overflow) && extra <= AGENT_SESSION_LIMIT - AGENT_SESSION_COUNT;
    if (live) valid = valid && cJSON_IsObject(json) && cJSON_IsNumber(timestamp) &&
        isfinite(timestamp->valuedouble) && timestamp->valuedouble >= 0 &&
        timestamp->valuedouble <= 9007199254740991.0 && floor(timestamp->valuedouble) == timestamp->valuedouble;
    if (!valid) {
        cJSON_Delete(json);
        snprintf(error, cap, "Invalid source session arrays or timestamp");
        return false;
    }
#ifdef ESP_PLATFORM
    agent_model_t *model = heap_caps_calloc(1, sizeof(*model), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    agent_model_t *model = calloc(1, sizeof(*model));
#endif
    if (!model) {
        cJSON_Delete(json);
        snprintf(error, cap, "Out of memory");
        return false;
    }
    int count = AGENT_SESSION_COUNT + extra;
    model->session_count = (size_t)count;
    uint64_t generated = live ? (uint64_t)timestamp->valuedouble : 0;
    for (int i = 0; valid && i < count; ++i) {
        const cJSON *item = i < AGENT_SESSION_COUNT ? cJSON_GetArrayItem(sessions, i) :
            cJSON_GetArrayItem(overflow, i - AGENT_SESSION_COUNT);
        agent_session_t *s = &model->sessions[i];
        char agent[16], state[32];
        const cJSON *connected = cJSON_GetObjectItemCaseSensitive(item, "connected");
        const cJSON *demo = cJSON_GetObjectItemCaseSensitive(item, "demo");
        const cJSON *elapsed = cJSON_GetObjectItemCaseSensitive(item, "elapsed_seconds");
        valid = cJSON_IsObject(item) &&
            read_string(item, "agent", agent, sizeof(agent), true) && agent_provider_parse(agent, &s->agent) &&
            read_string(item, "session_id", s->session_id, sizeof(s->session_id), true) &&
            read_string(item, "project", s->project, sizeof(s->project), false) &&
            read_string(item, "action", s->action, sizeof(s->action), false) &&
            read_string(item, "detail", s->detail, sizeof(s->detail), false) &&
            read_string(item, "state", state, sizeof(state), true) && agent_state_parse(state, &s->state) &&
            cJSON_IsBool(connected) && cJSON_IsBool(demo) && cJSON_IsTrue(demo) != live;
        if (!valid) break;
        s->connected = cJSON_IsTrue(connected);
        s->demo = !live;
        if (!s->connected) s->state = AGENT_OFFLINE;
        if (s->state == AGENT_OFFLINE) s->connected = false;
        s->elapsed_known = elapsed && !cJSON_IsNull(elapsed);
        if (s->elapsed_known) {
            valid = cJSON_IsNumber(elapsed) && isfinite(elapsed->valuedouble) &&
                elapsed->valuedouble >= 0 && elapsed->valuedouble <= 31536000 &&
                floor(elapsed->valuedouble) == elapsed->valuedouble;
            if (!valid) break;
            s->elapsed_ms = (uint64_t)elapsed->valuedouble * 1000;
        }
        s->anchor_ms = now;
        for (int j = 0; j < i; ++j)
            if (model->sessions[j].agent == s->agent && !strcmp(model->sessions[j].session_id, s->session_id)) valid = false;
    }
    cJSON_Delete(json);
    if (valid) *out = *model;
    free(model);
    if (!valid) {
        snprintf(error, cap, "Invalid source: expected unique provider/session IDs, codex|claude, typed fields, UTF-8 and detail < 4096 bytes");
        return false;
    }
    if (generated_at_ms) *generated_at_ms = generated;
    return true;
}

bool demo_source_load(agent_model_t *out, const char *path, uint64_t now, char *error, size_t cap)
{
    return agent_source_load_file(out, path, now, false, NULL, error, cap);
}

static unsigned first_phase(agent_state_t state)
{
    for (unsigned i = 0; i < STEP_COUNT; ++i) if (steps[i].state == state) return i;
    return 0;
}

void demo_source_init(demo_source_t *source, const agent_model_t *model, uint64_t now)
{
    memset(source, 0, sizeof(*source));
    source->paused_ms = now;
    for (unsigned i = 0; i < AGENT_SESSION_COUNT; ++i) {
        source->phase[i] = first_phase(model->sessions[i].state);
        source->next_ms[i] = now + 5000 + i * 700;
    }
}

void demo_source_play(demo_source_t *source, bool play, uint64_t now)
{
    if (play == source->playing) return;
    if (play) {
        for (unsigned i = 0; i < AGENT_SESSION_COUNT; ++i)
            source->next_ms[i] += now - source->paused_ms;
    } else source->paused_ms = now;
    source->playing = play;
}

void demo_source_tick(demo_source_t *source, agent_model_t *model, uint64_t now)
{
    if (!source->playing) return;
    for (unsigned i = 0; i < AGENT_SESSION_COUNT; ++i) {
        if (now < source->next_ms[i]) continue;
        source->phase[i] = (source->phase[i] + 1) % STEP_COUNT;
        const demo_step_t *step = &steps[source->phase[i]];
        agent_session_transition(&model->sessions[i], step->state, step->action, step->detail, now);
        source->next_ms[i] = now + 5000 + i * 700;
    }
}

void demo_source_set_state(demo_source_t *source, agent_model_t *model, agent_state_t state, uint64_t now)
{
    unsigned phase = first_phase(state);
    size_t selected = model->selected;
    source->phase[selected] = phase;
    source->next_ms[selected] = now + 5000 + selected * 700;
    /* A manually selected state starts a fresh demo interval on resume. */
    if (!source->playing) source->next_ms[selected] -= now - source->paused_ms;
    agent_session_transition(&model->sessions[selected], state, steps[phase].action, steps[phase].detail, now);
}
