// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include <stdio.h>
#include <time.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

enum { CAPACITY=128, LIST=101, RENAME=1, NEW_FOLDER, REMOVE, ADDRESS };
static Window *view;
static char path[256],back[256],names[CAPACITY][256],status[96];
static int entries,first,selected,indexes[CAPACITY],editing,previous=-1;
static int bySize,descending;
static char input[256];
char clipboard[256];
int cut;
static struct { int folder,icon; unsigned long bytes; } meta[CAPACITY];
static const char *const tools[]={"Back","Up","Home","Docs","New","Rename","Copy","Cut","Paste","Delete"};

static void redraw(void) {
    InvalidateRect(view->id,(Rect){4,28,view->bounds.w-8,view->bounds.h-32});
}
void FolderStatus(const char *s) {
    if (!view) { Launch(FILES,NULL); return; }
    snprintf(status,sizeof status,"%s",s);
    redraw();
}
static int join(char out[256],const char *leaf) {
    return snprintf(out,256,"%s%s%s",path,path[1]?"/":"",leaf)<256;
}
static int before(int i,int j) {
    if (meta[i].folder!=meta[j].folder) return meta[i].folder;
    if (bySize && meta[i].bytes!=meta[j].bytes)
        return descending ? meta[i].bytes>meta[j].bytes : meta[i].bytes<meta[j].bytes;
    return descending ? strcasecmp(names[i],names[j])>0 : strcasecmp(names[i],names[j])<0;
}
static int load(const char *dir) {
    int n=efi64dos_syscall(SYS_LIST_NAMES,(uintptr_t)dir,(uintptr_t)names,CAPACITY);
    if (n<0) { strcpy(status,"Cannot read folder"); return 0; }
    if (strcmp(dir,path)) {
        char next[256];
        strcpy(next,dir);
        strcpy(back,path);
        strcpy(path,next);
    }
    previous=-1;
    entries=n;
    first=selected=editing=0;
    for (int i=0;i<n;i++) {
        char file[256];
        struct stat st={0};
        if (join(file,names[i])) stat(file,&st);
        meta[i].folder=S_ISDIR(st.st_mode);
        meta[i].icon=FileIcon(names[i],meta[i].folder);
        meta[i].bytes=st.st_size;
        int j=i;
        while (j && before(i,indexes[j-1])) { indexes[j]=indexes[j-1]; j--; }
        indexes[j]=i;
    }
    snprintf(status,sizeof status,"%d%s items   |   Enter opens   F5 refreshes",n,n==CAPACITY?"+":"");
    return 1;
}

void Explore(const char *dir) {
    if (!view) { Launch(FILES,dir); return; }
    load(dir);
    redraw();
}

static int current(char file[256]) {
    return selected<entries && join(file,names[indexes[selected]]);
}

void RefreshFolder(void) {
    load(path);
    redraw();
}

static void changed(void) {
    load(path);
    RefreshDesktop();
}

// Never replace another file implicitly. Use exclusive creation for copies.
static int copyFile(const char *from,const char *to) {
    struct stat st;
    if (stat(from,&st) || !S_ISREG(st.st_mode)) return -1;
    int src=open(from,O_RDONLY);
    if (src<0) return -1;
    int dst=open(to,O_CREAT|O_WRONLY|O_EXCL,st.st_mode&0755);
    if (dst<0) { close(src); return -1; }
    char buf[4096];
    int n;
    while ((n=read(src,buf,sizeof buf))>0)
        if (write(dst,buf,n)!=n) break;
    close(src);
    if (close(dst) || n) { unlink(to); return -1; }
    return 0;
}
static void paste(void) {
    char dst[256];
    struct stat st;
    if (!*clipboard) { strcpy(status,"Copy or cut a file first"); return; }
    if (!join(dst,strrchr(clipboard,'/')+1) || !stat(dst,&st)) {
        strcpy(status,"Name taken or path too long"); return;
    }
    if (cut ? rename(clipboard,dst) : copyFile(clipboard,dst)) {
        strcpy(status,cut?"Move failed. Try Copy.":"Copy failed"); return;
    }
    if (cut) *clipboard=0;
    changed();
}

int EditKey(int key) {
    if (!editing) return 0;
    int n=strlen(input);
    if (key==KBD_ESCAPE) editing=0;
    else if (editing==ADDRESS && key==KBD_ENTER) {
        editing=0;
        if (input[0]=='/') OpenItem(input);
        else strcpy(status,"Enter a path starting with /");
    }
    else if (key==KBD_ENTER) {
        char old[256],dst[256];
        struct stat st;
        int action=editing;
        editing=0;
        int rc=-1;
        if (action==REMOVE && current(old)) {
            rc=meta[indexes[selected]].folder ? rmdir(old) : unlink(old);
        } else if (*input && strcmp(input,".") && strcmp(input,"..") &&
                   join(dst,input) && stat(dst,&st)) {
            if (action==NEW_FOLDER) rc=mkdir(dst,0700);
            else if (action==RENAME && current(old)) rc=rename(old,dst);
        }
        if (rc) strcpy(status,action==REMOVE ? "Cannot delete. Check permissions and empty folders first." :
                         "Cannot save. Check name, permissions and free space.");
        else changed();
    } else if (editing!=REMOVE) {
        if (key==KBD_BACKSPACE && n) input[n-1]=0;
        else if (key>=32 && key<=126 && (editing==ADDRESS || !strchr("/\\:",key)) &&
                 n<(editing==ADDRESS?253:55)) {
            input[n]=key; input[n+1]=0;
        }
    }
    redraw();
    return 1;
}

