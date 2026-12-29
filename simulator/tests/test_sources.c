#include "agent_model.h"
#include "demo_source.h"
#include "live_source.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#c); exit(1); } } while (0)
#define PATH "source-test-live.json"

static void record(FILE *file, const char *provider, const char *id, const char *state, unsigned elapsed)
{
    fprintf(file,"{\"agent\":\"%s\",\"session_id\":\"%s\",\"project\":\"demo\","
        "\"state\":\"%s\",\"action\":\"Bash\",\"detail\":\"tool event\","
        "\"connected\":true,\"demo\":false,\"elapsed_seconds\":%u}",provider,id,state,elapsed);
}

static void snapshot(uint64_t stamp, bool swapped, const char *provider, const char *state, unsigned elapsed)
{
    FILE *file=fopen(PATH,"wb"); CHECK(file);
    fprintf(file,"{\"generated_at_ms\":%llu,\"sessions\":[",(unsigned long long)stamp);
    record(file,swapped?"claude":"codex",swapped?"cl-1":"cx-1",swapped?state:"working",swapped?elapsed:20);
    fputc(',',file);
    record(file,swapped?"codex":provider,swapped?"cx-1":"cl-1",swapped?"working":state,swapped?20:elapsed);
    fputc(',',file); record(file,"claude","cl-2","offline",0);
    fputs("]}",file); fclose(file);
}

static void retained_snapshot(uint64_t stamp, unsigned extra, bool reverse, bool duplicate,
                              const char *completed, const char *tokens, const char *history)
{
    FILE *file = fopen(PATH, "wb");
    CHECK(file);
    fprintf(file, "{\"generated_at_ms\":%llu,\"sessions\":[", (unsigned long long)stamp);
    record(file, "codex", "cx-1", "working", 20);
    fputc(',', file);
    record(file, "claude", "cl-1", "waiting", 9);
    fputc(',', file);
    record(file, "claude", "cl-2", "offline", 0);
    fputs("],\"overflow_sessions\":[", file);
    for (unsigned index = 0; index < extra; ++index) {
        unsigned number = reverse ? extra - index - 1 : index;
        char id[32];
        snprintf(id, sizeof(id), "overflow-%u", number);
        if (index) fputc(',', file);
        record(file, "codex", duplicate && !index ? "cx-1" : id, number ? "working" : "done", 7);
    }
    fputc(']', file);
    if (completed) fprintf(file, ",\"daily_completed\":%s", completed);
    if (tokens) fprintf(file, ",\"daily_tokens\":%s", tokens);
    if (history) fprintf(file, ",\"token_history\":%s", history);
    fputc('}', file);
    fclose(file);
}

static void daily_completed_behavior(agent_model_t *model, agent_model_t *incoming)
{
    static const char *const invalid[] = {
        "null",
        "{\"date\":\"2025-02-29\",\"codex\":1,\"claude\":2}",
        "{\"date\":\"2024-04-31\",\"codex\":1,\"claude\":2}",
        "{\"date\":\"2024-2-29\",\"codex\":1,\"claude\":2}",
        "{\"date\":\"2024-02-29\",\"codex\":1}",
        "{\"date\":\"2024-02-29\",\"codex\":-1,\"claude\":2}",
        "{\"date\":\"2024-02-29\",\"codex\":1,\"claude\":2.5}",
        "{\"date\":\"2024-02-29\",\"codex\":4294967296,\"claude\":2}",
        "{\"date\":\"2024-02-29\",\"codex\":1,\"claude\":1e400}",
        "{\"date\":\"2024-02-29\",\"codex\":1,\"claude\":true}",
    };
    char error[512];
    live_source_t source;
    live_source_init(&source, model, 0);
    CHECK(!model->daily_completed.date[0]);
    unsigned extra = AGENT_SESSION_LIMIT - AGENT_SESSION_COUNT;
    retained_snapshot(100000, extra, false, false, "{\"date\":\"2024-02-29\",\"codex\":4294967295,\"claude\":0}", NULL, NULL);
    CHECK(live_source_tick(&source, model, PATH, 0, 100000, error, sizeof(error)));
    CHECK(agent_model_session_count(model) == AGENT_SESSION_LIMIT);
    CHECK(!strcmp(model->daily_completed.date, "2024-02-29"));
    CHECK(model->daily_completed.counts[AGENT_CODEX] == UINT32_MAX);
    CHECK(model->daily_completed.counts[AGENT_CLAUDE] == 0);
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        uint64_t generated;
        uint64_t now = (i + 1) * 1000;
        retained_snapshot(100000 + now, 0, false, false, invalid[i], NULL, NULL);
        CHECK(agent_source_load_file(incoming, PATH, now, true, &generated, error, sizeof(error)));
        CHECK(!incoming->daily_completed.date[0]);
        CHECK(live_source_accept(&source, model, incoming, generated, 0, now));
        CHECK(!strcmp(model->daily_completed.date, "2024-02-29"));
        CHECK(model->daily_completed.counts[AGENT_CODEX] == UINT32_MAX);
    }
    snapshot(120000, false, "claude", "done", 21);
    CHECK(live_source_tick(&source, model, PATH, 20000, 120000, error, sizeof(error)));
    CHECK(model->sessions[1].state == AGENT_DONE && !strcmp(model->daily_completed.date, "2024-02-29"));
    CHECK(live_source_expire(&source, model, 35000));
    CHECK(model->sessions[1].state == AGENT_OFFLINE && model->daily_completed.counts[AGENT_CODEX] == UINT32_MAX);

    retained_snapshot(136000, 0, false, false, "{\"date\":\"2024-03-01\",\"codex\":0,\"claude\":7}", NULL, NULL);
    CHECK(live_source_tick(&source, model, PATH, 36000, 136000, error, sizeof(error)));
    CHECK(!strcmp(model->daily_completed.date, "2024-03-01"));
    CHECK(model->daily_completed.counts[AGENT_CODEX] == 0 && model->daily_completed.counts[AGENT_CLAUDE] == 7);
    retained_snapshot(135000, 0, false, false, "{\"date\":\"2024-02-29\",\"codex\":1,\"claude\":2}", NULL, NULL);
    CHECK(!live_source_tick(&source, model, PATH, 37000, 137000, error, sizeof(error)));
    CHECK(!strcmp(model->daily_completed.date, "2024-03-01"));
}

