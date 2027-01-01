# The messages of a gateway node (contract version 0)

This is the shape the library produces (`core/solar_json.hpp`). The messages are part of ARMOR-COMMON (schemas `solar_inverter` and `solar_battery`, with
conformance vectors), ARMOR-SERVER reads them, and `tests/check_samples.py` validates what this library prints against that contract.

```
armor/solar/<node>/<device>/state        JSON, one message per device, every few seconds and on a change
```

`<node>` and `<device>` are lowercase letters, digits, `-` and `_`, at most 32 characters, not starting with `-` or `_`. `timestamp_ms` is the node's clock.

## Inverter

```json
{"kind":"inverter","node_id":"solar-1","device":"axpert-1","timestamp_ms":1000,"mode":"line",
 "grid_v":232.0,"grid_hz":50.0,"out_v":230.0,"out_hz":50.0,"out_va":161,"out_w":119,"load_percent":3,
 "battery_v":57.50,"battery_a":12.0,"battery_percent":100,"pv_v":103.8,"pv_a":14.0,"pv_w":856,"heatsink_c":69,
 "ac_charging":false,"pv_charging":true,"load_on":true,"warnings":["line_fail"]}
```

`mode` is `power_on`, `standby`, `line`, `battery`, `fault`, `power_saving`, `shutdown` or `unknown`. `battery_a` is positive while charging.
`warnings` are the active flags of `QPIWS` by name (see PROTOCOLS.md). A REVO inverter has no warning query: its message also carries `"warnings_known":false`, so the empty list is read as "unknown" and not as "no warnings" (the field is absent for the other dialects).

A number the inverter sends beyond what is possible (a load of 255 %, a heat sink at 900 degrees) is held at the limit the contract accepts so the message still goes out; the held values are named in `"clamped":["load_percent"]`, so a consumer shows them as not real. The field is absent when nothing was held.

If the port has calibration factors (`current_factor`, `power_factor`; see NODE_FIRMWARE.md), the currents and powers of the message are already multiplied by them, once, by the node: a client must show them as they are. With the factors at 1.00 the message is exactly the reading.

Optional, when the port asks for them (see PROTOCOLS.md): `model_name` (the model name the inverter gives to `QMN`; simulator only until tried on an inverter), `pv2_v`, `pv2_a` and `pv2_w` (a second PV input; `pv_w` is then the sum of both), and for a parallel system `units` (up to ten entries with `unit`, `mode` and, when known, `serial`, `fault_code`, `grid_v`, `out_v`, `out_va`, `out_w`, `load_percent`, `battery_v`, `battery_percent`, `pv_v` and `charging_a`) with `total_out_w`, `total_out_va`, `total_load_percent` and `total_charging_a`.

## Battery stack

```json
{"kind":"battery","node_id":"solar-1","device":"us3000-1","timestamp_ms":3000,"modules":2,"state":"discharging",
 "voltage_v":49.87,"current_a":-2.59,"temperature_min_c":19.5,"temperature_max_c":25.0,"cell_min_v":3.328,"cell_max_v":3.349,
 "soc_percent":88,"alarm":false,
 "stack":[{"n":1,"present":true,"voltage_v":49.872,"current_a":-1.28,"temperature_c":22.0,"soc_percent":88,"state":"Dischg"},{"n":2,"present":false}]}
```

