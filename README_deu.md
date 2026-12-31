<!-- =============================================================================
ARMOR-NODE-SOLAR
Copyright (C) JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>
GPL-3.0-or-later - see LICENSE
============================================================================= -->

<p align="center">
  <img src="images/ARMOR_BANNER.svg" alt="ARMOR-NODE-SOLAR-Banner" width="100%">
</p>

# ☀️ ARMOR-NODE-SOLAR

<p align="center">
  <a href="README.md">🇺🇸 English</a> |
  <a href="README_spa.md">🇪🇸 Español</a> |
  <a href="README_fra.md">🇫🇷 Français</a> |
  <a href="README_ita.md">🇮🇹 Italiano</a> |
  🇩🇪 <b>Deutsch</b> |
  <a href="README_zho.md">🇨🇳 简体中文</a> |
  <a href="README_jpn.md">🇯🇵 日本語</a> |
  <a href="README_por.md">🇵🇹 Português</a>
</p>

### Solar-Gateway-Knoten: liest Wechselrichter und Batterien über bis zu zehn serielle Ports (ESP32-S3-Firmware, sein Web-Panel und die Protokollbibliothek)

<p align="center">
  <img src="https://img.shields.io/badge/License-GPL%203.0--or--later-blue.svg" alt="GPL 3.0 oder neuer">
  <img src="https://img.shields.io/badge/Language-C%2B%2B17-00599c.svg" alt="Sprache">
  <img src="https://img.shields.io/badge/Devices-Voltronic%20%C2%B7%20Pylontech-ffb020.svg" alt="Devices">
  <img src="https://img.shields.io/badge/Tests-79%20host%20programs-2ea44f.svg" alt="Tests">
  <img src="https://img.shields.io/badge/Version-0.8.1.8-0f6cbd.svg" alt="Version">
  <img src="https://img.shields.io/badge/Maturity-functional-00E5FF.svg" alt="Reifegrad">
</p>

---

**Ehrlichkeitsprüfung - was heute läuft:** Die Firmware baut im ESP-IDF-5.5.5-Container, ihr Kern (die Einstellungen, der Austausch mit jeder Geräteart, die Arithmetik der emulierten UART, der Bluetooth-Kanal, die Versions- und Signaturprüfungen: 33.000+ Prüfungen in 79 Testprogrammen) wird auf einem Computer mit Ersatzgeräten getestet, die von ihr erzeugten Nachrichten akzeptiert ARMOR-COMMON, und das Panel wurde in einem Browser gegen einen Ersatzknoten geprüft. **Auf einer echten Platine hat er Pylontech-Batterien über seine Anschlüsse und einen 5-kW-PI30-Wechselrichter über RS232 gelesen, WLAN, MQTT und das Web-Panel bedient, lief auf der ESP32-S3-ETH-Platine und wurde über das Netz aktualisiert, und die Batterien sind mit allen Zellen in ARMOR-STUDIO und in der Handy-App zu sehen.** Abgesehen vom Zurücksetzen der Zähler einer Batterie, vom Solarbildschirm aus befohlen, wurde in keine Batterie etwas geschrieben; der Rest ist nicht auf Hardware bestätigt. Die ANT-BMS-Rahmen in den Tests wurden von anderen Personen an ihren eigenen Geräten aufgezeichnet: dieses Projekt hat selbst noch keinen gelesen.

---

## 📋 Auf einen Blick

| | |
|---|---|
| Version | `0.8.1.8` |
| Reifegrad | Funktionsfähig |
| Rolle | Solar-Feldknoten für ESP32-S3: Wechselrichter und Batterien (Familie: Field Nodes, übergeordnet: ARMOR-COMMON) |
| Technik | C++17, ESP-IDF 5.5.5, ESP32-S3 |
| Tests | 79 Host-Programmen und 16 Python-Prüfungen (`ctest`) |
| Geräte | Voltronic- / MPP-Solar-Wechselrichter, Pylontech-Batterien, ANT-BMS; 10 serielle Ports |
| Läuft auf | ESP32-S3-WROOM-1 N16R8 oder Waveshare ESP32-S3-ETH; Host-Tests auf jedem Computer |
| Auf echter Hardware | Lesen von Pylontech-Batterien und eines 5-kW-PI30-Wechselrichters, WLAN, die ESP32-S3-ETH-Platine, MQTT, Web-Panel und ein Update über das Netz. Schreiben in Batterien: nur das Zurücksetzen der Zähler. Nachweisstufe: nur Prüfstand (eine Platine auf dem Tisch des Autors); im Feld nicht belegt |
| Lizenz | GPL-3.0-or-later |

