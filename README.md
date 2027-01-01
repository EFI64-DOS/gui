# EFI64-DOS graphical desktop

This project lives alongside [system](https://github.com/EFI64-DOS/system).
Build from the configured workspace with
`cmake --build cmake-build-debug --target GUI.EXE bootdisk installer-iso -j4`.
Setup selects `/bin/GUI.EXE` by default. Run `gui` in the foreground on
a graphics terminal of at least 480 by 320 pixels.

Click a title bar to focus and drag. Drag the lower-right grip to resize.
The taskbar shows open windows. Click the active button to minimize,
or click another button to restore and focus that window. The square title
button maximizes or restores. Alt-Tab cycles visible windows. F4 or X closes the window
and removes its button. Use Start to reopen it. Esc dismisses a prompt, menu or Task Manager, then returns to the shell
when there is no selection or unsaved work. Ctrl-Alt-F1 through Ctrl-Alt-F12 switch terminals.

## Building independently

Use a current EFI64-DOS SDK with `SYS_WINDOW_TTY` in `os_api.h`, and a matching kernel.
From this repository, run

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=/usr/local/efi64dos-sdk/lib/cmake/efi64dos/efi64dos-toolchain.cmake
cmake --build build --target GUI.EXE
```

Copy GUI.EXE, EXPLORER.EXE, NOTES.EXE, PREFS.EXE and TASKMGR.EXE to `/bin` and `build/Chicago95.icn` to
`/usr/share/Chicago95.icn` on the target. The combined image build and
Setup handle both paths automatically.

## Chicago95 icons

The optional Chicago95 build uses Python 3 with Pillow (`python3 -m pip install Pillow`
in a virtual environment). It fetches 16×16 and 32×32 icons from
[Chicago95](https://github.com/grassmunk/Chicago95/tree/5da19b8b1e2a886ebf6628403023d5fac3acc3ee/Icons/Chicago95),
checks [the SHA-256 manifest](tools/icons.sha256), and caches the PNGs in
`upstream/`. The GUI loads a single shared palette and transparent indexed
pixels. No downloaded image is committed to this repository.
The clean-checkout default is built-in icons. Enable the separate pack with
`-DGUI_CHICAGO95=ON` or `CONFIG_GUI_CHICAGO95=y` after obtaining its artwork.
If the pack is absent the GUI uses its built-in icons. The Start button
and `.start` folder always use the built-in blue X, rendered at 16×16 or
scaled to 32×32 by nearest-neighbor sampling.

Original EFI64-DOS code is [GPL-2.0-only OR GPL-3.0-or-later](LICENSE). The optional artwork is
credited to Grassmunk, AdrianoML, EMH-Mark-I and Chicago95 contributors.
The [upstream license notice](https://github.com/grassmunk/Chicago95/blob/5da19b8b1e2a886ebf6628403023d5fac3acc3ee/README.md#code-and-license)
lists GPL-3.0+/MIT. The terms for each standard icon remain unconfirmed.
Review the artwork before publishing a themed image.

## Start and personal folders

Click **Start** or press F10. Use the mouse or Up, Down and Enter to choose
an item. Escape closes the menu. On shorter displays use the arrow controls
on the right to scroll. **Exit to shell** returns to Bash.

The kernel identifies the current user by UID. New accounts get private
homes under `/home` with mode 0700. On login, legacy accounts with home
`/` also get a private directory when storage permits. The default session
without a password database uses `/home/root`. On first launch the GUI
creates these folders inside the signed-in user's profile.

| Folder | Purpose |
| --- | --- |
| `Desktop` | Personal files, folders and shortcuts shown alongside Explorer and Documents |
| `Documents` | Notes and other persistent documents |
| `.start` | The user's Start menu items |

A shortcut is a plain text file ending in `.lnk`. Its first line contains
an absolute path or one of `@preferences`, `@notes`, `@monitor`, `@terminal`, `@desktop`, `@documents`.
The filename supplies the label. Shortcuts never evaluate shell commands.
For example, after running the GUI once as root, use the shell to add two links.

```sh
echo /bin/hello.exe > /home/root/.start/Hello.lnk
echo /tmp > /home/root/Desktop/Temporary.lnk
```

Open Start again or press F5 in Explorer to reload. Defaults are seeded
when `.start` is created. The menu also supplies Terminal on existing
profiles if there is room and no terminal shortcut. Removing a shortcut leaves its target intact.
The menu reads up to 32 items and the desktop reads up to 30 personal items.
Icons that do not fit on the screen are accessible through Explorer.
If the profile is unavailable, such as on read-only media, the menu shows
built-in defaults and the header reads **No profile**.

## Desktop controls

Click a desktop icon once to select it in blue. Double-click or press
Enter to open it. Click empty space or press Esc to clear the selection.

Right-click a personal item to open it, show it in Explorer, rename it
or request deletion. Files and shortcuts also offer Copy and Cut. These
operations affect the shortcut file itself. The built-in Explorer and
Documents icons only offer Open.

Right-click the desktop background to open the Desktop folder, refresh
icons, create a folder or paste a file from Explorer. Choose a command
with the mouse or use Up, Down and Enter. Esc dismisses the menu.
Explorer handles names and deletion prompts in its bottom bar. Press
Enter to confirm or Esc to cancel.

## Windowed terminals

Press **Ctrl-T** or choose **Start → Terminal** for another Bash shell.
Each shell has a separate working directory, input queue, command history,
foreground process group and ANSI console. Try running `top` in one window
and `ps` in another. Alt-Tab changes focus. Tab and Esc go to the focused
terminal. Ctrl-C interrupts the foreground command and Ctrl-Z suspends it.
Ctrl-N, Ctrl-T, F4, F10 and F12 remain desktop shortcuts.

Explorer uses [libvterm](https://github.com/neovim/libvterm) (MIT) from
the sibling `libvterm/upstream` checkout. Shift-Page Up and Shift-Page Down
navigate 256 lines per session. Drag across visible text and use Ctrl-Shift-C
to copy, then Ctrl-Shift-V or Shift-Insert to paste in another terminal.
This clipboard is local to the desktop's terminal sessions and supports
printable ASCII. Each session has a 32 KiB output queue. A burst beyond
that capacity can drop output before the desktop drains it.

Each terminal displays 80 columns by 25 rows. A smaller window follows
the cursor. The desktop renders character cells through the same clipping
code as other windows. Minimizing leaves the program running. After a
program exits, its output remains visible until a key is pressed.
Closing a live terminal ends its session and any remaining jobs. Exiting
the desktop closes its windows. Use a physical virtual terminal outside
the GUI for programs requiring a mapped framebuffer or raw key events.

## Explorer and applets

- **Ctrl-N** opens another Explorer in your home folder. Folders opened
  from Start or the desktop get separate windows, offset where space permits.
  Navigation inside Explorer stays in the current window. The file clipboard
  is shared between windows.
- **Explorer** starts in your home folder. Select a row and press Enter,
  or double-click it. Back toggles between the last two folders. Up or
  Backspace opens the parent folder. Home and Docs open personal folders.
  Click the location bar or press F6 or Ctrl-L to enter an absolute path.
  Click Name or Size to sort. Ctrl-C, Ctrl-X and Ctrl-V copy, cut and paste.
  Use Page Up and Page Down to scroll. F5 refreshes the first 128 entries.
- **New** (F7) creates a folder. **Rename** (F2) edits the selected name.
  Confirm with Enter or cancel with Esc. **Delete** requires confirmation and
  removes a file or empty folder. Copy and Cut work on regular files.
  Paste into another folder to copy or move without overwriting. Cut works
  within a filesystem. To move across filesystems, copy and then delete.
- Opening an executable creates a terminal for that program. Text and common
  source files open in Notes. Other files show size and permissions.
- **Notes** uses dynamically sized document buffers, line numbers and simple
  token highlighting. Click a tab or use F6 to cycle through up to eight files.
  F3 creates a document, F5 opens a path, F2 saves, F7 saves under a new
  name, F9 finds text with wraparound and F8 closes a tab. Repeat F8 to
  discard unsaved edits. Saves use a temporary file in the same directory.
  The editor uses byte columns and the desktop's fixed glyph set.

## Preferences

Open **Start → Preferences**, press **Ctrl+,**, or run `prefs` in a GUI
terminal. Only root can apply system-wide changes. Select a field and
use the arrow keys, or use the mouse. Tab advances between fields.
**Enter** applies changes. **Close** discards unapplied edits.

- **Display** shows the active mode and lets you cycle through common
  resolutions. Applying a new choice offers **Restart now** or
  **Restart later**. Save any open work before restarting. Automatic
  restores the firmware-specific default. Both loaders fall back to
  their defaults when the requested mode is unavailable.
- **Date and time** shows local time. Click a field, then use + or - to adjust it.
  Reset time discards clock edits. The system stores manual corrections as
  an offset from the motherboard clock and leaves that clock untouched.
- **Time zone** selects a fixed UTC offset from UTC−12:00 through UTC+14:00
  in 15-minute steps. Apply updates the taskbar and native local time.
  Change the offset manually for daylight saving time.
- **NTP server** accepts a hostname or IPv4 address. Click the field and
  press Delete to clear it, or Backspace to remove the last character.
  **Sync now** queries the displayed server immediately. **Apply** saves
  the server for automatic sync when networking comes up. The default is
  `pool.ntp.org`. The clock continues running if the server is unavailable.
  Changing settings and syncing require root.
- **Taskbar** selects the 12-hour or 24-hour clock. The clock format and
  desktop background update immediately on Apply.

The system writes `/etc/preferences.conf` on the boot EFS volume. It
contains `resolution` (for example `1280x720`, or `0x0` for Automatic),
`clock_offset` in seconds, `timezone_minutes` east of UTC, `ntp_server`,
`hour12` (0 or 1) and `background` (0 through 4).
Removing this file restores defaults at the next boot.

## Task Manager

Right-click the taskbar or press Ctrl-Shift-Esc or F12. Switch tabs with
Left and Right. Space pauses sampling and F5 refreshes. R cycles through
one, two and five second updates. On Processes, M toggles between your
processes and all users. U switches between usernames and numeric IDs. Press Insert for
**New Task**. Try `terminal`, `explorer /tmp`, `notes`, `ps` or `sleep 60 &`. Enclose arguments
containing spaces in double quotes. Console programs open in new windows. A trailing separate `&` runs a command in the background
with standard streams connected to /dev/null. Find it under Processes.

| Tab | Controls and data |
| --- | --- |
| Applications | Switch, close, tile or cascade desktop windows. Go to PID selects that window’s process. |
| Processes | Sort by column, inspect the selected task, switch terminal, suspend or resume with Enter, change scheduling priority, or confirm termination of a task or tree. |
| Services | Inspect input, disk and network workers. Root can flush writes, stop networking or start DHCP. |
| Performance | CPU and heap history, uptime, threads, descriptors and cache counters. |
| Networking | Select an adapter to view its link, address, traffic rates, packets and errors. |
| Users | Inspect terminal sessions and task counts, switch to a terminal or locate its leader in Processes. |

The kernel protects session leaders and Task Manager itself. Other users'
processes and High priority require root. A tree termination checks permissions
for every descendant before sending any signals. The KiB column reports
address space, including pages potentially shared after fork.

## Client processes

The [display server](src/server.c) owns physical input and foreground
presentation. It starts EXPLORER.EXE in desktop mode and exchanges input batches and damaged
rectangles through pipes. The desktop owns the profile, taskbar, menus,
stacking order, clipping and eight window slots. It executes EXPLORER.EXE,
NOTES.EXE, PREFS.EXE and TASKMGR.EXE with separate address spaces. Task Manager is
single-instance. Window terminals run their own shell sessions.

From a GUI terminal, run `notes`, `explorer /bin` or `taskmgr`. The launcher
submits a request to its own desktop through `SYS_WINDOW_TTY`. The kernel
checks the foreground terminal and matching user and group. The desktop
accepts only the named clients. Closing the launcher leaves its window open.

The [desktop](src/desktop.c) sends events and visible rectangles over pipes,
then waits for the client to acknowledge drawing before presenting damage.
The framebuffer mapping is shared between trusted clients. This protocol
does not sandbox rendering or support unrelated external GUI binaries.
Clients return launch, focus, invalidation and clipboard requests to the
desktop. A client that stops responding can be disconnected after five
seconds. Keep file operations outside paint handlers.

Each [client handler](include/gui.h) receives a stable window pointer,
a message and two integers.

| Message | Arguments | Action |
| --- | --- | --- |
| WM_SIZE | outer width and height | Recalculate layout, including initial layout |
| WM_CLICK | window-local x and y | Update client state |
| WM_KEY | key ID, pressed flag | Handle key presses and releases in the focused client |
| WM_TIMER | unused | Sample data at one-second intervals |
| WM_PAINT | unused | Redraw from state using the clipped drawing functions |

Coordinates are relative to the outer top-left corner. The client rectangle
starts at (4, 28) and measures (width - 8, height - 32). After state changes,
call `InvalidateRect(w->id, local)`. Keep I/O outside WM_PAINT. Use
`GuiFillRect`, `GuiDrawText` and `GuiBlitRect` during paint. Blits use
packed 0x00RRGGBB pixels.

## Display and input

Explorer and graphical Setup share five 32×32 outlined pointers from
[Kenney Cursor Pack 1.1](cursor-pack/License.txt) (CC0). The pointing hand
marks clickable controls. The open and closed hands indicate draggable
surfaces and active drags. A diagonal arrow marks a window resize grip.

The build runs [tools/cursors.py](tools/cursors.py) with Python 3's standard
library; its generated header matches the earlier Pillow output byte for byte.
It reads the selected PNGs under `cursor-pack/PNG/Outline/Default` and embeds
their grayscale pixels and click hotspots. The desktop and installer need
no external cursor files at runtime.

The desktop reuses the current terminal's mapped framebuffer. Window state
contains no pixel surfaces. Rectangles use half-open bounds. For each damaged
area the renderer intersects it with the window, subtracts higher windows,
then clips client painting to the remaining pieces. The cursor paints last.
The queue holds 64 rectangles and falls back to a full repaint on overflow.

`SYS_FB_DAMAGE` with arguments (0, 1, 0) requests foreground presentation.
A pointer to an `OsDamage` as the first argument copies that rectangle
to GOP when visible. Arguments (0, 0, 0) release ownership. Exit and exec
also release it. Switching terminals restores the complete visible screen.
Other applications retain the periodic display refresh. While presenting,
keyboard events go to the raw queue without duplicating shell text.
`SYS_MOUSE` writes relative motion and button state to an `OsMouse` and
returns 1 for the visible foreground session, 0 when inactive.

The ASCII glyphs come from the kernel's Terminus subset under the
[SIL Open Font License](licenses/OFL-Terminus.txt).

## Java applications

Open a terminal with Ctrl-T and run `java -cp /path/to/classes MyApp`.
The foreground JamVM process publishes an AWT Frame through
`SYS_WINDOW_TTY`. The desktop replays the latest display list through
the window's visible client rectangles and sends clicks, keys and resize
events back to the process. A terminal supports one visible frame at a
time. Hiding the frame or exiting restores the terminal view. Install
`/bin/JAVA.EXE` and `/classpath.jar` together with a matching kernel and GUI.
