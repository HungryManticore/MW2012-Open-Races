/*
 * OpenRaces.asi - Need for Speed: Most Wanted (2012), NFS13.exe v1.4.0.0
 *
 *  - Opponent randomizer: every AI racer gets a random car (and paint) from the
 *    player's car class. Most Wanted races are left alone.
 *  - Open races: every car can run every event (map + free roam). Parts are only
 *    awarded when the event is run in one of its original cars; EasyDrive, part
 *    unlocks and the "NEW" badge keep using the original per-car event lists.
 *
 * Key hook points (game addresses, v1.4.0.0):
 *   0x00595B60  SetSlotVehicle(slot, id, livery, flag)   - opponent car assignment
 *   0x0057BC70  vehicle bundle loader                    - version check only
 *   0x006CC9A1  racer setup (racer record car id)        - random car chosen here, before the racer is configured
 *   0x0075C3D1 / 0x0075C497  race car preloader lists    - original opponents replaced, so they are not loaded too
 *   0x00850EAB  race intro AddRaceCar item, car id read   - opponents named by car id mapped to the new cars
 *   0x006E65E0  post-event awards                        - part rewards filter
 *   0x006ECD70  car's own event list (max 10)            - replaced, original lists
 *   0x006ECA10  event/car membership                     - EasyDrive Races caller gets original lists
 *   0x00702710  car event state ("NEW" flag)             - flag recomputed
 *   0x0074A600  free-roam event markers (20 slots)       - filled with the nearest events
 *   0x00755220  marker update                            - rebuilt only when a nearer event comes into range
 */
typedef unsigned long DWORD; typedef int BOOL; typedef void* HANDLE; typedef unsigned long SIZE_T;
typedef unsigned char BYTE;
#define API __declspec(dllimport) __stdcall
API DWORD GetModuleFileNameA(HANDLE,char*,DWORD);
API HANDLE CreateThread(void*,SIZE_T,DWORD(__stdcall*)(void*),void*,DWORD,DWORD*);
API void Sleep(DWORD); API DWORD GetTickCount(void);
API HANDLE CreateFileA(const char*,DWORD,DWORD,void*,DWORD,DWORD,HANDLE);
API BOOL WriteFile(HANDLE,const void*,DWORD,DWORD*,void*); API BOOL FlushFileBuffers(HANDLE);
API BOOL VirtualProtect(void*,SIZE_T,DWORD,DWORD*); API void* VirtualAlloc(void*,SIZE_T,DWORD,DWORD);
API BOOL FlushInstructionCache(HANDLE,const void*,SIZE_T); API HANDLE GetCurrentProcess(void);
API unsigned GetPrivateProfileIntA(const char*,const char*,int,const char*);
API BOOL QueryPerformanceCounter(long long*); API BOOL QueryPerformanceFrequency(long long*);
API void* AddVectoredExceptionHandler(unsigned long,long(__stdcall*)(void*));
typedef struct { void* BaseAddress; void* AllocationBase; DWORD AllocationProtect; SIZE_T RegionSize; DWORD State; DWORD Protect; DWORD Type; } MBI;
API SIZE_T VirtualQuery(const void*,MBI*,SIZE_T);
#ifdef SAMPLER
API DWORD GetCurrentThreadId(void); API HANDLE OpenThread(DWORD,BOOL,DWORD); API DWORD SuspendThread(HANDLE);
API DWORD ResumeThread(HANDLE); API BOOL GetThreadContext(HANDLE,void*); API BOOL SwitchToThread(void);
#endif
__declspec(dllimport) int __cdecl wsprintfA(char*,const char*,...);

int _fltused=0;
#include "cars.h"
#define NCARS ((int)(sizeof(kCars)/sizeof(kCars[0])))

#define LOAD_ADDR 0x0057BC70
static const BYTE kExpected[16]={0x81,0xEC,0x38,0x03,0x00,0x00,0x8B,0x94,0x24,0x44,0x03,0x00,0x00,0x53,0x55,0x56};

static HANDLE g_self, g_log=(HANDLE)-1;
static char g_dir[520];
static int g_enabled=1, g_noDupes=1, g_avoidPlayer=1, g_logOn=1, g_skipMW=1, g_paint=1;
/* Generic paint colours the game itself puts on AI racers of many different cars. */
static const int kPaints[]={1197606,1197607,1197608,1197609,1197610,1197611,1197612,1197613,1197614,1197615,1197616,1197617,
                            1454600,1454601,1454602,1454603,1454604,1454605,1454606,1454607,1454608};
#define NPAINTS ((int)(sizeof(kPaints)/sizeof(kPaints[0])))
static int g_playerId=0;
static DWORD g_t0=0;
static int g_seqFixOn=1, g_lastIntroFrom=0, g_lastIntroTo=0;
static int g_used[64]; static int g_nUsed=0; static DWORD g_lastPick=0;
static unsigned g_rng=0x9E3779B9u;

typedef int (__fastcall *LoadFn)(void*,void*,int,int,int,int,int);
typedef int (__fastcall *SetSlotFn)(void*,void*,int,int,int,int);
typedef BYTE (__fastcall *Fn1)(void*,void*,int);
static SetSlotFn g_origSet;

#define SET_ADDR 0x00595B60
static const BYTE kExpSet[16]={0x83,0xEC,0x10,0x53,0x55,0x56,0x8B,0x74,0x24,0x20,0x8B,0xEE,0x69,0xED,0x40,0x1C};

static int slen(const char* s){int n=0;while(s[n])n++;return n;}
static void logf_(const char* s){
  if(!g_logOn||g_log==(HANDLE)-1)return; DWORD w;
  WriteFile(g_log,s,slen(s),&w,0); WriteFile(g_log,"\r\n",2,&w,0);
}
static unsigned rnd(void){ g_rng^=g_rng<<13; g_rng^=g_rng>>17; g_rng^=g_rng<<5; return g_rng; }
static const Car* find(int id){ for(int i=0;i<NCARS;i++) if(kCars[i].id==id) return &kCars[i]; return 0; }
static int used(int id){ for(int i=0;i<g_nUsed;i++) if(g_used[i]==id) return 1; return 0; }

static int pick(int cls){
  int pool[NCARS], n=0;
  for(int pass=0;pass<3&&n==0;pass++){
    for(int i=0;i<NCARS;i++){
      const Car* c=&kCars[i]; if(c->cls!=cls) continue;
      if(pass<1 && g_noDupes && used(c->id)) continue;
      if(pass<2 && g_avoidPlayer && c->id==g_playerId) continue;
      pool[n++]=c->id;
    }
  }
  return n? pool[rnd()%n] : 0;
}

/* Same test the game uses inside SetSlotVehicle to decide "this slot is the local player". */
static int isLocalPlayerSlot(BYTE* self,int slot){
  int pid=*(int*)(self+slot*0x1C40+0x4AD0);
  if(pid==-1) return 0;
  void* net=*(void**)0x010EDAD0; if(!net) return slot==0;
  if(!((Fn1)0x006A11C0)(net,0,pid)) return 0;
  return ((int(__fastcall*)(void*,void*,int))0x0069FF70)(net,0,pid)==0;
}

static int readable(void* p){ MBI m;
  return VirtualQuery(p,&m,sizeof m)&&m.State==0x1000&&!(m.Protect&0x101)&&m.Protect!=1; }
/* Optional timing counters (Profile=1 in the ini): calls, total and worst time per hook, logged every 10 s. */
enum { P_PLACE, P_PLACE_GAME, P_UPDATE, P_CAREVENTS, P_NEWFLAGS, P_PATCH, P_DIFF, P_MINDIFF, P_REWARD, P_MEMBER, P_AWARD, P_SETSLOT, P_PREMAP, P_INTRO, P_STATS, P_N };
static const char* kPerfName[P_N]={"markers(total)","markers(game part)","markerUpdate","carEvents","newFlags","eventPatch",
  "eventDifficulty","eventMinDifficulty","eventReward","eventMember","award","setSlotCar","racerSetup","raceIntro","progressPass"};
typedef struct { unsigned n; long long tot, max; } Perf;
static Perf g_perf[P_N]; static int g_profile=0; static unsigned g_rebuildAsked=0, g_rebuildSkipped=0;
static long long pnow(void){ long long t=0; if(g_profile) QueryPerformanceCounter(&t); return t; }
/* Callers of each hook (return addresses into the game), so a burst of calls can be traced to the game code behind it. */
#define NCALLER 6
static unsigned g_caller[P_N][NCALLER], g_callerN[P_N][NCALLER];
static long long g_slowTicks=0; static int g_nSlow=0;
static void logf_(const char* s);
static void paddr(int i,long long t0,unsigned ret){ if(!g_profile) return; long long d=pnow()-t0; Perf* p=&g_perf[i]; p->n++; p->tot+=d; if(d>p->max) p->max=d;
  if(ret){ int k; for(k=0;k<NCALLER;k++){ if(g_caller[i][k]==ret){ g_callerN[i][k]++; break; } if(!g_caller[i][k]){ g_caller[i][k]=ret; g_callerN[i][k]=1; break; } } }
  if(g_slowTicks && d>g_slowTicks && g_nSlow<40){ char b[160]; g_nSlow++; DWORD t=GetTickCount();
    wsprintfA(b,"[slow] %s took %u us (called from %08X)",kPerfName[i],(unsigned)(d*1000/(g_slowTicks)),ret); logf_(b); } }
static void padd(int i,long long t0){ paddr(i,t0,0); }
#ifdef SAMPLER
static volatile long long g_patchA=0, g_patchB=0, g_hitchPatch=0; static long long g_ema=0;
#endif
#define MAXSLOT 32
#define MW_AI_PROFILE 0x001601B1
static int g_slotOrig[MAXSLOT], g_slotNew[MAXSLOT], g_slotPaint[MAXSLOT]; static DWORD g_slotTime[MAXSLOT];

/* SetSlotVehicle(slot, vehicleId, liveryId, flag) - __thiscall, ret 0x10 */
/* Pre-randomization: each racer is configured for its car (0x6CA580) from its racer record BEFORE the
   car is assigned to a slot. Pick the random car there, so the racer is set up for the car it will drive. */
typedef struct { BYTE* rec; int orig, now_; DWORD t; void* game; } PreMap;
static PreMap g_pm[32]; static int g_npm=0;
typedef struct { BYTE* rec; int orig; } RecOrig; static RecOrig g_recOrig[256]; static int g_nRecOrig=0;
static PreMap* pmFind(int newId){ DWORD now=GetTickCount();
  for(int i=0;i<g_npm;i++) if(g_pm[i].now_==newId && now-g_pm[i].t<120000) return &g_pm[i]; return 0; }
/* 0x68E000 = racer record refresh (thiscall rec, arg game): re-validates the record's five
   customisation entries (+0x70..+0xA8: parts / livery) against the record's car (+0x30). */
