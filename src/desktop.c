// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "client.h"
#include "preferences.h"
#include "gui_cursors.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>

enum { BAR=32, MAX_DAMAGE=64 };
static Window windows[MAX_WINDOWS], desktop;
static Window *order[MAX_WINDOWS], *capture;
static int count, registered, resizing, anchorX, anchorY, running=1;
static Rect screen, damage[MAX_DAMAGE];
static int pending, mx, my, buttons;
static Appearance appearance;
static char clockText[10],notice[80];
static int noticeTicks;
static int inputFd,outputFd;

static struct { int send,receive; } channel[MAX_WINDOWS];
static int launchArgs(char **args);
static void disconnect(Window *w);
static void remote(Window *w,enum Message msg,int a,int b);
static int deliver(Window *w,int msg,int a,int b,const char *path);
static int findKind(int kind) {
    for (int i=0;i<registered;i++) if (windows[i].open && windows[i].kind==kind) return i;
    return -1;
}
static void report(const char *message);
void FileStatus(const char *message) { if (FolderMode()) FolderStatus(message); else report(message); }
static Window *focus(void) { return count ? order[count-1] : NULL; }
static Rect title(Window *w) { return (Rect){3,3,w->bounds.w-6,22}; }
static Rect closeBox(Window *w) { return (Rect){w->bounds.w-24,6,17,16}; }
static Rect task(int id) {
    int n=0,position=0;
    for (int i=0;i<registered;i++) if (windows[i].open) {
        n++;
        if (i<id) position++;
    }
    int width=min(160,(screen.w-162)/max(n,1));
    return (Rect){78+width*position,screen.h-27,width-3,23};
}
static void dirty(Rect r) {
    if (!RectIntersect(screen,r,&r)) return;
    for (int i=0;i<pending;) {
        Rect common;
        if (RectIntersect(r,damage[i],&common)) {
            if (common.w==r.w && common.h==r.h) return;
            if (common.w==damage[i].w && common.h==damage[i].h) {
                damage[i]=damage[--pending];
                continue;
            }
        }
        i++;
    }
    if (pending==MAX_DAMAGE) { pending=0; r=screen; }
    damage[pending++]=r;
}

void InvalidateRect(int id,Rect local) {
    if (FolderMode()) { FolderDirty(); return; }
    if (id<0 || id>=registered) return;
    Rect bounds=windows[id].bounds;
    local.x+=bounds.x;
    local.y+=bounds.y;
    if (!RectIntersect(bounds,local,&local)) return;
    // Client updates cannot damage any surface above this window.
    int z=0;
    while (z<count && order[z]!=windows+id) z++;
    if (z==count) return;
    RectList visible={.n=1,.r={local}};
    while (++z<count && visible.n) Occlude(&visible,order[z]->bounds);
    for (int i=0;i<visible.n;i++) dirty(visible.r[i]);
}

static void activate(Window *w) {
    Window *old=focus();
    if (!w || old==w) return;
    w->open=1;
    w->minimized=0;
    if (old) InvalidateRect(old->id,title(old));
    int i=0;
    while (i<count && order[i]!=w) i++;
    if (i==count) count++;
    for (;i<count-1;i++) order[i]=order[i+1];
    order[i]=w;
    dirty(w->bounds);
    dirty((Rect){0,screen.h-BAR,screen.w,BAR});
}

Window *WindowById(int id) {
    return id>=0 && id<registered ? windows+id : NULL;
}

static void hide(int id,int minimize) {
    Window *w=WindowById(id);
    if (!w || !w->open) return;
    if (capture==w) capture=NULL;
    for (int i=0;i<count;i++) if (order[i]==w) {
        dirty(w->bounds);
        count--;
        memmove(order+i,order+i+1,(count-i)*sizeof *order);
        if (count) InvalidateRect(focus()->id,title(focus()));
        break;
    }
    w->minimized=w->open=minimize;
    dirty((Rect){0,screen.h-BAR,screen.w,BAR});
}
void MinimizeWindow(int id) { hide(id,1); }
void CloseWindow(int id) {
    Window *w=WindowById(id);
    if (!w || !w->open) return;
    if (w->kind==NOTES && deliver(w,CHECK_CLOSE,0,0,NULL)) { ShowApplet(id); return; }
    if (w->kind==TERMINAL) EndTerminal(w);
    disconnect(w);
}
static void closeTop(void) {
    if (!count) return;
    Window *w=focus();
    if (w->kind==TERMINAL && w->owner) w->handle(w,WM_CLOSE,0,0);
    else CloseWindow(w->id);
}

static void move(Window *w,Rect r) {
    Rect old=w->bounds, exposed[4];
    if (r.x==old.x && r.y==old.y && r.w==old.w && r.h==old.h) return;
    int n=RectSubtract(old,r,exposed);
    for (int i=0;i<n;i++) dirty(exposed[i]);
    w->bounds=r;
    if (r.w!=old.w || r.h!=old.h) w->handle(w,WM_SIZE,r.w,r.h);
    dirty(r);
}

