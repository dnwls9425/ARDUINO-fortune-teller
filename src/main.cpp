#include <Arduino.h>
#include <Servo.h>
#include <Adafruit_NeoPixel.h>
#include <DHT.h>

// ================= 1. 핀 번호 정의 =================
#define PIN_SW 2         // 택트 스위치 (외부 인터럽트 INT0)
#define PIN_BUZZER 3     // 수동 부저 (PWM)
#define PIN_DHT 4        // DHT22 온습도센서 (입김 측정)
#define PIN_MOTOR_PWM 5  // TB6612FNG PWMA (D5)
#define PIN_NEOPIXEL 6   // NeoPixel Ring 데이터 (D6)
#define PIN_TRIG 7       // HC-SR04 Trig (얼굴 떨림 측정)
#define PIN_ECHO 8       // HC-SR04 Echo
#define PIN_SERVO 9      // SG90 서보모터 (고양이 게이지 지침)
#define PIN_MOTOR_IN1 10 // TB6612FNG AIN1 (D10)
#define PIN_MOTOR_IN2 11 // TB6612FNG AIN2 (D11)
#define PIN_RELAY 12     // SZH-EK093 릴레이 IN (NC 단자 연결)

#define PIN_POT A0        // 가변저항 (운세 카테고리 선택)
#define PIN_CDS A1        // 조도센서 (얼굴 음양도 측정)
#define PIN_LED_RED A2    // 카테고리 0 (왼쪽): 애정 (빨강 LED)
#define PIN_LED_YELLOW A3 // 카테고리 1 (가운데): 금전 (노랑 LED)
#define PIN_LED_GREEN A4  // 카테고리 2 (오른쪽): 건강 (초록 LED)

// ================= 2. 설정 상수 =================
#define NUM_PIXELS 21     // NeoPixel Ring LED 개수 (21구)
#define NEO_BRIGHTNESS 40 // NeoPixel 전체 밝기
#define DHTTYPE DHT22
#define MEASURE_TIME_MS 10000 // 얼굴 측정 시간: 10초 (10,000ms)

// NC 단자 고정 (D12 LOW일 때 NC 접점 연결)
#define RELAY_ON LOW
#define RELAY_OFF HIGH

// 고양이 게이지 각도
#define ANGLE_BAD 165   // 흉 (fortuneGrade == 0)
#define ANGLE_NORMAL 90 // 길 (fortuneGrade == 1)
#define ANGLE_GREAT 15  // 대길 (fortuneGrade == 2)

// ================= 3. 객체 및 상태 변수 =================
Adafruit_NeoPixel pixels(NUM_PIXELS, PIN_NEOPIXEL, NEO_GRB + NEO_KHZ800);
DHT dht(PIN_DHT, DHTTYPE);
Servo fortuneServo;

enum SystemState { STATE_IDLE, STATE_MEASURE, STATE_DONE, STATE_COUNTDOWN, STATE_RESULT, STATE_BASELINE };

SystemState currentState = STATE_IDLE;
volatile bool btnPressedFlag = false;
unsigned long lastIsrTime = 0;

unsigned long stateStartTime = 0;
unsigned long lastBlinkTime = 0;
unsigned long lastUartTime = 0;
unsigned long lastSampleTime = 0;
unsigned long lastPixelTime = 0;
bool greenBlinkState = false;

int category = 0; // 0: 애정(왼쪽), 1: 금전(가운데), 2: 건강(오른쪽)
float baseTemp = 25.0;
float baseHumi = 50.0;
float maxTempDelta = 0.0;
float maxHumiDelta = 0.0;
float prevDist = 0.0;
float tremorSum = 0.0;
int sampleCount = 0;
unsigned long lightSum = 0;
int baselineSamples = 0;
int baselineLight = 0;
int lightDelta = 0;
int fortuneGrade = 1;

String rxBuffer = "";

// ================= 4. 인터럽트 서비스 루틴 =================
void onButtonISR() {
  unsigned long now = millis();
  if (now > 1000 && (now - lastIsrTime > 300)) {
    btnPressedFlag = true;
    lastIsrTime = now;
  }
}

