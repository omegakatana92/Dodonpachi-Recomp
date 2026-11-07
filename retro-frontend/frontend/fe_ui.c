/* UI system: pages, menus, overlays, ROM picker + file browser, remapping, state slots, gadget editor.
   Keyboard, mouse and gamepad all drive the same navigation model; everything fits a 1280x800 / 1280x720 canvas. */
#include "fe_app.h"
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <stdarg.h>
#ifdef _WIN32
#define realpath(a,b) _fullpath((b),(a),4200)
#endif
extern int stbi_write_png(const char *f,int w,int h,int comp,const void *data,int stride);

typedef enum { IT_ACTION,IT_TOGGLE,IT_CHOICE,IT_SLIDER,IT_LABEL,IT_BIND,IT_SPACER,IT_SLOT } ItemType;
typedef enum { P_MAIN,P_QUICK,P_GAME,P_DISPLAY,P_CRT,P_AUDIO,P_CONTROLS,P_GADGETS,P_GADGET1,P_EXTRAS,P_ABOUT,P_ROM,P_BROWSER,P_STATES_LOAD,P_STATES_SAVE,P_CONFIRM,P_STATS } PageId;
enum { A_NONE=0, A_START,A_CONTINUE,A_LOADMENU,A_ROMMENU,A_GAME,A_DISPLAY,A_AUDIO,A_CONTROLS,A_GADGETS,A_EXTRAS,A_ABOUT,A_EXIT, A_RESUME,A_RESTART,A_SAVEMENU,A_TOMENU,
       A_DISP_CHG,A_CRT,A_AUD_CHG,A_DEVICE,A_BUFFER,A_CFG_SAVE,A_THEME,A_PRESET,A_BIND,A_MENUPAD,A_RESET_BIND,A_GAD_OPEN,A_GAD_EDIT,A_GAD_RESET,A_BROWSE,A_SCAN,A_CLEAR_ROM,A_PICK_GAME,A_BROWSE_UP,A_BROWSE_ENTRY,A_BROWSE_USE_DIR,A_WALLPICK,
       A_SLOT_LOAD,A_SLOT_SAVE,A_SHOT,A_SHOTDIR,A_RESET_ALL,A_STATS,A_CONFIRM_YES,A_CONFIRM_NO,A_AUTOSAVE,A_DISP_FULLSCREEN,A_ROMCHECK };
typedef struct { ItemType type; int act,arg; char label[72], value[96]; float *f; int *i; float fmin,fmax,fstep; int fmt; int nchoice; const char *const *choices; int disabled; char hint[160]; } Item;
typedef struct { PageId id; int arg; char title[64]; Item it[56]; int n, cur; float scroll, hl; } Page;

static struct {
    Page stack[10]; int depth; int mode;       /* 0 main menu, 1 overlay */
    double t0, t, anim, anim_dir; int result, result_slot; int bind_col; int capture_item, capture_col; int editing_gadget, edit_drag;
    char browse_dir[512]; int browse_mode;     /* 0 rom file, 1 wallpaper image */
    char confirm_msg[160]; int confirm_act;
    int capturing; int tmp_dev, tmp_buf, tmp_autosave, tmp_theme; float mx,my; int mouse_moved; int vw,vh; int script_wait; char script_buf[1024]; char *script_pos;
    SDL_Texture *thumb[FE_SLOTS+2]; int thumb_has[FE_SLOTS+2]; int64_t slot_stamp[FE_SLOTS+2]; double slot_play[FE_SLOTS+2]; uint32_t slot_frames[FE_SLOTS+2]; int slots_loaded;
    char shot_path[300]; int shot_pending; char themes[8][32]; int ntheme; char devnames[10][160]; const char *devchoices[10]; int ndev; int dirent_n; struct { char name[256]; int isdir; } dirs[512];
} U;
static FeApp *A;
static const char *const k_off_on[]={"Off","On"}; static const char *const k_aspect[]={"Original","Force 4:3 / 3:4","Stretch to fill","Widescreen"};
static const char *const k_filter[]={"Nearest (sharp)","Bilinear (smooth)"}; static const char *const k_orient[]={"Profile default","Upright (rotated)","Native (unrotated)"};
static const char *const k_wall[]={"Theme","Custom image"}; static const char *const k_autosave[]={"Off","1 minute","2 minutes","5 minutes","10 minutes"}; static const int autosave_min[]={0,1,2,5,10};
static const char *const k_buffer[]={"128 samples","256 samples","512 samples","1024 samples"}; static const int buffer_val[]={128,256,512,1024};

/* ---------------- tiny helpers ---------------- */
void fe_ui_toast(FeApp *a,const char *fmt,...){ va_list ap; va_start(ap,fmt); vsnprintf(a->toast.text,sizeof a->toast.text,fmt,ap); va_end(ap); a->toast.until=a->now+3.2; a->toast.col=a->theme.text; }
static float ease(float t){ t=t<0?0:t>1?1:t; return 1-(1-t)*(1-t)*(1-t); }
static Page *top(void){ return &U.stack[U.depth-1]; }
static Item *add(Page *p,ItemType t,int act,const char *label){ Item *it=&p->it[p->n++]; memset(it,0,sizeof *it); it->type=t; it->act=act; snprintf(it->label,sizeof it->label,"%s",label); return it; }
static Item *add_action(Page *p,int act,const char *label,const char *value){ Item *it=add(p,IT_ACTION,act,label); if(value) snprintf(it->value,sizeof it->value,"%s",value); return it; }
static Item *add_toggle(Page *p,int act,const char *label,int *v){ Item *it=add(p,IT_TOGGLE,act,label); it->i=v; return it; }
static Item *add_choice(Page *p,int act,const char *label,int *v,const char *const *ch,int n){ Item *it=add(p,IT_CHOICE,act,label); it->i=v; it->choices=ch; it->nchoice=n; return it; }
static Item *add_slider(Page *p,int act,const char *label,float *v,float lo,float hi,float st,int fmt){ Item *it=add(p,IT_SLIDER,act,label); it->f=v; it->fmin=lo; it->fmax=hi; it->fstep=st; it->fmt=fmt; return it; }
static Item *add_label(Page *p,const char *label,const char *value){ Item *it=add(p,IT_LABEL,0,label); if(value) snprintf(it->value,sizeof it->value,"%s",value); return it; }
static const FeProfile *prof(void){ return &A->profiles[A->cur]; }

void fe_app_save_cfg(FeApp *a){ fe_cfg_save(&a->cfg,&a->profiles[a->cur]); fe_global_save(&a->glob); }
void fe_app_check_rom(FeApp *a){ a->rom_ok=fe_rom_check(&a->profiles[a->cur],a->cfg.rom_path,a->rom_status,sizeof a->rom_status); }
int fe_app_autodetect_rom(FeApp *a){
    const FeProfile *p=&a->profiles[a->cur]; const char *home=getenv("HOME"); if(!home) home=getenv("USERPROFILE"); char *base=SDL_GetBasePath(); char dirs[10][600]; int nd=0; char msg[160];
    snprintf(dirs[nd++],600,"."); if(base) snprintf(dirs[nd++],600,"%s",base); if(getenv("OWD")) snprintf(dirs[nd++],600,"%s",getenv("OWD")); if(a->glob.browse_dir[0]) snprintf(dirs[nd++],600,"%s",a->glob.browse_dir);
    if(home){ const char *sub[]={"Downloads","roms","ROMs","Desktop","Games","Documents",""}; for(int i=0;i<7&&nd<10;i++) snprintf(dirs[nd++],600,"%s/%s",home,sub[i]); }
    int found=0; for(int d=0;d<nd&&!found;d++){ for(int z=0;z<p->nzips&&!found;z++){ char path[1300]; snprintf(path,sizeof path,"%s/%s",dirs[d],p->zips[z]); if(fe_rom_check(p,path,msg,sizeof msg)){ snprintf(a->cfg.rom_path,sizeof a->cfg.rom_path,"%s",path); found=1; } }
        if(!found){ char path[1300]; snprintf(path,sizeof path,"%s/%s",dirs[d],p->game_id); if(fe_rom_check(p,path,msg,sizeof msg)){ snprintf(a->cfg.rom_path,sizeof a->cfg.rom_path,"%s",path); found=1; } } }
    if(base) SDL_free(base); fe_app_check_rom(a); if(found) fe_app_save_cfg(a); return found; }
void fe_app_select_game(FeApp *a,int idx){
    a->cur=idx; a->adapter=a->adapters[idx]; const FeProfile *p=&a->profiles[idx]; fe_cfg_load(&a->cfg,p); fe_theme_load(&a->theme,a->cfg.theme[0]?a->cfg.theme:p->theme); snprintf(a->glob.last_game,sizeof a->glob.last_game,"%s",p->game_id);
    uint32_t caps=a->adapter?a->adapter->capabilities():0; a->caps=caps;
    a->feat.save_states=p->features.save_states&&(caps&FE_CAP_REPLAY_STATE)&&(caps&FE_CAP_RESTART); a->feat.rewind=p->features.rewind&&(caps&FE_CAP_REWIND); a->feat.gadgets=p->features.gadgets; a->feat.crt=p->features.crt_shader;
    a->feat.two_players=p->features.two_players&&(caps&FE_CAP_TWO_PLAYERS); a->feat.native_save=!!(caps&FE_CAP_NATIVE_SAVE); a->feat.rotate=!!(caps&FE_CAP_ROTATE); a->feat.widescreen=!!(caps&FE_CAP_WIDESCREEN); a->feat.volume_split=!!(caps&FE_CAP_VOLUME_SPLIT);
    fe_input_bind(p,&a->cfg.input); fe_audio_reconfigure(&a->cfg.audio); if(!a->cfg.rom_path[0]) fe_app_autodetect_rom(a); else fe_app_check_rom(a); U.slots_loaded=0; }
