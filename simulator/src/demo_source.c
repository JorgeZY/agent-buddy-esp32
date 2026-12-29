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
#define JSON_SAFE_INTEGER_MAX 9007199254740991.0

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

static bool valid_local_date(const char *date)
{
    if (strlen(date) != 10 || date[4] != '-' || date[7] != '-') return false;
    for (size_t i = 0; i < 10; ++i)
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) return false;

    unsigned year = (unsigned)strtoul(date, NULL, 10);
    unsigned month = (unsigned)strtoul(date + 5, NULL, 10);
    unsigned day = (unsigned)strtoul(date + 8, NULL, 10);
    static const unsigned month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!year || month < 1 || month > 12 || !day) return false;
    bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= month_days[month - 1] + (month == 2 && leap);
}

static void read_daily_completed(agent_daily_completed_t *out, const cJSON *value)
{
    if (!cJSON_IsObject(value)) return;
    const cJSON *date = cJSON_GetObjectItemCaseSensitive(value, "date");
    if (!cJSON_IsString(date) || !valid_local_date(date->valuestring)) return;

    uint32_t counts[AGENT_PROVIDER_COUNT];
    static const char *const keys[] = {[AGENT_CODEX] = "codex", [AGENT_CLAUDE] = "claude"};
    for (size_t i = 0; i < AGENT_PROVIDER_COUNT; ++i) {
        const cJSON *count = cJSON_GetObjectItemCaseSensitive(value, keys[i]);
        if (!cJSON_IsNumber(count) || !isfinite(count->valuedouble) || count->valuedouble < 0 ||
            count->valuedouble > UINT32_MAX || floor(count->valuedouble) != count->valuedouble) return;
        counts[i] = (uint32_t)count->valuedouble;
    }
    memcpy(out->counts, counts, sizeof(counts));
    memcpy(out->date, date->valuestring, sizeof(out->date));
}

static bool read_unsigned(const cJSON *item, uint64_t *out)
{
    if (!cJSON_IsNumber(item) || !isfinite(item->valuedouble) || item->valuedouble < 0 ||
        item->valuedouble > JSON_SAFE_INTEGER_MAX || floor(item->valuedouble) != item->valuedouble) return false;
    *out = (uint64_t)item->valuedouble;
    return true;
}

static void read_daily_tokens(agent_daily_tokens_t *out, const cJSON *value)
{
    if (!cJSON_IsObject(value)) return;
    const cJSON *date = cJSON_GetObjectItemCaseSensitive(value, "date");
    if (!cJSON_IsString(date) || !valid_local_date(date->valuestring) ||
        !read_unsigned(cJSON_GetObjectItemCaseSensitive(value, "total"), &out->total)) return;
    memcpy(out->date, date->valuestring, sizeof(out->date));
}

static bool valid_token_model(const char *name)
{
    if (!name[0] || !strcmp(name, "*")) return true;
    const char *alphanumeric = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    const char *punctuation = "._:/+-";
    if (strlen(name) >= AGENT_TOKEN_MODEL_CAPACITY || !strchr(alphanumeric, name[0])) return false;
    for (const char *p = name + 1; *p; ++p)
        if (!strchr(alphanumeric, *p) && !strchr(punctuation, *p)) return false;
    return true;
}

