#include "Lrc.h"
#include "Utf8.h"
#include <algorithm>
#include <cstdlib>
#include <sstream>

std::vector<LrcLine> parseLrc(const std::string& content) {
  std::vector<LrcLine> out;
  std::istringstream in(content);
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (first && line.size() >= 3 && (unsigned char)line[0] == 0xEF) line.erase(0, 3);  // BOM
    first = false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    std::vector<double> times;
    size_t p = 0;
    while (p < line.size() && line[p] == '[') {
      size_t e = line.find(']', p);
      if (e == std::string::npos) break;
      std::string tag = line.substr(p + 1, e - p - 1);
      size_t colon = tag.find(':');
      bool ok = colon != std::string::npos && colon > 0 && isdigit((unsigned char)tag[0]);
      if (ok) times.push_back(atoi(tag.substr(0, colon).c_str()) * 60.0 + atof(tag.substr(colon + 1).c_str()));
      p = e + 1;
    }
    if (times.empty()) continue;
    std::string text = line.substr(p);
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.erase(0, 1);
    if (text.empty()) continue;
    auto cps = decodeUtf8(text);
    for (double t : times) out.push_back({t, cps});
  }
  std::stable_sort(out.begin(), out.end(), [](const LrcLine& a, const LrcLine& b) { return a.t < b.t; });
  return out;
}
