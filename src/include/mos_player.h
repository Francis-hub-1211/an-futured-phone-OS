/* Francis's OS - the music player: MP3, WAV and MIDI files on the memory card.
 *
 * Only the playing, without a screen (the shell draws it). The file is read
 * from the card while it plays.
 */
#ifndef MOS_PLAYER_H
#define MOS_PLAYER_H

#include "mos_sd.h"
#include "mos_types.h"

enum { MOS_PLAYER_CLOSED = 0, MOS_PLAYER_PLAYING, MOS_PLAYER_PAUSED, MOS_PLAYER_DONE };

#define MOS_PLAYER_BARS 24
#define MOS_PLAYER_BAR_MS 80u       /* one new bar this often */

typedef struct {
    int state;
    char file[MOS_SD_NAME_LEN];
    u32 size;
    int midi;                       /* played by the MIDI player, else a clip */
    int wav;
    int handle;
    u32 length_ms;                  /* 0 when not known (MIDI) */
    u8 bar[MOS_PLAYER_BARS];        /* loudness 0..15, a ring */
    int bar_at;                     /* the oldest bar */
    u32 bar_ms;
} mos_player;

/* By the name's ending: .mp3 .wav .mid .midi */
int mos_player_can_play(const char *name);
/* Plays a file of the card in place of the one before. 1, or 0 when it cannot
 * be read or played; then the one before goes on. */
int mos_player_open(mos_player *p, const char *file, u32 now_ms);
void mos_player_close(mos_player *p);
/* Pause, go on, or start again after the end. */
void mos_player_toggle(mos_player *p, u32 now_ms);
void mos_player_pause(mos_player *p);
/* Moves by some ms; a MIDI file can only go back to its start. */
void mos_player_seek(mos_player *p, s32 delta_ms);
u32 mos_player_time_ms(const mos_player *p);
/* Keeps the level bars going. 1 when the picture changed. The end of the file
 * makes the state DONE. */
int mos_player_tick(mos_player *p, u32 now_ms);

#endif /* MOS_PLAYER_H */
