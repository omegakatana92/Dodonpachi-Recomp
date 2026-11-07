/* Input manager: keyboard + SDL_GameController (Xbox / PlayStation / Steam Deck), hot-plug, bindings, presets,
   UI navigation with key repeat, press-through protection, press-to-bind capture. */
#include "fe.h"
FeInputCfg *fe_in_cfg; const FeProfile *fe_in_prof;
#define MAXPAD 4
static SDL_GameController *pads[MAXPAD]; static SDL_JoystickID padid[MAXPAD];
static int ui_owner=1; static uint32_t latch[2];
static int navq[64], nq_h, nq_t; static uint32_t pad_nav_held; static Uint32 nav_next[8];
static int capture_on, capture_got, capture_is_pad, capture_code; static int menu_flag;
static uint32_t ui_held;
enum { H_UP=1,H_DOWN=2,H_LEFT=4,H_RIGHT=8 };

static const char *presets[3]={"Standard (A shot, B bomb, X button 3)","Arcade (X shot, Y bomb, B button 3)","Triggers (RT shot, LT bomb, A button 3)"};
int fe_input_preset_count(void){ return 3; }
const char *fe_input_preset_name(int i){ return presets[i<0||i>2?0:i]; }
static void nav_push(int n){ int nx=(nq_t+1)&63; if(nx!=nq_h){ navq[nq_t]=n; nq_t=nx; } }
int fe_input_nav_pop(void){ if(nq_h==nq_t) return NAV_NONE; int n=navq[nq_h]; nq_h=(nq_h+1)&63; return n; }
void fe_input_set_ui_owner(int ui){
    if(ui_owner==ui) return; ui_owner=ui; nq_h=nq_t=0;
    if(!ui){ FeInputState raw; ui_owner=1; /* compute raw with ui_owner treated as 0 */ extern void fe_input_raw(FeInputState*); fe_input_raw(&raw); ui_owner=0; latch[0]=raw.buttons[0]; latch[1]=raw.buttons[1]; } }
int fe_input_menu_pressed(void){ int f=menu_flag; menu_flag=0; return f; }

void fe_input_bind(const FeProfile *p,FeInputCfg *cfg){ fe_in_prof=p; fe_in_cfg=cfg; }
static int scan_default(const char *id,int slot){
    static const struct{const char*id;int k1,k2;} t[]={{"up",SDL_SCANCODE_UP,SDL_SCANCODE_W},{"down",SDL_SCANCODE_DOWN,SDL_SCANCODE_S},{"left",SDL_SCANCODE_LEFT,SDL_SCANCODE_A},{"right",SDL_SCANCODE_RIGHT,SDL_SCANCODE_D},
      {"btn1",SDL_SCANCODE_Z,SDL_SCANCODE_J},{"btn2",SDL_SCANCODE_X,SDL_SCANCODE_K},{"btn3",SDL_SCANCODE_C,SDL_SCANCODE_L},{"btn4",SDL_SCANCODE_V,SDL_SCANCODE_I},{"btn5",SDL_SCANCODE_B,0},{"btn6",SDL_SCANCODE_N,0},{"btn7",SDL_SCANCODE_M,0},{"btn8",SDL_SCANCODE_COMMA,0},
      {"start",SDL_SCANCODE_RETURN,SDL_SCANCODE_1},{"coin",SDL_SCANCODE_5,SDL_SCANCODE_RSHIFT},{"service",SDL_SCANCODE_F2,0}};
    for(unsigned i=0;i<sizeof t/sizeof *t;i++) if(!strcmp(id,t[i].id)) return slot?t[i].k2:t[i].k1; return 0; }
