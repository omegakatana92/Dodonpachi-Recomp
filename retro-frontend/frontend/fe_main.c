/* Frontend manager: SDL setup, adapter loading, host callbacks, game lifecycle, replay load, autosave. */
#include "fe_app.h"
#include <time.h>
static FeApp app; FeApp *fe_app=&app;
static const FeAdapter *builtin_adapter;

/* ---------------- adapter loading ---------------- */
static const FeAdapter *load_adapter(const FeProfile *p,char *err,size_t n){
    if(builtin_adapter&&!strcmp(p->adapter,builtin_adapter->id)) return builtin_adapter;
    char path[900]; if(p->adapter[0]=='/') snprintf(path,sizeof path,"%s",p->adapter); else snprintf(path,sizeof path,"%s/adapters/%s",fe_asset_dir(),p->adapter);
    void *lib=SDL_LoadObject(path); if(!lib){ snprintf(err,n,"cannot load adapter %s (%s)",path,SDL_GetError()); return NULL; }
    FeAdapterEntry ent=(FeAdapterEntry)SDL_LoadFunction(lib,FE_ADAPTER_ENTRY_SYMBOL); if(!ent){ snprintf(err,n,"%s has no %s",path,FE_ADAPTER_ENTRY_SYMBOL); return NULL; }
    const FeAdapter *ad=ent(); if(!ad||ad->api_version!=FE_ADAPTER_API_VERSION){ snprintf(err,n,"%s: incompatible adapter API version",path); return NULL; } return ad; }

/* ---------------- host callbacks ---------------- */
static void host_get_input(void *ctx,FeInputState *out){
    FeApp *a=ctx; if(a->bot_n){ int m=0; for(int i=0;i<a->bot_n;i++) if((int)a->fcount>=a->bot[i].a&&(int)a->fcount<=a->bot[i].b) m|=a->bot[i].mask; out->buttons[0]=m; out->buttons[1]=0; }
    else if(fe_state_replaying()) fe_state_replay_next(out); else fe_input_game(out);
    if(fe_state_replaying()&&a->bot_n){ fe_state_replay_next(out); }
    fe_state_record(out); fe_gadget_frame(0,out,1); }
static void host_audio_push(void *ctx,const int16_t *s,int frames,int ch,int rate){ FeApp *a=ctx; if(a->ffwd) return; fe_audio_push(s,frames,ch,rate); }
static int  host_ffwd(void *ctx){ return ((FeApp*)ctx)->ffwd; }
static void host_pace(void *ctx){ FeApp *a=ctx; if(a->ffwd||a->turbo) return; fe_audio_pace(a->frame.fps>0?1000.0/a->frame.fps:16.7); }
static void host_log(void *ctx,int lvl,const char *m){ (void)ctx; (void)lvl; fprintf(stderr,"[adapter] %s\n",m); }

static void focus_and_events(FeApp *a){
    SDL_Event e; while(SDL_PollEvent(&e)){
        if(e.type==SDL_QUIT){ a->pending=PC_QUIT; continue; }
        if(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_FOCUS_GAINED) a->had_focus=1;
        if(e.type==SDL_WINDOWEVENT&&e.window.event==SDL_WINDOWEVENT_FOCUS_LOST){ if(getenv("FE_TRACE")) fprintf(stderr,"[fe] focus lost event (had_focus=%d, frame %u)\n",a->had_focus,a->fcount); if(a->had_focus&&a->cfg.pause_on_focus_loss&&!a->test_mode&&a->fcount>120) a->focus_lost=1; a->had_focus=0; }
        fe_input_event(&e);
        if(e.type==SDL_KEYDOWN&&!e.key.repeat){ switch(e.key.keysym.scancode){
            case SDL_SCANCODE_F11: a->cfg.display.fullscreen^=1; SDL_SetWindowFullscreen(a->win,a->cfg.display.fullscreen?SDL_WINDOW_FULLSCREEN_DESKTOP:0); break;
            case SDL_SCANCODE_F12: { char d[800],p[900]; snprintf(d,sizeof d,"%s/screenshots",fe_data_dir()); fe_make_dirs(d); time_t t=time(NULL); struct tm *tm=localtime(&t); char ts[40]; strftime(ts,sizeof ts,"%Y%m%d-%H%M%S",tm); snprintf(p,sizeof p,"%s/%s-%s.png",d,a->profiles[a->cur].game_id,ts); if(fe_display_screenshot(a->disp,p)) fe_ui_toast(a,"Screenshot saved"); } break;
            case SDL_SCANCODE_F5: if(a->feat.save_states){ if(fe_state_save(a->profiles[a->cur].game_id,FE_SLOT_QUICK,&a->frame,a->adapter)) fe_ui_toast(a,"Quick save written"); } break;
            case SDL_SCANCODE_F7: if(a->feat.save_states){ a->pending=PC_LOAD; a->pending_slot=FE_SLOT_QUICK; } break;
            default: break; } } } }
