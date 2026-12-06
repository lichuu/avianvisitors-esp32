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
button.second{margin:0 0 14px;background:none;color:#1a1a1c;border:1px solid #1a1a1c}
#found{margin:0 0 10px;color:#6d6a5e}#map svg{display:block;width:100%;background:#f7f5ec;border:1px solid #d3cfbf;border-radius:6px}
#map text{font:11px system-ui,sans-serif;fill:#6d6a5e}#map circle.s{fill:#1a1a1c}#map circle.on{fill:#a53c38}
#list button{display:flex;justify-content:space-between;gap:10px;margin:6px 0 0;padding:10px;background:#fff;color:#1a1a1c;border:1px solid #d3cfbf;text-align:left}
#list button.on{border-color:#a53c38;box-shadow:inset 0 0 0 1px #a53c38}#list small{margin:0;white-space:nowrap}
</style>)";

// "Find stations": the phone is on the frame's own network and cannot reach
// the internet, so the frame joins the home Wi-Fi itself, asks BirdWeather,
// and hands the answer back. Joining can move the frame's network to another
// channel and drop the phone for a moment, so the page asks, then keeps
// polling until the answer is there.
constexpr char STATION_PICKER[] PROGMEM = R"(<script>
(function () {
  var form = document.forms[0], find = document.getElementById('find'), found = document.getElementById('found');
  var map = document.getElementById('map'), list = document.getElementById('list'), stations = [], waiting = 0;
  function say(text) { found.hidden = false; found.textContent = text; }
  function choose(id) {
    form.station.value = id;
    form.source.value = 'station';
    [].forEach.call(document.querySelectorAll('[data-id]'), function (el) { el.classList.toggle('on', el.dataset.id === id); });
  }
  function draw(data) {
    stations = data.stations;
    if (!stations.length) { say('No BirdWeather stations have been heard from near there this week.'); return; }
    var reach = Math.max(2, stations[stations.length - 1].miles) * 1.12, c = 160, scale = 150 / reach, k = Math.cos(data.lat * Math.PI / 180);
    var ring = reach > 30 ? 20 : reach > 12 ? 10 : reach > 6 ? 5 : 2, svg = '<svg viewBox="0 0 320 320">';
    for (var r = ring; r < reach; r += ring) {
      svg += '<circle cx=' + c + ' cy=' + c + ' r=' + (r * scale) + ' fill=none stroke=#d3cfbf />' +
             '<text x=' + (c + 3) + ' y=' + (c - r * scale - 3) + '>' + r + ' mi</text>';
    }
    svg += '<path d="M' + (c - 6) + ' ' + c + 'h12M' + c + ' ' + (c - 6) + 'v12" stroke=#a53c38 stroke-width=2 />';
    stations.forEach(function (s) {
      var x = c + (s.lon - data.lon) * 69 * k * scale, y = c - (s.lat - data.lat) * 69 * scale;
      svg += '<circle class=s data-id="' + s.id + '" cx=' + x + ' cy=' + y + ' r=5 />' +
             '<circle data-pick="' + s.id + '" cx=' + x + ' cy=' + y + ' r=14 fill=transparent />';
    });
    map.innerHTML = svg + '</svg>';
    list.textContent = '';
    stations.forEach(function (s) {
      var b = document.createElement('button'), miles = document.createElement('small');
      b.type = 'button'; b.dataset.id = s.id; b.dataset.pick = s.id;
      b.textContent = s.name || 'Station ' + s.id;
      miles.textContent = (s.miles < 10 ? s.miles.toFixed(1) : Math.round(s.miles)) + ' mi';
      b.appendChild(miles); list.appendChild(b);
    });
    say(stations.length + ' stations heard from this week. The cross is the postal code; tap a dot or a name.');
    if (form.station.value) choose(form.station.value);
  }
  document.addEventListener('click', function (e) {
    var el = e.target.closest ? e.target.closest('[data-pick]') : null;
    if (el) choose(el.dataset.pick);
  });
  function poll() {
    var x = new XMLHttpRequest();
    x.timeout = 4000;
    x.onload = function () {
      var data; try { data = JSON.parse(x.responseText); } catch (e) { data = { state: 'working' }; }
      if (data.state === 'done') { find.disabled = false; if (data.error) say(data.error); else draw(data); }
      else again();
    };
    x.onerror = x.ontimeout = again;
    x.open('GET', '/stations'); x.send();
  }
  function again() {
    if (++waiting > 40) { find.disabled = false; say('The frame did not answer. Check you are still on the Avian Frame network and try again.'); return; }
    setTimeout(poll, 1500);
  }
  find.addEventListener('click', function () {
    var ssid = form.ssid2.value.trim() || form.ssid.value, zip = form.zip.value.trim();
    if (!ssid || !zip) { say('Choose your Wi-Fi and enter a postal code first.'); return; }
    find.disabled = true; waiting = 0; map.textContent = ''; list.textContent = '';
    say('Joining your Wi-Fi and asking BirdWeather. This takes about twenty seconds, and your phone may drop off the Avian Frame network for a moment.');
    var x = new XMLHttpRequest(), body = ['ssid=' + encodeURIComponent(ssid), 'password=' + encodeURIComponent(form.password.value),
      'zip=' + encodeURIComponent(zip), 'country=' + encodeURIComponent(form.country.value)].join('&');
    x.timeout = 4000; x.onload = x.onerror = x.ontimeout = again;
    x.open('POST', '/stations'); x.setRequestHeader('Content-Type', 'application/x-www-form-urlencoded'); x.send(body);
  });
})();
</script>)";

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
          "\"><small>The number at the end of the station's page on app.birdweather.com, or pick one below.</small></label>"
          "<button type=button id=find class=second>Find stations near this postal code</button>"
          "<p id=found hidden></p><div id=map></div><div id=list></div>"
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
  html += FPSTR(STATION_PICKER);
  return html;
}
