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

#include "mod_textq.hpp"
#include "fonts.h"
#include "display_frame_clock.hpp"
#include <esp_timer.h>
#include "EmbUI.h"
#include "log.h"

#define DEF_BITMAP_WIDTH        64
#define DEF_BITMAP_HEIGHT       8
#define DEF_OVERLAY_ALPHA       32
#define DEF_BITMAP_YOFFSET      20
#define DEF_MAX_MGS_Q_LEN       25    // max messages in the queue


static constexpr const char* A_set_mod_txtscroll_generic = "set_mod_txtscroll_generic";
static constexpr const char* A_get_mod_txtscroll_scroll_edit  = "get_mod_txtscroll_scroll_edit";
static constexpr const char* A_set_mod_txtscroll_scroll_rm = "set_mod_txtscroll_scroll_rm";
static constexpr const char* A_set_mod_txtscroll_streamcfg = "set_mod_txtscroll_streamcfg";
static constexpr const char* A_set_mod_txtscroll_send = "set_mod_txtscroll_send";
static constexpr const char* A_set_mod_txtscroll_profile_apply = "set_mod_txtscroll_profile_apply";
static constexpr const char* A_set_mod_txtscroll_profile_save = "set_mod_txtscroll_profile_save";


static volatile bool s_textq_suppressed = false;

void textqSetSuppressed(bool suppress){
  s_textq_suppressed = suppress;
}

// *** Running Text overlay 

TextQRenderer::TextQRenderer(){
  render_cb.id = (size_t)(this);
  render_cb.callback = [&](LedFB_GFX *gfx){ render(gfx); };
}

void TextQRenderer::clear(){
  msg_pool.clear();
  load_next = true;
}

void TextQRenderer::load_cfg(JsonVariantConst cfg){
  //LOGV(T_txtscroll, println, "Configure text scroller");
  //serializeJsonPretty(cfg, Serial);
  bitmapcfg.w                = cfg[T_width]    | DEF_BITMAP_WIDTH;
  bitmapcfg.h                = cfg[T_height]   | DEF_BITMAP_HEIGHT;
  bitmapcfg.x                = cfg[T_x1pos];
  bitmapcfg.y                = cfg[T_y1pos]    | DEF_BITMAP_YOFFSET;
  bitmapcfg.font_index       = cfg[T_font1];
  bitmapcfg.baseline_shift_y = cfg[T_offset];
  bitmapcfg.color            = cfg[T_color1]   | DEFAULT_TEXT_COLOR;
  bitmapcfg.alpha_bg         = cfg[T_alpha_b]  | DEF_OVERLAY_ALPHA;

  // grab a lock on bitmap canvas
  std::lock_guard<std::mutex> lock(mtx);
  textmask = std::make_unique<Arduino_Canvas_Mono>(bitmapcfg.w, bitmapcfg.h, nullptr);
  textmask->begin();
  textmask->setUTF8Print(true);
  textmask->setTextWrap(false);
  textmask->setFont(fonts.at(bitmapcfg.font_index));
  //textmask->setTextBound();
  //textmask_clk->setRotation(2);
  
}

void TextQRenderer::start(){
  _active = true;
  load_next = true;
  display.attachOverlay( render_cb );
}

void TextQRenderer::stop(){
  // Detach the overlay FIRST: display.show() holds its overlay-stack mutex
  // while calling our callback, and that callback takes `mtx`.  Taking `mtx`
  // before detaching inverts the lock order and deadlocks (watchdog reboot).
  display.detachOverlay(render_cb.id);

  std::lock_guard<std::mutex> lock(mtx);
  _active = false;
  // if some message in progress now, push it back to the front of the queue
  if (current_msg)
    msg_pool.push_front(current_msg);
}