void TerminalFrame(Window *w,const OsWindowFrame *frame) {
    if (w->owner!=(int)frame->owner && !w->maximized) {
        int width=frame->owner ? frame->width+8 : 648;
        int height=frame->owner ? frame->height+32 : 432;
        Rect r=w->bounds;
        r.w=clamp(width,284,screen.w);
        r.h=clamp(height,210,screen.h-BAR);
        r.x=min(r.x,screen.w-r.w);
        r.y=min(r.y,screen.h-BAR-r.h);
        move(w,r);
    }
    w->raster=frame->owner && frame->count==1 && frame->words[0]==OS_PIXELS;
    if (w->raster && w->owner==(int)frame->owner && !strcmp(w->title,frame->title)) {
        InvalidateRect(w->id,(Rect){4,28,w->bounds.w-8,w->bounds.h-32});
        return;
    }
    w->owner=frame->owner;
    if (w->owner) snprintf(w->title,sizeof w->title,"%s",frame->title[0]?frame->title:"Java");
    else snprintf(w->title,sizeof w->title,"Terminal %d",w->tty);
    dirty(w->bounds);
    dirty((Rect){0,screen.h-BAR,screen.w,BAR});
}

static void maximize(Window *w) {
    if (!w->maximized) w->restore=w->bounds;
    w->maximized=!w->maximized;
    move(w,w->maximized ? (Rect){0,0,screen.w,screen.h-BAR} : w->restore);
}

void ArrangeWindows(int tile) {
    int others=0;
    for (int i=0;i<registered;i++) if (windows[i].kind!=MONITOR && windows[i].open) others++;
    if (!others) return;
    MinimizeWindow(findKind(MONITOR));
    int index=0;
    for (int i=0;i<registered;i++) {
        Window *w=windows+i;
        if (!w->open || w->kind==MONITOR) continue;
        activate(w);
        w->maximized=0;
        int step=24;
        if (tile && screen.w/others>=284) {
            int left=screen.w*index/others;
            move(w,(Rect){left,0,screen.w*(index+1)/others-left,screen.h-BAR});
        } else if (tile && (screen.h-BAR)/others>=210) {
            int top=(screen.h-BAR)*index/others;
            move(w,(Rect){0,top,screen.w,(screen.h-BAR)*(index+1)/others-top});
        } else move(w,(Rect){step*index,step*index,screen.w-step*others,screen.h-BAR-step*others});
        index++;
    }
}

static Window menu;
static int opened,choice,offset;
static Rect startButton(void) { return (Rect){5,screen.h-27,69,23}; }
static int menuRows(void) { return min(shortcutCount,(screen.h-BAR-68)/27); }
static Rect tile(int i) {
    int rows=(screen.h-BAR-8)/74;
    return (Rect){(i/rows)*108,12+(i%rows)*74,108,62};
}
static int selectedIcon=-1, lastIcon=-1, lastX,lastY;
static struct timespec lastPress;

static void selectIcon(int i) {
    lastIcon=-1;
    if (i==selectedIcon) return;
    if (selectedIcon>=0) dirty(tile(selectedIcon));
    selectedIcon=i;
    if (i>=0) dirty(tile(i));
}

static int desktopHit(void) {
    for (int i=0;i<iconCount;i++)
        if (inside(tile(i),mx,my)) return i;
    return -1;
}

static void openSelected(void) {
    int i=selectedIcon;
    selectIcon(-1);
    if (i>=0) OpenItem(icons[i].target);
}

static void desktopClick(void) {
    int i=desktopHit();
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC,&now);
    long long ms=(now.tv_sec-lastPress.tv_sec)*1000+(now.tv_nsec-lastPress.tv_nsec)/1000000;
    if (i>=0 && i==lastIcon && ms<500 && inside((Rect){lastX-5,lastY-5,11,11},mx,my)) {
        openSelected();
        return;
    }
    selectIcon(i);
    lastIcon=i;
    lastPress=now;
    lastX=mx;
    lastY=my;
}

enum { START_MENU=1, CONTEXT_MENU };
enum { OPEN_ITEM=100, REFRESH };
typedef struct { const char *label; int command; } MenuItem;
static const MenuItem itemMenu[]={
    {"Open",OPEN_ITEM},{"Show in Explorer",FILE_SHOW},
    {"Copy",FILE_COPY},{"Cut",FILE_CUT},{"Rename",FILE_RENAME},{"Delete...",FILE_DELETE}
};
static const MenuItem folderMenu[]={
    {"Open",OPEN_ITEM},{"Show in Explorer",FILE_SHOW},
    {"Rename",FILE_RENAME},{"Delete...",FILE_DELETE}
};
static const MenuItem backgroundMenu[]={
    {"Open Desktop",FILE_SHOW},{"Refresh",REFRESH},
    {"New folder...",FILE_NEW},{"Paste",FILE_PASTE}
};
static const MenuItem *items;
static int itemCount;
enum { ROW=23, MENU_WIDTH=168 };

static void rightClick(void) {
    if (capture) return;
    if (my>=screen.h-BAR) {
        selectIcon(-1);
        Launch(MONITOR,NULL);
        return;
    }
    for (int i=count-1;i>=0;i--)
        if (inside(order[i]->bounds,mx,my)) return;
    selectIcon(desktopHit());
    if (selectedIcon>=0) {
        Shortcut *s=icons+selectedIcon;
        if (s->directory) {
            items=folderMenu;
            itemCount=sizeof folderMenu/sizeof *folderMenu;
        } else {
            items=itemMenu;
            itemCount=s->filename[0] ? sizeof itemMenu/sizeof *itemMenu : 1;
        }
    } else {
        items=backgroundMenu;
        if (!*desktopPath) { items++; itemCount=1; }
        else itemCount=sizeof backgroundMenu/sizeof *backgroundMenu;
    }
    int h=itemCount*ROW+6;
    int x=mx+MENU_WIDTH<=screen.w ? mx : mx-MENU_WIDTH;
    int y=my+h<=screen.h-BAR ? my : max(0,my-h);
    menu.bounds=(Rect){x,y,MENU_WIDTH,h};
    choice=0;
    opened=CONTEXT_MENU;
    dirty(menu.bounds);
}

