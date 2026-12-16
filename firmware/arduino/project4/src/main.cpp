#include <Arduino.h>
#include <driver/i2s_std.h>
#include <esp_err.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

namespace {
constexpr gpio_num_t MIC_BCLK = GPIO_NUM_5, MIC_WS = GPIO_NUM_4, MIC_DIN = GPIO_NUM_6;
constexpr gpio_num_t AMP_BCLK = GPIO_NUM_16, AMP_WS = GPIO_NUM_15, AMP_DOUT = GPIO_NUM_17;
constexpr int DISP_SCK = 12, DISP_MOSI = 11, DISP_DC = 10;
constexpr int DISP_CS = 9, DISP_RST = 8, DISP_BL = 7;
constexpr uint32_t SAMPLE_RATE = 16000;
constexpr size_t BLOCK_FRAMES = 160;
constexpr int16_t TONE_AMP = 600;
constexpr uint32_t ANIM_TICK_MS = 80, FULL_PUSH_MIN_MS = 120;
constexpr int EYE_X = 65, EYE_Y = 70, MOUTH_X = 60, MOUTH_Y = 146;

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
constexpr uint16_t C_BG = rgb565(8, 12, 20);
constexpr uint16_t C_WHITE = rgb565(240, 240, 240);
constexpr uint16_t C_DIM = rgb565(90, 110, 130);
constexpr uint16_t C_ACCENT = rgb565(80, 200, 255);

enum class AssistantState : uint8_t { Idle, Listening, Thinking, Speaking };
volatile AssistantState g_state = AssistantState::Idle;
volatile bool g_tone = true;
volatile bool g_calibrate = false;
volatile int g_mic_peak = 0;

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_GC9A01 panel_;
  lgfx::Bus_SPI bus_;
 public:
  LGFX() {
    auto b = bus_.config();
    b.spi_host = SPI2_HOST;
    b.spi_mode = 0;
    b.freq_write = 40000000;
    b.freq_read = 16000000;
    b.spi_3wire = true;
    b.use_lock = true;
    b.dma_channel = SPI_DMA_CH_AUTO;
    b.pin_sclk = DISP_SCK;
    b.pin_mosi = DISP_MOSI;
    b.pin_miso = -1;
    b.pin_dc = DISP_DC;
    bus_.config(b);
    panel_.setBus(&bus_);
    auto p = panel_.config();
    p.pin_cs = DISP_CS;
    p.pin_rst = DISP_RST;
    p.pin_busy = -1;
    p.panel_width = 240;
    p.panel_height = 240;
    p.offset_x = 0;
    p.offset_y = 0;
    p.readable = false;
    p.invert = true;     // verify against your module
    p.rgb_order = false; // verify against your module
    p.dlen_16bit = false;
    p.bus_shared = false;
    panel_.config(p);
  }
};

LGFX tft;
LGFX_Sprite face(&tft), eyes(&tft), mouth(&tft);

i2s_chan_handle_t rx_chan = nullptr, tx_chan = nullptr;
int32_t rx_raw[BLOCK_FRAMES][2];
int16_t tx_pcm[BLOCK_FRAMES][2];

void draw_calibration() {
  const uint16_t bars[8] = {
      rgb565(255, 0, 0), rgb565(0, 255, 0), rgb565(0, 0, 255), C_WHITE,
      rgb565(255, 255, 0), rgb565(0, 255, 255), rgb565(255, 0, 255), C_DIM};
  tft.fillScreen(C_BG);
  tft.drawCircle(120, 120, 118, C_WHITE);
  tft.drawRect(0, 0, 240, 240, C_WHITE);
  tft.drawFastHLine(0, 120, 240, C_WHITE);
  tft.drawFastVLine(120, 0, 240, C_WHITE);
  for (int i = 0; i < 8; ++i) tft.fillRect(i * 30, 104, 30, 32, bars[i]);
}

void draw_face_base(AssistantState s) {
  face.fillSprite(C_BG);
  const uint16_t ring = (s == AssistantState::Listening) ? C_ACCENT : C_DIM;
  face.drawCircle(120, 120, 117, ring);
  face.drawCircle(120, 120, 116, ring);
  face.pushSprite(0, 0);
}