static bool read_token_history(agent_token_history_t *out, const cJSON *value)
{
    if (!cJSON_IsObject(value)) return false;
    const cJSON *models = cJSON_GetObjectItemCaseSensitive(value, "models");
    const cJSON *days = cJSON_GetObjectItemCaseSensitive(value, "days");
    if (!cJSON_IsArray(models) || cJSON_GetArraySize(models) > AGENT_TOKEN_HISTORY_MODELS ||
        !cJSON_IsArray(days) || cJSON_GetArraySize(days) > AGENT_TOKEN_HISTORY_DAYS) return false;

    const cJSON *item;
    cJSON_ArrayForEach(item, models) {
        if (!cJSON_IsString(item) || !valid_token_model(item->valuestring)) return false;
        for (size_t i = 0; i < out->model_count; ++i)
            if (!strcmp(out->models[i], item->valuestring)) return false;
        memcpy(out->models[out->model_count++], item->valuestring, strlen(item->valuestring) + 1);
    }

    const cJSON *row;
    cJSON_ArrayForEach(row, days) {
        agent_token_day_t *day = &out->days[out->count];
        const cJSON *date = cJSON_GetObjectItemCaseSensitive(row, "date");
        const cJSON *tokens = cJSON_GetObjectItemCaseSensitive(row, "tokens");
        if (!cJSON_IsObject(row) || !cJSON_IsString(date) || !valid_local_date(date->valuestring) ||
            (out->count && strcmp(out->days[out->count - 1].date, date->valuestring) >= 0) ||
            !cJSON_IsArray(tokens) || (size_t)cJSON_GetArraySize(tokens) != out->model_count) return false;
        size_t index = 0;
        cJSON_ArrayForEach(item, tokens)
            if (!read_unsigned(item, &day->tokens[index++])) return false;
        memcpy(day->date, date->valuestring, sizeof(day->date));
        ++out->count;
    }
    return true;
}

static bool lower_hex_id(const char *text, size_t length)
{
    return strlen(text) == length && strspn(text, "0123456789abcdef") == length;
}

static bool read_interaction_questions(agent_interaction_t *out, const cJSON *questions)
{
    int count = cJSON_GetArraySize(questions);
    if (!cJSON_IsArray(questions) || count < 1 || count > AGENT_INTERACTION_QUESTION_LIMIT) return false;

    const cJSON *item;
    cJSON_ArrayForEach(item, questions) {
        agent_interaction_question_t *question = &out->questions[out->question_count];
        const cJSON *multi = cJSON_GetObjectItemCaseSensitive(item, "multi_select");
        const cJSON *options = cJSON_GetObjectItemCaseSensitive(item, "options");
        int option_count = cJSON_GetArraySize(options);
        if (!cJSON_IsObject(item) || !read_string(item, "text", question->text, sizeof(question->text), true) ||
            !cJSON_IsBool(multi) || !cJSON_IsArray(options) ||
            option_count < 2 || option_count > AGENT_INTERACTION_OPTION_LIMIT) return false;

        question->multi_select = cJSON_IsTrue(multi);
        const cJSON *item_option;
        cJSON_ArrayForEach(item_option, options) {
            agent_interaction_option_t *option = &question->options[question->option_count];
            if (!cJSON_IsObject(item_option) ||
                !read_string(item_option, "label", option->label, sizeof(option->label), true) ||
                !read_string(item_option, "description", option->description, sizeof(option->description), false)) return false;
            ++question->option_count;
        }
        ++out->question_count;
    }
    return true;
}

static bool read_interactions(agent_model_t *model, const cJSON *value, uint64_t now)
{
    if (!cJSON_IsArray(value) || cJSON_GetArraySize(value) > AGENT_INTERACTION_LIMIT) return false;
    const cJSON *item;
    size_t count = 0;
    cJSON_ArrayForEach(item, value) {
        agent_interaction_t *interaction = &model->interactions[count];
        memset(interaction, 0, sizeof(*interaction));
        char kind[9];
        if (!cJSON_IsObject(item) ||
            !read_string(item, "id", interaction->id, sizeof(interaction->id), true) ||
            !lower_hex_id(interaction->id, AGENT_INTERACTION_ID_BYTES - 1) ||
            !read_string(item, "session_id", interaction->session_id, sizeof(interaction->session_id), true) ||
            strncmp(interaction->session_id, "claude-", 7) || !lower_hex_id(interaction->session_id + 7, 24) ||
            !read_string(item, "project", interaction->project, sizeof(interaction->project), true) ||
            !read_string(item, "kind", kind, sizeof(kind), true)) return false;

        for (size_t i = 0; i < count; ++i)
            if (!strcmp(model->interactions[i].id, interaction->id)) return false;

        const cJSON *remaining = cJSON_GetObjectItemCaseSensitive(item, "remaining_ms");
        if (remaining) {
            uint64_t ms;
            if (!read_unsigned(remaining, &ms) || !ms || ms > 25000 || UINT64_MAX - now < ms) return false;
            interaction->expires_ms = now + ms;
        }
        interaction->is_question = !strcmp(kind, "question");
        if (interaction->is_question) {
            if (!read_interaction_questions(interaction, cJSON_GetObjectItemCaseSensitive(item, "questions"))) return false;
        } else if (strcmp(kind, "approval") ||
                   !read_string(item, "tool", interaction->tool, sizeof(interaction->tool), true) ||
                   !read_string(item, "preview", interaction->preview, sizeof(interaction->preview), false) ||
                   !read_string(item, "detail", interaction->detail, sizeof(interaction->detail), true)) {
            return false;
        }
        ++count;
    }
    model->interaction_count = count;
    return true;
}

