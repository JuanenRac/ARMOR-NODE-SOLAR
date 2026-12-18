# The gateway nodes: what board, what wiring

A gateway node is an ESP32 that talks to inverters and batteries over their serial ports and publishes what they say to A.R.M.O.R.'s broker. It is
the same idea as ARMOR-NODE-RADAR's field nodes, and the plan is the same firmware family: one image for every board, told apart by its MAC, with its own
web panel, users, updates over the air, and the panel over HTTPS. The firmware for **both boards** (the Wi-Fi-only ESP32-S3 N16R8 and the Waveshare ESP32-S3-ETH with Ethernet) is built (see `NODE_FIRMWARE.md`: its ten
serial ports, its first start and its bench checklist) and has been tried on a board for reading Pylontech batteries, Wi-Fi, MQTT and the web panel; inverters and writes to batteries have not.

## One board or two kinds

| | Wi-Fi only (a plain ESP32-S3 or ESP32 board) | Ethernet with PoE (the Waveshare ESP32-S3-ETH the radar nodes use) |
| --- | --- | --- |
| Network | Wi-Fi to the house router or to a radar node's access point | A cable, powered from the PoE switch: no extra supply |
| Serial ports | The ESP32-S3 has three UARTs; two are enough (an inverter and a battery stack) | The same three UARTs |
| Good for | A node near the router, or where the Wi-Fi is good | A node in a garage or a plant room, far from the router, or where the metal cabinet ruins the Wi-Fi |
| Cost | Much cheaper (check the current prices: the difference is the Ethernet chip, the PoE module and the bigger board) | Dearer, and it needs a cable to the switch |

**Recommendation:** decide by where the equipment stands, not by price alone. The firmware supports both, so nothing is lost by buying the cheap board for
the nodes that see the router well and the PoE one for the rest. A stack of batteries and an inverter that stand together need only one node.

## What connects to what

- **Voltronic / MPP Solar inverter:** its **RS232** port (a DB9 or an RJ45, depending on the model) at 2400 baud. Or its **USB** port, with the node as USB host (`s3-wifi` board only, off by default): see *Inverter by USB* below.
- **Pylontech US2000 / US3000 / US5000:** the **console** RJ45 (RS232 levels, 115200 baud; an old unit may say 19200) for the `pwr` table; the other RJ45 is RS485 for the
  battery link to the inverter. Do not put the node on the RS485 bus the inverter is using unless a capture shows what is safe to share.
- **ANT-BMS:** the 4-pin JST 1.25 mm connector: **TX, RX, ground and 3.3 V VCC** (it does not start on TX, RX and ground alone). It is 3.3 V TTL, so it goes straight to the
  pins of a port (RX of the node to TX of the BMS, TX to RX), no level converter; keep the wire short and the ground common. Its battery ground is the pack's negative:
  if the node is powered from anything else, use an isolated UART link. The two protocols of its firmware are both read (see `PROTOCOLS.md`).
- **Level conversion:** RS232 signals swing about ±10 V; the ESP32 pins are 3.3 V and are damaged by that. Use a MAX3232 module (3.3 V version) for RS232
  and an RS485 transceiver module (with automatic direction control) for RS485. **Never connect an RS232 line straight to a pin.**