static void report(const char *message) {
    snprintf(notice,sizeof notice,"%s",message);
    noticeTicks=4;
    dirty((Rect){0,screen.h-BAR,screen.w,BAR});
}

static int connectClient(Window *w) {
    int in[2],out[2];
    if (pipe(in)) return 0;
    if (pipe(out)) { close(in[0]); close(in[1]); return 0; }
    int pid=fork();
    if (!pid) {
        close(in[1]); close(out[0]);
        const char *app=w->kind==FILES ? "/bin/EXPLORER.EXE" :
            w->kind==PREFERENCES ? "/bin/PREFS.EXE" :
            w->kind==NOTES ? "/bin/NOTES.EXE" : "/bin/TASKMGR.EXE";
        startPeer(app,in[0],out[1],w->id);
    }
    close(in[0]); close(out[1]);
    if (pid<0) { close(in[1]); close(out[0]); return 0; }
    w->pid=pid;
    channel[w->id].send=in[1];
    channel[w->id].receive=out[0];
    fcntl(in[1],F_SETFL,O_NONBLOCK);
    fcntl(out[0],F_SETFL,O_NONBLOCK);
    fcntl(in[1],F_SETFD,FD_CLOEXEC);
    fcntl(out[0],F_SETFD,FD_CLOEXEC);
    return 1;
}

static void disconnect(Window *w) {
    int id=w->id;
    if (channel[id].send) {
        close(channel[id].send);
        close(channel[id].receive);
        channel[id].send=channel[id].receive=0;
    }
    hide(id,0);
    w->pid=0;
}

static int deliver(Window *w,int msg,int a,int b,const char *path) {
    int id=w->id,fd=channel[id].send;
    if (!fd) return 0;
    Event e={.event=msg,.a=a,.b=b,.bounds=w->bounds,.cut=cut};
    if (msg==WM_PAINT) e.clips=w->visible_rects.n;
    if (path) snprintf(e.path,sizeof e.path,"%s",path);
    strcpy(e.clipboard,clipboard);
    if (w->kind==MONITOR) for (int i=0;i<registered;i++) {
        Window *v=windows+i;
        e.list[i]=(Summary){v->open,v->minimized,v->kind,v->owner?v->owner:v->pid,v->tty};
        strcpy(e.list[i].title,v->title);
    }
    Reply r;
    if (!transfer(fd,&e,sizeof e,1) ||
        !transfer(fd,w->visible_rects.r,e.clips*sizeof(Rect),1) ||
        !transfer(channel[id].receive,&r,sizeof r,0)) {
        report("Client disconnected");
        disconnect(w);
        return 0;
    }
    if (strcmp(w->title,r.title)) {
        strcpy(w->title,r.title);
        InvalidateRect(id,title(w));
        dirty((Rect){0,screen.h-BAR,screen.w,BAR});
    }
    strcpy(clipboard,r.clipboard);
    cut=r.cut;
    if (r.refresh) {
        if (w->kind==PREFERENCES) appearance=readAppearance();
        RefreshDesktop();
    }
    if (r.dirty) InvalidateRect(id,(Rect){4,28,w->bounds.w-8,w->bounds.h-32});
    switch (r.action) {
    case SWITCH: ShowApplet(r.arg); break;
    case CLOSE: CloseWindow(r.arg); break;
    case ARRANGE: ArrangeWindows(r.arg); break;
    case SPAWN: Launch(r.arg,r.path); break;
    case EXECUTE: {
        char *argv[18],*s=r.path;
        int n=0;
        while (*s && n<17) { argv[n++]=s; s+=strlen(s)+1; }
        argv[n]=NULL;
        if (n) RunTask(argv,r.arg);
        break;
    }
    }
    return r.handled;
}

static void remote(Window *w,enum Message msg,int a,int b) {
    if (msg==WM_TIMER && w->kind==PREFERENCES) {
        if (deliver(w,msg,a,b,NULL)) InvalidateRect(w->id,(Rect){22,183,433,28});
    } else if (msg!=WM_TIMER || w->kind==MONITOR) deliver(w,msg,a,b,NULL);
}

