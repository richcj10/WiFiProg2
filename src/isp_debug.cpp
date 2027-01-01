#include "isp_debug.h"

#include "config.h"

namespace ispdebug {
namespace {
const int PINS[3] = {pins::ISP_RESET, pins::ISP_SCK, pins::ISP_MOSI};

volatile uint8_t pulseMask = 0;
volatile uint32_t halfUs = 500000;  // half period of the slowest (RESET) wave
volatile bool running = false;
TaskHandle_t task = nullptr;

void taskMain(void*) {
  for (;;) {
    if (!pulseMask) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }
    uint32_t t = micros();
    uint32_t h = halfUs;
    for (int i = 0; i < 3; i++) {
      if (pulseMask & (1 << i)) digitalWrite(PINS[i], ((t / (h >> i)) & 1) ? HIGH : LOW);
    }
    vTaskDelay(1);  // 1 ms tick: fine up to 500 Hz on the fastest line
  }
}

void ensureTask() {
  if (!task) xTaskCreatePinnedToCore(taskMain, "ispdbg", 2048, nullptr, 1, &task, 0);
}

void drive(uint8_t mask) {
  for (int i = 0; i < 3; i++) {
    if (mask & (1 << i)) pinMode(PINS[i], OUTPUT);
  }
}
}  // namespace

void pulse(uint8_t mask, float hz) {
  stop();
  hz = constrain(hz, 0.1f, 500.0f);
  // The fastest line runs at hz * 2^(n-1); keep it within the 1 ms tick.
  uint8_t top = (mask & LINE_MOSI) ? 4 : (mask & LINE_SCK) ? 2 : 1;
  uint8_t lowest = (mask & LINE_RESET) ? 1 : (mask & LINE_SCK) ? 2 : 4;
  float fastest = hz * top / lowest;
  if (fastest > 500) hz = hz * 500 / fastest;
  // halfUs is for RESET's rate; a line on its own runs at hz whatever its position.
  halfUs = static_cast<uint32_t>(500000.0f / hz) * lowest;
  pinMode(pins::ISP_MISO, INPUT);
  drive(mask);
  ensureTask();
  pulseMask = mask;
  running = true;
  xTaskNotifyGive(task);
}

void hold(uint8_t mask, bool high) {
  stop();
  for (int i = 0; i < 3; i++) {
    if (mask & (1 << i)) digitalWrite(PINS[i], high ? HIGH : LOW);
  }
  drive(mask);
  running = true;
}

void stop() {
  pulseMask = 0;
  if (task) vTaskDelay(2);  // let a running toggle finish
  pinMode(pins::ISP_SCK, INPUT);
  pinMode(pins::ISP_MOSI, INPUT);
  if (ISP_RESET_VIA_FET) {
    digitalWrite(pins::ISP_RESET, LOW);  // FET gate: keep it driven off, never floating
    pinMode(pins::ISP_RESET, OUTPUT);
  } else {
    pinMode(pins::ISP_RESET, INPUT);
  }
  running = false;
}

bool active() { return running; }

int misoLevel() {
  pinMode(pins::ISP_MISO, INPUT);
  return digitalRead(pins::ISP_MISO);
}
}  // namespace ispdebug