typedef void (__fastcall *RecRefreshFn)(BYTE*,void*,void*);
static void refreshRecord(BYTE* rec,void* game){
  if(!rec || !game || !readable(rec+0xA8) || !readable(game)) return;
  ((RecRefreshFn)0x0068E000)(rec,0,game);
}
static void* volatile g_game=0;
static void premap_(int* idp,BYTE* rec,void* game);
/* Diagnostic: once per race setup, log the game's return addresses on the stack (how the race was launched). */
static DWORD g_lastChain=0;
static void logChain(void){
  DWORD now=GetTickCount(); if(now-g_lastChain<5000) return; g_lastChain=now;
  unsigned esp=(unsigned)__builtin_frame_address(0); char b[900]; int o=wsprintfA(b,"[launch] call chain:"); int k=0;
  for(unsigned q=esp;q<esp+0x3000 && k<48;q+=4){ if((q&0xFFF)==0 && !readable((void*)q)) break;
    unsigned v=*(unsigned*)q; if(v>0x401000 && v<0xF82000){ o+=wsprintfA(b+o," %X",v); k++; } }
  logf_(b);
}
void __cdecl premap(int* idp,BYTE* rec,void* game){ long long t=pnow(); logChain(); premap_(idp,rec,game); padd(P_PREMAP,t); }
static void premap_(int* idp,BYTE* rec,void* game){
  if(game) g_game=game;
  if(!idp) return;
  int id=*idp; char b[200];
  /* The racer record keeps the car we gave it last time (+0x30 is written below), so remember each record's
     real car the first time we see it and always start from that. */
  if(rec){ int k; for(k=0;k<g_nRecOrig;k++) if(g_recOrig[k].rec==rec) break;
    if(k<g_nRecOrig){ if(id!=g_recOrig[k].orig){ id=g_recOrig[k].orig; *idp=id;
        if(readable(rec+0x30)){ *(int*)(rec+0x30)=id; if(!g_enabled) refreshRecord(rec,game); } } }
    else if(g_nRecOrig<256){ g_recOrig[g_nRecOrig].rec=rec; g_recOrig[g_nRecOrig].orig=id; g_nRecOrig++; } }
  if(!g_enabled || !g_playerId) return;
  const Car* c=find(id); const Car* pl=find(g_playerId);
  if(!c || !pl) return;
  if(rec && readable(rec+0x30) && *(int*)(rec+0x30)!=id) return;
  DWORD now=GetTickCount();
  if(now-g_lastPick>8000){ g_nUsed=0; g_npm=0; } g_lastPick=now;
  int r=pick(pl->cls); if(!r) return;
  if(g_nUsed<64) g_used[g_nUsed++]=r;
  *idp=r; if(rec){ *(int*)(rec+0x30)=r; refreshRecord(rec,game); }
  if(g_npm<32){ g_pm[g_npm].rec=rec; g_pm[g_npm].orig=id; g_pm[g_npm].now_=r; g_pm[g_npm].t=now; g_pm[g_npm].game=game; g_npm++; }
  DWORD t=now-g_t0; wsprintfA(b,"[racer setup %d.%ds] %d (%s) -> %d (%s)",t/1000,(t/100)%10,id,c->name,r,find(r)->name); logf_(b);
}
#define PM_ADDR 0x006CC9A1
static const BYTE kExpPm[8]={0x8B,0x17,0x8B,0x4C,0x24,0x24,0x8B,0x00};
volatile unsigned g_pmRet=0x006CC9A9;
void PmStub(void);
__asm__(".globl _PmStub\n_PmStub:\n"
  "  pushl %eax\n  pushl %ecx\n  pushl %edx\n"
  "  pushl 0x94(%esi)\n  pushl 0x57c(%esi)\n  pushl %eax\n  call _premap\n  addl $12,%esp\n"
  "  popl %edx\n  popl %ecx\n  popl %eax\n"
  "  movl (%edi),%edx\n  movl 0x24(%esp),%ecx\n  movl (%eax),%eax\n"
  "  jmp *_g_pmRet\n");

static int HookSet_(void* self,void* edx,int slot,int id,int livery,int flag);
static int __fastcall HookSet(void* self,void* edx,int slot,int id,int livery,int flag){
  long long t=pnow(); int r=HookSet_(self,edx,slot,id,livery,flag); paddr(P_SETSLOT,t,(unsigned)__builtin_return_address(0)); return r; }
static void logCarEvents(int car); static int g_playerCar=0;
static int HookSet_(void* self,void* edx,int slot,int id,int livery,int flag){
  char b[256];
  if(slot<0||slot>=MAXSLOT) return g_origSet(self,edx,slot,id,livery,flag);
  if(slot==0 || isLocalPlayerSlot((BYTE*)self,slot)){
    if(id!=g_playerId){ const Car* c=find(id);
      wsprintfA(b,"[player] slot %d: %d (%s) class %s",slot,id,c?c->name:"?",c?kClassNames[c->cls]:"unknown"); logf_(b); g_playerCar=id; logCarEvents(id); }
    g_playerId=id; g_slotOrig[slot]=g_slotNew[slot]=0;
    return g_origSet(self,edx,slot,id,livery,flag);
  }
  /* Most Wanted races: the boss racer uses the Most Wanted AI driver profile (attrib 1442225).
     It is set on the slot (+0x1A34) just before the car is assigned. */
  if(g_skipMW && *(int*)((BYTE*)self+slot*0x1C40+0x3050+0x1A34)==MW_AI_PROFILE){
    g_slotOrig[slot]=g_slotNew[slot]=0;
    { PreMap* pm=pmFind(id); if(pm){ if(pm->rec){ *(int*)(pm->rec+0x30)=pm->orig; refreshRecord(pm->rec,pm->game); } id=pm->orig; pm->now_=0; } }
    wsprintfA(b,"[opponent] slot %d: %d (%s) unchanged [Most Wanted race]",slot,id,find(id)?find(id)->name:"?"); logf_(b);
    return g_origSet(self,edx,slot,id,livery,flag);
  }
  DWORD now=GetTickCount();
  /* The game re-applies a slot's stored car at times; never re-roll a car we already chose. */
  if(id && id==g_slotNew[slot] && now-g_slotTime[slot]<30000) { g_slotTime[slot]=now; return g_origSet(self,edx,slot,id,g_slotPaint[slot],flag); }
  if(id && id==g_slotOrig[slot] && now-g_slotTime[slot]<30000){
    g_slotTime[slot]=now; return g_origSet(self,edx,slot,g_slotNew[slot],g_slotPaint[slot],flag); }
  const Car* orig=find(id); const Car* pl=find(g_playerId);
  if(!g_enabled||!orig||!pl){
    wsprintfA(b,"[opponent] slot %d: %d (%s) unchanged%s",slot,id,orig?orig->name:"not a racer car",
              !g_enabled?" [disabled]":!orig?" [not in list]":" [player car unknown]"); logf_(b);
    return g_origSet(self,edx,slot,id,livery,flag);
  }
  if(now-g_lastPick>8000) g_nUsed=0; g_lastPick=now;
  /* Only race opponents are randomized. Their car is picked at racer setup (premap); anything else that
     comes through here (free-roam jack spot cars, traffic specials) keeps the game's own car. */
  PreMap* pm=pmFind(id);
  if(!pm){
    g_slotOrig[slot]=g_slotNew[slot]=0;
    wsprintfA(b,"[vehicle] slot %d: %d (%s) unchanged [not a race opponent]",slot,id,orig->name); logf_(b);
    return g_origSet(self,edx,slot,id,livery,flag);
  }
  int r=id; id=pm->orig; orig=find(id); if(!orig) orig=find(r);   /* chosen at racer setup already */
  int paint = g_paint ? kPaints[rnd()%NPAINTS] : ((r==id)?livery:0);
  g_slotOrig[slot]=id; g_slotNew[slot]=r; g_slotPaint[slot]=paint; g_slotTime[slot]=now;
  { DWORD t=now-g_t0; wsprintfA(b,"[opponent %d.%ds] slot %d: %d (%s) -> %d (%s), paint %d",t/1000,(t/100)%10,slot,id,orig->name,r,find(r)?find(r)->name:"?",paint); logf_(b); }
  return g_origSet(self,edx,slot,r,paint,flag);
}

/* The race's opponent preloader (0x75C1C0) builds a list of cars to keep loaded from the event's
   ORIGINAL opponent list, then adds the actual racers. With randomized opponents that loads every
   original car as well (up to 11 extra car bundles), which overloads the loader in big races
   (Round Trip: hang or crash during fix-up). Swap each original id for the car we put in its slot. */
#define PRE_ADDR 0x0075C3D1
static const BYTE kExpPre[9]={0x8B,0x10,0x89,0x94,0x8E,0xCC,0x00,0x00,0x00};
volatile unsigned g_preRet=0x0075C3DA, g_preSkip=0x0075C3E0;
int __cdecl mapPreload(int id){
  DWORD now=GetTickCount();
  for(int s=1;s<MAXSLOT;s++) if(id && g_slotOrig[s]==id && g_slotNew[s] && now-g_slotTime[s]<120000) return g_slotNew[s];
  /* Not (yet) assigned by us: drop it. The real racers are added to the same list separately,
     so dropping the event's original cars only avoids loading cars that will not race. */
  if(g_enabled && find(id)) return 0;
  return id;
}
/* Second list source (0x75C497): the racer entities. Their id is still the event's original car. */
#define PRE2_ADDR 0x0075C497
volatile unsigned g_pre2Ret=0x0075C4A0, g_pre2Skip=0x0075C4A6;
/* obj = the racer's vehicle record; its car id is at +0x30 (read by 0x6788D0). Round Trip spawns its
   racers from that record, so it must name the car we actually loaded, not the event's original. */
int __cdecl mapPreload2(int id,BYTE* obj){
  DWORD now=GetTickCount();
  for(int i=0;i<g_npm;i++) if(g_pm[i].rec==obj && now-g_pm[i].t<120000) return id;   /* set up already */
  for(int s=1;s<MAXSLOT;s++) if(id && g_slotOrig[s]==id && g_slotNew[s] && now-g_slotTime[s]<120000){
    int r=g_slotNew[s];
    if(r!=id && obj && readable(obj+0x30) && *(int*)(obj+0x30)==id) *(int*)(obj+0x30)=r;
    return r; }
  return id;
}
void Pre2Stub(void);
__asm__(".globl _Pre2Stub\n_Pre2Stub:\n"
  "  pushl %ecx\n  pushl %eax\n  pushl %edi\n  pushl (%eax)\n  call _mapPreload2\n  addl $8,%esp\n  movl %eax,%edx\n"
  "  popl %eax\n  popl %ecx\n  testl %edx,%edx\n  jz 1f\n  movl %edx,0xcc(%esi,%ecx,4)\n  jmp *_g_pre2Ret\n"
  "1:\n  jmp *_g_pre2Skip\n");
void PreStub(void);
__asm__(".globl _PreStub\n_PreStub:\n"
  "  pushl %ecx\n  pushl %eax\n  pushl (%eax)\n  call _mapPreload\n  addl $4,%esp\n  movl %eax,%edx\n"
  "  popl %eax\n  popl %ecx\n  testl %edx,%edx\n  jz 1f\n  movl %edx,0xcc(%esi,%ecx,4)\n  jmp *_g_preRet\n"
  "1:\n  jmp *_g_preSkip\n");

/* Race intros (Genesys AddRaceCarSequenceItem) can name an opponent by car id. Round Trip's intro names five
   of its original opponents; with other cars on the grid the intro waits for them forever and the loading
   screen never closes. The item's handler reads that car id at 0x850EAB (mov edx,[ecx+0x2C]) before asking
   for the race car; give it the car that took that opponent's place instead. The game data is not changed. */