void fe_app_apply_display(FeApp *a){
    SDL_SetWindowFullscreen(a->win,a->cfg.display.fullscreen?SDL_WINDOW_FULLSCREEN_DESKTOP:0); SDL_RenderSetVSync(a->ren,a->cfg.display.vsync); fe_display_invalidate(a->disp);
    fe_theme_load(&a->theme,a->cfg.theme); }

/* ---------------- page construction ---------------- */
static void load_slots(void){
    if(U.slots_loaded) return; const char *id=prof()->game_id; for(int s=0;s<FE_SLOTS+2;s++){ U.thumb_has[s]=0; if(U.thumb[s]){ SDL_DestroyTexture(U.thumb[s]); U.thumb[s]=NULL; } U.slot_stamp[s]=0;
        static uint32_t th[160*120]; int has=0; if(fe_state_load_meta(id,s,&U.slot_stamp[s],&U.slot_play[s],&U.slot_frames[s],th,&has)){ U.thumb_has[s]=has?2:1; if(has){ U.thumb[s]=SDL_CreateTexture(A->ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,160,120); SDL_UpdateTexture(U.thumb[s],NULL,th,160*4); } } }
    U.slots_loaded=1; }
static void fmt_time(char *o,size_t n,int64_t t){ time_t tt=(time_t)t; struct tm *tm=localtime(&tt); if(tm) strftime(o,n,"%Y-%m-%d %H:%M",tm); else snprintf(o,n,"?"); }
static const char *slot_name(int s){ static char b[16]; if(s==FE_SLOT_AUTO) return "Autosave"; if(s==FE_SLOT_QUICK) return "Quick save"; snprintf(b,sizeof b,"Slot %d",s-1); return b; }
static void build(Page *p){
    int keep=p->cur; p->n=0; const FeProfile *pr=prof(); FeConfig *c=&A->cfg; char b[200];
    switch(p->id){
    case P_MAIN: { snprintf(p->title,sizeof p->title,"MAIN MENU"); load_slots(); Item *it=add_action(p,A_START,"Start Game",A->rom_ok?"":"ROM needed"); it->disabled=!A->rom_ok; snprintf(it->hint,sizeof it->hint,A->rom_ok?"Begin a new game from power-on.":"Select a valid ROM set first (Game / ROM).");
        if(A->feat.save_states){ int have=0,best=-1; int64_t bt=0; for(int s=0;s<FE_SLOTS+2;s++) if(U.slot_stamp[s]>bt){ bt=U.slot_stamp[s]; best=s; have=1; }
            if(have){ char t[64]; fmt_time(t,sizeof t,bt); snprintf(b,sizeof b,"%s  %s",slot_name(best),t); } it=add_action(p,A_CONTINUE,"Continue Game",have?b:"no saves yet"); it->disabled=!have||!A->rom_ok; it->arg=best; snprintf(it->hint,sizeof it->hint,"Resume the most recent save state (rebuilt by replaying your inputs).");
            it=add_action(p,A_LOADMENU,"Load Game",NULL); it->disabled=!A->rom_ok; }
        { char v[64]; snprintf(v,sizeof v,"%s",A->rom_ok?"Ready":"Not set"); add_action(p,A_ROMMENU,"Game / ROM",v); }
        add_action(p,A_GAME,"Game Settings",NULL); add_action(p,A_DISPLAY,"Display Settings",NULL); add_action(p,A_AUDIO,"Audio Settings",NULL); add_action(p,A_CONTROLS,"Controller Settings",NULL); add_action(p,A_EXTRAS,"Extras",NULL); add_action(p,A_ABOUT,"About",NULL); add_action(p,A_EXIT,"Exit Game",NULL); break; }
    case P_QUICK: snprintf(p->title,sizeof p->title,"PAUSED"); add_action(p,A_RESUME,"Resume Game",NULL); if(A->caps&FE_CAP_RESTART) add_action(p,A_RESTART,"Restart Game",NULL);
        if(A->feat.save_states){ add_action(p,A_SAVEMENU,"Save State",NULL); add_action(p,A_LOADMENU,"Load State",NULL); }
        add_action(p,A_DISPLAY,"Display Settings",NULL); add_action(p,A_AUDIO,"Audio Settings",NULL); add_action(p,A_CONTROLS,"Controller Configuration",NULL); if(A->feat.gadgets) add_action(p,A_GADGETS,"Gadgets",NULL); add_action(p,A_SHOT,"Take Screenshot",NULL);
        add_action(p,A_TOMENU,"Return to Main Menu",NULL); add_action(p,A_EXIT,"Exit Game",NULL); break;
    case P_GAME: snprintf(p->title,sizeof p->title,"GAME SETTINGS");
        if(A->feat.save_states){ for(int i=0;i<5;i++) if(autosave_min[i]==c->autosave_min) U.tmp_autosave=i; add_choice(p,A_AUTOSAVE,"Autosave",&U.tmp_autosave,k_autosave,5)->hint[0]=0; snprintf(p->it[p->n-1].hint,160,"Autosave writes a replay state at this interval and when leaving the game."); }
        add_toggle(p,A_CFG_SAVE,"Pause when window loses focus",&c->pause_on_focus_loss); if(A->feat.gadgets) add_action(p,A_GADGETS,"Gadgets",c->gadgets_on?"On":"Off");
        add_label(p,"Profile",pr->title); add_label(p,"Platform",pr->platform); add_label(p,"Native save data",A->feat.native_save?"Yes (stored by the game)":"No");
        add_label(p,"Save states",A->feat.save_states?"Yes (replay based)":(pr->features.save_states?"Not supported by this runtime":"Disabled in profile")); add_label(p,"Rewind",A->feat.rewind?"Yes":"Not available"); break;
    case P_DISPLAY: snprintf(p->title,sizeof p->title,"DISPLAY SETTINGS"); { FeDisplayCfg *d=&c->display;
        add_toggle(p,A_DISP_FULLSCREEN,"Fullscreen",&d->fullscreen); add_toggle(p,A_DISP_CHG,"VSync",&d->vsync);
        add_choice(p,A_DISP_CHG,"Aspect ratio",&d->aspect,k_aspect,A->feat.widescreen?4:3); add_toggle(p,A_DISP_CHG,"Integer (pixel-perfect) scaling",&d->integer); add_choice(p,A_DISP_CHG,"Filtering",&d->filter,k_filter,2);
        if(A->feat.rotate) add_choice(p,A_DISP_CHG,"Orientation",&d->orient,k_orient,3);
        add_slider(p,A_DISP_CHG,"Brightness",&d->bright,0.5f,1.5f,0.05f,1); add_slider(p,A_DISP_CHG,"Gamma",&d->gamma,0.5f,2.0f,0.05f,1);
        if(A->feat.crt){ Item *it=add_action(p,A_CRT,"CRT Effects",d->crt?"On":"Off"); snprintf(it->hint,sizeof it->hint,"Scanlines, curvature, shadow mask, vignette and phosphor persistence."); }
        U.ntheme=fe_themes_list(U.themes,8); for(int i=0;i<U.ntheme;i++) if(!strcmp(U.themes[i],c->theme)) U.tmp_theme=i; { static const char *tn[8]; for(int i=0;i<U.ntheme;i++) tn[i]=U.themes[i]; add_choice(p,A_THEME,"Interface theme",&U.tmp_theme,tn,U.ntheme); }
        add_choice(p,A_DISP_CHG,"Wallpaper",&d->wall,k_wall,2); if(d->wall==1){ Item *it=add_action(p,A_WALLPICK,"Wallpaper image",d->wall_path[0]?strrchr(d->wall_path,'/')?strrchr(d->wall_path,'/')+1:d->wall_path:"choose..."); (void)it; }
        add_toggle(p,A_DISP_CHG,"Screen border / bezel",&d->border); } break;
    case P_CRT: snprintf(p->title,sizeof p->title,"CRT EFFECTS"); { FeDisplayCfg *d=&c->display; add_toggle(p,A_DISP_CHG,"CRT effects",&d->crt); add_slider(p,A_DISP_CHG,"Scanline intensity",&d->scan,0,1,0.05f,0); add_slider(p,A_DISP_CHG,"Screen curvature",&d->curve,0,1,0.05f,0);
        add_slider(p,A_DISP_CHG,"Shadow mask",&d->mask,0,1,0.05f,0); add_slider(p,A_DISP_CHG,"Vignette",&d->vign,0,1,0.05f,0); add_slider(p,A_DISP_CHG,"Phosphor persistence",&d->phos,0,0.85f,0.05f,0); } break;
    case P_AUDIO: snprintf(p->title,sizeof p->title,"AUDIO SETTINGS"); { FeAudioCfg *a=&c->audio; add_slider(p,A_AUD_CHG,"Master volume",&a->master,0,1,0.05f,0); add_toggle(p,A_AUD_CHG,"Mute",&a->mute);
        U.ndev=1; snprintf(U.devnames[0],160,"System default"); int n=fe_audio_device_count(); for(int i=0;i<n&&U.ndev<9;i++){ snprintf(U.devnames[U.ndev],160,"%s",fe_audio_device_name(i)); U.ndev++; } U.tmp_dev=0; for(int i=1;i<U.ndev;i++) if(!strcmp(U.devnames[i],a->device)) U.tmp_dev=i; for(int i=0;i<U.ndev;i++) U.devchoices[i]=U.devnames[i];
        add_choice(p,A_DEVICE,"Output device",&U.tmp_dev,U.devchoices,U.ndev); add_slider(p,A_AUD_CHG,"Target latency",&a->latency_ms,2,30,1,2); for(int i=0;i<4;i++) if(buffer_val[i]==a->buffer) U.tmp_buf=i; add_choice(p,A_BUFFER,"Device buffer",&U.tmp_buf,k_buffer,4);
        if(A->feat.volume_split){ add_label(p,"Music / effects volume","adapter provided"); }
        add_label(p,"Note","Lower latency = less delay, but may crackle on slow systems.")->type=IT_LABEL; } break;
    case P_CONTROLS: snprintf(p->title,sizeof p->title,"CONTROLLER SETTINGS"); { FeInputCfg *in=&c->input; static const char *pn[3]; for(int i=0;i<3;i++) pn[i]=fe_input_preset_name(i);
        snprintf(b,sizeof b,"%d connected%s%s",fe_input_pad_count(),fe_input_pad_count()?": ":"",fe_input_pad_count()?fe_input_pad_name(0):""); add_label(p,"Controllers",b);
        add_choice(p,A_PRESET,"Preset",&in->preset,pn,3); add_slider(p,A_CFG_SAVE,"Stick dead zone",&in->deadzone,0.05f,0.8f,0.05f,0);
        { Item *it=add(p,IT_BIND,A_MENUPAD,"Menu button (gamepad)"); it->arg=-1; snprintf(it->value,sizeof it->value,"%s",in->menu_pad>=0?fe_pad_button_name(in->menu_pad):"Guide, or Back+Start"); }
        { Item *hd=add_label(p,"Action",NULL); hd->arg=1; } for(int i=0;i<pr->naction;i++){ Item *it=add(p,IT_BIND,A_BIND,pr->actions[i].label); it->arg=i; }
        add_action(p,A_RESET_BIND,"Reset bindings to preset",NULL); } break;
    case P_GADGETS: snprintf(p->title,sizeof p->title,"GADGETS"); add_toggle(p,A_CFG_SAVE,"Show gadgets",&c->gadgets_on); { int n=fe_gadget_count(A->adapter); for(int i=0;i<n;i++){ Item *it=add_action(p,A_GAD_OPEN,fe_gadget_label(A->adapter,i),c->gadget[i].enabled?"On":"Off"); it->arg=i; } }
        if(fe_gadget_count(A->adapter)==GAD_BUILTIN_COUNT) add_label(p,"Game data gadgets","none: no validated data source for this game"); break;
    case P_GADGET1: { int g=p->arg; snprintf(p->title,sizeof p->title,"GADGET: %s",fe_gadget_label(A->adapter,g)); FeGadgetCfg *gc=&c->gadget[g]; add_toggle(p,A_CFG_SAVE,"Enabled",&gc->enabled); add_slider(p,A_CFG_SAVE,"Position X",&gc->x,0,0.95f,0.005f,0); add_slider(p,A_CFG_SAVE,"Position Y",&gc->y,0,0.95f,0.005f,0); add_slider(p,A_CFG_SAVE,"Size",&gc->scale,0.6f,2.0f,0.1f,1);
        add_action(p,A_GAD_EDIT,"Move on screen (D-pad / mouse drag)",NULL); add_action(p,A_GAD_RESET,"Reset position and size",NULL); } break;
    case P_EXTRAS: snprintf(p->title,sizeof p->title,"EXTRAS"); if(A->in_game) add_action(p,A_SHOT,"Take screenshot (F12)",NULL); add_action(p,A_SHOTDIR,"Screenshot folder",NULL); add_action(p,A_STATS,"Statistics",NULL); add_action(p,A_RESET_ALL,"Reset settings for this game",NULL); break;
    case P_STATS: snprintf(p->title,sizeof p->title,"STATISTICS"); snprintf(b,sizeof b,"%u of %u",fe_audio_underruns(),fe_audio_callbacks()); add_label(p,"Audio underruns / callbacks",b); snprintf(b,sizeof b,"%.1f ms",fe_audio_buffered_ms()); add_label(p,"Audio buffered",b);
        snprintf(b,sizeof b,"%d",fe_input_pad_count()); add_label(p,"Game controllers",b); add_label(p,"Config folder",fe_config_dir()); add_label(p,"Data folder (saves, screenshots)",fe_data_dir()); break;
    case P_ABOUT: snprintf(p->title,sizeof p->title,"ABOUT"); add_label(p,"Game",pr->title); if(pr->publisher[0]) add_label(p,"Original publisher",pr->publisher); if(pr->year[0]) add_label(p,"Year",pr->year); add_label(p,"Platform",pr->platform);
        add_label(p,"Runtime",A->adapter?A->adapter->name:"none"); add_label(p,"Frontend","Retro Recompilation Frontend " FE_VERSION); add_label(p,"Fonts","Rajdhani, Press Start 2P (SIL Open Font License)"); add_label(p,"Libraries","SDL2, stb, cJSON (zlib / public domain / MIT)"); add_label(p,"Artwork","Original, procedurally generated. Not affiliated with M2 or SEGA."); break;
    case P_ROM: snprintf(p->title,sizeof p->title,"GAME / ROM"); { int nu=0; for(int i=0;i<A->nprof;i++) nu+=A->adapters[i]!=NULL; if(nu>1){ snprintf(b,sizeof b,"< %s >",pr->title); Item *it=add_action(p,A_PICK_GAME,"Game",b); it->arg=1; } }
        add_label(p,"Selected game",pr->title); add_label(p,"ROM location",A->cfg.rom_path[0]?A->cfg.rom_path:"(none)"); add_label(p,"Status",A->rom_status[0]?A->rom_status:"-");
        if(pr->nrom){ snprintf(b,sizeof b,"%d files required (%s)",pr->nrom,pr->nzips?pr->zips[0]:"folder"); add_label(p,"Required",b); }
        add_action(p,A_BROWSE,"Browse for ROM file or folder...",NULL); add_action(p,A_SCAN,"Scan common folders",NULL); if(A->cfg.rom_path[0]) add_action(p,A_CLEAR_ROM,"Clear ROM selection",NULL); break;
    case P_STATES_LOAD: case P_STATES_SAVE: { int save=p->id==P_STATES_SAVE; snprintf(p->title,sizeof p->title,save?"SAVE STATE":"LOAD STATE"); load_slots(); for(int s=save?1:0;s<FE_SLOTS+2;s++){ if(save&&s==FE_SLOT_AUTO) continue; int order=s; (void)order; Item *it=add(p,IT_SLOT,save?A_SLOT_SAVE:A_SLOT_LOAD,slot_name(s)); it->arg=s; it->disabled=!save&&!U.slot_stamp[s]; if(U.slot_stamp[s]){ char t[64]; fmt_time(t,sizeof t,U.slot_stamp[s]); int sec=(int)U.slot_play[s]; snprintf(it->value,sizeof it->value,"%s   %02d:%02d:%02d",t,sec/3600,(sec/60)%60,sec%60); } else snprintf(it->value,sizeof it->value,"empty"); } } break;
    case P_BROWSER: { snprintf(p->title,sizeof p->title,U.browse_mode?"CHOOSE IMAGE":"CHOOSE ROM"); add_action(p,A_BROWSE_UP,".. (up one folder)",NULL); if(!U.browse_mode){ char m[160]; if(fe_rom_check(pr,U.browse_dir,m,sizeof m)) add_action(p,A_BROWSE_USE_DIR,"Use this folder as the ROM",m); }
        for(int i=0;i<U.dirent_n&&p->n<54;i++){ Item *it=add_action(p,A_BROWSE_ENTRY,U.dirs[i].name,U.dirs[i].isdir?"folder":""); it->arg=i; } } break;
    case P_CONFIRM: snprintf(p->title,sizeof p->title,"CONFIRM"); add_label(p,U.confirm_msg,NULL); add_action(p,A_CONFIRM_YES,"Yes",NULL); add_action(p,A_CONFIRM_NO,"No",NULL); p->cur=1; keep=1; break; }
    if(p->id!=P_CONFIRM) p->cur=keep<0?0:keep; if(p->cur>=p->n) p->cur=p->n-1; if(p->cur<0) p->cur=0;
    while(p->cur<p->n&&(p->it[p->cur].type==IT_LABEL||p->it[p->cur].type==IT_SPACER)&&p->cur<p->n-1) p->cur++; }
