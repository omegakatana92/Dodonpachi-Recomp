/* Paths, JSON profiles / themes / user configuration, rom validation */
#include "fe.h"
#include "../third_party/cJSON.h"
#include <sys/stat.h>
#include <dirent.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p,0755)
#endif
static char cfgdir[512], datadir[512], assetdir[512];

void fe_make_dirs(const char *path){ char tmp[512]; snprintf(tmp,sizeof tmp,"%s",path); for(char *p=tmp+1;*p;p++) if(*p=='/'||*p=='\\'){ char c=*p; *p=0; MKDIR(tmp); *p=c; } MKDIR(tmp); }
const char *fe_config_dir(void){
    if(cfgdir[0]) return cfgdir; const char *o=getenv("RETRO_FE_HOME");
    if(o){ snprintf(cfgdir,sizeof cfgdir,"%s/config",o); }
    else { const char *x=getenv("XDG_CONFIG_HOME"),*h=getenv("HOME"),*a=getenv("APPDATA");
        if(a) snprintf(cfgdir,sizeof cfgdir,"%s/retro-frontend",a); else if(x) snprintf(cfgdir,sizeof cfgdir,"%s/retro-frontend",x); else snprintf(cfgdir,sizeof cfgdir,"%s/.config/retro-frontend",h?h:"."); }
    fe_make_dirs(cfgdir); return cfgdir; }
const char *fe_data_dir(void){
    if(datadir[0]) return datadir; const char *o=getenv("RETRO_FE_HOME");
    if(o){ snprintf(datadir,sizeof datadir,"%s/data",o); }
    else { const char *x=getenv("XDG_DATA_HOME"),*h=getenv("HOME"),*a=getenv("APPDATA");
        if(a) snprintf(datadir,sizeof datadir,"%s/retro-frontend/data",a); else if(x) snprintf(datadir,sizeof datadir,"%s/retro-frontend",x); else snprintf(datadir,sizeof datadir,"%s/.local/share/retro-frontend",h?h:"."); }
    fe_make_dirs(datadir); return datadir; }
const char *fe_asset_dir(void){
    if(assetdir[0]) return assetdir; const char *e=getenv("RETRO_FE_ASSETS"); char *b=SDL_GetBasePath(); const char *cand[4]; char c1[600],c2[600]; int n=0;
    if(e) cand[n++]=e; if(b){ snprintf(c1,sizeof c1,"%s../share/retro-frontend",b); cand[n++]=c1; snprintf(c2,sizeof c2,"%sassets",b); cand[n++]=c2; } cand[n++]="./assets";
    for(int i=0;i<n;i++){ char t[700]; snprintf(t,sizeof t,"%s/profiles",cand[i]); struct stat st; if(stat(t,&st)==0){ snprintf(assetdir,sizeof assetdir,"%s",cand[i]); break; } }
    if(!assetdir[0]) snprintf(assetdir,sizeof assetdir,"./assets"); if(b) SDL_free(b); return assetdir; }

/* ---------------- json helpers ---------------- */
static cJSON *read_json(const char *path){ FILE *f=fopen(path,"rb"); if(!f) return NULL; fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET); char *b=malloc(n+1); if(fread(b,1,n,f)!=(size_t)n){ fclose(f); free(b); return NULL; } b[n]=0; fclose(f); cJSON *j=cJSON_Parse(b); free(b); return j; }
static int write_json(const char *path,cJSON *j){ char *s=cJSON_Print(j); if(!s) return 0; char tmp[600]; snprintf(tmp,sizeof tmp,"%s.tmp",path); FILE *f=fopen(tmp,"wb"); if(!f){ free(s); return 0; } fputs(s,f); fclose(f); free(s); remove(path); return rename(tmp,path)==0; }
static double jnum(cJSON *o,const char *k,double d){ cJSON *v=o?cJSON_GetObjectItemCaseSensitive(o,k):NULL; if(cJSON_IsNumber(v)) return v->valuedouble; if(cJSON_IsBool(v)) return cJSON_IsTrue(v); return d; }
static void jstr(cJSON *o,const char *k,char *dst,size_t n,const char *d){ cJSON *v=o?cJSON_GetObjectItemCaseSensitive(o,k):NULL; snprintf(dst,n,"%s",cJSON_IsString(v)?v->valuestring:d); }
static FeColor jcol(cJSON *o,const char *k,FeColor d){ cJSON *v=o?cJSON_GetObjectItemCaseSensitive(o,k):NULL; if(cJSON_IsString(v)&&v->valuestring[0]=='#'&&strlen(v->valuestring)>=7){ unsigned r,g,b,a=255; if(sscanf(v->valuestring+1,"%2x%2x%2x%2x",&r,&g,&b,&a)>=3){ FeColor c={r,g,b,a}; return c; } } return d; }