static bool read_percent(const cJSON *item, uint8_t *out)
{
    uint64_t value;
    if (!read_unsigned(item, &value) || value > 100) return false;
    *out = (uint8_t)value;
    return true;
}

/* Each height uses two lowercase hex digits so cJSON need not allocate
 * a number node per point on every frame. Only accept values 0..100. */
static bool read_input_trend(agent_context_t *context, const cJSON *item)
{
    if (!cJSON_IsString(item)) return false;
    const char *p = item->valuestring;
    while (*p) {
        if (context->count == AGENT_CONTEXT_SAMPLES || p[0] < '0' || p[0] > '6') return false;
        int value = (p[0] - '0') * 16;
        if (p[1] >= '0' && p[1] <= '9') value += p[1] - '0';
        else if (p[1] >= 'a' && p[1] <= 'f') value += p[1] - 'a' + 10;
        else return false;
        if (value > 100) return false;
        context->samples[context->count++] = (uint8_t)value;
        p += 2;
    }
    return context->count > 0;
}

static void read_context(agent_session_t *session, const cJSON *value)
{
    agent_context_t context = {0};
    const cJSON *samples = cJSON_GetObjectItemCaseSensitive(value, "samples");
    const cJSON *busy = cJSON_GetObjectItemCaseSensitive(value, "compacting");
    if (!cJSON_IsBool(busy)) return;
    context.compacting = cJSON_IsTrue(busy);
    if (!samples && session->agent == AGENT_CLAUDE) {
        uint64_t tokens, peak;
        if (!read_unsigned(cJSON_GetObjectItemCaseSensitive(value, "tokens"), &tokens) || !tokens ||
            !read_unsigned(cJSON_GetObjectItemCaseSensitive(value, "peak"), &peak) ||
            peak < tokens || peak > UINT32_MAX ||
            !read_input_trend(&context, cJSON_GetObjectItemCaseSensitive(value, "trend_hex"))) return;
        context.tokens = (uint32_t)tokens;
        context.peak = (uint32_t)peak;
        session->context = context;
        return;
    }
    if (!cJSON_IsArray(samples)) return;
    const cJSON *sample;
    cJSON_ArrayForEach(sample, samples) {
        if (context.count >= AGENT_CONTEXT_SAMPLES ||
            !read_percent(sample, &context.samples[context.count])) return;
        ++context.count;
    }
    context.has_before = read_percent(cJSON_GetObjectItemCaseSensitive(value, "before"), &context.before);
    context.has_after = context.has_before && !context.compacting &&
        read_percent(cJSON_GetObjectItemCaseSensitive(value, "after"), &context.after);
    session->context = context;
}

static void read_workers(agent_session_t *session, const cJSON *array)
{
    if (!cJSON_IsArray(array)) return;
    const cJSON *item;
    uint8_t count = 0;
    cJSON_ArrayForEach(item, array) {
        if (count == AGENT_WORKER_LIMIT) return;
        agent_worker_t *worker = &session->workers[count];
        char state[16];
        uint64_t elapsed;
        if (!read_string(item, "id", worker->id, sizeof(worker->id), true) ||
            !lower_hex_id(worker->id, 24) ||
            !read_string(item, "role", worker->role, sizeof(worker->role), true) ||
            !read_string(item, "tool", worker->tool, sizeof(worker->tool), false) ||
            !read_string(item, "preview", worker->preview, sizeof(worker->preview), false) ||
            !read_string(item, "state", state, sizeof(state), true) || !agent_state_parse(state, &worker->state) ||
            worker->state == AGENT_IDLE || worker->state == AGENT_OFFLINE ||
            !read_unsigned(cJSON_GetObjectItemCaseSensitive(item, "elapsed_seconds"), &elapsed) ||
            elapsed > 31536000) return;
        for (uint8_t i = 0; i < count; ++i)
            if (!strcmp(session->workers[i].id, worker->id)) return;
        worker->elapsed_seconds = (uint32_t)elapsed;
        ++count;
    }
    session->worker_count = count;
}

