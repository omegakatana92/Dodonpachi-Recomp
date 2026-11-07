/* DoDonPachi static recompilation runtime: CPU state + helpers (no interpreter) */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64; typedef uint64_t u64;

extern u32 D[8], A[8];
extern u32 fX, fN, fZ, fV, fC;      /* each 0/1 */
extern u32 sr_sys;                  /* supervisor bit + irq mask, upper byte of SR */
extern u32 g_tick, g_tick_limit;

/* bus (implemented in hw.c) */
u32 bus_rd8(u32 a); u32 bus_rd16(u32 a); u32 bus_rd32(u32 a);
void bus_wr8(u32 a,u32 v); void bus_wr16(u32 a,u32 v); void bus_wr32(u32 a,u32 v);
void service_irq(void);
void dispatch(u32 pc);              /* dynamic call into a recompiled function by ROM address */
void trap_exception(int vec, u32 pc);

#define RD8(a)  bus_rd8(a)
#define RD16(a) bus_rd16(a)
#define RD32(a) bus_rd32(a)
#define WR8(a,v)  bus_wr8((a),(v))
#define WR16(a,v) bus_wr16((a),(v))
#define WR32(a,v) bus_wr32((a),(v))

#define MASKSZ(sz) ((sz)==1?0xffu:(sz)==2?0xffffu:0xffffffffu)
#define MSBSZ(sz)  ((sz)==1?0x80u:(sz)==2?0x8000u:0x80000000u)
#define SEXT(v,sz) ((sz)==1?(u32)(s32)(s8)(v):(sz)==2?(u32)(s32)(s16)(v):(u32)(v))
static inline u32 RDSZ(u32 a,int sz){ return sz==1?RD8(a):sz==2?RD16(a):RD32(a); }
static inline void WRSZ(u32 a,u32 v,int sz){ if(sz==1)WR8(a,v); else if(sz==2)WR16(a,v); else WR32(a,v); }
static inline u32 REGW(u32 reg,u32 v,int sz){ /* merge into low part of data reg */
    return sz==4 ? v : (reg & ~MASKSZ(sz)) | (v & MASKSZ(sz)); }

#define SETNZ(r,sz) do{ fN=((r)&MSBSZ(sz))!=0; fZ=(((r)&MASKSZ(sz))==0); }while(0)
#define LOGIC_FLAGS(r,sz) do{ SETNZ(r,sz); fV=0; fC=0; }while(0)

static inline u32 alu_add(u32 s,u32 d,int sz,int setx){
    u64 m=MASKSZ(sz); u64 r=((u64)(s&m))+((u64)(d&m)); u32 res=(u32)(r&m);
    fC=(r>m); fV=(((s^res)&(d^res))&MSBSZ(sz))!=0; if(setx)fX=fC; SETNZ(res,sz); return res; }
static inline u32 alu_sub(u32 s,u32 d,int sz,int setx){ /* d - s */
    u32 m=MASKSZ(sz); u32 res=((d&m)-(s&m))&m;
    fC=((s&m)>(d&m)); fV=(((s^d)&(res^d))&MSBSZ(sz))!=0; if(setx)fX=fC; SETNZ(res,sz); return res; }
static inline u32 alu_neg(u32 d,int sz){ u32 m=MASKSZ(sz); u32 res=(0-(d&m))&m;
    fC=((d&m)!=0); fX=fC; fV=((d&res)&MSBSZ(sz))!=0; SETNZ(res,sz); return res; }
static inline u32 alu_abcd(u32 s,u32 d){
    u32 lo=(s&0xf)+(d&0xf)+fX; u32 res=lo;
    if(res>9) res+=6;
    res+=(s&0xf0)+(d&0xf0);
    fX=fC=(res>0x99); if(fC) res-=0xa0;
    fV=0; /* 68000 V undefined; Musashi: computed from pre-correction, tested below */
    if(res&0xff) fZ=0; fN=(res&0x80)!=0; return res&0xff; }