bool TextQRenderer::load_next_msg(){
  const uint32_t now = millis();
  for (auto i = msg_pool.begin(); i != msg_pool.end(); ++i){
    const int32_t interval = (*i)->interval;
    // interval 0 (or negative) = no pause: display strictly in queue order,
    // back-to-back.
    if (interval <= 0 || (now - (*i)->last_displayed) >= (uint32_t)interval * 1000u){
      // found a message that need to be displayed
      current_msg = *i;
      // remove message from queue
      msg_pool.erase(i);
      load_next = false;
      LOGD(T_txtscroll, printf, "id:%u display msg: %s\n", _id, current_msg->msg.c_str());
      return true;
    }
  }

  // have not found anything
  return false;
}

void TextQRenderer::load_msg(JsonArrayConst msg){
  for (auto m : msg){
    msg_pool.emplace_back( std::make_shared<TextMessage>(m[T_msg].as<const char*>(), m[T_cnt].as<int32_t>(), m[T_interval].as<int32_t>() | 0, m[T_duration].as<uint32_t>(), m[P_id]) );
  }
}

void TextQRenderer::enqueueMSG(TextMessage&& msg, bool prepend){
  if (!_active || msg_pool.size() > DEF_MAX_MGS_Q_LEN){
    LOGW(T_txtscroll, printf, "id:%u Q disabled or overflowed\n", _id);
    return;
  }

  LOGD(T_txtscroll, printf, "enqueueMSG qid:%u, id:%u, %s\n", _id, msg.id, msg.msg.c_str());
  if (prepend)
    msg_pool.emplace_front(std::make_shared<TextMessage>(std::move(msg)));
  else
    msg_pool.emplace_back(std::make_shared<TextMessage>(std::move(msg)));
}

void TextQRenderer::updateMSG(TextMessage&& msg, bool enqueue){
  if (!_active) return;

  for (auto &m : msg_pool){
    if (m->id == msg.id){
      LOGD(T_txtscroll, printf, "updateMSG qid:%u, id:%u, %s\n", _id, m->id, msg.msg.c_str());
      auto p = std::make_shared< TextMessage > (std::move(msg));
      m.swap(p);
      return;
    }
  }
  // The message may already be the active one. Permanent static overlays
  // (weather icon, duration < 0) must update immediately. Periodic sensor
  // messages (duration >= 0) must NOT jump the queue: enqueue/update the new
  // copy at the back so other queued messages are displayed too.
  if (current_msg && current_msg->id == msg.id){
    if (current_msg->duration < 0){
      msg_pool.emplace_front(std::make_shared<TextMessage>(std::move(msg)));
      load_next = true;
      return;
    }
    if (enqueue)
      enqueueMSG(std::move(msg));
    return;
  }
  // no messages found
  if (enqueue)
    enqueueMSG(std::move(msg));
}

void TextQRenderer::requeue_counter(){
  // decrement counter
  if (current_msg->cnt > 0)
    --current_msg->cnt;

  if (current_msg->cnt){
    // need to redisplay the message again later, enqueue it
    current_msg->last_displayed = millis();
    LOGV(T_txtscroll, printf, "requeue: %s\n", current_msg->msg.c_str());
    msg_pool.push_back(current_msg);
  }
  load_next = true;
}


