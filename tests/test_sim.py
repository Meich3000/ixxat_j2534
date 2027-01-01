"""Offline-Tests der j2534-for-simplycan.dll gegen einen simulierten simplyCAN (Named Pipe statt COM-Port).

Aufruf:  py tests\\test_sim.py        (kein Adapter noetig, Dauer unter einer Minute)
Das Geraetemodell bildet die am echten Adapter gemessenen Antworten nach (HW 1.05, FW 1.00).
"""
import ctypes, os, queue, struct, subprocess, sys, threading, time
from ctypes import wintypes as w

HERE = os.path.dirname(os.path.abspath(__file__))
DLL = os.environ.get("SIMPLYCAN_TEST_DLL", os.path.join(HERE, "..", "out", "j2534-for-simplycan.dll"))
CLI = os.path.join(HERE, "..", "out", "j2534_cli.exe")
k = ctypes.WinDLL("kernel32", use_last_error=True)
k.CreateNamedPipeW.restype = w.HANDLE
k.CreateNamedPipeW.argtypes = [w.LPCWSTR] + [w.DWORD] * 6 + [w.LPVOID]
k.ConnectNamedPipe.argtypes = [w.HANDLE, w.LPVOID]
k.PeekNamedPipe.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, w.LPVOID, w.LPVOID, w.LPVOID]
k.ReadFile.argtypes = k.WriteFile.argtypes = [w.HANDLE, w.LPVOID, w.DWORD, w.LPVOID, w.LPVOID]
k.DisconnectNamedPipe.argtypes = k.CloseHandle.argtypes = [w.HANDLE]


class Sim(threading.Thread):
    count = 0

    def __init__(self, ack=True, delay=0.0, ident=b"simplyCAN", proto=1, mute=(), split=False, garbage=False, busoff=0):
        super().__init__(daemon=True)
        Sim.count += 1
        self.name_ = r"\\.\pipe\simplycan_sim_%d_%d" % (os.getpid(), Sim.count)
        self.h = k.CreateNamedPipeW(self.name_, 3, 0, 1, 1 << 16, 1 << 16, 0, None)
        self.ack, self.delay, self.kennung, self.proto, self.mute = ack, delay, ident, proto, set(mute)
        self.split, self.garbage, self.busoff = split, garbage, busoff
        self.state, self.rate, self.seq = "reset", None, 0
        self.fifo, self.bus, self.cmds, self.inits = [], [], [], []
        self.inject, self.kill, self.seqs = queue.Queue(), False, []
        self.start()

    def out(self, p):
        b = bytes([0xFE, self.seq, 0, len(p)]) + p
        self.seq = (self.seq + 1) & 255
        if self.garbage:
            b = b"\x00\x13\x37" + b
        for part in ([b[i:i + 1] for i in range(len(b))] if self.split else [b]):
            n = w.DWORD()
            k.WriteFile(self.h, part, len(part), ctypes.byref(n), None)

    def frame(self, cid, data, ext=False, rtr=False):
        self.inject.put(bytes([6]) + struct.pack("<II", 1234, cid | (0x80000000 if ext else 0))
                        + bytes([len(data) | (0x80 if rtr else 0), 1]) + data)

    def status(self, v):
        self.out(b"\x07\x01" + struct.pack("<H", v))

    def handle(self, p):
        c = p[0]
        self.cmds.append(c)
        if c in self.mute:
            return
        if c == 0: self.out(bytes([0, self.proto]) + self.kennung)
        elif c == 1:
            kb = struct.unpack("<H", p[2:4])[0]; self.inits.append(kb)
            st = 3 if self.state == "run" else (0 if kb in (10, 20, 50, 125, 250, 500, 800, 1000) else 4)
            if not st: self.rate = kb
            self.out(bytes([1, 1, st]))
        elif c == 2:
            st = 0 if self.rate else 3
            self.out(bytes([2, 1, st]))
            if not st: self.state = "run"; self.status(1)
        elif c == 4:
            self.state, self.rate, self.fifo = "reset", None, []
            self.out(b"\x04\x01\x00"); self.status(2)
        elif c == 6:
            if self.state != "run": return
            if self.busoff: self.busoff -= 1; self.status(4); return
            self.fifo.append((time.perf_counter() + self.delay, p))
        elif c == 8:
            self.out(bytes([8, 1, 100, 0, 1 if self.fifo else 0]))
        elif c == 0x0A: self.out(b"\x0a\x01\x01\x00\x00")

    def run(self):
        k.ConnectNamedPipe(self.h, None)
        buf = b""
        while not self.kill:
            a = w.DWORD()
            if not k.PeekNamedPipe(self.h, None, 0, None, ctypes.byref(a), None):      # Host hat geschlossen: auf erneutes Oeffnen warten
                k.DisconnectNamedPipe(self.h); k.ConnectNamedPipe(self.h, None); buf = b""; continue
            if a.value:
                b = ctypes.create_string_buffer(a.value); n = w.DWORD()
                k.ReadFile(self.h, b, a.value, ctypes.byref(n), None); buf += b.raw[:n.value]
            while len(buf) >= 4 and len(buf) >= 4 + buf[3]:
                assert buf[0] == 0xFE and buf[2] == 0, buf[:8].hex()
                self.seqs.append(buf[1]); p = buf[4:4 + buf[3]]; buf = buf[4 + buf[3]:]
                self.tick(); self.handle(p)
            self.tick()
            while not self.inject.empty(): self.out(self.inject.get())
            time.sleep(0.0003)
        k.CloseHandle(self.h)

    def tick(self):
        while self.ack and self.fifo and self.fifo[0][0] <= time.perf_counter():
            p = self.fifo.pop(0)[1]
            self.bus.append((struct.unpack("<I", p[5:9])[0], p[11:11 + p[9]]))


