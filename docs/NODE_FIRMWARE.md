# The firmware of the solar node

The firmware of **two boards**, one code base with a board profile chosen when the image is built (see *The two boards*): an **ESP32-S3-WROOM-1 N16R8** (16 MB of flash, 8 MB of octal PSRAM, two USB-C sockets, no Ethernet: Wi-Fi is its way in) and the **Waveshare ESP32-S3-ETH** (its way in is the Ethernet cable). It reads solar
inverters and batteries through up to **ten serial ports** and publishes their readings to A.R.M.O.R.'s broker (`armor/solar/<node>/<device>/state`, the
messages of ARMOR-COMMON). It has the same web panel as the radar nodes' (setup, login, users, Wi-Fi, broker, over-the-air update with rollback, log, the panel
over HTTPS) and the pages of its own: the ports and the readings.

**On a real board the node reads Pylontech batteries and an inverter and serves Wi-Fi, MQTT, the web panel and an update over the network.** What is tested besides: the firmware builds for both boards in the ESP-IDF 5.5.5 container
(a 1.3 MB image in a 5 MB slot), its core (settings, the exchange with each kind of equipment, the emulated UART's arithmetic) is tested on a computer with
stand-ins for the equipment, the messages it makes are accepted by ARMOR-COMMON, and the panel was exercised in a browser against a stand-in node. The host tests are in `tests/`.

## Configuration from a phone over Bluetooth

The node listens over Bluetooth Low Energy (NimBLE) with the same channel as the radar node's, so the ARMOR app on a phone finds it as `ARMOR-XXXXXX` and sets up its name, Wi-Fi, address, broker and Bluetooth mode, with the panel's users and set-up code ([BLE_PROVISIONING.md](BLE_PROVISIONING.md)). The setting `ble.mode` (Configuration page) is `setup` by default (the node listens at every start and closes the window after some minutes with nobody connected, two minutes after it has an address when it has users), `always` or `off` (the Bluetooth stack is not even started). What a node lists in its settings differs between the three kinds of A.R.M.O.R. node, and the app only touches what they all have. The radio side builds for both boards and the framing and the access rules are tested on a computer; **it has never run on a board and no phone has talked to it.**

## The two boards

| Profile | Board | Way in | Build |
| --- | --- | --- | --- |
| `s3-wifi` (the default) | ESP32-S3-WROOM-1 N16R8, two USB-C sockets | Wi-Fi: a station and/or its own access point | `tools/build_node.sh generic s3-wifi` -> `dist/generic-s3-wifi.bin` |
| `s3-eth` | Waveshare ESP32-S3-ETH: ESP32-S3R8, 16 MB flash, W5500 Ethernet (RJ45, PoE through a separate module), microSD socket, camera connector | The cable, with DHCP or a fixed address; Wi-Fi may be kept as an access point of its own (192.168.4.x, not bridged to the cable) | `tools/build_node.sh generic s3-eth` -> `dist/generic-s3-eth.bin` |

The profile decides the **pin table**, the **default pins of the ports**, the **default way in** and whether the **W5500 driver** is built. **An image is for ONE board**: an `s3-wifi` image on the Waveshare board would
put ports on the W5500's pins, and an `s3-eth` image on the other board would look for a W5500 that is not there. The panel shows the board's name in the overview and the image's own name is in the file.

### The N16R8 board (`s3-wifi`)

The pin map used is the one printed for this board (two USB-C sockets: **USB & OTG**, the chip's native USB on GPIO 19 and 20, and **USB to serial**, a CH343P on
UART0's GPIO 43 and 44):

| GPIO | Use |
| --- | --- |
| 26 to 32 | The external flash: never offered |
| 33 to 37 | The octal PSRAM of the N16R8 module (35, 36 and 37 are on the header: do not use them on this module) |
| 19, 20 | The native USB: the log and the flashing |
| 0, 3, 45, 46 | Strapping pins (0 is the BOOT button): usable, but what is wired there must not pull them the wrong way while the chip starts |
| 43, 44 | UART0's pins to the USB-serial socket: usable, but a cable in that socket drives them |
| 48 | The on-board RGB LED |
| the rest of the header | Free |

The log comes out of the **USB & OTG** socket (the console is moved to the native USB so that UART0 is free for a device); flash through the same socket.

### The Waveshare ESP32-S3-ETH board (`s3-eth`)

Its USB-C socket is the chip's native USB (the log and the flashing). The pin map is ARMOR-NODE-RADAR's, for the same board:

| GPIO | Use |
| --- | --- |
| 26 to 32, 33 to 37, 19 and 20 | The flash, the octal PSRAM and the native USB: never offered |
| 9 to 14 | The W5500 (reset, interrupt, MOSI, MISO, clock, chip select): never offered |
| 8 | Wired to the camera connector: never offered |
| 4 to 7 | The microSD socket: usable when no card is used (the panel says so) |
| 0, 3, 45, 46 | Strapping pins: usable with care, as on the other board |
| the rest (1, 2, 15 to 18, 21, 38 to 44, 47, 48) | Free |

The defaults of the ports move to free pins (1 to 3: UART1 and UART2 on 16/15 and 18/17, UART0 on the SD pins 4/5; 4 to 9: emulated on 1/2, 21/47, 38/39, 40/41, 42/48 and 43/44). **Port 9 sits on GPIO 43 and 44, UART0's pair: the chip's boot ROM prints its start-up message there at every restart (about a kilobyte, even with the console on the USB), so whatever is wired to port 9 receives it; a piece of equipment that does not tolerate that is better on another pair (change the pins of port 9 in the panel).** **The tenth port has no free pair left and sits on the strapping pins 3 and 46**: leave
it off unless you need it, and only wire equipment whose idle level does not disturb the boot. The emulated ports' interrupt service is not IRAM-safe on this board (the W5500's handler shares it), so an edge that arrives while the
flash is being written (a setting saved, an update) may be delayed: a reading in that instant can be lost, the next one is fine.

**Ethernet:** the address comes from DHCP unless you fix one in *Network* (address, mask, gateway and DNS are checked together). The node's own Wi-Fi network (kept by the set-up, `ARMOR-NODE-SOLAR-xxxxxx`, the setup code as its password) is a separate
network for reaching the node from a phone; it is not joined to the cable. A node that is being set up is reachable through the cable and through the set-up network at once.

## The ten ports

| Port | What it is | Default pins RX, TX, DE |
| --- | --- | --- |
| 1 | hardware UART1 | 16, 15, 7 |
| 2 | hardware UART2 | 18, 17, 8 |
| 3 | hardware UART0 (on pins away from the USB-serial socket) | 4, 5, 6 |
| 4 to 10 | **emulated** (software) | 9 10 -; 11 12 -; 13 14 -; 21 47 -; 38 39 -; 40 41 -; 42 1 - |

Every port is 8N1 and independent: a node may read only inverters, only batteries, or a mix (an inverter on port 1, a battery stack on port 2, another inverter on
an emulated port...). Each enabled port has:

- **Equipment:** *Voltronic / MPP Solar inverter* (2400 baud, `QPIGS`, `QMOD`, `QPIWS`), *Pylontech battery* (115200 baud, the console's `pwr`, then `bat n` and
  `info n` of each module for its cells, capacities, cycles and model), *ANT-BMS battery* (19200 baud, one request and one frame back; both protocols of its firmware, the
  node finds which one) or *Raw monitor* (nothing is asked; what arrives is kept and shown as hexadecimal, to look at a protocol that is not decoded).
- **Device name:** a piece of the topic (`armor/solar/<node>/<name>/state`) and what Studio calls the equipment.
- **Speed**, **seconds between readings**, and for a battery how many modules to read cell by cell.
- **RX, TX and DE pins.** DE is the direction pin of an RS485 transceiver (high while the node sends; tie DE and RE together).

**Where the ports are in the panel.** The ports are shown in four menus (Serial ports (RS-232), USB, RS-485 and CAN) and the board profile is on the Configuration page; the settings are the same ones, in the same place of the settings file (`ports`, `usb_host`, `can`, `profile`, `mux`, `capture`), and only the page that shows each of them changes:

- **Serial ports (RS-232):** the ports that are not RS-485 (every port of the multiplexer board is RS-232) and the capture of the exchanges.
- **RS-485:** the ports with a DE pin or with an RS-485 protocol of a battery (Pylontech over RS-485, PACE, Modbus RTU of Daly or JK, Seplos V3). The ports of the multiplexer board are RS-232 only, but the base board's own RS-485 (the SP3485 on GPIO 9, 10 and 11) is **port 12**, a place of its own after the USB inverter, with fixed pins and independent of the board profile, so the page always has it (the Ethernet board has none: its note says so and links to the Configuration page, where *Without base board* can be chosen). The page also gives the pins of the board's SP3485 (DI on GPIO 9, RO on GPIO 10, DE and /RE on GPIO 11, 3.3 V) and has its own **RS-485 profile**: a maker, then a model, then a protocol (Dyness / Turbo Energy B4850, Pylontech, Seplos V3, PACE, JK, Daly) that sets the equipment, the protocol, the address and the speed on the chosen port: port 12 (protocols that need more than 19200 baud are not listed for it) or, with the *Without base board* profile, a hardware port (1 to 3), which also gets those pins; it is read back from the port. A port that is not switched on is offered on both pages: one switched on from a page stays on it until the person leaves the page, and afterwards it is shown on the page its DE pin and protocol say.
- **USB:** the inverter on the native USB socket (`usb_host`: its switch, vendor and product, the recovery from a lost link) and its own port 11. On the Ethernet board the page only says the socket is not available.

- **CAN:** the battery that talks only CAN (`can`: its switch, its own **CAN profile** (a maker, then a model, then a protocol: it sets the pins of the board's TJA1057, GPIO 12, 13 and 14, and the bitrate, and keeps the maker and the model in `can.maker` and `can.model`, so the page shows the choice again), the bitrate, listening only, the keep-alive and the sending switches, the frames heard). It uses no serial port, so it works with either board profile.
- **Configuration:** the *Board* card, next to the clock, Bluetooth, the automatic restart, the security and the backup of the settings. There is one board: the base board, with ten RS-232 ports on three UARTs and multiplexers (its groups and lights are here), plus its RS-485 port and its CAN bus (the RS-485 and CAN pages). *Without base board* (advanced) is kept for a node wired by hand, port by port. The internal values of `profile` stay `mux` and `direct`, so the settings of a node that is already set up are read and saved exactly as before.

The help of the panel has a topic for each of the four (and the Configuration topic tells where the board profile is).

The brand list of a port also has **Dyness B4850 / Turbo Energy (RS485)**: it sets the equipment to Pylontech, the variant to RS485, `rs485_profile` to `dyness` and, when the port has no address yet, the address `2`; the brand shown is read back from those three values, so an RS485 port with the plain Pylontech answers still shows *Pylontech (RS485)*.

**Emulated ports** time the line by software: an interrupt on every edge of the RX pin notes the time and the bytes are worked out from those times, and a hardware
timer changes the TX pin at every bit. They are for slow lines: **up to 19200 baud** (the panel refuses more). The Pylontech console runs at 115200 baud, so it needs a
hardware port; the Voltronic inverters (2400 baud) and the ANT-BMS (19200 baud) fit an emulated one. The chip has four hardware timers only, so **the seven emulated
ports share one for sending** and one of them sends at a time (a request is a few bytes at a slow speed, and the others go on listening meanwhile); receiving needs no
timer, only the interrupt of each RX pin.

A port with a problem says so in the panel and stays out of the way of the others: *waiting* for its first reading, *reporting*, *silent* (nothing comes: check TX
and RX, the ground, the converter, the speed), *garbled* (bytes come but no answer is valid: wrong speed, missing converter, another protocol) or *error* (the port
could not be opened: unusable pins, a wrong speed). A reading is published only when it is whole: an inverter needs all three answers, so a missing list of warnings
never looks like "no warnings".

**Why a port is garbled.** After a few unanswered questions the card also says what the bytes look like, with the speed, the pins, the polarity, how many bytes were heard and the
last six of them (`core/port_diag.hpp`; `cause` and `sample` in `GET /api/v1/ports`): *flat* (only `00` or `FF`: nothing drives the receive line, so a loose wire, no level converter or
the equipment off), *echo* (what was sent comes back: TX and RX joined), *noise* (unreadable bytes on a text protocol: speed, level or polarity), *text* (readable but not the expected
answer: another equipment or mode), *frames* (a binary protocol that never gets a whole frame) and *slave* (the console of a Pylontech battery that is not the first of its stack:
it answers `pwr` with a sheet of itself alone, `Power <n>`; the node has to be on the console of the first one. It is not read as a battery of its own, which would count it twice; only a firmware update and writing back its serial number are accepted on it, see [BATTERY_MAINTENANCE.md](BATTERY_MAINTENANCE.md)). The node also writes one line in its log, such as
`port 3 unreadable flat 115200bd rx16 tx15 n230 [00 00 00 00 00 00]`, one port at a time and again every five minutes; the health report carries the last error line, so the server
and the console can tell it too. Tested on a computer only.

**A battery that does not answer its data sheet.** In a Pylontech stack, `info <n>` and `stat <n>` for a module behind the first one go through the first battery. When a module gives
its cells (`bat <n>`) but nothing to those two, its card says so instead of leaving the fields empty. The console shows no prompt while it still waits for that module, so the first time
a missing sheet is asked again it is given ten seconds instead of three. Whether a longer wait is enough for a given battery is not known: it has to be tried on the stack.

## Asking a battery's console a question (*Ask the battery*)

A Pylontech port's card in the panel has a small tool for an administrator: it sends **one question** to the battery's console, from a short list of commands that only read (`pwrsys`, `pwr`, `help`, and `bat`, `info`, `stat`, `soh`, `data` with a module from 1 to 16), and shows the answer exactly as it came. The text that goes on the wire is rebuilt from that list and never copied from what was typed, so no command that changes anything can be sent; the port's readings pause while it waits (at most eight seconds), and in the mux profile the question is asked between two turns. It is there to capture what a command whose output is not described anywhere (`pwrsys`) really answers on the battery in front of you, so that it can be turned into a reading. Not run against a real battery.

`datalist event|history|misc <item>` (the BMS's logs as a table, the item up to 9999, with the optional word `dtls` the real units accept) is on the list too. Every other command of the console is refused, and a test goes through those that write.

## The history a battery keeps itself (on demand)

A Pylontech battery keeps a point every 1800 seconds (voltage, current, temperatures, lowest and highest cell, charge, states). The server can ask for it, never on a schedule: the request arrives on `armor/solar/<node>/history/command` (signed with `battery.command_key` whenever `battery.require_sig` is on), the port's own task reads `datalist history <item>` between two readings (the console's list of readings is checked first; only Enter and Escape, the keys of the console's pager, are sent besides) and publishes the points in pieces of at most 32 on `armor/solar/<node>/history/result`. A request that cannot be taken is answered at once (`no_port`, `not_pylontech`, `busy`, `disabled`); a battery that prints no table ends with `no_answer`, one that stops answering with `timeout` and the points that came. The settings (`battery_history` in the configuration file): `enabled` (on), `max_points` (96, 1 to 512), `timeout_s` (120, 10 to 600) and `quiet_s` (10, 2 to 60). The task tells the guard it is alive while it reads. Tested on a computer only (`tests/test_battery_history.cpp`, with real captures of a US2KBPL); the broker has to let the node read the request and write the answer.
**The dump of what a port heard.** *Show what it hears* on a port shows the last bytes the port received as hexadecimal lines with the printable characters beside them, and an administrator can **download it as a text file**: it is how another battery model is diagnosed without a computer.
Only an administrator can ask the node for it (the dump can hold a serial number). A Pylontech port that stays silent shows a hint that the battery **may be asleep** (how to wake it, the pins of the cable and the speeds to try), and the port's speed list says which speed is for the console and which for the RS485 protocol.

**The capture of the exchanges.** Besides the dump of what one port heard, the *Ports* page can keep the exchanges themselves: with *Keep the last requests and answers in memory* on (setting `capture.enabled`, off by default; `capture.frames`, 8 to 128 entries, 48 by default) the node keeps, in a ring in memory, the last requests it sent to the inverters and batteries and the answers it heard (the pieces of one answer joined, up to 256 bytes an entry; the oldest goes first, and nothing is written to flash). Only the regular polling is kept: the console of a battery, the maintenance jobs and the writes to a battery run on other paths that never reach it, and as a second guard the capture refuses and counts any bytes with the word `login` or `passw` in them. An administrator downloads the entries as a text file (`GET /api/v1/capture/frames`; one `FRAME p<port> tx|rx <hexadecimal>` line each; `GET /api/v1/capture` says what is kept and `POST /api/v1/capture/clear` forgets it) and `python tools/frames_to_fixture.py solar_frames.log tests/fixtures/solar_real.hex` turns it into a fixture of real traffic. It applies at once and is forgotten at a restart.

## Probing a port that says nothing (*Probe this port*)

A diagnosis for equipment from which not one byte comes. An administrator starts it from the *Ports* page, on a port that is on. It sweeps every speed, format and polarity the port can do and, in each, sends every **reading** question the node knows; it also only listens, before sending anything.

**It cannot change anything on the equipment.** The questions are a fixed table (`core/port_probe.hpp`): Voltronic `QPI` and `QPIGS` with and without CRC, the PI18 and PI17 reading words, Modbus functions 03 and 04 for slaves 1 to 10, DALY, JBD, JK and ANT-BMS reading requests, a VE.Direct HEX *get*, the Pylontech console's `pwr` the Growatt BMS reading questions (slaves 0 to 16, asked at 2400, 4800, 9600 and 19200 baud in normal polarity) and the RS485 protocol of a Pylontech battery (the frames `~` VER ADR CID1 CID2 LENGTH INFO CHKSUM CR that the node's own driver sends: analogue values `0x42` at addresses 2 and 1 and system parameters `0x47`, asked at 9600 and 19200 baud in normal polarity; a Dyness / Turbo Energy answers these in its Pylontech mode). 336 steps on a port emulated at 19200 baud at most. The guard of the probe accepts only a whole valid frame of version `0x20` for a battery with command `0x42` (one byte of INFO) or `0x47` (no INFO), never the management, serial number or setting commands. Every frame is checked a second time before it is written, and the web request carries nothing but the port, start or stop.

| Port | Speeds | Formats | Polarity |
|---|---|---|---|
| Emulated (4 to 10 in the direct profile) | 1200 to 19200 | 8N1 | normal |
| UART (1 to 3), and every port of the multiplexer profile | 1200 to 115200 | 8N1, 8E1, 8N2 | normal and inverted |

On a port set for an inverter (Voltronic, Modbus or VE.Direct) the sweep stops at 19200 baud unless the faster speeds are ticked. The record says which speeds were skipped and why. 8E1 and 8N2 are tried with the port's own polarity and a shorter list of questions. A port with no TX pin only listens.

- **Only that port stops reading.** In the multiplexer profile the other ports of the group take their turns between two steps (the probe is then slower). Afterwards, and after a restart, the port is as its settings say: the probe stores no setting.
- **Total silence is wiring, and the probe cannot see swapped A and B.** When not one byte comes back in any combination, the silence is the same with A and B swapped, so the verdict lists the checks in this order: (1) swap A and B (the A/B polarity is the most frequent cause; the test cannot detect it); (2) the RJ45 pins of the battery (Pylontech and Dyness: pin 1 = 485A, pin 2 = GND, pin 3 = 485B, as in the maker's manual; for other brands, their manual); (3) the address DIP switches; (4) that the cable is on the battery's RS-485 port, not CAN or the link port; (5) connect one battery only, first; (6) restart the battery after each change. The record and the panel (eight languages) say the same.
- **Bytes that are runs of ones and zeros.** When the bytes that come are mostly (7 in 10, at least 4 bytes) `00`, `FF`, `E0`, `F0`, `F8`, `FC`, `FE`, `C0` or `80`, with no frame structure (no `01 03 20 ...`), the record, the summary and the panel (eight languages) say so instead of a bare "unreadable": *bytes with runs of ones and zeros: looks like a different speed (try 4800/2400) or line noise (bias/termination of the bus, A/B, one battery only)*. A byte read at half or twice its speed comes out as a run of equal bits, and so does a floating pair with no bias or termination. The verdict in `GET /api/v1/ports/probe` is then `runs` (a part of the cases that were `bytes`). Tried with the host tests only (evidence: simulator); not against equipment.
- **Line noise, nobody transmitting.** When bytes come in the steps that only listen (the node sends nothing and still hears), or every byte heard is isolated (one or two bytes) and a run (`00`, `80`, `C0`, `E0`, `F0`, `F8`, `FC`, `FE`, `FF`), and nothing answers, the verdict is *line noise* (`noise` in `GET /api/v1/ports/probe`): nobody is transmitting. It lists, in this order: (1) a common ground (GND) between the node and the battery (pin 2 of the RJ45 in Pylontech and Dyness); (2) A/B and the pins; (3) that the cable is on the battery's RS-485 port, not CAN or the link port; (4) the address DIP switches; (5) bias and termination of the bus; (6) measure the voltage between A and B at rest with a multimeter. The record and the panel (eight languages) say the same. Evidence: simulator; not against equipment.
- **Extended level (selectable, off by default).** Tick *Extended probe* (or send `"level":"extended"`) and, after the standard steps, the probe asks 74 more reading questions of more inverter and battery makers: more Voltronic questions (PI30, PI00 / PI16, PI18, PI17), Growatt, Solis, Deye / Sunsynk, Sofar, GoodWe, EPEVER, Renogy and SRNE inverters and controllers over Modbus, the blocks of the PACE, DALY, JK and Seplos V3 Modbus batteries, more DALY and JBD requests, Victron VE.Direct HEX (ping, application version, product id, two registers) and the reading commands of the Pylontech family (Pylontech, Dyness, Seplos V2, PACE, the Pylontech V3.5 system). 93 more steps on a port emulated at 19200 baud at most (429 in all), in the port's polarities and 8N1 only, each at the speed or speeds its document gives; the time limits are longer (20 minutes on the line, 50 in all). The standard probe does not change and never sends them. Every frame, the sources and what was left out for want of a public frame are in `docs/PROTOCOLS.md` ("Port probe, extended level"). Evidence: simulator; not against equipment.
- **Line test for a multimeter (selectable, off by default).** For the board's own RS-485 (port 12) and the other emulated ports only, tick *Line test* (or send `"level":"line"`; the state has `line_test`). The node sends **no frame of any protocol and writes nothing to any battery or inverter**: it holds the line at one fixed level for 15 s (mark, the idle level, TX high) and then at the opposite one for 15 s (break, TX low), twice, with the direction pin of the RS-485 transceiver on, so that a multimeter can follow it. On port 12 the SP3485 gives A-B **positive** (about +1.5 V or more, up to about +3.3 V) in the mark phase and **negative** (about -1.5 V or less) in the break phase; measure at the RJ45 end that goes to the battery (Pylontech and Dyness: pin 1 = 485A, pin 3 = 485B). If the sign changes, the node's signal reaches that end and a silent battery is a protocol fault (speed, address, dialect, mode and DIP switches of the battery); if it does not (about 0 V in both phases), the fault is in the wiring between the SP3485 and the RJ45 (measure again at the SP3485's A and B pins to see where); if it changes with the signs reversed, A and B are swapped. The test has its own limits (the line is held for about a minute and never more than 2 minutes in all), can be stopped, lets the line go whenever it ends and is refused (`line_not_available`, or `no_tx` for a port with no TX pin) for a hardware UART and for the ports behind the multiplexer. The panel explains what to measure in the eight languages. Evidence: simulator (host tests with a stand-in line); not measured on a board.
- **Time:** a few minutes; it ends by itself after 8 minutes on the line (20 minutes in all; 20 and 50 at the extended level), and can be stopped.
- **The record** has every step: time, speed, format, polarity, question, bytes sent and received (hexadecimal and ASCII) or *nothing*, framing or parity errors, and a summary. It says when what came back is only what was sent (an echo: a bridge between TX and RX). It is kept in the external memory until the next probe (so the page can be closed), shown while it runs, copied or downloaded as text; the summary also goes to the node's log and survives a restart (not a power cut). One step keeps at most 1 kB of what it received and the whole record 384 kB; what does not fit is counted and said.
- **From a script** (an administrator's session): `GET /api/v1/ports/probe` for the state, `GET /api/v1/ports/probe/log?from=0` for the record, `POST /api/v1/ports/probe?port=N` with `{"action":"start"}` (add `"speeds":"all"` for the faster ones, `"level":"extended"` for the extended level, or `"level":"line"` for the line test of an emulated port; the state has `extended` and `line_test`) or `{"action":"stop"}`.

Tested on a computer with a stand-in line; it has not run on a board or against equipment.

## Writing to a battery (off by default)

The one-question console above only reads. Changing what a Pylontech battery keeps (its clock, counters, limits, outputs, serial number, firmware) is a separate capability, **off unless the owner
turns it on** in the node (Configuration page of the panel, *Battery maintenance*: the switch and the battery's service password, which is kept only here), in the server (`ARMOR_BATTERY_WRITE=1`) and in
the broker's access list. The server does not go through the panel (the panel has its own page for the same operations, see [BATTERY_MAINTENANCE.md](BATTERY_MAINTENANCE.md)): it sends the node typed orders on `armor/solar/<node>/maintenance/command` and the node answers on `.../result`
(ARMOR-COMMON `docs/CONTRACTS.md`). How it works, what is checked first and what each operation sends: [BATTERY_MAINTENANCE.md](BATTERY_MAINTENANCE.md). **Untried on a real battery**: the staged plan
for a spare one is [BATTERY_BENCH_TEST_PLAN.md](BATTERY_BENCH_TEST_PLAN.md).

## The base board with multiplexers (the *mux* profile)

The three hardware UARTs are all a node has for the Pylontech console (115200 baud is beyond the emulated ports), so the base board with **ten RJ45 sockets** (eight for batteries, two for inverters) puts a **74HC4052** multiplexer in front of each UART and a **MAX3232** on every pair of ports. The setting *Ports of the node* (Ports page, `profile` in the settings) chooses between the two ways of using the pins: **direct** (the default: ten ports, each with its own pins, as before) and **mux** (the eight ports of that board).

| Group | UART | TX | RX | S0 | S1 | Ports |
| --- | --- | --- | --- | --- | --- | --- |
| A | UART1 | GPIO 15 | GPIO 16 | GPIO 17 | GPIO 18 | 1 to 4 |
| B | UART2 | GPIO 1 | GPIO 2 | GPIO 38 | GPIO 46 | 5 to 8 |
| C | UART0 | GPIO 40 | GPIO 41 | GPIO 42 | none (ground) | 9 and 10 |

The first four ports are batteries (Pylontech at 115200 baud, or an ANT-BMS at 19200 on the TTL connector of the same port), the last two are inverters. Group B's second select line is GPIO 46 here because GPIO 37, which version 1.0 of the board wires, belongs to the octal PSRAM of both boards and the node refuses it (see [NODE_HARDWARE.md](NODE_HARDWARE.md)). These are the defaults and all of them can be changed in the panel (the pins are checked as always: none may be reserved or shared). The LEDs' shift register (a **74HC595**, one LED per port) takes GPIO 21 (data), 39 (clock) and 47 (latch); with the three pins on *none* the node has no LEDs. The pins are free on both boards.

**Who has the line.** The ports of a group take turns, one at a time (`core/mux_group.hpp`): a port whose cycle is due gets the line, the multiplexer is pointed at it, the UART is given **that port's speed and polarity** (a group may mix a Pylontech console at 115200 and an inverter at 2400) and emptied of whatever the port before left, and the port's exchange runs until its cycle is over; then the next port in order. A port that is not due costs no time; a silent one costs its own timeouts and nobody else's; a *raw* port only listens for a second and a half every six seconds. The three groups run at the same time. A cycle that lasts more than 90 seconds is cut. The reading of an ANT-BMS's settings, asked in the panel, is done between two turns.

**No DE pin on a mux group.** The ports of the mux board are RS232 (a MAX3232 on every pair): there is no RS485 direction pin to drive, and the group's UART is opened with only its TX and RX pins. A device on RS485 belongs on port 12 (the board's own SP3485, below), or on a direct port of the node (settings *RX*, *TX* and *DE* of the port), not on the multiplexer.

**Port 12: the board's own RS-485.** One more place after the USB inverter (`ports[11]` of the settings, `/api/v1/ports`, `/api/v1/readings?port=12`, the same topics as any port): a serial line made in software (an emulated port, so 19200 baud at most) with the pins of the SP3485 fixed by the board (`rx` 10, `tx` 9, `de` 11; the settings refuse any other and a document does not change them), on in either board profile and independent of the multiplexer, so the ten multiplexer ports and this one live together. The three hardware UARTs keep serving the three groups. It is off by default, has no port LED and no polarity setting, and takes the pins the way any port does: the settings refuse it if another enabled part uses one of them. On the Ethernet board (GPIO 9 to 14 are the W5500's) switching it on is refused with `not_available`. A document with ten or eleven ports is still read (port 12 stays at its default) and a document with more than twelve is refused. The copy of the settings kept in flash leaves port 12 out while it is untouched, so a node that goes back to an older firmware still reads its settings; the panel's copy always has it. It has been tried only with the simulator and the host tests (`tests/test_rs485_slot.cpp`), not on a board.

**The LEDs:** a short pulse for every good reading of a port, fast blinking for a moment when its cycle ended with no reading (no answer, or a wrong one), and dark when the port is switched off.

**Signals upside down.** A device with TTL levels (an ANT-BMS) wired through a MAX3232 arrives with its levels flipped, and what the node sends it goes out at RS232 levels (about ±5 V). The setting *Signals arrive inverted* of a port makes the UART flip both directions; it does not make the levels right for a TTL input, which needs a path without the MAX3232 (see the wiring notes). RS232 equipment (the Pylontech console, an Axpert) needs no inversion.

**Tall stacks.** A Pylontech stack of eight modules takes a few seconds to read cell by cell, and other ports wait meanwhile. *Modules' cells per cycle* (`cells_per_cycle`) reads the cells of only that many modules in each cycle, in rotation; the others keep the cells of their last turn. The first cycle reads them all.

**Batteries that are taken away.** A Pylontech console may go on listing a module that was disconnected, and its figures (and its alarm) would stay in the stack. A module that is listed but does not answer its own questions (its cells, its sheet; a table of cells that all read 0 V is no answer) for *Forget a silent module after (minutes)* (`absent_after_min` of the port, 0 to 1440, 30 by default, 0: never by itself) is counted out of the stack: it is no longer *present*, it is left out of every total and alarm, and its row in the message says `"absent":true` (the message also carries `modules_absent`); the node writes one line in its log. The time is measured on the node's own clock, never on the wall clock, and only against questions that were really asked: with *cells per cycle* a module whose turn has not come is not held against. An absent module is asked once more every five minutes and comes back by itself when it answers. To forget what does not answer at once, press *Forget absent modules* in the port's card, use the order `forget` of the console in the panel, or `POST /api/v1/ports/forget_absent?port=N` (an administrator's session): the rows of those modules go and the places above the last battery are no longer told as empty. Only the node's list of discovered modules and its readings are dropped; the settings saved for the port stay as they are. Tested on a computer with a stand-in console (`tests/test_absence.cpp`); not verified on a board.

**Calibration of an inverter.** Some inverters read a little high or low against an external meter. Each inverter port (Voltronic, Modbus and VE.Direct inverters) has two correction factors, *current factor* (`current_factor`) and *power factor* (`power_factor`), from 0.50 to 2.00 with two decimals and 1.00 by default (nothing changes; a document without them keeps 1.00). The current factor multiplies the battery charge and discharge current and the PV current (also those of the second PV input and of the units of a parallel system); the power factor multiplies the output power in W and VA and the PV power (also those of the second PV input, the units and the totals of a parallel system). Voltages, frequencies, percentages and temperatures are never touched. The node applies the factors **once**, on the reading, before it builds the message and its own summary: the server, Studio and the apps show what they receive and must not multiply again. The limits for absurd values are applied again after the factors, so a corrected number never goes beyond what the contract accepts (a number held at its limit is named in `clamped`, as always).

**Grid idle threshold.** An inverter port also has *Grid idle threshold (W)* (`grid_idle_w`, 0 to 1000, 30 by default; a document without it keeps 30). While the grid power the inverter reports (`grid_w`) stays within that many watts either way, the message tells the grid as `idle` (`grid_direction`) instead of `import` or `export`, and the panel shows it so. It changes nothing for an inverter that does not report its grid power.

The profile has been tested on a computer with a stand-in for the multiplexer and the equipment (which lose the bytes when the channel moves, ignore a wrong speed or polarity and inject a stray byte at every change); **it has never run on a board**, nor has any multiplexer switched a real line.

## Wiring

Read `NODE_HARDWARE.md` first. In short: **never connect an RS232 or RS485 line straight to a pin**; use a MAX3232 (3.3 V) for RS232 and a MAX485 for RS485, isolated
if the equipment shares its ground with a battery bank, with a common ground on the node's side. The pins take 3.3 V only.

## First start

1. Build the image for your board (`tools/build_node.sh generic s3-wifi` or `tools/build_node.sh generic s3-eth`, in Linux or WSL with Docker: `dist/generic-<board>.bin`) and flash it through the **USB & OTG** socket
   (the USB-C socket of the Waveshare board): `python -m esptool --chip esp32s3 -p COMx write_flash 0x0 dist/generic-<board>.bin`.
2. A node with no user opens the Wi-Fi **ARMOR-SETUP-xxxxxx** (the password is the setup code) and shows the code on its USB console every 15 seconds. Join it,
   open `http://192.168.4.1/`, enter the code, create the administrator and, if you want, the Wi-Fi network the node is to join. The node restarts.
   On the Waveshare board the cable works too: plug it in and open the address DHCP gave the node (its MAC is on the console); there is no Wi-Fi to give in the set-up.
   **Two addresses, on purpose.** The identity of the node (its name `solar-xxxxxx`, its setup code and the derived fleet code) comes from the **Wi-Fi** MAC address of the chip, on both boards, and it
   never changes with the cable. On the Ethernet board the network layer and `/api/v1/session` show the **Ethernet** MAC address, which is a different one. They are not meant to match; nodes
   already made keep the identity they were given, so the two are not unified. A tool that looks for a node by the MAC it sees on the cable must not use it to derive the setup code.
3. After the setup the node keeps its own Wi-Fi **ARMOR-NODE-SOLAR-xxxxxx** (its password is the setup code; change it in the Wi-Fi page) so it can always be reached, and
   joins the network you gave it. Holding BOOT for 8 seconds within 30 seconds of power-up erases the settings and the users.
4. In the panel: **Serial ports (RS-232)**, **RS-485**, **CAN** and **USB** (enable and set each port, save, restart), **Configuration** (the board profile), **Broker** (the address and the identity), **Readings** (the last reading of every port).
5. On the broker: `sudo scripts/mqtt_identity.sh add solar-node <node id>` (ARMOR-DEVOPS) makes the node's identity, which may write `armor/solar/<node id>/#` and
   nothing else. In Studio, *Inverters* and *Batteries* declare the equipment with the same node id and device name; the first reading fills it in.

## Bench checklist (everything below is untried)

- The node starts, opens the setup Wi-Fi, the panel answers over HTTP and HTTPS, the setup completes, the update from the panel works and rolls back a bad image (the `.bin` to upload is `build/generic-<board>/armor_solar.bin`, not the merged image).
- **Waveshare board:** the W5500 answers on SPI (the overview says so when it does not), the link comes up with the cable, DHCP gives an address, a fixed address is kept after a restart, unplugging the cable is noticed and plugging it back recovers without a restart, the emulated ports still count no overruns while the panel is busy, and PoE powers the board without USB (read the schematic before connecting both).
- A hardware port with a Voltronic inverter: `QPIGS`, `QMOD` and `QPIWS` are answered; compare the panel's numbers with the inverter's display; look at *what it hears*.
- A hardware port with a Pylontech console: `pwr`, `bat n`, `info n`; the formats are written from memory of the public console and may differ between firmwares.
- An emulated port at 2400 baud: the same inverter through it; check the framing errors and the overruns in the ports page while Wi-Fi is busy.
- An RS485 transceiver with the DE pin: the request goes out and the answer comes back, with no echo mistaken for an answer.
- An ANT-BMS on a hardware port and on an emulated one (19200 baud is the limit of the emulated ones): the *what the equipment reported* line of the ports page shows the protocol it found (`old` or `new`) and
  the MOSFET codes; compare the cells, the current and the state of charge with the BMS's own app. Its 3.3 V supply must be on the connector.
- All ten ports enabled at once with equipment on several of them, Wi-Fi busy: the counters of overruns and framing errors of the emulated ports stay at zero, the requests of two emulated ports never overlap
  badly (one sends while the other waits).
- On an inverter port, leave *Protocol* on *auto* the first time: the port page says which dialect answered (PI30, REVO or PI18) after the first reading; if nothing answers, try each by hand (a REVO with a CRC reply has to be chosen by hand) and keep a raw capture of the silence. Check the PV power against the inverter's own display: a REVO read as PI30 shows the wrong PV numbers.
- Keep the text of `pwr`, `bat 1`, `info` and `stat` of each model in a file (the maker's program or a terminal at 115200): only `info` and `stat` have been captured so far, and the layouts of the other two are those of the public descriptions.
- On a Pylontech port, compare `pwr`, `bat 0` and `info 0` in a terminal with what the panel shows (columns by name: a wrong header would shift every value); the cycles and the model appear after the first `info` and `stat`.
- On an ANT-BMS port of the newer protocol, *Read the BMS settings*: the model and version appear, then the table of values; compare a few (the number of cells, the capacity, the cell over- and under-voltage limits) with the BMS's own app. It is read only: check that the BMS's own settings did not change. The old protocol says so instead.
- Read any battery whose protocol is not decoded through a raw port and keep the capture: it is what its decoder will be written from.
- Leave it running for a day: no reset, no growth of the memory shown in the overview, readings in Studio.

## The readings and a slow link to the broker

A battery port with many modules makes a state message of 10 to 25 KB (six ports with up to thirteen modules of fifteen cells), and the ports make one every few seconds. On a network with a lot of jitter (a broker that is reached over Wi-Fi) one such message can take seconds to be written, the client of the broker cannot answer its keep-alive meanwhile, and the messages that wait behind it hold memory. The log then says `a message of N bytes was written only after N ms`, and in the worst case the connection is lost.

The node therefore hands the readings of the ports (`armor/solar/<node>/<device>/state`) to the broker link one at a time (`core/publish_pacer.hpp`, `main/solar_pacer.cpp`):

* only the newest reading of each device waits: when a newer one arrives, the older one that has not gone yet is replaced and never sent (the server keeps only the latest reading of a device);
* the next reading is handed on when the link has dealt with the last one; a big message (4096 bytes or more) is followed by a rest as long as the message took, at least 500 ms and at most 5 s, so the client can answer the broker;
* while the broker is away the readings are held, only the newest of each device, and the newest ones are the first to go when it is back;
* every other message (answers to an order, the history in pieces, the service sessions, the health report) goes to the link at once and is never replaced.

The settings are in the `publish` group of the settings file (no page of the panel; the panel keeps them when it saves): `pace` (true; false hands every message on at once, as before), `big_message_bytes` (4096, from 0 to 65536; 0: every message makes the link rest), `rest_ms` (500, from 0 to 5000; 0: no rest), `wait_ms` (20000, from 1000 to 60000: how long one message is waited for before the next goes anyway) and `hold_kb` (256, from 32 to 2048: the most the waiting readings may hold; above it the oldest are dropped). The log says once a minute, as a warning, how many readings were replaced, dropped or not waited for.

The contract of the message is unchanged. It is not smaller: a message that carries only what changed, or one message per module, needs the server to merge it with the last reading, which it does not do. What the settings cannot change is the time the client of the broker waits for one write before it closes the connection (10 s, in the code shared with the other nodes). `mqtt.heartbeat_s` (the keep-alive is twice this; 10 by default, up to 300) can be raised on a node whose link is slow. Not tried on a board.

## Files

`main/` is the ESP-IDF component (`app_main.cpp`, `solar_manager.cpp` one task per port, `uart_ports.cpp` the hardware and emulated ports, `network.cpp`,
`web_server.cpp`, `api_shared.cpp`, `mqtt_link.cpp`, `node_store.cpp`, `tls_cert.cpp`, and for the Waveshare board `board_ethernet.cpp`, the W5500 driver); `core/` is the part with no hardware in it (`solar_config.hpp` the settings,
`poller.hpp` the exchange with each kind of equipment, `ant_bms.hpp` the ANT-BMS's two protocols, `soft_uart.hpp`, `netplan.hpp`, `auth.hpp` and the protocol library); `panel/` the web panel (eight languages).
`tools/panel_mock.mjs` is a stand-in node for working on the panel without a board.

**Firmware slots.** The panel's *Update* page also lists the two application slots with the version each one holds and boots the other one at the next restart (`POST /api/v1/ota/switch`, an administrator only): the way back to the version that ran before an update, or forward to the one just installed. An empty slot or a firmware of another project is refused.

## What a session alone may not do

These protections are on by default. A node that was already set up keeps the choices stored in it, except the first one, which is new; the panel says when one is off.

| Setting | What it does |
|---|---|
| `security.sensitive_lock` | A firmware uploaded by hand (`POST /api/v1/ota`), a change or a copy of the firmware slot (`ota/switch`, `ota/copy`), the download of the settings (`config/export`) a change of the address or port of the MQTT broker or of a backup broker (not the first one of a new node) and any save that switches a protection off or replaces the key of the orders need HTTPS and the administrator's password again, sent percent-encoded in the header `X-Armor-Password`. Over plain HTTP they answer `https_required`; without the password, `password_required` |
| `security.ota_require_sig` | A firmware uploaded by hand must come with the signature of its release (the `.sig2` file) in the header `X-Armor-Signature`; the panel has a box for the file |
| `security.control_require_sig` | The orders of the server to the node itself are read only when signed with `battery.command_key`, once the node has a key |
| `battery.require_sig` | A battery order from the broker is read only when signed; with writing on and no key, none is read |
| `security.seal_secrets` | The stored secrets are sealed in the flash |

The downloaded settings leave out the battery's service password and the key of the orders unless asked for (`config/export?battery_secrets=1`, a box in the panel). The PIN of a Bluetooth pairing is printed on the USB console only, never in the log the panel shows.

## Health report

About once a minute the node publishes a health report to `armor/health/<node>` (the `node_health` message of ARMOR-COMMON, see its `docs/CONTRACTS.md`): the firmware version and board, how long the node has been up and why it last restarted (`power_on`, `software`, `panic`, a watchdog, `brownout`...), the free heap now and the least it has had, the link it uses (Wi-Fi with its signal in dBm, or the Ethernet cable) and whether it is up, how many times it has connected to the broker since it started, how many tasks are short of stack and the last error line it logged. It is built by `main/node_health.cpp` and `core/node_health.hpp`, which are shared by every node (`ARMOR-COMMON/tools/sync_firmware_base.py` keeps the copies identical); the choices it makes - the words for a reset reason, which link the node is on, the last error of the log - are tested on a computer in `tests/test_base.cpp`. The report is information only: the node decides nothing from it and nothing is sent back. The broker must let the node write `armor/health/<node>` (`scripts/mqtt_identity.sh add` of ARMOR-DEVOPS does it for a new node, `health-report` for one installed earlier); the server judges the reports and raises its warnings. It has not run on a board.

## Memory

The board has two kinds of memory: some 300 KB of internal memory, which the radio, the drivers and every task stack share, and 8 MB of external RAM (PSRAM) that nothing may touch while the flash is being written. The firmware keeps the internal memory for what needs it and puts the rest outside:

* **TLS** (the HTTPS panel, the update from GitHub, an encrypted broker link) takes its memory from the external RAM and, on a board where it is missing or full, from the internal memory (`CONFIG_MBEDTLS_CUSTOM_MEM_ALLOC` with the allocator of `main/psram_mem.cpp`; the stock "external" mode would fail every request on a board without PSRAM).
* **Requests above 4096 bytes** (`CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`) go to the external RAM first: the texts and tables of the panel, the JSON documents. 32 KB of the internal memory stay reserved for what must be there.
* **Task stacks**: the tasks that only read counters and queue messages, and never touch the flash, have their stack in the external RAM (`memory::start_task`): the check for a newer release (12 KB), the broker link's sender and watchdog, the health report. The tasks of the radio, the network, the settings, the update itself and the equipment stay on internal stacks.
* **Seen in the log**: every minute the line `memory: internal N KB free (least N KB, biggest block N KB), PSRAM N KB free of N KB, N task stacks (N KB) in PSRAM` (a warning when the internal memory is under 40 KB), and in the status of the panel and in the health report `heap_internal_free`, `heap_internal_min`, `heap_internal_largest` and `psram_free`. The figure `heap_free` adds the external RAM, so it never looks short; judge the memory by the internal figures.

None of it has been measured on a board yet: compare the line of the log before and after the update on the same node, with the same radars and the panel open, and expect more internal memory free than before.

## Self-protection

A node that runs for months has to notice when it is in trouble and put it right by itself, without turning into a restart loop. The rules are pure functions in `core/node_guard.hpp` and `core/ble_window.hpp` (tested on a computer in `tests/test_base.cpp`); `main/node_guard.cpp` reads the real values and acts. All of it is shared by the five nodes (`ARMOR-COMMON/firmware_base`). The thresholds are starting values, to be compared with the readings of a real board.

* **The tasks the node needs exist before Bluetooth starts.** The broker link's tasks (and, in the radar node, the heartbeat and the telemetry) are made at start-up, not when the network comes up, and Bluetooth is the last thing `app_main` starts. Before, the Bluetooth stack took the internal memory first and the telemetry task was never created: the node ran for days publishing a few dozen messages. The tasks that only build and queue messages and never touch the flash have their stack in the external RAM.
* **Bluetooth memory.** The host stack of NimBLE is allocated in the external RAM (`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`) and the controller is given the three activities it uses (`CONFIG_BT_CTRL_BLE_MAX_ACT`). Bluetooth is not started at all when less than 40 KB of internal memory is free, and the log says the internal memory before and after it starts.
* **The set-up window closes.** In mode `setup` Bluetooth switches itself off after `CONFIG_ARMOR_BLE_SETUP_MINUTES` minutes (10 by default, 1 to 120) with nobody connected, or two minutes after a node that already has users gets an address; the stack is stopped and its memory freed, and it stays off until the node is restarted. Mode `always` is the owner's own choice and never closes. Its memory, also the part it keeps from the start, is then released to the node, as it is when Bluetooth is off.
* **Network memory.** Wi-Fi and lwIP take their packets and structures from the external RAM first (`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`), and the Wi-Fi library code runs from the flash instead of internal memory (`CONFIG_ESP_WIFI_IRAM_OPT`, `CONFIG_ESP_WIFI_RX_IRAM_OPT` off). Delete a cached `sdkconfig` before building so that these apply.
* **The guard.** Every two seconds it looks at the tasks the node registered as needed and at the internal memory. If a task is missing, or the internal memory stays under 16 KB (back to normal over 24 KB), for a minute, it logs it (the line is also the last error of the health report, which is sent at once) and restarts the node once, cleanly. At most three such restarts in an hour of running time: after the third the node stays up and repeats the alarm every ten minutes. After a restart the guard asked for, Bluetooth stays off for that start.
* **The gate at the door of the panel.** While the internal memory is under 28 KB, or its biggest block under 12 KB, a new connection to the panel is refused before anything is allocated for it; it opens again over 40 KB and 16 KB (or after about a minute with the memory over both closing levels, so a memory that settles in between does not keep the panel shut), or after about a minute with the memory over both closing levels (so a memory that settles in between does not keep the panel shut). Open connections, the broker link and the node's own work are not touched; the log says each change with the memory at that moment.
* **A failed allocation** is not left to abort: the incident is written in memory that survives a restart and the node restarts at once; the next start logs `oom heap=<free>/<largest> after <s> s` (the last error of the health report). During the write of a firmware image, or a second time within a minute of running time, it aborts as before so that a loop stays visible.
* **A task that is stuck.** The tasks that carry the work of the node (every port and every multiplexer group) tell the guard once in every turn of their loop (`core/task_beat.hpp`). One that stays silent for 15 minutes counts as a missing task: after the same minute of trouble the node restarts once, cleanly, within the same limit of three an hour. Nothing is judged while an operation on a battery is under way, a firmware is being written, the node is paused or in standby or a restart is on its way, nor in the first five minutes of a run, and the silence is counted from the end of such a time; the chip's own task watchdog is not used for this, because it would reset the node in the middle of an operation on a battery. It has not run on a board.
* **The dead-man switch.** With a broker set up and connected, ten minutes without handing any message to it restart the node (same limit of three an hour); after that it stays up, degraded, and says so.
* **The guard and the server's orders.** A node the server paused or put in standby is not restarted for a task it stopped on purpose (the memory rules stay in force), and neither is one with a restart order on its way; a node kept in standby boots into it again after a restart of the guard, because the standby is kept in flash. A restart ordered on purpose leaves a mark in the memory that survives a software reset: the next start says in the log that it was not the guard's, and it is not counted against the three an hour. The planned-maintenance signal goes out before an ordered restart, a firmware install or a panel upload, so the server holds back the node-offline alert for that bounded time; a restart of the guard does not announce itself.
* **A web request that does not end.** Each of the two servers (plain and HTTPS) answers one request at a time. A task of its own (`web-watch`) looks every five seconds: a request running for 20 seconds is logged once as an error, `web stuck 25 s: GET status (internal 120/31 KB)` (free internal memory and biggest block), and the health report takes that line to the server although the panel does not answer. A request that ended after 5 seconds or more is a warning. The firmware upload and the core dump download are left out; the line carries no query and no user name. It does not restart anything.
* **Last will and birth.** The broker link's last will on `armor/health/<node>` is retained, and the node says `{"node_id": "<node>", "online": true}` (retained) each time it connects; the radar node does the same on `armor/node/<node>/health`. The last message of the topic is always the state of the node, also for a server that starts later.
* **Building.** A cached `sdkconfig` keeps the old value of a line added to `sdkconfig.defaults`: delete `.compile/<profile>` (or `build/<profile>`) before building, and run `python tools/check_sdkconfig.py` afterwards; it lists every line of `sdkconfig.defaults` that the build did not take.

None of it has run on a board. To check on one: the log at start (`starting Bluetooth with N KB`, `Bluetooth is up`, `Bluetooth is off`), the minute line of the memory, and a forced shortage of memory to see the gate and the guard act.

## Which access point, and a signal that stays weak

The station searches every channel and joins the strongest access point that carries the name of its network, for the main network and for each backup one. The saved networks are still tried in their order: signal does not choose between different names.

A weak signal on a link that stays up can have causes that look the same from outside: a far access point among several of one name, something in the association, the state of the node's own radio (its driver or its radio calibration, the channel it shares with its own access point), or the surroundings. None is established.

`wifi_watch` (Wi-Fi page; `enabled` false by default, `weak_dbm` -75, from -90 to -60, `weak_minutes` 5, from 1 to 60) acts when the signal, read every 20 s, stays under the threshold without a break for that time. First it joins the network again. If no reading since then was above the threshold, the next time it stops and starts the radio (`esp_wifi_stop`, `esp_wifi_start`), which also takes the node's own access point off the air for a moment. After each action the node waits at least 15 minutes, then twice as long each time up to 6 hours; 30 minutes without a weak reading bring the pause back to 15 minutes. It does nothing while somebody is on the node's own Wi-Fi, while a network search runs, during a battery operation, a firmware write or a long upload to the panel. The rule is in `core/link_watch.hpp`, tested on a computer. A change applies after a restart.

It is off by default: it has not been tried on a board, it interrupts the link, and a node that is only far from its router gains nothing from it.

**When a node shows a weak signal, read the Summary page before restarting it** (a restart empties these figures): BSSID and channel, signal now and on joining, time since joining, radio mode, width and transmit power, what the watch did with the signal before and after, and the driver's code (`wifi_err_reason_t` of ESP-IDF) of the last disconnection.

| What is seen | What it points to (not proof) |
|---|---|
| Another BSSID or channel brings the signal back | the access point that had been chosen |
| Joining again brings it back | the association |
| Only stopping and starting the radio brings it back | the state of the Wi-Fi driver or radio |
| Only a restart of the node brings it back | something a radio restart keeps, such as the calibration made at start-up, or the hardware |
| Nothing does, or it comes back on its own | the surroundings, the antenna or its place |

Not tried on a board.

## Control from the server

The server can give the node one typed order without the configurator being opened: `restart`, `pause`, `resume`, `standby`, `identify`, `diagnostics`, `maintenance_on` and `maintenance_off`, on `armor/control/<node>/command` (and, to arm only, on `armor/control/all/command`), answered on `armor/control/<node>/result` (the `node_control_command` and `node_control_result` messages of ARMOR-COMMON, see its `docs/CONTRACTS.md`). Only the server's identity may write there (the broker's access list), a node that is not set up or has no broker listens to nothing, and the node acts only on an `execute` that carries the one-time token it gave for that very operation within the last thirty seconds. There is no factory reset, no erase of the settings or the Wi-Fi credentials, no deep sleep and no wake timer.

* `restart` is the clean restart (the connections are closed first), at most one a minute; it sends `restarting` before it goes and may wait a rolling slot so that nodes never restart in the same half minute.
* `pause` stops the node's work for 60 to 3600 seconds (an hour when none is said) and the work starts again by itself; a restart ends it. `standby` switches the work off with no end and keeps that across restarts (the node boots straight into it): the node stays on the network, answers every order and its health report says `standby` since when and for whom. `resume` ends either. Standby is not a power-off.
* `restart`, `pause` and `standby` are refused (`busy_update`, `busy_upload`, `busy_slot_copy`, `busy_battery`) while the node installs a firmware, receives an upload or copies a slot or runs a battery operation.
* `identify` shows the node for 5 to 300 seconds (30 when none is said), never with a siren. `diagnostics` answers a read-only snapshot. `maintenance_on` and `maintenance_off` set a flag the node keeps in memory and reports in its health report, for the server to hold back the node-offline alert.

While paused or in standby the node refuses every order to write a battery (`rejected`, refusal `disabled`; a running operation can still be cancelled) and keeps reading the inverters and batteries and publishing them. The inverter settings written from the panel are not affected.

The rules are in `core/control_gate.hpp` and are tested on a computer (`tests/test_control.cpp`, against the shared vectors of ARMOR-COMMON); `main/node_control.cpp` does the talking, the one-second timer and the flash. Orders from Studio have been used with real nodes on the bench; not each order has been recorded one by one.

Before the node goes quiet on purpose it tells the server, so that the server holds back the node-offline alert for a bounded time instead of raising an alarm for a restart it knows about: the retained message `armor/control/<node>/maintenance` (the `node_maintenance` contract, QoS 1) says `active`, the `reason` (`restart`, `pause`, `standby`, `update`, `upload`, `operator`) and for how long the node expects to be quiet. It is published with the acknowledgement of a restart (before the reboot delay ends), when a pause or a standby begins, and before a firmware install, a slot copy or a panel upload starts; it is cleared (`active` false, also retained) when the node is back and connected (not when it boots into standby: a standby keeps saying `standby` until it is resumed), when a pause ends or is resumed, and when an update, a copy or an upload ends without a restart. A window that is never closed ends by itself when its time is over, so a node that failed to come back does not leave a stale `active`. The node's access list lets it publish only its own `maintenance` topic. A battery operation that is running is not announced: the node refuses to pause, stand by or restart while it runs. It has not run on a board.

## Diagnostics: how the last run ended, the safety of the settings and the diagnostic package

What the node says about itself when it misbehaves, so that nobody has to be at the board with a cable. The rules are one piece of code shared by the five kinds of node and tested on a computer (`core/boot_report.hpp`, `core/config_snapshot.hpp`, `core/diag_package.hpp`, `tests/test_diag.cpp`); `main/node_diag.cpp`, `main/node_guard.cpp` and `main/node_store.cpp` do the talking and the flash. **None of it has run on a board yet.**

* **How the last run ended (the `boot` member of the health report).** After a start that was not clean (a crash, a watchdog, a sag of the supply, an allocation that failed, a restart of the node's own guard) the health report carries, for the first ten minutes of the run, the cause (`panic`, `task_watchdog`, `interrupt_watchdog`, `other_watchdog`, `brownout`, `power_glitch`, `cpu_lockup`, `out_of_memory`, `guard_missing_task`, `guard_low_memory`, `guard_dead_man` or `guard`), the reset reason of the chip, how long the node had run and the internal memory it had at the last look the guard took (every two seconds, in memory that survives a software restart), whether a core dump is waiting in flash, and whether someone asked for the restart on purpose. A clean start (power on, the reset pin, a restart someone asked for) says nothing. The server keeps it once, in the node's log of restarts and in the History.
* **The memory gate and the core dump in the health report.** `memory_gate` says whether new panel connections are being refused now (closed or open, how many times it changed, and the levels it works by) and `coredump` whether a core dump is waiting (and its size).
* **The core dump.** A crash writes its core dump (ELF, with a checksum, up to 32 tasks) to the `coredump` partition. The panel's *Update* page has a *Crash report (core dump)* card for administrators: look for it (the task, the place and the reason), download it, or erase it. The routes (`GET /api/v1/coredump/info`, `GET /api/v1/coredump`, `POST /api/v1/coredump/erase`) need the administrator's session like every other panel request, and the dump is never written to the log or sent over the broker: it can hold the memory of the moment of the crash, secrets included. The partition is 128 KB in the partition table of this repository; a board flashed by cable before that has the older 64 KB one (a partition table is not changed by an update over the air), where a long dump may not fit and the node then shows none.
* **Sealing the stored secrets (on for a node set up from now on).** The setting `security.seal_secrets` (System page of the panel) keeps the passwords, tokens, keys, PINs and password hashes the node stores sealed with ChaCha20-Poly1305 and leaves everything else readable. It rewrites the stored values when it is turned on or off, one at a time, and loses nothing if the node stops in the middle; a value says by itself whether it is sealed. The key is a record in the `nvs_keys` partition of the same flash chip: no eFuse is burned and the flash is not encrypted, so this does **not** protect against someone who holds the board and reads the chip; it keeps the secrets out of a copy of the settings or a reading of the store. A node installed with the earlier partition table has no such partition and keeps its secrets as they were.
* **Settings that survive an update.** Right before a firmware is installed (from GitHub or by an upload to the panel) the node keeps a copy of the stored settings next to them, with the version that wrote it and a check number. At every start the stored settings are read with the tolerant reader and the copy too; the copy is used only when the stored text cannot be read at all, or when it loses fewer fields. Fifteen seconds after the start the stored text is read again and compared with what the node expects: a difference (a failed save, a damaged store) is written again once, and the health report says `config_check` (`snapshot` `restored` or `failed`, `reverted` `reapplied` or `failed`) for the first ten minutes.
* **The diagnostic package and the log on request.** An administrator can ask the node, through the server, for its `diagnostics` with `detail` `package` or `log` (the order of "Control from the server", with the same two steps and the same one-time token). The answer carries the memory as it is now, the tasks with the least stack each one has had, why the node last started, the versions it runs, a **short list of settings** and the newest few kilobytes of the log; a node sends at most one every fifteen seconds. The settings are carried the other way round from "everything but the passwords": only the leaves of a fixed list of names (modes, intervals, channels, language, switches) go in, as short text, and the address of the broker only as scheme, host and port; a name that says pass, secret, token, key, pin, user, cert, session and the like is never carried even if its leaf is on the list; every value found under such a name is also washed out of the whole package, the log included, and the log is washed of what looks like a credential (`password=...`, `Authorization: Bearer ...`, a user and password in an address, a long run of hexadecimal digits). A test builds a package from settings full of passwords, keys and names of the house and looks for each one in the answer.

## Rebuilding the image with ESP-IDF 5.5.5

Every node of the family is built with one ESP-IDF version, **5.5.5**: the container `espressif/idf:v5.5.5` of `tools/build_node.sh`, or an install of 5.5.5 on the machine (never mix the two in one build directory). To rebuild:

1. Start from clean build directories: delete `build/<profile>` and `.compile/<profile>` (a cached `sdkconfig` keeps the values of an older build).
2. Build one image at a time: `tools/build_node.sh generic` (board `s3-eth`) and `tools/build_node.sh generic s3-wifi`; on Windows use WSL with Docker, or PowerShell with the ESP-IDF 5.5.5 environment loaded (not Git Bash) and `idf.py -B build/<profile> -D SDKCONFIG=build/<profile>/sdkconfig -D "SDKCONFIG_DEFAULTS=<the defaults of the script>" set-target esp32s3 build`.
3. Check what was built: `python tools/check_sdkconfig.py` fails when a line of `sdkconfig.defaults` was not taken, when the build says another ESP-IDF than 5.5.5 and, where the node has a `dependencies.lock`, when the lock names another one.
4. Check the image: the version of the firmware is inside the `.bin` (`grep -a` for it), `dist/<name>.bin` is the merged image, and a public image holds no fleet secret (the script refuses one that does).

## Memory with several battery stacks

The internal memory of the ESP32-S3 is small and is the only one drivers, interrupts and task stacks may use; the module also has 8 MB of external memory (PSRAM). The configuration sends requests of up to 4096 bytes to the internal memory first, and the readings of a battery stack are hundreds of small objects.

* `main/psram_new.cpp` replaces `operator new`: a task that asked (`keep_data_in_psram()`, or an `ExternalScope`) gets its C++ data from the external memory, and from the internal one only when there is none. Every other allocation is as before.
* The port tasks ask after their serial port is open, so what the interrupts of an emulated port read stays internal.
* The last message of a port is kept once and shared; the web server sends the readings in pieces, port by port.
* The panel's overview and `GET /api/v1/status` (`heap_internal_free`, `heap_internal_min`, `heap_internal_largest`, `tasks`) show what is left. The log warns under 40 kB and the panel refuses new connections under 16 kB.

`tests/test_memory.cpp` reads four stacks of eight batteries on a computer and fails when what a port keeps grows past its limit. The limit of small blocks (up to 4096 bytes, the ones the board puts in internal memory) is 28 KB per port of eight modules: a stack keeps about 26.5 KB of them since every reading of the console is kept, and the earlier 24 KB no longer left room. The figures of a real board are still to be taken.

## Recovery of a silent panel (off by default)

A node whose web server is stuck keeps reporting to the broker while nobody can open its panel. With `system.web_recovery` on, the node asks itself every 15 seconds: `GET /api/v1/session` on its own port 80 over the loopback address, and a piece of work handed to the task of the HTTPS server. When one of the two has gone unanswered without a break for `system.web_recovery_after_s` seconds (60 to 3600, 300 by default), the node restarts. It never does so in the first two minutes of a run, during a firmware upload, download or copy, a core dump download or an operation on a battery, nor more than three times in an hour of running time (the guard's own restarts count too). After the restart the log has the error line `web recovery: restarted after N s without an answer (...)`, which the health report takes to the server, and the panel says it. The setting takes effect after a restart. It has not run on a board.

## Inverter by USB (off by default, `s3-wifi` only)

Settings `usb_host`: `enabled` (false), `vid` and `pid` (four hexadecimal digits; empty takes any HID device). The inverter is **port 11**, a place of its own after the ten serial ports (`ports[10]` of the settings, `/api/v1/ports` and `/api/v1/readings?port=11`): it takes none of the ten, has no pins, no polarity and no LED, and is on exactly when `usb_host.enabled` is. Its name (`inverter-usb` by default), protocol (Voltronic family only), dialect, reading interval and speed (9600 by default, used only when the USB is a serial converter inside) are those of any inverter port, as is its MQTT message of kind `inverter`. A document from an older firmware that names a serial port in `usb_host.port` is still read: that port's settings move to port 11 and the serial port is free again (`usb_host.port` is never written). Only reading questions are sent (PI30, PI00, PI18 and the other protocols of a serial port). Restart after saving. In the *Ports* page the card is *Inverter on the USB socket*.

- **Something plugged in that cannot be read:** a device whose start-up (enumeration) fails, for example with swapped D+ and D-, a bad cable or no 5 V, is reported as `usb_unreadable` ("something is plugged in but the node cannot read it"), apart from `usb_no_device`. ESP-IDF 5.5 has no call that tells of a failed enumeration, so the node looks at the error lines of the host's drivers (tags `ENUM` and `HUB`), written by its own USB task. After `usb_host.storm_after_s` seconds of repeated errors (30; 5 to 600) it stops writing those lines to the console and to the log of the panel (`usb_host.quiet_log`, on) and waits `usb_host.retry_pause_ms` milliseconds after an error (1000; 0 to 10000, 0 for no wait), which spaces the retries. As soon as a device enumerates, or after `usb_host.calm_s` seconds without an error (15; 5 to 600), everything is as before. The raw data of port 11 says how many errors there were and how many were hidden. Logic in `core/usb_guard.hpp`, tested on a computer (`tests/test_usb_guard.cpp`); not tried on a board.
- **Transport:** the question goes as HID output reports of 8 bytes (SET_REPORT, report id 0, the last filled with zeros), the answer comes in input reports of 8 bytes; what follows the CR is dropped. `core/usb_hid_link.hpp` is tested on a computer (`tests/test_usb.cpp`); `main/usb_port.cpp` uses Espressif's `usb_host` library and the `usb_host_hid` component. The usual adapter of these inverters answers as `0665:5161` (as the Network UPS Tools drivers list it).
- **The socket stops being a console:** 15 seconds after a start the native USB becomes a host: no serial log, no Improv, no flashing on that socket. To get it back: turn the setting off in the panel and restart; or flash through the **USB to serial** socket (hold BOOT while resetting if the tool does not enter the download mode by itself); or update over the network; or erase the settings with the BOOT button (8 s within the first 30 s). A node in set-up (no user) never starts the host.
- **When it does not answer:** *Show raw data* of the port starts with two `USB` lines (device seen, VID:PID, device and interface class, reports and bytes each way) followed by the exchanges. Copy all of it. The port says why it waits: nothing plugged in (`usb_no_device`), something that cannot be started (`usb_unreadable`), a HID device that is not the VID:PID set (`usb_other_id`), a HID device that could not be opened (`usb_hid_failed`) or a device that is neither HID nor a known serial converter (`usb_not_hid`); the card shows the VID:PID and, for a device not taken, its device and interface class.
- **Never run on a board or against an inverter.** The probe of a port is not offered on the USB one.

## Address of the node: DHCP or fixed

Every board offers it, with only Wi-Fi or with a cable, for whichever connection the node uses: on the *Network* page and on the first screen (set-up). Automatic (DHCP) is the default; a fixed address takes the address, mask and gateway (checked together) and up to two DNS servers (with none, the gateway is used). A change applies after a restart.

**A wrong fixed address.** The node counts it as having an address, so the 90-second rescue of a node without one does not open for it. Two ways back, neither erasing anything:

* **The node's own Wi-Fi network is on** (*Wi-Fi* page, as the set-up leaves it): join it, open `192.168.4.1` and correct the address.
* **It is off:** with `system.gateway_rescue` (on by default) the node opens the rescue network `ARMOR-SETUP-xxxxxx` when nothing on its network has answered it for `system.gateway_rescue_after_s` seconds (120 to 3600, 300 by default). Its password is the set-up code, or the set-up Wi-Fi password if one was given; it is never open. Join it, open `http://192.168.4.1/`, sign in and correct the address, then restart.

*What counts as an answer* (one is enough, every 15 seconds): a ping to the gateway, the gateway's ARP reply (a router that refuses pings still gives it) or the node's connection to the broker. Nothing is judged in the first two minutes of a run and one answer starts the count again, so a short outage opens nothing; the address table of the node can keep the gateway for up to five minutes after it goes silent, which adds to the time. The network closes after three answered rounds in a row, but not while a firmware is being uploaded over it. While it is open, the panel takes requests from `192.168.4.x` even when `web.admin_sources` names other networks (its password and the panel's are still needed). A router that is switched off also counts as silent; a node on the Wi-Fi then keeps looking for it, which can make the rescue network pause for a moment. The access point of a node that got no address at all in 90 seconds is another one: it stays until the node restarts. The setting is under the fixed address on the *Network* page and takes effect after a restart. The rules are tested on a computer (`core/gateway_rescue.hpp`); it has not run on a board.

As a last resort hold BOOT for 8 seconds in the first 30 seconds after power-up (erases users and settings).

## Backup networks and brokers that are switched off

Each saved backup Wi-Fi network (*Wi-Fi* page) and backup broker (*Broker* page) has a switch. Switched off, the entry stays saved with its password, also in the copy of the settings, and the node neither tries it nor checks it. The `enabled` member of `sta.backup[]` and `mqtt.backup[]` is on when a document or the stored settings do not say.

## Partition table with 5 MB slots, and the first installation by cable

The flash (16 MB) is divided so that the two application slots are 5 MB each (they were 3 MB) and the rest has room to grow: settings store `nvs` 128 KB at 0x9000, `otadata` 0x29000,
`phy_init` 0x2b000, `nvs_keys` 0x2c000, core dump 256 KB at 0x30000, `ota_0` at 0x70000, `ota_1` at 0x570000 and a data reserve `storage` (5.5 MB at 0xa70000, not mounted by any code).
The table is `partitions.csv`, shared by the nodes (see the base in ARMOR-COMMON); the code never assumes the size of a slot: it reads it from the partition and refuses an image that is
bigger with `image_too_big_for_slot` before anything is written.

The offsets of the first table (3 MB slots) are different, so an update over the air cannot move them: a node changes to this table only by cable, once, in this order:

1. Save the settings from the panel (the export of the settings, `config/export`).
2. Erase the flash: `python -m esptool --chip esp32s3 -p COMx erase_flash`.
3. Write the complete image (boot loader, partition table and application in one file, the `dist/<name>.bin` that `tools/build_node.sh` makes, or the `-complete.bin` of a release) at address 0:
   `python -m esptool --chip esp32s3 -p COMx write_flash 0x0 <image>.bin`.
4. Do the first set-up again and import the saved settings in the panel. The secrets that the node keeps sealed are sealed again with the new key, which the node makes by itself the first time it needs it.

A node that still has the old table keeps working and takes updates over the air as long as the image fits its 3 MB slots; a bigger image is refused with `image_too_big_for_slot`.
