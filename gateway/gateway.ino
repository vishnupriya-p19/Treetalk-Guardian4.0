/*
  TreeTalk Guardian - GATEWAY (receiver)
  Second ESP32 + second LoRa SX1278.
  Receives packets from the tree node and forwards them to the server over WiFi.
  LoRa wiring: SCK D18, MISO D19, MOSI D23, NSS D33, RST D13, DIO0 D35, 3.3V, GND + antenna
  Library needed: LoRa (Sandeep Mistry). Works on ESP32 board package 2.x and 3.x.
*/
#include <SPI.h>
#include <LoRa.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

// ================= SETTINGS YOU CHANGE =================
#define WIFI_SSID   "YOUR_WIFI_NAME"
#define WIFI_PASS   "YOUR_WIFI_PASSWORD"
#define SERVER_URL  "https://your-app.onrender.com/api/ingest"   // or http://192.168.1.20:3000/api/ingest
#define API_KEY     "change-me"                                  // same as API_KEY on the server
#define LORA_FREQ   433E6                                        // same as the node

// ================= PINS =================
#define LORA_SCK   18
#define LORA_MISO  19
#define LORA_MOSI  23
#define LORA_CS    33
#define LORA_RST   13
#define LORA_DIO0  35
#define LED_PIN    2

unsigned long lastWifiTry = 0;
unsigned long packetsReceived = 0, packetsForwarded = 0;

void connectWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");
  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) { delay(500); Serial.print("."); }
  if (WiFi.status() == WL_CONNECTED) Serial.printf("\nWiFi OK, IP %s\n", WiFi.localIP().toString().c_str());
  else Serial.println("\nWiFi not connected yet (will keep trying)");
}

// One POST attempt. Returns the HTTP status code (negative = connection failed).
int postOnce(const char *json) {
  HTTPClient http;
  int code;
  if (String(SERVER_URL).startsWith("https")) {
    WiFiClientSecure client;
    client.setInsecure();                    // skips the certificate check; fine for a demo
    http.setTimeout(8000);
    http.begin(client, SERVER_URL);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("x-api-key", API_KEY);
    code = http.POST((uint8_t *)json, strlen(json));
    http.end();
  } else {
    WiFiClient client;
    http.setTimeout(8000);
    http.begin(client, SERVER_URL);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("x-api-key", API_KEY);
    code = http.POST((uint8_t *)json, strlen(json));
    http.end();
  }
  return code;
}

// Tries up to 2 times (a sleeping free server often fails the first time).
bool postJson(const char *json) {
  if (WiFi.status() != WL_CONNECTED) { Serial.println("No WiFi, packet not forwarded"); return false; }
  for (int attempt = 1; attempt <= 2; attempt++) {
    int code = postOnce(json);
    Serial.printf("Server replied: %d (attempt %d)\n", code, attempt);
    if (code >= 200 && code < 300) return true;
    if (code == 401) { Serial.println("API_KEY does not match the server's API_KEY"); return false; }
    delay(1500);
  }
  return false;
}

// Packet: TG1,id,tilt,state,temp,hum,press,soil,lat,lng,sats,sos,impact,mic,loud[,sim]
void handlePacket(String s, int rssi, float snr) {
  char buf[220];
  s.toCharArray(buf, sizeof(buf));
  char *f[18]; int n = 0;
  char *p = strtok(buf, ",");
  while (p && n < 18) { f[n++] = p; p = strtok(NULL, ","); }

  if (n < 15 || strcmp(f[0], "TG1") != 0) { Serial.println("Ignored: not a TreeTalk packet"); return; }
  if (strlen(f[1]) == 0 || strlen(f[1]) > 20) { Serial.println("Ignored: bad id length"); return; }
  for (char *c = f[1]; *c; c++) {
    if (!isalnum((unsigned char)*c) && *c != '-' && *c != '_') { Serial.println("Ignored: bad id"); return; }
  }
  int sim = (n >= 16) ? atoi(f[15]) : 0;       // 1 = temp/humidity/pressure are demo values

  packetsReceived++;
  Serial.printf("Tree %s | tilt %s | state %s | sos %s | RSSI %d%s\n", f[1], f[2], f[3], f[11], rssi, sim ? " | env DEMO" : "");

  char json[460];
  snprintf(json, sizeof(json),
    "{\"id\":\"%s\",\"tilt\":%.1f,\"state\":%d,\"temp\":%.1f,\"hum\":%.0f,\"press\":%.0f,\"soil\":%d,"
    "\"lat\":%.6f,\"lng\":%.6f,\"sats\":%d,\"sos\":%d,\"impact\":%d,\"mic\":%d,\"loud\":%d,\"sim\":%d,"
    "\"rssi\":%d,\"snr\":%.1f}",
    f[1], atof(f[2]), atoi(f[3]), atof(f[4]), atof(f[5]), atof(f[6]), atoi(f[7]),
    atof(f[8]), atof(f[9]), atoi(f[10]), atoi(f[11]), atoi(f[12]), atoi(f[13]), atoi(f[14]), sim,
    rssi, snr);

  digitalWrite(LED_PIN, HIGH);
  if (postJson(json)) packetsForwarded++;
  digitalWrite(LED_PIN, LOW);
  Serial.printf("Received %lu, forwarded %lu\n", packetsReceived, packetsForwarded);
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n===== TreeTalk Guardian - Gateway =====");
  pinMode(LED_PIN, OUTPUT);

  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_CS);
  LoRa.setPins(LORA_CS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println("ERROR: LoRa not found. Check 3.3V, GND, the SPI wires, NSS/RST pins and antenna.");
    while (true) delay(1000);
  }
  LoRa.setSpreadingFactor(9);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setSyncWord(0xA5);
  LoRa.enableCrc();
  LoRa.receive();
  Serial.println("LoRa listening...");

  connectWifi();
}

void loop() {
  int size = LoRa.parsePacket();
  if (size) {
    String s;
    while (LoRa.available()) s += (char)LoRa.read();
    Serial.printf("LoRa received (%d bytes, RSSI %d): %s\n", size, LoRa.packetRssi(), s.c_str());
    handlePacket(s, LoRa.packetRssi(), LoRa.packetSnr());
    LoRa.receive();
  }

  if (WiFi.status() != WL_CONNECTED && millis() - lastWifiTry > 20000) {
    lastWifiTry = millis();
    connectWifi();
  }
}
