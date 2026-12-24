#include "setup_page.h"

#include "art_sets.h"
#include "version.h"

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
p.status{margin:0 0 6px;color:#6d6a5e}h1+p.status{margin-top:-12px}p.status+button{margin-top:8px}
button.second{margin:0 0 14px;background:none;color:#1a1a1c;border:1px solid #1a1a1c}
#found{margin:0 0 10px;color:#6d6a5e}#map .view{position:relative;overflow:hidden;background:#e4e1d5;border:1px solid #d3cfbf;border-radius:6px}
#map img{position:absolute;width:256px;height:256px}#map svg{position:absolute;inset:0;width:100%;height:100%}
#map circle.s{fill:#1a1a1c;stroke:#fff;stroke-width:2}#map circle.on{fill:#a53c38}
#map .zoom{position:absolute;top:8px;right:8px;display:flex;flex-direction:column;gap:6px}
#map .zoom button{width:40px;height:40px;margin:0;padding:0;font-size:22px;line-height:1;background:#fff;color:#1a1a1c;border:1px solid #9a968a}
#list button{display:flex;justify-content:space-between;gap:10px;margin:6px 0 0;padding:10px;background:#fff;color:#1a1a1c;border:1px solid #d3cfbf;text-align:left}
#list button.on{border-color:#a53c38;box-shadow:inset 0 0 0 1px #a53c38}#list small{margin:0;white-space:nowrap}
</style>)";

// "Find stations": the phone is on the frame's own network and cannot reach
// the internet, so the frame joins the home Wi-Fi itself, asks BirdWeather,
// and hands the answer back; the map's tiles come through the frame too. Joining can move the frame's network to another
// channel and drop the phone for a moment, so the page asks, then keeps
// polling until the answer is there.
constexpr char STATION_PICKER[] PROGMEM = R"(<script>
(function () {
  var form = document.forms[0], find = document.getElementById('find'), found = document.getElementById('found');
  var map = document.getElementById('map'), list = document.getElementById('list'), stations = [], waiting = 0;
  var home = !!document.getElementById('update');
  function say(text) { found.hidden = false; found.textContent = text; }
  function choose(id) {
    form.station.value = id;
    form.source.value = 'station';
    [].forEach.call(document.querySelectorAll('[data-id]'), function (el) { el.classList.toggle('on', el.dataset.id === id); });
  }
  // A real map: OpenStreetMap tiles, fetched through the frame, with the
  // stations on top. Web Mercator: world pixels at a zoom level.
  var zoom = 11, last = null, SIZE = 768;
  function world(lat, lon, z) {
    var n = 256 * Math.pow(2, z), s = Math.sin(lat * Math.PI / 180);
    return [(lon + 180) / 360 * n, (0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI)) * n];
  }
  function render() {
    var data = last, view = map.clientWidth || 320, half = view / 2, c = world(data.lat, data.lon, zoom);
    var html = '<div class=view style="height:' + view + 'px">';
    for (var tx = Math.floor((c[0] - half) / 256); tx <= Math.floor((c[0] + half) / 256); tx++) {
      for (var ty = Math.floor((c[1] - half) / 256); ty <= Math.floor((c[1] + half) / 256); ty++) {
        html += '<img alt="" src="/tile?z=' + zoom + '&x=' + tx + '&y=' + ty + '" style="left:' +
                (tx * 256 - c[0] + half) + 'px;top:' + (ty * 256 - c[1] + half) + 'px">';
      }
    }
    html += '<svg viewBox="0 0 ' + view + ' ' + view + '"><path d="M' + (half - 7) + ' ' + half + 'h14M' + half + ' ' + (half - 7) +
            'v14" stroke=#a53c38 stroke-width=3 />';
    stations.forEach(function (s) {
      var p = world(s.lat, s.lon, zoom), x = p[0] - c[0] + half, y = p[1] - c[1] + half;
      if (x < -8 || y < -8 || x > view + 8 || y > view + 8) return;
      html += '<circle class=s data-id="' + s.id + '" cx=' + x + ' cy=' + y + ' r=6 />' +
              '<circle data-pick="' + s.id + '" cx=' + x + ' cy=' + y + ' r=15 fill=transparent />';
    });
    html += '</svg><div class=zoom><button type=button data-zoom=1 aria-label="Zoom in">+</button>' +
            '<button type=button data-zoom=-1 aria-label="Zoom out">&minus;</button></div></div>' +
            '<small>Map &copy; OpenStreetMap contributors. It loads through the frame, a tile at a time.</small>';
    map.innerHTML = html;
    if (form.station.value) choose(form.station.value);
  }
  function draw(data) {
    stations = data.stations;
    last = data;
    if (!stations.length) { say('No BirdWeather stations have been heard from near there this week.'); return; }
    // Start close enough to tell the nearest few apart.
    var near = stations[Math.min(stations.length, 6) - 1].miles;
    zoom = near < 1.5 ? 13 : near < 3 ? 12 : near < 6 ? 11 : near < 12 ? 10 : 9;
    render();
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
    var el = e.target.closest ? e.target.closest('[data-pick],[data-zoom]') : null;
    if (!el) return;
    if (el.dataset.pick) choose(el.dataset.pick);
    else { zoom = Math.max(7, Math.min(15, zoom + +el.dataset.zoom)); render(); }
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
    if (++waiting > 40) { find.disabled = false; say('The frame did not answer. ' + (home ? 'Press the button on its back' : 'Check you are still on the Avian Frame network') + ' and try again.'); return; }
    setTimeout(poll, 1500);
  }
  find.addEventListener('click', function () {
    var ssid = form.ssid2.value.trim() || form.ssid.value, zip = form.zip.value.trim();
    if (!ssid || !zip) { say('Choose your Wi-Fi and enter a postal code first.'); return; }
    find.disabled = true; waiting = 0; map.textContent = ''; list.textContent = '';
    say(home ? 'Asking BirdWeather.' : 'Joining your Wi-Fi and asking BirdWeather. This takes about twenty seconds, and your phone may drop off the Avian Frame network for a moment.');
    var x = new XMLHttpRequest(), body = ['ssid=' + encodeURIComponent(ssid), 'password=' + encodeURIComponent(form.password.value),
      'zip=' + encodeURIComponent(zip), 'country=' + encodeURIComponent(form.country.value)].join('&');
    x.timeout = 4000; x.onload = x.onerror = x.ontimeout = again;
    x.open('POST', '/stations'); x.setRequestHeader('Content-Type', 'application/x-www-form-urlencoded'); x.send(body);
  });
})();
</script>)";