static void push(PageId id,int arg){ if(U.depth>=10) return; Page *p=&U.stack[U.depth++]; memset(p,0,sizeof *p); p->id=id; p->arg=arg; p->cur=0; build(p); p->hl=(float)p->cur; U.anim=0; U.anim_dir=1; if(id==P_MAIN&&!A->rom_ok){ for(int i=0;i<p->n;i++) if(p->it[i].act==A_ROMMENU) p->cur=i; } }
static void pop(void){ if(U.depth>1){ U.depth--; U.anim=0; U.anim_dir=-1; build(top()); fe_app_save_cfg(A); } }
static void rebuild(void){ build(top()); }

/* ---------------- file browser ---------------- */
static int cmp_ent(const void *a,const void *b){ const struct{char name[256];int isdir;} *x=a,*y=b; if(x->isdir!=y->isdir) return y->isdir-x->isdir; return strcasecmp(x->name,y->name); }
static void browse_load(const char *dir){
    char rp[4200]; if(!realpath(dir,rp)) snprintf(rp,sizeof rp,"%s",dir); snprintf(U.browse_dir,sizeof U.browse_dir,"%s",rp); U.dirent_n=0; DIR *d=opendir(U.browse_dir); if(!d) return; struct dirent *e;
    while((e=readdir(d))&&U.dirent_n<512){ if(e->d_name[0]=='.') continue; char full[1000]; snprintf(full,sizeof full,"%s/%s",U.browse_dir,e->d_name); struct stat st; if(stat(full,&st)) continue; int isdir=S_ISDIR(st.st_mode); size_t l=strlen(e->d_name);
        if(!isdir){ int ok=0; if(U.browse_mode==0) ok=(l>4&&!strcasecmp(e->d_name+l-4,".zip")); else ok=(l>4&&(!strcasecmp(e->d_name+l-4,".png")||!strcasecmp(e->d_name+l-4,".jpg")||!strcasecmp(e->d_name+l-5,".jpeg"))); if(!ok) continue; }
        snprintf(U.dirs[U.dirent_n].name,256,"%s",e->d_name); U.dirs[U.dirent_n].isdir=isdir; U.dirent_n++; }
    closedir(d); qsort(U.dirs,U.dirent_n,sizeof U.dirs[0],cmp_ent); snprintf(A->glob.browse_dir,sizeof A->glob.browse_dir,"%s",U.browse_dir); }
