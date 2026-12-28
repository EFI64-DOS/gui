// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#include "display.h"
#include <stdio.h>
#include <sys/wait.h>

// The display server alone presents damage and consumes physical input.
// A single desktop session owns layout and grants its clients paint turns.
int main(void) {
    if (fb_width()<480 || fb_height()<320 || efi64dos_syscall(SYS_FB_DAMAGE,0,1,0)<0) {
        puts("GUI needs a foreground graphics terminal of at least 480x320.");
        return 1;
    }
    int rx[2],tx[2];
    if (pipe(rx) || pipe(tx)) return 1;
    int pid=fork();
    if (!pid) {
        close(rx[0]); close(tx[1]);
        startPeer("/bin/EXPLORER.EXE",tx[0],rx[1],MAX_WINDOWS);
    }
    close(rx[1]); close(tx[0]);
    if (pid<0) return 1;
    OsDamage d;
    while (transfer(rx[0],&d,sizeof d,0)) {
        if (d.width && d.height) {
            if (efi64dos_syscall(SYS_FB_DAMAGE,(uintptr_t)&d,0,0)<0) break;
            continue;
        }
        InputBatch events={0};
        events.mouseValid=efi64dos_syscall(SYS_MOUSE,(uintptr_t)&events.mouse,0,0)==1;
        while (events.count<32 && kbd_poll_event(events.keys+events.count)==1) events.count++;
        if (!transfer(tx[1],&events,sizeof events,1)) break;
    }
    close(rx[0]); close(tx[1]);
    int status=0;
    waitpid(pid,&status,0);
    fb_clear(0);
    efi64dos_syscall(SYS_FB_DAMAGE,0,0,0);
    printf("\033[2J\033[H");
    return status>>8;
}