static void action(int i) {
    char file[256];
    editing=0;
    *input=0;
    if (i==0) {
        if (*back) load(back);
        else strcpy(status,"No previous folder");
    }
    if (i==1) {
        strcpy(file,path);
        char *last=strrchr(file,'/');
        if (last) *(last==file ? last+1 : last)=0;
        load(file);
    }
    if (i==2) load(home);
    if (i==3) OpenItem("@documents");
    if (i==FILE_NEW) editing=NEW_FOLDER;
    if (i==FILE_PASTE) paste();
    if (!current(file)) {
        if (i==FILE_COPY || i==FILE_CUT || i==FILE_RENAME || i==FILE_DELETE)
            strcpy(status,"Select an item first");
        return;
    }
    if (i==FILE_RENAME || i==FILE_DELETE) {
        editing=i==FILE_RENAME ? RENAME : REMOVE;
        snprintf(input,sizeof input,"%.55s",names[indexes[selected]]);
    }
    if (i==FILE_COPY || i==FILE_CUT) {
        struct stat st;
        if (stat(file,&st) || !S_ISREG(st.st_mode)) { strcpy(status,"Select a regular file"); return; }
        cut=i==FILE_CUT;
        strcpy(clipboard,file);
        strcpy(status,cut?"Cut   |   Paste to move":"Copied   |   Paste to duplicate");
    }
}

void ExplorerCommand(enum FileCommand command) {
    if (editing) return;
    action(command);
    redraw();
}

static int top(int width) { return width>=574 ? LIST-21 : LIST; }

void DesktopCommand(enum FileCommand command,const char *filename) {

    if (!load(desktopPath)) { redraw(); return; }
    if (filename) {
        // The desktop hides the .lnk suffix. Operate on the link itself.
        int i=0;
        while (i<entries && strcmp(names[indexes[i]],filename)) i++;
        if (i==entries) {
            FileStatus("Item no longer available");
            RefreshDesktop();
            return;
        }
        selected=i;
        int rows=(view->bounds.h-27-top(view->bounds.w)-18)/20;
        first=max(0,selected-rows+1);
    }
    if (command!=FILE_SHOW) action(command);
    redraw();
}

static void text(Window *w,int x,int y,const char *s,int pixels,unsigned color) {
    char buf[256];
    int n=clamp(pixels/8,0,255);
    snprintf(buf,sizeof buf,"%.*s",n,s);
    if (n>3 && strlen(s)>(unsigned)n) strcpy(buf+n-3,"...");
    GuiDrawText(w,x,y,buf,color);
}
static Rect tool(int i,int width) {
    int cols=width>=574 ? 10 : 5;
    int size=(width-12)/cols;
    return (Rect){6+i%cols*size,30+(i/cols)*21,size-1,21};
}
static void paint(Window *w,int rows) {
    int width=w->bounds.w,y=top(width),foot=w->bounds.h-27;
    int edge=width-(entries>rows?24:7);
    GuiFillRect(w,(Rect){4,28,width-8,foot-28},FACE);
    for (int i=0;i<10;i++) {
        Rect r=tool(i,width);
        Bevel(w,r,1);
        GuiDrawText(w,r.x+r.w/2-4*(int)strlen(tools[i]),r.y+2,tools[i],BLACK);
    }
    GuiFillRect(w,(Rect){7,y-26,width-14,21},WHITE);
    const char *location=editing==ADDRESS?input:path;
    int skip=max(0,(int)strlen(location)-(width-36)/8);
    GuiDrawText(w,12,y-24,location+skip,INK);
    if (editing==ADDRESS) GuiFillRect(w,(Rect){12+8*strlen(location+skip),y-24,2,16},NAVY);
    Bevel(w,(Rect){6,y-3,edge-108,21},1);
    Bevel(w,(Rect){edge-102,y-3,102,21},1);
    GuiDrawText(w,12,y,bySize?"Name":descending?"Name v":"Name ^",BLACK);
    GuiDrawText(w,edge-94,y,!bySize?"Size":descending?"Size v":"Size ^",BLACK);
    y+=18;
    GuiFillRect(w,(Rect){6,y,edge-6,foot-y},WHITE);
    for (int j=0;j<rows && first+j<entries;j++) {
        int i=indexes[first+j],line=y+j*20;
        unsigned color=first+j==selected ? WHITE : INK;
        if (first+j==selected) GuiFillRect(w,(Rect){6,line,edge-6,20},NAVY);
        Icon(w,meta[i].icon,10,line+2,1);
        text(w,32,line+2,names[i],edge-138,color);
        char size[24];
        if (meta[i].folder) strcpy(size,"Folder");
        else snprintf(size,sizeof size,"%lu",meta[i].bytes);
        GuiDrawText(w,edge-94,line+2,size,color);
    }
    if (entries>rows) {
        int track=foot-y-36,thumb=max(5,track*rows/entries);
        GuiFillRect(w,(Rect){edge,y,18,foot-y},0xdfdfdf);
        Bevel(w,(Rect){edge,y,18,18},1);
        Bevel(w,(Rect){edge,foot-18,18,18},1);
        Bevel(w,(Rect){edge,y+18+(track-thumb)*first/(entries-rows),18,thumb},1);
        for (int i=0;i<5;i++) {
            GuiFillRect(w,(Rect){edge+8-i,y+6+i,2*i+1,1},BLACK);
            GuiFillRect(w,(Rect){edge+8-i,foot-7-i,2*i+1,1},BLACK);
        }
    }
    Bevel(w,(Rect){4,foot,width-8,23},0);
    if (!editing) text(w,10,foot+3,status,width-22,INK);
    else {
        const char *prompt=editing==REMOVE?"Delete?":editing==RENAME?"Rename":editing==ADDRESS?"Open path":"New folder";
        GuiDrawText(w,10,foot+3,prompt,NAVY);
        int left=18+8*strlen(prompt),chars=(width-left-130)/8;
        GuiFillRect(w,(Rect){left,foot+2,width-left-118,19},WHITE);
        const char *tail=input+max(0,(int)strlen(input)-chars);
        GuiDrawText(w,left+3,foot+3,tail,BLACK);
        if (editing!=REMOVE && editing!=ADDRESS)
            GuiFillRect(w,(Rect){left+4+8*strlen(tail),foot+3,2,16},NAVY);
        Bevel(w,(Rect){width-114,foot+1,40,21},1);
        Bevel(w,(Rect){width-72,foot+1,60,21},1);
        GuiDrawText(w,width-102,foot+3,"OK",BLACK);
        GuiDrawText(w,width-66,foot+3,"Cancel",BLACK);
    }
}

