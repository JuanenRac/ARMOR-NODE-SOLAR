// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
// GPL-3.0-or-later - see LICENSE
// ARMOR-NODE-SOLAR - host test of core/battery_code.hpp: the code of the QR of a battery label and of a slot. No hardware.
#include <cstdio>
#include <string>

#include "../core/battery_code.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)
}  // namespace

int main() {
  using namespace armor::solar::battery_code;

  // a plain label round-trips
  CHECK(encode("pylontech", "ABC123") == "ARMOR-BAT:pylontech:ABC123");
  const auto plain = decode("ARMOR-BAT:pylontech:ABC123");
  CHECK(plain && plain->brand == "pylontech" && plain->serial == "ABC123");

  // the characters that need escaping are written as %XX in upper-case hex and come back
  CHECK(encode("a b", "x:y%z") == "ARMOR-BAT:a%20b:x%3Ay%25z");
  const auto odd = decode("ARMOR-BAT:a%20b:x%3Ay%25z");
  CHECK(odd && odd->brand == "a b" && odd->serial == "x:y%z");
  CHECK(encode("m", std::string("\xC3\xA9", 2)) == "ARMOR-BAT:m:%C3%A9");   // the bytes of the UTF-8 text
  const auto utf = decode("ARMOR-BAT:m:%c3%a9");                              // lower-case hex is read as well
  CHECK(utf && utf->serial == std::string("\xC3\xA9", 2));
  CHECK(encode("m", std::string("\x01\x7F", 2)) == "ARMOR-BAT:m:%01%7F");     // control bytes and DEL are escaped
  const auto ctl = decode("ARMOR-BAT:m:%01%7F");
  CHECK(ctl && ctl->serial == std::string("\x01\x7F", 2));
  const auto low = decode("ARMOR-BAT:m:%0a%FF");
  CHECK(low && low->serial.size() == 2 && low->serial[0] == '\n');

  // a code that decode() refuses
  CHECK(!decode(""));
  CHECK(!decode("ARMOR-BAT:"));                      // nothing after the prefix
  CHECK(!decode("ARMOR-BAX:a:b"));                   // another prefix
  CHECK(!decode("ARMOR-BAT:a"));                     // one field only
  CHECK(!decode("ARMOR-BAT:a:b:c"));                 // a field too many
  CHECK(!decode("ARMOR-BAT::b"));                    // empty brand
  CHECK(!decode("ARMOR-BAT:a:"));                    // empty serial
  CHECK(!decode("ARMOR-BAT:a:b%"));                  // a %XX cut at the end
  CHECK(!decode("ARMOR-BAT:a:b%4"));
  CHECK(!decode("ARMOR-BAT:a:%4"));
  CHECK(!decode("ARMOR-BAT:a:%ZZ"));                 // not hex
  CHECK(!decode("ARMOR-BAT:a:%4Z"));
  CHECK(!decode("ARMOR-BAT:a:%Z4"));
  CHECK(!decode("ARMOR-BAT:a:b c"));                 // a raw space should have been escaped
  CHECK(!decode(std::string("ARMOR-BAT:a:b") + static_cast<char>(0x80)));   // a raw byte outside ASCII
  CHECK(!decode(std::string("ARMOR-BAT:a:b") + static_cast<char>(0x7F)));
  CHECK(!decode("ARMOR-BAT:a:" + std::string(kMaxField + 1, 'x')));   // too long
  CHECK(decode("ARMOR-BAT:a:" + std::string(kMaxField, 'x')).has_value());   // the longest accepted
  std::string escaped_long;
  for (std::size_t i = 0; i <= kMaxField; ++i) escaped_long += "%41";
  CHECK(!decode("ARMOR-BAT:a:" + escaped_long));     // too long once decoded

  // encodable(): both fields filled and within kMaxField
  CHECK(encodable("a", "b"));
  CHECK(!encodable("", "b"));
  CHECK(!encodable("a", ""));
  CHECK(encodable(std::string(kMaxField, 'a'), std::string(kMaxField, 'b')));
  CHECK(!encodable(std::string(kMaxField + 1, 'a'), "b"));
  CHECK(!encodable("a", std::string(kMaxField + 1, 'b')));

  // the brand id of a maker
  CHECK(brand_id("Pylontech") == "pylontech");
  CHECK(brand_id("Deye / Sol-Ark") == "deye-sol-ark");
  CHECK(brand_id("  --A  B--  ") == "a-b");
  CHECK(brand_id("") == "unknown");
  CHECK(brand_id("!!!") == "unknown");

  // the code of a slot
  CHECK(slot_encodable("node-1", "bat_a", 1) && slot_encodable("n", "d", 16));
  CHECK(!slot_encodable("node-1", "bat_a", 0) && !slot_encodable("node-1", "bat_a", 17));
  CHECK(!slot_encodable("", "d", 1) && !slot_encodable("n", "", 1));
  CHECK(!slot_encodable("Node", "d", 1) && !slot_encodable("n", "d.x", 1));
  CHECK(!slot_encodable(std::string(kMaxField + 1, 'n'), "d", 1));
  CHECK(slot_encodable(std::string(kMaxField, 'n'), "d", 1));
  CHECK(slot_encode("node-1", "bat_a", 7) == "ARMOR-SLOT:node-1:bat_a:7");
  const auto slot = slot_decode("ARMOR-SLOT:node-1:bat_a:16");
  CHECK(slot && slot->node == "node-1" && slot->device == "bat_a" && slot->position == 16);
  const auto first = slot_decode("ARMOR-SLOT:n:d:1");
  CHECK(first && first->position == 1);
  CHECK(!slot_decode(""));
  CHECK(!slot_decode("ARMOR-SLOT:"));
  CHECK(!slot_decode("ARMOR-SLOX:n:d:1"));
  CHECK(!slot_decode("ARMOR-SLOT:n"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d:1:2"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d:"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d:01"));          // a leading zero
  CHECK(!slot_decode("ARMOR-SLOT:n:d:0"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d:17"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d:100"));         // three digits
  CHECK(!slot_decode("ARMOR-SLOT:n:d:1a"));
  CHECK(!slot_decode("ARMOR-SLOT:n:d:a"));
  CHECK(!slot_decode("ARMOR-SLOT:N:d:1"));           // a name with other characters
  CHECK(!slot_decode("ARMOR-SLOT::d:1"));

  std::printf(g_failures == 0 ? "battery_code: all checks passed\n" : "battery_code: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
