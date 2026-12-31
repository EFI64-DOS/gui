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

#include <ctype.h>
#include <sys/stat.h>

enum { TABS=8, OPEN=1, SAVE_AS, FIND };
typedef struct {
    char path[256],*data;
    int len,pos,capacity,dirty,top,left;
    int *lines,count,lineCap;
} Document;
static Document docs[TABS];
static int active,total,prompt,confirm;
static char entry[256],status[128];

static int reserve(Document *d,int size) {
    if (d->capacity>=size) return 1;
    int cap=max(size,d->capacity<4096?4096:d->capacity*2);
    char *p=realloc(d->data,cap);
    if (!p) return 0;
    d->data=p; d->capacity=cap;
    return 1;
}
static int lineSpace(Document *d,int n) {
    if (n<=d->lineCap) return 1;
    int cap=max(n,2*d->lineCap+32);
    int *p=realloc(d->lines,cap*sizeof *p);
    if (!p) return 0;
    d->lines=p; d->lineCap=cap;
    return 1;
}
static int reindex(Document *d) {
    d->count=1;
    if (!lineSpace(d,1)) return 0;
    d->lines[0]=0;
    for (int i=0;i<d->len;i++) if (d->data[i]=='\n') {
        if (!lineSpace(d,d->count+1)) return 0;
        d->lines[d->count++]=i+1;
    }
    return 1;
}
static int row(Document *d) {
    int lo=0,hi=d->count;
    while (lo+1<hi) {
        int mid=(lo+hi)/2;
        if (d->pos<d->lines[mid]) hi=mid; else lo=mid;
    }
    return lo;
}
static int end(Document *d,int y) {
    int e=y+1<d->count?d->lines[y+1]-1:d->len;
    return e>d->lines[y] && d->data[e-1]=='\r'?e-1:e;
}
static const char *label(Document *d) {
    const char *p=strrchr(d->path,'/');
    return p?p+1:*d->path?d->path:"Untitled";
}
static void release(Document *d) {
    free(d->lines); free(d->data); *d=(Document){0};
}
static void loadFile(const char *file) {
    if (strlen(file)>=sizeof docs[0].path) { strcpy(status,"Path too long"); return; }
    for (int i=0;*file && i<total;i++) if (!strcmp(file,docs[i].path)) { active=i; return; }
    int reuse=total && !docs[active].dirty && !docs[active].path[0] && *file;
    if (!reuse && total==TABS) { strcpy(status,"Close a tab with F8 first"); return; }
    Document d={0};
    strcpy(d.path,file);
    if (!reserve(&d,1)) goto fail;
    if (*file) {
        FILE *fp=fopen(file,"rb");
        if (!fp) goto fail;
        int ok=1;
        for (;;) {
            if (!reserve(&d,d.len+4097)) { ok=0; break; }
            size_t n=fread(d.data+d.len,1,4096,fp);
            if (memchr(d.data+d.len,0,n)) { ok=0; break; }
            d.len+=n;
            if (n<4096) { ok=feof(fp) && !ferror(fp); break; }
        }
        fclose(fp);
        if (!ok) goto fail;
    }
    d.data[d.len]=0;
    if (!reindex(&d)) goto fail;
    if (reuse) release(docs+active);
    else active=total++;
    docs[active]=d;
    return;
fail:
    release(&d);
    strcpy(status,"Cannot load text file or out of memory");
}
void OpenNote(const char *file) {
    if (InClient()!=NOTES) { Launch(NOTES,file); return; }
    loadFile(file);
}
static void save(Document *d,const char *path) {
    struct stat st;
    int existing=stat(path,&st)==0;
    if (existing && strcmp(path,d->path)) { strcpy(status,"Name already in use"); return; }
    if (existing) {
        int check=S_ISREG(st.st_mode)?open(path,O_WRONLY):-1;
        if (check<0) { strcpy(status,"Read-only file"); return; }
        close(check);
    }
    char tmp[256];
    if (snprintf(tmp,sizeof tmp,"%s.notes-%d",path,getpid())>=(int)sizeof tmp) {
        strcpy(status,"Path too long"); return;
    }
    int fd=open(tmp,O_CREAT|O_EXCL|O_WRONLY,0600);
    if (fd<0) { strcpy(status,"Cannot create temporary file"); return; }
    int n=0;
    while (n<d->len) {
        ssize_t size=write(fd,d->data+n,d->len-n);
        if (size<=0) break;
        n+=size;
    }
    int ok=n==d->len && (!existing || !fchmod(fd,st.st_mode&0777)) && !fsync(fd);
    if (close(fd) || !ok || rename(tmp,path)) {
        unlink(tmp); strcpy(status,"Cannot save. Original kept."); return;
    }
    if (path!=d->path) strcpy(d->path,path);
    d->dirty=0;
    strcpy(status,"Saved");
    RefreshDesktop();
}

