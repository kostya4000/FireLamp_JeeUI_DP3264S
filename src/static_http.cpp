#ifndef NO_EMBEDDED_FILES

#include "EmbUI.h"
#include "embuifs.hpp"
#include "nvs_handle.hpp"
#include <LittleFS.h>
#include <vector>
#include "../embed/embed.h"


enum class embedded_data_t {
  // html
  index,
  // embui
  lodash,
  embuijs,
  ui_embui,
  ui_embuii18n,
  ui_embuilang,
  tz,
  // js
  informer,
  ui,
  ui_i18n,
  // css
  pure,
  style,
  style_dark,
  style_light,
  // images
  menu,
  menu_dark,
  menu_light,
  wp_dark,
  wp_light,
  android_chrome_192x192,
  android_chrome_512x512,
  end
};

static constexpr const char INDEX_FILE[] = "/index.html";

static void mk_response(embedded_data_t obj, AsyncWebServerRequest* req){
  AsyncWebServerResponse* response;
  if (req->hasHeader(asyncsrv::T_INM) && req->header(asyncsrv::T_INM).equals(__BUILD_TSTAMP)) {
    response = new AsyncBasicResponse(304);  // Not modified
  } else {
    switch (obj){
      // Informer
      case embedded_data_t::index :
        response = req->beginResponse(200, asyncsrv::T_text_html, embed_index_html_gz_start, embed_index_html_gz_end - embed_index_html_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::ui :
        response = req->beginResponse(200, asyncsrv::T_application_json, embed_ui_json_gz_start, embed_ui_json_gz_end - embed_ui_json_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::ui_i18n :
        response = req->beginResponse(200, asyncsrv::T_application_json, embed_ui_i18n_json_gz_start, embed_ui_i18n_json_gz_end - embed_ui_i18n_json_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::informer :
        response = req->beginResponse(200, asyncsrv::T_application_javascript, embed_infrmr_js_gz_start, embed_infrmr_js_gz_end - embed_infrmr_js_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      // libs
      case embedded_data_t::lodash :
        response = req->beginResponse(200, asyncsrv::T_application_javascript, jsdir_lodash_js_gz_start, jsdir_lodash_js_gz_end - jsdir_lodash_js_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::embuijs :
        response = req->beginResponse(200, asyncsrv::T_application_javascript, jsdir_embui_js_gz_start, jsdir_embui_js_gz_end - jsdir_embui_js_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::ui_embui :
        response = req->beginResponse(200, asyncsrv::T_application_json, jsdir_ui_embui_json_gz_start, jsdir_ui_embui_json_gz_end - jsdir_ui_embui_json_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::ui_embuii18n :
        response = req->beginResponse(200, asyncsrv::T_application_json, jsdir_ui_embui_i18n_json_gz_start, jsdir_ui_embui_i18n_json_gz_end - jsdir_ui_embui_i18n_json_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::ui_embuilang :
        response = req->beginResponse(200, asyncsrv::T_application_json, jsdir_ui_embui_lang_json_gz_start, jsdir_ui_embui_lang_json_gz_end - jsdir_ui_embui_lang_json_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::tz :
        response = req->beginResponse(200, asyncsrv::T_application_json, jsdir_tz_json_gz_start, jsdir_tz_json_gz_end - jsdir_tz_json_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      // css
      case embedded_data_t::pure :
        response = req->beginResponse(200, asyncsrv::T_text_css, cssdir_pure_css_gz_start, cssdir_pure_css_gz_end - cssdir_pure_css_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::style :
        response = req->beginResponse(200, asyncsrv::T_text_css, embed_style_css_gz_start, embed_style_css_gz_end - embed_style_css_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::style_dark :
        response = req->beginResponse(200, asyncsrv::T_text_css, embed_style_dark_css_gz_start, embed_style_dark_css_gz_end - embed_style_dark_css_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      case embedded_data_t::style_light :
        response = req->beginResponse(200, asyncsrv::T_text_css, embed_style_light_css_gz_start, embed_style_light_css_gz_end - embed_style_light_css_gz_start );
        response->addHeader(asyncsrv::T_Content_Encoding, asyncsrv::T_gzip);
        break;
      // pics
      case embedded_data_t::menu :
        response = req->beginResponse(200, asyncsrv::T_image_jpeg, cssdir_menu_jpg_start, cssdir_menu_jpg_end - cssdir_menu_jpg_start );
        break;
      case embedded_data_t::menu_dark :
        response = req->beginResponse(200, asyncsrv::T_image_webp, cssdir_menu_dark_webp_start, cssdir_menu_dark_webp_end - cssdir_menu_dark_webp_start );
        break;
      case embedded_data_t::menu_light :
        response = req->beginResponse(200, asyncsrv::T_image_webp, cssdir_menu_light_webp_start, cssdir_menu_light_webp_end - cssdir_menu_light_webp_start );
        break;
      case embedded_data_t::wp_dark :
        response = req->beginResponse(200, asyncsrv::T_image_webp, cssdir_wp_dark_svg_gz_start, cssdir_wp_dark_svg_gz_end - cssdir_wp_dark_svg_gz_start );
        break;
      case embedded_data_t::wp_light :
        response = req->beginResponse(200, asyncsrv::T_image_webp, cssdir_wp_light_svg_gz_start, cssdir_wp_light_svg_gz_end - cssdir_wp_light_svg_gz_start );
        break;
      case embedded_data_t::android_chrome_192x192 :
        response = req->beginResponse(200, asyncsrv::T_image_webp, cssdir_android_chrome_192x192_webp_start, cssdir_android_chrome_192x192_webp_end - cssdir_android_chrome_192x192_webp_start );
        break;
      case embedded_data_t::android_chrome_512x512 :
        response = req->beginResponse(200, asyncsrv::T_image_webp, cssdir_android_chrome_512x512_webp_start, cssdir_android_chrome_512x512_webp_end - cssdir_android_chrome_512x512_webp_start );
        break;
//      case embedded_data_t:: :
//        response = req->beginResponse(200, asyncsrv::T_application_json, _start, _end - _start );
//        break;


      default :
        response = new AsyncBasicResponse(404);
        return req->send(response);
    }
  }
  response->addHeader(asyncsrv::T_ETag, __BUILD_TSTAMP);
  req->send(response);
}


// ---------------------------------------------------------------------------
// Module configuration backup / restore (JSON)
//
// New modules keep their settings in /modules.json, legacy modules in their
// own JSON files. Export bundles those files plus the active-module list
// (NVS namespace "module") so a full flash erase can be restored in one step.
// ---------------------------------------------------------------------------
static const char* const kModCfgFiles[] = {
  "/modules.json", "/clock.json", "/weather.json", "/txtscroll.json",
  "/sensors.json", "/omnicron.json", "/narodmon.json", "/rss.json"
};
// System config needed by sensors/modules and effect list metadata.
static const char* const kSysCfgFiles[] = {
  "/gpio.json", "/effects_idx.json"
};
static const char* const kEffLabels[] = {
  "empty", "bouncingballs", "fireveil", "fire2012", "liquidlamp", "magma",
  "metaballs", "nexus", "picassoBalls", "picassoShapes", "radialfire",
  "smokeballs", "whirls", "noise3d", "flock", "tetris", "flipclock"
};
static const char* const kModLabels[] = {
  "alrmclock", "clock", "flipclock", "calendar", "tetrisclock", "mqttsensors", "nowplaying",
  "equalizer", "pixelclock", "weatherclock", "narodmon", "omnicron",
  "txtscroll", "weather", "sensors", "rss"
};

static bool modcfg_file_allowed(const char* path) {
  if (!path) return false;
  for (const char* p : kModCfgFiles)
    if (!strcmp(path, p)) return true;
  for (const char* p : kSysCfgFiles)
    if (!strcmp(path, p)) return true;
  return false;
}

static bool modcfg_eff_file_allowed(const char* path) {
  if (!path || strncmp(path, "/eff/", 5)) return false;
  const char* name = path + 5;
  const char* dot = strrchr(name, '.');
  if (!dot || strcmp(dot, ".json")) return false;
  size_t len = (size_t)(dot - name);
  for (const char* lbl : kEffLabels)
    if (strlen(lbl) == len && !strncmp(lbl, name, len)) return true;
  return false;
}

static bool modcfg_label_allowed(const char* lbl) {
  if (!lbl) return false;
  for (const char* p : kModLabels)
    if (!strcmp(lbl, p)) return true;
  return false;
}

static void modcfg_export_http(AsyncWebServerRequest* request) {
  JsonDocument doc;
  doc["format"] = "firelamp-module-backup";
  doc["version"] = 2;
  JsonObject files = doc["files"].to<JsonObject>();
  auto add_file = [&](const char* path){
    if (!LittleFS.exists(path)) return;
    JsonDocument fdoc;
    if (embuifs::deserializeFile(fdoc, path) || fdoc.isNull()) return;
    files[path].set(fdoc.as<JsonVariantConst>());
  };
  for (const char* path : kModCfgFiles) add_file(path);
  for (const char* path : kSysCfgFiles) add_file(path);
  // Per-effect control presets/profiles (including the currently active one).
  for (const char* lbl : kEffLabels) {
    String path("/eff/");
    path += lbl;
    path += ".json";
    add_file(path.c_str());
  }

  JsonArray active = doc["active"].to<JsonArray>();
  esp_err_t err;
  auto handle = nvs::open_nvs_handle("module", NVS_READONLY, &err);
  if (err == ESP_OK && handle) {
    for (const char* lbl : kModLabels) {
      uint32_t state = 0;
      if (handle->get_item(lbl, state) == ESP_OK && state)
        active.add(lbl);
    }
  }

  // Now Playing keeps its HA token and auto-switch flags in NVS rather than
  // /modules.json, so save that namespace as well to survive a full erase.
  JsonObject np = doc["nvs"]["nowplaying"].to<JsonObject>();
  esp_err_t nerr;
  auto nhandle = nvs::open_nvs_handle("nowplaying", NVS_READONLY, &nerr);
  if (nerr == ESP_OK && nhandle) {
    size_t tlen = 0;
    if (nhandle->get_item_size(nvs::ItemType::SZ, "ha_token", tlen) == ESP_OK && tlen) {
      std::vector<char> tbuf(tlen);
      if (nhandle->get_string("ha_token", tbuf.data(), tlen) == ESP_OK)
        np["ha_token"] = tbuf.data();
    }
    uint8_t flag = 0;
    if (nhandle->get_item("saved_clock", flag) == ESP_OK) np["saved_clock"] = flag;
    if (nhandle->get_item("saved_tetris", flag) == ESP_OK) np["saved_tetris"] = flag;
    if (nhandle->get_item("saved_pixelclock", flag) == ESP_OK) np["saved_pixelclock"] = flag;
  }
  if (np.size() == 0) {
    JsonObject root = doc.as<JsonObject>();
    root.remove("nvs");
  }

  String out;
  serializeJson(doc, out);
  AsyncWebServerResponse* resp = request->beginResponse(200, "application/json", out);
  resp->addHeader("Content-Disposition", "attachment; filename=\"firelamp_modules.json\"");
  resp->addHeader("Cache-Control", "no-store");
  request->send(resp);
}

static void modcfg_import_http(AsyncWebServerRequest* request, JsonVariant& json) {
  JsonObject obj = json.as<JsonObject>();
  JsonObject files = obj["files"].as<JsonObject>();
  if (files.isNull()) {
    request->send(400, "application/json", "{\"success\":false,\"error\":\"files object missing\"}");
    return;
  }

  bool ok = true;
  int count = 0;
  for (JsonPair kv : files) {
    const char* path = kv.key().c_str();
    if (!modcfg_file_allowed(path) && !modcfg_eff_file_allowed(path)) continue;
    JsonDocument fdoc;
    fdoc.set(kv.value());
    if (embuifs::serialize2file(fdoc, path))
      ++count;
    else
      ok = false;
  }

  JsonArray active = obj["active"].as<JsonArray>();
  esp_err_t err;
  auto handle = nvs::open_nvs_handle("module", NVS_READWRITE, &err);
  if (err == ESP_OK && handle) {
    for (const char* lbl : kModLabels)
      handle->erase_item(lbl);
    if (!active.isNull()) {
      for (JsonVariant v : active) {
        const char* lbl = v.as<const char*>();
        if (modcfg_label_allowed(lbl)) {
          uint32_t state = 1;
          handle->set_item(lbl, state);
        }
      }
    }
  } else {
    ok = false;
  }

  // Restore Now Playing NVS data (HA token and auto-switch flags).
  JsonObject np = obj["nvs"]["nowplaying"].as<JsonObject>();
  if (!np.isNull()) {
    esp_err_t nerr;
    auto nhandle = nvs::open_nvs_handle("nowplaying", NVS_READWRITE, &nerr);
    if (nerr == ESP_OK && nhandle) {
      const char* token = np["ha_token"] | "";
      if (token && *token)
        nhandle->set_string("ha_token", token);
      const char* flags[] = {"saved_clock", "saved_tetris", "saved_pixelclock"};
      for (const char* key : flags) {
        if (np[key].is<int>()) {
          uint8_t v = (uint8_t)np[key].as<int>();
          nhandle->set_item(key, v);
        }
      }
      nhandle->commit();
    }
  }

  JsonDocument resp;
  resp["success"] = ok;
  resp["files"] = count;
  String out;
  serializeJson(resp, out);
  request->send(200, "application/json", out);
}

static std::unique_ptr<AsyncCallbackJsonWebHandler> s_modcfg_import_handler;

void set_static_http_handlers(){
  embui.server.rewrite("/", INDEX_FILE);

  embui.server.on("/api/modules/export", HTTP_GET, [](AsyncWebServerRequest* request){ modcfg_export_http(request); });
  s_modcfg_import_handler = std::make_unique<AsyncCallbackJsonWebHandler>(
      "/api/modules/import",
      [](AsyncWebServerRequest* request, JsonVariant& json){ modcfg_import_http(request, json); });
  s_modcfg_import_handler->setMaxContentLength(65536);
  embui.server.addHandler(s_modcfg_import_handler.get());
  embui.server.on(INDEX_FILE, HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::index, request); } );
  // embui
  embui.server.on("/js/lodash.js", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::lodash, request); } );
  embui.server.on("/js/embui.js", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::embuijs, request); } );
  embui.server.on("/js/ui_embui.json", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::ui_embui, request); } );
  embui.server.on("/js/ui_embui.i18n.json", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::ui_embuii18n, request); } );
  embui.server.on("/js/ui_embui.lang.json", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::ui_embuilang, request); } );
  embui.server.on("/js/tz.json", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::tz, request); } );
  // informer js
  embui.server.on("/js/infrmr.js", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::informer, request); } );
  embui.server.on("/js/ui.json", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::ui, request); } );
  embui.server.on("/js/ui.i18n.json", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::ui_i18n, request); } );
  // css
  embui.server.on("/css/pure.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::pure, request); } );
  embui.server.on("/css/style.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::style, request); } );
  embui.server.on("/css/style_dark.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::style_dark, request); } );
  embui.server.on("/css/style_light.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::style_light, request); } );
  // img
  embui.server.on("/css/menu.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::menu, request); } );
  embui.server.on("/css/menu_dark.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::menu_dark, request); } );
  embui.server.on("/css/menu_light.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::menu_light, request); } );
  embui.server.on("/css/wp_dark.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::wp_dark, request); } );
  embui.server.on("/css/wp_light.css", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::wp_light, request); } );
  embui.server.on("/css/android_chrome_192x192.webp", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::android_chrome_192x192, request); } );
  embui.server.on("/css/android_chrome_512x512.webp", HTTP_GET, [](AsyncWebServerRequest *request){ mk_response(embedded_data_t::android_chrome_512x512, request); } );
  
}

#endif  // NO_EMBEDDED_FILES