static void read_outcome(agent_tool_outcome_t *out, const cJSON *value)
{
    char status[8];
    if (!cJSON_IsObject(value) || !read_string(value, "status", status, sizeof(status), true)) return;
    if (!strcmp(status, "ok")) out->status = AGENT_RESULT_OK;
    else if (!strcmp(status, "failed")) out->status = AGENT_RESULT_FAILED;
    else return;
    uint64_t duration;
    if (read_unsigned(cJSON_GetObjectItemCaseSensitive(value, "duration_ms"), &duration) &&
        duration <= 86400000) {
        out->duration_ms = (uint32_t)duration;
        out->duration_known = true;
    }
}

static void read_changed_files(agent_session_t *session, const cJSON *array)
{
    if (!cJSON_IsArray(array) || cJSON_GetArraySize(array) > AGENT_CHANGED_FILE_LIMIT) return;
    size_t count = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, array) {
        if (!cJSON_IsString(item)) return;
        const char *path = item->valuestring;
        if (!*path || strlen(path) >= AGENT_CHANGED_FILE_CAPACITY || strpbrk(path, "\r\n") ||
            !agent_utf8_valid(path)) return;
        strcpy(session->changed_files[count++], path);
    }
    session->changed_count = count;
}

static void read_tool_history(agent_session_t *session, const cJSON *item)
{
    uint64_t count;
    if (session->agent != AGENT_CLAUDE ||
        !read_unsigned(cJSON_GetObjectItemCaseSensitive(item, "tool_count"), &count) ||
        !count || count > UINT32_MAX) return;
    session->tool_count = (uint32_t)count;
    read_changed_files(session, cJSON_GetObjectItemCaseSensitive(item, "changed_files"));
    if (!read_string(item, "last_tool", session->last_tool, sizeof(session->last_tool), true)) return;
    read_outcome(&session->last_outcome, cJSON_GetObjectItemCaseSensitive(item, "last_outcome"));
    const cJSON *history = cJSON_GetObjectItemCaseSensitive(item, "previous_tools");
    if (!cJSON_IsArray(history) || cJSON_GetArraySize(history) > AGENT_PAST_TOOL_LIMIT ||
        (uint64_t)cJSON_GetArraySize(history) >= count) return;
    const cJSON *entry;
    size_t n = 0;
    cJSON_ArrayForEach(entry, history) {
        agent_past_tool_t *tool = &session->previous_tools[n++];
        if (!cJSON_IsObject(entry) || !read_string(entry, "name", tool->name, sizeof(tool->name), true) ||
            !read_string(entry, "preview", tool->preview, sizeof(tool->preview), false)) return;
        read_outcome(&tool->outcome, cJSON_GetObjectItemCaseSensitive(entry, "outcome"));
    }
    session->previous_count = n;
}

/* cJSON exposes decoded strings without lengths, so an escaped NUL can hide
 * part of a request ID or command. Disable interaction for those frames. */
static int pixel_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static bool read_portrait(const cJSON *item, const char *name, uint8_t out[128])
{
    const cJSON *avatar = cJSON_GetObjectItemCaseSensitive(item, name);
    if (!cJSON_IsString(avatar) || strlen(avatar->valuestring) != 256) return false;
    bool visible = false;
    for (int j = 0; j < 128; ++j) {
        int a = pixel_nibble(avatar->valuestring[j * 2]);
        int b = pixel_nibble(avatar->valuestring[j * 2 + 1]);
        if (a < 0 || b < 0) return false;
        out[j] = (uint8_t)(a * 16 + b);
        if (a || b) visible = true;
    }
    return visible;
}