// "Check for updates": the frame does not answer while it looks, so ask until it does.
constexpr char UPDATE_BUTTON[] PROGMEM = R"(<script>
(function () {
  var button = document.getElementById('update'), text = document.getElementById('updates'), tries = 0;
  function show(state) {
    if (state.state === 'done') { text.textContent = ', ' + state.text; button.disabled = false; button.textContent = 'Check for updates'; }
    else if (state.state === 'installing') { button.hidden = true; text.textContent = '. Installing an update: the frame will restart and redraw in a few minutes.'; }
    else again();
  }
  function again() {
    if (++tries > 30) { button.disabled = false; button.textContent = 'Check for updates'; text.textContent = '. The frame did not answer. Press the button on its back and try again.'; return; }
    setTimeout(function () { ask('GET'); }, 1000);
  }
  function ask(method) {
    var x = new XMLHttpRequest();
    x.timeout = 4000;
    x.onload = function () { var state; try { state = JSON.parse(x.responseText); } catch (e) { state = {}; } show(state); };
    x.onerror = x.ontimeout = again;
    x.open(method, '/update'); x.send();
  }
  button.onclick = function () { tries = 0; button.disabled = true; button.textContent = 'Checking'; ask('POST'); };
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

String setupPage(const Settings &s, const std::vector<String> &networks, const PageStatus &status) {
  String html = FPSTR(STYLE);
  html += String("<main><p class=pre>Avian Visitors</p><h1>") + (status.atHome ? "Your frame" : "Set up your frame") + "</h1>";
  if (status.battery.length()) html += "<p class=status>" + escapeHtml(status.battery) + "</p>";
  html += String("<p class=status>Version ") + VERSION + "<span id=updates>" +
          (status.updates.length() ? ", " + escapeHtml(status.updates) : String()) + "</span></p>";
  if (status.atHome) html += "<button type=button id=update class=second>Check for updates</button>";
  html += "<form method=post action=/save>";

  html += "<h2>Wi-Fi</h2><label>Network<select name=ssid>";
  bool listed = false;
  for (const String &name : networks) {
    listed |= name == s.ssid;
    html += option(name, name, name == s.ssid);
  }
  if (s.ssid.length() && !listed) html += option(s.ssid, s.ssid, true);
  // The box for typing a name stays folded away. Left in the open it sits
  // between the list and the password, and a phone's keyboard moves into it
  // on its own (as the "next" field, and as a login's user name).
  html += "</select><small>The frame needs a 2.4 GHz network.</small></label>"
          "<label>Password<input type=password name=password autocomplete=off autocapitalize=none "
          "autocorrect=off spellcheck=false>" +
          String(s.password.length() ? "<small>Leave empty to keep the saved one.</small>" : "") + "</label>"
          "<details><summary>My network is not in the list</summary><label>Its name<input type=text name=ssid2 "
          "autocomplete=off autocapitalize=none autocorrect=off spellcheck=false></label></details>";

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
          "> Show &ldquo;Avian Visitors&rdquo; above the title</label><label>Picture size<select name=size>";
  bool usual = false;
  for (int percent = Settings::SMALLEST; percent <= Settings::LARGEST; percent += 10) {
    usual |= percent == s.size;
    html += option(String(percent), String(percent) + "%", percent == s.size);
  }
  if (!usual) html += option(String(s.size), String(s.size) + "%", true);
  html += "</select></label>";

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
          "> The frame has its mat in<small>Untick to draw right to the panel's edges.</small></label>"
          "<label>Battery size (mAh)<input type=number name=batteryMah min=500 max=30000 value=" + String(s.batteryMah) +
          "><small>Printed on the battery. Used to say how long charging will take.</small></label>"
          "<label>Send the battery level to Prometheus<input type=text name=prometheus autocapitalize=none autocorrect=off "
          "spellcheck=false placeholder=\"nowhere\" value=\"" + escapeHtml(s.prometheus) + "\"><small>" +
          (status.prometheus.length() ? "<b>" + escapeHtml(status.prometheus) + "</b>" : String("Its address, like http://192.168.1.20:9090.")) +
          " It has to accept remote writes.</small></label>"
          "<label>Send status reports to<input type=text name=reportUrl autocapitalize=none autocorrect=off "
          "spellcheck=false placeholder=\"nowhere\" value=\"" + escapeHtml(s.reportUrl) + "\"></label>";
  if (ART_SETS[0].key) {
    html += "<label>Artwork<select name=art>";
    html += option("", "Japanese Woodblock: Western North America (built in)", !s.art.length());
    bool listed = !s.art.length();
    for (const ArtSet *set = ART_SETS; set->key; set++) {
      html += option(set->key, set->name, s.art == set->key);
      listed |= s.art == set->key;
    }
    if (!listed) html += option(s.art.c_str(), "The set this frame has now", true);
    html += "</select><small>The frame downloads a new set after you save, which takes a few minutes. Sets that "
            "add birds draw the rest in the built-in art; a set for another region holds that region's birds only."
            "</small></label>";
    html += "<label>Holiday artwork, December 18 to 31<select name=holidayArt>";
    html += option(Settings::AUTOMATIC, "Santa hats", s.holidayArt == Settings::AUTOMATIC);
    html += option("", "Off", !s.holidayArt.length());
    for (const ArtSet *set = ART_SETS; set->key; set++) {
      if (!strncmp(set->key, "holiday-", 8) && strcmp(set->key, Settings::SANTA_HATS)) html += option(set->key, set->name, s.holidayArt == set->key);
    }
    html += "</select><small>The usual artwork comes back on New Year's Day. If you chose another set above, pick its holiday version here.</small></label>";
  }
  // The four ruler readings, in ruler units; empty until the owner has measured.
  auto reading = [&](const char *label, const char *name, int pixels) {
    return String("<label>") + label + "<input type=number step=0.5 min=0 max=160 name=" + name +
           (s.aligned() ? " value=" + String(pixels / 10.0f, 1) : String()) + "></label>";
  };
  html += String("<p style=margin-bottom:6px><b>Centre the picture in the mat</b></p>") + "<small style=margin-bottom:10px>If the "
          "picture sits off-centre in the mat's window, draw the rulers, then type in the number where each edge "
          "of the mat crosses a ruler. Halves are fine. The next picture has a thin line round it that should sit evenly just inside the mat; it goes at the following redraw. Empty all four to go back to the usual place.</small>"
          "<button type=button id=rulers class=second>Draw the rulers on the frame</button><div class=row>" +
          reading("Left", "matLeft", s.matLeft) + reading("Right", "matRight", s.matRight) + "</div><div class=row>" +
          reading("Top", "matTop", s.matTop) + reading("Bottom", "matBottom", s.matBottom) + "</div></details>";

  html += "<button>Save and show my birds</button></form></main>";
  html += FPSTR(STATION_PICKER);
  if (status.atHome) html += FPSTR(UPDATE_BUTTON);
  html += "<script>document.getElementById('rulers').onclick=function(){var b=this;b.disabled=true;"
          "b.textContent='Drawing: about half a minute';fetch('/rulers',{method:'POST'});"
          "setTimeout(function(){b.disabled=false;b.textContent='Draw the rulers on the frame'},40000)}</script>";
  return html;
}
