#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <esp_err.h>

namespace {
constexpr gpio_num_t MIC_BCLK = GPIO_NUM_5, MIC_WS = GPIO_NUM_4, MIC_DIN = GPIO_NUM_6;
constexpr gpio_num_t AMP_BCLK = GPIO_NUM_16, AMP_WS = GPIO_NUM_15, AMP_DOUT = GPIO_NUM_17;
constexpr uint8_t PTT_PIN = 7;
constexpr uint32_t SAMPLE_RATE = 16000;
constexpr size_t BLOCK_FRAMES = 160;
constexpr size_t MAX_TURN_SAMPLES = 8 * SAMPLE_RATE;
constexpr size_t MAX_REPLY_BYTES = 12 * SAMPLE_RATE * sizeof(int16_t);
constexpr uint32_t DEBOUNCE_MS = 30, TAIL_GUARD_MS = 150;
constexpr char WIFI_SSID[] = "YOUR_WIFI_SSID";
constexpr char WIFI_PASSWORD[] = "YOUR_WIFI_PASSWORD";
constexpr char GATEWAY_URL[] = "http://YOUR_GATEWAY_HOST:8080/v1/voice/turn";
constexpr char DEVICE_TOKEN[] = "YOUR_DEVICE_TOKEN";

enum class State : uint8_t { Idle, Recording, Cooldown };
i2s_chan_handle_t rx_chan = nullptr, tx_chan = nullptr;
int32_t rx_raw[BLOCK_FRAMES][2];
int16_t tx_pcm[BLOCK_FRAMES][2];
int16_t* turn_pcm = nullptr;
size_t turn_samples = 0;
bool turn_overflow = false, rx_active = false, tx_active = false;
bool resume_on_hold = false;
State state = State::Idle;
uint32_t cooldown_start = 0;

i2s_std_config_t make_std_config(i2s_data_bit_width_t bits, gpio_num_t bclk,
                                 gpio_num_t ws, gpio_num_t dout, gpio_num_t din) {
  i2s_std_config_t cfg = {};
  cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE);
  cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits, I2S_SLOT_MODE_STEREO);
  cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  cfg.gpio_cfg.bclk = bclk;
  cfg.gpio_cfg.ws = ws;
  cfg.gpio_cfg.dout = dout;
  cfg.gpio_cfg.din = din;
  return cfg;
}

bool read_ptt() {
  static bool last_raw = false, stable = false;
  static uint32_t last_change = 0;
  const bool raw = (digitalRead(PTT_PIN) == LOW);
  const uint32_t now = millis();
  if (raw != last_raw) { last_raw = raw; last_change = now; }
  if (now - last_change >= DEBOUNCE_MS) stable = raw;
  return stable;
}

void set_tx(bool on) {
  if (on == tx_active) return;
  const esp_err_t err = on ? i2s_channel_enable(tx_chan) : i2s_channel_disable(tx_chan);
  if (err != ESP_OK) { Serial.printf("TX state: %s\n", esp_err_to_name(err)); return; }
  tx_active = on;
}

void start_recording() {
  set_tx(false);
  if (rx_active) i2s_channel_disable(rx_chan);
  rx_active = (i2s_channel_enable(rx_chan) == ESP_OK);
  turn_samples = 0;
  turn_overflow = false;
  state = State::Recording;
  Serial.println("recording start");
}

void stop_recording() {
  if (rx_active) { i2s_channel_disable(rx_chan); rx_active = false; }
}

void append_mic_block() {
  if (turn_overflow) return;
  size_t got = 0;
  const esp_err_t err = i2s_channel_read(rx_chan, rx_raw, sizeof(rx_raw), &got, 30);
  if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
    Serial.printf("RX error: %s\n", esp_err_to_name(err));
    return;
  }
  if (got == 0 || got % sizeof(rx_raw[0]) != 0) return;
  const size_t frames = got / sizeof(rx_raw[0]);
  for (size_t i = 0; i < frames; ++i) {
    if (turn_samples >= MAX_TURN_SAMPLES) { turn_overflow = true; return; }
    const uint32_t raw = static_cast<uint32_t>(rx_raw[i][0]);
    turn_pcm[turn_samples++] = static_cast<int16_t>(raw >> 16);
  }
}

bool write_mono_block(const int16_t* mono, size_t frames) {
  for (size_t i = 0; i < frames; ++i) tx_pcm[i][0] = tx_pcm[i][1] = mono[i];
  const size_t bytes = frames * sizeof(tx_pcm[0]);
  size_t written = 0;
  const esp_err_t err = i2s_channel_write(tx_chan, tx_pcm, bytes, &written, 100);
  if (err != ESP_OK || written != bytes) {
    Serial.printf("TX partial %u/%u\n", unsigned(written), unsigned(bytes));
    return false;
  }
  return true;
}

bool ensure_wifi() {
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  const uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) delay(50);
  return WiFi.status() == WL_CONNECTED;
}