/* ---------------- profiles ---------------- */
static int btn_from_id(const char *id){
    static const struct{const char*n;uint32_t b;} t[]={{"up",FE_BTN_UP},{"down",FE_BTN_DOWN},{"left",FE_BTN_LEFT},{"right",FE_BTN_RIGHT},{"btn1",FE_BTN_1},{"btn2",FE_BTN_2},{"btn3",FE_BTN_3},{"btn4",FE_BTN_4},{"btn5",FE_BTN_5},{"btn6",FE_BTN_6},{"btn7",FE_BTN_7},{"btn8",FE_BTN_8},{"start",FE_BTN_START},{"coin",FE_BTN_COIN},{"service",FE_BTN_SERVICE}};
    for(unsigned i=0;i<sizeof t/sizeof *t;i++) if(!strcmp(id,t[i].n)) return t[i].b; return 0; }
int fe_profile_load(FeProfile *p,const char *path,char *err,size_t n){
    memset(p,0,sizeof *p); snprintf(p->path,sizeof p->path,"%s",path); cJSON *j=read_json(path); if(!j){ snprintf(err,n,"cannot parse %s",path); return 0; }
    jstr(j,"game_id",p->game_id,sizeof p->game_id,""); if(!p->game_id[0]){ snprintf(err,n,"%s: missing game_id",path); cJSON_Delete(j); return 0; }
    jstr(j,"title",p->title,sizeof p->title,p->game_id); jstr(j,"subtitle",p->subtitle,sizeof p->subtitle,""); jstr(j,"platform",p->platform,sizeof p->platform,"Arcade");
    jstr(j,"theme",p->theme,sizeof p->theme,"arcade_gold"); jstr(j,"adapter",p->adapter,sizeof p->adapter,""); jstr(j,"year",p->year,sizeof p->year,""); jstr(j,"publisher",p->publisher,sizeof p->publisher,""); jstr(j,"about",p->about,sizeof p->about,"");
    cJSON *art=cJSON_GetObjectItemCaseSensitive(j,"artwork"); jstr(art,"background",p->art_bg,sizeof p->art_bg,""); jstr(art,"logo",p->art_logo,sizeof p->art_logo,"");
    cJSON *d=cJSON_GetObjectItemCaseSensitive(j,"display"); p->display.aspect=0; cJSON *as=d?cJSON_GetObjectItemCaseSensitive(d,"aspect_ratio"):NULL;
    if(cJSON_IsString(as)){ int a,b; if(sscanf(as->valuestring,"%d:%d",&a,&b)==2&&b>0) p->display.aspect=(double)a/b; } else if(cJSON_IsNumber(as)) p->display.aspect=as->valuedouble;
    p->display.integer=(int)jnum(d,"integer_scaling",0); cJSON *f=d?cJSON_GetObjectItemCaseSensitive(d,"filter"):NULL; p->display.filter=(cJSON_IsString(f)&&!strcmp(f->valuestring,"linear"));
    cJSON *rot=d?cJSON_GetObjectItemCaseSensitive(d,"orientation"):NULL; p->display.rotation=(cJSON_IsString(rot)&&!strcmp(rot->valuestring,"native"))?2:(cJSON_IsString(rot)&&!strcmp(rot->valuestring,"upright"))?1:0;
    cJSON *ft=cJSON_GetObjectItemCaseSensitive(j,"features"); p->features.save_states=(int)jnum(ft,"save_states",0); p->features.rewind=(int)jnum(ft,"rewind",0); p->features.gadgets=(int)jnum(ft,"gadgets",0); p->features.crt_shader=(int)jnum(ft,"crt_shader",0); p->features.two_players=(int)jnum(ft,"two_players",0);
    cJSON *ct=cJSON_GetObjectItemCaseSensitive(j,"controls"),*it; cJSON_ArrayForEach(it,ct){ if(p->naction>=FE_MAX_ACTIONS) break; FeAction *a=&p->actions[p->naction]; jstr(it,"id",a->id,sizeof a->id,""); jstr(it,"label",a->label,sizeof a->label,a->id); a->button=btn_from_id(a->id); a->hidden=(int)jnum(it,"hidden",0); if(a->button) p->naction++; }
    cJSON *rm=cJSON_GetObjectItemCaseSensitive(j,"rom"),*files=rm?cJSON_GetObjectItemCaseSensitive(rm,"files"):NULL; cJSON_ArrayForEach(it,files){ if(p->nrom>=FE_MAX_ROMFILES) break; FeRomFile *r=&p->rom[p->nrom]; jstr(it,"name",r->name,sizeof r->name,""); r->size=(unsigned)jnum(it,"size",0); if(r->name[0]) p->nrom++; }
    cJSON *az=rm?cJSON_GetObjectItemCaseSensitive(rm,"archives"):NULL; cJSON_ArrayForEach(it,az){ if(p->nzips>=4) break; if(cJSON_IsString(it)) snprintf(p->zips[p->nzips++],64,"%s",it->valuestring); }
    cJSON_Delete(j); return 1; }