A module may also carry `cells_v` (the voltage of each cell, in order), `temperatures_c` (each temperature sensor), `capacity_ah` and `full_capacity_ah` (what is left

**Labelled temperatures and hardware.** From the console a module also carries `temperature_low_c` / `temperature_high_c` (Tlow and Thigh of `pwr`), `temperature_sensors` (the electronics from `pwr`'s Tempr as `bms`, each group of cells that share a sensor in the Tempr column of `bat N` as `cells` with a label such as `1-5`, and `mos` from MosTempr, each with the battery's own state word) and `cells_coulomb_percent` (the Coulomb column of `bat N`). With a model the shared rules of ARMOR-COMMON know (`core/pylontech_hardware.hpp`, generated from `pylontech_hardware.json`), it carries `hardware` (year, plant and revision read from the serial number, likely board, exact chip when known, cells in series, family; `source` `deduced_serial`) and the stack `mix_notes`. Over RS485 the serial number of `0x93` now reaches the module with its chip.

**What an inverter measures and what it does not have.** PI00/PI16 give `grid_w` (with the sign digit of the reply: positive taking from the grid), `grid_a`, `out_a` and up to three panel inputs apart (`pv2_*`, `pv3_*`); PI17 gives the real panel currents, `grid_a`, `out_a`, `grid_w` (its sign from the line direction) and `battery_w`; a Growatt gives `grid_a` (Iac1) and `grid_w` (what it feeds, negative). `pv_a_source` is `calculated` where the protocol has no panel current. The required numbers an equipment does not have are carried as 0 and named in `not_reported` (a Growatt read by these registers has no battery and no output of its own; a PI34 charge controller has no AC side; what a PI00/PI16 marks with dashes). A battery on CAN adds to `bms_system` its charge and discharge voltages, its current limits, the number of modules and its requests (`charge_allowed`, `discharge_allowed`, `force_charge`). Tried with the simulator and hand-written replies only.

**Which way the power flows at the grid.** With `grid_w` the message also carries `grid_direction`: `import` while the inverter takes more than the port's `grid_idle_w` watts from the grid, `export` while it feeds more than that, `idle` in between (either way; 30 W by default, 0 to 1000, see NODE_FIRMWARE.md), so the noise of the meter around zero is not told as a flow. It is left out with `grid_w`: an inverter that does not report its grid power has no direction.
and what the module holds when full), and `cycles`; and, when the console tells them, `model`, `board_version`, `main_soft_version` and `soft_version` of the module, its `serial` number (private data, see below), `board`, `chip`, `specification`, `boot_version`, `comm_version` and `release_date`, `cell_count`, `max_charge_a` and `max_discharge_a` (the current the module says it allows,
positive), `console_baud`, `soh_counts` and `soh_abnormal` (the health of each cell, and the cells counted from 0 that are not `Normal`), `counters` (the life counters of `stat`) and `last_event` (the newest entry of the module's event log, as printed); the stack carries `model`, `capacity_ah`, `full_capacity_ah` (the sums of its modules, each left out unless every present module told it; a module that has not told its full capacity counts in `full_capacity_ah` as the others when they all told the same one and name no different model, and then the total is an estimate: it is there while a present module has no `full_capacity_ah`), `energy_kwh` (the remaining
energy at the mean voltage) and `cycles` (the highest of its modules). A field the battery did not report is left out.

The console lists sixteen places whatever is connected: `stack` ends at the last battery that is there, or has been since the node started, so the empty places after it are not sent (one between two batteries is, with `present: false`).

**The chemistry of the port.** A battery port set to LTO or Li-ion, or with a nominal voltage, sends `chemistry`, `nominal_v` and `cell_limits` (the voltages of a cell it warns and alarms at), so that the screens judge the cells as the node does.

**What else a module may carry.** `cells_capacity_mah` (the charge every cell counts, from the console's `bat`), `battery_time` (the battery's own clock, from the Time column of `pwr`: compared with `timestamp_ms` it shows how far it has drifted), `manufacture_date` (JBD), and `serial` and `specification` of a JK or PACE pack. `manufacturer_source` is `configured` when the maker is the one written in the settings of the port. An inverter with three phases sends `phases`; a PI18 sends `grid_direction` without `grid_w`. The server must be updated before a node that sends any of these.

**The port to order a module through.** A module read through a Pylontech console carries `console_port`: the node port (1 to 10) whose console it answers on (on a multiplexer board, the port of its channel), the `port` of a battery command for it. It is left out for RS485, CAN and the other battery management systems.

