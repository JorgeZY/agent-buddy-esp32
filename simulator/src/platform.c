#define _POSIX_C_SOURCE 200809L
#include "platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <time.h>
#endif
#ifdef AGENT_SIM_SDL
#include <SDL.h>
#endif

struct agent_platform {
    lv_display_t *display;
    lv_indev_t *pointer;
    uint32_t *pixels;
    int x, y;
    bool pressed, dirty, headless, running;
#ifdef AGENT_SIM_SDL
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    SDL_AudioDeviceID audio;
    desk_sound_synth_t synth;
#endif
};

uint64_t agent_platform_now_ms(void)
{
#ifdef _WIN32
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return (uint64_t)((long double)counter.QuadPart * 1000 / frequency.QuadPart);
#else
    struct timespec value;
    clock_gettime(CLOCK_MONOTONIC, &value);
    return (uint64_t)value.tv_sec * 1000 + (uint64_t)value.tv_nsec / 1000000;
#endif
}

void agent_platform_delay(unsigned ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec value = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000};
    while (nanosleep(&value, &value) && errno == EINTR) {}
#endif
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    agent_platform_t *platform = lv_display_get_user_data(display);
    platform->dirty = true;
    lv_display_flush_ready(display);
}

static void read_pointer(lv_indev_t *indev, lv_indev_data_t *data)
{
    const agent_platform_t *platform = lv_indev_get_user_data(indev);
    data->point.x = platform->x;
    data->point.y = platform->y;
    data->state = platform->pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

#ifdef AGENT_SIM_SDL
static void render_audio(void *context, Uint8 *stream, int bytes)
{
    agent_platform_t *p = context;
    desk_sound_render(&p->synth, (int16_t *)stream, (size_t)bytes / sizeof(int16_t));
}

static void open_audio(agent_platform_t *p)
{
    SDL_AudioSpec spec = {0};
    spec.freq = DESK_SOUND_RATE;
    spec.channels = 1;
    spec.format = AUDIO_S16SYS;
    spec.samples = 256;
    spec.callback = render_audio;
    spec.userdata = p;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        p->audio = SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
    if (p->audio) SDL_PauseAudioDevice(p->audio, 0);
    else fprintf(stderr, "Sound unavailable: %s\n", SDL_GetError());
}
#endif

bool agent_platform_sound_ready(const agent_platform_t *p)
{
#ifdef AGENT_SIM_SDL
    if (p->audio) return true;
#endif
    /* Headless snapshots show the normal controls without opening a device. */
    return p->headless;
}

void agent_platform_sound(void *context, desk_sound_command_t command)
{
#ifdef AGENT_SIM_SDL
    agent_platform_t *p = context;
    if (!p->audio) return;
    SDL_LockAudioDevice(p->audio);
    desk_sound_start(&p->synth, command);
    SDL_UnlockAudioDevice(p->audio);
#else
    (void)context; (void)command;
#endif
}

agent_platform_t *agent_platform_create(bool headless, unsigned scale)
{
    agent_platform_t *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->headless = headless;
    p->running = true;
    p->pixels = calloc(AGENT_WIDTH * AGENT_HEIGHT, sizeof(uint32_t));
    if (!p->pixels) goto failure;
    if (!headless) {
#ifdef AGENT_SIM_SDL
        SDL_SetMainReady();
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER)) {
            fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); goto failure;
        }
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        p->window = SDL_CreateWindow("Agent Desk - JC4827W543C | Codex + Claude",
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, AGENT_WIDTH * (int)scale,
            AGENT_HEIGHT * (int)scale, SDL_WINDOW_RESIZABLE);
        if (!p->window) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); goto failure; }
        SDL_SetWindowMinimumSize(p->window, AGENT_WIDTH, AGENT_HEIGHT);
        p->renderer = SDL_CreateRenderer(p->window, -1, SDL_RENDERER_ACCELERATED);
        if (!p->renderer) p->renderer = SDL_CreateRenderer(p->window, -1, SDL_RENDERER_SOFTWARE);
        if (!p->renderer) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); goto failure; }
        p->texture = SDL_CreateTexture(p->renderer, SDL_PIXELFORMAT_XRGB8888,
            SDL_TEXTUREACCESS_STREAMING, AGENT_WIDTH, AGENT_HEIGHT);
        if (!p->texture) { fprintf(stderr, "SDL_CreateTexture: %s\n", SDL_GetError()); goto failure; }
        SDL_SetTextureBlendMode(p->texture, SDL_BLENDMODE_NONE);
        open_audio(p);
        SDL_version version;
        SDL_GetVersion(&version);
        printf("SDL %u.%u.%u video=%s scale=%u\n", version.major, version.minor, version.patch, SDL_GetCurrentVideoDriver(), scale);
#else
        (void)scale;
        fprintf(stderr, "Desktop backend disabled. Rebuild with -DAGENT_SIM_SDL=ON or use --headless.\n");
        goto failure;
