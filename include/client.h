// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#pragma once
#include "display.h"
enum { CHECK_CLOSE=16, ESCAPE, COMMAND, DESKTOP_COMMAND, CHILD_EXIT, START_CLIENT, REFRESH_FILES };
enum { NONE, SPAWN, SWITCH, CLOSE, ARRANGE, EXECUTE };
typedef struct {
    int open,minimized,kind,pid,tty;
    char title[40];
} Summary;
typedef struct {
    int event,a,b,clips,cut;
    Rect bounds;
    char path[256],clipboard[256];
    Summary list[MAX_WINDOWS];
} Event;
typedef struct {
    int dirty,refresh,handled,action,arg,cut;
    char title[40],clipboard[256],path[256];
} Reply;