void ExplorerTitle(Window *w) { snprintf(w->title,sizeof w->title,"Explorer - %.28s",path); }

void Files(Window *w,enum Message msg,int a,int b) {
    if (msg==WM_TIMER) return;
    if (!view) { view=w; strcpy(path,"/"); load(home); }
    int width=w->bounds.w,y=top(width)+18,foot=w->bounds.h-27;
    int rows=(foot-y)/20;
    if (msg==WM_PAINT) { paint(w,rows); return; }
    if (msg==WM_CLICK) {
        if (editing) {
            if (b>=foot && a>=width-114) EditKey(a<width-74 ? KBD_ENTER : KBD_ESCAPE);
            return;
        }
        if (b>=y-44 && b<y-23) { editing=ADDRESS; strcpy(input,"/"); redraw(); return; }
        if (b>=y-21 && b<y) {
            int size=a>=width-(entries>rows?24:7)-102;
            descending=size==bySize ? !descending : size;
            bySize=size;
            RefreshFolder();
            return;
        }
        for (int i=0;i<10;i++) if (inside(tool(i,width),a,b)) { action(i); redraw(); return; }
        if (b<y || b>=foot) return;
        if (entries>rows && a>=width-24) {
            if (b<y+18) first=max(0,first-1);
            else if (b>=foot-18) first=min(entries-rows,first+1);
            else first=(b-y-18)*(entries-rows)/(foot-y-36);
            selected=clamp(selected,first,first+rows-1);
        } else if ((b-y)/20<rows && first+(b-y)/20<entries) {
            int item=first+(b-y)/20;

            static struct timespec last;
            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC,&now);
            long ms=(now.tv_sec-last.tv_sec)*1000+(now.tv_nsec-last.tv_nsec)/1000000;
            selected=item;
            if (previous==item && ms<500) {
                previous=-1;
                char file[256];
                if (current(file)) OpenItem(file);
            } else { previous=item; last=now; }
        }
    } else if (msg==WM_KEY) {
        if (!b || EditKey(a)) return;
        if (a==KBD_F6) { editing=ADDRESS; strcpy(input,"/"); }
        else if (a==KBD_BACKSPACE) action(1);
        else if (a==KBD_UP) selected=max(0,selected-1);
        else if (a==KBD_DOWN && entries) selected=min(entries-1,selected+1);
        else if (a==KBD_PAGE_UP) selected=max(0,selected-rows);
        else if (a==KBD_PAGE_DOWN && entries) selected=min(entries-1,selected+rows);
        else if (a==KBD_ENTER) { char file[256]; if (current(file)) OpenItem(file); }
        else if (a==KBD_F5) { load(path); RefreshDesktop(); }
        else if (a==KBD_F2) action(FILE_RENAME);
        else if (a==KBD_F7) action(FILE_NEW);
        else if (a==KBD_DELETE) action(FILE_DELETE);
        else return;
    }
    first=clamp(first,max(0,selected-rows+1),min(selected,max(0,entries-rows)));
    redraw();
}
