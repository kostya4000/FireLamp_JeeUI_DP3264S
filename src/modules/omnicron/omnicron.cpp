/*
    This file is a part of FireLamp_JeeUI project
    https://github.com/vortigont/FireLamp_JeeUI

    Copyright © 2023-2024 Emil Muratov (vortigont)

    FireLamp_JeeUI is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    FireLamp_JeeUI is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with FireLamp_JeeUI.  If not, see <https://www.gnu.org/licenses/>.

  (Этот файл — часть FireLamp_JeeUI.

   FireLamp_JeeUI - свободная программа: вы можете перераспространять ее и/или
   изменять ее на условиях Стандартной общественной лицензии GNU в том виде,
   в каком она была опубликована Фондом свободного программного обеспечения;
   либо версии 3 лицензии, либо (по вашему выбору) любой более поздней
   версии.

   FireLamp_JeeUI распространяется в надежде, что она будет полезной,
   но БЕЗО ВСЯКИХ ГАРАНТИЙ; даже без неявной гарантии ТОВАРНОГО ВИДА
   или ПРИГОДНОСТИ ДЛЯ ОПРЕДЕЛЕННЫХ ЦЕЛЕЙ. Подробнее см. в Стандартной
   общественной лицензии GNU.

   Вы должны были получить копию Стандартной общественной лицензии GNU
   вместе с этой программой. Если это не так, см.
   <https://www.gnu.org/licenses/>.)
*/

#include "omnicron.hpp"
#include "embuifs.hpp"
#include "char_const.h"
#include "evtloop.h"
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include "EmbUI.h"
#include "log.h"

// EmbUI handlers
static constexpr const char* A_get_mod_omnicron_task = "get_mod_omnicron_task";
static constexpr const char* A_set_mod_omnicron_task = "set_mod_omnicron_task";
static constexpr const char* A_set_mod_omnicron_task_rm = "set_mod_omnicron_task_rm";
static constexpr const char* T_mod_omnicron_bottom = "lampui.sections.mod_omnicron.bottom";
static constexpr const char* T_mod_omnicron_task = "lampui.pages.module.omnicron_task";

OmniCron::OmniCron() : GenericModule(T_omnicron, false){
  ESP_ERROR_CHECK(
    esp_event_handler_instance_register_with(
      evt::get_hndlr(),
      LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID,
      [](void* self, esp_event_base_t base, int32_t id, void* data){ static_cast<OmniCron*>(self)->_lmpChEventHandler(base, id, data); },
      this, &_hdlr_lmp_change_evt)
  );


  // catch state events to track device power state   
  esp_event_handler_instance_register_with(
    evt::get_hndlr(),
    LAMP_STATE_EVENTS, ESP_EVENT_ANY_ID,
    [](void* self, esp_event_base_t base, int32_t id, void* data){ static_cast<OmniCron*>(self)->_lmpChEventHandler(base, id, data); },
    this, &_hdlr_lmp_state_evt);


  // add EmbUI's handler to get Cron's task config
  embui.action.add(A_get_mod_omnicron_task, [this](Interface *interf, JsonVariantConst data, const char* action){ _task_get(interf, data, action); } );
  embui.action.add(A_set_mod_omnicron_task, [this](Interface *interf, JsonVariantConst data, const char* action){ _task_set(interf, data, action); } );
  embui.action.add(A_set_mod_omnicron_task_rm, [this](Interface *interf, JsonVariantConst data, const char* action){ _task_remove(interf, data, action); } );

  // send an event to discover current device's power state - our tasks depend on it
  EVT_POST(LAMP_GET_EVENTS, e2int(evt::lamp_t::pwr));
}

OmniCron::~OmniCron(){
  if (_hdlr_lmp_change_evt){
    esp_event_handler_instance_unregister_with(evt::get_hndlr(), LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID, _hdlr_lmp_change_evt);
    _hdlr_lmp_change_evt = nullptr;
  }
  if (_hdlr_lmp_state_evt){
    esp_event_handler_instance_unregister_with(evt::get_hndlr(), LAMP_STATE_EVENTS, ESP_EVENT_ANY_ID, _hdlr_lmp_state_evt);
    _hdlr_lmp_state_evt = nullptr;
  }

  embui.action.remove(A_get_mod_omnicron_task);
  embui.action.remove(A_set_mod_omnicron_task);
  embui.action.remove(A_set_mod_omnicron_task_rm);
}


void OmniCron::start(){
  _cronos.start();
}

void OmniCron::stop(){
  _cronos.stop();
}

