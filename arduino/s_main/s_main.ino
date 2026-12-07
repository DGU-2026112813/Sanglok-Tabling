#include <Wire.h>
#include <SoftwareSerial.h>

#define T1_FSR1 A0
#define T1_FSR2 A1
#define T1_FSR3 A2
#define T2_FSR1 A3

#define T1_TRIG 2
#define T1_ECHO 8
#define T2_TRIG 3
#define T2_ECHO 9

SoftwareSerial bleSerial(4, 5);
SoftwareSerial camSerial(6, 7);

#define SLAVE_ADDR 8
String ssid = "________";
String password = "________";
String channelID = "_______";
String readAPIKey = "_________________";
String writeAPIKey = "_________________";

const int FSR_THRESHOLD = 200;
const int DIST_THRESHOLD = 15;
const unsigned long GRACE_PERIOD = 30000;
const int TOTAL_TABLES = 10;

enum TableState { EMPTY = 0, OCCUPIED = 1, GRACE = 2, RESERVED = 3 };
TableState t1_state = EMPTY;
TableState t2_state = EMPTY;

unsigned long t1_last_detected = 0;
unsigned long t2_last_detected = 0;
uint8_t t1_dist_hits = 0;
uint8_t t2_dist_hits = 0;

unsigned long t1_reserved_time = 0;
unsigned long t2_reserved_time = 0;
bool t1_cancel_sync_pending = false;
bool t2_cancel_sync_pending = false;
const unsigned long RESERVE_TIMEOUT = 300000;

int camera_count = 0;
int wifi_connected_users = 0;
int total_people = 0;
int congestion_level = 1;
uint8_t wifiFailCount = 0;

unsigned long q1_last_seen = 0;
unsigned long q2_last_seen = 0;
unsigned long q3_last_seen = 0;
bool q1_active = false;
bool q2_active = false;
bool q3_active = false;
const unsigned long Q_TIMEOUT = 30000;

const int BLE_TARGET_RSSI = -58;

bool bleIsBT05Clone = false;
int lastScannedRssi = -50;
unsigned long lastBleScanTime = 0;
unsigned long bleScanActiveUntil = 0;
const unsigned long BLE_SCAN_INTERVAL = 6000;

unsigned long lastSendTime = 0;
const unsigned long SEND_INTERVAL = 20000;
unsigned long lastMonitorTime = 0;
const unsigned long MONITOR_INTERVAL = 3000;

int getDistanceCM(int trigPin, int echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  long duration = pulseIn(echoPin, HIGH, 6000);
  if (duration == 0) return 999;
  return (int)(duration * 0.034 / 2);
}

String readESPResponse(unsigned long timeout, const char* stopToken = nullptr) {
  String resp = "";
  resp.reserve(256);
  unsigned long start = millis();
  while (millis() - start < timeout) {
    while (Serial.available() > 0) {
      resp += (char)Serial.read();
    }
    if (stopToken != nullptr && resp.indexOf(stopToken) != -1) {
      delay(15);
      while (Serial.available() > 0) resp += (char)Serial.read();
      break;
    }
  }
  resp.trim();
  return resp;
}

void flushESPBuffer() {
  Serial.flush();
  delay(60);
  while (Serial.available() > 0) Serial.read();
}

void printStatus(const __FlashStringHelper* msg) {
  Serial.println(msg);
  flushESPBuffer();
}

void printStatus(const String& msg) {
  Serial.println(msg);
  flushESPBuffer();
}

