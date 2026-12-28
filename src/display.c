// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "display.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <fcntl.h>

void startPeer(const char *path,int input,int output,int id) {
    char a[12],b[12],c[12];
    snprintf(a,sizeof a,"%d",input);
    snprintf(b,sizeof b,"%d",output);
    snprintf(c,sizeof c,"%d",id);
    char *args[]={(char *)path,a,b,c,NULL};
    execvp(path,args);
    perror(path);
    _exit(127);
    __builtin_unreachable();
}

int peerArgs(int argc,char **argv,int *input,int *output) {
    if (argc!=4) return -1;
    int id=atoi(argv[3]);
    *input=atoi(argv[1]); *output=atoi(argv[2]);
    if (id<0 || id>=MAX_WINDOWS || *input<3 || *output<3 || *input==*output ||
        fcntl(*input,F_SETFD,FD_CLOEXEC)<0 || fcntl(*output,F_SETFD,FD_CLOEXEC)<0) return -1;
    return id;
}

int transfer(int fd,void *data,int bytes,int writing) {
    // Only desktop endpoints are nonblocking. A stopped client must not
    // hold up input and presentation on all other windows indefinitely.
    struct timespec now;
    time_t deadline=0;
    char *ptr=data;
    while (bytes) {
        int n=writing ? write(fd,ptr,bytes) : read(fd,ptr,bytes);
        if (n<0 && errno==EINTR) continue;
        if (n<0 && errno==EAGAIN) {
            clock_gettime(CLOCK_MONOTONIC,&now);
            if (!deadline) deadline=now.tv_sec+5;
            if (now.tv_sec>=deadline) return 0;
            struct timespec pause={0,100000};
            nanosleep(&pause,NULL);
            continue;
        }
        if (n<=0) return 0;
        ptr+=n;
        bytes-=n;
    }
    return 1;
}

