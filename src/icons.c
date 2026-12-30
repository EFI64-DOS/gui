// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const uint32_t START_PALETTE[5] = {
    0x00000000, 0xFF002B59, 0xFF5CA8FF, 0xFFFFFFFF, 0xFFA8D4FF
};

static const uint8_t START_ICON_16X16[16][16] = {
    {0,0,0,0,0,1,1,1,1,1,1,0,0,0,0,0},
    {0,0,0,1,1,4,4,4,4,2,2,1,1,0,0,0},
    {0,0,1,4,2,2,2,2,2,2,2,2,2,1,0,0},
    {0,1,4,3,3,2,2,2,2,2,2,3,3,2,1,0},
    {0,1,2,3,3,3,2,2,2,2,3,3,3,2,1,0},
    {1,4,2,2,3,3,3,2,2,3,3,3,2,2,2,1},
    {1,2,2,2,2,3,3,3,3,3,3,2,2,2,2,1},
    {1,2,2,2,2,2,3,3,3,3,2,2,2,2,2,1},
    {1,2,2,2,2,2,3,3,3,3,2,2,2,2,2,1},
    {1,2,2,2,2,3,3,3,3,3,3,2,2,2,2,1},
    {1,2,2,2,3,3,3,2,2,3,3,3,2,2,2,1},
    {0,1,2,3,3,3,2,2,2,2,3,3,3,2,1,0},
    {0,1,2,3,3,2,2,2,2,2,2,3,3,2,1,0},
    {0,0,1,2,2,2,2,2,2,2,2,2,2,1,0,0},
    {0,0,0,1,1,2,2,2,2,2,2,1,1,0,0,0},
    {0,0,0,0,0,1,1,1,1,1,1,0,0,0,0,0}
};

// Indexed, shared 16x16 glyphs. Expand one scanline at a time.
static void builtIn(Window *w,int id,int x,int y,int scale) {
    static const char *const sprites[][16]={
        {"                ","                "," 000000         "," 033330         "," 0333330000000  "," 0333333333330  "," 03000000000000 "," 03044444444440 "," 00044444444440 "," 0044444444440  "," 0044444444440  "," 044444444440   "," 044444444440   "," 000000000000   ","                ","                "},
        {"   000000000    ","   0111111100   ","   01111111010  ","   011111110000 ","   015555511110 ","   011111111110 ","   015555555110 ","   011111111110 ","   015555555110 ","   011111111110 ","   015555511110 ","   011111111110 ","   011111111110 ","   011111111110 ","   000000000000 ","                "},
        {"                "," 00000000000000 "," 01111111111110 "," 01000000000020 "," 01000006000020 "," 01006006000020 "," 01006060600620 "," 01660600666020 "," 01000000000020 "," 01000000000020 "," 02222222222220 "," 00000000000000 ","      0220      ","    00000000    ","    02222220    ","    00000000    "}
    };
    static const uint32_t palette[]={0,BLACK,WHITE,SHADOW,0xd79413,0xffed80,0x5383bc,0x29ff63};
    static const int substitute[]={FILES,NOTES,MONITOR,FILES,FILES,FILES,NOTES,MONITOR,MONITOR,MONITOR};
    const uint32_t *colors=id==START ? START_PALETTE : palette;
    Rect hit, bounds={x+w->bounds.x,y+w->bounds.y,16*scale,16*scale};
    int k=0;
    while (k<w->visible_rects.n && !RectIntersect(w->visible_rects.r[k],bounds,&hit)) k++;
    if (k==w->visible_rects.n) return;
    uint32_t line[32];
    for (int j=0;j<16;j++) {
        uint8_t indices[16];
        const uint8_t *row=START_ICON_16X16[j];
        if (id!=START) {
            const char *s=sprites[substitute[id]][j];
            for (int i=0;i<16;i++) indices[i]=s[i]==' ' ? 0 : 1+s[i]-'0';
            row=indices;
        }
        for (int i=0;i<16;) {
            if (!row[i]) { i++; continue; }
            int start=i,n=0;
            while (i<16 && row[i]) {
                uint32_t rgb=colors[row[i++]] & 0xffffff;
                for (int k=0;k<scale;k++) line[n++]=rgb;
            }
            for (int k=0;k<scale;k++)
                GuiBlitRect(w,(Rect){x+start*scale,y+j*scale+k,n,1},line);
        }
    }
}

// One shared palette and one byte per pixel, independent of window count.
static struct {
    char magic[8];
    uint32_t colors[256];
    uint8_t pixels[ICON_COUNT][16*16+32*32];
} pack;
static int loaded;

void LoadIcons(void) {
    FILE *f=fopen("/usr/share/Chicago95.icn","rb");
    if (!f) return;
    loaded=fread(&pack,1,sizeof pack,f)==sizeof pack && !memcmp(pack.magic,"EDICONS1",8);
    fclose(f);
}

int FileIcon(const char *path,int directory) {
    const char *name=strrchr(path,'/');
    name=name ? name+1 : path;
    if (directory) {
        if (!strcasecmp(name,"Documents")) return DOCUMENTS;
        if (!strcasecmp(name,"Desktop")) return DESKTOP;
        if (!strcasecmp(name,".start")) return START;
        return FOLDER;
    }
    const char *dot=strrchr(name,'.');
    return dot && !strcasecmp(dot,".exe") ? PROGRAM : DOCUMENT;
}

void Icon(Window *w,int id,int x,int y,int scale) {
    if (id==PREFERENCES) {
        for (int i=0;i<3;i++) {
            int ty=y+(3+5*i)*scale, tx=x+(i==1?9:i==2?5:2)*scale;
            GuiFillRect(w,(Rect){x,ty,16*scale,2*scale},BLACK);
            GuiFillRect(w,(Rect){x,ty,15*scale,scale},WHITE);
            Bevel(w,(Rect){tx,ty-2*scale,5*scale,5*scale},1);
            GuiFillRect(w,(Rect){tx+scale,ty-scale,3*scale,3*scale},NAVY);
        }
        return;
    }
    if (id<0 || id>=ICON_COUNT || scale<1 || scale>2) return;
    if (id==START || !loaded) { builtIn(w,id,x,y,scale); return; }
    int size=16*scale;
    const uint8_t *data=pack.pixels[id]+(scale==2 ? 256 : 0);
    Rect bounds={w->bounds.x+x,w->bounds.y+y,size,size};
    for (int n=0;n<w->visible_rects.n;n++) {
        Rect area;
        if (!RectIntersect(bounds,w->visible_rects.r[n],&area)) continue;
        for (int row=area.y;row<area.y+area.h;row++) {
            const uint8_t *src=data+(row-bounds.y)*size+area.x-bounds.x;
            uint32_t line[32];
            for (int i=0;i<area.w;) {
                if (!src[i]) { i++; continue; }
                int begin=i;
                while (i<area.w && src[i]) {
                    line[i]=pack.colors[src[i]];
                    i++;
                }
                fb_blit(area.x+begin,row,i-begin,1,line+begin);
            }
        }
    }
}
