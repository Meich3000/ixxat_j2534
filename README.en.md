# ixxat_j2534 – J2534 for the IXXAT simplyCAN

[Deutsch](README.md) | **English**

The IXXAT simplyCAN as a J2534 interface on Windows – minimally invasive: one DLL, no extra driver and no changes to the diagnostic software.

<img src="images/simplycan_en.webp" alt="ixxat_j2534: minimally invasive J2534 integration for the IXXAT simplyCAN" width="100%">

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
- **Fully removable.** The installation consists of one folder and one registry key.
- **Open, traceable code** under GPL-3.0, a single C file.

In the spirit of the **Right to Repair**: those who repair should be free to choose which tools they use.

[↑ Contents](#contents)

<a id="architecture"></a>
## 2. Architecture
```
IXXAT simplyCAN ── USB ── usbser.sys (Windows' own driver, COM port)
                └─ ixxat_j2534.dll ..... this project: SAE J2534 interface (raw CAN)
                └─ Diagnostic software (e.g. ODIS) via the standard J2534 registration
```

| Path | Content |
|---|---|
| `src/ixxat_j2534.c` | J2534 04.04 interface, complete source |
| `src/build.bat`, `src/undecorate_exports.py` | build with TinyCC |
| `ixxat_j2534.ini` | settings |
| `register.ps1` | registration and removal |
| `tests/` | tests with a simulated adapter, on the real adapter and with the J2534 layer of the VW D-PDU API |

Code comments and script output are in German.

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
There is no ready-made package yet. To try the current state, build the DLL [from source](#build).

**Installing**
1. Put the folder in its final location and close the diagnostic software.
2. Open PowerShell as administrator in that folder and run:
   ```powershell
   powershell -ExecutionPolicy Bypass -File .\register.ps1
   ```
3. Start the diagnostic software and select **“IXXAT simplyCAN” (J2534)** as the diagnostic interface.

**What the installation changes**

| Change | Removal |
|---|---|
| J2534 entry `HKLM\SOFTWARE\WOW6432Node\PassThruSupport.04.04\IXXAT simplyCAN` | `register.ps1 -Remove` |
| Folder with DLL and INI | delete the folder |

Nothing else is touched.

**Settings** in `ixxat_j2534.ini`, read each time the device is opened:

| Key | Default | Meaning |
|---|---|---|
| `PORT` | `auto` | search by USB ID `08D8:001D`, otherwise fixed, e.g. `COM5` |
| `VBATT_MV` | `13000` | reported supply voltage: **fixed value, not a measurement** |
| `ODIS_ECHO` | `1` | transmit echo even for undelivered frames, see [Background](#background); `0` = plain J2534 behaviour |
| `LOG` | `0` | `1` writes a log to `%TEMP%\ixxat_j2534.log`. It contains all CAN data, including the VIN. |

[↑ Contents](#contents)

<a id="status"></a>
## 5. Status and limitations
**Version 1.0.1, tested without another node on the CAN bus:**
- 80 test cases against a simulated adapter
- 22 test cases on the real simplyCAN: port detection, all eight bit rates, behaviour without ACK, repeated opening and closing
- ODIS recognises the interface, shows the reported voltage and starts the diagnostic session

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

**Building**
```powershell
$env:TCC = 'C:\path\to\tcc\tcc.exe'
.\src\build.bat
```
Without `TCC`, TinyCC is expected in `src\tcc\`. The result is `ixxat_j2534.dll` and the test program `tests\j2534_cli.exe`. The same sources and compiler version produce a byte-identical DLL.

**Checking**

| Command | Requirement |
|---|---|
| `py tests\test_sim.py` | none, the adapter is simulated |
| `py tests\test_live.py` | simplyCAN on USB, **CAN connector open** – the test transmits frames |
| `tests\test_layer.ps1` | registered DLL, installed VW D-PDU API |

[↑ Contents](#contents)

<a id="license"></a>
## 8. License and trademarks
GNU General Public License v3.0 (`GPL-3.0-only`), see [LICENSE](LICENSE).

IXXAT, simplyCAN and HMS are trademarks of HMS Networks; ODIS and Volkswagen are trademarks of Volkswagen AG. This project is not affiliated with, supported by or reviewed by these companies. The adapter manufacturer's software and the diagnostic software are not part of this project and are subject to their manufacturers' licenses.

The software is provided without warranty (see GPL-3.0, sections 15 and 16).

[↑ Contents](#contents)
