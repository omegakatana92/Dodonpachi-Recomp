#include "hw.h"
extern u8 *spr_gfx, *lay_gfx[3]; extern u32 lay_tiles[3];
u32 fb[320*240];
typedef struct { int x,y,w,h; u32 off; u32 base; int pri,flipx,flipy; } Spr;
static Spr spr[1024]; static int nspr;
static u32 pal[0x8000];
static u16 zbuf[320*240];

extern u64 vb_win_end, g_frame_end;
void video_reset(void){ nspr=0; memset(zbuf,0,sizeof zbuf); memset(pal,0,sizeof pal); memset(fb,0,sizeof fb); }
void hw_vblank(void){
    irq_vblank=1; vb_win_end=(g_frame_end-278016ull)+32000ull;   /* 2000 us at 16 MHz */
    /* latch sprites (get_sprite_info_donpachi) */
    const int gfx=(videoregs[0]&0x8000)!=0, gfy=(videoregs[1]&0x8000)!=0;
    const u8 *src=&spriteram[((videoregs[4]&3)%4)*0x4000]; u32 clk=0; const u32 maxclk=448*272*2;
    nspr=0;
    for(int i=0;i<1024;i++,src+=16){
        clk+=32; if(clk>maxclk) break;
        u16 attr=(src[0]<<8)|src[1], c=(src[2]<<8)|src[3], px=(src[4]<<8)|src[5], py=(src[6]<<8)|src[7], size=(src[8]<<8)|src[9];
        u32 code=c+((attr&3)<<16); int x=px&0x3ff, y=py&0x3ff;
        int w=((size>>8)&0x1f)*16, h=(size&0x1f)*16;
        if(x>0x1ff) x-=0x400; if(y>0x1ff) y-=0x400;
        if(!w||!h||x+w<=0||x>=320||y+h<=0||y>=240) continue;
        clk+=w*h; if(clk>maxclk) break;
        int flipx=(attr&8)!=0, flipy=(attr&4)!=0;
        if(gfx){ x=320-x-w; flipx=!flipx; } if(gfy){ y=240-y-h; flipy=!flipy; }
        Spr *s=&spr[nspr++]; s->x=x;s->y=y;s->w=w;s->h=h; s->off=(code<<8)&0xffffff; s->base=((attr&0x3f00)>>8)*256; s->pri=(attr&0x30)>>4; s->flipx=flipx; s->flipy=flipy;
    }
}

/* palette is converted when written (see pal_write) instead of once per frame */
void pal_write(u32 idx){ u16 w=(palram[idx*2]<<8)|palram[idx*2+1]; u32 g=(w>>10)&31, r=(w>>5)&31, bl=w&31; r=(r<<3)|(r>>2); g=(g<<3)|(g>>2); bl=(bl<<3)|(bl>>2); pal[idx&0x7fff]=(r<<16)|(g<<8)|bl; }
static void build_palette(void){}
static void draw_sprites(int pri,int zmode){
    for(int i=0;i<nspr;i++){ Spr *s=&spr[i]; if(s->pri!=pri) continue;
        int x1=s->x,x2=s->x+s->w,y1=s->y,y2=s->y+s->h;
        for(int y=y1;y<y2;y++){ if(y<0||y>=240) continue; int sy=s->flipy?(y2-1-y):(y-y1);
            const u8 *row=&spr_gfx[s->off+(u32)sy*s->w];
            for(int x=x1;x<x2;x++){ if(x<0||x>=320) continue; int sx=s->flipx?(x2-1-x):(x-x1); u8 p=row[sx]; if(!p) continue;
                if(zmode){ if(zbuf[y*320+x]>i+1) continue; zbuf[y*320+x]=i+1; }
                fb[y*320+x]=pal[(s->base+p)&0x7fff]; } } }
}

static inline u16 vw(int l,u32 byteoff){ const u8*p=&vram[l][byteoff&(l==2?0x3fff:0x7fff)]; return (p[0]<<8)|p[1]; }

static u16 lpen[3][320*240];      /* pen index per pixel, 0 = transparent */
static u8  lpri[3][320*240];      /* tile priority category 0..3 */
static u8  lpri_present[3];       /* bitmask of categories that occur in the layer */
static int l_on[3], l_pri2[3];

