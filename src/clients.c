// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>

static void refresh(Window *w) {
    InvalidateRect(w->id,(Rect){4,28,w->bounds.w-8,w->bounds.h-32});
}

static void footer(Window *w,const char *s) {
    int y=w->bounds.h-26;
    Bevel(w,(Rect){4,y,w->bounds.w-8,22},0);
    GuiDrawText(w,12,y+3,s,INK);
}

static char text[2048],noteStatus[48]="F2 Save copy in Documents";
static int unsaved,position,discard;

void OpenNote(const char *file) {
    if (InClient()!=NOTES) { Launch(NOTES,file); return; }
    if (unsaved) {
        strcpy(noteStatus,"Save edits with F2 before opening");
        return;
    }
    char buf[sizeof text];
    FILE *in=fopen(file,"rb");
    if (!in) { strcpy(noteStatus,"Cannot read document"); return; }
    size_t n=fread(buf,1,sizeof buf,in);
    int failed=ferror(in);
    fclose(in);
    if (failed || n==sizeof buf || memchr(buf,0,n)) {
        strcpy(noteStatus,"Requires plain text under 2 KiB");
        return;
    }
    int out=0;
    for (size_t i=0;i<n;i++) if (buf[i]!='\r') text[out++]=buf[i];
    text[out]=0;
    position=out; discard=0;
    snprintf(noteStatus,sizeof noteStatus,"%.17s  F2 Save copy",strrchr(file,'/')+1);
}

static void saveNote(void) {
    discard=0;
    strcpy(noteStatus,"Could not save document");
    if (!*documents) return;
    for (int i=1;i<=128;i++) {
        char file[208];
        snprintf(file,sizeof file,"%s/Note%d.txt",documents,i);
        int fd=open(file,O_WRONLY|O_CREAT|O_EXCL,0600);
        if (fd<0) {
            if (errno==EEXIST) continue;
            return;
        }
        int n=strlen(text),written=write(fd,text,n);
        if (close(fd) || written!=n) { unlink(file); return; }
        unsaved=0;
        snprintf(noteStatus,sizeof noteStatus,"Saved Documents/Note%d.txt",i);
        RefreshDesktop();
        return;
    }
}

void Notes(Window *w,enum Message msg,int a,int b) {
    int length=strlen(text);
    if (msg==WM_CLICK && b>=31 && b<54) {
        if (a>=8 && a<79) a=KBD_F3;
        else if (a>=81 && a<209) a=KBD_F2;
        else return;
        msg=WM_KEY; b=1;
    }
    if (msg==WM_KEY && b) {
        if (a==KBD_F2) { saveNote(); refresh(w); return; }
        if (a==KBD_F3) {
            if (unsaved && !discard) {
                strcpy(noteStatus,"New again discards edits");
                discard=1;
            } else {
                text[0]=0;
                unsaved=position=discard=0;
                strcpy(noteStatus,"New document");
            }
            refresh(w);
            return;
        }
        if (a==KBD_LEFT || a==KBD_RIGHT || a==KBD_HOME || a==KBD_END) {
            if (a==KBD_LEFT && position) position--;
            if (a==KBD_RIGHT && position<length) position++;
            if (a==KBD_HOME) position=0;
            if (a==KBD_END) position=length;
            refresh(w);
            return;
        }
        if (a==KBD_BACKSPACE && position) {
            position--;
            memmove(text+position,text+position+1,length-position);
        } else if (a==KBD_DELETE && position<length) {
            memmove(text+position,text+position+1,length-position);
        } else if (a==KBD_ENTER || (a>=32 && a<=126)) {
            if (length==sizeof text-1) {
                strcpy(noteStatus,"Full. Save a copy with F2.");
                refresh(w); return;
            }
            memmove(text+position+1,text+position,length-position+1);
            text[position++]=a==KBD_ENTER ? '\n' : a;
        } else return;
        unsaved=1; discard=0;
        strcpy(noteStatus,"Unsaved   F2 Save to Documents");
        refresh(w);
    }
    if (msg!=WM_PAINT) return;
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},0xffffe2);
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,29},FACE);
    Bevel(w,(Rect){8,31,71,23},1);
    Bevel(w,(Rect){81,31,128,23},1);
    GuiDrawText(w,16,34,"New  F3",BLACK);
    GuiDrawText(w,89,34,"Save copy   F2",BLACK);
    int cols=(w->bounds.w-32)/8,rows=min(128,(w->bounds.h-92)/18);
    int line=0,x=0,caret=0,caretX=0;
    static int starts[2049];
    for (int i=0;i<length;i++) {
        if (text[i]=='\n' || ++x==cols) { starts[++line]=i+1; x=0; }
        if (i+1==position) { caret=line; caretX=x; }
    }
    int first=max(0,caret-rows+1);
    for (int j=first;j<=line && j<first+rows;j++) {
        int start=starts[j],end=j<line ? starts[j+1] : length;
        if (end>start && text[end-1]=='\n') end--;
        char saved=text[end]; text[end]=0;
        GuiDrawText(w,14,61+18*(j-first),text+start,INK);
        text[end]=saved;
    }
    GuiFillRect(w,(Rect){13+8*caretX,61+18*(caret-first),2,16},BLACK);
    footer(w,noteStatus);
}

int NotesDirty(void) {
    if (unsaved) {
        strcpy(noteStatus,"Save F2 or discard with New");
    }
    return unsaved;
}
