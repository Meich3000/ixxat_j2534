"""Tests des Installers im Testbau: HKLM liegt unter HKCU\\Software\\j2534-for-simplycan_test, Dateien in %TEMP%\\j2534-for-simplycan_test.

Aufruf:  src\\build.bat test   und dann   py tests\\test_setup.py
Keine Adminrechte, das echte System bleibt unberuehrt. Der Adaptertest laeuft mit, wenn ein simplyCAN steckt.
"""
import os, subprocess, sys, tempfile, time, winreg as W

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "out")
SETUP, CLI = os.path.join(OUT, "setup_test.exe"), os.path.join(OUT, "j2534_cli.exe")
DIR = os.path.join(tempfile.gettempdir(), "j2534-for-simplycan_test")
DLL, EXE = os.path.join(DIR, "j2534-for-simplycan.dll"), os.path.join(DIR, "j2534-for-simplycan_setup.exe")
LOG = os.path.join(os.environ["PUBLIC"], "Documents", "j2534-for-simplycan.log")
ROOT = r"Software\j2534-for-simplycan_test"
J = ROOT + r"\SOFTWARE\PassThruSupport.04.04\IXXAT simplyCAN"
U = ROOT + r"\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\j2534-for-simplycan"
USB = r"SYSTEM\CurrentControlSet\Enum\USB\VID_08D8&PID_001D&MI_00"
COM = r"HARDWARE\DEVICEMAP\SERIALCOMM"
WIN = r"SOFTWARE\Microsoft\Windows NT\CurrentVersion"
ok = bad = 0


def check(name, cond, info=""):
    global ok, bad
    if cond: ok += 1
    else: bad += 1
    print(("  ok     " if cond else "  FEHLER ") + name + ("" if cond else "   -> %s" % (info,)))


def run(*a, exe=SETUP):
    p = subprocess.run([exe, *a, "/quiet"], capture_output=True, timeout=60)
    return p.returncode, p.stdout.decode("cp850", "replace")


def get(key, name, root=W.HKEY_CURRENT_USER):
    try:
        with W.OpenKey(root, key) as k: return W.QueryValueEx(k, name)[0]
    except OSError: return None


def put(key, name, v):
    with W.CreateKey(W.HKEY_CURRENT_USER, key) as k: W.SetValueEx(k, name, 0, W.REG_DWORD if isinstance(v, int) else W.REG_SZ, v)


def wipe(key):
    try:
        with W.OpenKey(W.HKEY_CURRENT_USER, key) as k: subs = [W.EnumKey(k, i) for i in range(W.QueryInfoKey(k)[0])]
    except OSError: return
    for s in subs: wipe(key + "\\" + s)
    W.DeleteKey(W.HKEY_CURRENT_USER, key)


def real_port():
    try:
        with W.OpenKey(W.HKEY_LOCAL_MACHINE, COM) as k: live = [W.EnumValue(k, i)[1] for i in range(W.QueryInfoKey(k)[1])]
        with W.OpenKey(W.HKEY_LOCAL_MACHINE, USB) as k: inst = [W.EnumKey(k, i) for i in range(W.QueryInfoKey(k)[0])]
    except OSError: return None
    return next((p for p in (get(USB + "\\" + i + r"\Device Parameters", "PortName", W.HKEY_LOCAL_MACHINE) for i in inst) if p in live), None)


def adapter(port):
    wipe(ROOT + r"\SYSTEM"); wipe(ROOT + r"\HARDWARE")
    if port: put(ROOT + "\\" + USB + r"\0001\Device Parameters", "PortName", port); put(ROOT + "\\" + COM, "x", port)


def clean():
    wipe(ROOT); put(ROOT + "\\" + WIN, "CurrentBuildNumber", "26100")
    for f in (DLL, EXE):
        if os.path.exists(f): os.remove(f)


def host(*lines):
    """Testhost mit umgeleitetem HKLM: liest dieselben Einstellungen wie die Diagnosesoftware."""
    p = subprocess.run([CLI, DLL], input="\n".join(lines) + "\n", capture_output=True, text=True, timeout=20, env=dict(os.environ, SIMPLYCAN_TEST_HKLM=ROOT))
    return p.stdout.split("\n")


if os.path.exists(LOG): sys.exit("Es gibt schon ein Protokoll, bitte zuerst sichern oder loeschen: " + LOG)
port = real_port(); clean()
print("simplyCAN:", port or "nicht angeschlossen")

print("Neuinstallation")
rc, t = run("/check"); check("Pruefen ohne Installation", rc == 0, t)
rc, t = run("/debug:on"); check("Debug ohne Installation abgelehnt", rc == 1 and get(J, "Debug") is None, t)
rc, t = run("/install"); check("Installieren ohne Adapter: Hinweis, kein Fehler", rc == 0 and "! " in t, t)
check("genau zwei Dateien", sorted(os.listdir(DIR)) == ["j2534-for-simplycan.dll", "j2534-for-simplycan_setup.exe"], os.listdir(DIR))
check("DLL byte-gleich", open(DLL, "rb").read() == open(os.path.join(OUT, "j2534-for-simplycan.dll"), "rb").read())
check("J2534-Eintrag", (get(J, "Name"), get(J, "FunctionLibrary"), get(J, "CAN"), get(J, "Debug")) == ("IXXAT simplyCAN", DLL, 1, 0))
check("Windows-Apps-Eintrag", get(U, "UninstallString") == '"%s" /uninstall' % EXE and get(U, "ModifyPath") == '"%s"' % EXE)

