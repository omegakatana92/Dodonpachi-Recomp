/* Retro Frontend - game adapter ABI (plain C, stable across compilers).
   A "game adapter" wraps one native recompilation runtime. The frontend never assumes anything else about the runtime. */
#ifndef FE_ADAPTER_H
#define FE_ADAPTER_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define FE_ADAPTER_API_VERSION 1

/* logical controller buttons (the frontend resolves keyboard / gamepad into these) */
enum {
    FE_BTN_UP=1u<<0, FE_BTN_DOWN=1u<<1, FE_BTN_LEFT=1u<<2, FE_BTN_RIGHT=1u<<3,
    FE_BTN_1=1u<<4, FE_BTN_2=1u<<5, FE_BTN_3=1u<<6, FE_BTN_4=1u<<7, FE_BTN_5=1u<<8, FE_BTN_6=1u<<9, FE_BTN_7=1u<<10, FE_BTN_8=1u<<11,
    FE_BTN_START=1u<<12, FE_BTN_COIN=1u<<13, FE_BTN_SERVICE=1u<<14
};
typedef struct { uint32_t buttons[2]; } FeInputState;      /* player 1, player 2 */

/* capabilities an adapter can truly provide; profile features are validated against these */
enum {
    FE_CAP_SAFE_PAUSE   = 1u<<0,   /* the frontend may stop calling back at frame_end (modal menu) */
    FE_CAP_RESTART      = 1u<<1,   /* start() may be called again after it returned */
    FE_CAP_NATIVE_SAVE  = 1u<<2,   /* the game itself persists data (eeprom/sram/memory card) */
    FE_CAP_REPLAY_STATE = 1u<<3,   /* fully deterministic: input log + persistent blob reproduces any state */
    FE_CAP_SNAPSHOT     = 1u<<4,   /* adapter implements snapshot_save/load itself */
    FE_CAP_REWIND       = 1u<<5,
    FE_CAP_VOLUME_SPLIT = 1u<<6,   /* separate music / sfx volumes can be applied */
    FE_CAP_ROTATE       = 1u<<7,   /* content may be shown rotated or unrotated */
    FE_CAP_WIDESCREEN   = 1u<<8,   /* the runtime can render a wider image safely */
    FE_CAP_TWO_PLAYERS  = 1u<<9
};

typedef struct {
    const uint32_t *pixels;        /* ARGB8888, row pitch = pitch_bytes */
    int width, height, pitch_bytes;
    int rotation;                  /* degrees (0/90/180/270) to rotate clockwise to show the content upright */
    double aspect;                 /* display aspect of the UPRIGHT picture (w/h), e.g. 0.75 for a 3:4 tate monitor */
    double fps;                    /* nominal frame rate */
} FeFrame;

enum { FE_CMD_CONTINUE=0, FE_CMD_STOP=1 };
enum { FE_RUN_EXIT=0, FE_RUN_ERROR=-1 };

typedef struct FeHost {
    uint32_t api_version; void *ctx;
    /* once per emulated frame at a safe point; returns FE_CMD_STOP when start() must unwind and return */
    int  (*frame_end)(void *ctx, const FeFrame *frame);
    /* fetch the (already resolved) controller state for the next frame; call exactly once per frame */
    void (*get_input)(void *ctx, FeInputState *out);
    /* push audio produced for the frame just completed (interleaved s16) */
    void (*audio_push)(void *ctx, const int16_t *samples, int frames, int channels, int rate);
    /* non-zero while the frontend is fast-forwarding (replay load): skip drawing, audio and pacing */
    int  (*fast_forward)(void *ctx);
    /* block until it is time to start the next frame (audio clock) */
    void (*pace)(void *ctx);
    void (*log)(void *ctx, int level, const char *msg);
} FeHost;

typedef struct FeAdapter {
    uint32_t api_version; const char *id; const char *name;
    uint32_t (*capabilities)(void);
    /* does `path` look like a usable ROM set for this adapter? (optional; profiles can also validate by file list) */
    int  (*probe_rom)(const char *path, char *err, size_t errlen);
    /* run the game; blocking; returns FE_RUN_* */
    int  (*start)(const FeHost *host, const char *rom_path);
    /* validated gadget values; kind: 0 integer, 1 text. Return 0 when the value is not currently valid. */
    int  (*gadget_count)(void);
    int  (*gadget_read)(int index, const char **id, const char **label, int64_t *value, int *kind);
    /* determinism support for replay states (optional) */
    uint64_t (*state_hash)(void);
    int  (*persistent_get)(const char *rom_path, uint8_t *buf, size_t cap);   /* NVRAM as it will be used by the next start(); returns size */
    void (*persistent_override)(const uint8_t *buf, size_t len);              /* use this NVRAM for the next start() (NULL = use storage) */
    void (*set_save_dir)(const char *dir);                                     /* writable folder for this game's native save data */
} FeAdapter;

/* shared-library adapters export this symbol */
typedef const FeAdapter *(*FeAdapterEntry)(void);
#define FE_ADAPTER_ENTRY_SYMBOL "fe_adapter_entry"
#ifdef __cplusplus
}
#endif
#endif
