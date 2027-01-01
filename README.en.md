# j2534-for-simplycan – J2534 for the IXXAT simplyCAN

[Deutsch](README.md) | **English**

The IXXAT simplyCAN as a J2534 interface on Windows – minimally invasive: one DLL, no extra driver and no changes to the diagnostic software.

**Community project, free of charge.** This software is not meant to be sold. If you paid for it, ask for your money back.

<img src="images/simplycan_en.webp" alt="j2534-for-simplycan: minimally invasive J2534 integration for the IXXAT simplyCAN" width="100%">

> **Status: under test, no download yet.** The DLL is built and has been tested without another node on the CAN bus. Proof on a control unit and in a vehicle is still pending. A ready-made version will only follow after that under [Releases](../../releases).

<a id="contents"></a>
## Contents
1. [Purpose](#purpose)
2. [Architecture](#architecture)
3. [Requirements](#requirements)
4. [Installation](#installation)
5. [Status and limitations](#status)
6. [Background](#background)
7. [Building from source](#build)
8. [License and trademarks](#license)

<a id="purpose"></a>
## 1. Purpose
The simplyCAN is a compact USB-to-CAN adapter. To our knowledge the manufacturer offers no J2534 driver for it, so J2534 diagnostic software such as ODIS does not recognise it as an interface.

This project closes the gap while leaving the system alone as far as possible:

- **One DLL.** It talks to the adapter directly through its COM port. No background service and no runtime environment is involved.
- **No extra driver.** Windows ships the USB driver (`usbser.sys`) itself. Secure Boot and Memory Integrity stay on.
- **No changes to the diagnostic software.** The DLL uses the regular J2534 registration. No program file is replaced or patched.
- **Fully removable.** Two files and two registry entries are installed. The setup reverts all of it.
- **Open, traceable code** under GPL-3.0: one C file for the DLL, one C# file for the setup.

In the spirit of the **Right to Repair**: those who repair should be free to choose which tools they use.

[↑ Contents](#contents)

<a id="architecture"></a>
## 2. Architecture
```
IXXAT simplyCAN ── USB ── usbser.sys (Windows' own driver, COM port)
                └─ j2534-for-simplycan.dll ..... this project: SAE J2534 interface (raw CAN)
                └─ Diagnostic software (e.g. ODIS) via the standard J2534 registration
```

| Path | Content |
|---|---|
| `src/j2534-for-simplycan.c` | J2534 04.04 interface, complete source |
| `src/setup.cs`, `src/setup.manifest` | setup: install, repair, uninstall, check, debug switch |
| `src/build.bat`, `src/undecorate_exports.py` | build |
| `tests/` | tests with a simulated adapter, on the real adapter, for the setup and with the J2534 layer of the VW D-PDU API |

The setup speaks German or English, depending on Windows. Code comments, test output and the debug log are in German.

[↑ Contents](#contents)

<a id="requirements"></a>
## 3. Requirements
- Windows 11 x64
- IXXAT simplyCAN (1.01.0001.12001) on USB
- Licensed diagnostic software with J2534 support that handles ISO-TP itself, e.g. ODIS
- Connection to the OBD socket: D-Sub pin 7 (CAN-H) → OBD 6, pin 2 (CAN-L) → OBD 14, pin 3 or 6 (GND) → OBD 4/5

According to the manual the simplyCAN has **no termination resistor**. That is correct on a vehicle; on the bench the bus needs 2 × 120 Ω.

[↑ Contents](#contents)

<a id="installation"></a>
## 4. Installation
There is no ready-made setup to download yet. To try the current state, build it [from source](#build).

1. Close the diagnostic software and plug in the simplyCAN.
2. Start `j2534-for-simplycan_Setup_<version>.exe` and confirm the Windows prompt for administrator rights.
3. Choose **Install**.
4. Start the diagnostic software and select **“IXXAT simplyCAN” (J2534)** as the diagnostic interface.

The same window is available later under Windows Settings → Apps → “j2534-for-simplycan” → Modify:

| Button | Effect |
|---|---|
| Install / Update | sets everything up; an update keeps existing settings |
| Repair | recreates files and entries and resets settings to default, the debug switch is kept |
| Uninstall | removes everything including the debug log |
| Check | changes nothing and shows the current state |

**What is checked**
- Before: Windows version, whether a program is using the interface, whether a simplyCAN is connected and whether another J2534 entry with this name exists. If the interface is in use, nothing is changed.
- After: DLL by SHA-256, J2534 entry, Windows Apps entry, loading the DLL with all 14 functions and a response from the adapter. Nothing is transmitted on the CAN bus.

**What the installation changes**

| Change | Removal |
|---|---|
| `C:\Program Files (x86)\j2534-for-simplycan` with `j2534-for-simplycan.dll` and `j2534-for-simplycan_setup.exe` | deleted, your own files in the folder are kept |
| J2534 entry `HKLM\SOFTWARE\WOW6432Node\PassThruSupport.04.04\IXXAT simplyCAN` | deleted |
| Entry in Windows Apps | deleted |

<a id="debug"></a>
**Debug log**
The switch in the setup window takes effect immediately and applies from the next time the diagnostic software connects. The log is `C:\Users\Public\Documents\j2534-for-simplycan.log`; above 20 MB it starts over on the next connection. It contains all CAN data, including the VIN, and slows diagnostics down a little. Only enable it for troubleshooting and review it before sharing.

**Without a window:** `/install`, `/repair`, `/uninstall`, `/check`, `/debug:on` or `/debug:off`, each with `/quiet`. Exit code 0 = fine, 1 = error, 2 = unknown call.

**Further settings** are normally not needed. They are optional values in the J2534 entry:

| Value | Default | Meaning |
|---|---|---|
| `PORT` (string) | `auto` | search by USB ID `08D8:001D`, otherwise fixed, e.g. `COM5` |
| `VBATT_MV` (DWORD) | `13000` | reported supply voltage: **fixed value, not a measurement** |
| `ODIS_ECHO` (DWORD) | `1` | transmit echo even for undelivered frames, see [Background](#background); `0` = plain J2534 behaviour |

[↑ Contents](#contents)

<a id="status"></a>
## 5. Status and limitations
**Tested with version 1.1.0, without another node on the CAN bus** (1.1.1 only changes the name):
- 80 test cases against a simulated adapter
- 33 test cases for the setup in a redirected environment, including damaged installations, updates and running diagnostic software
- 22 test cases on the real simplyCAN: port detection, all eight bit rates, behaviour without ACK, repeated opening and closing
- Installation on Windows 11, after which ODIS recognises the interface and starts the diagnostic session

**Not tested yet:**
- Sending and receiving with a control unit, on the bench and in a vehicle
- Continuous load, bus-off on the real adapter
- **Coding and flashing – strongly discouraged until then.**

**Limitations**
- Classic CAN only (11 and 29 bit) at 10, 20, 50, 125, 250, 500, 800 or 1000 kbit/s. No CAN FD, no K-line, no DoIP.
- Only raw CAN is offered via J2534. Programs that expect ISO 15765 from the interface will not work.
- **No voltage measurement.** The simplyCAN has no hardware for it. Any undervoltage protection in the diagnostic software is therefore ineffective; monitor the voltage yourself.
- No listen-only mode: once connected, the adapter acknowledges frames on the bus.
- The manufacturer specifies loss-free operation only up to about 50–60 % bus load.
- The setup file is not signed. Windows SmartScreen therefore shows a notice on first start.
- Use at your own risk.

[↑ Contents](#contents)

<a id="background"></a>
## 6. Background
This project was developed independently. It is based on SAE J2534-1, the simplyCAN user manual and observation of the serial interface. The manufacturer's software was analysed solely to achieve interoperability. No third-party code is included, and no file of the diagnostic software is modified.

**How it came about**
1. **No driver needed.** The simplyCAN presents itself as a USB serial interface, which Windows supports out of the box. A DLL that opens the COM port is enough.
2. **Raw CAN only.** The VW D-PDU API handles ISO-TP itself and only needs CAN frames from the J2534 interface. That keeps the DLL small.
3. **Echo only after acknowledgement.** The transmit echo is generated once the adapter reports no more pending frames, not when the frame is handed over.
4. **No late transmissions.** If nobody acknowledges, the DLL discards the frame after 500 ms. While the bus stays silent, 50 ms are enough after that. This cut the diagnostic start without another node from about 75 to about 40 seconds.
5. **Gapless echoes.** The VW D-PDU API matches echoes strictly in order and permanently loses track if one is missing. Undelivered frames therefore get an echo too, marked with RxStatus bit 24. Programs that treat an echo as proof of transmission should use `ODIS_ECHO=0`.
6. **Honest errors.** Whatever the adapter cannot do is rejected with a J2534 error code instead of being silently accepted.

[↑ Contents](#contents)

<a id="build"></a>
## 7. Building from source
**Tools**

| Tool | Version |
|---|---|
| [TinyCC](https://download.savannah.gnu.org/releases/tinycc/) | 0.9.27, `tcc-0.9.27-win32-bin.zip` |
| [Python](https://www.python.org/) | 3.x, standard library only |
| C# compiler | included in Windows (.NET Framework 4) |

**Building**
```powershell
$env:TCC = 'C:\path\to\tcc\tcc.exe'
.\src\build.bat
```
Without `TCC`, TinyCC is expected in `src\tcc\`. The `out\` folder then contains `j2534-for-simplycan.dll` and `j2534-for-simplycan_Setup_<version>.exe`. The same sources and compiler version produce a byte-identical DLL. The setup file contains a timestamp and is therefore not byte-identical.

**Checking:** first build the test programs with `.\src\build.bat test`.

| Command | Requirement |
|---|---|
| `py tests\test_sim.py` | none, the adapter is simulated |
| `py tests\test_setup.py` | none, the real system is not touched; do not run alongside other tests |
| `py tests\test_live.py` | simplyCAN on USB, **CAN connector open** – the test transmits frames |
| `tests\test_layer.ps1` | installed setup, installed VW D-PDU API |

[↑ Contents](#contents)

<a id="license"></a>
## 8. License and trademarks
GNU General Public License v3.0 (`GPL-3.0-only`), see [LICENSE](LICENSE).

This project is and remains free of charge, and this repository is its only source. If you paid for a copy, ask for your money back.

IXXAT, simplyCAN and HMS are trademarks of HMS Networks; ODIS and Volkswagen are trademarks of Volkswagen AG. The project name mentions the simplyCAN only to describe the intended use. This project is not affiliated with, supported by or reviewed by these companies. The adapter manufacturer's software and the diagnostic software are not part of this project and are subject to their manufacturers' licenses.

The software is provided without warranty (see GPL-3.0, sections 15 and 16).

[↑ Contents](#contents)