// Text scroller
void TextQScroller::render(LedFB_GFX *gfx){
  if (s_textq_suppressed) return;
  // check if new message must be loaded and we have anything to display
  if (load_next && !load_next_msg()) return;

  // if canvas can't be locked, skip this run
  std::unique_lock<std::mutex> lock(mtx, std::defer_lock);
  if (!lock.try_lock())
    return;

  // Compute the position for the next panel refresh frame, not for the
  // (faster, ~50 Hz) effect callback.  This keeps scrolling aligned to the
  // panel cadence instead of aliasing into 40/60 ms steps.
  int64_t target_us = display_next_frame_time_us();
  if (target_us <= 0)
    target_us = esp_timer_get_time();
  if (target_us < _start_us) target_us = _start_us;

  int64_t elapsed_us = target_us - _start_us;

  // Use crisp integer pixel movement.  If the configured speed is close to
  // an integer number of pixels per panel frame (e.g. 20 px/s on a ~22.3 Hz
  // panel -> 1 px/frame), snap to that cadence: every frame advances evenly
  // and no frames are skipped, which removes the visible micro-stutter.
  int32_t shift = 0;
  bool snapped = false;
  int64_t period = display_frame_period_us();
  if (period > 1000 && _scrollrate > 0){
    int64_t ppf_milli = (int64_t)_scrollrate * period / 1000; // px/frame * 1000
    int32_t step = (int32_t)((ppf_milli + 500) / 1000);
    if (step >= 1){
      int64_t err = ppf_milli - (int64_t)step * 1000;
      if (err < 0) err = -err;
      if (err <= (int64_t)step * 200){   // within 20% of integer px/frame
        uint32_t frames = display_frame_counter() - _start_frame;
        shift = (int32_t)(frames * (uint32_t)step);
        snapped = true;
      }
    }
  }
  if (!snapped)
    shift = (int32_t)((elapsed_us * (int64_t)_scrollrate + 500000) / 1000000);

  int32_t new_offset = _start_offset - shift;

  // дошла ли строка до конца?
  if (new_offset < -1 * (int32_t)_txt_pixlen){
    // check how long text was scrolled from begining to end and if it satisfies required min duration (if any)
    if (current_msg->duration > 0 && (millis() - current_msg->last_displayed < current_msg->duration * 1000) ){
      // keep scrolling from the right side for the requested duration
      _start_offset = bitmapcfg.w;
      _start_us = target_us;
      _start_frame = display_frame_counter();
      new_offset = bitmapcfg.w;
    } else {
      // requeue or discard message
      requeue_counter();
      return;
    }
  }

  if (new_offset != _cur_offset){
    _cur_offset = new_offset;
    textmask->fillScreen(0);
    textmask->setCursor(_cur_offset, bitmapcfg.h - bitmapcfg.baseline_shift_y);
    textmask->print(current_msg->msg.data());
  }

  // draw overlay
  gfx->drawBitmap_bgfade(bitmapcfg.x, bitmapcfg.y, textmask->getFramebuffer(), bitmapcfg.w, bitmapcfg.h, bitmapcfg.color, bitmapcfg.alpha_bg );
}

bool TextQScroller::load_next_msg(){
  auto r = TextQRenderer::load_next_msg();
  if (r){
    // reset string position to the right side of the canvas
    _start_offset = bitmapcfg.w;
    _cur_offset = bitmapcfg.w + 1;   // force redraw of the new message
    // start scrolling at the next panel frame
    _start_us = display_next_frame_time_us();
    if (_start_us <= 0) _start_us = esp_timer_get_time();
    _start_frame = display_frame_counter();
    current_msg->last_displayed = millis();

    // find text string width
    int16_t px, py; uint16_t ph;
    textmask->getTextBounds(current_msg->msg.c_str(), 0, bitmapcfg.h, &px, &py, &_txt_pixlen, &ph);
  }
  return r;
}

void TextQScroller::load_cfg(JsonVariantConst cfg){
  _scrollrate = cfg[T_rate] | 10;
  TextQRenderer::load_cfg(cfg);
}


// Static text renderer

bool TextQStatic::load_next_msg(){
  auto r = TextQRenderer::load_next_msg();
  if (r){
    // set time when we started rendering new string, we will reuse it later to find how long we've been scrolling it
    current_msg->last_displayed = millis();

    if (current_msg->icon){
      // 16x16 weather/moon glyph from u8g2_font_unifont_t_weather
      _w = 16;
      _h = 16;
    } else {
      // find text bounds
      int16_t px, py;
      textmask->getTextBounds(current_msg->msg.c_str(), 0, bitmapcfg.h, &px, &py, &_w, &_h);
    }

    // since this a static text then we can draw it on canvas once on load, then only render final bitmap in render() method
    _draw_text_on_canvas();
  }
  return r;
}

