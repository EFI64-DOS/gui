// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "gui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>

enum { APPS, PROCESSES, SERVICES, PERFORMANCE, NETWORK, USERS, TABS };
enum { NEW_TASK=100, END_APP, END_PROCESS, END_TREE, OFFLINE, DHCP };
enum { SAMPLES=96, TABLE=85, STEP=20 };
static const char *const tabs[]={"Applications","Processes","Services","Performance","Networking","Users"};
static const char *const compact[]={"Apps","Tasks","Services","CPU/RAM","Network","Users"};
static const char *const priorities[]={"Low","Normal","High"};
static Window *win;
static OsTaskSample samples[2],*data=samples;
static int tab,paused,selected,first,rows[OS_TASK_LIMIT],nrows,sort=1,reverse,adapter;
static unsigned cpu,ram,handles,usage[OS_TASK_LIMIT],cpuGraph[SAMPLES],memGraph[SAMPLES];
static unsigned incoming[OS_ADAPTER_LIMIT][SAMPLES],outgoing[OS_ADAPTER_LIMIT][SAMPLES];
static int prompt,subject,mine,showOwner,interval=1,countdown;
static uint64_t born;
static char command[180],message[128];

static int width(void) { return win->bounds.w; }
static int height(void) { return win->bounds.h; }
static void repaint(void) {
    InvalidateRect(win->id,(Rect){4,28,width()-8,height()-32});
}
void TaskExited(int pid,int status) {
    if (!win || prompt) return;
    if (status==127<<8) snprintf(message,sizeof message,"PID %d: program not found",pid);
    else if (status&127) snprintf(message,sizeof message,"PID %d ended by signal %d",pid,status&127);
    else snprintf(message,sizeof message,"PID %d exited with status %d",pid,status>>8);
    repaint();
}
static void note(const char *s) { snprintf(message,sizeof message,"%s",s); }
static void text(int x,int y,int pixels,const char *s,unsigned color) {
    char buf[160];
    snprintf(buf,sizeof buf,"%.*s",max(0,pixels/8),s);
    GuiDrawText(win,x,y,buf,color);
}
static void button(Rect r,const char *s,int down) {
    Bevel(win,r,!down);
    int left=max(2,(r.w-(int)strlen(s)*8)/2);
    text(r.x+left,r.y+(r.h-16)/2,r.w-left-1,s,down?NAVY:BLACK);
}
static Rect column(int i,int count,int y,int h) {
    int x=(width()-20)*i/count;
    return (Rect){10+x,y,(width()-20)*(i+1)/count-x,h};
}
static void push(unsigned *history,unsigned val) {
    memmove(history,history+1,(SAMPLES-1)*sizeof *history);
    history[SAMPLES-1]=val;
}
static uint64_t ticks(OsTaskSample *s) { return s->user+s->system+s->idle; }

static void sample(void) {
    OsTaskSample *prev=data,*next=prev==samples?samples+1:samples;
    if (efi64dos_syscall(SYS_TASK_SAMPLE,(uintptr_t)next,sizeof *next,0)<0) {
        note("Task data unavailable. Update KERNEL.EXE.");
        return;
    }
    data=next;
    uint64_t delta=ticks(data)-ticks(prev);
    unsigned ms=data->uptimeMs-prev->uptimeMs;
    int timed=prev->hz && ms>=200 && delta;
    ram=data->total ? (data->total-data->available)*100/data->total : 0;
    if (timed) {
        cpu=100-(data->idle-prev->idle)*100/delta;
        push(cpuGraph,cpu);
        push(memGraph,ram);
        for (unsigned i=0;i<data->adapters;i++) {
            push(incoming[i],(data->net[i].received-prev->net[i].received)*1000/ms);
            push(outgoing[i],(data->net[i].sent-prev->net[i].sent)*1000/ms);
        }
    }
    handles=0;
    for (unsigned i=0;i<data->count;i++) {
        OsTask *p=data->tasks+i;
        for (int k=0;k<MAX_WINDOWS;k++) {
            Window *v=WindowById(k);
            if (v->open && v->pid==p->pid && v->kind!=TERMINAL)
                snprintf(p->name,sizeof p->name,"%s",v->kind==MONITOR?"Task Manager":
                         v->kind==PREFERENCES?"Preferences":v->kind==FILES?"Explorer":"Notes");
        }
        handles+=p->handles;
        usage[i]=0;
        if (timed) for (unsigned j=0;j<prev->count;j++) {
            OsTask *q=prev->tasks+j;
            if (q->pid==p->pid && q->start==p->start) {
                usage[i]=min(100,(p->ticks-q->ticks)*100/delta);
                break;
            }
        }
    }
}

