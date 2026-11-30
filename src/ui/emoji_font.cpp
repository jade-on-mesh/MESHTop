#include "emoji_font.h"

#include <cstring>
#include <unordered_map>
#include <vector>

#define LODEPNG_NO_COMPILE_CPP
#include "core/emoji.h"
#include "core/pstr.h"
#include "src/libs/lodepng/lodepng.h"

lv_font_t mt_font_12, mt_font_14, mt_font_16, mt_font_18, mt_font_20, mt_font_24, mt_font_28;

namespace {

struct Img {
  lv_image_dsc_t dsc;
  uint32_t lastUse;
};
// One picture per (emoji, size), made on first use. Sized for a chat screen's worth of emoji; the oldest go
// when it's full (the UI draws on one thread, so nothing still holds an evicted picture).
constexpr size_t CACHE_MAX = 600;
std::unordered_map<uint32_t, Img *, std::hash<uint32_t>, std::equal_to<uint32_t>, st::ExtAlloc<std::pair<const uint32_t, Img *>>> cache;
uint32_t useClock = 0;

// a 1 px transparent glyph for the invisible parts of emoji sequences that reach a label un-encoded
const uint32_t clearPx = 0;
lv_image_dsc_t clearImg;

bool ignorable(uint32_t c) {
  return c == 0xFE0F || c == 0xFE0E || c == 0x200D || (c >= 0x1F3FB && c <= 0x1F3FF) || (c >= 0xE0020 && c <= 0xE007F);
}

void freeImg(Img *im) {
  st::extFree((void *)im->dsc.data);
  delete im;
}

void evict() {
  while (cache.size() >= CACHE_MAX) {
    auto old = cache.begin();
    for (auto it = cache.begin(); it != cache.end(); ++it)
      if (it->second->lastUse < old->second->lastUse) old = it;
    freeImg(old->second);
    cache.erase(old);
  }
}

// RGBA (w x w) -> ARGB8888 (h x h), averaging over each target pixel's footprint with premultiplied alpha
Img *make(int idx, int h) {
  std::vector<uint8_t> pngData;
  if (!st::emoji::png(idx, pngData)) return nullptr;
  // LVGL's lodepng hands back an lv_draw_buf_t holding packed RGBA rows (see decodePng in core/tiles.cpp)
  unsigned char *raw = nullptr;
  unsigned w = 0, hh = 0;
  lv_draw_buf_t *db = nullptr;
  if (lodepng_decode32(&raw, &w, &hh, pngData.data(), pngData.size()) == 0 && raw) db = (lv_draw_buf_t *)raw;
  if (!db || w == 0 || w != hh || !db->data || db->data_size < (size_t)w * w * 4) {
    if (db) lv_draw_buf_destroy(db);
    return nullptr;
  }
  const uint8_t *rgba = db->data;
  uint8_t *out = (uint8_t *)st::extMalloc((size_t)h * h * 4);
  if (!out) {
    lv_draw_buf_destroy(db);
    return nullptr;
  }
  const int SS = 4;  // samples per axis per target pixel
  for (int y = 0; y < h; y++)
    for (int x = 0; x < h; x++) {
      uint32_t r = 0, g = 0, b = 0, a = 0;
      for (int sy = 0; sy < SS; sy++)
        for (int sx = 0; sx < SS; sx++) {
          int px = (int)(((x * SS + sx) + 0.5f) * w / (h * SS));
          int py = (int)(((y * SS + sy) + 0.5f) * w / (h * SS));
          const uint8_t *p = rgba + 4 * ((size_t)py * w + px);
          r += p[0] * p[3];
          g += p[1] * p[3];
          b += p[2] * p[3];
          a += p[3];
        }
      uint8_t *o = out + 4 * ((size_t)y * h + x);  // ARGB8888 in memory: B, G, R, A
      o[3] = (uint8_t)(a / (SS * SS));
      o[2] = a ? (uint8_t)(r / a) : 0;
      o[1] = a ? (uint8_t)(g / a) : 0;
      o[0] = a ? (uint8_t)(b / a) : 0;
    }
  lv_draw_buf_destroy(db);
  Img *im = new Img();
  memset(&im->dsc, 0, sizeof im->dsc);
  im->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  im->dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
  im->dsc.header.w = h;
  im->dsc.header.h = h;
  im->dsc.header.stride = h * 4;
  im->dsc.data_size = (uint32_t)h * h * 4;
  im->dsc.data = out;
  return im;
}

struct SizeInfo {
  const lv_font_t *base;  // the Montserrat font it backs up
  int h;                  // emoji size for it
};

const void *pathCb(const lv_font_t *, uint32_t cp, uint32_t, int32_t *offsetY, void *user) {
  const SizeInfo *si = (const SizeInfo *)user;
  int idx = -1;
  if (cp >= st::emoji::PUA && cp <= st::emoji::PUA_END) idx = (int)(cp - st::emoji::PUA);
  else if (ignorable(cp)) return &clearImg;
  else if (cp >= 0x80) idx = st::emoji::single(cp);  // an emoji that reached a label without encode()
  if (idx < 0 || idx >= st::emoji::count()) return nullptr;
  // sit the picture on the text's descender line, so it spans the line like a capital plus descender
  *offsetY = -(si->base->base_line) + (si->base->line_height - si->h) / 2 - 1;
  uint32_t key = (uint32_t)idx << 8 | (uint32_t)si->h;
  auto it = cache.find(key);
  if (it == cache.end()) {
    evict();
    Img *im = make(idx, si->h);
    if (!im) return nullptr;
    it = cache.emplace(key, im).first;
  }
  it->second->lastUse = ++useClock;
  return &it->second->dsc;
}

void wrap(lv_font_t &dst, const lv_font_t &base, SizeInfo &si) {
  dst = base;
  dst.fallback = nullptr;
  if (!st::emoji::ready()) return;
  si.base = &base;
  si.h = base.line_height - 2;
  lv_font_t *img = lv_imgfont_create((uint16_t)base.line_height, pathCb, &si);
  dst.fallback = img;
}

SizeInfo s12, s14, s16, s18, s20, s24, s28;

}  // namespace

namespace ui {
void emojiFontsInit() {
  memset(&clearImg, 0, sizeof clearImg);
  clearImg.header.magic = LV_IMAGE_HEADER_MAGIC;
  clearImg.header.cf = LV_COLOR_FORMAT_ARGB8888;
  clearImg.header.w = 1;
  clearImg.header.h = 1;
  clearImg.header.stride = 4;
  clearImg.data_size = 4;
  clearImg.data = (const uint8_t *)&clearPx;
  wrap(mt_font_12, lv_font_montserrat_12, s12);
  wrap(mt_font_14, lv_font_montserrat_14, s14);
  wrap(mt_font_16, lv_font_montserrat_16, s16);
  wrap(mt_font_18, lv_font_montserrat_18, s18);
  wrap(mt_font_20, lv_font_montserrat_20, s20);
  wrap(mt_font_24, lv_font_montserrat_24, s24);
  wrap(mt_font_28, lv_font_montserrat_28, s28);
}
}  // namespace ui
