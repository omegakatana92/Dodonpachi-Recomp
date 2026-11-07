#include "hw.h"
u8 ram[0x10000], spriteram[0x10000], vram[3][0x8000], palram[0x10000];
u16 videoregs[0x40], layer_vregs[3][3];
int irq_vblank, irq_sound, irq_unknown;
static u16 in0=0xffff, in1=0xf7ff;
void input_set(u16 a,u16 b){ in0=a; in1=b; }
extern void ymz_write(int offs,u8 v); extern u8 ymz_read(int offs);
void eeprom_cs(int); void eeprom_clk(int); void eeprom_di(int); int eeprom_do(void);

static u32 miss_count;
static void unmapped(const char *k,u32 a){ if(miss_count++<16) fprintf(stderr,"bus: unmapped %s %06x\n",k,a); }

/* ---- big-endian byte accessors for plain memory ---- */
#define BE16(p) (((p)[0]<<8)|(p)[1])
void pal_write(u32 idx);
u64 vb_win_end;     /* CPU cycle at which the 2 ms vertical-blank window ends (set at each vblank) */
static u16 irq_cause(int offs){ /* offs in words, matches cave irq_cause_r */
    u16 r=3; if(irq_vblank) r^=1; if(irq_unknown) r^=2;
    if(offs==2) irq_vblank=0;
    if(offs==3) irq_unknown=0;
    /* bit 2 at offset 0: 1 while the beam is NOT in the 2000 us vblank window. The game's IRQ handler uses it to tell a
       sound-chip interrupt (bit set -> read YMZ280B status) from a vblank interrupt (bit clear). */
    if(offs==0){ r&=~4; r|=(g_cyc<vb_win_end)?0:4; }
    return r; }
int irq_line(void){ return irq_vblank||irq_sound||irq_unknown; }

/* vram window (layers 0,1: 0x8000 bytes; layer 2: 0x4000 bytes mirrored x4 over 0x10000) */
static u8 *vram_ptr(int l,u32 off){ return l==2 ? &vram[2][off&0x3fff] : &vram[l][off&0x7fff]; }

u32 bus_rd8(u32 a){
    a&=0xffffff;
    if(a<0x100000) return rom68k[a];
    if(a<0x110000) return ram[a&0xffff];
    if(a>=0x300000&&a<0x300004){ return (a&1)?ymz_read((a>>1)&1):0; }
    if(a>=0x400000&&a<0x410000) return spriteram[a&0xffff];
    if(a>=0x500000&&a<0x508000) return *vram_ptr(0,a&0x7fff);
    if(a>=0x600000&&a<0x608000) return *vram_ptr(1,a&0x7fff);
    if(a>=0x700000&&a<0x710000) return *vram_ptr(2,a&0x3fff);
    if(a>=0x800000&&a<0x800008){ u16 v=irq_cause((a>>1)&3); return (a&1)?(v&0xff):(v>>8); }
    if(a>=0x900000&&a<0x900006){ u16 v=layer_vregs[0][(a>>1)&3]; return (a&1)?v&0xff:v>>8; }
    if(a>=0xa00000&&a<0xa00006){ u16 v=layer_vregs[1][(a>>1)&3]; return (a&1)?v&0xff:v>>8; }
    if(a>=0xb00000&&a<0xb00006){ u16 v=layer_vregs[2][(a>>1)&3]; return (a&1)?v&0xff:v>>8; }
    if(a>=0xc00000&&a<0xc10000) return palram[a&0xffff];
    if(a>=0xd00000&&a<0xd00004){ u16 v=(a&2)?(in1&~0x800)|(eeprom_do()?0x800:0):in0; return (a&1)?v&0xff:v>>8; }
    unmapped("read8",a); return 0;
}
u32 bus_rd16(u32 a){
    a&=0xffffff;
    if(a<0x100000) return BE16(&rom68k[a&~1u]);
    if(a>=0x100000&&a<0x110000) return BE16(&ram[a&0xfffe]);
    if(a>=0x400000&&a<0x410000) return BE16(&spriteram[a&0xfffe]);
    if(a>=0x800000&&a<0x800008) return irq_cause((a>>1)&3);
    if(a>=0xc00000&&a<0xc10000) return BE16(&palram[a&0xfffe]);
    return (bus_rd8(a&~1u)<<8)|bus_rd8(a|1);
}
u32 bus_rd32(u32 a){ return (bus_rd16(a)<<16)|bus_rd16(a+2); }