void draw_eyes(AssistantState s, bool blink) {
  eyes.fillSprite(C_BG);
  if (blink) {
    eyes.fillRoundRect(18, 31, 28, 8, 4, C_DIM);
    eyes.fillRoundRect(64, 31, 28, 8, 4, C_DIM);
  } else if (s == AssistantState::Listening) {
    eyes.fillCircle(32, 35, 18, C_WHITE);
    eyes.fillCircle(78, 35, 18, C_WHITE);
    eyes.fillCircle(40, 35, 6, C_BG);
    eyes.fillCircle(86, 35, 6, C_BG);
  } else if (s == AssistantState::Thinking) {
    eyes.fillCircle(32, 35, 14, C_ACCENT);
    eyes.fillCircle(78, 35, 14, C_ACCENT);
    eyes.fillCircle(38, 29, 5, C_BG);
    eyes.fillCircle(84, 29, 5, C_BG);
  } else if (s == AssistantState::Speaking) {
    eyes.fillRoundRect(18, 24, 28, 22, 8, C_WHITE);
    eyes.fillRoundRect(64, 24, 28, 22, 8, C_WHITE);
  } else {
    eyes.fillRoundRect(18, 31, 28, 8, 4, C_WHITE);
    eyes.fillRoundRect(64, 31, 28, 8, 4, C_WHITE);
  }
  eyes.pushSprite(EYE_X, EYE_Y);
}

void draw_mouth(AssistantState s, uint32_t tick) {
  mouth.fillSprite(C_BG);
  if (s == AssistantState::Listening) {
    mouth.fillCircle(60, 24, 10, C_WHITE);
  } else if (s == AssistantState::Thinking) {
    mouth.fillCircle(44, 26, 4, C_DIM);
    mouth.fillCircle(60, 26, 4, C_DIM);
    mouth.fillCircle(76, 26, 4, C_DIM);
  } else if (s == AssistantState::Speaking) {
    const int h = 8 + static_cast<int>((tick % 4) * 6);
    mouth.fillRoundRect(40, 28 - h / 2, 40, h, 8, C_WHITE);
  } else {
    mouth.fillRoundRect(42, 25, 36, 6, 3, C_DIM);
  }
  mouth.pushSprite(MOUTH_X, MOUTH_Y);
}

void display_task(void*) {
  tft.init();
  tft.setRotation(0);
  pinMode(DISP_BL, OUTPUT);
  digitalWrite(DISP_BL, HIGH);
  face.setPsram(true);
  face.setColorDepth(16);
  eyes.setColorDepth(16);
  mouth.setColorDepth(16);
  if (!face.createSprite(240, 240) || !eyes.createSprite(110, 70) ||
      !mouth.createSprite(120, 56)) {
    Serial.println("sprite allocation failed");
    vTaskDelete(nullptr);
  }
  AssistantState shown = AssistantState::Idle;
  uint32_t tick = 0, last_tick = 0, last_full = 0, last_blink = 0;
  draw_face_base(shown);
  draw_eyes(shown, false);
  draw_mouth(shown, tick);
  for (;;) {
    if (g_calibrate) {
      g_calibrate = false;
      draw_calibration();
      Serial.println("calibration frame drawn");
      vTaskDelay(pdMS_TO_TICKS(1000));
      draw_face_base(shown);
      draw_eyes(shown, false);
      draw_mouth(shown, tick);
    }
    const AssistantState s = g_state;
    const uint32_t now = millis();
    if (s != shown && now - last_full >= FULL_PUSH_MIN_MS) {
      shown = s;
      tick = 0;
      last_tick = now;
      last_blink = now;
      draw_face_base(shown);
      draw_eyes(shown, false);
      draw_mouth(shown, tick);
      last_full = now;
    }
    if (now - last_tick >= ANIM_TICK_MS) {
      last_tick = now;
      ++tick;
      bool blink = false;
      if (shown == AssistantState::Idle && now - last_blink >= 3200) {
        blink = true;
        last_blink = now;
      }
      draw_eyes(shown, blink);
      draw_mouth(shown, tick);
    }
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}

i2s_std_config_t std_cfg(i2s_data_bit_width_t bits, gpio_num_t bclk, gpio_num_t ws,
                         gpio_num_t dout, gpio_num_t din) {
  i2s_std_config_t c = {};
  c.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE);
  c.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits, I2S_SLOT_MODE_STEREO);
  c.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  c.gpio_cfg.bclk = bclk;
  c.gpio_cfg.ws = ws;
  c.gpio_cfg.dout = dout;
  c.gpio_cfg.din = din;
  return c;
}

