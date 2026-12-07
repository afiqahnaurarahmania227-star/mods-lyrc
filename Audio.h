#pragma once
#include <aaudio/AAudio.h>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

// Decode .ogg (stb_vorbis) ke memori lalu putar lewat AAudio.
class Player {
 public:
  ~Player() { stop(); }
  bool load(const std::string& path);
  void stop();
  void setPaused(bool p) { mPaused = p; }
  bool paused() const { return mPaused; }
  void setVolume(float v) { mVol = v; }
  double seconds() const { return mRate ? double(mPos.load()) / mRate : 0.0; }
  bool finished() const { return mFinished.load(); }
  bool active() const { return mStream != nullptr; }

 private:
  static aaudio_data_callback_result_t onData(AAudioStream*, void* user, void* audio, int32_t frames);
  void fill(int16_t* out, int32_t frames);

  std::vector<int16_t> mPcm;
  int mCh = 0, mRate = 0;
  std::atomic<uint64_t> mPos{0};
  std::atomic<bool> mPaused{false}, mFinished{false};
  std::atomic<float> mVol{1.0f};
  AAudioStream* mStream = nullptr;
};
