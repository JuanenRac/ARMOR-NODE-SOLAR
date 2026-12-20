// ARMOR-NODE-SOLAR - host test of core/hmac_sha256.hpp against the published vectors (RFC 4231), the key sizes around the block size and a message cut in pieces. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "../core/hmac_sha256.hpp"

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

std::string mac(const std::vector<std::uint8_t>& key, const std::string& message) {
  return armor::hash::to_hex(armor::hash::hmac_sha256(key.data(), key.size(), message));
}
}  // namespace

int main() {
  using armor::hash::Sha256;
  // RFC 4231 test cases 1, 2 and 6 (the key longer than the 64-byte block is hashed first)
  CHECK(mac(std::vector<std::uint8_t>(20, 0x0b), "Hi There") == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
  CHECK(mac({'J', 'e', 'f', 'e'}, "what do ya want for nothing?") == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  CHECK(mac(std::vector<std::uint8_t>(131, 0xaa), "Test Using Larger Than Block-Size Key - Hash Key First") ==
        "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
  // the key of exactly one block is used as it is, one byte more is hashed
  CHECK(mac(std::vector<std::uint8_t>(64, 0xaa), "edge") == "6a599c2e1bd634e06e5e757c87aefabb46596905a0e71e41cd131e931dc8dd3d");
  CHECK(mac(std::vector<std::uint8_t>(65, 0xaa), "edge") == "35b8c3e65dabe81902fa78f61def8031fb2bb3b9af41bfc2ff0c84063069e566");
  // an empty key and an empty message
  CHECK(mac({}, "") == "b613679a0814d9ec772f95d778c35fc5ff1697c493715653c6c712144292c5ad");
  // the digest as hex: 64 lower-case characters; the two overloads agree
  const std::vector<std::uint8_t> key{1, 2, 3};
  const auto digest = armor::hash::hmac_sha256(key.data(), key.size(), "x");
  const std::string hex = armor::hash::to_hex(digest);
  CHECK(hex.size() == 64 && hex == armor::hash::to_hex(digest.data(), digest.size()));
  CHECK(hex.find_first_not_of("0123456789abcdef") == std::string::npos);
  // hex back to bytes: lower-case only, an even number of digits
  std::string bytes;
  CHECK(armor::hash::from_hex("00ff7a", bytes) && bytes == std::string("\x00\xff\x7a", 3));
  CHECK(armor::hash::from_hex("", bytes) && bytes.empty());
  CHECK(!armor::hash::from_hex("abc", bytes));          // odd length
  CHECK(!armor::hash::from_hex("AB", bytes));           // a capital letter
  CHECK(!armor::hash::from_hex("0g", bytes));           // a stray character
  CHECK(!armor::hash::from_hex("g0", bytes));
  CHECK(!armor::hash::from_hex("0/", bytes) && !armor::hash::from_hex("0:", bytes));
  // a message fed in pieces gives the digest of the whole one
  Sha256 whole, pieces;
  const std::string text(200, 'q');
  whole.update(text);
  for (std::size_t i = 0; i < text.size(); i += 7) pieces.update(text.substr(i, 7));
  CHECK(whole.finish() == pieces.finish());
  std::printf(g_failures == 0 ? "hmac_sha256: all checks passed\n" : "hmac_sha256: %d checks failed\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}
