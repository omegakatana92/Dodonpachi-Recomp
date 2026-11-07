/* Yamaha YMZ280B (8-voice ADPCM/PCM sampler), driven in lock-step with 68000 cycle time.
   Structure follows the chip's documented behaviour (and MAME's reference implementation): the chip is advanced to
   the CPU's current cycle before every register write and status read; output is MONO (DoDonPachi's board routes
   both chip outputs to a single speaker). Internal rate is 88.2 kHz (clock/384*2), box-filtered to 44.1 kHz. */
#include "hw.h"
extern u8 *ymz_rom; extern u32 ymz_size;
extern int irq_sound;
#define FRAC_BITS 9
#define FRAC_ONE (1<<FRAC_BITS)
#define CPU_HZ 16000000.0
#define CYC_PER_FRAME 278016ull                 /* 16 MHz * 271.5 lines / 15625 Hz */
static const int index_scale[8]={0x0e6,0x0e6,0x0e6,0x0e6,0x133,0x199,0x200,0x266};
static int diff_lookup[16];
typedef struct { int playing,ended,keyon,looping,mode,fnum,level,pan; int start,stop,loop_start,loop_end,position,signal,step,loop_signal,loop_step,loop_count;
    int output_left,output_right,output_pos,output_step; s16 last_sample,curr_sample; int peak; } Voice;
static Voice v[8]; static u64 win_cyc0; static int win_n;
static int cur_reg,status,irq_mask,irq_enable,keyon_enable,ext_mem_enable,ext_mem_addr,ext_latch,ext_hi,ext_mid;
/* ---- audit counters (used by the test tools) ---- */
int ymz_mute_mask;   /* test-only: voices whose output is excluded from the mix (their state still advances) */
unsigned long ymz_keyons, ymz_silent_keyons, ymz_writes, ymz_status_reads, ymz_voice_end_irqs;
static u8 rb(u32 a){ return ymz_rom[a%ymz_size]; }
static void upd_irq(void){ int bits=status&irq_mask; if(!irq_enable) bits=0; int was=irq_sound; irq_sound=bits!=0; if(irq_sound&&!was) irq_recheck(); }
static void upd_step(Voice *x){ int f=(x->mode==1)?(x->fnum&0xff):(x->fnum&0x1ff); x->output_step=f+1; }   /* ADPCM mode uses 8 pitch bits */
static void upd_vol(Voice *x){
    if(x->pan==8){ x->output_left=x->output_right=x->level; }
    else if(x->pan<8){ x->output_left=x->level; x->output_right=(x->pan==0)?0:x->level*(x->pan-1)/7; }
    else { x->output_left=x->level*(15-x->pan)/7; x->output_right=x->level; } }
void (*ymz_keyon_hook)(u32 offset44);   /* test instrumentation: called at every key-on with the onset's sample offset in the current window */
static void kon_end(Voice *x){ if(x->peak==0){ ymz_silent_keyons++; } }

/* ------------------------------ sample generation (per voice) ------------------------------ */
static int gen_adpcm(Voice *x,s16 *buf,int n){
    int pos=x->position,sig=x->signal,step=x->step;
    while(n){ int val=rb(pos/2)>>((~pos&1)<<2);
        sig+=(step*diff_lookup[val&15])/8; if(sig>32767) sig=32767; else if(sig<-32768) sig=-32768;
        step=(step*index_scale[val&7])>>8; if(step>0x6000) step=0x6000; else if(step<0x7f) step=0x7f;
        *buf++=sig; n--; pos++;
        if(x->looping){ if(pos==x->loop_start&&x->loop_count==0){ x->loop_signal=sig; x->loop_step=step; }
            if(pos>=x->loop_end&&x->keyon){ pos=x->loop_start; sig=x->loop_signal; step=x->loop_step; x->loop_count++; } }
        if(pos>=x->stop){ x->ended=1; break; } }
    x->position=pos; x->signal=sig; x->step=step; return n; }
static int gen_pcm8(Voice *x,s16 *buf,int n){
    int pos=x->position;
    while(n){ int val=rb(pos/2); *buf++=(s8)val*256; n--; pos+=2;
        if(x->looping&&pos>=x->loop_end&&x->keyon) pos=x->loop_start;
        if(pos>=x->stop){ x->ended=1; break; } }
    x->position=pos; return n; }
static int gen_pcm16(Voice *x,s16 *buf,int n){
    int pos=x->position;
    while(n){ int val=(s16)((rb(pos/2+1)<<8)|rb(pos/2)); *buf++=val; n--; pos+=4;
        if(x->looping&&pos>=x->loop_end&&x->keyon) pos=x->loop_start;
        if(pos>=x->stop){ x->ended=1; break; } }
    x->position=pos; return n; }