static int cmp(int i,int j) {
    OsTask *p=data->tasks+i,*q=data->tasks+j;
    switch (sort) {
    case 0: return strcasecmp(p->name,q->name);
    case 2: return showOwner ? strcasecmp(p->owner,q->owner) : p->uid-q->uid;
    case 3: return p->tty-q->tty;
    case 4: return p->state-q->state;
    case 5: return (int)usage[i]-(int)usage[j];
    case 6: return (p->bytes>q->bytes)-(p->bytes<q->bytes);
    }
    return p->pid-q->pid;
}
static int page(void) { return max(1,(height()-TABLE-104)/STEP); }
static int keyAt(int i) {
    if (i<0 || i>=nrows) return -1;
    return tab==PROCESSES || tab==USERS ? data->tasks[rows[i]].pid : rows[i];
}
static void keepVisible(void) {
    selected=clamp(selected,0,max(0,nrows-1));
    first=clamp(first,max(0,selected-page()+1),min(selected,max(0,nrows-page())));
}
static void rebuild(int id) {
    nrows=0;
    int uid=mine ? getuid() : 0;
    if (tab==APPS) {
        for (int i=0;i<MAX_WINDOWS;i++) {
            Window *w=WindowById(i);
            if (w && w->open) rows[nrows++]=i;
        }
    } else if (tab==PROCESSES || tab==USERS) {
        for (unsigned i=0;i<data->count;i++) {
            OsTask *p=data->tasks+i;
            if (tab==PROCESSES && mine && p->uid!=uid) continue;
            if (tab==USERS && !p->leader) continue;
            int j=nrows++;
            if (tab==PROCESSES) while (j && (reverse?1:-1)*cmp(i,rows[j-1])>0) {
                rows[j]=rows[j-1]; j--;
            }
            rows[j]=i;
        }
    }
    for (int i=0;i<nrows;i++) if (keyAt(i)==id) selected=i;
    keepVisible();
}
static void update(int poll) {
    int id=keyAt(selected);
    if (poll) sample();
    rebuild(id);
    repaint();
}
static void choose(int t) {
    tab=t; selected=first=prompt=mine=0;
    note("");
    rebuild(-1);
    repaint();
}
int TaskCancel(void) {
    if (!prompt) return 0;
    prompt=0;
    note("Cancelled");
    repaint();
    return 1;
}

