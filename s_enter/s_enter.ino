#include "esp_camera.h"

// 0: 실제 실행 || 1: 시리얼 모니터를 통한 디버깅용
#define DEBUG_MODE 1

#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

const int FRAME_WIDTH = 160;
const int FRAME_HEIGHT = 120;
const int FRAME_SIZE = FRAME_WIDTH * FRAME_HEIGHT;

const int LEFT_ZONE = 65;
const int RIGHT_ZONE = 95;

const int PIXEL_DIFF_THRESHOLD = 30;
const int MIN_MOTION_PIXELS = 350;
const int MAX_MOTION_PIXELS = 11000;

const unsigned long DIRECTION_COOLDOWN = 450;
const unsigned long LOST_TIMEOUT = 350;

uint8_t prev_frame[FRAME_SIZE];
int people_count = 0;
bool camera_ready = false;

bool is_tracking = false;
bool counted_this_pass = false;
int anchor_x = 80;

unsigned long last_count_time = 0;
unsigned long last_seen_time = 0;
unsigned long last_send_time = 0;
unsigned long last_debug_time = 0;

String getZoneName(int x) {
  if (x < LEFT_ZONE) return "왼쪽";
  if (x > RIGHT_ZONE) return "오른쪽";
  return "중앙";
}

void setup() {
  Serial.begin(9600);
  delay(1000);
#if DEBUG_MODE
  Serial.println("\n==========================================");
  Serial.println("[테스트 시작] ESP32-CAM 입·퇴장 감지 초기화 중...");
#endif

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 16000000;
  config.pixel_format = PIXFORMAT_GRAYSCALE;
  config.frame_size = FRAMESIZE_QQVGA;
  config.jpeg_quality = 12;
  config.fb_count = 2;
  config.grab_mode = CAMERA_GRAB_LATEST;

  if (esp_camera_init(&config) != ESP_OK) {
#if DEBUG_MODE
    Serial.println("[오류] 카메라 초기화 실패! 배선이나 전원을 확인하세요.");
#endif
    camera_ready = false;
    return;
  }
#if DEBUG_MODE
  Serial.println("[완료] 카메라 센서 인식 성공");
#endif

  sensor_t * s = esp_camera_sensor_get();
  s->set_vflip(s, 1);
  s->set_hmirror(s, 1);

#if DEBUG_MODE
  Serial.println("[진행] 주변 밝기 안정화 및 자동 노출 잠금 중...");
#endif
  for (int i = 0; i < 15; i++) {
    camera_fb_t * fb = esp_camera_fb_get();
    if (fb) esp_camera_fb_return(fb);
    delay(40);
  }
  s->set_exposure_ctrl(s, 0);
  s->set_gain_ctrl(s, 0);
  delay(50);

  camera_fb_t * fb = esp_camera_fb_get();
  if (fb) {
    if (fb->len == FRAME_SIZE) {
      memcpy(prev_frame, fb->buf, FRAME_SIZE);
    }
    esp_camera_fb_return(fb);
  }

  camera_ready = true;

#if DEBUG_MODE
  Serial.println("[준비 완료] 카메라 앞을 왼쪽 <-> 오른쪽으로 지나가 보세요!");
  Serial.println("==========================================\n");
#endif
}

void loop() {
  unsigned long now = millis();

  if (!camera_ready) {
    if (now - last_send_time >= 2000) {
      Serial.println("CNT:0");
      last_send_time = now;
    }
    return;
  }

  camera_fb_t * fb = esp_camera_fb_get();
  if (!fb || fb->len != FRAME_SIZE) {
    if (fb) esp_camera_fb_return(fb);
    return;
  }

  long sum_x = 0;
  int moved_pixels = 0;

  for (int y = 0; y < FRAME_HEIGHT; y++) {
    int row_offset = y * FRAME_WIDTH;
    for (int x = 0; x < FRAME_WIDTH; x++) {
      int idx = row_offset + x;
      int diff = abs((int)fb->buf[idx] - (int)prev_frame[idx]);

      if (diff > PIXEL_DIFF_THRESHOLD) {
        sum_x += x;
        moved_pixels++;
      }
    }
  }

  bool count_changed = false;

  if (moved_pixels >= MIN_MOTION_PIXELS && moved_pixels <= MAX_MOTION_PIXELS) {
    int curr_x = sum_x / moved_pixels;

    if (!is_tracking) {
      is_tracking = true;
      counted_this_pass = false;
      anchor_x = curr_x;
#if DEBUG_MODE
      Serial.print("[추적 시작] 출발 X: ");
      Serial.print(anchor_x);
      Serial.print(" (");
      Serial.print(getZoneName(anchor_x));
      Serial.print(") | 감지 픽셀: ");
      Serial.println(moved_pixels);
#endif
    } else {
      if (!counted_this_pass && anchor_x >= LEFT_ZONE && anchor_x <= RIGHT_ZONE) {
        if (curr_x < LEFT_ZONE || curr_x > RIGHT_ZONE) {
          anchor_x = curr_x;
        }
      }

#if DEBUG_MODE
      if (now - last_debug_time >= 150) {
        Serial.print("   -> 이동 중 | 기준X: ");
        Serial.print(anchor_x);
        Serial.print("(");
        Serial.print(getZoneName(anchor_x));
        Serial.print(") -> 현재X: ");
        Serial.print(curr_x);
        Serial.print("(");
        Serial.print(getZoneName(curr_x));
        Serial.print(") | 픽셀수: ");
        Serial.println(moved_pixels);
        last_debug_time = now;
      }
#endif

      if (!counted_this_pass && (now - last_count_time >= DIRECTION_COOLDOWN)) {
        if (anchor_x < LEFT_ZONE && curr_x > RIGHT_ZONE) {
          people_count++;
          counted_this_pass = true;
          last_count_time = now;
          count_changed = true;
#if DEBUG_MODE
          Serial.println("\n******************************************");
          Serial.print(">>> [입장 감지! +1] 왼쪽 -> 오른쪽 통과 | 현재 인원: ");
          Serial.print(people_count);
          Serial.println("명");
          Serial.println("******************************************\n");
#endif
        } else if (anchor_x > RIGHT_ZONE && curr_x < LEFT_ZONE) {
          if (people_count > 0) people_count--;
          counted_this_pass = true;
          last_count_time = now;
          count_changed = true;
#if DEBUG_MODE
          Serial.println("\n******************************************");
          Serial.print("<<< [퇴장 감지! -1] 오른쪽 -> 왼쪽 통과 | 현재 인원: ");
          Serial.print(people_count);
          Serial.println("명");
          Serial.println("******************************************\n");
#endif
        }
      }
    }

    last_seen_time = now;
  } else {
    if (is_tracking && (now - last_seen_time >= LOST_TIMEOUT)) {
      is_tracking = false;
      counted_this_pass = false;
#if DEBUG_MODE
      Serial.println("[추적 종료] 화면 이탈 (대기 상태로 복귀)\n");
#endif
    }
  }

  memcpy(prev_frame, fb->buf, FRAME_SIZE);
  esp_camera_fb_return(fb);

  if (count_changed) {
    for (int i = 0; i < 3; i++) {
      Serial.print("CNT:");
      Serial.println(people_count);
      if (i < 2) delay(55);
    }
    last_send_time = millis();
  } else if (now - last_send_time >= 500) {
    Serial.print("CNT:");
    Serial.println(people_count);
    last_send_time = now;
  }
}
