// ARMOR-NODE-SOLAR - the code printed in the QR of a battery label: ARMOR-BAT:<brand>:<serial>. The brand is the lowercase id the screen gives the maker (pylontech), the serial the
// one the battery reports. In both fields ':' '%', the space and every byte outside printable ASCII are written as %XX (upper-case hex, the bytes of the UTF-8 text), so that the code
// is plain ASCII and splits on its two colons. decode() takes back what encode() wrote and refuses anything else; panel/labels.js writes the same text (tests/battery_code_vectors.json).
// Pure: tested on a computer.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace armor::solar::battery_code {

constexpr std::string_view kPrefix = "ARMOR-BAT:";
constexpr std::size_t kMaxField = 64;   // decoded bytes of the brand or of the serial: a longer one is not a battery label

struct BatteryCode {
  std::string brand;
  std::string serial;
};

namespace detail {

inline bool plain(unsigned char c) { return c > 0x20 && c < 0x7F && c != ':' && c != '%'; }

inline void escape(std::string& out, std::string_view field) {
  constexpr char kHex[] = "0123456789ABCDEF";
  for (const char raw : field) {
    const auto c = static_cast<unsigned char>(raw);
    if (plain(c)) {
      out += raw;
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 0x0F];
    }
  }
}

inline int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// One field back: only plain characters and complete %XX; never empty, never longer than kMaxField.
inline std::optional<std::string> unescape(std::string_view field) {
  if (field.empty()) return std::nullopt;
  std::string out;
  for (std::size_t i = 0; i < field.size(); ++i) {
    const auto c = static_cast<unsigned char>(field[i]);
    if (c == '%') {
      if (i + 2 >= field.size()) return std::nullopt;
      const int high = hex_value(field[i + 1]), low = hex_value(field[i + 2]);
      if (high < 0 || low < 0) return std::nullopt;
      out += static_cast<char>(high * 16 + low);
      i += 2;
    } else if (plain(c)) {
      out += static_cast<char>(c);
    } else {
      return std::nullopt;
    }
    if (out.size() > kMaxField) return std::nullopt;
  }
  return out;
}

}  // namespace detail

// Whether the code of a battery can be read back by decode(): both fields filled and none longer than kMaxField bytes. A label whose serial number does not fit gets no QR
// instead of a QR the screen would refuse as not being a battery label.
inline bool encodable(std::string_view brand, std::string_view serial) {
  return !brand.empty() && !serial.empty() && brand.size() <= kMaxField && serial.size() <= kMaxField;
}

// The text of the QR for one battery.
inline std::string encode(std::string_view brand, std::string_view serial) {
  std::string out(kPrefix);
  detail::escape(out, brand);
  out += ':';
  detail::escape(out, serial);
  return out;
}

// The brand and the serial of a scanned code; nothing when the text is not a battery label of this family (another prefix, a missing or extra field, a broken %XX, a raw byte
// that should have been escaped, an empty or too long field).
inline std::optional<BatteryCode> decode(std::string_view text) {
  if (text.size() <= kPrefix.size() || text.substr(0, kPrefix.size()) != kPrefix) return std::nullopt;
  const std::string_view rest = text.substr(kPrefix.size());
  const std::size_t colon = rest.find(':');
  if (colon == std::string_view::npos || rest.find(':', colon + 1) != std::string_view::npos) return std::nullopt;
  std::optional<std::string> brand = detail::unescape(rest.substr(0, colon));
  std::optional<std::string> serial = detail::unescape(rest.substr(colon + 1));
  if (!brand || !serial) return std::nullopt;
  return BatteryCode{std::move(*brand), std::move(*serial)};
}

// The brand id of a maker as the server names it: lowercase letters and digits, any other run of characters a single '-', none at the ends ("Pylontech" -> "pylontech",
// "Deye / Sol-Ark" -> "deye-sol-ark"). "unknown" when the maker is not known.
inline std::string brand_id(std::string_view maker) {
  std::string out;
  bool gap = false;
  for (const char raw : maker) {
    char c = raw;
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      if (gap && !out.empty()) out += '-';
      gap = false;
      out += c;
    } else {
      gap = true;
    }
  }
  return out.empty() ? std::string("unknown") : out;
}

// ---- the code of the QR of a slot: ARMOR-SLOT:<node>:<device>:<position> ---------------------------------------------------------------------------------------------------------
// The second sticker of the service mode, the one of the slot of a module (the first is the label of the battery above). `device` is the battery port of the node and `position` the
// ADDRESS of the module on the bus of that port, 1 to 16, written as digits with no leading zero; node and device are lowercase letters, digits, '-' and '_' (at most kMaxField).
// The same text as slot_code of ARMOR-COMMON and as panel/labels.js (tests/battery_code_vectors.json). Nothing in it is secret.
constexpr std::string_view kSlotPrefix = "ARMOR-SLOT:";
constexpr int kSlotMin = 1;
constexpr int kSlotMax = 16;

struct SlotCode {
  std::string node;
  std::string device;
  int position = 0;
};

namespace detail {

inline bool slot_name(std::string_view name) {
  if (name.empty() || name.size() > kMaxField) return false;
  for (const char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  return true;
}

}  // namespace detail

// Whether the slot has a code decode_slot() takes back: a valid node and device and a position from 1 to 16.
inline bool slot_encodable(std::string_view node, std::string_view device, int position) {
  return detail::slot_name(node) && detail::slot_name(device) && position >= kSlotMin && position <= kSlotMax;
}

// The text of the QR of one slot (only for what slot_encodable() accepts).
inline std::string slot_encode(std::string_view node, std::string_view device, int position) {
  std::string out(kSlotPrefix);
  out.append(node);
  out += ':';
  out.append(device);
  out += ':';
  out += std::to_string(position);
  return out;
}

// The node, the device and the address of a scanned slot code; nothing for anything else (another prefix, a missing or extra field, a name with other characters, a position that
// is not digits, has a leading zero or is outside 1 to 16).
inline std::optional<SlotCode> slot_decode(std::string_view text) {
  if (text.size() <= kSlotPrefix.size() || text.substr(0, kSlotPrefix.size()) != kSlotPrefix) return std::nullopt;
  const std::string_view rest = text.substr(kSlotPrefix.size());
  const std::size_t first = rest.find(':');
  if (first == std::string_view::npos) return std::nullopt;
  const std::size_t second = rest.find(':', first + 1);
  if (second == std::string_view::npos || rest.find(':', second + 1) != std::string_view::npos) return std::nullopt;
  const std::string_view node = rest.substr(0, first), device = rest.substr(first + 1, second - first - 1), digits = rest.substr(second + 1);
  if (digits.empty() || digits.size() > 2 || digits[0] == '0') return std::nullopt;
  int position = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return std::nullopt;
    position = position * 10 + (c - '0');
  }
  if (!slot_encodable(node, device, position)) return std::nullopt;
  return SlotCode{std::string(node), std::string(device), position};
}

}  // namespace armor::solar::battery_code
