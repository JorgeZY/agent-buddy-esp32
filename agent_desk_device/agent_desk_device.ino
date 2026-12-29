#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Preferences.h>
#include <Wire.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <lvgl.h>
#include <time.h>
#include "panel_color.h"
#include "src/desk_speaker.h"

extern "C" {
#include "src/agent_ui.h"
#include "src/demo_source.h"
#include "src/live_source.h"
#include "src/ld2450.h"
}

#if !CONFIG_IDF_TARGET_ESP32S3 || !ARDUINO_USB_CDC_ON_BOOT || ARDUINO_USB_MODE != 1
#error "Build for ESP32-S3 with Hardware CDC on boot"
#endif

// The shared text renderer uses a 4 KiB stack buffer while the detail view is open.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

constexpr int Width = 480, Height = 272;
constexpr int Backlight = 1, TouchSda = 8, TouchScl = 4, TouchInt = 3, TouchReset = 38;
constexpr int BootButton = 0;
constexpr int RadarPrimaryRx = 44, RadarAlternateRx = 43;
constexpr uint64_t RadarProbeIntervalMs = 1200;
constexpr uint32_t RadarBaudRates[] = {256000, 115200, 230400, 460800, 57600, 38400, 19200, 9600};
constexpr size_t RadarBaudCount = sizeof(RadarBaudRates) / sizeof(RadarBaudRates[0]);
constexpr const char *RadarStates[] = {"offline", "unknown", "seated", "leaving", "away"};
constexpr uint8_t PanelRotation = 2;
constexpr bool PanelInversion = true;
constexpr uint32_t PanelPowerOnMs = 150;
constexpr uint8_t TouchAddress = 0x5D;
constexpr uint16_t TouchProduct = 0x8140, TouchStatus = 0x814E, TouchPoint = 0x814F, TouchResolution = 0x8048;
constexpr uint32_t TouchPollMs = 8, TouchReleaseMs = 150;
constexpr uint32_t ButtonDebounceMs = 40;
constexpr uint32_t PreferenceSaveRetryMs = 1000;
constexpr size_t TouchQueueSize = 16;
constexpr size_t SerialLineCapacity = 128 * 1024 + 1;
constexpr int UsbRxCapacity = 32 * 1024;
constexpr size_t UsbReadBudget = 16 * 1024;
constexpr int64_t UsbReadBudgetUs = 2000;

struct TouchSample {
  lv_point_t point;
  bool pressed;
};

Arduino_ESP32QSPI bus(45 /* CS */, 47 /* SCK */, 21 /* D0 */, 48 /* D1 */, 40 /* D2 */, 39 /* D3 */);
Arduino_NV3041A panel(&bus, GFX_NOT_DEFINED, PanelRotation, false);
alignas(4) uint16_t pixels[Width * 16];
agent_panel_color_t panelColor;
bool panelGammaEnabled = true;
agent_model_t *model = nullptr, *incoming = nullptr;
live_source_t live;
ld2450_t radar;
int radarRx = RadarPrimaryRx;
size_t radarBaudIndex = 0;
uint64_t nextRadarProbe = 0;
agent_ui_t *ui = nullptr;
Preferences deskPreferences;
bool deskPreferencesReady = false;
agent_theme_id_t savedTheme = AGENT_THEME_DEFAULT;
uint16_t savedIdleSeconds = AGENT_CLOCK_DEFAULT_SECONDS;
uint32_t savedLogWindow = DESK_LOG_WINDOW_DEFAULT;
uint32_t savedRadarSeat = 0;
bool savedRadarAuto = true;
bool speakerReady = false;
uint16_t savedSound = 0, pendingSound = 0;
uint64_t saveSoundAfter = 0;
uint64_t nextPreferenceSaveAttempt = 0;
bool touchReady = false;
lv_timer_t *touchReadTimer = nullptr;
TouchSample sampled = {}, delivered = {};
TouchSample pendingTouch[TouchQueueSize];
size_t touchHead = 0, touchQueued = 0;
int touchWidth = Width, touchHeight = Height;
int rawTouchX = 0, rawTouchY = 0;
uint32_t lastTouchPoll = 0;
uint32_t lastTouch = 0;
uint32_t touchReports = 0, touchDowns = 0, touchUps = 0, touchErrors = 0;
uint32_t flushCount = 0;
char *serialLine = nullptr;
size_t serialLength = 0;
bool discardLine = false;
int64_t clockLocalEpochMs = 0;
uint64_t clockSyncedAtMs = 0;