static s16 scratch[4096];
/* advance the whole chip by nsamp internal (88.2 kHz) samples, adding into lacc/racc */
static void stream(int *lacc,int *racc,int nsamp){
    for(int i=0;i<nsamp;i++) lacc[i]=racc[i]=0;
    for(int vi=0;vi<8;vi++){ Voice *x=&v[vi]; s16 prev=x->last_sample,curr=x->curr_sample; s16 *cd=scratch; int si=0; int remaining=nsamp; int lv=x->output_left,rv=x->output_right;
        if(!x->playing&&curr==0&&prev==0){ x->output_pos=FRAC_ONE; continue; }
#define EMIT() do{ int s=((int)prev*(FRAC_ONE-x->output_pos)+(int)curr*x->output_pos)>>FRAC_BITS; int l=s*lv/2/256, r=s*rv/2/256; if(!((ymz_mute_mask>>vi)&1)){ lacc[si]+=l; racc[si]+=r; } if(l||r) x->peak=1; si++; x->output_pos+=x->output_step; remaining--; }while(0)
        while(remaining>0&&x->output_pos<FRAC_ONE) EMIT();
        if(x->output_pos>=FRAC_ONE) x->output_pos-=FRAC_ONE; else continue;
        unsigned final_pos=x->output_pos+remaining*x->output_step; unsigned new_samples=(final_pos+FRAC_ONE)>>FRAC_BITS; if(new_samples>4000) new_samples=4000;
        int left;
        switch((x->playing<<7)|x->mode){ case 0x81: left=gen_adpcm(x,scratch,new_samples); break; case 0x82: left=gen_pcm8(x,scratch,new_samples); break; case 0x83: left=gen_pcm16(x,scratch,new_samples); break; default: left=0; memset(scratch,0,new_samples*2); }
        if(left||x->ended){ x->ended=0; int base=new_samples-left; int t=(base==0)?curr:scratch[base-1];
            for(int i=0;i<left;i++){ if(t<0) t=-((-t*15)>>4); else if(t>0) t=(t*15)>>4; scratch[base+i]=t; }
            if(base!=0){ x->playing=0; status|=1<<vi; ymz_voice_end_irqs++; kon_end(x); upd_irq(); } }
        prev=curr; curr=*cd++;
        while(remaining>0){
            while(remaining>0&&x->output_pos<FRAC_ONE) EMIT();
            if(x->output_pos>=FRAC_ONE){ x->output_pos-=FRAC_ONE; prev=curr; curr=*cd++; } }
        x->last_sample=prev; x->curr_sample=curr; }
#undef EMIT
}

/* ------------------------------ frame window / cycle-locked timing ------------------------------ */
#define MAXWIN 2048
static int accL[MAXWIN],accR[MAXWIN];       /* this window's internal-rate mix */
static int win_done=0; static double s88_acc=0.0; static int carry_valid=0, carry_sample=0;
static void win_begin(void){
    double S=88200.0*(double)CYC_PER_FRAME/CPU_HZ;              /* 1532.5... samples per frame */
    win_n=(int)(s88_acc+S); s88_acc=s88_acc+S-win_n; win_done=0; if(win_n>MAXWIN) win_n=MAXWIN; }
static void win_advance_to(int target){
    if(target>win_n) target=win_n;
    if(target>win_done){ stream(accL+win_done,accR+win_done,target-win_done); win_done=target; } }
/* bring the chip up to the CPU's current cycle (called before register writes / status reads) */
static void catchup(void){
    u64 off=g_cyc>win_cyc0?g_cyc-win_cyc0:0; if(off>CYC_PER_FRAME) off=CYC_PER_FRAME;
    win_advance_to((int)(off*(u64)win_n/CYC_PER_FRAME)); }

void ymz_init(void){ for(int n=0;n<16;n++){ int val=(n&7)*2+1; diff_lookup[n]=(n&8)?-val:val; }
    memset(v,0,sizeof v); for(int i=0;i<8;i++){ v[i].output_pos=FRAC_ONE; }
    cur_reg=status=irq_mask=irq_enable=keyon_enable=ext_mem_enable=ext_mem_addr=0; win_cyc0=0; s88_acc=0; carry_valid=0; win_begin(); }

/* finish the current window: returns mono 44.1 kHz samples for it */
int ymz_end_frame(s16 *out,int maxout){
    win_advance_to(win_n);
    int no=0; int i=0;
    if(carry_valid&&win_n>0){ int s=(carry_sample+accL[0]+accR[0])/2; carry_valid=0; if(s>32767)s=32767; if(s<-32768)s=-32768; if(no<maxout) out[no++]=s; i=1; }
    for(;i+1<win_n;i+=2){ int a=accL[i]+accR[i], b=accL[i+1]+accR[i+1]; int s=(a+b)/2; if(s>32767)s=32767; if(s<-32768)s=-32768; if(no<maxout) out[no++]=s; }
    if(i<win_n){ carry_sample=accL[i]+accR[i]; carry_valid=1; }
    win_cyc0+=CYC_PER_FRAME; win_begin(); return no; }