if port:
    print("Adapter und Debug-Schalter"); adapter(port)
    rc, t = run("/check"); check("Adaptertest", rc == 0 and "simplyCAN 1." in t, t)
    host("open", "close"); check("Debug aus: kein Protokoll", not os.path.exists(LOG))
    rc, t = run("/debug:on"); r = host("open", "ioctl 3", "close"); p = open(LOG, encoding="cp1252").read() if os.path.exists(LOG) else ""
    check("Debug an: Protokoll mit Kopfzeile", rc == 0 and "==== 20" in p and "j2534_cli.exe" in p and "zu: gesendet" in p, (r, p))
    n = len(p); run("/debug:off"); host("open", "close"); check("Debug aus: Protokoll waechst nicht", len(open(LOG, encoding="cp1252").read()) == n)
    put(J, "VBATT_MV", 12500); check("VBATT_MV aus der Registry", "RET=00 OUT=12500" in host("open", "ioctl 3", "close"))
    put(J, "PORT", "COM250"); r = host("open"); check("PORT aus der Registry", r[1].startswith("RET=08"), r)
    rc, t = run("/check"); check("Pruefen erkennt falschen PORT", rc == 1, t)
    rc, t = run("/repair"); check("Reparieren stellt Standard her", rc == 0 and get(J, "PORT") is None and get(J, "VBATT_MV") is None, t)
    with open(LOG, "wb") as f: f.truncate(21 * 1024 * 1024)
    run("/debug:on"); host("open", "close"); check("Protokoll ueber 20 MB beginnt neu", os.path.getsize(LOG) < 10000, os.path.getsize(LOG))
    rc, t = run("/repair"); check("Reparieren behaelt den Debug-Schalter", rc == 0 and get(J, "Debug") == 1, t)
    h = subprocess.Popen([CLI, os.path.join(OUT, "j2534-for-simplycan.dll")], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    h.stdout.readline()
    for a in ("/install", "/repair", "/uninstall"):
        rc, t = run(a); check(a + " bei laufender Diagnose abgelehnt", rc == 1 and "j2534_cli.exe" in t and os.path.exists(DLL), t)
    h.stdin.close(); h.wait(5)

print("Schaeden und Reparatur")
for name, damage in (("DLL fehlt", lambda: os.remove(DLL)), ("DLL veraendert", lambda: open(DLL, "ab").write(b"x")),
                     ("Eintrag fehlt", lambda: wipe(J)), ("falscher Pfad", lambda: put(J, "FunctionLibrary", r"C:\weg.dll")),
                     ("Apps-Eintrag fehlt", lambda: wipe(U))):
    damage(); rc, t = run("/check"); rc2, t2 = run("/repair"); check(name + ": erkannt und repariert", rc == 1 and rc2 == 0, (t, t2))

print("Aktualisieren und fremder Eintrag")
put(U, "DisplayVersion", "1.0.9"); put(J, "VBATT_MV", 12800); rc, t = run("/install")
check("Aktualisieren behaelt Einstellungen", rc == 0 and get(U, "DisplayVersion") != "1.0.9" and get(J, "VBATT_MV") == 12800, t)
put(J, "FunctionLibrary", r"C:\fremd.dll"); rc, t = run("/uninstall")
check("Deinstallieren laesst fremden Eintrag stehen", rc == 0 and get(J, "FunctionLibrary") == r"C:\fremd.dll" and not os.path.exists(DIR), t)
rc, t = run("/install"); check("alter Eintrag wird mit Hinweis uebernommen", rc == 0 and "fremd.dll" in t and get(J, "FunctionLibrary") == DLL, t)

print("Deinstallieren aus dem Programmordner (wie Windows-Apps)")
open(os.path.join(DIR, "eigene.txt"), "w").close()
rc, t = run("/uninstall", exe=EXE); time.sleep(4)
check("fremde Datei im Ordner bleibt", rc == 0 and os.listdir(DIR) == ["eigene.txt"], (t, os.listdir(DIR)))
os.remove(os.path.join(DIR, "eigene.txt")); run("/install")
rc, t = run("/uninstall", exe=EXE); time.sleep(4)
check("Ordner, Schluessel und Protokoll restlos weg", rc == 0 and not os.path.exists(DIR) and get(J, "Name") is None and get(U, "DisplayVersion") is None and not os.path.exists(LOG), t)
rc, t = run("/uninstall"); check("zweites Deinstallieren schadet nicht", rc == 0, t)
with open(DIR, "w"): pass                                  # Ordner kann nicht angelegt werden
rc, t = run("/install"); os.remove(DIR); check("Abbruch hinterlaesst nichts", rc == 1 and get(J, "Name") is None and get(U, "DisplayVersion") is None, t)
check("unbekannter Aufruf", run("/quatsch")[0] == 2)

clean(); wipe(ROOT)
print("\n%d ok, %d Fehler" % (ok, bad)); sys.exit(bool(bad))