/* render one layer once: per scanline, per tile column (instead of per pixel) */
static void render_layer(int l){
    u16 v0=layer_vregs[l][0], v1=layer_vregs[l][1], v2=layer_vregs[l][2];
    l_on[l]=0; lpri_present[l]=0; if(v2&0x10) return;
    l_on[l]=1; l_pri2[l]=v2&3;
    int has_both=(l!=2); int t16=has_both && (v1&0x2000);
    int rowscroll=has_both && (v0&0x4000), rowselect=has_both && (v1&0x4000);
    int offs_x=0x13, offs_y=-0x12, offs_row=-1;
    offs_x -= (l==0)?(t16?1:9):(l==1)?(t16?2:10):(t16?3:11);
    int sx=(v0&0x1ff)-(int)videoregs[0]-offs_x, sy=(v1&0x1ff)-(int)videoregs[1]-offs_y;
    const u8 *gfx=lay_gfx[l]; u32 tmask=lay_tiles[l]-1;
    u16 *pen=lpen[l]; u8 *pri=lpri[l];
    for(int y=0;y<240;y++){
        int my=sy+y, mxs=sx;
        if(rowselect) my=vw(l,0x1000+((((sy+offs_row+y)&0x1ff)*2)+1)*2);
        if(rowscroll) mxs=sx+vw(l,0x1000+(((sy+offs_row+y)&0x1ff)*2)*2);
        my&=511; int ty=my>>3, py=my&7;
        u16 *prow=pen+y*320; u8 *qrow=pri+y*320;
        int x=0, mx=mxs&511;
        while(x<320){
            int tx=mx>>3, px=mx&7, idx=ty*64+tx; u32 code,color,tp;
            if(t16){ u32 t=(ty>>1)*32+(tx>>1); u32 tile=((u32)vw(l,t*4)<<16)|vw(l,t*4+2);
                color=(tile&0x3f000000)>>24; tp=(tile&0xc0000000)>>30; code=(tile&0xffff)*4; code^=idx&1; code^=((idx>>6)&1)*2; }
            else { u32 off=(l==2)?idx*4:0x4000+idx*4; u32 tile=((u32)vw(l,off)<<16)|vw(l,off+2);
                color=(tile&0x3f000000)>>24; tp=(tile&0xc0000000)>>30; code=tile&0x3ffff; }
            int n=8-px; if(n>320-x) n=320-x;
            const u8 *src=gfx+(code&tmask)*64+py*8+px; u32 base=0x4000+color*256;
            for(int i=0;i<n;i++){ u8 p=src[i]; prow[x+i]=p?(u16)((base+p)&0x7fff):0; qrow[x+i]=(u8)tp; }
            lpri_present[l]|=1<<tp;
            x+=n; mx=(mx+n)&511;
        }
    }
}
static void composite_layer(int l,int pri){
    if(!(lpri_present[l]&(1<<pri))) return;
    const u16 *pen=lpen[l]; const u8 *pr=lpri[l];
    for(int i=0;i<320*240;i++) if(pen[i] && pr[i]==pri) fb[i]=pal[pen[i]];
}

static int lmask=-1;
void hw_render(void){
    if(lmask==-1){ const char*e=getenv("DDP_LAYERS"); lmask=e?(int)strtol(e,0,16):0x1f; }
    u32 bg=pal[0x7f00]; for(int i=0;i<320*240;i++) fb[i]=bg;
    for(int l=0;l<3;l++){ if(lmask&(1<<l)) render_layer(l); else l_on[l]=0; }
    /* priority ordering of sprites decides zbuffer mode (as sprite_check) */
    int zmode=0,pc=0; for(int i=0;i<nspr;i++){ if(pc>spr[i].pri) zmode=1; else pc=spr[i].pri; }
    if(zmode) memset(zbuf,0,sizeof zbuf);
    for(int pri=0;pri<4;pri++){
        if(lmask&16) draw_sprites(pri,zmode);
        for(int p2=0;p2<4;p2++) for(int l=0;l<3;l++) if(l_on[l]&&l_pri2[l]==p2) composite_layer(l,pri);
    }
}