static bool read_marker(const cJSON *item, const char *name, char buffer[17], bool optional)
{
    if (!read_string(item, name, buffer, 17, !optional)) return false;
    if (!*buffer) return optional;
    for (int i = 0; i < 16; ++i)
        if (pixel_nibble(buffer[i]) < 0) return false;
    return true;
}

static bool hub_label(const cJSON *item, const char *name, char *out, size_t n, bool optional)
{
    if (!read_string(item, name, out, n, !optional)) return false;
    size_t length = 0;
    for (const char *p = out; *p; ++length) {
        uint32_t cp;
        p += agent_utf8_next(p, &cp);
        if (cp < 32 || cp == 127 || (cp >= 0x202A && cp <= 0x202E) ||
            (cp >= 0x2066 && cp <= 0x2069)) return false;
    }
    return length <= (n - 1) / 4;
}

static void read_visitor(const cJSON *item, agent_hub_visitor_t *visitor, size_t label_size)
{
    /* An older Bridge, empty portrait or invalid decoration keeps the original single sprite. */
    if (read_portrait(item, "peer_avatar", visitor->avatar) &&
        hub_label(item, "peer_agent", visitor->role, label_size, true)) {
        visitor->visible = true;
    } else {
        memset(visitor, 0, sizeof(*visitor));
    }
}

static bool read_ticket(const cJSON *obj, const char *name, char *out)
{
    return read_string(obj, name, out, AGENT_HUB_TICKET, true) && lower_hex_id(out, AGENT_HUB_TICKET - 1);
}

static bool read_operation(const cJSON *op, agent_hub_question_t *row, const agent_hub_t *hub)
{
    static const char *const names[HUB_OP_COUNT] = {
        "", "start", "review", "starting", "started", "loading", "sending", "sent", "failed", "queue", "queued"
    };
    char action[12];
    if (!cJSON_IsObject(op) || !read_string(op, "action", action, sizeof(action), true)) return false;
    unsigned k = 1;
    while (k < HUB_OP_COUNT && strcmp(names[k], action)) ++k;
    if (k == HUB_OP_COUNT) return false;
    row->op = (agent_hub_op_t)k;
    if (k != HUB_OP_START && k != HUB_OP_REVIEW && k != HUB_OP_QUEUE) return true;
    if (row->stage > HUB_WORKING || (k == HUB_OP_REVIEW && row->stage != HUB_WORKING) ||
        !row->role[0] || !read_ticket(op, "ticket", row->ticket)) return false;
    for (unsigned i = 0; i < hub->size[HUB_IN]; ++i)
        if (!strcmp(hub->rows[HUB_IN][i].ticket, row->ticket)) return false;
    return true;
}

static bool read_draft_text(const cJSON *item, const char *name, char *out, size_t n, bool required)
{
    if (!read_string(item, name, out, n, required)) return false;
    size_t count = 0;
    for (const char *p = out; *p; ++count) {
        uint32_t cp;
        p += agent_utf8_next(p, &cp);
        if ((cp < 32 && cp != '\n' && cp != '\t') || cp == 127 ||
            (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069)) return false;
    }
    return count <= (n - 1) / 4;
}

static bool read_hub_review(const cJSON *obj, agent_hub_t *hub)
{
    agent_hub_review_t *view = &hub->review;
    if (!cJSON_IsObject(obj) || !read_ticket(obj, "ticket", view->ticket) ||
        !read_ticket(obj, "send", view->send)) return false;
    bool found = false;
    for (unsigned i = 0; i < hub->size[HUB_IN]; ++i) {
        const agent_hub_question_t *q = &hub->rows[HUB_IN][i];
        if (!strcmp(q->ticket, view->send)) return false;
        if (q->op == HUB_OP_REVIEW && !strcmp(q->ticket, view->ticket)) found = true;
    }
    return found && read_draft_text(obj, "answer", view->answer, sizeof(view->answer), true) &&
           read_draft_text(obj, "source", view->source, sizeof(view->source), false);
}