static void draw_loading(FeApp *a){
    int vw,vh; fe_display_canvas(a->disp,&vw,&vh); SDL_Renderer *r=a->ren; fe_display_background(a->disp,&a->theme,&a->cfg.display,SDL_GetTicks()/1000.0); const FeTheme *th=&a->theme;
    float w=640,h=170,x=(vw-w)/2,y=(vh-h)/2; fe_panel_grad(r,x,y,w,h,18,th->panel,th->bg0); fe_rect(r,x,y+h-4,w,4,th->accent); fe_text(FE_FONT_BODY,34,th->text,vw/2,y+26,FE_ALIGN_CENTER,"Restoring state...");
    float t=a->ffwd_target?(float)fe_state_frames()/a->ffwd_target:1; if(t>1) t=1; fe_rect(r,x+40,y+92,w-80,14,fe_alpha(th->dim,0.4f)); fe_rect(r,x+40,y+92,(w-80)*t,14,th->accent);
    fe_textf(FE_FONT_BODY,22,th->dim,vw/2,y+118,FE_ALIGN_CENTER,"%u / %u frames   (B / Esc to cancel)",fe_state_frames(),a->ffwd_target); SDL_RenderPresent(r); }
static void do_autosave(FeApp *a){ if(a->feat.save_states&&!a->ffwd&&fe_state_frames()>300) fe_state_save(a->profiles[a->cur].game_id,FE_SLOT_AUTO,&a->frame,a->adapter); }