static int create(int kind,const char *path,char **args) {
    int id=0;
    while (id<registered && windows[id].open) id++;
    if (id>=MAX_WINDOWS) { report("Window limit reached. Close a window first."); return -1; }
    if (id==registered) registered++;
    Window *w=windows+id;
    *w=(Window){.id=id,.kind=kind,.handle=kind==TERMINAL ? Terminal : remote};
    const char *label=kind==PREFERENCES?"Preferences":kind==NOTES?"Notes":kind==FILES?"Explorer":kind==MONITOR?"Task Manager":"Terminal";
    snprintf(w->title,sizeof w->title,"%s",label);
    int width=kind==PREFERENCES ? 480 : kind==NOTES ? 640 : kind==FILES ? 608 : kind==TERMINAL ? 648 : 704;
    int height=kind==PREFERENCES ? 460 : kind==NOTES ? 440 : kind==FILES ? 390 : kind==TERMINAL ? 432 : 476;
    width=min(width,screen.w); height=min(height,screen.h-BAR);
    int sx=screen.w-width,sy=screen.h-BAR-height;
    int x=kind==MONITOR ? sx/2 : min(screen.w/8,sx);
    int y=kind==MONITOR ? sy/2 : min(screen.h/10,sy);
    if (kind!=MONITOR) for (int k=0;k<MAX_WINDOWS;k++) {
        int clash=0;
        for (int i=0;i<registered;i++) if (windows[i].open &&
            windows[i].bounds.x==x && windows[i].bounds.y==y) clash=1;
        if (!clash) break;
        x=(x+32)%(sx+1); y=(y+32)%(sy+1);
    }
    w->bounds=(Rect){x,y,width,height};
    if (kind==TERMINAL ? StartTerminal(w,args)<0 : !connectClient(w)) {
        report("Cannot start application");
        return -1;
    }
    selectIcon(-1);
    activate(w);
    if (kind!=TERMINAL) deliver(w,START_CLIENT,0,0,path);
    return id;
}
static int launchArgs(char **args) {
    int id=create(TERMINAL,NULL,args);
    return id<0 ? -1 : windows[id].pid;
}
int Launch(int kind,const char *path) {
    if (FolderMode()) return FolderLaunch(kind,path);
    struct stat st;
    if (kind==PREFERENCES && stat("/bin/PREFS.EXE",&st) && errno==ENOENT) {
        report("Missing PREFS.EXE. Add Preferences from the installer ISO.");
        return -1;
    }
    int existing=findKind(kind);
    if ((kind==MONITOR || kind==PREFERENCES) && existing>=0) { ShowApplet(existing); return existing; }
    char *shell[]={"sh",NULL};
    return create(kind,path,shell);
}
static int unsaved(void) {
    for (int i=0;i<registered;i++) if (windows[i].open && windows[i].kind==NOTES &&
        deliver(windows+i,CHECK_CLOSE,0,0,NULL)) { ShowApplet(i); return 1; }
    return 0;
}

void ShowApplet(int id) {
    Window *w=WindowById(id);
    if (!w || !w->open) return;
    selectIcon(-1);
    activate(w);
    dirty(w->bounds);
    if (w->kind==MONITOR) w->handle(w,WM_TIMER,0,0);
}

void RefreshDesktop(void) {
    if (FolderMode()) { FolderRefresh(); return; }
    selectIcon(-1);
    ReloadLinks();
    dirty(screen);
}

int RunTask(char **args,int background) {
    if (FolderMode()) return FolderRunTask(args,background);
    if (!background) return launchArgs(args);
    int pid=fork();
    if (!pid) {
        if (setpgid(0,0)<0) _exit(126);
        int fd=open("/dev/null",O_RDWR);
        if (fd<0) _exit(126);
        for (int i=0;i<3;i++) if (dup2(fd,i)<0) _exit(126);
        if (fd>2) close(fd);
        execvp(args[0],args);
        _exit(127);
    }
    return pid;
}
void RunProgram(const char *path) {
    char *args[]={(char *)path,NULL};
    RunTask(args,0);
}

static void toggleMenu(void) {
    if (opened) dirty(menu.bounds);
    opened=opened ? 0 : START_MENU;
    capture=NULL;
    if (opened) {
        selectIcon(-1);
        int old=iconCount;
        ReloadLinks();
        for (int i=0;i<max(old,iconCount);i++) dirty(tile(i));
        choice=offset=0;
        int h=menuRows()*27+64;
        menu.bounds=(Rect){4,screen.h-BAR-h,242,h};
        dirty(menu.bounds);
    }
    dirty(startButton());
}

static void selectMenu(void) {
    int context=opened==CONTEXT_MENU;
    toggleMenu();
    if (context) {
        int command=items[choice].command;
        if (command==OPEN_ITEM) { openSelected(); return; }
        const char *name=selectedIcon>=0 ? icons[selectedIcon].filename : NULL;
        selectIcon(-1);
        if (command==REFRESH) {
            for (int i=0;i<registered;i++) if (windows[i].open && windows[i].kind==FILES)
                deliver(windows+i,REFRESH_FILES,0,0,NULL);
            RefreshDesktop();
        } else {
            int id=findKind(FILES);
            if (id<0) id=Launch(FILES,desktopPath);
            if (id>=0) { ShowApplet(id); deliver(windows+id,DESKTOP_COMMAND,command,0,name); }
        }
        return;
    }
    if (choice==shortcutCount) running=unsaved();
    else OpenItem(shortcuts[choice].target);
}

static void menuKey(int k) {
    if (k==KBD_ESCAPE || k==KBD_F10) { toggleMenu(); return; }
    if (k==KBD_ENTER) { selectMenu(); return; }
    if (opened==CONTEXT_MENU) {
        if (k==KBD_UP) choice=(choice+itemCount-1)%itemCount;
        if (k==KBD_DOWN) choice=(choice+1)%itemCount;
        dirty(menu.bounds);
        return;
    }
    if (k==KBD_UP) choice=choice?choice-1:shortcutCount;
    if (k==KBD_DOWN) choice=(choice+1)%(shortcutCount+1);
    if (choice<shortcutCount) offset=clamp(offset,max(0,choice-menuRows()+1),choice);
    dirty(menu.bounds);
}

