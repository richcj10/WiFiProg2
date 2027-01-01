#include "replay.h"

#include <ArduinoJson.h>

#include "avr_isp.h"
#include "config.h"
#include "console.h"
#include "esp_loader.h"
#include "store.h"
#include "vtarget.h"

namespace {
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
bool uartLocked = false;
volatile bool uartByTerm = false;     // the web terminal holds the UART lock
volatile bool termYield = false;      // an ESP upload wants it back
bool ispLocked = false;

AvrIsp* avr = nullptr;

struct Job {
  String state = "idle";  // idle, running, ok, error
  uint32_t id = 0;
  String name;
  String type;
  String msg;
  uint8_t pct = 0;
  uint32_t startedMs = 0;
  uint32_t elapsedMs = 0;
  uint32_t endedAtMs = 0;
} job;
SemaphoreHandle_t jobLock;

bool tryLock(bool& flag) {
  bool ok = false;
  portENTER_CRITICAL(&mux);
  if (!flag) {
    flag = true;
    ok = true;
  }
  portEXIT_CRITICAL(&mux);
  return ok;
}

void unlock(bool& flag) {
  portENTER_CRITICAL(&mux);
  flag = false;
  portEXIT_CRITICAL(&mux);
}

void update(uint32_t done, uint32_t total, const String& msg) {
  xSemaphoreTake(jobLock, portMAX_DELAY);
  job.pct = total ? static_cast<uint8_t>(min<uint64_t>(100, 100ULL * done / total)) : 0;
  job.msg = msg;
  job.elapsedMs = millis() - job.startedMs;
  xSemaphoreGive(jobLock);
}

void finish(bool ok, const String& msg) {
  xSemaphoreTake(jobLock, portMAX_DELAY);
  job.state = ok ? "ok" : "error";
  job.endedAtMs = millis();
  job.msg = msg;
  if (ok) job.pct = 100;
  job.elapsedMs = millis() - job.startedMs;
  xSemaphoreGive(jobLock);
  consoleNotify("Replay #%lu %s: %s", (unsigned long)job.id, ok ? "OK" : "FAILED", msg.c_str());
}

void jobTask(void* arg) {
  uint32_t id = reinterpret_cast<uintptr_t>(arg);
  ImageMeta m;
  String err;
  bool ok = false;
  activityLed(true);
  programmingLed(true);
  if (!store::load(id, m)) {
    err = "image not found";
  } else if (m.type == "esp") {
    EspLoader loader;
    ok = loader.program(m, update, err);
    Serial1.updateBaudRate(115200);
    replay::unlockUart();
  } else {
    ok = avr->replay(m, update, err);
    replay::unlockIsp();
  }
  activityLed(false);
  programmingLed(false);
  ledResult(ok);
  if (!ok && VTARGET_ENABLED && !vtargetPowered()) err += " (target power reads " + String(vtargetMillivolts() / 1000.0f, 2) + " V: is the target powered?)";
  finish(ok, ok ? "programmed and verified in " + String((millis() - job.startedMs) / 1000.0f, 1) + " s" : err);
  vTaskDelete(nullptr);
}
}  // namespace

namespace replay {

void begin(AvrIsp* isp) {
  avr = isp;
  jobLock = xSemaphoreCreateMutex();
}

bool lockUart() { return tryLock(uartLocked); }
void unlockUart() {
  portENTER_CRITICAL(&mux);
  uartLocked = false;
  uartByTerm = false;
  termYield = false;
  portEXIT_CRITICAL(&mux);
}

bool lockUartTerm() {
  bool ok = false;
  portENTER_CRITICAL(&mux);
  if (!uartLocked) {
    uartLocked = true;
    uartByTerm = true;
    termYield = false;
    ok = true;
  }
  portEXIT_CRITICAL(&mux);
  return ok;
}

bool termOwnsUart() { return uartByTerm; }
bool termShouldYield() { return termYield; }

bool lockUartTakeover() {
  if (lockUart()) return true;
  if (!uartByTerm) return false;  // held by esptool or a replay: no takeover
  termYield = true;
  for (uint32_t t0 = millis(); millis() - t0 < 1500;) {
    delay(10);
    if (lockUart()) return true;
  }
  return false;
}
bool lockIsp() { return tryLock(ispLocked); }
void unlockIsp() { unlock(ispLocked); }

JobInfo jobInfo() {
  xSemaphoreTake(jobLock, portMAX_DELAY);
  JobInfo j{job.state, job.id, job.name, job.msg, job.pct,
            job.state == "running" ? millis() - job.startedMs : job.elapsedMs, job.endedAtMs};
  xSemaphoreGive(jobLock);
  return j;
}

bool busy() {
  xSemaphoreTake(jobLock, portMAX_DELAY);
  bool b = job.state == "running";
  xSemaphoreGive(jobLock);
  return b;
}

bool start(uint32_t id, String& err) {
  ImageMeta m;
  if (!store::load(id, m)) {
    err = "image not found";
    return false;
  }
  if (busy()) {
    err = "another replay is running";
    return false;
  }
  if (m.type == "pic") {
    err = "PIC / dsPIC programming is not available yet (image stored for later)";
    return false;
  }
  bool isEsp = m.type == "esp";
  if (!(isEsp ? lockUartTakeover() : lockIsp())) {
    err = isEsp ? "the UART bridge is in use (esptool session open)" : "the AVR ISP is in use (avrdude session open)";
    return false;
  }
  xSemaphoreTake(jobLock, portMAX_DELAY);
  job = Job();
  job.state = "running";
  job.id = id;
  job.name = m.name;
  job.type = m.type;
  job.msg = "Starting...";
  job.startedMs = millis();
  xSemaphoreGive(jobLock);
  consoleNotify("Replay #%lu started: %s", (unsigned long)id, m.name.c_str());
  if (xTaskCreatePinnedToCore(jobTask, "replay", 8192, reinterpret_cast<void*>(uintptr_t(id)), 2, nullptr, 1) !=
      pdPASS) {
    if (isEsp) unlockUart();
    else unlockIsp();
    finish(false, "could not start job");
    err = "could not start job";
    return false;
  }
  return true;
}

String statusJson() {
  JsonDocument doc;
  xSemaphoreTake(jobLock, portMAX_DELAY);
  doc["state"] = job.state;
  doc["id"] = job.id;
  doc["name"] = job.name;
  doc["type"] = job.type;
  doc["msg"] = job.msg;
  doc["pct"] = job.pct;
  doc["elapsed"] = (job.state == "running" ? millis() - job.startedMs : job.elapsedMs) / 1000.0f;
  xSemaphoreGive(jobLock);
  String s;
  serializeJson(doc, s);
  return s;
}

}  // namespace replay
