// The bench build's serial console; included into main.cpp's namespace.
//
// One command per line. Every command ends with a line that is exactly "OK"
// or starts with "ERR ", so a script knows when to stop reading.
// tools/bench.py speaks this.

uint32_t crc32Of(const uint8_t *data, size_t len) {
  uint32_t crc = 0xFFFFFFFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1));
  }
  return ~crc;
}

void benchStatus() {
  Preferences state;
  state.begin("state", true);
  time_t now = time(nullptr);
  char clock[32] = "not set";
  if (clockSet()) strftime(clock, sizeof clock, "%Y-%m-%d %H:%M:%S %Z", localtime(&now));
#ifndef BUILD_TAG
#define BUILD_TAG "untagged"
#endif
  Preferences note;
  note.begin("bench", true);
  Serial.printf("build: %s, bench '%s', drawing revision %d, firmware %s\n", VERSION, BUILD_TAG, DRAWING_REVISION, ESP.getSketchMD5().c_str());
  Serial.printf("updates: from %s; %s\n", updateUrl(), note.getString("change", "this firmware arrived over USB").c_str());
  note.end();
  Serial.printf("pack: %s\n", pack ? "ok" : "MISSING");
  Serial.printf("panel: %s\n", benchPanel ? "driven" : "not driven (picture kept in memory only)");
  Serial.printf("picture: %s, signature '%s'\n", benchFrame ? "held" : "none yet", state.getString("sig", "").c_str());
  Serial.printf("wifi: ssid '%s', password %s, verified %d, status %d, ip %s\n", settings.ssid.c_str(),
                settings.password.length() ? "set" : "not set", settings.verified, WiFi.status(),
                WiFi.localIP().toString().c_str());
  Serial.printf("birds from: %s '%s' country '%s'\n", settings.useStation ? "station" : "postal code",
                settings.useStation ? settings.station.c_str() : settings.zip.c_str(), settings.country.c_str());
  Serial.printf("look: names %d, eyebrow %d, mat %d, upsideDown %d\n", settings.names, settings.eyebrow,
                settings.mat, settings.upsideDown);
  Serial.printf("timing: poll %d min, quiet %d-%d, timezone '%s', clock %s\n", settings.pollMinutes,
                settings.quietStart, settings.quietEnd, settings.timezone.c_str(), clock);
  const char *modes[] = {"whenever the birds change", "on change, with a gap", "three times a day", "once a day"};
  Serial.printf("redraw: %s (gap %d h, daily hour %d); allowed now: %s; a sleep now would last %lu min\n",
                modes[settings.redrawMode], settings.redrawGapHours, settings.redrawHour,
                redrawAllowed() ? "yes" : "no", (unsigned long)(sleepSeconds() + 59) / 60);
  if (benchWakes) {
    int64_t looked = state.getLong64("looked", 0), refreshed = state.getLong64("refreshed", 0);
    Serial.printf("deep sleep: woke %d time(s); last slept %lld s, cause %d (%s); looked for birds %lld s after waking, last redraw %lld s %s it\n",
                  benchWakes, (long long)(benchWokeAt - benchSleptAt), benchWakeCause,
                  benchWakeCause == ESP_SLEEP_WAKEUP_TIMER ? "timer" : benchWakeCause == ESP_SLEEP_WAKEUP_EXT0 ? "button" : "other",
                  (long long)(looked - benchWokeAt), (long long)llabs(refreshed - benchWokeAt), refreshed >= benchWokeAt ? "after" : "before");
  } else {
    Serial.println("deep sleep: not yet since power-up");
  }
  Serial.printf("last birds: %s\n", state.getString("birds", "").length() ? "stored" : "none");
  int cell = battery::millivolts();
  if (cell) Serial.printf("battery: %d mV, about %d%%\n", cell, battery::percent(cell));
  else Serial.println("battery: none connected");
  Serial.printf("memory: heap %u free (low %u), psram %u free of %u\n", ESP.getFreeHeap(), ESP.getMinFreeHeap(),
                ESP.getFreePsram(), ESP.getPsramSize());
}

