#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <lvgl.h>

extern "C" {
#include "src/agent_ui.h"
#include "src/demo_source.h"
#include "src/live_source.h"
}

#if !CONFIG_IDF_TARGET_ESP32S3 || !ARDUINO_USB_CDC_ON_BOOT || ARDUINO_USB_MODE != 1
#error "Build for ESP32-S3 with Hardware CDC on boot"
#endif

// The shared text renderer uses a 4 KiB stack buffer while the detail view is open.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

constexpr int Width = 480, Height = 272;
constexpr int Backlight = 1, TouchSda = 8, TouchScl = 4, TouchInt = 3, TouchReset = 38;
constexpr uint8_t PanelRotation = 2;
constexpr bool PanelInversion = true;
constexpr uint32_t PanelPowerOnMs = 150;
constexpr uint8_t TouchAddress = 0x5D;
constexpr uint16_t TouchProduct = 0x8140, TouchStatus = 0x814E, TouchPoint = 0x814F, TouchResolution = 0x8048;
constexpr uint32_t TouchPollMs = 8, TouchReleaseMs = 150;
constexpr size_t TouchQueueSize = 16;
constexpr size_t SerialLineCapacity = 128 * 1024 + 1;
constexpr size_t UsbReadBudget = 16 * 1024;

struct TouchSample {
  lv_point_t point;
  bool pressed;
};

Arduino_ESP32QSPI bus(45 /* CS */, 47 /* SCK */, 21 /* D0 */, 48 /* D1 */, 40 /* D2 */, 39 /* D3 */);
Arduino_NV3041A panel(&bus, GFX_NOT_DEFINED, PanelRotation, false);
alignas(4) uint16_t pixels[Width * 16];
agent_model_t *model = nullptr, *incoming = nullptr;
live_source_t live;
agent_ui_t *ui = nullptr;
bool touchReady = false;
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

void readPointer(lv_indev_t *, lv_indev_data_t *data) {
  pollTouch();
  if (touchQueued) {
    delivered = pendingTouch[touchHead];
    touchHead = (touchHead + 1) % TouchQueueSize;
    --touchQueued;
  }
  data->point = delivered.point;
  data->state = delivered.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->continue_reading = touchQueued != 0;
}

void flushPanel(lv_display_t *display, const lv_area_t *area, uint8_t *buffer) {
  panel.draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)buffer,
                           lv_area_get_width(area), lv_area_get_height(area));
  ++flushCount;
  // Read between display tiles so a full-screen redraw cannot swallow a short tap.
  pollTouch();
  lv_display_flush_ready(display);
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
  Serial.printf(" DETAILS=%u TOUCH=%dx%d REPORTS=%lu DOWN=%lu UP=%lu I2CERR=%lu RAW=%d,%d XY=%d,%d",
                (unsigned)(ui && agent_ui_details_visible(ui)), touchWidth, touchHeight,
                (unsigned long)touchReports, (unsigned long)touchDowns, (unsigned long)touchUps,
                (unsigned long)touchErrors, rawTouchX, rawTouchY, (int)sampled.point.x, (int)sampled.point.y);
  Serial.printf(" CAPACITY=%u SESSIONS=%u PAGE=%u RESET=%d UPTIME=%lu LCDINV=%u LCDROT=%u FILTER=%s\n",
                AGENT_SESSION_LIMIT, (unsigned)count, (unsigned)page + 1,
                (int)esp_reset_reason(), (unsigned long)millis(),
                (unsigned)PanelInversion, (unsigned)PanelRotation,
                ui && agent_ui_hides_offline(ui) ? "online" : "all");
}

void handleUsbLine(uint64_t now) {
  if (!discardLine && serialLength) {
    serialLine[serialLength] = '\0';
    if (!strcmp(serialLine, "ping")) {
      printStatus();
    } else if (serialLine[0] == '{') {
      char error[160];
      uint64_t generated;
      if (agent_source_parse_json(incoming, serialLine, now, true, &generated, error, sizeof(error))) {
        live_source_accept(&live, model, incoming, generated, 0, now);
      }
    }
  }
  discardLine = false;
  serialLength = 0;
}

void pollUsb(uint64_t now) {
  uint8_t chunk[512];
  for (size_t used = 0; used < UsbReadBudget && Serial.available();) {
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

void setup() {
  Serial.setRxBufferSize(32 * 1024);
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
  live_source_init(&live, model, nowMs());
  lv_init();
  lv_tick_set_cb(lvglTick);
  lv_display_t *display = lv_display_create(Width, Height);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flushPanel);
  if (touchReady) {
    lv_indev_t *pointer = lv_indev_create();
    lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer, display);
    lv_indev_set_read_cb(pointer, readPointer);
  }
  ui = agent_ui_create(lv_screen_active(), model);
  lv_refr_now(display);
  digitalWrite(Backlight, HIGH);
  printStatus();
}

void loop() {
  if (ui) {
    pollTouch();
    uint64_t now = nowMs();
    pollUsb(now);
    live_source_expire(&live, model, now);
    static uint64_t nextUpdate = 0;
    if (now >= nextUpdate) {
      agent_ui_update(ui, now, false);
      nextUpdate = now + 60;
    }
    lv_timer_handler();
  }
  delay(4);
}