int fe_profiles_scan(FeProfile *out,int max){
    char dirs[3][700]; int nd=0; snprintf(dirs[nd++],700,"%s/profiles",fe_asset_dir()); snprintf(dirs[nd++],700,"%s/profiles",fe_config_dir()); int n=0;
    for(int d=0;d<nd;d++){ DIR *dir=opendir(dirs[d]); if(!dir) continue; struct dirent *e; while((e=readdir(dir))&&n<max){ size_t l=strlen(e->d_name); if(l<6||strcmp(e->d_name+l-5,".json")) continue; char path[1400],err[200]; snprintf(path,sizeof path,"%s/%s",dirs[d],e->d_name); FeProfile p; if(fe_profile_load(&p,path,err,sizeof err)){ int dup=0; for(int i=0;i<n;i++) if(!strcmp(out[i].game_id,p.game_id)){ out[i]=p; dup=1; } if(!dup) out[n++]=p; } else fprintf(stderr,"profile: %s\n",err); } closedir(dir); }
    return n; }

/* ---------------- themes ---------------- */
static const FeTheme builtin[3]={
 {"arcade_gold","Arcade Gold",{8,8,14,255},{26,18,8,255},{18,16,24,230},{255,196,48,255},{232,64,48,255},{245,240,225,255},{150,142,125,255},{96,220,120,255},{255,90,80,255},0.5f,1.0f,0},
 {"arcade_red","Arcade Red",{10,6,8,255},{34,8,12,255},{22,14,18,230},{255,72,64,255},{255,176,48,255},{248,236,232,255},{156,130,128,255},{96,220,120,255},{255,120,100,255},0.6f,1.0f,2},
 {"arcade_blue","Arcade Blue",{4,8,18,255},{8,22,46,255},{12,20,36,230},{64,170,255,255},{255,200,64,255},{228,238,250,255},{128,148,176,255},{96,220,150,255},{255,100,96,255},0.45f,1.0f,1}};