#define INTRO_ADDR 0x00850EAB
static const BYTE kExpIntro[12]={0x8B,0x51,0x2C,0x8B,0x84,0x24,0xBC,0x00,0x00,0x00,0x89,0x10};
volatile unsigned g_introRet=0x00850EB5;
static int mapIntroCar_(int car);
int __cdecl mapIntroCar(int car){ long long t=pnow(); int r=mapIntroCar_(car); padd(P_INTRO,t); return r; }
static int mapIntroCar_(int car){
  if(!g_seqFixOn || !g_enabled) return car;
  DWORD now=GetTickCount();
  for(int i=0;i<g_npm;i++) if(g_pm[i].orig==car && g_pm[i].now_ && g_pm[i].now_!=car && now-g_pm[i].t<600000){
    int nv=g_pm[i].now_;
    if(g_lastIntroFrom!=car || g_lastIntroTo!=nv){ char l[200]; DWORD t=now-g_t0; g_lastIntroFrom=car; g_lastIntroTo=nv;
      wsprintfA(l,"[intro %d.%ds] race intro asks for %d (%s) -> %d (%s)",t/1000,(t/100)%10,car,find(car)?find(car)->name:"?",nv,find(nv)?find(nv)->name:"?"); logf_(l); }
    return nv; }
  return car;
}
void IntroStub(void);
__asm__(".globl _IntroStub\n_IntroStub:\n"
  "  movl 0x2c(%ecx),%edx\n  pushl %ecx\n  pushl %edx\n  call _mapIntroCar\n  addl $4,%esp\n  popl %ecx\n"
  "  movl %eax,%edx\n  movl 0xbc(%esp),%eax\n  jmp *_g_introRet\n");

static int matches(const BYTE* p,const BYTE* e){ for(int i=0;i<16;i++) if(p[i]!=e[i]) return 0; return 1; }
static void* hook(BYTE* p,int n,void* fn){
  BYTE* tr=(BYTE*)VirtualAlloc(0,32,0x3000,0x40);
  for(int i=0;i<n;i++) tr[i]=p[i];
  tr[n]=0xE9; *(int*)(tr+n+1)=(int)(p+n)-(int)(tr+n+5);
  DWORD old; VirtualProtect(p,n,0x40,&old);
  p[0]=0xE9; *(int*)(p+1)=(int)(BYTE*)fn-(int)(p+5); for(int i=5;i<n;i++) p[i]=0x90;
  VirtualProtect(p,n,old,&old); FlushInstructionCache(GetCurrentProcess(),p,n);
  return tr;
}

/* ===================== Every event for every car =====================
 * The EasyDrive event table (GAMEPLAY.BNDL, resource F7_30_0F_00) lists, for each event entry,
 * the cars allowed to run it. In memory: root(0x01177868)+0x14C84/0x14C88 = attrib handle of the table;
 * table+0x10 = record pointer array, +0x14 = u16 count. record+0x0C = entry key, +0x10 = car array,
 * +0x14 = u16 car count. Car slots are 0x2C bytes, car id at +0x0C.
 * We give every entry a longer car list (originals first, then every other car, cloned from the
 * first slot). The original lists are remembered so parts are only awarded to original cars.     */
static int g_allEvents=1;
static unsigned g_callers[64]; static int g_nCallers=0; static int g_newFlagFix=1;
#define MAXREC 256
#define MAXCARS 128
typedef struct { int key; int n; int cars[24]; BYTE* myArr; BYTE* origArr; BYTE* rec; int myN; } OrigRec;
static OrigRec g_orig[MAXREC]; static int g_nOrig=0;
static BYTE* g_pool=0; static int g_poolUsed=0, g_poolSize=0;

static OrigRec* origFor(int key){ for(int i=0;i<g_nOrig;i++) if(g_orig[i].key==key) return &g_orig[i]; return 0; }
static int inOrig(OrigRec* o,int car){ for(int i=0;i<o->n;i++) if(o->cars[i]==car) return 1; return 0; }

static BYTE* eventTable(int* count){
  BYTE* root=*(BYTE**)0x01177868; if(!root||!readable(root+0x14C84)) return 0;
  unsigned h=*(unsigned*)(root+0x14C84), off=*(unsigned*)(root+0x14C88);
  if(!h||!readable((void*)h)) return 0;
  unsigned base=*(unsigned*)(h+0x28); if(!base) return 0;
  BYTE* t=(BYTE*)(base+off); if(!readable(t)) return 0;
  int n=*(unsigned short*)(t+0x14); BYTE** recs=*(BYTE***)(t+0x10);
  if(n<=0||n>MAXREC||!readable(recs)) return 0;
  *count=n; return t;
}

/* returns number of entries patched (0 = nothing to do / not ready) */
static int patchEvents_(void){
  int n; BYTE* t=eventTable(&n); if(!t) return 0;
  BYTE** recs=*(BYTE***)(t+0x10);
  /* sanity + collect every car */
  int all[MAXCARS], nall=0;
  for(int i=0;i<n;i++){
    BYTE* r=recs[i]; if(!readable(r)) return 0;
    int key=*(int*)(r+0xC); BYTE* arr=*(BYTE**)(r+0x10); int c=*(unsigned short*)(r+0x14);
    OrigRec* o=origFor(key);
    if(o && (arr==o->myArr || arr==o->origArr)) continue;   /* already ours (or temporarily swapped back) */
    if(c<=0||c>24||!readable(arr)||!readable(arr+c*0x2C-1)) return 0;
    for(int k=0;k<c;k++){ int car=*(int*)(arr+k*0x2C+0xC); if(car<=0||car>0x7FFFFFF) return 0;
      int seen=0; for(int m=0;m<nall;m++) if(all[m]==car){seen=1;break;}
      if(!seen&&nall<MAXCARS) all[nall++]=car; }
  }
  /* original cars from earlier patch rounds count too */
  for(int i=0;i<g_nOrig;i++) for(int k=0;k<g_orig[i].n;k++){ int car=g_orig[i].cars[k], seen=0;
    for(int m=0;m<nall;m++) if(all[m]==car){seen=1;break;} if(!seen&&nall<MAXCARS) all[nall++]=car; }
  int need=n*nall*0x2C;
  if(!g_pool||g_poolSize-g_poolUsed<need){ g_pool=(BYTE*)VirtualAlloc(0,need,0x3000,0x04); g_poolUsed=0; g_poolSize=g_pool?need:0; }
  if(!g_pool) return 0;
  int patched=0;
  for(int i=0;i<n;i++){
    BYTE* r=recs[i]; int key=*(int*)(r+0xC); BYTE* arr=*(BYTE**)(r+0x10); int c=*(unsigned short*)(r+0x14);
    OrigRec* o=origFor(key);
    if(o && (arr==o->myArr || arr==o->origArr)) continue;
    if(!o){ if(g_nOrig>=MAXREC) continue; o=&g_orig[g_nOrig++]; o->key=key; o->n=c;
            for(int k=0;k<c;k++) o->cars[k]=*(int*)(arr+k*0x2C+0xC); }
    BYTE* na=g_pool+g_poolUsed; int nc=0;
    for(int k=0;k<c;k++,nc++) for(int b=0;b<0x2C;b++) na[nc*0x2C+b]=arr[k*0x2C+b];
    for(int m=0;m<nall;m++){ int car=all[m], have=0;
      for(int k=0;k<c;k++) if(*(int*)(arr+k*0x2C+0xC)==car){have=1;break;}
      if(have) continue;
      for(int b=0;b<0x2C;b++) na[nc*0x2C+b]=arr[b];      /* clone first slot */
      *(int*)(na+nc*0x2C+0xC)=car;
      *(unsigned short*)(na+nc*0x2C+0x24)=0;            /* this slot unlocks no parts */
      nc++; }
    g_poolUsed+=nc*0x2C; o->myArr=na; o->origArr=arr; o->rec=r; o->myN=nc;
    { DWORD old; VirtualProtect(r+0x10,8,0x04,&old);   /* make sure the record is writable */
      *(BYTE**)(r+0x10)=na;                              /* superset first, then grow the count */
      *(unsigned short*)(r+0x14)=(unsigned short)nc;
      if(old!=0x04 && old!=0x40) VirtualProtect(r+0x10,8,old,&old); }
    patched++;
  }
  if(patched){ char b[128]; wsprintfA(b,"[events] %d event entries opened to all %d cars",patched,nall); logf_(b); }
  return patched;
}

static int patchEvents(void){ long long t0=pnow();
#ifdef SAMPLER
  { long long q; QueryPerformanceCounter(&q); g_patchB=0; g_patchA=q; }
#endif
  int r=patchEvents_();
#ifdef SAMPLER
  { long long q; QueryPerformanceCounter(&q); g_patchB=q; }
#endif
  padd(P_PATCH,t0); return r; }

typedef void (__fastcall *AwardFn)(void*,void*);
typedef int* (__fastcall *LookupFn)(void*,void*,int*,int);
static AwardFn g_origAward;
static void HookAward_(void* self,void* edx);
static void __fastcall HookAward(void* self,void* edx){ long long t=pnow(); HookAward_(self,edx); paddr(P_AWARD,t,(unsigned)__builtin_return_address(0)); }
static void HookAward_(void* self,void* edx){
  BYTE* me=(BYTE*)self; char b[200];
  int ev=*(int*)(me+0x2CE0), cnt=*(int*)(me+0x38B4);
  if(g_allEvents && ev && cnt>0 && g_nOrig){
    void* lk=*(void**)(me+4); int out[2]={0,0};
    if(lk && readable(lk)){
      ((LookupFn)0x006E5DC0)(lk,0,out,ev);
      if(out[0] && readable((void*)out[0])){
        BYTE* data=(BYTE*)(*(unsigned*)(out[0]+0x28)+out[1]);
        if(readable(data+0x5C)){
          OrigRec* o=origFor(*(int*)(data+0x5C)); const Car* c=find(g_playerId);
          if(o && !inOrig(o,g_playerId)){
            *(int*)(me+0x38B4)=0;
            wsprintfA(b,"[events] event %d finished in %s (not its original car) - %d part reward(s) withheld",ev,c?c->name:"?",cnt); logf_(b);
          } else if(o){
            wsprintfA(b,"[events] event %d finished in %s (original car) - parts awarded",ev,c?c->name:"?"); logf_(b);
          }
        }
      }
    }
  }
  g_origAward(self,edx);
}
/* ---- keep per-car data on the ORIGINAL lists ---- */
typedef BYTE (__fastcall *HasAttrFn)(void*,void*,int);
/* Replacement for 0x6ECD70: "events that belong to car X" (max 10). Used for part unlocks and Easydrive.
   Same logic as the game, but membership comes from the original (unexpanded) lists. */