static void vregs_wr(int l,u32 off,u8 v,int hi){ u16 *r=&layer_vregs[l][(off>>1)%3]; if(((off>>1)&7)>=3) return; if(hi) *r=(*r&0xff)|(v<<8); else *r=(*r&0xff00)|v; }
void (*bus_wr_hook)(u32 a,int sz,u32 v);
extern u32 g_lastfn; extern u32 g_poll;
static void watch(u32 a,u32 v,int sz){ if((a&0xfffffe)==0x10129c||(sz==4&&(a&0xfffffe)==0x10129a)||(sz==2&&0)) { static int n; if(v&&n++<30) fprintf(stderr,"WATCH write%d %06x=%x in f_%06x poll@%06x a0=%08x a1=%08x d0=%08x d1=%08x\n",sz,a,v,g_lastfn,g_poll,A[0],A[1],D[0],D[1]); } }
void bus_wr8(u32 a,u32 v){
    a&=0xffffff; v&=0xff; if(bus_wr_hook) bus_wr_hook(a,1,v);
    if(a>=0x100000&&a<0x110000){ ram[a&0xffff]=v; return; }
    if(a>=0x300000&&a<0x300004){ if(a&1) ymz_write((a>>1)&1,v); return; }
    if(a>=0x400000&&a<0x410000){ spriteram[a&0xffff]=v; return; }
    if(a>=0x500000&&a<0x508000){ *vram_ptr(0,a&0x7fff)=v; return; }
    if(a>=0x600000&&a<0x608000){ *vram_ptr(1,a&0x7fff)=v; return; }
    if(a>=0x700000&&a<0x710000){ *vram_ptr(2,a&0x3fff)=v; return; }
    if(a>=0x800000&&a<0x800080){ u16 *r=&videoregs[(a>>1)&0x3f]; if(a&1) *r=(*r&0xff00)|v; else *r=(*r&0xff)|(v<<8); return; }
    if(a>=0x900000&&a<0x900006){ vregs_wr(0,a&7,v,!(a&1)); return; }
    if(a>=0xa00000&&a<0xa00006){ vregs_wr(1,a&7,v,!(a&1)); return; }
    if(a>=0xb00000&&a<0xb00006){ vregs_wr(2,a&7,v,!(a&1)); return; }
    if(a>=0xc00000&&a<0xc10000){ palram[a&0xffff]=v; pal_write((a&0xffff)>>1); return; }
    if(a==0xe00000){ extern void eeprom_w(u8); eeprom_w(v); return; }
    if(a<0x100000) return;
    unmapped("write8",a);
}
void bus_wr16(u32 a,u32 v){
    a&=0xffffff; v&=0xffff; if(bus_wr_hook) bus_wr_hook(a,2,v);
    if(a==0xe00000){ extern void eeprom_w(u8); eeprom_w(v>>8); return; }
    if(a>=0x300000&&a<0x300004){ if(!(a&1)){ /* 16-bit write, lane umask 0x00ff -> low byte */ if(a&2) ymz_write(1,v&0xff); else ymz_write(0,v&0xff);} return; }
    if(a>=0x800000&&a<0x800080){ videoregs[(a>>1)&0x3f]=v; return; }
    if(a>=0x100000&&a<0x110000){ u8*p=&ram[a&0xfffe]; p[0]=v>>8; p[1]=v; return; }
    if(a>=0x400000&&a<0x410000){ u8*p=&spriteram[a&0xfffe]; p[0]=v>>8; p[1]=v; return; }
    if(a>=0xc00000&&a<0xc10000){ u8*p=&palram[a&0xfffe]; p[0]=v>>8; p[1]=v; pal_write((a&0xfffe)>>1); return; }
    { void (*h)(u32,int,u32)=bus_wr_hook; bus_wr_hook=0; bus_wr8(a&~1u,v>>8); bus_wr8(a|1,v&0xff); bus_wr_hook=h; }
}
void bus_wr32(u32 a,u32 v){ bus_wr16(a,v>>16); bus_wr16(a+2,v&0xffff); }