#define TR(s) do{ if(getenv("FE_TRACE")) fprintf(stderr,"[fe] %s\n",s); }while(0)
static int host_frame_end(void *ctx,const FeFrame *fr){
    FeApp *a=ctx; TR("frame_end enter"); a->fcount++; a->now=SDL_GetTicks()/1000.0; a->frame=*fr;
    if(a->frame_cap<fr->width*fr->height){ free(a->frame_px); a->frame_cap=fr->width*fr->height; a->frame_px=malloc((size_t)a->frame_cap*4); }
    if(!a->ffwd||a->fcount%30==0||1){ /* keep a private copy: overlays redraw it while the adapter is paused */ for(int y=0;y<fr->height;y++) memcpy(a->frame_px+(size_t)y*fr->width,(const uint8_t*)fr->pixels+(size_t)y*fr->pitch_bytes,fr->width*4); a->frame.pixels=a->frame_px; a->frame.pitch_bytes=fr->width*4; }
    /* ---- replay load: run silently until the saved frame, then verify determinism ---- */
    if(a->ffwd){
        if(fe_state_replaying()&&fe_state_frames()>=a->ffwd_target){ uint64_t h=a->adapter->state_hash?a->adapter->state_hash():0; uint64_t want=fe_state_expected_hash(); fe_state_replay_end(); a->ffwd=0; fe_audio_flush();
            if(want&&h&&h!=want){ fe_ui_toast(a,"State restored, but verification FAILED (not deterministic)"); fprintf(stderr,"state verification FAILED: got %016llx expected %016llx\n",(unsigned long long)h,(unsigned long long)want); a->exit_code=2; }
            else { fe_ui_toast(a,"State restored"); double ms=(double)(SDL_GetPerformanceCounter()-a->ffwd_t0)*1000.0/SDL_GetPerformanceFrequency(); fprintf(stderr,"state restored and verified (hash %016llx, frame input %u) in %.0f ms (%.0f frames/s, %.1fx real time)\n",(unsigned long long)h,fe_state_frames(),ms,fe_state_frames()*1000.0/(ms>0?ms:1),fe_state_frames()*1000.0/(ms>0?ms:1)/57.55); } a->last_tick=SDL_GetPerformanceCounter(); }
        else { static uint32_t lastdraw; uint32_t nowt=SDL_GetTicks(); if(nowt-lastdraw>200){ lastdraw=nowt; focus_and_events(a); fe_input_frame(); draw_loading(a); int n; while((n=fe_input_nav_pop())){ if(n==NAV_BACK||n==NAV_MENU) a->ffwd_cancel=1; } if(a->ffwd_cancel){ a->pending=PC_MENU; a->ffwd=0; fe_state_replay_end(); } } }
        return a->pending?FE_CMD_STOP:FE_CMD_CONTINUE; }
    /* ---- events, hotkeys ---- */
    TR("events"); focus_and_events(a); TR("events done"); TR("a1"); fe_input_frame(); TR("a2"); int open_menu=fe_input_menu_pressed()||a->focus_lost; a->focus_lost=0; int n; while((n=fe_input_nav_pop())){ if(n==NAV_MENU) open_menu=1; } TR("a3");
    uint64_t t=SDL_GetPerformanceCounter(); double dt=a->last_tick?(double)(t-a->last_tick)*1000.0/SDL_GetPerformanceFrequency():0; a->last_tick=t; FeInputState dummy; memset(&dummy,0,sizeof dummy); TR("a4"); fe_input_game(&dummy); TR("a5"); fe_gadget_frame(dt,&dummy,0); TR("a6");
    if(a->selftest&&!a->pending){ /* automated determinism self-test: save at N, record hash at N+M, reload, compare */
        uint32_t f=fe_state_frames(); if(a->st_phase==0&&f==a->st_n){ fe_state_save(a->profiles[a->cur].game_id,FE_SLOT_QUICK,&a->frame,a->adapter); a->st_hash_n=a->adapter->state_hash(); fprintf(stderr,"selftest: saved at input frame %u, hash %016llx\n",f,(unsigned long long)a->st_hash_n); a->st_phase=1; }
        else if(a->st_phase==1&&f==a->st_n+a->st_m){ a->st_hash_nm=a->adapter->state_hash(); fprintf(stderr,"selftest: continued to %u, hash %016llx; reloading state\n",f,(unsigned long long)a->st_hash_nm); a->pending=PC_LOAD; a->pending_slot=FE_SLOT_QUICK; a->st_phase=2; }
        else if(a->st_phase==2&&f==a->st_n+a->st_m){ uint64_t h=a->adapter->state_hash(); int ok=(h==a->st_hash_nm); fprintf(stderr,"selftest: after reload+continue hash %016llx -> %s\n",(unsigned long long)h,ok?"IDENTICAL (deterministic)":"MISMATCH"); a->exit_code=ok?0:3; a->pending=PC_QUIT; } }
    if(a->open_at&&a->fcount==a->open_at) open_menu=1;
    if(open_menu&&getenv("FE_TRACE")) fprintf(stderr,"[fe] opening pause menu (frame %u)\n",a->fcount);
    if(open_menu&&!a->pending&&(!a->test_mode||a->open_at)){
        fe_audio_set_paused(1); int slot=0; int res=fe_ui_overlay(a,&slot); fe_audio_set_paused(0); fe_audio_flush(); a->last_tick=SDL_GetPerformanceCounter();
        switch(res){ case UI_RESTART: a->pending=PC_RESTART; break; case UI_TO_MENU: a->pending=PC_MENU; break; case UI_QUIT: case UI_EXIT: a->pending=PC_QUIT; break; case UI_LOAD: a->pending=PC_LOAD; a->pending_slot=slot; break;
            case UI_SAVE: if(fe_state_save(a->profiles[a->cur].game_id,slot,&a->frame,a->adapter)) fe_ui_toast(a,"State saved"); else fe_ui_toast(a,"Saving failed"); break; default: break; }
        fe_audio_reconfigure(&a->cfg.audio); }
    if(a->feat.save_states&&a->cfg.autosave_min>0){ a->autosave_acc+=dt/1000.0; if(a->autosave_acc>a->cfg.autosave_min*60.0){ a->autosave_acc=0; do_autosave(a); } }
    if(a->stop_after&&a->fcount>=(uint32_t)a->stop_after) a->pending=PC_QUIT;
    /* ---- draw ---- */
    TR("draw"); int need=!a->turbo; for(int i=0;i<a->nshot;i++) if(a->shotat[i].at==a->fcount) need=1;
    if(need){ int vw,vh; fe_display_canvas(a->disp,&vw,&vh); fe_display_background(a->disp,&a->theme,&a->cfg.display,a->now);
    fe_display_game(a->disp,&a->frame,&a->cfg.display,&a->profiles[a->cur],a->caps,&a->theme,0); fe_gadget_draw(a->ren,&a->cfg,&a->theme,a->adapter,vw,vh,-1); fe_ui_draw_toast(a); } else { if(a->pending) {} }
    for(int i=0;i<a->nshot;i++) if(a->shotat[i].at==a->fcount){ extern void fe_grab_png(const char*); fe_grab_png(a->shotat[i].path); }
    if(need){ TR("present"); SDL_RenderPresent(a->ren); TR("presented"); }
    if(a->pending){ if(a->pending==PC_MENU||a->pending==PC_QUIT||a->pending==PC_RESTART) do_autosave(a); return FE_CMD_STOP; }
    return FE_CMD_CONTINUE; }

