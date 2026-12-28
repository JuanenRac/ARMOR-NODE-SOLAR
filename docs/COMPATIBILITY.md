# Compatibility: which inverters and batteries this node reads, and how far each is verified

Generated from [compatibility.json](compatibility.json) by `tools/make_compatibility.py`; edit the table, not this page.

The node reads these devices; the setting commands of the inverters are never built, and writing to a battery's console is a separate capability that is off by default. A row has one of three levels:

- **Bench**: read by this node on a bench: the model, the firmware and the commands that answered are written in the row.
- **Capture**: decoded from a capture made on a real unit of that model (the tests replay it); the node itself has not been connected to one.
- **Protocol**: written from the public description of the protocol and checked against sample replies only; no unit of it has been met.

**Pylontech batteries and a PI30 5 kW inverter have been read by this node on a bench**, but their model, firmware and answering commands are not written in the table yet, so every row below still says pending. At the bench, for each model: connect it, read the model and the firmware it
reports, note which of the commands in the *Reads* column answered, and write the three in the row's `bench` member (`model`, `firmware`, `answers`) with `status` set to `done` and the level set to
`bench`. The test that checks this table refuses a `bench` row that has no numbers, and a pending row that claims the level.

## Inverters

| Model | Port | Reads | Level | Evidence | Bench |
| --- | --- | --- | --- | --- | --- |
| Voltronic / MPP Solar: Axpert, PIP, InfiniSolar and clones (PI30) | RS232, 2400 baud 8N1 | QPIGS, QMOD, QPIWS, QPIRI | Protocol | typical replies written by hand; the CRCs of QPIGS, QPIRI, QMOD and QPIWS | pending |
| Voltronic PI30 with a second PV input | RS232, 2400 baud 8N1 | QPIGS2 (optional, off by default) | Protocol | the sample replies of the mpp-solar project; no inverter with two inputs has been met | pending |
| Voltronic PI30 parallel system | RS232, 2400 baud 8N1 | QPGS0 to QPGS9 (optional, off by default) | Protocol | the sample replies of the mpp-solar project; no parallel system has been met | pending |
| Revo VM III and the inverters esphome-pipsolar marks as REVO | RS232, 2400 baud 8N1 | QPIGS (REVO fields), QMOD | Protocol | the frames and sample replies of the esphome-pipsolar project | pending |
| InfiniSolar V, LV5048, SunGoldPower and clones (PI18) | RS232, 2400 baud 8N1 | GS, MOD, FWS | Protocol | the sample replies of the mpp-solar and esphome-pipsolar projects | pending |
| Voltronic PI41 (LV5048) and PI34 (MPPT charger) | RS232, 2400 baud 8N1 | QPIGS (and QMOD, QPIWS in PI41) | Protocol | status lines written from the documents | pending |
| EASun / ISolar SMG II (Modbus) | RS232, 9600 baud 8N1 | registers 201-234, 100-101, 108-109 | Protocol | the request and reply printed in the document; register frames built from its table | pending |
| SRNE hybrid inverters and MPPT chargers (Modbus) | RS232 or RS485, 9600 baud 8N1 | registers 0x0100 and 0x0210 blocks; on the register table variant (off by default), 0x0100 to 0x0109 | Protocol | frames built from the register tables | pending |
| Victron VE.Direct (chargers and battery monitors) | TTL, 19200 baud 8N1 | the text blocks | Protocol | blocks built from the document | pending |
| Growatt TL3-X, MAX, MIX, SPH and WIT TL3 (Protocol II V1.39) | Modbus RTU, 9600 baud 8N1, address 1 | input registers 0..41 and 91..93 (function 04) | Protocol | the maker's public document; verified with the simulator only | pending |

## Batteries