uint64_t nowMs() {
  return esp_timer_get_time() / 1000;
}

uint32_t lvglTick() {
  return (uint32_t)nowMs();
}

bool touchRead(uint16_t reg, uint8_t *data, size_t size) {
  Wire.beginTransmission(TouchAddress);
  Wire.write(reg >> 8);
  Wire.write(reg & 0xFF);
  // Match the board's original GT911 driver: set the register pointer, then read it.
  if (Wire.endTransmission() || Wire.requestFrom(TouchAddress, size) != size) return false;
  for (size_t i = 0; i < size; ++i) data[i] = Wire.read();
  return true;
}

bool initTouch() {
  pinMode(TouchInt, OUTPUT);
  pinMode(TouchReset, OUTPUT);
  digitalWrite(TouchInt, LOW);
  digitalWrite(TouchReset, LOW);
  delay(10);
  digitalWrite(TouchReset, HIGH);
  delay(55);
  pinMode(TouchInt, INPUT);
  delay(50);
  if (!Wire.begin(TouchSda, TouchScl, 400000)) return false;
  Wire.setTimeOut(10);
  uint8_t product[3];
  if (!touchRead(TouchProduct, product, sizeof(product)) || memcmp(product, "911", 3)) return false;
  uint8_t resolution[4];
  if (touchRead(TouchResolution, resolution, sizeof(resolution))) {
    int width = resolution[0] | resolution[1] << 8;
    int height = resolution[2] | resolution[3] << 8;
    if (width > 1 && height > 1) {
      touchWidth = width;
      touchHeight = height;
    }
  }
  return true;
}

void enqueueTouch(lv_point_t point, bool pressed) {
  TouchSample sample = {point, pressed};
  if (sample.pressed == sampled.pressed &&
      sample.point.x == sampled.point.x && sample.point.y == sampled.point.y) return;
  if (sample.pressed != sampled.pressed) {
    if (sample.pressed) ++touchDowns;
    else ++touchUps;
  } else if (touchQueued) {
    // Coalesce moves between edges so a redraw cannot fill the queue with drag points.
    size_t latest = (touchHead + touchQueued - 1) % TouchQueueSize;
    if (touchQueued > 1) {
      size_t previous = (latest + TouchQueueSize - 1) % TouchQueueSize;
      if (pendingTouch[previous].pressed == sample.pressed) {
        pendingTouch[latest] = sampled = sample;
        return;
      }
    }
  }
  if (touchQueued == TouchQueueSize) {
    touchHead = (touchHead + 1) % TouchQueueSize;
    --touchQueued;
  }
  pendingTouch[(touchHead + touchQueued++) % TouchQueueSize] = sampled = sample;
}

void pollTouch() {
  uint32_t now = millis();
  if (!touchReady || now - lastTouchPoll < TouchPollMs) return;
  lastTouchPoll = now;
  uint8_t status;
  if (!touchRead(TouchStatus, &status, 1)) {
    ++touchErrors;
  } else if (status & 0x80) {
    uint8_t count = status & 0x0F;
    uint8_t point[8];
    if (count >= 1 && count <= 5 && !touchRead(TouchPoint, point, sizeof(point))) {
      ++touchErrors;
    } else {
      Wire.beginTransmission(TouchAddress);
      Wire.write(TouchStatus >> 8);
      Wire.write(TouchStatus & 0xFF);
      Wire.write((uint8_t)0);
      if (Wire.endTransmission()) {
        ++touchErrors;
      } else if (count <= 5) {
        ++touchReports;
        lastTouch = now;
        TouchSample sample = sampled;
        sample.pressed = count != 0;
        if (sample.pressed) {
          rawTouchX = point[1] | point[2] << 8;
          rawTouchY = point[3] | point[4] << 8;
          // Raw GT911 coordinates start at the lower-right of the displayed UI.
          sample.point.x = (touchWidth - 1 - constrain(rawTouchX, 0, touchWidth - 1)) * (Width - 1) / (touchWidth - 1);
          sample.point.y = (touchHeight - 1 - constrain(rawTouchY, 0, touchHeight - 1)) * (Height - 1) / (touchHeight - 1);
        }
        enqueueTouch(sample.point, sample.pressed);
      }
    }
  }
  if (sampled.pressed && now - lastTouch > TouchReleaseMs) enqueueTouch(sampled.point, false);
}

