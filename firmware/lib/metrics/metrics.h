// Readings as a Prometheus "remote write" request, the way to hand numbers to
// a Prometheus (or VictoriaMetrics, Mimir, Grafana Cloud...) that cannot ask
// for them itself, because the frame is asleep.
//
// The request is a protobuf message in Snappy's block format:
//   https://prometheus.io/docs/specs/prw/remote_write_spec/
// It is a few hundred bytes, so it is written out by hand and "compressed" as
// plain literals, which Snappy allows.
//
// Portable C++ with no Arduino dependencies: tools/metrics_test.cpp runs it on a PC.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace metrics {

struct Reading {
  const char *name;
  double value;
};

using Labels = std::vector<std::pair<std::string, std::string>>;

inline void putVarint(std::string &out, uint64_t v) {
  for (; v >= 0x80; v >>= 7) out += char(v | 0x80);
  out += char(v);
}

// A field that holds bytes: a string or another message.
inline void putField(std::string &out, int number, const std::string &bytes) {
  putVarint(out, number << 3 | 2);
  putVarint(out, bytes.size());
  out += bytes;
}

inline std::string snappy(const std::string &plain) {
  std::string out;
  putVarint(out, plain.size());
  for (size_t at = 0; at < plain.size();) {
    size_t n = std::min<size_t>(plain.size() - at, 256);
    out += char(60 << 2);  // a literal whose length, less one, is in the next byte
    out += char(n - 1);
    out.append(plain, at, n);
    at += n;
  }
  return out;
}

// Where to send it, given a server's address. Its name alone will do, for the
// path Prometheus itself uses; others need the whole of theirs.
inline std::string endpoint(const std::string &address) {
  size_t name = address.find("://"), path = address.find('/', name == std::string::npos ? 0 : name + 3);
  if (path == std::string::npos) return address + "/api/v1/write";
  return path + 1 == address.size() ? address + "api/v1/write" : address;
}

// Every reading taken at `ms` (since 1970), with the same labels.
inline std::string remoteWrite(const std::vector<Reading> &readings, Labels labels, int64_t ms) {
  labels.emplace_back("__name__", "");
  std::sort(labels.begin(), labels.end());  // the protocol wants them in order
  std::string request;
  for (const Reading &reading : readings) {
    std::string series, sample;
    for (const auto &label : labels) {
      std::string pair;
      putField(pair, 1, label.first);
      putField(pair, 2, label.first == "__name__" ? reading.name : label.second);
      putField(series, 1, pair);
    }
    char value[8];
    static_assert(sizeof reading.value == sizeof value, "a double is eight bytes");
    memcpy(value, &reading.value, sizeof value);  // little-endian here and in protobuf
    putVarint(sample, 1 << 3 | 1);
    sample.append(value, sizeof value);
    putVarint(sample, 2 << 3);
    putVarint(sample, ms);
    putField(series, 2, sample);
    putField(request, 1, series);
  }
  return snappy(request);
}

}  // namespace metrics