static void start_browse(int mode){
    U.browse_mode=mode; const char *home=getenv("HOME"); if(!home) home=getenv("USERPROFILE"); char start[600]="."; const char *cur=mode==0?A->cfg.rom_path:A->cfg.display.wall_path;
    if(cur[0]){ snprintf(start,sizeof start,"%s",cur); char *s=strrchr(start,'/'); if(s) *s=0; else snprintf(start,sizeof start,"."); } else if(A->glob.browse_dir[0]) snprintf(start,sizeof start,"%s",A->glob.browse_dir); else if(home) snprintf(start,sizeof start,"%s/Downloads",home);
    struct stat st; if(stat(start,&st)||!S_ISDIR(st.st_mode)) snprintf(start,sizeof start,"%s",home?home:"."); browse_load(start); push(P_BROWSER,0); }

/* ---------------- activation / adjustment ---------------- */
static void screenshot_now(void){ char d[800],p[900]; snprintf(d,sizeof d,"%s/screenshots",fe_data_dir()); fe_make_dirs(d); time_t t=time(NULL); struct tm *tm=localtime(&t); char ts[40]; strftime(ts,sizeof ts,"%Y%m%d-%H%M%S",tm); snprintf(p,sizeof p,"%s/%s-%s.png",d,prof()->game_id,ts);
    if(fe_display_screenshot(A->disp,p)) fe_ui_toast(A,"Screenshot saved: %s",p); else fe_ui_toast(A,"No frame to capture"); }
static void changed(Item *it){
    FeConfig *c=&A->cfg; switch(it->act){
    case A_DISP_FULLSCREEN: SDL_SetWindowFullscreen(A->win,c->display.fullscreen?SDL_WINDOW_FULLSCREEN_DESKTOP:0); break;
    case A_DISP_CHG: SDL_RenderSetVSync(A->ren,c->display.vsync); fe_display_invalidate(A->disp); break;
    case A_AUD_CHG: fe_audio_reconfigure(&c->audio); break;
    case A_DEVICE: if(U.tmp_dev<=0) c->audio.device[0]=0; else snprintf(c->audio.device,sizeof c->audio.device,"%s",U.devnames[U.tmp_dev]); fe_audio_reconfigure(&c->audio); break;
    case A_BUFFER: c->audio.buffer=buffer_val[U.tmp_buf]; fe_audio_reconfigure(&c->audio); break;
    case A_AUTOSAVE: c->autosave_min=autosave_min[U.tmp_autosave]; break;
    case A_THEME: snprintf(c->theme,sizeof c->theme,"%s",U.themes[U.tmp_theme]); fe_theme_load(&A->theme,c->theme); break;
    case A_PRESET: fe_input_apply_preset(prof(),&c->input,c->input.preset); fe_ui_toast(A,"Bindings reset to preset"); break;
    default: break; }
    FeDisplayCfg *d=&c->display; if(d->crt==0&&(it->act==A_DISP_CHG)&&it->f&&(it->f==&d->scan||it->f==&d->curve||it->f==&d->mask||it->f==&d->vign||it->f==&d->phos)){ if(*it->f>0) d->crt=1; }
    if(it->act==A_CFG_SAVE||it->act==A_AUD_CHG||it->act==A_DISP_CHG) fe_app_save_cfg(A); }
static void adjust(Item *it,int dir){
    if(it->disabled) return;
    if(it->type==IT_TOGGLE){ *it->i=!*it->i; changed(it); rebuild(); }
    else if(it->type==IT_CHOICE){ int n=it->nchoice; *it->i=(*it->i+dir+n)%n; changed(it); rebuild(); }
    else if(it->type==IT_SLIDER){ float v=*it->f+dir*it->fstep; if(v<it->fmin) v=it->fmin; if(v>it->fmax) v=it->fmax; *it->f=roundf(v/it->fstep)*it->fstep; if(*it->f<it->fmin) *it->f=it->fmin; changed(it); rebuild(); } }
