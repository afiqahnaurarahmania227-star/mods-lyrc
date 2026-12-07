#include "LyricMod.h"
#include <filesystem>
#include <string>
#include <vector>
#include "Engine.h"
#include "Overlay.h"
namespace fs = std::filesystem;

LyricMod& LyricMod::getInstance() { static LyricMod inst; return inst; }
LyricMod::LyricMod() : mSelf(*ll::mod::NativeMod::current()) {}

bool LyricMod::load() {
  try {
    std::error_code ec;
    fs::create_directories(mSelf.getDataDir(), ec);
    mSelf.getLogger().info("Loaded {}", mSelf.getName());
    return true;
  } catch (...) { return false; }
}

bool LyricMod::enable() {
  try {
    fs::path data = mSelf.getDataDir();
    fs::path mod = mSelf.getModDir();
    auto& lg = mSelf.getLogger();
    lg.info("Taruh lagu (.ogg) + lirik (.lrc) di: {}", (data / "songs").string());
    lg.info("atau di: {}", (mod / "songs").string());
    lg.info("Kontrol: {}", (data / "control.txt").string());
    Engine::get().start(data, {data / "songs", mod / "songs"},
                        [this](const std::string& m) { mSelf.getLogger().info("{}", m); });
    std::string font = (data / "font.ttf").string();
    if (!fs::exists(font)) font.clear();
    if (!overlay::install(font)) { lg.error("Gagal pasang hook eglSwapBuffers"); return false; }
    return true;
  } catch (...) { return false; }
}

bool LyricMod::disable() {
  try { overlay::uninstall(); Engine::get().stop(); return true; } catch (...) { return false; }
}

bool LyricMod::unload() { return true; }