static int tableMember(BYTE* self,int key,int car){
  unsigned h=*(unsigned*)(self+0x7C), off=*(unsigned*)(self+0x80); if(!h) return 0;
  BYTE* t=(BYTE*)(*(unsigned*)(h+0x28)+off); int n=*(unsigned short*)(t+0x14); BYTE** recs=*(BYTE***)(t+0x10);
  for(int i=0;i<n;i++) if(*(int*)(recs[i]+0xC)==key){
    BYTE* arr=*(BYTE**)(recs[i]+0x10); int c=*(unsigned short*)(recs[i]+0x14);
    for(int k=0;k<c;k++){ int id=*(int*)(arr+k*0x2C+0xC); if(id && id==car) return 1; } return 0; }
  return 0;
}
static void __fastcall MyCarEvents(BYTE* self,void* edx,BYTE* out,int car){
  long long t0=pnow();
  BYTE* root=*(BYTE**)(self+0xA4); BYTE* edm=*(BYTE**)(root+0x2F3FC); BYTE* lk=*(BYTE**)(edm+4);
  unsigned h=*(unsigned*)(lk+0x11C), off=*(unsigned*)(lk+0x120);
  BYTE* data=(BYTE*)(*(unsigned*)(h+0x28)+off); int n=*(unsigned short*)(data+0x14);
  for(int i=0;i<n;i++){
    BYTE* ev=(*(BYTE***)(data+0x10))[i];
    BYTE* coll=(BYTE*)(*(unsigned*)(*(unsigned*)ev+0x28)+*(unsigned*)(ev+4));
    if(!((HasAttrFn)0x00AC54C0)(coll,0,0x5F3F3)) continue;
    int key=*(int*)(ev+0x5C); OrigRec* o=origFor(key);
    int member = o ? inOrig(o,car) : tableMember(self,key,car);
    if(member && ev[0xEA]){ int c=*(int*)(out+0x28); if(c!=10){ ((BYTE**)out)[c]=ev; *(int*)(out+0x28)=c+1; } }
  }
  paddr(P_CAREVENTS,t0,(unsigned)__builtin_return_address(0));
}
/* Guards: these per-event lookups crash if asked about an event the game has no data for. */
typedef int (__fastcall *Ev3Fn)(void*,void*,void*,int,int);
typedef int (__fastcall *Ev2Fn)(void*,void*,void*,int);
static Ev3Fn g_origDiff, g_origRewardType; static Ev2Fn g_origMinDiff;
/* Same answer as checking the returned handle with readable(), but without calling VirtualQuery
   (~0.1 ms here) every time: these guards run ~100 times per marker rebuild, i.e. every 10 m driven.
   - Found: the lookup hands back the event table's own handle - known good.
   - Not found: it hands back the game's shared default handle. That one is checked with readable()
     once and the answer remembered, so the game keeps getting exactly the answers it got before. */
static unsigned g_okHandle=0;
static int eventKnown(void* lk,int ev){ int out[2]={0,0}; if(!lk) return 0;
  ((LookupFn)0x006E5DC0)(lk,0,out,ev);
  unsigned h=(unsigned)out[0]; if(!h) return 0;
  if(h!=*(unsigned*)((BYTE*)lk+0x11C) && h!=g_okHandle){ if(!readable((void*)h)) return 0; g_okHandle=h; }
  return *(unsigned*)(h+0x28)!=0; }
#define RET() ((unsigned)__builtin_return_address(0))
#ifdef SAMPLER
/* Diagnostic sampling profiler (test builds only, Profile=3). The racer AI calls the difficulty check
   (from 0x885B63) every frame in a race; a long gap between those calls is a hitch. A second thread
   samples where the main thread is ~1000 times a second, and on a hitch the samples inside it are logged. */
typedef struct { long long t; unsigned eip, c1, c2, c3; } Sample;
#define NSAMP 4096
static Sample g_samp[NSAMP]; static volatile unsigned g_nsamp=0;
static volatile DWORD g_mainTid=0; static volatile long long g_frameT=0, g_hitchA=0, g_hitchB=0; static long long g_qfreq=1;
static void frameTick(void){ long long now; QueryPerformanceCounter(&now);
  if(!g_mainTid) g_mainTid=GetCurrentThreadId();
  long long prev=g_frameT; g_frameT=now; if(!prev) return;
  long long dt=now-prev;
  if(dt>g_qfreq*2){ g_ema=0; return; }                                  /* loading screen */
  if(!g_ema){ g_ema=dt; return; }
  /* hitch: clearly longer than the recent average frame (1.8x and at least 6 ms more) */
  if(dt*10>g_ema*18 && dt>g_ema+g_qfreq*6/1000 && !g_hitchB){
    g_hitchA=prev; g_hitchB=now; g_hitchPatch=(g_patchA && g_patchA<now && (g_patchB==0||g_patchB>prev)); }
  g_ema+=(dt-g_ema)/16; }
static int inText(unsigned v){ return v>0x401000 && v<0xF82000; }
static void dumpHitch(void){
  long long a=g_hitchA, b=g_hitchB; unsigned n=g_nsamp;
  static unsigned key[64], cnt[64]; int nk=0, tot=0;
  static unsigned sig[48][4], sc[48]; int ns=0;
  for(unsigned i=(n>NSAMP?n-NSAMP:0);i<n;i++){ Sample* x=&g_samp[i%NSAMP]; if(x->t<a||x->t>b) continue; tot++;
    unsigned k=x->eip&~0xFu; int j; for(j=0;j<nk;j++) if(key[j]==k){cnt[j]++;break;} if(j==nk&&nk<64){key[nk]=k;cnt[nk++]=1;}
    for(j=0;j<ns;j++) if(sig[j][0]==k&&sig[j][1]==x->c1&&sig[j][2]==x->c2&&sig[j][3]==x->c3){sc[j]++;break;}
    if(j==ns&&ns<48){sig[ns][0]=k;sig[ns][1]=x->c1;sig[ns][2]=x->c2;sig[ns][3]=x->c3;sc[ns++]=1;} }
  char buf[1800]; int o=0; DWORD t=GetTickCount()-g_t0;
  o+=wsprintfA(buf+o,"[hitch %u.%us] frame took %u ms (average %u ms)%s, %d samples. where:",t/1000,(t%1000)/100,(unsigned)((b-a)*1000/g_qfreq),(unsigned)(g_ema*1000/g_qfreq),g_hitchPatch?" during eventPatch":"",tot);
  for(int r=0;r<10;r++){ int best=-1; for(int j=0;j<nk;j++) if(cnt[j]&&(best<0||cnt[j]>cnt[best])) best=j; if(best<0) break;
    o+=wsprintfA(buf+o," %X(%u)",key[best],cnt[best]); cnt[best]=0; }
  o+=wsprintfA(buf+o," | stacks:");
  for(int r=0;r<12;r++){ int best=-1; for(int j=0;j<ns;j++) if(sc[j]&&(best<0||sc[j]>sc[best])) best=j; if(best<0) break;
    o+=wsprintfA(buf+o," %X<%X<%X<%X(%u)",sig[best][0],sig[best][1],sig[best][2],sig[best][3],sc[best]); sc[best]=0; if(o>1600) break; }
  logf_(buf);
}
/* Frame clock: the game's frame timer 0xAC82B0 is called once per frame from 0x46FBE2. */
typedef int (__fastcall *FrameFn)(void*,void*,int,int,int);
static int __fastcall FrameTimer(void* c,void* e,int a,int b,int d){ int r=((FrameFn)0x00AC82B0)(c,e,a,b,d); frameTick(); return r; }
static void installFrameClock(void){
  QueryPerformanceFrequency(&g_qfreq); if(g_qfreq<=0) g_qfreq=1;
  BYTE* c=(BYTE*)0x0046FBE2;
  if(c[0]!=0xE8 || (unsigned)(c+5+*(int*)(c+1))!=0x00AC82B0u){ logf_("[sampler] frame timer call not found"); return; }
  DWORD old; VirtualProtect(c,5,0x40,&old); *(int*)(c+1)=(int)(BYTE*)FrameTimer-(int)(c+5);
  VirtualProtect(c,5,old,&old); FlushInstructionCache(GetCurrentProcess(),c,5);
}
static DWORD __stdcall sampler(void* x){
  QueryPerformanceFrequency(&g_qfreq); static unsigned ctx[0x2CC/4]; HANDLE th=0; int nh=0;
  for(;;){
    if(!g_mainTid){ Sleep(200); continue; }
    if(!th){ th=OpenThread(0x0002|0x0008|0x0040,0,g_mainTid); if(!th){ Sleep(1000); continue; } logf_("[sampler] attached to the game thread"); }
    long long now; QueryPerformanceCounter(&now);
    if(g_hitchB){ if(nh<150){ dumpHitch(); nh++; } g_hitchB=0; }
    if(!g_frameT || now-g_frameT>g_qfreq){ Sleep(50); continue; }      /* not racing: idle */
    if(SuspendThread(th)!=(DWORD)-1){
      ctx[0]=0x10003;  /* CONTEXT_i386 | CONTROL | INTEGER */
      Sample* sm=&g_samp[g_nsamp%NSAMP];
      if(GetThreadContext(th,ctx)){ unsigned eip=ctx[0xB8/4], esp=ctx[0xC4/4]; unsigned c[3]={0,0,0}; int k=0;
        for(unsigned q=esp;q<esp+0x600&&k<3;q+=4){ unsigned v=*(unsigned*)q; if(inText(v)) c[k++]=v; }
        sm->t=now; sm->eip=eip; sm->c1=c[0]; sm->c2=c[1]; sm->c3=c[2]; g_nsamp++; }
      ResumeThread(th); }
    long long until=now+g_qfreq/1000; do{ SwitchToThread(); QueryPerformanceCounter(&now); }while(now<until);
  }
  return 0;
}
#endif
static int __fastcall GuardDiff(void* lk,void* edx,void* root,int ev,int car){ long long t=pnow();
  int r=eventKnown(lk,ev)?g_origDiff(lk,edx,root,ev,car):-1; paddr(P_DIFF,t,RET()); return r; }
static int __fastcall GuardReward(void* lk,void* edx,void* root,int ev,int car){ long long t=pnow(); int r=eventKnown(lk,ev)?g_origRewardType(lk,edx,root,ev,car):0; paddr(P_REWARD,t,RET()); return r; }
static int __fastcall GuardMinDiff(void* lk,void* edx,void* root,int ev){ long long t=pnow(); int r=eventKnown(lk,ev)?g_origMinDiff(lk,edx,root,ev):-1; paddr(P_MINDIFF,t,RET()); return r; }
static void installEventFixes(void){
  static const BYTE pre[7]={0x8B,0x44,0x24,0x08,0x83,0xEC,0x08};
  static const BYTE ce[6]={0x83,0xEC,0x0C,0x55,0x8B,0xE9};
  BYTE *d=(BYTE*)0x006F0980,*m=(BYTE*)0x006F0A20,*r=(BYTE*)0x006F0B60,*c=(BYTE*)0x006ECD70;
  for(int i=0;i<7;i++) if(d[i]!=pre[i]||m[i]!=pre[i]||r[i]!=pre[i]){ logf_("[events] guard targets not found"); return; }
  for(int i=0;i<6;i++) if(c[i]!=ce[i]){ logf_("[events] car-event list builder not found"); return; }
  g_origDiff=(Ev3Fn)hook(d,7,(void*)GuardDiff);
  g_origMinDiff=(Ev2Fn)hook(m,7,(void*)GuardMinDiff);
  g_origRewardType=(Ev3Fn)hook(r,7,(void*)GuardReward);
  hook(c,6,(void*)MyCarEvents);
}

/* Set while a pass runs on the original lists, so the background patcher leaves the table alone. */
static volatile int g_origView=0;
typedef void (__fastcall *Thiscall0)(void*,void*);
static Thiscall0 g_origNewFlags;
/* After the game refreshes the car's event state (map + "NEW" flags) on the expanded lists,
   recompute just the "car has new events" flag (+0x229) using the original lists. */
