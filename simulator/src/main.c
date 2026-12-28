#include "agent_ui.h"
#include "demo_source.h"
#include "live_source.h"
#include "platform.h"
#include "radar_demo.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    agent_model_t model;
    demo_source_t source;
    live_source_t live_source;
    const char *live_path;
    char live_error[512];
    agent_ui_t *ui;
    ld2450_t radar;
    bool radar_demo, seated;
} application_t;
static uint64_t tick_origin;
static uint32_t tick_ms(void) { return (uint32_t)(agent_platform_now_ms() - tick_origin); }
static uint64_t wall_ms(void) {
    struct timespec value;
    timespec_get(&value, TIME_UTC);
    return (uint64_t)value.tv_sec * 1000 + (uint64_t)value.tv_nsec / 1000000;
}

static void poll_live(application_t *app, uint64_t now)
{
    char error[sizeof(app->live_error)];
    uint64_t previous_generation = app->live_source.generated_at_ms;
    live_source_tick(&app->live_source, &app->model, app->live_path, now,
                     wall_ms(), error, sizeof(error));
    if (error[0]) {
        if (strcmp(error, app->live_error)) {
            fprintf(stderr, "Live source: %s\n", error);
            snprintf(app->live_error, sizeof(app->live_error), "%s", error);
        }
    } else if (app->live_error[0] && app->live_source.has_snapshot &&
               !app->live_source.stale &&
               app->live_source.generated_at_ms != previous_generation) {
        /* Throttled polls also return no error; only a new accepted snapshot
         * confirms recovery from an invalid or unavailable source. */
        fputs("Live source recovered.\n", stderr);
        app->live_error[0] = '\0';
    }
}

static void keyboard(int key, void *context)
{
    application_t *app = context;
    if (key == 'r' && app->radar_demo) {
        app->seated = !app->seated;
        return;
    }
    if (agent_ui_clock_visible(app->ui)) return;
    uint64_t now = agent_platform_now_ms();
    if (!app->live_path && key >= '1' && key <= '7')
        demo_source_set_state(&app->source, &app->model, (agent_state_t)(key - '1'), now);
    else if (!app->live_path && key == ' ') demo_source_play(&app->source, !app->source.playing, now);
    else if (key == 'c') agent_ui_enter_clock(app->ui);
    else if (key == 27) {
        if (agent_ui_settings_visible(app->ui)) agent_ui_settings_back(app->ui);
        else agent_ui_details(app->ui, false);
    } else if (key == 'd' && !agent_ui_settings_visible(app->ui)) {
        agent_ui_details(app->ui, !agent_ui_details_visible(app->ui));
    }
}

static void usage(const char *name)
{
    printf("Usage: %s [--scale 1|2] [--auto] [--state STATE] [--session N]\n"
           "       [--headless] [--snapshot FILE.ppm] [--duration SECONDS]\n"
           "       [--details | --settings | --sound-settings | --hub | --street-time HH:MM]\n"
           "       [--fixture FILE.json | --live-file SNAPSHOT.json]\n"
           "       [--theme default|orange|tabby|panda] [--radar-demo]\n"
           "       [--animation-frame N] (headless demo snapshot only)\n"
           "States (keys 1-7): thinking working waiting done error idle offline\n"
           "Space plays or pauses the demo. D toggles details. C opens the clock.\n"
           "R toggles the seat target with --radar-demo. Esc closes settings or details.\n", name);
}

static bool parse_street_time(const char *text, int *minute)
{
    if (strlen(text) != 5 || text[2] != ':' || strspn(text, "0123456789") != 2 ||
        strspn(text + 3, "0123456789") != 2) return false;
    int h = atoi(text), m = atoi(text + 3);
    if (h > 23 || m > 59) return false;
    *minute = h * 60 + m;
    return true;
}

static bool parse_theme(const char *text, agent_theme_id_t *theme)
{
    static const char *const names[AGENT_THEME_COUNT] = {
        [AGENT_THEME_DEFAULT] = "default",
        [AGENT_THEME_ORANGE] = "orange",
        [AGENT_THEME_TABBY] = "tabby",
        [AGENT_THEME_PANDA] = "panda"
    };
    for (int id = 0; id < AGENT_THEME_COUNT; ++id) {
        if (!strcmp(text, names[id])) {
            *theme = (agent_theme_id_t)id;
            return true;
        }
    }
    return false;
}

static bool number(const char *text, unsigned long minimum, unsigned long maximum, unsigned long *out)
{
    char *end;
    errno = 0;
    unsigned long value = strtoul(text, &end, 10);
    if (errno || !*text || *end || text[0] == '-' || value < minimum || value > maximum) return false;
    *out = value;
    return true;
}