#endif
    }
    p->display = lv_display_create(AGENT_WIDTH, AGENT_HEIGHT);
    if (!p->display) goto failure;
    lv_display_set_user_data(p->display, p);
    lv_display_set_color_format(p->display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(p->display, p->pixels, NULL,
        AGENT_WIDTH * AGENT_HEIGHT * sizeof(uint32_t), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(p->display, flush);
    p->pointer = lv_indev_create();
    if (!p->pointer) goto failure;
    lv_indev_set_type(p->pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(p->pointer, p->display);
    lv_indev_set_user_data(p->pointer, p);
    lv_indev_set_read_cb(p->pointer, read_pointer);
    return p;
failure:
    agent_platform_destroy(p);
    return NULL;
}

void agent_platform_pointer(agent_platform_t *p, int x, int y, bool pressed)
{
    p->x = x; p->y = y; p->pressed = pressed;
    /* Process both edges even when press and release arrive in one SDL poll. */
    lv_indev_read(p->pointer);
}

#ifdef AGENT_SIM_SDL
static SDL_Rect viewport(int w, int h)
{
    int vw = w, vh = w * AGENT_HEIGHT / AGENT_WIDTH;
    if (vh > h) { vh = h; vw = h * AGENT_WIDTH / AGENT_HEIGHT; }
    SDL_Rect rect = {(w - vw) / 2, (h - vh) / 2, vw, vh};
    return rect;
}

static bool pointer_from_mouse(agent_platform_t *p, int x, int y, lv_point_t *point)
{
    int w, h;
    SDL_GetWindowSize(p->window, &w, &h);
    SDL_Rect rect = viewport(w, h);
    if (x < rect.x || y < rect.y || x >= rect.x + rect.w || y >= rect.y + rect.h) return false;
    point->x = (x - rect.x) * AGENT_WIDTH / rect.w;
    point->y = (y - rect.y) * AGENT_HEIGHT / rect.h;
    return true;
}

static void mouse(agent_platform_t *p, int x, int y, bool pressed)
{
    lv_point_t point;
    if (pointer_from_mouse(p, x, y, &point)) agent_platform_pointer(p, point.x, point.y, pressed);
    else if (p->pressed) agent_platform_pointer(p, p->x, p->y, false);
}

static void scroll_wheel(agent_platform_t *p, const SDL_MouseWheelEvent *wheel)
{
    float steps = wheel->preciseY != 0 ? wheel->preciseY : (float)wheel->y;
    int32_t dy = (int32_t)(steps * (wheel->direction == SDL_MOUSEWHEEL_FLIPPED ? -32 : 32));
    if (!dy || SDL_GetMouseFocus() != p->window) return;
    int x, y;
    SDL_GetMouseState(&x, &y);
    lv_point_t point;
    if (!pointer_from_mouse(p, x, y, &point)) return;

    lv_obj_t *screen = lv_display_get_screen_active(p->display);
    lv_obj_update_layout(screen);
    for (lv_obj_t *obj = lv_indev_search_obj(screen, &point); obj && obj != screen; obj = lv_obj_get_parent(obj)) {
        if (lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE) && (lv_obj_get_scroll_dir(obj) & LV_DIR_VER)) {
            lv_obj_scroll_by_bounded(obj, 0, dy, LV_ANIM_OFF);
            return;
        }
    }
}
#endif

bool agent_platform_poll(agent_platform_t *p, agent_key_handler_t handler, void *context)
{
#ifdef AGENT_SIM_SDL
    if (!p->headless) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_QUIT: p->running = false; break;
            case SDL_KEYDOWN:
                if (!event.key.repeat && handler) handler(event.key.keysym.sym, context);
                break;
            case SDL_MOUSEMOTION: mouse(p, event.motion.x, event.motion.y, p->pressed); break;
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP:
                if (event.button.button == SDL_BUTTON_LEFT)
                    mouse(p, event.button.x, event.button.y, event.type == SDL_MOUSEBUTTONDOWN);
                break;
            case SDL_MOUSEWHEEL:
                scroll_wheel(p, &event.wheel);
                break;
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
                    agent_platform_pointer(p, p->x, p->y, false);
                p->dirty = true;
                break;
            default: break;
            }
        }
    }
#else
    (void)handler; (void)context;
#endif
    return p->running;
}

#ifdef AGENT_SIM_SDL
static SDL_RWops *open_preference(const char *name, const char *mode)
{
    char *directory = SDL_GetPrefPath("Agent Buddy", "Agent Desk");
    if (!directory) return NULL;
    size_t capacity = strlen(directory) + strlen(name) + 1;
    char *path = SDL_malloc(capacity);
    SDL_RWops *file = NULL;
    if (path) {
        snprintf(path, capacity, "%s%s", directory, name);
        file = SDL_RWFromFile(path, mode);
        SDL_free(path);
    }
    SDL_free(directory);
    return file;
}
#endif

static uint8_t load_byte(const agent_platform_t *p, const char *name, uint8_t fallback)
{
#ifdef AGENT_SIM_SDL
    if (!p->headless) {
        SDL_RWops *file = open_preference(name, "rb");
        if (file) {
            uint8_t value[2];
            size_t count = SDL_RWread(file, value, 1, sizeof(value));
            SDL_RWclose(file);
            if (count == 1) return value[0];
        }
    }
#else
    (void)p; (void)name;
#endif
    return fallback;
}

