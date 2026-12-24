#include "update.h"

#include <Arduino.h>

#if !__has_include("update_config.h")

Looked checkForUpdate(const uint8_t *, const char *, bool, const std::function<void()> &) { return Looked::NOTHING_NEW; }
void tryAgain() {}
void checkSoon() {}
bool artworkDue(const char *) { return false; }
bool updatesReachable() { return true; }
const char *updateUrl() { return ""; }

#else

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <MD5Builder.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <collage.h>
#include <esp_partition.h>
#include <mbedtls/base64.h>

#include "signature.h"
#include "update_config.h"

namespace {

// The least time between two looks for an update. The frame goes online about
// every half hour in the day unless its owner chose otherwise.
constexpr int64_t CHECK_SECONDS = 25 * 60;
constexpr int MAX_TRIES = 3;

// The connection is encrypted but its certificate is not checked: what makes
// a download trustworthy is the signed manifest and the digests it carries.
struct Download {
  WiFiClientSecure tls;
  HTTPClient http;
  int size = -1;
  explicit Download(const String &file) {
    tls.setInsecure();
    http.setTimeout(20000);
    if (http.begin(tls, String(UPDATE_URL) + "/" + file) && http.GET() == HTTP_CODE_OK) size = http.getSize();
  }
  ~Download() { http.end(); }
  bool ok() const { return size >= 0; }
};

bool fetchText(const char *file, String &text) {
  Download d(file);
  if (!d.ok() || d.size > 32768) return false;
  text = d.http.getString();
  return true;
}

bool fetchManifest(JsonDocument &manifest) {
  String text, encoded;
  if (!fetchText("manifest.json", text) || !fetchText("manifest.sig", encoded)) return false;
  encoded.trim();
  uint8_t signature[128];
  size_t length = 0;
  if (mbedtls_base64_decode(signature, sizeof signature, &length, reinterpret_cast<const uint8_t *>(encoded.c_str()),
                            encoded.length()) != 0 ||
      !signedBy(UPDATE_PUBLIC_KEY, reinterpret_cast<const uint8_t *>(text.c_str()), text.length(), signature, length)) {
    Serial.println("update: manifest signature is not valid; ignoring it");
    return false;
  }
  return !deserializeJson(manifest, text);
}

// Reads the whole body in chunks, giving each to `sink`. False on a short
// read or if `sink` refuses a chunk.
template <typename Sink>
bool readBody(Download &d, size_t size, Sink sink) {
  static uint8_t chunk[4096];
  WiFiClient *stream = d.http.getStreamPtr();
  size_t done = 0;
  uint32_t lastData = millis();
  while (done < size && millis() - lastData < 30000) {
    int n = stream->read(chunk, min(sizeof chunk, size - done));
    if (n > 0) {
      if (!sink(chunk, size_t(n), done)) return false;
      done += n;
      lastData = millis();
    } else if (!stream->connected() && !stream->available()) {
      break;
    } else {
      delay(1);
    }
  }
  return done == size;
}

// False if there was something to install and it did not go in. If it does,
// this does not return.
bool installFirmware(JsonVariant entry, const char *version, const Installing &installing) {
  String md5 = entry["md5"] | "";
  size_t size = entry["size"] | 0;
  Preferences state;
  state.begin("update");
  // Each build gets a few tries, so one that will not install, or that had to
  // be sent back, cannot loop for ever.
  if (md5.length() != 32 || md5 == ESP.getSketchMD5()) return true;
  int tries = md5 == state.getString("tried", "") ? state.getInt("tries", 1) : 0;
  if (tries >= MAX_TRIES) return false;
  state.putString("tried", md5);
  state.putInt("tries", tries + 1);
  Serial.printf("update: installing firmware %s\n", md5.c_str());
  if (installing) installing(String("Updating to ") + version);
  Download d(entry["file"] | "");
  if (!d.ok() || size_t(d.size) != size) {
    state.putInt("tries", tries);  // the network's doing, not this build's
    return false;
  }
  if (!Update.begin(size)) return false;
  Update.setMD5(md5.c_str());
  bool written = readBody(d, size, [](uint8_t *data, size_t n, size_t) { return Update.write(data, n) == n; });
  if (written && Update.end()) ESP.restart();
  if (!written) state.putInt("tries", tries);
  Update.abort();
  Serial.printf("update: firmware not installed: %s\n", Update.errorString());
  return false;
}

// There is only room for one pack, so this replaces it in place. If it is cut
// short the frame has no artwork until the next wake, which finds the pack
// unreadable and comes straight back here.
// Returns as installFirmware() does.
bool installPack(JsonVariant entry, const uint8_t *pack, const Installing &installing) {
  String id = entry["id"] | "", md5 = entry["md5"] | "";
  size_t size = entry["size"] | 0;
  if ((entry["format"] | 0) != collage::PACK_FORMAT || id.length() != 32) return true;
  if (pack) {
    char have[33];
    for (int i = 0; i < 16; i++) snprintf(have + i * 2, 3, "%02x", collage::packId(pack)[i]);
    if (id == have) return true;
  }
  const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "assets");
  if (!part || size == 0 || size > part->size) return true;
  if (installing) installing("Fetching new artwork");
  Download d(entry["file"] | "");
  if (!d.ok() || size_t(d.size) != size) return false;
  Serial.printf("update: installing artwork %s\n", id.c_str());
  // Erase a megabyte at a time so the watchdog sees the task breathe.
  constexpr size_t STEP = 1 << 20;
  size_t erase = (size + SPI_FLASH_SEC_SIZE - 1) / SPI_FLASH_SEC_SIZE * SPI_FLASH_SEC_SIZE;
  for (size_t at = 0; at < erase; at += STEP) {
    if (esp_partition_erase_range(part, at, min(STEP, erase - at)) != ESP_OK) return false;
    delay(1);
  }
  MD5Builder digest;
  digest.begin();
  bool written = readBody(d, size, [&](uint8_t *data, size_t n, size_t at) {
    digest.add(data, n);
    return esp_partition_write(part, at, data, n) == ESP_OK;
  });
  digest.calculate();
  if (!written || digest.toString() != md5) {
    // Leave no half-pack that could pass for a whole one.
    esp_partition_erase_range(part, 0, SPI_FLASH_SEC_SIZE);
    Serial.println("update: artwork download failed; will retry at the next wake");
  } else {
    Preferences state;
    state.begin("state");
    state.putBool("newArt", true);  // worth a redraw: see run()
  }
  ESP.restart();
  return false;
}

}  // namespace