static void set_confirm(const char *msg,int act){ snprintf(U.confirm_msg,sizeof U.confirm_msg,"%s",msg); U.confirm_act=act; push(P_CONFIRM,0); }
static void activate(Item *it,int dir){
    Page *p=top(); if(it->disabled){ fe_ui_toast(A,"%s",it->hint[0]?it->hint:"Not available"); return; }
    switch(it->type){ case IT_TOGGLE: case IT_CHOICE: case IT_SLIDER: if(it->type==IT_SLIDER&&dir==0) return; adjust(it,dir==0?1:dir); return; default: break; }
    switch(it->act){
    case A_START: U.result=UI_START; break;
    case A_CONTINUE: U.result=UI_LOAD; U.result_slot=it->arg; break;
    case A_LOADMENU: push(P_STATES_LOAD,0); break; case A_SAVEMENU: push(P_STATES_SAVE,0); break;
    case A_ROMMENU: push(P_ROM,0); break; case A_GAME: push(P_GAME,0); break; case A_DISPLAY: push(P_DISPLAY,0); break; case A_AUDIO: push(P_AUDIO,0); break; case A_CONTROLS: push(P_CONTROLS,0); break; case A_GADGETS: push(P_GADGETS,0); break;
    case A_EXTRAS: push(P_EXTRAS,0); break; case A_ABOUT: push(P_ABOUT,0); break; case A_CRT: push(P_CRT,0); break; case A_STATS: push(P_STATS,0); break;
    case A_EXIT: U.result=U.mode==0?UI_EXIT:UI_QUIT; break; case A_RESUME: U.result=UI_BACK_TO_GAME; break; case A_RESTART: U.result=UI_RESTART; break; case A_TOMENU: U.result=UI_TO_MENU; break;
    case A_SHOT: screenshot_now(); break; case A_SHOTDIR: { char d[800]; snprintf(d,sizeof d,"%s/screenshots",fe_data_dir()); fe_ui_toast(A,"Screenshots: %s",d); } break;
    case A_BIND: if(U.bind_col==2&&(prof()->actions[it->arg].button&(FE_BTN_UP|FE_BTN_DOWN|FE_BTN_LEFT|FE_BTN_RIGHT))){ fe_ui_toast(A,"Directions always use the D-pad / left stick"); break; } U.capture_item=it->arg; U.capture_col=U.bind_col; U.capturing=1; fe_input_capture_start(); break;
    case A_MENUPAD: U.capture_item=-1; U.capture_col=2; U.capturing=1; fe_input_capture_start(); break;
    case A_RESET_BIND: fe_input_apply_preset(prof(),&A->cfg.input,A->cfg.input.preset); fe_ui_toast(A,"Bindings reset"); fe_app_save_cfg(A); rebuild(); break;
    case A_GAD_OPEN: push(P_GADGET1,it->arg); break; case A_GAD_EDIT: U.editing_gadget=p->arg+1; break;
    case A_GAD_RESET: { FeGadgetCfg def[FE_MAX_GADGETS]; fe_gadget_defaults(def); int g=p->arg; A->cfg.gadget[g].x=def[g].x; A->cfg.gadget[g].y=def[g].y; A->cfg.gadget[g].scale=1.0f; rebuild(); } break;
    case A_BROWSE: start_browse(0); break; case A_WALLPICK: start_browse(1); break;
    case A_SCAN: if(fe_app_autodetect_rom(A)) fe_ui_toast(A,"Found: %s",A->cfg.rom_path); else fe_ui_toast(A,"No valid ROM found in the common folders"); rebuild(); break;
    case A_CLEAR_ROM: A->cfg.rom_path[0]=0; fe_app_check_rom(A); fe_app_save_cfg(A); rebuild(); break;
    case A_PICK_GAME: { int n=A->nprof,nx=A->cur; for(int k=0;k<n;k++){ nx=(nx+(dir<0?-1:1)+n)%n; if(A->adapters[nx]) break; } if(nx!=A->cur){ fe_app_select_game(A,nx); fe_display_invalidate(A->disp); rebuild(); } } break;
    case A_BROWSE_UP: { char up[600]; snprintf(up,sizeof up,"%s/..",U.browse_dir); browse_load(up); build(p); p->cur=0; } break;
    case A_BROWSE_ENTRY: { char full[1000]; snprintf(full,sizeof full,"%s/%s",U.browse_dir,U.dirs[it->arg].name);
        if(U.dirs[it->arg].isdir){ browse_load(full); build(p); p->cur=0; }
        else if(U.browse_mode==0){ char m[200]; if(fe_rom_check(prof(),full,m,sizeof m)){ snprintf(A->cfg.rom_path,sizeof A->cfg.rom_path,"%s",full); fe_app_check_rom(A); fe_app_save_cfg(A); pop(); fe_ui_toast(A,"ROM selected"); rebuild(); } else fe_ui_toast(A,"Not a valid ROM set: %s",m); }
        else { snprintf(A->cfg.display.wall_path,sizeof A->cfg.display.wall_path,"%s",full); A->cfg.display.wall=1; fe_app_save_cfg(A); pop(); rebuild(); } } break;
    case A_BROWSE_USE_DIR: snprintf(A->cfg.rom_path,sizeof A->cfg.rom_path,"%s",U.browse_dir); fe_app_check_rom(A); fe_app_save_cfg(A); pop(); fe_ui_toast(A,"ROM folder selected"); rebuild(); break;
    case A_SLOT_LOAD: U.result=UI_LOAD; U.result_slot=it->arg; break; case A_SLOT_SAVE: U.result=UI_SAVE; U.result_slot=it->arg; break;
    case A_RESET_ALL: set_confirm("Reset all settings for this game?",A_RESET_ALL); break;
    case A_CONFIRM_NO: pop(); break;
    case A_CONFIRM_YES: pop(); if(U.confirm_act==A_RESET_ALL){ char rom[512]; snprintf(rom,sizeof rom,"%s",A->cfg.rom_path); fe_cfg_defaults(&A->cfg,prof()); snprintf(A->cfg.rom_path,sizeof A->cfg.rom_path,"%s",rom); fe_input_bind(prof(),&A->cfg.input); fe_audio_reconfigure(&A->cfg.audio); fe_theme_load(&A->theme,A->cfg.theme); SDL_SetWindowFullscreen(A->win,0); fe_app_save_cfg(A); fe_ui_toast(A,"Settings reset"); rebuild(); } break;
    default: break; } }

static void move_cursor(Page *p,int d){ int i=p->cur; for(int k=0;k<p->n;k++){ i+=d; if(i<0) i=p->n-1; if(i>=p->n) i=0; if(p->it[i].type!=IT_LABEL&&p->it[i].type!=IT_SPACER) break; } p->cur=i; }
static void handle_nav(int n){
    Page *p=top(); Item *it=p->n?&p->it[p->cur]:NULL;
    if(U.editing_gadget){ int g=U.editing_gadget-1; FeGadgetCfg *gc=&A->cfg.gadget[g]; float s=0.004f; switch(n){ case NAV_LEFT: gc->x-=s; break; case NAV_RIGHT: gc->x+=s; break; case NAV_UP: gc->y-=s; break; case NAV_DOWN: gc->y+=s; break; case NAV_PGUP: gc->scale-=0.1f; break; case NAV_PGDN: gc->scale+=0.1f; break; case NAV_OK: case NAV_BACK: case NAV_MENU: U.editing_gadget=0; fe_app_save_cfg(A); rebuild(); return; default: return; }
        if(gc->x<0) gc->x=0; if(gc->x>0.95f) gc->x=0.95f; if(gc->y<0) gc->y=0; if(gc->y>0.95f) gc->y=0.95f; if(gc->scale<0.6f) gc->scale=0.6f; if(gc->scale>2) gc->scale=2; return; }
    switch(n){
    case NAV_UP: move_cursor(p,-1); break; case NAV_DOWN: move_cursor(p,1); break;
    case NAV_LEFT: if(it&&it->type==IT_BIND&&it->act==A_BIND){ if(U.bind_col>0) U.bind_col--; } else if(it&&it->act==A_PICK_GAME) activate(it,-1); else if(it) adjust(it,-1); break;
    case NAV_RIGHT: if(it&&it->type==IT_BIND&&it->act==A_BIND){ if(U.bind_col<2) U.bind_col++; } else if(it&&it->act==A_PICK_GAME) activate(it,1); else if(it) adjust(it,1); break;
    case NAV_OK: if(it) activate(it,0); break;
    case NAV_BACK: if(U.depth>1) pop(); else if(U.mode==1) U.result=UI_BACK_TO_GAME; break;
    case NAV_MENU: if(U.mode==1) U.result=UI_BACK_TO_GAME; else if(U.depth>1) pop(); break;
    case NAV_PGUP: for(int i=0;i<5;i++) move_cursor(p,-1); break; case NAV_PGDN: for(int i=0;i<5;i++) move_cursor(p,1); break;
    case NAV_X: if(it&&it->type==IT_BIND&&it->act==A_BIND){ FeInputCfg *in=&A->cfg.input; if(U.bind_col<2) in->key[it->arg][U.bind_col]=0; else in->pad[it->arg]=-1; fe_app_save_cfg(A); }
        else if(it&&it->type==IT_SLOT&&it->act==A_SLOT_LOAD&&!it->disabled){ char path[900]; snprintf(path,sizeof path,"%s/states/%s/slot%d.state",fe_data_dir(),prof()->game_id,it->arg); remove(path); U.slots_loaded=0; rebuild(); fe_ui_toast(A,"State deleted"); } break;
    default: break; } }
static void apply_capture(void){
    int is_pad,code; if(!U.capturing) return; if(!fe_input_capture_poll(&is_pad,&code)){ if(!fe_input_capture_active()) U.capturing=0; return; } U.capturing=0; FeInputCfg *in=&A->cfg.input;
    if(U.capture_item==-1){ if(is_pad){ in->menu_pad=code; fe_ui_toast(A,"Menu button: %s",fe_pad_button_name(code)); } else fe_ui_toast(A,"Menu button must be a gamepad button"); U.capture_item=-2; fe_app_save_cfg(A); rebuild(); return; }
    int a=U.capture_item; if(U.capture_col<2){ if(is_pad){ fe_ui_toast(A,"That column takes a keyboard key"); } else { for(int i=0;i<prof()->naction;i++) for(int s=0;s<2;s++) if(in->key[i][s]==code&&!(i==a&&s==U.capture_col)){ in->key[i][s]=0; } in->key[a][U.capture_col]=code; } }
    else { if(!is_pad) fe_ui_toast(A,"That column takes a controller button"); else { for(int i=0;i<prof()->naction;i++) if(in->pad[i]==code&&i!=a) in->pad[i]=-1; in->pad[a]=code; } }
    U.capture_item=-2; fe_app_save_cfg(A); rebuild(); }

/* ---------------- layout, drawing ---------------- */
extern unsigned char *stbi_load(const char *f,int *x,int *y,int *n,int req); extern void stbi_image_free(void *p);
static SDL_Texture *art_tex; static char art_loaded[300]; static int art_w,art_h;
static void load_art(void){
    const FeProfile *p=prof(); char path[800]; if(!p->art_bg[0]){ if(art_tex){ SDL_DestroyTexture(art_tex); art_tex=NULL; } art_loaded[0]=0; return; }
    snprintf(path,sizeof path,"%s/%s",fe_asset_dir(),p->art_bg); if(!strcmp(art_loaded,path)) return; snprintf(art_loaded,sizeof art_loaded,"%s",path); if(art_tex){ SDL_DestroyTexture(art_tex); art_tex=NULL; }
    int w,h,n; unsigned char *px=stbi_load(path,&w,&h,&n,4); if(!px) return; art_tex=SDL_CreateTexture(A->ren,SDL_PIXELFORMAT_ABGR8888,SDL_TEXTUREACCESS_STATIC,w,h); SDL_UpdateTexture(art_tex,NULL,px,w*4); SDL_SetTextureScaleMode(art_tex,SDL_ScaleModeLinear); art_w=w; art_h=h; stbi_image_free(px); }