int fe_theme_load(FeTheme *t,const char *name){
    char path[900]; const char *dirs[2]={fe_config_dir(),fe_asset_dir()}; for(int i=0;i<3;i++) if(!strcmp(builtin[i].name,name)) *t=builtin[i]; else if(i==2&&strcmp(t->name,name)) { }
    int found=0; for(int i=0;i<3;i++) if(!strcmp(builtin[i].name,name)){ *t=builtin[i]; found=1; } if(!found) *t=builtin[0];
    for(int d=0;d<2;d++){ snprintf(path,sizeof path,"%s/themes/%s.json",dirs[d],name); cJSON *j=read_json(path); if(!j) continue;
        jstr(j,"name",t->name,sizeof t->name,name); jstr(j,"label",t->label,sizeof t->label,name); t->bg0=jcol(j,"bg0",t->bg0); t->bg1=jcol(j,"bg1",t->bg1); t->panel=jcol(j,"panel",t->panel); t->accent=jcol(j,"accent",t->accent); t->accent2=jcol(j,"accent2",t->accent2); t->text=jcol(j,"text",t->text); t->dim=jcol(j,"dim",t->dim); t->good=jcol(j,"good",t->good); t->bad=jcol(j,"bad",t->bad);
        t->scan_speed=(float)jnum(j,"scan_speed",t->scan_speed); t->glow=(float)jnum(j,"glow",t->glow); t->pattern=(int)jnum(j,"pattern",t->pattern); cJSON_Delete(j); found=1; break; }
    return found; }
int fe_themes_list(char names[][32],int max){ int n=0; for(int i=0;i<3&&n<max;i++) snprintf(names[n++],32,"%s",builtin[i].name);
    const char *dirs[2]={fe_config_dir(),fe_asset_dir()}; for(int d=0;d<2;d++){ char p[800]; snprintf(p,sizeof p,"%s/themes",dirs[d]); DIR *dir=opendir(p); if(!dir) continue; struct dirent *e; while((e=readdir(dir))&&n<max){ size_t l=strlen(e->d_name); if(l<6||strcmp(e->d_name+l-5,".json")) continue; char nm[32]; snprintf(nm,sizeof nm,"%.*s",(int)(l-5)>31?31:(int)(l-5),e->d_name); int dup=0; for(int i=0;i<n;i++) if(!strcmp(names[i],nm)) dup=1; if(!dup) snprintf(names[n++],32,"%s",nm); } closedir(dir); } return n; }

/* ---------------- user configuration ---------------- */
void fe_gadget_defaults(FeGadgetCfg *g){
    static const float pos[GAD_BUILTIN_COUNT][2]={{0.015f,0.03f},{0.015f,0.10f},{0.015f,0.84f},{0.015f,0.17f}};
    for(int i=0;i<FE_MAX_GADGETS;i++){ g[i].enabled=0; g[i].scale=1.0f; g[i].x=0.015f; g[i].y=0.03f+0.07f*i; }
    for(int i=0;i<GAD_BUILTIN_COUNT;i++){ g[i].x=pos[i][0]; g[i].y=pos[i][1]; } }
void fe_cfg_defaults(FeConfig *c,const FeProfile *p){
    memset(c,0,sizeof *c); FeDisplayCfg *d=&c->display; d->aspect=0; d->integer=p->display.integer; d->filter=p->display.filter; d->orient=0; d->scan=0.35f; d->curve=0.0f; d->mask=0.0f; d->vign=0.0f; d->phos=0.0f; d->bright=1.0f; d->gamma=1.0f; d->border=1; d->crt=0;
    c->audio.master=1.0f; c->audio.latency_ms=6.0f; c->audio.buffer=256; c->input.deadzone=0.25f; c->input.menu_pad=-1; c->input.preset=0;
    fe_gadget_defaults(c->gadget); c->gadgets_on=p->features.gadgets; c->autosave_min=5; c->pause_on_focus_loss=1; snprintf(c->theme,sizeof c->theme,"%s",p->theme);
    for(int i=0;i<FE_MAX_ACTIONS;i++){ c->input.key[i][0]=c->input.key[i][1]=0; c->input.pad[i]=-1; }
    fe_input_apply_preset(p,&c->input,0); }
