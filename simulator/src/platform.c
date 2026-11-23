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

static void mouse(agent_platform_t *p, int x, int y, bool pressed)
{
    int w, h;
    SDL_GetWindowSize(p->window, &w, &h);
    SDL_Rect rect = viewport(w, h);
    if (rect.w && rect.h) {
        bool inside = x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
        if (!inside) {
            if (p->pressed) agent_platform_pointer(p, p->x, p->y, false);
            return;
        }
        agent_platform_pointer(p, (x - rect.x) * AGENT_WIDTH / rect.w,
            (y - rect.y) * AGENT_HEIGHT / rect.h, pressed);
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
                if (event.wheel.y) {
                    lv_obj_t *obj = lv_indev_get_scroll_obj(p->pointer);
                    if (!obj) {
                        obj = lv_indev_get_active_obj();
                        while (obj && !lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE)) obj = lv_obj_get_parent(obj);
                    }
                    if (obj) lv_obj_scroll_by(obj, 0, event.wheel.y * 32, LV_ANIM_OFF);
                }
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
    if (p->texture) SDL_DestroyTexture(p->texture);
    if (p->renderer) SDL_DestroyRenderer(p->renderer);
    if (p->window) SDL_DestroyWindow(p->window);
    if (!p->headless) SDL_Quit();
#endif
    free(p->pixels);
    free(p);
}