static void paintMenu(Rect area) {
    Window *w=&menu;
    w->visible_rects.n=RectIntersect(area,w->bounds,w->visible_rects.r);
    if (!w->visible_rects.n) return;
    int height=w->bounds.h;
    if (opened==CONTEXT_MENU) {
        Bevel(w,(Rect){0,0,MENU_WIDTH,height},1);
        for (int i=0;i<itemCount;i++) {
            int y=3+i*ROW;
            if (i==choice) GuiFillRect(w,(Rect){3,y,MENU_WIDTH-6,ROW},NAVY);
            GuiDrawText(w,13,y+3,items[i].label,i==choice ? WHITE : BLACK);
        }
        return;
    }
    Bevel(w,(Rect){0,0,242,height},1);
    GuiFillRect(w,(Rect){3,3,236,26},NAVY);
    char header[40];
    snprintf(header,sizeof header,"EFI64-DOS   %.15s",username);
    GuiDrawText(w,10,8,header,WHITE);
    for (int i=0;i<=menuRows();i++) {
        int exit=i==menuRows(),index=exit?shortcutCount:offset+i;
        int y=exit ? height-30 : 30+i*27;
        if (exit) GuiFillRect(w,(Rect){6,y-2,230,1},SHADOW);
        if (index==choice) GuiFillRect(w,(Rect){3,y,236,26},NAVY);
        char text[26];
        snprintf(text,sizeof text,"%.24s",exit?"Exit to shell":shortcuts[index].label);
        Icon(w,exit?LOGOUT:shortcuts[index].icon,10,y+5,1);
        GuiDrawText(w,34,y+5,text,index==choice ? WHITE : BLACK);
    }
    if (offset) GuiDrawText(w,225,7,"^",WHITE);
    if (offset+menuRows()<shortcutCount) GuiDrawText(w,225,height-26,"v",BLACK);
}

static int menuHit(void) {
    if (!inside(menu.bounds,mx,my)) return -1;
    int y=my-menu.bounds.y;
    if (opened==CONTEXT_MENU) return y>=3 && y<menu.bounds.h-3 ? (y-3)/ROW : -1;
    if (y>=menu.bounds.h-30) return shortcutCount;
    if (y<30 || (y-30)/27>=menuRows()) return -1;
    return offset+(y-30)/27;
}

static void wallpaper(void) {
    Window *w=&desktop;
    GuiFillRect(w,screen,backgrounds[appearance.color]);
    for (int i=0;i<iconCount;i++) {
        Rect r=tile(i);
        char label[14];
        snprintf(label,sizeof label,"%.12s",icons[i].label);
        if (i==selectedIcon) {
            int width=8*(int)strlen(label)+8;
            GuiFillRect(w,(Rect){r.x+35,r.y,38,35},0x0054b8);
            GuiFillRect(w,(Rect){r.x+(108-width)/2,r.y+35,width,21},NAVY);
        }
        Icon(w,icons[i].icon,r.x+38,r.y,2);
        GuiDrawText(w,r.x+54-4*(int)strlen(label),r.y+37,label,WHITE);
    }
    Bevel(w,(Rect){0,screen.h-BAR,screen.w,BAR},1);
    Bevel(w,startButton(),opened!=START_MENU);
    Icon(w,START,10,screen.h-24,1);
    GuiDrawText(w,30,screen.h-24,"Start",BLACK);
    for (int i=0;i<registered;i++) if (windows[i].open) {
        Rect r=task(i);
        Bevel(w,r,focus()!=windows+i);
        Icon(w,windows[i].kind,r.x+5,r.y+3,1);
        char label[32];
        const char *caption=windows[i].title;
        if (windows[i].kind==FILES && !strncmp(caption,"Explorer - ",11)) {
            const char *leaf=strrchr(caption,'/');
            if (leaf) caption=leaf[1] ? leaf+1 : "/";
        }
        snprintf(label,sizeof label,"%.*s",(r.w-29)/8,caption);
        GuiDrawText(w,r.x+26,r.y+3,label,windows[i].minimized ? 0x555555 : BLACK);
        if (windows[i].minimized) GuiFillRect(w,(Rect){r.x+5,r.y+19,16,2},SHADOW);
        if (focus()==windows+i) GuiFillRect(w,(Rect){r.x+2,r.y+20,r.w-4,2},NAVY);
    }
    Bevel(w,(Rect){screen.w-75,screen.h-27,70,23},0);
    GuiDrawText(w,screen.w-(appearance.hour12?71:60),screen.h-24,clockText,BLACK);
    if (noticeTicks) {
        GuiFillRect(w,(Rect){78,screen.h-27,screen.w-158,23},0xffffcc);
        GuiDrawText(w,84,screen.h-24,notice,BLACK);
    }
}

