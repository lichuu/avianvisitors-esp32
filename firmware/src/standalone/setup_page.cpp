#include "setup_page.h"

namespace {

struct Zone {
  const char *name, *posix;
};
constexpr Zone ZONES[] = {
    {"US Eastern", "EST5EDT,M3.2.0,M11.1.0"},   {"US Central", "CST6CDT,M3.2.0,M11.1.0"},
    {"US Mountain", "MST7MDT,M3.2.0,M11.1.0"},  {"Arizona", "MST7"},
    {"US Pacific", "PST8PDT,M3.2.0,M11.1.0"},   {"Alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Hawaii", "HST10"},                        {"UK / Ireland", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Central Europe", "CET-1CEST,M3.5.0,M10.5.0/3"}, {"UTC", "UTC0"},
};
constexpr int POLL_MINUTES[] = {15, 30, 60, 180, 360};

constexpr char STYLE[] PROGMEM = R"(<meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1">
<title>Avian Frame</title><style>
body{margin:0;background:#efece0;color:#1a1a1c;font:16px/1.45 system-ui,sans-serif}
main{max-width:460px;margin:0 auto;padding:28px 20px 60px}
p.pre{margin:0;font:italic 15px Georgia,serif;color:#a53c38;letter-spacing:.08em}
h1{margin:0 0 20px;font:700 26px Georgia,serif;letter-spacing:.08em;text-transform:uppercase}
h2{margin:26px 0 10px;padding-top:16px;border-top:1px solid #d3cfbf;font:700 13px Georgia,serif;letter-spacing:.12em;text-transform:uppercase}
label{display:block;margin:0 0 14px;font-weight:600}
input[type=text],input[type=password],input[type=number],select{display:block;width:100%;box-sizing:border-box;margin-top:4px;padding:10px;font:inherit;background:#fff;border:1px solid #d3cfbf;border-radius:4px}
label.c{font-weight:400}details{margin:6px 0 14px}summary{cursor:pointer;color:#6d6a5e;margin-bottom:14px}small{display:block;font-weight:400;color:#6d6a5e;margin-top:3px}
.row{display:flex;gap:14px}.row label{flex:1}
button{width:100%;margin-top:12px;padding:13px;font:inherit;border:0;border-radius:4px;background:#1a1a1c;color:#efece0}
</style>)";

String option(const String &value, const String &label, bool selected) {
  return "<option value=\"" + escapeHtml(value) + "\"" + (selected ? " selected>" : ">") + escapeHtml(label) + "</option>";
}

}  // namespace

String escapeHtml(const String &text) {
  String out;
  for (char c : text) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '"') out += "&quot;";
    else out += c;
  }
  return out;
}

bool knownTimezone(const String &posix) {
  if (posix == "auto") return true;
  for (const Zone &zone : ZONES) {
    if (posix == zone.posix) return true;
  }
  return false;
}

String messagePage(const String &heading, const String &html) {
  String page = FPSTR(STYLE);
  page += "<main><p class=pre>Avian Visitors</p><h1>" + heading + "</h1>" + html + "</main>";
  return page;
}

String setupPage(const Settings &s, const std::vector<String> &networks) {
  String html = FPSTR(STYLE);
  html += "<main><p class=pre>Avian Visitors</p><h1>Set up your frame</h1><form method=post action=/save>";

  html += "<h2>Wi-Fi</h2><label>Network<select name=ssid>";
  bool listed = false;
  for (const String &name : networks) {
    listed |= name == s.ssid;
    html += option(name, name, name == s.ssid);
  }
  if (s.ssid.length() && !listed) html += option(s.ssid, s.ssid, true);
  html += "</select></label><label>Or type its name<input type=text name=ssid2 autocapitalize=none>"
          "<small>Only if it is not in the list. The frame needs a 2.4 GHz network.</small></label>"
          "<label>Password<input type=password name=password value=\"" + escapeHtml(s.password) + "\"></label>";

  html += "<h2>Birds</h2><label class=c><input type=radio name=source value=zip" + String(s.useStation ? "" : " checked") +
          "> Birds heard near a postal code</label><div class=row><label>Postal code<input type=text name=zip value=\"" +
          escapeHtml(s.zip) + "\"></label><label>Country<input type=text name=country maxlength=2 value=\"" +
          escapeHtml(s.country) + "\"><small>Two letters, like us or gb.</small></label></div>"
          "<label class=c><input type=radio name=source value=station" + String(s.useStation ? " checked" : "") +
          "> Birds heard by one BirdWeather station</label><label>Station number<input type=text inputmode=numeric "
          "name=station value=\"" + escapeHtml(s.station) +
          "\"><small>The number at the end of the station's page on app.birdweather.com.</small></label>"
          "<label class=c><input type=checkbox name=names" + String(s.names ? " checked" : "") + "> Write each bird's name</label>"
          "<label class=c><input type=checkbox name=eyebrow" + String(s.eyebrow ? " checked" : "") +
          "> Show &ldquo;Avian Visitors&rdquo; above the title</label>";

  html += "<h2>Refresh</h2><label>Look for new birds every<select name=poll>";
  for (int minutes : POLL_MINUTES) {
    String text = minutes < 60 ? String(minutes) + " minutes" : minutes == 60 ? "hour" : String(minutes / 60) + " hours";
    html += option(String(minutes), text, minutes == s.pollMinutes);
  }
  html += "</select><small>Longer is kinder to a battery.</small></label><label>Redraw the picture<select name=redraw>";
  html += option("0", "whenever the birds change", s.redrawMode == Settings::ON_CHANGE);
  html += option("1", "when they change, but not too often", s.redrawMode == Settings::WITH_A_GAP);
  html += option("2", "three times a day: 7 am, noon and 6 pm", s.redrawMode == Settings::THREE_A_DAY);
  html += option("3", "once a day", s.redrawMode == Settings::ONCE_A_DAY);
  html += "</select><small>The screen flickers for about half a minute each time it redraws. The button on the "
          "back always redraws straight away.</small></label><div class=row><label>Not too often: hours apart"
          "<input type=number name=redrawGap min=1 max=24 value=" + String(s.redrawGapHours) +
          "></label><label>Once a day: at (hour)<input type=number name=redrawHour min=0 max=23 value=" +
          String(s.redrawHour) + "></label></div>"
          "<details><summary>More options</summary><label>Time zone<select name=timezone>";
  html += option("auto", "Automatic", s.timezone == "auto");
  for (const Zone &zone : ZONES) html += option(zone.posix, zone.name, s.timezone == zone.posix);
  html += "</select></label><div class=row><label>Quiet from (hour)<input type=number name=quietStart min=0 max=23 value=" +
          String(s.quietStart) + "></label><label>until (hour)<input type=number name=quietEnd min=0 max=23 value=" +
          String(s.quietEnd) + "></label></div><small>No redraws during quiet hours; the same hour twice turns this off.</small>"
          "<label class=c style=margin-top:14px><input type=checkbox name=upsideDown" +
          String(s.upsideDown ? " checked" : "") + "> The picture is upside down</label>"
          "<label class=c><input type=checkbox name=mat" + String(s.mat ? " checked" : "") +
          "> The frame has its mat in<small>Untick to draw right to the panel's edges.</small></label></details>";

  html += "<button>Save and show my birds</button></form></main>";
  return html;
}
