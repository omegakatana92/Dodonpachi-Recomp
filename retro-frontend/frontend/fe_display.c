/* Display manager: aspect/integer scaling, filtering, gamma/brightness, CRT effects, wallpaper, bezel, screenshots.
   Everything is drawn into a logical canvas (1280 x 720 or 1280 x 800). The game picture is never cropped or stretched by default. */
#include "fe.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../third_party/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../third_party/stb_image_write.h"

struct FeDisplay {
    SDL_Window *win; SDL_Renderer *ren; int vw,vh; int outw,outh;
    SDL_Texture *src,*rt,*acc,*prev,*ov_scan,*ov_mask,*ov_vign; int sw,sh,S;
    uint32_t *stage,*last; size_t stage_n; int last_w,last_h,last_rot;
    uint8_t lut[256]; float lut_b,lut_g; int lut_ok;
    float ov_scan_v,ov_mask_v; int ov_S;
    SDL_Texture *wall; char wall_path[512]; int wall_w,wall_h;
    float gx,gy,gw,gh;
};
FeDisplay *fe_display_create(SDL_Window *w,SDL_Renderer *r){ FeDisplay *d=calloc(1,sizeof *d); d->win=w; d->ren=r; d->lut_b=d->lut_g=-1; return d; }
SDL_Renderer *fe_display_renderer(FeDisplay *d){ return d->ren; }
SDL_Window *fe_display_window(FeDisplay *d){ return d->win; }
static void kill_tex(SDL_Texture **t){ if(*t){ SDL_DestroyTexture(*t); *t=NULL; } }
void fe_display_invalidate(FeDisplay *d){ kill_tex(&d->ov_scan); kill_tex(&d->ov_mask); kill_tex(&d->ov_vign); kill_tex(&d->rt); kill_tex(&d->acc); kill_tex(&d->prev); d->ov_scan_v=d->ov_mask_v=-1; }
void fe_display_destroy(FeDisplay *d){ if(!d) return; fe_display_invalidate(d); kill_tex(&d->src); kill_tex(&d->wall); free(d->stage); free(d->last); free(d); }

void fe_display_canvas(FeDisplay *d,int *vw,int *vh){
    SDL_GetRendererOutputSize(d->ren,&d->outw,&d->outh); double a=d->outh?(double)d->outw/d->outh:1.78; int h=a>=1.65?720:800;
    if(d->vw!=1280||d->vh!=h){ d->vw=1280; d->vh=h; SDL_RenderSetLogicalSize(d->ren,d->vw,d->vh); }
    *vw=d->vw; *vh=d->vh; }

/* ---------------- background / wallpaper ---------------- */
static void load_wall(FeDisplay *d,const char *path){
    if(!strcmp(d->wall_path,path)) return; snprintf(d->wall_path,sizeof d->wall_path,"%s",path); kill_tex(&d->wall); if(!path[0]) return;
    int w,h,n; unsigned char *px=stbi_load(path,&w,&h,&n,4); if(!px){ fprintf(stderr,"wallpaper: cannot load %s\n",path); return; }
    d->wall=SDL_CreateTexture(d->ren,SDL_PIXELFORMAT_ABGR8888,SDL_TEXTUREACCESS_STATIC,w,h); SDL_UpdateTexture(d->wall,NULL,px,w*4); SDL_SetTextureScaleMode(d->wall,SDL_ScaleModeLinear); d->wall_w=w; d->wall_h=h; stbi_image_free(px); }
