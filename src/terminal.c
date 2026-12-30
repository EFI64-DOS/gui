// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

// Snapshots contain character cells only. The compositor clips glyphs and
// runs of background color against the same damage as other applications.
static OsTextScreen screens[MAX_WINDOWS];
static OsWindowFrame frames[MAX_WINDOWS];

static int request(unsigned op,int pid,void *buffer) {
    return efi64dos_syscall(SYS_WINDOW_TTY,op,pid,(uintptr_t)buffer);
}

int StartTerminal(Window *w,char **args) {
    int ready[2];
    if (pipe(ready)<0) return -1;
    int pid=fork();
    if (!pid) {
        close(ready[0]);
        int tty=request(WT_ATTACH,0,NULL);
        if (write(ready[1],&tty,sizeof tty)!=sizeof tty || tty<0) _exit(126);
        close(ready[1]);
        execvp(args[0],args);
        fprintf(stderr,"Cannot run %s\n",args[0]);
        _exit(127);
    }
    close(ready[1]);
    int ok=pid>0 && read(ready[0],&w->tty,sizeof w->tty)==sizeof w->tty && w->tty>0;
    close(ready[0]);
    if (!ok) return -1;
    w->pid=pid;
    w->raster=0;
    memset(screens+w->id,0,sizeof *screens);
    memset(frames+w->id,0,sizeof *frames);
    snprintf(w->title,sizeof w->title,"Terminal %d - %.18s",w->tty,args[0]);
    return pid;
}

void EndTerminal(Window *w) {
    if (w->pid>0) request(WT_CLOSE,w->pid,NULL);
}

void PollTerminal(Window *w) {
    OsTextScreen *t=screens+w->id;
    OsWindowFrame *frame=frames+w->id;
    OsWindowLaunch launch;
    if (w->pid && request(WT_RECEIVE,w->pid,&launch)==1) {
        if (!strcmp(launch.program,"explorer")) Launch(FILES,*launch.path?launch.path:home);
        if (!strcmp(launch.program,"notes")) Launch(NOTES,launch.path);
        if (!strcmp(launch.program,"prefs")) Launch(PREFERENCES,NULL);
        if (!strcmp(launch.program,"taskmgr")) Launch(MONITOR,NULL);
    }
    if (w->pid && request(WT_FRAME,w->pid,frame)>0)
        TerminalFrame(w,frame);
    if (frame->owner) return;
    if (w->pid && request(WT_READ,w->pid,t)>0)
        InvalidateRect(w->id,(Rect){4,28,w->bounds.w-8,w->bounds.h-32});
}

// Treat all words as untrusted. Limit geometry before adding screen offsets
// and cap aggregate line work even for malformed clients.
// One shared strip for all clients. Fetch only damaged visible pixels.
static void drawPixels(Window *w,const OsWindowFrame *f) {
    static uint32_t strip[16384];
    Rect area={w->bounds.x+4,w->bounds.y+28,
               min(w->bounds.w-8,(int)f->width),min(w->bounds.h-32,(int)f->height)};
    for (int i=0;i<w->visible_rects.n;i++) {
        Rect r;
        if (!RectIntersect(w->visible_rects.r[i],area,&r)) continue;
        for (int y=r.y;y<r.y+r.h;) {
            int h=min(r.y+r.h-y,16384/r.w);
            OsPixelRegion part={(uintptr_t)strip,f->version,r.x-area.x,y-area.y,r.w,h};
            if (request(WT_REGION,w->pid,&part)) return;
            fb_blit(r.x,y,r.w,h,strip);
            y+=h;
        }
    }
}

void TerminalPointer(Window *w,int x,int y,unsigned buttons) {
    OsWindowEvent e={OS_POINTER,clamp(x,0,4095)|(clamp(y,0,4095)<<16),buttons};
    request(WT_SEND,w->pid,&e);
}