void init_audio() {
  i2s_chan_config_t rx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  i2s_chan_config_t tx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  rx_cfg.dma_desc_num = tx_cfg.dma_desc_num = 6;
  rx_cfg.dma_frame_num = tx_cfg.dma_frame_num = BLOCK_FRAMES;
  ESP_ERROR_CHECK(i2s_new_channel(&rx_cfg, nullptr, &rx_chan));
  ESP_ERROR_CHECK(i2s_new_channel(&tx_cfg, &tx_chan, nullptr));
  const auto rx_std = std_cfg(I2S_DATA_BIT_WIDTH_32BIT, MIC_BCLK, MIC_WS,
                              I2S_GPIO_UNUSED, MIC_DIN);
  const auto tx_std = std_cfg(I2S_DATA_BIT_WIDTH_16BIT, AMP_BCLK, AMP_WS,
                              AMP_DOUT, I2S_GPIO_UNUSED);
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &rx_std));
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan, &tx_std));
}

void audio_task(void*) {
  init_audio();
  bool tx_on = false, rx_on = false;
  uint32_t phase = 0;
  for (;;) {
    const AssistantState s = g_state;
    const bool want_tx = (s == AssistantState::Speaking) && g_tone;
    if (want_tx) {
      if (rx_on) { i2s_channel_disable(rx_chan); rx_on = false; }
      if (!tx_on && i2s_channel_enable(tx_chan) == ESP_OK) tx_on = true;
      if (!tx_on) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
      for (size_t i = 0; i < BLOCK_FRAMES; ++i) {
        phase += 400;
        if (phase >= SAMPLE_RATE) phase -= SAMPLE_RATE;
        const int16_t v = (phase < SAMPLE_RATE / 2) ? TONE_AMP : -TONE_AMP;
        tx_pcm[i][0] = tx_pcm[i][1] = v;
      }
      size_t written = 0;
      const esp_err_t err = i2s_channel_write(tx_chan, tx_pcm, sizeof(tx_pcm), &written, 100);
      if (err != ESP_OK || written != sizeof(tx_pcm)) {
        Serial.printf("TX partial %u/%u\n", unsigned(written), unsigned(sizeof(tx_pcm)));
      }
    } else {
      if (tx_on) { i2s_channel_disable(tx_chan); tx_on = false; }
      if (!rx_on && i2s_channel_enable(rx_chan) == ESP_OK) rx_on = true;
      if (!rx_on) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
      size_t got = 0;
      const esp_err_t err = i2s_channel_read(rx_chan, rx_raw, sizeof(rx_raw), &got, 30);
      if (err == ESP_OK && got >= sizeof(rx_raw[0])) {
        const size_t frames = got / sizeof(rx_raw[0]);
        int peak = 0;
        for (size_t i = 0; i < frames; ++i) {
          const int v = static_cast<int16_t>(static_cast<uint32_t>(rx_raw[i][0]) >> 16);
          const int mag = v < 0 ? -v : v;
          if (mag > peak) peak = mag;
        }
        g_mic_peak = peak;
      }
    }
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("display assistant starting");
  if (!psramFound()) { Serial.println("PSRAM missing; halt"); while (true) delay(1000); }
  xTaskCreatePinnedToCore(display_task, "display", 8192, nullptr, 2, nullptr, 0);
  xTaskCreatePinnedToCore(audio_task, "audio", 6144, nullptr, 3, nullptr, 1);
}

void loop() {
  if (Serial.available()) {
    const char c = Serial.read();
    if (c >= '1' && c <= '4') g_state = static_cast<AssistantState>(c - '1');
    else if (c == 't') g_tone = !g_tone;
    else if (c == 'c') g_calibrate = true;
  }
  static uint32_t last = 0;
  if (millis() - last >= 2000) {
    last = millis();
    Serial.printf("state=%u peak=%d heap=%u psram=%u\n", unsigned(g_state),
                  g_mic_peak, unsigned(ESP.getFreeHeap()), unsigned(ESP.getFreePsram()));
  }
  delay(5);
}