void fe_input_apply_preset(const FeProfile *p,FeInputCfg *cfg,int pr){
    cfg->preset=pr; static const int std[8]={SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_B,SDL_CONTROLLER_BUTTON_X,SDL_CONTROLLER_BUTTON_Y,SDL_CONTROLLER_BUTTON_LEFTSHOULDER,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,FE_PAD_LT,FE_PAD_RT};
    static const int arc[8]={SDL_CONTROLLER_BUTTON_X,SDL_CONTROLLER_BUTTON_Y,SDL_CONTROLLER_BUTTON_B,SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_LEFTSHOULDER,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,FE_PAD_LT,FE_PAD_RT};
    static const int trg[8]={FE_PAD_RT,FE_PAD_LT,SDL_CONTROLLER_BUTTON_A,SDL_CONTROLLER_BUTTON_B,SDL_CONTROLLER_BUTTON_X,SDL_CONTROLLER_BUTTON_Y,SDL_CONTROLLER_BUTTON_LEFTSHOULDER,SDL_CONTROLLER_BUTTON_RIGHTSHOULDER};
    const int *m=pr==1?arc:pr==2?trg:std;
    for(int i=0;i<p->naction;i++){ const char *id=p->actions[i].id; cfg->key[i][0]=scan_default(id,0); cfg->key[i][1]=scan_default(id,1); cfg->pad[i]=-1;
        if(id[0]=='b'&&id[1]=='t'&&id[2]=='n'&&id[3]>='1'&&id[3]<='8') cfg->pad[i]=m[id[3]-'1']; else if(!strcmp(id,"start")) cfg->pad[i]=SDL_CONTROLLER_BUTTON_START; else if(!strcmp(id,"coin")) cfg->pad[i]=SDL_CONTROLLER_BUTTON_BACK; } }

void fe_input_init(void){ SDL_GameControllerEventState(SDL_ENABLE); for(int i=0;i<SDL_NumJoysticks();i++) if(SDL_IsGameController(i)){ SDL_Event e={0}; e.type=SDL_CONTROLLERDEVICEADDED; e.cdevice.which=i; fe_input_event(&e); } }
void fe_input_shutdown(void){ for(int i=0;i<MAXPAD;i++) if(pads[i]){ SDL_GameControllerClose(pads[i]); pads[i]=NULL; } }
int fe_input_pad_count(void){ int n=0; for(int i=0;i<MAXPAD;i++) if(pads[i]) n++; return n; }
const char *fe_input_pad_name(int k){ int n=0; for(int i=0;i<MAXPAD;i++) if(pads[i]){ if(n==k) return SDL_GameControllerName(pads[i]); n++; } return "none"; }
static SDL_GameController *pad_at(int k){ int n=0; for(int i=0;i<MAXPAD;i++) if(pads[i]){ if(n==k) return pads[i]; n++; } return NULL; }
const char *fe_pad_button_name(int b){
    static const char *n[]={"A","B","X","Y","Back","Guide","Start","L-Stick","R-Stick","LB","RB","D-Up","D-Down","D-Left","D-Right","Misc","Paddle1","Paddle2","Paddle3","Paddle4","Touchpad"};
    if(b==FE_PAD_LT) return "LT"; if(b==FE_PAD_RT) return "RT"; if(b<0) return "-"; if(b<(int)(sizeof n/sizeof *n)) return n[b]; return "?"; }
const char *fe_key_name(int sc){ if(!sc) return "-"; const char *n=SDL_GetScancodeName((SDL_Scancode)sc); return n&&n[0]?n:"?"; }

static int pad_btn(SDL_GameController *c,int b){
    if(!c||b<0) return 0; if(b==FE_PAD_LT) return SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_TRIGGERLEFT)>16000; if(b==FE_PAD_RT) return SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_TRIGGERRIGHT)>16000;
    return SDL_GameControllerGetButton(c,(SDL_GameControllerButton)b); }
