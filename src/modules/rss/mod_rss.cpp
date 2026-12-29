#include "mod_rss.hpp"

#include <WiFi.h>
#include <HTTPClient.h>
#include <string.h>
#include <stdlib.h>

#include "components.hpp"
#include "modules/mod_textq.hpp"

static constexpr uint32_t RSS_MSG_ID = 0x52535301;

static void rssParse(const char* xml, std::string& out){
  const char* end = xml + strlen(xml);
  const char* p = xml;
  while (out.size() < 280){
    const char* it = strstr(p, "<item");
    if (!it) break;
    const char* ie = strstr(it, "</item>");
    if (!ie) ie = end;
    const char* ts = strstr(it, "<title");
    if (ts && ts < ie){
      const char* gt = (const char*)memchr(ts, '>', ie - ts);
      const char* te = gt ? strstr(gt, "</title>") : nullptr;
      if (gt && te && te < ie){
        const char *a = gt + 1, *b = te;
        while (a < b && (unsigned char)*a <= ' ') ++a;
        while (b > a && (unsigned char)b[-1] <= ' ') --b;
        if (*a == '<'){
          a += 9;
          if (b > a && b[-1] == '>') b -= 3;
        }
        if (b > a){
          if (!out.empty()) out += " | ";
          for (const char* q = a; q < b && out.size() < 280; )
            out += (*q < ' ') ? ' ' : *q++;
        }
      }
    }
    if (ie == end) break;
    p = ie + 7;
  }
}

ModRSSSource::ModRSSSource() : GenericModule(T_rss, false){
  set(TASK_SECOND, TASK_FOREVER, [this](){ _tick(); });
  ts.addTask(*this);
}

ModRSSSource::~ModRSSSource(){
  ts.deleteTask(*this);
}

void ModRSSSource::start(){
  _next_ms = 0;
  enable();
  forceNextIteration();
}

void ModRSSSource::stop(){
  disable();
}

void ModRSSSource::load_cfg(JsonVariantConst cfg){
  std::lock_guard<std::mutex> lock(mtx);
  _urls[0] = cfg["url1"] | "";
  _urls[1] = cfg["url2"] | "";
  _urls[2] = cfg["url3"] | "";
  int v = cfg[T_refresh] | (int)_refresh_min;
  _refresh_min = (uint16_t)(v < 1 ? 1 : (v > 1440 ? 1440 : v));
}

void ModRSSSource::generate_cfg(JsonVariant cfg) const {
  cfg.clear();
  cfg["url1"] = _urls[0];
  cfg["url2"] = _urls[1];
  cfg["url3"] = _urls[2];
  cfg[T_refresh] = _refresh_min;
}

void ModRSSSource::_tick(){
  if (!WiFi.isConnected()) return;
  std::lock_guard<std::mutex> lock(mtx);
  if (_busy || (int32_t)(millis() - _next_ms) < 0) return;
  _target = static_cast<ModTextDisplay*>(zookeeper.getModulePtr(T_txtscroll));
  if (!_target){
    _next_ms = millis() + 30000UL;
    return;
  }
  _busy = true;
  if (xTaskCreatePinnedToCore(_fetchTaskEntry, "rssfetch", 16384, this, 1, nullptr, 0) != pdPASS){
    _busy = false;
    _next_ms = millis() + 30000UL;
    return;
  }
  _next_ms = millis() + (uint32_t)_refresh_min * 60000UL;
}

void ModRSSSource::_fetchTaskEntry(void* arg){
  static_cast<ModRSSSource*>(arg)->_fetchTask();
}

void ModRSSSource::_fetchTask(){
  String urls[3];
  ModTextDisplay* target;
  {
    std::lock_guard<std::mutex> lock(mtx);
    for (int i = 0; i < 3; ++i) urls[i] = _urls[i];
    target = _target;
  }
  std::string out;
  for (int i = 0; i < 3; ++i)
    if (urls[i].length()) _fetchFeed(urls[i], out);
  if (target && !out.empty()){
    TextMessage msg(std::move(out), -1, 0, 0, RSS_MSG_ID);
    target->updateMSG(std::move(msg), 0, true);
  }
  {
    std::lock_guard<std::mutex> lock(mtx);
    _busy = false;
  }
  vTaskDelete(nullptr);
}

void ModRSSSource::_fetchFeed(const String& url, std::string& out){
  HTTPClient http;
  http.setTimeout(7000);
  if (!http.begin(url)) return;
  if (http.GET() != HTTP_CODE_OK){
    http.end();
    return;
  }
  int total = http.getSize();
  int want = (total > 0 && total < 16384) ? total : 16384;
  char* xml = (char*)malloc(want + 1);
  if (!xml){ http.end(); return; }
  NetworkClient* stream = http.getStreamPtr();
  int len = 0;
  uint32_t t0 = millis();
  while (len < want && millis() - t0 < 9000){
    int avail = stream ? stream->available() : 0;
    if (avail > 0){
      int chunk = want - len;
      if (chunk > 512) chunk = 512;
      if (avail < chunk) chunk = avail;
      int n = stream->readBytes((uint8_t*)xml + len, chunk);
      if (n <= 0) break;
      len += n;
    } else if (!stream || !stream->connected()){
      break;
    } else {
      vTaskDelay(1);
    }
  }
  http.end();
  xml[len] = 0;
  rssParse(xml, out);
  free(xml);
}