void readPointer(lv_indev_t *pointer, lv_indev_data_t *data) {
  pollTouch();
  if (touchQueued) {
    bool wasPressed = delivered.pressed;
    delivered = pendingTouch[touchHead];
    touchHead = (touchHead + 1) % TouchQueueSize;
    --touchQueued;
    // Show press and release feedback on this frame. Moves use the display's normal refresh cadence.
    if (wasPressed != delivered.pressed) {
      lv_timer_ready(lv_display_get_refr_timer(lv_indev_get_display(pointer)));
    }
  }
  data->point = delivered.point;
  data->state = delivered.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->continue_reading = touchQueued != 0;
}

void beginPanelRefresh(lv_event_t *event) {
  bool gammaEnabled = !(ui && agent_ui_get_theme(ui) == AGENT_THEME_DEFAULT &&
                        agent_ui_dashboard_shows_provider(ui, AGENT_CLAUDE));
  if (gammaEnabled == panelGammaEnabled) return;
  panelGammaEnabled = gammaEnabled;
  // Redraw every tile under the same curve when the visible view changes color correction.
  auto *display = static_cast<lv_display_t *>(lv_event_get_current_target(event));
  lv_obj_invalidate(lv_display_get_screen_active(display));
}

void flushPanel(lv_display_t *display, const lv_area_t *area, uint8_t *buffer) {
  int32_t width = lv_area_get_width(area), height = lv_area_get_height(area);
  auto *tile = reinterpret_cast<uint16_t *>(buffer);
  auto count = static_cast<uint32_t>(width * height);
  if (panelGammaEnabled) agent_panel_color_prepare_tile(&panelColor, tile, count);
  else lv_draw_sw_rgb565_swap(tile, count);
  panel.draw16bitBeRGBBitmap(area->x1, area->y1, tile, width, height);
  ++flushCount;
  // Read between display tiles so a full-screen redraw cannot swallow a short tap.
  pollTouch();
  lv_display_flush_ready(display);
}

void pollClockButton(uint64_t now) {
  bool down = digitalRead(BootButton) == LOW;
  static bool previous = down, pressed = down;
  static uint64_t changedAt = now;
  if (down != previous) {
    previous = down;
    changedAt = now;
  }
  if (down != pressed && now - changedAt >= ButtonDebounceMs) {
    pressed = down;
    if (pressed) agent_ui_enter_clock(ui);
  }
}

void syncClock(const char *fields, uint64_t now) {
  constexpr int64_t UnixMsAtYear10000 = 253402300800000LL;
  char *end;
  int64_t epochMs = strtoll(fields, &end, 10);
  if (end == fields || *end != ' ' || epochMs <= 0 || epochMs >= UnixMsAtYear10000) return;
  const char *offsetText = end + 1;
  int64_t offset = strtoll(offsetText, &end, 10);
  if (end == offsetText || *end != '\0' || offset <= -86400 || offset >= 86400) return;
  int64_t localMs = epochMs + offset * 1000;
  if (localMs <= 0 || localMs >= UnixMsAtYear10000) return;
  clockLocalEpochMs = localMs;
  clockSyncedAtMs = now;
}

void updateClock(uint64_t now) {
  if (!clockLocalEpochMs) return;
  time_t localSecond = (clockLocalEpochMs + static_cast<int64_t>(now - clockSyncedAtMs)) / 1000;
  static time_t lastSecond = -1;
  if (localSecond == lastSecond) return;
  lastSecond = localSecond;
  // The UTC offset is supplied by the host. Convert the shifted epoch without applying another offset.
  struct tm localTime;
  agent_ui_set_clock_time(ui, gmtime_r(&localSecond, &localTime));
}

