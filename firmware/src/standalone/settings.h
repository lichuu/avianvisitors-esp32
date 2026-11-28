// What the owner chose on the setup page, kept in flash.
#pragma once

#include <Arduino.h>
#include <Preferences.h>

struct Settings {
  String ssid, password;
  bool useStation = false;  // follow one BirdWeather station instead of a postal code
  String zip, country = "us", station;
  bool names = true;
  bool eyebrow = true;  // the small "Avian Visitors" line above the headline
  bool mat = true;      // the frame has its A5 mat in; false draws to the panel's edges
  String timezone = "auto";                    // "auto", or a POSIX TZ the owner chose
  int quietStart = 0, quietEnd = 0;            // local hours; equal = no quiet hours
  int pollMinutes = 30;
  bool upsideDown = false;
  bool verified = false;  // these Wi-Fi details have connected at least once

  bool complete() const { return ssid.length() && (useStation ? station.length() : zip.length()); }

  void load() {
    Preferences p;
    p.begin("settings", true);
    ssid = p.getString("ssid", "");
    password = p.getString("password", "");
    useStation = p.getBool("useStation", false);
    zip = p.getString("zip", "");
    country = p.getString("country", country);
    station = p.getString("station", "");
    names = p.getBool("names", true);
    eyebrow = p.getBool("eyebrow", true);
    mat = p.getBool("mat", true);
    timezone = p.getString("timezone", timezone);
    quietStart = p.getInt("quietStart", 0);
    quietEnd = p.getInt("quietEnd", 0);
    pollMinutes = p.getInt("pollMinutes", 30);
    upsideDown = p.getBool("upsideDown", false);
    verified = p.getBool("verified", false);
  }

  void save() const {
    Preferences p;
    p.begin("settings");
    p.putString("ssid", ssid);
    p.putString("password", password);
    p.putBool("useStation", useStation);
    p.putString("zip", zip);
    p.putString("country", country);
    p.putString("station", station);
    p.putBool("names", names);
    p.putBool("eyebrow", eyebrow);
    p.putBool("mat", mat);
    p.putString("timezone", timezone);
    p.putInt("quietStart", quietStart);
    p.putInt("quietEnd", quietEnd);
    p.putInt("pollMinutes", pollMinutes);
    p.putBool("upsideDown", upsideDown);
    p.putBool("verified", verified);
  }
};
