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
  int size = 100;       // the picture's size, in percent of the usual
  static constexpr int SMALLEST = 70, LARGEST = 120;
  bool mat = true;      // the frame has its mat in; false draws to the panel's edges
  // Where the mat's window sits over the panel, in pixels, read off the
  // alignment rulers. All zero: not measured, so the window is taken to be
  // where the printed sheet puts it.
  int matLeft = 0, matRight = 0, matTop = 0, matBottom = 0;
  bool matCheck = false;  // the next picture outlines that window, once, so the owner can see it is right
  String art;  // the illustration set to draw with (a key from art_sets.h); empty for the built-in art
  // The set to draw with over the holidays instead: Santa hats by default, if
  // the frame has the built-in art. Empty for no change.
  static constexpr char AUTOMATIC[] = "auto", SANTA_HATS[] = "holiday-woodblock";
  String holidayArt = AUTOMATIC;
  String timezone = "auto";                    // "auto", or a POSIX TZ the owner chose
  int quietStart = 0, quietEnd = 0;            // local hours; equal = no quiet hours
  int pollMinutes = 30;
  // How often the picture may change. A redraw flickers for half a minute, so
  // in a living room "whenever the birds change" can be too often.
  enum Redraw { ON_CHANGE = 0, WITH_A_GAP = 1, THREE_A_DAY = 2, ONCE_A_DAY = 3 };
  int redrawMode = WITH_A_GAP;
  int redrawGapHours = 3;   // WITH_A_GAP: at least this long between redraws
  int redrawHour = 7;       // ONCE_A_DAY: the local hour
  bool upsideDown = false;
  int batteryMah = 8000;    // the battery's size, for saying how long charging will take
  String reportUrl;         // where to send health reports (report.h); empty for nowhere
  String prometheus;        // where to send the battery's level (report.h); empty for nowhere
  bool verified = false;  // these Wi-Fi details have connected at least once

  // An address as the owner types it: "192.168.1.20:9090" will do. Empty if it is not one.
  static String webAddress(String typed) {
    typed.trim();
    if (!typed.length() || typed.startsWith("http://") || typed.startsWith("https://")) return typed;
    return typed.indexOf("://") < 0 && typed.indexOf(' ') < 0 ? "http://" + typed : String();
  }

  bool aligned() const { return matRight > matLeft; }

  // Takes the four ruler readings (ruler units, as the owner types them).
  // Anything that cannot be a mat's window clears the alignment.
  void align(float left, float right, float top, float bottom) {
    matLeft = lroundf(left * 10), matRight = lroundf(right * 10);
    matTop = lroundf(top * 10), matBottom = lroundf(bottom * 10);
    bool sane = matLeft >= 0 && matRight <= 1200 && matTop >= 0 && matBottom <= 1600 &&
                matRight - matLeft >= 400 && matBottom - matTop >= 560;
    if (!sane) matLeft = matRight = matTop = matBottom = 0;
  }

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
    size = p.getInt("size", 100);
    mat = p.getBool("mat", true);
    matLeft = p.getInt("matLeft", 0);
    matRight = p.getInt("matRight", 0);
    matTop = p.getInt("matTop", 0);
    matBottom = p.getInt("matBottom", 0);
    matCheck = p.getBool("matCheck", false);
    art = p.getString("art", "");
    holidayArt = p.getString("holidayArt", holidayArt);
    timezone = p.getString("timezone", timezone);
    quietStart = p.getInt("quietStart", 0);
    quietEnd = p.getInt("quietEnd", 0);
    pollMinutes = p.getInt("pollMinutes", 30);
    redrawMode = p.getInt("redrawMode", redrawMode);
    redrawGapHours = p.getInt("redrawGap", redrawGapHours);
    redrawHour = p.getInt("redrawHour", redrawHour);
    upsideDown = p.getBool("upsideDown", false);
    batteryMah = p.getInt("batteryMah", batteryMah);
    reportUrl = p.getString("reportUrl", reportUrl);
    prometheus = p.getString("prometheus", prometheus);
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
    p.putInt("size", size);
    p.putBool("mat", mat);
    p.putInt("matLeft", matLeft);
    p.putInt("matRight", matRight);
    p.putInt("matTop", matTop);
    p.putInt("matBottom", matBottom);
    p.putBool("matCheck", matCheck);
    p.putString("art", art);
    p.putString("holidayArt", holidayArt);
    p.putString("timezone", timezone);
    p.putInt("quietStart", quietStart);
    p.putInt("quietEnd", quietEnd);
    p.putInt("pollMinutes", pollMinutes);
    p.putInt("redrawMode", redrawMode);
    p.putInt("redrawGap", redrawGapHours);
    p.putInt("redrawHour", redrawHour);
    p.putBool("upsideDown", upsideDown);
    p.putInt("batteryMah", batteryMah);
    p.putString("reportUrl", reportUrl);
    p.putString("prometheus", prometheus);
    p.putBool("verified", verified);
  }
};