static inline u32 alu_sbcd(u32 s,u32 d){
    u32 res=(d&0xf)-(s&0xf)-fX;
    if(res>9) res-=6;
    res+=(d&0xf0)-(s&0xf0);
    fX=fC=(res>0x99); if(fC) res+=0xa0;
    fV=0; if(res&0xff) fZ=0; fN=(res&0x80)!=0; return res&0xff; }

/* shifts/rotates: kind 0 lsl,1 lsr,2 asl,3 asr,4 rol,5 ror */
static inline u32 alu_shift(int kind,u32 v,u32 cnt,int sz){
    u32 m=MASKSZ(sz), msb=MSBSZ(sz); u32 x=v&m; int bits=sz*8; u32 c=0; u32 vf=0;
    cnt&=63;
    if(kind>=4){ u32 n=cnt%bits; if(cnt==0){fC=0;}
        else{ if(kind==4){ x=((x<<n)|(x>>(bits-n)))&m; c=x&1; } else { x=((x>>n)|(x<<(bits-n)))&m; c=(x&msb)!=0; } fC=c; }
        fV=0; SETNZ(x,sz); return x; }
    if(cnt==0){ fC=0; fV=0; SETNZ(x,sz); return x; }
    switch(kind){
    case 0: /* lsl */ if(cnt>bits){c=0;x=0;} else { c=(x>>(bits-cnt))&1; x=(cnt==bits)?0:(x<<cnt)&m; } fX=fC=c; fV=0; break;
    case 1: /* lsr */ if(cnt>bits){c=0;x=0;} else { c=(x>>(cnt-1))&1; x=(cnt==bits)?0:(x>>cnt); } fX=fC=c; fV=0; break;
    case 2: { /* asl */ u32 sign=(x&msb)?1:0; u32 full=m; u32 lost; 
        if(cnt>=bits){ c=(cnt==bits)?(x&1):0; lost=x; x=0; vf=(lost!=0); }
        else { c=(x>>(bits-cnt))&1; u32 top=(x>>(bits-1-cnt))&((1u<<(cnt+1))-1); vf=!(top==0||top==((1u<<(cnt+1))-1)); x=(x<<cnt)&m; }
        (void)sign;(void)full; fX=fC=c; fV=vf; break; }
    case 3: { /* asr */ s32 sx=(s32)SEXT(x,sz); if(cnt>=bits){ c=(x&msb)!=0; x=c?m:0; } else { c=(x>>(cnt-1))&1; x=((u32)(sx>>cnt))&m; } fX=fC=c; fV=0; break; }
    }
    SETNZ(x,sz); return x; }

/* ---- call-stack sanity (debug aid; catches code that unbalances the 68k stack) and irq polling */
extern u32 sh_stack[4096]; extern int sh_sp;
void sh_mismatch(u32 expect,u32 got);
#define SHADOW_PUSH(x) do{ if(sh_sp<4096) sh_stack[sh_sp]=(x); sh_sp++; }while(0)
#define SHADOW_POP(ra) do{ sh_sp--; if(sh_sp>=0&&sh_sp<4096&&sh_stack[sh_sp]!=(ra)) sh_mismatch(sh_stack[sh_sp],(ra)); }while(0)
extern int g_unwind; void rts_handle(u32 ra);
#define SHADOW_CHECK(x) do{ if(g_unwind){ g_unwind--; return; } }while(0)
extern u64 g_polls;
extern u64 g_cyc, g_next_event; void irq_recheck(void);
#define POLL() do{ g_polls++; if(g_cyc>=g_next_event) service_irq(); }while(0)

extern u32 g_site;
extern u32 g_poll;
extern int g_trace; void ftrace(u32 f);
extern u32 g_lastfn;
#define FTRACE(x) do{ g_lastfn=(x); if(g_trace) ftrace(x); }while(0)
void dbghit(u32 a);
#define DBGHIT(x) dbghit(x)