static void cfg_path(char *out,size_t n,const char *id){ char d[600]; snprintf(d,sizeof d,"%s/games",fe_config_dir()); fe_make_dirs(d); snprintf(out,n,"%s/%s.json",d,id); }
int fe_cfg_save(const FeConfig *c,const FeProfile *p){
    cJSON *j=cJSON_CreateObject(); cJSON_AddNumberToObject(j,"version",1); cJSON_AddStringToObject(j,"rom_path",c->rom_path); cJSON_AddStringToObject(j,"theme",c->theme);
    cJSON_AddNumberToObject(j,"gadgets_on",c->gadgets_on); cJSON_AddNumberToObject(j,"autosave_min",c->autosave_min); cJSON_AddNumberToObject(j,"pause_on_focus_loss",c->pause_on_focus_loss);
    const FeDisplayCfg *d=&c->display; cJSON *o=cJSON_AddObjectToObject(j,"display"); cJSON_AddNumberToObject(o,"fullscreen",d->fullscreen); cJSON_AddNumberToObject(o,"vsync",d->vsync); cJSON_AddNumberToObject(o,"aspect",d->aspect); cJSON_AddNumberToObject(o,"integer",d->integer); cJSON_AddNumberToObject(o,"filter",d->filter); cJSON_AddNumberToObject(o,"orient",d->orient); cJSON_AddNumberToObject(o,"crt",d->crt); cJSON_AddNumberToObject(o,"scan",d->scan); cJSON_AddNumberToObject(o,"curve",d->curve); cJSON_AddNumberToObject(o,"mask",d->mask); cJSON_AddNumberToObject(o,"vign",d->vign); cJSON_AddNumberToObject(o,"phos",d->phos); cJSON_AddNumberToObject(o,"bright",d->bright); cJSON_AddNumberToObject(o,"gamma",d->gamma); cJSON_AddNumberToObject(o,"wall",d->wall); cJSON_AddStringToObject(o,"wall_path",d->wall_path); cJSON_AddNumberToObject(o,"border",d->border);
    o=cJSON_AddObjectToObject(j,"audio"); cJSON_AddNumberToObject(o,"master",c->audio.master); cJSON_AddNumberToObject(o,"mute",c->audio.mute); cJSON_AddStringToObject(o,"device",c->audio.device); cJSON_AddNumberToObject(o,"latency_ms",c->audio.latency_ms); cJSON_AddNumberToObject(o,"buffer",c->audio.buffer);
    o=cJSON_AddObjectToObject(j,"input"); cJSON_AddNumberToObject(o,"deadzone",c->input.deadzone); cJSON_AddNumberToObject(o,"menu_pad",c->input.menu_pad); cJSON_AddNumberToObject(o,"preset",c->input.preset); cJSON *b=cJSON_AddObjectToObject(o,"bindings");
    for(int i=0;i<p->naction;i++){ cJSON *a=cJSON_AddObjectToObject(b,p->actions[i].id); cJSON_AddNumberToObject(a,"key1",c->input.key[i][0]); cJSON_AddNumberToObject(a,"key2",c->input.key[i][1]); cJSON_AddNumberToObject(a,"pad",c->input.pad[i]); }
    cJSON *g=cJSON_AddArrayToObject(j,"gadgets"); for(int i=0;i<FE_MAX_GADGETS;i++){ cJSON *e=cJSON_CreateObject(); cJSON_AddNumberToObject(e,"on",c->gadget[i].enabled); cJSON_AddNumberToObject(e,"x",c->gadget[i].x); cJSON_AddNumberToObject(e,"y",c->gadget[i].y); cJSON_AddNumberToObject(e,"scale",c->gadget[i].scale); cJSON_AddItemToArray(g,e); }
    char path[700]; cfg_path(path,sizeof path,p->game_id); int ok=write_json(path,j); cJSON_Delete(j); return ok; }
