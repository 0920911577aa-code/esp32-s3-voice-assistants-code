#include <Arduino.h>
#include <driver/i2s_std.h>
#include <esp_err.h>

namespace {
constexpr gpio_num_t MIC_BCLK = GPIO_NUM_5;
constexpr gpio_num_t MIC_WS = GPIO_NUM_4;
constexpr gpio_num_t MIC_DIN = GPIO_NUM_6;
constexpr gpio_num_t AMP_BCLK = GPIO_NUM_16;
constexpr gpio_num_t AMP_WS = GPIO_NUM_15;
constexpr gpio_num_t AMP_DOUT = GPIO_NUM_17;
constexpr uint32_t SAMPLE_RATE = 16000;
constexpr size_t BLOCK_FRAMES = 160;
constexpr size_t TONE_BLOCKS = 12;
constexpr int16_t TONE_AMPLITUDE = 800;

i2s_chan_handle_t rx_chan = nullptr;
i2s_chan_handle_t tx_chan = nullptr;
int32_t rx_raw[BLOCK_FRAMES][2];
int16_t tx_pcm[BLOCK_FRAMES][2];

i2s_std_config_t make_std_config(i2s_data_bit_width_t bits,
                                 gpio_num_t bclk, gpio_num_t ws,
                                 gpio_num_t dout, gpio_num_t din) {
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
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("dual I2S test starting");

  i2s_chan_config_t rx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  rx_cfg.dma_desc_num = 6;
  rx_cfg.dma_frame_num = BLOCK_FRAMES;
  i2s_chan_config_t tx_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  tx_cfg.dma_desc_num = 6;
  tx_cfg.dma_frame_num = BLOCK_FRAMES;

  ESP_ERROR_CHECK(i2s_new_channel(&rx_cfg, nullptr, &rx_chan));
  ESP_ERROR_CHECK(i2s_new_channel(&tx_cfg, &tx_chan, nullptr));

  const i2s_std_config_t rx_std = make_std_config(
      I2S_DATA_BIT_WIDTH_32BIT, MIC_BCLK, MIC_WS, I2S_GPIO_UNUSED, MIC_DIN);
  const i2s_std_config_t tx_std = make_std_config(
      I2S_DATA_BIT_WIDTH_16BIT, AMP_BCLK, AMP_WS, AMP_DOUT, I2S_GPIO_UNUSED);
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_chan, &rx_std));
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx_chan, &tx_std));

  for (size_t i = 0; i < BLOCK_FRAMES; ++i) {
    const int16_t s = (i % 40 < 20) ? TONE_AMPLITUDE : -TONE_AMPLITUDE;
    tx_pcm[i][0] = s;
    tx_pcm[i][1] = s;
  }
  ESP_ERROR_CHECK(i2s_channel_enable(tx_chan));
  for (size_t b = 0; b < TONE_BLOCKS; ++b) {
    size_t written = 0;
    ESP_ERROR_CHECK(i2s_channel_write(tx_chan, tx_pcm, sizeof(tx_pcm), &written, 50));
    if (written != sizeof(tx_pcm)) {
      Serial.printf("partial PCM write: %u of %u bytes\n",
                    static_cast<unsigned>(written),
                    static_cast<unsigned>(sizeof(tx_pcm)));
    }
  }
  ESP_ERROR_CHECK(i2s_channel_enable(rx_chan));
}

void loop() {
  size_t got = 0;
  const esp_err_t err = i2s_channel_read(rx_chan, rx_raw, sizeof(rx_raw), &got, 30);
  if (err != ESP_OK && err != ESP_ERR_TIMEOUT) {
    Serial.printf("RX error: %s\n", esp_err_to_name(err));
    delay(10);
    return;
  }
  if (got == 0 || got % sizeof(rx_raw[0]) != 0) {
    return;
  }
  const size_t frames = got / sizeof(rx_raw[0]);
  int peak = 0;
  for (size_t i = 0; i < frames; ++i) {
    const uint32_t raw = static_cast<uint32_t>(rx_raw[i][0]);
    const int16_t mono = static_cast<int16_t>(raw >> 16);
    const int mag = mono < 0 ? -static_cast<int>(mono) : static_cast<int>(mono);
    if (mag > peak) peak = mag;
  }
  static uint32_t last_ms = 0;
  if (millis() - last_ms >= 1000) {
    Serial.printf("frames=%u peak=%d\n", static_cast<unsigned>(frames), peak);
    last_ms = millis();
  }
}
