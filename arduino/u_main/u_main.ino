#include <ArduinoBLE.h>

// "UNO_Q_1", "UNO_Q_2", "UNO_Q_3"
const char* DEVICE_NAME = "UNO_Q_1";

BLEService beaconService("180F");
unsigned long lastAliveLog = 0;

void startAdvertising() {
  BLE.setDeviceName(DEVICE_NAME);
  BLE.setLocalName(DEVICE_NAME);
  BLE.setAdvertisedService(beaconService);
  BLE.advertise();
}

void setup() {
  Serial.begin(9600);
  delay(1500);
  Serial.println("=== 우노 Q BLE 비콘 송신 시작 ===");

  if (!BLE.begin()) {
    Serial.println("[오류] 내장 BLE 모듈 초기화 실패!");
    while (1);
  }
  delay(300);

  Serial.print("[내 기기 MAC] ");
  Serial.println(BLE.address());

  BLE.addService(beaconService);
  startAdvertising();

  Serial.print("[상태] BLE 광고 송신 중 -> 이름: ");
  Serial.println(DEVICE_NAME);
}

void loop() {
  BLE.poll();

  if (BLE.connected()) {
    BLE.disconnect();
    BLE.poll();
    startAdvertising();
  }

  unsigned long now = millis();
  if (now - lastAliveLog >= 5000) {
    startAdvertising();

    Serial.print("[정상 동작] ");
    Serial.print(DEVICE_NAME);
    Serial.println(" 신호 송출 중...");
    lastAliveLog = now;
  }
}