// ================= 5. 하드웨어 제어 함수 =================
void moveServoSafely(int targetAngle) {
  fortuneServo.attach(PIN_SERVO);
  fortuneServo.write(targetAngle);
  delay(450);
  fortuneServo.detach();
}

void updateCategoryLED(int cat) {
  digitalWrite(PIN_LED_RED, (cat == 0) ? HIGH : LOW);    // 0: 애정
  digitalWrite(PIN_LED_YELLOW, (cat == 1) ? HIGH : LOW); // 1: 금전
  digitalWrite(PIN_LED_GREEN, (cat == 2) ? HIGH : LOW);  // 2: 건강
}

void setVortexFan(bool enable) {
  if (enable) {
    digitalWrite(PIN_MOTOR_IN1, HIGH);
    digitalWrite(PIN_MOTOR_IN2, LOW);
    digitalWrite(PIN_MOTOR_PWM, HIGH);
  } else {
    digitalWrite(PIN_MOTOR_PWM, LOW);
    digitalWrite(PIN_MOTOR_IN1, LOW);
    digitalWrite(PIN_MOTOR_IN2, LOW);
  }
}

void setNeoPixelSolid(uint8_t r, uint8_t g, uint8_t b) {
  for (int i = 0; i < NUM_PIXELS; i++) {
    pixels.setPixelColor(i, pixels.Color(r, g, b));
  }
  pixels.show();
}

void updateNeoPixelSpin(uint8_t r, uint8_t g, uint8_t b, int activeIndex) {
  for (int i = 0; i < NUM_PIXELS; i++) {
    if (activeIndex < 0 || i == activeIndex || i == (activeIndex + NUM_PIXELS / 2) % NUM_PIXELS) {
      pixels.setPixelColor(i, pixels.Color(r, g, b));
    } else {
      pixels.setPixelColor(i, pixels.Color(r / 10, g / 10, b / 10));
    }
  }
  pixels.show();
}

float readDistanceCM() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duration = pulseIn(PIN_ECHO, HIGH, 25000);
  if (duration == 0)
    return 99.9;
  return duration * 0.0343 / 2.0;
}

const char *getFortuneMessage(int grade) {
  if (grade == 0)
    return "BAD...";
  else if (grade == 1)
    return "GOOD!!!";
  else
    return "EXCELLENT!!!!!";
}

int calculateFortune() {
  int breathScore = constrain((int)(maxHumiDelta * 3.0 + maxTempDelta * 10.0), 0, 40);
  float avgTremor = (sampleCount > 0) ? (tremorSum / sampleCount) : 0.0;
  // 후~ 불 때 숨이 차서 다시 들이마시는 등 활동적인 움직임이 크면 마이너스 점수 부여
  int tremorScore = -constrain((int)(avgTremor * 5.0), 0, 15);
  int yinYangScore = map(min(lightDelta, 512), 0, 512, 30, 10);

  int score = breathScore + tremorScore + yinYangScore;

  if (score < 28)
    return 0; // 흉
  else if (score < 50)
    return 1; // 길
  else
    return 2; // 대길
}

