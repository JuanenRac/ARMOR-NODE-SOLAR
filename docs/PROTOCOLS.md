# The protocols: what is decoded, from where, and what is not

Everything here is written from the public description of each device's protocol and tested on a computer with typical replies written by hand.
**On real hardware, only Pylontech batteries over the console and a 5 kW PI30 inverter have been read, on a board on the bench.** A row moves from "decoded" to "verified" only with a capture from the real device (see the
capability matrix in ARMOR-DOCS).

| Device | Port and speed | Decoded | Not decoded |
| --- | --- | --- | --- |
| Older inverters that take questions without CRC (`pi00`) | RS232, 2400 baud 8N1 | `QPIGS`, `QMOD`, `QPIWS`, `QID`, `QVFW`, `QET` sent as text and `CR`; the answers in the PI30 or the PI00 arrangement, with or without CRC | Every setting command, on purpose; the ratings of the PI00 arrangement (`QPIRI`); the energy by year, month, day and hour |
| InfiniSolar 5 kW, LV 6K, WP, TWIN (`pi17`) | RS232, 2400 baud 8N1 | `GS`, `PS`, `MOD`, `WS`, asked without CRC; the answers' CRC and length are checked | Settings; ratings, energy and fault history; the three-phase values beyond phase R and the totals |
| PI16 hybrids (`pi00`) | RS232, 2400 baud 8N1 | `QPIGS` with its dashes, `QMOD`, `QPIWS` | `QPIFS`, `QPIBI`, ratings and settings |
| Voltronic / MPP Solar inverters (Axpert, PIP, InfiniSolar and clones) | RS232, 2400 baud 8N1 | `QPIGS` (status), `QMOD` (mode), `QPIWS` (warnings and faults), `QPIGS2` and `QPGS<n>` (second PV input, parallel units), `QPIRI`, `QID`, `QVFW`, `QET`, and one further question per cycle: `QFLAG`, `QDI`, `QMCHGCR`, `QMUCHGCR`, `QBMS`, `QT`, `QED`, `QEM`, `QEY`, `QLD`, `QLM`, `QLY`, `QLT` | Every setting command (`PCP`, `POP`, `PBT`...) on purpose |
| Pylontech US2000, US3000, US5000 (and the C versions) | Console RS232 115200 8N1 | The table of `pwr`: every module's voltage, current, temperatures, cell range, state of charge and states; `bat` (cells), `info`, `stat`, `soh`, the newest `data event`, the sheet `pwr <n>` of a faulty module and `pwrsys` (the stack's totals and recommended limits) | The meaning of the numbers in the event and protection fields; the whole event log |
| Pylontech, RS485 | RS485, 9600 or 115200 | The frame, and the decoding of two replies (analogue values 0x42, charge limits 0x92), checked on a computer with captures published by others | Asked only by a port set to the RS485 variant (off by default): 0x42 and 0x92, plus the further readings 0x44, 0x47, 0x51 and 0x93. No battery of this project has been read this way |
| ANT-BMS (home-made batteries) | 3.3 V TTL UART, 19200 baud 8N1 | The status frame of both protocols (old and new): the cells, sensors, state of charge, current, capacities, MOSFET and balancer states, checked with frames captured on four real models | Every write command (on purpose), the settings registers, the device information, the Bluetooth link |

## The catalogue

