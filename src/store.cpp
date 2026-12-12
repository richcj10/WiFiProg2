#include "store.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <time.h>

#include <algorithm>

namespace {
constexpr const char* ROOT = "/img";
constexpr size_t RESERVE = 24 * 1024;  // keep headroom for metadata and filesystem overhead

SemaphoreHandle_t lock;

struct Guard {
  Guard() { xSemaphoreTakeRecursive(lock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGiveRecursive(lock); }
};

void removeDir(const String& path) {
  File d = LittleFS.open(path);
  if (!d) return;
  if (!d.isDirectory()) {
    d.close();
    LittleFS.remove(path);
    return;
  }
  std::vector<String> files;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    files.push_back(path + "/" + f.name());
    f.close();
  }
  d.close();
  for (auto& f : files) LittleFS.remove(f);
  LittleFS.rmdir(path);
}

uint32_t dirBytes(const String& path) {
  uint32_t total = 0;
  File d = LittleFS.open(path);
  if (!d || !d.isDirectory()) return 0;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    total += f.size();
    f.close();
  }
  return total;
}

bool parseMeta(File& f, ImageMeta& m) {
  JsonDocument doc;
  if (deserializeJson(doc, f)) return false;
  m.id = doc["id"] | 0;
  m.name = doc["name"] | "";
  m.type = doc["type"] | "";
  m.source = doc["source"] | "";
  m.created = doc["created"] | 0;
  m.pinned = doc["pinned"] | false;
  m.bytes = doc["bytes"] | 0;
  m.chip = doc["chip"] | "";
  m.chipId = doc["chipId"] | -1;
  m.magic = doc["magic"] | 0;
  m.segs.clear();
  for (JsonObject s : doc["segs"].as<JsonArray>()) {
    EspSegment e;
    e.offset = s["offset"] | 0;
    e.size = s["size"] | 0;
    e.stored = s["stored"] | 0;
    e.compressed = s["compressed"] | false;
    e.md5 = s["md5"] | "";
    e.md5Len = s["md5Len"] | 0;
    m.segs.push_back(e);
  }
  m.signature = doc["signature"] | "";
  m.pagesize = doc["pagesize"] | 0;
  m.flashBytes = doc["flashBytes"] | 0;
  m.erase = doc["erase"] | true;
  m.lfuse = doc["lfuse"] | -1;
  m.hfuse = doc["hfuse"] | -1;
  m.efuse = doc["efuse"] | -1;
  m.lock = doc["lock"] | -1;
  return m.id != 0;
}

void fillJson(const ImageMeta& m, JsonDocument& doc) {
  doc["id"] = m.id;
  doc["name"] = m.name;
  doc["type"] = m.type;
  doc["source"] = m.source;
  doc["created"] = m.created;
  doc["pinned"] = m.pinned;
  doc["bytes"] = m.bytes;
  if (m.type == "esp") {
    doc["chip"] = m.chip;
    doc["chipId"] = m.chipId;
    doc["magic"] = m.magic;
    JsonArray a = doc["segs"].to<JsonArray>();
    for (auto& e : m.segs) {
      JsonObject s = a.add<JsonObject>();
      s["offset"] = e.offset;
      s["size"] = e.size;
      s["stored"] = e.stored;
      s["compressed"] = e.compressed;
      s["md5"] = e.md5;
      s["md5Len"] = e.md5Len;
    }
  } else {
    doc["signature"] = m.signature;
    doc["pagesize"] = m.pagesize;
    doc["flashBytes"] = m.flashBytes;
    doc["erase"] = m.erase;
    doc["lfuse"] = m.lfuse;
    doc["hfuse"] = m.hfuse;
    doc["efuse"] = m.efuse;
    doc["lock"] = m.lock;
  }
}

std::vector<uint32_t> ids() {
  std::vector<uint32_t> out;
  File d = LittleFS.open(ROOT);
  if (!d || !d.isDirectory()) return out;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (f.isDirectory()) {
      uint32_t id = strtoul(f.name(), nullptr, 10);
      if (id) out.push_back(id);
    }
    f.close();
  }
  std::sort(out.begin(), out.end());
  return out;
}
}  // namespace

namespace store {

bool begin() {
  lock = xSemaphoreCreateRecursiveMutex();
  if (!LittleFS.begin(true)) return false;  // formats on first use
  if (!LittleFS.exists(ROOT)) LittleFS.mkdir(ROOT);
  // Drop leftovers from recordings interrupted by a power loss.
  clearTmp("esp");
  clearTmp("avr");
  clearTmp("upload");
  return true;
}

String dir(uint32_t id) { return String(ROOT) + "/" + String(id); }
String segPath(const String& d, size_t n) { return d + "/s" + String(n) + ".bin"; }
String tmpDir(const char* name) { return String(ROOT) + "/tmp-" + name; }

void clearTmp(const char* name) {
  Guard g;
  removeDir(tmpDir(name));
}

std::vector<ImageMeta> list() {
  Guard g;
  std::vector<ImageMeta> out;
  auto all = ids();
  for (auto it = all.rbegin(); it != all.rend(); ++it) {
    ImageMeta m;
    if (load(*it, m)) out.push_back(m);
  }
  return out;
}

bool load(uint32_t id, ImageMeta& m) {
  Guard g;
  File f = LittleFS.open(dir(id) + "/meta.json", "r");
  if (!f) return false;
  bool ok = parseMeta(f, m);
  f.close();
  return ok;
}

bool saveMeta(const ImageMeta& m) {
  Guard g;
  JsonDocument doc;
  fillJson(m, doc);
  String tmp = dir(m.id) + "/meta.tmp";
  File f = LittleFS.open(tmp, "w");
  if (!f) return false;
  bool ok = serializeJson(doc, f) > 0;
  f.close();
  if (!ok) return false;
  String path = dir(m.id) + "/meta.json";
  LittleFS.remove(path);
  return LittleFS.rename(tmp, path);
}

bool remove(uint32_t id) {
  Guard g;
  String d = dir(id);
  if (!LittleFS.exists(d)) return false;
  removeDir(d);
  return true;
}

uint32_t commitTmp(const char* name, ImageMeta& m) {
  Guard g;
  auto all = ids();
  m.id = all.empty() ? 1 : all.back() + 1;
  String from = tmpDir(name);
  String to = dir(m.id);
  if (!LittleFS.rename(from, to)) {
    removeDir(from);
    return 0;
  }
  m.bytes = dirBytes(to);
  if (!m.created) m.created = now();
  if (!saveMeta(m)) {
    removeDir(to);
    return 0;
  }
  return m.id;
}

bool ensureSpace(size_t bytes) {
  Guard g;
  while (freeBytes() < bytes + RESERVE) {
    bool evicted = false;
    for (uint32_t id : ids()) {  // oldest first
      ImageMeta m;
      if (load(id, m) && m.pinned) continue;
      removeDir(dir(id));
      evicted = true;
      break;
    }
    if (!evicted) return false;
  }
  return true;
}

size_t freeBytes() {
  size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
  return used >= total ? 0 : total - used;
}

size_t totalBytes() { return LittleFS.totalBytes(); }

uint32_t now() {
  time_t t = time(nullptr);
  return t > 1700000000 ? static_cast<uint32_t>(t) : 0;
}

String toJson(const ImageMeta& m) {
  JsonDocument doc;
  fillJson(m, doc);
  String s;
  serializeJson(doc, s);
  return s;
}

}  // namespace store