static bool read_questions(agent_hub_t *out, const cJSON *feed)
{
    static const char *const stages[HUB_STAGE_COUNT] = {
        "open", "accepted", "working", "replied", "done", "declined", "cancelled", "expired"
    };
    if (!cJSON_IsObject(feed) || !read_marker(feed, "stream", out->stream, false) ||
        !read_marker(feed, "notice", out->notice, true)) return false;
    for (unsigned side = 0; side < HUB_SIDES; ++side) {
        const cJSON *items = cJSON_GetObjectItemCaseSensitive(feed, side == HUB_IN ? "in" : "out");
        if (!cJSON_IsArray(items) || cJSON_GetArraySize(items) > AGENT_HUB_LIMIT) return false;
        const cJSON *item;
        cJSON_ArrayForEach(item, items) {
            agent_hub_question_t *row = &out->rows[side][out->size[side]];
            char stage[12];
            if (!cJSON_IsObject(item) || !read_marker(item, "key", row->key, false) ||
                !read_portrait(item, "avatar", row->avatar) ||
                !hub_label(item, "peer", row->peer, sizeof(row->peer), false) ||
                !hub_label(item, "agent", row->role, sizeof(row->role), true) ||
                !hub_label(item, "topic", row->topic, sizeof(row->topic), false) ||
                !hub_label(item, "mission", row->mission, sizeof(row->mission), true) ||
                !read_string(item, "stage", stage, sizeof(stage), true)) return false;
            for (unsigned s = 0; s <= side; ++s)
                for (unsigned i = 0; i < out->size[s]; ++i)
                    if (!strcmp(row->key, out->rows[s][i].key)) return false;
            unsigned k = 0;
            while (k < HUB_STAGE_COUNT && strcmp(stages[k], stage)) ++k;
            if (k == HUB_STAGE_COUNT) return false;
            row->stage = (agent_hub_stage_t)k;
            const cJSON *op = cJSON_GetObjectItemCaseSensitive(item, "op");
            if (op && (side != HUB_IN || !read_operation(op, row, out))) return false;
            read_visitor(item, &row->visitor, sizeof(row->peer));
            ++out->size[side];
        }
    }
    const cJSON *view = cJSON_GetObjectItemCaseSensitive(feed, "review");
    return !view || read_hub_review(view, out);
}

static bool read_hub(agent_hub_t *out, const cJSON *hub)
{
    const cJSON *slots = cJSON_GetObjectItemCaseSensitive(hub, "slots");
    uint64_t version, pending;
    if (!cJSON_IsObject(hub) ||
        !read_unsigned(cJSON_GetObjectItemCaseSensitive(hub, "v"), &version) || version != 1 ||
        !read_unsigned(cJSON_GetObjectItemCaseSensitive(hub, "pending"), &pending) || pending > 9999 ||
        !cJSON_IsArray(slots)) return false;
    int count = cJSON_GetArraySize(slots);
    if (count != (pending < AGENT_HUB_SLOTS ? (int)pending : AGENT_HUB_SLOTS)) return false;
    for (int i = 0; i < count; ++i) {
        const cJSON *item = cJSON_GetArrayItem(slots, i);
        agent_hub_slot_t *slot = &out->slots[i];
        char kind[12];
        if (!cJSON_IsObject(item) || !read_portrait(item, "avatar", slot->avatar) ||
            !read_string(item, "peer", slot->peer, sizeof(slot->peer), true) ||
            !read_string(item, "agent", slot->role, sizeof(slot->role), false) ||
            !read_string(item, "kind", kind, sizeof(kind), true)) return false;
        read_visitor(item, &slot->visitor, sizeof(slot->peer));
        if (!strcmp(kind, "send")) slot->kind = HUB_SEND;
        else if (!strcmp(kind, "accept")) slot->kind = HUB_ACCEPT;
        else if (!strcmp(kind, "reply")) slot->kind = HUB_REPLY;
        else if (!strcmp(kind, "review")) slot->kind = HUB_REVIEW;
        else return false;
    }
    const cJSON *feed = cJSON_GetObjectItemCaseSensitive(hub, "feed");
    if (feed && !read_questions(out, feed)) return false;
    out->count = (uint8_t)count;
    out->pending = (uint16_t)pending;
    out->available = true;
    return true;
}

