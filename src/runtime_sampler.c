/* Hang diagnosis on Windows: thread samples and a flip watchdog. From LittleBigPlanet 3 PC's src/runtime_sampler.c
 * (sethlikepie, Emre_exe), merge step L3, cut to these two parts as Ethan decided: their crash filter, host fault
 * handler, debug-register watch (LBP3_WATCH), 1 ms profiler and import tracing are not taken (probe.c's crash
 * handling, BB_WATCH_ADDR / LBPPC_WATCH_ADDR and LBPPC_PROFILE stay the only ones). Both parts are off unless
 * LBPPC_SAMPLE (LBP3_SAMPLE, the alias layer) is set:
 *   LBPPC_SAMPLE=<seconds>: every <seconds>, each other thread of the process is suspended and its RIP, frame-pointer
 *     chain and return addresses near RSP printed ("SAMPLE n begin/end"). Guest addresses as image offsets (g+0x...),
 *     host ones raw, or module+offset with LBPPC_SAMPLE_HOST=1.
 *   with it, the flip watchdog: LBPPC_HANG_SECONDS=<s> (default 8, 0 = off) without a completed VideoOut flip (once
 *     the game has flipped) writes hang_report.txt in the work directory: GPU state (bbgpu: timeline wait, queue
 *     trace, breadcrumbs) and every thread's stack with host frames; a second snapshot at 4x <s>; a flip re-arms it.
 * The Linux build has probe.c's SIGALRM watchdog instead (this file then does nothing). */
#include "runtime.h"
#include "gpu/lbp3gpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>

static uintptr_t image_lo, image_hi;
static DWORD sampler_tid;

/* The sampler formats into a buffer while the other thread is suspended and prints after resuming
 * it: that thread may hold the stdout, heap or environment lock (printf/LocalFree/getenv while it is
 * suspended deadlocked the sampler and, through stdout, the game). */
typedef struct { char text[4096]; size_t n; } LineBuf;
static void put(LineBuf *b, const char *fmt, ...) __attribute__((format(printf,2,3)));
static void put(LineBuf *b, const char *fmt, ...) {
    if (b->n>=sizeof(b->text)-1) return;
    va_list ap; va_start(ap,fmt);
    int w=vsnprintf(b->text+b->n,sizeof(b->text)-b->n,fmt,ap);
    va_end(ap);
    if (w>0) b->n+=(size_t)w;
    if (b->n>sizeof(b->text)-1) b->n=sizeof(b->text)-1;
}
static void print_address(LineBuf *b, uint64_t a) {
    if (a>=image_lo && a<image_hi) put(b," g+0x%llx",(unsigned long long)(a-image_lo));
    else put(b," %llx",(unsigned long long)a);
}
static int read_qword(uint64_t address, uint64_t *out) {
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery((void *)(uintptr_t)address,&info,sizeof(info)) || info.State!=MEM_COMMIT ||
        (info.Protect&(PAGE_NOACCESS|PAGE_GUARD)) || address+8>(uint64_t)(uintptr_t)info.BaseAddress+info.RegionSize) return 0;
    *out=*(volatile uint64_t *)(uintptr_t)address;
    return 1;
}
static void describe_host(uint64_t a, char *out, size_t size) {
    if (a>=image_lo && a<image_hi) { snprintf(out,size,"g+0x%llx",(unsigned long long)(a-image_lo)); return; }
    HMODULE m=NULL; char path[MAX_PATH]="";
    if (a>0x10000 && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,(LPCSTR)(uintptr_t)a,&m) &&
        m && GetModuleFileNameA(m,path,sizeof(path))) {
        const char *slash=strrchr(path,'\\');
        snprintf(out,size,"%s+0x%llx",slash ? slash+1 : path,(unsigned long long)(a-(uintptr_t)m));
    } else snprintf(out,size,"%llx",(unsigned long long)a);
}
static int is_code(uint64_t a) {
    if (a>=image_lo && a<image_hi) return 1;
    MEMORY_BASIC_INFORMATION info;
    return a>0x10000 && VirtualQuery((void *)(uintptr_t)a,&info,sizeof(info)) && info.State==MEM_COMMIT &&
           (info.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)) && info.Type==MEM_IMAGE;
}
/* One line per thread of this process except `skip`: RIP, frame-pointer chain and code addresses
 * found on the stack. Everything is read while the thread is suspended (VirtualQuery and plain
 * reads only: no locks); names and text are made after it runs again. host: also host frames
 * (module+offset) on the stack. */