void TextQStatic::render(LedFB_GFX *gfx){
  if (s_textq_suppressed) return;
  // check if new message must be loaded and we have anything to display
  if (load_next && !load_next_msg()) return;

  // check how long the text is being displayed already
  // duration < 0 means "show forever until updated" (weather icon)
  if (current_msg->duration >= 0) {
    auto duration = millis() - current_msg->last_displayed;
    if (duration >= 1000 * (current_msg->duration > 0 ? current_msg->duration : TEXTQSTATIC_DEF_DISPLAY_TIME_SEC) ){
      // message display timer has expired
      // requeue or discard message
      requeue_counter();
      return;
    }
  }

  // if canvas can't be locked, skip this run
  std::unique_lock<std::mutex> lock(mtx, std::defer_lock);
  if (!lock.try_lock())
    return;

  // draw to text overlay
  gfx->drawBitmap_bgfade(bitmapcfg.x, bitmapcfg.y, textmask->getFramebuffer(), bitmapcfg.w, bitmapcfg.h, bitmapcfg.color, bitmapcfg.alpha_bg );
}

void TextQStatic::_draw_text_on_canvas(){
  // find cursor position to start printin based on alignment settings
  int16_t x, y;

  // horizontal alignment
  if (_h_align == 0){         // middle
    x = bitmapcfg.w / 2  - _w / 2;
  } else if (_h_align < 0){   // justify left
    x = abs(_h_align);
  } else {                    // justify right
    x = bitmapcfg.w - _w - _h_align;
  }

  // vertical alignment
  if (current_msg->icon){
    // u8g2_font_unifont_t_weather glyphs are 14..16 px high with baseline
    // reference ascent 14 (y_offset -2). Align their top edge inside the mask.
    int top;
    if (_v_align == 0)
      top = (bitmapcfg.h - 16) / 2;
    else if (_v_align < 0)
      top = abs(_v_align);
    else
      top = bitmapcfg.h - 16 - _v_align;
    y = top + 14;
  } else if (_v_align == 0){         // middle
    y = bitmapcfg.h / 2 + _h /  2;
  } else if (_v_align < 0){   // justify top
    y = abs(_v_align) + _h;
  } else {                    // justify bottom
    y = bitmapcfg.h - _v_align;
  }

  std::lock_guard<std::mutex> lock(mtx);
  textmask->fillScreen(0);
  if (current_msg->icon){
    textmask->setFont(u8g2_font_unifont_t_weather);
    textmask->setCursor(x, y);
    char ch = (char)current_msg->icon;
    textmask->print(ch);
  } else {
    textmask->setFont(fonts.at(bitmapcfg.font_index));
    textmask->setCursor(x, y);
    textmask->print(current_msg->msg.c_str());
  }
}

void TextQStatic::load_cfg(JsonVariantConst cfg){
  _h_align = cfg[T_halign] | 0;
  _v_align = cfg[T_valign] | 0;
  TextQRenderer::load_cfg(cfg);
}



