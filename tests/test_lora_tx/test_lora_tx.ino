// TEST 1a: LoRa SENDER. Flash on the ESP32 that has LoRa module #1.
// Library: LoRa (Sandeep Mistry). Wiring: SCK 18, MISO 19, MOSI 23, NSS 33, RST 13, DIO0 35, 3.3V, GND + ANTENNA.
#include <SPI.h>
#include <LoRa.h>
#define LORA_FREQ 433E6          // must match the frequency printed on your module
int n = 0;
void setup() {
  Serial.begin(115200); delay(1000);
  SPI.begin(18, 19, 23, 33);
  LoRa.setPins(33, 13, 35);
  if (!LoRa.begin(LORA_FREQ)) { Serial.println("LoRa FAILED: check 3.3V, GND, the 5 SPI wires, NSS/RST pins"); while (true) delay(1000); }
  LoRa.setSyncWord(0xA5);
  Serial.println("LoRa OK, sending...");
}
void loop() {
  LoRa.beginPacket(); LoRa.print("hello "); LoRa.print(n); LoRa.endPacket();
  Serial.printf("sent hello %d\n", n++);
  delay(2000);
}
