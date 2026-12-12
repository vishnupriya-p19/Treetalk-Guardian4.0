/*
  TreeTalk Guardian - TREE NODE (transmitter)
  Works on ESP32 board package 2.x and 3.x. Board: ESP32 Dev Module
  Libraries: LoRa (Sandeep Mistry), LiquidCrystal I2C (Frank de Brabander), TinyGPSPlus,
             Adafruit BME280, Adafruit BMP280
*/
#include <Wire.h>
#include <SPI.h>
#include <LoRa.h>
#include <HardwareSerial.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_BME280.h>
#include <Adafruit_BMP280.h>
#include <TinyGPSPlus.h>

// ================= SETTINGS =================
#define NODE_ID           "TREE-01"   // letters, numbers, - or _ only
#define LORA_FREQ         433E6       // must match your module and the gateway
#define SEND_INTERVAL_MS  5000
#define FALLBACK_LAT      0.0         // tree location, used until GPS has a fix
#define FALLBACK_LNG      0.0
#define PAGE_MS           3000        // each LCD page stays this long

#define USE_MIC           0           // 0 = mic off (safe). 1 = mic on, ONLY with board package 2.0.17
#define BUZZER_ACTIVE     0           // 0 = passive buzzer (tone), 1 = active buzzer (simple on/off)
#define BUZZER_FREQ       2700        // most small buzzers are loudest around 2700 Hz

#define TILT_WARN         5.0         // degrees from the resting position
#define TILT_DANGER       12.0
#define TILT_FALLEN       45.0
#define HYST              1.5
#define IMPACT_G          0.7
#define SOUND_THRESHOLD   700000      // mic peak that counts as a loud sound
#define SOIL_DRY          3000        // raw reading in open air
#define SOIL_WET          1200        // raw reading in water

// Demo temperature / humidity / pressure, used ONLY when no BME/BMP sensor is found.
#define SIMULATE_ENV         1        // 1 = show demo values on the LCD, 0 = show N/A
#define SEND_SIM_TO_GATEWAY  1        // 1 = also send the demo values over LoRa, flagged as "demo" (dashboard labels them)
#define SIM_TEMP_MIN      28.0
#define SIM_TEMP_MAX      32.0
#define SIM_HUM_MIN       55.0
#define SIM_HUM_MAX       75.0
#define SIM_PRESS_MIN     1008.0
#define SIM_PRESS_MAX     1016.0

// ================= PINS =================
#define SDA_PIN    25
#define SCL_PIN    26
#define GPS_RX     4        // ESP32 receives (GPS TX)
#define GPS_TX     5        // ESP32 sends (GPS RX)
#define SOIL_PIN   34
#define BUZZER     27
#define PIN_BUTTON 14
#define LORA_SCK   18
#define LORA_MISO  19
#define LORA_MOSI  23
#define LORA_CS    33
#define LORA_RST   13
#define LORA_DIO0  35
#define I2S_SCK    32
#define I2S_WS     15
#define I2S_SD     39       // the pin labelled VN on the board
#define BUF_LEN    256

#if USE_MIC
  #include <driver/i2s.h>
#endif

// ---- Buzzer helpers ----
#if BUZZER_ACTIVE
  #define BUZZER_INIT()   pinMode(BUZZER, OUTPUT)
  #define BUZZER_TONE(f)  digitalWrite(BUZZER, (f) > 0 ? HIGH : LOW)
#elif defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  #define BUZZER_INIT()   ledcAttach(BUZZER, 2000, 8)
  #define BUZZER_TONE(f)  ledcWriteTone(BUZZER, f)
#else
  #define BUZZER_INIT()   do { ledcSetup(0, 2000, 8); ledcAttachPin(BUZZER, 0); } while (0)
  #define BUZZER_TONE(f)  ledcWriteTone(0, f)
#endif

enum State { NORMAL, WARNING, DANGER, FALLEN };
const char *stateName[] = {"NORMAL", "WARNING", "DANGER", "FALLEN"};

LiquidCrystal_I2C *lcd = nullptr;
Adafruit_BME280 bme;
Adafruit_BMP280 bmp;
HardwareSerial GPSSerial(2);
TinyGPSPlus gps;

int envType = 0;                    // 0 none, 1 BMP280, 2 BME280
byte mpuAddr = 0x68;
bool mpuOk = false, loraOk = false, micOk = false;

float bx = 0, by = 0, bz = 1;       // resting gravity direction
float tiltBuf[20]; int tiltIdx = 0; bool tiltFilled = false;
float tiltDeg = 0;
State state = NORMAL;