// Text Display Module
ModTextDisplay::ModTextDisplay() : GenericModule(T_txtscroll, false){
  // add EmbUI's handlers

  // set generic options
  embui.action.add(A_set_mod_txtscroll_generic, [this](Interface *interf, JsonVariantConst data, const char* action){ set_generic_options(interf, data, action); } );
  // remove specified scroller instance
  embui.action.add(A_set_mod_txtscroll_scroll_rm, [this](Interface *interf, JsonVariantConst data, const char* action){ rm_instance(interf, data, action); } );
  // set/add scroller instance options
  embui.action.add(A_set_mod_txtscroll_streamcfg, [this](Interface *interf, JsonVariantConst data, const char* action){ set_instance(interf, data, action); } );

  embui.action.add(A_set_mod_txtscroll_send, [this](Interface *interf, JsonVariantConst data, const char* action){ embui_send_msg(interf, data, action); } );

  embui.action.add(A_set_mod_txtscroll_profile_apply, [this](Interface *interf, JsonVariantConst data, const char* action){ embui_profile_apply(interf, data, action); } );

  embui.action.add(A_set_mod_txtscroll_profile_save, [this](Interface *interf, JsonVariantConst data, const char* action){ embui_profile_save(interf, data, action); } );

  //esp_event_handler_instance_register_with(evt::get_hndlr(), LAMP_CHANGE_EVENTS, ESP_EVENT_ANY_ID, TextScrollerWgdt::_event_hndlr, this, &_hdlr_lmp_change_evt);
  //esp_event_handler_instance_register_with(evt::get_hndlr(), LAMP_STATE_EVENTS, ESP_EVENT_ANY_ID, TextScrollerWgdt::_event_hndlr, this, &_hdlr_lmp_state_evt);
}

ModTextDisplay::~ModTextDisplay(){
  if (eid)
    WiFi.removeEvent(eid);

  embui.action.remove(A_set_mod_txtscroll_generic);
  embui.action.remove(A_set_mod_txtscroll_scroll_rm);
  embui.action.remove(A_set_mod_txtscroll_streamcfg);
  embui.action.remove(A_set_mod_txtscroll_send);
  embui.action.remove(A_set_mod_txtscroll_profile_apply);
  embui.action.remove(A_set_mod_txtscroll_profile_save);
  
  stop();
}

void ModTextDisplay::start(){
  for (auto &s : _renders) s->start();
}

void ModTextDisplay::stop(){
  for (auto &s : _renders) s->stop();
}

void ModTextDisplay::_spawn_instance(JsonObjectConst config, JsonObjectConst text_profile){
  // a bit ugly for log
  const char* const descr = config[T_descr].is<const char*>() ? config[T_descr].as<const char*>() : "n/a";
  LOGI(T_txtscroll, printf, "Spawn TextQRenderer:%s\n", descr);

  std::unique_ptr<TextQRenderer> t;

  // create new object
  switch (config[T_type].as<unsigned>()){
    case 1:
      t = std::make_unique<TextQStatic>();
      break;
    default:
      t = std::make_unique<TextQScroller>();
  }

  // a safety if something went wrong on creation
  if (!t){
    LOGI(T_txtscroll, printf, "err creating instance of %s\n", config[T_descr].as<const char*>());
    return;
  }

  t->setID(config[T_stream_id]);
  // load text facing/size config
  t->load_cfg(text_profile);
  // load predefined messages
  t->load_msg(config[T_messages]);

  // start scroller
  t->start();

  // put the obj into container
  _renders.emplace_back(std::move(t));

/*
  std::string m(scroller[T_descr].as<const char*>());
  m += " id:";
  m += std::to_string(t.getID());
  TextMessage msg(std::move(m));
  t->enqueueMSG(std::move(msg), true);
*/
}

void ModTextDisplay::load_cfg(JsonVariantConst cfg){
  JsonArrayConst queues = cfg[T_scrollers];
  if (queues.isNull())
    return;

  LOGI(T_txtscroll, printf, "loading text scrollers: %u\n", queues.size());
  for (JsonVariantConst o : queues){
    if (o[T_active] == false)
      continue;

    _spawn_instance(o, cfg[T_profiles][o[T_profile].as<unsigned>()][T_cfg]);
  }

  _wifi_events_msg = cfg[P_wifi];
  _wifi_events_stream = cfg[T_stream_id];

  // register/unregister wifi event handler
  if (_wifi_events_msg && !eid){
    // Set WiFi event handlers
    eid = WiFi.onEvent( [this](WiFiEvent_t event, WiFiEventInfo_t info){ _onWiFiEvent(event, info); } );
    LOGD(T_txtscroll, println, "monitor WiFi events");
  } else if (!_wifi_events_msg && eid){
    WiFi.removeEvent(eid);
  }
}
/*
void ModTextDisplay::start(){
  // enable timer
}

void ModTextDisplay::stop(){

}
*/
void ModTextDisplay::_event_hndlr(void* handler, esp_event_base_t base, int32_t id, void* event_data){
  //LOGV(T_clock, printf, "EVENT %s:%d\n", base, id);
  //if ( base == LAMP_CHANGE_EVENTS )
  //  return static_cast<TextScrollerWgdt*>(handler)->_lmpChEventHandler(base, id, event_data);
}