static void control(int pid,uint64_t start,int cmd) {
    if (efi64dos_syscall(SYS_TASK_CONTROL,pid,start,cmd)<0) {
        int err=efi64dos_syscall(SYS_ERROR,0,0,0);
        note(err==EPERM ? "Protected process or insufficient permission" : "Process no longer available");
    } else note(cmd==TASK_END || cmd==TASK_KILL_TREE ? "Termination requested" : "Process updated");
    update(1);
}
static void run(void) {
    char *args[18],*s=command;
    int n=0;
    while (*s) {
        while (*s==' ') s++;
        if (!*s) break;
        if (n==17) { note("Too many arguments"); return; }
        if (*s=='"') {
            args[n++]=++s;
            s=strchr(s,'"');
            if (!s) { note("Missing closing quote"); return; }
        } else {
            args[n++]=s;
            while (*s && *s!=' ') s++;
        }
        if (*s) *s++=0;
    }
    int bg=n && !strcmp(args[n-1],"&");
    if (bg) n--;
    if (!n) { note("Enter a program name"); return; }
    args[n]=NULL;
    if (!strcasecmp(args[0],"explorer")) { Launch(FILES,n>1 ? args[1] : home); return; }
    if (!strcasecmp(args[0],"notes")) { Launch(NOTES,NULL); return; }
    if (!strcasecmp(args[0],"terminal")) { Launch(TERMINAL,NULL); return; }
    int pid=RunTask(args,bg);
    if (pid<0) note("Could not run program or nonzero exit");
    else if (bg) {
        choose(PROCESSES);

        note("Background task requested");
    } else note("Terminal requested");
}
static void confirm(void) {
    int op=prompt;
    prompt=0;
    note("");
    if (op==OFFLINE || op==DHCP) {
        int rc=efi64dos_syscall(SYS_TASK_SERVICE,op==OFFLINE?SERVICE_OFFLINE:SERVICE_DHCP,adapter,0);
        note(rc<0?"Network change denied or failed":op==OFFLINE?"Network stopped":"DHCP started");
        update(1);
    } else if (op==NEW_TASK) run();
    else if (op==END_APP) {
        Window *target=WindowById(subject);
        if (target && target->open && target->pid==(int)born) CloseWindow(subject);
        else note("Window already closed");
        rebuild(-1);
    }
    else control(subject,born,op==END_TREE?TASK_KILL_TREE:TASK_END);
    repaint();
}
static void begin(int op) {
    prompt=op;
    command[0]=0;
    if (op==NEW_TASK) note("Program and arguments. Append & for a background task.");
    else if (op==OFFLINE) note("Stop networking for all terminals?");
    else if (op==DHCP) snprintf(message,sizeof message,"Start DHCP on net%d for all terminals?",adapter);
    else if (op==END_APP) {
        subject=rows[selected];
        born=WindowById(subject)->pid;
        snprintf(message,sizeof message,"Close %s?",WindowById(subject)->title);
    } else {
        OsTask *p=data->tasks+rows[selected];
        subject=p->pid; born=p->start;
        snprintf(message,sizeof message,"End %s%d (%.24s)?",op==END_TREE?"tree of PID ":"PID ",subject,p->name);
    }
    repaint();
}