- **Isolation:** a serial port can share ground with a battery bank and, on some inverters, with the mains, so find out before connecting: if it does, use an **isolated**
  RS232 or RS485 converter between the equipment and the node, and keep the node's supply apart from the battery ground, so a fault on the battery side cannot reach
  the network side. **The base board has no isolation on purpose**, because of what its equipment is: the serial ports of the Pylontech batteries are already
  isolated from the battery's negative (and the batteries' positives and negatives are tied to each other, so a DC breaker opening one pole does not leave a port
  floating against them), and the RS232 of the inverter is highly isolated from both its positive and its negative. That is the owner's statement about the equipment,
  not something this project checked: a port that is not isolated (the ANT-BMS one is the pack's negative, see above) does not go on that board without an isolator.
- **Cable length:** RS232 is meant for a few metres; for more, use RS485, which reaches hundreds of metres, and put the node near the equipment.


## Wiring an inverter on RS232 (EASun, Axpert, PIP, MPP Solar)

The node **asks** and the inverter answers: nothing arrives from a PI30 inverter on its own, and no wake-up command exists. The node sends `QPIGS` (`51 50 49 47 53 B7 A9 0D`)
at 2400 baud 8N1 and waits 2.5 s. For an answer to come back the line has to be right:

1. **A MAX3232 module (3.3 V) between the inverter and the pins.** The inverter's port is RS232 (about plus and minus 10 V). The node's pins are 3.3 V TTL: they do not understand
   RS232 and are damaged by it. The base board with multiplexers carries its MAX3232 chips; a node wired by hand needs a module.
2. **The pinout of the inverter, not the one of a Pylontech.** On many Voltronic-type inverters with an RJ45 port (the document of the PI30 MS/MSX family, repeated by other
   open projects): **pin 1 is the inverter's transmit, pin 2 its receive, pin 8 ground**; pin 4 or 7 may carry 12 V (do not connect it to anything). Other models use pins 3, 6
   and 5. The RJ45 sockets of the base board follow the Pylontech console (pin 3 receives, pin 6 sends, pin 8 ground), so **a straight network cable from a socket to an inverter
   does not work**: make a crossed cable for the inverter's pinout. Check with a meter before connecting: against ground, the inverter's idle transmit pin sits at a negative
   voltage (about -5 to -12 V).
3. **On a node wired by hand:** inverter transmit to the MAX3232 receiver input and its logic output to the port's RX pin; the port's TX pin to the MAX3232 logic input and its
   RS232 output to the inverter's receive; grounds joined; the MAX3232 powered at 3.3 V. Leave the port's driver-enable (DE) pin unset (it is for RS485) and `invert` off.
4. **Which protocol.** The EASun SMV models speak PI30. The EASun **SMG II** does not: set the port to *Modbus*, 9600 baud. If a PI30 port stays silent with the wiring checked, try
   the Modbus type before anything else.

To see why a port does not read, open its raw view in the panel: it starts with the last question and its bytes, how many bytes were sent and heard, and the last error. `heard 0`
means wiring or protocol; bytes heard with `crc` or `format` errors mean speed, level or another protocol.

## Battery fault limits and the total state of charge

Each battery port has its chemistry and its own limits, edited on the page of the port (Serial ports (RS-232) or RS-485): `chemistry` (`lfp`, the default, `lto` or `li-ion`), `nominal_v` (12, 24 or 48, 0 unset),
`cells` in series (0 unset) and `cell_limits` (`low_alarm_mv`, `low_warn_mv`, `high_warn_mv`, `high_alarm_mv`, `delta_warn_mv`, `delta_bad_mv`, `temp_low_c`, `temp_high_c`, which must
keep their order). Choosing a chemistry fills its defaults from the data sheets: LFP 2800, 3000, 3550, 3650 mV, 50 and 100 mV, 0 to 50 C; LTO 1800, 2000, 2700, 2800 mV, -30 to 55 C;
Li-ion 3000, 3300, 4150, 4200 mV, 0 to 45 C. A configuration from before has one node-wide `cell_limits`: it is copied to every LFP port the first time it is read, so nothing
changes. The Readings page marks each battery by the limits of its port, and the alerts of the node (`summary.*`) use them for a port that is not LFP (an LFP port keeps the
thresholds of `summary`). The state of charge of the whole system (`armor/solar/<node>/system`) is weighted by the full capacity of each stack; with several stacks and one that does not say
its capacity, no figure is sent.

## Other equipment

| Equipment | Port type | Line | Level |
| --- | --- | --- | --- |
| Modbus inverters and chargers (SMG II, SRNE) | Modbus | 9600 8N1 | RS232 (MAX3232) or RS485 (transceiver) as the model's port says |
| DALY, JBD battery boards | DALY, JBD | 9600 8N1 | 3.3 V TTL UART, or RS485 through a transceiver |
| JK battery boards | JK | 115200 8N1 (hardware ports only) | RS485 or TTL UART of the board |
| Victron VE.Direct | VE.Direct | 19200 8N1 | 5 V or 3.3 V TTL on a JST-PH connector: a 5 V transmit needs a divider or level shifter before the pin |

## The base board, version 1.0: ten RJ45 sockets and eight TTL connectors

One ESP32-S3 (the Wi-Fi N16R8 module, or the Waveshare ESP32-S3-ETH) drives up to **eight batteries and two inverters** through three **74HC4052** multiplexers and five **MAX3232** level converters. The mux profile of the firmware (*Ports of the node -> Base board*) is written for exactly this wiring.

| Group | Multiplexer | MAX3232 | RJ45 sockets | TTL connectors | Ports | Meant for |
| --- | --- | --- | --- | --- | --- | --- |
| A | U6, on UART1 (GPIO 15 TX, 16 RX; select GPIO 17, 18) | U2, U3 | ST1, ST2 / ST3, ST4 | ANT1, ANT2 / ANT3, ANT4 | 1 to 4 | batteries |
| B | U7, on UART2 (GPIO 1 TX, 2 RX; select GPIO 38 and the second select line) | U4, U5 | ST5, ST6 / ST7, ST8 | ANT5, ANT6 / ANT7, ANT8 | 5 to 8 | batteries |
| C | U8, on UART0 (GPIO 40 TX, 41 RX; select GPIO 42, the second select line tied to ground) | U10 | ST9, ST10 | none | 9 and 10 | inverters (RS232) |

**One MAX3232 or two TTL connectors, never both.** Each MAX3232 serves two RJ45 sockets and shares its two lines with two TTL connectors (the 3.3 V ones of an ANT-BMS: pin 1 +3V3, 2 ground, 3 the node's transmit, 4 the node's receive). Mount the MAX3232 with its capacitors and the protection diodes of its two sockets for two **Pylontech** batteries (115200 baud, RS232 console), or leave all of that out and plug two **ANT-BMS** into the connectors (19200 baud, TTL, straight to the multiplexer, so no polarity setting is needed). That gives 0, 2, 4, 6 or 8 Pylontech batteries, the rest being ANT-BMS. The pull-up resistors on the transmit lines (the 100 kohm ones next to each connector pair) stay in every variant: without a converter they are what keeps an idle line high.

What the firmware does with it: the ports of a group take turns on the group's UART, each at its own speed (a Pylontech at 115200, an ANT-BMS at 19200, a Voltronic inverter at 2400 unless the panel says otherwise), so a stack of batteries and an inverter on different groups are read at the same time. A port reads a few seconds at a time; the whole round of four ports in a group takes as long as its slowest batteries.

**Points of this version of the board** (found reading its netlist; none has been tried on a board):

- **GPIO 37 cannot be the second select line of group B.** On both boards GPIO 33 to 37 belong to the octal PSRAM (35, 36 and 37 are on the header, but the chip uses them), so the firmware refuses them as ports' pins and the node would never switch above two ports in that group. The firmware's default is GPIO 46: it is on the header of both boards (GPIO 4 to 7 are the microSD socket of the Ethernet one and do not reach its header), and as a strapping pin that is read low at start it wants a 100 kohm to ground, which the select lines want anyway. The board has to wire that pin, or any other free one on both headers, and the panel then says which.
- **The module's 5 V pin is not connected**, so the board is powered through the module's own USB socket (its 3.3 V regulator feeds everything here, with the eight ANT connectors' supply on top). For an installation without a USB supply, bring the 5 V pin to a connector, with a diode so that a USB cable and the supply do not feed each other.
- **The eight TTL connectors are an open door**: their supply and their two lines go out to cables. A series resistor on each receive line (100 ohm to 1 kohm), a resettable fuse or a ferrite on their 3.3 V and a protection diode array are worth their cost; the RS232 sides already have a bidirectional 15 V diode on each of the two lines.
- **The select lines have no pull resistor**: until the firmware starts they float and the multiplexers point at any channel. Harmless (every transmit line idles high through its pull-up), but a 100 kohm to ground on each select line makes it tidy.
- **Only 100 nF next to each chip**: the five charge pumps and the LEDs make current spikes; a 10 uF electrolytic or ceramic where the module's 3.3 V enters the board is cheap.
- **LEDs 9 and 10 (the inverter ports) go straight on a GPIO each.** The 74HC595's QH' output (pin 9) is *not* a ninth output (it only repeats the eighth stage), and a whole second register for two LEDs is not worth it. Put LED 9 on GPIO 3 and LED 10 on GPIO 45 (the defaults, changeable in the panel), each through its own 470 ohm to the LED and then to ground. Both are on the header of both boards (GPIO 8 is not: it is the ETH board's camera connector). They are strapping pins read only at reset (GPIO 3 chooses the JTAG source, GPIO 45 the flash voltage on chips that do not fix it): an LED behind a resistor to ground does not pull them the wrong way. Leave QH' unconnected.
- The RJ45 wiring to a DB9 RS232 inverter needs its own cable; on the sockets, pin 3 receives (it is the equipment's transmit), pin 6 transmits and pin 8 is ground: check the equipment's pinout before making it.

## Fitting the base board: one pair of ports at a time

Each MAX3232 serves **two** ports. For each pair of ports the board is fitted one of two ways, never both:

- **Full RS232 (Pylontech, inverters):** fit the MAX3232 of the pair with its two RJ45 sockets and their protection diodes.
- **TTL (ANT-BMS):** fit only the two 4-pin ANTx connectors (with their 220 ohm receive resistors) and leave out the MAX3232 and the RJ45 sockets of that pair.

Because the two circuits are never fitted together, nothing else drives the receive line of a port that uses an ANT connector. The choice is made per pair (four pairs: ports 1-2, 3-4, 5-6 and 7-8), not per port; the firmware sets the kind of each port on its own in the panel. The same board layout exists in two versions, of which **one** module is fitted: the Wi-Fi one (powered from its USB-C socket) or the Ethernet one (powered from USB-C or PoE, with Wi-Fi as well); they share the nets on purpose.

## The LEDs of the base board (one per port: eight through a 74HC595, two on their own pins)

The firmware's *mux* profile lights one LED per port through a **74HC595** shift register on three GPIO (the defaults are settings in the panel):

| 74HC595 pin | Name | Goes to |
| --- | --- | --- |
| 16 | VCC | +3V3, with 100 nF to GND next to the chip |
| 8 | GND | GND |
| 14 | SER (data) | GPIO 21 |
| 11 | SRCLK (shift clock) | GPIO 39 |
| 12 | RCLK (latch) | GPIO 47 |
| 13 | OE, active low | GND (outputs always on) |
| 10 | SRCLR, active low | +3V3 (never clears) |
| 9 | QH' (serial out) | nothing (it only repeats LED 8) |
| 15, 1, 2, 3, 4, 5, 6, 7 | QA, QB, QC, QD, QE, QF, QG, QH | LED 1 to LED 8 (port 1 to port 8), each through its own resistor |

Each output drives **one resistor and one LED in series, to ground**: output, then a resistor of about 470 ohm (about 2.8 mA from 3.3 V for an ordinary LED; the register may give about 6 mA per output and 70 mA in all), then the LED's anode; the cathode goes to GND. A high output lights the LED (the firmware sends bit 0 to QA, so QA is port 1 and QH is port 8; QA is pin 15, apart from QB to QH on pins 1 to 7). A resistor is never shared between LEDs. The outputs may flicker for a moment when the board is powered, until the node sends its first byte. Not built, not run on a board.

## What a node reads, and how often

Every 5 to 10 seconds it asks the inverter `QPIGS` and `QMOD`, and less often `QPIWS` (and `QPIRI` once, at start); every 10 to 30 seconds it types `pwr` at the
battery console. It publishes one message per device (see SOLAR_MESSAGES.md), and stays silent about a device that does not answer, so the server can say so.

## The emulated ports and their limit

Seven of the ten ports (and port 12, the board's own RS485) are serial lines made in software (a timer and the pins, no UART of the chip). At 19200 baud a bit lasts 52 microseconds, and with Wi-Fi on, an interrupt can be late by 10 to 50 microseconds; on the Ethernet board the interrupt service of the pins is not kept in the chip's fast memory (the W5500 driver needs the normal one), so while the flash is being written the edges can be delayed. The effect is a frame with an error now and then: the checks of the frame (CRC or checksum) catch it, and the reading is lost, not wrong. A port that matters (a battery bank that must be read every time) should be one of the three hardware ones; the statistics of each port in the panel (frames with errors, answers that did not come) tell how a cable and a port behave. This has not been measured on a board with equipment connected.

## Inverter by USB (`s3-wifi` board only, off by default)

- **Socket:** the **USB & OTG** one (the chip's native USB, GPIO 19 and 20). The inverter plugs straight in, without a hub.
- **Power:** do not count on the board to put 5 V (VBUS) on that socket. Espressif's user guide of the ESP32-S3-DevKitC-1 describes its USB connectors as ways to power the board, not as an output, and copies of that board differ. The inverter's USB side normally needs that 5 V to appear. Use a USB OTG cable or adapter **with its own 5 V input** (a "Y" cable), fed from a USB supply that shares ground through the cable, and keep the board powered through the **USB to serial** socket or its supply. Measure with a multimeter before assuming anything, and never join two 5 V supplies on a socket whose schematic you have not read.
- **Cable:** the inverter usually has a square USB-B socket: OTG adapter with power input (USB-C plug, USB-A socket) and then the inverter's own USB-A to USB-B cable. A USB-C to USB-B cable alone carries no 5 V from a board that does not supply it.
- **Not supported:** inverters or adapters whose USB is a serial chip (CH340, CP210x, FTDI, CDC) instead of HID; the panel shows their VID, PID and class (*Show raw data* of the port).
- **The `s3-eth` board is left out:** it has a single socket, on the native USB, and no second way to flash it.

## A battery on CAN, or on RS485, through the base board's own transceivers (ESP32-S3-WIFI board)

The base board of the next version has the RS485 transceiver (SP3485) and the CAN transceiver (TJA1057) built in, each with its own RJ45 socket; until then they are added by hand to the ESP32-S3-WIFI board. Not tried on a board. Wiring of the TJA1057 (CAN) and the SP3485 (RS485):

| Signal | GPIO |
|---|---|
| RS485 TX (DI), RX (RO), DE with /RE | 9, 10, 11 |
| CAN TXD, RXD, S (silent) | 12, 13, 14 |

* GPIO 9 to 14 are the default pins of the emulated ports 4 to 6: leave those ports off, or move them.
* **Port 12 is the board's own RS485:** one more port place after the USB inverter (port 11), emulated, with fixed pins (RX on GPIO 10, TX on GPIO 9, DE with /RE on GPIO 11) that do not depend on the board profile. It works next to the ten multiplexer ports without taking one of them, and also with the direct profile. It is off by default; its pins cannot be changed (the settings refuse any other); it has no port LED; and being emulated it keeps 19200 baud at most (see *The emulated ports and their limit*), so a protocol that needs more (a JK board at 115200) does not fit it. The RS-485 page offers it in the profile and in its own card. In the direct profile a hardware port (1 to 3) can still be given these pins by hand, with its DE pin set.
* **The `s3-eth` board has no port 12:** GPIO 9 to 14 are the W5500's there, so the settings refuse to switch it on (`not_available`).
* Port 12 has been tried only with the simulator and the host tests; it has not been tried on a board with a battery on the bus.
* **Is the signal reaching the battery? The line test (multimeter).** When the port probe finds not one byte and no framing error on port 12, the *Line test* of the probe (panel, off by default; `"level":"line"` in the request) holds the pair at one level for 15 s and at the opposite for 15 s, twice, sending nothing. At the RJ45 end that goes to the battery (pin 1 = 485A, pin 3 = 485B) a multimeter must read A-B positive (about +1.5 V or more) in the mark phase and negative (about -1.5 V or less) in the break phase. A sign that changes means the node's signal arrives (the fault is protocol); no change means a wiring fault between the SP3485 and the RJ45; the same change with reversed signs means A and B are swapped. See *Port probe* in NODE_FIRMWARE.md. Not measured on a board.
* The maker and the model of the battery on CAN (the CAN profile of the panel) are kept in the settings (`can.maker` up to 32 characters, `can.model` up to 24) and are shown again by the panel; the message to the server carries them only when the battery does not say its own maker on the bus.
* A TJA1057 needs 5 V; its RXD is a 5 V signal unless the part is the /3 version (VIO at 3.3 V): do not wire a 5 V RXD to the chip. An SP485 at 5 V needs a divider on RO; an SP3485 is a 3.3 V part.
* Termination (120 ohm) and a common ground as the battery's manual says.
* **CAN input, listening only (a battery that talks CAN: Pylontech, Dyness, Turbo Energy).** The CAN card of the panel (off by default; `can.enabled`) starts the chip's own CAN controller (TWAI) in listen-only mode (`can.listen_only`, on by default) with the transceiver's S pin held high, and decodes the Pylontech low-voltage frames `0x351`, `0x355`, `0x356`, `0x359`, `0x35A`, `0x35C`, `0x35E`, `0x370` to `0x373` (see PROTOCOLS.md); any other identifier is only shown raw. The node does not transmit: the only frame it can ever send is the keepalive `0x305`, and only with both `can.transmit` on and listen-only off. Host tests with made-up frames only (evidence: simulator).
* **PENDING (hardware and a decision of the owner), CAN board:** the transceiver board that will go on the ESP32-S3 (a TJA1057, or a 3.3 V part such as the SN65HVD230, which needs no level shifting) has not been bought or wired. Until it is tried, the pins above (TXD 12, RXD 13, S 14) are only the suggested wiring: they do not clash with the board's own RS-485 (GPIO 9, 10, 11), but they are the default pins of the emulated ports 4 to 6, so those ports have to stay off or be moved; the pins are settings (`can.tx`, `can.rx`, `can.silent`) and can be changed in the panel without a new image. To do on the bench: the real bitrate of the battery (500 kbit/s is the usual one for the Pylontech layout; some batteries use 250 kbit/s), whether the battery sends by itself or waits for the keepalive `0x305`, whether it acknowledges with the node listen-only (with only the node and the battery on the bus it may have to be turned off), and the 120 ohm termination. A USB-CAN adapter on the same bus (listen-only too) gives the reference capture to compare with what the node decodes.