typedef void* (__fastcall *GetObjFn)(void*,void*);
typedef void* (__fastcall *GetCarFn)(void*,void*,int*);
typedef BYTE (__fastcall *Bool1Fn)(void*,void*,int);
static void HookNewFlags_(void* self);
static void __fastcall HookNewFlags(void* self,void* edx){
  g_origNewFlags(self,edx);
  long long t0=pnow(); HookNewFlags_(self); padd(P_NEWFLAGS,t0);
}
static void HookNewFlags_(void* self){
  if(!g_nOrig || !g_newFlagFix) return;
  BYTE* me=(BYTE*)self; BYTE* root=*(BYTE**)(me+0xA4); if(!root) return;
  int carbuf[4]={0,0,0,0};
  void* vo=((GetObjFn)0x006BF330)(*(void**)(root+0x2F3DC),0);
  ((GetCarFn)0x006BA320)(vo,0,carbuf);
  int car=carbuf[0];
  BYTE* lk=*(BYTE**)(*(BYTE**)(root+0x2F3FC)+4);
  unsigned h=*(unsigned*)(lk+0x11C), off=*(unsigned*)(lk+0x120);
  BYTE* data=(BYTE*)(*(unsigned*)(h+0x28)+off); int n=*(unsigned short*)(data+0x14);
  BYTE flag=0;
  for(int i=0;i<n && !flag;i++){
    BYTE* ev=(*(BYTE***)(data+0x10))[i];
    BYTE* coll=(BYTE*)(*(unsigned*)(*(unsigned*)ev+0x28)+*(unsigned*)(ev+4));
    if(!((HasAttrFn)0x00AC54C0)(coll,0,0x5F3F3)) continue;
    int evId=*(int*)(ev+0x18);
    if(!((Bool1Fn)0x0068F190)(root+0x29200,0,evId)) continue;
    OrigRec* o=origFor(*(int*)(ev+0x5C)); if(!o||!inOrig(o,car)) continue;
    if(ev[0xEB]) continue;
    if(((Bool1Fn)0x006F9FA0)(me,0,evId)) flag=1;
  }
  me[0x229]=flag;
}
/* membership check 0x6ECA10 (this, key, car, flag): Easydrive UI gets the original answer */
typedef BYTE (__fastcall *Member3Fn)(void*,void*,int,int,int);
static Member3Fn g_origMember2;
static BYTE HookMember2_(void* self,void* edx,int key,int car,int flag,unsigned ret);
static BYTE __fastcall HookMember2(void* self,void* edx,int key,int car,int flag){
  unsigned ret=(unsigned)__builtin_return_address(0); long long t=pnow();
  BYTE r=HookMember2_(self,edx,key,car,flag,ret); paddr(P_MEMBER,t,ret); return r; }
static BYTE HookMember2_(void* self,void* edx,int key,int car,int flag,unsigned ret){
#ifdef EVENT_DIAG
  { int seen=0; for(int i=0;i<g_nCallers;i++) if(g_callers[i]==ret){seen=1;break;}
    if(!seen && g_nCallers<64){ char b[96]; g_callers[g_nCallers++]=ret; wsprintfA(b,"[diag] membership check called from %08X",ret); logf_(b); } }
#endif
  if(ret==0x00806E15){ OrigRec* o=origFor(key); if(o) return (BYTE)(inOrig(o,car)?1:0); }
  return g_origMember2(self,edx,key,car,flag);
}
/* Progress/statistics pass 0x6FEE20 (only caller: 0x7073E2). For every event not yet completed it loops
   over every car in the event's car list and does heavy work per car. With every event open to every car
   that is ~20x the work (~30 ms), and the game reruns it when some stats change, e.g. when you hit a
   racer: a hitch. Let it see the original car lists, as in the unmodded game. */
#define STATS_CALL 0x007073E2
typedef int (__fastcall *Stats0Fn)(void*,void*);
/* The swap works on the table this pass reads ([[self+0x7C]+0x28]+[self+0x80]), taken fresh each time, and
   only on records that still hold our expanded list. Saved record pointers can be stale: after a loading
   screen the game rebuilds the table, and writing through an old pointer corrupts whatever is there now. */
#define MAXSWAP 256
static BYTE* g_swapRec[MAXSWAP]; static OrigRec* g_swapO[MAXSWAP];
static int __fastcall StatsPass(void* self,void* edx){
  long long t=pnow(); int ns=0;
  BYTE* me=(BYTE*)self; BYTE* h=*(BYTE**)(me+0x7C);
  BYTE* tbl=h?*(BYTE**)(h+0x28)+*(unsigned*)(me+0x80):0;
  if(tbl && g_nOrig){
    g_origView=1;
    BYTE** recs=*(BYTE***)(tbl+0x10); int n=*(unsigned short*)(tbl+0x14);
    for(int i=0;i<n && ns<MAXSWAP;i++){ BYTE* r=recs[i]; if(!r) continue;
      OrigRec* o=origFor(*(int*)(r+0xC));
      if(!o || !o->myArr || *(BYTE**)(r+0x10)!=o->myArr) continue;           /* not ours: leave it alone */
      *(unsigned short*)(r+0x14)=(unsigned short)o->n; *(BYTE**)(r+0x10)=o->origArr;  /* shrink count first */
      g_swapRec[ns]=r; g_swapO[ns]=o; ns++; } }
  int res=((Stats0Fn)0x006FEE20)(self,edx);
  for(int i=0;i<ns;i++){ BYTE* r=g_swapRec[i]; OrigRec* o=g_swapO[i];
    if(*(BYTE**)(r+0x10)!=o->origArr) continue;
    *(BYTE**)(r+0x10)=o->myArr; *(unsigned short*)(r+0x14)=(unsigned short)o->myN; }   /* pointer first, then grow */
  g_origView=0;
  paddr(P_STATS,t,0); return res;
}
static void installStatsHook(void){
  BYTE* c=(BYTE*)STATS_CALL;
  if(c[0]!=0xE8 || (unsigned)(c+5+*(int*)(c+1))!=0x006FEE20u){ logf_("[events] progress pass call not found - not redirected"); return; }
  DWORD old; VirtualProtect(c,5,0x40,&old); *(int*)(c+1)=(int)(BYTE*)StatsPass-(int)(c+5);
  VirtualProtect(c,5,old,&old); FlushInstructionCache(GetCurrentProcess(),c,5);
}
static void installViewHooks(void){
  static const BYTE nf[5]={0x83,0xEC,0x2C,0x53,0x55};
  static const BYTE mb[9]={0x8B,0x41,0x7C,0x8B,0x89,0x80,0x00,0x00,0x00};
  BYTE* a=(BYTE*)0x00702710; BYTE* m=(BYTE*)0x006ECA10;
  int ok=1; for(int i=0;i<5;i++) if(a[i]!=nf[i]) ok=0; for(int i=0;i<9;i++) if(m[i]!=mb[i]) ok=0;
  if(!ok){ logf_("[events] view hooks not found"); return; }
  g_origNewFlags=(Thiscall0)hook(a,5,(void*)HookNewFlags);
  g_origMember2=(Member3Fn)hook(m,9,(void*)HookMember2);
}

/* ---- Free-roam / minimap markers: the game has room for 20 event markers. ----
   Keep them filled with the 20 events nearest the player. Event positions are looked up once and cached.
   While the player drives, the markers are only rebuilt when an event that could be shown is clearly
   nearer than the farthest marker on the map (a rebuild costs the game a frame hitch). */
#define MARKER_CAP 20
#define CHECK_DIST 50.0f
typedef void (__fastcall *Thiscall0v)(void*,void*);
typedef int  (__fastcall *Thiscall0i)(void*,void*);
typedef int* (__fastcall *EvLocFn)(void*,void*,int*,int);
typedef float* (__fastcall *PosFn)(void*,void*,int);
static Thiscall0v g_origPlaceMarkers; static Thiscall0i g_origMarkerUpdate;
static float g_lastCenter[3]; static int g_haveCenter=0;
static BYTE** g_sortBuf=0; static int g_sortCap=0;
/* per-event cache, same order as the game's event array */
typedef struct { float p[3]; int id; BYTE ok, placed, skipped, pad; } EvPos;
static EvPos* g_ev=0; static int g_evCap=0, g_evN=0; static BYTE** g_evArr=0; static float* g_evDist=0; static int* g_evIdx=0;

static BYTE* rootFromMarkers(BYTE* me){ BYTE* a=*(BYTE**)(me+0x18); if(!a) return 0; BYTE* b=*(BYTE**)(a+0x28); if(!b) return 0; return *(BYTE**)(b+4); }
static float* playerPos(BYTE* root){ BYTE* p=*(BYTE**)(root+0x2F480); return p?(float*)(p+0x2CD50):0; }
static BYTE* eventData(BYTE* root,BYTE** lkOut){
  BYTE* lk=*(BYTE**)(*(BYTE**)(root+0x2F3FC)+4);
  unsigned h=*(unsigned*)(lk+0x11C), off=*(unsigned*)(lk+0x120);
  *lkOut=lk; return (BYTE*)(*(unsigned*)(h+0x28)+off);
}
/* ---- Events that share a start point ----
   The game reuses one location record for several events meant for different cars, so with every event
   open they stack on the same spot. Each event in such a group gets its own start point, moved along the
   road (the location's facing direction) by SPREAD_STEP metres per event: 0, +s, -s, +2s, ...
   How: the game looks an event's location up with 0x6E56F0 (event -> location id) and then turns the id
   into a position with 0x53C020. When 0x6E56F0 answers for a spread event, the next 0x53C020 call for that
   id returns a shifted copy of the location record instead of the shared one. */
#define SPREAD_MAX 512
typedef int* (__fastcall *EvLocFn2)(void*,void*,int*,int);
typedef float* (__fastcall *PosFn2)(void*,void*,int);
static EvLocFn2 g_origEvLoc; static PosFn2 g_origPos;
static int g_spreadOn=1; static float g_spreadStep=10.0f;
static struct { int ev, loc; signed char k; } g_spread[SPREAD_MAX]; static int g_nSpread=0;
static float g_spreadBuf[SPREAD_MAX][12];
static volatile int g_ctxArmed=0, g_ctxLoc=0, g_ctxIdx=-1;
static unsigned g_spreadRet[24]; static int g_nSpreadRet=0;
static void buildSpread(BYTE* lk,BYTE** arr,int n);
static BYTE** g_spreadArr=0; static int g_spreadN=0;
static int spreadFind(int ev){ for(int i=0;i<g_nSpread;i++) if(g_spread[i].ev==ev) return i; return -1; }
static int* __fastcall HookEvLoc(void* lk,void* edx,int* out,int ev){
  /* Group the events the first time the game asks for any event's location (and again if the list changes):
     the game caches start-zone positions when it creates them, often before any marker is built. */
  if(g_spreadOn && lk){ BYTE* h=*(BYTE**)((BYTE*)lk+0x11C);
    if(h){ BYTE* data=*(BYTE**)(h+0x28)+*(unsigned*)((BYTE*)lk+0x120);
      BYTE** arr=*(BYTE***)(data+0x10); int n=*(unsigned short*)(data+0x14);
      if(arr && arr!=g_sortBuf && n>0 && n<=1024 && (arr!=g_spreadArr || n!=g_spreadN)) buildSpread((BYTE*)lk,arr,n); } }   /* not our sorted copy */
  int* r=g_origEvLoc(lk,edx,out,ev);
  g_ctxArmed=0;
  if(g_nSpread && out && out[0]){ int i=spreadFind(ev);
    if(i>=0 && g_spread[i].k && g_spread[i].loc==out[0]){ g_ctxLoc=out[0]; g_ctxIdx=i; g_ctxArmed=1;
      unsigned ret=(unsigned)__builtin_return_address(0);
      if(g_nSpreadRet<24){ int k; for(k=0;k<g_nSpreadRet;k++) if(g_spreadRet[k]==ret) break;
        if(k==g_nSpreadRet){ g_spreadRet[g_nSpreadRet++]=ret; char b[96]; wsprintfA(b,"[spread] start point read by game code at %08X",ret); logf_(b); } } } }
  return r;
}
/* Facing direction of a location record, in the ground plane; 0 if the layout is not recognised.
   Both location layouts hold a rotation about the up axis (a quaternion (0,y,0,w)) after the position:
   the 48-byte kind at float 5, the other kind at float 4. The game's forward axis is +X. */
