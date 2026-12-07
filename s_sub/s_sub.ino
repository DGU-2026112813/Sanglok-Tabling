#include <Wire.h>
#include <LiquidCrystal.h>

#define T1_RED 2
#define T1_GREEN 3
#define T1_BLUE 4

#define T2_RED 5
#define T2_GREEN 6
#define T2_BLUE 7

LiquidCrystal lcd(8, 9, 10, 11, 12, 13);

enum TableState { EMPTY = 0, OCCUPIED = 1, GRACE = 2, RESERVED = 3 };
volatile int available_tables = 10;
volatile TableState t1_state = EMPTY;
volatile TableState t2_state = EMPTY;
volatile bool data_updated = true;

void setup() {
  Wire.begin(8);
  Wire.onReceive(receiveEvent);

  pinMode(T1_RED, OUTPUT); pinMode(T1_GREEN, OUTPUT); pinMode(T1_BLUE, OUTPUT);
  pinMode(T2_RED, OUTPUT); pinMode(T2_GREEN, OUTPUT); pinMode(T2_BLUE, OUTPUT);

  delay(100);
  lcd.begin(16, 2);
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(F("System Ready"));
  delay(1000);
  lcd.clear();
}

void setLED(int r_pin, int g_pin, int b_pin, TableState state) {
  if (state == RESERVED) {
    bool blinkOn = ((millis() / 300) % 2 == 0);
    digitalWrite(r_pin, blinkOn ? HIGH : LOW);
    digitalWrite(g_pin, LOW);
    digitalWrite(b_pin, LOW);
    return;
  }
  digitalWrite(r_pin, state == OCCUPIED ? HIGH : LOW);
  digitalWrite(g_pin, state == EMPTY ? HIGH : LOW);
  digitalWrite(b_pin, state == GRACE ? HIGH : LOW);
}

const char* getStateStr(TableState state) {
  if (state == OCCUPIED) return "OCC ";
  if (state == GRACE)    return "WAIT";
  if (state == RESERVED) return "RSV ";
  return "EMP ";
}

void loop() {
  noInterrupts();
  int cur_avail = available_tables;
  TableState cur_t1 = t1_state;
  TableState cur_t2 = t2_state;
  bool should_update_lcd = data_updated;
  data_updated = false;
  interrupts();

  setLED(T1_RED, T1_GREEN, T1_BLUE, cur_t1);
  setLED(T2_RED, T2_GREEN, T2_BLUE, cur_t2);

  if (should_update_lcd) {
    lcd.setCursor(0, 0);
    lcd.print(F("T1:"));
    lcd.print(getStateStr(cur_t1));
    lcd.print(F(" T2:"));
    lcd.print(getStateStr(cur_t2));
    lcd.print(F(" "));

    lcd.setCursor(0, 1);
    lcd.print(F("Left Seats: "));
    lcd.print(cur_avail);
    lcd.print(F("  "));
  }
  delay(50);
}

void receiveEvent(int howMany) {
  if (howMany == 3) {
    int new_avail = Wire.read();
    int raw_t1 = Wire.read();
    int raw_t2 = Wire.read();

    if (new_avail >= 0 && new_avail <= 99 &&
        raw_t1 >= EMPTY && raw_t1 <= RESERVED &&
        raw_t2 >= EMPTY && raw_t2 <= RESERVED) {
      TableState new_t1 = (TableState)raw_t1;
      TableState new_t2 = (TableState)raw_t2;
      if (new_avail != available_tables || new_t1 != t1_state || new_t2 != t2_state) {
        available_tables = new_avail;
        t1_state = new_t1;
        t2_state = new_t2;
        data_updated = true;
      }
    }
  }
  while (Wire.available() > 0) {
    Wire.read();
  }
}
