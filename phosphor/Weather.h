// The weather for the idle and standby clocks: temperature and a small sign, from open-meteo.com (free, no
// key). The place is set on the web page (Display, "Weather for"): a town's name, turned into coordinates
// once by open-meteo's geocoding. Every 15 minutes the current values; empty place = no weather. Plain
// HTTP: nothing secret goes there, and TLS would want 40 KB more while a station plays.
#pragma once

struct Weather {
  volatile bool valid = false;
  volatile float temp = 0;
  volatile int code = -1;            // WMO weather code
  volatile uint32_t at = 0;          // millis() of the last good answer
  volatile bool placeChanged = true;
  char placeShown[48] = "";          // what geocoding found ("Hamburg, DE")
  char err[48] = "";

  void begin() {
    xTaskCreatePinnedToCore([](void *self) { ((Weather *)self)->loop(); }, "weather", 8192, this, 1, nullptr, 0);
  }
  /** The web page set a new place: look it up again now. */
  void changed() { placeChanged = true; valid = false; }

  /** Rough kinds for the sign: 0 sun, 1 sun and cloud, 2 cloud, 3 fog, 4 rain, 5 snow, 6 thunder. */
  int kind() const {
    int c = code;
    if (c <= 1) return 0;
    if (c == 2) return 1;
    if (c == 3) return 2;
    if (c == 45 || c == 48) return 3;
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return 5;
    if (c >= 95) return 6;
    return 4;   // drizzle, rain, showers
  }

  bool getJson(const char *host, const String &path, JsonDocument &doc, JsonDocument &filter) {
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(6000);
    http.setConnectTimeout(4000);
    http.setUserAgent("verpixeld-speaker/" FW_VERSION);
    http.useHTTP10(true);
    if (!http.begin(client, host, 80, path)) return false;
    int code = http.GET();
    if (code != 200) { snprintf(err, sizeof err, "%s: HTTP %d", host, code); http.end(); return false; }
    DeserializationError e = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (e) { snprintf(err, sizeof err, "%s: %s", host, e.c_str()); return false; }
    return true;
  }

  void loop() {
    uint32_t next = 0;
    for (;;) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      if (WiFi.status() != WL_CONNECTED || cfg.wxPlace.isEmpty()) { valid = false; continue; }
      if (placeChanged) {
        placeChanged = false;
        JsonDocument filter, doc;
        filter["results"][0]["latitude"] = true;
        filter["results"][0]["longitude"] = true;
        filter["results"][0]["name"] = true;
        filter["results"][0]["country_code"] = true;
        String path = String("/v1/search?count=1&language=en&format=json&name=") + Radio::urlEncode(cfg.wxPlace);
        if (getJson("geocoding-api.open-meteo.com", path, doc, filter) && doc["results"][0]["latitude"].is<float>()) {
          cfg.wxLat = doc["results"][0]["latitude"];
          cfg.wxLon = doc["results"][0]["longitude"];
          snprintf(placeShown, sizeof placeShown, "%s, %s", (const char *)(doc["results"][0]["name"] | "?"),
                   (const char *)(doc["results"][0]["country_code"] | ""));
          err[0] = 0;
          g_saveDue = millis() + 500;
          Serial.printf("[weather] %s at %.3f, %.3f\n", placeShown, cfg.wxLat, cfg.wxLon);
        } else {
          if (!err[0]) snprintf(err, sizeof err, "place not found");
          Serial.printf("[weather] %s: %s\n", cfg.wxPlace.c_str(), err);
          cfg.wxLat = cfg.wxLon = 0;
        }
        next = 0;
      }
      if (cfg.wxLat == 0 && cfg.wxLon == 0) continue;
      if (next && (int32_t)(millis() - next) < 0) continue;
      JsonDocument filter, doc;
      filter["current"]["temperature_2m"] = true;
      filter["current"]["weather_code"] = true;
      char path[160];
      snprintf(path, sizeof path, "/v1/forecast?latitude=%.3f&longitude=%.3f&current=temperature_2m,weather_code",
               cfg.wxLat, cfg.wxLon);
      if (getJson("api.open-meteo.com", path, doc, filter) && doc["current"]["temperature_2m"].is<float>()) {
        temp = doc["current"]["temperature_2m"];
        code = doc["current"]["weather_code"] | -1;
        at = millis();
        valid = true;
        err[0] = 0;
        next = millis() + 15 * 60000u;
      } else {
        if (millis() - at > 3 * 3600000u) valid = false;   // old values go after 3 hours
        next = millis() + 2 * 60000u;                      // try again soon
      }
    }
  }
};
static Weather weather;