static FeHost host={FE_ADAPTER_API_VERSION,NULL,host_frame_end,host_get_input,host_audio_push,host_ffwd,host_pace,host_log};

/* ---------------- game lifecycle ---------------- */
static void run_game(FeApp *a,int load_slot){
    const FeProfile *p=&a->profiles[a->cur]; host.ctx=a; a->in_game=1;
    if(a->adapter->set_save_dir){ char sd[900]; snprintf(sd,sizeof sd,"%s/saves/%s",fe_data_dir(),p->game_id); fe_make_dirs(sd); a->adapter->set_save_dir(sd); }
    for(;;){
        a->pending=0; a->ffwd=0; a->ffwd_cancel=0; a->fcount=0; a->autosave_acc=0; a->last_tick=0; a->frame.pixels=NULL;
        if(load_slot>=0){ uint32_t target=0; if(fe_state_load_begin(p->game_id,load_slot,a->adapter,&target)){ a->ffwd=1; a->ffwd_target=target; a->ffwd_t0=SDL_GetPerformanceCounter(); fe_gadget_reset_session(); fprintf(stderr,"loading %s: fast-forwarding %u frames\n",p->game_id,target); } else { fe_ui_toast(a,"Could not read that state"); load_slot=-1; continue; } }
        else { if(a->adapter->persistent_override) a->adapter->persistent_override(NULL,0); fe_state_session_begin(a->adapter,a->cfg.rom_path,p,&a->glob); fe_gadget_reset_session(); }
        fe_input_set_ui_owner(0); fe_audio_set_paused(0);
        int rc=a->adapter->start(&host,a->cfg.rom_path); fe_audio_set_paused(1);
        if(rc!=FE_RUN_EXIT&&!a->pending){ fe_ui_toast(a,"The game runtime reported an error"); break; }
        if(a->pending==PC_RESTART){ load_slot=-1; continue; } if(a->pending==PC_LOAD){ load_slot=a->pending_slot; continue; }
        break; }
    a->ffwd=0; a->in_game=0; fe_input_set_ui_owner(1); fe_audio_flush(); }

