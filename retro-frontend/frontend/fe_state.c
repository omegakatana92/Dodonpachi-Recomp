/* Replay save states. A state = persistent (NVRAM) blob at session start + run-length input log + state hash.
   Valid only for adapters that declare FE_CAP_REPLAY_STATE (deterministic). See docs/ARCHITECTURE.md. */
#include "fe.h"
#include <time.h>
#include <sys/stat.h>
#define MAGIC 0x31535246u   /* "FRS1" */
static uint32_t *log_rle; static uint32_t log_n, log_cap, total_frames; static uint32_t last_p1=0xffffffffu,last_p2; static uint8_t persist[512]; static int persist_len;
static char gid[64]; static double playtime_at_start;
/* replay */
static uint32_t *rp; static uint32_t rp_n, rp_i, rp_run; static int replaying; static uint64_t expect_hash; static uint32_t rp_frames;
void fe_state_session_begin(const FeAdapter *ad,const char *rom,const FeProfile *p,const FeGlobal *g){
    (void)g; free(log_rle); log_rle=NULL; log_n=log_cap=0; total_frames=0; last_p1=0xffffffffu; snprintf(gid,sizeof gid,"%s",p->game_id); persist_len=0;
    if(ad&&ad->persistent_get){ int n=ad->persistent_get(rom,persist,sizeof persist); persist_len=n>0?n:0; } }
void fe_state_record(const FeInputState *in){
    if(!(log_n>=3&&in->buttons[0]==last_p1&&in->buttons[1]==last_p2)){ if(log_n+3>log_cap){ log_cap=log_cap?log_cap*2:1024; log_rle=realloc(log_rle,log_cap*4); } log_rle[log_n]=0; log_rle[log_n+1]=in->buttons[0]; log_rle[log_n+2]=in->buttons[1]; log_n+=3; last_p1=in->buttons[0]; last_p2=in->buttons[1]; }
    log_rle[log_n-3]++; total_frames++; }
uint32_t fe_state_frames(void){ return total_frames; }
static void slot_path(char *out,size_t n,const char *id,int slot){ char d[700]; snprintf(d,sizeof d,"%s/states/%s",fe_data_dir(),id); fe_make_dirs(d); snprintf(out,n,"%s/slot%d.state",d,slot); }
int fe_state_save(const char *id,int slot,const FeFrame *fr,const FeAdapter *ad){
    char path[800],tmp[820]; slot_path(path,sizeof path,id,slot); snprintf(tmp,sizeof tmp,"%s.tmp",path); FILE *f=fopen(tmp,"wb"); if(!f) return 0;
    uint32_t hdr[4]={MAGIC,total_frames,(uint32_t)persist_len,log_n}; int64_t stamp=(int64_t)time(NULL); double pt=fe_gadget_playtime_s(); uint64_t h=ad&&ad->state_hash?ad->state_hash():0;
    fwrite(hdr,sizeof hdr,1,f); fwrite(&stamp,8,1,f); fwrite(&pt,8,1,f); fwrite(&h,8,1,f); fwrite(persist,1,persist_len,f); fwrite(log_rle,4,log_n,f);
    uint32_t th[160*120]; int has=0; if(fr&&fr->pixels){ for(int y=0;y<120;y++) for(int x=0;x<160;x++){ int sx=x*fr->width/160, sy=y*fr->height/120; th[y*160+x]=((const uint32_t*)((const uint8_t*)fr->pixels+(size_t)sy*fr->pitch_bytes))[sx]; } has=1; }
    fwrite(&has,4,1,f); if(has) fwrite(th,4,160*120,f); fclose(f); remove(path); return rename(tmp,path)==0; }
static int read_state(const char *id,int slot,FeState *s,int want_log){
    char path[800]; slot_path(path,sizeof path,id,slot); FILE *f=fopen(path,"rb"); if(!f) return 0; uint32_t hdr[4]; int64_t stamp; double pt; uint64_t h;
    if(fread(hdr,sizeof hdr,1,f)!=1||hdr[0]!=MAGIC||fread(&stamp,8,1,f)!=1||fread(&pt,8,1,f)!=1||fread(&h,8,1,f)!=1||hdr[2]>512){ fclose(f); return 0; }
    s->used=1; s->frames=hdr[1]; s->persist_len=hdr[2]; s->stamp=stamp; s->playtime_s=pt; s->hash=h; s->ninput=hdr[3];
    if(fread(s->persist,1,s->persist_len,f)!=s->persist_len){ fclose(f); return 0; }
    if(want_log){ s->inputs=malloc(hdr[3]*4+4); if(fread(s->inputs,4,hdr[3],f)!=hdr[3]){ fclose(f); free(s->inputs); s->inputs=NULL; return 0; } } else fseek(f,hdr[3]*4,SEEK_CUR);
    int has=0; if(fread(&has,4,1,f)==1&&has&&fread(s->thumb,4,160*120,f)==160*120) s->has_thumb=1; fclose(f); return 1; }
int fe_state_load_meta(const char *id,int slot,int64_t *stamp,double *pt,uint32_t *frames,uint32_t *thumb,int *has){
    static FeState s; memset(&s,0,sizeof s); if(!read_state(id,slot,&s,0)) return 0; *stamp=s.stamp; *pt=s.playtime_s; *frames=s.frames; *has=s.has_thumb; if(s.has_thumb&&thumb) memcpy(thumb,s.thumb,sizeof s.thumb); return 1; }
int fe_state_load_begin(const char *id,int slot,const FeAdapter *ad,uint32_t *target){
    static FeState s; memset(&s,0,sizeof s); if(!read_state(id,slot,&s,1)) return 0; free(rp); rp=s.inputs; rp_n=s.ninput; rp_i=0; rp_run=0; replaying=1; rp_frames=s.frames; expect_hash=s.hash; *target=s.frames;
    if(ad&&ad->persistent_override) ad->persistent_override(s.persist,s.persist_len);
    memcpy(persist,s.persist,s.persist_len); persist_len=s.persist_len; free(log_rle); log_rle=NULL; log_n=log_cap=0; total_frames=0; last_p1=0xffffffffu; return 1; }
int fe_state_replaying(void){ return replaying; }
int fe_state_replay_next(FeInputState *out){
    if(!replaying) return 0; if(rp_run==0){ if(rp_i+3>rp_n){ out->buttons[0]=out->buttons[1]=0; return 1; } rp_run=rp[rp_i]; } /* run length in rp[rp_i], inputs follow */
    out->buttons[0]=rp[rp_i+1]; out->buttons[1]=rp[rp_i+2]; if(--rp_run==0) rp_i+=3; else {} return 1; }
uint64_t fe_state_expected_hash(void){ return expect_hash; }
void fe_state_replay_end(void){ replaying=0; free(rp); rp=NULL; }
void fe_state_history_adopt(void){}