void OmniCron::load_cfg(JsonVariantConst cfg){
  // Crontab tasks
  JsonArrayConst tabs = cfg[T_event];

  {
    std::lock_guard<std::mutex> lock(_omtx);
    _tasks.clear();
    _actions.clear();
  }
  _cronos.clear();

  LOGI(T_crontab, printf, "Loading %u crontab rules\n", tabs.size());

  for (JsonVariantConst e : tabs){
    int act = e[T_active] | 0;
    if (act < 0 || act > (int)omni_task_t::active_t::pwron) act = 0;
    omni_task_t t(
        static_cast<omni_task_t::active_t>(act),
        0,
        e[T_descr] | "",
        e[T_crontab] | "",
        e[T_cmd] | ""
    );

    if (t.active != omni_task_t::active_t::disabled){
      LOGV(T_crontab, printf, "add task:%u, tab:%s\n", t.tid, t.descr.data());
      t.tid = _cronos.addCallback(t.crontab.c_str(), [this](cronos_tid id, void* arg){ _cron_callback(id, arg); });
      _parse_actions(t.tid, t.cmd.c_str());
    }
    // keep disabled tasks too, so the WebUI list and saved config preserve them
    std::lock_guard<std::mutex> lock(_omtx);
    _tasks.emplace_back(std::move(t));
  }
}

void OmniCron::_cron_callback(cronos_tid id, void* arg){
  // this callback is called in cronos's xTimer thread
  LOGD(T_crontab, printf, "exec task:%u\n", id);

  bool check_pwr = false;
  {
    std::lock_guard<std::mutex> lock(_omtx);
    for (auto& i : _tasks){
      if (i.tid == id && i.active == omni_task_t::active_t::pwron){
        check_pwr = true;
        break;
      }
    }
  }

  if (check_pwr){
    /*
      need to find out exact device power state here and now; the power event
      could have been missed or not sent, so wait briefly for the reply.
    */
    size_t cnt{10}; // how many timer cycles we could wait
    _await_pwr_event = true;
    EVT_POST(LAMP_GET_EVENTS, e2int(evt::lamp_t::pwr));
    while (_await_pwr_event && --cnt){
      vTaskDelay(1);
    }
    if (!_device_pwr){
      LOGD(T_crontab, printf, "won't exec task:%u when device is off\n", id);
      return;
    }
  }

  // Copy matching actions under the lock, post them outside it.
  std::vector<omni_cmd_t> cmds;
  {
    std::lock_guard<std::mutex> lock(_omtx);
    for (const auto& i : _actions)
      if (i.id == id) cmds.push_back(i);
  }
  for (auto& i : cmds){
    LOGV(T_crontab, printf, "cmd:%d, arg:%d\n", i.cmd, i.param);
    EVT_POST_DATA(LAMP_SET_EVENTS, i.cmd, &i.param, sizeof(i.param));
  }
}

namespace {
struct OmniAlias { const char* name; int32_t cmd; };

int32_t omniCmdByName(const char* name, size_t len){
  static const OmniAlias map[] = {
    {"clock", (int32_t)evt::lamp_t::modClk},
    {"clk", (int32_t)evt::lamp_t::modClk},
    {"clk_preset", (int32_t)evt::lamp_t::modClkPreset},
    {"txtscroll", (int32_t)evt::lamp_t::modTxtScroller},
    {"txtscroll_preset", (int32_t)evt::lamp_t::modTxtScrollerPreset},
    {"weatherclock", (int32_t)evt::lamp_t::modWeatherClock},
    {"forecast", (int32_t)evt::lamp_t::modWeatherClock},
    {"calendar", (int32_t)evt::lamp_t::modCalendar},
    {"calendar_mode", (int32_t)evt::lamp_t::modCalendarMode},
    {"flipclock", (int32_t)evt::lamp_t::modFlipClock},
    {"tetrisclock", (int32_t)evt::lamp_t::modTetrisClock},
    {"pixelclock", (int32_t)evt::lamp_t::modPixelClock},
    {"mqttsensors", (int32_t)evt::lamp_t::modMqttSensors},
    {"nowplaying", (int32_t)evt::lamp_t::modNowPlaying},
    {"equalizer", (int32_t)evt::lamp_t::modEqualizer},
    {"weather", (int32_t)evt::lamp_t::modWeather},
    {"sensors", (int32_t)evt::lamp_t::modSensors},
    {"narodmon", (int32_t)evt::lamp_t::modNarodmon},
    {"alrmclock", (int32_t)evt::lamp_t::modAlarmClock},
  };
  for (const auto& a : map)
    if (strlen(a.name) == len && strncmp(a.name, name, len) == 0)
      return a.cmd;
  return -1;
}
} // namespace