static void dump_threads(FILE *out, int host, DWORD skip) {
    HANDLE snap=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
    if (snap==INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te={.dwSize=sizeof(te)};
    for (BOOL ok=Thread32First(snap,&te);ok;ok=Thread32Next(snap,&te)) {
        if (te.th32OwnerProcessID!=GetCurrentProcessId() || te.th32ThreadID==skip || te.th32ThreadID==GetCurrentThreadId()) continue;
        HANDLE t=OpenThread(THREAD_SUSPEND_RESUME|THREAD_GET_CONTEXT|THREAD_QUERY_INFORMATION,FALSE,te.th32ThreadID);
        if (!t) continue;
        /* CPU ms (user+kernel) this thread used since the previous sample: busy threads stand out. */
        double cpu_ms=-1;
        {
            enum { SLOTS=1024 };
            static DWORD ids[SLOTS]; static uint64_t last[SLOTS];
            FILETIME a,b,k,u;
            if (GetThreadTimes(t,&a,&b,&k,&u)) {
                uint64_t now=((uint64_t)k.dwHighDateTime<<32|k.dwLowDateTime)+((uint64_t)u.dwHighDateTime<<32|u.dwLowDateTime);
                unsigned slot=te.th32ThreadID%SLOTS;
                uint64_t prev=ids[slot]==te.th32ThreadID ? last[slot] : 0;
                ids[slot]=te.th32ThreadID; last[slot]=now;
                cpu_ms=(double)(now-prev)/1e4;
            }
        }
        wchar_t *wname=NULL;
        char name[64]="";
        if (SUCCEEDED(GetThreadDescription(t,&wname)) && wname) {
            WideCharToMultiByte(CP_UTF8,0,wname,-1,name,sizeof(name),NULL,NULL);
            LocalFree(wname);
        }
        for (char *p=name;*p;++p) if (*p=='\n' || *p=='\r') *p=' ';
        uint64_t rip=0, fps[24], stack[14];
        int nfp=0, nstack=0, got=0;
        if (SuspendThread(t)!=(DWORD)-1) {
            CONTEXT c={.ContextFlags=CONTEXT_CONTROL|CONTEXT_INTEGER};
            if (GetThreadContext(t,&c)) {
                got=1; rip=c.Rip;
                uint64_t fp=c.Rbp, ret;
                for (int i=0;i<24 && fp && !(fp&7);++i) {
                    uint64_t next;
                    if (!read_qword(fp+8,&ret) || !read_qword(fp,&next)) break;
                    fps[nfp++]=ret;
                    if (next<=fp) break;
                    fp=next;
                }
                /* Leaf or frame-pointer-less code: also guest (and host) return addresses near RSP. */
                for (int i=0;i<(host ? 1024 : 256) && nstack<(host ? 14 : 8);++i) {
                    uint64_t v;
                    if (!read_qword(c.Rsp+8*(uint64_t)i,&v)) break;
                    if ((v>=image_lo && v<image_hi) || (host && is_code(v))) stack[nstack++]=v;
                }
            }
            ResumeThread(t);
        }
        CloseHandle(t);
        if (!got) continue;
        LineBuf line; /* the sampler and the hang watchdog may both run */
        line.n=0;
        char where[160];
        put(&line,"  T%lu [%s] cpu %.0f ms rip",te.th32ThreadID,name,cpu_ms);
        if (host && !(rip>=image_lo && rip<image_hi)) { describe_host(rip,where,sizeof(where)); put(&line," %s",where); }
        else print_address(&line,rip);
        put(&line," | fp:");
        for (int i=0;i<nfp;++i) {
            if (host && !(fps[i]>=image_lo && fps[i]<image_hi) && is_code(fps[i])) { describe_host(fps[i],where,sizeof(where)); put(&line," %s",where); }
            else print_address(&line,fps[i]);
        }
        put(&line," | stack:");
        for (int i=0;i<nstack;++i) {
            if (stack[i]>=image_lo && stack[i]<image_hi) print_address(&line,stack[i]);
            else { describe_host(stack[i],where,sizeof(where)); put(&line," %s",where); }
        }
        put(&line,"\n");
        fputs(line.text,out);
    }
    CloseHandle(snap);
}
static void sample_once(unsigned round) {
    static int host=-1;
    if (host<0) { const char *e=getenv("LBPPC_SAMPLE_HOST"); host=e && *e && *e!='0'; }
    printf("SAMPLE %u begin\n",round);
    dump_threads(stdout,host,sampler_tid);
    printf("SAMPLE %u end\n",round);
    fflush(stdout);
}
static DWORD WINAPI sampler(void *arg) {
    DWORD period=(DWORD)(uintptr_t)arg;
    for (unsigned round=1;;++round) {
        Sleep(period*1000);
        sample_once(round);
    }
    return 0;
}
static void hang_report(double stalled_s, int snapshot, uint64_t flips) {
    static int file_started;
    fflush(stdout);
    FILE *out=fopen("hang_report.txt",file_started ? "a" : "w");
    file_started=1;
    if (!out) out=stderr;
    time_t now=time(NULL);
    char stamp[64]="?";
    strftime(stamp,sizeof(stamp),"%Y-%m-%d %H:%M:%S",localtime(&now));
    fprintf(out,"HANG: no VideoOut flip completed for %.1f s (snapshot %d) at %s; flips completed %llu, submitted by the guest %llu\n",
            stalled_s,snapshot,stamp,(unsigned long long)flips,(unsigned long long)lbp3gpu_flips_submitted());
    fflush(out);
    lbp3gpu_hang_report(out);
    fprintf(out,"HANG: threads (cpu = ms used since the previous snapshot):\n");
    fflush(out);
    dump_threads(out,1,0);
    fputc('\n',out);
    if (out!=stderr) fclose(out);
    fprintf(stderr,"HANG: no flip for %.1f s; report in hang_report.txt\n",stalled_s);
    fflush(stderr);
}
static DWORD WINAPI hang_watchdog(void *arg) {
    const ULONGLONG limit_ms=(ULONGLONG)(uintptr_t)arg*1000;
    uint64_t last=lbp3gpu_flips_done();
    ULONGLONG last_change=GetTickCount64();
    int snapshots=0;
    for (;;) {
        Sleep(250);
        const uint64_t flips=lbp3gpu_flips_done();
        const ULONGLONG now=GetTickCount64();
        if (flips!=last) {
            if (snapshots) { printf("Watchdog: flips resumed after %.1f s\n",(now-last_change)/1e3); fflush(stdout); }
            last=flips; last_change=now; snapshots=0;
            continue;
        }
        if (!flips) continue; /* not flipping yet (loading, shader compile at start) */
        const ULONGLONG stalled=now-last_change;
        if ((snapshots==0 && stalled>=limit_ms) || (snapshots==1 && stalled>=limit_ms*4)) {
            ++snapshots;
            hang_report(stalled/1e3,snapshots,flips);
        }
    }
    return 0;
}
void runtime_sampler_start(const void *image, uint64_t size) {
    image_lo=(uintptr_t)image; image_hi=image_lo+size;
    const char *env=getenv("LBPPC_SAMPLE");
    const int seconds=env ? atoi(env) : 0;
    if (seconds<=0) return;
    const char *hang=getenv("LBPPC_HANG_SECONDS");
    const int hang_seconds=hang && *hang ? atoi(hang) : 8;
    if (hang_seconds>0) {
        HANDLE h=CreateThread(NULL,0,hang_watchdog,(void *)(uintptr_t)hang_seconds,0,NULL);
        if (h) { SetThreadDescription(h,L"lbppc-watchdog"); CloseHandle(h); }
        printf("Runtime: hang watchdog: hang_report.txt after %d s without a flip (LBPPC_HANG_SECONDS)\n",hang_seconds);
    }
    HANDLE h=CreateThread(NULL,0,sampler,(void *)(uintptr_t)seconds,0,&sampler_tid);
    if (h) { SetThreadDescription(h,L"lbppc-sampler"); CloseHandle(h); }
    printf("Runtime: sampler every %d s (image %p, %llu bytes)\n",seconds,image,(unsigned long long)size);
    fflush(stdout);
}
#else
void runtime_sampler_start(const void *image, uint64_t size) { (void)image; (void)size; }
#endif