/* ================= 93C46 EEPROM (64 x 16 bit) ================= */
extern u8 eeprom_init[128];
static u16 ee_mem[64]; static int ee_cs, ee_clk, ee_di, ee_do=1, ee_state, ee_bits, ee_wen; static u32 ee_sh; static int ee_op, ee_addr, ee_outbits; static u16 ee_out;
extern const char *nv_path(void);
static uint8_t nv_ovr[128]; static int nv_have;
void ddp_nv_override(const uint8_t *b,int n){ if(b&&n>=128){ memcpy(nv_ovr,b,128); nv_have=1; } else nv_have=0; }
int ddp_nv_snapshot(uint8_t *out){ for(int i=0;i<64;i++){ out[i*2]=ee_mem[i]>>8; out[i*2+1]=ee_mem[i]&0xff; } return 128; }
void eeprom_init_load(void){
    for(int i=0;i<64;i++) ee_mem[i]=(eeprom_init[i*2]<<8)|eeprom_init[i*2+1];
    if(nv_have){ for(int i=0;i<64;i++) ee_mem[i]=(nv_ovr[i*2]<<8)|nv_ovr[i*2+1]; }
    else { FILE *f=fopen(nv_path(),"rb"); if(f){ u8 b[128]; if(fread(b,1,128,f)==128) for(int i=0;i<64;i++) ee_mem[i]=(b[i*2]<<8)|b[i*2+1]; fclose(f);} }
    ee_cs=ee_clk=ee_di=0; ee_do=1; ee_state=ee_bits=0; ee_sh=0; ee_wen=0; }
void bus_reset(void){
    memset(ram,0,sizeof ram); memset(spriteram,0,sizeof spriteram); memset(vram,0,sizeof vram); memset(palram,0,sizeof palram); memset(videoregs,0,sizeof videoregs); memset(layer_vregs,0,sizeof layer_vregs);
    irq_vblank=irq_sound=irq_unknown=0; vb_win_end=0; in0=0xffff; in1=0xf7ff; miss_count=0; }
void eeprom_save(void){ FILE *f=fopen(nv_path(),"wb"); if(!f) return; for(int i=0;i<64;i++){ fputc(ee_mem[i]>>8,f); fputc(ee_mem[i]&0xff,f);} fclose(f); }
int eeprom_do(void){ return ee_do; }
static void ee_reset(void){ ee_state=0; ee_bits=0; ee_sh=0; ee_do=1; }
static void ee_clock_rise(void){
    if(!ee_cs) return;
    if(ee_state==0){ if(ee_di){ ee_state=1; ee_bits=0; ee_sh=0; } return; }          /* wait start bit */
    if(ee_state==1){ ee_sh=(ee_sh<<1)|ee_di; if(++ee_bits==8){                    /* 2 op bits + 6 address bits */
            ee_op=(ee_sh>>6)&3; ee_addr=ee_sh&0x3f;
            if(ee_op==2){ ee_out=ee_mem[ee_addr]; ee_outbits=0; ee_do=0; ee_state=3; }   /* READ: dummy 0 then data */
            else if(ee_op==1){ ee_state=2; ee_bits=0; ee_sh=0; }                          /* WRITE: 16 data bits follow */
            else if(ee_op==3){ if(ee_wen) ee_mem[ee_addr]=0xffff; ee_do=1; ee_state=0; }  /* ERASE */
            else { int sub=(ee_addr>>4)&3; if(sub==3) ee_wen=1; else if(sub==0) ee_wen=0; else if(sub==2&&ee_wen) for(int i=0;i<64;i++) ee_mem[i]=0xffff; else if(sub==1) ee_state=2, ee_bits=0, ee_sh=0, ee_op=4; ee_do=1; if(ee_state!=2) ee_state=0; } }
        return; }
    if(ee_state==2){ ee_sh=(ee_sh<<1)|ee_di; if(++ee_bits==16){ if(ee_wen){ if(ee_op==4) for(int i=0;i<64;i++) ee_mem[i]=ee_sh&0xffff; else ee_mem[ee_addr]=ee_sh&0xffff; eeprom_save(); } ee_do=1; ee_state=0; } return; }
    if(ee_state==3){ ee_do=(ee_out>>15)&1; ee_out<<=1; if(++ee_outbits==16){ ee_state=4; } return; }
    if(ee_state==4){ ee_do=1; ee_state=0; }
}
void eeprom_w(u8 d){
    int cs=(d>>1)&1, clk=(d>>2)&1, di=(d>>3)&1;
    ee_di=di;
    if(cs!=ee_cs){ ee_cs=cs; if(!cs) ee_reset(); }
    if(clk&&!ee_clk) { ee_clk=1; ee_clock_rise(); } else ee_clk=clk;
}