void OmniCron::_parse_actions(cronos_tid id, const char* expr){
  // Accepts old numeric form "30=42, 11=100" and symbolic form
  // "show=weatherclock" / "calendar_mode=1,show=lunar" / "show=calendar".
  std::lock_guard<std::mutex> lock(_omtx);
  const char* p = expr;
  while (p && *p){
    while (*p==' ' || *p=='\t' || *p==',' || *p==';' || *p=='\r' || *p=='\n') ++p;
    if (!*p) break;

    char lhs[32], rhs[32];
    size_t n = 0;
    while (*p && *p!='=' && *p!=',' && *p!=';' && *p!=' ' && *p!='\t' && *p!='\r' && *p!='\n'){
      if (n + 1 < sizeof(lhs)) lhs[n++] = *p;
      ++p;
    }
    lhs[n] = 0;
    while (*p==' ' || *p=='\t') ++p;
    if (*p != '='){
      while (*p && *p!=',' && *p!=';' && *p!='\r' && *p!='\n') ++p;
      continue;
    }
    ++p;
    while (*p==' ' || *p=='\t') ++p;
    size_t m = 0;
    while (*p && *p!=',' && *p!=';' && *p!=' ' && *p!='\t' && *p!='\r' && *p!='\n'){
      if (m + 1 < sizeof(rhs)) rhs[m++] = *p;
      ++p;
    }
    rhs[m] = 0;

    char* end = nullptr;
    long num = strtol(lhs, &end, 10);
    bool lhs_numeric = (end != lhs && *end == 0);

    if (lhs_numeric){
      int32_t cmd = (int32_t)num;
      int32_t param = (int32_t)strtol(rhs, nullptr, 10);
      LOGV(T_crontab, printf, "add id:%u cmd:%d\n", id, cmd);
      _actions.emplace_back(id, cmd, param);
      continue;
    }

    if (strcmp(lhs, "show") == 0){
      if (strcmp(rhs, "lunar") == 0){
        _actions.emplace_back(id, (int32_t)evt::lamp_t::modCalendarMode, 1);
        _actions.emplace_back(id, (int32_t)evt::lamp_t::modCalendar, 2);
        continue;
      }
      if (strcmp(rhs, "calendar") == 0){
        _actions.emplace_back(id, (int32_t)evt::lamp_t::modCalendarMode, 0);
        _actions.emplace_back(id, (int32_t)evt::lamp_t::modCalendar, 2);
        continue;
      }
      int32_t cmd = omniCmdByName(rhs, strlen(rhs));
      if (cmd >= 0){
        LOGV(T_crontab, printf, "add id:%u cmd:%d (solo)\n", id, cmd);
        _actions.emplace_back(id, cmd, 2);
      }
      continue;
    }

    int32_t cmd = omniCmdByName(lhs, strlen(lhs));
    if (cmd >= 0){
      int32_t param = (int32_t)strtol(rhs, nullptr, 10);
      LOGV(T_crontab, printf, "add id:%u cmd:%d param:%d\n", id, cmd, param);
      _actions.emplace_back(id, cmd, param);
    }
  }
}

void OmniCron::_purge_actions(cronos_tid id){
  std::lock_guard<std::mutex> lock(_omtx);
  auto i = _actions.begin();
  for ( ; i != _actions.end();){
    if (i->id == id)
      i = _actions.erase(i);
    else
      ++i;
  }
}

void OmniCron::generate_cfg(JsonVariant cfg) const {
  std::lock_guard<std::mutex> lock(_omtx);
  JsonArray arr = cfg[T_event].to<JsonArray>();
  LOGV(T_crontab, printf, "serializing %u tasks\n", _tasks.size());
  for (const auto& i : _tasks){
    JsonObject item = arr.add<JsonObject>();
    item[T_active] = static_cast<unsigned>(i.active);
    item[T_descr] = i.descr;
    item[T_crontab] = i.crontab;
    item[T_cmd] = i.cmd;
  }
}

void OmniCron::mkEmbUIpage(Interface *interf, JsonVariantConst data, const char* action){
  String key(T_ui_pages_module_prefix);
  key += label;
  // load Module's structure from a EmbUI's UI data
  interf->json_frame_interface();
  interf->json_section_uidata();
  interf->uidata_pick( key.c_str() );

  // prepare an object with cron rules, loaded via js from WebUI
  interf->json_frame_jscall("omnicron_tasks_load");
    JsonDocument doc;
    generate_cfg(doc.to<JsonObject>());
    interf->json_object_add(doc);

  // 'new' and 'exit' buttons
  interf->json_frame_interface();
  interf->json_section_uidata();
  interf->uidata_pick( T_mod_omnicron_bottom );
  interf->json_frame_flush();
}