| Model | Port | Reads | Level | Evidence | Bench |
| --- | --- | --- | --- | --- | --- |
| Pylontech US2000C (four firmware versions) | console RS232, 115200 baud 8N1 | pwr, info, stat, soh, data event | Capture | captures of the console of real units (prompt pylon_debug>); the layouts of pwr and bat are those of the maker's console documentation, they were not in the captures | pending |
| Pylontech US2KBPL (sold as US2000B) | console RS232, 115200 baud 8N1 | pwr, info, stat, soh | Capture | a capture of a real unit | pending |
| Pylontech US3000C | console RS232, 115200 baud 8N1 | pwr, info, stat, soh | Capture | a capture of a real unit | pending |
| Pylontech 24 V unit | console RS232, 115200 baud 8N1 | pwr, info, stat | Capture | a capture of a real unit (its model name was not recorded) | pending |
| Pylontech US2000 (board US2000CV30R07, firmware V1.5) | console RS232, 19200 baud 8N1 (recent units say 115200) | help, pwr, info, stat | Capture | a capture of the console of a real unit, replayed unchanged by the tests | pending |
| Pylontech US2000B, US2000B Plus, US3000, US5000, UP2500, UP5000, Force L1, Force L2 | console RS232, 115200 baud 8N1 | pwr, info, stat | Protocol | the names these firmwares are known under; the columns of pwr are found by the names of the header line, so the layouts of the different firmwares are tolerated | pending |
| Pytes E-Box 48100R | console RS232, 115200 baud 8N1 | pwr | Protocol | its console is a relative of Pylontech's; no unit has been met | pending |
| Pylontech RS485 protocol | RS485, 115200 baud (9600 with DIP 1 on), 8N1 | analogue values (0x42), charge limits (0x92), alarms (0x44), system parameters (0x47), maker (0x51) and serial number (0x93), only on a port set to the RS485 variant | Protocol | the public description of the frame and captures published by others; the meaning of INFO differs between protocol versions | pending |
| ANT-BMS 16ZMB-TB-7-16S-300A and 24AHA-TB-24S-200A (old protocol) | 3.3 V TTL UART, 19200 baud 8N1 | the status frame | Capture | frames captured on real boards | pending |
| ANT-BMS ANT-BLE16ZMUB and ANT-BLE24BHUB (new protocol) | 3.3 V TTL UART, 19200 baud 8N1 | the status frame | Capture | frames captured on real boards | pending |
| ANT-BMS 16S / 24S 100 to 200 A of 2020 (old protocol) | 3.3 V TTL UART, 19200 baud 8N1 | the status frame | Protocol | the old protocol is the same frame as the captured boards; these models were not captured | pending |
| ANT-BMS boards after the ANT-BLE24BHUB, the 32S included (new protocol) | 3.3 V TTL UART, 19200 baud 8N1 | the status frame | Protocol | the new protocol is the same frame as the captured boards; these models were not captured | pending |
| DALY BMS | UART or RS485, 9600 baud 8N1 | 0x90, 0x93-0x96, 0x98 | Protocol | frames built from the document | pending |
| JBD / Jiabaida BMS | UART, 9600 baud 8N1 | 0x03, 0x04 | Protocol | the example frames of the document | pending |
| JK BMS | RS485 or UART, 115200 baud 8N1 | read all data | Protocol | frames built from the document | pending |
| Seplos BMS, protocol 2.0 | RS485 or RS232, 9600 baud 8N1 | telemetry (0x42), address 0 | Protocol | an answer published by another open project; verified with the simulator only | pending |
| PACE BMS over Modbus RTU | RS485, 9600 baud 8N1, address 1 | registers 0..36 (function 03) | Protocol | the maker's public document; verified with the simulator only | pending |
| DALY BMS over Modbus RTU | RS485, 9600 baud 8N1, address 0xD2 | registers 0x00..0x3D (function 03) | Protocol | the maker's protocol sheet; verified with the simulator only | pending |
| JK BMS over Modbus RTU | RS485, 115200 baud 8N1, address 1 | blocks from 0x1200 and 0x128A (function 03) | Protocol | the maker's public document; verified with the simulator only | pending |
| Seplos BMS V3 over Modbus RTU | RS485, 19200 baud 8N1, address 0 | blocks from 0x1000 and 0x1100 (function 04) | Protocol | register maps published by open projects; verified with the simulator only | pending |