class Host:
    def __init__(self, port, odis=1):
        env = dict(os.environ, SIMPLYCAN_PORT=port, SIMPLYCAN_ODIS_ECHO=str(odis))
        if port != "auto": env["SIMPLYCAN_TEST_HKLM"] = "Software"      # Einstellungen einer echten Installation ausblenden
        self.p = subprocess.Popen([CLI, DLL], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env, bufsize=1)
        assert self.p.stdout.readline().startswith("LOAD OK 14")

    def __call__(self, line):
        self.p.stdin.write(line + "\n"); self.p.stdin.flush()
        return self.p.stdout.readline().strip()

    def end(self):
        self.p.stdin.close(); self.p.wait(5)


ok = bad = 0


def check(name, cond, info=""):
    global ok, bad
    if cond: ok += 1
    else: bad += 1
    print(("  ok     " if cond else "  FEHLER ") + name + ("" if cond else "   -> %s" % (info,)))


def session(loop=True, filt=True, odis=1, **kw):
    s = Sim(**kw); h = Host(s.name_, odis)
    assert h("open") == "RET=00 DEV=1"
    assert h("connect 5 800 500000") == "RET=00 CH=1"
    if filt: h("filter 1 0 0 0"); h("filter 1 1 0 0")
    if loop: assert h("setcfg 1=500000 17=80 18=15 3=1").startswith("RET=00")
    return s, h


