#include "Overlay.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <vector>
#include "Engine.h"
#include "pl/memory/Hook.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

namespace {

constexpr int kAtlas = 1024;
constexpr float kPx = 56.0f;  // ukuran raster glyph di atlas

struct Glyph { float u0, u1, v0, v1; int w, h; float xoff, yoff, adv; };

class FontAtlas {
 public:
  void loadFonts(const std::string& override) {
    std::vector<std::string> paths;
    if (!override.empty()) paths.push_back(override);
    for (const char* p : {"/system/fonts/NotoSansCJK-Regular.ttc", "/system/fonts/NotoSansCJKjp-Regular.otf",
                          "/system/fonts/SourceHanSansJP-Regular.otf", "/system/fonts/NotoSansJP-Regular.otf",
                          "/system/fonts/Roboto-Regular.ttf", "/system/fonts/RobotoStatic-Regular.ttf",
                          "/system/fonts/NotoSans-Regular.ttf", "/system/fonts/DroidSans.ttf",
                          "/system/fonts/DroidSansFallback.ttf"})
      paths.push_back(p);
    for (auto& p : paths) {
      std::ifstream f(p, std::ios::binary);
      if (!f) continue;
      std::stringstream ss; ss << f.rdbuf();
      std::string s = ss.str();
      if (s.size() < 1000) continue;
      mBlobs.emplace_back(s.begin(), s.end());
    }
    for (auto& b : mBlobs) {
      stbtt_fontinfo fi;
      int off = stbtt_GetFontOffsetForIndex(b.data(), 0);
      if (off >= 0 && stbtt_InitFont(&fi, b.data(), off)) mFonts.push_back(fi);
    }
  }
  bool hasFonts() const { return !mFonts.empty(); }

  void initGL() {
    glGenTextures(1, &mTex);
    glBindTexture(GL_TEXTURE_2D, mTex);
    std::vector<unsigned char> zero(kAtlas * kAtlas, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, kAtlas, kAtlas, 0, GL_ALPHA, GL_UNSIGNED_BYTE, zero.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }
  GLuint tex() const { return mTex; }

  // Texture harus sudah ter-bind ke GL_TEXTURE_2D.
  const Glyph& get(char32_t cp) {
    auto it = mCache.find(cp);
    if (it != mCache.end()) return it->second;
    Glyph g{0, 0, 0, 0, 0, 0, 0, 0, kPx * 0.4f};
    for (auto& fi : mFonts) {
      int gi = stbtt_FindGlyphIndex(&fi, (int)cp);
      if (gi == 0) continue;
      float sc = stbtt_ScaleForPixelHeight(&fi, kPx);
      int adv, lsb; stbtt_GetGlyphHMetrics(&fi, gi, &adv, &lsb);
      g.adv = adv * sc;
      int asc, desc, gap; stbtt_GetFontVMetrics(&fi, &asc, &desc, &gap);
      int w, h, xo, yo;
      unsigned char* bm = stbtt_GetGlyphBitmap(&fi, sc, sc, gi, &w, &h, &xo, &yo);
      if (bm && w > 0 && h > 0) {
        if (mX + w + 1 >= kAtlas) { mX = 1; mY += mRow + 1; mRow = 0; }
        if (mY + h + 1 >= kAtlas) {  // atlas penuh -> reset
          mCache.clear(); mX = mY = 1; mRow = 0;
          std::vector<unsigned char> zero(kAtlas * kAtlas, 0);
          glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kAtlas, kAtlas, GL_ALPHA, GL_UNSIGNED_BYTE, zero.data());
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, mX, mY, w, h, GL_ALPHA, GL_UNSIGNED_BYTE, bm);
        g.u0 = (float)mX / kAtlas; g.u1 = (float)(mX + w) / kAtlas;
        g.v0 = (float)mY / kAtlas; g.v1 = (float)(mY + h) / kAtlas;
        g.w = w; g.h = h; g.xoff = (float)xo; g.yoff = (float)yo;
        mX += w + 1; mRow = std::max(mRow, h);
      }
      if (bm) stbtt_FreeBitmap(bm, nullptr);
      break;
    }
    return mCache.emplace(cp, g).first->second;
  }

 private:
  std::vector<std::vector<unsigned char>> mBlobs;
  std::vector<stbtt_fontinfo> mFonts;
  std::unordered_map<char32_t, Glyph> mCache;
  GLuint mTex = 0;
  int mX = 1, mY = 1, mRow = 0;
};

const char* kVS = "attribute vec2 aPos; attribute vec2 aUV; uniform vec2 uScr; varying vec2 vUV;"
                  "void main(){ vUV=aUV; gl_Position=vec4(aPos.x/uScr.x*2.0-1.0, 1.0-aPos.y/uScr.y*2.0, 0.0, 1.0); }";
const char* kFS = "precision mediump float; varying vec2 vUV; uniform sampler2D uTex; uniform vec4 uCol;"
                  "void main(){ gl_FragColor=vec4(uCol.rgb, uCol.a*texture2D(uTex,vUV).a); }";

GLuint compile(GLenum type, const char* src) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  return s;
}

