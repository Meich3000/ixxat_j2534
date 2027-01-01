"""Test der j2534-for-simplycan.dll am echten simplyCAN, OHNE Gegenstelle am CAN-Bus.
Aufruf: py tests\\test_live.py     Sendet Testframes; nur mit offenem CAN-Stecker ausfuehren!
"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_sim as T

T0 = time.perf_counter()


def run(h, c):
    t = time.perf_counter(); r = h(c); print("%8.1f ms  %-34s -> %s" % ((time.perf_counter() - t) * 1e3, c, r)); return r


os.environ.pop("SIMPLYCAN_PORT", None)
h = T.Host("auto")
T.check("Open mit automatischer Portsuche", run(h, "open") == "RET=00 DEV=1")
if T.bad: run(h, "err"); sys.exit(1)
T.check("Version", run(h, "version").startswith("RET=00 FW=simplyCAN"))
T.check("VBATT", run(h, "ioctl 3") == "RET=00 OUT=13000")
T.check("FD-Abfrage abgelehnt", run(h, "ioctl 800C").startswith("RET=01"))
T.check("Connect", run(h, "connect 5 800 500000") == "RET=00 CH=1")
run(h, "filter 1 0 0 0"); run(h, "filter 1 1 0 0")
T.check("SET_CONFIG", run(h, "setcfg 1=500000 17=80 18=15 3=1").startswith("RET=00"))
T.check("Read leer", run(h, "read 1 0") == "RET=10 NUM=0")
for r in (10000, 20000, 50000, 125000, 250000, 800000, 1000000, 500000):
    T.check("Bitrate %d" % r, run(h, "setcfg 1=%d" % r).startswith("RET=00"))
T.check("33333 abgelehnt", run(h, "setcfg 1=33333").startswith("RET=05"))
run(h, "write 0 3 0 700 023E805555555555")
r = run(h, "read 3 1500")
T.check("ohne ACK: drei markierte Echos", r == "RET=00 NUM=3 " + " ".join("F:%X:023E805555555555" % i for i in (0x700, 0x701, 0x702)), r)
run(h, "err")
T.check("Write mit Timeout -> 0x09", run(h, "write 800 1 1 17FC0076 023E80") == "RET=09 NUM=1"); run(h, "read 1 50")
for i in range(10):
    a = (h("disconnect"), h("connect 5 800 500000"), h("close"), h("open"), h("connect 5 800 500000"))
    if a != ("RET=00", "RET=00 CH=1", "RET=00", "RET=00 DEV=1", "RET=00 CH=1"): T.check("Zyklus %d" % i, False, a)
T.check("10 Oeffnen/Schliessen-Zyklen", not T.bad)
h2 = T.Host("auto"); r = h2("open"); T.check("zweiter Prozess bekommt DEVICE_IN_USE", r.startswith("RET=0E"), r); h2.end()
h("quit"); time.sleep(.3)
h = T.Host("auto"); T.check("nach Prozessende ohne Close wieder oeffenbar", h("open") == "RET=00 DEV=1"); T.check("Close", h("close") == "RET=00"); h.end()
print("\n%d ok, %d Fehler, %.1f s" % (T.ok, T.bad, time.perf_counter() - T0)); sys.exit(bool(T.bad))
