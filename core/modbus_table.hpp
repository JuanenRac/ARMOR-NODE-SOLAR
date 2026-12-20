// ARMOR-NODE-SOLAR - reading a Modbus unit from a table of its registers: which register holds what, its type and its scale. It plans the reads and turns the answers into named values.
// Read only: the only request it can build is function 0x03 (driver_modbus.hpp). A Modbus port uses it when its dialect is "srne-mppt-table" (off by default); a new make is a table,
// checked on a computer, before it is wired in.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "driver_modbus.hpp"

namespace armor::solar::drivers {

enum class RegisterType : std::uint8_t { kU16, kS16, kU32, kS32 };   // the 32-bit ones take two registers, the high word first

struct TableField {
  std::uint16_t reg;
  RegisterType type;
  double scale;
  const char* name;
};

struct TableBlock {
  std::uint16_t first = 0, count = 0;
};

struct TableValue {
  const char* name = "";
  double value = 0;
};

inline std::uint16_t width_of(RegisterType type) { return type == RegisterType::kU32 || type == RegisterType::kS32 ? 2 : 1; }

// The reads that cover every field of a table, in the order of the registers. A read never asks for more than `most` registers, and never for registers no field names beyond `gap`
// of them in a row: a unit may refuse a read that touches a register it does not have. A `most` too small for a field leaves that field in a read of its own.
inline std::vector<TableBlock> plan_reads(const TableField* fields, std::size_t count, std::uint16_t most = 32, std::uint16_t gap = 0) {
  std::vector<TableField> sorted(fields, fields + count);
  std::sort(sorted.begin(), sorted.end(), [](const TableField& a, const TableField& b) { return a.reg < b.reg; });
  std::vector<TableBlock> blocks;
  for (const TableField& field : sorted) {
    const std::uint32_t end = static_cast<std::uint32_t>(field.reg) + width_of(field.type);   // the first register after the field
    if (!blocks.empty()) {
      TableBlock& last = blocks.back();
      const std::uint32_t covered = static_cast<std::uint32_t>(last.first) + last.count;
      if (field.reg <= covered + gap && end - last.first <= most) {
        if (end > covered) last.count = static_cast<std::uint16_t>(end - last.first);
        continue;
      }
    }
    blocks.push_back({field.reg, width_of(field.type)});
  }
  return blocks;
}

inline std::vector<std::uint8_t> block_request(std::uint8_t address, const TableBlock& block) { return modbus_read(address, block.first, block.count); }

// The values of the fields that lie wholly inside a block, from the data bytes of its answer (two per register, the high byte first). False, and nothing added, when the number of
// bytes is not that of the block.
inline bool decode_block(const TableBlock& block, const std::uint8_t* data, std::size_t length, const TableField* fields, std::size_t count, std::vector<TableValue>& out) {
  if (length != 2u * block.count) return false;
  for (std::size_t i = 0; i < count; ++i) {
    const TableField& field = fields[i];
    if (field.reg < block.first || static_cast<std::uint32_t>(field.reg) + width_of(field.type) > static_cast<std::uint32_t>(block.first) + block.count) continue;
    const std::uint8_t* at = data + 2u * static_cast<std::size_t>(field.reg - block.first);
    double raw = 0;
    if (width_of(field.type) == 1) {
      const std::uint16_t word = static_cast<std::uint16_t>((at[0] << 8) | at[1]);
      raw = field.type == RegisterType::kS16 ? static_cast<double>(static_cast<std::int16_t>(word)) : static_cast<double>(word);
    } else {
      const std::uint32_t word = (static_cast<std::uint32_t>(at[0]) << 24) | (static_cast<std::uint32_t>(at[1]) << 16) | (static_cast<std::uint32_t>(at[2]) << 8) | at[3];
      raw = field.type == RegisterType::kS32 ? static_cast<double>(static_cast<std::int32_t>(word)) : static_cast<double>(word);
    }
    out.push_back({field.name, raw * field.scale});
  }
  return true;
}

// The first block of an SRNE charge controller written as a table: the same registers and scales as ModbusDriver's kSrneMppt, which a test holds it to.
inline constexpr TableField kSrneMpptTable[] = {
    {0x0100, RegisterType::kU16, 1, "battery_percent"}, {0x0101, RegisterType::kU16, 0.1, "battery_v"}, {0x0102, RegisterType::kU16, 0.1, "battery_charge_a"},
    {0x0107, RegisterType::kU16, 0.1, "pv_v"},          {0x0108, RegisterType::kU16, 0.1, "pv_a"},      {0x0109, RegisterType::kU16, 1, "pv_w"},
};

// A charge controller read from a table: the reads the plan gives, one after another, every one essential. The names of the fields say which figure each one is.
class ModbusTableDriver final : public Driver {
 public:
  ModbusTableDriver(const TableField* fields, std::size_t count, std::uint8_t address = 1) : fields_(fields), count_(count), blocks_(plan_reads(fields, count)), address_(address) {}
  bool inverter() const override { return true; }