static void daily_tokens_behavior(agent_model_t *model, agent_model_t *incoming)
{
    static const char *const invalid[] = {
        NULL,
        "null",
        "{\"total\":12}",
        "{\"date\":\"2025-02-29\",\"total\":12}",
        "{\"date\":\"2024-02-29\"}",
        "{\"date\":\"2024-02-29\",\"total\":\"12\"}",
        "{\"date\":\"2024-02-29\",\"total\":true}",
        "{\"date\":\"2024-02-29\",\"total\":-1}",
        "{\"date\":\"2024-02-29\",\"total\":2.5}",
        "{\"date\":\"2024-02-29\",\"total\":1e400}",
        "{\"date\":\"2024-02-29\",\"total\":9007199254740992}",
    };
    const uint64_t maximum = UINT64_C(9007199254740991);
    char error[512];
    live_source_t source;
    live_source_init(&source, model, 0);
    CHECK(!model->daily_tokens.date[0]);
    retained_snapshot(100000, 0, false, false, NULL, "{\"date\":\"2024-02-29\",\"total\":9007199254740991}", NULL);
    CHECK(live_source_tick(&source, model, PATH, 0, 100000, error, sizeof(error)));
    CHECK(!strcmp(model->daily_tokens.date, "2024-02-29") && model->daily_tokens.total == maximum);
    CHECK(!model->daily_completed.date[0]);

    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        uint64_t generated;
        uint64_t now = (i + 1) * 1000;
        retained_snapshot(100000 + now, 0, false, false,
                          "{\"date\":\"2024-03-01\",\"codex\":1,\"claude\":2}", invalid[i], NULL);
        CHECK(agent_source_load_file(incoming, PATH, now, true, &generated, error, sizeof(error)));
        CHECK(!incoming->daily_tokens.date[0]);
        CHECK(live_source_accept(&source, model, incoming, generated, 0, now));
        CHECK(!strcmp(model->daily_tokens.date, "2024-02-29") && model->daily_tokens.total == maximum);
        CHECK(!strcmp(model->daily_completed.date, "2024-03-01"));
    }
    CHECK(live_source_expire(&source, model, 30000));
    CHECK(!model->sessions[0].connected && model->daily_tokens.total == maximum);

    retained_snapshot(131000, 0, false, false, "null", "{\"date\":\"2024-03-01\",\"total\":0}", NULL);
    CHECK(live_source_tick(&source, model, PATH, 31000, 131000, error, sizeof(error)));
    CHECK(!strcmp(model->daily_tokens.date, "2024-03-01") && model->daily_tokens.total == 0);
    CHECK(model->daily_completed.counts[AGENT_CLAUDE] == 2);
    retained_snapshot(130000, 0, false, false, NULL, "{\"date\":\"2024-02-29\",\"total\":5}", NULL);
    CHECK(!live_source_tick(&source, model, PATH, 32000, 132000, error, sizeof(error)));
    CHECK(!strcmp(model->daily_tokens.date, "2024-03-01") && model->daily_tokens.total == 0);
}

static void token_history_behavior(agent_model_t *model, agent_model_t *incoming)
{
    static const char valid[] = "{\"models\":[\"gpt-5.6\",\"claude-sonnet-4-6\",\"\",\"*\"],\"days\":["
                                "{\"date\":\"2024-02-29\",\"tokens\":[9007199254740991,9,4,7]},"
                                "{\"date\":\"2024-03-01\",\"tokens\":[23,0,0,6]}]}";
    static const char *const invalid[] = {
        NULL,
        "null",
        "{\"models\":[\"gpt-5.6\",\"gpt-5.6\"],\"days\":[]}",
        "{\"models\":[true],\"days\":[]}",
        "{\"models\":[\"invalid model id\"],\"days\":[]}",
        "{\"models\":[\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"],\"days\":[]}",
        "{\"models\":[\"gpt-5.6\"],\"days\":[{\"date\":\"2025-02-29\",\"tokens\":[9]}]}",
        "{\"models\":[\"gpt-5.6\"],\"days\":[{\"date\":\"2024-02-29\",\"tokens\":[-1]}]}",
        "{\"models\":[\"gpt-5.6\"],\"days\":[{\"date\":\"2024-02-29\",\"tokens\":[9007199254740992]}]}",
        "{\"models\":[\"gpt-5.6\"],\"days\":[{\"date\":\"2024-03-01\",\"tokens\":[9,4]}]}",
        "{\"models\":[\"gpt-5.6\",\"claude-sonnet-4-6\"],\"days\":["
         "{\"date\":\"2024-02-29\",\"tokens\":[7,25]},{\"date\":\"2024-03-01\",\"tokens\":[9]}]}",
        "{\"models\":[\"gpt-5.6\"],\"days\":[{\"date\":\"2024-03-01\",\"tokens\":[9]},"
         "{\"date\":\"2024-02-29\",\"tokens\":[4]}]}",
        "{\"models\":[\"gpt-5.6\"],\"days\":[{\"date\":\"2024-03-01\",\"tokens\":[9]},"
         "{\"date\":\"2024-03-01\",\"tokens\":[4]}]}",
    };
    live_source_t source;
    char error[512];
    live_source_init(&source, model, 0);
    CHECK(!model->token_history.available);
    retained_snapshot(100000, 0, false, false, NULL, NULL, valid);
    CHECK(live_source_tick(&source, model, PATH, 0, 100000, error, sizeof(error)));
    const agent_token_history_t *history = &model->token_history;
    CHECK(history->available && history->count == 2 && history->model_count == 4);
    CHECK(!strcmp(history->models[0], "gpt-5.6") && !strcmp(history->models[1], "claude-sonnet-4-6"));
    CHECK(!history->models[2][0] && !strcmp(history->models[3], "*"));
    CHECK(!strcmp(history->days[0].date, "2024-02-29"));
    CHECK(history->days[0].tokens[0] == UINT64_C(9007199254740991));
    CHECK(history->days[0].tokens[1] == 9 && history->days[0].tokens[2] == 4 && history->days[0].tokens[3] == 7);
    CHECK(!strcmp(history->days[1].date, "2024-03-01"));
    CHECK(history->days[1].tokens[0] == 23 && history->days[1].tokens[1] == 0 && history->days[1].tokens[3] == 6);

    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        uint64_t generated;
        uint64_t now = (i + 1) * 1000;
        retained_snapshot(100000 + now, 0, false, false, NULL, NULL, invalid[i]);
        CHECK(agent_source_load_file(incoming, PATH, now, true, &generated, error, sizeof(error)));
        CHECK(!incoming->token_history.available && !incoming->token_history.count && !incoming->token_history.model_count);
        CHECK(live_source_accept(&source, model, incoming, generated, 0, now));
        CHECK(history->available && history->count == 2 && history->model_count == 4);
        CHECK(history->days[1].tokens[0] == 23);
    }
    CHECK(live_source_expire(&source, model, 30000));
    CHECK(!model->sessions[0].connected && history->count == 2);
    retained_snapshot(131000, 0, false, false, NULL, NULL, "{\"models\":[],\"days\":[]}");
    CHECK(live_source_tick(&source, model, PATH, 31000, 131000, error, sizeof(error)));
    CHECK(history->available && history->count == 0 && history->model_count == 0);
    retained_snapshot(130000, 0, false, false, NULL, NULL, valid);
    CHECK(!live_source_tick(&source, model, PATH, 32000, 132000, error, sizeof(error)));
    CHECK(history->available && history->count == 0 && history->model_count == 0);
}