bool benchSet(const String &key, const String &value) {
  bool on = value == "1" || value == "true" || value == "on" || value == "yes";
  if (key == "ssid") settings.ssid = value;
  else if (key == "password") settings.password = value;
  else if (key == "zip") { settings.zip = value; settings.useStation = false; }
  else if (key == "station") { settings.station = value; settings.useStation = true; }
  else if (key == "country") settings.country = value;
  else if (key == "timezone") settings.timezone = value;
  else if (key == "names") settings.names = on;
  else if (key == "eyebrow") settings.eyebrow = on;
  else if (key == "mat") settings.mat = on;
  else if (key == "upsideDown") settings.upsideDown = on;
  else if (key == "art") { settings.art = value; checkSoon(); }
  else if (key == "holidayArt") { settings.holidayArt = value; checkSoon(); }
  else if (key == "align") {  // left,right,top,bottom in ruler units; anything else clears it
    float at[4] = {0, 0, 0, 0};
    sscanf(value.c_str(), "%f,%f,%f,%f", &at[0], &at[1], &at[2], &at[3]);
    settings.align(at[0], at[1], at[2], at[3]);
    settings.matCheck = settings.aligned();
  }
  else if (key == "quietStart") settings.quietStart = value.toInt();
  else if (key == "quietEnd") settings.quietEnd = value.toInt();
  else if (key == "pollMinutes") settings.pollMinutes = max(1L, value.toInt());
  else if (key == "redraw") settings.redrawMode = constrain(value.toInt(), 0, 3);
  else if (key == "redrawGap") settings.redrawGapHours = constrain(value.toInt(), 1, 24);
  else if (key == "batteryMah") settings.batteryMah = constrain(value.toInt(), 500, 30000);
  else if (key == "report" || key == "prometheus") {
    (key == "report" ? settings.reportUrl : settings.prometheus) = value;
    report::sendTo(settings.reportUrl, settings.prometheus);
  }
  else if (key == "redrawHour") settings.redrawHour = constrain(value.toInt(), 0, 23);
  else return false;
  if (key == "ssid" || key == "password") settings.verified = false;
  settings.save();
  return true;
}

// Sends the held picture: a header line, then exactly that many raw bytes.
bool benchShot() {
  if (!benchFrame) return false;
  Serial.printf("FRAME %u %08x\n", unsigned(collage::FRAME_BYTES), crc32Of(benchFrame, collage::FRAME_BYTES));
  Serial.flush();
  size_t sent = 0;
  uint32_t last = millis();
  while (sent < collage::FRAME_BYTES && millis() - last < 10000) {
    size_t wrote = Serial.write(benchFrame + sent, min(size_t(2048), collage::FRAME_BYTES - sent));
    if (wrote) {
      sent += wrote;
      last = millis();
    } else {
      delay(1);
    }
  }
  Serial.flush();
  Serial.println();
  return sent == collage::FRAME_BYTES;
}

// Notes when the firmware running is not the one that ran last time, so an
// over-the-air update can be seen to have happened after the fact.
void benchNoteFirmware() {
  Preferences note;
  note.begin("bench");
  String now = ESP.getSketchMD5(), before = note.getString("md5", "");
  if (before.length() && before != now) {
    char when[24] = "an unknown time";
    time_t t = time(nullptr);
    if (clockSet()) strftime(when, sizeof when, "%H:%M:%S", localtime(&t));
    note.putString("change", String("firmware changed at ") + when + " (was " + before.substring(0, 8) + ")" +
                                 (Serial ? ", USB attached" : ", no USB attached"));
  }
  if (before != now) note.putString("md5", now);
}