**Springe zu:** [Überblick](#-überblick) · [Architektur](#-architektur) · [Sicherheit](#-sicherheit-und-schutz) · [Schnittstellen](#-schnittstellen) · [Konfiguration](#-konfiguration) · [Schnellstart](#-schnellstart) · [Tests](#-tests) · [Probleme](#-fehlerbehebung) · [Struktur](#-struktur-des-repositorys) · [Verwandte](#-verwandte-projekte)

## 🚦 Projektstatus

Jede Zeile ist ein Teil dieses Repositorys, und die Ampel sagt, wie weit er heute ist. Sie beruht auf dem, was das Repository zeigen kann (Tests, Builds, Läufe), nicht auf dem, was geplant ist.

🟢 Fertig und überprüft · 🟡 Funktioniert, mit bekannten Grenzen · 🟠 Teilweise fertig oder noch nicht überprüft · 🔴 Nicht gemacht oder funktioniert nicht

| Bereich | Stand | Was das hier bedeutet |
|---|---|---|
| Software | 🟢 | Die Firmware wird im ESP-IDF-5.5.5-Container für beide Platinen (WLAN und Ethernet) gebaut. |
| Tests | 🟢 | 33.000+ Prüfungen in 79 Host-Programmen bestehen (`ctest`): die Einstellungen, der Austausch mit jeder Geräteart, die emulierte UART, der Bluetooth-Kanal und die Versionsprüfungen. |
| Protokolle und Daten | 🟡 | Rahmen, Prüfsummen und Messwerte von Voltronic, Pylontech und ANT-BMS werden gegen die dokumentierten Rahmen und aufgezeichneten Beispiele geprüft; auf einer Platine wurden Pylontech-Batterien und ein Wechselrichter gelesen. |
| Oberfläche | 🟡 | Das Web-Panel wurde auf einer Platine benutzt und wird außerdem in einem Browser gegen eine Nachbildung des Knotens erprobt. |
| Hardware | 🟡 | Auf einer Platine erprobt: Lesen von Pylontech-Batterien und eines 5-kW-PI30-Wechselrichters über RS232, WLAN, die ESP32-S3-ETH-Platine, MQTT, Web-Panel, das Erkennen eines stummen Ports und ein Update über das Netz. Der einzige erprobte Schreibzugriff auf eine Batterie ist das Zurücksetzen der Zähler. |
| Sicherheit | 🟠 | Der Einrichtungscode, die Anmeldung mit Begrenzung falscher Passwörter, die Bluetooth-PIN und die signierten Aktualisierungen sind auf dem Host getestet; es gab keine unabhängige Prüfung. |
| Aktualisierungen | 🟡 | Hash- und Ed25519-Signaturprüfung sowie die Rückfalllogik bestehen auf dem Host; auf einer Platine wurde ein Update über das Netz durchgeführt. |
| Schreiben auf Geräte | 🟠 | Das Schreiben auf Pylontech-Batterien ist standardmäßig aus; an einer echten Batterie wurde nur das Zurücksetzen ihrer Zähler erprobt, alles andere nur gegen einen Simulator. |
| Integration | 🟡 | Die Nachrichten des Knotens werden gegen die gemeinsamen Schemas und Konformitätsvektoren von ARMOR-COMMON geprüft. Sein MQTT-Client wird in den Tests gegen einen echten Mosquitto gespielt, und MQTT wurde auf einer Platine erprobt. |
| Dokumentation | 🟢 | Acht Sprachen, die Firmware-Anleitung, die Verdrahtungshinweise und das Änderungsprotokoll sind aktuell. |

## 🎯 Überblick

* **Zwei Platinen, eine Firmware:** ein ESP32-S3-WROOM-1 N16R8 per WLAN (Standard) und die Waveshare ESP32-S3-ETH am Ethernet-Kabel (DHCP oder feste Adresse; ihr eigenes WLAN bleibt, um sie vom Handy aus zu erreichen). Das Image wird beim Bauen gewählt (`tools/build_node.sh generic s3-wifi` oder `generic s3-eth`); Pin-Tabelle, Standard-Pins der Ports und Zugangsweg folgen der Platine, und ein Image gilt nur für seine Platine. Beide bauen und sind am Rechner getestet; die WLAN-Variante lief auf einer Platine, die Ethernet-Variante ist nicht erprobt.
* **Die Firmware des Knotens** (ESP32-S3-WROOM-1 N16R8 per WLAN oder Waveshare ESP32-S3-ETH am Kabel): zehn serielle Ports, drei Hardware-UARTs und sieben emulierte (bis 19200 Baud), jeder unabhängig und jeder liest einen Wechselrichter, eine Batterie oder einen Rohmonitor, sodass ein Knoten nur Wechselrichter, nur Batterien oder eine Mischung lesen kann.
* **Das Web-Panel des Knotens,** auch das der Radarknoten: Einrichtung mit einem Code, der auf der USB-Konsole erscheint, Anmeldung und Benutzer, WLAN (Station und Access Point), Broker, Update per Funk mit Rollback, Protokoll, HTTPS und die Seiten der Ports (mit dem, was jeder hört, für noch nicht dekodierte Protokolle) und der Messwerte, in acht Sprachen.
* **Messwertseite des Panels:** das gesamte System addiert, ein Abschnitt je Port und eine Karte je Batterie mit ihren 15 oder 16 Zellen als nach Spannung eingefärbte Balken, Ladezustand, Strom, Temperaturen, Zustand und ein sanftes Blinken bei einem Alarm. Die Messwerte werden Port für Port abgefragt, und die Daten der Ports liegen im externen Speicher, damit vier Batteriestapel den internen Speicher frei lassen (nur auf dem Host geprüft).
* **Voltronic- / MPP-Solar-Wechselrichter** (Axpert, PIP, InfiniSolar und Klone), RS232 mit 2400 Baud: die Rahmen und ihre CRC sowie die Messwerte `QPIGS` (Netz, Ausgang, Batterie, PV, Statusbits), `QMOD` (Modus), `QPIWS` (Warnungen und Störungen mit Namen) und `QPIRI` (Nennwerte). Nur lesende Befehle lassen sich bauen: eine Einstellung ändert, wie das Haus versorgt wird. Drei Dialekte, am Port gewählt oder von ihm gefunden (*auto*): PI30, REVO (ein anderes `QPIGS`, Antworten mit Prüfsumme) und PI18 (`^P005GS`: InfiniSolar V, LV5048, SunGoldPower), nur lesend.
* **Weitere Protokolle, ein Katalog:** Modbus-Wechselrichter und -Laderegler (EASun SMG II, SRNE), DALY-, JBD- und JK-Batterieplatinen, Victron VE.Direct und die Varianten PI41 und PI34 der Voltronic-Familie, jedes mit eigenem Porttyp ([Protokolle](docs/PROTOCOLS.md)). Nach den öffentlichen Dokumenten geschrieben und nur auf einem Rechner erprobt. Ein Wechselrichter, der Modus oder Warnungen nie beantwortet, wird trotzdem gelesen, und die Rohansicht eines Ports zeigt das Gesendete und den letzten Fehler. Ein Modbus-Port kann auch einen Laderegler aus einer Registertabelle lesen („SRNE MPPT (register table)“, standardmäßig aus; nicht an einem Regler erprobt).
* **Batterien über Modbus RTU, Seplos und Growatt:** PACE-, DALY-, JK- und Seplos-V3-Batterien (nur Funktionen 03 und 04, Register aus öffentlichen Dokumenten), Seplos-2.0-Telemetrie und Growatt-Wechselrichter (Eingangsregister). Der Knoten liest sie nur; keines dieser Geräte wurde angeschlossen (nur Simulator).
* **Einen stummen Port sondieren:** eine im Panel gestartete Diagnose, die Geschwindigkeiten, Formate und Polaritäten nur mit lesenden Anfragen durchgeht (nie ein schreibender Befehl), jedes gesendete und empfangene Byte festhält und Echo, Antwort und Stille unterscheidet. Das Erkennen eines stummen Ports wurde auf einer Platine erprobt.
* **Dyness B4850 / Turbo Energy im Growatt-Modus (nur Lesen):** Eine Batterie mit den DIP-Schaltern im Modus "Growatt SPF over RS485" ignoriert jede Pylontech-Frage; der Knoten hat dafür einen eigenen Treiber, `growatt-bms` (eine Variante des Pylontech-Ports: 9600 Baud 8N1, Adressen 1 bis 16, nur Modbus-RTU-Funktion `0x03`; die Funktion `0x10` wird nie gebaut). Er liest die Register `0x0010` bis `0x001F` und, wenn die Batterie sie beantwortet, `0x0020` bis `0x002F`: Ladezustand, Spannung, Strom, Temperatur, Lade- und Entladegrenzen, Kapazität, Zyklen, Gesundheitszustand, Status, Fehler-, Warn- und erweitertes Fehlerwort mit Namen und die Zellextrema, die in derselben Batterienachricht wie bei den anderen Pylontech-Batterien an Server, Studio und Bildschirm gehen. Das Panel bietet ihn als "Dyness B4850 / Turbo Energy (RS485, Growatt-Modus)" in der Markenliste und im RS-485-Profil an (Adresse 1, 9600 Baud), und die Port-Sonde stellt auch die Fragen des Growatt-BMS (Slaves 0 bis 16, bei 9600 und 19200 Baud). Die Einheit des maximalen Ladestroms, das Vorzeichen des Stroms und die Bits des Gesundheitszustands sind Lesarten des öffentlichen Dokuments, das sie nicht klärt. Nur mit dem Simulator erprobt, nicht an einer Batterie: Der Test an einer echten Batterie steht noch am Prüfstand aus.
* **Totale Stille sagt zuerst: A und B vertauschen:** Kommt in keiner Kombination auch nur ein Byte zurück (und kein Rahmenfehler), kann die Sonde eine RS-485-Leitung mit vertauschten A und B nicht von einer toten unterscheiden; ihr Urteil ("Das ist Verkabelung, kein Protokoll") listet die Prüfungen deshalb in dieser Reihenfolge: A und B vertauschen (die häufigste Ursache), die RJ45-Pins der Batterie (Pylontech und Dyness: Pin 1 = 485A, Pin 2 = GND, Pin 3 = 485B, wie im Handbuch des Herstellers), die DIP-Schalter der Adresse, dass das Kabel am RS-485-Port der Batterie steckt (nicht an CAN oder am Link-Port), zuerst nur eine Batterie und ein Neustart der Batterie nach jeder Änderung. Derselbe Text steht im Sondenprotokoll der Firmware, im Panel (acht Sprachen) und in [docs/NODE_FIRMWARE.md](docs/NODE_FIRMWARE.md); kein Protokoll ändert sich. Am Rechner getestet, nicht auf einer Platine.
* **Ein unlesbarer Port sagt, warum:** Die Seite *Anschlüsse* zeigt, ob nur Nullen ankommen, die eigene Anfrage des Knotens zurückkommt, die Bytes unlesbar sind (Geschwindigkeit, Pegel oder Polarität), ein anderes Gerät lesbaren Text schreibt oder nie ein ganzer Rahmen ankommt, mit Geschwindigkeit, Pins, Polarität, Anzahl und letzten Bytes; die Konsole einer Pylontech-Slave-Batterie wird als solche benannt, und ein Modul, das sein Datenblatt nicht beantwortet, ist auf der Seite *Messwerte* markiert. Am Computer getestet, nicht auf einer Platine.
* **Eine Web-Anfrage, die nicht endet, wird gemeldet:** nach 20 Sekunden an derselben Anfrage nennt das Protokoll sie samt dem internen Speicher in diesem Moment, und der Zustandsbericht bringt dies zum Server, obwohl das Panel nicht antwortet; eine Anfrage ab 5 Sekunden ist eine Warnung. Am Computer getestet, nicht auf einer Platine.
* **Batteriegrenzen und Systemladung:** die Grenzen für Zellspannung, Zellenspreizung und Temperatur sind Einstellungen des Knotens (Vorgaben 2,80 / 3,00 / 3,55 / 3,65 V, 50 / 100 mV, 0 / 50 °C), und der Ladezustand des Gesamtsystems wird nach Kapazität gewichtet, ohne Zahl, wenn ein Stapel seine nicht nennt.
* **Pylontech-Batterien** (US2000, US3000, US5000): die `pwr`-Tabelle der Konsole (Spannung, Strom, Temperaturen und Ladezustand jedes Moduls), `bat <n>` (Spannung und Temperatur jeder Zelle) und `info <n>` (Modell, Rest- und Gesamtkapazität, Zyklen), zusammengefasst als ein Stapel mit Gesamtkapazität und -energie, und der RS485-Rahmen mit seinen zwei Prüfungen. Die Formate sind aus dem Gedächtnis der öffentlichen Konsole geschrieben und können sich je nach Firmware unterscheiden. Die Spalten werden über die Namen der Kopfzeile gefunden (auch das Format der US5000 V2.3 mit Id-Spalten, MosTempr und SysAlarm.St), die Restladung und das Balancing kommen aus `bat`, Modell, Nennkapazität und Zyklen aus `info` und `stat`, die einmal abgefragt und eine halbe Stunde behalten werden. Steht der Port auf „RS485 frames“ (standardmäßig aus), werden die Analogwerte des ganzen Stapels und die Ladegrenzen des Masters über RS485 gelesen, nur lesend; nicht an Batterie oder Platine erprobt.
* **Was ein Pylontech-Modul über sich sagt:** sein Modell und die Versionen von Platine und Software, seine Zellen und der zulässige Strom, die Zähler seines Lebens (`stat`), der Zustand jeder Zelle (`soh`, die auffällige markiert) und der neueste Eintrag seines Ereignisprotokolls, mit den Schutznamen genau so, wie die Konsole sie ausgibt. Die Konsole liest nur, und ein Administrator kann herunterladen, was ein Anschluss gehört hat, als Textdatei.
* **Die Nachrichten des Knotens** (`armor/solar/<Knoten>/<Gerät>/state`, eine je Wechselrichter oder Batteriestapel), in ARMOR-COMMON mit Schemas und Konformitätsvektoren definiert; was die Ports erzeugen, wird dagegen geprüft.
* **ANT-BMS-Batterien** (die schwarzen Platinen selbstgebauter Akkus, 7S bis 32S), 3,3-V-UART mit 19200 Baud: beide Protokolle seiner Firmware (der Knoten fragt im einen und dann im anderen und bleibt bei dem, das antwortet), mit Zellen, Temperaturen, Ladezustand, Strom, Kapazitäten sowie den Zuständen der MOSFETs und des Balancers, geprüft an Frames, die an vier echten Modellen aufgezeichnet wurden. Nur Lesen: seine Schreibbefehle können eine Batterie unter Last trennen. Eine Schaltfläche auf der Port-Seite liest außerdem Modell, Version und 56 Schutz- und Balancing-Einstellungen des BMS (neueres Protokoll), nur lesend.
* **Konfiguration vom Handy über Bluetooth,** derselbe Kanal wie beim Radarknoten: Die ARMOR-App findet den Knoten als `ARMOR-XXXXXX` und stellt Name, WLAN, Adresse, Broker und Bluetooth-Modus mit den Benutzern und dem Einrichtungscode des Panels ein ([das Protokoll](docs/BLE_PROVISIONING.md)). Er lauscht nur, solange der Knoten keinen Benutzer hat, sofern nichts anderes eingestellt ist. Der Funkteil lief noch nie auf einer Platine.
* **Die Basisplatine mit Multiplexern (das *mux*-Profil):** drei Hardware-UARTs, je eines hinter einem 74HC4052, bedienen bis zu acht Ports in Gruppen zu 4, 2 und 2, die sich auf ihrer Leitung abwechseln, jeder Port mit eigener Geschwindigkeit und Polarität, und eine LED pro Port über ein 74HC595; die Zellen eines hohen Pylontech-Stapels lassen sich im Wechsel lesen. Für einen Wechselrichter im Standarddialekt sind der **zweite PV-Eingang** (`QPIGS2`) und die **Einheiten eines Parallelsystems** (`QPGS`) optionale Messungen. Nichts davon lief bisher auf einer Platine.
* **Signierte Over-the-Air-Updates:** der Knoten installiert von GitHub nur ein Abbild, dessen SHA-256 stimmt und das eine gültige Ed25519-Signatur des Betreuers trägt (der öffentliche Schlüssel steckt in der Firmware, der private verlässt den Betreuer nie); eine von einem Administrator im Panel von Hand hochgeladene Datei wird weiterhin akzeptiert. Seiten und Meldungen des Panels sind in acht Sprachen.
* **Bluetooth-Kopplung mit PIN:** die sechsstellige PIN wird aus dem Einrichtungscode abgeleitet, auf der USB-Konsole ausgegeben und einem Administrator im Panel angezeigt; das Telefon muss sie eingeben, bevor es die Einstellungen des Knotens schreiben darf.
* **Noch nicht:** die Bluetooth-Verbindung des ANT-BMS (der Knoten nutzt das Kabel, das stabilere von beiden) und Schreibzugriffe auf eine echte Batterie außer dem Zurücksetzen der Zähler.
* **Nur das Haus darf das Panel nutzen:** Das Panel antwortet standardmäßig dem privaten Netz (oder den Netzen, die der Besitzer nennt, etwa einem VPN), lehnt eine Liste ab, die den Speichernden aussperren würde, zählt falsche Passwörter je Person und je Adresse und funktioniert hinter dem Proxy des Servers, sodass man es von außerhalb des Hauses erreicht, ohne den Knoten zu veröffentlichen.
* **Unbekannt ist nicht keine:** ein REVO-Wechselrichter hat keine Warnungsabfrage, deshalb trägt seine Nachricht `warnings_known: false` und Studio zeigt die Warnungen als unbekannt statt als "keine".
* **Optionale verschlüsselte Verbindung zum Broker (TLS):** standardmäßig aus, der Knoten spricht also wie bisher unverschlüsseltes MQTT. Ein Schalter und ein Feld für das Zertifikat der eigenen Zertifizierungsstelle der Anlage (PEM, höchstens 2 KB) auf der Broker-Seite sorgen dafür, dass er sich mit `mqtts://` verbindet, nur dieser Stelle vertraut und prüft, ob das Zertifikat des Brokers für die erreichte Adresse ausgestellt wurde; alles, was nicht genau ein PEM-Zertifikat ist, wird abgelehnt. Durch Host-Tests abgedeckt; der Handshake wurde auf einer Platine noch nicht ausgeführt.
* **Zustandsbericht:** etwa einmal pro Minute veröffentlicht der Knoten, wie lange er läuft und warum er zuletzt neu gestartet ist, seinen freien Speicher, seine Verbindung und sein WLAN-Signal, wie oft er sich mit dem Broker verbunden hat und den letzten protokollierten Fehler (`armor/health/<Knoten>`, der Vertrag `node_health` von ARMOR-COMMON). Der Code, der ihn erzeugt, wird von allen Knoten geteilt und auf einem Computer getestet; auf einer Platine ist er noch nicht gelaufen.
* **Schreiben auf Pylontech-Batterien (standardmäßig aus):** nur typisierte Operationen - Uhr, Zähler und Protokolle, Neustart, Kapazität, das Zurücksetzen des Ladezustands, Grenzwerte und Schutzfunktionen, Ausgänge, Seriennummer, externer Speicher und eine Expertenkonsole mit Sperrliste - in zwei Schritten (vorbereiten, dann mit einem Einmal-Token ausführen), die Batterie wird davor und danach gelesen, das Service-Passwort liegt nur im Knoten, und die Tests laufen gegen eine simulierte Konsole. An einer echten Batterie nicht erprobt: siehe den [Prüfstandsplan](docs/BATTERY_BENCH_TEST_PLAN.md).
* **Steuerung vom Server aus:** Studio kann den Knoten sauber neu starten, bis zu einer Stunde pausieren (er läuft von selbst weiter), seine Arbeit in den Standby setzen (ohne Ende, über Neustarts hinweg gespeichert, der Knoten bleibt verbunden und antwortet weiter), ihn sich zeigen lassen, einen Diagnose-Schnappschuss anfordern und ihn als in Wartung markieren (`armor/control/<Knoten>/...`, der Vertrag `node_control` von ARMOR-COMMON). Jeder Befehl besteht aus zwei Schritten mit einem Einmal-Token, das zu dieser Operation gehört; nur der Server darf sie am Broker schreiben, und es gibt kein Zurücksetzen auf Werkseinstellungen, kein Löschen und keinen Tiefschlaf. Solange der Knoten pausiert oder im Standby ist, beschreibt er keine Batterie (eine laufende Operation lässt sich noch abbrechen) und liest weiter Wechselrichter und Batterien. Der Code wird von allen Knoten geteilt und auf einem Rechner getestet; auf einer Platine ist er noch nicht gelaufen.
* **Absurde Werte werden benannt, nicht versteckt:** Sendet ein Wechselrichter eine unmögliche Zahl, hält der Knoten sie am Grenzwert des Vertrags fest und nennt sie in `clamped`, sodass der Server sie als nicht echt anzeigt; und der Rohdaten-Dump eines Ports wird nur erzeugt, solange das Panel ihn ansieht.
* **Diagnose ohne Kabel:** Nach einem unsauberen Start (Absturz, Watchdog, Spannungseinbruch, fehlgeschlagene Speicherreservierung) nennt der Gesundheitsbericht zehn Minuten lang den Grund; ein Absturz hinterlässt sein Core-Dump, das man im Panel ansehen, herunterladen oder löschen kann; die gespeicherten Einstellungen werden vor jeder Firmware-Installation kopiert und wiederhergestellt, falls ein Update sie beschädigt; und ein Administrator kann den Knoten über den Server mit einem Einmal-Token nach einem Diagnosepaket oder seinem Protokoll fragen.
* **Optionales Versiegeln gespeicherter Geheimnisse:** standardmäßig aus (`security.seal_secrets` oder `nodes.nvs_encryption` des Servers). Eingeschaltet werden die Passwörter, Token, Schlüssel, PINs und Passwort-Hashes, die der Knoten speichert, mit ChaCha20-Poly1305 versiegelt, alles andere bleibt lesbar; Ein- und Ausschalten schreibt sie ohne Verlust um, auch wenn der Knoten mittendrin stehen bleibt. Es wird kein eFuse gebrannt und der Flash nicht verschlüsselt: Der Schlüssel liegt in einer Partition desselben Chips und schützt daher **nicht** vor jemandem, der die Platine hat; ein Knoten, der vor dieser Partition installiert wurde, behält seine Geheimnisse unverändert, bis er mit der neuen Partitionstabelle geflasht wird.

## 🧩 Rolle in A.R.M.O.R.

ARMOR-NODE-SOLAR ist das Gateway zwischen den Solargeräten des Hauses und der Familie. Es liest Wechselrichter und Batterien über bis zu zehn serielle Ports und veröffentlicht, was es liest, für [ARMOR-SERVER](https://github.com/JuanenRac/ARMOR-SERVER), der Verlauf, Summen und Alarme führt; die Menüs *Wechselrichter* und *Batterien* von [ARMOR-STUDIO](https://github.com/JuanenRac/ARMOR-STUDIO) und der Solar-Bildschirm von [ARMOR-ANDROID-CONTROL](https://github.com/JuanenRac/ARMOR-ANDROID-CONTROL) zeigen es. Es liest nur: Es schreibt nie eine Einstellung in ein Gerät.

| Name | Wie | Wozu |
|---|---|---|
| ARMOR-SERVER | MQTT `armor/solar/<node>/<device>/state` | Empfängt eine Nachricht je Wechselrichter oder Batteriestapel; ordnet die Wartung einer Batterie an |
| ARMOR-STUDIO | Menüs, Link zum Panel | Zeigt Wechselrichter und Batterien und öffnet das Panel des Knotens |
| ARMOR-ANDROID-CONTROL | Bluetooth | Richtet den Knoten vor Ort ein und zeigt die Energie-Bildschirme |
| ARMOR-COMMON | Solar-Vertrag | Die Nachrichten werden gegen seine Schemas geprüft; die gemeinsame Firmware stammt daraus |

## 🏛️ Architektur

<p align="center">
  <img src="images/architecture.svg" alt="Architektur von ARMOR-NODE-SOLAR: wer es aufruft, was es enthält und wovon es abhängt" width="100%">
</p>

## 🖼️ Screenshots

Aufgenommen auf einem Prüfstand mit erfundenen Beispieldaten und ohne eine echte Anlage dahinter.

<p align="center">
  <img src="images/screenshots/overview.png" alt="Übersicht" width="100%">
</p>

<p align="center"><em>Übersicht: der Zustand des Knotens auf einen Blick - Netzwerk, Broker, Firmware und was er meldet.</em></p>

<p align="center">
  <img src="images/screenshots/ports.png" alt="Anschlüsse" width="100%">
</p>

<p align="center"><em>Anschlüsse: die seriellen Anschlüsse des Knotens und das Gerät an jedem.</em></p>

<p align="center">
  <img src="images/screenshots/readings.png" alt="Messwerte" width="100%">
</p>

<p align="center"><em>Messwerte: das gesamte System, der Wechselrichter und jede Batterie mit ihren Zellen.</em></p>

<p align="center">
  <img src="images/screenshots/network.png" alt="Netzwerk" width="100%">
</p>

<p align="center"><em>Netzwerk: Ethernet- oder WLAN-Adressierung des Knotens, im eigenen Web-Panel eingestellt.</em></p>

## 🔒 Sicherheit und Schutz

| Bedrohung | Abwehr |
|---|---|
| Passwörter im Klartext oder einkompiliert | PBKDF2-HMAC-SHA256 mit 10 000 Runden; kein Passwort in der Firmware (ein Knoten ohne Benutzer geht in die Einrichtung); höchstens 4 Benutzer (Admin oder Betrachter) und 8 bis 64 Zeichen; höchstens 6 Sitzungen, 30 Minuten Leerlauf |
| Einen frisch geflashten Knoten übernehmen | Die Einrichtung braucht einen Startcode: den des Builds (`CONFIG_ARMOR_SETUP_CODE`) oder einen zufälligen im Flash, der auf der USB-Konsole erscheint; mit Flottengeheimnis ist er `HMAC-SHA256(Geheimnis, MAC)`; er ist auch der Schlüssel des Einrichtungs-WLANs (WPA2, nie überbrückt) |
| Das Panel aus dem Internet erreicht | Es antwortet standardmäßig den privaten Netzen eines Hauses (10/8, 172.16/12, 192.168/16, 169.254/16, 127/8 und 100.64/10, wo manche VPNs liegen); die Einstellung `web.admin_sources` listet weitere IPv4-Adressen und Netze (8 Einträge, 120 Zeichen); alles außerhalb wird abgewiesen außer der öffentlichen Identität `GET /api/v1/session`; eine Liste, die den Speichernden aussperren würde, wird abgelehnt |
| Das Panel im Klartext über HTTP | HTTPS auf 443 mit einem vom Knoten selbst erzeugten Zertifikat (selbstsigniert, im Flash, SHA-256-Fingerabdruck zum Vergleichen sichtbar); das Panel kann http, https oder beides sein; das Sitzungscookie ist immer HttpOnly und SameSite=Strict (und Secure über TLS) |
| Eine gefälschte Firmware von GitHub | Ein Image wird nur mit passendem SHA-256 und gültiger Ed25519-Signatur mit dem Schlüssel des Maintainers installiert (`no_checksum`, `no_signature`, `bad_signature`, `checksum_mismatch`, `wrong_firmware`, `not_newer`, `version_mismatch` lehnen es ab); ein manueller Upload durch einen Administrator wird nicht geprüft: eine ausdrückliche Grenze |
| Kapern der Bluetooth-Einrichtung | Eine 6-stellige PIN, abgeleitet vom Einrichtungscode, auf der USB-Konsole und für einen Administrator sichtbar; das Telefon muss sie vor dem Schreiben von Einstellungen eingeben; das Einrichtungsfenster dauert `CONFIG_ARMOR_BLE_SETUP_MINUTES` (standardmäßig 10, 1 bis 120) |
| Ein ferner Befehl, der Schaden anrichtet | Zwei Schritte mit einem Einmal-Token, das an diese Operation gebunden ist; nur der Server darf diese Topics im Broker schreiben; eine Pause dauert höchstens eine Stunde; es gibt weder Werksreset noch Löschen noch Tiefschlaf per Fernbefehl |
| Gespeicherte Geheimnisse, gelesen von jemandem mit der Platine | On a new node (standardmäßig aus, Schalter `security.seal_secrets` oder `nodes.nvs_encryption` des Servers): ChaCha20-Poly1305 für Passwörter, Token, Schlüssel, PINs und Hashes. Es verschlüsselt nicht den Flash und brennt kein eFuse: Der Schlüssel liegt in einer Partition desselben Chips und schützt daher nicht vor dem, der die Platine hat |
| Die Broker-Verbindung im Klartext | Optionales TLS (`mqtts://`) mit der eigenen Zertifizierungsstelle des Besitzers (PEM bis 2 KB) und Namensprüfung; standardmäßig aus. Der Handshake lief nur in Host-Tests, nicht auf einer Platine |
| Eine Batterie, die versehentlich oder von einem Angreifer beschrieben wird | Drei Riegel: die Knoteneinstellung `battery.write_enabled` (Administratoren) mit dem Servicepasswort der Batterie, `ARMOR_BATTERY_WRITE=1` des Servers und die Zugriffsliste des Brokers für `armor/solar/<Knoten>/maintenance/command` und `.../result` |
| Ein wiederholter oder gestohlener Schreibbefehl | Zwei Schritte (Scharfmachen, dann Ausführen mit einem Einmal-Token), ein Scharfmachfenster von 120 s, 30 s Abkühlzeit zwischen Schreibzugriffen auf einen Port, 3 Fehler in 10 Minuten sperren ihn für 5; die Seriennummer der Batterie wird erneut eingetippt, die Batterie muss im Leerlauf und ohne kritischen Alarm sein, und ein Firmware-Image wird 30 Minuten behalten und geprüft |
| Schreiben auf einen Wechselrichter oder ein ANT-BMS | Die Schreibbefehle eines Wechselrichters (eine Einstellung ändert, wie das Haus versorgt wird) und eines ANT-BMS (es kann eine Batterie unter Last trennen) lassen sich nicht einmal bauen |
| Absurde Zahlen als echt angezeigt | Ein unmöglicher Wert wird an der Grenze des Vertrags gehalten und in `clamped` benannt, damit der Server ihn als nicht echt zeigt; ein REVO-Wechselrichter hat keine Warnungsabfrage, daher sagt seine Nachricht `warnings_known: false`, statt keine Warnungen zu behaupten |

Ein 5-kW-PI30-Wechselrichter und Pylontech-Batterien wurden auf einer Platine gelesen, die anderen Wechselrichter-Dialekte nicht; die Formate sind aus öffentlichen Dokumenten und aus dem Gedächtnis geschrieben, und die ANT-BMS-Frames der Tests wurden von anderen aufgezeichnet. Lies [docs/BATTERY_MAINTENANCE.md](docs/BATTERY_MAINTENANCE.md) und [SECURITY.md](SECURITY.md).

## 🔌 Schnittstellen

| Teil | Was sie festlegt |
|---|---|
| MQTT | `armor/solar/<Knoten>/<Gerät>/state` (eine Nachricht je Wechselrichter oder Batteriestapel, Art `inverter` oder `battery` des ARMOR-COMMON-Vertrags), `armor/solar/<Knoten>/maintenance/{command,result}`, `armor/health/<Knoten>` (Last Will), `armor/control/<id>/{command,result,maintenance}` und `armor/control/all/command` |
| Ports | 10 serielle Ports (3 Hardware-UARTs und 7 emulierte, emuliert bis 19200 Baud); je Port ein Typ: `voltronic` (2400 Baud, alle 5 s), `pylontech` (115200, alle 10 s), `ant` (19200, alle 5 s) oder `raw` (9600, nur hören, veröffentlicht nichts); Wechselrichter-Dialekte `auto`, `pi30`, `revo`, `pi18`; das Mux-Profil hat 3 Portgruppen |
| Abfragen | Voltronic: `QPIGS`, `QMOD`, `QPIWS`, `QPIRI` (und `QPIGS2`, `QPGS` bei einem Standard-Wechselrichter mit dem Mux); Pylontech-Konsole: `pwr`, `bat <n>`, `info <n>`, `stat`, `soh`, Ereignisprotokoll, bis zu 16 Module zellenweise abgefragt |
| Panel | Die Familien-Routen (`tests/check_routes.py` prüft, dass jede vom Panel aufgerufene Route existiert) plus die Seiten für Ports und Messwerte; 52 Fehlercodes mit Text in acht Sprachen (891 Zeilen in `panel/text.js`); die Menüs von Studio stehen in [docs/STUDIO_MENUS.md](docs/STUDIO_MENUS.md) |

**Wie weit jedes Protokoll nachgewiesen ist** (die Protokolltabelle von ARMOR-COMMON; nur die erste Stufe gilt als an einem echten Gerät gelesen):

| Nachweis | Protokolle |
|---|---|
| Von diesem Projekt an einem echten Gerät gelesen | `pylontech-console` |
| Dekodiert eine von anderen veröffentlichte Aufzeichnung eines echten Geräts; dieses Projekt hat es nicht angeschlossen | `pylontech-rs485`, `ant-bms`, `seplos-rs485` |
| Nach öffentlichen Unterlagen geschrieben, nur mit Testdaten erprobt | `pi30`, `pi00`, `pi17`, `pi30-revo`, `pi18`, `pi41`, `pi34`, `modbus-smg2`, `modbus-srne-hybrid`, `modbus-srne-mppt`, `modbus-srne-mppt-table`, `vedirect-mppt`, `vedirect-inverter`, `vedirect-monitor`, `vedirect-monitor-hex`, `pylontech-rs485-system`, `daly-uart`, `jbd`, `jk-rs485`, `modbus-growatt`, `growatt-bms`, `pace-rs485` , `pace-modbus`, `daly-modbus`, `jk-modbus`, `seplos-v3` |

## ⚙️ Konfiguration

| Variable | Standard | Was sie festlegt |
|---|---|---|
| `enabled`, `kind`, `name`, `baud`, `rx`, `tx`, `de`, `poll_s`, `modules`, `dialect` | - | Die Einstellungen jedes Ports: ein oder aus, der Typ, der Gerätename im Topic, die Geschwindigkeit (0 = die des Typs), die Pins (und der DE/RE-Pin eines RS485), die Abfrageperiode (0 = die des Typs), die Modulzahl und der Wechselrichter-Dialekt; höchstens 3 Ersatznetze und 2 Ersatz-Broker |
| `battery.write_enabled` | off | Der Riegel des Knotens für das Schreiben auf eine Pylontech-Batterie (Administratoren, mit dem Servicepasswort der Batterie, das den Knoten nie verlässt) |
| `CONFIG_ARMOR_BOARD_S3_WIFI` / `_S3_ETH` | wifi | Die Platine: ESP32-S3-WROOM-1 N16R8 per WLAN (Standard) oder die Waveshare ESP32-S3-ETH |
| `CONFIG_ARMOR_NODE_ID`, `_SETUP_CODE`, `_FLEET_SECRET`, `_MQTT_*`, `_HEARTBEAT_S`, `_BLE_SETUP_MINUTES`, `_BOOT_FACTORY_RESET` | - | Die Einstellungen, die alle Knoten teilen: der Name (leer ergibt `armor-` und die letzten Bytes der MAC), der Einrichtungscode (leer: zufällig), das Flottengeheimnis (16+ Zeichen, nie im Repository), die ersten Broker-Einstellungen, der Herzschlag (2 bis 300 s), die Minuten der Bluetooth-Einrichtung (1 bis 120) und der Reset mit BOOT (8 s in den ersten 30 s) |
| `system.login_limit_per_minute` | 30 (0-120) | Falsche Passwörter pro Minute, bevor das Panel die Anmeldung für alle sperrt (0 = kein globales Limit); in Studio (eine Schaltfläche an jedem Knoten) oder mit `POST /api/v1/admin/nodes/settings` lesen und ändern, wobei die Panel-Anmeldung einmal benutzt und nie gespeichert wird |
| `system.gateway_rescue` | on | Bei fester Adresse ohne Antwort im Netz nach `system.gateway_rescue_after_s` Sekunden (300, 120 bis 3600) das Rettungs-WLAN öffnen, damit die Adresse korrigiert werden kann; es schließt sich, sobald das Gateway wieder antwortet |
| `security.ota_check_board` | on | Eine hochgeladene Firmware für die andere Platine (WLAN oder Ethernet) abweisen; das Image trägt ein Kennzeichen seiner Platine, das der Knoten beim Empfang liest |
| `security.ota_require_board_mark` | on | Auch ein Image ohne Platinenkennzeichen (eine ältere Firmware) abweisen; zum Zurückgehen auf eine Version aus der Zeit vor den Kennzeichen ausschalten |

## 🚀 Schnellstart

**Voraussetzungen:** ein C++17-Compiler für die Host-Tests; der ESP-IDF-5.5.5-Container zum Bauen des Images; ein ESP32-S3-WROOM-1 N16R8 oder ein Waveshare ESP32-S3-ETH.

```bash
cmake -S tests -B build/host && cmake --build build/host && ctest --test-dir build/host   # host tests, -Werror
build/host/emit_poller_samples | python tests/check_samples.py   # what the ports make is accepted by ARMOR-COMMON
tools/build_node.sh generic                       # the image for the N16R8 board in the ESP-IDF container: dist/generic-s3-wifi.bin
tools/build_node.sh generic s3-eth               # the same firmware for the Waveshare ESP32-S3-ETH (Ethernet): dist/generic-s3-eth.bin
node tools/panel_mock.mjs --user admin:adminpass123   # the panel without a board
```

Siehe die [Firmware-Anleitung](docs/NODE_FIRMWARE.md) (die Platine, die Ports, der erste Start und die Prüfliste am Prüfstand) und die [Verdrahtungshinweise](docs/NODE_HARDWARE.md).

## 🧪 Tests

```bash
cmake -S tests -B build/host && cmake --build build/host && ctest --test-dir build/host
python -I tools/armor_ci_validate.py
```

79 Host-Testprogramme und 16 Python-Prüfungen laufen unter `ctest`, mit `-Werror` gebaut.

Python-Prüfungen: die Panel-Texte in acht Sprachen, die Tasks, die Speicherpfade, die Bluetooth-Sitzung unter ihrer Sperre und die vom Panel aufgerufenen Routen (und in manchen Knoten die HTTP-Codes oder die Glyphen der Schriften)

Die Host-Tests brauchen einen beliebigen C++17-Compiler (Linux, WSL, MSYS2); das Web-Panel wird außerdem in einem echten Browser gegen einen Ersatzknoten geprüft (`tools/panel_mock.mjs`, `tools/panel_browser_test.mjs`).

`test_clock` gibt nur `ok` aus und hat keinen Zähler; jedes andere Programm meldet seine Prüfungen. Die echten Frames der Tests liegen in `tests/pylontech_real.hpp`, `pylontech_us2000_real.hpp`, `pylontech_logs_real.hpp`, `ant_frames.hpp` und `battery_bench.hpp`.

## 🏗️ Build und Veröffentlichung

`tools/build_node.sh` baut das Image im ESP-IDF-5.5.5-Container, und die Version trägt das Image, sein SHA-256 und seine Ed25519-Signatur, je eines pro Platine; das Image wird beim ersten Mal per USB-C geschrieben und danach vom Panel aktualisiert.

## 🩺 Fehlerbehebung

| Sie sehen | Weil | Tun Sie |
|---|---|---|
| Du hast das Passwort verloren oder der Knoten tritt dem Netz nicht mehr bei | Ein Knoten in der Einrichtung ohne Adresse nach 90 s öffnet ein eigenes WLAN `ARMOR-SETUP-xxxxxx` (öffne `http://192.168.4.1/`) | Zum Neustart BOOT 8 Sekunden in den ersten 30 Sekunden nach dem Einschalten halten (löscht Einstellungen und Benutzer) oder im Panel *Werksreset* nutzen |
| Eine feste Adresse wird gebraucht, oder eine falsche wurde eingetragen | DHCP oder feste Adresse (Maske, Gateway, DNS) wählt man auf der Seite *Netzwerk* oder auf dem ersten Bildschirm, auf jeder Platine; es gilt nach einem Neustart, und eine falsche Adresse korrigiert sich nicht von selbst | Mit dem eigenen WLAN des Knotens verbinden, falls es eingeschaltet ist, oder einige Minuten auf das Rettungsnetz `ARMOR-SETUP-xxxxxx` warten (Passwort ist der Einrichtungscode; nichts wird gelöscht), `http://192.168.4.1/` öffnen und korrigieren; als letzten Ausweg BOOT halten (siehe Zeile darüber) |
| Ein Update von GitHub wird abgelehnt | Die Version enthält keine Prüfsumme oder Signatur, sie passen nicht (`e_no_checksum`, `e_no_signature`, `e_checksum_mismatch`, `e_bad_signature`), hat kein Image für diese Platine (`e_no_asset_for_board`) oder gehört zu einem anderen Projekt (`e_wrong_firmware`) | Der Knoten blieb unverändert; erneut versuchen oder einen Administrator die Datei von Hand hochladen lassen |
| Ein Schreibzugriff auf eine Batterie wird mit einem Code abgelehnt | `serial_mismatch`, `not_pylontech`, `no_battery`, `unknown_model`, `not_idle`, `critical_alarm`, `busy`, `cooldown`, `locked`, `not_armed`, `bad_token`, `expired`, `disabled`, `image_missing`, `image_mismatch`...: Der Knoten lehnt ab, was nicht genau die scharf gemachte Operation ist | Lies den Code im Ergebnis, behebe die Ursache und mache die Operation erneut scharf (siehe [docs/BATTERY_MAINTENANCE.md](docs/BATTERY_MAINTENANCE.md)) |
| Ein Port veröffentlicht nichts | Der Port ist aus, sein Typ ist `raw` (nur hören), Geschwindigkeit oder Pins passen nicht zum Gerät, oder das Gerät antwortet nicht | Prüfe die Port-Einstellungen und die Verdrahtung in [docs/NODE_HARDWARE.md](docs/NODE_HARDWARE.md); das Panel zeigt den Rohdump eines Ports, solange es ihn ansieht |

## 📂 Struktur des Repositorys

<p align="center">
  <img src="images/repository-structure.svg" alt="Repository-Struktur von ARMOR-NODE-SOLAR" width="100%">
</p>

<details>
<summary>Textversion des Baums</summary>

```text
ARMOR-NODE-SOLAR/
├── main/                                die Firmware: eine ESP-IDF-Komponente
├── core/                                die Logik ohne ESP-IDF, am Rechner getestet
├── panel/                               das in die Firmware eingebettete Web-Panel
├── tests/                               Host-Tests und Python-Prüfungen
├── docs/                                10 Anleitungen: Protokolle, Nachrichten, Wartung, Hardware
├── tools/                               Werkzeuge für Build, Packen und Prüfung
├── .github/                             CI-Workflow sowie Vorlagen für Issues und Pull Requests
├── images/                              Banner, Symbol, README-Bilder, Screenshots
├── build.sh build.bat                   Build über den gemeinsamen Projekt-Workflow
├── test.sh test.bat                     Tests über den gemeinsamen Workflow ausführen
├── run.sh run.bat                       Start über den gemeinsamen Projekt-Workflow
├── armor.project.json                   Manifest: Version, Rolle, Reifegrad, Build-Befehl
├── CHANGELOG.md                         was sich in jeder Version geändert hat
├── SECURITY.md SUPPORT.md LICENSE       Sicherheitsrichtlinie, Support und Lizenz
├── CONTRIBUTING.md CODE_OF_CONDUCT.md   Mitwirkung und Verhaltenskodex
├── CMakeLists.txt                       das ESP-IDF-Projekt
├── firmware_base.lock                   die Version der gemeinsamen Basis, mit der diese Kopie abgeglichen wurde
├── partitions.csv                       die Flash-Tabelle
├── sdkconfig.defaults                   die Firmware-Einstellungen
├── sdkconfig.board.s3-eth               die Einstellungen einer Platine
├── sdkconfig.board.s3-wifi              die Einstellungen einer Platine
├── secrets/                             Beispiel der Knotendatei (die echten sind nicht versioniert)
├── build-test.sh build-test.bat         Tests über den gemeinsamen Workflow ausführen
└── .gitattributes .gitignore            Git-Einstellungen
```

</details>

## 🗺️ Roadmap und bekannte Grenzen

**Bekannte Grenzen heute**

* Rahmen, Prüfsummen und Messwerte von Voltronic, Pylontech und ANT-BMS werden gegen die dokumentierten Rahmen und aufgezeichneten Beispiele geprüft; auf einer Platine wurden Pylontech-Batterien und ein Wechselrichter gelesen.
* Das Web-Panel wurde auf einer Platine benutzt und wird außerdem in einem Browser gegen eine Nachbildung des Knotens erprobt.
* Auf einer Platine erprobt: Lesen von Pylontech-Batterien und eines 5-kW-PI30-Wechselrichters über RS232, WLAN, die ESP32-S3-ETH-Platine, MQTT, Web-Panel, das Erkennen eines stummen Ports und ein Update über das Netz. Der einzige erprobte Schreibzugriff auf eine Batterie ist das Zurücksetzen der Zähler.
* Der Einrichtungscode, die Anmeldung mit Begrenzung falscher Passwörter, die Bluetooth-PIN und die signierten Aktualisierungen sind auf dem Host getestet; es gab keine unabhängige Prüfung.
* Hash- und Ed25519-Signaturprüfung sowie die Rückfalllogik bestehen auf dem Host; auf einer Platine wurde ein Update über das Netz durchgeführt.
* Das Schreiben auf Pylontech-Batterien ist standardmäßig aus; an einer echten Batterie wurde nur das Zurücksetzen ihrer Zähler erprobt, alles andere nur gegen einen Simulator.

**Als Nächstes**

* Die anderen Wechselrichter-Dialekte, die Bluetooth-Verbindung des ANT-BMS (heute wird das Kabel genutzt), Verbünde aus drei oder vier Packs und die übrigen Schreibzugriffe auf eine Batterie erproben.

## 🌍 Sprachen

README und Texte gibt es auf Englisch, Spanisch, Französisch, Italienisch, Deutsch, Chinesisch, Japanisch und europäischem Portugiesisch.

## 🔗 Verwandte Projekte

**A.R.M.O.R.** (Autonomous Radar & Multimodal Observation Range) ist ein Perimeter-Sicherheitssystem aus unabhängigen Repositorys. Jedes hat eine eigene Version, eigene Tests und ein eigenes README; hier ist die Familie:

* **[ARMOR-COMMON](https://github.com/JuanenRac/ARMOR-COMMON)** - Nachrichtenverträge, Validierer, Konformitätsvektoren und generierte Typen
* **[ARMOR-NODE-RADAR](https://github.com/JuanenRac/ARMOR-NODE-RADAR)** - Feldknoten-Firmware für ESP32-S3 mit drei Radaren und eigenem Web-Panel
* **ARMOR-NODE-SOLAR** (dieses Repository) - Protokolle für Solar-Wechselrichter und -Batterien und die Nachrichten eines Gateway-Knotens
* **[ARMOR-NODE-ELECTRICAL](https://github.com/JuanenRac/ARMOR-NODE-ELECTRICAL)** - Elektroknoten: Zähler, die Nachricht der Netzmesswerte und die Regeln fürs Schalten
* **[ARMOR-NODE-ALARM](https://github.com/JuanenRac/ARMOR-NODE-ALARM)** - Alarmknoten und Alarmzentrale: Zonen, Scharfschalten, Verzögerungen, Sirene und PIN, mit dem Server oder ohne ihn
* **[ARMOR-NODE-HMI](https://github.com/JuanenRac/ARMOR-NODE-HMI)** - Touch-Panel: der Systemzustand auf einem Wandbildschirm, Scharf- und Quittieren sowie das Zuhause des Sprachassistenten
* **[ARMOR-NODE-SOLAR-HMI](https://github.com/JuanenRac/ARMOR-NODE-SOLAR-HMI)** - Solar-Touchscreen: Batterien und Wechselrichter, wie ARMOR-SERVER sie kennt (läuft auf ihrer echten Platine)
* **[ARMOR-NETWORK](https://github.com/JuanenRac/ARMOR-NETWORK)** - Das lokale Netzwerk: seine Geräte, das Internet und was sich ändert
* **[ARMOR-SERVER](https://github.com/JuanenRac/ARMOR-SERVER)** - Zentraler Koordinator: Telemetrie, Alarme, Geräte, Solarmesswerte und Kameras
* **[ARMOR-STUDIO](https://github.com/JuanenRac/ARMOR-STUDIO)** - Web-Konsole: Kameras, Radar, Alarme, Solarenergie und 2D/3D-Standortdesigner
* **[ARMOR-ANDROID-CONTROL](https://github.com/JuanenRac/ARMOR-ANDROID-CONTROL)** - Android-Bedienclient mit Live-Radar in 2D/3D
* **[ARMOR-IOS-CONTROL](https://github.com/JuanenRac/ARMOR-IOS-CONTROL)** - iPhone-Bedienclient
* **[ARMOR-WATCH](https://github.com/JuanenRac/ARMOR-WATCH)** - Minimaler Uhren-Client: Alarmmeldungen und Alarmbestätigung
* **[ARMOR-SERVER-AI](https://github.com/JuanenRac/ARMOR-SERVER-AI)** - Visuelle Inferenzrichtlinie, die ihre Entscheidungen erklärt und nie handelt
* **[ARMOR-VISION](https://github.com/JuanenRac/ARMOR-VISION)** - Kamerazonen, Masken und Erkennungsregeln für den Jetson Orin NX
* **[ARMOR-VOICE-AI](https://github.com/JuanenRac/ARMOR-VOICE-AI)** - Offline-Sprachabsichten mit einer nicht fälschbaren Bestätigung
* **[ARMOR-HARDWARE](https://github.com/JuanenRac/ARMOR-HARDWARE)** - Gehäuse, Elektronik und die Abnahmematrix am Prüfstand
* **[ARMOR-DEVOPS](https://github.com/JuanenRac/ARMOR-DEVOPS)** - Bereitstellung, CM5-Prüfstand, Backup und TLS
* **[ARMOR-SIMULATOR](https://github.com/JuanenRac/ARMOR-SIMULATOR)** - Offline-Telemetriesimulator mit wiederholbaren Fehlern
* **[ARMOR-UPDATER](https://github.com/JuanenRac/ARMOR-UPDATER)** - Erkennt, installiert und aktualisiert die eigenen Repositorys des Ökosystems
* **[ARMOR-DOCS](https://github.com/JuanenRac/ARMOR-DOCS)** - Architektur, Sicherheitsgrundlage und die Fähigkeitsmatrix

## 📚 Dokumentation

* [Knoten-Firmware](docs/NODE_FIRMWARE.md): die Platine, die Ports, der erste Start und die Prüfstand-Checkliste
* [Verdrahtung](docs/NODE_HARDWARE.md), [Protokolle](docs/PROTOCOLS.md) und [Nachrichten](docs/SOLAR_MESSAGES.md)
* [Batteriewartung](docs/BATTERY_MAINTENANCE.md) und ihr [Prüfstandsplan](docs/BATTERY_BENCH_TEST_PLAN.md)
* [Studio-Menüs](docs/STUDIO_MENUS.md), [Prüfstandtests](docs/BENCH_TESTS.md), [Kompatibilitätstabelle](docs/COMPATIBILITY.md), [Einrichtungscode](docs/SETUP_CODE.md) und [Bluetooth-Einrichtung](docs/BLE_PROVISIONING.md)
* [Fähigkeitsmatrix: was belegt ist und was nicht](https://github.com/JuanenRac/ARMOR-DOCS/blob/main/docs/CAPABILITY_MATRIX.md)
* [Projektkatalog: Versionen und wie die Repositorys voneinander abhängen](https://github.com/JuanenRac/ARMOR-DOCS/blob/main/docs/PROJECT_CATALOG.md)
* [Änderungsverlauf dieses Repositorys](CHANGELOG.md)

## 🤝 Mitwirken und Community

* Führe vor einem Pull Request `ctest --test-dir build/host` and `python -I tools/armor_ci_validate.py` aus: Es muss bestehen. Siehe [CONTRIBUTING.md](CONTRIBUTING.md) und den [Verhaltenskodex](CODE_OF_CONDUCT.md).
* Das README gibt es in acht Sprachen, und es wird aus den Quellen in ARMOR-DOCS erzeugt: Eine Textänderung erfolgt dort.
* Eine Änderung an einer Nachricht zwischen Komponenten beginnt in ARMOR-COMMON.
* Beschreibe nichts als auf einer Platine funktionierend, was nur gebaut wurde.
* Melde eine Schwachstelle privat: [SECURITY.md](SECURITY.md). Fragen, Ideen und Meldungen: electrohobby3d@gmail.com ([SUPPORT.md](SUPPORT.md)).

## 👤 AUTOR

**JuanenRac (Electro Hobby 3D)** · electrohobby3d@gmail.com

## 📜 LIZENZ

GPL-3.0-or-later - siehe [LICENSE](LICENSE).