static void drawFrame(Window *w,const OsWindowFrame *frame) {
    if (w->raster) {
        if (w->bounds.w-8>(int)frame->width || w->bounds.h-32>(int)frame->height)
            GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},BLACK);
        drawPixels(w,frame);
        return;
    }
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},WHITE);
    unsigned budget=65536;
    for (unsigned i=0;i+6<=frame->count;) {
        const int *p=frame->words+i;
        i+=6;
        int x=4+clamp(p[2],-8192,8192),y=28+clamp(p[3],-8192,8192);
        unsigned color=p[1]&0xffffff;
        if (p[0]==OS_FILL) {
            GuiFillRect(w,(Rect){x,y,clamp(p[4],0,8192),clamp(p[5],0,8192)},color);
        } else if (p[0]==OS_TEXT) {
            if ((unsigned)p[4]>frame->count-i || p[4]>512) break;
            char text[513];
            for (int j=0;j<p[4];j++) text[j]=(char)frame->words[i++];
            text[p[4]]=0;
            GuiDrawText(w,x,y,text,color);
        } else if (p[0]==OS_LINE) {
            int dx=4+clamp(p[4],-8192,8192)-x,dy=28+clamp(p[5],-8192,8192)-y;
            int n=max(1,max(abs(dx),abs(dy)));
            if (budget<(unsigned)n) return;
            budget-=n;
            for (int j=0;j<=n;j++) GuiFillRect(w,(Rect){x+j*dx/n,y+j*dy/n,1,1},color);
        } else break;
    }
}

void Terminal(Window *w,enum Message msg,int a,int b) {
    if (w->owner && w->pid) {
        OsWindowEvent e={0,a,b};
        if (msg==WM_PAINT) drawFrame(w,frames+w->id);
        if (msg==WM_CLICK && !w->raster) e=(OsWindowEvent){OS_CLICK,a-4,b-28};
        if (msg==WM_KEY) e.type=OS_KEY;
        if (msg==WM_CLOSE) e.type=OS_WINDOW_CLOSE;
        if (msg==WM_SIZE) e=(OsWindowEvent){OS_RESIZE,a-8,b-32};
        if (e.type) request(WT_SEND,w->pid,&e);
        return;
    }
    if (msg==WM_KEY && b) {
        if (!w->pid) { CloseWindow(w->id); return; }
        char key[8]={0};
        static const char *const nav[]={"A","B","D","C","H","F","5~","6~","2~","3~"};
        if (a>0 && a<128) key[0]=a;
        else if (a>=KBD_UP && a<=KBD_DELETE) snprintf(key,sizeof key,"\033[%s",nav[a-KBD_UP]);
        else if (a>=KBD_F1 && a<=KBD_F4) snprintf(key,sizeof key,"\033O%c",'P'+a-KBD_F1);
        else if (a>=KBD_F5 && a<=KBD_F12) {
            static const int code[]={15,17,18,19,20,21,23,24};
            snprintf(key,sizeof key,"\033[%d~",code[a-KBD_F5]);
        }
        if (*key) request(WT_INPUT,w->pid,key);
        return;
    }
    if (msg!=WM_PAINT) return;
    OsTextScreen *t=screens+w->id;
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},BLACK);
    int x0=clamp((int)t->x+1-(w->bounds.w-8)/8,0,WT_COLS-1);
    int y0=clamp((int)t->y+1-(w->bounds.h-32)/16,0,WT_ROWS-1);
    for (int y=y0;y<WT_ROWS;y++) {
        OsCell *line=t->cells+y*WT_COLS;
        for (int i=x0;i<WT_COLS;) {
            char run[WT_COLS+1];
            int j=i,ink=0;
            while (j<WT_COLS && line[i].fg==line[j].fg && line[i].bg==line[j].bg) {
                unsigned c=line[j].ch;
                run[j-i]=c>=32 && c<=126 ? c : c ? '#' : ' ';
                ink|=run[j-i]!=' ';
                j++;
            }
            run[j-i]=0;
            int px=4+(i-x0)*8,py=28+(y-y0)*16;
            if (line[i].bg) GuiFillRect(w,(Rect){px,py,(j-i)*8,16},line[i].bg);
            if (ink) GuiDrawText(w,px,py,run,line[i].fg);
            i=j;
        }
    }
    if (t->cursor && w->pid)
        GuiFillRect(w,(Rect){4+(t->x-x0)*8,42+(t->y-y0)*16,8,2},WHITE);
}