int main(int argc, char **argv)
{
    bool headless = false, autoplay = false, details = false, settings = false, sound_settings = false;
    bool hub = false;
    bool override_state = false, override_theme = false;
    unsigned long scale = 2, duration = 0, session = 1, animation_frame = 0;
    bool fixed_animation = false, radar_demo = false;
    int street_time = -1;
    const char *snapshot = NULL, *fixture = AGENT_DEFAULT_FIXTURE, *live_path = NULL;
    bool custom_fixture = false;
    agent_state_t state = AGENT_WORKING;
    agent_theme_id_t theme = AGENT_THEME_DEFAULT;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) { usage(argv[0]); return 0; }
        if (!strcmp(arg, "--headless")) headless = true;
        else if (!strcmp(arg, "--auto")) autoplay = true;
        else if (!strcmp(arg, "--radar-demo")) radar_demo = true;
        else if (!strcmp(arg, "--details")) details = true;
        else if (!strcmp(arg, "--settings")) settings = true;
        else if (!strcmp(arg, "--sound-settings")) sound_settings = true;
        else if (!strcmp(arg, "--hub")) hub = true;
        else if (i + 1 < argc && !strcmp(arg, "--street-time") && parse_street_time(argv[i+1], &street_time)) ++i;
        else if (i + 1 < argc && !strcmp(arg, "--theme") && parse_theme(argv[i+1], &theme)) {
            override_theme = true; ++i;
        }
        else if (i + 1 < argc && !strcmp(arg, "--snapshot")) snapshot = argv[++i];
        else if (i + 1 < argc && !strcmp(arg, "--fixture")) { fixture = argv[++i]; custom_fixture = true; }
        else if (i + 1 < argc && !strcmp(arg, "--live-file")) live_path = argv[++i];
        else if (i + 1 < argc && !strcmp(arg, "--scale") && number(argv[i+1], 1, 2, &scale)) ++i;
        else if (i + 1 < argc && !strcmp(arg, "--session") && number(argv[i+1], 1, AGENT_SESSION_LIMIT, &session)) ++i;
        else if (i + 1 < argc && !strcmp(arg, "--animation-frame") && number(argv[i+1], 0, 1000000, &animation_frame)) {
            ++i; fixed_animation = true;
        }
        else if (i + 1 < argc && !strcmp(arg, "--duration") && number(argv[i+1], 1, 86400, &duration)) ++i;
        else if (i + 1 < argc && !strcmp(arg, "--state") && agent_state_parse(argv[i+1], &state)) {
            override_state = true; ++i;
        } else { fprintf(stderr, "Invalid or incomplete option: %s\n", arg); usage(argv[0]); return 2; }
    }
    if (headless && !snapshot && !duration) {
        fprintf(stderr, "--headless needs --snapshot FILE.ppm or --duration SECONDS\n"); return 2;
    }
    if (details + settings + sound_settings + hub + (street_time >= 0) > 1) {
        fprintf(stderr, "Choose only one of --details, --settings, --sound-settings, --hub and --street-time\n"); return 2;
    }
    if (live_path && (custom_fixture || autoplay || override_state)) {
        fprintf(stderr, "--live-file cannot be combined with demo fixture/state/auto options\n"); return 2;
    }
    if (fixed_animation && (!headless || !snapshot || duration || live_path)) {
        fprintf(stderr, "--animation-frame requires a single headless demo snapshot\n"); return 2;
    }
    /* The session and interaction buffers live for the entire process. */
    static application_t app;
    app.radar_demo = radar_demo;
    app.seated = true;
    char error[512];
    tick_origin = agent_platform_now_ms();
    app.live_path = live_path;
    if (live_path) {
        live_source_init(&app.live_source, &app.model, tick_origin);
        poll_live(&app, tick_origin);
    } else if (!demo_source_load(&app.model, fixture, tick_origin, error, sizeof(error))) {
        fprintf(stderr, "%s\n", error); return 2;
    }
    size_t count = agent_model_session_count(&app.model);
    if (session > count) {
        fprintf(stderr, "Session %lu is outside the loaded range of 1 to %u.\n", session, (unsigned)count);
        return 2;
    }
    app.model.selected = session - 1;
    demo_source_init(&app.source, &app.model, tick_origin);
    if (override_state) demo_source_set_state(&app.source, &app.model, state, tick_origin);
    app.source.sound_events = 0;
    demo_source_play(&app.source, autoplay, tick_origin);
    lv_init();
    lv_tick_set_cb(tick_ms);
    agent_platform_t *platform = agent_platform_create(headless, (unsigned)scale);
    if (!platform) { lv_deinit(); return 1; }
    app.ui = agent_ui_create(lv_screen_active(), &app.model);
    if (!app.ui) { agent_platform_destroy(platform); lv_deinit(); return 1; }
    if (!override_theme) theme = agent_platform_load_theme(platform);
    agent_ui_set_theme(app.ui, theme);
    agent_ui_set_idle_seconds(app.ui, agent_platform_load_idle_seconds(platform, AGENT_CLOCK_DEFAULT_SECONDS));
    unsigned idle_seconds = agent_ui_idle_seconds(app.ui);
    agent_ui_set_sound_settings(app.ui, agent_platform_load_sound(platform));
    uint16_t saved_sound = desk_sound_pack(agent_ui_sound_settings(app.ui)), pending_sound = saved_sound;
    uint64_t save_sound_after = 0;
    bool sound_save_failed = false;
    if (agent_platform_sound_ready(platform)) agent_ui_set_sound_callback(app.ui, agent_platform_sound, platform);
    agent_ui_details(app.ui, details);
    agent_ui_settings(app.ui, settings);
    if (sound_settings) agent_ui_open_sound(app.ui);
    if (hub) agent_ui_open_hub(app.ui);
    if (street_time >= 0) {
        time_t current = time(NULL);
        const struct tm *today = current == (time_t)-1 ? NULL : localtime(&current);
        if (today) {
            struct tm preview = *today;
            preview.tm_hour = street_time / 60;
            preview.tm_min = street_time % 60;
            agent_ui_set_clock_time(app.ui, &preview);
        }
        agent_ui_open_street(app.ui);
    }
    printf("LVGL %d.%d.%d | %dx%d | %s | Codex + Claude | JC4827W543C target\n", LVGL_VERSION_MAJOR,
        LVGL_VERSION_MINOR, LVGL_VERSION_PATCH, AGENT_WIDTH, AGENT_HEIGHT,
        live_path ? "live CLI events" : "demo");
    fflush(stdout);
    uint64_t started = agent_platform_now_ms(), next_ui = 0, next_metrics = started + 30000;
    uint64_t next_radar = 0;
    time_t clock_second = (time_t)-1;
    do {
        bool running = agent_platform_poll(platform, keyboard, &app);
        if (!headless && agent_ui_get_theme(app.ui) != theme) {
            theme = agent_ui_get_theme(app.ui);
            if (!agent_platform_save_theme(platform, theme))
                fputs("Unable to save the theme preference.\n", stderr);
        }
        if (!headless && agent_ui_idle_seconds(app.ui) != idle_seconds) {
            idle_seconds = agent_ui_idle_seconds(app.ui);
            if (!agent_platform_save_idle_seconds(platform, idle_seconds))
                fputs("Unable to save the idle clock preference.\n", stderr);
        }
        if (!running) break;
        uint64_t now = agent_platform_now_ms();
        if (live_path)
            poll_live(&app, now);
        else demo_source_tick(&app.source, &app.model, now);
        if (app.radar_demo && now >= next_radar) {
            radar_demo_frame(app.ui, &app.radar, app.seated, now);
            next_radar = now + 100;
        }
        if (now >= next_ui) {
            desk_sound_events_t *events = live_path ? &app.live_source.sound_events : &app.source.sound_events;
            agent_ui_queue_sounds(app.ui, *events);
            *events = 0;
            time_t local_second = time(NULL);
            if (street_time >= 0 && agent_ui_page(app.ui) != DESK_CITY) street_time = -1;
            if (street_time < 0 && local_second != clock_second) {
                clock_second = local_second;
                agent_ui_set_clock_time(app.ui, local_second == (time_t)-1 ? NULL : localtime(&local_second));
            }
            agent_ui_update(app.ui, fixed_animation ? animation_frame * 180ULL : now, app.source.playing);
            next_ui = now + 32;
        }
        lv_timer_handler();
        if (!headless) {
            desk_sound_settings_t sound = agent_ui_sound_settings(app.ui);
            uint16_t packed = desk_sound_pack(sound);
            if (packed != pending_sound) {
                pending_sound = packed;
                save_sound_after = now + 600;
            }
            if (pending_sound != saved_sound && now >= save_sound_after) {
                if (agent_platform_save_sound(platform, sound)) {
                    saved_sound = pending_sound;
                    sound_save_failed = false;
                } else {
                    if (!sound_save_failed) fputs("Unable to save the sound preference. Retrying.\n", stderr);
                    sound_save_failed = true;
                    save_sound_after = now + 3000;
                }
            }
        }
        agent_platform_present(platform);
        if (now >= next_metrics) {
            lv_mem_monitor_t memory;
            lv_mem_monitor(&memory);
            printf("runtime=%llus lvgl_used=%zu lvgl_peak=%zu frag=%u%%\n",
                (unsigned long long)((now - started) / 1000), memory.total_size - memory.free_size,
                memory.max_used, memory.frag_pct);
            fflush(stdout);
            next_metrics = now + 30000;
        }
        if ((duration && now - started >= duration * 1000ULL) || (headless && !duration)) break;
        agent_platform_delay(5);
    } while (true);
    int result = 0;
    if (snapshot) {
        agent_ui_update(app.ui, fixed_animation ? animation_frame * 180ULL : agent_platform_now_ms(), app.source.playing);
        if (agent_platform_snapshot(platform, snapshot)) printf("Snapshot: %s (480x272 PPM)\n", snapshot);
        else { fprintf(stderr, "Cannot write snapshot: %s\n", snapshot); result = 1; }
    }
    desk_sound_settings_t final_sound = agent_ui_sound_settings(app.ui);
    if (!headless && desk_sound_pack(final_sound) != saved_sound && !agent_platform_save_sound(platform, final_sound))
        fputs("Unable to save the sound preference.\n", stderr);
    agent_ui_destroy(app.ui);
    agent_platform_destroy(platform);
    lv_deinit();
    printf("Exited cleanly.\n");
    return result;
}
