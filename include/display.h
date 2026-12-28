// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#pragma once
#include "gui.h"
#include <unistd.h>
typedef struct {
    int mouseValid,count;
    OsMouse mouse;
    KbdEvent keys[32];
} InputBatch;
int transfer(int fd,void *data,int bytes,int writing);
void startPeer(const char *path,int input,int output,int id) __attribute__((noreturn));
int peerArgs(int argc,char **argv,int *input,int *output);
