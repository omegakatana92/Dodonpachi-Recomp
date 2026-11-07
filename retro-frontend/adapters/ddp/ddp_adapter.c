/* DoDonPachi (Cave CV0xx, ddonpach) runtime as a frontend adapter.
   The recompiled 68000 program (game.c) runs unchanged; this file provides the CPU globals it expects, the cycle-driven
   frame scheduler, interrupt delivery, and the bridge to the frontend host (input, audio, video, pacing, stop). */
#include "../../frontend/fe_adapter.h"
#include "rt/rt.h"
#include "hw/hw.h"
#include <setjmp.h>
#include <time.h>

u32 D[8],A[8],fX,fN,fZ,fV,fC,sr_sys,g_tick,g_tick_limit;
u64 g_polls,g_cyc,g_next_event,g_frame_end;
u32 sh_stack[4096]; int sh_sp; u32 g_site,g_poll,g_lastfn; int g_trace,g_unwind;
#define CPF 278016ull                         /* 16 MHz * 271.5 lines / 15625 Hz */
extern int  irq_line(void); extern void ymz_init(void); extern void eeprom_init_load(void); extern void bus_reset(void); extern void video_reset(void);
extern int  ymz_end_frame(s16 *out,int maxout); extern uint64_t ymz_state_hash(void); extern int is_cont(u32 a);
extern void ddp_nv_override(const uint8_t *b,int n); extern int ddp_nv_snapshot(uint8_t *out); extern void ddp_set_nv_path(const char *p);
void f_0052ea(void);
void ftrace(u32 f){ (void)f; } void dbghit(u32 a){ (void)a; }

static const FeHost *H; static jmp_buf stop_jb; static u32 untraced_addr; static int coin_t[2], coin_prev[2]; static char save_dir[900];
static FeInputState cur_in;

/* ---------------- control-flow support used by the generated code ---------------- */
void rts_handle(u32 ra){
    if(sh_sp>0&&sh_sp<=4096&&sh_stack[sh_sp-1]==ra){ sh_sp--; return; }
    for(int j=1;j<=32&&j<sh_sp&&sh_sp<=4096;j++) if(sh_stack[sh_sp-1-j]==ra){ g_unwind=j; sh_sp-=j+1; return; }
    if(!is_cont(ra)&&H){ char m[96]; snprintf(m,sizeof m,"rts to unexpected address %06x",ra); H->log(H->ctx,1,m); }
    dispatch(ra&0xffffff); }
void sh_mismatch(u32 e,u32 g){ (void)e; (void)g; sh_sp=0; }
void untraced_hit(u32 a){ untraced_addr=a; longjmp(stop_jb,2); }
void trap_exception(int vec,u32 pc){ u32 sr=(sr_sys<<8)|(fX<<4)|(fN<<3)|(fZ<<2)|(fV<<1)|fC; A[7]-=4; WR32(A[7],pc); A[7]-=2; WR16(A[7],sr); sr_sys=0x20|(sr_sys&7); g_cyc+=34; dispatch(RD32(vec*4)); }

/* ---------------- interrupts and the frame boundary ---------------- */
void irq_recheck(void){ if(irq_line()&&(sr_sys&7)==0) g_next_event=g_cyc; }
static void deliver_irq(void){ u32 sr=(sr_sys<<8)|(fX<<4)|(fN<<3)|(fZ<<2)|(fV<<1)|fC; A[7]-=4; WR32(A[7],0); A[7]-=2; WR16(A[7],sr); sr_sys=0x20|1; g_cyc+=44; dispatch(RD32(25*4)&0xffffff); }
static void map_input(const FeInputState *in){
    uint32_t b=in->buttons[0],c=in->buttons[1]; u16 v=0xffff, w=0xf7ff;
    int c1=!!(b&FE_BTN_COIN), c2=!!(c&FE_BTN_COIN); if(c1&&!coin_prev[0]) coin_t[0]=6; coin_prev[0]=c1; if(coin_t[0]>0){ coin_t[0]--; c1=1; } else c1=0;
    if(c2&&!coin_prev[1]) coin_t[1]=6; coin_prev[1]=c2; if(coin_t[1]>0){ coin_t[1]--; c2=1; } else c2=0;
    if(b&FE_BTN_UP) v&=~1; if(b&FE_BTN_DOWN) v&=~2; if(b&FE_BTN_LEFT) v&=~4; if(b&FE_BTN_RIGHT) v&=~8; if(b&FE_BTN_1) v&=~0x10; if(b&FE_BTN_2) v&=~0x20; if(b&FE_BTN_3) v&=~0x40; if(b&FE_BTN_START) v&=~0x80; if(c1) v&=~0x100; if(b&FE_BTN_SERVICE) v&=~0x200;
    if(c&FE_BTN_UP) w&=~1; if(c&FE_BTN_DOWN) w&=~2; if(c&FE_BTN_LEFT) w&=~4; if(c&FE_BTN_RIGHT) w&=~8; if(c&FE_BTN_1) w&=~0x10; if(c&FE_BTN_2) w&=~0x20; if(c&FE_BTN_3) w&=~0x40; if(c&FE_BTN_START) w&=~0x80; if(c2) w&=~0x100;
    input_set(v,w); }