/* ------------------------------ register interface ------------------------------ */
static void wr_reg(int d){ ymz_writes++;
    if(cur_reg<0x80){ Voice *x=&v[(cur_reg>>2)&7];
        switch(cur_reg&0xe3){
        case 0x00: x->fnum=(x->fnum&0x100)|(d&0xff); upd_step(x); break;
        case 0x01: x->fnum=(x->fnum&0xff)|((d&1)<<8); x->looping=(d&0x10)>>4;
            if((d&0x60)==0) d&=0x7f; else x->mode=(d&0x60)>>5;
            if(!x->keyon&&(d&0x80)&&keyon_enable){ ymz_keyons++; if(ymz_keyon_hook){ u64 off=g_cyc>win_cyc0?g_cyc-win_cyc0:0; if(off>CYC_PER_FRAME) off=CYC_PER_FRAME; ymz_keyon_hook((u32)(off*(u64)win_n/CYC_PER_FRAME)/2); } x->peak=0; x->playing=1; x->position=x->start; x->signal=x->loop_signal=0; x->step=x->loop_step=0x7f; x->loop_count=0; }
            else if(x->keyon&&!(d&0x80)){ if(x->playing) kon_end(x); x->playing=0; }
            x->keyon=(d&0x80)>>7; upd_step(x); break;
        case 0x02: x->level=d; upd_vol(x); break;
        case 0x03: x->pan=d&15; upd_vol(x); break;
        case 0x20: x->start=(x->start&(0x00ffff<<1))|(d<<17); break;
        case 0x21: x->loop_start=(x->loop_start&(0x00ffff<<1))|(d<<17); break;
        case 0x22: x->loop_end=(x->loop_end&(0x00ffff<<1))|(d<<17); break;
        case 0x23: x->stop=(x->stop&(0x00ffff<<1))|(d<<17); break;
        case 0x40: x->start=(x->start&(0xff00ff<<1))|(d<<9); break;
        case 0x41: x->loop_start=(x->loop_start&(0xff00ff<<1))|(d<<9); break;
        case 0x42: x->loop_end=(x->loop_end&(0xff00ff<<1))|(d<<9); break;
        case 0x43: x->stop=(x->stop&(0xff00ff<<1))|(d<<9); break;
        case 0x60: x->start=(x->start&(0xffff00<<1))|(d<<1); break;
        case 0x61: x->loop_start=(x->loop_start&(0xffff00<<1))|(d<<1); break;
        case 0x62: x->loop_end=(x->loop_end&(0xffff00<<1))|(d<<1); break;
        case 0x63: x->stop=(x->stop&(0xffff00<<1))|(d<<1); break;
        } }
    else switch(cur_reg){
        case 0x84: ext_hi=d<<16; break;
        case 0x85: ext_mid=d<<8; break;
        case 0x86: ext_mem_addr=ext_hi|ext_mid|d; if(ext_mem_enable) ext_latch=rb(ext_mem_addr); break;
        case 0xfe: irq_mask=d; upd_irq(); break;
        case 0xff: ext_mem_enable=(d&0x40)>>6; irq_enable=(d&0x10)>>4; upd_irq();
            if(keyon_enable&&!(d&0x80)){ for(int i=0;i<8;i++) v[i].playing=0; }
            else if(!keyon_enable&&(d&0x80)){ for(int i=0;i<8;i++) if(v[i].keyon&&v[i].looping) v[i].playing=1; }
            keyon_enable=(d&0x80)>>7; break; }
}
static FILE *ymzlog;
void ymz_write(int offs,u8 d){
    if(ymzlog){ struct{u64 c; u8 o,d,p[6];} r={g_cyc,(u8)offs,d}; fwrite(&r,sizeof r,1,ymzlog); }
    if(!(offs&1)) cur_reg=d; else { catchup(); wr_reg(d); } }
void ymz_log_open(const char *p){ ymzlog=fopen(p,"wb"); }
void ymz_log_close(void){ if(ymzlog) fclose(ymzlog); ymzlog=0; }
u8 ymz_read(int offs){
    if(!(offs&1)){ if(!ext_mem_enable) return 0xff; u8 r=ext_latch; ext_latch=rb(ext_mem_addr); ext_mem_addr=(ext_mem_addr+1)&0xffffff; return r; }
    catchup(); ymz_status_reads++; u8 r=status; status=0; upd_irq(); return r; }

/* hash of the whole chip state (for replay-state verification) */
uint64_t ymz_state_hash(void){ uint64_t h=1469598103934665603ull;
#define MIX(x) do{ h^=(uint64_t)(uint32_t)(x); h*=1099511628211ull; }while(0)
    for(int i=0;i<8;i++){ Voice *x=&v[i]; MIX(x->playing); MIX(x->keyon); MIX(x->looping); MIX(x->mode); MIX(x->fnum); MIX(x->level); MIX(x->pan); MIX(x->start); MIX(x->stop); MIX(x->loop_start); MIX(x->loop_end); MIX(x->position); MIX(x->signal); MIX(x->step); MIX(x->output_pos); MIX(x->last_sample); MIX(x->curr_sample); }
    MIX(cur_reg); MIX(status); MIX(irq_mask); MIX(irq_enable); MIX(keyon_enable); MIX(win_done); MIX(irq_sound); return h; }