float temp = NAN, hum = NAN, pressure = NAN;
float simTemp  = (SIM_TEMP_MIN + SIM_TEMP_MAX) / 2;
float simHum   = (SIM_HUM_MIN + SIM_HUM_MAX) / 2;
float simPress = (SIM_PRESS_MIN + SIM_PRESS_MAX) / 2;
int soilRaw = 0, soilPercent = 0;
float micPeak = 0;
unsigned long sosUntil = 0, impactUntil = 0, loudUntil = 0;
bool sendPending = true;
unsigned long lastSend = 0, sentCount = 0;

// ---------------- helpers ----------------
byte readChipId(byte addr) {
  Wire.beginTransmission(addr); Wire.write(0xD0);
  if (Wire.endTransmission(false) != 0) return 0;
  if (Wire.requestFrom((int)addr, 1) != 1) return 0;
  return Wire.read();
}

bool mpuRead(float &ax, float &ay, float &az) {
  Wire.beginTransmission(mpuAddr); Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)mpuAddr, 6) != 6) return false;
  int16_t x = (Wire.read() << 8) | Wire.read();
  int16_t y = (Wire.read() << 8) | Wire.read();
  int16_t z = (Wire.read() << 8) | Wire.read();
  ax = x / 16384.0; ay = y / 16384.0; az = z / 16384.0;
  return true;
}

void lcdLine(int row, const char *txt) {
  if (!lcd) return;
  char buf[17]; snprintf(buf, sizeof(buf), "%-16s", txt);
  lcd->setCursor(0, row); lcd->print(buf);
}

void calibrateBaseline() {
  Serial.println("Calibrating resting position... keep the device still");
  lcdLine(0, "Calibrating..."); lcdLine(1, "Keep still");
  float sx = 0, sy = 0, sz = 0; int n = 0;
  for (int i = 0; i < 40; i++) {
    float ax, ay, az;
    if (mpuRead(ax, ay, az)) { sx += ax; sy += ay; sz += az; n++; }
    delay(50);
  }
  if (n == 0) { Serial.println("ERROR: MPU6050 not responding"); return; }
  sx /= n; sy /= n; sz /= n;
  float m = sqrt(sx * sx + sy * sy + sz * sz);
  bx = sx / m; by = sy / m; bz = sz / m;
  tiltFilled = false; tiltIdx = 0; state = NORMAL;
  Serial.println("Baseline saved.");
}

State evalState(float t, State cur) {
  State ns = NORMAL;
  if (t >= TILT_FALLEN) ns = FALLEN;
  else if (t >= TILT_DANGER) ns = DANGER;
  else if (t >= TILT_WARN) ns = WARNING;
  if (ns < cur) {
    float th[] = {0, TILT_WARN, TILT_DANGER, TILT_FALLEN};
    if (t > th[cur] - HYST) return cur;
  }
  return ns;
}

// Buzzer: SOS (fast, strong) > FALLEN (continuous) > DANGER (slow beeps). Silent otherwise.
void updateBuzzer() {
  static bool wasOn = false;
  unsigned long now = millis();
  bool on = false;
  if (now < sosUntil)         on = (now % 400) < 280;
  else if (state == FALLEN)   on = true;
  else if (state == DANGER)   on = (now % 1000) < 500;
  if (on != wasOn) { BUZZER_TONE(on ? BUZZER_FREQ : 0); wasOn = on; }
}

void readEnvironment() {
  if (envType == 2) { temp = bme.readTemperature(); hum = bme.readHumidity(); pressure = bme.readPressure() / 100.0F; }
  else if (envType == 1) { temp = bmp.readTemperature(); hum = NAN; pressure = bmp.readPressure() / 100.0F; }
#if SIMULATE_ENV
  else {                                  // no sensor: slowly drifting demo values
    simTemp  = constrain(simTemp  + random(-3, 4) * 0.1, SIM_TEMP_MIN,  SIM_TEMP_MAX);
    simHum   = constrain(simHum   + random(-3, 4) * 0.3, SIM_HUM_MIN,   SIM_HUM_MAX);
    simPress = constrain(simPress + random(-3, 4) * 0.2, SIM_PRESS_MIN, SIM_PRESS_MAX);
  }
#endif
}

void readSoil() {
  long sum = 0;
  for (int i = 0; i < 10; i++) { sum += analogRead(SOIL_PIN); delay(2); }
  soilRaw = sum / 10;
  soilPercent = constrain(map(soilRaw, SOIL_DRY, SOIL_WET, 0, 100), 0, 100);
}