void changeState(SystemState newState) {
  currentState = newState;
  stateStartTime = millis();
  btnPressedFlag = false;

  switch (newState) {
  case STATE_IDLE:
    digitalWrite(PIN_RELAY, RELAY_ON);
    setVortexFan(true);
    lightDelta = 0;
    maxHumiDelta = 0;
    moveServoSafely(ANGLE_NORMAL);
    break;

  case STATE_BASELINE:
    digitalWrite(PIN_RELAY, RELAY_ON);
    setVortexFan(true);
    updateNeoPixelSpin(255, 0, 0, (stateStartTime / 45) % NUM_PIXELS);
    lightSum = analogRead(PIN_CDS);
    baselineSamples = 1;
    lastSampleTime = stateStartTime;
    lightDelta = 0;
    maxHumiDelta = 0;
    break;

  case STATE_MEASURE:
    digitalWrite(PIN_RELAY, RELAY_ON);
    setVortexFan(true);
    tone(PIN_BUZZER, 523, 150);

    baseTemp = dht.readTemperature();
    baseHumi = dht.readHumidity();
    if (isnan(baseTemp))
      baseTemp = 25.0;
    if (isnan(baseHumi))
      baseHumi = 50.0;
    maxTempDelta = 0;
    maxHumiDelta = 0;
    tremorSum = 0;
    sampleCount = 0;
    lightSum = 0;
    lastSampleTime = stateStartTime;
    prevDist = readDistanceCM();
    break;

  case STATE_DONE:
    setVortexFan(false);
    digitalWrite(PIN_RELAY, RELAY_OFF);
    setNeoPixelSolid(0, 0, 0);
    tone(PIN_BUZZER, 784, 200);
    fortuneGrade = calculateFortune();

    Serial.print("$RES,");
    Serial.print(category);
    Serial.print(",");
    Serial.print(fortuneGrade);
    Serial.print(",");
    Serial.print(tremorSum, 1);
    Serial.print(",");
    Serial.print(lightDelta);
    Serial.print(",");
    Serial.print(maxHumiDelta, 1);
    Serial.println("*");
    break;

  case STATE_COUNTDOWN:
    greenBlinkState = true;
    lastBlinkTime = millis();
    setVortexFan(false);
    digitalWrite(PIN_RELAY, RELAY_ON);
    setNeoPixelSolid(0, 255, 50);
    break;

  case STATE_RESULT:
    setVortexFan(false);
    digitalWrite(PIN_RELAY, RELAY_ON);
    setNeoPixelSolid(0, 255, 50);
    if (fortuneGrade == 0) {
      moveServoSafely(ANGLE_BAD);
      tone(PIN_BUZZER, 196, 600);
    } else if (fortuneGrade == 1) {
      moveServoSafely(ANGLE_NORMAL);
      tone(PIN_BUZZER, 659, 300);
    } else {
      moveServoSafely(ANGLE_GREAT);
      tone(PIN_BUZZER, 1046, 400);
    }
    Serial.println("$SHOW,1*");
    Serial.println(getFortuneMessage(fortuneGrade));
    break;
  }
}

// ================= 6. PC(UART) 명령 처리 =================
void processUartCommand(String cmd) {
  cmd.trim();
  if (!cmd.startsWith("$") || !cmd.endsWith("*"))
    return;
  String body = cmd.substring(1, cmd.length() - 1);

  if (body == "CMD,RESET")
    changeState(STATE_IDLE);
  else if (body == "CMD,START")
    changeState(STATE_BASELINE);
  else if (body.startsWith("CMD,FORCE,")) {
    int forced = body.substring(10).toInt();
    if (forced >= 0 && forced <= 2) {
      fortuneGrade = forced;
      changeState(STATE_COUNTDOWN);
    }
  }
}

// ================= 7. SETUP & LOOP =================
void setup() {
  Serial.begin(115200);

  digitalWrite(PIN_RELAY, RELAY_OFF);
  pinMode(PIN_RELAY, OUTPUT);

  pinMode(PIN_SW, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(PIN_SW), onButtonISR, FALLING);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_MOTOR_PWM, OUTPUT);
  pinMode(PIN_MOTOR_IN1, OUTPUT);
  pinMode(PIN_MOTOR_IN2, OUTPUT);

  pinMode(PIN_LED_RED, OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_GREEN, OUTPUT);

  pixels.begin();
  pixels.setBrightness(NEO_BRIGHTNESS);
  pixels.show();

  dht.begin();

  delay(200);
  btnPressedFlag = false;
  changeState(STATE_IDLE);
}

