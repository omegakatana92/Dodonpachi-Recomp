/* Demo adapter: a tiny deterministic "game" used to prove the frontend is runtime-agnostic (built as a shared library, loaded via dlopen). */
#include "../frontend/fe_adapter.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#define W 256
#define H 224
static uint32_t fb[W*H]; static int px=128,py=112; static uint32_t frame_no; static uint32_t score; static uint8_t nv[16]; static const uint8_t *ovr; static size_t ovr_len; static int have_ovr; static double phase;
static uint32_t caps(void){ return FE_CAP_SAFE_PAUSE|FE_CAP_RESTART|FE_CAP_NATIVE_SAVE|FE_CAP_REPLAY_STATE; }
static uint64_t hash(void){ uint64_t h=1469598103934665603ull; uint32_t v[5]={frame_no,(uint32_t)px,(uint32_t)py,score,nv[0]}; for(int i=0;i<5;i++){ h^=v[i]; h*=1099511628211ull; } return h; }
static int persistent_get(const char *rom,uint8_t *buf,size_t cap){ (void)rom; memset(buf,0,16); buf[0]=7; (void)cap; return 16; }
static void persistent_override(const uint8_t *b,size_t n){ ovr=b; ovr_len=n; have_ovr=b!=NULL; if(b&&n>=16) memcpy(nv,b,16); }
static int gcount(void){ return 1; }
static int gread(int i,const char **id,const char **label,int64_t *v,int *kind){ (void)i; *id="score"; *label="SCORE"; *v=score; *kind=0; return 1; }
static int start(const FeHost *h,const char *rom){
    (void)rom; px=128; py=112; frame_no=0; score=0; phase=0; if(!have_ovr){ memset(nv,0,16); nv[0]=7; }
    for(;;){
        FeInputState in; h->get_input(h->ctx,&in); uint32_t b=in.buttons[0];
        if(b&FE_BTN_LEFT) px-=3; if(b&FE_BTN_RIGHT) px+=3; if(b&FE_BTN_UP) py-=3; if(b&FE_BTN_DOWN) py+=3; if(b&FE_BTN_1) score++; if(px<8) px=8; if(px>W-8) px=W-8; if(py<8) py=8; if(py>H-8) py=H-8;
        frame_no++; phase+=(b&FE_BTN_2)?0.09:0.045;
        if(!h->fast_forward(h->ctx)){
            for(int y=0;y<H;y++) for(int x=0;x<W;x++){ int c=((x+(int)frame_no/2)>>4^(y>>4))&1; uint8_t v=c?40:70; fb[y*W+x]=0xff000000u|(v<<16)|((v/2)<<8)|(v+30); }
            for(int y=-8;y<=8;y++) for(int x=-8;x<=8;x++) fb[(py+y)*W+px+x]=0xffffd040u; for(int x=0;x<W;x++){ fb[x]=0xffffffffu; fb[(H-1)*W+x]=0xffffffffu; } for(int y=0;y<H;y++){ fb[y*W]=0xffffffffu; fb[y*W+W-1]=0xffffffffu; }
            int16_t au[735]; for(int i=0;i<735;i++){ au[i]=(int16_t)(6000*sin(phase*(i+frame_no*735)*0.35)*((b&FE_BTN_1)?1:0.0)); } h->audio_push(h->ctx,au,735,1,44100); }
        FeFrame fr={fb,W,H,W*4,0,4.0/3.0,60.0}; if(h->frame_end(h->ctx,&fr)==FE_CMD_STOP) return FE_RUN_EXIT; if(!h->fast_forward(h->ctx)) h->pace(h->ctx); } }
static const FeAdapter ad={FE_ADAPTER_API_VERSION,"demo","Demo adapter (test runtime)",caps,NULL,start,gcount,gread,hash,persistent_get,persistent_override,NULL};
const FeAdapter *fe_adapter_entry(void){ return &ad; }