// ---------------- microphone (only compiled when USE_MIC 1) ----------------
void setupMic() {
#if USE_MIC
  i2s_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_RX);
  cfg.sample_rate = 16000;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_32BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_ONLY_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
  cfg.dma_buf_count = 4;
  cfg.dma_buf_len = BUF_LEN;
  i2s_pin_config_t pins = {
    .mck_io_num = I2S_PIN_NO_CHANGE, .bck_io_num = I2S_SCK, .ws_io_num = I2S_WS,
    .data_out_num = I2S_PIN_NO_CHANGE, .data_in_num = I2S_SD
  };
  if (i2s_driver_install(I2S_NUM_0, &cfg, 0, NULL) == ESP_OK && i2s_set_pin(I2S_NUM_0, &pins) == ESP_OK) micOk = true;
  else Serial.println("WARNING: mic (I2S) failed to start");
#endif
}

void micUpdate() {
#if USE_MIC
  if (!micOk) return;
  static int32_t raw[BUF_LEN];
  size_t bytes = 0;
  i2s_read(I2S_NUM_0, raw, sizeof(raw), &bytes, 0);
  int n = bytes / 4;
  if (n == 0) return;
  double mean = 0;
  for (int i = 0; i < n; i++) mean += (double)(raw[i] >> 8);
  mean /= n;
  long peak = 0;
  for (int i = 0; i < n; i++) {
    long amp = labs((long)((double)(raw[i] >> 8) - mean));
    if (amp > peak) peak = amp;
  }
  if (peak > micPeak) micPeak = peak; else micPeak *= 0.9;
#endif
}

// ---------------- LoRa ----------------
void sendPacket() {
  unsigned long now = millis();
  if (!loraOk) { lastSend = now; sendPending = false; return; }

  // Real sensor values, or the flagged demo values when there is no sensor
  bool simSend = (envType == 0) && SIMULATE_ENV && SEND_SIM_TO_GATEWAY;
  float pT = simSend ? simTemp  : temp;
  float pH = simSend ? simHum   : hum;
  float pP = simSend ? simPress : pressure;

  double lat = gps.location.isValid() ? gps.location.lat() : FALLBACK_LAT;
  double lng = gps.location.isValid() ? gps.location.lng() : FALLBACK_LNG;
  int micLevel = constrain((long)(micPeak * 100.0 / SOUND_THRESHOLD), 0, 100);
  char pkt[192];
  // TG1,id,tilt,state,temp,hum,press,soil,lat,lng,sats,sos,impact,mic,loud,sim
  snprintf(pkt, sizeof(pkt), "TG1,%s,%.1f,%d,%.1f,%.0f,%.0f,%d,%.6f,%.6f,%d,%d,%d,%d,%d,%d",
           NODE_ID, tiltDeg, (int)state,
           isnan(pT) ? -1.0 : pT, isnan(pH) ? -1.0 : pH, isnan(pP) ? -1.0 : pP,
           soilPercent, lat, lng,
           gps.satellites.isValid() ? (int)gps.satellites.value() : 0,
           now < sosUntil, now < impactUntil, micLevel, now < loudUntil, simSend ? 1 : 0);
  LoRa.beginPacket();
  LoRa.print(pkt);
  LoRa.endPacket();
  sentCount++; lastSend = now; sendPending = false;
  Serial.printf("LoRa sent #%lu: %s\n", sentCount, pkt);
  if (now < sosUntil) Serial.println(">>> SOS PACKET SENT <<<");
}