void loop() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n') {
      processUartCommand(rxBuffer);
      rxBuffer = "";
    } else if (rxBuffer.length() < 64) {
      rxBuffer += c;
    }
  }

  unsigned long now = millis();
  if (currentState == STATE_BASELINE || currentState == STATE_MEASURE) {
    if (now - lastPixelTime >= 45) {
      lastPixelTime = now;
      int idx = (now / 45) % NUM_PIXELS;
      updateNeoPixelSpin(255, 0, 0, idx);
    }
  }
  switch (currentState) {
  case STATE_IDLE: {
    int potVal = analogRead(PIN_POT);
    if (potVal < 341)
      category = 0; // 왼쪽: 애정 (빨강 LED)
    else if (potVal < 682)
      category = 1; // 가운데: 금전 (노랑 LED)
    else
      category = 2; // 오른쪽: 건강 (초록 LED)

    updateCategoryLED(category);

    if (now - lastPixelTime >= 50) {
      lastPixelTime = now;
      int idx = (now / 110) % NUM_PIXELS;
      updateNeoPixelSpin(150, 20, 255, idx);
    }

    if (btnPressedFlag) {
      btnPressedFlag = false;
      changeState(STATE_BASELINE);
    }
    break;
  }

  case STATE_BASELINE: {
    if (now - stateStartTime >= 5000UL) {
      baselineLight = lightSum / baselineSamples;
      changeState(STATE_MEASURE);
    } else if (now - lastSampleTime >= 200) {
      lastSampleTime = now;
      lightSum += analogRead(PIN_CDS);
      baselineSamples++;
    }
    break;
  }

  case STATE_MEASURE: {
    if (now - lastSampleTime >= 200) {
      lastSampleTime = now;

      float dist = readDistanceCM();
      if (dist >= 5.0 && dist <= 85.0 && prevDist >= 5.0 && prevDist <= 85.0) {
        float diff = abs(dist - prevDist);
        if (diff < 15.0) {
          tremorSum += diff;
        }
      }
      prevDist = dist;

      int cds = analogRead(PIN_CDS);
      // 기준보다 밝아지거나 어두워진 정도를 모두 반영
      lightSum += abs(cds - baselineLight);
      lightDelta = lightSum / (sampleCount + 1);

      float t = dht.readTemperature();
      float h = dht.readHumidity();
      if (!isnan(t) && (t - baseTemp > maxTempDelta))
        maxTempDelta = t - baseTemp;
      if (!isnan(h) && (h - baseHumi > maxHumiDelta))
        maxHumiDelta = h - baseHumi;

      sampleCount++;
      tone(PIN_BUZZER, 400 + sampleCount * 10, 35);
    }

    if (now - stateStartTime >= MEASURE_TIME_MS) {
      changeState(STATE_DONE);
    }
    break;
  }

  case STATE_DONE: {
    if (now - stateStartTime >= 1500) {
      changeState(STATE_COUNTDOWN);
    }
    break;
  }

  case STATE_COUNTDOWN: {
    if (now - lastBlinkTime >= 250) {
      lastBlinkTime = now;
      greenBlinkState = !greenBlinkState;
      if (greenBlinkState) {
        digitalWrite(PIN_RELAY, RELAY_ON);
        setNeoPixelSolid(0, 255, 50);
        tone(PIN_BUZZER, 880, 80);
      } else {
        digitalWrite(PIN_RELAY, RELAY_OFF);
        setNeoPixelSolid(0, 0, 0);
      }
    }

    if (now - stateStartTime >= 3000) {
      changeState(STATE_RESULT);
    }
    break;
  }

  case STATE_RESULT: {
    if (btnPressedFlag) {
      btnPressedFlag = false;
      changeState(STATE_IDLE);
    }
    break;
  }
  }

  if (now - lastUartTime >= 200) {
    lastUartTime = now;
    Serial.print("$STAT,");
    Serial.print((int)currentState);
    Serial.print(",");
    Serial.print(category);
    Serial.print(",");
    Serial.print(lightDelta);
    Serial.print(",");
    Serial.print(maxHumiDelta, 1);
    Serial.print(",");
    Serial.print(fortuneGrade);
    Serial.println("*");

    if (currentState == STATE_RESULT) {
      Serial.println(getFortuneMessage(fortuneGrade));
    }
  }
}