void fe_display_background(FeDisplay *d,const FeTheme *th,const FeDisplayCfg *cfg,double t){
    SDL_Renderer *r=d->ren; SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE); SDL_SetRenderDrawColor(r,0,0,0,255); SDL_RenderClear(r);
    if(cfg&&cfg->wall==1&&cfg->wall_path[0]){ load_wall(d,cfg->wall_path); if(d->wall){ float sc=fmaxf((float)d->vw/d->wall_w,(float)d->vh/d->wall_h); float w=d->wall_w*sc,h=d->wall_h*sc; SDL_FRect dr={(d->vw-w)/2,(d->vh-h)/2,w,h}; SDL_RenderCopyF(r,d->wall,NULL,&dr); fe_rect(r,0,0,d->vw,d->vh,(FeColor){0,0,0,120}); return; } }
    fe_grad(r,0,0,d->vw,d->vh,th->bg0,th->bg1,0);
    FeColor line=fe_alpha(th->accent,0.10f);
    if(th->pattern==0){ /* perspective grid */
        float hz=d->vh*0.58f; float ph=(float)fmod(t*th->scan_speed*0.35,1.0);
        for(int i=0;i<12;i++){ float f=(i+ph)/12.0f; float y=hz+(d->vh-hz)*f*f; fe_line(r,0,y,d->vw,y,fe_alpha(th->accent,0.05f+0.12f*f)); }
        for(int i=-14;i<=14;i++){ float x0=d->vw/2.0f+i*34.0f, x1=d->vw/2.0f+i*190.0f; fe_line(r,x0,hz,x1,(float)d->vh,fe_alpha(th->accent,0.08f)); } }
    else if(th->pattern==1){ unsigned s=1234; for(int i=0;i<90;i++){ s=s*1103515245u+12345u; float x=(float)(s>>8&1023)/1023*d->vw; s=s*1103515245u+12345u; float y0=(float)(s>>8&1023)/1023*d->vh; float sp=20+(s&63); float y=(float)fmod(y0+t*sp,d->vh); fe_rect(r,x,y,2,2,fe_alpha(th->text,0.25f)); } }
    else { for(int i=-4;i<30;i++){ float x=i*90+(float)fmod(t*th->scan_speed*40,90); fe_panel(r,x,0,40,(float)d->vh,0,line); } }
    /* soft vignette + moving scan band */
    fe_grad(r,0,0,d->vw,d->vh*0.25f,(FeColor){0,0,0,110},(FeColor){0,0,0,0},0); fe_grad(r,0,d->vh*0.75f,d->vw,d->vh*0.25f,(FeColor){0,0,0,0},(FeColor){0,0,0,130},0);
    float by=(float)fmod(t*th->scan_speed*140,d->vh+200)-100; fe_grad(r,0,by,d->vw,100,(FeColor){255,255,255,0},fe_alpha(th->accent,0.05f),0); }

/* ---------------- overlays for CRT ---------------- */
static SDL_Texture *mk_tex(FeDisplay *d,int w,int h,uint32_t *px,SDL_BlendMode bm,int linear){ SDL_Texture *t=SDL_CreateTexture(d->ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STATIC,w,h); SDL_UpdateTexture(t,NULL,px,w*4); SDL_SetTextureBlendMode(t,bm); SDL_SetTextureScaleMode(t,linear?SDL_ScaleModeLinear:SDL_ScaleModeNearest); return t; }
static void build_overlays(FeDisplay *d,const FeDisplayCfg *c,int W,int H,int S){
    if(!d->ov_scan||d->ov_scan_v!=c->scan||d->ov_S!=S){ kill_tex(&d->ov_scan); uint32_t *px=malloc((size_t)W*H*4);
        for(int y=0;y<H;y++){ float p=(float)(y%S)+0.5f; float dd=fabsf(p-S/2.0f)/(S/2.0f); float a=c->scan*powf(dd,2.2f); uint32_t al=(uint32_t)(a*255); for(int x=0;x<W;x++) px[(size_t)y*W+x]=al<<24; }
        d->ov_scan=mk_tex(d,W,H,px,SDL_BLENDMODE_BLEND,0); free(px); d->ov_scan_v=c->scan; d->ov_S=S; }
    if(!d->ov_mask||d->ov_mask_v!=c->mask||d->ov_S!=S){ kill_tex(&d->ov_mask); uint32_t *px=malloc((size_t)W*H*4); float m=1.0f-c->mask*0.55f; uint8_t lo=(uint8_t)(m*255);
        for(int y=0;y<H;y++) for(int x=0;x<W;x++){ int k=x%3; px[(size_t)y*W+x]=0xff000000u|((k==0?255:lo)<<16)|((k==1?255:lo)<<8)|(k==2?255:lo); }
        d->ov_mask=mk_tex(d,W,H,px,SDL_BLENDMODE_MOD,0); free(px); d->ov_mask_v=c->mask; }
    if(!d->ov_vign){ int V=128; uint32_t *px=malloc(V*V*4); for(int y=0;y<V;y++) for(int x=0;x<V;x++){ float nx=(x+0.5f)/V*2-1,ny=(y+0.5f)/V*2-1; float r2=(nx*nx+ny*ny)/2; uint32_t a=(uint32_t)(255*powf(r2,1.6f)); if(a>255) a=255; px[y*V+x]=a<<24; } d->ov_vign=mk_tex(d,V,V,px,SDL_BLENDMODE_BLEND,1); free(px); } }