struct Renderer {
  FontAtlas atlas;
  std::string fontOverride;
  GLuint prog = 0;
  GLint aPos = -1, aUV = -1, uScr = -1, uTex = -1, uCol = -1;
  bool ready = false, failed = false;

  void init() {
    atlas.loadFonts(fontOverride);
    if (!atlas.hasFonts()) { failed = true; return; }
    GLuint vs = compile(GL_VERTEX_SHADER, kVS), fs = compile(GL_FRAGMENT_SHADER, kFS);
    prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { failed = true; return; }
    aPos = glGetAttribLocation(prog, "aPos"); aUV = glGetAttribLocation(prog, "aUV");
    uScr = glGetUniformLocation(prog, "uScr"); uTex = glGetUniformLocation(prog, "uTex");
    uCol = glGetUniformLocation(prog, "uCol");
    GLint prevTex = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    atlas.initGL();
    glBindTexture(GL_TEXTURE_2D, prevTex);
    ready = true;
  }

  float measure(const std::vector<char32_t>& t, float sc) {
    float w = 0;
    for (char32_t c : t) w += atlas.get(c).adv * sc;
    return w;
  }

  // gambar satu baris, terpusat di (cx, cy-baseline). Mengisi vertex lalu draw.
  void drawLine(const std::vector<char32_t>& t, float cx, float baseline, float sc, float r, float g, float b, float a, float scrW, float scrH) {
    if (t.empty()) return;
    float x = cx - measure(t, sc) * 0.5f;
    for (int pass = 0; pass < 2; ++pass) {
      float ox = pass == 0 ? sc * 2.5f : 0, oy = pass == 0 ? sc * 2.5f : 0;
      std::vector<float> v; v.reserve(t.size() * 24);
      float px = x;
      for (char32_t c : t) {
        const Glyph& gl = atlas.get(c);
        if (gl.w > 0) {
          float x0 = px + gl.xoff * sc + ox, y0 = baseline + gl.yoff * sc + oy;
          float x1 = x0 + gl.w * sc, y1 = y0 + gl.h * sc;
          float q[24] = {x0, y0, gl.u0, gl.v0, x1, y0, gl.u1, gl.v0, x0, y1, gl.u0, gl.v1,
                         x1, y0, gl.u1, gl.v0, x1, y1, gl.u1, gl.v1, x0, y1, gl.u0, gl.v1};
          v.insert(v.end(), q, q + 24);
        }
        px += gl.adv * sc;
      }
      if (v.empty()) continue;
      glUniform2f(uScr, scrW, scrH);
      if (pass == 0) glUniform4f(uCol, 0, 0, 0, a * 0.85f); else glUniform4f(uCol, r, g, b, a);
      glVertexAttribPointer(aPos, 2, GL_FLOAT, GL_FALSE, 16, v.data());
      glVertexAttribPointer(aUV, 2, GL_FLOAT, GL_FALSE, 16, v.data() + 2);
      glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(v.size() / 4));
    }
  }

  void render(EGLDisplay d, EGLSurface s) {
    if (failed || eglGetCurrentContext() == EGL_NO_CONTEXT) return;
    Snapshot snap = Engine::get().snapshot();
    if (!snap.visible || !snap.song) return;
    EGLint W = 0, H = 0;
    eglQuerySurface(d, s, EGL_WIDTH, &W); eglQuerySurface(d, s, EGL_HEIGHT, &H);
    if (W <= 0 || H <= 0) return;

    // --- simpan state GL milik game ---
    GLint pProg, pArr, pVao, pFbo, pTexUnit, pTex, pAlign, pVp[4], pBlendSrcRGB, pBlendDstRGB, pBlendSrcA, pBlendDstA, pBlendEqRGB, pBlendEqA;
    GLint pEn0, pEn1; GLboolean pCol[4], pDepthMask;
    glGetIntegerv(GL_CURRENT_PROGRAM, &pProg); glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &pArr);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &pVao); glGetIntegerv(GL_FRAMEBUFFER_BINDING, &pFbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &pTexUnit); glGetIntegerv(GL_UNPACK_ALIGNMENT, &pAlign);
    glGetIntegerv(GL_VIEWPORT, pVp);
    glGetIntegerv(GL_BLEND_SRC_RGB, &pBlendSrcRGB); glGetIntegerv(GL_BLEND_DST_RGB, &pBlendDstRGB);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &pBlendSrcA); glGetIntegerv(GL_BLEND_DST_ALPHA, &pBlendDstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &pBlendEqRGB); glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &pBlendEqA);
    glGetBooleanv(GL_COLOR_WRITEMASK, pCol); glGetBooleanv(GL_DEPTH_WRITEMASK, &pDepthMask);
    GLboolean eBlend = glIsEnabled(GL_BLEND), eDepth = glIsEnabled(GL_DEPTH_TEST), eCull = glIsEnabled(GL_CULL_FACE),
              eScissor = glIsEnabled(GL_SCISSOR_TEST), eStencil = glIsEnabled(GL_STENCIL_TEST);
    glBindVertexArray(0);
    glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &pEn0);
    glGetVertexAttribiv(1, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &pEn1);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &pTex);

    if (!ready) { init(); if (failed) goto restore; }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, W, H);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND); glBlendEquation(GL_FUNC_ADD); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); glDepthMask(GL_FALSE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(prog);
    glBindTexture(GL_TEXTURE_2D, atlas.tex());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glUniform1i(uTex, 0);
    glEnableVertexAttribArray(aPos); glEnableVertexAttribArray(aUV);
    {
      const auto& L = snap.song->lines;
      float base = (float)H / 12.0f * snap.scale / kPx * 1.0f;  // tinggi teks ~ H/12 px
      float fade = std::min(1.0f, (float)snap.sinceLine / 0.25f);
      float cy = snap.y * H;
      if (snap.idx >= 0) {
        float sc = base;
        float w = measure(L[snap.idx].text, sc);
        if (w > W * 0.92f) sc *= (W * 0.92f) / w;
        drawLine(L[snap.idx].text, W * 0.5f, cy, sc, 1, 1, 1, fade, (float)W, (float)H);
      }
      int nxt = snap.idx + 1;
      if (nxt < (int)L.size()) {
        float sc = base * 0.65f;
        float w = measure(L[nxt].text, sc);
        if (w > W * 0.92f) sc *= (W * 0.92f) / w;
        drawLine(L[nxt].text, W * 0.5f, cy + (float)H / 12.0f * snap.scale * 0.85f, sc, 0.75f, 0.75f, 0.8f, 0.9f, (float)W, (float)H);
      }
    }
    glDisableVertexAttribArray(aPos); glDisableVertexAttribArray(aUV);

  restore:
    if (pEn0) glEnableVertexAttribArray(0); else glDisableVertexAttribArray(0);
    if (pEn1) glEnableVertexAttribArray(1); else glDisableVertexAttribArray(1);
    glBindTexture(GL_TEXTURE_2D, pTex); glActiveTexture(pTexUnit);
    glPixelStorei(GL_UNPACK_ALIGNMENT, pAlign);
    glBindBuffer(GL_ARRAY_BUFFER, pArr);
    glBindVertexArray(pVao);
    glUseProgram(pProg);
    glBindFramebuffer(GL_FRAMEBUFFER, pFbo);
    glViewport(pVp[0], pVp[1], pVp[2], pVp[3]);
    glBlendEquationSeparate(pBlendEqRGB, pBlendEqA);
    glBlendFuncSeparate(pBlendSrcRGB, pBlendDstRGB, pBlendSrcA, pBlendDstA);
    glColorMask(pCol[0], pCol[1], pCol[2], pCol[3]); glDepthMask(pDepthMask);
    (eBlend ? glEnable : glDisable)(GL_BLEND); (eDepth ? glEnable : glDisable)(GL_DEPTH_TEST);
    (eCull ? glEnable : glDisable)(GL_CULL_FACE); (eScissor ? glEnable : glDisable)(GL_SCISSOR_TEST);
    (eStencil ? glEnable : glDisable)(GL_STENCIL_TEST);
    while (glGetError() != GL_NO_ERROR) {}
  }
};

Renderer* gRenderer = nullptr;
void* gOrigSwap = nullptr;
std::optional<pl::memory::HookHandle> gHook;

EGLBoolean hookedSwap(EGLDisplay d, EGLSurface s) {
  try { if (gRenderer) gRenderer->render(d, s); } catch (...) {}
  return reinterpret_cast<EGLBoolean (*)(EGLDisplay, EGLSurface)>(gOrigSwap)(d, s);
}

}  // namespace

namespace overlay {

bool install(const std::string& fontOverride) {
  if (gHook) return true;
  void* target = dlsym(RTLD_DEFAULT, "eglSwapBuffers");
  if (!target) return false;
  gRenderer = new Renderer();
  gRenderer->fontOverride = fontOverride;
  gHook.emplace(pl::memory::hook(target, reinterpret_cast<void*>(&hookedSwap), &gOrigSwap));
  return true;
}

void uninstall() {
  gHook.reset();  // hook dilepas oleh destruktor handle
}

}  // namespace overlay
