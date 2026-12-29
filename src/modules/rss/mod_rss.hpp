#pragma once

#include "modules/mod_manager.hpp"
#include <string>

class ModTextDisplay;

// RSS/Atom news feed module: up to 3 feed URLs are fetched periodically in a
// background task and their latest headlines are sent to the scrolling text
// overlay (TxtScroll).
class ModRSSSource : public GenericModule, public Task {
  String _urls[3];
  uint16_t _refresh_min{15};
  uint32_t _next_ms{0};
  volatile bool _busy{false};
  ModTextDisplay* _target{nullptr};

  void _tick();
  void _fetchTask();
  static void _fetchTaskEntry(void* arg);
  static void _fetchFeed(const String& url, std::string& out);

protected:
  void generate_cfg(JsonVariant cfg) const override;
  void load_cfg(JsonVariantConst cfg) override;

public:
  ModRSSSource();
  ~ModRSSSource() override;
  void start() override;
  void stop() override;
};