[[noreturn]] void benchConsole() {
  restartIfHung(false);
  Serial.setTimeout(50);
  Serial.println("\nbench console: type 'help'");
  String line;
  for (;;) {
    while (Serial.available()) {
      char c = Serial.read();
      if (c == '\r') continue;
      if (c != '\n') {
        line += c;
        continue;
      }
      line.trim();
      int space = line.indexOf(' ');
      String command = space < 0 ? line : line.substring(0, space);
      String rest = space < 0 ? "" : line.substring(space + 1);
      rest.trim();
      line = "";
      if (!command.length()) continue;
      bool needsPack = command == "run" || command == "check" || command == "birds" || command == "setup" || command == "rulers";
      const char *error = nullptr;
      if (needsPack && !pack) {
        error = "no asset pack in flash";
      } else if (command == "help") {
        Serial.println("status | set <key> <value> | run | check | birds <Genus species=count;...> | setup | rulers");
        Serial.println("shot | panel on|off | probe | net | stations <zip> | tiles | battery | watch <seconds> | update [forget] | report | page | portal | home | clear | erase | sleep | reboot");
        Serial.println("keys: ssid password zip station country timezone names eyebrow mat upsideDown align (l,r,t,b) art holidayArt (set ids)");
        Serial.println("      quietStart quietEnd pollMinutes redraw (0-3) redrawGap redrawHour batteryMah report prometheus");
        Serial.println("clock <unix seconds>   set the clock, to try the redraw schedule");
      } else if (command == "status") {
        benchStatus();
      } else if (command == "set") {
        int split = rest.indexOf(' ');
        String key = split < 0 ? rest : rest.substring(0, split);
        if (!benchSet(key, split < 0 ? "" : rest.substring(split + 1))) error = "unknown key";
      } else if (command == "run" || command == "check") {
        // As a wake would: 'run' is the button (always redraws), 'check' the timer.
        if (!settings.complete()) error = "set ssid, password and zip or station first";
        else run(command == "run");
      } else if (command == "birds") {
        // Draw a given list without the network: "Cyanocitta cristata=251;Corvus brachyrhynchos=51"
        rest.replace(';', '\n');
        Picture picture = {birdsFrom(rest), "", 0};
        if (picture.birds.empty()) error = "give birds as Genus species=count;... (a * after the count marks a new one)";
        else if (!draw(picture, 1, "bench", "bench")) error = "draw failed";
      } else if (command == "setup") {
        uint8_t *frame = static_cast<uint8_t *>(ps_malloc(collage::FRAME_BYTES));
        if (!frame || !collage::setupScreen(pack, frame) || !show(frame, SETUP_SIGNATURE)) error = "setup screen failed";
        free(frame);
      } else if (command == "rulers") {
        if (!showRulers()) error = "rulers failed";
      } else if (command == "shot") {
        if (!benchShot()) error = benchFrame ? "transfer stalled" : "nothing drawn yet";
      } else if (command == "panel") {
        benchPanel = rest == "on";
        Serial.printf("panel %s\n", benchPanel ? "driven" : "not driven");
      } else if (command == "page") {
        // The setup page as the portal would serve it, between two marker lines.
        Serial.println("PAGE-BEGIN");
        Serial.println(setupPage(settings, {settings.ssid.length() ? settings.ssid : String("Home Wi-Fi"), "Neighbour"}, {false, batteryLine(), ""}));
        Serial.println("PAGE-END");
      } else if (command == "stations") {
        // stations <postal code> [country]: what "Find stations" would list. Needs Wi-Fi.
        int split = rest.indexOf(' ');
        String zip = split < 0 ? rest : rest.substring(0, split), country = split < 0 ? "us" : rest.substring(split + 1);
        bool networkTime = false;
        float lat = 0, lon = 0;
        std::vector<Station> stations;
        if (!zip.length()) error = "give a postal code";
        else if (!connect(networkTime)) error = "could not join Wi-Fi";
        else if (!nearbyStations(zip, country, lat, lon, stations)) error = "lookup failed";
        else {
          Serial.printf("%u stations around %.3f, %.3f\n", unsigned(stations.size()), lat, lon);
          for (const Station &s : stations) Serial.printf("  %5.1f mi  %s\n", s.miles, s.name.c_str());
        }
      } else if (command == "tiles") {
        // Fetch a few map tiles the way the setup page's map does, and time them.
        bool networkTime = false;
        if (!connect(networkTime)) error = "could not join Wi-Fi";
        else {
          for (int i = 0; i < 6; i++) {
            uint32_t asked = millis();
            int size = relayTile(11, 550 + i % 3, 755 + i / 3, nullptr);
            Serial.printf("  tile %d: %d bytes in %lu ms\n", i + 1, size, millis() - asked);
          }
        }
      } else if (command == "battery") {
        // battery            measure
        // battery <mV>       pretend that reading from now on (0 = no battery)
        // battery real       measure again
        if (rest == "real") battery::pretend() = -1;
        else if (rest.length()) battery::pretend() = rest.toInt();
        int mv = battery::millivolts();
        if (mv) Serial.printf("  battery: %d mV, about %d%%%s\n", mv, battery::percent(mv), battery::pretend() >= 0 ? " (pretend)" : "");
        else Serial.println("  battery: none connected");
      } else if (command == "watch") {
        // watch <seconds>    read the battery every second, as the minute wakes would, to see what a cable does to it
        for (int left = std::max(1L, rest.toInt()); left--; delay(700)) {
          int quick = battery::millivolts(), steady = battery::millivolts(128);
          Serial.printf("  %lu ms: %d mV, steady %d mV\n", millis(), quick, steady);
        }
      } else if (command == "update") {
        // update          look for an update now, however recent the last look
        // update forget   only forget the last look, so the next real wake looks
        Preferences p;
        p.begin("update");
        p.clear();
        p.end();
        bool networkTime = false;
        if (rest == "forget") Serial.println("update: the next wake will look for one");
        else if (!connect(networkTime)) error = "could not join Wi-Fi";
        else {
          checkForUpdate(pack, artNow());   // restarts if it installs anything
          Serial.println("update: nothing newer than what is running");
        }
      } else if (command == "report") {
        // Send a health report and the battery's level now, wherever they go.
        bool networkTime = false;
        if (!report::enabled()) error = "no address: set report <url> or set prometheus <url>";
        else if (WiFi.status() != WL_CONNECTED && !connect(networkTime)) error = "could not join Wi-Fi";
        else {
          levelAtWake = batteryLevel();
          if (settings.prometheus.length() && !report::push()) error = "Prometheus did not take it";
          if (settings.reportUrl.length() && !report::send("asked", settings.size)) error = "the server did not take it";
        }
      } else if (command == "clock") {
        timeval at = {time_t(rest.toInt()), 0};
        if (at.tv_sec < CLOCK_IS_SET) error = "give the time as unix seconds";
        else settimeofday(&at, nullptr);
      } else if (command == "net") {
        // Every access point carrying the saved network, then join and say
        // what the network handed out and what resolves.
        WiFi.mode(WIFI_STA);
        int found = WiFi.scanNetworks();
        for (int i = 0; i < found; i++) {
          if (WiFi.SSID(i) == settings.ssid) {
            Serial.printf("  access point %s: %d dBm, channel %d\n", WiFi.BSSIDstr(i).c_str(), WiFi.RSSI(i), WiFi.channel(i));
          }
        }
        WiFi.scanDelete();
        bool networkTime = false;
        if (!connect(networkTime)) {
          error = "could not join Wi-Fi";
        } else {
          Serial.printf("joined %s: ip %s, gateway %s, rssi %d dBm, channel %d\n", WiFi.BSSIDstr().c_str(),
                        WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(), WiFi.RSSI(), WiFi.channel());
          Serial.printf("dns %s and %s, clock %s\n", WiFi.dnsIP(0).toString().c_str(), WiFi.dnsIP(1).toString().c_str(),
                        networkTime ? "set" : "not set");
          for (const char *host : {"app.birdweather.com", "api.zippopotam.us", "pool.ntp.org", "example.com"}) {
            IPAddress found;
            uint32_t asked = millis();
            bool ok = WiFi.hostByName(host, found);
            Serial.printf("  %s -> %s (%lu ms)\n", host, ok ? found.toString().c_str() : "FAILED", millis() - asked);
          }
        }
      } else if (command == "probe") {
        el133uf1::probe(Serial);
      } else if (command == "portal") {
        Serial.println("serving the setup page on the 'Avian Frame' network; restarts when saved");
        runPortal(settings, {batteryLine(), report::pushProblem(), [] { showRulers(); }, startAgain});
      } else if (command == "home") {
        // The page on the home network, as after a press of the button.
        bool networkTime = false;
        settings.verified = true;
        if (!connect(networkTime)) error = "could not join Wi-Fi";
        else Serial.println(attend() ? "the button was pressed" : "nobody came, or not for a while");
      } else if (command == "clear" || command == "erase") {
        // 'clear' forgets what is on the glass; 'erase' forgets the owner's settings too.
        Preferences p;
        p.begin("state");
        p.clear();
        p.end();
        if (command == "erase") {
          p.begin("settings");
          p.clear();
          p.end();
          settings = Settings();
        }
      } else if (command == "sleep") {
        Serial.println("OK");
        reallySleep();
      } else if (command == "reboot") {
        Serial.println("OK");
        Serial.flush();
        ESP.restart();
      } else {
        error = "unknown command; try 'help'";
      }
      if (error) Serial.printf("ERR %s\n", error);
      else Serial.println("OK");
    }
    delay(10);
  }
}