static void layout(Page *p,float *x,float *y,float *w,float *rh,int *vis){
    *rh=(p->id==P_MAIN)?50:54; if(p->id==P_STATES_LOAD||p->id==P_STATES_SAVE) *rh=92;
    if(p->id==P_MAIN){ *x=70; *y=162; *w=560; } else if(p->id==P_QUICK||p->id==P_CONFIRM){ *w=620; *x=(U.vw-*w)/2; *y=170; } else { *w=1000; *x=(U.vw-*w)/2; *y=150; }
    *vis=(int)((U.vh-*y-84)/ *rh); if(*vis<3) *vis=3; }
static const char *fit(char *out,size_t n,int face,int size,float maxw,const char *s){ snprintf(out,n,"%s",s); if(fe_text_width(face,size,out)<=maxw) return out; size_t l=strlen(out); while(l>3&&fe_text_width(face,size,out)>maxw){ l--; out[l]=0; out[l-1]='.'; if(l>=3){ out[l-1]='.'; out[l-2]='.'; out[l-3]='.'; } } return out; }
static void pill(SDL_Renderer *r,float x,float y,float w,float h,FeColor c,FeColor tc,const char *s,int sz){ fe_panel(r,x,y,w,h,6,c); fe_text(FE_FONT_BODY,sz,tc,x+w/2,y+(h-sz)/2-1,FE_ALIGN_CENTER,s); }
static void draw_header(const char *title){
    SDL_Renderer *r=A->ren; const FeTheme *th=&A->theme; fe_rect(r,0,0,U.vw,92,fe_alpha(th->bg0,0.7f)); fe_rect(r,0,90,U.vw,2,th->accent);
    fe_rect(r,70,28,8,36,th->accent2); fe_text(FE_FONT_PIXEL,14,th->dim,92,26,0,prof()->title); fe_text(FE_FONT_BODY,38,th->text,90,40,0,title);
    { char b[64]; int pc=fe_input_pad_count(); snprintf(b,sizeof b,pc?"%s":"No controller",pc?fe_input_pad_name(0):""); char f[80]; fit(f,sizeof f,FE_FONT_BODY,20,330,b); fe_text(FE_FONT_BODY,20,th->dim,U.vw-70,34,FE_ALIGN_RIGHT,f); fe_text(FE_FONT_PIXEL,10,fe_alpha(th->accent,0.9f),U.vw-70,60,FE_ALIGN_RIGHT,A->in_game?"IN GAME":"MENU"); } }
static void hint(float x,const char *key,const char *what,float *adv){ const FeTheme *th=&A->theme; float kw=fe_text_width(FE_FONT_BODY,20,key)+18; fe_panel(A->ren,x,U.vh-58,kw,30,6,th->accent); fe_text(FE_FONT_BODY,20,(FeColor){10,10,14,255},x+kw/2,U.vh-56,FE_ALIGN_CENTER,key); fe_text(FE_FONT_BODY,22,th->text,x+kw+10,U.vh-57,0,what); *adv=kw+10+fe_text_width(FE_FONT_BODY,22,what)+30; }
static void draw_footer(Page *p){
    const FeTheme *th=&A->theme; fe_rect(A->ren,0,U.vh-72,U.vw,72,fe_alpha(th->bg0,0.75f)); fe_rect(A->ren,0,U.vh-72,U.vw,2,fe_alpha(th->accent,0.5f)); float x=70,adv; Item *it=p->n?&p->it[p->cur]:NULL;
    hint(x,"A / Enter","Select",&adv); x+=adv; hint(x,"B / Esc","Back",&adv); x+=adv;
    if(it&&(it->type==IT_SLIDER||it->type==IT_CHOICE||it->type==IT_TOGGLE)){ hint(x,"< >","Adjust",&adv); x+=adv; }
    if(it&&it->type==IT_BIND&&it->act==A_BIND){ hint(x,"< >","Column",&adv); x+=adv; hint(x,"X / Del","Clear",&adv); x+=adv; }
    if(it&&it->type==IT_SLOT&&it->act==A_SLOT_LOAD){ hint(x,"X / Del","Delete",&adv); x+=adv; }
    if(it&&it->hint[0]){ char f[160]; fit(f,sizeof f,FE_FONT_BODY,20,U.vw-x-70,it->hint); fe_text(FE_FONT_BODY,20,th->dim,U.vw-70,U.vh-56,FE_ALIGN_RIGHT,f); } }
static void draw_row(Page *p,int i,float x,float y,float w,float rh,int sel){
    SDL_Renderer *r=A->ren; const FeTheme *th=&A->theme; Item *it=&p->it[i]; FeColor tc=it->disabled?fe_alpha(th->dim,0.7f):(sel?(FeColor){255,255,255,255}:th->text); float ty=y+(rh-30)/2-3; char f[200];
    int main_menu=(p->id==P_MAIN);
    switch(it->type){
    case IT_LABEL: fe_text(FE_FONT_BODY,24,th->dim,x+20,y+(rh-24)/2-2,0,it->label); if(it->arg==1){ const char *hc[3]={"KEY 1","KEY 2","PAD"}; for(int c=0;c<3;c++) fe_text(FE_FONT_PIXEL,11,th->accent,x+w-470+c*150+70,y+(rh-11)/2,FE_ALIGN_CENTER,hc[c]); } if(it->value[0]){ fit(f,sizeof f,FE_FONT_BODY,24,w*0.62f,it->value); fe_text(FE_FONT_BODY,24,th->text,x+w-20,y+(rh-24)/2-2,FE_ALIGN_RIGHT,f); } break;
    case IT_SPACER: break;
    case IT_SLOT: { float tw=96,thh=72; fe_rect(r,x+16,y+10,tw+4,thh+4,fe_alpha(th->accent,sel?0.9f:0.35f)); int s=it->arg; if(U.thumb[s]){ SDL_FRect d={x+18,y+12,tw,thh}; SDL_RenderCopyF(r,U.thumb[s],NULL,&d); } else fe_rect(r,x+18,y+12,tw,thh,(FeColor){0,0,0,200});
        fe_text(FE_FONT_BODY,30,tc,x+140,y+12,0,it->label); fe_text(FE_FONT_BODY,22,th->dim,x+140,y+50,0,it->value); if(U.slot_frames[s]&&U.slot_stamp[s]) fe_textf(FE_FONT_BODY,20,th->dim,x+w-20,y+14,FE_ALIGN_RIGHT,"frame %u",U.slot_frames[s]); } break;
    case IT_BIND: { fe_text(FE_FONT_BODY,30,tc,x+20,ty,0,it->label);
        if(it->act==A_MENUPAD){ fe_text(FE_FONT_BODY,26,sel?th->accent:th->text,x+w-20,ty+2,FE_ALIGN_RIGHT,it->value); break; }
        FeInputCfg *in=&A->cfg.input; int isdir=!!(prof()->actions[it->arg].button&(FE_BTN_UP|FE_BTN_DOWN|FE_BTN_LEFT|FE_BTN_RIGHT)); const char *cols[3]={fe_key_name(in->key[it->arg][0]),fe_key_name(in->key[it->arg][1]),isdir?"D-Pad":fe_pad_button_name(in->pad[it->arg])};
        for(int c=0;c<3;c++){ float cx=x+w-470+c*150; int cs=sel&&U.bind_col==c; fe_panel(r,cx,y+8,140,rh-16,6,cs?th->accent:fe_alpha(th->panel,0.9f)); char k[40]; fit(k,sizeof k,FE_FONT_BODY,22,128,cols[c]); fe_text(FE_FONT_BODY,22,cs?(FeColor){10,10,14,255}:th->text,cx+70,y+(rh-22)/2-2,FE_ALIGN_CENTER,k); } } break;
    case IT_TOGGLE: fe_text(FE_FONT_BODY,30,tc,x+20,ty,0,it->label); pill(r,x+w-130,y+9,110,rh-18,*it->i?th->good:fe_alpha(th->dim,0.45f),(FeColor){10,10,14,255},*it->i?"ON":"OFF",24); break;
    case IT_CHOICE: { fe_text(FE_FONT_BODY,30,tc,x+20,ty,0,it->label); const char *v=it->choices[*it->i]; fit(f,sizeof f,FE_FONT_BODY,28,w*0.5f,v); fe_text(FE_FONT_BODY,28,sel?th->accent:th->text,x+w-52,ty+1,FE_ALIGN_RIGHT,f); if(sel){ fe_text(FE_FONT_BODY,28,th->accent,x+w-28,ty+1,FE_ALIGN_RIGHT,">"); fe_text(FE_FONT_BODY,28,th->accent,x+w-fe_text_width(FE_FONT_BODY,28,f)-82,ty+1,FE_ALIGN_RIGHT,"<"); } } break;
    case IT_SLIDER: { fe_text(FE_FONT_BODY,30,tc,x+20,ty,0,it->label); float bx=x+w-420,bw=280,by=y+rh/2-4; float t=(*it->f-it->fmin)/(it->fmax-it->fmin); fe_rect(r,bx,by,bw,8,fe_alpha(th->dim,0.4f)); fe_rect(r,bx,by,bw*t,8,sel?th->accent:th->accent2); fe_rect(r,bx+bw*t-5,by-8,10,24,sel?th->accent:th->text);
        char v[32]; if(it->fmt==0) snprintf(v,sizeof v,"%d%%",(int)(*it->f*100+0.5f)); else if(it->fmt==1) snprintf(v,sizeof v,"%.2f",*it->f); else snprintf(v,sizeof v,"%.0f ms",*it->f); fe_text(FE_FONT_BODY,26,th->text,x+w-20,ty+2,FE_ALIGN_RIGHT,v); } break;
    default: fe_text(FE_FONT_BODY,main_menu?34:30,tc,x+(main_menu?34:20),main_menu?y+(rh-34)/2-4:ty,0,it->label); if(it->value[0]){ fit(f,sizeof f,FE_FONT_BODY,22,w*(main_menu?0.45f:0.5f),it->value); fe_text(FE_FONT_BODY,22,it->disabled?fe_alpha(th->bad,0.8f):th->dim,x+w-(main_menu?20:20),y+(rh-22)/2-2,FE_ALIGN_RIGHT,f); } if(it->act==A_GAD_OPEN||it->act==A_ROMMENU||it->act==A_CRT||it->act==A_WALLPICK) {}
    } }