static int actions(void) {
    static const int count[]={5,5,2,0,2,2};
    return count[tab];
}
static const char *actionName(int i) {
    static const char *const apps[]={"Switch To","End Task","Go to PID","Tile","Cascade"};
    static const char *const proc[]={"End","End Tree","Suspend","Priority","Go to TTY"};
    if (tab==SERVICES) return i ? (data->network<0?"Start DHCP":"Stop network") : "Flush disk writes";
    if (tab==APPS) return apps[i];
    if (tab==PROCESSES) {
        if (i==2 && nrows && data->tasks[rows[selected]].state=='T') return "Resume";
        return proc[i];
    }
    if (tab==USERS) return i?"Processes":"Switch To";
    return i?"Next adapter":"Previous adapter";
}
static void action(int i) {
    if (tab==SERVICES) {
        if (getuid()) note("Administrator access required");
        else if (!i) note(efi64dos_syscall(SYS_TASK_SERVICE,SERVICE_FLUSH,0,0)<0?"Flush failed":"Disk buffers flushed");
        else if (!data->adapters) note("No network adapter");
        else begin(data->network<0?DHCP:OFFLINE);
        repaint();
        return;
    }
    if (tab==NETWORK) {
        if (data->adapters>1) adapter=(adapter+data->adapters+(i?1:-1))%data->adapters;
        else note("No other adapters");
        repaint();
        return;
    }
    if (!nrows) return;
    int idx=rows[selected];
    if (tab==APPS) {
        if (i==0) ShowApplet(idx);
        if (i==1) begin(END_APP);
        if (i==2) { choose(PROCESSES); rebuild(WindowById(idx)->pid); }
        if (i>=3) {
            if (nrows<2) note("Open another window to arrange it");
            else ArrangeWindows(i==3);
        }
    } else {
        OsTask *p=data->tasks+idx;
        if (tab==USERS && i==1) {
            choose(PROCESSES);
            rebuild(p->pid);
        } else if (tab==USERS || i==4) {
            for (int k=0;k<MAX_WINDOWS;k++) {
                Window *v=WindowById(k);
                if (v && v->open && v->kind==TERMINAL && v->pid && v->tty==p->tty) {
                    ShowApplet(k);
                    return;
                }
            }
            if ((unsigned)p->tty==data->tty) note("Already on this terminal");
            else if (efi64dos_syscall(SYS_SWITCH_TTY,p->tty,0,0)<0) note("Switch denied");
            else note("Terminal switch requested");
        } else if (i<2) begin(i==0?END_PROCESS:END_TREE);
        else if (i==2) {
            for (int k=0;k<MAX_WINDOWS;k++) {
                Window *v=WindowById(k);
                if (v->open && v->pid==p->pid && v->kind!=TERMINAL && p->state!='T') {
                    note("Desktop paint clients must remain responsive");
                    repaint();
                    return;
                }
            }
            control(p->pid,p->start,p->state=='T'?TASK_RESUME:TASK_STOP);
        }
        else control(p->pid,p->start,p->priority==1?TASK_LOW:
                     p->priority==0 && getuid() ? TASK_LOW : TASK_NORMAL+p->priority+1);
    }
    repaint();
}

static void table(void) {
    static const char *const heads[]={"Image name","PID","UID","TTY","State","CPU %","KiB"};
    int unit=(width()-20)/10;
    int x[]={10,10+unit*3,10+unit*4,10+unit*5,10+unit*6,10+unit*7,10+unit*8,width()-10};
    if (tab==PROCESSES) {
        for (int i=0;i<7;i++) button((Rect){x[i],TABLE-23,x[i+1]-x[i],22},i==2 && showOwner?"User":heads[i],sort==i);
    } else {
        Bevel(win,(Rect){10,TABLE-23,width()-20,22},1);
        text(tab==APPS?44:18,TABLE-20,width()-42,tab==APPS?
             "Application               Status     PID":"User           UID    TTY     PID     Tasks",BLACK);
    }
    int bottom=height()-104;
    GuiFillRect(win,(Rect){10,TABLE,width()-20,bottom-TABLE},WHITE);
    for (int j=0;j<page() && first+j<nrows;j++) {
        int i=first+j,idx=rows[i],y=TABLE+j*STEP;
        unsigned color=i==selected ? WHITE : INK;
        if (i==selected) GuiFillRect(win,(Rect){10,y,width()-20,STEP},NAVY);
        char buf[128];
        if (tab==APPS) {
            Window *w=WindowById(idx);
            Icon(win,w->kind,18,y+2,1);
            snprintf(buf,sizeof buf,"%-25.25s %-10s %d",w->title,w->minimized?"Minimized":w->pid?"Running":"Exited",w->pid);
            text(44,y+2,width()-60,buf,color);
        } else if (tab==USERS) {
            OsTask *p=data->tasks+idx;
            int tasks=0;
            for (unsigned k=0;k<data->count;k++) if (data->tasks[k].tty==p->tty) tasks++;
            snprintf(buf,sizeof buf,"%-14.14s %-6d %-7d %-7d %-5d %s",p->owner,p->uid,p->tty,p->pid,tasks,
                     p->tty==(int)data->tty?"Current":"");
            text(18,y+2,width()-34,buf,color);
        } else {
            OsTask *p=data->tasks+idx;
            text(14,y+2,x[1]-18,p->name,color);
            unsigned vals[]={0,p->pid,p->uid,p->tty,p->state,usage[idx],p->bytes/1024};
            for (int k=1;k<7;k++) {
                if (k==4) strcpy(buf,p->state=='T'?"Stop":p->state=='S'?"Wait":p->state=='Z'?"Exit":"Run");
                else if (k==2 && showOwner) strcpy(buf,p->owner);
                else snprintf(buf,sizeof buf,"%u",vals[k]);
                text(x[k]+4,y+2,x[k+1]-x[k]-5,buf,color);
            }
        }
    }
    if (nrows>page()) {
        button((Rect){width()-77,bottom,32,20},"^",0);
        button((Rect){width()-44,bottom,32,20},"v",0);
    }
    char detail[136];
    if (tab==PROCESSES && nrows) {
        OsTask *p=data->tasks+rows[selected];
        snprintf(detail,sizeof detail,"PPID %d  Group %d  FD %d  CPU %llus  Priority %s  %d/%d",
                 p->parent,p->group,p->handles,(unsigned long long)(p->ticks/data->hz),
                 priorities[p->priority+1],selected+1,nrows);
    } else snprintf(detail,sizeof detail,"%d %s%s",nrows,tab==APPS?"open window":"terminal session",nrows==1?"":"s");
    text(12,bottom+3,width()-(nrows>page()?94:24),detail,INK);
}