static uint32_t pad_dirs(SDL_GameController *c,float dz){
    if(!c) return 0; uint32_t r=0; float ax=SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_LEFTX)/32767.0f, ay=SDL_GameControllerGetAxis(c,SDL_CONTROLLER_AXIS_LEFTY)/32767.0f;
    if(sqrtf(ax*ax+ay*ay)>dz){ if(ay<-dz*0.9f) r|=FE_BTN_UP; if(ay>dz*0.9f) r|=FE_BTN_DOWN; if(ax<-dz*0.9f) r|=FE_BTN_LEFT; if(ax>dz*0.9f) r|=FE_BTN_RIGHT; }
    if(SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_DPAD_UP)) r|=FE_BTN_UP; if(SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_DPAD_DOWN)) r|=FE_BTN_DOWN;
    if(SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_DPAD_LEFT)) r|=FE_BTN_LEFT; if(SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) r|=FE_BTN_RIGHT; return r; }

void fe_input_raw(FeInputState *out){
    out->buttons[0]=out->buttons[1]=0; if(!fe_in_cfg||!fe_in_prof) return; const Uint8 *ks=SDL_GetKeyboardState(NULL);
    for(int pl=0;pl<2;pl++){ SDL_GameController *c=pad_at(pl); uint32_t m=0; if(pl==0) m|=pad_dirs(c,fe_in_cfg->deadzone); else m|=pad_dirs(c,fe_in_cfg->deadzone);
        for(int i=0;i<fe_in_prof->naction;i++){ const FeAction *a=&fe_in_prof->actions[i]; int on=0;
            if(pl==0){ for(int s=0;s<2;s++){ int k=fe_in_cfg->key[i][s]; if(k&&ks[k]) on=1; } }
            if(!(a->button&(FE_BTN_UP|FE_BTN_DOWN|FE_BTN_LEFT|FE_BTN_RIGHT))&&pad_btn(c,fe_in_cfg->pad[i])) on=1;
            if(on) m|=a->button; }
        out->buttons[pl]=m; }
    /* P1 keyboard + pad share player 1; if only one pad is attached the second pad slot is empty */ }
void fe_input_game(FeInputState *out){
    FeInputState raw; fe_input_raw(&raw); if(ui_owner){ out->buttons[0]=out->buttons[1]=0; return; }
    for(int p=0;p<2;p++){ uint32_t held=raw.buttons[p]; latch[p]&=held; out->buttons[p]=held&~latch[p]; } }
uint32_t fe_input_held_ui(void){ return ui_held; }

static void repeat_nav(int idx,int nav,int down,Uint32 now){ if(!down){ nav_next[idx]=0; return; } if(!nav_next[idx]){ nav_push(nav); nav_next[idx]=now+380; } else if(now>=nav_next[idx]){ nav_push(nav); nav_next[idx]=now+85; } }
void fe_input_frame(void){
    Uint32 now=SDL_GetTicks(); int up=0,dn=0,lf=0,rt=0;
    for(int i=0;i<MAXPAD;i++) if(pads[i]){ SDL_GameController *c=pads[i]; uint32_t d=pad_dirs(c,0.55f); up|=!!(d&FE_BTN_UP); dn|=!!(d&FE_BTN_DOWN); lf|=!!(d&FE_BTN_LEFT); rt|=!!(d&FE_BTN_RIGHT); }
    repeat_nav(0,NAV_UP,up,now); repeat_nav(1,NAV_DOWN,dn,now); repeat_nav(2,NAV_LEFT,lf,now); repeat_nav(3,NAV_RIGHT,rt,now);
    /* shoulder buttons page through lists */
    uint32_t h=0; (void)h; ui_held=(up?1:0)|(dn?2:0)|(lf?4:0)|(rt?8:0); }

void fe_input_capture_start(void){ capture_on=1; capture_got=0; }
int fe_input_capture_poll(int *is_pad,int *code){ if(!capture_got) return 0; *is_pad=capture_is_pad; *code=capture_code; capture_got=0; capture_on=0; return 1; }