static void chrome(Window *w) {
    int width=w->bounds.w,height=w->bounds.h;
    Bevel(w,(Rect){0,0,width,height},1);
    GuiFillRect(w,title(w),w==focus() ? NAVY : SHADOW);
    Icon(w,w->kind,7,6,1);
    GuiDrawText(w,28,6,w->title,WHITE);
    GuiDrawText(w,29,6,w->title,WHITE);
    Rect b=closeBox(w);
    Bevel(w,(Rect){b.x-38,b.y,17,16},1);
    GuiFillRect(w,(Rect){b.x-34,b.y+11,9,2},BLACK);
    Bevel(w,(Rect){b.x-19,b.y,17,16},1);
    GuiFillRect(w,(Rect){b.x-16,b.y+3,11,10},BLACK);
    GuiFillRect(w,(Rect){b.x-15,b.y+5,9,7},FACE);
    if (w->maximized) {
        GuiFillRect(w,(Rect){b.x-17,b.y+6,10,8},BLACK);
        GuiFillRect(w,(Rect){b.x-16,b.y+8,8,5},FACE);
    }
    Bevel(w,b,1);
    for (int i=0;i<8;i++) {
        GuiFillRect(w,(Rect){b.x+4+i,b.y+4+i,2,1},BLACK);
        GuiFillRect(w,(Rect){b.x+11-i,b.y+4+i,2,1},BLACK);
    }
    Bevel(w,(Rect){3,27,width-6,height-30},0);
}

// Process one damage rectangle at a time. Starting with its intersection
// with the window is equivalent to intersecting the final visible set.
static void paintLayer(int z,Rect area) {
    Window *w=z<0 ? &desktop : order[z];
    RectList *clip=&w->visible_rects;
    clip->n=RectIntersect(area,w->bounds,clip->r);
    for (int j=z+1;j<count && clip->n;j++) Occlude(clip,order[j]->bounds);
    if (opened && clip->n) Occlude(clip,menu.bounds);
    if (!clip->n) return;
    if (z<0) { wallpaper(); return; }
    chrome(w);
    Rect client={w->bounds.x+4,w->bounds.y+28,w->bounds.w-8,w->bounds.h-32};
    int n=0;
    for (int i=0;i<clip->n;i++)
        if (RectIntersect(clip->r[i],client,clip->r+n)) n++;
    clip->n=n;
    if (!n) return;
    w->handle(w,WM_PAINT,0,0);
    for (int i=0;i<3;i++) for (int j=0;j<=i;j++)
        GuiFillRect(w,(Rect){w->bounds.w-8-3*j,w->bounds.h-8-3*(i-j),2,2},SHADOW);
}

static const Pointer *pointer=&pointerArrow;

static const Pointer *pointerAtMouse(void) {
    if (capture) return resizing ? &pointerResize : &pointerDrag;
    if (inside(startButton(),mx,my)) return &pointerLink;
    if (opened) return menuHit()>=0 ? &pointerLink : &pointerArrow;
    if (my>=screen.h-BAR) {
        for (int i=0;i<registered;i++)
            if (windows[i].open && inside(task(i),mx,my)) return &pointerLink;
        return &pointerArrow;
    }
    for (int i=count-1;i>=0;i--) {
        Window *w=order[i];
        Rect b=w->bounds;
        if (!inside(b,mx,my)) continue;
        int x=mx-b.x,y=my-b.y;
        if (!w->maximized && x>=b.w-15 && y>=b.h-15) return &pointerResize;
        Rect button=closeBox(w);
        for (int j=0;j<3;j++,button.x-=19)
            if (inside(button,x,y)) return &pointerLink;
        if (!w->maximized && inside(title(w),x,y)) return &pointerGrab;
        break;
    }
    return &pointerArrow;
}

static Rect cursor(void) {
    return (Rect){mx-pointer->hotX,my-pointer->hotY,POINTER_SIZE,POINTER_SIZE};
}

static void flush(void) {
    const Pointer *next=pointerAtMouse();
    if (pointer!=next) {
        dirty(cursor());
        pointer=next;
        dirty(cursor());
    }
    Rect bounds=cursor();
    int n=pending;
    pending=0;
    Rect frame[MAX_DAMAGE];
    memcpy(frame,damage,n*sizeof(Rect));
    for (int i=0;i<n;i++) {
        Rect r=frame[i],clip;
        for (int z=-1;z<count;z++) paintLayer(z,r);
        if (opened) paintMenu(r);
        if (RectIntersect(r,bounds,&clip))
            for (int y=clip.y;y<clip.y+clip.h;y++)
                for (int x=clip.x;x<clip.x+clip.w;x++) {
                    unsigned shade=pointer->pixels[y-bounds.y][x-bounds.x];
                    if (shade) fb_pixel(x,y,pointerColor(shade));
                }
        OsDamage d={r.x,r.y,r.w,r.h};
        if (!transfer(outputFd,&d,sizeof d,1)) running=0;
    }
}

