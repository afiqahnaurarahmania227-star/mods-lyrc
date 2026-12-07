#pragma once
#include <string>

namespace overlay {
// Pasang hook eglSwapBuffers. fontOverride = path font .ttf opsional (prioritas pertama).
bool install(const std::string& fontOverride);
void uninstall();
}  // namespace overlay
