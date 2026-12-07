#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "Audio.h"
#include "Lrc.h"

struct Song {
  std::string title;
  std::filesystem::path ogg;
  std::vector<LrcLine> lines;
};

struct Snapshot {
  bool visible = false;
  std::shared_ptr<const Song> song;
  int idx = -1;          // indeks baris lirik saat ini (-1 = belum mulai)
  double sinceLine = 0;  // detik sejak baris ini mulai
  float y = 0.78f, scale = 1.0f;
};

class Engine {
 public:
  static Engine& get();
  void start(const std::filesystem::path& root, std::vector<std::filesystem::path> songDirs,
             std::function<void(const std::string&)> log);
  void stop();
  Snapshot snapshot();

 private:
  struct Config {
    bool enabled = true, autoplay = true, loop = true;
    float volume = 1.0f, scale = 1.0f, y = 0.78f;
    double offset = 0.0;
    std::string command;
  };
  void run();
  void scanSongs();
  void readControl();
  void writeControl();
  void playIndex(int i);
  void log(const std::string& s) { if (mLog) mLog(s); }

  std::function<void(const std::string&)> mLog;
  std::filesystem::path mRoot, mCtlPath;
  std::vector<std::filesystem::path> mDirs;
  std::vector<std::shared_ptr<Song>> mSongs;
  std::thread mThread;
  std::atomic<bool> mRunning{false};
  std::mutex mMu;
  Config mCfg;
  std::filesystem::file_time_type mCtlTime{};
  std::shared_ptr<Player> mPlayer;
  std::shared_ptr<const Song> mCur;
  int mCurIdx = -1;
  std::atomic<bool> mStopped{false};
};