static void interaction_snapshot(uint64_t stamp, const char *interactions)
{
    FILE *file = fopen(PATH, "wb");
    CHECK(file);
    fprintf(file, "{\"generated_at_ms\":%llu,\"sessions\":[", (unsigned long long)stamp);
    record(file, "codex", "cx-1", "working", 20);
    fputc(',', file);
    record(file, "claude", "claude-0123456789abcdef01234567", "waiting", 9);
    fputc(',', file);
    record(file, "claude", "cl-2", "offline", 0);
    fprintf(file, "],\"interactions\":%s}", interactions);
    fclose(file);
}

static void interaction_behavior(agent_model_t *model)
{
    const char approval[] = "{\"kind\":\"approval\",\"id\":\"0123456789abcdef0123456789abcdef\","
        "\"session_id\":\"claude-0123456789abcdef01234567\",\"project\":\"demo\",\"tool\":\"Bash\",\"detail\":\"echo test\"}";
    const char question[] = "{\"kind\":\"question\",\"id\":\"0123456789abcdef0123456789abcdee\","
        "\"session_id\":\"claude-0123456789abcdef01234567\",\"project\":\"demo\",\"questions\":["
        "{\"text\":\"Choose colors\",\"multi_select\":true,\"options\":[{\"label\":\"Red\",\"description\":\"Warm\"},"
        "{\"label\":\"Blue\"}]}]}";
    char interactions[sizeof(approval) + sizeof(question) + 128], error[512];
    live_source_t source;
    live_source_init(&source, model, 0);
    snprintf(interactions, sizeof(interactions), "[%s,%s]", approval, question);
    interaction_snapshot(100000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 0, 100000, error, sizeof(error)));
    CHECK(model->interaction_count == 2 && !model->interactions[0].is_question);
    CHECK(!model->interactions[0].expires_ms && !model->interactions[0].preview[0]);
    CHECK(!strcmp(model->interactions[0].detail, "echo test"));
    CHECK(model->interactions[1].is_question && model->interactions[1].question_count == 1);
    const agent_interaction_question_t *parsed = &model->interactions[1].questions[0];
    CHECK(parsed->multi_select && parsed->option_count == 2 && !strcmp(parsed->options[0].description, "Warm"));
    CHECK(!strcmp(parsed->options[1].label, "Blue") && !parsed->options[1].description[0]);
    CHECK(live_source_expire(&source, model, AGENT_LIVE_STALE_MS) && !model->interaction_count);

    snprintf(interactions, sizeof(interactions), "[%s,%s]", approval, approval);
    interaction_snapshot(111000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 11000, 111000, error, sizeof(error)));
    CHECK(!model->interaction_count && model->sessions[1].state == AGENT_WAITING);

    snprintf(interactions, sizeof(interactions), "[%s,{\"id\":\"invalid\"}]", approval);
    interaction_snapshot(112000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 12000, 112000, error, sizeof(error)));
    CHECK(!model->interaction_count && model->sessions[1].connected);

    const char *command = strstr(approval, "echo test");
    CHECK(command);
    snprintf(interactions, sizeof(interactions), "[%.*secho test\\u0000hidden\"}]",
             (int)(command - approval), approval);
    interaction_snapshot(112500, interactions);
    CHECK(live_source_tick(&source, model, PATH, 12500, 112500, error, sizeof(error)));
    CHECK(!model->interaction_count && model->sessions[1].connected);

    snprintf(interactions, sizeof(interactions), "[%s]", approval);
    interaction_snapshot(113000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 13000, 113000, error, sizeof(error)));
    CHECK(model->interaction_count == 1);
    snapshot(114000, false, "claude", "waiting", 0);
    CHECK(live_source_tick(&source, model, PATH, 14000, 114000, error, sizeof(error)));
    CHECK(!model->interaction_count);

    /* A relative lifetime loses transport age. Neither a newer heartbeat with
     * a longer TTL nor an older bridge without the field may extend it. */
    snprintf(interactions, sizeof(interactions), "[{\"remaining_ms\":2500,\"preview\":\"echo test\",%s,%s]",
             approval + 1, question);
    interaction_snapshot(115000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 15500, 115500, error, sizeof(error)));
    CHECK(model->interaction_count == 2 && model->interactions[0].expires_ms == 17500);
    CHECK(!strcmp(model->interactions[0].preview, "echo test"));
    interaction_snapshot(116000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 16000, 116000, error, sizeof(error)));
    CHECK(model->interactions[0].expires_ms == 17500);
    snprintf(interactions, sizeof(interactions), "[%s,%s]", question, approval);
    interaction_snapshot(117000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 17000, 117000, error, sizeof(error)));
    CHECK(model->interactions[1].expires_ms == 17500 && !model->interactions[0].expires_ms);
    CHECK(!live_source_expire(&source, model, 17499));
    CHECK(live_source_expire(&source, model, 17500));
    CHECK(model->interaction_count == 1 && model->interactions[0].is_question && model->sessions[1].connected);

    snprintf(interactions, sizeof(interactions), "[{\"remaining_ms\":200,%s,%s]", approval + 1, question);
    interaction_snapshot(118000, interactions);
    CHECK(live_source_tick(&source, model, PATH, 18200, 118200, error, sizeof(error)));
    CHECK(model->interaction_count == 1 && model->interactions[0].is_question);
    const char *bad_ttl[] = {"0", "-1", "0.5", "25001", "null", "\"500\""};
    for (size_t i = 0; i < sizeof(bad_ttl) / sizeof(bad_ttl[0]); ++i) {
        snprintf(interactions, sizeof(interactions), "[{\"remaining_ms\":%s,%s]", bad_ttl[i], approval + 1);
        uint64_t now = 19000 + 1000 * i;
        interaction_snapshot(100000 + now, interactions);
        CHECK(live_source_tick(&source, model, PATH, now, 100000 + now, error, sizeof(error)));
        CHECK(!model->interaction_count && model->sessions[1].connected);
    }
}

