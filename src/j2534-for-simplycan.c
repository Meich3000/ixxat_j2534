/* j2534-for-simplycan.c - 32-Bit-J2534-Treiber (04.04) fuer den IXXAT simplyCAN (USB 08D8:001D).
 *
 * Kette: ODIS -> VW D-PDU API -> PduProtocolLayer.J2534.exe -> DIESE DLL -> COM-Port -> simplyCAN.
 * Der VW-Layer macht ISO-TP/TP2.0 selbst; hier wird ausschliesslich rohes CAN (ProtocolID 5) bedient.
 * Eigene Implementierung des seriellen Protokolls, ohne HMS-DLL und ohne HMS-Treiber.
 *
 * Serieller Rahmen (beide Richtungen, little-endian, keine Pruefsumme):
 *     FE | Zaehler | 00 | Laenge | Nutzdaten
 *
 * Sendebestaetigung: Das Loopback-Echo wird erst erzeugt, wenn der Adapter "nichts mehr
 * ausstehend" meldet (Kommando 08, Bit 0), der Frame also wirklich auf dem Bus quittiert wurde.
 *
 * VW-Besonderheit (ODIS_ECHO=1, Standard): Der VW-Layer 36.0 ordnet Echos streng der Reihe nach
 * seiner Sendeliste zu und setzt die Liste nur beim Prozessstart zurueck. Fehlt ein Echo, scheitern
 * alle folgenden ("FATAL: PassThru TxDone ..."). Deshalb erhaelt auch ein NICHT zugestellter Frame
 * ein Echo, gekennzeichnet mit RxStatus-Bit 24, und offene Echos ueberleben Disconnect/Connect.
 * Mit ODIS_ECHO=0 gilt reines J2534-Verhalten: Echo nur fuer wirklich gesendete Frames.
 *
 * Einstellungen: optionale Werte im eigenen J2534-Schluessel
 *     HKLM\SOFTWARE\WOW6432Node\PassThruSupport.04.04\IXXAT simplyCAN
 *     Debug (DWORD, 1 = Protokoll), PORT (Text), VBATT_MV (DWORD), ODIS_ECHO (DWORD)
 *
 * Bau: src\build.bat (TinyCC 0.9.27).  Kommentare bewusst ohne Umlaute (ANSI/TinyCC).
 */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>

#define DLLEXP __declspec(dllexport)
#define STD    __stdcall
#define REG_KEY "SOFTWARE\\PassThruSupport.04.04\\IXXAT simplyCAN"   /* 32-Bit-Sicht */
#define LOG_MAX  (20*1024*1024)               /* groesseres Protokoll beim Oeffnen neu beginnen */
#define DLL_VERSION "j2534-for-simplycan 1.1.1"

/* ---- J2534-Fehlercodes ---- */
#define J_OK                     0x00
#define ERR_NOT_SUPPORTED        0x01
#define ERR_INVALID_CHANNEL_ID   0x02
#define ERR_INVALID_PROTOCOL_ID  0x03
#define ERR_NULL_PARAMETER       0x04
#define ERR_INVALID_IOCTL_VALUE  0x05
#define ERR_FAILED               0x07
#define ERR_DEVICE_NOT_CONNECTED 0x08
#define ERR_TIMEOUT              0x09
#define ERR_INVALID_MSG          0x0A
#define ERR_EXCEEDED_LIMIT       0x0C
#define ERR_DEVICE_IN_USE        0x0E
#define ERR_INVALID_IOCTL_ID     0x0F
#define ERR_BUFFER_EMPTY         0x10
#define ERR_BUFFER_FULL          0x11
#define ERR_BUFFER_OVERFLOW      0x12
#define ERR_CHANNEL_IN_USE       0x14
#define ERR_MSG_PROTOCOL_ID      0x15
#define ERR_INVALID_FILTER_ID    0x16
#define ERR_INVALID_BAUDRATE     0x19
#define ERR_INVALID_DEVICE_ID    0x1A

#define PROTO_CAN       5
#define FLAG_29BIT      0x100
#define FLAG_ID_BOTH    0x800
#define RX_TX_ECHO      0x01
#define RX_NOT_SENT     0x01000000UL          /* eigene Kennung: Echo eines nicht zugestellten Frames */

/* ---- simplyCAN ---- */
#define CMD_PROTO   0x00
#define CMD_INIT    0x01
#define CMD_START   0x02
#define CMD_STOP    0x03
#define CMD_RESET   0x04
#define CMD_FRAME   0x06
#define CMD_STATUS  0x07
#define CMD_TXFIFO  0x08
#define CMD_FWVER   0x0A
#define STS_BUSOFF  0x04
#define STS_ERROR   0x08
#define FIFO_LEER   100

#define CMD_TIMEOUT_MS   500     /* Antwort auf ein Kommando */
#define QUERY_TIMEOUT_MS 100     /* verlorene 08-Antwort */
#define TX_TIMEOUT_MS    500     /* Frame ohne ACK -> verwerfen statt spaeter senden */
#define TX_TIMEOUT_DEAD_MS 50    /* dito, solange der Bus nach einem ersten Fehlversuch stumm bleibt */
#define HOLD_MS          10      /* Empfang hoechstens so lange hinter das Echo stellen */
#define RECOVER_MS       250     /* Mindestabstand Bus-Off-Neustart */
#define BATCH            8
#define TXQ              64
#define RXQ              4096
#define HOLDQ            512
#define RXRESERVE        256    /* nur fuer Echos, damit Empfangslast keines verdraengt */
#define CARRYQ           256
#define MAXFILTER        10

typedef struct { unsigned long ProtocolID, RxStatus, TxFlags, Timestamp, DataSize, ExtraDataIndex; unsigned char Data[4128]; } PASSTHRU_MSG;
typedef struct { unsigned long Parameter, Value; } SCONFIG;
typedef struct { unsigned long NumOfParams; SCONFIG *ConfigPtr; } SCONFIG_LIST;
typedef struct { unsigned long id, ts; unsigned char ext, len, echo, lost, d[8]; } FRAME;
typedef struct { int used; unsigned long fid, type, mask, pat; unsigned char ext; } FILTER;

