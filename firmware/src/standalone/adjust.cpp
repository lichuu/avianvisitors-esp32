#include "adjust.h"

bool adjust(Settings &settings, JsonObjectConst wish, bool atHome, String &error) {
  Settings next = settings;
  for (JsonPairConst change : wish) {
    String name = change.key().c_str();
    JsonVariantConst value = change.value();
    if (name == "size" && value.is<int>() && value.as<int>() >= Settings::SMALLEST && value.as<int>() <= Settings::LARGEST) {
      next.size = value.as<int>();
    } else if (name == "names" && value.is<bool>()) {
      next.names = value.as<bool>();
    } else if (name == "eyebrow" && value.is<bool>()) {
      next.eyebrow = value.as<bool>();
    } else if (name == "mat" && value.isNull()) {
      next.align(0, 0, 0, 0);
    } else if (name == "mat" && value.is<JsonArrayConst>() && value.size() == 4) {
      next.align(value[0] | 0.0f, value[1] | 0.0f, value[2] | 0.0f, value[3] | 0.0f);
      if (!next.aligned()) {
        error = "mat: not a window on this screen";
        return false;
      }
    } else if ((name == "reports" || name == "prometheus") && atHome && value.is<const char *>()) {
      String typed = value.as<const char *>(), address = Settings::webAddress(typed);
      if (typed.length() && !address.length()) {
        error = name + ": not a web address";
        return false;
      }
      (name == "reports" ? next.reportUrl : next.prometheus) = address;
    } else {
      error = name == "size" ? String("size: a whole number from ") + Settings::SMALLEST + " to " + Settings::LARGEST
                             : name.substring(0, 24) + ": not a setting, or not a value it takes";
      return false;
    }
  }
  settings = next;
  return true;
}

void describe(const Settings &settings, JsonObject out) {
  out["size"] = settings.size;
  out["names"] = settings.names;
  out["eyebrow"] = settings.eyebrow;
  if (settings.aligned()) {
    JsonArray mat = out["mat"].to<JsonArray>();
    for (int edge : {settings.matLeft, settings.matRight, settings.matTop, settings.matBottom}) mat.add(edge / 10.0);
  } else {
    out["mat"] = nullptr;
  }
}
