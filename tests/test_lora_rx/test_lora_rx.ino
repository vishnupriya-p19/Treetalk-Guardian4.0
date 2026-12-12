// TEST 1b: LoRa RECEIVER. Flash on the second ESP32 with LoRa module #2 (same wiring as the sender).
#include <SPI.h>
#include <LoRa.h>
#define LORA_FREQ 433E6          // same as the sender
void setup() {
  Serial.begin(115200); delay(1000);
  SPI.begin(18, 19, 23, 33);
  LoRa.setPins(33, 13, 35);
  if (!LoRa.begin(LORA_FREQ)) { Serial.println("LoRa FAILED: check 3.3V, GND, the 5 SPI wires, NSS/RST pins"); while (true) delay(1000); }
  LoRa.setSyncWord(0xA5);
  Serial.println("LoRa OK, listening...");
}
void loop() {
  int size = LoRa.parsePacket();
  if (size) {
    String s;
    while (LoRa.available()) s += (char)LoRa.read();
    Serial.printf("got \"%s\"  RSSI %d  SNR %.1f\n", s.c_str(), LoRa.packetRssi(), LoRa.packetSnr());
  }
}