void OmniCron::_task_get(Interface *interf, JsonVariantConst data, const char* action){
  int idx = data;
  LOGD(T_crontab, printf, "Get crontab task:%d\n", idx);

  // first, build a page with task's setup
  interf->json_frame_interface();
  interf->json_section_uidata();
  interf->uidata_pick( T_mod_omnicron_task );
  interf->json_frame_flush();

  omni_task_t t;
  {
    std::lock_guard<std::mutex> lock(_omtx);
    if (idx < 0 || idx >= (int)_tasks.size())
      return;
    t = _tasks.at(idx);
  }

  interf->json_frame_value();
  interf->value(T_active, static_cast<unsigned>(t.active));
  interf->value(T_descr, t.descr);
  interf->value(T_crontab, t.crontab);
  interf->value(T_idx, idx);
  interf->value(T_cmd, t.cmd);
  interf->json_frame_flush();
}

void OmniCron::_task_set(Interface *interf, JsonVariantConst data, const char* action){
  int idx = data[T_idx];
  {
    std::lock_guard<std::mutex> lock(_omtx);
    if (idx < -1 || idx >= static_cast<int>(_tasks.size())){
      LOGV(T_crontab, printf, "Wrong task idx:%d\n", idx);
      return;
    }
  }
  LOGD(T_crontab, printf, "Set task with idx:%d\n", idx);

  int act = data[T_active].as<unsigned>();
  if (act < 0 || act > (int)omni_task_t::active_t::pwron) act = 0;
  const auto new_state = static_cast<omni_task_t::active_t>(act);
  const char* descr = data[T_descr] | "";
  const char* crontab = data[T_crontab] | "";
  const char* cmd = data[T_cmd] | "";

  if (idx == -1){
    // this is a NEW rule
    omni_task_t t(new_state, 0, descr, crontab, cmd);
    if (new_state != omni_task_t::active_t::disabled){
      t.tid = _cronos.addCallback(crontab, [this](cronos_tid id, void* arg){ _cron_callback(id, arg); });
      _parse_actions(t.tid, cmd);
    }
    std::lock_guard<std::mutex> lock(_omtx);
    _tasks.emplace_back(std::move(t));
  } else {
    omni_task_t::active_t old_state;
    cronos_tid old_tid;
    cronos_tid use_tid = 0;
    {
      std::lock_guard<std::mutex> lock(_omtx);
      omni_task_t& t = _tasks.at(idx);
      old_state = t.active;
      old_tid = t.tid;
      t.descr = descr;
      t.crontab = crontab;
      t.cmd = cmd;
      t.active = new_state;
      if (new_state == omni_task_t::active_t::disabled)
        t.tid = 0;
    }

    _purge_actions(old_tid);

    if (new_state == omni_task_t::active_t::disabled){
      if (old_state != omni_task_t::active_t::disabled && old_tid)
        _cronos.removeTask(old_tid);
    } else {
      if (old_state == omni_task_t::active_t::disabled || !old_tid){
        use_tid = _cronos.addCallback(crontab, [this](cronos_tid id, void* arg){ _cron_callback(id, arg); });
        std::lock_guard<std::mutex> lock(_omtx);
        _tasks.at(idx).tid = use_tid;
      } else {
        use_tid = old_tid;
        _cronos.setExpr(use_tid, crontab);
      }
      _parse_actions(use_tid, cmd);
    }
  }

  _cronos.reload();

  // load OmniCron's tasks list page
  mkEmbUIpage(interf, {}, NULL);

  // save tasks to file
  save();
}

void OmniCron::_task_remove(Interface *interf, JsonVariantConst data, const char* action){
  int idx = data.as<int>();
  cronos_tid tid = 0;
  {
    std::lock_guard<std::mutex> lock(_omtx);
    if (idx < 0 || idx >= (int)_tasks.size())
      return;
    tid = _tasks.at(idx).tid;
    _tasks.erase(_tasks.begin() + idx);
    _actions.erase(std::remove_if(_actions.begin(), _actions.end(),
                                  [tid](const omni_cmd_t& c){ return c.id == tid; }),
                   _actions.end());
  }

  if (tid)
    _cronos.removeTask(tid);
  _cronos.reload();

  // load OmniCron's tasks list page
  mkEmbUIpage(interf, {}, NULL);
  save();
}

void OmniCron::_lmpChEventHandler(esp_event_base_t base, int32_t id, void* data){
  switch (static_cast<evt::lamp_t>(id)){
    // Power control
    case evt::lamp_t::pwron :
      _device_pwr = true;
      _await_pwr_event = false;
      break;
    case evt::lamp_t::pwroff :
      _device_pwr = false;
      _await_pwr_event = false;
      break;
    default:;
  }
}
