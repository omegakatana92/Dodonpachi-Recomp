#pragma once
#include "../rt/rt.h"
/* ---- Cave CV0xx hardware for DoDonPachi (ddonpach) ---- */
extern u8 rom68k[0x100000];
extern u8 ram[0x10000], spriteram[0x10000], vram[3][0x8000], palram[0x10000];
extern u16 videoregs[0x40], layer_vregs[3][3];
extern u32 fb[320*240];                 /* XRGB8888 */
int  rom_load(const char *path);        /* directory or .zip; returns 0 on success */
void hw_reset(void);
void hw_vblank(void);                   /* latch sprites + raise irq */
void hw_render(void);
void audio_mix(s16 *out,int nframes);   /* stereo interleaved @44100 */
void eeprom_save(void);
void input_set(u16 in0,u16 in1);
extern int irq_vblank, irq_sound, irq_unknown;