static void tool_history(agent_model_t *model)
{
    char error[256];
    const char json[] = "{\"generated_at_ms\":100000,\"sessions\":["
        "{\"agent\":\"codex\",\"session_id\":\"cx-1\",\"state\":\"working\",\"connected\":true,\"demo\":false,"
        "\"context\":{\"samples\":[93,15],\"compacting\":false,\"before\":93,\"after\":15},"
        "\"tool_count\":9,\"last_tool\":\"Bash\",\"changed_files\":[\"ignored.py\"]},"
        "{\"agent\":\"claude\",\"session_id\":\"cl-1\",\"state\":\"working\",\"connected\":true,\"demo\":false,"
        "\"tool_count\":6,\"last_tool\":\"Bash\",\"detail\":\"git status\","
        "\"last_outcome\":{\"status\":\"failed\",\"duration_ms\":3518},"
        "\"changed_files\":[\"src/测试.c\",\"src/main.c\"],\"previous_tools\":["
        "{\"name\":\"Edit\",\"preview\":\"src/测试.c\",\"outcome\":{\"status\":\"ok\",\"duration_ms\":0}},"
        "{\"name\":\"AskUserQuestion\",\"outcome\":{\"status\":\"ok\",\"duration_ms\":-1}}],"
        "\"last_completed_ms\":99000,\"context\":{\"samples\":[0,80,20],\"compacting\":false,\"before\":80,\"after\":20},"
        "\"workers\":[{\"id\":\"a0123456789abcdef1234567\",\"role\":\"Explore\",\"state\":\"thinking\","
        "\"tool\":\"Read\",\"preview\":\"src/main.c\",\"elapsed_seconds\":17}]},"
        "{\"agent\":\"claude\",\"session_id\":\"cl-2\",\"state\":\"done\",\"connected\":true,\"demo\":false,"
        "\"workers\":[{\"id\":\"bad\"}],\"context\":{\"samples\":[101],\"compacting\":false},"
        "\"changed_files\":[\"part.c\",false],\"last_outcome\":{\"status\":\"other\",\"duration_ms\":16},"
        "\"tool_count\":1,\"last_tool\":\"Read\",\"previous_tools\":[{\"name\":\"Write\"}]}]}";
    CHECK(agent_source_parse_json(model, json, 100, true, NULL, error, sizeof(error)));
    const agent_session_t *session = &model->sessions[1];
    CHECK(!model->sessions[0].tool_count && !model->sessions[0].last_tool[0]);
    CHECK(model->sessions[0].context.count == 2 && model->sessions[0].context.samples[1] == 15 &&
          model->sessions[0].context.has_after && model->sessions[0].context.before == 93);
    CHECK(session->tool_count == 6 && !strcmp(session->last_tool, "Bash") && session->previous_count == 2);
    CHECK(session->changed_count == 2 && !strcmp(session->changed_files[0], "src/测试.c"));
    CHECK(!model->sessions[0].changed_count && !model->sessions[2].changed_count);
    CHECK(session->last_outcome.status == AGENT_RESULT_FAILED && session->last_outcome.duration_known &&
          session->last_outcome.duration_ms == 3518);
    CHECK(session->previous_tools[0].outcome.status == AGENT_RESULT_OK &&
          session->previous_tools[0].outcome.duration_known && !session->previous_tools[0].outcome.duration_ms);
    CHECK(!session->previous_tools[1].outcome.duration_known);
    CHECK(model->sessions[2].last_outcome.status == AGENT_RESULT_UNKNOWN);
    CHECK(session->context.count == 3 && session->context.samples[0] == 0 && session->context.has_after &&
          session->context.before == 80 && session->context.after == 20);
    CHECK(session->worker_count == 1 && !strcmp(session->workers[0].role, "Explore") &&
          !strcmp(session->workers[0].preview, "src/main.c") && session->workers[0].elapsed_seconds == 17);
    CHECK(session->last_completed_ms == 99000 && model->generated_at_ms == 100000);
    CHECK(!model->sessions[2].context.count && !model->sessions[2].worker_count);
    CHECK(!strcmp(session->previous_tools[0].preview, "src/测试.c") && !session->previous_tools[1].preview[0]);
    CHECK(model->sessions[2].tool_count == 1 && !model->sessions[2].previous_count);
    char invalid[sizeof(json)];
    strcpy(invalid, json);
    *strstr(invalid, "6,") = '0';
    CHECK(agent_source_parse_json(model, invalid, 100, true, NULL, error, sizeof(error)));
    CHECK(!session->tool_count && !session->last_tool[0] && !session->previous_count && !strcmp(session->detail, "git status"));
    CHECK(!session->changed_count && session->last_outcome.status == AGENT_RESULT_UNKNOWN);

    const char log_sample[] = "{\"generated_at_ms\":100000,\"sessions\":["
        "{\"agent\":\"codex\",\"session_id\":\"cx-1\",\"state\":\"working\",\"connected\":true,\"demo\":false,"
        "\"context\":{\"tokens\":70000,\"peak\":70000,\"trend_hex\":\"64\",\"compacting\":false}},"
        "{\"agent\":\"claude\",\"session_id\":\"cl-1\",\"state\":\"done\",\"connected\":true,\"demo\":false,"
        "\"context\":{\"tokens\":70200,\"peak\":108000,\"trend_hex\":\"1a6441\",\"compacting\":false}},"
        "{\"agent\":\"claude\",\"session_id\":\"cl-2\",\"state\":\"working\",\"connected\":true,\"demo\":false,"
        "\"context\":{\"tokens\":40,\"peak\":30,\"trend_hex\":\"64\",\"compacting\":false}}]}";
    CHECK(agent_source_parse_json(model, log_sample, 200, true, NULL, error, sizeof(error)));
    CHECK(!model->sessions[0].context.tokens && !model->sessions[2].context.count);
    CHECK(session->context.tokens == 70200 && session->context.peak == 108000 &&
          session->context.count == 3 && session->context.samples[0] == 26 && session->context.samples[1] == 100 &&
          session->context.samples[2] == 65 && !session->context.has_before);
    CHECK(sizeof(agent_context_t) <= 24);
    const char *malformed[] = {"", "0", "640", "6465", "0g", "64000000000000000000000000"};
    const char *trend = strstr(log_sample, "1a6441");
    CHECK(trend);
    for (size_t i = 0; i < sizeof(malformed) / sizeof(malformed[0]); ++i) {
        char broken[sizeof(log_sample) + 32];
        snprintf(broken, sizeof(broken), "%.*s%s%s", (int)(trend - log_sample), log_sample,
                 malformed[i], trend + 6);
        CHECK(agent_source_parse_live_frame(model, broken, 205, NULL, error, sizeof(error)));
        CHECK(!session->context.count && !session->context.tokens);
    }
    CHECK(agent_source_parse_json(model, json, 210, true, NULL, error, sizeof(error)));
    CHECK(!session->context.tokens && !session->context.peak && session->context.has_after);
}