String getCSVField(const String& rawResp, int targetIndex) {
  String cleanAll = "";
  cleanAll.reserve(rawResp.length());
  int rawLen = (int)rawResp.length();

  for (int i = 0; i < rawLen; i++) {
    if (i + 5 < rawLen &&
        rawResp.charAt(i) == '+' && rawResp.charAt(i + 1) == 'I' &&
        rawResp.charAt(i + 2) == 'P' && rawResp.charAt(i + 3) == 'D' &&
        rawResp.charAt(i + 4) == ',') {
      int colonPos = rawResp.indexOf(':', i + 5);
      if (colonPos != -1) {
        i = colonPos;
        continue;
      }
    }
    cleanAll += rawResp.charAt(i);
  }

  int searchFrom = 0;
  int headerEnd = cleanAll.indexOf("\r\n\r\n");
  if (headerEnd != -1) {
    searchFrom = headerEnd + 4;
  }

  int lineStart = cleanAll.indexOf("202", searchFrom);
  if (lineStart == -1) return "";
  int lineEnd = cleanAll.indexOf('\n', lineStart);
  String csvLine = (lineEnd == -1) ? cleanAll.substring(lineStart) : cleanAll.substring(lineStart, lineEnd);
  csvLine.trim();

  int col = 0;
  int startIdx = 0;
  int len = (int)csvLine.length();
  for (int i = 0; i <= len; i++) {
    if (i == len || csvLine.charAt(i) == ',') {
      if (col == targetIndex) {
        String val = csvLine.substring(startIdx, i);
        val.trim();
        return val;
      }
      col++;
      startIdx = i + 1;
    }
  }
  return "";
}

const __FlashStringHelper* getKoreanState(TableState state) {
  switch (state) {
    case OCCUPIED: return F("점유중(1)");
    case GRACE:    return F("유예중(2)");
    case RESERVED: return F("예약됨(3)");
    default:       return F("빈자리(0)");
  }
}

String sendBLERawCommand(const char* cmd, unsigned long waitMs) {
  bleSerial.listen();
  while (bleSerial.available() > 0) bleSerial.read();
  bleSerial.print(cmd);
  String resp = "";
  unsigned long start = millis();
  while (millis() - start < waitMs) {
    while (bleSerial.available() > 0) {
      resp += (char)bleSerial.read();
    }
  }
  resp.trim();
  return resp;
}

void initBLEMaster() {
  printStatus(F("=== HM-10 마스터 스캔 모드 초기화 중... ==="));
  String r1 = sendBLERawCommand("AT", 300);
  if (r1.length() == 0) {
    r1 = sendBLERawCommand("AT\r\n", 300);
  }

  if (r1.length() == 0) {
    printStatus(F(">> [BLE 경고] HM-10 응답 없음! D4-TXD, D5-저항-RXD, VCC(5V) 배선을 확인하세요."));
    return;
  }

  String nameResp = sendBLERawCommand("AT+NAME?\r\n", 300);
  if (nameResp.indexOf("+NAME=") != -1) {
    bleIsBT05Clone = true;
    sendBLERawCommand("AT+ROLE1\r\n", 300);
    printStatus(F(">> [BLE 정상] HM-10 호환(BT05) 마스터 스캔 모드 설정 완료"));
  } else {
    bleIsBT05Clone = false;
    sendBLERawCommand("AT+ROLE1", 300);
    sendBLERawCommand("AT+IMME1", 300);
    sendBLERawCommand("AT+SHOW1", 300);
    printStatus(F(">> [BLE 정상] HM-10(HMSoft) 마스터 스캔 모드 설정 완료"));
  }
}

void registerUnoQDetection(int qIndex, int rssi, unsigned long currentMillis) {
  if (rssi < BLE_TARGET_RSSI) return;

  if (qIndex == 1) {
    if (!q1_active) {
      q1_active = true;
      printStatus(">> [BLE 입장] 우노 Q 1번(UNO_Q_1) 감지! (RSSI: " + String(rssi) + "dBm)");
    }
    q1_last_seen = currentMillis;
  } else if (qIndex == 2) {
    if (!q2_active) {
      q2_active = true;
      printStatus(">> [BLE 입장] 우노 Q 2번(UNO_Q_2) 감지! (RSSI: " + String(rssi) + "dBm)");
    }
    q2_last_seen = currentMillis;
  } else if (qIndex == 3) {
    if (!q3_active) {
      q3_active = true;
      printStatus(">> [BLE 입장] 우노 Q 3번(UNO_Q_3) 감지! (RSSI: " + String(rssi) + "dBm)");
    }
    q3_last_seen = currentMillis;
  }
}