static void graph(int y,int h,const unsigned *a,const unsigned *b) {
    int w=width()-28;
    unsigned scale=100;
    if (b) for (int i=0;i<SAMPLES;i++) {
        if (a[i]>scale) scale=a[i];
        if (b[i]>scale) scale=b[i];
    }
    Bevel(win,(Rect){10,y-2,w+8,h+4},0);
    GuiFillRect(win,(Rect){14,y,w,h},0x001208);
    for (int i=0;i<w;i+=20) GuiFillRect(win,(Rect){14+i,y,1,h},0x005030);
    for (int j=0;j<h;j+=16) GuiFillRect(win,(Rect){14,y+j,w,1},0x005030);
    for (int k=0;k<1+(b!=NULL);k++) {
        const unsigned *v=k?b:a;
        int prev=h-1;
        for (int i=0;i<SAMPLES;i++) {
            int x=w*i/SAMPLES,end=w*(i+1)/SAMPLES;
            int level=h-1-(uint64_t)v[i]*(h-1)/scale;
            unsigned color=k ? 0xffdc65 : 0x36ff64;
            if (i) GuiFillRect(win,(Rect){14+x,y+min(prev,level),1,1+abs(prev-level)},color);
            GuiFillRect(win,(Rect){14+x,y+level,end-x,1},color);
            prev=level;
        }
    }
}
static void performance(void) {
    int h=(height()-202)/2;
    char buf[120];
    snprintf(buf,sizeof buf,"CPU usage   %u%%      %u threads   %u open descriptors",cpu,data->threads,handles);
    text(12,63,width()-24,buf,INK);
    graph(84,h,cpuGraph,NULL);
    snprintf(buf,sizeof buf,"Heap   %u%%     %llu / %llu KiB",ram,
        (unsigned long long)((data->total-data->available)/1024),(unsigned long long)(data->total/1024));
    text(12,90+h,width()-24,buf,INK);
    graph(111+h,h,memGraph,NULL);
    snprintf(buf,sizeof buf,"Uptime %uh %um %us   Cache %llu hits / %llu misses",
             data->uptimeMs/3600000,data->uptimeMs/60000%60,data->uptimeMs/1000%60,
             (unsigned long long)data->hits,(unsigned long long)data->misses);
    text(12,118+2*h,width()-24,buf,INK);
}
static void network(void) {
    if (!data->adapters) { GuiDrawText(win,14,80,"No network adapter detected",INK); return; }
    if ((unsigned)adapter>=data->adapters) adapter=0;
    OsAdapter *a=data->net+adapter;
    char buf[128];
    unsigned ip=a->address;
    snprintf(buf,sizeof buf,"net%d  %.24s  %s   %u.%u.%u.%u",adapter,a->name,
             a->link?"Up":"Down",ip>>24,ip>>16&255,ip>>8&255,ip&255);
    text(12,63,width()-24,buf,INK);
    graph(85,height()-215,incoming[adapter],outgoing[adapter]);
    snprintf(buf,sizeof buf,"Receive (green) %u B/s    Send (yellow) %u B/s",
             incoming[adapter][SAMPLES-1],outgoing[adapter][SAMPLES-1]);
    text(12,height()-125,width()-24,buf,INK);
    snprintf(buf,sizeof buf,"%u received   %u sent   %u errors",a->rx,a->tx,a->errors);
    text(12,height()-105,width()-24,buf,INK);
}
static void services(void) {
    char buf[124];
    button((Rect){10,62,width()-20,22},"Kernel services and workers",0);
    GuiFillRect(win,(Rect){10,85,width()-20,height()-175},WHITE);
    snprintf(buf,sizeof buf,"Input IRQ worker      %s  Thread %d",data->inputWorker>=0?"Ready":"Offline",data->inputWorker);
    text(18,93,width()-36,buf,INK);
    snprintf(buf,sizeof buf,"Disk / network worker %s  Thread %d",data->ioWorker>=0?"Running":"Offline",data->ioWorker);
    text(18,115,width()-36,buf,INK);
    snprintf(buf,sizeof buf,"Network polling       %llu polls",(unsigned long long)data->polls);
    text(18,137,width()-36,buf,INK);
    snprintf(buf,sizeof buf,"Virtual terminals     tty%u active",data->tty);
    text(18,159,width()-36,buf,INK);
    if (data->network<0) strcpy(buf,"IPv4 stack            Offline");
    else snprintf(buf,sizeof buf,"IPv4 stack            Active on net%d",data->network);
    text(18,181,width()-36,buf,INK);
}