/* ---------------- entry ---------------- */
static void parse_bot(FeApp *a,const char *e){ char buf[1024]; snprintf(buf,sizeof buf,"%s",e); for(char *t=strtok(buf,",");t&&a->bot_n<64;t=strtok(NULL,",")){ char nm[16]; int s,b; int n=sscanf(t,"%15[a-z0-9]@%d-%d",nm,&s,&b); if(n<2) continue; if(n==2) b=s+5;
        int m=!strcmp(nm,"coin")?FE_BTN_COIN:!strcmp(nm,"start")?FE_BTN_START:!strcmp(nm,"shot")?FE_BTN_1:!strcmp(nm,"bomb")?FE_BTN_2:!strcmp(nm,"b3")?FE_BTN_3:!strcmp(nm,"up")?FE_BTN_UP:!strcmp(nm,"down")?FE_BTN_DOWN:!strcmp(nm,"left")?FE_BTN_LEFT:!strcmp(nm,"right")?FE_BTN_RIGHT:0; a->bot[a->bot_n].a=s; a->bot[a->bot_n].b=b; a->bot[a->bot_n].mask=m; a->bot_n++; } }
int fe_main(int argc,char **argv,const FeAdapter *builtin){
    FeApp *a=&app; memset(a,0,sizeof *a); builtin_adapter=builtin; int W=0,H=0,autostart=0; const char *game=NULL,*rom=NULL; a->fake_jitter=0;
    for(int i=1;i<argc;i++){ if(!strcmp(argv[i],"--size")&&i+1<argc) sscanf(argv[++i],"%dx%d",&W,&H); else if(!strcmp(argv[i],"--game")&&i+1<argc) game=argv[++i]; else if(!strcmp(argv[i],"--rom")&&i+1<argc) rom=argv[++i];
        else if(!strcmp(argv[i],"--start")) autostart=1; else if(!strcmp(argv[i],"--fullscreen")) a->cfg.display.fullscreen=1; else if(!strcmp(argv[i],"--fake-audio")){ a->fake_audio=1; if(i+1<argc&&argv[i+1][0]!='-') a->fake_jitter=atof(argv[++i]); }
        else if(!strcmp(argv[i],"--frames")&&i+1<argc) a->stop_after=atoi(argv[++i]); else if(!strcmp(argv[i],"--test")) a->test_mode=1; else if(!strcmp(argv[i],"--open-menu-at")&&i+1<argc) a->open_at=atoi(argv[++i]); else if(!strcmp(argv[i],"--turbo")) a->turbo=1; else if(!strcmp(argv[i],"--shot-at")&&i+2<argc&&a->nshot<8){ a->shotat[a->nshot].at=atoi(argv[++i]); snprintf(a->shotat[a->nshot].path,256,"%s",argv[++i]); a->nshot++; } else if(!strcmp(argv[i],"--bot")&&i+1<argc) parse_bot(a,argv[++i]);
        else if(!strcmp(argv[i],"--selftest-state")&&i+2<argc){ a->selftest=1; a->st_n=atoi(argv[++i]); a->st_m=atoi(argv[++i]); autostart=1; a->test_mode=1; }
        else if(argv[i][0]!='-'&&!rom) rom=argv[i]; }
    if(getenv("FE_UI_SCRIPT")) a->test_script=getenv("FE_UI_SCRIPT");
    if(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_GAMECONTROLLER)<0){ fprintf(stderr,"SDL: %s\n",SDL_GetError()); return 1; }
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1"); SDL_SetHint(SDL_HINT_GAMECONTROLLERCONFIG,"");
    fe_global_load(&a->glob); a->nprof=fe_profiles_scan(a->profiles,FE_MAX_PROFILES); if(!a->nprof){ fprintf(stderr,"no game profiles found (looked in %s/profiles and %s/profiles)\n",fe_asset_dir(),fe_config_dir()); return 1; }
    int usable=0; for(int i=0;i<a->nprof;i++){ char err[300]; a->adapters[i]=load_adapter(&a->profiles[i],err,sizeof err); if(!a->adapters[i]) fprintf(stderr,"profile %s: %s\n",a->profiles[i].game_id,err); else usable++; }
    if(!usable){ fprintf(stderr,"no usable game adapters\n"); return 1; }
    if(!W){ W=a->glob.window_w?a->glob.window_w:1280; H=a->glob.window_h?a->glob.window_h:800; } int sd=getenv("SteamDeck")||getenv("SteamGameId")||getenv("SteamOS");
    a->win=SDL_CreateWindow("Retro Frontend",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,W,H,SDL_WINDOW_RESIZABLE|SDL_WINDOW_ALLOW_HIGHDPI|(sd?SDL_WINDOW_FULLSCREEN_DESKTOP:0));
    if(!a->win){ fprintf(stderr,"window: %s\n",SDL_GetError()); return 1; }
    a->ren=SDL_CreateRenderer(a->win,-1,SDL_RENDERER_ACCELERATED|SDL_RENDERER_TARGETTEXTURE); if(!a->ren) a->ren=SDL_CreateRenderer(a->win,-1,SDL_RENDERER_SOFTWARE|SDL_RENDERER_TARGETTEXTURE); if(!a->ren){ fprintf(stderr,"renderer: %s\n",SDL_GetError()); return 1; }
    SDL_SetRenderDrawBlendMode(a->ren,SDL_BLENDMODE_BLEND); fe_text_init(a->ren); a->disp=fe_display_create(a->win,a->ren); fe_input_init(); fe_ui_init(a);
    int idx=0; if(game){ idx=-1; for(int i=0;i<a->nprof;i++) if(!strcmp(a->profiles[i].game_id,game)) idx=i; if(idx<0){ fprintf(stderr,"unknown game %s\n",game); return 1; } } else if(a->glob.last_game[0]) for(int i=0;i<a->nprof;i++) if(!strcmp(a->profiles[i].game_id,a->glob.last_game)&&a->adapters[i]) idx=i;
    if(!a->adapters[idx]) for(int i=0;i<a->nprof;i++) if(a->adapters[i]){ idx=i; break; }
    fe_app_select_game(a,idx); if(rom){ snprintf(a->cfg.rom_path,sizeof a->cfg.rom_path,"%s",rom); fe_app_check_rom(a); } if(sd) a->cfg.display.fullscreen=1;
    fe_audio_init(&a->cfg.audio,a->fake_audio,a->fake_jitter); SDL_RenderSetVSync(a->ren,a->cfg.display.vsync); if(a->cfg.display.fullscreen) SDL_SetWindowFullscreen(a->win,SDL_WINDOW_FULLSCREEN_DESKTOP);
    int quit=0; while(!quit){
        int res,slot=-1; if(autostart){ res=UI_START; autostart=0; } else res=fe_ui_main_menu(a,&slot);
        if(res==UI_EXIT) break;
        if(res==UI_START||res==UI_LOAD){ if(!a->rom_ok){ fe_ui_toast(a,"No valid ROM selected"); continue; } run_game(a,res==UI_LOAD?slot:-1); if(a->pending==PC_QUIT||a->selftest||a->stop_after) quit=1; } }
    SDL_GetWindowSize(a->win,&a->glob.window_w,&a->glob.window_h); fe_app_save_cfg(a); fe_audio_shutdown(); fe_input_shutdown(); fe_text_shutdown(); fe_display_destroy(a->disp); SDL_DestroyRenderer(a->ren); SDL_DestroyWindow(a->win); SDL_Quit(); return a->exit_code; }
