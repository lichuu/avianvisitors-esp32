// Checks the Prometheus request the frame sends, on a PC:
//   g++ -O2 -std=c++17 -Wall -Ifirmware/lib/metrics tools/metrics_test.cpp -o metrics_test && ./metrics_test
// With a file name it writes a request there instead, taken now, to send to a real server:
//   ./metrics_test body && curl --data-binary @body -H 'Content-Encoding: snappy' http://localhost:9090/api/v1/write
#include <cstdio>
#include <ctime>

#include "metrics.h"

int main(int argc, char **argv) {
  std::vector<metrics::Reading> readings = {{"avian_frame_battery_percent", 52}, {"avian_frame_battery_volts", 3.812},
                                            {"avian_frame_charging", 1}, {"avian_frame_wifi_dbm", -61}};
  if (argc > 1) {
    std::string body = metrics::remoteWrite(readings, {{"job", "avian-frame"}, {"instance", "test"}}, int64_t(time(nullptr)) * 1000);
    FILE *f = fopen(argv[1], "wb");
    fwrite(body.data(), 1, body.size(), f);
    fclose(f);
    return 0;
  }
  // One reading, checked byte by byte against the format.
  std::string got = metrics::remoteWrite({{"up", 1}}, {{"job", "a"}}, 300);
  std::string want("\x2a\xf0\x29"                      // 42 bytes, as one literal
                   "\x0a\x28"                          // a series
                   "\x0a\x0e\x0a\x08__name__\x12\x02up"
                   "\x0a\x08\x0a\x03job\x12\x01" "a"
                   "\x12\x0c\x09\0\0\0\0\0\0\xf0\x3f\x10\xac\x02", 45);
  if (got != want) {
    for (unsigned char c : got) printf("%02x ", c);
    return puts("\nmetrics: not the bytes expected"), 1;
  }
  // Longer than one literal holds.
  std::string plain(700, 'x'), packed = metrics::snappy(plain);
  if (packed.size() != 700 + 2 + 3 * 2) return puts("metrics: long requests are packed wrong"), 1;
  for (auto [typed, sent] : {std::pair("http://10.0.0.2:9090", "http://10.0.0.2:9090/api/v1/write"),
                             std::pair("http://10.0.0.2:9090/", "http://10.0.0.2:9090/api/v1/write"),
                             std::pair("https://example.com/push", "https://example.com/push")}) {
    if (metrics::endpoint(typed) != sent) return printf("metrics: %s goes to %s\n", typed, metrics::endpoint(typed).c_str()), 1;
  }
  puts("metrics: all passed");
}