Each protocol has an id, the same in the node, the server and the clients (`core/solar_protocols.hpp`; ARMOR-COMMON's `solar_protocols.json`). None has been tried on real equipment
by this node, except as the compatibility page says.

| Id | Port type and variant | Speed | Asked | State |
| --- | --- | --- | --- | --- |
| `pi30` | voltronic, pi30 | 2400 | `QPIGS`, `QMOD`, `QPIWS` and the optional ones | decoded |
| `pi30-revo` | voltronic, revo | 2400 | `QPIGS`, `QMOD` | decoded |
| `pi18` | voltronic, pi18 | 2400 | `GS`, `MOD`, `FWS` | decoded |
| `pi41` | voltronic, pi41 | 2400 | `QPIGS`, `QMOD`, `QPIWS` | partial: first phase, warnings not named |
| `pi34` | voltronic, pi34 | 2400 | `QPIGS` | partial: a charge controller, no AC side |
| `modbus-smg2` | modbus, smg2 | 9600 | register 184 (which register map), then 201-234, 100-101, 108-109 | decoded; a unit whose register 184 says 3 to 10 is not read |
| `modbus-srne-hybrid` | modbus, srne-hybrid | 9600 | registers 0x0100-0x010E, 0x0210-0x0221 | partial: needs a capture |
| `modbus-srne-mppt` | modbus, srne-mppt | 9600 | registers 0x0100-0x010D | partial |
| `modbus-srne-mppt-table` | modbus, srne-mppt-table | 9600 | registers 0x0100-0x0109, from a register table; only when chosen | partial |
| `vedirect-mppt`, `vedirect-monitor` | vedirect, mppt or monitor | 19200 | nothing: it listens | decoded (text mode) |
| `pylontech-console` | pylontech | 115200 | `pwr`, `bat`, `info`, `stat` ... | decoded |
| `pylontech-rs485` | pylontech, rs485 | 115200 (9600 with DIP 1 on) | 0x42, 0x92, 0x44, 0x47, 0x51, 0x93; only when chosen | partial: needs a capture |
| `ant-bms` | ant | 19200 | the status frame | decoded |
| `daly-uart` | daly | 9600 | 0x90, 0x93-0x96, 0x98 | decoded |
| `jbd` | jbd | 9600 | 0x03, 0x04 | decoded |
| `jk-rs485` | jk | 115200 | read all data | decoded |
| `modbus-growatt` | modbus, growatt | 9600 | input registers (function 04) 0-41, 42-64, 91-93, 105-107 | decoded; simulator only |
| `seplos-rs485` | seplos | 9600 | 0x42 (telemetry), 0x44 (alarms), packs at addresses 0-15 | decoded; simulator only |
| `pace-rs485` | pace | 9600 | 0x42, 0x44, 0xC1, 0xC2 | decoded; simulator only |
| `pylontech-rs485-system` | pylontech, rs485-system | 9600 | 0x61, 0x62, 0x63 to the host address 0x12 | decoded; simulator only |
| `pace-modbus` | pace, modbus | 9600 | function 03, registers 0..36, address 1 | decoded; simulator only |
| `daly-modbus` | daly, modbus | 9600 | function 03, registers 0x00..0x3D, address 0xD2 | decoded; simulator only |
| `jk-modbus` | jk, modbus | 115200 | function 03, from 0x1200 and 0x128A, address 1 | decoded; simulator only |
| `seplos-v3` | seplos, v3 | 19200 | function 04, from 0x1000 and 0x1100, address 0 | decoded; simulator only |

**MOSFETs, protections and sensors of JK, JBD and Daly.** The state of the charge and discharge MOSFETs (`charge_mos`, `discharge_mos`: 1 on, 0 off) comes from JK `0x8C`, the FET byte (20) of the JBD basic information and Daly `0x93`. The alarm word of JK (`0x8B`: LowCapacity, MosOverTemp, ChgOverVolt, DsgUnderVolt, BattOverTemp, ChgOverCurrent, DsgOverCurrent, CellDiff, BoxOverTemp, BattLowTemp, CellOverVolt, CellUnderVolt, 309A, 309B) and the protection word of JBD (CellOverVolt, CellUnderVolt, PackOverVolt, PackUnderVolt, ChgOverTemp, ChgUnderTemp, DsgOverTemp, DsgUnderTemp, ChgOverCurrent, DsgOverCurrent, ShortCircuit, FrontEndError, MosLocked) become flags of the module in the column `system`, one per bit set, bit 0 first. The sensors are labelled: JK `0x80` the power tubes (`mos`), `0x81` and `0x82` the box and the battery (T1, T2); JBD NTC1 to NTC8. The Daly failure word (`0x98`) is still one "Alarm".

A value the equipment does not give is left out of the message where the contract allows it (temperatures, cell range); the fields an inverter message requires are zero for a
charge controller, which has no AC side.

**Not implemented, and why:** the three-phase values beyond phase R of PI17 and the further commands of PI16 (they need captures), DALY over CAN (the CAN
decoder below reads the Pylontech-style frames only), the Bluetooth link to a JK BMS (its frames are decoded, see below; nothing opens the link yet), the hexadecimal mode of VE.Direct (configuration; the text mode gives the readings), EASun SMT III (only reverse-engineered notes without a documented checksum).

**JK BMS over Bluetooth LE (decoder only).** `core/jk_ble.hpp` puts together and decodes the frames that a JK BMS of software version 11 or later sends on its Bluetooth service: 300 bytes, cut in pieces by the packet size, starting with `55 AA EB 90`, with the sum of the other bytes at the end. It tells the three kinds apart (settings, cell information, device information), drops the text and the acknowledgements the module sends on its own, discards a frame whose checksum is wrong and turns the cell information into the same battery reading as the other BMS (the cells, the voltage, the current with its sign, the temperatures, the state of charge, the capacities, the cycles, the health and the battery's own errors). It never builds a command and it does not read the passcodes or the serial number of the device information. The layout is written from the public description of the protocol by the esphome-jk-bms project (Apache-2.0) and its places were checked once against a capture published there; boards with an older software version have the same frames with other places and are not decoded. There is no port setting for it yet: the node would need the Bluetooth stack in the central role, which costs memory that the configuration mode already uses. Not tried on a battery.

**The link that is not built, and why.** A link would make the node a Bluetooth *central* that stays connected to one BMS for as long as it runs. Today the node does the opposite on purpose: the central and observer roles are off in the build (`sdkconfig.defaults`), Bluetooth serves only the set-up channel and its memory is given back afterwards, and starting it asks for about 40 KB of free internal memory. With about 90 KB of internal memory free on this node, a radio that stays up all the time would leave it near the levels where the panel refuses connections (under 28 KB) and the guard restarts the node (under 16 KB), and none of this has been measured on a board. It is left out until it has. The design, for then:

1. A setting `jk_ble` with `enabled` (**off** by default), the address of one BMS and the port slot its readings take; nothing of Bluetooth changes while it is off.
2. It starts only after the set-up channel has closed (the build allows one connection), and only with the free internal memory over the 40 KB Bluetooth needs plus a margin set in the settings; otherwise it says why and does not start. After a restart the guard asked for, it stays off like the rest of Bluetooth.
3. It connects, subscribes to the module's notifications and hands every piece to the decoder above; whether the module sends anything without being asked is to be checked, and a request for the cell information, if one is needed, is the only thing it would ever write.
4. It lets the radio go (and says so) when the memory falls under the guard's levels, and waits longer each time before connecting again.
5. First step on a board: build with the central role and write down the size of the image (it must fit the 5 MB slot) and the internal memory with the link up, with the panel in use and during an update.

**An inverter that answers only part.** `QPIGS` is essential. `QMOD` and `QPIWS` are too while the inverter has answered them: a missed one loses that cycle. One that has never
answered them is read without them from the third try (mode `unknown`, `warnings_known` false) instead of never being published.

## Voltronic / MPP Solar

- A command is text, a CRC-16 and a carriage return; a reply is `(`, text, a CRC-16 and a carriage return. The CRC is CRC-16/XMODEM, and a CRC byte
  that would be `(`, CR or LF is increased by one. The CRCs of `QPIGS`, `QPIRI`, `QMOD` and `QPIWS` (`B7A9`, `F854`, `49C1`, `B4DA`) and the well-known one of
  `(NAK` (`7373`) are tests.
- Only reading commands can be built by the library: a setting changes how the inverter charges and feeds the house.
- **The USB port of these inverters is not a serial port** (it is an HID device): a microcontroller reads the **RS232** port, through a level converter.
- `QPIGS` fields: grid voltage and frequency, output voltage, frequency, apparent and active power and load percentage, bus voltage, battery voltage,
  charging current, capacity, heat-sink temperature, PV input current for the battery, PV voltage, battery voltage from the charger, discharging current, eight status bits, and,
  on newer models, the PV charging power. That thirteenth field is a current on the **battery side** of the PV charger, not the current of the panels (a real 3 kW, 24 V unit says
  43 A with 110.5 V of panels and 1150 W), so the message's `pv_a` is the power over the panel voltage; a reply without the power gets it from the charger's battery voltage (the
  battery voltage when that is zero) times that current. The `QPIGS2` current of a second input is the one of its own panels and is kept as it is.
- The names of the `QPIWS` flags follow the public document (32 to 36 flags: PV loss, battery derating and the *battery weak* and equalisation bits included); a bit that the document calls reserved has no name and is never reported.

### Optional readings (standard dialect only, off by default)

- **`QPIGS2`, the second PV input** (setting *Read the second PV input*): the answer is `(03.1 327.3 01026 ` (the current in A, the voltage in V and the power in W), and the reading then carries `pv2_v`, `pv2_a` and `pv2_w`, with `pv_w` as the **sum** of both inputs. An inverter with one input answers NAK (or nothing): after two misses it is not asked again, and the reading is never lost for it. An input that has answered once is always asked, and its last value stands for up to three missed answers.
- **`QPGS0` to `QPGS<n-1>`, the units of a parallel system** (setting *Units of a parallel system to read*, 0 to 10): each answer is `(1 92931701100510 B 00 000.0 00.00 230.6 50.00 0275 0141 005 51.4 001 100 083.3 002 00574 00312 003 ...` (whether the unit is there, its serial number, mode and fault code, the grid and the output, its battery figures, the PV voltage, the totals of the whole system, then bits and settings that are not used). The reading then lists `units` (one entry per unit that answers: a unit that is not there, or does not answer, is skipped) and the totals `total_out_w`, `total_out_va`, `total_load_percent` and `total_charging_a`. The port's own inverter is read as always.
- Both come from the mpp-solar project's list of commands and its sample replies (the tests use them); firmwares add fields at the end of `QPGS`, which is why only the first nineteen are read. **No inverter with two inputs, and no parallel system, has been met.**

### Dialects (chosen by the port's *Protocol* setting; read only in all of them)

- **PI30** is the one above. **auto** asks in PI30 and, after a silence, in PI18, and keeps the one that answered; a whole reply of the other dialect (even `^0` or `(NAK`) switches at once, and three silences make it look again.
- **REVO** (Revo VM III and others that esphome-pipsolar marks so): the same frames and the same `QPIGS` fields up to the twelfth, then the PV **power** (watts), the PV voltage, the charger's battery voltage and the energy made today; no discharge current, and the PV current is worked out as power over voltage. Its replies may end with **one byte** (the sum of every byte before it, plus one) and CR instead of the CRC; a reply that fits only that makes an *auto* port REVO (a REVO that answers with the CRC has to be chosen by hand). No `QPIWS` is asked: the reading has no warning list.
- **PI18** (InfiniSolar V, LV5048, SunGoldPower and clones), same 2400 baud: request `^P<command length + 3, three digits><command><CRC><CR>`, reply `^D<payload length + 3, three digits><payload><CRC><CR>`, `^0` refuses and `^1` accepts. The CRC is the same as PI30's. Read: `GS` (28 comma-separated fields: grid V x10, Hz x10, output V x10, Hz x10, VA, W, load %, battery V x10, the charger's battery V x10 (two), discharge and charge current, capacity %, temperatures, PV1 and PV2 power and voltage x10, then the codes: configuration changed, the two chargers' states, load connected, the direction of the battery's power, of the DC/AC conversion and of the line, and the parallel id), `MOD` (00 power on, 01 standby, 02 bypass, 03 battery, 04 fault, 05 hybrid) and `FWS` (a fault code, then 16 warning flags). The requests of the library are `GS`, `MOD`, `FWS`, `PIRI`, `ID`, `VFW`, `PI`, `FLAG` and `T`, and nothing that sets.
- Sources: the mpp-solar and esphome-pipsolar projects and the sample replies they publish (the tests use them); no unit of any of these families has been connected.

## Pylontech console

Typing `pwr` prints one row per module of the stack (the master answers for all of them); a module that is not there says `Absent`. The parser takes
the rows that begin with a module number, tolerates the prompt and the completion line, and refuses a row with a text where a number should be. **The columns are found
by the names of the header line**, because the firmwares differ: the older ones stop at `B.T.St`, others add `MosTempr` and `M.T.St`, and the newer ones (US5000 V2.3) put an `Id`
column after `Tlow`, `Thigh`, `Vlow` and `Vhigh` and end with `SysAlarm.St`; the `Time` column is two words. Without a header the older layout is assumed.
`bat <n>` prints a row per cell (the newer firmwares add the charge in mAH and a `Y` or `N` for the cell being balanced), `info <n>` the identity (`Device name`, `Specification` such as `48V/74AH` for the rated
capacity, `Cell Number`, versions) and `stat <n>` the history (`CYCLE Times`). The identity and the history are asked once and kept for half an hour; a module that did not answer them is asked again sooner, one module per cycle.
**Health:** `stat`'s `Pwr Coulomb` is the capacity the battery has learned in milliampere-seconds (a new 50 Ah module says `180000000`, a 74 Ah one `266400000`); over the rated capacity of the `Specification` line it is the module's `health_percent` (the stack's is the mean). An answer ends with the prompt (`$$` and `pylon>` or `pylon_debug>`), for a refusal as well as for a good answer.
Captured on real units (US2000C of four firmware versions, an US2KBPL, an US3000C and a 24 V unit), the console echoes every line followed by an empty one, `info` and `stat` answer as described
(`Device name` says US2KBPL for what is sold as US2000B, and a few fields such as `Manufacturer` or `Barcode` can be empty), the console speed is 115200 (`Console Port rate` in `info`) and the prompt
can be `pylon>` or `pylon_debug>`. The `pwr` and `bat` texts were not in those captures: their layouts remain those of the public descriptions.
**What the node reads besides the table.** From `info`: the model, the board, the main software and the software versions (for example `US2000C`, `V10R04`, `B68.2.0.0`, `V2.6`), `Cell Number`, the current limits of the module
(`Max Charge Curr` and `Max Dischg Curr`, `53000mA`, in amperes without the sign) and the speed the console says it uses (`Console Port rate`: recent units say 115200, an old US2000 with firmware V1.5 says 19200). From `stat`: the
counters of the life of the module under the console's own names, lowercased with underscores (`bat_ov_times`, `coc_times`, `data_items` ... in `counters`); the severe ones (the protections and errors) are marked so the server can tell
when one goes up, and what a counter means is not official. From `soh`: the count of each cell and which cells the console calls anything but `Normal` (`soh_counts`, `soh_abnormal`; a cell with a count and the word `Normal` is not
abnormal). From `data event <n>` (n is the `Data Items` of `stat`, taken to be the newest entry): `last_event`, with the time of the battery's own clock, the three states, and the protection fields exactly as printed (`0x2 PHV`,
`0x4 BVNOR`): they are never decoded, because the layout of the numbers has not been confirmed. Both the old names (`BOT`, `BHT`, `Protect ENA`) and the newer ones (`CBOT`, `Bat Protect ENA`, `Pwr Protect ENA`) are accepted as printed.
All of it is asked when the module's details are asked (once, then every half hour), and a battery that does not answer a question leaves that part out and the reading goes on.
The parsers also read the table of `datalist event|history|misc <item>` (the BMS's log as rows of time, voltage, current, temperatures, the lowest and highest cell, the states and the mnemonics of the events; the history keeps one point every 1800 s)
and the snapshot of `getpwr` (`value#` for each field: the pack, then one line per cell). The poller uses neither: the history is read only when the server asks for it (below), because the table has thousands of rows and is never worth a regular reading, and `getpwr` says nothing that `pwr` and `bat` do not already give; its parser is kept, with its tests, for the day a battery is found whose `pwr` lacks a field that `getpwr` has.
**The history the battery keeps itself, on demand.** When the server asks (`armor/solar/<node>/history/command`, a button in Studio), the port's task sends `datalist history <item>` once, between two readings, and reads the table a page at a time: Enter after each page while points are wanted, Escape to leave the table once there are enough (or when the reading stopped inside it). Nothing else is sent. The points go to the server in pieces of at most 32 on `armor/solar/<node>/history/result` as they are read, so the node never keeps the table. The first item is the one asked, or the newest points when `stat` gave the count (`HisData Items`). The limits are the node's settings (`battery_history`: `enabled`, `max_points` 1 to 512 (96), `timeout_s` 10 to 600 (120), `quiet_s` 2 to 60 (10)); what was read before a limit stands. The table is the one of the module whose console the cable is on. Tested on a computer with real captures of a US2KBPL (`tests/test_battery_history.cpp`); never run against a battery.
**Waking a battery.** A battery that has been idle for a while may go to sleep and stop answering the console. On the RJ45 console port, +5 to 12 V (5 to 15 mA) for at least half a second between pin 4 and pin 5 (ground on pin 5) wakes the
US2000C, US3000C, US5000 and UP5000 (from the makers' manuals; the node does not drive it). The frame that opens the console at 1200 baud (`~20014682C0048520FCC3` and a carriage return) is `build_frame(0x20, 0x01, 0x46, 0x82, "8520")`, tested.
**Waking an older console at 1200 baud** (US2000B, US2000 Plus; the port's switch `wake_1200`, off by default, only on a console port that is not on the USB socket): when the console has been silent for three questions with no reading in between, the node sends that frame at 1200 baud, waits a second, goes back to the port's speed and sends the bytes `0E 0A` once a second until the console answers (ten tries at most); it does not try again for two minutes. The frame only changes the console's speed; nothing of the battery is set. A port on the multiplexer board does the whole wake between two turns, on its channel, and the other ports of its group wait for it (twelve seconds at most). Tested on a computer only (`tests/test_console_wake.cpp`).
**Keeping what the equipment says of its model** (the port's switch `keep_replies`, off by default; a checkbox of the port in the panel, or the settings file): with it on, the answer to `pwrsys` of a Pylontech stack is kept as it came (up to 1400 characters, whether it was understood or not), and an SMG II / ISolar keeps the word of register 184 (or "no answer" when the unit has none) and the first whole read of registers 201 to 234 as hexadecimal words, written once. They go into the book of replies that the copy of the equipment's settings exports, so the exact model and an answer nobody has described yet can be told from them. It is read only and asks nothing more than without it. Proved on a simulator only (evidence `simulator`): nothing has been read from a real SMG II or from a real battery with it.
**Speeds.** The console of recent batteries runs at 115200; the RS485 protocol runs at 9600 with the battery's DIP switch 1 on and at 115200 with it off (restart the battery after changing it). A port may be set to either, and to 19200 for an old unit.
The console is read-only: the only commands ever sent are `help`, `pwr`, `pwrsys`, `bat`, `info`, `stat`, `soh`, `data` and `datalist`, and a test refuses every command of the console that writes (limits, calibration, storage, clock, counters, shut-down, tests).
Models the firmwares are known under: US2000 / US2000B, US2000C, US2000B Plus, US2KBPL, US3000, US3000C, US5000, UP2500, UP5000, Force L1, Force L2 and the Pytes E-Box 48100R (its console is a relative of Pylontech's).
 The stack summary uses what physics says of a parallel stack: the same voltage (so the mean), currents that add, the extreme temperatures and cell
voltages, the mean state of charge. Any state column other than `Normal` raises `alarm`.

### Writing (off by default, a separate capability)

The panel's one-question console stays read-only. The node can also write to a battery's console when the owner turns that on, as the maker's own tool does, but only through typed operations
(`core/battery_ops.hpp`) and a console session that logs in with the battery's service password (a setting of the node): `logout`, then `login <password>` (the prompt changes from `pylon>` to
`pylon_debug>`), then the lines of the operation, each waiting for its prompt and for `Command completed successfully` or `Test result:pass`. A line the battery refuses answers `Invalid command or fail to excute.`
or `Unknown command`; `trst` returns the console to the user mode, so the run logs in again. The firmware transfer after `updata` is XMODEM-1K with a CRC-16 (`core/xmodem.hpp`). Everything about it is in
[BATTERY_MAINTENANCE.md](BATTERY_MAINTENANCE.md), and none of it has run against a real battery.

## ANT-BMS

The ANT battery management system (the black board of many home-made LiFePO4 packs, 7S to 32S, from 100 A to 320 A) has a 4-pin JST connector with **3.3 V TTL
UART at 19200 baud, 8N1**. **The board must be powered from the connector's VCC (3.3 V) too**: with only TX, RX and ground it neither starts nor answers.
Its firmware speaks one of **two protocols**, so the node knows both: it asks in the old one and, when nothing answers, in the new one, keeps to the one that
answered, and looks again after three misses. Both are polled with one request that returns one whole frame.

| | Old protocol | New protocol |
| --- | --- | --- |
| Seen on | ANT 16S / 24S 100 to 200 A (2020), 16ZMB-TB-7-16S-300A, 24AHA-TB-24S-200A | ANT-BLE16ZMUB, ANT-BLE24BHUB and later (newer boards, including the 32S) |
| Request | `5A 5A 00 00 01 01` (an older firmware also takes `5A 5A 00 00 00 00`) | `7E A1 01 00 00 BE 18 55 AA 55` (`18 55` is the CRC) |
| Answer | 140 bytes, starts `AA 55 AA FF` | 6 + length + 4 bytes, starts `7E A1 11 00 00 <length>` (152 bytes for 16 cells and 2 sensors), ends `AA 55` |
| Numbers | big-endian | little-endian |
| Check | the sum of bytes 4 to 137, big-endian in the last two bytes | CRC-16 (Modbus) of everything between the first byte and the last four, little-endian before `AA 55` |

**Old frame** (offsets from the first byte): 4 total voltage (u16, 0.1 V); 6 to 69 the cells (32 x u16, mV); 70 current (s32, 0.1 A, negative while discharging);
74 state of charge (u8, %); 75 physical capacity (u32, 1e-6 Ah); 79 remaining capacity (u32, 1e-6 Ah); 83 cycle capacity (u32, 0.001 Ah); 87 seconds since start
(u32); 91 six temperatures (s16, degrees; -40 means no sensor); 103 charge MOSFET state, 104 discharge MOSFET state, 105 balancer state (u8 each); 111 power (s32, W);
115 and 118 the highest and the lowest cell numbers, 116 and 119 their voltages, 121 the mean; 123 the number of cells (u8); 132 the balancing bitmask (u32, big-endian, bit 0 = the first cell).

**New frame:** 7 battery state (0 unknown, 1 idle, 2 charging, 3 discharging, 4 standby, 5 error); 8 the number of temperature sensors; 9 the number of cells;
10, 18 and 26 three 8-byte bitmasks (protections, warnings, balancing); 34 the cells (u16, mV); then, after the cells and the sensors (`offset` = 2 x cells + 2 x sensors):
the sensors (s16), the MOSFETs' and the balancer's temperatures at 34 + offset and 36 + offset, total voltage (u16, 0.01 V) at 38 + offset, current (s16, 0.1 A) at 40 + offset,
state of charge and state of health (u16, %) at 42 and 44, the MOSFET and balancer states at 46, 47 and 48, then the capacities and the power (u32) from 50 + offset, and the mask of the cells being balanced (u32, bit 0 = the first cell) at 70 + offset.

**Balancing.** The node says which cells are being balanced (`balancing` and `cells_balancing` in the battery message) from the mask at byte 132 of the old frame and at
70 + offset of the new one, as the esphome-ant-bms project describes them; the eight bytes at 26 of the new frame, which that project marks as uncertain, are not used.
A mask that names a cell the battery does not have is left out. Every captured frame has the mask at zero: **no ANT-BMS has been seen balancing**, so this needs a check
with a real one.

The node makes **one module** of the reading: the message has the cells, the sensors (`temperatures_c`), the state of charge, the current (positive while charging, as
everywhere in A.R.M.O.R.), the remaining and the full capacity (only when the BMS knows its capacity: it says 0 Ah when it was never set), and `cycles`, which is
**an estimate**: the BMS's total cycle capacity divided by its capacity. The `alarm` flag is raised while a MOSFET is off **because of a protection**.

| Code | Charge MOSFET | Discharge MOSFET |
| --- | --- | --- |
| 0, 1 | off, on | off, on |
| 2 | overcharge protection | over-discharge protection |
| 3 | over-current protection | over-current protection |
| 4 | battery full (not an alarm) | second-level over-current (new protocol) |
| 5 | total overvoltage | total undervoltage |
| 6, 7 | battery over-temperature, MOSFET over-temperature | the same |
| 8, 9, 10 | abnormal current, a balance wire dropped, mainboard over-temperature | the same |
| 11 | reserved | charge MOSFET on (not an alarm) |
| 12 | open failed (new protocol) | short-circuit protection |
| 13 | discharge MOSFET abnormal | discharge MOSFET abnormal |
| 14 | waiting (not an alarm) | start exception (old) / open failed (new) |
| 15 | manually turned off (not an alarm) | manually turned off (not an alarm) |
| 16 to 20 | new protocol only: second-level overvoltage, low-temperature protection, voltage difference exceeded, self-detect error | second-level low voltage, low-temperature protection, voltage difference exceeded, self-detect error |

**Sensors and protections by name.** Every temperature of the reading says what it measures (`temperature_sensors`): the probes as `probe` T1, T2 ..., the MOSFETs' as `mos`, the board's (the balancer's) as `bms`; the empty slots and -40 are left out. A protection that switched a MOSFET off is sent as a flag of the whole module in the column `system`, `Chg:` or `Dsg:` and a short name (`Chg:BattOverTemp`, `Dsg:ShortCircuit`, `Chg:LowTemp` ...); the probes say `High` for an over-temperature (code 6) and `Low` for the low-temperature protection (17), the MOSFETs' sensor `High` for code 7 and the board's for code 10. The status frame carries no serial number: the model and the software version are read with the settings (below).

The ports page of the node shows these codes as *what the equipment reported* (for example `new charge=1 discharge=1 balancer=0 cells=16`); the balancer state is 0
off, 1 over the limit, 2 charge differential, 3 over-temperature, 4 automatic, 10 mainboard over-temperature.

### Reading the settings (newer protocol, read only)

The node can also **read** a BMS's device information and settings (the button *Read the BMS settings* of its port): a read request is `7E A1 02 <address lo> <address hi> <bytes> <crc> AA 55`, and a register answers
`7E A1 12 <address> <bytes> <value, little-endian> <crc> AA 55`. The device information (address `0x026C`, 32 bytes: 16 of model and 16 of software version, as text) answers with six bytes more than its length byte says,
so it is read by position and its CRC is not checked. The 56 registers are asked one at a time, two bytes each (four for the three capacities); their addresses, names, scales and units are the table of the esphome-ant-bms project
(`core/ant_registers.hpp`), whose captured requests are the tests' vectors. **Nothing is written**: the BMS's write requests and its password are not built anywhere in this project.

The protocol is written from the serial-protocol description of the VBMS project's wiki and from the AntBms-Arduino and esphome-ant-bms projects, whose captured
frames of four models (two protocols) are the test vectors of the decoder. **Only reading is implemented**: the BMS's write commands (switching the MOSFETs, the
parameters, the password) can disconnect a battery under load and are left out on purpose. The BMS also has a Bluetooth link (the one the vendor's phone app uses to
read and configure it); the node uses the cable, which is the more stable of the two.

## Honest limits

- `pwrsys` is read from the layout of a public MIT-licensed capture (guybw/PylontechToESPHome) and has not been seen on a real battery of this project: an answer without its title and a state of charge is ignored, and a battery that refuses it twice is left alone for half an hour. That capture was taken after a `login debug`, which this node never sends. The panel's *Ask the battery* (see NODE_FIRMWARE.md) shows what a battery really answers.
- The energy counters and the further questions of a Voltronic inverter follow the public MIT-licensed catalogue of jblance/mpp-solar (units and the date suffix included) and are not confirmed on a real unit; a question that is refused twice is not asked again until the node restarts.
- The meaning of the numbers in the protection and event fields of the console (`0x2`, `0x4`) is not decoded: only the mnemonics beside them are shown. The newest entry of the event log is asked by the count of `Data Items`; that this is its index is an assumption to check on a real battery.

- The exact text of the console differs between firmware versions: the columns are found by the header's names, but a row that lacks a column the reading needs (voltage, current, temperatures, cell extremes, the four states, the charge) is refused rather than guessed.
- The scaling of the RS485 analogue values differs between versions of Pylontech's document. The decoding here follows the public MIT-licensed library Frankkkkk/python-pylontech and reads its captured frames of US2000, US3000 and UP2500; only a port set to the RS485 variant asks them.
- `core/modbus_table.hpp` reads a Modbus unit from a table of registers (function 0x03 only). One table, of the first block of an SRNE charge controller, is held to the driver of the same registers by a test; only a Modbus port set to the variant `srne-mppt-table` uses it.
- Nothing has been read from a real device by this project: the ANT-BMS frames in the tests were captured by other people on their own units; the first thing to do with a real one is to capture its replies and add them to the tests.
- Writing to a BMS or to an inverter (their settings, the MOSFET switches, the charge priorities) is not implemented and will not be until it has been studied with the real equipment and tried in isolation: a wrong value can disconnect a battery under load or change how an inverter feeds the house, and an ANT-BMS asks for a password to accept a write.
- The ANT-BMS cycle count is an estimate and the MOSFET codes past 15 (new protocol) are as the esphome-ant-bms project lists them; a BMS that does not know its capacity reports none.

## Further reading questions and the copy of the equipment

- With several addresses on a bus, the number of each battery is the place of its address in the port's list, so a silent one leaves a gap.
- **Pylontech over RS485** (the further readings): `0x47` system parameters, `0x51` maker, name and software version and `0x93` serial number of every module every 180 cycles, `0x44` alarms of every module at every cycle, laid out as the public RS485 low-voltage protocol V3.3 says. The cells and sensors that `0x44` calls low, high or in error become flags of the module (`voltage` with the cell) and the state of its sensor; the sensors of `0x42` are labelled (the first one the electronics, a sixth one of six the MOSFETs, the rest groups of cells). The limits of `0x92` and its charge and discharge permissions go in the message as `bms_system`. A question not answered twice is not asked again. The driver refuses every command outside this list and `0x42`/`0x92`. A further question that a battery has answered once is always asked again; one that was never answered is left for a while after two misses (counted per battery) and tried again every 60 cycles.
- **Addresses** (`addresses` of the port, empty by default): with none, the master at address 2 is asked for the whole stack (`0x42` with `FF`) and the questions of each module carry its number. With a list (`2,3,5-8`, 1 to 16, no repeats) each battery is asked at its own address, for batteries that are not linked under one master; one that does not answer is left out of that cycle, and the reading fails only when none answers.
- **Profile** (`rs485_profile` of the port): `pylontech` (the default) asks all of the above; `dyness` asks only `0x42` and `0x47`, for the Dyness B4850, Turbo Energy and other batteries that speak only part of the protocol, and takes the charge limits from `0x47`. The native CAN frames of the Dyness batteries are not decoded (no capture yet); their Pylontech-compatible CAN frames are (see *A battery on CAN*).
- **Voltronic** (PI30): `QSID`, `QMN`, `QGMN`, `QVFW3` and `QBEQI` every half hour. The answer to `QMN` (the model name: 1 to 24 letters, digits, dashes, dots or underscores) is checked and goes into the message as `model_name`, shown in the inverter's details of the web panel; the others are kept as they come (they have no field in the message). A reply with a wrong CRC, a wrong length, a damaged start or the refusal `NAK` is dropped and never spoils the reading. Only read, and not yet tried on an inverter (evidence: simulator). Source: the maker's public protocol document for the MAX models; a unit may answer NAK.
- **Copy of the equipment** (`GET /api/v1/equipment/copy`, administrator, a button on the Configuration page): the last reading of each port and the answers above, plus the identity and settings answers (`QID`, `QVFW`, `QPIRI`, `QFLAG`, `QDI`..., the console's `info`). It carries no setting of the node beyond the port's name, kind, variant and speed, so no password or key; it may hold serial numbers of the equipment. Nothing is restored from it.

## Growatt and Seplos

- **Growatt** (`modbus`, variant `growatt`): function 04 only, the first group of input registers of the maker's "Inverter Modbus RTU Protocol II" V1.39. That revision lists the group for TL3-X (MAX, MID, MAC), MAX 1500V, MAX-X LV, MIX, SPH and WIT TL3. TL-X / TL-XH (MIN) keep theirs from register 3000, SPA from 1000, and the SPF off-grid family is not in the document: none of them is read. State, both panel inputs, output power, grid voltage and frequency, PV energy in all and temperature; no fault list.
- **Seplos** (protocol 2.0): the telemetry (`0x42`, in the layout of the Apache-2.0 project syssi/esphome-seplos-bms) and the alarms (`0x44`, from the maker's document) of the pack at address 0, or of the packs at the addresses of the port (1 to 15). The alarms are told by name, with the switches and the balancing cells.

## PACE, the Pylontech system commands and what else the batteries say

All read only, and none tried on equipment: the frames of the tests are made from the public descriptions.

- **PACE** (`pace`, protocol 2.5): analogue values (`0x42`), status and alarms (`0x44`), hardware version (`0xC1`) and serial number (`0xC2`), of the pack at address 1 or of the addresses of the port.
- **Pylontech as a system** (`pylontech`, variant `rs485-system`, US5000 and Force, protocol V3.5): `0x61` (values of the whole system; the two cells listed are the lowest and the highest), `0x62` (alarms and protections) and `0x63` (the voltages and currents asked of the charger).
- **Growatt BMS mode** (`pylontech`, variant `growatt-bms`, 9600 8N1, read only): a Dyness B4850 / Turbo Energy battery with its DIP switches set to the "Growatt SPF over RS485" mode ignores every Pylontech question, and speaks the public Growatt BMS RS485 protocol instead (Modbus RTU, function `0x03`, slaves 1 to 16 from the four DIP switches). The node asks the block `0x0010` to `0x001F` (16 registers) and, when the battery answers it, the block `0x0020` to `0x002F`: state of charge, voltage, current (positive is charging), temperature, charge and discharge current limits, remaining and full capacity, cycles, state of health, status (soft start, standby, charging, discharging, output and balance bits), error word, warning word and extended error word, each bit by name, and the cell extremes. Function `0x10` is never built. The unit of the maximum charge current register (`0x0019`) is not given by the document and is taken as 10 mA like its neighbours; the sign of the current, the state of health bits and the charge voltage register follow the same reading. Tried only with the simulator and made-up frames.
- **Port probe, Growatt BMS questions:** besides the Pylontech and Modbus ones, the probe asks, for slaves 0 to 16 at 2400, 4800, 9600 and 19200 baud (8N1, normal polarity), the block `0x0010` times 16 and the state of charge `0x0015` times 1. Both are reading questions and the read-only guard of the probe accepts no other Growatt frame. On a port emulated at 19200 baud at most the probe has 336 steps (258 when the Growatt questions were asked at two speeds only; 326 before the questions of the Pylontech RS485 protocol, `0x42` and `0x47` at 9600 and 19200 baud, were added with the frames of the node's own driver). Not tried on equipment (evidence: simulator).
- **Daly** `0x98` bits by name (`core/bms_fault_names.hpp`) and its temperatures labelled; **JK** cycle capacity (`0x89`) and identity (`0xB4`, `0xBA`); **JBD** date of manufacture; **ANT-BMS** (newer protocol) model and software version from register `0x026C`, asked a few times until it answers. No ANT serial number register is known.
- **Growatt**: phases 2 and 3 (registers 42-49), the PV energy of today (59-60 and 63-64) and the fault code and sub-code (105, 107), told as `fault_code_<n>`.
- **PI18**: the line power direction of `GS` is told as `grid_direction`; the protocol gives no grid power.
- **What the owner writes**: a port's `maker` and `model` stand for a battery that does not say them; the maker is then marked `configured`.

Both are verified with the simulator only: no such equipment has been connected.

## PACE, DALY, JK and Seplos V3 over Modbus

One battery per port, reading functions only (03 and 04): the driver cannot build any other, and a test holds it to that. Sources of the registers:

- **PACE** (`pace`, variant `modbus`): "PACE BMS Modbus Protocol for RS485" V1.3 (2017-06-27), as kept in the Apache-2.0 project syssi/esphome-pace-bms.
- **DALY** (`daly`, variant `modbus`): the maker's Modbus protocol sheet kept in the Apache-2.0 project syssi/esphome-daly-bms. Positive current is taken as charging, as that project does. Fault registers only raise the alarm state.
- **JK** (`jk`, variant `modbus`): "Jikong BMS RS485 Modbus general protocol" V1.1. A register address is the block base plus the byte offset. The document does not state the sign of the current: positive is taken as charging. The BMS port must be set to this protocol.
- **Seplos V3** (`seplos`, variant `v3`): the pack and cell blocks as in syssi/esphome-seplos-bms and rolandfiege69-svg/seplos-v3-ha-modbus (MIT); the maker's document was not available. Alarms are not read.

No such battery has been connected: simulator only.

## Port probe, extended level

The probe of a port has a second, selectable level (*Extended probe* in the panel, `"level":"extended"` in the request): after the standard steps it asks 74 more reading questions of more makers, at the speeds each document gives, in the port's polarities and 8N1. It adds 93 steps on a port emulated at 19200 baud at most (429 in all) and its time limits are longer (20 minutes on the line, 50 in all). The standard probe is exactly as it was and never sends any of them: the lock that checks every frame right before it is sent is the standard one unless the extended level was asked for, and the extended lock is written apart from the table and accepts only the frames below, each whole and with its checksum. Only reading questions: Modbus functions 03 and 04, Victron ping, application version, product id and *get*, Q questions and the PI18 and PI17 reading words, the reading commands of the Pylontech family; never a setting, a restart, a control or a write. Evidence: simulator (every frame is compared in the host tests with the bytes of an independent implementation of its checksum, and the published examples are checked byte for byte); none of it has been tried on equipment.

| Protocol | Questions (speed) | Public source |
|---|---|---|
| Voltronic / MPP Solar / Axpert PI30 and PI00 / PI16 | `QMOD`, `QPIRI`, `QPIWS`, `QID`, `QVFW`, `QMN`, `QFLAG`, `QDI`, `QPGS0` with CRC; `QMOD` and `QPIRI` without (2400, 9600) | Voltronic protocol documents and the MIT project mpp-solar; the node's own parsers |
| Voltronic PI18 | `^P006MOD`, `^P007PIRI`, `^P005ID`, `^P006VFW`, `^P006FWS` (2400) | same, and the node's PI18 module |
| Voltronic PI17 (Infini-Solar) | `^P004MOD`, `^P003ID`, `^P004VFW` (2400) | the makers' PI17 documents, and the node's PI17 module |
| Growatt inverter, Modbus (TL-X / MIN, SPA / SPH, device type) | function 04 registers 3000 and 1000, function 03 register 43, slave 1 (9600, 19200) | "Growatt Inverter Modbus RTU Protocol II" 1.39 |
| Solis | function 04 registers 33000 (model) and 33095 (status), slave 1 (9600, 19200) | the register lists of wills106/homeassistant-solax-modbus |
| Deye / Sunsynk | function 03 registers 59 (state) and 184 (battery state of charge), slave 1 (9600, 19200) | the register lists of kellerza/sunsynk |
| Sofar | function 03 registers `0x0404` (system state) and `0x0445` (serial number), slave 1 (9600, 19200) | the register lists of wills106/homeassistant-solax-modbus |
| GoodWe ET | function 03, slave 247, 33 registers from 35000 (9600, 19200) | the RTU frames of marcelblijleven/goodwe (the device information read) |
| EPEVER Tracer | function 04 registers `0x3100` and `0x3200`, slave 1, 115200 | the maker's controller protocol (115200 8N1, device 1) |
| Renogy Rover | function 03 registers `0x000C` (model) and `0x000A`, slave 1 (9600) | the maker's Rover Modbus protocol |
| SRNE hybrid | function 03 register `0x0210` (machine state), slave 1 (9600) | the SRNE document behind the node's SRNE driver |
| PACE over Modbus, DALY over Modbus, JK over Modbus, Seplos V3 | the first block each of the node's drivers reads: slave 1 registers 0 to 36 (9600), slave `0xD2` registers 0 to `0x3D` (9600), slave 1 `0x1200` times 32 (115200), slave 0 function 04 `0x1000` times 17 (19200, 9600) | the documents named in the section above |
| DALY serial | `0x91` to `0x95` (9600) | the maker's UART / RS485 protocol |
| JBD | `0x04` cell voltages, `0x05` hardware name (9600) | the maker's protocol |
| Victron VE.Direct HEX | ping `:154`, application version `:352`, product id `:451`, *get* of `0x0100` and `0x0102` (19200) | Victron's VE.Direct HEX protocol documents (BMV, MPPT) |
| Pylontech, Dyness and Seplos V2 RS485 (version `0x20`) | `0x4F` protocol version (addresses 0, 1, 2), `0x51` manufacturer information (0, 1, 2), `0x47` system parameters (0), Seplos `0x42` and `0x44` of address 0 with INFO `00`, `0x44` alarms, `0x92` management and `0x93` serial number of addresses 1 and 2 (9600) | the Pylontech RS485 protocol, the Seplos "BMS Communication Protocol V2.0" and its public examples (the `~20004642E00200FD37` frame and its neighbours) |
| Pylontech V3.5 system | `0x61`, `0x62`, `0x63` to host address `0x12` (9600) | the guide behind the node's system driver |
| PACE RS485 (version `0x25`) | `0x42` and `0x44` of address 1, `0x4F`, `0x51`, `0xC1` hardware version, `0xC2` serial number (9600) | PACE "RS485 Common Protocol" 2.5 (nkinnan/esphome-pace-bms) and the node's PACE driver |

Port speeds above 19200 baud (the EPEVER and JK questions) are asked on a port set for an inverter only when the faster speeds are ticked, as in the standard probe.

**Left out for want of a public frame that could be checked** (nothing was invented; each stays pending until a document or a capture is at hand): SOK, Felicity, EG4 and Luxpower batteries and inverters, Ective and generic LiFePO4 boards, Must / PV1800 and the Axpert VM Modbus family (no public document with a first register, a speed and a frame was verified for any of them in this round), DALY at address `0x80`, Seplos V2 at addresses above 0, and the inverter registers of Growatt, Solis, Deye and Sofar for slaves other than 1. The speeds of Sofar, Solis, Deye, Renogy and GoodWe over RS485 are taken as 9600 and 19200 (the likeliest; the sources do not all state them). A Victron VE.Direct *text* device talks on its own: the listening steps hear it.

## A battery on CAN

Setting `can` (off by default): `tx`, `rx`, `silent`, `bitrate` (500000 by default; 125000, 250000, 1000000), `listen_only` (on by default), `keepalive` (off), `name`, `poll_s`. Decoded, standard identifiers, little-endian: `0x351` charge and discharge current limits; `0x355` state of charge and health; `0x356` voltage, current, temperature; `0x359` protections and warnings; `0x35C` the battery's requests (charge and discharge allowed, charge now); `0x35E` maker's name; `0x35A` alarms and warnings as pairs of bits, `0x370` and `0x373` the highest and lowest cell voltage and temperature, `0x371` the modules they are in, `0x372` the modules online and offline. Every other identifier is only listed raw, never guessed, and so is any frame that is extended or too short for its layout. The input only listens: the controller (the chip's TWAI) starts in listen-only mode and with the transceiver's S pin high while `listen_only` is on, and the one place that can transmit is the gate of `core/can_transmit.hpp`, closed on the keepalive. Host tests: `tests/test_can.cpp` and `tests/test_can_decode.cpp` (a vector for each identifier, by hand from the layout) and the guard `tests/check_line_and_can_locks.py`. `GET /api/v1/can` answers the state, the raw list and the decoded battery. The node sends nothing except, if turned on, `0x305` (eight zero bytes, once a second). Source: the publicly circulated Pylontech low-voltage layout as decoded by the OpenDTU-OnBattery project; other revisions exist. Evidence: simulator (made-up frames); no battery has been read. The CAN battery counts in the node's own summary and its alerts (state of charge and temperature limits; the layout gives no cell voltages), and `can.led` (1 to 10, 0 by default) shows it on the LED of a port that is switched off: a pulse for a reading, a fast blink when it falls silent, a slow blink during an alert. Simulator only; not tried on a board.

With only the node and the battery on the bus, listen-only gives the battery no acknowledgement: if nothing is received, turn listen-only off (the node then acknowledges, and still sends no data frame). Before turning `transmit` on, follow the bench test of [BENCH_TESTS.md](BENCH_TESTS.md#sending-on-the-can-bus-of-a-battery).
