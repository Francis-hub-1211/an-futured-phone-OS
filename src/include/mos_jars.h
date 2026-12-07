/* MasstelOS - the J2ME games that ship inside the OS.
 *
 * The build packs every .jar in sdcard/games into a MOSIMG01 image and embeds
 * that image into the binary (build/jars_blob.S uses .incbin). The launcher
 * reads the games from this embedded copy, so nothing has to be present on the
 * card at run time. To change the set, add or remove jars and rerun ./build.sh.
 *
 * The image is the same format as games.img, so the existing reader in
 * src/ui/image.c parses it; only the source of the bytes differs.
 */
#ifndef MOS_JARS_H
#define MOS_JARS_H

#include "mos_types.h"

extern const u8 mos_jars_image[];
extern const u8 mos_jars_image_end[];

#endif /* MOS_JARS_H */
