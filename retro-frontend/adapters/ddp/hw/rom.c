#include "hw.h"
#include <zlib.h>
#include <dirent.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#endif
u8 rom68k[0x100000];
u8 *spr_gfx;      /* 16 MB, 1 byte per pixel */
u8 *lay_gfx[3];   /* layers 0,1: 8x8 4bpp -> 1 byte/pixel; layer 2: 8x8 8bpp */
u32 lay_tiles[3];
u8 *ymz_rom; u32 ymz_size;
u8 eeprom_init[128];
static char nvpath[1024]; static char loaded_path[1100]; static int loaded_ok;
void ddp_set_nv_path(const char *p){ snprintf(nvpath,sizeof nvpath,"%s",p); }

typedef struct { char name[64]; u8 *data; u32 size; } File;
static File files[32]; static int nfiles;

static int load_zip(const char *path){
    FILE *f=fopen(path,"rb"); if(!f) return -1;
    fseek(f,0,SEEK_END); long sz=ftell(f); fseek(f,0,SEEK_SET);
    u8 *z=malloc(sz); if(fread(z,1,sz,f)!=(size_t)sz){fclose(f);return -1;} fclose(f);
    long e=sz-22; while(e>=0 && !(z[e]==0x50&&z[e+1]==0x4b&&z[e+2]==5&&z[e+3]==6)) e--;
    if(e<0) return -1;
    int n=z[e+10]|(z[e+11]<<8); u32 cd=z[e+16]|(z[e+17]<<8)|(z[e+18]<<16)|((u32)z[e+19]<<24);
    u8 *p=z+cd;
    for(int i=0;i<n&&nfiles<32;i++){
        u32 method=p[10]|(p[11]<<8), csz=p[20]|(p[21]<<8)|(p[22]<<16)|((u32)p[23]<<24), usz=p[24]|(p[25]<<8)|(p[26]<<16)|((u32)p[27]<<24);
        u32 nl=p[28]|(p[29]<<8), xl=p[30]|(p[31]<<8), cl=p[32]|(p[33]<<8), lo=p[42]|(p[43]<<8)|(p[44]<<16)|((u32)p[45]<<24);
        File *F=&files[nfiles]; memset(F,0,sizeof *F); memcpy(F->name,p+46,nl<63?nl:63);
        u8 *lh=z+lo; u32 dl=lh[26]|(lh[27]<<8), dx=lh[28]|(lh[29]<<8); u8 *d=lh+30+dl+dx;
        F->data=malloc(usz?usz:1); F->size=usz;
        if(method==0) memcpy(F->data,d,usz);
        else { z_stream s; memset(&s,0,sizeof s); inflateInit2(&s,-15); s.next_in=d; s.avail_in=csz; s.next_out=F->data; s.avail_out=usz; int r=inflate(&s,Z_FINISH); inflateEnd(&s); if(r!=Z_STREAM_END) return -2; }
        if(usz) nfiles++;
        p+=46+nl+xl+cl;
    }
    free(z); return 0;
}
static int load_dir(const char *path){
    DIR *d=opendir(path); if(!d) return -1; struct dirent *de;
    while((de=readdir(d))&&nfiles<32){ if(de->d_name[0]=='.') continue; char fp[1400]; snprintf(fp,sizeof fp,"%s/%s",path,de->d_name);
        FILE *f=fopen(fp,"rb"); if(!f) continue; fseek(f,0,SEEK_END); long sz=ftell(f); fseek(f,0,SEEK_SET);
        File *F=&files[nfiles]; memset(F,0,sizeof *F); strncpy(F->name,de->d_name,63); F->data=malloc(sz?sz:1); F->size=sz; if(fread(F->data,1,sz,f)==(size_t)sz) nfiles++; fclose(f); }
    closedir(d); return 0;
}
static File *find(const char *n,u32 size){ for(int i=0;i<nfiles;i++) if(!strcmp(files[i].name,n)){ if(size&&files[i].size!=size){fprintf(stderr,"rom: %s has size %u, expected %u\n",n,files[i].size,size);return NULL;} return &files[i]; } fprintf(stderr,"rom: missing %s\n",n); return NULL; }