static void edit(Document *d,int key) {
    int y=row(d),col=d->pos-d->lines[y];
    if (key==KBD_HOME) d->pos=d->lines[y];
    else if (key==KBD_END) d->pos=end(d,y);
    else if (key==KBD_LEFT && d->pos) {
        d->pos--;
        if (d->pos && d->data[d->pos]=='\n' && d->data[d->pos-1]=='\r') d->pos--;
    } else if (key==KBD_RIGHT && d->pos<d->len) {
        if (d->data[d->pos]=='\r' && d->data[d->pos+1]=='\n') d->pos++;
        d->pos++;
    } else if (key==KBD_UP || key==KBD_DOWN || key==KBD_PAGE_UP || key==KBD_PAGE_DOWN) {
        int step=key==KBD_UP?-1:key==KBD_DOWN?1:key==KBD_PAGE_UP?-12:12;
        y=clamp(y+step,0,d->count-1);
        d->pos=min(end(d,y),d->lines[y]+col);
    } else if (key==KBD_DELETE || key==KBD_BACKSPACE) {
        int a=d->pos,b=a;
        if (key==KBD_BACKSPACE) {
            if (!a) return;
            if (d->data[--a]=='\n' && a && d->data[a-1]=='\r') a--;
        } else {
            if (b==d->len) return;
            if (d->data[b++]=='\r' && d->data[b]=='\n') b++;
        }
        memmove(d->data+a,d->data+b,d->len-b+1);
        d->len-=b-a; d->pos=a; d->dirty=1; reindex(d);
    } else if (key==KBD_TAB || key==KBD_ENTER || (key>=32 && key<=126)) {
        if (!reserve(d,d->len+5) || !lineSpace(d,d->count+1)) { strcpy(status,"Out of memory"); return; }
        int n=key==KBD_TAB?4-col%4:1;
        if (key==KBD_ENTER && d->count>1 && d->lines[1]>1 && d->data[d->lines[1]-2]=='\r') n=2;
        memmove(d->data+d->pos+n,d->data+d->pos,d->len-d->pos+1);
        memset(d->data+d->pos,key==KBD_TAB?' ':key,n);
        d->pos+=n; d->len+=n;
        if (key==KBD_ENTER) d->data[d->pos-1]='\n';
        d->dirty=1; reindex(d);
    }
}
static int token(const char *s,int n,int hash,unsigned *color) {
    *color=INK;
    if ((hash && *s=='#') || (n>=2 && *s=='/' && s[1]=='/')) { *color=0x167039; return n; }
    if (*s=='"' || *s==39) {
        *color=0xa52916;
        int i=1;
        while (i<n) {
            char ch=s[i++];
            if (ch==*s) break;
            if (ch==92 && i<n) i++;
        }
        return i;
    }
    if (!isalnum((unsigned char)*s) && *s!='_') return 1;
    int i=1;
    while (i<n && (isalnum((unsigned char)s[i]) || s[i]=='_')) i++;
    if (isdigit(*s)) *color=0x723b9b;
    else if (i<30) {
        char word[32];
        snprintf(word,sizeof word," %.*s ",i,s);
        if (strstr(" auto break case char class const continue def do else enum extern false float fn for from if import in include int let long match mut namespace new null None pass pub return self short signed sizeof static struct switch template true typedef unsigned use var void while yield function then fi done endfunction set project add_executable ",word))
            *color=0x0037ba;
    }
    return i;
}
static void paintLine(Window *w,Document *d,int y,int py,int cols) {
    char number[16],run[256];
    snprintf(number,sizeof number,"%5d",y+1);
    GuiDrawText(w,8,py,number,0x64696f);
    const char *s=d->data+d->lines[y],*ext=strrchr(d->path,'.');
    int n=end(d,y)-d->lines[y],hash=ext && (!strcmp(ext,".py") || !strcmp(ext,".sh") || !strcmp(ext,".cmake") || !strcmp(ext,".txt"));
    for (int i=0;i<n && i<d->left+cols;) {
        unsigned color;
        int next=i+token(s+i,n-i,hash,&color);
        int a=max(i,d->left),b=min(next,d->left+cols);
        while (a<b) {
            int k=min(b-a,255);
            for (int j=0;j<k;j++) run[j]=s[a+j]=='\t'?' ':s[a+j];
            run[k]=0;
            GuiDrawText(w,57+8*(a-d->left),py,run,color);
            a+=k;
        }
        i=next;
    }
}
static void keypress(Document *d,int k) {
    status[0]=0;
    if (k!=KBD_F8) confirm=0;
    if (prompt) {
        size_t n=strlen(entry);
        if (k==KBD_ESCAPE) prompt=0;
        else if (k==KBD_BACKSPACE && n) entry[n-1]=0;
        else if (k>=32 && k<=126 && n+1<sizeof entry) { entry[n]=k; entry[n+1]=0; }
        else if (k==KBD_ENTER && n) {
            if (prompt==OPEN) loadFile(entry);
            else if (prompt==SAVE_AS) save(d,entry);
            else {
                char *hit=strstr(d->data+min(d->len,d->pos+1),entry);
                if (!hit) hit=strstr(d->data,entry);
                if (hit) d->pos=hit-d->data;
                else strcpy(status,"No match");
            }
            prompt=0;
        }
        return;
    }
    if (k==KBD_F3) loadFile("");
    else if (k==KBD_F6) active=(active+1)%total;
    else if (k==KBD_F8) {
        if (d->dirty && !confirm) { confirm=1; strcpy(status,"Press F8 again to discard this tab"); return; }
        confirm=0;
        release(d);
        --total;
        memmove(d,d+1,(total-active)*sizeof *d);
        docs[total]=(Document){0};
        if (!total) loadFile("");
        else active=min(active,total-1);
    } else if (k==KBD_F2 && *d->path) save(d,d->path);
    else if (k==KBD_F2 || k==KBD_F7 || k==KBD_F5 || k==KBD_F9) {
        prompt=k==KBD_F5?OPEN:k==KBD_F9?FIND:SAVE_AS;
        entry[0]=0;
        if (prompt!=FIND) snprintf(entry,sizeof entry,"%s/",documents);
    } else edit(d,k);
}

