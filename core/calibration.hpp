// ARMOR-NODE-SOLAR - the correction of an inverter's current and power readings by a factor per port.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
//
// Some inverters read a little high or low against an external meter. Each inverter port may carry two factors (1.00 by default: nothing changes):
//   current factor: the battery's charge and discharge current, the PV current (and the second PV input's), the charging current of the units of a parallel system.
//   power factor:   the output power in W and VA, the PV power (and the second PV input's), the output power of the units and the totals of a parallel system.
// The factors are applied ONCE, here on the node, before the message is built; a client (the server, Studio, the apps) shows what it receives and must not
// multiply again. Voltages, frequencies, percentages and temperatures are never touched. After the factors the absurd-value limits (voltronic::hold_limits) run
// again, so a corrected reading can never put a number beyond what the contract accepts.
#pragma once
#include <cmath>
#include <vector>

#include "voltronic.hpp"

namespace armor::solar::calibration {

constexpr double kMinFactor = 0.5;
constexpr double kMaxFactor = 2.0;

struct Factors {
  double current = 1.0;
  double power = 1.0;
  bool active() const { return current != 1.0 || power != 1.0; }
};

// A factor as it is stored: two decimals, inside the range; anything else (NaN, out of range) is not a factor.
inline bool valid_factor(double value) { return std::isfinite(value) && value >= kMinFactor - 1e-9 && value <= kMaxFactor + 1e-9; }
inline double rounded(double value) { return std::floor(value * 100.0 + 0.5) / 100.0; }

inline void apply(voltronic::Status& s, const Factors& f) {
  if (!f.active()) return;
  s.battery_charge_a *= f.current;
  s.battery_discharge_a *= f.current;
  s.pv_a *= f.current;
  s.out_w *= f.power;
  s.out_va *= f.power;
  s.pv_w *= f.power;
  voltronic::hold_limits(s);   // after the correction, as before it: an absurd reading stays held at its limit
}

inline void apply(voltronic::Pv2& p, const Factors& f) {
  if (!f.active()) return;
  p.current_a = voltronic::hold(p.current_a * f.current, 0, 500);
  p.power_w = voltronic::hold(p.power_w * f.power, 0, 100000);
}

inline void apply(std::vector<voltronic::ParallelUnit>& units, const Factors& f) {
  if (!f.active()) return;
  for (voltronic::ParallelUnit& u : units) {
    u.charging_a = voltronic::hold(u.charging_a * f.current, 0, 100000);
    u.total_charging_a = voltronic::hold(u.total_charging_a * f.current, 0, 100000);
    u.out_va = voltronic::hold(u.out_va * f.power, 0, 100000);
    u.out_w = voltronic::hold(u.out_w * f.power, 0, 100000);
    u.total_out_va = voltronic::hold(u.total_out_va * f.power, 0, 1000000);
    u.total_out_w = voltronic::hold(u.total_out_w * f.power, 0, 1000000);
  }
}

}  // namespace armor::solar::calibration