int rom_load(const char *path){ nfiles=0;
    if(loaded_ok&&!strcmp(loaded_path,path)) return 0;
    int r=0; size_t L=strlen(path);
    if(L>4 && !strcasecmp(path+L-4,".zip")) r=load_zip(path); else r=load_dir(path);
    if(r){ fprintf(stderr,"cannot read romset '%s' (%d)\n",path,r); return 1; }
    File *b1=find("b1.u27",0x80000),*b2=find("b2.u26",0x80000);
    File *sp[4]={find("u50.bin",0x200000),find("u51.bin",0x200000),find("u52.bin",0x200000),find("u53.bin",0x200000)};
    File *l0=find("u60.bin",0x200000),*l1=find("u61.bin",0x200000),*l2=find("u62.bin",0x200000);
    File *y0=find("u6.bin",0x200000),*y1=find("u7.bin",0x200000),*ee=find("eeprom-ddonpach.bin",128);
    if(!b1||!b2||!sp[0]||!sp[1]||!sp[2]||!sp[3]||!l0||!l1||!l2||!y0||!y1||!ee) return 2;
    for(int i=0;i<0x80000;i++){ rom68k[2*i]=b1->data[i]; rom68k[2*i+1]=b2->data[i]; }
    /* sprites: ROM_LOAD16_WORD_SWAP, then 4bpp packed msb-first -> 1 byte per pixel */
    spr_gfx=malloc(0x1000000);
    for(int c=0;c<4;c++) for(u32 i=0;i<0x200000;i++){ u8 b=sp[c]->data[i^1]; u32 o=((u32)c*0x200000+i)*2; spr_gfx[o]=b>>4; spr_gfx[o+1]=b&15; }
    /* layers 0/1: 8x8, 4bpp packed, 32 bytes per tile (pixel x = nibble x, high first) */
    File *lf[2]={l0,l1};
    for(int l=0;l<2;l++){ lay_tiles[l]=0x200000/32; lay_gfx[l]=malloc(lay_tiles[l]*64);
        for(u32 t=0;t<lay_tiles[l];t++) for(int y=0;y<8;y++) for(int x=0;x<8;x+=2){ u8 b=lf[l]->data[t*32+y*4+x/2]; u8 *d=&lay_gfx[l][t*64+y*8+x]; d[0]=b>>4; d[1]=b&15; } }
    /* layer 2: 8x8, 8bpp, 64 bytes per tile; per 16-bit pair (b0,b1): px(even)=hi nibbles, px(odd)=lo nibbles */
    lay_tiles[2]=0x200000/64; lay_gfx[2]=malloc(lay_tiles[2]*64);
    for(u32 t=0;t<lay_tiles[2];t++) for(int y=0;y<8;y++) for(int k=0;k<4;k++){ u8 b0=l2->data[t*64+y*8+k*2], b1v=l2->data[t*64+y*8+k*2+1]; u8 *d=&lay_gfx[2][t*64+y*8+k*2];
        d[0]=((b1v>>4)<<4)|(b0>>4); d[1]=((b1v&15)<<4)|(b0&15); }
    ymz_size=0x400000; ymz_rom=malloc(ymz_size); memcpy(ymz_rom,y0->data,0x200000); memcpy(ymz_rom+0x200000,y1->data,0x200000);
    memcpy(eeprom_init,ee->data,128);
    if(!nvpath[0]) snprintf(nvpath,sizeof nvpath,"%s.nv",path);
    snprintf(loaded_path,sizeof loaded_path,"%s",path); loaded_ok=1; nfiles=0;
    return 0;
}
const char *nv_path(void){ return nvpath; }
