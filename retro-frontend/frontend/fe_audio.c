/* Audio manager: SDL device (selectable), master volume / mute, ring buffer, audio-clock pacing.
   No extra buffering is added: the ring only holds what the game produced, and pacing keeps it at the configured target. */
#include "fe.h"
#define RING (1<<16)
static int16_t ring[RING]; static uint32_t ring_wr, ring_rd; static uint64_t produced_fr, consumed_fr, cb_time; static uint32_t underruns, calls, started;
static SDL_AudioDeviceID dev; static int rate=44100, chans=1, open_ok, fake, paused_flag; static double fake_jit; static FeAudioCfg cfg; static SDL_Thread *fake_th; static volatile int fake_run;
static float gain=1.0f; static int need_reopen=1; static int dev_buf;
static void apply_gain(void){ float v=cfg.master<0?0:cfg.master>1?1:cfg.master; gain=cfg.mute?0.0f:v*v; }
static void audio_cb(void *ud,Uint8 *stream,int len){
    (void)ud; int16_t *o=(int16_t*)stream; int n=len/2; uint32_t wr=__atomic_load_n(&ring_wr,__ATOMIC_ACQUIRE), rd=ring_rd; uint32_t avail=wr-rd; int take=n<(int)avail?n:(int)avail;
    for(int i=0;i<take;i++) o[i]=ring[(rd+i)&(RING-1)];
    if(take<n){ memset(o+take,0,(n-take)*2); if(started&&!paused_flag) underruns++; }
    __atomic_store_n(&ring_rd,rd+take,__ATOMIC_RELEASE); consumed_fr+=n/chans; cb_time=SDL_GetPerformanceCounter(); calls++; }
static int fake_thread(void *a){ (void)a; int chunk=dev_buf?dev_buf:256; uint64_t fq=SDL_GetPerformanceFrequency(); double t=(double)SDL_GetPerformanceCounter(); int16_t buf[8192]; unsigned rs=1234567;
    while(fake_run){ t+=(double)fq*chunk/rate; double when=t; if(fake_jit>0){ rs=rs*1664525u+1013904223u; double r=(rs>>8)/(double)(1<<24); if(r>0.9) when+=r*fake_jit*fq/1000.0; }
        while(fake_run){ double now=(double)SDL_GetPerformanceCounter(); if(now>=when) break; if((when-now)/fq>0.002) SDL_Delay(1); }
        audio_cb(NULL,(Uint8*)buf,chunk*chans*2); } return 0; }
void fe_audio_init(const FeAudioCfg *c,int fake_device,double jit){ cfg=*c; fake=fake_device; fake_jit=jit; apply_gain(); }
static void close_dev(void){ if(fake_th){ fake_run=0; SDL_WaitThread(fake_th,NULL); fake_th=NULL; } if(dev){ SDL_CloseAudioDevice(dev); dev=0; } open_ok=0; }
static void open_dev(int r,int ch){
    close_dev(); rate=r; chans=ch; ring_wr=ring_rd=0; produced_fr=consumed_fr=0; cb_time=0; started=0; dev_buf=cfg.buffer<64?64:cfg.buffer>4096?4096:cfg.buffer;
    if(fake){ fake_run=1; open_ok=1; int pre=(int)(rate*cfg.latency_ms/1000.0)+dev_buf; int16_t sil[4096]; memset(sil,0,sizeof sil); if(pre>2048) pre=2048; for(int i=0;i<pre*chans;i++) ring[i]=0; ring_wr=pre*chans; produced_fr=pre; fake_th=SDL_CreateThread(fake_thread,"fakeaudio",NULL); need_reopen=0; return; }
    if(!SDL_WasInit(SDL_INIT_AUDIO)&&SDL_InitSubSystem(SDL_INIT_AUDIO)<0){ fprintf(stderr,"audio: %s\n",SDL_GetError()); need_reopen=0; return; }
    SDL_AudioSpec want; SDL_zero(want); want.freq=r; want.format=AUDIO_S16SYS; want.channels=ch; want.samples=dev_buf; want.callback=audio_cb;
    SDL_setenv("PULSE_LATENCY_MSEC","20",0); SDL_setenv("PIPEWIRE_LATENCY","256/44100",0);
    SDL_AudioSpec have; const char *name=cfg.device[0]?cfg.device:NULL; dev=SDL_OpenAudioDevice(name,0,&want,&have,0); if(!dev&&name) dev=SDL_OpenAudioDevice(NULL,0,&want,&have,0);
    if(!dev){ fprintf(stderr,"audio: no device (%s)\n",SDL_GetError()); need_reopen=0; return; }
    int pre=(int)(rate*cfg.latency_ms/1000.0)+have.samples; if(pre>2048) pre=2048; for(int i=0;i<pre*chans;i++) ring[i]=0; ring_wr=pre*chans; produced_fr=pre; open_ok=1; need_reopen=0; SDL_PauseAudioDevice(dev,0); }