static int quatYaw(const float* q,float* y,float* w){
  float n=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
  if(n<0.98f || n>1.02f || q[0]<-0.05f || q[0]>0.05f || q[2]<-0.05f || q[2]>0.05f) return 0;
  *y=q[1]; *w=q[3]; return 1;
}
static int locForward(const float* f,float* fx,float* fz){
  float y,w;
  if(!quatYaw(f+5,&y,&w) && !quatYaw(f+4,&y,&w)) return 0;
  *fx=1.0f-2.0f*y*y; *fz=-2.0f*w*y; return 1;
}
static float* spreadCopy(int i,float* p){
  float fx,fz; if(!locForward(p,&fx,&fz)) return p;
  int k=g_spread[i].k; float d=g_spreadStep*(float)((k+1)/2)*((k&1)?1.0f:-1.0f);
  float* c=g_spreadBuf[i]; for(int j=0;j<12;j++) c[j]=p[j];
  c[0]+=fx*d; c[2]+=fz*d;
  return c;
}
static float* __fastcall HookPos(void* mgr,void* edx,int id){
  float* p=g_origPos(mgr,edx,id);
  if(!g_ctxArmed) return p;
  g_ctxArmed=0;
  int i=g_ctxIdx; if(!p || id!=g_ctxLoc || i<0 || i>=g_nSpread) return p;
  return spreadCopy(i,p);
}
/* The marker slots (20 x 0x10 at +0x4C: event id, location id, ...) are read back by two per-frame checks
   that look the location id up directly, without the event: 0x74AB90 picks the nearest slot (the event
   Z+A starts) and 0x74AD50 tests the start radius. Both have the slot in edi; the stub below hands its
   event id along so the event's own start point is used. */
float* __cdecl slotPos(void* mgr,int loc,int ev){
  float* p=g_origPos(mgr,0,loc);
  if(!p || !g_nSpread) return p;
  int i=spreadFind(ev); if(i<0 || !g_spread[i].k || g_spread[i].loc!=loc) return p;
  return spreadCopy(i,p);
}
/* The start-radius check (0x74AD50) takes the first slot whose radius the player is in, not the nearest,
   and its radius is wider than the spacing. Within a shared spot, only the event nearest the player
   answers with its real position; the others answer "far away" and fail the radius check. */
static float g_far[12]={1.0e7f,0,1.0e7f,0,0,0,0,0,0,0,0,0};
static BYTE* g_mkRoot=0;
float* __cdecl slotPosR(void* mgr,int loc,int ev){
  float* p=g_origPos(mgr,0,loc);
  if(!p || !g_nSpread) return p;
  int i=spreadFind(ev); if(i<0 || g_spread[i].loc!=loc) return p;
  float* mine=g_spread[i].k?spreadCopy(i,p):p;
  float* pp=g_mkRoot?playerPos(g_mkRoot):0; if(!pp) return mine;
  float dx=mine[0]-pp[0], dz=mine[2]-pp[2], dm=dx*dx+dz*dz;
  for(int j=0;j<g_nSpread;j++){ if(j==i || g_spread[j].loc!=loc) continue;
    float q0=p[0], q2=p[2];
    if(g_spread[j].k){ float fx,fz; if(locForward(p,&fx,&fz)){ int k=g_spread[j].k; float d=g_spreadStep*(float)((k+1)/2)*((k&1)?1.0f:-1.0f); q0+=fx*d; q2+=fz*d; } }
    float ex=q0-pp[0], ez=q2-pp[2];
    if(ex*ex+ez*ez < dm) return g_far; }                     /* another event of this spot is nearer */
  return mine;
}
void SlotPosStub(void); void SlotPosRStub(void);
__asm__(".globl _SlotPosStub\n_SlotPosStub:\n"
  "  movl (%edi),%eax\n  pushl %eax\n  pushl 8(%esp)\n  pushl %ecx\n  call _slotPos\n  addl $12,%esp\n  ret $4\n"
  ".globl _SlotPosRStub\n_SlotPosRStub:\n"
  "  movl (%edi),%eax\n  pushl %eax\n  pushl 8(%esp)\n  pushl %ecx\n  call _slotPosR\n  addl $12,%esp\n  ret $4\n");
static void installSlotPos(void){
  static const unsigned site[2]={0x0074AC56,0x0074ADEB};
  for(int k=0;k<2;k++){ BYTE* c=(BYTE*)site[k];
    if(c[0]!=0xE8 || (unsigned)(c+5+*(int*)(c+1))!=0x0053C020u){ logf_("[spread] marker slot check not found - Z+A may pick the wrong event"); return; } }
  for(int k=0;k<2;k++){ BYTE* c=(BYTE*)site[k]; DWORD old;
    VirtualProtect(c,5,0x40,&old); *(int*)(c+1)=(int)(BYTE*)(k?(void*)SlotPosRStub:(void*)SlotPosStub)-(int)(c+5);
    VirtualProtect(c,5,old,&old); FlushInstructionCache(GetCurrentProcess(),c,5); }
}
/* Group the events by location id once per event list. */
static void buildSpread(BYTE* lk,BYTE** arr,int n){
  if(!g_spreadOn || !g_origEvLoc || (arr==g_spreadArr && n==g_spreadN)) return;
  /* Grouped at the very first lookup, before the game creates any start zone (zones keep the position they
     get first). Every event in a group gets a place, ordered by event id so the result never changes. */
  g_spreadArr=arr; g_spreadN=n; g_nSpread=0;
  static int loc[1024]; if(n>1024) n=1024;
  for(int i=0;i<n;i++){ int out[2]={0,0}; g_origEvLoc(lk,0,out,*(int*)(arr[i]+0x18)); loc[i]=out[0]; }
  int groups=0;
  for(int i=0;i<n && g_nSpread<SPREAD_MAX;i++){ if(!loc[i]) continue;
    int first=1; for(int j=0;j<i;j++) if(loc[j]==loc[i]){ first=0; break; } if(!first) continue;
    int cnt=0; for(int j=i;j<n;j++) if(loc[j]==loc[i]) cnt++;
    if(cnt<2) continue;
    /* Members ordered by event id, not by list position: the game rebuilds the list in a different order
       after a reload, and the start triggers keep the position they got first, so an event must always
       get the same spot. */
    int ids[128], m=0;
    for(int j=i;j<n && m<128;j++) if(loc[j]==loc[i]){
      int id=*(int*)(arr[j]+0x18), q=m++;
      while(q>0 && ids[q-1]>id){ ids[q]=ids[q-1]; q--; } ids[q]=id; }
    if(m<2) continue;
    for(int k=0;k<m && g_nSpread<SPREAD_MAX;k++){
      g_spread[g_nSpread].ev=ids[k]; g_spread[g_nSpread].loc=loc[i]; g_spread[g_nSpread].k=(signed char)(k<120?k:120); g_nSpread++; }
    groups++; }
  char b[128]; wsprintfA(b,"[spread] %d start points shared by several events (%d events), spaced %d m apart",groups,g_nSpread,(int)g_spreadStep); logf_(b);
  if(g_playerCar) logCarEvents(g_playerCar);
}
/* Diagnostic: the events that list this car in their original car list, with their start location ids. */
static int g_lastCarLogged=0;
static void logCarEvents(int car){
  if(car==g_lastCarLogged || !g_spreadArr || !g_origEvLoc) return; g_lastCarLogged=car;
  BYTE** arr=g_spreadArr; int n=g_spreadN; char b[1400]; int o=wsprintfA(b,"[car events] %d is an original car in:",car), cnt=0;
  BYTE* lk=0; { BYTE* root=*(BYTE**)0x01177868; if(root) lk=*(BYTE**)(*(BYTE**)(root+0x2F3FC)+4); }
  for(int i=0;i<n && o<1300;i++){ BYTE* ev=arr[i]; int key=*(int*)(ev+0x5C); OrigRec* r=origFor(key);
    if(!r || !inOrig(r,car)) continue;
    int loc=0; if(lk){ int out[2]={0,0}; g_origEvLoc(lk,0,out,*(int*)(ev+0x18)); loc=out[0]; }
    int si=spreadFind(*(int*)(ev+0x18));
    o+=wsprintfA(b+o," ev %d (loc %d%s)",*(int*)(ev+0x18),loc,si>=0?", shared":""); cnt++; }
  wsprintfA(b+o," | %d events",cnt); logf_(b);
}
static void installSpreadHooks(void){
  static const BYTE kEL[6]={0x8B,0x91,0x1C,0x01,0x00,0x00}, kPS[7]={0x51,0x53,0x55,0x8B,0x6C,0x24,0x10};
  BYTE* a=(BYTE*)0x006E56F0; BYTE* b=(BYTE*)0x0053C020;
  for(int i=0;i<6;i++) if(a[i]!=kEL[i]){ logf_("[spread] event location lookup not found - start points not spread"); return; }
  for(int i=0;i<7;i++) if(b[i]!=kPS[i]){ logf_("[spread] location lookup not found - start points not spread"); return; }
  g_origPos=(PosFn2)hook(b,7,(void*)HookPos);
  g_origEvLoc=(EvLocFn2)hook(a,6,(void*)HookEvLoc);
  installSlotPos();
}
static int evCacheSync(BYTE* lk,BYTE** arr,int n){
  if(g_evCap<n){ int cap=n+64; BYTE* m=(BYTE*)VirtualAlloc(0,cap*(sizeof(EvPos)+8),0x3000,0x04); if(!m) return 0;
    g_ev=(EvPos*)m; g_evDist=(float*)(m+cap*sizeof(EvPos)); g_evIdx=(int*)(m+cap*(sizeof(EvPos)+4)); g_evCap=cap; g_evArr=0; }
  buildSpread(lk,arr,n);
  if(arr!=g_evArr || n!=g_evN){ for(int i=0;i<n;i++){ g_ev[i].ok=0; g_ev[i].placed=0; g_ev[i].skipped=0; g_ev[i].id=0; }
    g_evArr=arr; g_evN=n; }
  void* posMgr=*(void**)0x010EDAF0;
  for(int i=0;i<n;i++){ EvPos* e=&g_ev[i]; int id=*(int*)(arr[i]+0x18);
    if(e->ok && e->id==id) continue;
    e->id=id; e->ok=0; e->placed=0; e->skipped=0;
    if(!posMgr) continue;
    int out[2]={0,0}; ((EvLocFn)0x006E56F0)(lk,0,out,id);
    float* p=((PosFn)0x0053C020)(posMgr,0,out[0]); if(!p) continue;
    e->p[0]=p[0]; e->p[1]=p[1]; e->p[2]=p[2]; e->ok=1; }
  return 1;
}
static float evDist2(int i,const float* pp){ EvPos* e=&g_ev[i]; if(!e->ok) return 3.0e38f;
  float dx=e->p[0]-pp[0], dy=e->p[1]-pp[1], dz=e->p[2]-pp[2]; return dx*dx+dy*dy+dz*dz; }
