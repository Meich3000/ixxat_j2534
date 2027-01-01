/* j2534_cli.c - 32-Bit-Testhost: laedt die DLL wie der VW-Layer und fuehrt Befehle von stdin aus.
 * Start: j2534_cli.exe <dll>   Befehle siehe main(). Jede Zeile liefert genau eine Ergebniszeile. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned long U;
typedef struct { U ProtocolID, RxStatus, TxFlags, Timestamp, DataSize, Extra; unsigned char Data[4128]; } MSG_;
typedef struct { U p, v; } CFG; typedef struct { U n; CFG *c; } CFGL;
typedef long (__stdcall *F1)(U); typedef long (__stdcall *F2)(void*,void*); typedef long (__stdcall *F2u)(U,U);
typedef long (__stdcall *F4)(U,void*,void*,U); typedef long (__stdcall *FI)(U,U,void*,void*);
typedef long (__stdcall *F5)(U,U,U,U,U*); typedef long (__stdcall *F6)(U,U,void*,void*,void*,U*);
typedef long (__stdcall *FV)(U,char*,char*,char*); typedef long (__stdcall *FE)(char*);
static const char *N[14]={"PassThruOpen","PassThruClose","PassThruConnect","PassThruDisconnect","PassThruReadMsgs","PassThruWriteMsgs","PassThruStartPeriodicMsg","PassThruStopPeriodicMsg","PassThruStartMsgFilter","PassThruStopMsgFilter","PassThruSetProgrammingVoltage","PassThruReadVersion","PassThruGetLastError","PassThruIoctl"};
static FARPROC P[14]; static MSG_ M[256];
static int hex(const char *s, unsigned char *o){ int n=0; unsigned v; while(s[0]&&s[1]&&sscanf(s,"%2x",&v)==1){ o[n++]=(unsigned char)v; s+=2; } return n; }
static void mk(MSG_ *m, U proto, U id, U ext, const char *h){ int n; memset(m,0,sizeof(*m)); m->ProtocolID=proto; m->TxFlags=ext?0x100:0; m->Data[0]=id>>24; m->Data[1]=id>>16; m->Data[2]=id>>8; m->Data[3]=id; n=(h&&h[0]!='-')?hex(h,m->Data+4):0; m->DataSize=4+n; }
int main(int c, char **v){
    HMODULE h; char l[2000], a[40], s[1600]; int i; U dev=0, ch=0; long r;
    setvbuf(stdout,NULL,_IONBF,0);
    if(GetEnvironmentVariableA("SIMPLYCAN_TEST_HKLM",l,sizeof(l))){   /* HKLM auf einen HKCU-Zweig umleiten (test_setup.py) */
        HMODULE ad=LoadLibraryA("advapi32.dll"); HKEY k;
        if(((LONG (WINAPI*)(HKEY,LPCSTR,PHKEY))GetProcAddress(ad,"RegOpenKeyA"))(HKEY_CURRENT_USER,l,&k)) return 2;
        ((LONG (WINAPI*)(HKEY,HKEY))GetProcAddress(ad,"RegOverridePredefKey"))(HKEY_LOCAL_MACHINE,k);
    }
    h=LoadLibraryA(v[1]); if(!h){ printf("LOAD FEHLER %lu\n",GetLastError()); return 1; }
    for(i=0;i<14;i++) if(!(P[i]=GetProcAddress(h,N[i]))){ printf("EXPORT FEHLT %s\n",N[i]); return 1; }
    printf("LOAD OK 14\n");
    while(fgets(l,sizeof(l),stdin)){
        U x1=0,x2=0,x3=0,x4=0,n; a[0]=s[0]=0; sscanf(l,"%39s",a);
        if(!strcmp(a,"open")){ r=((F2)P[0])("",&dev); printf("RET=%02lX DEV=%lu\n",r,dev); }
        else if(!strcmp(a,"close")){ r=((F1)P[1])(dev); printf("RET=%02lX\n",r); }
        else if(!strcmp(a,"connect")){ sscanf(l,"%*s %lx %lx %lu",&x1,&x2,&x3); n=0; r=((F5)P[2])(dev,x1,x2,x3,&n); if(!r) ch=n; printf("RET=%02lX CH=%lu\n",r,n); }
        else if(!strcmp(a,"disconnect")){ r=((F1)P[3])(ch); printf("RET=%02lX\n",r); }
        else if(!strcmp(a,"filter")){ sscanf(l,"%*s %lu %lu %lx %lx",&x1,&x2,&x3,&x4); mk(&M[0],5,x3,x2,NULL); mk(&M[1],5,x4,x2,NULL); n=0; r=((F6)P[8])(ch,x1,&M[0],&M[1],NULL,&n); printf("RET=%02lX ID=%lu\n",r,n); }
        else if(!strcmp(a,"stopfilter")){ sscanf(l,"%*s %lu",&x1); r=((F2u)P[9])(ch,x1); printf("RET=%02lX\n",r); }
        else if(!strcmp(a,"write")){ /* write <timeout> <anzahl> <ext> <id> <hex|-> [proto] */ x4=5; n=1; sscanf(l,"%*s %lu %lu %lu %lx %1500s %lx",&x1,&n,&x2,&x3,s,&x4); if(n>256)n=256; for(i=0;i<(int)n;i++) mk(&M[i],x4,x3+i,x2,s); r=((F4)P[5])(ch,M,&n,x1); printf("RET=%02lX NUM=%lu\n",r,n); }
        else if(!strcmp(a,"read")){ sscanf(l,"%*s %lu %lu",&n,&x1); if(n>256)n=256; r=((F4)P[4])(ch,M,&n,x1); printf("RET=%02lX NUM=%lu",r,n);
            for(i=0;i<(int)n;i++){ int k; printf(" %s%s:%lX:",M[i].RxStatus&1?(M[i].RxStatus&0x1000000?"F":"E"):"R",M[i].RxStatus&0x100?"x":"",((U)M[i].Data[0]<<24)|((U)M[i].Data[1]<<16)|((U)M[i].Data[2]<<8)|M[i].Data[3]); for(k=4;k<(int)M[i].DataSize;k++) printf("%02X",M[i].Data[k]); } printf("\n"); }
        else if(!strcmp(a,"setcfg")||!strcmp(a,"getcfg")){ CFG cf[8]; CFGL cl; char *t=strtok(l," \r\n"); cl.n=0; cl.c=cf; while((t=strtok(NULL," \r\n"))&&cl.n<8){ cf[cl.n].v=0; sscanf(t,"%lx=%lu",&cf[cl.n].p,&cf[cl.n].v); cl.n++; } r=((FI)P[13])(ch,a[0]=='s'?2:1,&cl,NULL); printf("RET=%02lX",r); for(i=0;i<(int)cl.n;i++) printf(" %lX=%lu",cf[i].p,cf[i].v); printf("\n"); }
        else if(!strcmp(a,"ioctl")){ sscanf(l,"%*s %lx",&x1); x2=0xDEADBEEF; r=((FI)P[13])(x1==3?dev:ch,x1,NULL,&x2); printf("RET=%02lX OUT=%lu\n",r,x2); }
        else if(!strcmp(a,"version")){ char f[80],d[80],p[80]; f[0]=d[0]=p[0]=0; r=((FV)P[11])(dev,f,d,p); printf("RET=%02lX FW=%s DLL=%s API=%s\n",r,f,d,p); }
        else if(!strcmp(a,"err")){ ((FE)P[12])(s); printf("ERR=%s\n",s); }
        else if(!strcmp(a,"periodic")){ r=((F4)P[6])(ch,M,&n,100); printf("RET=%02lX\n",r); }
        else if(!strcmp(a,"rtt")){ /* rtt <n>: Frame senden, auf eigenes Echo warten */ LARGE_INTEGER f,t0,t1; double mx=0,sum=0; int ok=0; sscanf(l,"%*s %lu",&x1); QueryPerformanceFrequency(&f);
            for(i=0;i<(int)x1;i++){ DWORD g=GetTickCount(); mk(&M[0],5,0x700,0,"023E805555555555"); n=1; QueryPerformanceCounter(&t0); ((F4)P[5])(ch,M,&n,0); for(;;){ n=1; if(!((F4)P[4])(ch,&M[1],&n,0)&&n&&(M[1].RxStatus&1)){ double d; QueryPerformanceCounter(&t1); d=(double)(t1.QuadPart-t0.QuadPart)*1000.0/(double)f.QuadPart; sum+=d; if(d>mx)mx=d; ok++; break; } if(GetTickCount()-g>300) break; } }
            printf("N=%d MITTEL=%.3f MAX=%.3f\n",ok,ok?sum/ok:0.0,mx); }
        else if(!strcmp(a,"quit")) { printf("ENDE\n"); return 0; }   /* ohne PassThruClose: DllMain muss aufraeumen */
        else printf("?\n");
    }
    return 0;
}
