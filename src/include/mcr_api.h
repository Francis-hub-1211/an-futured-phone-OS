/* MasstelOS - MCR MREApi (compatibility layer).
 *
 * Rule from the brief and from the evidence: implement only what has a
 * verified signature. The signatures below were read from the MRE SDK headers
 * shipped with gtrxAC/mre-makefile (sdk/include/vmgraph.h and vmio.h), which is
 * the same header set a real VXP is compiled against:
 *
 *   VMINT  vm_graphic_get_screen_width(void);
 *   VMINT  vm_graphic_get_screen_height(void);
 *   VMINT  vm_graphic_create_layer(VMINT x, VMINT y, VMINT w, VMINT h, VMINT trans);
 *   VMINT  vm_graphic_delete_layer(VMINT handle);
 *   VMINT  vm_graphic_flush_layer(VMINT *layer_handles, VMINT count);
 *   void   vm_reg_keyboard_callback(vm_key_handler_t handler);
 *   VMFILE vm_file_open(const VMWSTR filename, VMUINT mode, VMUINT binary);
 *
 * Everything else a VXP imports stays UNVERIFIED on purpose: for
 * vm_load_resource, vm_audio_play_bytes and vm_midi_play_by_bytes no header
 * with parameter types was found, so MCR records the name and refuses the call
 * instead of inventing an ABI that would corrupt the app's stack.
 */
#ifndef MCR_API_H
#define MCR_API_H

#include "mcr.h"
#include "mcr_gfx.h"
#include "mcr_input.h"

typedef enum {
    MCR_API_IMPLEMENTED = 0,   /* code runs, tested                      */
    MCR_API_PARTIAL,           /* works for a documented subset          */
    MCR_API_INTERFACE_ONLY,    /* vtable entry exists, no hardware path  */
    MCR_API_NOT_IMPLEMENTED,   /* signature known, body absent           */
    MCR_API_BLOCKED,           /* needs evidence or hardware we lack     */
    MCR_API_UNKNOWN_SIGNATURE  /* name seen in a binary, no header found */
} mcr_api_status;

typedef struct {
    const char *name;
    const char *note;
    u8 status;
    u8 implemented;   /* 1 when a real function is exported under this name */
} mcr_api_entry;

typedef struct {
    mcr_gfx *gfx;
    mcr_input *input;
    u32 calls;
    u32 refusals;
    u8 ready;
} mcr_api;

mcr_status mcr_api_init(mcr_api *api, mcr_gfx *gfx, mcr_input *input);
void mcr_api_shutdown(mcr_api *api);

/* One global app runs at a time on this class of device, so the vm_* entry
 * points resolve through one bound context. Returns 1 when bound. */
int mcr_api_bind(mcr_api *api);
mcr_api *mcr_api_bound(void);

const mcr_api_entry *mcr_api_table(u16 *count);
const char *mcr_api_status_name(int status);
u16 mcr_api_implemented_count(void);

/* Exported with the MRE names and the verified signatures. They return a
 * negative mcr_status on failure, never a bogus handle. */
int vm_graphic_get_screen_width(void);
int vm_graphic_get_screen_height(void);
int vm_graphic_create_layer(int x, int y, int width, int height, int trans_color);
int vm_graphic_delete_layer(int handle);
int vm_graphic_flush_layer(int *layer_handles, int count);
void vm_reg_keyboard_callback(mcr_key_handler handler);

#endif /* MCR_API_H */