bool sendInteraction(void *, const char *id, const char *action, const uint8_t *masks, size_t count) {
  if (!touchReady || live.stale || nowMs() >= live.expires_ms || !Serial || !id || !action) return false;
  const agent_interaction_t *request = nullptr;
  for (size_t i = 0; i < model->interaction_count; ++i) {
    const agent_interaction_t &candidate = model->interactions[i];
    if (!strcmp(candidate.id, id)) {
      request = &candidate;
      break;
    }
  }
  if (!request || (request->expires_ms && nowMs() >= request->expires_ms)) return false;

  char line[64];
  int length;
  if (!strcmp(action, "answer")) {
    if (!request->is_question || !masks || !count || count != request->question_count) return false;
    char selections[AGENT_INTERACTION_QUESTION_LIMIT + 1];
    for (size_t i = 0; i < count; ++i) {
      const agent_interaction_question_t &question = request->questions[i];
      uint8_t mask = masks[i];
      if (!mask || mask >= (1u << question.option_count) ||
          (!question.multi_select && (mask & (mask - 1)))) return false;
      selections[i] = "0123456789abcdef"[mask];
    }
    selections[count] = '\0';
    length = snprintf(line, sizeof(line), "\ninteraction %s answer %s\n", request->id, selections);
  } else {
    if (count || (strcmp(action, "handoff") &&
                  (request->is_question || (strcmp(action, "allow") && strcmp(action, "deny"))))) return false;
    length = snprintf(line, sizeof(line), "\ninteraction %s %s\n", request->id, action);
  }
  return length > 0 && (size_t)length < sizeof(line) && Serial.availableForWrite() >= length &&
    Serial.write(reinterpret_cast<const uint8_t *>(line), (size_t)length) == (size_t)length;
}

bool sendHubAction(void *, const char *ticket, const char *action) {
  if (!touchReady || !Serial || live.stale || nowMs() >= live.expires_ms ||
      model->interaction_count || !agent_hub_allows(&model->hub, ticket, action)) return false;
  char line[64];
  int length = snprintf(line, sizeof(line), "\nteam %s %s\n", ticket, action);
  return length > 0 && (size_t)length < sizeof(line) && Serial.availableForWrite() >= length &&
    Serial.write(reinterpret_cast<const uint8_t *>(line), (size_t)length) == (size_t)length;
}

void printStatus() {
  Serial.printf("DESK/1 PSRAM=%u GT911=%u FLUSH=%lu LIVE=%u SELECTED=%u",
                (unsigned)ESP.getPsramSize(), (unsigned)touchReady, (unsigned long)flushCount,
                (unsigned)!live.stale, (unsigned)model->selected);
  size_t page = ui ? agent_ui_session_page(ui) : 0;
  size_t count = agent_model_session_count(model);
  for (size_t i = 0; ui && i < AGENT_SESSION_COUNT; ++i) {
    const agent_session_t *session = agent_ui_session_on_page(ui, i);
    if (!session) break;
    Serial.printf(" %s=%s", session->agent == AGENT_CODEX ? "codex" : "claude",
                  agent_state_name(session->state));
  }
  Serial.printf(" DETAILS=%u TOUCH=%dx%d",
                (unsigned)(ui && agent_ui_details_visible(ui)), touchWidth, touchHeight);
  Serial.printf(" CAPACITY=%u SESSIONS=%u PAGE=%u RESET=%d UPTIME=%lu LCDINV=%u LCDROT=%u FILTER=%s",
                AGENT_SESSION_LIMIT, (unsigned)count, (unsigned)page + 1,
                (int)esp_reset_reason(), (unsigned long)millis(),
                (unsigned)PanelInversion, (unsigned)PanelRotation,
                ui && agent_ui_hides_offline(ui) ? "online" : "all");
  Serial.printf(" CLOCK=1 CLOCK_SYNC=%u CLOCK_VIEW=%u CLOCK_IDLE_S=%u MODEL_TOKEN_HISTORY=1 LCD_GAMMA_X100=%u%s",
                (unsigned)(clockLocalEpochMs != 0), (unsigned)(ui && agent_ui_clock_visible(ui)),
                ui ? agent_ui_idle_seconds(ui) : 0U,
                panelGammaEnabled ? AGENT_PANEL_GAMMA_X100 : 100U, ui && touchReady ? " INTERACTION=1" : "");
  // Keep DESK/1 under the 512-byte limit of existing bridges.
  Serial.printf(" TEAM=1 TEAM_FEED=2 TEAM_DESC=1 TEAM_PEER=1 TEAM_OPS=%u FW=0.7.0 RADAR=%s RADAR_AUTO=%u RADAR_TARGETS=%u AWAY=%u SPK=%u\n",
                (unsigned)(ui && touchReady), RadarStates[radar.presence], (unsigned)(ui && agent_ui_radar_auto(ui)),
                (unsigned)radar.targets, (unsigned)(ui && agent_ui_page(ui) == DESK_AWAY),
                (unsigned)(speakerError() == ESP_OK));
  // Counters grow over time. Keep them out of the bounded capability line.
  Serial.printf("TOUCH/1 REPORTS=%lu DOWN=%lu UP=%lu I2CERR=%lu RAW=%d,%d XY=%d,%d\n",
                (unsigned long)touchReports, (unsigned long)touchDowns, (unsigned long)touchUps,
                (unsigned long)touchErrors, rawTouchX, rawTouchY, (int)sampled.point.x, (int)sampled.point.y);
}

