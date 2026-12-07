#include "Engine.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <sstream>
namespace fs = std::filesystem;

Engine& Engine::get() { static Engine e; return e; }

static std::string readAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss; ss << f.rdbuf();
  return ss.str();
}

void Engine::start(const fs::path& root, std::vector<fs::path> songDirs, std::function<void(const std::string&)> lg) {
  if (mRunning) return;
  mLog = std::move(lg); mRoot = root; mDirs = std::move(songDirs);
  mCtlPath = root / "control.txt";
  std::error_code ec;
  for (auto& d : mDirs) fs::create_directories(d, ec);
  if (!fs::exists(mCtlPath)) writeControl();
  readControl();
  scanSongs();
  mRunning = true;
  mThread = std::thread([this] { run(); });
}

void Engine::stop() {
  mRunning = false;
  if (mThread.joinable()) mThread.join();
  std::lock_guard<std::mutex> l(mMu);
  if (mPlayer) mPlayer->stop();
  mPlayer.reset(); mCur.reset();
}

void Engine::scanSongs() {
  mSongs.clear();
  std::vector<fs::path> oggs;
  std::error_code ec;
  for (auto& d : mDirs)
    for (auto& e : fs::directory_iterator(d, ec))
      if (e.is_regular_file() && e.path().extension() == ".ogg") oggs.push_back(e.path());
  std::sort(oggs.begin(), oggs.end());
  for (auto& o : oggs) {
    auto s = std::make_shared<Song>();
    s->ogg = o; s->title = o.stem().string();
    fs::path lrc = o; lrc.replace_extension(".lrc");
    if (fs::exists(lrc)) s->lines = parseLrc(readAll(lrc));
    if (s->lines.empty()) {
      std::string t = s->title;
      s->lines.push_back({0.0, std::vector<char32_t>(t.begin(), t.end())});
    }
    mSongs.push_back(s);
  }
  log("Found " + std::to_string(mSongs.size()) + " song(s)");
}

void Engine::readControl() {
  std::error_code ec;
  mCtlTime = fs::last_write_time(mCtlPath, ec);
  std::istringstream in(readAll(mCtlPath));
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
    try {
      if (k == "enabled") mCfg.enabled = v != "0";
      else if (k == "autoplay") mCfg.autoplay = v != "0";
      else if (k == "loop") mCfg.loop = v != "0";
      else if (k == "volume") mCfg.volume = std::clamp(std::stof(v), 0.f, 2.f);
      else if (k == "scale") mCfg.scale = std::clamp(std::stof(v), 0.3f, 3.f);
      else if (k == "y") mCfg.y = std::clamp(std::stof(v), 0.05f, 0.95f);
      else if (k == "offset") mCfg.offset = std::stod(v);
      else if (k == "command") mCfg.command = v;
    } catch (...) {}
  }
}

void Engine::writeControl() {
  std::ofstream f(mCtlPath);
  f << "# Lyric Overlay - edit lalu save, berlaku <1 detik.\n"
       "# command: play | pause | resume | next | prev | stop  (otomatis dikosongkan setelah dijalankan)\n"
       "# y: posisi vertikal lirik (0=atas, 1=bawah). scale: ukuran teks. offset: geser sinkron lirik (detik, + = lebih lambat)\n";
  f << "command=" << mCfg.command << "\n"
    << "enabled=" << (mCfg.enabled ? 1 : 0) << "\n"
    << "autoplay=" << (mCfg.autoplay ? 1 : 0) << "\n"
    << "loop=" << (mCfg.loop ? 1 : 0) << "\n"
    << "volume=" << mCfg.volume << "\n"
    << "scale=" << mCfg.scale << "\n"
    << "y=" << mCfg.y << "\n"
    << "offset=" << mCfg.offset << "\n";
  f.close();
  std::error_code ec;
  mCtlTime = fs::last_write_time(mCtlPath, ec);
}

void Engine::playIndex(int i) {
  if (mSongs.empty()) return;
  i = ((i % (int)mSongs.size()) + (int)mSongs.size()) % (int)mSongs.size();
  auto p = std::make_shared<Player>();
  if (!p->load(mSongs[i]->ogg.string())) {
    log("Gagal decode/putar: " + mSongs[i]->ogg.string());
    return;
  }
  p->setVolume(mCfg.volume);
  std::lock_guard<std::mutex> l(mMu);
  if (mPlayer) mPlayer->stop();
  mPlayer = p; mCur = mSongs[i]; mCurIdx = i; mStopped = false;
  log("Playing: " + mSongs[i]->title);
}

void Engine::run() {
  if (mCfg.autoplay && !mSongs.empty()) playIndex(0);
  while (mRunning) {
    std::error_code ec;
    auto t = fs::last_write_time(mCtlPath, ec);
    if (!ec && t != mCtlTime) {
      readControl();
      std::string cmd = mCfg.command;
      if (mPlayer) mPlayer->setVolume(mCfg.volume);
      if (!cmd.empty()) {
        mCfg.command.clear();
        if (cmd == "play") playIndex(mCurIdx < 0 ? 0 : mCurIdx);
        else if (cmd == "next") playIndex(mCurIdx + 1);
        else if (cmd == "prev") playIndex(mCurIdx - 1);
        else if (cmd == "pause") { if (mPlayer) mPlayer->setPaused(true); }
        else if (cmd == "resume") { if (mPlayer) mPlayer->setPaused(false); }
        else if (cmd == "stop") { std::lock_guard<std::mutex> l(mMu); if (mPlayer) mPlayer->stop(); mStopped = true; }
        writeControl();
      }
    }
    bool fin = false;
    { std::lock_guard<std::mutex> l(mMu); fin = mPlayer && mPlayer->active() && mPlayer->finished() && !mStopped; }
    if (fin) { if (mCfg.loop) playIndex(mCurIdx + 1); else { std::lock_guard<std::mutex> l(mMu); mPlayer->stop(); mStopped = true; } }
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
}

Snapshot Engine::snapshot() {
  Snapshot s;
  std::shared_ptr<Player> p; std::shared_ptr<const Song> song;
  { std::lock_guard<std::mutex> l(mMu); p = mPlayer; song = mCur; s.y = mCfg.y; s.scale = mCfg.scale; }
  if (!mCfg.enabled || !p || !song || !p->active() || mStopped) return s;
  double t = p->seconds() - mCfg.offset;
  int idx = -1;
  const auto& L = song->lines;
  for (int i = 0; i < (int)L.size(); ++i) { if (L[i].t <= t) idx = i; else break; }
  s.visible = true; s.song = song; s.idx = idx;
  s.sinceLine = idx >= 0 ? t - L[idx].t : 0;
  return s;
}