void setup() {
  Wire.begin();
  pinMode(T1_TRIG, OUTPUT);
  pinMode(T1_ECHO, INPUT);
  pinMode(T2_TRIG, OUTPUT);
  pinMode(T2_ECHO, INPUT);

  Serial.begin(9600);
  bleSerial.begin(9600);
  camSerial.begin(9600);

  bleSerial.setTimeout(25);
  camSerial.setTimeout(25);

  initBLEMaster();
  connectWiFi();
}

void loop() {
  unsigned long currentMillis = millis();

  int t1_fsr1_val = analogRead(T1_FSR1);
  int t1_fsr2_val = analogRead(T1_FSR2);
  int t1_fsr3_val = analogRead(T1_FSR3);
  int t1_dist_val = getDistanceCM(T1_TRIG, T1_ECHO);

  delay(5);

  int t2_fsr1_val = analogRead(T2_FSR1);
  int t2_dist_val = getDistanceCM(T2_TRIG, T2_ECHO);

  if (t1_dist_val >= 2 && t1_dist_val <= DIST_THRESHOLD) {
    if (t1_dist_hits < 4) t1_dist_hits++;
  } else {
    t1_dist_hits = 0;
  }

  if (t2_dist_val >= 2 && t2_dist_val <= DIST_THRESHOLD) {
    if (t2_dist_hits < 4) t2_dist_hits++;
  } else {
    t2_dist_hits = 0;
  }

  bool t1_fsr_hit = (t1_fsr1_val > FSR_THRESHOLD) || (t1_fsr2_val > FSR_THRESHOLD) || (t1_fsr3_val > FSR_THRESHOLD);
  bool t2_fsr_hit = (t2_fsr1_val > FSR_THRESHOLD);

  bool t1_detected = (t1_state == RESERVED) ? (t1_fsr_hit || t1_dist_hits >= 4) : (t1_fsr_hit || t1_dist_hits >= 2);
  bool t2_detected = (t2_state == RESERVED) ? (t2_fsr_hit || t2_dist_hits >= 4) : (t2_fsr_hit || t2_dist_hits >= 2);

  if (t1_detected) {
    t1_state = OCCUPIED;
    t1_last_detected = currentMillis;
  } else {
    if (t1_state == OCCUPIED) {
      t1_state = GRACE;
    } else if (t1_state == GRACE && (currentMillis - t1_last_detected >= GRACE_PERIOD)) {
      t1_state = EMPTY;
    } else if (t1_state == RESERVED && (currentMillis - t1_reserved_time >= RESERVE_TIMEOUT)) {
      t1_state = EMPTY;
      t1_cancel_sync_pending = true;
      printStatus(F(">> [예약 만료] 테이블 1 예약 후 5분 경과 -> 자동 취소 (빈자리 복귀)"));
    }
  }

  if (t2_detected) {
    t2_state = OCCUPIED;
    t2_last_detected = currentMillis;
  } else {
    if (t2_state == OCCUPIED) {
      t2_state = GRACE;
    } else if (t2_state == GRACE && (currentMillis - t2_last_detected >= GRACE_PERIOD)) {
      t2_state = EMPTY;
    } else if (t2_state == RESERVED && (currentMillis - t2_reserved_time >= RESERVE_TIMEOUT)) {
      t2_state = EMPTY;
      t2_cancel_sync_pending = true;
      printStatus(F(">> [예약 만료] 테이블 2 예약 후 5분 경과 -> 자동 취소 (빈자리 복귀)"));
    }
  }

  if (currentMillis > bleScanActiveUntil) {
    camSerial.listen();
    unsigned long listenStart = millis();
    while (millis() - listenStart < 40) {
      if (camSerial.available() > 0) {
        String camData = camSerial.readStringUntil('\n');
        camData.trim();
        if (camData.startsWith("CNT:")) {
          camera_count = camData.substring(4).toInt();
        }
      }
    }
  }

  bleSerial.listen();
  bool safeFromThingSpeak = (currentMillis - lastSendTime < SEND_INTERVAL) &&
                            ((SEND_INTERVAL - (currentMillis - lastSendTime)) > 5000);
  if ((lastBleScanTime == 0 || (currentMillis - lastBleScanTime >= BLE_SCAN_INTERVAL)) && safeFromThingSpeak) {
    lastScannedRssi = -50;
    if (bleIsBT05Clone) {
      bleSerial.print(F("AT+INQ\r\n"));
    } else {
      bleSerial.print(F("AT+DISC?"));
    }
    lastBleScanTime = currentMillis;
    bleScanActiveUntil = currentMillis + 4500;
  }

  static char bleBuf[80];
  static uint8_t bleIdx = 0;
  unsigned long bleListenWindow = (currentMillis <= bleScanActiveUntil) ? 110 : 40;
  unsigned long listenStart = millis();
  while (millis() - listenStart < bleListenWindow) {
    while (bleSerial.available() > 0) {
      char c = (char)bleSerial.read();
      if (c == '\r') continue;
      if (c == '\n') {
        bleBuf[bleIdx] = '\0';
        if (bleIdx > 0) {
          if (strncmp(bleBuf, "OK+DIS", 6) == 0) {
            lastScannedRssi = -50;
          }

          char* rssiPtr = strstr(bleBuf, "RSSI:");
          if (rssiPtr != nullptr) {
            lastScannedRssi = atoi(rssiPtr + 5);
          }

          if (strncmp(bleBuf, "+INQ:", 5) == 0) {
            lastScannedRssi = -50;
            char* c1 = strchr(bleBuf, ',');
            char* c2 = (c1 != nullptr) ? strchr(c1 + 1, ',') : nullptr;
            if (c1 != nullptr && c2 != nullptr) {
              lastScannedRssi = atoi(c1 + 1);
            }
          }

          if (strstr(bleBuf, "UNO_Q_1") != nullptr) {
            registerUnoQDetection(1, lastScannedRssi, currentMillis);
            lastScannedRssi = -50;
          }
          if (strstr(bleBuf, "UNO_Q_2") != nullptr) {
            registerUnoQDetection(2, lastScannedRssi, currentMillis);
            lastScannedRssi = -50;
          }
          if (strstr(bleBuf, "UNO_Q_3") != nullptr) {
            registerUnoQDetection(3, lastScannedRssi, currentMillis);
            lastScannedRssi = -50;
          }
        }
        bleIdx = 0;
      } else if (bleIdx < sizeof(bleBuf) - 1) {
        bleBuf[bleIdx++] = c;
      }
    }
  }

  wifi_connected_users = 0;

  if (q1_active) {
    if (currentMillis - q1_last_seen <= Q_TIMEOUT) {
      wifi_connected_users++;
    } else {
      q1_active = false;
      printStatus(F(">> [BLE 퇴장] 우노 Q 1번(UNO_Q_1) 30초간 미수신 -> 퇴장 처리 (인원 -1)"));
    }
  }

  if (q2_active) {
    if (currentMillis - q2_last_seen <= Q_TIMEOUT) {
      wifi_connected_users++;
    } else {
      q2_active = false;
      printStatus(F(">> [BLE 퇴장] 우노 Q 2번(UNO_Q_2) 30초간 미수신 -> 퇴장 처리 (인원 -1)"));
    }
  }

  if (q3_active) {
    if (currentMillis - q3_last_seen <= Q_TIMEOUT) {
      wifi_connected_users++;
    } else {
      q3_active = false;
      printStatus(F(">> [BLE 퇴장] 우노 Q 3번(UNO_Q_3) 30초간 미수신 -> 퇴장 처리 (인원 -1)"));
    }
  }

  total_people = max(camera_count, wifi_connected_users);

  if (total_people <= 7) congestion_level = 1;
  else if (total_people <= 14) congestion_level = 2;
  else congestion_level = 3;

  int occupied_sensor_tables = (t1_state != EMPTY ? 1 : 0) + (t2_state != EMPTY ? 1 : 0);
  int available_tables = TOTAL_TABLES - occupied_sensor_tables;

  Wire.beginTransmission(SLAVE_ADDR);
  Wire.write((uint8_t)available_tables);
  Wire.write((uint8_t)t1_state);
  Wire.write((uint8_t)t2_state);
  Wire.endTransmission();

  if (currentMillis - lastMonitorTime >= MONITOR_INTERVAL) {
    printSensorAndBLEStatus(
      currentMillis,
      t1_fsr1_val, t1_fsr2_val, t1_fsr3_val, t1_dist_val,
      t2_fsr1_val, t2_dist_val,
      available_tables
    );
    lastMonitorTime = currentMillis;
  }

  if (currentMillis - lastSendTime >= SEND_INTERVAL) {
    checkReservations();
    sendToThingSpeak(available_tables, t1_state, t2_state, total_people, congestion_level);
    lastSendTime = millis();
  }
}