static void draw_page(Page *p,float alpha,float xoff){
    SDL_Renderer *r=A->ren; const FeTheme *th=&A->theme; float x,y,w,rh; int vis; layout(p,&x,&y,&w,&rh,&vis); x+=xoff;
    if(p->cur<p->scroll) p->scroll=(float)p->cur; if(p->cur>p->scroll+vis-1) p->scroll=(float)(p->cur-vis+1);
    float panel_h=vis*rh+16; if(p->id!=P_MAIN) fe_panel_grad(r,x-16,y-8,w+32,fminf(panel_h,p->n*rh+16),14,fe_alpha(th->panel,0.88f*alpha),fe_alpha(th->bg0,0.88f*alpha));
    p->hl+=((float)p->cur-p->hl)*0.35f; float sy=y+(p->hl-p->scroll)*rh;
    if(p->n&&p->it[p->cur].type!=IT_LABEL){ float pulse=0.75f+0.25f*sinf((float)U.t*6.0f); fe_panel_grad(r,x-8,sy,w+16,rh-4,10,fe_alpha(th->accent,0.95f*alpha*pulse),fe_alpha(fe_mix(th->accent,(FeColor){0,0,0,255},0.5f),0.9f*alpha)); fe_rect(r,x-8,sy+4,5,rh-12,fe_alpha((FeColor){255,255,255,255},alpha)); }
    SDL_Rect clip={0,0,0,0}; (void)clip;
    for(int i=0;i<p->n;i++){ float ry=y+(i-p->scroll)*rh; if(ry<y-1||ry+rh>y+vis*rh+1) continue; FeColor save=th->text; (void)save; draw_row(p,i,x,ry,w,rh,i==p->cur); }
    if(p->scroll>0.01f) fe_text(FE_FONT_BODY,22,th->accent,x+w/2,y-32,FE_ALIGN_CENTER,"^"); if(p->scroll+vis<p->n-0.01f) fe_text(FE_FONT_BODY,22,th->accent,x+w/2,y+vis*rh+2,FE_ALIGN_CENTER,"v"); }
static void draw_main_art(void){
    SDL_Renderer *r=A->ren; const FeTheme *th=&A->theme; const FeProfile *p=prof(); float x=690,y=150,w=U.vw-690-70,h=U.vh-150-110; load_art();
    fe_panel_grad(r,x,y,w,h,22,fe_alpha(th->panel,0.9f),fe_alpha(th->bg0,0.9f)); fe_rect(r,x,y+h-4,w,4,th->accent);
    if(art_tex){ float sc=fmaxf(w/art_w,h/art_h); SDL_Rect cl={0,0,0,0}; (void)cl; SDL_FRect d={x+(w-art_w*sc)/2,y+(h-art_h*sc)/2,art_w*sc,art_h*sc}; SDL_RenderCopyF(r,art_tex,NULL,&d); fe_grad(r,x,y+h*0.35f,w,h*0.65f,(FeColor){0,0,0,0},(FeColor){0,0,0,200},0); }
    else { for(int i=0;i<9;i++){ float bx=x+40+i*64+(float)fmod(U.t*18,64); fe_panel(r,bx,y+10,26,h-20,0,fe_alpha(th->accent,0.05f+0.02f*(i%3))); } fe_grad(r,x,y,w,h*0.5f,fe_alpha(th->accent,0.18f),(FeColor){0,0,0,0},0); }
    /* title block (original type treatment) */
    char t[96]; snprintf(t,sizeof t,"%s",p->title); for(char *c=t;*c;c++) if(*c>='a'&&*c<='z') *c-=32; int sz=w>420?30:22; while(sz>12&&fe_text_width(FE_FONT_PIXEL,sz,t)>w-60) sz-=2;
    fe_text(FE_FONT_PIXEL,sz,(FeColor){0,0,0,200},x+w/2+3,y+h*0.40f+3,FE_ALIGN_CENTER,t); fe_text(FE_FONT_PIXEL,sz,th->accent,x+w/2,y+h*0.40f,FE_ALIGN_CENTER,t);
    fe_rect(r,x+30,y+h*0.40f+sz+14,w-60,3,th->accent2); if(p->subtitle[0]) fe_text(FE_FONT_BODY,28,th->text,x+w/2,y+h*0.40f+sz+26,FE_ALIGN_CENTER,p->subtitle);
    float cy=y+h-92; char chip[96]; snprintf(chip,sizeof chip,"%s%s%s",p->platform,p->year[0]?"  ":"",p->year); pill(r,x+30,cy,fe_text_width(FE_FONT_BODY,22,chip)+34,34,fe_alpha(th->accent2,0.9f),(FeColor){10,10,14,255},chip,22);
    float rx=x+30+fe_text_width(FE_FONT_BODY,22,chip)+34+14; pill(r,rx,cy,170,34,A->rom_ok?th->good:th->bad,(FeColor){10,10,14,255},A->rom_ok?"ROM READY":"ROM NOT SET",22);
    if(A->cfg.rom_path[0]){ char f[200]; fit(f,sizeof f,FE_FONT_BODY,18,w-60,A->cfg.rom_path); fe_text(FE_FONT_BODY,18,th->dim,x+30,cy+44,0,f); }
    int pc=fe_input_pad_count(); fe_text(FE_FONT_BODY,20,th->dim,x+w-30,y+16,FE_ALIGN_RIGHT,pc?"Controller ready":"Keyboard / mouse"); }
static void draw_capture(void){
    SDL_Renderer *r=A->ren; const FeTheme *th=&A->theme; fe_rect(r,0,0,U.vw,U.vh,(FeColor){0,0,0,170}); float w=720,h=200,x=(U.vw-w)/2,y=(U.vh-h)/2; fe_panel_grad(r,x,y,w,h,18,th->panel,th->bg0); fe_rect(r,x,y+h-4,w,4,th->accent);
    const char *what=U.capture_item==-1?"Menu button":prof()->actions[U.capture_item].label; fe_textf(FE_FONT_BODY,34,th->text,U.vw/2,y+34,FE_ALIGN_CENTER,"Press a %s for  %s",U.capture_col<2&&U.capture_item>=0?"key":"controller button",what);
    fe_text(FE_FONT_BODY,24,th->dim,U.vw/2,y+100,FE_ALIGN_CENTER,"Esc cancels"); }
void fe_ui_draw_toast(FeApp *a){ if(a->now>=a->toast.until) return; float fade=fminf(1.0f,(float)(a->toast.until-a->now)*2.0f); const FeTheme *th=&a->theme; int vw=U.vw?U.vw:1280,vh=U.vh?U.vh:720; char f[200]; fit(f,sizeof f,FE_FONT_BODY,24,vw-160,a->toast.text); float w=fe_text_width(FE_FONT_BODY,24,f)+60,x=(vw-w)/2,y=vh-142;
    fe_panel_grad(a->ren,x,y,w,46,10,fe_alpha(th->panel,0.95f*fade),fe_alpha(th->bg0,0.95f*fade)); fe_rect(a->ren,x,y+42,w,4,fe_alpha(th->accent,fade)); fe_text(FE_FONT_BODY,24,fe_alpha(th->text,fade),vw/2,y+9,FE_ALIGN_CENTER,f); }