static void click(void) {
    if (inside(startButton(),mx,my)) {
        if (opened==CONTEXT_MENU) toggleMenu();
        toggleMenu();
        return;
    }
    if (opened) {
        if (opened==START_MENU && inside(menu.bounds,mx,my) && mx>=menu.bounds.x+218) {
            int y=my-menu.bounds.y;
            if (offset && y<30) { choice=--offset; dirty(menu.bounds); return; }
            if (offset+menuRows()<shortcutCount && y>=menu.bounds.h-30) {
                choice=offset+menuRows();
                offset++;
                dirty(menu.bounds);
                return;
            }
        }
        int i=menuHit();
        if (i>=0) { choice=i; selectMenu(); }
        else if (!inside(menu.bounds,mx,my)) { toggleMenu(); selectIcon(-1); }
        return;
    }
    if (my>=screen.h-BAR) {
        selectIcon(-1);
        for (int i=0;i<registered;i++) if (windows[i].open && inside(task(i),mx,my)) {
            if (windows+i==focus()) MinimizeWindow(i);
            else ShowApplet(i);
            return;
        }
        return;
    }
    for (int i=count-1;i>=0;i--) {
        Window *w=order[i];
        Rect b=w->bounds;
        if (!inside(b,mx,my)) continue;
        selectIcon(-1);
        activate(w);
        int x=mx-b.x,y=my-b.y;
        if (inside(closeBox(w),x,y)) { closeTop(); return; }
        Rect box=closeBox(w);
        box.x-=19;
        if (inside(box,x,y)) { maximize(w); return; }
        box.x-=19;
        if (inside(box,x,y)) { MinimizeWindow(w->id); return; }
        if (w->maximized && inside(title(w),x,y)) return;
        resizing=!w->maximized && x>=b.w-15 && y>=b.h-15;
        if (resizing || inside(title(w),x,y)) {
            capture=w;
            anchorX=resizing ? mx-b.w : x;
            anchorY=resizing ? my-b.h : y;
        } else if (y>=28) w->handle(w,WM_CLICK,x,y);
        return;
    }
    desktopClick();
}

static int mouse(OsMouse m,int available) {
    if (!available) {
        capture=NULL;
        return 0;
    }
    if (!m.dx && !m.dy && buttons==(int)m.buttons) return 0;
    dirty(cursor());
    mx=clamp(mx+m.dx,0,screen.w-1);
    my=clamp(my+m.dy,0,screen.h-1);
    if (opened && (m.dx || m.dy)) {
        int i=menuHit();
        if (i>=0 && i!=choice) { choice=i; dirty(menu.bounds); }
    }
    if ((m.buttons&2) && !(buttons&2)) {
        if (opened) toggleMenu();
        rightClick();
    } else if ((m.buttons&1) && !(buttons&1)) click();
    if (capture) {
        Rect r=capture->bounds;
        if (resizing) {
            r.w=clamp(mx-anchorX,capture->kind==PREFERENCES?480:capture->kind==MONITOR?480:284,screen.w-r.x);
            r.h=clamp(my-anchorY,capture->kind==PREFERENCES?460:capture->kind==MONITOR?288:210,screen.h-BAR-r.y);
        } else {
            r.x=clamp(mx-anchorX,0,screen.w-r.w);
            r.y=clamp(my-anchorY,0,screen.h-BAR-r.h);
        }
        move(capture,r);
    }
    Window *target=focus();
    if (!capture && !opened && target && ((target->raster && target->owner) || (target->kind==TERMINAL && !target->owner))) {
        Rect b=target->bounds;
        int x=mx-b.x-4,y=my-b.y-28;
        if ((x>=0 && y>=0 && x<b.w-8 && y<b.h-32) || (buttons & ~m.buttons))
            TerminalPointer(target,x,y,m.buttons);
    }
    if (!(m.buttons&1)) capture=NULL;
    buttons=m.buttons;
    dirty(cursor());
    return 1;
}

