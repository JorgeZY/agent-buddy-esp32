#include "desk_speaker.h"
#include <atomic>
#include <driver/gpio.h>
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>

namespace {
// JC4827W543C: on-board NS4168, P7 / Speak. There is no software EN pin.
constexpr gpio_num_t Bclk = GPIO_NUM_42, Lrck = GPIO_NUM_2, Data = GPIO_NUM_41;
constexpr size_t Frames = 96;  // 6 ms per DMA buffer at 16 kHz.
i2s_chan_handle_t tx = nullptr;
QueueHandle_t commands = nullptr;
std::atomic<int> errorCode{ESP_ERR_INVALID_STATE};
std::atomic<uint32_t> plays{0};

void playTask(void *) {
  desk_sound_synth_t synth = {};
  int16_t pcm[Frames];
  int32_t slots[Frames];
  for (;;) {
    desk_sound_command_t command;
    // DMA keeps clocking zeros in the absence of writes. Sleep between
    // chimes, and poll once per buffer while playing for mute/replacement.
    bool start = false;
    if (xQueueReceive(commands, &command, synth.current.volume ? 0 : portMAX_DELAY) == pdTRUE) {
      desk_sound_start(&synth, command);
      start = command.volume != 0;
    }
    if (!synth.current.volume) continue;
    desk_sound_render(&synth, pcm, Frames);
    for (size_t i = 0; i < Frames; ++i) slots[i] = static_cast<int32_t>(pcm[i]) * 65536;
    size_t sent = 0;
    esp_err_t result = i2s_channel_write(tx, slots, sizeof(slots), &sent, 100);
    if (result != ESP_OK || sent != sizeof(slots)) {
      errorCode = result != ESP_OK ? result : ESP_FAIL;
      i2s_channel_disable(tx);
      i2s_del_channel(tx);
      speakerPinsLow();
      vTaskDelete(nullptr);
      return;
    }
    if (start) ++plays;
  }
}
}  // namespace

void speakerPinsLow() {
  const gpio_num_t pins[] = {Lrck, Bclk, Data};
  for (gpio_num_t pin : pins) {
    gpio_reset_pin(pin);
    gpio_set_level(pin, 0);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
  }
}

bool speakerBegin() {
  i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  channel.dma_desc_num = 4;
  channel.dma_frame_num = Frames;
  channel.auto_clear_after_cb = true;  // Never repeat the final buffer on underrun.
  i2s_std_config_t config = {};
  config.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(DESK_SOUND_RATE);
  config.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
  config.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
  config.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  config.gpio_cfg.bclk = Bclk;
  config.gpio_cfg.ws = Lrck;
  config.gpio_cfg.dout = Data;
  config.gpio_cfg.din = I2S_GPIO_UNUSED;
  commands = xQueueCreate(1, sizeof(desk_sound_command_t));
  esp_err_t result = commands ? i2s_new_channel(&channel, &tx, nullptr) : ESP_ERR_NO_MEM;
  if (result == ESP_OK) result = i2s_channel_init_std_mode(tx, &config);
  if (result == ESP_OK) result = i2s_channel_enable(tx);
  if (result == ESP_OK) {
    if (xTaskCreatePinnedToCore(playTask, "desk-sound", 4096, nullptr, 2, nullptr, 0) == pdPASS) {
      errorCode = ESP_OK;
      return true;
    }
    i2s_channel_disable(tx);
    result = ESP_ERR_NO_MEM;
  }
  if (tx) i2s_del_channel(tx);
  if (commands) vQueueDelete(commands);
  speakerPinsLow();
  errorCode = result;
  return false;
}

void speakerSubmit(void *, desk_sound_command_t command) {
  if (errorCode == ESP_OK) xQueueOverwrite(commands, &command);
}

int speakerError() { return errorCode.load(); }
uint32_t speakerPlays() { return plays.load(); }