static CRITICAL_SECTION g_cs;
static HINSTANCE g_inst;
static HANDLE g_h = INVALID_HANDLE_VALUE;
static int    g_pipe;                         /* 1 = Testbetrieb ueber Named Pipe */
static char   g_err[200] = "no error";
static char   g_port[64], g_fw[16];
static unsigned long g_vbatt = 13000;
static int    g_log, g_odis = 1;
static char   g_logpath[MAX_PATH];

static unsigned char g_rb[8192]; static int g_rn;      /* serieller Empfangspuffer */
static unsigned char g_seq;
static int    g_rseq = -1;                    /* erwarteter Zaehler der Gegenseite */
static int    g_resp[16];                     /* Status je Kommando, -1 = keine Antwort */
static unsigned char g_rpay[16][64];
static unsigned int g_sts;

static int    g_chan;                         /* 1 = Kanal offen */
static unsigned long g_flags, g_rate, g_loop;
static int    g_running, g_busy;
static int    g_dead;                         /* 1 = zuletzt kein ACK und seither nichts empfangen */
static FRAME  g_tx[TXQ];   static int g_txh, g_txn;     /* wartet in der DLL */
static FRAME  g_fl[BATCH]; static int g_fln;            /* im Adapter, unbestaetigt */
static DWORD  g_flt, g_qt, g_rect; static int g_qout, g_needrec;
static FRAME  g_rx[RXQ];   static int g_rxh, g_rxn, g_rxovr;
static FRAME  g_hold[HOLDQ]; static int g_holdn;
static FILTER g_flt_tab[MAXFILTER]; static unsigned long g_nextfid = 1;
static FRAME  g_carry[CARRYQ]; static int g_carryn;      /* Echos ueber Disconnect hinweg */
static unsigned long g_written, g_confirmed, g_dropped, g_lastdrop;

/* ---- Hilfen ---- */
static void logf_(const char *fmt, ...){
    char b[400]; int n; DWORD w; HANDLE f; va_list a;
    if(!g_log) return;
    n = sprintf(b, "%10lu ", (unsigned long)GetTickCount());
    va_start(a, fmt); n += vsprintf(b + n, fmt, a); va_end(a);
    b[n++] = '\r'; b[n++] = '\n';
    f = CreateFileA(g_logpath, FILE_APPEND_DATA, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, 0, NULL);
    if(f != INVALID_HANDLE_VALUE){ WriteFile(f, b, n, &w, NULL); CloseHandle(f); }
}
static long fail(long code, const char *m){
    if(lstrcmpA(g_err,m)) logf_("FEHLER 0x%02lX %s", code, m);      /* Wiederholungen nicht fluten lassen */
    lstrcpynA(g_err, m, sizeof(g_err)); return code;
}