void ModTextDisplay::_onWiFiEvent(arduino_event_id_t event, arduino_event_info_t info){
  // message WiFi events to scrollers
  switch (event){
    case ARDUINO_EVENT_WIFI_STA_GOT_IP: {
      std::string m("WiFi connected SSID:");
      m += WiFi.SSID().c_str();
      m += " ip:";
      m += WiFi.localIP().toString().c_str();

      TextMessage msg(std::move(m));
      // let's use magic id for this so not to flood the queue in case of frequent reconnects
      msg.id = 0xdeadbeef;
      updateMSG(std::move(msg), _wifi_events_stream);
      break;
    }
    default:;
  }
}

void ModTextDisplay::enqueueMSG(const TextMessage& msg, uint8_t scroller_id, bool prepend){
  for (auto &s : _renders){
    if (!scroller_id || (s->getID() == scroller_id)){
      s->enqueueMSG(msg, prepend);
      return;
    }
  }
}

void ModTextDisplay::enqueueMSG(TextMessage&& msg, uint8_t scroller_id, bool prepend){
  for (auto &s : _renders){
    if (!scroller_id || (s->getID() == scroller_id)){
      s->enqueueMSG(std::move(msg), prepend);
      return;
    }
  }
}

void ModTextDisplay::updateMSG(const TextMessage& msg, uint8_t scroller_id, bool enqueue){
  for (auto &s : _renders){
    if (!scroller_id || (s->getID() == scroller_id)){
      s->updateMSG(msg, enqueue);
      return;
    }
  }
}

void ModTextDisplay::mkEmbUIpage(Interface *interf, JsonVariantConst data, const char* action){
  String key(T_ui_pages_module_prefix);
  key += label;
  // load Module's structure from a EmbUI's UI data
  interf->json_frame_interface();
  interf->json_section_uidata();
  interf->uidata_pick( key.c_str() );

  // call js function that will get txtscroll.json and create a list of objects on a page
  interf->json_frame_jscall("txtscroller_mk_page_main");
  interf->json_frame_flush();
}

void ModTextDisplay::set_generic_options(Interface *interf, JsonVariantConst data, const char* action){

  // apply setting to running instance
  load_cfg(data);

  // merge with config on FS
  JsonDocument doc;
  embuifs::deserializeFile(doc, mkFileName().c_str());

  // reset doc to object if deserialization failed
  if (doc.isNull())
    doc.to<JsonObject>();

  JsonObject cfg = doc.as<JsonObject>();

  embuifs::obj_merge(cfg, data);

  LOGD(T_txtscroll, printf, "writing cfg to file: %s\n", mkFileName().c_str());
  embuifs::serialize2file(doc, mkFileName().c_str());
}

void ModTextDisplay::rm_instance(Interface *interf, JsonVariantConst data, const char* action){
  int id = data;
  if (id < 1)
    return;

  _kill_instance(id);

  JsonDocument doc;
  embuifs::deserializeFile(doc, mkFileName().c_str());

  bool save = false;
  JsonArray queues = doc[T_scrollers];
  for (JsonArray::iterator it=queues.begin(); it!=queues.end(); ++it) {
    if ((*it)[T_stream_id] == id) {
      queues.remove(it);
      save = true;
      LOGD(T_txtscroll, printf, "erase stream: %d\n", id);
    }
  }
  // save file
  if (save)
    embuifs::serialize2file(doc, mkFileName().c_str());

  // load main module's page
  mkEmbUIpage(interf, {}, NULL);
}

