#define FR_GPR     0      /* 32 x 128 bit */
#define FR_HILO    512    /* lo hi lo1 hi1 */
#define FR_FPR     544    /* 32 x 32 bit  */
#define FR_FCR31   672
#define FR_DESC    676
#define FR_SKIP    680
#define FR_COOKIE  684
#define FR_USED    688
#define FR_SAVESP  692
#define FR_SCRATCH 704
#define FR_SIZE    1216
#define DESC_TAIL  0      /* first words of a descriptor */
#define DESC_PASS  4
/* Each active hook owns a slot: private stack at the bottom, frame on top. */
#define SLOT_STACK 2880
#define SLOT_SIZE  4096
#define N_SLOTS    16
#define ENTRY      80     /* bytes borrowed from the game's stack, briefly */
