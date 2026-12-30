// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static Window windows[MAX_WINDOWS];
static Reply reply;
#ifdef FILE_CLIENT
static int desktopMode;
int FolderMode(void) { return !desktopMode; }
#else
int InClient(void) { return CLIENT_KIND; }
#endif
static void command(int action,int arg,const char *path) {
    reply.action=action;
    reply.arg=arg;
    snprintf(reply.path,sizeof reply.path,"%s",path?path:"");
}


#ifndef FILE_CLIENT
Window *WindowById(int id) { return id>=0 && id<MAX_WINDOWS ? windows+id : NULL; }
void InvalidateRect(int id,Rect local) { reply.dirty=1; }
void RefreshDesktop(void) { reply.refresh=1; }
void CloseWindow(int id) { command(CLOSE,id,NULL); }
void ArrangeWindows(int tile) { command(ARRANGE,tile,NULL); }
void ShowApplet(int id) { command(SWITCH,id,NULL); }
#else
void FolderDirty(void) { reply.dirty=1; }
void FolderRefresh(void) { reply.refresh=1; }
#define Launch FolderLaunch
#define RunTask FolderRunTask
#endif
int Launch(int kind,const char *path) { command(SPAWN,kind,path); return 0; }
int RunTask(char **args,int background) {
    command(EXECUTE,background,NULL);
    size_t pos=0;
    for (int i=0;args[i];i++) {
        size_t n=strlen(args[i])+1;
        if (pos+n>=sizeof reply.path) { reply.action=NONE; return -1; }
        memcpy(reply.path+pos,args[i],n);
        pos+=n;
    }
    return 0;
}
#ifndef FILE_CLIENT
void RunProgram(const char *path) {
    char *args[]={(char *)path,NULL};
    RunTask(args,0);
}

#endif
int main(int argc,char **argv) {
#ifdef FILE_CLIENT
    // Folder peers use ids [0, MAX_WINDOWS). Only the server starts this mode.
    if (argc==4 && atoi(argv[3])==MAX_WINDOWS) {
        desktopMode=1;
        argv[3]="0";
        return ExplorerDesktop(argc,argv);
    }
#endif
    if (argc<=2) {
        OsWindowLaunch launch={0};
        strcpy(launch.program,CLIENT_KIND==PREFERENCES?"prefs":CLIENT_KIND==FILES?"explorer":CLIENT_KIND==NOTES?"notes":"taskmgr");
        if (argc==2) {
            char dir[256];
            if (efi64dos_syscall(SYS_GETCWD,0,(uintptr_t)dir,sizeof dir)<0) return 1;
            int n=snprintf(launch.path,sizeof launch.path,"%s%s%s",
                argv[1][0]=='/'?"":dir,argv[1][0]=='/'?"":"/",argv[1]);
            if (n<0 || n>=sizeof launch.path) return 2;
        }
        if (!efi64dos_syscall(SYS_WINDOW_TTY,WT_LAUNCH,0,(uintptr_t)&launch)) return 0;
        puts("Launch from a GUI terminal in your own desktop session.");
        return 1;
    }
    int input,output;
    int id=peerArgs(argc,argv,&input,&output);
    if (id<0) { puts("Start this application from GUI.EXE."); return 1; }
    LoadIcons();
    ProfileInit();
    Window *w=windows+id;
    w->id=id; w->open=1; w->kind=CLIENT_KIND;
    strcpy(w->title,CLIENT_KIND==PREFERENCES?"Preferences":CLIENT_KIND==MONITOR?"Task Manager":CLIENT_KIND==NOTES?"Notes":"Explorer");
    for (;;) {
        Event e;
        if (!transfer(input,&e,sizeof e,0)) break;
        w->bounds=e.bounds;
        if (e.clips<0 || e.clips>GRID*GRID ||
            !transfer(input,w->visible_rects.r,e.clips*sizeof(Rect),0)) break;
        w->visible_rects.n=e.clips;
        reply=(Reply){.cut=e.cut};
        memcpy(reply.clipboard,e.clipboard,sizeof reply.clipboard);
#ifdef FILE_CLIENT
        cut=e.cut;
        strcpy(clipboard,e.clipboard);
#elif defined(TASK_CLIENT)
        for (int i=0;i<MAX_WINDOWS;i++) {
            Window *v=windows+i;
            Summary *s=e.list+i;
            v->id=i; v->open=s->open; v->minimized=s->minimized;
            v->kind=s->kind; v->pid=s->pid; v->tty=s->tty;
            strcpy(v->title,s->title);
        }
#endif
        if (e.event==START_CLIENT) CLIENT_PROC(w,WM_SIZE,w->bounds.w,w->bounds.h);
        else if (e.event<=WM_CLOSE) CLIENT_PROC(w,e.event,e.a,e.b);
#ifdef FILE_CLIENT
        if (e.event==START_CLIENT && *e.path) Explore(e.path);
        if (e.event==ESCAPE) reply.handled=EditKey(KBD_ESCAPE);
        if (e.event==COMMAND) ExplorerCommand(e.a);
        if (e.event==DESKTOP_COMMAND) DesktopCommand(e.a,*e.path?e.path:NULL);
        if (e.event==REFRESH_FILES) RefreshFolder();
        ExplorerTitle(w);
        strcpy(reply.clipboard,clipboard);
        reply.cut=cut;
#elif defined(NOTE_CLIENT)
        if (e.event==START_CLIENT && *e.path) OpenNote(e.path);
        if (e.event==CHECK_CLOSE) { reply.handled=NotesDirty(); reply.dirty=1; }
#elif defined(PREF_CLIENT)
        if (e.event==WM_TIMER) reply.handled=PreferencesTick(w);
#elif defined(TASK_CLIENT)
        if (e.event==ESCAPE) reply.handled=TaskCancel();
        if (e.event==CHILD_EXIT) TaskExited(e.a,e.b);
        if (e.event==START_CLIENT) TaskManager(w,WM_TIMER,0,0);
#endif
        strcpy(reply.title,w->title);
        if (!transfer(output,&reply,sizeof reply,1)) break;
    }
    return 0;
}
