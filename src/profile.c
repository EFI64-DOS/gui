// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include "account.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

char home[128],documents[160],desktopPath[160],startPath[160],username[32];
Shortcut shortcuts[LINKS],icons[LINKS];
int shortcutCount,iconCount;
static int persistent;
static const Shortcut defaults[]={
    {"Explorer","/",FILES},{"Documents","@documents",DOCUMENTS},
    {"Desktop","@desktop",DESKTOP},{"Notes","@notes",NOTES},
    {"Task Manager","@monitor",MONITOR},{"Terminal","@terminal",TERMINAL},
    {"Preferences","@preferences",PREFERENCES}
};

static int folder(const char *path) {
    struct stat st;
    if (!stat(path,&st)) return S_ISDIR(st.st_mode) ? 0 : -1;
    return mkdir(path,0700) ? -1 : 1;
}

static int extension(const char *path,const char *suffix) {
    const char *dot=strrchr(path,'.');
    return dot && !strcasecmp(dot,suffix);
}

// Shortcuts contain one literal path or applet identifier, never shell code.
static int readLink(const char *path,char target[256]) {
    FILE *f=fopen(path,"rb");
    if (!f) return 0;
    size_t n=fread(target,1,255,f);
    int ok=n && !ferror(f) && fgetc(f)==EOF;
    fclose(f);
    target[n]=0;
    target[strcspn(target,"\r\n")]=0;
    return ok && (*target=='/' || *target=='@');
}

static int readItems(Shortcut *out,int limit,const char *dir) {
    static char names[LINKS][256];
    int n=efi64dos_syscall(SYS_LIST_NAMES,(uintptr_t)dir,(uintptr_t)names,limit);
    int used=0;
    for (int i=0;i<n;i++) {
        char path[256];
        if (names[i][0]=='.' || snprintf(path,sizeof path,"%s/%s",dir,names[i])>=256) continue;
        Shortcut *s=out+used;
        snprintf(s->label,sizeof s->label,"%s",names[i]);
        strcpy(s->filename,s->label);
        struct stat st;
        s->directory=!stat(path,&st) && S_ISDIR(st.st_mode);
        if (!s->directory && extension(path,".lnk")) {
            if (!readLink(path,s->target)) continue;
            char *dot=strrchr(s->label,'.');
            if (dot) *dot=0;
        } else strcpy(s->target,path);
        if (!strcmp(s->target,"@monitor")) {
            s->icon=MONITOR;
            if (!strcmp(s->label,"Monitor")) strcpy(s->label,"Task Manager");
        }
        else if (!strcmp(s->target,"@terminal")) s->icon=TERMINAL;
        else if (!strcmp(s->target,"@preferences")) s->icon=PREFERENCES;
        else if (!strcmp(s->target,"@notes")) s->icon=NOTES;
        else if (!strcmp(s->target,"@desktop")) s->icon=DESKTOP;
        else if (!strcmp(s->target,"@documents")) s->icon=DOCUMENTS;
        else if (!strcmp(s->target,"/")) s->icon=FILES;
        else s->icon=FileIcon(s->target,!stat(s->target,&st) && S_ISDIR(st.st_mode));
        used++;
    }
    return used;
}

void ReloadLinks(void) {
    icons[0]=defaults[0];
    icons[1]=defaults[1];
    iconCount=2;
    if (persistent) {
        iconCount+=readItems(icons+2,LINKS-2,desktopPath);
        shortcutCount=readItems(shortcuts,LINKS,startPath);
        for (int j=5;j<=6;j++) {
            int found=0;
            for (int i=0;i<shortcutCount;i++) found|=!strcmp(shortcuts[i].target,defaults[j].target);
            if (!found && shortcutCount<LINKS) shortcuts[shortcutCount++]=defaults[j];
        }
    } else {
        memcpy(shortcuts,defaults,sizeof defaults);
        shortcutCount=sizeof defaults/sizeof *defaults;
    }
}

void ProfileInit(void) {
    OsAccount a={0};
    if (!efi64dos_syscall(SYS_ACCOUNT,ACCOUNT_PROFILE,(uintptr_t)&a,0)) {
        strcpy(home,a.home);
        strcpy(username,a.name);
        snprintf(documents,sizeof documents,"%s/Documents",home);
        snprintf(desktopPath,sizeof desktopPath,"%s/Desktop",home);
        snprintf(startPath,sizeof startPath,"%s/.start",home);
        if (folder(desktopPath)>=0 && folder(documents)>=0) {
            int created=folder(startPath);
            persistent=created>=0;
            if (created>0) for (unsigned i=0;i<sizeof defaults/sizeof *defaults;i++) {
                char path[256];
                snprintf(path,sizeof path,"%s/%s.lnk",startPath,defaults[i].label);
                FILE *f=fopen(path,"wb");
                if (f) { fputs(defaults[i].target,f); fclose(f); }
            }
        }
    }
    if (!persistent) {
        strcpy(username,"No profile");
        strcpy(home,"/");
        *documents=*desktopPath=*startPath=0;
    }
    ReloadLinks();
}

#ifdef FILE_CLIENT
void OpenItem(const char *path) {
    char target[256];
    if (extension(path,".lnk")) {
        if (!readLink(path,target)) { FileStatus("Invalid shortcut"); return; }
        path=target;
    }
    if (!strcmp(path,"@preferences")) { Launch(PREFERENCES,NULL); return; }
    if (!strcmp(path,"@notes")) { Launch(NOTES,NULL); return; }
    if (!strcmp(path,"@monitor")) { Launch(MONITOR,NULL); return; }
    if (!strcmp(path,"@terminal")) { Launch(TERMINAL,NULL); return; }
    if (!strcmp(path,"@documents")) path=documents;
    if (!strcmp(path,"@desktop")) path=desktopPath;
    struct stat st;
    if (!*path || stat(path,&st)) { FileStatus("Location unavailable"); return; }
    if (S_ISDIR(st.st_mode)) {
        if (FolderMode()) Explore(path);
        else Launch(FILES,path);
    }
    else if (extension(path,".exe")) RunProgram(path);
    else if (S_ISREG(st.st_mode) && (extension(path,".txt") || extension(path,".c") ||
             extension(path,".h") || extension(path,".cpp") || extension(path,".rs") ||
             extension(path,".sh") || extension(path,".py") || extension(path,".cmake") ||
             extension(path,".json") || extension(path,".md"))) Launch(NOTES,path);
    else {
        char info[100];
        const char *leaf=strrchr(path,'/');
        snprintf(info,sizeof info,"%.18s   %lu bytes   %03o",leaf?leaf+1:path,
                 (unsigned long)st.st_size,(unsigned)st.st_mode&0777);
        FileStatus(info);
    }
}
#endif