static void staged_live_frames(agent_model_t *active, agent_model_t *scratch)
{
    const char *full = "{\"generated_at_ms\":100000,\"sessions\":["
        "{\"agent\":\"codex\",\"session_id\":\"cx\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"cc\",\"state\":\"working\",\"connected\":true,\"demo\":false,"
        "\"last_tool\":\"Edit\",\"tool_count\":2,\"changed_files\":[\"src/view.c\"]},"
        "{\"agent\":\"claude\",\"session_id\":\"cl\",\"state\":\"idle\",\"connected\":true,\"demo\":false}],"
        "\"overflow_sessions\":[{\"agent\":\"claude\",\"session_id\":\"extra\",\"state\":\"thinking\","
        "\"connected\":true,\"demo\":false}],\"interactions\":[{\"kind\":\"approval\","
        "\"id\":\"0123456789abcdef0123456789abcdef\",\"session_id\":\"claude-0123456789abcdef01234567\","
        "\"tool\":\"Bash\",\"project\":\"demo\",\"detail\":\"git status\",\"remaining_ms\":5000}]}";
    const char *small = "{\"generated_at_ms\":101000,\"sessions\":["
        "{\"agent\":\"claude\",\"session_id\":\"cc\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"codex\",\"session_id\":\"cx\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"cl\",\"state\":\"done\",\"connected\":true,\"demo\":false}]}";
    char invalid[1024], error[256];
    snprintf(invalid, sizeof(invalid), "%s", small);
    *strstr(invalid, "done") = 'z';
    uint64_t generated;
    live_source_t live;
    live_source_init(&live, active, 0);
    memset(scratch, 0xa5, sizeof(*scratch));
    CHECK(agent_source_parse_live_frame(scratch, full, 10, &generated, error, sizeof(error)));
    CHECK(live_source_accept(&live, active, scratch, generated, 0, 10));
    active->selected = 1;
    CHECK(active->session_count == 4 && active->interaction_count == 1 && active->sessions[1].changed_count == 1);
    CHECK(!active->interactions[0].is_question && !active->interactions[0].question_count);
    CHECK(active->interactions[0].expires_ms == 5010 && !active->interactions[1].id[0]);
    CHECK(!active->sessions[4].session_id[0] && !active->token_history.available);
    CHECK(!agent_source_parse_live_frame(scratch, invalid, 20, &generated, error, sizeof(error)));
    CHECK(active->session_count == 4 && active->interactions[0].expires_ms == 5010);
    CHECK(agent_source_parse_live_frame(scratch, small, 30, &generated, error, sizeof(error)));
    CHECK(!live_source_accept(&live, active, scratch, 99999, 0, 30));
    CHECK(active->sessions[1].changed_count == 1 && active->interaction_count == 1);
    CHECK(live_source_accept(&live, active, scratch, generated, 0, 30));
    CHECK(active->selected == 0 && active->session_count == 3 && !active->interaction_count);
    CHECK(!active->sessions[3].session_id[0] && !active->interactions[0].detail[0]);
    CHECK(!active->sessions[0].changed_count && !active->sessions[1].changed_count && !active->sessions[1].last_tool[0]);
}

