#ifndef __FLINT_CONF_H
#define __FLINT_CONF_H

/* Configuration for the PC (host) build of the Flint JVM used by MasstelOS.
 * The same values are what an ARM port would use, minus the drawing backend. */

#include "flint_common.h"

#define KILO_BYTE(x)                ((x) * 1024)
#define MEGA_BYTE(x)                ((x) * 1024 * 1024)

#define FLINT_VARIANT_NAME          "MasstelOS j2me"

#define FILE_NAME_BUFF_SIZE         260
#define DEFAULT_STACK_SIZE          MEGA_BYTE(1)

#define MAX_OF_BREAK_POINT          20
#define DBG_TX_BUFFER_SIZE          KILO_BYTE(1)
#define DBG_CONSOLE_BUFFER_SIZE     KILO_BYTE(1)

#define FLINT_API_NET_ENABLED       0
#define FLINT_API_DRAW_ENABLED      1

#endif /* __FLINT_CONF_H */