bool upload_and_play() {
  const size_t turn_bytes = turn_samples * sizeof(int16_t);
  if (turn_bytes < BLOCK_FRAMES * sizeof(int16_t)) {
    Serial.println("turn too short");
    return false;
  }
  if (!ensure_wifi()) { Serial.println("wifi down; turn discarded"); return false; }
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(4000);
  if (!http.begin(client, String(GATEWAY_URL))) return false;
  http.addHeader("Authorization", String("Bearer ") + DEVICE_TOKEN);
  http.addHeader("Content-Type", "application/octet-stream");
  http.addHeader("X-Sample-Rate", "16000");
  const int status = http.POST(reinterpret_cast<uint8_t*>(turn_pcm), turn_bytes);
  if (status != 200) {
    Serial.printf("gateway status=%d\n", status);
    http.end();
    return false;
  }
  const int declared = http.getSize();
  if (declared <= 0 || (declared & 1) || declared > static_cast<int>(MAX_REPLY_BYTES)) {
    Serial.printf("reply rejected size=%d\n", declared);
    http.end();
    return false;
  }
  auto* stream = http.getStreamPtr();
  const size_t block_bytes = BLOCK_FRAMES * sizeof(int16_t);
  int16_t mono[BLOCK_FRAMES];
  size_t filled = 0;
  int remaining = declared;
  bool aborted = false;
  uint32_t last_progress = millis();
  set_tx(true);
  while (remaining > 0) {
    if (read_ptt()) { aborted = true; break; }
    size_t chunk = static_cast<size_t>(remaining);
    if (chunk > block_bytes - filled) chunk = block_bytes - filled;
    const int n = stream->read(reinterpret_cast<uint8_t*>(mono) + filled, chunk);
    if (n > 0) {
      filled += static_cast<size_t>(n);
      remaining -= n;
      last_progress = millis();
    } else if (millis() - last_progress > 2000) {
      Serial.println("reply timeout");
      break;
    }
    if (filled == block_bytes) {
      if (!write_mono_block(mono, BLOCK_FRAMES)) break;
      filled = 0;
    }
  }
  if (!aborted && filled >= sizeof(int16_t)) {
    write_mono_block(mono, filled / sizeof(int16_t));
  }
  http.end();
  set_tx(false);
  Serial.printf("reply received=%u aborted=%d\n",
                unsigned(declared - remaining), aborted ? 1 : 0);
  return aborted;
}

void setup_audio() {
  i2s_chan_config_t rx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  i2s_chan_config_t tx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  rx_cfg.dma_desc_num = tx_cfg.dma_desc_num = 6;
  rx_cfg.dma_frame_num = tx_cfg.dma_frame_num = BLOCK_FRAMES;
  ESP_ERROR_CHECK(i2s_new_channel(&rx_cfg, nullptr, &rx_chan));
  ESP_ERROR_CHECK(i2s_new_channel(&tx_cfg, &tx_chan, nullptr));
  const i2s_std_config_t rx_std = make_std_config(
      I2S_DATA_BIT_WIDTH_32BIT, MIC_BCLK, MIC_WS, I2S_GPIO_UNUSED, MIC_DIN);
  const i2s_std_config_t tx_std = make_std_config(
      I2S_DATA_BIT_WIDTH_16BIT, AMP_BCLK, AMP_WS, AMP_DOUT, I2S_GPIO_UNUSED);
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &rx_std));
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan, &tx_std));
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("voice dialog starting");
  pinMode(PTT_PIN, INPUT_PULLUP);
  if (!psramFound()) { Serial.println("PSRAM missing; halt"); while (true) delay(1000); }
  turn_pcm = static_cast<int16_t*>(ps_malloc(MAX_TURN_SAMPLES * sizeof(int16_t)));
  if (turn_pcm == nullptr) { Serial.println("allocation failed; halt"); while (true) delay(1000); }
  setup_audio();
  if (ensure_wifi()) Serial.println("wifi ready");
}

void loop() {
  const bool pressed = read_ptt();
  switch (state) {
    case State::Idle:
      if (pressed) start_recording();
      break;
    case State::Recording:
      if (pressed && !turn_overflow) {
        append_mic_block();
        if (turn_overflow) {
          Serial.println("turn cap reached");
          stop_recording();
          resume_on_hold = false;
          upload_and_play();
          state = State::Cooldown;
          cooldown_start = millis();
        }
      } else if (!pressed) {
        stop_recording();
        Serial.printf("recording stop bytes=%u truncated=%d\n",
                      unsigned(turn_samples * sizeof(int16_t)), turn_overflow ? 1 : 0);
        resume_on_hold = upload_and_play();
        state = State::Cooldown;
        cooldown_start = millis();
      }
      break;
    case State::Cooldown:
      if (millis() - cooldown_start >= TAIL_GUARD_MS) {
        if (resume_on_hold && pressed) {
          resume_on_hold = false;
          start_recording();
        } else if (!pressed) {
          resume_on_hold = false;
          state = State::Idle;
        }
      }
      break;
  }
  delay(1);
}
