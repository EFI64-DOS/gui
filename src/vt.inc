// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include <vterm.h>
enum { HISTORY=256, CLIP=WT_ROWS*(WT_COLS+1) };
typedef struct {
    VTerm *vt;
    VTermScreen *screen;
    OsCell history[HISTORY][WT_COLS];
    int head,lines,back,visible,anchor,end,drag,x0,y0;
    char input[4096];
    unsigned queued;
} Session;
static Session *sessions[MAX_WINDOWS];
static char copied[CLIP+1];

static OsCell convert(Session *s,VTermScreenCell c) {
    vterm_screen_convert_color_to_rgb(s->screen,&c.fg);
    vterm_screen_convert_color_to_rgb(s->screen,&c.bg);
    unsigned fg=c.fg.rgb.red*65536+c.fg.rgb.green*256+c.fg.rgb.blue;
    unsigned bg=c.bg.rgb.red*65536+c.bg.rgb.green*256+c.bg.rgb.blue;
    return (OsCell){c.attrs.reverse?bg:fg,c.attrs.reverse?fg:bg,c.chars[0]};
}

static int pushLine(int cols,const VTermScreenCell *line,void *data) {
    Session *s=data;
    for (int i=0;i<min(cols,WT_COLS);i++) s->history[s->head][i]=convert(s,line[i]);
    s->head=(s->head+1)%HISTORY;
    s->lines=min(HISTORY,s->lines+1);
    if (s->back) s->back=min(s->lines,s->back+1);
    return 1;
}
static int property(VTermProp prop,VTermValue *v,void *data) {
    Session *s=data;
    if (prop==VTERM_PROP_CURSORVISIBLE) s->visible=v->boolean;
    if (prop==VTERM_PROP_ALTSCREEN) s->back=0;
    return 1;
}
static int clearHistory(void *data) {
    Session *s=data;
    s->lines=s->head=s->back=0;
    return 1;
}
static void enqueueBytes(const char *bytes,size_t n,void *data) {
    Session *s=data;
    if (n<=sizeof s->input-s->queued) {
        memcpy(s->input+s->queued,bytes,n);
        s->queued+=n;
    }
}
static void pumpKeys(Window *w,Session *s) {
    unsigned sent=0;
    while (sent<s->queued) {
        char key[8]={0};
        int n=min(8,s->queued-sent);
        memcpy(key,s->input+sent,n);
        if (request(WT_INPUT,w->pid,key)!=1) break;
        sent+=n;
    }
    if (sent) memmove(s->input,s->input+sent,s->queued-=sent);
}
static Session *createSession(void) {
    static const VTermScreenCallbacks cb={.sb_pushline=pushLine,.sb_clear=clearHistory,.settermprop=property};
    Session *s=calloc(1,sizeof *s);
    if (!s) return NULL;
    s->vt=vterm_new(WT_ROWS,WT_COLS);
    if (!s->vt) { free(s); return NULL; }
    s->anchor=-1;
    s->visible=1;
    vterm_set_utf8(s->vt,1);
    s->screen=vterm_obtain_screen(s->vt);
    vterm_screen_enable_altscreen(s->screen,1);
    vterm_screen_set_callbacks(s->screen,&cb,s);
    vterm_output_set_callback(s->vt,enqueueBytes,s);
    vterm_state_set_bold_highbright(vterm_obtain_state(s->vt),1);
    vterm_screen_reset(s->screen,1);
    return s;
}
static void redraw(Window *w) {
    Session *s=sessions[w->id];
    OsTextScreen *t=screens+w->id;
    VTermPos cursor;
    vterm_state_get_cursorpos(vterm_obtain_state(s->vt),&cursor);
    t->x=cursor.col;
    t->y=cursor.row;
    t->cursor=s->visible && !s->back;
    for (int y=0;y<WT_ROWS;y++) {
        OsCell *line=t->cells+y*WT_COLS;
        if (y<s->back) memcpy(line,s->history[(s->head+HISTORY+y-s->back)%HISTORY],WT_COLS*sizeof *line);
        else for (int x=0;x<WT_COLS;x++) {
            VTermScreenCell c={0};
            vterm_screen_get_cell(s->screen,(VTermPos){y-s->back,x},&c);
            line[x]=convert(s,c);
        }
    }
    if (s->anchor>=0) for (int i=min(s->anchor,s->end);i<=max(s->anchor,s->end);i++) {
        t->cells[i].bg=0x000080;
        t->cells[i].fg=WHITE;
    }
    InvalidateRect(w->id,(Rect){4,28,w->bounds.w-8,w->bounds.h-32});
}

int TerminalShortcut(Window *w,int key,int ctrl,int shift) {
    Session *s=sessions[w->id];
    if (!s || !shift) return 0;
    if (key==KBD_PAGE_UP || key==KBD_PAGE_DOWN) {
        s->back=clamp(s->back+(key==KBD_PAGE_UP?1:-1)*(WT_ROWS-2),0,s->lines);
        s->anchor=-1;
        redraw(w);
    } else if (ctrl && key=='c') {
        if (s->anchor<0) return 1;
        int n=0,stop=max(s->anchor,s->end);
        for (int i=min(s->anchor,s->end);i<=stop;i++) {
            unsigned ch=screens[w->id].cells[i].ch;
            copied[n++]=ch>=32 && ch<=126?ch:' ';
            if ((i+1)%WT_COLS==0 || i==stop) {
                while (n && copied[n-1]==' ') n--;
                if (i<stop) copied[n++]='\n';
            }
        }
        copied[n]=0;
    } else if ((ctrl && key=='v') || key==KBD_INSERT) {
        if (s->queued+strlen(copied)+16>sizeof s->input) return 1;
        vterm_keyboard_start_paste(s->vt);
        enqueueBytes(copied,strlen(copied),s);
        vterm_keyboard_end_paste(s->vt);
        pumpKeys(w,s);
    } else return 0;
    return 1;
}