// ---------------- LCD pages ----------------
#define NUM_PAGES 6
void drawPage(int page) {
  char l1[24], l2[24];
  switch (page) {
    case 0:
      snprintf(l1, sizeof(l1), "Tilt: %.1f deg", tiltDeg);
      snprintf(l2, sizeof(l2), "State: %s", stateName[state]);
      break;
    case 1:
      if (envType != 0) {
        snprintf(l1, sizeof(l1), "Temp: %.1f C", temp);
        if (isnan(hum)) snprintf(l2, sizeof(l2), "Humidity: N/A");
        else            snprintf(l2, sizeof(l2), "Humidity: %.0f%%", hum);
      } else if (SIMULATE_ENV) {
        snprintf(l1, sizeof(l1), "Temp: %.1f C", simTemp);
        snprintf(l2, sizeof(l2), "Humidity: %.0f%%", simHum);
      } else {
        snprintf(l1, sizeof(l1), "Temp: N/A");
        snprintf(l2, sizeof(l2), "Humidity: N/A");
      }
      break;
    case 2:
      snprintf(l1, sizeof(l1), "Pressure:");
      if (envType != 0)      snprintf(l2, sizeof(l2), "%.1f hPa", pressure);
      else if (SIMULATE_ENV) snprintf(l2, sizeof(l2), "%.1f hPa", simPress);
      else                   snprintf(l2, sizeof(l2), "N/A");
      break;
    case 3: {
      const char *lvl = soilPercent < 30 ? "Dry" : (soilPercent < 60 ? "Moist" : "Wet");
      snprintf(l1, sizeof(l1), "Soil: %d%%", soilPercent);
      snprintf(l2, sizeof(l2), "Raw:%d %s", soilRaw, lvl);
      break;
    }
    case 4:
      if (gps.location.isValid()) {
        snprintf(l1, sizeof(l1), "Lat: %.5f", gps.location.lat());
        snprintf(l2, sizeof(l2), "Lng: %.5f", gps.location.lng());
      } else {
        snprintf(l1, sizeof(l1), "GPS: NO FIX");
        snprintf(l2, sizeof(l2), "Sats: %d", gps.satellites.isValid() ? (int)gps.satellites.value() : 0);
      }
      break;
    default:
#if USE_MIC
      snprintf(l1, sizeof(l1), "Sound: %d", (int)(micPeak / 1000));
#else
      snprintf(l1, sizeof(l1), "Sound: OFF");
#endif
      if (loraOk) snprintf(l2, sizeof(l2), "LoRa sent: %lu", sentCount);
      else        snprintf(l2, sizeof(l2), "LoRa: OFFLINE");
  }
  lcdLine(0, l1); lcdLine(1, l2);
}

// ---------------- setup ----------------
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n===== TreeTalk Guardian - Tree Node " NODE_ID " =====\n");

  pinMode(PIN_BUTTON, INPUT_PULLUP);
  BUZZER_INIT();
  BUZZER_TONE(0);
  analogReadResolution(12);
  analogSetPinAttenuation(SOIL_PIN, ADC_11db);

  Wire.begin(SDA_PIN, SCL_PIN);

  byte lcdAddr = 0, envAddr = 0;
  for (byte a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.printf("Found I2C device at 0x%02X\n", a);
      if (a >= 0x20 && a <= 0x3F && lcdAddr == 0) lcdAddr = a;
      if (a == 0x68 || a == 0x69) mpuAddr = a;
      if (a == 0x76 || a == 0x77) envAddr = a;
    }
  }

  if (lcdAddr) {
    lcd = new LiquidCrystal_I2C(lcdAddr, 16, 2);
    lcd->init(); lcd->backlight();
    lcdLine(0, "TreeTalk Node"); lcdLine(1, "Booting...");
  } else Serial.println("[LCD]     NOT FOUND");

  Wire.beginTransmission(mpuAddr); Wire.write(0x6B); Wire.write(0x00);
  mpuOk = (Wire.endTransmission(true) == 0);
  Serial.printf("[MPU6050] %s\n", mpuOk ? "FOUND" : "NOT FOUND");

  if (envAddr) {
    byte id = readChipId(envAddr);
    if (id == 0x60 && bme.begin(envAddr, &Wire)) { envType = 2; Serial.println("[ENV]     BME280"); }
    else if ((id == 0x56 || id == 0x57 || id == 0x58) && bmp.begin(envAddr, id)) { envType = 1; Serial.println("[ENV]     BMP280 (no humidity)"); }
    else Serial.printf("[ENV]     not recognised (ID 0x%02X)\n", id);
  } else Serial.println("[ENV]     NOT FOUND");

  GPSSerial.setRxBufferSize(1024);
  GPSSerial.begin(9600, SERIAL_8N1, GPS_RX, GPS_TX);
  Serial.println("[GPS]     listening (needs open sky for a fix)");

  setupMic();
  Serial.printf("[MIC]     %s\n", USE_MIC ? (micOk ? "OK" : "FAILED") : "OFF (USE_MIC 0)");

  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
  LoRa.setPins(LORA_CS, LORA_RST, LORA_DIO0);
  if (LoRa.begin(LORA_FREQ)) {
    LoRa.setSpreadingFactor(9);
    LoRa.setSignalBandwidth(125E3);
    LoRa.setSyncWord(0xA5);
    LoRa.enableCrc();
    LoRa.setTxPower(17);
    loraOk = true;
  }
  Serial.printf("[LoRa]    %s\n", loraOk ? "INIT OK" : "INIT FAILED (check wiring and antenna)");

  BUZZER_TONE(BUZZER_FREQ); delay(200); BUZZER_TONE(0);   // start-up beep

  delay(300);
  calibrateBaseline();    // fix the device to the tree and keep it still now
  Serial.println("Send 'c' in the Serial Monitor to recalibrate.");
}