void reportSound(bool test) {
  desk_sound_settings_t s = agent_ui_sound_settings(ui);
  int error = speakerError();
  bool queued = test && error == ESP_OK && agent_ui_preview_sound(ui, AGENT_CODEX, DESK_SOUND_DONE);
  Serial.printf("SOUND/1 SPK=%u VOL=%u MUTE=%u WAIT=%u ERROR=%u DONE=%u QUIET_AWAY=%u PLAYS=%lu ERR=%d TEST=%s\n",
                (unsigned)(error == ESP_OK), (unsigned)s.volume, (unsigned)s.muted,
                (unsigned)((s.alerts >> DESK_SOUND_WAIT) & 1), (unsigned)((s.alerts >> DESK_SOUND_ERROR) & 1),
                (unsigned)((s.alerts >> DESK_SOUND_DONE) & 1), (unsigned)s.quiet_away,
                (unsigned long)speakerPlays(), error, !test ? "none" : queued ? "queued" : "skipped");
}

void pollRadar(uint64_t now) {
  uint8_t bytes[256];
  int available = Serial1.available();
  size_t count = available > 0 ? Serial1.read(bytes, min((size_t)available, sizeof(bytes))) : 0;
  ld2450_update(&radar, bytes, count, now);
  if (radar.presence != AGENT_RADAR_OFFLINE) {
    nextRadarProbe = now + RadarProbeIntervalMs;
    return;
  }
  if (now < nextRadarProbe) return;

  // Receive only. A valid stream locks both the P1 input and the baud rate.
  int alternate = radarRx == RadarPrimaryRx ? RadarAlternateRx : RadarPrimaryRx;
  if (Serial1.setPins(alternate, -1)) {
    if (alternate == RadarPrimaryRx) {
      radarBaudIndex = (radarBaudIndex + 1) % RadarBaudCount;
      Serial1.updateBaudRate(RadarBaudRates[radarBaudIndex]);
    }
    Serial1.flush(false);
    ld2450_reset_stream(&radar);
    radarRx = alternate;
  }
  nextRadarProbe = now + RadarProbeIntervalMs;
}

void handleUsbLine(uint64_t now) {
  if (!discardLine && serialLength) {
    serialLine[serialLength] = '\0';
    if (!strcmp(serialLine, "ping")) {
      printStatus();
    } else if (!strcmp(serialLine, "sound")) {
      reportSound(false);
    } else if (!strcmp(serialLine, "sound test")) {
      reportSound(true);
    } else if (!strcmp(serialLine, "radar")) {
      Serial.printf("RADAR/1 RADAR=%s RADAR_RX=%d RADAR_BAUD=%lu RADAR_BYTES=%lu RADAR_FRAMES=%lu RADAR_TARGETS=%u\n",
                    RadarStates[radar.presence], radarRx, (unsigned long)RadarBaudRates[radarBaudIndex],
                    (unsigned long)radar.received_bytes, (unsigned long)radar.frames, (unsigned)radar.targets);
    } else if (!strncmp(serialLine, "clock ", sizeof("clock ") - 1)) {
      syncClock(serialLine + sizeof("clock ") - 1, now);
    } else if (serialLine[0] == '{') {
      char error[160];
      uint64_t generated;
      if (agent_source_parse_live_frame(incoming, serialLine, now, &generated, error, sizeof(error))) {
        live_source_accept(&live, model, incoming, generated, 0, now);
      }
    }
  }
  discardLine = false;
  serialLength = 0;
}

