/* Retro Frontend - shared internal header */
#ifndef FE_H
#define FE_H
#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fe_adapter.h"

#ifdef _WIN32
#define strcasecmp _stricmp
#endif
#define FE_VERSION "1.0.0"
#define FE_MAX_ACTIONS 16
#define FE_MAX_GADGETS 16
#define FE_MAX_ROMFILES 24
#define FE_MAX_PROFILES 16
#define FE_SLOTS 8

typedef struct { uint8_t r,g,b,a; } FeColor;

/* ---------------- theme ---------------- */
typedef struct {
    char name[32], label[48];
    FeColor bg0, bg1, panel, accent, accent2, text, dim, good, bad;
    float scan_speed, glow;
    int pattern;           /* 0 grid, 1 stars, 2 diagonal bars */
} FeTheme;

/* ---------------- profile (static description of a game) ---------------- */
typedef struct {
    char name[64]; unsigned size;
} FeRomFile;
typedef struct { char id[16]; char label[24]; uint32_t button; int hidden; } FeAction;
typedef struct {
    char path[512];
    char game_id[64], title[96], subtitle[96], platform[32], theme[32], adapter[160];
    char year[16], publisher[64], about[512], art_bg[256], art_logo[256];
    struct { double aspect; int integer; int filter; int rotation; } display;   /* rotation: 0 auto, 1 upright, 2 native */
    struct { int save_states, rewind, gadgets, crt_shader, two_players; } features;   /* requested */
    int naction; FeAction actions[FE_MAX_ACTIONS];
    int nrom; FeRomFile rom[FE_MAX_ROMFILES]; int nzips; char zips[4][64];
} FeProfile;

/* ---------------- user configuration (persisted per game) ---------------- */
typedef struct {
    int fullscreen, vsync, aspect, integer, filter, orient;   /* aspect: 0 original, 1 4:3, 2 stretch, 3 widescreen */
    int crt; float scan, curve, mask, vign, phos, bright, gamma;
    int wall; char wall_path[512]; int border;
} FeDisplayCfg;
typedef struct { float master; int mute; char device[160]; float latency_ms; int buffer; } FeAudioCfg;
typedef struct { int key[FE_MAX_ACTIONS][2]; int pad[FE_MAX_ACTIONS]; float deadzone; int menu_pad; int preset; } FeInputCfg;
typedef struct { int enabled; float x, y, scale; } FeGadgetCfg;
typedef struct {
    FeDisplayCfg display; FeAudioCfg audio; FeInputCfg input; FeGadgetCfg gadget[FE_MAX_GADGETS];
    int gadgets_on; int autosave_min; int pause_on_focus_loss; char rom_path[512]; char theme[32];
} FeConfig;
typedef struct {
    char browse_dir[512]; char last_game[64]; int window_w, window_h; int first_run;
} FeGlobal;

/* ---------------- paths / json config (fe_cfg.c) ---------------- */
const char *fe_config_dir(void);
const char *fe_data_dir(void);
void fe_make_dirs(const char *path);
void fe_cfg_defaults(FeConfig *c, const FeProfile *p);
int  fe_cfg_load(FeConfig *c, const FeProfile *p);
int  fe_cfg_save(const FeConfig *c, const FeProfile *p);
void fe_global_load(FeGlobal *g);
void fe_global_save(const FeGlobal *g);
int  fe_profile_load(FeProfile *p, const char *path, char *err, size_t n);
int  fe_profiles_scan(FeProfile *out, int max);
int  fe_theme_load(FeTheme *t, const char *name);
int  fe_themes_list(char names[][32], int max);
const char *fe_asset_dir(void);
/* zip / folder inspection for rom validation */
int  fe_rom_check(const FeProfile *p, const char *path, char *msg, size_t n);   /* 1 = all required files present */

/* ---------------- text and drawing (fe_text.c) ---------------- */
enum { FE_FONT_BODY=0, FE_FONT_PIXEL=1 };
enum { FE_ALIGN_LEFT=0, FE_ALIGN_CENTER=1, FE_ALIGN_RIGHT=2 };
void fe_text_init(SDL_Renderer *r);
void fe_text_shutdown(void);
void fe_text(int face, int size, FeColor c, float x, float y, int align, const char *s);
float fe_text_width(int face, int size, const char *s);
void fe_textf(int face,int size,FeColor c,float x,float y,int align,const char *fmt,...);
void fe_rect(SDL_Renderer *r, float x,float y,float w,float h, FeColor c);
void fe_grad(SDL_Renderer *r, float x,float y,float w,float h, FeColor top, FeColor bottom, int horizontal);
void fe_panel(SDL_Renderer *r, float x,float y,float w,float h, float cut, FeColor c);
void fe_panel_grad(SDL_Renderer *r, float x,float y,float w,float h, float cut, FeColor a, FeColor b);
void fe_line(SDL_Renderer *r,float x0,float y0,float x1,float y1,FeColor c);
FeColor fe_mix(FeColor a, FeColor b, float t);
FeColor fe_alpha(FeColor a, float k);