static uint64_t hash_state(void){
    uint64_t h=1469598103934665603ull;
#define HB(p,n) do{ const uint8_t *q=(const uint8_t*)(p); for(size_t i_=0;i_<(n);i_++){ h^=q[i_]; h*=1099511628211ull; } }while(0)
    HB(ram,sizeof ram); HB(spriteram,sizeof spriteram); HB(vram,sizeof vram); HB(palram,sizeof palram); HB(videoregs,sizeof videoregs); HB(layer_vregs,sizeof layer_vregs); HB(D,sizeof D); HB(A,sizeof A);
    uint32_t f[8]={fX,fN,fZ,fV,fC,sr_sys,(uint32_t)irq_vblank,(uint32_t)irq_sound}; HB(f,sizeof f); uint64_t t[3]={g_cyc,g_frame_end,g_polls}; HB(t,sizeof t); int ct[4]={coin_t[0],coin_t[1],coin_prev[0],coin_prev[1]}; HB(ct,sizeof ct);
    uint8_t nv[128]; ddp_nv_snapshot(nv); HB(nv,sizeof nv); uint64_t y=ymz_state_hash(); HB(&y,sizeof y); return h; }
static void frame_boundary(void){
    { static int n; if(getenv("FE_TRACE")&&n++<40) fprintf(stderr,"[ddp] boundary %d cyc=%llu\n",n,(unsigned long long)g_cyc); }
    s16 snd[1024]; int ns=ymz_end_frame(snd,1024); int ff=H->fast_forward(H->ctx);
    hw_vblank(); if(!ff){ hw_render(); H->audio_push(H->ctx,snd,ns,1,44100); }
    FeFrame fr={fb,320,240,320*4,270,0.75,16000000.0/(double)CPF};
    if(H->frame_end(H->ctx,&fr)==FE_CMD_STOP) longjmp(stop_jb,1);
    H->get_input(H->ctx,&cur_in); map_input(&cur_in); if(!H->fast_forward(H->ctx)) H->pace(H->ctx); }
void service_irq(void){
    while(g_cyc>=g_frame_end){ g_frame_end+=CPF; frame_boundary(); }
    for(int guard=0;guard<16&&irq_line()&&(sr_sys&7)==0;guard++){ deliver_irq(); if(g_cyc>=g_frame_end) break; }
    g_next_event=g_frame_end; }

/* ---------------- adapter interface ---------------- */
static uint32_t caps(void){ return FE_CAP_SAFE_PAUSE|FE_CAP_RESTART|FE_CAP_NATIVE_SAVE|FE_CAP_REPLAY_STATE|FE_CAP_ROTATE|FE_CAP_TWO_PLAYERS; }
static void nv_file(char *out,size_t n){ snprintf(out,n,"%s/nvram.bin",save_dir[0]?save_dir:"."); }
static void set_save_dir(const char *d){ snprintf(save_dir,sizeof save_dir,"%s",d); char nv[1000]; nv_file(nv,sizeof nv); ddp_set_nv_path(nv); }
static void migrate_legacy_nv(const char *rom){   /* older standalone builds stored high scores next to the zip */
    char nv[1000],old[1200]; nv_file(nv,sizeof nv); FILE *f=fopen(nv,"rb"); if(f){ fclose(f); return; } snprintf(old,sizeof old,"%s.nv",rom); FILE *o=fopen(old,"rb"); if(!o) return; uint8_t b[128]; size_t n=fread(b,1,128,o); fclose(o);
    if(n==128){ FILE *w=fopen(nv,"wb"); if(w){ fwrite(b,1,128,w); fclose(w); } } }
static void runtime_reset(void){
    memset(D,0,sizeof D); memset(A,0,sizeof A); fX=fN=fZ=fV=fC=0; sr_sys=0x27; g_cyc=0; g_frame_end=CPF; g_next_event=CPF; g_polls=0; sh_sp=0; g_unwind=0; g_tick=0; g_tick_limit=0x7fffffff; memset(coin_t,0,sizeof coin_t); memset(coin_prev,0,sizeof coin_prev);
    bus_reset(); video_reset(); ymz_init(); eeprom_init_load(); input_set(0xffff,0xf7ff); }
static int start(const FeHost *host,const char *rom){
    H=host; migrate_legacy_nv(rom); if(rom_load(rom)){ H->log(H->ctx,2,"cannot load the ROM set"); return FE_RUN_ERROR; }
    if(getenv("FE_TRACE")) fprintf(stderr,"[ddp] start: rom loaded\n");
    int jr=setjmp(stop_jb);
    if(jr==0){ runtime_reset(); sr_sys=0x27; A[7]=RD32(0); f_0052ea(); H->log(H->ctx,2,"the reset routine returned unexpectedly"); return FE_RUN_ERROR; }
    if(jr==2){ char m[120]; snprintf(m,sizeof m,"untraced code at %06x (indirect target missing from the trace)",untraced_addr); H->log(H->ctx,2,m); return FE_RUN_ERROR; }
    return FE_RUN_EXIT; }
static int persistent_get(const char *rom,uint8_t *buf,size_t cap){
    if(cap<128) return 0; if(rom_load(rom)) return 0; migrate_legacy_nv(rom); ddp_nv_override(NULL,0); eeprom_init_load(); return ddp_nv_snapshot(buf); }
static void persistent_override(const uint8_t *b,size_t n){ ddp_nv_override(b,(int)n); }
static uint64_t state_hash(void){ return hash_state(); }
static int gadget_count(void){ return 0; }   /* no validated score/lives source exists for this game */
static int gadget_read(int i,const char **id,const char **label,int64_t *v,int *kind){ (void)i;(void)id;(void)label;(void)v;(void)kind; return -1; }
static const FeAdapter ad={FE_ADAPTER_API_VERSION,"ddonpach","DoDonPachi static recompilation (Cave CV0xx)",caps,NULL,start,gadget_count,gadget_read,state_hash,persistent_get,persistent_override,set_save_dir};
const FeAdapter *fe_adapter_entry(void){ return &ad; }