void printSensorAndBLEStatus(
  unsigned long now,
  int f1_1, int f1_2, int f1_3, int dist1,
  int f2_1, int dist2,
  int available
) {
  Serial.println(F("---------------- [실시간 센서 & 블루투스 현황] ----------------"));

  Serial.print(F("[테이블 1] 상태: "));
  Serial.print(getKoreanState(t1_state));
  Serial.print(F(" | 압력(A0/A1/A2): "));
  Serial.print(f1_1); Serial.print(F(", "));
  Serial.print(f1_2); Serial.print(F(", "));
  Serial.print(f1_3);
  Serial.print(F(" (기준>")); Serial.print(FSR_THRESHOLD); Serial.print(F(") | 초음파(D2/D8): "));
  Serial.print(dist1);
  Serial.println((dist1 >= 2 && dist1 <= DIST_THRESHOLD) ? F("cm (거리 감지)") : F("cm (미감지)"));

  Serial.print(F("[테이블 2] 상태: "));
  Serial.print(getKoreanState(t2_state));
  Serial.print(F(" | 압력(A3): "));
  Serial.print(f2_1);
  Serial.print(F(" (기준>")); Serial.print(FSR_THRESHOLD); Serial.print(F(") | 초음파(D3/D9): "));
  Serial.print(dist2);
  Serial.println((dist2 >= 2 && dist2 <= DIST_THRESHOLD) ? F("cm (거리 감지)") : F("cm (미감지)"));

  Serial.print(F("[블루투스(BLE)] 접속 인원: "));
  Serial.print(wifi_connected_users);
  Serial.print(F("명 [ Q1:"));
  if (q1_active) {
    Serial.print(F("접속중(남은 "));
    Serial.print((Q_TIMEOUT - (now - q1_last_seen)) / 1000);
    Serial.print(F("초)"));
  } else {
    Serial.print(F("미접속"));
  }

  Serial.print(F(" | Q2:"));
  if (q2_active) {
    Serial.print(F("접속중(남은 "));
    Serial.print((Q_TIMEOUT - (now - q2_last_seen)) / 1000);
    Serial.print(F("초)"));
  } else {
    Serial.print(F("미접속"));
  }

  Serial.print(F(" | Q3:"));
  if (q3_active) {
    Serial.print(F("접속중(남은 "));
    Serial.print((Q_TIMEOUT - (now - q3_last_seen)) / 1000);
    Serial.print(F("초)"));
  } else {
    Serial.print(F("미접속"));
  }
  Serial.println(F(" ]"));

  Serial.print(F("[종합 현황] 카메라: "));
  Serial.print(camera_count);
  Serial.print(F("명 | BLE: "));
  Serial.print(wifi_connected_users);
  Serial.print(F("명 => 최종 인원: "));
  Serial.print(total_people);
  Serial.print(F("명 (혼잡도 "));
  Serial.print(congestion_level);
  Serial.print(F("단계) | 남은 좌석: "));
  Serial.print(available);
  Serial.print(F("/"));
  Serial.print(TOTAL_TABLES);
  Serial.println(F("석"));
  Serial.println(F("---------------------------------------------------------------"));

  flushESPBuffer();
}

