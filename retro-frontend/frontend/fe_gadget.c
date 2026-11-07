/* Gadget manager: built-in panels (FPS, frame time, input display, playtime) + adapter-supplied values.
   Adapter gadgets only show data the adapter explicitly validated; the frontend never reads game memory. */
#include "fe.h"
static double fps_ema, ft_last, ft_avg, ft_max, ft_max_decay, play_s; static int ft_n; static FeInputState last_in;
static const char *names[GAD_BUILTIN_COUNT]={"FPS","Frame time","Input display","Playtime"};
void fe_gadget_reset_session(void){ fps_ema=ft_last=ft_avg=ft_max=play_s=0; ft_n=0; memset(&last_in,0,sizeof last_in); }
void fe_gadget_frame(double dt,const FeInputState *in,int paused){
    if(in) last_in=*in; if(paused||dt<=0||dt>250) return; ft_last=dt; ft_avg=ft_avg==0?dt:ft_avg*0.95+dt*0.05; ft_max_decay+=dt; if(dt>ft_max||ft_max_decay>2000){ ft_max=dt; ft_max_decay=0; }
    double f=1000.0/dt; fps_ema=fps_ema==0?f:fps_ema*0.93+f*0.07; play_s+=dt/1000.0; ft_n++; }
double fe_gadget_playtime_s(void){ return play_s; }
int fe_gadget_count(const FeAdapter *ad){ int n=GAD_BUILTIN_COUNT+(ad&&ad->gadget_count?ad->gadget_count():0); return n>FE_MAX_GADGETS?FE_MAX_GADGETS:n; }
const char *fe_gadget_label(const FeAdapter *ad,int i){ if(i<GAD_BUILTIN_COUNT) return names[i]; const char *id,*lab; int64_t v; int k; if(ad&&ad->gadget_read&&ad->gadget_read(i-GAD_BUILTIN_COUNT,&id,&lab,&v,&k)>=0) return lab; return "?"; }
static void panel(SDL_Renderer *r,const FeTheme *th,float x,float y,float w,float h,const char *label,float sc,int hl){
    fe_panel_grad(r,x,y,w,h,8*sc,fe_alpha(th->panel,0.92f),fe_alpha(th->bg0,0.92f)); fe_rect(r,x,y+h-3*sc,w,3*sc,th->accent); fe_rect(r,x+10*sc,y+8*sc,4*sc,12*sc,th->accent2);
    fe_text(FE_FONT_PIXEL,(int)(10*sc),th->dim,x+20*sc,y+9*sc,FE_ALIGN_LEFT,label); if(hl){ fe_rect(r,x-3,y-3,w+6,2,th->accent2); fe_rect(r,x-3,y+h+1,w+6,2,th->accent2); fe_rect(r,x-3,y-3,2,h+6,th->accent2); fe_rect(r,x+w+1,y-3,2,h+6,th->accent2); } }
void fe_gadget_draw(SDL_Renderer *r,const FeConfig *cfg,const FeTheme *th,const FeAdapter *ad,int vw,int vh,int edit){
    if(!cfg->gadgets_on&&edit<0) return; int n=fe_gadget_count(ad);
    for(int i=0;i<n;i++){ const FeGadgetCfg *g=&cfg->gadget[i]; if(!g->enabled&&i!=edit) continue; float sc=g->scale, x=g->x*vw, y=g->y*vh; char buf[64];
        switch(i){
        case GAD_FPS: snprintf(buf,sizeof buf,"%5.1f",fps_ema); panel(r,th,x,y,150*sc,56*sc,"FPS",sc,i==edit); fe_text(FE_FONT_BODY,(int)(30*sc),th->text,x+20*sc,y+21*sc,0,buf); break;
        case GAD_FRAMETIME: snprintf(buf,sizeof buf,"%4.1f ms",ft_avg); panel(r,th,x,y,210*sc,56*sc,"FRAME TIME",sc,i==edit); fe_text(FE_FONT_BODY,(int)(30*sc),th->text,x+20*sc,y+21*sc,0,buf); snprintf(buf,sizeof buf,"max %.1f",ft_max); fe_text(FE_FONT_BODY,(int)(16*sc),th->dim,x+196*sc,y+31*sc,FE_ALIGN_RIGHT,buf); break;
        case GAD_PLAYTIME: { int s=(int)play_s; snprintf(buf,sizeof buf,"%02d:%02d:%02d",s/3600,(s/60)%60,s%60); panel(r,th,x,y,190*sc,56*sc,"PLAYTIME",sc,i==edit); fe_text(FE_FONT_BODY,(int)(30*sc),th->text,x+20*sc,y+21*sc,0,buf); break; }
        case GAD_INPUT: { panel(r,th,x,y,236*sc,92*sc,"INPUT",sc,i==edit); uint32_t b=last_in.buttons[0]; float cx=x+52*sc,cy=y+56*sc,u=15*sc; FeColor off=fe_alpha(th->dim,0.35f);
            fe_rect(r,cx-u/2,cy-u*1.7f,u,u,(b&FE_BTN_UP)?th->accent:off); fe_rect(r,cx-u/2,cy+u*0.7f,u,u,(b&FE_BTN_DOWN)?th->accent:off); fe_rect(r,cx-u*1.7f,cy-u/2,u,u,(b&FE_BTN_LEFT)?th->accent:off); fe_rect(r,cx+u*0.7f,cy-u/2,u,u,(b&FE_BTN_RIGHT)?th->accent:off);
            for(int k=0;k<4;k++){ float bx=x+112*sc+(k%4)*28*sc; fe_rect(r,bx,y+36*sc,22*sc,22*sc,(b&(FE_BTN_1<<k))?th->accent2:off); char t[4]; snprintf(t,sizeof t,"%d",k+1); fe_text(FE_FONT_BODY,(int)(14*sc),(FeColor){0,0,0,255},bx+11*sc,y+39*sc,FE_ALIGN_CENTER,t); }
            fe_rect(r,x+112*sc,y+68*sc,48*sc,12*sc,(b&FE_BTN_START)?th->good:off); fe_rect(r,x+168*sc,y+68*sc,48*sc,12*sc,(b&FE_BTN_COIN)?th->good:off); break; }
        default: { const char *id,*lab; int64_t v; int kind; int valid=ad&&ad->gadget_read&&ad->gadget_read(i-GAD_BUILTIN_COUNT,&id,&lab,&v,&kind); if(valid<0) valid=0; if(!valid&&i!=edit) break;
            snprintf(buf,sizeof buf,"%lld",(long long)v); panel(r,th,x,y,210*sc,56*sc,valid?lab:"ADAPTER",sc,i==edit); fe_text(FE_FONT_BODY,(int)(30*sc),th->text,x+20*sc,y+21*sc,0,valid?buf:"--"); break; } } } }