static void paint(void) {
    int w=width(),h=height();
    GuiFillRect(win,(Rect){4,28,w-8,h-32},FACE);
    for (int i=0;i<TABS;i++) button(column(i,TABS,32,24),w>=636?tabs[i]:compact[i],i==tab);
    if (tab==PERFORMANCE) performance();
    else if (tab==NETWORK) network();
    else if (tab==SERVICES) services();
    else table();
    int n=actions();
    for (int i=0;i<n;i++) button(column(i,n,h-83,23),actionName(i),0);
    const char *labels[]={"New Task...","Refresh",paused?"Resume updates":"Pause updates"};
    for (int i=0;i<3;i++) button(column(i,3,h-56,23),labels[i],0);
    Bevel(win,(Rect){8,h-29,w-16,23},0);
    char info[96];
    snprintf(info,sizeof info,"%u processes   CPU %u%%   Heap %u%%    %s",data->count,cpu,ram,paused?"Paused":"Live");
    if (tab==PROCESSES && nrows) {
        OsTask *p=data->tasks+rows[selected];
        snprintf(info,sizeof info,"%.16s  %s  [U] User/UID  [M] %s",p->owner,
                 p->leader?"Session leader":"Process",mine?"Show all":"Mine only");
    }
    text(14,h-26,w-30,*message?message:info,INK);
    if (prompt) {
        int top=h/2-49;
        Bevel(win,(Rect){14,top,w-28,114},1);
        text(24,top+10,w-48,message,NAVY);
        if (prompt==NEW_TASK) {
            GuiFillRect(win,(Rect){24,top+34,w-48,25},WHITE);
            int start=max(0,(int)strlen(command)-(w-68)/8);
            GuiDrawText(win,29,top+38,command+start,BLACK);
        } else text(24,top+37,w-48,"Unsaved work may be lost.",INK);
        button((Rect){w-220,top+74,90,26},prompt==NEW_TASK?"Run":"Confirm",0);
        button((Rect){w-120,top+74,90,26},"Cancel",0);
    }
}