void pollUsb(uint64_t now) {
  uint8_t chunk[512];
  int64_t deadline = esp_timer_get_time() + UsbReadBudgetUs;
  for (size_t used = 0; used < UsbReadBudget;) {
    int available = Serial.available();
    // HWCDC drops incoming bytes when its queue fills. Drain bursts above half capacity.
    if (available <= 0 || (available < UsbRxCapacity / 2 && esp_timer_get_time() >= deadline)) break;
    size_t n = Serial.read(chunk, sizeof(chunk));
    if (!n) break;
    used += n;
    for (size_t i = 0; i < n; ++i) {
      char ch = (char)chunk[i];
      if (ch == '\r') continue;
      if (ch == '\n') handleUsbLine(now);
      else if (ch == '\0' || serialLength == SerialLineCapacity - 1) discardLine = true;
      else if (!discardLine) serialLine[serialLength++] = ch;
    }
  }
}

void restorePreferences() {
  if (!ui) return;
  deskPreferencesReady = deskPreferences.begin("agent-desk");
  if (!deskPreferencesReady) return;
  uint8_t saved = deskPreferences.getUChar("theme", AGENT_THEME_DEFAULT);
  if (saved < AGENT_THEME_COUNT) savedTheme = static_cast<agent_theme_id_t>(saved);
  agent_ui_set_theme(ui, savedTheme);
  agent_ui_set_idle_seconds(ui, deskPreferences.getUShort("idleSeconds", AGENT_CLOCK_DEFAULT_SECONDS));
  savedIdleSeconds = agent_ui_idle_seconds(ui);
  agent_ui_set_log_window(ui, deskPreferences.getUInt("log-window", DESK_LOG_WINDOW_DEFAULT));
  savedLogWindow = agent_ui_log_window(ui);
  savedSound = pendingSound = deskPreferences.getUShort("sound-v1", desk_sound_pack(desk_sound_defaults()));
  agent_ui_set_sound_settings(ui, desk_sound_unpack(savedSound));
  savedRadarAuto = deskPreferences.getBool("radar-auto", true);
  agent_ui_set_radar_auto(ui, savedRadarAuto);
  savedRadarSeat = deskPreferences.getUInt("radar-seat", 0);
  agent_radar_point_t seat = {static_cast<int16_t>(savedRadarSeat & 0xffff),
                              static_cast<int16_t>(savedRadarSeat >> 16)};
  agent_ui_set_radar_seat(ui, seat);
  ld2450_set_calibration(&radar, seat);
}

void persistPreferences(uint64_t now) {
  if (!deskPreferencesReady || now < nextPreferenceSaveAttempt) return;
  // Coalesce a slider drag and save all sound options atomically.
  uint16_t sound = desk_sound_pack(agent_ui_sound_settings(ui));
  if (sound != pendingSound) {
    pendingSound = sound;
    saveSoundAfter = now + 600;
  }
  if (sound != savedSound && now >= saveSoundAfter) {
    if (deskPreferences.putUShort("sound-v1", sound) == sizeof(sound)) savedSound = sound;
    else nextPreferenceSaveAttempt = now + PreferenceSaveRetryMs;
  }
  agent_theme_id_t theme = agent_ui_get_theme(ui);
  if (theme != savedTheme) {
    if (deskPreferences.putUChar("theme", static_cast<uint8_t>(theme)) == sizeof(uint8_t))
      savedTheme = theme;
    else nextPreferenceSaveAttempt = now + PreferenceSaveRetryMs;
  }
  uint16_t seconds = agent_ui_idle_seconds(ui);
  if (seconds != savedIdleSeconds) {
    if (deskPreferences.putUShort("idleSeconds", seconds) == sizeof(seconds))
      savedIdleSeconds = seconds;
    else nextPreferenceSaveAttempt = now + PreferenceSaveRetryMs;
  }
  uint32_t window = agent_ui_log_window(ui);
  if (window != savedLogWindow) {
    if (deskPreferences.putUInt("log-window", window) == sizeof(window)) savedLogWindow = window;
    else nextPreferenceSaveAttempt = now + PreferenceSaveRetryMs;
  }
  bool automatic = agent_ui_radar_auto(ui);
  if (automatic != savedRadarAuto) {
    if (deskPreferences.putBool("radar-auto", automatic)) savedRadarAuto = automatic;
    else nextPreferenceSaveAttempt = now + PreferenceSaveRetryMs;
  }
  agent_radar_point_t seat = agent_ui_get_radar_seat(ui);
  uint32_t packed = (static_cast<uint32_t>(static_cast<uint16_t>(seat.y)) << 16) | static_cast<uint16_t>(seat.x);
  if (packed != savedRadarSeat) {
    if (deskPreferences.putUInt("radar-seat", packed) == sizeof(packed)) savedRadarSeat = packed;
    else nextPreferenceSaveAttempt = now + PreferenceSaveRetryMs;
  }
}

