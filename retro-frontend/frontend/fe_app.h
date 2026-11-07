#ifndef FE_APP_H
#define FE_APP_H
#include "fe.h"
enum { PC_NONE=0, PC_RESTART, PC_MENU, PC_QUIT, PC_LOAD };
typedef struct { char text[160]; double until; FeColor col; } FeToast;
struct FeApp {
    SDL_Window *win; SDL_Renderer *ren; FeDisplay *disp;
    FeProfile profiles[FE_MAX_PROFILES]; int nprof, cur;
    FeConfig cfg; FeGlobal glob; FeTheme theme;
    const FeAdapter *adapter; uint32_t caps;
    struct { int save_states, rewind, gadgets, crt, two_players, native_save, rotate, widescreen, volume_split; } feat;   /* effective = requested AND supported */
    char rom_status[200]; int rom_ok;
    /* session */
    int in_game; int pending; int pending_slot; int ffwd; uint32_t ffwd_target; uint64_t last_tick; double autosave_acc; int paused;
    FeFrame frame; uint32_t *frame_px; int frame_cap; FeToast toast;
    int fake_audio; double fake_jitter; int test_mode; const char *test_script; double now;
    unsigned shots;
    const FeAdapter *adapters[FE_MAX_PROFILES]; uint32_t fcount; int stop_after, exit_code;
    int selftest; uint32_t st_n, st_m; uint64_t st_hash_n, st_hash_nm; int st_phase;
    int bot_n; struct { int a,b,mask; } bot[64]; int focus_lost; int had_focus; uint64_t ffwd_t0; int ffwd_cancel; uint32_t open_at; int turbo; int nshot; struct { uint32_t at; char path[256]; } shotat[8];
};
extern FeApp *fe_app;
/* ui */
typedef enum { UI_NONE=0, UI_EXIT, UI_START, UI_CONTINUE, UI_LOAD, UI_BACK_TO_GAME, UI_RESTART, UI_TO_MENU, UI_QUIT, UI_SAVE } FeUiResult;
void fe_ui_init(FeApp *a);
int  fe_ui_main_menu(FeApp *a, int *slot);
int  fe_ui_overlay(FeApp *a, int *slot);
void fe_ui_toast(FeApp *a,const char *fmt,...);
void fe_ui_draw_toast(FeApp *a);
void fe_app_apply_display(FeApp *a);
void fe_app_select_game(FeApp *a,int idx);
void fe_app_check_rom(FeApp *a);
int  fe_app_autodetect_rom(FeApp *a);
void fe_app_save_cfg(FeApp *a);
#endif