static unsigned long now_us(void){
    static LARGE_INTEGER f; LARGE_INTEGER c;
    if(!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (unsigned long)((c.QuadPart / f.QuadPart) * 1000000 + (c.QuadPart % f.QuadPart) * 1000000 / f.QuadPart);
}
static unsigned long rd32(const unsigned char *p){ return p[0] | ((unsigned long)p[1]<<8) | ((unsigned long)p[2]<<16) | ((unsigned long)p[3]<<24); }
static unsigned long be32(const unsigned char *p){ return ((unsigned long)p[0]<<24) | ((unsigned long)p[1]<<16) | ((unsigned long)p[2]<<8) | p[3]; }
static void wr32(unsigned char *p, unsigned long v){ p[0]=(unsigned char)v; p[1]=(unsigned char)(v>>8); p[2]=(unsigned char)(v>>16); p[3]=(unsigned char)(v>>24); }

/* ---- Port suchen: USB-ID 08D8:001D in der Registry, nur wenn der COM-Port gerade existiert ---- */
typedef LONG (WINAPI *pOpenKey)(HKEY,LPCSTR,DWORD,REGSAM,PHKEY);
typedef LONG (WINAPI *pEnumKey)(HKEY,DWORD,LPSTR,LPDWORD,LPDWORD,LPSTR,LPDWORD,PFILETIME);
typedef LONG (WINAPI *pEnumVal)(HKEY,DWORD,LPSTR,LPDWORD,LPDWORD,LPDWORD,LPBYTE,LPDWORD);
typedef LONG (WINAPI *pQueryVal)(HKEY,LPCSTR,LPDWORD,LPDWORD,LPBYTE,LPDWORD);
typedef LONG (WINAPI *pCloseKey)(HKEY);

static pOpenKey ok; static pEnumKey ek; static pEnumVal ev; static pQueryVal qv; static pCloseKey ck;
static int reg_init(void){                     /* TinyCC bringt keine Importe fuer advapi32 mit */
    HMODULE a = LoadLibraryA("advapi32.dll");
    if(!a) return 0;
    ok=(pOpenKey)GetProcAddress(a,"RegOpenKeyExA"); ek=(pEnumKey)GetProcAddress(a,"RegEnumKeyExA");
    ev=(pEnumVal)GetProcAddress(a,"RegEnumValueA"); qv=(pQueryVal)GetProcAddress(a,"RegQueryValueExA");
    ck=(pCloseKey)GetProcAddress(a,"RegCloseKey");
    return ok && ek && ev && qv && ck;
}

static int find_port(char *out, int cap){
    HKEY k, s, sc; DWORD i, j, n, t, vn; char inst[256], path[320], port[32], vname[256], val[64]; int hit = 0;
    if(!reg_init()) return 0;
    if(ok(HKEY_LOCAL_MACHINE,"SYSTEM\\CurrentControlSet\\Enum\\USB\\VID_08D8&PID_001D&MI_00",0,KEY_READ,&k)) return 0;
    if(ok(HKEY_LOCAL_MACHINE,"HARDWARE\\DEVICEMAP\\SERIALCOMM",0,KEY_READ,&sc)){ ck(k); return 0; }
    for(i=0; !hit; i++){
        n=sizeof(inst);
        if(ek(k,i,inst,&n,NULL,NULL,NULL,NULL)) break;
        lstrcpyA(path,inst); lstrcatA(path,"\\Device Parameters");
        if(ok(k,path,0,KEY_READ,&s)) continue;
        n=sizeof(port)-1; ZeroMemory(port,sizeof(port));
        t=qv(s,"PortName",NULL,NULL,(LPBYTE)port,&n); ck(s);
        if(t) continue;
        for(j=0; !hit; j++){
            vn=sizeof(vname); n=sizeof(val)-1; ZeroMemory(val,sizeof(val));
            if(ev(sc,j,vname,&vn,NULL,NULL,(LPBYTE)val,&n)) break;
            if(!lstrcmpiA(val,port)){ lstrcpynA(out,port,cap); hit=1; }
        }
    }
    ck(sc); ck(k);
    return hit;
}

static unsigned long reg_dword(HKEY k, const char *name, unsigned long def){
    DWORD v=0, t=0, n=sizeof(v);
    return (!qv(k,name,NULL,&t,(LPBYTE)&v,&n) && t==REG_DWORD && n==4) ? v : def;
}
/* Wird bei jedem PassThruOpen gelesen: Der Debug-Schalter wirkt ohne Neustart beim naechsten Verbinden. */
static void load_settings(void){
    HKEY k; DWORD n, t; char e[8];
    lstrcpyA(g_port,"auto"); g_vbatt=13000; g_odis=1; g_log=0;
    if(reg_init() && !ok(HKEY_LOCAL_MACHINE,REG_KEY,0,KEY_READ,&k)){
        g_log=reg_dword(k,"Debug",0); g_vbatt=reg_dword(k,"VBATT_MV",13000); g_odis=reg_dword(k,"ODIS_ECHO",1);
        n=sizeof(g_port)-1; t=0;
        if(qv(k,"PORT",NULL,&t,(LPBYTE)g_port,&n) || t!=REG_SZ) lstrcpyA(g_port,"auto"); else g_port[n]=0;
        ck(k);
    }
    /* Umgebungsvariablen nur fuer Tests */
    if(GetEnvironmentVariableA("SIMPLYCAN_PORT",g_logpath,sizeof(g_port))) lstrcpyA(g_port,g_logpath);
    if(GetEnvironmentVariableA("SIMPLYCAN_ODIS_ECHO",e,sizeof(e))) g_odis=(e[0]!='0');
    n=GetEnvironmentVariableA("PUBLIC",g_logpath,sizeof(g_logpath)-40);
    if(n && n<sizeof(g_logpath)-40) lstrcatA(g_logpath,"\\Documents\\"); else GetTempPathA(sizeof(g_logpath)-40,g_logpath);
    lstrcatA(g_logpath,"j2534-for-simplycan.log");
}
static void log_start(void){
    SYSTEMTIME s; WIN32_FILE_ATTRIBUTE_DATA a; char host[MAX_PATH], *p, *b;
    if(!g_log) return;
    if(GetFileAttributesExA(g_logpath,GetFileExInfoStandard,&a) && (a.nFileSizeHigh || a.nFileSizeLow>LOG_MAX)) DeleteFileA(g_logpath);
    GetModuleFileNameA(NULL,host,sizeof(host)); host[MAX_PATH-1]=0;
    for(b=p=host; *p; p++) if(*p=='\\') b=p+1;
    b[lstrlenA(b)>80?80:lstrlenA(b)]=0;
    GetLocalTime(&s);
    logf_("==== %04d-%02d-%02d %02d:%02d:%02d %s, Programm %s, Port %s, VBATT %lu, ODIS_ECHO %d",
          s.wYear,s.wMonth,s.wDay,s.wHour,s.wMinute,s.wSecond,DLL_VERSION,b,g_port,g_vbatt,g_odis);
}

/* ---- serielle Ebene ---- */
static void dev_lost(const char *why){
    if(g_h!=INVALID_HANDLE_VALUE){ CloseHandle(g_h); g_h=INVALID_HANDLE_VALUE; }
    g_running=0; g_dropped+=g_fln+g_txn; g_fln=g_txn=g_holdn=0; g_qout=0;
    fail(ERR_DEVICE_NOT_CONNECTED, why);
}
static int ser_write(const unsigned char *b, int n){
    DWORD w=0;
    if(g_h==INVALID_HANDLE_VALUE) return -1;
    if(!WriteFile(g_h,b,n,&w,NULL) || (int)w!=n){ dev_lost("simplyCAN: Schreiben auf COM-Port fehlgeschlagen"); return -1; }
    return 0;
}
static int frame_put(unsigned char *o, const unsigned char *p, int n){
    o[0]=0xFE; o[1]=g_seq++; o[2]=0; o[3]=(unsigned char)n; memcpy(o+4,p,n); return n+4;
}

static void rx_push(const FRAME *f){
    if(g_rxn>=(f->echo?RXQ:RXQ-RXRESERVE)){ g_rxovr=1; return; }
    g_rx[(g_rxh+g_rxn)%RXQ]=*f; g_rxn++;
}
static int filter_pass(const FRAME *f){
    int i, pass=0;
    for(i=0;i<MAXFILTER;i++) if(g_flt_tab[i].used && g_flt_tab[i].ext==f->ext && ((f->id & g_flt_tab[i].mask)==g_flt_tab[i].pat)){
        if(g_flt_tab[i].type==2) return 0;
        pass=1;
    }
    return pass;
}
static void hold_release(void){ int i; for(i=0;i<g_holdn;i++) rx_push(&g_hold[i]); g_holdn=0; }

/* Nicht zugestellte Frames abschliessen: erst die im Adapter, dann (all) die wartenden. */
static void fail_tx(int all){
    FRAME f; int n=g_fln, i;
    if(all) n+=g_txn;
    for(i=0;i<n;i++){
        if(i<g_fln) f=g_fl[i]; else { f=g_tx[g_txh]; g_txh=(g_txh+1)%TXQ; g_txn--; }
        f.echo=1; f.lost=1; f.ts=now_us();
        logf_("NICHT GESENDET %lX", f.id);
        if(g_loop && g_odis) rx_push(&f);
    }
    g_fln=0; g_dropped+=n;
    if(n) g_lastdrop=g_confirmed+g_dropped;
}
static void confirm_batch(void){
    int i;
    if(g_fln) g_dead=0;
    for(i=0;i<g_fln;i++){
        g_fl[i].echo=1; g_fl[i].ts=now_us();
        if(g_loop) rx_push(&g_fl[i]);
        g_confirmed++;
    }
    g_fln=0;
    hold_release();
}

static void handle(const unsigned char *p, int n){
    int c, k;
    if(n<1) return;
    c=p[0];
    if(c==CMD_FRAME){
        FRAME f; unsigned long id;
        g_dead=0;
        if(n<11 || (p[9]&0x80)) return;                 /* RTR kennt J2534-CAN nicht */
        k=p[9]; if(k>8) k=8; if(n<11+k) return;
        id=rd32(p+5); ZeroMemory(&f,sizeof(f));
        f.ext=(id&0x80000000UL)?1:0; f.id=id&0x1FFFFFFFUL; f.len=(unsigned char)k; f.ts=now_us(); memcpy(f.d,p+11,k);
        logf_("RX %lX%s [%d] %02X %02X %02X %02X %02X %02X %02X %02X", f.id, f.ext?"x":"", k, f.d[0],f.d[1],f.d[2],f.d[3],f.d[4],f.d[5],f.d[6],f.d[7]);
        if(!g_chan) return;
        if(!(g_flags&FLAG_ID_BOTH) && (f.ext != ((g_flags&FLAG_29BIT)?1:0))) return;
        if(!filter_pass(&f)) return;
        if(g_fln>0 && g_holdn<HOLDQ) g_hold[g_holdn++]=f; else rx_push(&f);
    } else if(c==CMD_STATUS && n>=4){
        unsigned int s=p[2]|(p[3]<<8);
        if(s!=g_sts) logf_("CAN-Status 0x%02X", s);
        g_sts=s;
        if((s&STS_BUSOFF) && g_running) g_needrec=1;
    } else if(c==CMD_TXFIFO && n>=5){
        g_qout=0;
        if(g_needrec) return;                           /* Bus-Off: leerer FIFO heisst nicht gesendet */
        if(!(p[4]&1) && (p[2]|(p[3]<<8))>=FIFO_LEER) confirm_batch();
        else if(GetTickCount()-g_flt>HOLD_MS) hold_release();
    } else if(c<16){
        k = n<64 ? n : 64;
        ZeroMemory(g_rpay[c],64); memcpy(g_rpay[c],p,k);
        g_resp[c] = (c>=CMD_INIT && c<=5) ? (n>2?p[2]:0xFF) : 0;
    }
}

static void pump_raw(void){
    DWORD avail, got; int n, i;
    for(;;){
        if(g_h==INVALID_HANDLE_VALUE) return;
        avail=0;
        if(g_pipe){ if(!PeekNamedPipe(g_h,NULL,0,NULL,&avail,NULL)){ dev_lost("Pipe geschlossen"); return; } }
        else { DWORD e; COMSTAT st; if(!ClearCommError(g_h,&e,&st)){ dev_lost("simplyCAN abgezogen"); return; } avail=st.cbInQue; }
        if(!avail) return;
        if(avail>sizeof(g_rb)-g_rn) avail=sizeof(g_rb)-g_rn;
        if(!ReadFile(g_h,g_rb+g_rn,avail,&got,NULL)){ dev_lost("simplyCAN: Lesen vom COM-Port fehlgeschlagen"); return; }
        if(!got) return;
        g_rn+=got; i=0;
        while(g_rn-i>=4){
            if(g_rb[i]!=0xFE){ i++; continue; }
            n=4+g_rb[i+3];
            if(g_rn-i<n) break;
            if(g_rseq>=0 && g_rb[i+1]!=(unsigned char)g_rseq) logf_("Zaehlersprung: erwartet %02X, ist %02X", g_rseq, g_rb[i+1]);
            g_rseq=(unsigned char)(g_rb[i+1]+1);
            handle(g_rb+i+4,n-4);
            i+=n;
        }
        if(i){ memmove(g_rb,g_rb+i,g_rn-i); g_rn-=i; }
    }
}

/* Kommando mit Antwort; Status 0 = ok, -1 = keine Antwort, sonst Geraetestatus */
static int cmd(const unsigned char *p, int n){
    unsigned char b[80]; DWORD t; int c=p[0];
    g_resp[c]=-1;
    if(ser_write(b,frame_put(b,p,n))) return -1;
    t=GetTickCount();
    while(g_resp[c]<0){
        pump_raw();
        if(g_h==INVALID_HANDLE_VALUE) return -1;
        if(g_resp[c]>=0) break;
        if(GetTickCount()-t>CMD_TIMEOUT_MS){ logf_("Kommando %02X ohne Antwort",c); return -1; }
        Sleep(1);
    }
    return g_resp[c];
}
static int cmd2(unsigned char c){ unsigned char p[2]; p[0]=c; p[1]=1; return cmd(p,2); }

static int rate_ok(unsigned long r){
    static const unsigned long ok[8]={10000,20000,50000,125000,250000,500000,800000,1000000}; int i;
    for(i=0;i<8;i++) if(ok[i]==r) return 1;
    return 0;
}
/* Controller (neu) starten: Reset -> Init -> Start. Leert die Sendepuffer des Adapters. */
static int can_start(unsigned long rate, int all){
    unsigned char p[4]; unsigned int k=rate/1000; int r;
    g_busy++; g_running=0;
    fail_tx(all); g_qout=0; g_needrec=0; hold_release();
    p[0]=CMD_INIT; p[1]=1; p[2]=(unsigned char)k; p[3]=(unsigned char)(k>>8);
    r=cmd2(CMD_RESET); if(!r) r=cmd(p,4); if(!r) r=cmd2(CMD_START);
    g_needrec=0; g_rect=GetTickCount();
    if(!r){ g_running=1; g_rate=rate; }
    g_busy--;
    logf_("CAN-Start %lu bit/s -> %d", rate, r);
    return r;
}

static void service(void){
    unsigned char b[BATCH*24+8], p[20]; int n=0; DWORD t=GetTickCount();
    if(g_busy || !g_running || g_h==INVALID_HANDLE_VALUE) return;
    if(g_needrec){
        if(t-g_rect<RECOVER_MS) return;
        fail(ERR_FAILED,"Bus-Off: Bitrate, Verdrahtung und Abschlusswiderstand pruefen");
        can_start(g_rate,0); return;
    }
    if(g_fln>0){
        if(t-g_flt>(DWORD)(g_dead?TX_TIMEOUT_DEAD_MS:TX_TIMEOUT_MS)){
            g_dead=1;
            fail(ERR_TIMEOUT,"Senden ohne ACK: kein Teilnehmer am CAN-Bus");
            can_start(g_rate,1); return;
        }
        if(g_qout && t-g_qt>QUERY_TIMEOUT_MS) g_qout=0;
        if(g_qout) return;
    } else {
        if(!g_txn) return;
        while(g_txn>0 && g_fln<BATCH){
            FRAME *f=&g_tx[g_txh];
            p[0]=CMD_FRAME; wr32(p+1,0); wr32(p+5,f->id|(f->ext?0x80000000UL:0)); p[9]=f->len; p[10]=1; memcpy(p+11,f->d,f->len);
            n+=frame_put(b+n,p,11+f->len);
            g_fl[g_fln++]=*f; g_txh=(g_txh+1)%TXQ; g_txn--;
            logf_("TX %lX%s [%d] %02X %02X %02X %02X %02X %02X %02X %02X", f->id, f->ext?"x":"", f->len, f->d[0],f->d[1],f->d[2],f->d[3],f->d[4],f->d[5],f->d[6],f->d[7]);
        }
        g_flt=t;
    }
    p[0]=CMD_TXFIFO; p[1]=1; n+=frame_put(b+n,p,2);
    g_qout=1; g_qt=t;
    ser_write(b,n);
}
static void pump(void){ pump_raw(); service(); }

/* ---- Geraet ---- */
static long do_open(unsigned long *pDev){
    char path[80]; unsigned char p[1]; COMMTIMEOUTS ct; int i;
    if(!pDev) return fail(ERR_NULL_PARAMETER,"PassThruOpen: pDeviceID fehlt");
    if(g_h!=INVALID_HANDLE_VALUE) return fail(ERR_DEVICE_IN_USE,"Geraet ist bereits geoeffnet");
    load_settings(); log_start();
    if(!g_port[0] || !lstrcmpiA(g_port,"auto"))
        if(!find_port(g_port,sizeof(g_port))) return fail(ERR_DEVICE_NOT_CONNECTED,"Kein simplyCAN (USB 08D8:001D) gefunden");
    g_pipe = (g_port[0]=='\\' && lstrlenA(g_port)>9 && g_port[4]=='p');
    if(g_pipe) lstrcpyA(path,g_port); else { lstrcpyA(path,"\\\\.\\"); lstrcatA(path,g_port); }
    g_h=CreateFileA(path,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    if(g_h==INVALID_HANDLE_VALUE)
        return fail(GetLastError()==ERROR_ACCESS_DENIED?ERR_DEVICE_IN_USE:ERR_DEVICE_NOT_CONNECTED,
                    "COM-Port des simplyCAN nicht verfuegbar (von anderem Programm belegt?)");
    if(!g_pipe){
        ZeroMemory(&ct,sizeof(ct)); ct.ReadIntervalTimeout=MAXDWORD; ct.WriteTotalTimeoutConstant=300;
        SetupComm(g_h,65536,16384); SetCommTimeouts(g_h,&ct);
        EscapeCommFunction(g_h,SETDTR); PurgeComm(g_h,PURGE_RXCLEAR|PURGE_TXCLEAR);
    }
    g_rn=0; g_seq=0; g_rseq=-1; g_chan=0; g_running=0; g_sts=0; g_fln=g_txn=g_txh=0; g_rxh=g_rxn=g_rxovr=0; g_holdn=0; g_qout=g_needrec=g_busy=g_dead=0;
    g_written=g_confirmed=g_dropped=g_lastdrop=0; g_carryn=0;
    p[0]=CMD_PROTO; i=cmd(p,1);
    if(i!=0 || g_rpay[CMD_PROTO][1]!=1 || memcmp(g_rpay[CMD_PROTO]+2,"simplyCAN",9)){
        if(g_h!=INVALID_HANDLE_VALUE){ CloseHandle(g_h); g_h=INVALID_HANDLE_VALUE; }
        return fail(ERR_DEVICE_NOT_CONNECTED,"Gegenstelle antwortet nicht als simplyCAN (Protokoll 1)");
    }
    p[0]=CMD_FWVER; g_fw[0]=0;
    if(!cmd(p,1)) sprintf(g_fw,"%x.%02x.%02x",g_rpay[CMD_FWVER][2],g_rpay[CMD_FWVER][3],g_rpay[CMD_FWVER][4]);
    cmd2(CMD_RESET);
    if(g_h==INVALID_HANDLE_VALUE) return ERR_DEVICE_NOT_CONNECTED;
    *pDev=1; logf_("offen: %s FW %s",g_port,g_fw);
    return J_OK;
}
static void chan_close(void){
    int i;
    fail_tx(1); hold_release();
    if(g_loop && g_odis) for(i=0;i<g_rxn && g_carryn<CARRYQ;i++) if(g_rx[(g_rxh+i)%RXQ].echo) g_carry[g_carryn++]=g_rx[(g_rxh+i)%RXQ];
    g_chan=0; g_running=0; g_holdn=0; g_rxn=0; g_qout=0; g_needrec=0;
    ZeroMemory(g_flt_tab,sizeof(g_flt_tab));
    if(g_h!=INVALID_HANDLE_VALUE) cmd2(CMD_RESET);
}
static long do_close(unsigned long dev){
    if(dev!=1) return fail(ERR_INVALID_DEVICE_ID,"unbekannte DeviceID");
    if(g_h==INVALID_HANDLE_VALUE) return fail(ERR_DEVICE_NOT_CONNECTED,"Geraet nicht offen");
    chan_close();
    logf_("zu: gesendet %lu, bestaetigt %lu, verworfen %lu",g_written,g_confirmed,g_dropped);
    if(g_h!=INVALID_HANDLE_VALUE){ if(!g_pipe) EscapeCommFunction(g_h,CLRDTR); CloseHandle(g_h); g_h=INVALID_HANDLE_VALUE; }
    return J_OK;
}
static long do_connect(unsigned long dev, unsigned long proto, unsigned long flags, unsigned long baud, unsigned long *pCh){
    int r;
    logf_("Connect proto=%lX flags=%lX baud=%lu",proto,flags,baud);
    if(!pCh) return fail(ERR_NULL_PARAMETER,"PassThruConnect: pChannelID fehlt");
    if(g_h==INVALID_HANDLE_VALUE) return fail(ERR_DEVICE_NOT_CONNECTED,"Geraet nicht offen");
    if(dev!=1) return fail(ERR_INVALID_DEVICE_ID,"unbekannte DeviceID");
    if(proto!=PROTO_CAN) return fail(ERR_INVALID_PROTOCOL_ID,"nur ProtocolID CAN (5) wird unterstuetzt");
    if(g_chan) return fail(ERR_CHANNEL_IN_USE,"CAN-Kanal ist bereits offen");
    if(!rate_ok(baud)) return fail(ERR_INVALID_BAUDRATE,"Bitrate vom simplyCAN nicht unterstuetzt");
    g_flags=flags; g_loop=0; g_rxh=g_rxn=g_rxovr=0; g_holdn=0; ZeroMemory(g_flt_tab,sizeof(g_flt_tab));
    r=can_start(baud,1);
    if(r) return fail(g_h==INVALID_HANDLE_VALUE?ERR_DEVICE_NOT_CONNECTED:ERR_FAILED,"CAN-Controller startet nicht");
    g_chan=1; *pCh=1;
    return J_OK;
}
static long chk(unsigned long ch){
    if(g_h==INVALID_HANDLE_VALUE) return fail(ERR_DEVICE_NOT_CONNECTED,"simplyCAN nicht verbunden");
    if(!g_chan || ch!=1) return fail(ERR_INVALID_CHANNEL_ID,"unbekannte ChannelID");
    return 0;
}

static long do_ioctl(unsigned long ch, unsigned long id, void *in, void *out){
    SCONFIG_LIST *l=(SCONFIG_LIST*)in; unsigned long i, rate, loop, v; long r; int bad=0;
    if(id==3){                                             /* READ_VBATT: Festwert, der simplyCAN misst nichts */
        if(!out) return fail(ERR_NULL_PARAMETER,"READ_VBATT ohne Ausgabezeiger");
        if(g_h==INVALID_HANDLE_VALUE) return fail(ERR_DEVICE_NOT_CONNECTED,"simplyCAN nicht verbunden");
        *(unsigned long*)out=g_vbatt; return J_OK;
    }
    if(id!=1 && id!=2 && id!=7 && id!=8 && id!=9 && id!=10){ logf_("Ioctl %lX nicht unterstuetzt",id); lstrcpyA(g_err,"Ioctl vom simplyCAN nicht unterstuetzt"); return ERR_NOT_SUPPORTED; }
    if((r=chk(ch))!=0) return r;
    switch(id){
    case 1:                                                /* GET_CONFIG */
        if(!l || !l->ConfigPtr) return fail(ERR_NULL_PARAMETER,"GET_CONFIG ohne Liste");
        for(i=0;i<l->NumOfParams;i++) switch(l->ConfigPtr[i].Parameter){
            case 0x01: l->ConfigPtr[i].Value=g_rate; break;
            case 0x03: l->ConfigPtr[i].Value=g_loop; break;
            default: bad=1;
        }
        return bad?fail(ERR_NOT_SUPPORTED,"GET_CONFIG: Parameter nicht unterstuetzt"):J_OK;
    case 2:                                                /* SET_CONFIG: erst alles pruefen, dann anwenden */
        if(!l || !l->ConfigPtr) return fail(ERR_NULL_PARAMETER,"SET_CONFIG ohne Liste");
        rate=g_rate; loop=g_loop;
        for(i=0;i<l->NumOfParams;i++){
            v=l->ConfigPtr[i].Value;
            logf_("SET_CONFIG %lX=%lu",l->ConfigPtr[i].Parameter,v);
            switch(l->ConfigPtr[i].Parameter){
            case 0x01: if(!rate_ok(v)) return fail(ERR_INVALID_IOCTL_VALUE,"Bitrate vom simplyCAN nicht unterstuetzt"); rate=v; break;
            case 0x03: if(v>1) return fail(ERR_INVALID_IOCTL_VALUE,"LOOPBACK nur 0 oder 1"); loop=v; break;
            case 0x17: case 0x18: break;                   /* Abtastpunkt/SJW: im Adapter fest, Vorgabe wird ignoriert */
            default: return fail(ERR_NOT_SUPPORTED,"SET_CONFIG: Parameter nicht unterstuetzt");
            }
        }
        g_loop=loop; if(rate!=g_rate) g_dead=0;
        if(loop){ for(i=0;i<(unsigned long)g_carryn;i++) rx_push(&g_carry[i]); g_carryn=0; }
        if(rate!=g_rate && can_start(rate,1)) return fail(ERR_FAILED,"Bitratenwechsel fehlgeschlagen");
        return J_OK;
    case 7:                                                /* CLEAR_TX_BUFFER */
        if((g_fln||g_txn) && can_start(g_rate,1)) return fail(ERR_FAILED,"Sendepuffer nicht geleert");
        return J_OK;
    case 8: pump_raw(); g_rxn=0; g_holdn=0; g_rxovr=0; return J_OK;
    case 9: return J_OK;                                   /* keine periodischen Nachrichten vorhanden */
    case 10: ZeroMemory(g_flt_tab,sizeof(g_flt_tab)); return J_OK;
    }
    return ERR_NOT_SUPPORTED;
}

static long do_filter(unsigned long ch, unsigned long type, PASSTHRU_MSG *m, PASSTHRU_MSG *p, unsigned long *pId){
    int i; long r;
    if((r=chk(ch))!=0) return r;
    if(!m || !p || !pId) return fail(ERR_NULL_PARAMETER,"Filter: Zeiger fehlt");
    if(type!=1 && type!=2) return fail(ERR_NOT_SUPPORTED,"Filter: nur PASS und BLOCK auf rohem CAN");
    if(m->ProtocolID!=PROTO_CAN || p->ProtocolID!=PROTO_CAN) return fail(ERR_MSG_PROTOCOL_ID,"Filter: falsche ProtocolID");
    if(m->DataSize<4 || p->DataSize<4) return fail(ERR_INVALID_MSG,"Filter: mindestens 4 Byte CAN-ID");
    if(m->DataSize>4) for(i=4;i<(int)m->DataSize && i<12;i++) if(m->Data[i]) return fail(ERR_NOT_SUPPORTED,"Filter auf Nutzdaten nicht unterstuetzt");
    for(i=0;i<MAXFILTER;i++) if(!g_flt_tab[i].used){
        FILTER *f=&g_flt_tab[i];
        f->used=1; f->fid=g_nextfid++; f->type=type; f->mask=be32(m->Data); f->pat=be32(p->Data)&f->mask; f->ext=(p->TxFlags&FLAG_29BIT)?1:0;
        *pId=f->fid; logf_("Filter %lu Typ %lu Maske %lX Muster %lX ext %d",f->fid,type,f->mask,f->pat,f->ext);
        return J_OK;
    }
    return fail(ERR_EXCEEDED_LIMIT,"hoechstens 10 Filter");
}

/* ---- Exporte ---- */
#define LOCKED(call) { long r_; EnterCriticalSection(&g_cs); r_=(call); LeaveCriticalSection(&g_cs); return r_; }

DLLEXP long STD PassThruOpen(void *pName, unsigned long *pDeviceID){ (void)pName; LOCKED(do_open(pDeviceID)) }
DLLEXP long STD PassThruClose(unsigned long DeviceID) LOCKED(do_close(DeviceID))
DLLEXP long STD PassThruConnect(unsigned long DeviceID, unsigned long ProtocolID, unsigned long Flags, unsigned long BaudRate, unsigned long *pChannelID)
    LOCKED(do_connect(DeviceID,ProtocolID,Flags,BaudRate,pChannelID))
static long do_disconnect(unsigned long ch){ long r=chk(ch); if(r) return r; chan_close(); return J_OK; }
DLLEXP long STD PassThruDisconnect(unsigned long ChannelID) LOCKED(do_disconnect(ChannelID))

DLLEXP long STD PassThruReadMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg, unsigned long *pNumMsgs, unsigned long Timeout){
    unsigned long want, got=0; DWORD t0=GetTickCount(); long r; int ovr=0;
    if(!pMsg || !pNumMsgs) return fail(ERR_NULL_PARAMETER,"ReadMsgs: Zeiger fehlt");
    want=*pNumMsgs; *pNumMsgs=0;
    for(;;){
        EnterCriticalSection(&g_cs);
        r=chk(ChannelID);
        if(!r){
            pump();
            while(got<want && g_rxn>0){
                FRAME *f=&g_rx[g_rxh]; PASSTHRU_MSG *m=&pMsg[got++];
                ZeroMemory(m,sizeof(*m));
                m->ProtocolID=PROTO_CAN; m->RxStatus=(f->echo?RX_TX_ECHO:0)|(f->lost?RX_NOT_SENT:0)|(f->ext?FLAG_29BIT:0); m->Timestamp=f->ts;
                m->DataSize=4+f->len; m->ExtraDataIndex=f->echo?0:m->DataSize;
                m->Data[0]=(unsigned char)(f->id>>24); m->Data[1]=(unsigned char)(f->id>>16); m->Data[2]=(unsigned char)(f->id>>8); m->Data[3]=(unsigned char)f->id;
                memcpy(m->Data+4,f->d,f->len);
                g_rxh=(g_rxh+1)%RXQ; g_rxn--;
            }
            if(g_rxovr){ ovr=1; g_rxovr=0; }
            if(!got && g_h==INVALID_HANDLE_VALUE) r=ERR_DEVICE_NOT_CONNECTED;
        }
        LeaveCriticalSection(&g_cs);
        if(r || ovr || got>=want || GetTickCount()-t0>=Timeout) break;
        Sleep(1);
    }
    *pNumMsgs=got;
    if(r) return got?J_OK:r;
    if(ovr) return fail(ERR_BUFFER_OVERFLOW,"Empfangspuffer uebergelaufen");
    if(!got) return ERR_BUFFER_EMPTY;
    return (got<want && Timeout)?ERR_TIMEOUT:J_OK;
}

static long put_tx(PASSTHRU_MSG *m){
    FRAME f;
    if(m->ProtocolID!=PROTO_CAN) return fail(ERR_MSG_PROTOCOL_ID,"WriteMsgs: falsche ProtocolID");
    if(m->DataSize<4 || m->DataSize>12) return fail(ERR_INVALID_MSG,"WriteMsgs: 4 bis 12 Byte erwartet");
    ZeroMemory(&f,sizeof(f));
    f.id=be32(m->Data); f.ext=(m->TxFlags&FLAG_29BIT)?1:0; f.len=(unsigned char)(m->DataSize-4); memcpy(f.d,m->Data+4,f.len);
    if(f.id>(f.ext?0x1FFFFFFFUL:0x7FFUL)) return fail(ERR_INVALID_MSG,"WriteMsgs: CAN-ID ausserhalb des Bereichs");
    if(!(g_flags&FLAG_ID_BOTH) && f.ext!=((g_flags&FLAG_29BIT)?1:0)) return fail(ERR_INVALID_MSG,"WriteMsgs: ID-Laenge passt nicht zum Kanal");
    if(g_txn>=TXQ) return fail(ERR_BUFFER_FULL,"Sendepuffer voll");
    g_tx[(g_txh+g_txn)%TXQ]=f; g_txn++; g_written++;
    return J_OK;
}
DLLEXP long STD PassThruWriteMsgs(unsigned long ChannelID, PASSTHRU_MSG *pMsg, unsigned long *pNumMsgs, unsigned long Timeout){
    unsigned long n, i=0, goal=0, first=0; DWORD t0=GetTickCount(); long r; int done;
    if(!pMsg || !pNumMsgs) return fail(ERR_NULL_PARAMETER,"WriteMsgs: Zeiger fehlt");
    n=*pNumMsgs; *pNumMsgs=0;
    for(;;){
        EnterCriticalSection(&g_cs);
        r=chk(ChannelID);
        if(!r){
            pump();
            if(!i) first=g_written;
            while(i<n && !(r=put_tx(&pMsg[i]))) i++;
            goal=g_written;
            service();
            if(r==ERR_BUFFER_FULL && Timeout && GetTickCount()-t0<Timeout) r=0;   /* warten, bis Platz ist */
            if(g_h==INVALID_HANDLE_VALUE) r=ERR_DEVICE_NOT_CONNECTED;
        }
        LeaveCriticalSection(&g_cs);
        if(r || i>=n || !Timeout) break;
        Sleep(1);
    }
    *pNumMsgs=i;
    if(r || !Timeout) return r;
    for(;;){                                               /* Timeout > 0: auf Bestaetigung vom Bus warten */
        EnterCriticalSection(&g_cs);
        pump(); r=chk(ChannelID);
        done=(g_confirmed+g_dropped>=goal);
        if(!r && g_lastdrop>first) r=ERR_TIMEOUT;
        LeaveCriticalSection(&g_cs);
        if(r || done) return r;
        if(GetTickCount()-t0>=Timeout) return ERR_TIMEOUT;
        Sleep(1);
    }
}

DLLEXP long STD PassThruStartMsgFilter(unsigned long ChannelID, unsigned long FilterType, PASSTHRU_MSG *pMask, PASSTHRU_MSG *pPattern, PASSTHRU_MSG *pFlow, unsigned long *pFilterID)
    { (void)pFlow; LOCKED(do_filter(ChannelID,FilterType,pMask,pPattern,pFilterID)) }
static long do_stopfilter(unsigned long ch, unsigned long id){
    int i; long r=chk(ch); if(r) return r;
    for(i=0;i<MAXFILTER;i++) if(g_flt_tab[i].used && g_flt_tab[i].fid==id){ g_flt_tab[i].used=0; return J_OK; }
    return fail(ERR_INVALID_FILTER_ID,"unbekannte FilterID");
}
DLLEXP long STD PassThruStopMsgFilter(unsigned long ChannelID, unsigned long FilterID) LOCKED(do_stopfilter(ChannelID,FilterID))
DLLEXP long STD PassThruIoctl(unsigned long ChannelID, unsigned long IoctlID, void *pInput, void *pOutput) LOCKED(do_ioctl(ChannelID,IoctlID,pInput,pOutput))

/* Nicht vorhandene Faehigkeiten werden ehrlich abgelehnt statt still quittiert. */
DLLEXP long STD PassThruSetProgrammingVoltage(unsigned long d, unsigned long pin, unsigned long v){ (void)d;(void)pin;(void)v; return ERR_NOT_SUPPORTED; }
DLLEXP long STD PassThruStartPeriodicMsg(unsigned long c, PASSTHRU_MSG *m, unsigned long *id, unsigned long t){ (void)c;(void)m;(void)id;(void)t; return ERR_NOT_SUPPORTED; }
DLLEXP long STD PassThruStopPeriodicMsg(unsigned long c, unsigned long id){ (void)c;(void)id; return ERR_NOT_SUPPORTED; }

DLLEXP long STD PassThruReadVersion(unsigned long DeviceID, char *pFirmware, char *pDll, char *pApi){
    (void)DeviceID;
    if(!pFirmware || !pDll || !pApi) return ERR_NULL_PARAMETER;
    if(g_h==INVALID_HANDLE_VALUE) return ERR_DEVICE_NOT_CONNECTED;
    sprintf(pFirmware,"simplyCAN %s",g_fw); lstrcpyA(pDll,DLL_VERSION); lstrcpyA(pApi,"04.04");
    return J_OK;
}
DLLEXP long STD PassThruGetLastError(char *p){ if(!p) return ERR_NULL_PARAMETER; lstrcpynA(p,g_err,80); return J_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID rsv){
    (void)rsv;
    if(reason==DLL_PROCESS_ATTACH){ g_inst=h; InitializeCriticalSection(&g_cs); }
    else if(reason==DLL_PROCESS_DETACH){
        /* Host endet ohne PassThruClose: Controller stilllegen, damit er nicht am Bus weiterquittiert. */
        if(g_h!=INVALID_HANDLE_VALUE){ unsigned char p[2], b[8]; DWORD w; p[0]=CMD_RESET; p[1]=1; WriteFile(g_h,b,frame_put(b,p,2),&w,NULL); CloseHandle(g_h); g_h=INVALID_HANDLE_VALUE; }
    }
    return TRUE;
}