void TaskManager(Window *w,enum Message msg,int a,int b) {
    win=w;
    int h=height();
    if (msg==WM_PAINT) { paint(); return; }
    if (msg==WM_SIZE) { keepVisible(); return; }
    if (msg==WM_TIMER) {
        if (!paused && !prompt && --countdown<=0) {
            countdown=interval;
            update(1);
        }
        else if (tab==APPS && !prompt) update(0);
        return;
    }
    if (msg==WM_KEY && !b) return;
    if (prompt) {
        int top=h/2-49;
        if (msg==WM_CLICK) {
            if (inside((Rect){width()-220,top+74,90,26},a,b)) confirm();
            else if (inside((Rect){width()-120,top+74,90,26},a,b)) TaskCancel();
        } else if (a==KBD_ENTER) confirm();
        else if (prompt==NEW_TASK) {
            int n=strlen(command);
            if (n && a==KBD_BACKSPACE) command[n-1]=0;
            else if (a>=32 && a<=126 && n<sizeof command-1) {
                command[n]=a; command[n+1]=0;
            }
            repaint();
        }
        return;
    }
    note("");
    if (msg==WM_KEY) {
        if (a==KBD_LEFT || a==KBD_RIGHT) { choose((tab+TABS+(a==KBD_LEFT?-1:1))%TABS); return; }
        if (a==KBD_F5) { update(1); return; }
        if (a==KBD_INSERT) { begin(NEW_TASK); return; }
        if (a==' ') { paused=!paused; countdown=0; }
        if (a=='r') {
            interval=interval==1 ? 2 : interval==2 ? 5 : 1;
            countdown=0;
            paused=0;
            snprintf(message,sizeof message,"Update interval %d s",interval);
        }
        if (tab==PROCESSES && a=='u') { showOwner=!showOwner; update(0); return; }
        if (tab==PROCESSES && a=='m') { mine=!mine; update(0); return; }
        if (a==KBD_UP) selected--;
        if (a==KBD_DOWN) selected++;
        if (a==KBD_PAGE_UP) selected-=page();
        if (a==KBD_PAGE_DOWN) selected+=page();
        if (a==KBD_HOME) selected=0;
        if (a==KBD_END) selected=nrows-1;
        if (a==KBD_DELETE && nrows && tab!=USERS) action(tab==APPS?1:0);
        if (a==KBD_ENTER && nrows) action(tab==PROCESSES?2:0);
    } else if (msg==WM_CLICK) {
        for (int i=0;i<TABS;i++) if (inside(column(i,TABS,32,24),a,b)) { choose(i); return; }
        for (int i=0;i<3;i++) if (inside(column(i,3,h-56,23),a,b)) {
            if (!i) begin(NEW_TASK);
            if (i==2) paused=!paused;
            if (i==1 || i==2) update(!paused || i==1);
            return;
        }
        int n=actions();
        for (int i=0;i<n;i++) if (inside(column(i,n,h-83,23),a,b)) { action(i); return; }
        if (tab==PROCESSES && b>=TABLE-23 && b<TABLE && a>=10) {
            int k=clamp((a-10)/((width()-20)/10)-2,0,6);
            reverse=k==sort ? !reverse : k>=5;
            sort=k;
            update(0);
            return;
        }
        if (nrows>page() && b>=h-104 && b<h-84 && a>=width()-77) {
            selected+=a<width()-44?-page():page();
        }
        if (b>=TABLE && b<TABLE+page()*STEP && first+(b-TABLE)/STEP<nrows)
            selected=first+(b-TABLE)/STEP;
    }
    keepVisible();
    repaint();
}