void fe_input_event(const SDL_Event *e){
    switch(e->type){
    case SDL_CONTROLLERDEVICEADDED: { int slot=-1; SDL_GameController *c=SDL_GameControllerOpen(e->cdevice.which); if(!c) break; SDL_JoystickID id=SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c));
        for(int i=0;i<MAXPAD;i++) if(pads[i]&&padid[i]==id){ SDL_GameControllerClose(c); return; }
        for(int i=0;i<MAXPAD;i++) if(!pads[i]){ slot=i; break; } if(slot<0){ SDL_GameControllerClose(c); break; } pads[slot]=c; padid[slot]=id; break; }
    case SDL_CONTROLLERDEVICEREMOVED: for(int i=0;i<MAXPAD;i++) if(pads[i]&&padid[i]==e->cdevice.which){ SDL_GameControllerClose(pads[i]); pads[i]=NULL; } break;
    case SDL_KEYDOWN: {
        int sc=e->key.keysym.scancode;
        if(capture_on){ if(!e->key.repeat){ if(sc==SDL_SCANCODE_ESCAPE){ capture_on=0; } else { capture_got=1; capture_is_pad=0; capture_code=sc; } } break; }
        if(sc==SDL_SCANCODE_ESCAPE&&!e->key.repeat){ nav_push(NAV_MENU); menu_flag=1; break; }
        switch(sc){ case SDL_SCANCODE_UP: nav_push(NAV_UP); break; case SDL_SCANCODE_DOWN: nav_push(NAV_DOWN); break; case SDL_SCANCODE_LEFT: nav_push(NAV_LEFT); break; case SDL_SCANCODE_RIGHT: nav_push(NAV_RIGHT); break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: nav_push(NAV_OK); break; case SDL_SCANCODE_BACKSPACE: nav_push(NAV_BACK); break;
            case SDL_SCANCODE_PAGEUP: nav_push(NAV_PGUP); break; case SDL_SCANCODE_PAGEDOWN: nav_push(NAV_PGDN); break; case SDL_SCANCODE_DELETE: nav_push(NAV_X); break; case SDL_SCANCODE_TAB: nav_push(NAV_Y); break; default: break; }
        break; }
    case SDL_CONTROLLERBUTTONDOWN: {
        int b=e->cbutton.button;
        if(capture_on){ capture_got=1; capture_is_pad=1; capture_code=b; break; }
        if(fe_in_cfg&&fe_in_cfg->menu_pad>=0&&b==fe_in_cfg->menu_pad){ nav_push(NAV_MENU); menu_flag=1; break; }
        if(b==SDL_CONTROLLER_BUTTON_GUIDE&&(!fe_in_cfg||fe_in_cfg->menu_pad<0)){ nav_push(NAV_MENU); menu_flag=1; break; }
        /* chord: Back + Start always opens the menu (Steam Deck friendly) */
        SDL_GameController *c=SDL_GameControllerFromInstanceID(e->cbutton.which);
        if(c&&((b==SDL_CONTROLLER_BUTTON_START&&SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_BACK))||(b==SDL_CONTROLLER_BUTTON_BACK&&SDL_GameControllerGetButton(c,SDL_CONTROLLER_BUTTON_START)))){ nav_push(NAV_MENU); menu_flag=1; break; }
        switch(b){ case SDL_CONTROLLER_BUTTON_A: nav_push(NAV_OK); break; case SDL_CONTROLLER_BUTTON_B: nav_push(NAV_BACK); break; case SDL_CONTROLLER_BUTTON_X: nav_push(NAV_X); break; case SDL_CONTROLLER_BUTTON_Y: nav_push(NAV_Y); break;
            case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: nav_push(NAV_PGUP); break; case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: nav_push(NAV_PGDN); break; default: break; }
        break; }
    case SDL_CONTROLLERAXISMOTION:
        if(capture_on&&e->caxis.value>24000&&(e->caxis.axis==SDL_CONTROLLER_AXIS_TRIGGERLEFT||e->caxis.axis==SDL_CONTROLLER_AXIS_TRIGGERRIGHT)){ capture_got=1; capture_is_pad=1; capture_code=e->caxis.axis==SDL_CONTROLLER_AXIS_TRIGGERLEFT?FE_PAD_LT:FE_PAD_RT; }
        break;
    default: break; } }
int fe_input_capture_active(void){ return capture_on; }