static void key(KbdEvent e) {
    static int shift,ctrl,alt;
    if (e.key==KBD_LALT || e.key==KBD_RALT) { alt=e.pressed; return; }
    if (e.pressed && e.key==KBD_TAB && alt && !opened) {
        if (count) activate(order[0]);
        return;
    }
    if (e.key==KBD_LCTRL || e.key==KBD_RCTRL) {
        int bit=e.key==KBD_LCTRL ? 1 : 2;
        ctrl=e.pressed ? ctrl|bit : ctrl&~bit;
    }
    if (e.key==KBD_LSHIFT || e.key==KBD_RSHIFT) {
        int bit=e.key==KBD_LSHIFT ? 1 : 2;
        shift=e.pressed ? shift|bit : shift&~bit;
    }
    if (!opened && focus() && focus()->raster && focus()->owner) {
        Terminal(focus(),WM_KEY,e.key,e.pressed);
        return;
    }
    if (e.pressed && !opened && focus() && focus()->kind==TERMINAL && !focus()->owner &&
        TerminalShortcut(focus(),e.key,ctrl,shift)) return;
    if (e.pressed && !opened && focus() && focus()->kind==NOTES) {
        int key=e.key;
        if (ctrl) {
            if (key=='s') key=shift?KBD_F7:KBD_F2;
            else if (key=='n') key=KBD_F3;
            else if (key=='o') key=KBD_F5;
            else if (key=='f') key=KBD_F9;
            else if (key=='w') key=KBD_F8;
            else if (key==KBD_TAB) key=KBD_F6;
        }
        if (key!=e.key || key==KBD_TAB || key==KBD_ESCAPE) {
            remote(focus(),WM_KEY,key,1);
            return;
        }
    }
    if (e.pressed && !opened && ctrl && e.key==',') { Launch(PREFERENCES,NULL); return; }
    if (e.pressed && !opened && ctrl && (e.key=='t' || e.key=='n')) {
        Launch(e.key=='t'?TERMINAL:FILES,home);
        return;
    }
    if (e.pressed && ctrl && !opened && selectedIcon<0) {
        if (focus() && focus()->kind==NOTES && e.key=='s') { remote(focus(),WM_KEY,KBD_F2,1); return; }
        if (focus() && focus()->kind==FILES) {
            if (e.key=='l') { remote(focus(),WM_KEY,KBD_F6,1); return; }
            if (e.key=='c' || e.key=='v' || e.key=='x') {
                deliver(focus(),COMMAND,e.key=='c' ? FILE_COPY : e.key=='v' ? FILE_PASTE : FILE_CUT,0,NULL);
                return;
            }
        }
    }
    if (e.pressed && (e.key==KBD_F12 || (ctrl && shift && e.key==KBD_ESCAPE))) {
        if (opened) toggleMenu();
        Launch(MONITOR,NULL);
        return;
    }
    if (opened) { if (e.pressed) menuKey(e.key); return; }
    if (e.pressed) {
        if (e.key==KBD_F10) { toggleMenu(); return; }
        if (selectedIcon>=0) {
            if (e.key==KBD_ENTER) { openSelected(); return; }
            if (e.key==KBD_ESCAPE) { selectIcon(-1); return; }
            if (e.key!=KBD_TAB && e.key!=KBD_F4) return;
            selectIcon(-1);
        }
        if (focus() && focus()->kind==TERMINAL) {
            if (ctrl && e.key==92) { Terminal(focus(),WM_KEY,28,1); return; }
            if (ctrl && e.key>='a' && e.key<='z') {
                Terminal(focus(),WM_KEY,e.key-'a'+1,1);
                return;
            }
            if (e.key==KBD_ESCAPE || e.key==KBD_TAB) {
                Terminal(focus(),WM_KEY,e.key,1);
                return;
            }
        }
        if (focus() && focus()->kind==PREFERENCES && (e.key==KBD_ESCAPE || e.key==KBD_TAB)) {
            remote(focus(),WM_KEY,e.key,1);
            return;
        }
        if (e.key==KBD_ESCAPE && focus() && focus()->kind==FILES && deliver(focus(),ESCAPE,0,0,NULL)) return;
        if (e.key==KBD_ESCAPE && focus() && focus()->kind==MONITOR) {
            if (!deliver(focus(),ESCAPE,0,0,NULL)) closeTop();
            return;
        }
        if (e.key==KBD_ESCAPE) { running=unsaved(); return; }
        if (e.key==KBD_TAB) { capture=NULL; if (count) activate(order[0]); return; }
        if (e.key==KBD_F4) { closeTop(); return; }
    }
    int ch=e.key;
    if (shift && ch>='a' && ch<='z') ch+='A'-'a';
    else if (shift && ch>0 && ch<127) {
        const char *plain="1234567890-=[]\\;',./`";
        const char *symbol=strchr(plain,ch);
        if (symbol) ch="!@#$%^&*()_+{}|:\"<>?~"[symbol-plain];
    }
    if (focus()) focus()->handle(focus(),WM_KEY,ch,e.pressed);
}

int ExplorerDesktop(int argc,char **argv) {
    if (peerArgs(argc,argv,&inputFd,&outputFd)<0) { puts("Run GUI.EXE first."); return 1; }
    screen=(Rect){0,0,fb_width(),fb_height()};
    desktop.bounds=screen;
    mx=screen.w/2; my=screen.h/2;
    LoadIcons();
    ProfileInit();
    appearance=readAppearance();
    Launch(FILES,home);
    dirty(screen);
    time_t previous=-1;
    while (running) {
        OsDamage poll={0};
        InputBatch events;
        if (!transfer(outputFd,&poll,sizeof poll,1) ||
            !transfer(inputFd,&events,sizeof events,0) || (unsigned)events.count>32) break;
        int active=mouse(events.mouse,events.mouseValid) || events.count;
        for (int i=0;i<events.count;i++) key(events.keys[i]);
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC,&now);
        for (int i=0;i<registered;i++) if (windows[i].open && windows[i].kind==TERMINAL)
            PollTerminal(windows+i);
        if (now.tv_sec!=previous) {
            previous=now.tv_sec;
            if (noticeTicks && !--noticeTicks) dirty((Rect){0,screen.h-BAR,screen.w,BAR});
            int status,pid;
            while ((pid=waitpid(-1,&status,WNOHANG))>0) {
                for (int i=0;i<registered;i++) {
                    Window *w=windows+i;
                    if (!w->open || w->pid!=pid) continue;
                    if (w->kind==TERMINAL) {
                        w->pid=0;
                        snprintf(w->title,sizeof w->title,"Exited (%d) - press a key",status>>8);
                        dirty(screen);
                    } else disconnect(w);
                }
                int manager=findKind(MONITOR);
                if (manager>=0) deliver(windows+manager,CHILD_EXIT,pid,status,NULL);
            }
            for (int i=0;i<count;i++) order[i]->handle(order[i],WM_TIMER,0,0);
            clock_gettime(CLOCK_REALTIME,&now);
            char text[10];
            struct tm local;
            if (!localtime_r(&now.tv_sec,&local)) continue;
            int h=local.tm_hour,m=local.tm_min;
            if (appearance.hour12) snprintf(text,sizeof text,"%d:%02d %s",h%12?h%12:12,m,h>=12?"PM":"AM");
            else snprintf(text,sizeof text,"%02d:%02d",h,m);
            if (strcmp(text,clockText)) {
                strcpy(clockText,text);
                dirty((Rect){screen.w-75,screen.h-27,70,23});
            }
        }
        if (pending) flush();
        struct timespec delay={0,active || capture ? 8000000 : 22000000};
        nanosleep(&delay,NULL);
    }
    for (int i=0;i<registered;i++) CloseWindow(i);
    return 0;
}
