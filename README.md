# ixxat_j2534 – J2534 für den IXXAT simplyCAN

**Deutsch** | [English](README.en.md)

Der IXXAT simplyCAN als J2534-Interface unter Windows – minimalinvasiv: eine DLL, kein Zusatztreiber und keine Änderung an der Diagnosesoftware.

<img src="images/simplycan_de.webp" alt="ixxat_j2534: minimalinvasive J2534-Integration für den IXXAT simplyCAN" width="100%">

> **Stand: in Erprobung, noch kein Download.** Die DLL ist gebaut und ohne Gegenstelle am CAN-Bus getestet. Der Nachweis an Steuergerät und Fahrzeug steht noch aus. Eine fertige Version folgt erst danach unter [Releases](../../releases).

<a id="inhalt"></a>
## Inhalt
1. [Zweck](#zweck)
2. [Aufbau](#aufbau)
3. [Voraussetzungen](#voraussetzungen)
4. [Installation](#installation)
5. [Stand und Grenzen](#stand)
6. [Herkunft](#herkunft)
7. [Bau aus den Quellen](#bau)
8. [Lizenz und Marken](#lizenz)

<a id="zweck"></a>
## 1. Zweck
Der simplyCAN ist ein kompakter USB-CAN-Adapter. Einen J2534-Treiber gibt es dafür vom Hersteller nach unserer Kenntnis nicht, J2534-Diagnosesoftware wie ODIS erkennt ihn deshalb nicht als Interface.

Dieses Projekt schließt die Lücke und lässt das System dabei so weit wie möglich in Ruhe:

- **Eine DLL.** Sie spricht den Adapter direkt über seinen COM-Port an. Es läuft kein Hintergrunddienst und keine Laufzeitumgebung mit.
- **Kein Zusatztreiber.** Windows bringt den USB-Treiber (`usbser.sys`) selbst mit. Secure Boot und Speicherintegrität bleiben an.
- **Keine Änderung an der Diagnosesoftware.** Die DLL meldet sich über die normale J2534-Registrierung an. Es wird keine Programmdatei ersetzt oder gepatcht.
- **Restlos entfernbar.** Die Installation besteht aus einem Ordner und einem Registry-Schlüssel.
- **Offener, nachvollziehbarer Code** unter GPL-3.0, eine einzige C-Datei.

Im Sinne des **Right to Repair**: Wer repariert, soll selbst entscheiden können, mit welchen Werkzeugen er arbeitet.

[↑ Inhalt](#inhalt)

<a id="aufbau"></a>
## 2. Aufbau
```
IXXAT simplyCAN ── USB ── usbser.sys (Windows-eigener Treiber, COM-Port)
                └─ ixxat_j2534.dll ..... dieses Projekt: SAE-J2534-Schnittstelle (rohes CAN)
                └─ Diagnosesoftware (z. B. ODIS) über die Standard-J2534-Registrierung
```

| Pfad | Inhalt |
|---|---|
| `src/ixxat_j2534.c` | J2534-04.04-Schnittstelle, gesamter Quelltext |
| `src/build.bat`, `src/undecorate_exports.py` | Bau mit TinyCC |
| `ixxat_j2534.ini` | Einstellungen |
| `register.ps1` | Registrierung und Entfernen |
| `tests/` | Tests mit simuliertem Adapter, am echten Adapter und mit dem J2534-Layer der VW D-PDU API |

[↑ Inhalt](#inhalt)

<a id="voraussetzungen"></a>
## 3. Voraussetzungen
- Windows 11 x64
- IXXAT simplyCAN (1.01.0001.12001) an USB
- Lizenzierte Diagnosesoftware mit J2534-Anbindung, die ISO-TP selbst übernimmt, z. B. ODIS
- Anschluss an die OBD-Buchse: D-Sub Pin 7 (CAN-H) → OBD 6, Pin 2 (CAN-L) → OBD 14, Pin 3 oder 6 (GND) → OBD 4/5

Der simplyCAN hat laut Handbuch **keinen Abschlusswiderstand**. Am Fahrzeug ist das richtig, am Prüfplatz gehören 2 × 120 Ω an den Bus.

[↑ Inhalt](#inhalt)

<a id="installation"></a>
## 4. Installation
Ein fertiges Paket gibt es noch nicht. Wer den Stand schon ausprobieren möchte, baut die DLL [aus den Quellen](#bau).

**Installieren**
1. Ordner an seinen endgültigen Platz legen und Diagnosesoftware schließen.
2. PowerShell als Administrator im Ordner öffnen und ausführen:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\register.ps1
   ```
3. Diagnosesoftware starten und als Diagnose-Interface **„IXXAT simplyCAN“ (J2534)** auswählen.

**Was die Installation ändert**

| Änderung | Rückbau |
|---|---|
| J2534-Eintrag `HKLM\SOFTWARE\WOW6432Node\PassThruSupport.04.04\IXXAT simplyCAN` | `register.ps1 -Remove` |
| Ordner mit DLL und INI | Ordner löschen |

Mehr wird nicht angefasst.

**Einstellungen** in `ixxat_j2534.ini`, sie werden bei jedem Öffnen gelesen:

| Schlüssel | Standard | Bedeutung |
|---|---|---|
| `PORT` | `auto` | Suche über die USB-ID `08D8:001D`, sonst fest, z. B. `COM5` |
| `VBATT_MV` | `13000` | gemeldete Bordspannung: **Festwert, keine Messung** |
| `ODIS_ECHO` | `1` | Sende-Echo auch für nicht zugestellte Frames, siehe [Herkunft](#herkunft); `0` = reines J2534-Verhalten |
| `LOG` | `0` | `1` schreibt ein Protokoll nach `%TEMP%\ixxat_j2534.log`. Es enthält alle CAN-Daten, auch die Fahrgestellnummer. |

[↑ Inhalt](#inhalt)

<a id="stand"></a>
## 5. Stand und Grenzen
**Version 1.0.1, geprüft ohne Gegenstelle am CAN-Bus:**
- 80 Testfälle gegen einen simulierten Adapter
- 22 Testfälle am echten simplyCAN: Portsuche, alle acht Bitraten, Verhalten ohne ACK, wiederholtes Öffnen und Schließen
- ODIS erkennt das Interface, zeigt die gemeldete Spannung an und startet den Diagnoseeinstieg

**Noch nicht geprüft:**
- Senden und Empfangen mit einem Steuergerät, am Prüfstand und am Fahrzeug
- Dauerlast, Bus-Off am echten Adapter
- **Codieren und Flashen – davon wird bis dahin ausdrücklich abgeraten.**

**Grenzen**
- Nur Classic CAN (11 und 29 Bit) mit 10, 20, 50, 125, 250, 500, 800 oder 1000 kbit/s. Kein CAN FD, keine K-Line, kein DoIP.
- Über J2534 wird nur rohes CAN angeboten. Programme, die ISO 15765 vom Interface erwarten, funktionieren nicht.
- **Keine Spannungsmessung.** Der simplyCAN hat dafür keine Hardware. Ein Unterspannungsschutz der Diagnosesoftware ist damit wirkungslos, die Spannung muss selbst überwacht werden.
- Kein reines Mithören: Der Adapter quittiert nach dem Verbinden Frames auf dem Bus.
- Der Hersteller gibt verlustfreien Betrieb nur bis etwa 50–60 % Buslast an.
- Nutzung auf eigene Verantwortung.

[↑ Inhalt](#inhalt)

<a id="herkunft"></a>
## 6. Herkunft
Das Projekt ist eigenständig entwickelt. Grundlage sind SAE J2534-1, das Benutzerhandbuch des simplyCAN und die Beobachtung der seriellen Schnittstelle. Die Software des Herstellers wurde ausschließlich analysiert, um die Interoperabilität herzustellen. Es wird kein fremder Code mitgeliefert, und keine Datei der Diagnosesoftware wird verändert.

**Der Weg dorthin**
1. **Kein Treiber nötig.** Der simplyCAN meldet sich als serielle USB-Schnittstelle, die Windows von Haus aus bedient. Damit reicht eine DLL, die den COM-Port öffnet.
2. **Nur rohes CAN.** Die VW D-PDU API übernimmt ISO-TP selbst und braucht von der J2534-Schnittstelle nur CAN-Frames. Das hält die DLL klein.
3. **Echo erst nach Quittung.** Das Sende-Echo entsteht, wenn der Adapter keinen ausstehenden Frame mehr meldet, und nicht schon beim Absenden.
4. **Kein verspätetes Senden.** Quittiert niemand, verwirft die DLL den Frame nach 500 ms. Bleibt der Bus stumm, genügen danach 50 ms. Das verkürzte den Diagnoseeinstieg ohne Gegenstelle von rund 75 auf rund 40 Sekunden.
5. **Lückenlose Echos.** Die VW D-PDU API ordnet Echos streng der Reihe nach zu und gerät bei einem fehlenden dauerhaft aus dem Tritt. Deshalb bekommt auch ein nicht zugestellter Frame ein Echo, markiert mit RxStatus-Bit 24. Programme, die ein Echo als Sendebeweis werten, sollten `ODIS_ECHO=0` nutzen.
6. **Ehrliche Fehlermeldungen.** Was der Adapter nicht kann, wird mit einem J2534-Fehlercode abgelehnt und nicht stillschweigend bestätigt.

[↑ Inhalt](#inhalt)

<a id="bau"></a>
## 7. Bau aus den Quellen
**Werkzeuge**

| Werkzeug | Version |
|---|---|
| [TinyCC](https://download.savannah.gnu.org/releases/tinycc/) | 0.9.27, `tcc-0.9.27-win32-bin.zip` |
| [Python](https://www.python.org/) | 3.x, nur Standardbibliothek |

**Bauen**
```powershell
$env:TCC = 'C:\Pfad\zu\tcc\tcc.exe'
.\src\build.bat
```
Ohne `TCC` wird TinyCC in `src\tcc\` erwartet. Ergebnis sind `ixxat_j2534.dll` und das Testprogramm `tests\j2534_cli.exe`. Gleiche Quellen und gleiche Compiler-Version ergeben eine byte-gleiche DLL.

**Prüfen**

| Aufruf | Voraussetzung |
|---|---|
| `py tests\test_sim.py` | keine, der Adapter wird simuliert |
| `py tests\test_live.py` | simplyCAN an USB, **CAN-Stecker offen** – der Test sendet Frames |
| `tests\test_layer.ps1` | registrierte DLL, installierte VW D-PDU API |

[↑ Inhalt](#inhalt)

<a id="lizenz"></a>
## 8. Lizenz und Marken
GNU General Public License v3.0 (`GPL-3.0-only`), siehe [LICENSE](LICENSE).

IXXAT, simplyCAN und HMS sind Marken der HMS Networks; ODIS und Volkswagen sind Marken der Volkswagen AG. Dieses Projekt steht in keiner Verbindung zu diesen Unternehmen und wird von ihnen weder unterstützt noch geprüft. Software des Adapterherstellers und die Diagnosesoftware sind nicht Bestandteil dieses Projekts und unterliegen den Lizenzen ihrer Hersteller.

Die Software wird ohne Gewährleistung bereitgestellt (siehe GPL-3.0, Abschnitte 15 und 16).

[↑ Inhalt](#inhalt)