**What is wrong with a battery.** A module may carry `flags`: each state column that is not the normal one, and each cell's own from the `bat` table, with the console's word (`{"column":"voltage","word":"UV","cell":3}`; `cell` counts from 0 and is left out for the module's own columns). A word is a notice (`High`, `Low`, `COCAlm`, `DOCAlm`: not an alarm), a fault of the battery's electronics (`SysError`) or, any other, a protection or an alarm; a word never seen is shown as it is. `cells_unread` lists the cells (from 0) that read 0 V two turns in a row: the battery does not read them. Such a battery has `alarm: true` and those cells do not count in `cell_min_v`. A first table with a cell at 0 V is held back, so one spoiled line is not told as a fault. From another battery management system the flags are its protections by name in the column `system`, without a cell: ANT-BMS `Chg:<name>` or `Dsg:<name>` for the MOSFET that a protection switched off, JK and JBD one flag per bit of their alarm or protection word (see PROTOCOLS.md); a Pylontech RS485 stack adds the cells that `0x44` calls low, high or in error (`voltage`, with the cell). The sensors of those systems are labelled in `temperature_sensors` (`probe` T1.., `mos`, `bms`).

**Who made it.** `manufacturer` and `manufacturer_source` (`reported`: the equipment said it; `deduced`: its protocol or model leaves no doubt) are in the inverter message, the stack and each module. A Pylontech console's `info` says it in its `Manufacturer` line; a US2000, US3000, US5000, UP5000 or US2KBPL that does not is deduced; DALY, JBD, JK, ANT and VE.Direct are deduced from the protocol; the Voltronic dialects and the Modbus maps are sold under many names and say nothing. Unknown is left out.

**Impossible figures.** A figure beyond the contract's limits (bytes lost on the line, a row run into the next, not a number) is left out and the rest of the reading goes: one such figure would make the server refuse the whole message.

**A module that stopped answering.** A listed module that does not answer for the time of the port's `absent_after_min` setting is counted out of the stack: its row has `present: false` and `absent: true`, and the message carries `modules_absent` (how many; left out when none). Absent modules are in no total (`modules`, voltage, capacity, `alarm`). The owner can forget them by hand (the panel's *Forget absent modules*), and then their rows are no longer sent.

With no module present the message has `modules: 0` and the empty `stack`, and no other reading: the node says the battery does not answer instead of inventing numbers.
`current_a` is the sum of the modules (negative discharging), `voltage_v` their mean, `soc_percent` the mean state of charge (left out when unknown: the contract has no nulls).

