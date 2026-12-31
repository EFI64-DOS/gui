// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#pragma once
#include "gui.h"
#include <desktop_preferences.h>
#include <stdio.h>

typedef struct {
    unsigned resolution;
    int color,hour12,zone,ntpDisabled;
    char server[PREF_HOST_SIZE];
    int64_t offset;
} Appearance;
static const unsigned backgrounds[]={TEAL,0x244876,0x40405f,0x36513e,0x424242};
enum { COLORS=sizeof backgrounds/sizeof *backgrounds };

static inline Appearance readAppearance(void) {
    Appearance a={.server=PREF_NTP_DEFAULT};
    FILE *f=fopen(PREF_PATH,"rb");
    if (!f) return a;
    char buf[PREF_LIMIT+1];
    unsigned n=fread(buf,1,sizeof buf,f);
    if (!ferror(f) && n<=PREF_LIMIT) {
        a.resolution=prefResolution(buf,n);
        a.offset=prefNumber(buf,n,"clock_offset");
        a.zone=prefZone(buf,n);
        a.ntpDisabled=prefNumber(buf,n,"ntp_disabled")==1;
        prefServer(a.server,buf,n);
        a.hour12=prefNumber(buf,n,"hour12")==1;
        int64_t color=prefNumber(buf,n,"background");
        if (color>=0 && color<COLORS) a.color=color;
    }
    fclose(f);
    return a;
}
