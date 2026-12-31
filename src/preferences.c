// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "preferences.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MODE(w,h) ((w)|((h)<<16))
static const unsigned modes[]={0,MODE(800,600),MODE(1024,768),MODE(1280,720),
    MODE(1280,800),MODE(1280,1024),MODE(1440,900),MODE(1600,900),MODE(1920,1080)};
enum { MODES=sizeof modes/sizeof *modes };
enum { DISPLAY, YEAR, MONTH, DAY, HOUR, MINUTE, SECOND, FORMAT, COLOR, ZONE, SERVER, SYNC, FIELDS };
static Appearance draft;
static int field,mode,initialized,prompt,nowSelected,timeEdited;
static unsigned savedMode;
static int date[6],ticket;
static const Rect serverBox={112,334,246,27},syncButton={365,334,93,27};
static const Rect zoneDown={244,299,32,27},zoneUp={426,299,32,27};
static const char *status="Use Tab and arrows or click a control.";
static const Rect apply={342,416,116,29},cancel={238,416,94,29};
static const Rect restart={78,221,148,30},later={240,221,162,30};

static int days(void) {
    static const int daysInMonth[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return daysInMonth[date[1]-1]+(date[1]==2 && date[0]%4==0);
}
static void resetClock(void) {
    time_t t=time(NULL)+draft.zone*60;
    struct tm tm;
    gmtime_r(&t,&tm);
    date[0]=tm.tm_year+1900; date[1]=tm.tm_mon+1; date[2]=tm.tm_mday;
    date[3]=tm.tm_hour; date[4]=tm.tm_min; date[5]=tm.tm_sec;
    timeEdited=0;
}

int PreferencesTick(Window *w) {
    if (ticket) {
        int result=efi64dos_syscall(SYS_NTP_STATUS,ticket,0,0);
        if (result!=-EINPROGRESS) {
            ticket=0;
            status=!result ? "Clock synchronized. Apply to save settings." :
                result==-EHOSTUNREACH ? "DNS lookup failed. Check the server name." :
                result==-ENETDOWN ? "Network offline. Current clock retained." :
                result==-ECANCELED ? "Synchronization cancelled." :
                "No valid NTP reply. Current clock retained.";
            resetClock();
            InvalidateRect(w->id,(Rect){20,334,438,68});
            return 1;
        }
    }
    if (timeEdited || prompt) return 0;
    resetClock();
    return 1;
}

static void change(int delta) {
    if (field==DISPLAY) {
        mode=(mode+delta+MODES)%MODES;
        draft.resolution=modes[mode];
        status="Firmware will use its default if unavailable.";
    } else if (field==COLOR) draft.color=(draft.color+delta+COLORS)%COLORS;
    else if (field==ZONE) {
        if (timeEdited) { status="Apply or reset your time edit first."; return; }
        draft.zone+=15*delta;
        if (draft.zone>PREF_ZONE_MAX) draft.zone=PREF_ZONE_MIN;
        if (draft.zone<PREF_ZONE_MIN) draft.zone=PREF_ZONE_MAX;
        resetClock();
        status="Local time preview. Apply to save the zone.";
    } else if (field==SERVER || field==SYNC) return;
    else if (field==FORMAT) draft.hour12=!draft.hour12;
    else {
        if (ticket) return;
        int low[]={2000,1,1,0,0,0},high[]={2099,12,days(),23,59,59};
        int i=field-YEAR;
        date[i]+=delta;
        if (date[i]>high[i]) date[i]=low[i];
        if (date[i]<low[i]) date[i]=high[i];
        date[2]=min(date[2],days());
        timeEdited=1;
        status="Apply sets the system clock to the time shown.";
    }
}

static int saveFile(void) {
    char text[PREF_LIMIT],tmp[80];
    int len=snprintf(text,sizeof text,"resolution=%ux%u\nclock_offset=%lld\nhour12=%d\nbackground=%d\ntimezone_minutes=%d\nntp_server=%s\nntp_disabled=%d\n",
        draft.resolution&65535,draft.resolution>>16,(long long)draft.offset,draft.hour12,draft.color,draft.zone,draft.server,readAppearance().ntpDisabled);
    if (len<=0 || len>=sizeof text) return 0;
    if (mkdir("/etc",0755) && errno!=EEXIST) return 0;
    snprintf(tmp,sizeof tmp,"/etc/.prefs-%d",(int)getpid());
    int fd=open(tmp,O_WRONLY|O_CREAT|O_EXCL,0644);
    if (fd<0) return 0;
    int ok=write(fd,text,len)==len && !fsync(fd);
    if (close(fd) || !ok || rename(tmp,PREF_PATH)) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

static int allowed(void) {
    if (getuid() || geteuid()) { status="Only root can change system preferences."; return 0; }
    if (ticket) { status="Please wait for NTP synchronization."; return 0; }
    if (!prefValidHost(draft.server)) { status="Enter an NTP hostname or IPv4 address."; return 0; }
    return 1;
}

static void syncNow(void) {
    if (!allowed()) return;
    if (timeEdited) { status="Apply or reset your time edit first."; return; }
    int id=efi64dos_syscall(SYS_NTP_START,(uintptr_t)draft.server,0,0);
    if (id<=0) { status="Network unavailable. Current clock retained."; return; }
    ticket=id;
    status="Contacting NTP server...";
}

static void save(void) {
    if (!allowed()) return;
    struct timespec clock={0};
    if (timeEdited) {
        struct tm tm={.tm_year=date[0]-1900,.tm_mon=date[1]-1,.tm_mday=date[2],
            .tm_hour=date[3],.tm_min=date[4],.tm_sec=date[5]};
        clock.tv_sec=timegm(&tm)-draft.zone*60;
        intptr_t ref=efi64dos_syscall(SYS_CLOCK_REFERENCE,0,0,0);
        if (ref<=0) { status="Cannot save time without a hardware clock."; return; }
        draft.offset=clock.tv_sec-ref;
    }
    if (!saveFile()) {
        status="Cannot save /etc/preferences.conf.";
        return;
    }
    if (efi64dos_syscall(SYS_TIME_CONFIG,(uintptr_t)draft.server,draft.zone-PREF_ZONE_MIN,0)) {
        status="Saved, but time settings could not be applied.";
        return;
    }
    prompt=savedMode!=draft.resolution;
    savedMode=draft.resolution;
    nowSelected=0;
    status="Preferences saved.";
    if (timeEdited && clock_settime(CLOCK_REALTIME,&clock))
        status="Saved, but the clock could not be set.";
    else resetClock();
    RefreshDesktop();
}
static void finish(int reboot) {
    prompt=0;
    status="Resolution will change on the next start.";
    if (reboot) {
        efi64dos_syscall(SYS_REBOOT,0,0,0);
        status="Restart failed. Please restart manually.";
    }
}
static void button(Window *w,Rect r,const char *text,int active) {
    Bevel(w,r,1);
    if (active) GuiFillRect(w,(Rect){r.x+2,r.y+2,r.w-4,r.h-4},NAVY);
    GuiDrawText(w,r.x+(r.w-(int)strlen(text)*8)/2,r.y+(r.h-16)/2,text,active?WHITE:BLACK);
}
static Rect cell(int i) {
    return (Rect){22+i*73,183,68,28};
}
static Rect swatch(int i) { return (Rect){244+i*43,260,37,27}; }

static void paint(Window *w) {
    char text[64];
    GuiFillRect(w,(Rect){4,28,w->bounds.w-8,w->bounds.h-32},FACE);
    Bevel(w,(Rect){18,42,108,69},1);
    Bevel(w,(Rect){24,48,96,55},0);
    GuiFillRect(w,(Rect){26,50,92,51},backgrounds[draft.color]);
    Bevel(w,(Rect){41,61,58,31},1);
    GuiFillRect(w,(Rect){44,64,52,7},NAVY);
    Bevel(w,(Rect){60,111,24,6},1);
    Bevel(w,(Rect){43,117,58,5},1);
    snprintf(text,sizeof text,"Display    Active: %u x %u",fb_width(),fb_height());
    GuiDrawText(w,147,43,text,INK);
    button(w,(Rect){147,68,30,28},"<",0);
    if (draft.resolution) snprintf(text,sizeof text,"%u x %u",draft.resolution&65535,draft.resolution>>16);
    else strcpy(text,"Automatic");
    button(w,(Rect){181,68,242,28},text,field==DISPLAY);
    button(w,(Rect){427,68,30,28},">",0);
    GuiDrawText(w,147,104,"Resolution changes require a restart.",BLACK);
    GuiFillRect(w,(Rect){20,133,438,1},SHADOW);
    GuiDrawText(w,22,142,"Local date and time",INK);
    const char *label[]={"Year","Month","Day","Hour","Min","Sec"};
    for (int i=0;i<6;i++) {
        Rect r=cell(i);
        GuiDrawText(w,r.x+5,164,label[i],BLACK);
        snprintf(text,sizeof text,"%02d",date[i]);
        button(w,r,text,field==YEAR+i);
    }
    button(w,(Rect){22,220,34,27},"-",0);
    button(w,(Rect){61,220,34,27},"+",0);
    button(w,(Rect){101,220,98,27},"Reset time",0);
    GuiDrawText(w,231,226,"Taskbar",BLACK);
    button(w,(Rect){311,220,147,27},draft.hour12?"12 hour":"24 hour",field==FORMAT);
    GuiDrawText(w,22,266,"Desktop background",BLACK);
    for (int i=0;i<COLORS;i++) {
        Rect r=swatch(i);
        Bevel(w,r,i!=draft.color);
        GuiFillRect(w,(Rect){r.x+3,r.y+3,r.w-6,r.h-6},backgrounds[i]);
        if (i==draft.color) GuiDrawText(w,r.x+14,r.y+5,"X",WHITE);
    }
    if (field==COLOR) GuiFillRect(w,(Rect){244,289,209,2},NAVY);
    GuiDrawText(w,22,305,"Time zone",BLACK);
    button(w,zoneDown,"-",0);
    int minutes=draft.zone<0?-draft.zone:draft.zone;
    snprintf(text,sizeof text,"UTC%c%02d:%02d",draft.zone<0?'-':'+',minutes/60,minutes%60);
    button(w,(Rect){280,299,142,27},text,field==ZONE);
    button(w,zoneUp,"+",0);
    GuiDrawText(w,22,340,"NTP server",BLACK);
    Bevel(w,serverBox,0);
    GuiFillRect(w,(Rect){114,336,242,23},field==SERVER?NAVY:WHITE);
    size_t n=strlen(draft.server);
    GuiDrawText(w,117,340,draft.server+(n>28?n-28:0),field==SERVER?WHITE:BLACK);
    if (field==SERVER) GuiFillRect(w,(Rect){117+8*min(n,28),340,1,16},WHITE);
    button(w,syncButton,ticket?"Waiting...":"Sync now",field==SYNC);
    Bevel(w,(Rect){20,374,438,27},0);
    GuiDrawText(w,27,380,status,INK);
    button(w,cancel,"Close",0);
    button(w,apply,"Apply",1);
    if (!prompt) return;
    GuiFillRect(w,(Rect){42,121,406,158},BLACK);
    Bevel(w,(Rect){38,117,406,158},1);
    GuiFillRect(w,(Rect){41,120,400,23},NAVY);
    GuiDrawText(w,50,124,"Restart EFI64-DOS?",WHITE);
    GuiDrawText(w,55,155,"The new resolution takes effect at startup.",BLACK);
    GuiDrawText(w,55,180,"Save your work before restarting.",BLACK);
    button(w,restart,"Restart now",nowSelected);
    button(w,later,"Restart later",!nowSelected);
}

void Preferences(Window *w,enum Message msg,int a,int b) {
    if (!initialized) {
        draft=readAppearance();
        savedMode=draft.resolution;
        for (int i=0;i<MODES;i++) if (modes[i]==savedMode) mode=i;
        resetClock();
        initialized=1;
    }
    if (msg==WM_PAINT) { paint(w); return; }
    if (msg==WM_KEY && b) {
        if (prompt) {
            if (a==KBD_ESCAPE) finish(0);
            else if (a==KBD_ENTER) finish(nowSelected);
            else if (a==KBD_TAB || a==KBD_LEFT || a==KBD_RIGHT) nowSelected=!nowSelected;
        } else if (a==KBD_ESCAPE) { CloseWindow(w->id); return; }
        else if (a==KBD_TAB || a==KBD_DOWN) field=(field+1)%FIELDS;
        else if (a==KBD_UP) field=(field+FIELDS-1)%FIELDS;
        else if (a==KBD_LEFT || a==KBD_RIGHT) change(a==KBD_LEFT?-1:1);
        else if (a==KBD_ENTER && field==SYNC) syncNow();
        else if (a==KBD_ENTER) save();
        else if (field==SERVER && !ticket) {
            size_t n=strlen(draft.server);
            if (a==KBD_DELETE) draft.server[0]=0;
            else if (a==KBD_BACKSPACE && n) draft.server[n-1]=0;
            else if (n+1<sizeof draft.server && ((a>='0' && a<='9') ||
                     (a>='a' && a<='z') || (a>='A' && a<='Z') || a=='.' || a=='-')) {
                draft.server[n]=a;
                draft.server[n+1]=0;
            }
        }
    } else if (msg==WM_CLICK) {
        if (prompt) {
            if (inside(restart,a,b)) finish(1);
            else if (inside(later,a,b)) finish(0);
        } else if (inside(apply,a,b)) save();
        else if (inside(serverBox,a,b)) { field=SERVER; status="Delete clears the server. Apply saves it."; }
        else if (inside(syncButton,a,b)) { field=SYNC; syncNow(); }
        else if (b>=299 && b<326 && a>=244 && a<458) { field=ZONE; change(a<277?-1:1); }
        else if (inside(cancel,a,b)) { CloseWindow(w->id); return; }
        else if (b>=68 && b<96 && a>=147 && a<457) { field=DISPLAY; change(a<180?-1:1); }
        else if (b>=220 && b<247 && a>=311 && a<458) { field=FORMAT; change(1); }
        else if (b>=220 && b<247 && a>=101 && a<199) { resetClock(); status="Using the current system time."; }
        else if (b>=220 && b<247 && a>=22 && a<95) {
            if (field<YEAR || field>SECOND) field=MINUTE;
            change(a<59?-1:1);
        } else {
            for (int i=0;i<6;i++) if (inside(cell(i),a,b)) field=YEAR+i;
            for (int i=0;i<COLORS;i++) if (inside(swatch(i),a,b)) { field=COLOR; draft.color=i; }
        }
    } else return;
    InvalidateRect(w->id,w->bounds);
}
