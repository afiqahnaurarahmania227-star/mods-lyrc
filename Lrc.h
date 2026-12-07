#pragma once
#include <string>
#include <vector>
struct LrcLine { double t; std::vector<char32_t> text; };
// Parse isi file .lrc ([mm:ss.xx]teks). Hasil diurutkan berdasarkan waktu.
std::vector<LrcLine> parseLrc(const std::string& content);