- `pv_energy_total_wh` (from the inverter's `QET` answer) is **provisional**: the unit of that answer has not been confirmed on a real inverter, so treat the figure as indicative until it is.

## System summary and the alerts of the node

```
armor/solar/<node>/system                 JSON, one message every `summary.every_s` seconds, QoS 0, not retained
```

```json
{"kind":"system","node_id":"solar-1","timestamp_ms":5000,"inverters":1,"batteries":2,"pv_w":856,"load_w":119,"soc_percent":88.5,"balance_w":737,
 "alerts":[{"code":"soc_low","device":"us3000-1"}]}
```

It adds up the latest reading of every port: `pv_w` the power of all the panels, `load_w` what the inverters give to the house, `balance_w` their difference (positive while the panels give more than the house takes) and `soc_percent` the mean state of charge of the batteries that answered. A reading older than a minute is not counted, so an inverter or a battery that stopped answering does not stay in the totals; the numbers that need an inverter (or a battery) are left out when none answered. `inverters` and `batteries` count the ports that answered in the last round (a stack with no module present is not a battery that answered).

The alerts are decided on the node, from its own settings, so they exist when the server cannot be reached; they are a fixed list of words and a device name, with no free text: `soc_low`, `cell_over_voltage`, `temperature_high` and `temperature_low`. The node also raises `cell_under_voltage` (the lowest cell at or below the low limit of the port), `bms_alarm` (the battery reports an alarm or a protection) and `battery_silent` (a battery that had modules stopped answering): they light the LED but are not in the message, because the contract does not list them. A battery that stops answering keeps the alerts it had. An alert is raised at its limit and cleared a little inside it (2 points of charge, 20 mV, 2 degrees), so a reading that hovers at the limit does not make the message flicker. While an alert lasts, the LED of the port of that device blinks slowly (half a second on, half a second off); the fast blink is still a port that fails and the short pulse a good reading.

Everything is **off** by default. The settings (the `summary` block of the configuration file of the node):

| Key | Default | Meaning |
|---|---|---|
| `summary.publish` | off | Send the message. The broker must let the node write `armor/solar/<node>/system` (`mqtt_identity.sh` of ARMOR-DEVOPS gives that line to the nodes it makes; an older node needs `upgrade-node`). |
| `summary.alerts` | off | Raise the alerts (in the message and on the LEDs). |
| `summary.every_s` | 10 (5-3600) | Seconds between two messages. |
| `summary.soc_low_percent` | 20 (1-99) | `soc_low` when the state of charge is at or below this. |
| `summary.cell_over_mv` | 3650 (3000-4500) | `cell_over_voltage` when the highest cell is at or above this, in millivolts. |
| `summary.temperature_high_c` | 50 (0-120) | `temperature_high` when the hottest module is at or above this. |
| `summary.temperature_low_c` | 0 (-40-60) | `temperature_low` when the coldest module is at or below this; it must stay under the high limit. |

Nothing of this has run on a board: the host tests (`tests/test_system.cpp`) drive the poller against a simulated RS-485 line with a Pylontech stack (`tests/pylontech_rs485_sim.hpp`: noise, a silent stack, a reply in small pieces, a line cut in the middle of a reply, a module that disappears) and the messages are accepted by the contract of ARMOR-COMMON (`tests/check_samples.py`).

## The serial number and the chip of a battery module

They come from one answer of the console's `info` and are kept together. `chip` is `older` or `newer` only when the model, the `Board` line and the 8th and 9th characters of the serial number agree (US2000C, US3000C and UP5000: `E2` or `C3` with Board `NF4.E2` is newer; US5000: `C5` with Board `NF4.E3`); a serial number that cannot be read, a Board that does not agree with it or a model with no rule give `unknown`. The field is absent while `info` has not been read. The serial number is private data: the message is not retained, the broker asks every client for its account, and the node's panel and the server show it only to signed-in users. A module that is reported absent loses what it had said; a module swapped between two readings of the table keeps the old plate until `info` is asked again (half an hour at most).

## Battery service sessions

Off unless `security.remote_service` is on in the node's settings (panel: Security). While somebody works on a battery group, the server tells the node, and the node keeps that group quiet: a module that does not answer is not counted out as absent, the node raises no alert of its own for that port, no battery order is carried out on it (`busy`) and its port settings are not changed (`busy`). The mode never writes anything to a battery.

| Topic | Direction | What it is |
|---|---|---|
| `armor/solar/NODE/service/command` | server to node | `start`, `step`, `answer`, `extend`, `close`, `cancel`. Signed like the other orders when the node asks for it. |
| `armor/solar/NODE/service/result` | node to server | Accepted or refused, with the reason. An order repeated by the network gets the same answer. |
| `armor/solar/NODE/service/session` | node to server | The state of a session: at every change, every 60 s while open and once when it ends. |

The shapes are in ARMOR-COMMON (`schemas/solar_service_*.schema.json`, `src/armor_common/service_phases.json`). Sessions are kept in flash, so a restart does not end them. A session closes by itself when the group reports again and every battery is the expected one; a `close` order before that is refused with `not_ready`. The figures are in the settings file:

| Setting | Default | What it is |
|---|---|---|
| `service.max_voltage_delta_mv` | 500 | A battery that comes back with more difference than this to its group is told (it only warns). |
| `service.cable_check_after_s` | 120 | The group is given this long to answer again before the cable is asked about. |
| `service.default_minutes` | 60 | The time of a session whose order names none. |
| `service.max_minutes` | 10080 | A session this old is a long one. |

The panel of the node does not open sessions by itself; they are opened from the server or from a screen. Tried on a computer with a simulated group only.