/* ---------------- gamma / brightness ---------------- */
static void build_lut(FeDisplay *d,float b,float g){ if(d->lut_ok&&d->lut_b==b&&d->lut_g==g) return; for(int i=0;i<256;i++){ float v=powf(i/255.0f,1.0f/g)*b; if(v>1) v=1; d->lut[i]=(uint8_t)(v*255+0.5f); } d->lut_b=b; d->lut_g=g; d->lut_ok=1; }

/* ---------------- geometry: rotation + curvature in one mesh ---------------- */
static void draw_mesh(FeDisplay *d,SDL_Texture *tex,float dx,float dy,float dw,float dh,int rot,float curve,uint8_t alpha){
    int N=curve>0.001f?24:1; int nv=(N+1)*(N+1); SDL_Vertex *v=malloc(sizeof(SDL_Vertex)*nv); int *idx=malloc(sizeof(int)*N*N*6); float k=curve*0.28f;
    for(int j=0;j<=N;j++) for(int i=0;i<=N;i++){ float u=(float)i/N, w=(float)j/N, x,y;
        switch(rot){ case 90: x=1-w; y=u; break; case 180: x=1-u; y=1-w; break; case 270: x=w; y=1-u; break; default: x=u; y=w; }
        float nx=x*2-1, ny=y*2-1; if(k>0){ float r2=(nx*nx+ny*ny)*0.5f; float s=1.0f/(1.0f+k*r2*2.0f); nx*=s; ny*=s; }
        v[j*(N+1)+i]=(SDL_Vertex){{dx+(nx*0.5f+0.5f)*dw,dy+(ny*0.5f+0.5f)*dh},{255,255,255,alpha},{u,w}}; }
    int n=0; for(int j=0;j<N;j++) for(int i=0;i<N;i++){ int a=j*(N+1)+i,b=a+1,c=a+(N+1),e=c+1; idx[n++]=a; idx[n++]=b; idx[n++]=e; idx[n++]=a; idx[n++]=e; idx[n++]=c; }
    SDL_RenderGeometry(d->ren,tex,v,nv,idx,n); free(v); free(idx); }