def t_odis():
    print("ODIS-Ablauf (Layer 36.0)")
    s = Sim(); h = Host(s.name_)
    check("Open", h("open") == "RET=00 DEV=1")
    check("zweites Open abgelehnt", h("open").startswith("RET=0E"))
    check("Version", h("version") == "RET=00 FW=simplyCAN 1.00.00 DLL=j2534-for-simplycan 1.1.1 API=04.04", h("version"))
    check("VBATT vor Connect 13000", h("ioctl 3") == "RET=00 OUT=13000")
    for i in ("800C", "800E", "800F", "1234"):
        check("Ioctl %s meldet Fehler, Ausgabe unveraendert" % i, h("ioctl " + i) == "RET=01 OUT=3735928559")
    check("Connect DoIP abgelehnt", h("connect 8013 0 100000000").startswith("RET=03"))
    check("Connect ISO15765 abgelehnt", h("connect 6 0 500000").startswith("RET=03"))
    check("Connect 33333 abgelehnt", h("connect 5 800 33333").startswith("RET=19"))
    check("Connect CAN", h("connect 5 800 500000") == "RET=00 CH=1")
    check("zweiter Connect abgelehnt", h("connect 5 800 500000").startswith("RET=14"))
    check("Filter 11 Bit", h("filter 1 0 0 0") == "RET=00 ID=1")
    check("Filter 29 Bit", h("filter 1 1 0 0") == "RET=00 ID=2")
    check("SET_CONFIG-Liste", h("setcfg 1=500000 17=80 18=15 3=1").startswith("RET=00"))
    check("kein Neustart bei gleicher Bitrate", s.inits == [500], s.inits)
    check("GET_CONFIG", h("getcfg 1 3") == "RET=00 1=500000 3=1")
    check("Read leer, Timeout 0", h("read 1 0") == "RET=10 NUM=0")
    check("Write", h("write 0 1 0 714 0322F18A55555555") == "RET=00 NUM=1")
    r = h("read 1 200")
    check("Echo", r == "RET=00 NUM=1 E:714:0322F18A55555555", r)
    s.frame(0x77E, bytes.fromhex("037F227855555555"))
    r = h("read 1 200")
    check("Antwort", r == "RET=00 NUM=1 R:77E:037F227855555555", r)
    h("write 0 1 1 17FC0076 0210034400000000"); r = h("read 1 200")
    check("29-Bit-Echo", r == "RET=00 NUM=1 Ex:17FC0076:0210034400000000", r)
    check("29 Bit auf dem Bus mit Bit 31", s.bus[-1][0] == 0x97FC0076, hex(s.bus[-1][0]))
    check("Bitratenwechsel", h("setcfg 1=125000").startswith("RET=00") and s.inits == [500, 125] and s.state == "run", s.inits)
    check("falsche Bitrate ohne Nebenwirkung", h("setcfg 3=0 1=83333").startswith("RET=05") and h("getcfg 1 3") == "RET=00 1=125000 3=1")
    check("Disconnect", h("disconnect") == "RET=00" and s.state == "reset")
    check("Reconnect", h("connect 5 800 500000") == "RET=00 CH=1")
    check("Close", h("close") == "RET=00"); time.sleep(.02)
    check("Zaehler lueckenlos", all((b - a) & 255 == 1 for a, b in zip(s.seqs, s.seqs[1:])))
    h.end()


def t_order():
    print("Reihenfolge und Last")
    s, h = session(delay=0.002)
    n = 0; got = []
    while n < 200 or len(got) < 200:
        if n < 200:
            r = h("write 0 %d 0 %X 0102030405060708" % (min(20, 200 - n), 0x100 + n)); n += int(r.split("NUM=")[1])
        r = h("read 64 5"); got += [x for x in r.split()[2:]]
    ids = [int(x.split(":")[1], 16) for x in got]
    check("200 Echos in Sendereihenfolge", ids == list(range(0x100, 0x100 + 200)), ids[:10])
    check("Bus-Reihenfolge", [b[0] for b in s.bus] == ids)
    r = h("write 0 100 0 100 00")
    check("volle Queue -> BUFFER_FULL mit Teilzahl", r.startswith("RET=11 NUM=") and 0 < int(r.split("NUM=")[1]) < 100, r)
    h("read 256 300"); h.end()

    s, h = session(delay=0.004)
    h("write 0 1 0 714 0210035555555555"); s.frame(0x77E, b"\x06\x50\x03\x00\x32\x01\xf4\x55")
    r = h("read 2 100")
    check("Echo steht vor der Antwort", r.split()[2:3] == ["E:714:0210035555555555"] and "R:77E" in r, r)
    h.end()

    s, h = session()
    for i in range(1000): s.frame(0x300 + i % 256, struct.pack(">I", i))
    got = []; t = time.time()
    while len(got) < 1000 and time.time() - t < 5: got += h("read 200 50").split()[2:]
    check("1000 Frames Empfang vollstaendig und geordnet", [int(x.split(":")[2], 16) for x in got] == list(range(1000)), len(got))
    h.end()

    s, h = session()
    for i in range(5000): s.frame(0x300, b"\x00")
    time.sleep(1.5); h("ioctl 9"); r = h("read 1 0")
    h("write 0 1 0 714 01"); time.sleep(.05); alles = r; t = time.time()
    while not r.startswith("RET=10") and time.time() - t < 5:
        r = h("read 256 0"); alles += " | " + r
    r = alles[alles.find("RET=12"):]
    check("Echo geht trotz Ueberlauf nicht verloren", "E:714:01" in alles)
    check("Ueberlauf wird gemeldet (0x12), nicht verschwiegen", r.startswith("RET=12"), r)
    h.end()