void fe_audio_shutdown(void){ close_dev(); }
void fe_audio_reconfigure(const FeAudioCfg *c){ int dev_changed=strcmp(c->device,cfg.device)||c->buffer!=cfg.buffer; cfg=*c; apply_gain(); if(dev_changed&&(open_ok||dev||fake_th)) need_reopen=1; }
void fe_audio_set_paused(int p){ paused_flag=p; }
void fe_audio_flush(void){ ring_rd=ring_wr; produced_fr=consumed_fr+0; /* nothing buffered */ }
void fe_audio_push(const int16_t *s,int frames,int ch,int r){
    if(need_reopen||(!open_ok&&!dev&&!fake_th)||r!=rate||ch!=chans){ open_dev(r,ch); } if(!open_ok) return;
    uint32_t wr=ring_wr; int n=frames*ch; for(int i=0;i<n;i++){ int v=(int)(s[i]*gain); if(v>32767) v=32767; if(v<-32768) v=-32768; ring[(wr+i)&(RING-1)]=(int16_t)v; }
    __atomic_store_n(&ring_wr,wr+n,__ATOMIC_RELEASE); produced_fr+=frames; started=1; }
static double buffered_frames(void){
    uint64_t t=SDL_GetPerformanceCounter(),fq=SDL_GetPerformanceFrequency(); double since=cb_time?(double)(t-cb_time)/fq*rate:0; if(since>1024) since=1024; if(since<0) since=0;
    double b=(double)produced_fr-((double)consumed_fr+since); return b<0?0:b; }
double fe_audio_buffered_ms(void){ return buffered_frames()*1000.0/rate; }
void fe_audio_pace(double fallback_ms){
    uint64_t fq=SDL_GetPerformanceFrequency();
    if(open_ok&&!paused_flag){ double lim=rate*cfg.latency_ms/1000.0; uint64_t dl=SDL_GetPerformanceCounter()+fq/10;
        while(buffered_frames()>lim&&SDL_GetPerformanceCounter()<dl){ double over=(buffered_frames()-lim)/rate*1000.0; if(over>2.0) SDL_Delay(1); } return; }
    static uint64_t next; uint64_t now=SDL_GetPerformanceCounter(); if(!next||now>next+fq/10) next=now; next+=(uint64_t)(fallback_ms*fq/1000.0);
    if(now<next){ double ms=(double)(next-now)*1000.0/fq; if(ms>1.5) SDL_Delay((Uint32)(ms-1)); while(SDL_GetPerformanceCounter()<next){} } }
int fe_audio_device_count(void){ if(!SDL_WasInit(SDL_INIT_AUDIO)) SDL_InitSubSystem(SDL_INIT_AUDIO); int n=SDL_GetNumAudioDevices(0); return n<0?0:n; }
const char *fe_audio_device_name(int i){ const char *n=SDL_GetAudioDeviceName(i,0); return n?n:""; }
unsigned fe_audio_underruns(void){ return underruns; }
unsigned fe_audio_callbacks(void){ return calls; }