void fe_display_game_rect(FeDisplay *d,float *x,float *y,float *w,float *h){ *x=d->gx; *y=d->gy; *w=d->gw; *h=d->gh; }
void fe_display_game(FeDisplay *d,const FeFrame *fr,const FeDisplayCfg *cfg,const FeProfile *p,uint32_t caps,const FeTheme *th,float dim){
    SDL_Renderer *r=d->ren; int w=fr->width,h=fr->height;
    if(!d->src||d->sw!=w||d->sh!=h){ kill_tex(&d->src); fe_display_invalidate(d); d->src=SDL_CreateTexture(r,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,w,h); d->sw=w; d->sh=h; free(d->stage); d->stage=malloc((size_t)w*h*4); free(d->last); d->last=malloc((size_t)w*h*4); }
    /* keep an untouched copy for screenshots */
    for(int y=0;y<h;y++) memcpy(d->last+(size_t)y*w,(const uint8_t*)fr->pixels+(size_t)y*fr->pitch_bytes,w*4); d->last_w=w; d->last_h=h; d->last_rot=fr->rotation;
    const uint32_t *up=d->last; if(cfg->gamma!=1.0f||cfg->bright!=1.0f){ build_lut(d,cfg->bright,cfg->gamma); for(int i=0;i<w*h;i++){ uint32_t c=d->last[i]; d->stage[i]=0xff000000u|((uint32_t)d->lut[(c>>16)&255]<<16)|((uint32_t)d->lut[(c>>8)&255]<<8)|d->lut[c&255]; } up=d->stage; }
    SDL_UpdateTexture(d->src,NULL,up,w*4);
    /* ---- geometry decisions ---- */
    int pref=cfg->orient?cfg->orient:(p->display.rotation?p->display.rotation:1); int rot=(pref==1&&(caps&FE_CAP_ROTATE))?fr->rotation:0; if(pref==1&&!(caps&FE_CAP_ROTATE)) rot=fr->rotation;   /* rotate only changes how the picture is shown */
    int quarter=(fr->rotation==90||fr->rotation==270); double Aup=fr->aspect>0?fr->aspect:(double)w/h; if(quarter&&fr->aspect<=0) Aup=(double)h/w;
    double A=(rot==fr->rotation)?Aup:(quarter?1.0/Aup:Aup); if(rot==0&&!quarter) A=Aup;
    if(cfg->aspect==1){ A=(A>=1)?4.0/3.0:3.0/4.0; } else if(cfg->aspect==3&&(caps&FE_CAP_WIDESCREEN)&&A>=1) A=16.0/9.0;
    float cw=(float)d->vw,ch=(float)d->vh; float dw,dh; float ppl=d->vh?(float)d->outh/d->vh:1;   /* real pixels per logical unit */
    if(cfg->aspect==2){ dw=cw; dh=ch; }
    else if(cfg->integer){ float srch=(float)((rot==90||rot==270)?w:h); float k=floorf(fminf(cw*ppl/(srch*(float)A),ch*ppl/srch)); if(k<1) k=1; dh=srch*k/ppl; dw=dh*(float)A; if(dw>cw||dh>ch){ float s=fminf(cw/dw,ch/dh); dw*=s; dh*=s; } }
    else { dh=ch; dw=dh*(float)A; if(dw>cw){ dw=cw; dh=dw/(float)A; } }
    float dx=(cw-dw)/2, dy=(ch-dh)/2; d->gx=dx; d->gy=dy; d->gw=dw; d->gh=dh;
    /* bezel */
    if(cfg->border){ fe_rect(r,dx-10,dy-10,dw+20,dh+20,(FeColor){0,0,0,150}); fe_rect(r,dx-4,dy-4,dw+8,dh+8,fe_alpha(th->accent,0.55f)); fe_rect(r,dx-2,dy-2,dw+4,dh+4,(FeColor){0,0,0,255}); }
    else fe_rect(r,dx,dy,dw,dh,(FeColor){0,0,0,255});
    SDL_ScaleMode sm=cfg->filter?SDL_ScaleModeLinear:SDL_ScaleModeNearest;
    int crt=cfg->crt&&(cfg->scan>0||cfg->mask>0||cfg->vign>0||cfg->phos>0||cfg->curve>0);
    if(!crt){ SDL_SetTextureScaleMode(d->src,sm); SDL_SetTextureAlphaMod(d->src,255); draw_mesh(d,d->src,dx,dy,dw,dh,rot,0,255); }
    else {
        int S=4, RW=w*S, RH=h*S; if(!d->rt){ d->rt=SDL_CreateTexture(r,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,RW,RH); SDL_SetTextureScaleMode(d->rt,SDL_ScaleModeLinear); d->acc=SDL_CreateTexture(r,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,RW,RH); d->prev=SDL_CreateTexture(r,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,RW,RH); SDL_SetTextureScaleMode(d->acc,SDL_ScaleModeLinear); SDL_SetTextureScaleMode(d->prev,SDL_ScaleModeLinear); SDL_SetTextureBlendMode(d->rt,SDL_BLENDMODE_BLEND); SDL_SetTextureBlendMode(d->prev,SDL_BLENDMODE_BLEND); SDL_SetTextureBlendMode(d->acc,SDL_BLENDMODE_NONE);
            SDL_SetRenderTarget(r,d->prev); SDL_SetRenderDrawColor(r,0,0,0,255); SDL_RenderClear(r); SDL_SetRenderTarget(r,NULL); }
        build_overlays(d,cfg,RW,RH,S);
        SDL_Rect vp={0,0,0,0}; int ls_w,ls_h; SDL_RenderGetLogicalSize(r,&ls_w,&ls_h); SDL_RenderSetLogicalSize(r,0,0);   /* draw offscreen in pixel space */
        SDL_SetRenderTarget(r,d->rt); SDL_SetRenderDrawBlendMode(r,SDL_BLENDMODE_NONE); SDL_SetTextureScaleMode(d->src,cfg->filter?SDL_ScaleModeLinear:SDL_ScaleModeNearest); SDL_RenderCopy(r,d->src,NULL,NULL);
        if(cfg->scan>0) SDL_RenderCopy(r,d->ov_scan,NULL,NULL); if(cfg->mask>0) SDL_RenderCopy(r,d->ov_mask,NULL,NULL);
        if(cfg->vign>0){ SDL_SetTextureAlphaMod(d->ov_vign,(Uint8)(cfg->vign*255)); SDL_RenderCopy(r,d->ov_vign,NULL,NULL); }
        SDL_Texture *show=d->rt;
        if(cfg->phos>0){ SDL_SetRenderTarget(r,d->acc); SDL_SetTextureBlendMode(d->prev,SDL_BLENDMODE_NONE); SDL_RenderCopy(r,d->prev,NULL,NULL); SDL_SetTextureBlendMode(d->rt,SDL_BLENDMODE_BLEND); SDL_SetTextureAlphaMod(d->rt,(Uint8)((1.0f-cfg->phos)*255)); SDL_RenderCopy(r,d->rt,NULL,NULL); SDL_SetTextureAlphaMod(d->rt,255);
            SDL_SetRenderTarget(r,d->prev); SDL_SetTextureBlendMode(d->acc,SDL_BLENDMODE_NONE); SDL_RenderCopy(r,d->acc,NULL,NULL); show=d->acc; }
        SDL_SetRenderTarget(r,NULL); SDL_RenderSetLogicalSize(r,ls_w,ls_h); (void)vp;
        SDL_SetTextureScaleMode(show,SDL_ScaleModeLinear); SDL_SetTextureBlendMode(show,SDL_BLENDMODE_NONE); draw_mesh(d,show,dx,dy,dw,dh,rot,cfg->curve,255); }
    if(dim>0) fe_rect(r,dx,dy,dw,dh,(FeColor){0,0,0,(uint8_t)(dim*255)}); }

int fe_display_screenshot(FeDisplay *d,const char *path){
    if(!d->last) return 0; int w=d->last_w,h=d->last_h; int rot=d->last_rot; int ow=(rot==90||rot==270)?h:w, oh=(rot==90||rot==270)?w:h; uint8_t *o=malloc((size_t)ow*oh*4);
    for(int y=0;y<h;y++) for(int x=0;x<w;x++){ uint32_t c=d->last[(size_t)y*w+x]; int ox,oy; switch(rot){ case 90: ox=h-1-y; oy=x; break; case 180: ox=w-1-x; oy=h-1-y; break; case 270: ox=y; oy=w-1-x; break; default: ox=x; oy=y; }
        uint8_t *p=o+((size_t)oy*ow+ox)*4; p[0]=(c>>16)&255; p[1]=(c>>8)&255; p[2]=c&255; p[3]=255; }
    int ok=stbi_write_png(path,ow,oh,4,o,ow*4); free(o); return ok; }