static bool save_byte(const agent_platform_t *p, const char *name, uint8_t value)
{
#ifdef AGENT_SIM_SDL
    if (!p->headless) {
        SDL_RWops *file = open_preference(name, "wb");
        if (!file) return false;
        size_t count = SDL_RWwrite(file, &value, 1, 1);
        return SDL_RWclose(file) == 0 && count == 1;
    }
#else
    (void)p; (void)name; (void)value;
#endif
    return false;
}

agent_theme_id_t agent_platform_load_theme(const agent_platform_t *p)
{
    uint8_t value = load_byte(p, "theme", AGENT_THEME_DEFAULT);
    return value < AGENT_THEME_COUNT ? (agent_theme_id_t)value : AGENT_THEME_DEFAULT;
}

bool agent_platform_save_theme(const agent_platform_t *p, agent_theme_id_t theme)
{
    return (unsigned)theme < AGENT_THEME_COUNT && save_byte(p, "theme", (uint8_t)theme);
}

static uint16_t load_word(const agent_platform_t *p, const char *name, uint16_t fallback)
{
#ifdef AGENT_SIM_SDL
    if (!p->headless) {
        SDL_RWops *file = open_preference(name, "rb");
        if (file) {
            uint16_t value;
            if (SDL_RWsize(file) == sizeof(value) && SDL_RWread(file, &value, sizeof(value), 1) == 1)
                fallback = SDL_SwapLE16(value);
            SDL_RWclose(file);
        }
    }
#else
    (void)p; (void)name;
#endif
    return fallback;
}

static bool save_word(const agent_platform_t *p, const char *name, uint16_t value)
{
#ifdef AGENT_SIM_SDL
    if (!p->headless) {
        SDL_RWops *file = open_preference(name, "wb");
        if (!file) return false;
        size_t count = SDL_WriteLE16(file, value);
        return SDL_RWclose(file) == 0 && count == 1;
    }
#else
    (void)p; (void)name; (void)value;
#endif
    return false;
}

unsigned agent_platform_load_idle_seconds(const agent_platform_t *p, unsigned fallback)
{
    return load_word(p, "idle-seconds", (uint16_t)fallback);
}

bool agent_platform_save_idle_seconds(const agent_platform_t *p, unsigned seconds)
{
    return seconds <= UINT16_MAX && save_word(p, "idle-seconds", (uint16_t)seconds);
}

desk_sound_settings_t agent_platform_load_sound(const agent_platform_t *p)
{
    return desk_sound_unpack(load_word(p, "sound-v1", desk_sound_pack(desk_sound_defaults())));
}

bool agent_platform_save_sound(const agent_platform_t *p, desk_sound_settings_t settings)
{
    return save_word(p, "sound-v1", desk_sound_pack(settings));
}

void agent_platform_present(agent_platform_t *p)
{
#ifdef AGENT_SIM_SDL
    if (!p->headless && p->dirty) {
        int w, h;
        SDL_GetRendererOutputSize(p->renderer, &w, &h);
        SDL_Rect rect = viewport(w, h);
        SDL_UpdateTexture(p->texture, NULL, p->pixels, AGENT_WIDTH * sizeof(uint32_t));
        SDL_SetRenderDrawColor(p->renderer, 5, 8, 14, 255);
        SDL_RenderClear(p->renderer);
        SDL_RenderCopy(p->renderer, p->texture, NULL, &rect);
        SDL_RenderPresent(p->renderer);
    }
#endif
    p->dirty = false;
}

bool agent_platform_snapshot(agent_platform_t *p, const char *path)
{
    lv_refr_now(p->display);
    FILE *file = fopen(path, "wb");
    if (!file) return false;
    bool ok = fprintf(file, "P6\n%d %d\n255\n", AGENT_WIDTH, AGENT_HEIGHT) > 0;
    for (size_t i = 0; i < AGENT_WIDTH * AGENT_HEIGHT && ok; ++i) {
        uint32_t pixel = p->pixels[i];
        unsigned char rgb[] = {(unsigned char)(pixel >> 16), (unsigned char)(pixel >> 8), (unsigned char)pixel};
        ok = fwrite(rgb, 1, 3, file) == 3;
    }
    if (fclose(file)) ok = false;
    return ok;
}

void agent_platform_destroy(agent_platform_t *p)
{
    if (!p) return;
    if (p->pointer) lv_indev_delete(p->pointer);
    if (p->display) lv_display_delete(p->display);
#ifdef AGENT_SIM_SDL
    if (p->audio) SDL_CloseAudioDevice(p->audio);
    if (p->texture) SDL_DestroyTexture(p->texture);
    if (p->renderer) SDL_DestroyRenderer(p->renderer);
    if (p->window) SDL_DestroyWindow(p->window);
    if (!p->headless) SDL_Quit();
#endif
    free(p->pixels);
    free(p);
}