void ModTextDisplay::set_instance(Interface *interf, JsonVariantConst data, const char* action){
  if (data[T_stream_id].isNull()) return;

  uint8_t stream_id = data[T_stream_id];
  bool active = data[T_active];

  // kill existing instance, if exist, I'll either spawn a new one with updated config or leave it dead
  _kill_instance(stream_id);

  JsonDocument doc;
  embuifs::deserializeFile(doc, mkFileName().c_str());

  JsonArray queues = doc[T_scrollers];

  // this does not work
  //auto instance = std::find_if(queues.begin(), queues.end(), [stream_id](const JsonVariant &t){ return stream_id == t[T_stream_id].as<uint8_t>(); });
  JsonObject o;
  for (auto instance = queues.begin(); instance != queues.end(); ++instance ){
    if ( stream_id == (*instance)[T_stream_id].as<uint8_t>() ){
      o = *instance;
      break;
    }
  }

  if (o.isNull())
    queues.add(data);
  else
    embuifs::obj_merge(o, data);    // merge with saved messages

  embuifs::serialize2file(doc, mkFileName().c_str());

  if (active){
    // spawn new instance with updated config
    LOGI(T_txtscroll, printf, "spawn scroller: %u", stream_id);
    _spawn_instance(data, doc[T_profiles][data[T_profile].as<unsigned>()][T_cfg]);
  }

  // load main module's page
  mkEmbUIpage(interf, {}, NULL);
}

void ModTextDisplay::_kill_instance(uint8_t stream_id){
  // remove spawned instances
  std::erase_if(_renders, [stream_id](const std::unique_ptr<TextQRenderer> &s){ return s->getID() == stream_id; } );
}

void ModTextDisplay::embui_send_msg(Interface *interf, JsonVariantConst data, const char* action){
  JsonVariantConst v = data[P_text];
  if (v.is<const char*>() && !v.isNull()){
    TextMessage m(v.as<const char*>(), data[T_cnt] | 1, data[T_interval], data[T_duration], data[P_id] | 0);
    LOGD(T_txtscroll, printf, "New msg:%s\n", m.msg.c_str());
    if (data[T_update])
      updateMSG(std::move(m), data[T_stream_id]);
    else
      enqueueMSG(std::move(m), data[T_stream_id], data[T_prepend]);
  }
}

void ModTextDisplay::embui_profile_apply(Interface *interf, JsonVariantConst data, const char* action){
  for (auto &s : _renders){
    if (s->getID() == data[T_stream_id].as<uint8_t>()){
      s->load_cfg(data);
      return;
    }
  }
}

void ModTextDisplay::embui_profile_save(Interface *interf, JsonVariantConst data, const char* action){
  uint8_t stream_id = data[T_stream_id];
  if (!stream_id) return;   // stream id must be valid

  JsonDocument doc;
  embuifs::deserializeFile(doc, mkFileName().c_str());

  JsonArray queues = doc[T_scrollers];

  JsonObject o;
  for (auto instance = queues.begin(); instance != queues.end(); ++instance ){
    if ( stream_id == (*instance)[T_stream_id].as<uint8_t>() ){
      o = *instance;
      break;
    }
  }
  if (o.isNull())
    return;
  
  embuifs::obj_merge(o, data[T_scroller]);

  uint32_t idx = o[T_profile];
  embuifs::obj_deepmerge(doc[T_profiles][idx], data[T_profile]);

  //serializeJsonPretty(doc, Serial);

  embuifs::serialize2file(doc, mkFileName().c_str());

  // apply to current instance if any
  for (auto &s : _renders){
    if (s->getID() == stream_id){
      s->load_cfg(data[T_profile][T_cfg]);
      return;
    }
  }
}