// ---------------- loop ----------------
void loop() {
  unsigned long now = millis();

  while (GPSSerial.available()) gps.encode(GPSSerial.read());
  if (Serial.available() && Serial.read() == 'c') calibrateBaseline();
  micUpdate();

  // SOS button: alarm for 10 s after a press, and as long as it is held
  static bool lastBtn = HIGH;
  bool btn = digitalRead(PIN_BUTTON);
  if (lastBtn == HIGH && btn == LOW) {
    sosUntil = now + 10000; sendPending = true;
    Serial.println("!!! SOS button pressed !!!");
  }
  if (btn == LOW && sosUntil < now + 2000) sosUntil = now + 2000;
  lastBtn = btn;

  // Tilt + impact (10 Hz)
  static unsigned long tMpu = 0;
  if (mpuOk && now - tMpu >= 100) {
    tMpu = now;
    float ax, ay, az;
    if (mpuRead(ax, ay, az)) {
      float mag = sqrt(ax * ax + ay * ay + az * az);
      if (mag > 0.1) {
        float dot = constrain((ax * bx + ay * by + az * bz) / mag, -1.0, 1.0);
        float angle = acos(dot) * 180.0 / PI;
        tiltBuf[tiltIdx++] = angle;
        if (tiltIdx >= 20) { tiltIdx = 0; tiltFilled = true; }
        int n = tiltFilled ? 20 : tiltIdx;
        float s = 0; for (int i = 0; i < n; i++) s += tiltBuf[i];
        tiltDeg = s / n;

        if (fabs(mag - 1.0) > IMPACT_G) {
          if (now >= impactUntil) sendPending = true;
          impactUntil = now + 5000;
          Serial.println("IMPACT detected");
        }
        State ns = evalState(tiltDeg, state);
        if (ns != state) {
          state = ns; sendPending = true;
          Serial.printf("STATE CHANGE -> %s (tilt %.1f)\n", stateName[state], tiltDeg);
        }
      }
    }
  }

  // Loud sound (only when the mic is on)
  if (micPeak > SOUND_THRESHOLD) {
    if (now >= loudUntil) { sendPending = true; Serial.println("LOUD SOUND"); }
    loudUntil = now + 8000;
  }

  // Slow sensors + serial status (every 2 s)
  static unsigned long tEnv = 0;
  if (now - tEnv >= 2000) {
    tEnv = now;
    readEnvironment(); readSoil();
    bool showSim = (envType == 0) && SIMULATE_ENV;
    float shT = showSim ? simTemp : temp, shH = showSim ? simHum : hum, shP = showSim ? simPress : pressure;
    Serial.printf("Temp:%.1f Hum:%.0f Press:%.1f Tilt:%.1f %s Soil:%d%% SOS:%d GPS:%s\n",
                  isnan(shT) ? 0.0 : shT, isnan(shH) ? 0.0 : shH, isnan(shP) ? 0.0 : shP,
                  tiltDeg, stateName[state], soilPercent, now < sosUntil,
                  gps.location.isValid() ? "FIX" : "NO_FIX");
  }

  // LCD + buzzer BEFORE the radio, so SOS shows and rings instantly
  static unsigned long tLcd = 0, tPage = 0; static int page = 0; static bool wasSos = false;
  bool sosNow = now < sosUntil;
  if (sosNow != wasSos) { wasSos = sosNow; tLcd = 0; tPage = now; }
  if (sosNow) {
    if (now - tLcd >= 300 || tLcd == 0) {
      tLcd = now;
      lcdLine(0, "!! SOS ALERT !!");
      lcdLine(1, "EMERGENCY HELP!");
    }
  } else {
    if (now - tPage >= PAGE_MS) { page = (page + 1) % NUM_PAGES; tPage = now; tLcd = 0; }
    if (now - tLcd >= 400 || tLcd == 0) { tLcd = now; drawPage(page); }
  }
  updateBuzzer();

  // LoRa
  if ((sendPending && now - lastSend >= (sosNow ? 0 : 2000)) || (now - lastSend >= SEND_INTERVAL_MS)) sendPacket();
}