void Notes(Window *w,enum Message msg,int a,int b) {
    if (!total) loadFile("");
    if (!total) return;
    Document *d=docs+active;
    int cols=max(1,(w->bounds.w-66)/8),rows=max(1,(w->bounds.h-112)/16);
    int tab=(w->bounds.w-8)/total;
    if (msg==WM_CLICK && !prompt) {
        confirm=0;
        if (b>=28 && b<54 && a>=5 && (a-5)/80<6) {
            int keys[]={KBD_F3,KBD_F5,KBD_F2,KBD_F7,KBD_F9,KBD_F8};
            keypress(d,keys[(a-5)/80]);
        } else if (b>=54 && b<78) active=clamp((a-4)/tab,0,total-1);
        else if (b>=80 && b<80+rows*16) {
            int y=min(d->count-1,d->top+(b-80)/16);
            d->pos=min(end(d,y),d->lines[y]+d->left+max(0,a-57)/8);
        }
        refresh(w);
    }
    if (msg==WM_KEY && b) { keypress(d,a); refresh(w); }
    if (!total) return;
    d=docs+active;
    snprintf(w->title,sizeof w->title,"%s%.28s - Notes",d->dirty?"*":"",label(d));
    if (msg!=WM_PAINT) return;
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},FACE);
    const char *names[]={"New F3","Open F5","Save F2","As F7","Find F9","Close F8"};
    for (int i=0;i<6 && 85+i*80<=w->bounds.w;i++) {
        Bevel(w,(Rect){5+80*i,30,79,23},1);
        GuiDrawText(w,11+80*i,33,names[i],BLACK);
    }
    for (int i=0;i<total;i++) {
        char title[96];
        snprintf(title,sizeof title,"%s%.*s",docs[i].dirty?"*":"",max(1,tab/8-3),label(docs+i));
        GuiFillRect(w,(Rect){4+i*tab,55,tab-1,22},i==active?0x000080:0xdddddd);
        GuiDrawText(w,9+i*tab,58,title,i==active?WHITE:INK);
    }
    int y=row(d),col=d->pos-d->lines[y];
    d->top=clamp(d->top,max(0,y-rows+1),y);
    d->left=clamp(d->left,max(0,col-cols+1),col);
    GuiFillRect(w,(Rect){4,78,w->bounds.w-8,w->bounds.h-104},WHITE);
    GuiFillRect(w,(Rect){4,78,49,w->bounds.h-104},0xeeeeee);
    for (int i=0;i<rows && i+d->top<d->count;i++)
        paintLine(w,d,d->top+i,80+16*i,cols);
    GuiFillRect(w,(Rect){56+8*(col-d->left),80+16*(y-d->top),2,15},BLACK);
    char info[384];
    if (prompt) snprintf(info,sizeof info,"%s: %s_",prompt==OPEN?"Open":prompt==FIND?"Find":"Save as",
        entry+max(0,(int)strlen(entry)-cols+6));
    else snprintf(info,sizeof info,"Ln %d  Col %d   %s",y+1,col+1,*status?status:"F6 Next tab");
    footer(w,info);
}

int NotesDirty(void) {
    for (int i=0;i<total;i++) if (docs[i].dirty) {
        active=i; confirm=prompt=0;
        strcpy(status,"Unsaved tab. F2 saves, F8 closes");
        return 1;
    }
    return 0;
}