static void hub_frames(agent_model_t *model, agent_model_t *scratch)
{
    char frame[2048], error[160], pixels[257];
    memset(pixels, '5', 256);
    pixels[0] = 'a';
    pixels[256] = '\0';
    snprintf(frame, sizeof(frame), "{\"generated_at_ms\":120000,\"sessions\":["
        "{\"agent\":\"claude\",\"session_id\":\"cc\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"codex\",\"session_id\":\"cx\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"cl\",\"state\":\"done\",\"connected\":true,\"demo\":false}],"
        "\"team\":{\"v\":1,\"pending\":1,\"slots\":[{\"kind\":\"reply\",\"peer\":\"Lin\","
        "\"agent\":\"Demo\",\"avatar\":\"%s\"}]}}", pixels);
    live_source_t live;
    uint64_t generated;
    live_source_init(&live, model, 0);
    CHECK(agent_source_parse_live_frame(scratch, frame, 10, &generated, error, sizeof(error)));
    CHECK(live_source_accept(&live, model, scratch, generated, 0, 10));
    CHECK(model->hub.available && model->hub.pending == 1 && model->hub.count == 1);
    CHECK(model->hub.slots[0].kind == HUB_REPLY && !strcmp(model->hub.slots[0].role, "Demo"));
    CHECK(model->hub.slots[0].avatar[0] == 0xa5 && !model->interaction_count);
    *strstr(frame, "reply") = 'z';
    CHECK(agent_source_parse_live_frame(scratch, frame, 11, &generated, error, sizeof(error)));
    CHECK(!scratch->hub.available && scratch->sessions[0].connected);
    *strstr(frame, "zeply") = 'r';
    *strstr(frame, "a5555") = 'g';
    CHECK(agent_source_parse_live_frame(scratch, frame, 12, &generated, error, sizeof(error)));
    CHECK(!scratch->hub.available && !scratch->interaction_count);
    CHECK(live_source_expire(&live, model, 11000));
    CHECK(!model->hub.available && !model->hub.count);

    /* The optional feed must fail closed, without invalidating ordinary local sessions. */
    const char *with_feed = "{\"generated_at_ms\":131000,\"sessions\":["
        "{\"agent\":\"claude\",\"session_id\":\"cc\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"qa\",\"state\":\"done\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"pr\",\"state\":\"idle\",\"connected\":true,\"demo\":false}],"
        "\"team\":{\"v\":1,\"pending\":0,\"slots\":[],\"feed\":{\"stream\":\"1111111111111111\","
        "\"notice\":\"2222222222222222\",\"in\":[{\"key\":\"3333333333333333\","
        "\"stage\":\"working\",\"peer\":\"Lin\",\"agent\":\"QA\",\"topic\":\"%s\",\"avatar\":\"%s\"}],"
        "\"out\":[{\"key\":\"%s\",\"stage\":\"%s\",\"peer\":\"Jo\",\"agent\":\"\","
        "\"topic\":\"What time?\",\"avatar\":\"%s\"}]}}}";
    const char *cases[][3] = {
        {"A short title", "2222222222222222", "replied"},
        {"Too long.....................................................", "2222222222222222", "done"},
        {"Bad\\nline", "2222222222222222", "done"},
        {"Bad\\u202eorder", "2222222222222222", "done"},
        {"Duplicate marker", "3333333333333333", "done"},
        {"Short marker", "aa", "done"},
        {"Unknown stage", "2222222222222222", "typo"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        int n = snprintf(frame, sizeof(frame), with_feed, cases[i][0], pixels, cases[i][1], cases[i][2], pixels);
        CHECK(n > 0 && (size_t)n < sizeof(frame));
        CHECK(agent_source_parse_live_frame(scratch, frame, 20, &generated, error, sizeof(error)));
        CHECK(scratch->sessions[0].connected && !scratch->interaction_count);
        if (i) {
            CHECK(!scratch->hub.available && !scratch->hub.stream[0]);
            CHECK(!scratch->hub.rows[HUB_IN][0].topic[0] && !scratch->hub.size[HUB_OUT]);
        } else {
            CHECK(scratch->hub.available && scratch->hub.size[HUB_IN] == 1 && scratch->hub.size[HUB_OUT] == 1);
            CHECK(scratch->hub.rows[HUB_IN][0].stage == HUB_WORKING);
            CHECK(scratch->hub.rows[HUB_OUT][0].stage == HUB_REPLIED);
            CHECK(!scratch->hub.rows[HUB_OUT][0].role[0]);
            CHECK(!strcmp(scratch->hub.rows[HUB_OUT][0].key, scratch->hub.notice));
        }
    }
}

static void draft_frames(agent_model_t *model)
{
    char error[256], pixels[257];
    memset(pixels, 'c', 256);
    pixels[256] = '\0';
    static char frame[32768], text[16007];
    const char *form =
        "{\"generated_at_ms\":1234,\"sessions\":["
        "{\"agent\":\"claude\",\"session_id\":\"aa\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"bb\",\"state\":\"idle\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"cc\",\"state\":\"idle\",\"connected\":true,\"demo\":false}],"
        "\"team\":{\"v\":1,\"pending\":0,\"slots\":[],\"feed\":{\"stream\":\"1111111111111111\","
        "\"notice\":\"\", \"%s\":[{\"key\":\"3333333333333333\",\"agent\":\"A\","
        "\"stage\":\"%s\",\"peer\":\"Lin\",\"topic\":\"Short\",\"avatar\":\"%s\","
        "\"op\":{\"action\":\"%s\",\"ticket\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}}],\"%s\":[],"
        "\"review\":{\"ticket\":\"%s\",\"send\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\","
        "\"answer\":\"%s\",\"source\":\"Docs\"}}}}";
    const char *cases[][5] = {
        {"in","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","A\\nB\\tC"},
        {"in","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab","mismatch"},
        {"in","working","review","aa","short"},
        {"in","working","start","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","wrong action"},
        {"in","open","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","not read"},
        {"out","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","outgoing"},
        {"in","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","hidden\\u0000tail"},
        {"in","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","invalid\\u202e"},
        {"in","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",""},
        {"in","working","review","aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",NULL},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const char *const *v = cases[i];
        memset(text, 'x', 4001);
        text[4001] = '\0';
        int n = snprintf(frame, sizeof(frame), form, v[0], v[1], pixels, v[2],
                         !strcmp(v[0],"in") ? "out" : "in", v[3], v[4] ? v[4] : text);
        CHECK(n > 0 && (size_t)n < sizeof(frame));
        CHECK(agent_source_parse_live_frame(model, frame, 40, NULL, error, sizeof(error)));
        CHECK(model->sessions[0].connected);
        if (!i) {
            CHECK(model->hub.available && !strcmp(model->hub.review.answer, "A\nB\tC"));
            CHECK(agent_hub_allows(&model->hub, model->hub.review.send, "send"));
            CHECK(!agent_hub_allows(&model->hub, model->hub.review.ticket, "send"));
        } else CHECK(!model->hub.available && !model->hub.review.send[0]);
    }
    for (int i = 0; i < 4000; ++i) memcpy(text + 4 * i, "\xf0\x9f\x8c\x99", 4);
    text[16000] = '\0';
    snprintf(frame, sizeof(frame), form, "in", "working", pixels, "review", "out", cases[0][3], text);
    CHECK(agent_source_parse_live_frame(model, frame, 50, NULL, error, sizeof(error)));
    CHECK(model->hub.available && !strcmp(model->hub.review.answer, text));
}

int main(void)
{
    static agent_model_t model, original;
    char error[512];
    live_source_t source;
    draft_frames(&original);
    hub_frames(&model, &original);
    staged_live_frames(&model, &original);
    tool_history(&model);
    CHECK(demo_source_load(&model, AGENT_MIXED_FIXTURE, 100, error, sizeof(error)));
    CHECK(agent_model_session_count(&model) == AGENT_SESSION_COUNT);
    CHECK(model.sessions[0].agent==AGENT_CODEX && model.sessions[1].agent==AGENT_CLAUDE);
    CHECK(model.sessions[1].demo && !strcmp(agent_provider_name(model.sessions[1].agent),"Claude Code"));
    CHECK(!model.sessions[0].session_name[0]);
    CHECK(model.sessions[0].context.count == 10 && model.sessions[0].context.after == 15);
    CHECK(!strcmp(agent_session_label(&model.sessions[1]), "界面布局"));
    CHECK(model.sessions[1].context.count == 7 && model.sessions[1].previous_count == 3);
    CHECK(model.sessions[1].context.tokens == 70200 && model.sessions[1].context.peak == 112300);
    CHECK(model.sessions[1].context.samples[6] == 63);
    CHECK(!model.sessions[2].context.count);
    demo_source_t demo;
    demo_source_init(&demo, &model, 100);
    model.selected = 1;
    demo_source_set_state(&demo, &model, AGENT_THINKING, 200);
    CHECK(!model.sessions[1].tool_count && !model.sessions[1].previous_count && !model.sessions[1].changed_count);
    CHECK(!model.sessions[1].last_tool[0] && model.sessions[1].context.count == 7);
    agent_kind_t provider=AGENT_CODEX;
    CHECK(!agent_provider_parse("unknown",&provider) && provider==AGENT_CODEX);

    const char named[] = "{\"generated_at_ms\":100000,\"sessions\":["
        "{\"agent\":\"codex\",\"session_id\":\"cx-1\",\"project\":\"workspace\",\"session_name\":\"Desk / tests\","
        "\"state\":\"working\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"cl-1\",\"project\":\"workspace\",\"session_name\":42,"
        "\"state\":\"working\",\"connected\":true,\"demo\":false},"
        "{\"agent\":\"claude\",\"session_id\":\"cl-2\",\"project\":\"workspace\","
        "\"state\":\"idle\",\"connected\":true,\"demo\":false}]}";
    CHECK(agent_source_parse_json(&model, named, 100, true, NULL, error, sizeof(error)));
    CHECK(!strcmp(model.sessions[0].session_name, "Desk / tests"));
    CHECK(!strcmp(model.sessions[0].project, "workspace"));
    CHECK(!model.sessions[1].session_name[0] && !model.sessions[2].session_name[0]);

    live_source_init(&source,&model,100);
    for (unsigned i=0;i<AGENT_SESSION_COUNT;++i)
        CHECK(!model.sessions[i].connected && !model.sessions[i].demo && !model.sessions[i].elapsed_known);
    snapshot(100000,false,"claude","waiting",7);
    CHECK(live_source_tick(&source,&model,PATH,100,100000,error,sizeof(error)));
    CHECK(model.sessions[1].agent==AGENT_CLAUDE && model.sessions[1].state==AGENT_WAITING);
    CHECK(agent_session_elapsed(&model.sessions[1],600)==7500);
    model.selected=1;
    original=model;
    /* Same generation is not re-anchored and cannot rewind elapsed time. */
    CHECK(!live_source_tick(&source,&model,PATH,600,100500,error,sizeof(error)));
    CHECK(!memcmp(&model,&original,sizeof(model)));
    snapshot(101000,true,"claude","waiting",8);
    CHECK(live_source_tick(&source,&model,PATH,1100,101000,error,sizeof(error)));
    CHECK(model.selected==0 && !strcmp(model.sessions[0].session_id,"cl-1"));
    CHECK(model.sessions[0].elapsed_ms==8000);
    /* Unknown providers and partial writes leave a still-fresh model intact. */
    original=model;
    snapshot(102000,false,"unknown","working",9);
    CHECK(!live_source_tick(&source,&model,PATH,1600,101500,error,sizeof(error)));
    CHECK(!memcmp(&model,&original,sizeof(model)) && error[0]);
    FILE *file=fopen(PATH,"wb"); CHECK(file); fputs("{\"sessions\":[]}",file); fclose(file);
    CHECK(!live_source_tick(&source,&model,PATH,2100,102000,error,sizeof(error)));
    CHECK(!memcmp(&model,&original,sizeof(model)));
    /* Reject timestamps beyond tolerance; they must not extend the lease. */
    snapshot(900000,false,"claude","working",9);
    CHECK(!live_source_tick(&source,&model,PATH,2600,102500,error,sizeof(error)));
    CHECK(!memcmp(&model,&original,sizeof(model)));
    /* Missing/invalid/stale file freezes precisely at the last heartbeat lease. */
    CHECK(live_source_tick(&source,&model,PATH,12000,112000,error,sizeof(error)));
    CHECK(model.sessions[0].state==AGENT_OFFLINE && !model.sessions[0].connected);
    CHECK(!strcmp(model.sessions[0].detail,"tool event"));
    CHECK(model.sessions[0].elapsed_ms==18000);
    CHECK(agent_session_elapsed(&model.sessions[0],999999)==18000);
    snapshot(101000,true,"claude","waiting",8);
    CHECK(!live_source_tick(&source,&model,PATH,13000,113000,error,sizeof(error)));
    CHECK(model.sessions[0].state==AGENT_OFFLINE);
    /* New heartbeat reconnects and authoritative provider/session follows selection. */
    snapshot(114000,false,"claude","done",21);
    CHECK(live_source_tick(&source,&model,PATH,14000,114000,error,sizeof(error)));
    CHECK(model.selected==1 && model.sessions[1].state==AGENT_DONE);
    CHECK(agent_session_elapsed(&model.sessions[1],15000)==21000);
    snapshot(115000,false,"claude","done",21);
    CHECK(live_source_tick(&source,&model,PATH,15000,115000,error,sizeof(error)));
    CHECK(model.sessions[1].state==AGENT_DONE && agent_session_elapsed(&model.sessions[1],16000)==21000);
    snapshot(116000,false,"claude","working",0);
    CHECK(live_source_tick(&source,&model,PATH,16000,116000,error,sizeof(error)));
    CHECK(model.sessions[1].state==AGENT_WORKING && model.sessions[1].elapsed_ms==0);
    /* Fresh startup rejects old persisted data instead of showing a running agent. */
    live_source_init(&source,&model,0);
    snapshot(1000,false,"claude","working",60);
    CHECK(!live_source_tick(&source,&model,PATH,0,100000,error,sizeof(error)));
    CHECK(!model.sessions[0].connected && !model.sessions[1].connected);

    /* The selected card follows the session across pages. */
    unsigned capacity = AGENT_SESSION_LIMIT - AGENT_SESSION_COUNT;
    retained_snapshot(100000, capacity, false, false, NULL, NULL, NULL);
    CHECK(live_source_tick(&source, &model, PATH, 500, 100000, error, sizeof(error)));
    CHECK(agent_model_session_count(&model) == AGENT_SESSION_LIMIT);
    model.selected = AGENT_SESSION_COUNT;
    CHECK(model.sessions[model.selected].state == AGENT_DONE);
    retained_snapshot(100500, capacity, true, false, NULL, NULL, NULL);
    CHECK(live_source_tick(&source, &model, PATH, 1000, 100500, error, sizeof(error)));
    CHECK(model.selected == AGENT_SESSION_LIMIT - 1);
    CHECK(!strcmp(model.sessions[model.selected].session_id, "overflow-0"));
    CHECK(model.sessions[model.selected].state == AGENT_DONE);
    original = model;
    retained_snapshot(101000, capacity, false, true, NULL, NULL, NULL);
    CHECK(!live_source_tick(&source, &model, PATH, 1500, 101000, error, sizeof(error)));
    CHECK(!memcmp(&model, &original, sizeof(model)) && error[0]);
    retained_snapshot(101500, capacity + 1, false, false, NULL, NULL, NULL);
    CHECK(!live_source_tick(&source, &model, PATH, 2000, 101500, error, sizeof(error)));
    CHECK(!memcmp(&model, &original, sizeof(model)) && error[0]);
    CHECK(live_source_expire(&source, &model, 11000));
    CHECK(model.sessions[AGENT_SESSION_COUNT].state == AGENT_OFFLINE);
    CHECK(agent_session_elapsed(&model.sessions[AGENT_SESSION_COUNT], 12000) == 17000);
    snapshot(111500, false, "claude", "done", 9);
    CHECK(live_source_tick(&source, &model, PATH, 12000, 111500, error, sizeof(error)));
    CHECK(model.selected < agent_model_session_count(&model) && agent_model_session_count(&model) == AGENT_SESSION_COUNT);
    daily_completed_behavior(&model, &original);
    daily_tokens_behavior(&model, &original);
    token_history_behavior(&model, &original);
    interaction_behavior(&model);
    remove(PATH);
    puts("PASS: provider parsing, live atomic updates, selection, heartbeat expiry, reconnect, daily completions and tokens, token history, interactions");
    return 0;
}