static int markerHas(BYTE* me,int id){ int cnt=*(int*)(me+0x18C); if(cnt>MARKER_CAP) cnt=MARKER_CAP;
  for(int m=0;m<cnt;m++) if(*(int*)(me+0x4C+m*0x10)==id) return 1; return 0; }


static int placeMarkers_(BYTE* me,void* edx,unsigned ret){
  BYTE* root=rootFromMarkers(me); float* pp=root?playerPos(root):0;
  if(!g_allEvents || !root || !pp) return 0;
  BYTE* lk; BYTE* data=eventData(root,&lk); int n=*(unsigned short*)(data+0x14);
  BYTE** arr=*(BYTE***)(data+0x10);
  if(n<=0||n>1024) return 0;
  if(g_sortCap<n){ g_sortBuf=(BYTE**)VirtualAlloc(0,(n+64)*4,0x3000,0x04); g_sortCap=g_sortBuf?n+64:0; }
  if(!g_sortBuf || !evCacheSync(lk,arr,n)) return 0;
  int* idx=g_evIdx; float* dist=g_evDist;
  for(int i=0;i<n;i++){ idx[i]=i; dist[i]=evDist2(i,pp); }
  for(int i=1;i<n;i++){ int e=idx[i]; float dv=dist[e]; int j=i-1;      /* insertion sort by distance, nearest first */
    while(j>=0 && dist[idx[j]]>dv){ idx[j+1]=idx[j]; j--; } idx[j+1]=e; }
  for(int k=0;k<n;k++) g_sortBuf[k]=arr[idx[k]];
  if(ret==0x00755362){
    /* refresh: every marker is flagged for removal. Drop the far ones now so near events fit;
       keep the ones still among the nearest events (the game re-confirms them). */
    int cnt=*(int*)(me+0x18C);
    for(int m=0;m<cnt && m<64;m++){ BYTE* ent=me+0x4C+m*0x10; int id=*(int*)ent;
      for(int k=0;k<n && k<MARKER_CAP;k++) if(g_ev[idx[k]].id==id){ ent[0xC]=0; break; } }
    ((Thiscall0v)0x00755160)(me,0);                        /* removes the far (still flagged) markers */
    cnt=*(int*)(me+0x18C);
    for(int m=0;m<cnt;m++) me[0x4C+m*0x10+0xC]=1;          /* survivors flagged again; the game unflags the ones it re-finds */
  }
  *(BYTE***)(data+0x10)=g_sortBuf;
  { long long t0=pnow(); g_origPlaceMarkers(me,edx); padd(P_PLACE_GAME,t0); }
  *(BYTE***)(data+0x10)=arr;
  /* Remember which events got a marker, and which nearer ones the game passed over (not available
     to this car right now), so the update check below does not keep asking for them. */
  int cnt=*(int*)(me+0x18C), last=-1;
  for(int k=0;k<n;k++){ EvPos* e=&g_ev[idx[k]]; e->placed=(BYTE)markerHas(me,e->id); if(e->placed) last=k; }
  for(int k=0;k<n;k++){ EvPos* e=&g_ev[idx[k]]; e->skipped=(BYTE)(!e->placed && (cnt<MARKER_CAP || k<last)); }
  return 1;
}
static void __fastcall HookPlaceMarkers(BYTE* me,void* edx){
  unsigned ret=(unsigned)__builtin_return_address(0);
  long long t0=pnow();
  if(!placeMarkers_(me,edx,ret)){ g_origPlaceMarkers(me,edx); padd(P_PLACE_GAME,t0); return; }
  padd(P_PLACE,t0);
}
/* Is a rebuild worth it? Only if an event the game would show is clearly nearer than the farthest marker. */
static int markersStale(BYTE* me,BYTE* root,const float* pp){
  BYTE* lk; BYTE* data=eventData(root,&lk); int n=*(unsigned short*)(data+0x14);
  BYTE** arr=*(BYTE***)(data+0x10);
  if(!g_ev || arr!=g_evArr || n!=g_evN) return 1;             /* event list changed: let the game rebuild */
  int cnt=*(int*)(me+0x18C); if(cnt<MARKER_CAP) return 0;   /* every event that can be shown already is */
  float far=0; for(int i=0;i<n;i++) if(g_ev[i].placed){ float d=evDist2(i,pp); if(d>far) far=d; }
  far*=0.81f;                                                /* must be at least 10% nearer: no flip-flopping */
  for(int i=0;i<n;i++){ EvPos* e=&g_ev[i]; if(!e->ok||e->placed||e->skipped) continue;
    if(evDist2(i,pp)<far) return 1; }
  return 0;
}
static int __fastcall HookMarkerUpdate(BYTE* me,void* edx){
  long long t0=pnow();
  if(g_allEvents){ BYTE* root=rootFromMarkers(me); float* pp=root?playerPos(root):0; g_mkRoot=root;
    if(pp){ float dx=pp[0]-g_lastCenter[0], dy=pp[1]-g_lastCenter[1], dz=pp[2]-g_lastCenter[2];
      if(!g_haveCenter || dx*dx+dy*dy+dz*dz > CHECK_DIST*CHECK_DIST){
        g_lastCenter[0]=pp[0]; g_lastCenter[1]=pp[1]; g_lastCenter[2]=pp[2];
        if(g_haveCenter){ if(markersStale(me,root,pp)){ *(int*)(me+0x1E0)=-1; g_rebuildAsked++; }   /* game rebuilds its markers this frame */
                          else g_rebuildSkipped++; }
        g_haveCenter=1; } } }
  padd(P_UPDATE,t0);
  return g_origMarkerUpdate(me,edx);
}
/* Profile=2: time every call the marker builder makes, to find where its time goes. */
#define NSITE 21
static Perf g_site[NSITE];
static void sadd(int i,long long t0){ long long d=pnow()-t0; Perf* p=&g_site[i]; p->n++; p->tot+=d; if(d>p->max) p->max=d; }
static int __fastcall S0(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x6F0F00)(c,e,a0); sadd(0,t); return r; }
static int __fastcall S1(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x6F0F00)(c,e,a0); sadd(1,t); return r; }
static int __fastcall S2(void* c,void* e){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*))0x6BF330)(c,e); sadd(2,t); return r; }
static int __fastcall S3(void* c,void* e){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*))0x6C2D80)(c,e); sadd(3,t); return r; }
static int __fastcall S4(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0xAC54C0)(c,e,a0); sadd(4,t); return r; }
static int __fastcall S5(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x6E3A40)(c,e,a0); sadd(5,t); return r; }
static int __fastcall S6(void* c,void* e){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*))0x6E0520)(c,e); sadd(6,t); return r; }
static int __fastcall S7(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x688F60)(c,e,a0); sadd(7,t); return r; }
static int __fastcall S8(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x68F190)(c,e,a0); sadd(8,t); return r; }
static int __fastcall S9(void* c,void* e,int a0,int a1){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int))0x643B40)(c,e,a0,a1); sadd(9,t); return r; }
static int __fastcall S10(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x643C10)(c,e,a0); sadd(10,t); return r; }
static int __fastcall S11(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0xF5E285)(c,e,a0); sadd(11,t); return r; }
static int __fastcall S12(void* c,void* e,int a0,int a1,int a2){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int,int))0x6F0B60)(c,e,a0,a1,a2); sadd(12,t); return r; }
static int __fastcall S13(void* c,void* e){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*))0x6402E0)(c,e); sadd(13,t); return r; }
static int __fastcall S14(void* c,void* e,int a0,int a1,int a2){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int,int))0x6ECA10)(c,e,a0,a1,a2); sadd(14,t); return r; }
static int __fastcall S15(void* c,void* e){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*))0x6E0430)(c,e); sadd(15,t); return r; }
static int __fastcall S16(void* c,void* e,int a0,int a1){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int))0x6E56F0)(c,e,a0,a1); sadd(16,t); return r; }
static int __fastcall S17(void* c,void* e,int a0){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int))0x53C020)(c,e,a0); sadd(17,t); return r; }
static int __fastcall S18(void* c,void* e,int a0,int a1){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int))0x6E58A0)(c,e,a0,a1); sadd(18,t); return r; }
static int __fastcall S19(void* c,void* e,int a0,int a1){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int))0x723E50)(c,e,a0,a1); sadd(19,t); return r; }
static int __fastcall S20(void* c,void* e,int a0,int a1,int a2,int a3,int a4,int a5){ long long t=pnow(); int r=((int(__fastcall*)(void*,void*,int,int,int,int,int,int))0x793350)(c,e,a0,a1,a2,a3,a4,a5); sadd(20,t); return r; }
static const struct { unsigned site, target; void* fn; } kSites[NSITE]={{0x74A61F,0x6F0F00,(void*)S0},{0x74A639,0x6F0F00,(void*)S1},{0x74A655,0x6BF330,(void*)S2},{0x74A65C,0x6C2D80,(void*)S3},{0x74A702,0xAC54C0,(void*)S4},{0x74A72B,0x6E3A40,(void*)S5},{0x74A77A,0x6E0520,(void*)S6},{0x74A7B6,0x688F60,(void*)S7},{0x74A7D3,0x68F190,(void*)S8},{0x74A7FC,0x643B40,(void*)S9},{0x74A818,0x643C10,(void*)S10},{0x74A82C,0xF5E285,(void*)S11},{0x74A856,0x6F0B60,(void*)S12},{0x74A874,0x6402E0,(void*)S13},{0x74A89D,0x6ECA10,(void*)S14},{0x74A8B9,0x6E0430,(void*)S15},{0x74A8E0,0x6E56F0,(void*)S16},{0x74A8F0,0x53C020,(void*)S17},{0x74A962,0x6E58A0,(void*)S18},{0x74AA11,0x723E50,(void*)S19},{0x74AAAE,0x793350,(void*)S20}};
static void installSiteProfiler(void){
  for(int i=0;i<NSITE;i++){ BYTE* c=(BYTE*)kSites[i].site;
    if(c[0]!=0xE8 || (unsigned)(c+5+*(int*)(c+1))!=kSites[i].target){ logf_("[perf] call site mismatch - builder profiler off"); return; } }
  for(int i=0;i<NSITE;i++){ BYTE* c=(BYTE*)kSites[i].site; DWORD old;
    VirtualProtect(c,5,0x40,&old); *(int*)(c+1)=(int)(BYTE*)kSites[i].fn-(int)(c+5); VirtualProtect(c,5,old,&old);
    FlushInstructionCache(GetCurrentProcess(),c,5); }
  logf_("[perf] marker builder call sites instrumented");
}
static void siteReport(long long freq){
  char b[1800]; int o=0;
  o+=wsprintfA(b+o,"[perf] builder calls:");
  for(int i=0;i<NSITE;i++){ Perf p=g_site[i]; if(!p.n) continue;
    unsigned tot=(unsigned)(p.tot*1000000/freq), mx=(unsigned)(p.max*1000000/freq);
    o+=wsprintfA(b+o," %X->%X %u x, total %uus, max %uus |",kSites[i].site,kSites[i].target,p.n,tot,mx);
    if(o>1600) break; }
  logf_(b);
  for(int i=0;i<NSITE;i++){ g_site[i].n=0; g_site[i].tot=0; g_site[i].max=0; }
}
static void installMarkerHooks(void){
  static const BYTE pm[6]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
  static const BYTE mu[5]={0x83,0xEC,0x0C,0x53,0x56};
  static const BYTE rm[5]={0x83,0xEC,0x08,0x55,0x56};
  BYTE *a=(BYTE*)0x0074A600,*b=(BYTE*)0x00755220,*c=(BYTE*)0x00755160;
  for(int i=0;i<6;i++) if(a[i]!=pm[i]){ logf_("[events] marker functions not found"); return; }
  for(int i=0;i<5;i++) if(b[i]!=mu[i]||c[i]!=rm[i]){ logf_("[events] marker functions not found"); return; }
  g_origPlaceMarkers=(Thiscall0v)hook(a,6,(void*)HookPlaceMarkers);
  g_origMarkerUpdate=(Thiscall0i)hook(b,5,(void*)HookMarkerUpdate);
  if(g_profile>=2) installSiteProfiler();
}