const char *updateUrl() { return UPDATE_URL; }

void checkSoon() {
  Preferences state;
  state.begin("update");
  state.remove("checked");
}

void tryAgain() {
  Preferences state;
  state.begin("update");
  state.remove("tried");
}

bool artworkDue(const char *art) {
  Preferences state;
  state.begin("update", true);
  return state.getString("art", "") != art;
}

bool updatesReachable() {
  JsonDocument manifest;
  return fetchManifest(manifest);
}

Looked checkForUpdate(const uint8_t *pack, const char *art, bool asked, const Installing &installing) {
  Preferences state;
  state.begin("update");
  int64_t now = time(nullptr);
  if (pack && !asked && !artworkDue(art) && now - state.getLong64("checked", 0) < CHECK_SECONDS) return Looked::NOT_YET;
  state.putLong64("checked", now);
  state.end();
  JsonDocument manifest;
  if (!fetchManifest(manifest)) {
    Serial.println("update: no manifest to be had");
    return Looked::NO_ANSWER;
  }
  Serial.printf("update: manifest offers version %s\n", manifest["version"] | "?");
  // Firmware first: a new pack format needs the firmware that reads it.
  bool fine = !pack || installFirmware(manifest["firmware"], manifest["version"] | "a new version", installing);
  state.begin("update");
  state.putString("art", art);
  state.end();
  JsonVariant artwork = manifest["assets"];
  if (art && *art) {
    artwork = manifest["art"][art];
    // A set the feed has dropped: keep the pack the frame has rather than
    // swap the owner's choice for the built-in art.
    if (artwork.isNull()) {
      if (pack) return fine ? Looked::NOTHING_NEW : Looked::FAILED;
      artwork = manifest["assets"];
    }
  }
  fine &= installPack(artwork, pack, installing);
  return fine ? Looked::NOTHING_NEW : Looked::FAILED;
}

#endif