void setup() {
  speakerPinsLow();
  Serial.setRxBufferSize(UsbRxCapacity);
  Serial.setTxTimeoutMs(25);
  Serial.begin(115200);
  pinMode(Backlight, OUTPUT);
  digitalWrite(Backlight, LOW);
  if (!psramFound()) {
    Serial.println("DESK/1 init failed: PSRAM");
    return;
  }
  model = static_cast<agent_model_t *>(ps_calloc(2, sizeof(*model)));
  serialLine = static_cast<char *>(ps_malloc(SerialLineCapacity));
  // The NV3041A has no wired reset pin. Let it power up before sending its software reset.
  delay(PanelPowerOnMs);
  if (!model || !serialLine || !panel.begin()) {
    Serial.println("DESK/1 init failed: PSRAM or LCD");
    return;
  }
  incoming = model + 1;
  touchReady = initTouch();
  // Restore the board's display settings after both controllers settle, before drawing.
  panel.setRotation(PanelRotation);
  panel.invertDisplay(PanelInversion);
  agent_panel_color_init(&panelColor);
  // BOOT shares GPIO0 with the panel TE output, which the driver leaves disabled.
  pinMode(BootButton, INPUT_PULLUP);
  live_source_init(&live, model, nowMs());
  lv_init();
  lv_tick_set_cb(lvglTick);
  lv_display_t *display = lv_display_create(Width, Height);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_add_event_cb(display, beginPanelRefresh, LV_EVENT_REFR_START, nullptr);
  lv_display_set_flush_cb(display, flushPanel);
  if (touchReady) {
    lv_indev_t *pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer, display);
    lv_indev_set_read_cb(pointer, readPointer);
    touchReadTimer = lv_indev_get_read_timer(pointer);
  }
  ui = agent_ui_create(lv_screen_active(), model);
  if (ui && touchReady) {
    agent_ui_set_interaction_callback(ui, sendInteraction, nullptr);
    agent_ui_set_hub_callback(ui, sendHubAction, nullptr);
  }
  restorePreferences();
  lv_refr_now(display);
  digitalWrite(Backlight, HIGH);
  pinMode(RadarPrimaryRx, INPUT);
  pinMode(RadarAlternateRx, INPUT);
  Serial1.setRxBufferSize(1024);
  Serial1.begin(RadarBaudRates[radarBaudIndex], SERIAL_8N1, radarRx, -1);
  nextRadarProbe = nowMs() + RadarProbeIntervalMs;
  speakerReady = ui && speakerBegin();
  if (speakerReady) agent_ui_set_sound_callback(ui, speakerSubmit, nullptr);
  printStatus();
}

void loop() {
  if (!ui) {
    delay(4);
    return;
  }

  pollTouch();
  if (touchQueued) lv_timer_ready(touchReadTimer);
  uint64_t now = nowMs();
  pollClockButton(now);
  lv_timer_handler();

  now = nowMs();
  ld2450_set_calibration(&radar, agent_ui_get_radar_seat(ui));
  pollRadar(now);
  pollUsb(now);
  live_source_expire(&live, model, now);
  static uint64_t nextUpdate = 0;
  if (now >= nextUpdate) {
    updateClock(now);
    if (speakerReady && speakerError() != ESP_OK) {
      speakerReady = false;
      agent_ui_set_sound_callback(ui, nullptr, nullptr);
    }
    agent_ui_queue_sounds(ui, live.sound_events);
    live.sound_events = 0;
    agent_ui_radar_sample(ui, radar.presence, radar.points, radar.targets);
    agent_ui_update(ui, now, false);
    nextUpdate = now + (agent_ui_clock_visible(ui) ? 32 : 60);
  }
  persistPreferences(now);
  delay(sampled.pressed || touchQueued || Serial.available() > 0 ? 1 : 2);
}
