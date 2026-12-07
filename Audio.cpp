#include "Audio.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

extern "C" int stb_vorbis_decode_filename(const char* filename, int* channels, int* sample_rate, short** output);

bool Player::load(const std::string& path) {
  stop();
  int ch = 0, rate = 0;
  short* data = nullptr;
  int n = stb_vorbis_decode_filename(path.c_str(), &ch, &rate, &data);
  if (n <= 0 || !data) return false;
  if (ch < 1 || ch > 2) { free(data); return false; }
  mPcm.assign(data, data + (size_t)n * ch);
  free(data);
  mCh = ch; mRate = rate; mPos = 0; mFinished = false; mPaused = false;

  AAudioStreamBuilder* b = nullptr;
  if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) return false;
  AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
  AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
  AAudioStreamBuilder_setChannelCount(b, ch);
  AAudioStreamBuilder_setSampleRate(b, rate);
  AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_NONE);
  AAudioStreamBuilder_setDataCallback(b, &Player::onData, this);
  aaudio_result_t r = AAudioStreamBuilder_openStream(b, &mStream);
  AAudioStreamBuilder_delete(b);
  if (r != AAUDIO_OK) { mStream = nullptr; mPcm.clear(); return false; }
  AAudioStream_requestStart(mStream);
  return true;
}

void Player::stop() {
  if (mStream) {
    AAudioStream_requestStop(mStream);
    AAudioStream_close(mStream);
    mStream = nullptr;
  }
  mPcm.clear(); mPcm.shrink_to_fit();
  mPos = 0; mRate = 0; mFinished = false;
}

aaudio_data_callback_result_t Player::onData(AAudioStream*, void* user, void* audio, int32_t frames) {
  static_cast<Player*>(user)->fill(static_cast<int16_t*>(audio), frames);
  return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void Player::fill(int16_t* out, int32_t frames) {
  const size_t samples = (size_t)frames * mCh;
  if (mPaused || mFinished || mPcm.empty()) { memset(out, 0, samples * sizeof(int16_t)); return; }
  uint64_t pos = mPos.load();
  uint64_t total = mPcm.size() / mCh;
  uint64_t n = std::min<uint64_t>(frames, total > pos ? total - pos : 0);
  float v = mVol.load();
  const int16_t* src = mPcm.data() + pos * mCh;
  for (size_t i = 0; i < n * mCh; ++i) {
    int s = (int)(src[i] * v);
    out[i] = (int16_t)std::clamp(s, -32768, 32767);
  }
  if (n < (uint64_t)frames) memset(out + n * mCh, 0, (frames - n) * mCh * sizeof(int16_t));
  mPos = pos + n;
  if (pos + n >= total) mFinished = true;
}