void connectWiFi() {
  printStatus(F("=== 시스템 부팅: ESP-01 통신 확인 중... ==="));

  delay(1500);

  const long baudRates[] = {9600, 115200, 57600, 38400};
  long detectedBaud = 0;

  for (int b = 0; b < 4; b++) {
    Serial.flush();
    Serial.end();
    Serial.begin(baudRates[b]);
    delay(150);

    while (Serial.available() > 0) Serial.read();

    for (int retry = 0; retry < 3; retry++) {
      Serial.println(F("AT"));
      String resp = readESPResponse(600, "OK");
      if (resp.indexOf("OK") != -1) {
        detectedBaud = baudRates[b];
        break;
      }
      delay(150);
    }
    if (detectedBaud != 0) break;
  }

  if (detectedBaud == 0) {
    Serial.flush();
    Serial.end();
    Serial.begin(9600);
    delay(100);
    printStatus(F(">> [하드웨어 무응답] 주요 속도 모두 응답 없음! D0-TX, D1-저항-RX, CH_PD 배선을 확인하세요."));
    return;
  }

  if (detectedBaud != 9600) {
    Serial.println(F("AT+UART_DEF=9600,8,1,0,0"));
    readESPResponse(800, "OK");
    Serial.flush();
    Serial.end();
    Serial.begin(9600);
    delay(150);
    printStatus(F(">> [속도 자동 보정 완료] ESP-01을 9600 baud로 변경했습니다!"));
  } else {
    printStatus(F(">> [ESP-01 정상] 9600 baud 통신 확인됨"));
  }

  Serial.println(F("AT+CWMODE=1"));
  readESPResponse(800, "OK");

  String cmd = "AT+CWJAP=\"" + ssid + "\",\"" + password + "\"";
  Serial.println(cmd);
  String wifiResp = readESPResponse(12000, "OK");
  printStatus("[Wi-Fi 응답] " + wifiResp);

  if (wifiResp.indexOf("WIFI GOT IP") != -1 || wifiResp.indexOf("OK") != -1) {
    printStatus(F(">> [Wi-Fi 성공] 네트워크 연결 및 IP 할당 완료!"));
  } else {
    printStatus(F(">> [Wi-Fi 실패] 아이폰 핫스팟 '호환성 최대화' 켜기 및 핫스팟 설정 창 유지를 확인하세요."));
  }
}

