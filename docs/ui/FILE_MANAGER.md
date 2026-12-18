# File manager (Quản lý tệp)

Status: CODE IMPLEMENTED, HOST TESTED (mostest `test_file_manager`), OS INTEGRATED
on the web emulator. Not on the TA-1272: there is no verified SD/SDIO driver, so
no card ops are registered there and the app stays hidden (see below).

## What the user sees

- **Menu.** With a memory card inserted, "Quản lý tệp" (folder icon) is in the
  menu just before Settings. Without a card it is not there, and Settings is
  back in its usual place. Every other app keeps its position.
- **File list.** The card's files with their sizes. Files whose names start
  with `.` are the OS's own and are not listed. Up/Down move, and wrap at the ends.
- **Opening a file.** OK on a `.vxp` opens the loading screen. OK on any other
  file shows the note "Chỉ mở được tệp .vxp" for 2 s.
- **Loading screen.** Shows the game's name, a bar that follows the bytes read
  from the card, and moving dots. It stays up at least
  `MOS_SHELL_LOADING_MIN_MS` (700 ms), so it is seen even when the card is
  fast. "Huỷ" (Back) cancels.
  - **Success:** the game runs, and a shortcut for it is added to Games. If the
    game's own name (from the VXP) is set, it is used as the label. Otherwise
    the label comes from the file name: `Tank_City_240x320.vxp` becomes
    "Tank City".
  - **Failure:** the screen shows "Không mở được" and the reason. OK or Back
    returns.
- **After the game.** When the game ends, the user returns to where it was
  opened: the File manager or Games.
- **Shortcuts.** Each one opens its game through the same loading screen.
  - Shortcuts are stored on the card in `.shortcuts`, one `file<TAB>label` line
    per game.
  - They come back after a reboot.
  - They leave with the card.
  - A shortcut whose file was deleted is dropped at the next card scan.

## Code

| Piece | Where |
|---|---|
| Card access, platform-neutral (`mos_sd_ops`) | `src/include/mos_sd.h`, `src/core/mos_sd.c` |
| Screens, keys, shortcuts, launch state | `src/ui/shell.c` (`MOS_SCREEN_FILES`, `MOS_SCREEN_LOADING`) |
| Launch contract between shell and platform | `mos_shell.h`: `mos_shell_launch_pending` / `_progress` / `_ready` / `_result`, `mos_shell_game_ended` |
| Web: virtual card, read in 256 KB slices per frame | `src/platform/web/web_main.c` (`js_sd_*` imports, `step_launch`) |
| Web page: card panel, files kept in IndexedDB | `tools/web/shell.html` |

The shell never reads the game file itself. The platform:

1. reads the file and reports progress;
2. starts the runtime;
3. reports the result;
4. reports the end of the game.

This keeps the shell free of the MRE runtime.

## TA-1272

`mos_sd_set_ops` is never called on the phone, so `mos_sd_present()` is 0:

- the menu has 7 apps;
- `mos_shell_open_vxp` refuses every file.

To enable it, register ops backed by a real SD driver. The UNKNOWNs are the
SD/SDIO controller and its FAT layer, and none of that is in this repo yet. A
host test does not show that a card works on the phone.
