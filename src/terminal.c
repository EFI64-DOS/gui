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

#include "vt.inc"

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
    sessions[w->id]=createSession();
    if (!sessions[w->id]) { request(WT_CLOSE,pid,NULL); return -1; }
    w->pid=pid;
    w->raster=0;
    memset(screens+w->id,0,sizeof *screens);
    memset(frames+w->id,0,sizeof *frames);
    snprintf(w->title,sizeof w->title,"Terminal %d - %.18s",w->tty,args[0]);
    return pid;
}

void EndTerminal(Window *w) {
    Session *s=sessions[w->id];
    if (s) { vterm_free(s->vt); free(s); sessions[w->id]=NULL; }
    if (w->pid>0) request(WT_CLOSE,w->pid,NULL);
}

void PollTerminal(Window *w) {
    Session *s=sessions[w->id];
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
    if (!s || !w->pid) return;
    pumpKeys(w,s);
    char bytes[WT_CHUNK];
    int changed=0;
    for (int i=0;i<8;i++) {
        int n=request(WT_DRAIN,w->pid,bytes);
        if (n<=0) break;
        // EDOS console LF starts a new line, including for non-PTY programs.
        int start=0;
        for (int j=0;j<n;j++) if (bytes[j]=='\n') {
            vterm_input_write(s->vt,bytes+start,j-start);
            vterm_input_write(s->vt,"\r\n",2);
            start=j+1;
        }
        if (start<n) vterm_input_write(s->vt,bytes+start,n-start);
        changed=1;
        if (n<WT_CHUNK) break;
    }
    if (changed) {
        vterm_screen_flush_damage(s->screen);
        if (!frame->owner) redraw(w);
    }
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
    if (!w->owner) {
        Session *s=sessions[w->id];
        if (!s) return;
        int pos=clamp(y/16+s->y0,0,WT_ROWS-1)*WT_COLS+clamp(x/8+s->x0,0,WT_COLS-1);
        if (buttons&1) {
            if (!s->drag) s->anchor=pos;
            s->end=pos;
            redraw(w);
        }
        s->drag=buttons&1;
        return;
    }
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
        // Modifier presses precede the desktop's copy and paste shortcuts.
        // Do not drop the selection or jump to the live line on those events.
        if (a==KBD_LCTRL || a==KBD_RCTRL || a==KBD_LSHIFT || a==KBD_RSHIFT) return;
        if (!w->pid) { CloseWindow(w->id); return; }
        Session *s=sessions[w->id];
        if (!s) return;
        if (s->back || s->anchor>=0) { s->anchor=-1; s->back=0; redraw(w); }
        static const VTermKey nav[]={VTERM_KEY_UP,VTERM_KEY_DOWN,VTERM_KEY_LEFT,VTERM_KEY_RIGHT,
            VTERM_KEY_HOME,VTERM_KEY_END,VTERM_KEY_PAGEUP,VTERM_KEY_PAGEDOWN,VTERM_KEY_INS,VTERM_KEY_DEL};
        if (a>0 && a<128) vterm_keyboard_unichar(s->vt,a,0);
        else if (a>=KBD_UP && a<=KBD_DELETE) vterm_keyboard_key(s->vt,nav[a-KBD_UP],0);
        else if (a>=KBD_F1 && a<=KBD_F12) vterm_keyboard_key(s->vt,VTERM_KEY_FUNCTION(a-KBD_F1+1),0);
        pumpKeys(w,s);
        return;
    }
    if (msg!=WM_PAINT) return;
    OsTextScreen *t=screens+w->id;
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},BLACK);
    int x0=clamp((int)t->x+1-(w->bounds.w-8)/8,0,WT_COLS-1);
    int y0=clamp((int)t->y+1-(w->bounds.h-32)/16,0,WT_ROWS-1);
    if (sessions[w->id]) { sessions[w->id]->x0=x0; sessions[w->id]->y0=y0; }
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
