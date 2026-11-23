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

static void retained_snapshot(uint64_t stamp, unsigned extra, bool reverse, bool duplicate)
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
    fputs("]}", file);
    fclose(file);
}

int main(void)
{
    char error[512]; agent_model_t model, original; live_source_t source;
    CHECK(demo_source_load(&model, AGENT_MIXED_FIXTURE, 100, error, sizeof(error)));
    CHECK(agent_model_session_count(&model) == AGENT_SESSION_COUNT);
    CHECK(model.sessions[0].agent==AGENT_CODEX && model.sessions[1].agent==AGENT_CLAUDE);
    CHECK(model.sessions[1].demo && !strcmp(agent_provider_name(model.sessions[1].agent),"Claude Code"));
    agent_kind_t provider=AGENT_CODEX;
    CHECK(!agent_provider_parse("unknown",&provider) && provider==AGENT_CODEX);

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
    retained_snapshot(100000, capacity, false, false);
    CHECK(live_source_tick(&source, &model, PATH, 500, 100000, error, sizeof(error)));
    CHECK(agent_model_session_count(&model) == AGENT_SESSION_LIMIT);
    model.selected = AGENT_SESSION_COUNT;
    CHECK(model.sessions[model.selected].state == AGENT_DONE);
    retained_snapshot(100500, capacity, true, false);
    CHECK(live_source_tick(&source, &model, PATH, 1000, 100500, error, sizeof(error)));
    CHECK(model.selected == AGENT_SESSION_LIMIT - 1);
    CHECK(!strcmp(model.sessions[model.selected].session_id, "overflow-0"));
    CHECK(model.sessions[model.selected].state == AGENT_DONE);
    original = model;
    retained_snapshot(101000, capacity, false, true);
    CHECK(!live_source_tick(&source, &model, PATH, 1500, 101000, error, sizeof(error)));
    CHECK(!memcmp(&model, &original, sizeof(model)) && error[0]);
    retained_snapshot(101500, capacity + 1, false, false);
    CHECK(!live_source_tick(&source, &model, PATH, 2000, 101500, error, sizeof(error)));
    CHECK(!memcmp(&model, &original, sizeof(model)) && error[0]);
    CHECK(live_source_expire(&source, &model, 11000));
    CHECK(model.sessions[AGENT_SESSION_COUNT].state == AGENT_OFFLINE);
    CHECK(agent_session_elapsed(&model.sessions[AGENT_SESSION_COUNT], 12000) == 17000);
    snapshot(111500, false, "claude", "done", 9);
    CHECK(live_source_tick(&source, &model, PATH, 12000, 111500, error, sizeof(error)));
    CHECK(model.selected < agent_model_session_count(&model) && agent_model_session_count(&model) == AGENT_SESSION_COUNT);
    remove(PATH);
    puts("PASS: provider parsing, live atomic updates, selection, heartbeat expiry, reconnect, completed turns");
    return 0;
}