/* ---------------- input (fe_input.c) ---------------- */
typedef enum { NAV_NONE=0, NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_OK, NAV_BACK, NAV_PGUP, NAV_PGDN, NAV_MENU, NAV_X, NAV_Y } FeNav;
#define FE_PAD_LT 100
#define FE_PAD_RT 101
void fe_input_init(void);
void fe_input_shutdown(void);
void fe_input_bind(const FeProfile *p, FeInputCfg *cfg);
void fe_input_apply_preset(const FeProfile *p, FeInputCfg *cfg, int preset);
int  fe_input_preset_count(void);
const char *fe_input_preset_name(int i);
void fe_input_event(const SDL_Event *e);             /* feed every SDL event */
void fe_input_frame(void);                            /* once per host frame */
void fe_input_game(FeInputState *out);                /* resolved game input (zero while UI owns input) */
int  fe_input_nav_pop(void);                          /* next pending navigation action */
void fe_input_set_ui_owner(int ui);
int  fe_input_pad_count(void);
const char *fe_input_pad_name(int i);
const char *fe_pad_button_name(int b);
const char *fe_key_name(int sc);
void fe_input_capture_start(void);                    /* wait for a key / pad button */
int  fe_input_capture_poll(int *is_pad, int *code);
int  fe_input_capture_active(void);   /* 1 when something was pressed */
uint32_t fe_input_held_ui(void);
int  fe_input_menu_pressed(void);                     /* menu shortcut pressed this frame (gamepad) */
extern FeInputCfg *fe_in_cfg;
extern const FeProfile *fe_in_prof;

/* ---------------- audio (fe_audio.c) ---------------- */
void fe_audio_init(const FeAudioCfg *cfg, int fake_device, double fake_jitter_ms);
void fe_audio_shutdown(void);
void fe_audio_reconfigure(const FeAudioCfg *cfg);
void fe_audio_push(const int16_t *s,int frames,int channels,int rate);
void fe_audio_pace(double frame_ms_fallback);
int  fe_audio_device_count(void);
const char *fe_audio_device_name(int i);
void fe_audio_flush(void);
double fe_audio_buffered_ms(void);
unsigned fe_audio_underruns(void);
unsigned fe_audio_callbacks(void);

/* ---------------- display (fe_display.c) ---------------- */
typedef struct FeDisplay FeDisplay;
FeDisplay *fe_display_create(SDL_Window *w, SDL_Renderer *r);
void fe_display_destroy(FeDisplay *d);
void fe_display_canvas(FeDisplay *d, int *vw, int *vh);
void fe_display_background(FeDisplay *d, const FeTheme *th, const FeDisplayCfg *cfg, double t);
void fe_display_game(FeDisplay *d, const FeFrame *fr, const FeDisplayCfg *cfg, const FeProfile *p, uint32_t caps, const FeTheme *th, float dim);
void fe_display_game_rect(FeDisplay *d, float *x,float *y,float *w,float *h);
void fe_display_invalidate(FeDisplay *d);
int  fe_display_screenshot(FeDisplay *d, const char *path);
SDL_Renderer *fe_display_renderer(FeDisplay *d);
SDL_Window *fe_display_window(FeDisplay *d);

/* ---------------- gadgets (fe_gadget.c) ---------------- */
enum { GAD_FPS=0, GAD_FRAMETIME, GAD_INPUT, GAD_PLAYTIME, GAD_BUILTIN_COUNT };
void fe_gadget_reset_session(void);
void fe_gadget_frame(double dt_ms, const FeInputState *in, int paused);
void fe_gadget_draw(SDL_Renderer *r, const FeConfig *cfg, const FeTheme *th, const FeAdapter *ad, int vw, int vh, int edit_index);
int  fe_gadget_count(const FeAdapter *ad);
const char *fe_gadget_label(const FeAdapter *ad, int i);
double fe_gadget_playtime_s(void);
void fe_gadget_defaults(FeGadgetCfg *g);

/* ---------------- replay save states (fe_state.c) ---------------- */
typedef struct {
    int used; uint32_t frames; int64_t stamp; double playtime_s; uint64_t hash; int persist_len; uint8_t persist[512];
    uint32_t ninput; uint32_t *inputs;         /* run-length encoded: frames, p1, p2 */
    uint32_t thumb[160*120]; int has_thumb;
} FeState;
void fe_state_session_begin(const FeAdapter *ad, const char *rom_path, const FeProfile *p, const FeGlobal *g);
void fe_state_record(const FeInputState *in);
uint32_t fe_state_frames(void);
int  fe_state_save(const char *game_id, int slot, const FeFrame *thumb_src, const FeAdapter *ad);
int  fe_state_load_meta(const char *game_id, int slot, int64_t *stamp, double *playtime, uint32_t *frames, uint32_t *thumb, int *has_thumb);
int  fe_state_load_begin(const char *game_id, int slot, const FeAdapter *ad, uint32_t *target_frames);
int  fe_state_replay_next(FeInputState *out);          /* 1 while the replay still supplies input */
int  fe_state_replaying(void);
uint64_t fe_state_expected_hash(void);
void fe_state_replay_end(void);
void fe_state_history_adopt(void);
#define FE_SLOT_AUTO 0
#define FE_SLOT_QUICK 1

/* ---------------- UI + app (fe_ui.c / fe_main.c) ---------------- */
typedef struct FeApp FeApp;
int  fe_main(int argc, char **argv, const FeAdapter *builtin);
extern FeApp *fe_app;

/* extra audio controls */
void fe_audio_set_paused(int paused);
#endif
