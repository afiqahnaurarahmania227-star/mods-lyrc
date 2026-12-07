#pragma once
#include "pl/Mod.hpp"

class LyricMod {
 public:
  static LyricMod& getInstance();
  LyricMod();
  ll::mod::NativeMod& getSelf() { return mSelf; }
  bool load();
  bool enable();
  bool disable();
  bool unload();

 private:
  ll::mod::NativeMod& mSelf;
};