def t_faults():
    print("Fehlerfaelle")
    s, h = session(ack=False, odis=0)
    h("write 0 1 0 700 023E80"); r = h("read 1 900")
    check("ohne ACK kein Echo (ODIS_ECHO=0)", r == "RET=10 NUM=0", r)
    check("Frame verworfen, Controller neu gestartet", s.inits == [500, 500] and not s.fifo, s.inits)
    check("Fehlertext", "ohne ACK" in h("err"), h("err"))
    s.ack = True; h("write 0 1 0 701 AA"); r = h("read 1 300")
    check("danach wieder sendebereit, alter Frame nicht nachgesendet", r == "RET=00 NUM=1 E:701:AA" and s.bus == [(0x701, b"\xaa")], (r, s.bus))
    s.ack = False; r = h("write 200 1 0 702 BB"); check("Write mit Timeout ohne ACK -> 0x09", r == "RET=09 NUM=1", r)
    s.ack = True; h("ioctl 7"); r = h("write 200 1 0 703 CC"); check("Write mit Timeout und ACK -> 0", r == "RET=00 NUM=1", r)
    h.end()

    s, h = session(ack=False)
    for i in range(3): h("write 0 1 0 %X 01" % (0x700 + i))
    r = h("read 3 900")
    check("ohne ACK: markierte Echos in Reihenfolge", r == "RET=00 NUM=3 F:700:01 F:701:01 F:702:01", r)
    s.ack = True; h("write 0 1 0 703 01"); r = h("read 1 300")
    check("danach normales Echo, nichts nachgesendet", r == "RET=00 NUM=1 E:703:01" and [b[0] for b in s.bus] == [0x703], (r, s.bus))
    s.ack = False; h("write 0 2 0 710 02"); h("disconnect"); h("connect 5 800 500000"); h("filter 1 0 0 0")
    check("vor LOOPBACK=1 keine Alt-Echos", h("read 1 0").startswith("RET=10"))
    s.ack = True; h("setcfg 1=500000 17=80 18=15 3=1"); h("write 0 1 0 712 03"); r = h("read 3 300")
    check("offene Echos ueberleben Disconnect/Connect", r == "RET=00 NUM=3 F:710:02 F:711:02 E:712:03", r)
    s.ack = False; h("write 0 1 0 720 04"); h("close"); time.sleep(.05); h("open"); h("connect 5 800 500000"); h("setcfg 3=1")
    check("nach Close/Open keine Alt-Echos", h("read 1 50") == "RET=10 NUM=0", h("err")); h.end()

    def dauer():
        t = time.perf_counter(); h("write 0 1 0 730 05"); r = h("read 1 900"); return time.perf_counter() - t, "F:730" in r
    s, h = session(ack=False); a, b, c = dauer(), dauer(), dauer()
    check("stummer Bus: erst 500 ms, dann schnell", 0.45 < a[0] < 0.7 and b[0] < 0.15 and c[0] < 0.15 and a[1] and b[1] and c[1], (a, b, c))
    s.frame(0x300, b"\x01"); h("read 1 200"); a, b = dauer(), dauer()
    check("nach Empfang wieder volle Wartezeit", a[0] > 0.45 and b[0] < 0.15, (a, b))
    s.ack = True; h("write 0 1 0 731 06"); r = h("read 1 300"); s.ack = False; a = dauer()
    check("nach ACK wieder volle Wartezeit", r.endswith("E:731:06") and a[0] > 0.45, (r, a))
    h("setcfg 1=125000"); a = dauer(); check("nach Bitratenwechsel volle Wartezeit", a[0] > 0.45, a)
    h("disconnect"); h("connect 5 800 125000"); h("setcfg 3=1"); a = dauer(); check("Reconnect bleibt schnell", a[0] < 0.15, a); h.end()

    s, h = session(busoff=1); h("write 0 2 0 700 01"); r = h("read 2 900")
    check("Bus-Off: kein Frame als gesendet bestaetigt", "E:700" not in r and "F:700:01" in r, r); h.end()

    s, h = session(busoff=1)
    h("write 0 1 0 700 01"); h("read 1 600"); r = h("write 300 1 0 701 02")
    check("Bus-Off: Neustart und wieder sendebereit", len(s.inits) >= 2 and r == "RET=00 NUM=1", (s.inits, r)); h.end()

    for nm, kw in (("zerstueckelte Bytes", {"split": True}), ("Stoerbytes zwischen Rahmen", {"garbage": True})):
        s, h = session(**kw); h("write 0 1 0 714 01"); s.frame(0x77E, b"\x02")
        r = h("read 2 200"); check(nm, "E:714:01" in r and "R:77E:02" in r, r); h.end()

    s = Sim(ident=b"andersGer"); h = Host(s.name_); r = h("open"); check("falsche Kennung", r.startswith("RET=08"), r); h.end()
    s = Sim(proto=2); h = Host(s.name_); r = h("open"); check("falsche Protokollversion", r.startswith("RET=08"), r); h.end()
    s = Sim(mute=[0]); h = Host(s.name_); t = time.time(); r = h("open"); check("stummes Geraet: Fehler in < 1 s", r.startswith("RET=08") and time.time() - t < 1, r); h.end()

    s, h = session(mute=[]); s.mute = {8}; h("write 0 1 0 714 01"); time.sleep(.05); s.mute = set(); r = h("read 1 400")
    check("verlorene FIFO-Antwort wird wiederholt abgefragt", r == "RET=00 NUM=1 E:714:01", r); h.end()

    s, h = session(); s.kill = True; time.sleep(.05)
    check("abgezogen: Read -> 0x08", h("read 1 0").startswith("RET=08")); check("abgezogen: Write -> 0x08", h("write 0 1 0 1 00").startswith("RET=08"))
    check("abgezogen: VBATT -> 0x08", h("ioctl 3").startswith("RET=08")); h.end()

    s, h = session(); h("quit"); time.sleep(.1)
    check("Host endet ohne Close: Controller zurueckgesetzt", s.state == "reset", s.state)


