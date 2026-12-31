// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#pragma once
#include "os_api.h"

typedef struct { int x,y,w,h; } Rect;
static inline int min(int a,int b) { return a<b?a:b; }
static inline int max(int a,int b) { return a>b?a:b; }
static inline int clamp(int n,int lo,int hi) { return max(lo,min(n,hi)); }
static inline int inside(Rect r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
// Every edge comes from a window or the original rectangle. At most
// (2N+1)^2 cells exist in the resulting grid, even for the desktop.
enum { MAX_WINDOWS=8, GRID=2*(MAX_WINDOWS+1)+1 };
typedef struct { int n; Rect r[GRID*GRID]; } RectList;
int RectIntersect(Rect a,Rect b,Rect *out);
int RectSubtract(Rect a,Rect cut,Rect out[4]);
void Occlude(RectList *list,Rect cut);

typedef struct Window Window;
enum Message { WM_PAINT, WM_CLICK, WM_KEY, WM_TIMER, WM_SIZE, WM_CLOSE };
typedef void (*Client)(Window *,enum Message,int,int);
struct Window {
    int id,open,minimized,maximized,kind,pid,tty,owner,raster;
    Rect restore;
    char title[40];
    Rect bounds;
    Client handle;
    RectList visible_rects;
};
enum { BLACK=0, WHITE=0xffffff, FACE=0xc0c0c0, SHADOW=0x808080, NAVY=0x000080,
       INK=0x182138, TEAL=0x008080, BLUE=0x0000bb };
// Order matches the 16/32 px pairs in tools/icons.sha256.
enum { FILES, NOTES, MONITOR, FOLDER, DOCUMENTS, DESKTOP, DOCUMENT, PROGRAM, START, LOGOUT, ICON_COUNT };
enum { PREFERENCES=ICON_COUNT };
int PreferencesTick(Window *w);
void Preferences(Window *,enum Message,int,int);
void LoadIcons(void);
int FileIcon(const char *name,int directory);
void ExplorerTitle(Window *w);
void InvalidateRect(int id,Rect local);
void GuiFillRect(Window *w,Rect local,uint32_t color);
void GuiBlitRect(Window *w,Rect local,const uint32_t *pixels);
void GuiDrawText(Window *w,int x,int y,const char *text,uint32_t color);
void Bevel(Window *w,Rect r,int raised);
void Icon(Window *w,int id,int x,int y,int scale);
void Files(Window *,enum Message,int,int);
void Notes(Window *,enum Message,int,int);
void TaskManager(Window *,enum Message,int,int);
int TaskCancel(void);
void TaskExited(int pid,int status);
int NotesDirty(void);
Window *WindowById(int id);
void MinimizeWindow(int id);
void CloseWindow(int id);
void ArrangeWindows(int tile);
int RunTask(char **args,int background);

typedef struct {
    char label[56],target[256];
    int icon,directory;
    char filename[56]; // Actual directory entry, including .lnk for shortcuts
} Shortcut;
enum { LINKS=32 };
extern Shortcut shortcuts[LINKS],icons[LINKS];
extern int shortcutCount,iconCount;
extern char home[128],documents[160],desktopPath[160],startPath[160],username[32];
void ProfileInit(void);
void ReloadLinks(void);
void RefreshDesktop(void);
void ShowApplet(int id);
void OpenItem(const char *path);
void Explore(const char *folder);
void FileStatus(const char *message);
void RunProgram(const char *path);
int EditKey(int key);
void OpenNote(const char *file);
void RefreshFolder(void);

// Explorer toolbar commands shared with the desktop context menu.
enum FileCommand { FILE_SHOW=-1, FILE_NEW=4, FILE_RENAME, FILE_COPY, FILE_CUT, FILE_PASTE, FILE_DELETE };
void DesktopCommand(enum FileCommand command,const char *filename);
void ExplorerCommand(enum FileCommand command);

enum { TERMINAL=PROGRAM };
int Launch(int kind,const char *path);
int InClient(void);
int TerminalShortcut(Window *,int,int,int);
void TerminalPointer(Window *,int,int,unsigned);
void Terminal(Window *w,enum Message msg,int a,int b);
int StartTerminal(Window *w,char **args);
void PollTerminal(Window *w);
void TerminalFrame(Window *w,const OsWindowFrame *frame);
void EndTerminal(Window *w);
extern char clipboard[256];
extern int cut;

#ifdef FILE_CLIENT
int FolderMode(void);
int ExplorerDesktop(int argc,char **argv);
void FolderDirty(void);
void FolderRefresh(void);
void FolderStatus(const char *);
int FolderLaunch(int,const char *);
int FolderRunTask(char **,int);
#endif
