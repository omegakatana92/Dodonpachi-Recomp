/* Text rendering (stb_truetype atlas, embedded OFL fonts) and arcade-style drawing primitives */
#include "fe.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb_truetype.h"
#include <stdarg.h>
extern const unsigned char fe_font_body[], fe_font_pixel[];
extern const unsigned int fe_font_body_len, fe_font_pixel_len;

typedef struct { int face,size; SDL_Texture *tex; stbtt_bakedchar cd[96]; int aw,ah; float lineh; } Atlas;
static SDL_Renderer *R; static Atlas atlas[32]; static int natlas;

void fe_text_init(SDL_Renderer *r){ R=r; }
void fe_text_shutdown(void){ for(int i=0;i<natlas;i++) if(atlas[i].tex) SDL_DestroyTexture(atlas[i].tex); natlas=0; }
static Atlas *get_atlas(int face,int size){
    for(int i=0;i<natlas;i++) if(atlas[i].face==face&&atlas[i].size==size) return &atlas[i];
    if(natlas>=32) return &atlas[0];
    Atlas *a=&atlas[natlas]; memset(a,0,sizeof *a); a->face=face; a->size=size;
    const unsigned char *ttf=face==FE_FONT_PIXEL?fe_font_pixel:fe_font_body;
    int dims[3]={256,512,1024}; unsigned char *bm=NULL; int ok=0;
    for(int k=0;k<3&&!ok;k++){ a->aw=a->ah=dims[k]; bm=calloc(a->aw*a->ah,1); if(stbtt_BakeFontBitmap(ttf,0,(float)size,bm,a->aw,a->ah,32,96,a->cd)>0) ok=1; else free(bm); }
    if(!ok) return &atlas[0];
    uint32_t *px=malloc(a->aw*a->ah*4); for(int i=0;i<a->aw*a->ah;i++) px[i]=((uint32_t)bm[i]<<24)|0x00ffffff;   /* ARGB: white, alpha = coverage */
    a->tex=SDL_CreateTexture(R,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,a->aw,a->ah);
    SDL_UpdateTexture(a->tex,NULL,px,a->aw*4); SDL_SetTextureBlendMode(a->tex,SDL_BLENDMODE_BLEND); SDL_SetTextureScaleMode(a->tex,SDL_ScaleModeLinear);
    free(px); free(bm); a->lineh=(float)size; natlas++; return a; }
float fe_text_width(int face,int size,const char *s){
    Atlas *a=get_atlas(face,size); float w=0; for(;*s;s++){ int c=(unsigned char)*s; if(c<32||c>=128) c='?'; w+=a->cd[c-32].xadvance; } return w; }
void fe_text(int face,int size,FeColor col,float x,float y,int align,const char *s){
    Atlas *a=get_atlas(face,size); if(!a->tex) return;
    float w=fe_text_width(face,size,s); if(align==FE_ALIGN_CENTER) x-=w/2; else if(align==FE_ALIGN_RIGHT) x-=w;
    float by=y+size*0.8f; SDL_SetTextureColorMod(a->tex,col.r,col.g,col.b); SDL_SetTextureAlphaMod(a->tex,col.a);
    for(;*s;s++){ int c=(unsigned char)*s; if(c<32||c>=128) c='?'; stbtt_aligned_quad q; stbtt_GetBakedQuad(a->cd,a->aw,a->ah,c-32,&x,&by,&q,1);
        SDL_Rect src={(int)(q.s0*a->aw+0.5f),(int)(q.t0*a->ah+0.5f),(int)((q.s1-q.s0)*a->aw+0.5f),(int)((q.t1-q.t0)*a->ah+0.5f)};
        SDL_FRect dst={q.x0,q.y0,q.x1-q.x0,q.y1-q.y0}; SDL_RenderCopyF(R,a->tex,&src,&dst); } }
void fe_textf(int face,int size,FeColor c,float x,float y,int align,const char *fmt,...){ char b[256]; va_list ap; va_start(ap,fmt); vsnprintf(b,sizeof b,fmt,ap); va_end(ap); fe_text(face,size,c,x,y,align,b); }

FeColor fe_mix(FeColor a,FeColor b,float t){ FeColor o={(uint8_t)(a.r+(b.r-a.r)*t),(uint8_t)(a.g+(b.g-a.g)*t),(uint8_t)(a.b+(b.b-a.b)*t),(uint8_t)(a.a+(b.a-a.a)*t)}; return o; }
FeColor fe_alpha(FeColor a,float k){ a.a=(uint8_t)(a.a*k); return a; }
static SDL_Color sc(FeColor c){ SDL_Color s={c.r,c.g,c.b,c.a}; return s; }
void fe_rect(SDL_Renderer *r,float x,float y,float w,float h,FeColor c){ SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND); SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a); SDL_FRect f={x,y,w,h}; SDL_RenderFillRectF(r,&f); }
void fe_line(SDL_Renderer *r,float x0,float y0,float x1,float y1,FeColor c){ SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND); SDL_SetRenderDrawColor(r,c.r,c.g,c.b,c.a); SDL_RenderDrawLineF(r,x0,y0,x1,y1); }
void fe_grad(SDL_Renderer *r,float x,float y,float w,float h,FeColor a,FeColor b,int horiz){
    SDL_Vertex v[4]; SDL_FPoint z={0,0};
    v[0]=(SDL_Vertex){{x,y},sc(a),z}; v[1]=(SDL_Vertex){{x+w,y},sc(horiz?b:a),z}; v[2]=(SDL_Vertex){{x+w,y+h},sc(b),z}; v[3]=(SDL_Vertex){{x,y+h},sc(horiz?a:b),z};
    int idx[6]={0,1,2,0,2,3}; SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND); SDL_RenderGeometry(r,NULL,v,4,idx,6); }
void fe_panel_grad(SDL_Renderer *r,float x,float y,float w,float h,float cut,FeColor a,FeColor b){
    /* angular arcade panel: top-left and bottom-right corners cut */
    SDL_FPoint z={0,0}; SDL_Vertex v[6]; float c=cut; if(c>h/2) c=h/2;
    v[0]=(SDL_Vertex){{x+c,y},sc(a),z}; v[1]=(SDL_Vertex){{x+w,y},sc(a),z}; v[2]=(SDL_Vertex){{x+w,y+h-c},sc(b),z};
    v[3]=(SDL_Vertex){{x+w-c,y+h},sc(b),z}; v[4]=(SDL_Vertex){{x,y+h},sc(b),z}; v[5]=(SDL_Vertex){{x,y+c},sc(a),z};
    int idx[12]={0,1,2, 0,2,3, 0,3,4, 0,4,5}; SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_BLEND); SDL_RenderGeometry(r,NULL,v,6,idx,12); }
void fe_panel(SDL_Renderer *r,float x,float y,float w,float h,float cut,FeColor c){ fe_panel_grad(r,x,y,w,h,cut,c,c); }