def t_args():
    print("Parameter und Filter")
    s, h = session(filt=False)
    s.frame(0x123, b"\x01"); check("ohne Filter kein Empfang", h("read 1 50").startswith("RET=10"))
    h("filter 1 0 7FF 77E"); s.frame(0x77E, b"\x01"); s.frame(0x77F, b"\x02"); s.frame(0x77E, b"\x03", ext=True)
    r = h("read 3 50"); check("PASS-Filter genau", r.split()[2:] == ["R:77E:01"], r)
    r = h("filter 1 0 0 0"); h("filter 2 0 7FF 100"); s.frame(0x100, b"\x01"); s.frame(0x101, b"\x02")
    r = h("read 2 50"); check("BLOCK-Filter", r.split()[2:] == ["R:101:02"], r)
    check("Flow-Control-Filter abgelehnt", h("filter 3 0 0 0").startswith("RET=01"))
    check("StopFilter unbekannt", h("stopfilter 99") == "RET=16")
    check("StopFilter", h("stopfilter 1") == "RET=00")
    s.frame(0x102, b"", rtr=True); check("RTR ignoriert", h("read 1 50").startswith("RET=10"))
    check("0 Datenbytes", h("write 300 1 0 1 -") == "RET=00 NUM=1")
    check("9 Datenbytes abgelehnt", h("write 0 1 0 1 010203040506070809").startswith("RET=0A"))
    check("11-Bit-ID zu gross", h("write 0 1 0 800 00").startswith("RET=0A"))
    check("falsche ProtocolID", h("write 0 1 0 1 00 6").startswith("RET=15"))
    check("Periodic abgelehnt", h("periodic") == "RET=01")
    check("unbekannter Parameter", h("setcfg 99=1").startswith("RET=01"))
    h("disconnect"); check("Read ohne Kanal", h("read 1 0").startswith("RET=02")); h.end()
    s, h = session(loop=False); h("write 200 1 0 714 01"); check("ohne LOOPBACK kein Echo", h("read 1 50").startswith("RET=10")); h.end()


if __name__ == "__main__":
    t0 = time.time()
    for f in (t_odis, t_order, t_faults, t_args):
        try: f()
        except Exception as e: check(f.__name__ + " abgebrochen", False, repr(e))
    print("\n%d ok, %d Fehler, %.1f s" % (ok, bad, time.time() - t0))
    sys.exit(bool(bad))