/* ---------------- main UI loop (menu and in-game overlay share it) ---------------- */
void fe_ui_init(FeApp *a){ A=a; memset(&U,0,sizeof U); }
static void to_logical(int wx,int wy,float *lx,float *ly){ SDL_RenderWindowToLogical(A->ren,wx,wy,lx,ly); }
static int row_hit(Page *p,float lx,float ly){ float x,y,w,rh; int vis; layout(p,&x,&y,&w,&rh,&vis); if(lx<x-10||lx>x+w+10||ly<y||ly>y+vis*rh) return -1; int i=(int)((ly-y)/rh+p->scroll); return i>=0&&i<p->n?i:-1; }
static void mouse_click(float lx,float ly){
    Page *p=top(); int i=row_hit(p,lx,ly); if(i<0||p->it[i].type==IT_LABEL) return; Item *it=&p->it[i]; p->cur=i; float x,y,w,rh; int vis; layout(p,&x,&y,&w,&rh,&vis);
    if(it->type==IT_SLIDER&&!it->disabled){ float bx=x+w-420,bw=280; float t=(lx-bx)/bw; if(t<0) t=0; if(t>1) t=1; float v=it->fmin+t*(it->fmax-it->fmin); *it->f=roundf(v/it->fstep)*it->fstep; if(*it->f<it->fmin) *it->f=it->fmin; changed(it); return; }
    if(it->type==IT_BIND&&it->act==A_BIND){ int c=(int)((lx-(x+w-470))/150); if(c>=0&&c<3){ U.bind_col=c; activate(it,0); } return; }
    if(it->type==IT_CHOICE){ adjust(it,lx>x+w*0.5f?1:-1); return; }
    activate(it,0); }
static int script_next(const char *tok){
    static const struct{const char*n;int v;} m[]={{"up",NAV_UP},{"down",NAV_DOWN},{"left",NAV_LEFT},{"right",NAV_RIGHT},{"ok",NAV_OK},{"back",NAV_BACK},{"menu",NAV_MENU},{"pgup",NAV_PGUP},{"pgdn",NAV_PGDN},{"x",NAV_X},{"y",NAV_Y}};
    for(unsigned i=0;i<sizeof m/sizeof *m;i++) if(!strcmp(tok,m[i].n)) return m[i].v; return 0; }
void fe_grab_png(const char *path);
static void grab_png(const char *path){ fe_grab_png(path); }
void fe_grab_png(const char *path){
    int w,h; SDL_GetRendererOutputSize(A->ren,&w,&h); uint32_t *px=malloc((size_t)w*h*4); if(SDL_RenderReadPixels(A->ren,NULL,SDL_PIXELFORMAT_ABGR8888,px,w*4)==0) stbi_write_png(path,w,h,4,px,w*4); free(px); }
static int run_ui(void){
    U.result=0; U.result_slot=0; U.editing_gadget=0; U.capturing=0; fe_input_set_ui_owner(1); U.t0=SDL_GetTicks()/1000.0; Uint32 last=SDL_GetTicks(); int frame=0;
    if(A->test_script&&!U.script_pos){ snprintf(U.script_buf,sizeof U.script_buf,"%s",A->test_script); U.script_pos=U.script_buf; }
    for(;;){
        Uint32 nowms=SDL_GetTicks(); double dt=(nowms-last)/1000.0; last=nowms; U.t=nowms/1000.0; A->now=U.t; fe_display_canvas(A->disp,&U.vw,&U.vh);
        SDL_Event e; while(SDL_PollEvent(&e)){
            if(e.type==SDL_QUIT){ U.result=U.mode==0?UI_EXIT:UI_QUIT; break; }
            fe_input_event(&e); Page *p=top();
            if(e.type==SDL_MOUSEMOTION){ float lx,ly; to_logical(e.motion.x,e.motion.y,&lx,&ly); U.mx=lx; U.my=ly; if(!U.capturing&&!U.editing_gadget){ int i=row_hit(p,lx,ly); if(i>=0&&p->it[i].type!=IT_LABEL&&(fabsf(e.motion.xrel)+fabsf(e.motion.yrel)>0)) p->cur=i; } if(U.editing_gadget&&(e.motion.state&SDL_BUTTON_LMASK)){ FeGadgetCfg *g=&A->cfg.gadget[U.editing_gadget-1]; g->x=lx/U.vw-0.03f; g->y=ly/U.vh-0.03f; if(g->x<0)g->x=0; if(g->y<0)g->y=0; if(g->x>0.95f)g->x=0.95f; if(g->y>0.95f)g->y=0.95f; } }
            if(e.type==SDL_MOUSEBUTTONDOWN&&!U.capturing){ float lx,ly; to_logical(e.button.x,e.button.y,&lx,&ly); if(U.editing_gadget){ if(e.button.button==SDL_BUTTON_RIGHT){ U.editing_gadget=0; fe_app_save_cfg(A); rebuild(); } } else if(e.button.button==SDL_BUTTON_LEFT) mouse_click(lx,ly); else if(e.button.button==SDL_BUTTON_RIGHT) handle_nav(NAV_BACK); }
            if(e.type==SDL_MOUSEWHEEL&&!U.capturing&&!U.editing_gadget){ move_cursor(p,e.wheel.y>0?-1:1); }
            if(e.type==SDL_KEYDOWN&&e.key.keysym.scancode==SDL_SCANCODE_F12&&A->in_game&&U.mode==1) screenshot_now(); }
        if(U.result) break;
        fe_input_frame(); apply_capture(); int n; while((n=fe_input_nav_pop())){ if(U.capturing) continue; handle_nav(n); if(U.result) break; } if(U.result) break;
        if(U.script_pos&&*U.script_pos){ if(U.script_wait>0) U.script_wait--; else { char *c=strchr(U.script_pos,','); char tok[200]; size_t l=c?(size_t)(c-U.script_pos):strlen(U.script_pos); snprintf(tok,sizeof tok,"%.*s",(int)l,U.script_pos); U.script_pos+=l+(c?1:0);
            if(!strncmp(tok,"shot:",5)){ snprintf(U.shot_path,sizeof U.shot_path,"%s",tok+5); U.shot_pending=1; U.script_wait=2; } else if(!strcmp(tok,"wait")) U.script_wait=20; else if(!strncmp(tok,"key:",4)){ SDL_Event ev; SDL_zero(ev); ev.type=SDL_KEYDOWN; ev.key.keysym.scancode=(SDL_Scancode)atoi(tok+4); SDL_PushEvent(&ev); U.script_wait=5; } else if(!strncmp(tok,"padbtn:",7)){ SDL_Event ev; SDL_zero(ev); ev.type=SDL_CONTROLLERBUTTONDOWN; ev.cbutton.button=(Uint8)atoi(tok+7); SDL_PushEvent(&ev); U.script_wait=5; } else if(!strcmp(tok,"quit")){ U.result=U.mode==0?UI_EXIT:UI_QUIT; } else { int nv=script_next(tok); if(nv) handle_nav(nv); U.script_wait=5; }
            } }
        /* ---- draw ---- */
        SDL_Renderer *r=A->ren; Page *p=top(); fe_display_background(A->disp,&A->theme,&A->cfg.display,U.t);
        if(U.mode==1&&A->frame.pixels){ fe_display_game(A->disp,&A->frame,&A->cfg.display,prof(),A->caps,&A->theme,0.62f); }
        if(U.mode==1||U.editing_gadget) fe_gadget_draw(r,&A->cfg,&A->theme,A->adapter,U.vw,U.vh,U.editing_gadget?U.editing_gadget-1:-1);
        U.anim+=dt/0.18; float ea=ease((float)U.anim); float xoff=(1-ea)*50*(float)U.anim_dir; if(U.anim>=1) { U.anim=1; ea=1; xoff=0; }
        if(!U.editing_gadget){ draw_header(p->title); if(p->id==P_MAIN&&U.mode==0) draw_main_art(); draw_page(p,ea,xoff); draw_footer(p); }
        else { fe_panel(r,U.vw/2-380,24,760,44,10,fe_alpha(A->theme.panel,0.95f)); fe_text(FE_FONT_BODY,24,A->theme.text,U.vw/2,32,FE_ALIGN_CENTER,"Move: D-pad / arrows / drag   Size: LB / RB   Done: A / B / Esc"); }
        if(U.capturing) draw_capture(); fe_ui_draw_toast(A);
        if(U.shot_pending){ grab_png(U.shot_path); U.shot_pending=0; }
        SDL_RenderPresent(r); frame++;
        if(U.script_pos&&!*U.script_pos&&U.script_wait<=0&&A->test_mode){ U.result=U.mode==0?UI_EXIT:UI_QUIT; }
        if(!A->cfg.display.vsync) SDL_Delay(6); }
    fe_input_set_ui_owner(U.mode==1?0:1); return U.result; }
int fe_ui_main_menu(FeApp *a,int *slot){ A=a; U.mode=0; U.depth=0; U.anim=1; U.slots_loaded=0; push(P_MAIN,0); int r=run_ui(); if(slot) *slot=U.result_slot; fe_app_save_cfg(a); return r; }
int fe_ui_overlay(FeApp *a,int *slot){ A=a; U.mode=1; U.depth=0; U.anim=1; U.slots_loaded=0; push(P_QUICK,0); int r=run_ui(); if(slot) *slot=U.result_slot; fe_app_save_cfg(a); return r; }
