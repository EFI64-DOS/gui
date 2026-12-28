// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include <string.h>
typedef uint8_t UINT8;
#include "console_glyphs.h"

int RectIntersect(Rect a,Rect b,Rect *out) {
    int x=max(a.x,b.x),y=max(a.y,b.y);
    int right=min(a.x+a.w,b.x+b.w),bottom=min(a.y+a.h,b.y+b.h);
    *out=(Rect){x,y,right-x,bottom-y};
    return right>x && bottom>y;
}

int RectSubtract(Rect a,Rect cut,Rect out[4]) {
    Rect i;
    if (!RectIntersect(a,cut,&i)) { out[0]=a; return 1; }
    int n=0, x=i.x+i.w, y=i.y+i.h;
    if (i.y>a.y) out[n++]=(Rect){a.x,a.y,a.w,i.y-a.y};
    if (y<a.y+a.h) out[n++]=(Rect){a.x,y,a.w,a.y+a.h-y};
    if (i.x>a.x) out[n++]=(Rect){a.x,i.y,i.x-a.x,i.h};
    if (x<a.x+a.w) out[n++]=(Rect){x,i.y,a.x+a.w-x,i.h};
    return n;
}

void Occlude(RectList *list,Rect cut) {
    RectList next={0};
    for (int i=0;i<list->n;i++) {
        Rect pieces[4];
        int count=RectSubtract(list->r[i],cut,pieces);
        memcpy(next.r+next.n,pieces,count*sizeof(Rect));
        next.n+=count;
    }
    list->n=next.n;
    memcpy(list->r,next.r,next.n*sizeof(Rect));
}

// The manager intersects the visible region with damage and the client
// area before dispatching WM_PAINT. All applet coordinates are local.
static void draw(Window *w,Rect r,uint32_t color,const uint32_t *pixels) {
    r.x+=w->bounds.x;
    r.y+=w->bounds.y;
    for (int k=0;k<w->visible_rects.n;k++) {
        Rect i;
        if (!RectIntersect(w->visible_rects.r[k],r,&i)) continue;
        if (!pixels) fb_fill_rect(i.x,i.y,i.w,i.h,color);
        else for (int y=i.y;y<i.y+i.h;y++)
            fb_blit(i.x,y,i.w,1,pixels+(y-r.y)*r.w+(i.x-r.x));
    }
}
void GuiFillRect(Window *w,Rect r,uint32_t color) { draw(w,r,color,NULL); }
void GuiBlitRect(Window *w,Rect r,const uint32_t *pixels) { draw(w,r,0,pixels); }

void GuiDrawText(Window *w,int x,int y,const char *s,uint32_t color) {
    int width=8*(int)strlen(s);
    x+=w->bounds.x;
    y+=w->bounds.y;
    for (int k=0;k<w->visible_rects.n;k++) {
        Rect i;
        if (!RectIntersect(w->visible_rects.r[k],(Rect){x,y,width,16},&i)) continue;
        for (int row=i.y;row<i.y+i.h;row++)
            for (int col=i.x;col<i.x+i.w;col++) {
                unsigned ch=(unsigned char)s[(col-x)/8];
                if (ch<32 || ch>126) ch='?';
                if (font8x16_basic[ch-32][row-y] & (128>>((col-x)%8))) fb_pixel(col,row,color);
            }
    }
}

void Bevel(Window *w,Rect r,int raised) {
    int light=raised ? WHITE : SHADOW, dark=raised ? SHADOW : WHITE;
    GuiFillRect(w,r,FACE);
    GuiFillRect(w,(Rect){r.x,r.y,r.w,1},light);
    GuiFillRect(w,(Rect){r.x,r.y,1,r.h},light);
    GuiFillRect(w,(Rect){r.x,r.y+r.h-1,r.w,1},dark);
    GuiFillRect(w,(Rect){r.x+r.w-1,r.y,1,r.h},dark);
}
