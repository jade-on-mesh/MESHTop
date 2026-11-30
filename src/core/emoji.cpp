#include "emoji.h"

#include <algorithm>
#include <cstring>

#include "pstr.h"  // ExtAlloc: the tables live in external RAM on the panel

namespace st {
namespace emoji {

template <class T>
using XVec = std::vector<T, ExtAlloc<T>>;

static ReadFn rd;
static bool ok = false;
static uint32_t n = 0, size = 0, idxOff = 0, dataOff = 0;
static XVec<uint32_t> cps;       // every entry's code points, fully qualified, back to back
static XVec<uint32_t> start;     // entry i: cps[start[i] .. start[i + 1])
static XVec<uint32_t> keyCps;    // the same without U+FE0F (for matching)
static XVec<uint32_t> keyStart;
static XVec<uint32_t> byFirst;   // entries sorted by first key code point, longest first within one
static XVec<uint32_t> idx;       // per entry: offset, length of its PNG
static std::vector<Category> cats;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool ready() { return ok; }
int count() { return ok ? (int)n : 0; }
int px() { return (int)size; }
const std::vector<Category> &categories() { return cats; }

bool load(ReadFn read) {
  ok = false;
  rd = std::move(read);
  uint8_t h[44];
  if (!rd || !rd(0, sizeof h, h) || memcmp(h, "MTEMOJI1", 8) != 0 || le32(h + 8) != 1) return false;
  n = le32(h + 12);
  size = le32(h + 16);
  uint32_t seqOff = le32(h + 20), seqLen = le32(h + 24), pickOff = le32(h + 28), pickLen = le32(h + 32);
  idxOff = le32(h + 36);
  dataOff = le32(h + 40);
  if (n == 0 || n > 60000 || seqLen > 400000 || pickLen > 200000) return false;

  XVec<uint8_t> b(seqLen);
  if (!rd(seqOff, seqLen, b.data())) return false;
  cps.clear();
  start.clear();
  keyCps.clear();
  keyStart.clear();
  size_t p = 0;
  for (uint32_t i = 0; i < n; i++) {
    if (p >= seqLen) return false;
    uint8_t k = b[p++];
    if (k == 0 || p + 4u * k > seqLen) return false;
    start.push_back((uint32_t)cps.size());
    keyStart.push_back((uint32_t)keyCps.size());
    for (int j = 0; j < k; j++, p += 4) {
      uint32_t c = le32(&b[p]);
      cps.push_back(c);
      if (c != 0xFE0F) keyCps.push_back(c);
    }
  }
  start.push_back((uint32_t)cps.size());
  keyStart.push_back((uint32_t)keyCps.size());

  byFirst.resize(n);
  for (uint32_t i = 0; i < n; i++) byFirst[i] = i;
  std::sort(byFirst.begin(), byFirst.end(), [](uint32_t a, uint32_t c) {
    uint32_t fa = keyCps[keyStart[a]], fc = keyCps[keyStart[c]];
    if (fa != fc) return fa < fc;
    return keyStart[a + 1] - keyStart[a] > keyStart[c + 1] - keyStart[c];  // longest first
  });

  idx.resize(2 * n);
  XVec<uint8_t> ib(8 * n);
  if (!rd(idxOff, 8 * n, ib.data())) return false;
  for (uint32_t i = 0; i < 2 * n; i++) idx[i] = le32(&ib[4 * i]);

  cats.clear();
  XVec<uint8_t> pb(pickLen);
  if (pickLen && rd(pickOff, pickLen, pb.data())) {
    size_t q = 0;
    int nc = pb[q++];
    for (int c = 0; c < nc && q < pickLen; c++) {
      Category cat;
      uint8_t nl = pb[q++];
      if (q + nl + 2 > pickLen) break;
      cat.name.assign((const char *)&pb[q], nl);
      q += nl;
      uint16_t m = (uint16_t)(pb[q] | pb[q + 1] << 8);
      q += 2;
      if (q + 2u * m > pickLen) break;
      for (int j = 0; j < m; j++, q += 2) {
        uint16_t e = (uint16_t)(pb[q] | pb[q + 1] << 8);
        if (e < n) cat.items.push_back(e);
      }
      cats.push_back(std::move(cat));
    }
  }
  ok = true;
  return true;
}

bool png(int i, std::vector<uint8_t> &out) {
  if (!ok || i < 0 || (uint32_t)i >= n) return false;
  uint32_t off = idx[2 * i], len = idx[2 * i + 1];
  if (len == 0 || len > 200000) return false;
  out.resize(len);
  return rd(dataOff + off, len, out.data());
}

void putUtf8(std::string &o, uint32_t c) {
  if (c < 0x80) {
    o += (char)c;
  } else if (c < 0x800) {
    o += (char)(0xC0 | c >> 6);
    o += (char)(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    o += (char)(0xE0 | c >> 12);
    o += (char)(0x80 | (c >> 6 & 0x3F));
    o += (char)(0x80 | (c & 0x3F));
  } else {
    o += (char)(0xF0 | c >> 18);
    o += (char)(0x80 | (c >> 12 & 0x3F));
    o += (char)(0x80 | (c >> 6 & 0x3F));
    o += (char)(0x80 | (c & 0x3F));
  }
}

uint32_t nextCp(const std::string &s, size_t &i) {
  unsigned char c = (unsigned char)s[i];
  if (c < 0x80) {
    i++;
    return c;
  }
  int len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
  if (len == 1 || i + len > s.size()) {
    i++;
    return 0xFFFD;
  }
  uint32_t cp = c & (0xFF >> (len + 1));
  for (int k = 1; k < len; k++) {
    unsigned char d = (unsigned char)s[i + k];
    if ((d & 0xC0) != 0x80) {
      i++;
      return 0xFFFD;
    }
    cp = cp << 6 | (d & 0x3F);
  }
  i += len;
  return cp;
}

std::string glyph(int i) {
  std::string o;
  putUtf8(o, PUA + (uint32_t)i);
  return o;
}

std::string sequence(int i) {
  std::string o;
  if (!ok || i < 0 || (uint32_t)i >= n) return o;
  for (uint32_t k = start[i]; k < start[i + 1]; k++) putUtf8(o, cps[k]);
  return o;
}

int single(uint32_t cp) {
  if (!ok) return -1;
  auto it = std::lower_bound(byFirst.begin(), byFirst.end(), cp, [](uint32_t e, uint32_t v) { return keyCps[keyStart[e]] < v; });
  int found = -1;
  for (; it != byFirst.end() && keyCps[keyStart[*it]] == cp; ++it)
    if (keyStart[*it + 1] - keyStart[*it] == 1) found = (int)*it;
  return found;
}

std::string encode(const std::string &s) {
  if (!ok) return s;
  // code points (U+FE0F dropped: it only asks for emoji style) with where each one starts
  std::vector<uint32_t> c;
  std::vector<size_t> at;
  c.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    size_t from = i;
    uint32_t cp = nextCp(s, i);
    if (cp == 0xFE0F) continue;
    c.push_back(cp);
    at.push_back(from);
  }
  at.push_back(s.size());
  std::string o;
  o.reserve(s.size());
  size_t i = 0;
  while (i < c.size()) {
    uint32_t cp = c[i];
    int best = -1;
    size_t bestLen = 0;
    // ASCII only starts keycaps (#, *, 0-9 + U+20E3); plain digits and letters are never emoji
    bool candidate = cp >= 0x80 || (i + 1 < c.size() && c[i + 1] == 0x20E3);
    if (candidate) {
      auto it = std::lower_bound(byFirst.begin(), byFirst.end(), cp, [](uint32_t e, uint32_t v) { return keyCps[keyStart[e]] < v; });
      for (; it != byFirst.end() && keyCps[keyStart[*it]] == cp; ++it) {
        uint32_t e = *it, a = keyStart[e], len = keyStart[e + 1] - a;
        if (len <= bestLen || i + len > c.size()) continue;
        if (std::equal(keyCps.begin() + a, keyCps.begin() + a + len, c.begin() + i)) {
          best = (int)e;
          bestLen = len;
          break;  // longest first, so the first match is the best
        }
      }
    }
    if (best >= 0) {
      putUtf8(o, PUA + (uint32_t)best);
      i += bestLen;
    } else {
      o.append(s, at[i], (i + 1 < c.size() ? at[i + 1] : s.size()) - at[i]);
      i++;
    }
  }
  return o;
}

std::string decode(const std::string &s) {
  std::string o;
  o.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    size_t from = i;
    uint32_t cp = nextCp(s, i);
    if (cp >= PUA && cp <= PUA_END && ok && cp - PUA < n) o += sequence((int)(cp - PUA));
    else if (cp >= PUA && cp <= PUA_END) continue;  // an entry this pack doesn't have: drop it
    else o.append(s, from, i - from);
  }
  return o;
}

}  // namespace emoji
}  // namespace st