static bool has_escaped_nul(const char *json)
{
    while ((json = strchr(json, '\\')) != NULL) {
        if (!strncmp(++json, "u0000", 5)) return true;
        if (*json) ++json;
    }
    return false;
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

static bool decode_source(agent_model_t *model, const char *json_text, uint64_t now,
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
        timestamp->valuedouble <= JSON_SAFE_INTEGER_MAX && floor(timestamp->valuedouble) == timestamp->valuedouble;
    if (!valid) {
        cJSON_Delete(json);
        snprintf(error, cap, "Invalid source session arrays or timestamp");
        return false;
    }
    int count = AGENT_SESSION_COUNT + extra;
    /* The device owns two persistent buffers. Initialize only slots in this
     * frame and never carry optional fields over from a previous frame. */
    memset(model->sessions, 0, (size_t)count * sizeof(*model->sessions));
    model->selected = model->interaction_count = 0;
    memset(&model->daily_completed, 0, sizeof(model->daily_completed));
    memset(&model->daily_tokens, 0, sizeof(model->daily_tokens));
    memset(&model->hub, 0, sizeof(model->hub));
    memset(&model->token_history, 0, sizeof(model->token_history));
    model->session_count = (size_t)count;
    uint64_t generated = live ? (uint64_t)timestamp->valuedouble : 0;
    model->generated_at_ms = generated;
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
        /* Optional display metadata must not prevent a live status update. */
        read_string(item, "session_name", s->session_name, sizeof(s->session_name), false);
        read_tool_history(s, item);
        if (live) {
            uint64_t last;
            if (read_unsigned(cJSON_GetObjectItemCaseSensitive(item, "last_completed_ms"), &last) &&
                last <= generated + 5000) s->last_completed_ms = last;
            if (s->agent == AGENT_CLAUDE && cJSON_IsTrue(connected) && s->state != AGENT_OFFLINE)
                read_workers(s, cJSON_GetObjectItemCaseSensitive(item, "workers"));
        }
        s->connected = cJSON_IsTrue(connected);
        s->demo = !live;
        if (!s->connected) s->state = AGENT_OFFLINE;
        if (s->state == AGENT_OFFLINE) s->connected = false;
        if (s->connected) read_context(s, cJSON_GetObjectItemCaseSensitive(item, "context"));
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
    if (valid && live) {
        const cJSON *hub = cJSON_GetObjectItemCaseSensitive(json, "team");
        if (hub && !has_escaped_nul(json_text) && !read_hub(&model->hub, hub))
            memset(&model->hub, 0, sizeof(model->hub));
        read_daily_completed(&model->daily_completed, cJSON_GetObjectItemCaseSensitive(json, "daily_completed"));
        read_daily_tokens(&model->daily_tokens, cJSON_GetObjectItemCaseSensitive(json, "daily_tokens"));
        if (read_token_history(&model->token_history, cJSON_GetObjectItemCaseSensitive(json, "token_history")))
            model->token_history.available = true;
        else
            memset(&model->token_history, 0, sizeof(model->token_history));
        const cJSON *interactions = cJSON_GetObjectItemCaseSensitive(json, "interactions");
        if (interactions && !has_escaped_nul(json_text) && !read_interactions(model, interactions, now))
            memset(model->interactions, 0, sizeof(model->interactions));
    }
    cJSON_Delete(json);
    if (!valid) {
        snprintf(error, cap, "Invalid source: expected unique provider/session IDs, codex|claude, typed fields, UTF-8 and detail < 4096 bytes");
        return false;
    }
    if (generated_at_ms) *generated_at_ms = generated;
    return true;
}

bool agent_source_parse_live_frame(agent_model_t *scratch, const char *json_text, uint64_t now,
                                   uint64_t *generated_at_ms, char *error, size_t cap)
{
    return decode_source(scratch, json_text, now, true, generated_at_ms, error, cap);
}

bool agent_source_parse_json(agent_model_t *out, const char *json_text, uint64_t now,
                             bool live, uint64_t *generated_at_ms, char *error, size_t cap)
{
    /* File and public parser callers get an atomic replacement on success. */
#ifdef ESP_PLATFORM
    agent_model_t *model = heap_caps_calloc(1, sizeof(*model), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    agent_model_t *model = calloc(1, sizeof(*model));
#endif
    if (!model) {
        snprintf(error, cap, "Out of memory");
        return false;
    }
    bool valid = decode_source(model, json_text, now, live, generated_at_ms, error, cap);
    if (valid) *out = *model;
    free(model);
    return valid;
}

bool demo_source_load(agent_model_t *out, const char *path, uint64_t now, char *error, size_t cap)
{
    if (!agent_source_load_file(out, path, now, false, NULL, error, cap)) return false;
    /* Illustrative values for the demo mode. Live mode only uses bridge snapshots. */
    agent_token_history_t *history = &out->token_history;
    static const struct {
        char model[AGENT_TOKEN_MODEL_CAPACITY];
        uint8_t daily_k[AGENT_TOKEN_HISTORY_DAYS];
    } sample[] = {
        {"gpt-5.4", {
            11, 17, 30, 15, 0, 0, 23, 36, 31, 8, 20, 0, 4, 27, 47,
            39, 25, 34, 12, 0, 41, 37, 29, 57, 34, 13, 0, 36, 51, 27
        }},
        {"claude-opus-4-8", {
            4, 7, 11, 6, 2, 0, 9, 4, 15, 16, 8, 6, 0, 13, 21,
            11, 10, 16, 4, 0, 7, 21, 13, 14, 23, 4, 8, 12, 30, 19
        }},
        {"gpt-5.4-mini", {
            0, 1, 6, 1, 0, 0, 2, 5, 4, 1, 6, 0, 3, 3, 5,
            0, 7, 2, 4, 0, 0, 4, 3, 4, 1, 7, 1, 2, 3, 3
        }},
        {"claude-sonnet-4-6", {
            3, 0, 1, 0, 0, 0, 2, 3, 5, 0, 6, 4, 8, 0, 2,
            1, 7, 0, 1, 0, 4, 0, 6, 3, 2, 0, 0, 1, 0, 1
        }},
    };
    history->available = true;
    history->count = AGENT_TOKEN_HISTORY_DAYS;
    history->model_count = sizeof(sample) / sizeof(sample[0]);
    for (size_t i = 0; i < history->model_count; ++i)
        memcpy(history->models[i], sample[i].model, sizeof(history->models[i]));
    for (size_t i = 0; i < AGENT_TOKEN_HISTORY_DAYS; ++i) {
        agent_token_day_t *day = &history->days[i];
        snprintf(day->date, sizeof(day->date), "2026-11-%02u", (unsigned)i + 1);
        for (size_t j = 0; j < history->model_count; ++j) day->tokens[j] = sample[j].daily_k[i] * 1000;
    }
    return true;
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

static void demo_transition(demo_source_t *source, agent_session_t *session, const demo_step_t *step, uint64_t now)
{
    if (step->state != session->state) source->sound_events |= desk_sound_event(session->agent, step->state);
    /* A scripted step replaces the fixture's example command and its history. */
    session->tool_count = session->previous_count = session->changed_count = 0;
    session->last_tool[0] = 0;
    session->last_outcome = (agent_tool_outcome_t){0};
    agent_session_transition(session, step->state, step->action, step->detail, now);
}

void demo_source_tick(demo_source_t *source, agent_model_t *model, uint64_t now)
{
    if (!source->playing) return;
    for (unsigned i = 0; i < AGENT_SESSION_COUNT; ++i) {
        if (now < source->next_ms[i]) continue;
        source->phase[i] = (source->phase[i] + 1) % STEP_COUNT;
        demo_transition(source, &model->sessions[i], &steps[source->phase[i]], now);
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
    demo_transition(source, &model->sessions[selected], &steps[phase], now);
}