void checkReservations() {
  while (Serial.available() > 0) Serial.read();

  Serial.println(F("AT+CIPSTART=\"TCP\",\"api.thingspeak.com\",80"));
  String cipResp = readESPResponse(1800, "OK");
  if (cipResp.indexOf("OK") == -1 && cipResp.indexOf("ALREADY") == -1) {
    return;
  }

  char httpBuf[160];
  int reqLen = snprintf_P(
    httpBuf, sizeof(httpBuf),
    PSTR("GET /channels/%s/feeds/last.csv?api_key=%s HTTP/1.1\r\nHost: api.thingspeak.com\r\nConnection: close\r\n\r\n"),
    channelID.c_str(), readAPIKey.c_str()
  );
  if (reqLen <= 0 || reqLen >= (int)sizeof(httpBuf)) {
    Serial.println(F("AT+CIPCLOSE"));
    readESPResponse(200, "OK");
    return;
  }

  Serial.print(F("AT+CIPSEND="));
  Serial.println(reqLen);
  String promptResp = readESPResponse(600, ">");
  if (promptResp.indexOf(">") == -1) {
    Serial.println(F("AT+CIPCLOSE"));
    readESPResponse(200, "OK");
    return;
  }

  Serial.print(httpBuf);
  String response = readESPResponse(1800, "CLOSED");

  if (response.indexOf("CLOSED") == -1) {
    Serial.println(F("AT+CIPCLOSE"));
    readESPResponse(200, "OK");
  }

  String f7 = getCSVField(response, 8);
  String f8 = getCSVField(response, 9);

  if (!t1_cancel_sync_pending && t1_state == EMPTY && f7 == "1") {
    t1_state = RESERVED;
    t1_reserved_time = millis();
    printStatus(F(">> [예약 확인] 웹에서 테이블 1 예약 감지됨"));
  } else if (t1_state == RESERVED && f7 == "0") {
    t1_state = EMPTY;
    printStatus(F(">> [예약 취소] 웹에서 테이블 1 예약 해제 감지됨"));
  }

  if (!t2_cancel_sync_pending && t2_state == EMPTY && f8 == "1") {
    t2_state = RESERVED;
    t2_reserved_time = millis();
    printStatus(F(">> [예약 확인] 웹에서 테이블 2 예약 감지됨"));
  } else if (t2_state == RESERVED && f8 == "0") {
    t2_state = EMPTY;
    printStatus(F(">> [예약 취소] 웹에서 테이블 2 예약 해제 감지됨"));
  }
}