  std::vector<std::uint8_t> begin() override {
    out_ = Out();
    error_ = "";
    at_ = 0;
    return request();
  }

  Rx feed(std::uint8_t byte, std::vector<std::uint8_t>& next) override {
    if (length_ == 0 && byte != address_) return Rx::kMore;
    if (length_ >= frame_.size()) { length_ = 0; return Rx::kMore; }
    frame_[length_++] = byte;
    if (length_ < 3) return Rx::kMore;
    const bool refusal = frame_[1] == 0x83;
    if (!refusal && (frame_[1] != 0x03 || frame_[2] != blocks_[at_].count * 2)) { length_ = 0; return Rx::kMore; }
    const std::size_t whole = refusal ? 5 : 5u + frame_[2];
    if (length_ < whole) return Rx::kMore;
    length_ = 0;
    const std::uint16_t crc = crc16_modbus(frame_.data(), whole - 2);
    if (frame_[whole - 2] != static_cast<std::uint8_t>(crc) || frame_[whole - 1] != static_cast<std::uint8_t>(crc >> 8)) return bad("crc");
    if (refusal) return bad("nak");
    std::vector<TableValue> values;
    if (!decode_block(blocks_[at_], frame_.data() + 3, frame_[2], fields_, count_, values)) return bad("format");
    for (const TableValue& value : values) take(value);
    if (++at_ >= blocks_.size()) {
      out_.status.charging = out_.status.battery_charge_a > 0;
      out_.status.scc_charging = out_.status.charging;
      return Rx::kDone;
    }
    next = request();
    return Rx::kNext;
  }

  Rx timeout(std::vector<std::uint8_t>&) override { length_ = 0; return bad("timeout"); }

 private:
  std::vector<std::uint8_t> request() {
    length_ = 0;
    command_ = "registers of the table";
    return block_request(address_, blocks_[at_]);
  }
  void take(const TableValue& value) {
    const std::string_view name = value.name;
    voltronic::Status& o = out_.status;
    if (name == "battery_percent") o.battery_percent = value.value;
    else if (name == "battery_v") o.battery_v = value.value;
    else if (name == "battery_charge_a") o.battery_charge_a = value.value;
    else if (name == "pv_v") o.pv_v = value.value;
    else if (name == "pv_a") o.pv_a = value.value;
    else if (name == "pv_w") { o.pv_w = value.value; o.has_pv_w = true; }
  }

  const TableField* fields_;
  std::size_t count_;
  std::vector<TableBlock> blocks_;
  std::uint8_t address_;
  std::array<std::uint8_t, 5 + 2 * 32> frame_{};   // plan_reads never asks for more than 32 registers
  std::size_t length_ = 0, at_ = 0;
};

}  // namespace armor::solar::drivers
