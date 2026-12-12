// TEST 2: INMP441 microphone. Wiring: VDD 3V3, GND, SCK(BCLK) D32, WS D15, SD VN(D39), L/R GND.
// Needs ESP32 board package 2.0.17 (Boards Manager).
#include <driver/i2s.h>
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
#error "Use esp32 board package 2.0.17"
#endif
void setup() {
  Serial.begin(115200); delay(1000);
  i2s_config_t cfg; memset(&cfg, 0, sizeof(cfg));
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  cfg.sample_rate = 16000;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  cfg.dma_buf_count = 4; cfg.dma_buf_len = 256;
  i2s_pin_config_t pins = { .mck_io_num = I2S_PIN_NO_CHANGE, .bck_io_num = 32, .ws_io_num = 15,
                            .data_out_num = I2S_PIN_NO_CHANGE, .data_in_num = 39 };
  if (i2s_driver_install(I2S_NUM_0, &cfg, 0, NULL) != ESP_OK || i2s_set_pin(I2S_NUM_0, &pins) != ESP_OK) {
    Serial.println("I2S FAILED"); while (true) delay(1000);
  }
  Serial.println("Mic running. Stay quiet, then clap or talk.");
}
void loop() {
  static int32_t buf[256]; size_t bytes = 0;
  i2s_read(I2S_NUM_0, buf, sizeof(buf), &bytes, 200);
  int n = bytes / 4; if (!n) { Serial.println("no data: check SD (VN) wire and 3V3/GND"); delay(500); return; }
  double mean = 0; for (int i = 0; i < n; i++) mean += (buf[i] >> 14); mean /= n;
  double sum = 0; for (int i = 0; i < n; i++) { double d = (buf[i] >> 14) - mean; sum += d * d; }
  float rms = sqrt(sum / n);
  float level = constrain((20.0 * log10(rms + 1.0) - 30.0) * 100.0 / 60.0, 0, 100);
  Serial.printf("rms %8.1f  level %3d  ", rms, (int)level);
  for (int i = 0; i < level / 4; i++) Serial.print('#');
  Serial.println();
  delay(150);
}