static float clampf(float v,float a,float b){ return v<a?a:v>b?b:v; }
int fe_cfg_load(FeConfig *c,const FeProfile *p){
    fe_cfg_defaults(c,p); char path[700]; cfg_path(path,sizeof path,p->game_id); cJSON *j=read_json(path); if(!j) return 0;
    jstr(j,"rom_path",c->rom_path,sizeof c->rom_path,""); jstr(j,"theme",c->theme,sizeof c->theme,c->theme); c->gadgets_on=(int)jnum(j,"gadgets_on",c->gadgets_on); c->autosave_min=(int)jnum(j,"autosave_min",c->autosave_min); c->pause_on_focus_loss=(int)jnum(j,"pause_on_focus_loss",c->pause_on_focus_loss);
    cJSON *o=cJSON_GetObjectItemCaseSensitive(j,"display"); FeDisplayCfg *d=&c->display; d->fullscreen=(int)jnum(o,"fullscreen",d->fullscreen); d->vsync=(int)jnum(o,"vsync",d->vsync); d->aspect=(int)jnum(o,"aspect",d->aspect); d->integer=(int)jnum(o,"integer",d->integer); d->filter=(int)jnum(o,"filter",d->filter); d->orient=(int)jnum(o,"orient",d->orient); d->crt=(int)jnum(o,"crt",d->crt);
    d->scan=clampf((float)jnum(o,"scan",d->scan),0,1); d->curve=clampf((float)jnum(o,"curve",d->curve),0,1); d->mask=clampf((float)jnum(o,"mask",d->mask),0,1); d->vign=clampf((float)jnum(o,"vign",d->vign),0,1); d->phos=clampf((float)jnum(o,"phos",d->phos),0,0.9f); d->bright=clampf((float)jnum(o,"bright",d->bright),0.5f,1.5f); d->gamma=clampf((float)jnum(o,"gamma",d->gamma),0.5f,2.0f); d->wall=(int)jnum(o,"wall",0); jstr(o,"wall_path",d->wall_path,sizeof d->wall_path,""); d->border=(int)jnum(o,"border",d->border);
    o=cJSON_GetObjectItemCaseSensitive(j,"audio"); c->audio.master=clampf((float)jnum(o,"master",c->audio.master),0,1); c->audio.mute=(int)jnum(o,"mute",0); jstr(o,"device",c->audio.device,sizeof c->audio.device,""); c->audio.latency_ms=clampf((float)jnum(o,"latency_ms",c->audio.latency_ms),2,30); c->audio.buffer=(int)jnum(o,"buffer",c->audio.buffer);
    o=cJSON_GetObjectItemCaseSensitive(j,"input"); c->input.deadzone=clampf((float)jnum(o,"deadzone",c->input.deadzone),0.05f,0.9f); c->input.menu_pad=(int)jnum(o,"menu_pad",c->input.menu_pad); c->input.preset=(int)jnum(o,"preset",c->input.preset);
    cJSON *b=o?cJSON_GetObjectItemCaseSensitive(o,"bindings"):NULL; for(int i=0;i<p->naction;i++){ cJSON *a=b?cJSON_GetObjectItemCaseSensitive(b,p->actions[i].id):NULL; if(!a) continue; c->input.key[i][0]=(int)jnum(a,"key1",c->input.key[i][0]); c->input.key[i][1]=(int)jnum(a,"key2",c->input.key[i][1]); c->input.pad[i]=(int)jnum(a,"pad",c->input.pad[i]); }
    cJSON *g=cJSON_GetObjectItemCaseSensitive(j,"gadgets"),*e; int i=0; cJSON_ArrayForEach(e,g){ if(i>=FE_MAX_GADGETS) break; c->gadget[i].enabled=(int)jnum(e,"on",0); c->gadget[i].x=clampf((float)jnum(e,"x",c->gadget[i].x),0,0.98f); c->gadget[i].y=clampf((float)jnum(e,"y",c->gadget[i].y),0,0.98f); c->gadget[i].scale=clampf((float)jnum(e,"scale",1),0.6f,2.0f); i++; }
    cJSON_Delete(j); return 1; }
