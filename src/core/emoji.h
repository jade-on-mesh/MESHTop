// Colour emoji: the Twemoji pack (data/emoji.bin, made by tools/emoji/make_emoji_pack.py) and the text side
// of drawing it. Portable C++: the panel reads the pack from its "emoji" flash partition, the simulator from
// data/emoji.bin.
//
// Whole emoji sequences (flags, keycaps, skin tones, ZWJ families and professions) are one picture each. To
// keep them in one piece through LVGL, which draws one code point at a time, encode() swaps each sequence it
// knows for a single private-use code point, U+F0000 + its index in the pack; ui/emoji_font.cpp draws those.
// decode() turns them back into the real emoji before text leaves the screen (sending a message, saving a
// name).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace st {
namespace emoji {

constexpr uint32_t PUA = 0xF0000;   // first code point used for pack entries
constexpr uint32_t PUA_END = 0xFFFFD;

using ReadFn = std::function<bool(uint32_t off, uint32_t len, uint8_t *dst)>;  // random access to the pack

bool load(ReadFn read);  // reads the index into memory; false (and emoji stay off) if there's no valid pack
bool ready();
int count();
int px();                                       // the pictures' size in the pack
bool png(int idx, std::vector<uint8_t> &out);   // the PNG for one entry

std::string encode(const std::string &utf8);  // known emoji sequences -> one private-use code point each
std::string decode(const std::string &text);  // private-use code points -> the real emoji again
std::string glyph(int idx);                   // UTF-8 of entry idx's private-use code point
std::string sequence(int idx);                // UTF-8 of entry idx's real emoji (U+FE0F added where it's usual)
int single(uint32_t cp);                      // entry that is exactly this one code point, or -1

// search by name and keyword (CLDR's English names, e.g. "thumbs up", "cat", "flag japan"): picker entries,
// best match first. Every word typed has to start a word of the emoji's name or keywords.
std::vector<uint16_t> search(const std::string &query, size_t max = 300);
std::string name(int idx);  // the emoji's name ("thumbs up"), or empty
// skin tone (and mixed skin tone) variants of a picker entry; empty if it has none
std::vector<uint16_t> variants(int idx);

struct Category {
  std::string name;
  std::vector<uint16_t> items;  // entries, in Unicode's order, without skin tone variants
};
const std::vector<Category> &categories();

// UTF-8 helpers
void putUtf8(std::string &out, uint32_t cp);
// Decode one code point at s[i]; advances i. Returns 0xFFFD for broken bytes.
uint32_t nextCp(const std::string &s, size_t &i);

}  // namespace emoji
}  // namespace st