void sendToThingSpeak(int available, int state1, int state2, int people, int congestion) {
  while (Serial.available() > 0) Serial.read();

  Serial.println(F("AT+CIPSTART=\"TCP\",\"api.thingspeak.com\",80"));
  String cipResp = readESPResponse(1800, "OK");
  if (cipResp.indexOf("OK") == -1 && cipResp.indexOf("ALREADY") == -1) {
    wifiFailCount++;
    printStatus(F("[ThingSpeak 연결 실패] TCP 소켓 열기 실패"));
    if (wifiFailCount >= 3) {
      wifiFailCount = 0;
      connectWiFi();
    }
    return;
  }

  int f7_val = (state1 == RESERVED) ? 1 : 0;
  int f8_val = (state2 == RESERVED) ? 1 : 0;

  char httpBuf[200];
  int reqLen = snprintf_P(
    httpBuf, sizeof(httpBuf),
    PSTR("GET /update?api_key=%s&field1=%d&field2=%d&field3=%d&field4=%d&field5=%d&field6=%d&field7=%d&field8=%d HTTP/1.1\r\nHost: api.thingspeak.com\r\nConnection: close\r\n\r\n"),
    writeAPIKey.c_str(), available, state1, state2, people, congestion, TOTAL_TABLES, f7_val, f8_val
  );
  if (reqLen <= 0 || reqLen >= (int)sizeof(httpBuf)) {
    Serial.println(F("AT+CIPCLOSE"));
    readESPResponse(200, "OK");
    return;
  }

  Serial.print(F("AT+CIPSEND="));
  Serial.println(reqLen);
  String promptResp = readESPResponse(600, ">");
  if (promptResp.indexOf(">") == -1) {
    Serial.println(F("AT+CIPCLOSE"));
    readESPResponse(200, "OK");
    wifiFailCount++;
    printStatus(F("[ThingSpeak 전송 실패] CIPSEND 프롬프트 미수신"));
    if (wifiFailCount >= 3) {
      wifiFailCount = 0;
      connectWiFi();
    }
    return;
  }

  Serial.print(httpBuf);
  String sendResp = readESPResponse(1800, "CLOSED");

  if (sendResp.indexOf("CLOSED") == -1) {
    Serial.println(F("AT+CIPCLOSE"));
    readESPResponse(200, "OK");
  }

  if (sendResp.indexOf("SEND OK") != -1) {
    wifiFailCount = 0;
    if (f7_val == 0) t1_cancel_sync_pending = false;
    if (f8_val == 0) t2_cancel_sync_pending = false;

    String summary = ">> [ThingSpeak 전송 성공] 남은좌석:" + String(available) +
                     " | T1:" + String(state1) +
                     " | T2:" + String(state2) +
                     " | 총인원:" + String(people) +
                     " | 혼잡도:" + String(congestion);
    printStatus(summary);
  } else {
    wifiFailCount++;
    printStatus("[ThingSpeak 전송 실패 상세] " + sendResp);
    if (wifiFailCount >= 3) {
      wifiFailCount = 0;
      connectWiFi();
    }
  }
}
