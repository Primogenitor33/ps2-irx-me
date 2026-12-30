/*
 * Known addresses in Persona 3 FES (U) SLUS-21621, ELF CRC 94A82AAA.
 * Most come out of TGE's HostFS patch. The comment says how each name was
 * obtained:
 *   [str] named by a debug string in the patch
 *   [use] deduced from how the patch calls or hooks it
 *   [elf] confirmed in the game executable
 *   [?]   in the patch's symbol table, but its purpose is a guess/unknown
 */
#ifndef P3FES_H
#define P3FES_H
#define P3F_main               0x00193980 /* [use] patch's own entry point      */
#define P3F_heap_start         0x0077F494 /* [str] "executable memory size"     */

#define P3F_printf             0x00541760 /* [use] (fmt, ...)                   */
#define P3F_sprintf            0x00508670 /* [?]   (dst, fmt, ...) by prototype */
#define P3F_sceSifLoadModule   0x0050C4E8 /* [elf] (path, arglen, args): call this one */
#define P3F__sceSifLoadModule  0x0050C2C0 /* [elf] internal (path, arglen, args, int *result, mode): hook this one */
#define P3F_unk_0050CA18       0x0050CA18 /* [?]                                */

#define P3F_fsSetDir           0x00101520 /* [str] ("DEV:dir")                  */
#define P3F_cvFsInit           0x00547668 /* [use] CRI file system start-up     */
#define P3F_cvFsAddDev         0x00555B10 /* [use] ("HOST", interface, 0)       */
#define P3F_cvFsOpen           0x00556048 /* [use] (name, dirlist, mode)        */
#define P3F_cvFsByName_005566D0 0x005566D0 /* [use] (name) likely GetFileSize   */
#define P3F_cvFsByName_00556790 0x00556790 /* [use] (name, dirlist?)            */
#define P3F_cvFsByName_00556BE8 0x00556BE8 /* [use] (name)                      */
#define P3F_cvFsByName_00557050 0x00557050 /* [use] (name)                      */
#define P3F_unk_00556B28       0x00556B28 /* [?]   hooked, passed through       */
#define P3F_unk_00556ED0       0x00556ED0 /* [?]   hooked, passed through       */
#define P3F_unk_00556F90       0x00556F90 /* [?]   hooked, passed through       */
#define P3F_hostGetInterface   0x0055B760 /* [use] device interface for "HOST"  */
#define P3F_hostFileExists     0x0055BA68 /* [use] (path) -> bool               */
#define P3F_unk_001DADA8       0x001DADA8 /* [?]                                */
#define P3F_unk_0055B700       0x0055B700 /* [?]                                */
#define P3F_unk_0055D108       0x0055D108 /* [?]                                */
#define P3F_unk_00566B08       0x00566B08 /* [?]   patch hooks it with a no-op  */
#define P3F_unk_00569058       0x00569058 /* [?]                                */
#define P3F_dirlist_SOUND      0x00638320 /* [use] cvFsOpen dirlist for /SOUND  */
#endif
