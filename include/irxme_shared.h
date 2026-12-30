/* Protocol shared by the EE agent, the IOP core and the simulator tests. */
#ifndef IRXME_SHARED_H
#define IRXME_SHARED_H

#define IRXME_MAGIC        0x4D585249u /* "IRXM" */
#define IRXME_PROTO_VER    1

/* Which game this is for, and its EE memory map (IRXME_EE_*). Generated from
 * games/<id>/game.toml. */
#include <irxme_game.h>

#define IRXME_HOOK_CHANS   4           /* simultaneous IOP callbacks   */
#define IRXME_CHANS        (1 + IRXME_HOOK_CHANS) /* channel 0 = agent    */
#define IRXME_MAX_HOOKS    64

/* hook flags */
#define IRXME_HOOK_PRE     1  /* callback before the original function */
#define IRXME_HOOK_POST    2  /* callback after it returned            */
#define IRXME_HOOK_MID     4  /* arbitrary instruction, all registers  */
#define IRXME_HOOK_NATIVE  8  /* jump straight to EE code              */

/* event kinds */
#define IRXME_EV_PRE       1
#define IRXME_EV_POST      2
#define IRXME_EV_FRAME     3

/* request opcodes (upper half is a sanity tag) */
#define IRXME_OP(n)        (0x50330000u | (n))
#define IRXME_OP_READ      IRXME_OP(1) /* a0=ee a1=iop a2=len                 */
#define IRXME_OP_WRITE     IRXME_OP(2) /* a0=ee a1=iop a2=len a3=flush icache */
#define IRXME_OP_READSTR   IRXME_OP(3) /* a0=ee a1=iop a2=max -> r0=strlen    */
#define IRXME_OP_CALL      IRXME_OP(4) /* a0=func a1..8 int a9..16 fp a17..24 stack */
#define IRXME_OP_HOOK      IRXME_OP(5) /* a0=id a1=addr a2=flags a3=native fn a4=slot for original */
#define IRXME_OP_UNHOOK    IRXME_OP(6) /* a0=id                               */
#define IRXME_OP_FILL      IRXME_OP(7) /* a0=ee a1=byte a2=len                */

/* errors, returned as negative ints by every API call */
#define IRXME_ERR_FAULT    (-0x7001) /* address is not mapped EE memory         */
#define IRXME_ERR_RELOC    (-0x7002) /* first two instructions can't be moved   */
#define IRXME_ERR_LINK     (-0x7003) /* EE side is gone                         */
#define IRXME_ERR_ARG      (-0x7004)
#define IRXME_ERR_FULL     (-0x7005) /* out of hooks / memory                   */
#define IRXME_ERR_BUSY     (-0x7006) /* someone hooked on top, hook only muted  */

#define IRXME_FRAME_SCRATCH 512
#define IRXME_FRAME_SCRATCH_OFF 704     /* checked against the EE frame layout */

#ifndef __ASSEMBLER__
typedef struct IrxmeChan {
	volatile unsigned int ev_seq;   /* EE  : event posted           */
	volatile unsigned int ev_done;  /* IOP : event finished         */
	volatile unsigned int ev_kind, ev_hook, ev_frame;
	volatile unsigned int cookie;   /* survives PRE -> POST         */
	volatile unsigned int skip;     /* IOP : don't run the original */
	volatile unsigned int scratch;  /* bytes used in frame scratch  */
	volatile unsigned int rq_seq;   /* IOP : request posted         */
	volatile unsigned int rq_ack;   /* EE  : request completed      */
	volatile unsigned int op;
	volatile unsigned int r[3];     /* r0=status/v0 r1=v1 r2=f0     */
	volatile unsigned int a[26];
	volatile unsigned int gpr[32];
	volatile unsigned int fpr[32];
} IrxmeChan;

typedef struct IrxmeMbox {
	volatile unsigned int magic;
	volatile unsigned int dead;      /* EE gave up on us             */
	volatile unsigned int boot_done; /* IOP: plugins are loaded      */
	volatile unsigned int frame_on;  /* IOP: wants vblank callbacks  */
	volatile unsigned int vblank;    /* EE : counter                 */
	volatile unsigned int dropped;   /* EE : events lost (all channels busy) */
	volatile unsigned int alive;     /* EE : agent runs, plugins may start */
	volatile unsigned int pad;
	IrxmeChan ch[IRXME_CHANS];
} IrxmeMbox;

/* First words of the EE agent image. */
typedef struct IrxmeCoreHdr {
	unsigned int magic, entry, mbox_iop, version;
} IrxmeCoreHdr;
#endif
#endif