static const BYTE kExpAW[5]={0x51,0x55,0x56,0x8B,0xF1};
static const BYTE kExpLK[6]={0x53,0x55,0x8B,0x6C,0x24,0x10};
static void installEvents(void){
  if(!g_allEvents) return;
  BYTE* w=(BYTE*)0x006E65E0;
  for(int i=0;i<5;i++) if(w[i]!=kExpAW[i]){ logf_("[events] award function not found - feature disabled"); g_allEvents=0; return; }
  for(int i=0;i<6;i++) if(((BYTE*)0x006E5DC0)[i]!=kExpLK[i]){ logf_("[events] lookup function not found - feature disabled"); g_allEvents=0; return; }
  g_origAward=(AwardFn)hook(w,5,(void*)HookAward);
  installEventFixes();
  installViewHooks();
  installStatsHook();
  if(g_spreadOn) installSpreadHooks();
  installMarkerHooks();
}


static int install(void){
  BYTE* a=(BYTE*)LOAD_ADDR; BYTE* s=(BYTE*)SET_ADDR;
  if(!readable(a)||!readable(s)||!matches(a,kExpected)||!matches(s,kExpSet)) return 0;
  g_origSet=(SetSlotFn)hook(s,5,(void*)HookSet);
  { BYTE* f=(BYTE*)PRE_ADDR; int ok=readable(f); for(int i=0;ok&&i<9;i++) if(f[i]!=kExpPre[i]) ok=0;
    if(ok){ DWORD old; VirtualProtect(f,9,0x40,&old); f[0]=0xE9; *(int*)(f+1)=(int)(BYTE*)PreStub-(int)(f+5);
      for(int i=5;i<9;i++) f[i]=0x90; VirtualProtect(f,9,old,&old); FlushInstructionCache(GetCurrentProcess(),f,9); }
    else logf_("ERROR: preload hook not installed"); }
  { BYTE* f=(BYTE*)PRE2_ADDR; int ok=readable(f); for(int i=0;ok&&i<9;i++) if(f[i]!=kExpPre[i]) ok=0;
    if(ok){ DWORD old; VirtualProtect(f,9,0x40,&old); f[0]=0xE9; *(int*)(f+1)=(int)(BYTE*)Pre2Stub-(int)(f+5);
      for(int i=5;i<9;i++) f[i]=0x90; VirtualProtect(f,9,old,&old); FlushInstructionCache(GetCurrentProcess(),f,9); }
    else logf_("ERROR: preload hook 2 not installed"); }
  { BYTE* f=(BYTE*)PM_ADDR; int ok=readable(f); for(int i=0;ok&&i<8;i++) if(f[i]!=kExpPm[i]) ok=0;
    if(ok){ DWORD old; VirtualProtect(f,8,0x40,&old); f[0]=0xE9; *(int*)(f+1)=(int)(BYTE*)PmStub-(int)(f+5);
      for(int i=5;i<8;i++) f[i]=0x90; VirtualProtect(f,8,old,&old); FlushInstructionCache(GetCurrentProcess(),f,8); }
    else logf_("ERROR: racer setup hook not installed"); }
  { BYTE* f=(BYTE*)INTRO_ADDR; int ok=readable(f); for(int i=0;ok&&i<12;i++) if(f[i]!=kExpIntro[i]) ok=0;
    if(ok){ DWORD old; VirtualProtect(f,10,0x40,&old); f[0]=0xE9; *(int*)(f+1)=(int)(BYTE*)IntroStub-(int)(f+5);
      for(int i=5;i<10;i++) f[i]=0x90; VirtualProtect(f,10,old,&old); FlushInstructionCache(GetCurrentProcess(),f,10); }
    else logf_("ERROR: race intro hook not installed"); }
  installEvents();
  return 1;
}

static void path(char* out,const char* ext){
  int n=0; while(g_dir[n]){out[n]=g_dir[n];n++;}
  while(n&&out[n-1]!='.')n--; for(int i=0;ext[i];i++)out[n++]=ext[i]; out[n]=0;
}

static void perfReport(long long freq){
  char b[2048]; int o=0; DWORD t=(GetTickCount()-g_t0)/1000;
  o+=wsprintfA(b+o,"[perf %us] rebuilds asked %u, avoided %u |",t,g_rebuildAsked,g_rebuildSkipped);
  for(int i=0;i<P_N;i++){ Perf p=g_perf[i]; if(!p.n) continue;
    unsigned avg=(unsigned)(p.tot*1000000/freq/p.n), mx=(unsigned)(p.max*1000000/freq);
    o+=wsprintfA(b+o," %s %u calls avg %uus max %uus",kPerfName[i],p.n,avg,mx);
    if(g_caller[i][0]){ o+=wsprintfA(b+o," from"); for(int k=0;k<NCALLER&&g_caller[i][k];k++) o+=wsprintfA(b+o," %X(%u)",g_caller[i][k],g_callerN[i][k]); }
    o+=wsprintfA(b+o," |"); if(o>1700) break; }
  logf_(b);
  for(int i=0;i<P_N;i++){ g_perf[i].n=0; g_perf[i].tot=0; g_perf[i].max=0; for(int k=0;k<NCALLER;k++) g_caller[i][k]=g_callerN[i][k]=0; } g_rebuildAsked=g_rebuildSkipped=0;
}

/* Crash report: logs the first few hard exceptions (address, registers, return addresses on the stack),
   marking addresses that are inside OpenRaces.asi. The game's own handling is not changed. */
static int g_nCrash=0;
static void addrName(char* o,unsigned a){
  unsigned base=(unsigned)g_self, size=base?*(unsigned*)(base+*(unsigned*)(base+0x3C)+0x50):0;
  if(base && a>=base && a<base+size) wsprintfA(o,"OpenRaces+%X",a-base); else wsprintfA(o,"%08X",a);
}
static long __stdcall CrashLog(void* xp){
  unsigned* rec=*(unsigned**)xp; BYTE* ctx=((BYTE**)xp)[1]; unsigned code=rec[0];
  if((code&0xF0000000)!=0xC0000000 || code==0xC0000027 || g_nCrash>=4) return 0;   /* only hard faults */
  g_nCrash++;
  char b[900], a[40]; DWORD t=GetTickCount()-g_t0; addrName(a,rec[3]);
  int n=wsprintfA(b,"[crash %u.%us] exception %08X at %s",t/1000,(t%1000)/100,code,a);
  if(code==0xC0000005) n+=wsprintfA(b+n," (%s %08X)",rec[5]?"writing":"reading",rec[6]);
  n+=wsprintfA(b+n," eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X esp %08X; stack:",
     *(unsigned*)(ctx+0xB0),*(unsigned*)(ctx+0xA4),*(unsigned*)(ctx+0xAC),*(unsigned*)(ctx+0xA8),
     *(unsigned*)(ctx+0xA0),*(unsigned*)(ctx+0x9C),*(unsigned*)(ctx+0xB4),*(unsigned*)(ctx+0xC4));
  unsigned esp=*(unsigned*)(ctx+0xC4), base=(unsigned)g_self;
  unsigned size=base?*(unsigned*)(base+*(unsigned*)(base+0x3C)+0x50):0;
  int k=0; for(unsigned q=esp;k<20 && q<esp+0x1000;q+=4){ if(((q&0xFFF)==0 || q==esp) && !readable((void*)q)) break;
    unsigned v=*(unsigned*)q;
    if((v>0x401000&&v<0xF82000) || (base && v>=base && v<base+size)){ addrName(a,v); n+=wsprintfA(b+n," %s",a); k++; } }
  logf_(b); return 0;
}

static DWORD __stdcall worker(void* x){
  char ini[520], lg[520], b[128];
  path(ini,"ini"); path(lg,"log");
  g_enabled=GetPrivateProfileIntA("Settings","Enabled",1,ini);
  g_noDupes=GetPrivateProfileIntA("Settings","AvoidDuplicateOpponents",1,ini);
  g_avoidPlayer=GetPrivateProfileIntA("Settings","AvoidPlayerCar",1,ini);
  g_logOn=GetPrivateProfileIntA("Settings","WriteLog",1,ini);
  g_seqFixOn=GetPrivateProfileIntA("Settings","FixRaceIntro",1,ini);
  g_skipMW=GetPrivateProfileIntA("Settings","SkipMostWantedRaces",1,ini);
  g_paint=GetPrivateProfileIntA("Settings","RandomizePaint",1,ini);
  g_allEvents=GetPrivateProfileIntA("Settings","AllEventsForAllCars",1,ini);
  g_newFlagFix=GetPrivateProfileIntA("Settings","FixNewEventsFlag",1,ini);
  g_profile=GetPrivateProfileIntA("Settings","Profile",0,ini);
  g_spreadOn=GetPrivateProfileIntA("Settings","SpreadSharedStarts",1,ini);
  g_spreadStep=(float)GetPrivateProfileIntA("Settings","SpreadDistance",10,ini);
  if(g_logOn) g_log=CreateFileA(lg,0x40000000,1,0,2,0x80,0);
  if(g_logOn) AddVectoredExceptionHandler(1,CrashLog);
  long long t; QueryPerformanceCounter(&t); g_rng^=(unsigned)t^(unsigned)(t>>32)^GetTickCount(); if(!g_rng)g_rng=1;
  logf_("OpenRaces - waiting for game code to unpack...");
  /* NFS13.exe is decrypted by its DRM stub after DLLs load, so wait for the real bytes. */
  for(int i=0;i<12000;i++){
    if(install()){ wsprintfA(b,"Hooks installed (v1.3.4 test 11). %d cars in the class table.",NCARS); logf_(b);
      /* keep the event table opened up (it is patched once loaded, and again if the game reloads it) */
      g_t0=GetTickCount();
      /* Re-check the event table every 0.3 s until it is patched, then every 2 s (the game only reloads it on loading screens). */
      long long freq=1; QueryPerformanceFrequency(&freq); if(freq<=0) freq=1;
      g_slowTicks=freq/1000;   /* [slow] lines for any single hook call over 1 ms */
#ifdef SAMPLER
      if(g_profile>=3){ installFrameClock(); CreateThread(0,0,sampler,0,0,0); logf_("[sampler] on"); }
#endif
      for(int k=0;;k++){
        if(g_allEvents && !g_origView && k%(g_nOrig?20:3)==0) patchEvents();
        if(g_profile && k%100==99){ perfReport(freq); if(g_profile>=2) siteReport(freq); }
        Sleep(100); }
      return 0; }
    Sleep(10);
  }
  logf_("ERROR: loader function not found - this build only supports NFS13.exe v1.4.0.0. Nothing was changed.");
  return 0;
}

BOOL __stdcall DllMain(HANDLE h,DWORD r,void* x){
  if(r==1){ g_self=h; GetModuleFileNameA(h,g_dir,512); CreateThread(0,0,worker,0,0,0); }
  return 1;
}