void fe_global_load(FeGlobal *g){ memset(g,0,sizeof *g); g->first_run=1; char p[700]; snprintf(p,sizeof p,"%s/frontend.json",fe_config_dir()); cJSON *j=read_json(p); if(!j) return; jstr(j,"browse_dir",g->browse_dir,sizeof g->browse_dir,""); jstr(j,"last_game",g->last_game,sizeof g->last_game,""); g->window_w=(int)jnum(j,"window_w",0); g->window_h=(int)jnum(j,"window_h",0); g->first_run=0; cJSON_Delete(j); }
void fe_global_save(const FeGlobal *g){ cJSON *j=cJSON_CreateObject(); cJSON_AddStringToObject(j,"browse_dir",g->browse_dir); cJSON_AddStringToObject(j,"last_game",g->last_game); cJSON_AddNumberToObject(j,"window_w",g->window_w); cJSON_AddNumberToObject(j,"window_h",g->window_h); char p[700]; snprintf(p,sizeof p,"%s/frontend.json",fe_config_dir()); write_json(p,j); cJSON_Delete(j); }

/* ---------------- rom validation: zip central directory or folder ---------------- */
static unsigned rd32(const unsigned char *p){ return p[0]|(p[1]<<8)|(p[2]<<16)|((unsigned)p[3]<<24); }
static int ieq(const char *a,const char *b){ for(;*a&&*b;a++,b++) if(tolower((unsigned char)*a)!=tolower((unsigned char)*b)) return 0; return *a==*b; }
int fe_rom_check(const FeProfile *p,const char *path,char *msg,size_t n){
    if(!path||!path[0]){ snprintf(msg,n,"no rom selected"); return 0; } struct stat st; if(stat(path,&st)){ snprintf(msg,n,"not found"); return 0; }
    if(p->nrom==0){ snprintf(msg,n,"ok (no file list in profile)"); return 1; }
    int missing=0; char first[64]="";
    if(S_ISDIR(st.st_mode)){ for(int i=0;i<p->nrom;i++){ char f[900]; snprintf(f,sizeof f,"%s/%s",path,p->rom[i].name); struct stat s2; if(stat(f,&s2)||(p->rom[i].size&&(unsigned)s2.st_size!=p->rom[i].size)){ if(!missing) snprintf(first,sizeof first,"%s",p->rom[i].name); missing++; } } }
    else { FILE *f=fopen(path,"rb"); if(!f){ snprintf(msg,n,"cannot open"); return 0; } fseek(f,0,SEEK_END); long sz=ftell(f); long want=sz<65600?sz:65600; fseek(f,sz-want,SEEK_SET); unsigned char *b=malloc(want); if(fread(b,1,want,f)!=(size_t)want){ fclose(f); free(b); snprintf(msg,n,"read error"); return 0; } fclose(f);
        long e=want-22; while(e>=0&&!(b[e]==0x50&&b[e+1]==0x4b&&b[e+2]==5&&b[e+3]==6)) e--; if(e<0){ free(b); snprintf(msg,n,"not a zip file"); return 0; }
        unsigned cdsz=rd32(b+e+12), cdoff=rd32(b+e+16); int cnt=b[e+10]|(b[e+11]<<8); free(b);
        f=fopen(path,"rb"); fseek(f,cdoff,SEEK_SET); unsigned char *cd=malloc(cdsz+1); if(fread(cd,1,cdsz,f)!=cdsz){ fclose(f); free(cd); snprintf(msg,n,"corrupt zip"); return 0; } fclose(f);
        char names[64][64]; unsigned sizes[64]; int ne=0; unsigned off=0; for(int i=0;i<cnt&&ne<64&&off+46<=cdsz;i++){ unsigned nl=cd[off+28]|(cd[off+29]<<8),xl=cd[off+30]|(cd[off+31]<<8),cl=cd[off+32]|(cd[off+33]<<8); snprintf(names[ne],64,"%.*s",nl>63?63:(int)nl,(char*)cd+off+46); sizes[ne]=rd32(cd+off+24); ne++; off+=46+nl+xl+cl; } free(cd);
        for(int i=0;i<p->nrom;i++){ int ok=0; for(int k=0;k<ne;k++) if(ieq(names[k],p->rom[i].name)&&(!p->rom[i].size||sizes[k]==p->rom[i].size)) ok=1; if(!ok){ if(!missing) snprintf(first,sizeof first,"%s",p->rom[i].name); missing++; } } }
    if(missing){ snprintf(msg,n,"%d file(s) missing or wrong size (e.g. %s)",missing,first); return 0; } snprintf(msg,n,"valid"); return 1; }
