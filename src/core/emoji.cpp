#include "emoji.h"

#include <algorithm>
#include <cctype>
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
static XVec<char> nameText;                        // all names back to back: "name|kw|kw..."
static XVec<uint32_t> nameEntry, nameStart, nameLen;  // per named entry: emoji, where its text is, how long
static XVec<uint16_t> varData;                     // variant lists back to back
static XVec<uint32_t> varEntry, varStart, varCount;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool ready() { return ok; }
int count() { return ok ? (int)n : 0; }
int px() { return (int)size; }
const std::vector<Category> &categories() { return cats; }

bool load(ReadFn read) {
  ok = false;
  rd = std::move(read);
  uint8_t h[60];
  if (!rd || !rd(0, 44, h) || memcmp(h, "MTEMOJI1", 8) != 0) return false;
  uint32_t version = le32(h + 8);
  if (version != 1 && version != 2) return false;
  if (version == 2 && !rd(0, 60, h)) return false;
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
  // version 2: names (search) and skin tone variants
  nameText.clear();
  nameEntry.clear();
  nameStart.clear();
  nameLen.clear();
  varData.clear();
  varEntry.clear();
  varStart.clear();
  varCount.clear();
  if (version == 2) {
    uint32_t nOff = le32(h + 44), nLen = le32(h + 48), vOff = le32(h + 52), vLen = le32(h + 56);
    if (nLen && nLen < 1000000) {
      XVec<uint8_t> b2(nLen);
      if (rd(nOff, nLen, b2.data()) && nLen >= 2) {
        uint32_t cnt = b2[0] | b2[1] << 8;
        size_t q = 2;
        nameText.reserve(nLen);
        for (uint32_t i = 0; i < cnt && q + 3 <= nLen; i++) {
          uint32_t e = b2[q] | b2[q + 1] << 8;
          uint8_t l = b2[q + 2];
          q += 3;
          if (q + l > nLen) break;
          nameEntry.push_back(e);
          nameStart.push_back((uint32_t)nameText.size());
          nameLen.push_back(l);
          nameText.insert(nameText.end(), (const char *)&b2[q], (const char *)&b2[q] + l);
          q += l;
        }
      }
    }
    if (vLen && vLen < 1000000) {
      XVec<uint8_t> b3(vLen);
      if (rd(vOff, vLen, b3.data()) && vLen >= 2) {
        uint32_t cnt = b3[0] | b3[1] << 8;
        size_t q = 2;
        for (uint32_t i = 0; i < cnt && q + 3 <= vLen; i++) {
          uint32_t e = b3[q] | b3[q + 1] << 8;
          uint8_t k = b3[q + 2];
          q += 3;
          if (q + 2u * k > vLen) break;
          varEntry.push_back(e);
          varStart.push_back((uint32_t)varData.size());
          varCount.push_back(k);
          for (int j = 0; j < k; j++, q += 2) varData.push_back((uint16_t)(b3[q] | b3[q + 1] << 8));
        }
      }
    }
  }
  ok = true;
  return true;
}

std::vector<uint16_t> variants(int i) {
  std::vector<uint16_t> out;
  auto it = std::lower_bound(varEntry.begin(), varEntry.end(), (uint32_t)i);
  if (it == varEntry.end() || *it != (uint32_t)i) return out;
  size_t k = it - varEntry.begin();
  out.assign(varData.begin() + varStart[k], varData.begin() + varStart[k] + varCount[k]);
  return out;
}

std::string name(int i) {
  auto it = std::lower_bound(nameEntry.begin(), nameEntry.end(), (uint32_t)i);
  if (it == nameEntry.end() || *it != (uint32_t)i) return "";
  size_t k = it - nameEntry.begin();
  std::string t(nameText.data() + nameStart[k], nameLen[k]);
  size_t bar = t.find('|');
  return bar == std::string::npos ? t : t.substr(0, bar);
}

static std::vector<std::string> words(const std::string &s) {
  std::vector<std::string> w;
  std::string cur;
  for (char ch : s) {
    unsigned char c = (unsigned char)ch;
    if (isalnum(c) || c >= 0x80 || c == '+' || c == '#' || c == '*') cur += (char)tolower(c);
    else if (!cur.empty()) {
      w.push_back(cur);
      cur.clear();
    }
  }
  if (!cur.empty()) w.push_back(cur);
  return w;
}

std::vector<uint16_t> search(const std::string &query, size_t max) {
  std::vector<uint16_t> out;
  std::vector<std::string> q = words(query);
  if (!ok || q.empty() || nameEntry.empty()) return out;
  std::string ql;
  for (auto &w : q) ql += (ql.empty() ? "" : " ") + w;
  std::vector<std::pair<int, uint16_t>> hits;  // score (lower is better), emoji
  for (size_t k = 0; k < nameEntry.size(); k++) {
    std::string t(nameText.data() + nameStart[k], nameLen[k]);
    size_t bar = t.find('|');
    std::string nm = bar == std::string::npos ? t : t.substr(0, bar);
    std::vector<std::string> nw = words(nm), all = words(t);
    bool every = true, allInName = true;
    for (auto &w : q) {
      auto starts = [&](const std::vector<std::string> &v) {
        for (auto &x : v)
          if (x.compare(0, w.size(), w) == 0) return true;
        return false;
      };
      if (!starts(all)) {
        every = false;
        break;
      }
      if (!starts(nw)) allInName = false;
    }
    if (!every) continue;
    int score = nm == ql ? 0 : nm.compare(0, ql.size(), ql) == 0 ? 1 : allInName ? 2 : 3;
    score = score * 4096 + (int)std::min<size_t>(nm.size(), 4095);  // shorter names first within a rank
    hits.push_back({score, (uint16_t)nameEntry[k]});
  }
  std::stable_sort(hits.begin(), hits.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
  for (auto &h : hits) {
    if (out.size() >= max) break;
    out.push_back(h.second);
  }
  return out;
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
