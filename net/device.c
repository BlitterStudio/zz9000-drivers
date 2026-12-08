/*
 * MNT ZZ9000 Network Driver (ZZ9000Net.device)
 * Copyright (C) 2016-2026, Lucie L. Hartmann <lucie@mntre.com>
 *                          MNT Research GmbH, Berlin
 *                          https://mntre.com
 *
 * Based on code copyright (C) 2018 Henryk Richter <henryk.richter@gmx.net>
 * Released under GPLv3+ with permission.
 *
 * 2026 GCC port, bug fixes and performance work:
 *   Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 *
 * More Info: https://mntre.com/zz9000
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * GNU General Public License v3.0 or later
 *
 * https://spdx.org/licenses/GPL-3.0-or-later.html
 */

#define DEVICE_MAIN

#include <proto/exec.h>
#include <proto/utility.h>
#include <proto/dos.h>
#include <proto/expansion.h>
#include <proto/timer.h>
#include <clib/exec_protos.h>
#include <clib/alib_protos.h>
#include <dos/dostags.h>
#include <utility/tagitem.h>
#include <exec/lists.h>
#include <exec/errors.h>
#include <exec/interrupts.h>
#include <exec/tasks.h>
#include <exec/execbase.h>
#include <hardware/intbits.h>
#include <string.h>
#include "sana2.h"

#ifdef HAVE_VERSION_H
#include "version.h"
#endif
/* NSD support is optional */
#ifdef NEWSTYLE
#include <devices/newstyle.h>
#endif /* NEWSTYLE */
#ifdef DEVICES_NEWSTYLE_H

const UWORD dev_supportedcmds[] = {
	NSCMD_DEVICEQUERY,
	CMD_READ,
	CMD_WRITE,
	S2_ADDMULTICASTADDRESS,
	S2_DELMULTICASTADDRESS,
	S2_MULTICAST,
	/* ... add all cmds here that are supported by BeginIO */
	0
};

const struct NSDeviceQueryResult NSDQueryAnswer = {
	0,
	16, /* up to SupportedCommands (inclusive) TODO: correct number */
	NSDEVTYPE_SANA2, /* TODO: proper device type */
	0,  /* subtype */
	(UWORD*)dev_supportedcmds
};
#endif /* DEVICES_NEWSTYLE_H */

/* Before device.h: its SysBase/ExpansionBase macros would rewrite the
 * library-base names in this header's helpers. */
#include "zz9000_hw.h"
#include "device.h"
#include "zzcfg_query.h"
#include "macros.h"
#include "rx.h"
#include "tx.h"
#include "readers.h"

#if ZZNET_S2ERR_NO_RESOURCES != S2ERR_NO_RESOURCES || \
    ZZNET_S2ERR_BAD_STATE != S2ERR_BAD_STATE || \
    ZZNET_S2ERR_BAD_ADDRESS != S2ERR_BAD_ADDRESS || \
    ZZNET_S2ERR_NOT_SUPPORTED != S2ERR_NOT_SUPPORTED || \
    ZZNET_RXF_MCAST != SANA2IOF_MCAST || \
    ZZNET_RXF_BCAST != SANA2IOF_BCAST || \
    ZZNET_MCAST_ADDR_LEN != HW_ADDRFIELDSIZE
#error multicast model drifted from the SANA-II driver contract
#endif

#if ZZNET_RX_MIN_FRAME != HW_ETH_HDR_SIZE || ZZNET_RX_MAX_FRAME != HW_ETH_MAX_RAW
#error RX slot model drifted from the driver frame size bounds
#endif

// FIXME get rid of global var!
static ULONG ZZ9K_REGS = 0;
/* Zorro II board: the bus splits a longword read into two word cycles. */
static BOOL zznet_z2 = FALSE;
/* Zorro II and firmware that never hands out serial 0: frame_proc reads
 * the RX header serial first (zznet_rx_serial_first). */
static BOOL zznet_rx_split = FALSE;
#define ZZ9K_RX 0x2000
#define ZZ9K_TX 0x8000
#define ZZ9K_TX_STATUS 0x68
/* ETH_RX_META: bit 13 = shifted TX slots (ETH_TX bit 14) understood. */
#define ZZ9K_RX_META 0xA6
#define ZZ9K_RX_META_TX_OFFSET2 0x2000

/* Status reads (about 1 us each, served by the ARM) a writer spends waiting
 * for one of the four TX slots to retire before it gives up on the frame.
 * Four full-size frames leave the wire in ~0.5 ms at 100 Mbit/s and ~5 ms at
 * 10 Mbit/s; the firmware retires refused frames as well, so only a hung
 * firmware reaches this. */
#define ZZNET_TX_WAIT_READS 100000UL

struct Sana2DeviceStats global_stats;
BOOL is_online;

/* issue #29: count of empty (firmware-cleared) RX slots the framer skipped
 * instead of acking. Surfaced via S2_GETSPECIALSTATS as "RxEmptySlot".
 * After this fix it should be large while BadData/Overruns drop to ~0,
 * confirming the old counts were the empty-slot artifact, not real loss. */
ULONG rxv_empty_slot = 0;
#define ZZSS_RX_EMPTY_SLOT 0x5A5A0021UL

/* issue #29 residual-stall ACK probe (diagnostic).
 *
 * The residual stall is a TCP send-side wedge: the Amiga stops advancing
 * snd_una on an UPLOAD. The live monitor proved the card keeps delivering
 * inbound frames with zero loss during the wedge, so the open question is
 * whether the server's advancing cumulative ACK actually reaches the stack.
 *
 * We parse the TCP headers of the SMB (port 445) connection from the exact
 * bytes on each side of the SANA-II boundary:
 *   - inbound (server -> Amiga, src port 445): the server's cumulative ACK
 *     = how far the server has received the Amiga's upload. Parsed from the
 *     staged copy handed to the stack in read_frame.
 *   - outbound (Amiga -> server, dst port 445): the Amiga's own send seq,
 *     parsed from the staged TX-window frame in write_frame.
 *
 * DECISIVE read at the stall: if the Amiga keeps (re)transmitting at a seq
 * BELOW the server's cumulative ACK (rxv_tx_seq < rxv_srv_ack), it is
 * resending data the server has already acknowledged -> the stack is
 * ignoring a valid ACK (send-side / stack bug), NOT the card dropping it.
 * If instead rxv_srv_ack never reaches rxv_tx_seq_max, the server never
 * confirmed that data -> a genuine delivery gap to chase card-side. */
volatile ULONG rxv_srv_ack     = 0;   /* last server cumulative ack (in, src 445) */
volatile ULONG rxv_srv_ack_upd = 0;   /* # times srv ack advanced forward         */
volatile ULONG rxv_p445_in     = 0;   /* inbound TCP frames parsed (src 445)       */
volatile ULONG rxv_tx_seq      = 0;   /* last outbound seq (out, dst 445)          */
volatile ULONG rxv_tx_seq_max  = 0;   /* highest outbound seq+payload (dst 445)    */
volatile ULONG rxv_p445_out    = 0;   /* outbound TCP frames parsed (dst 445)      */
#define ZZSS_RX_SRV_ACK      0x5A5A0022UL
#define ZZSS_RX_SRV_ACK_UPD  0x5A5A0023UL
#define ZZSS_RX_P445_IN      0x5A5A0024UL
#define ZZSS_RX_TX_SEQ       0x5A5A0025UL
#define ZZSS_RX_TX_SEQ_MAX   0x5A5A0026UL
#define ZZSS_RX_P445_OUT     0x5A5A0027UL

/* Minimal, bounds-checked IPv4/TCP header parse over `ip` (the IP header),
 * `len` bytes available. Reads byte-wise through a volatile pointer so it is
 * safe on both RAM (db_RxStage) and MMIO (FPGA TX/RX window) sources and the
 * compiler cannot coalesce a byte-combine into an unaligned wide load (the
 * documented Cortex-A9 strongly-ordered fault applies firmware-side; byte
 * reads are the portable rule for slot memory on both ends). Returns 1 and
 * fills the requested out-params for an IPv4/TCP packet, else 0. */
static int zznet_parse_ip_tcp(volatile const UBYTE *ip, ULONG len,
                              USHORT *sport, USHORT *dport,
                              ULONG *seq, ULONG *ack, ULONG *paylen)
{
	UBYTE  ihl;
	ULONG  ip_hl, tcp_off, total_len, hdrs;
	volatile const UBYTE *tcp;

	if (len < 20)              return 0;   /* room for a min IPv4 header  */
	if ((ip[0] >> 4) != 4)     return 0;   /* IPv4                        */
	ihl   = ip[0] & 0x0f;
	ip_hl = (ULONG)ihl * 4;
	if (ip_hl < 20 || ip_hl > len) return 0;
	if (ip[9] != 6)            return 0;   /* TCP                         */

	total_len = ((ULONG)ip[2] << 8) | ip[3];
	if (total_len > len) total_len = len;  /* clamp to what we actually have */
	if (total_len < ip_hl + 20) return 0;  /* room for a min TCP header   */

	tcp = ip + ip_hl;
	if (sport) *sport = ((USHORT)tcp[0] << 8) | tcp[1];
	if (dport) *dport = ((USHORT)tcp[2] << 8) | tcp[3];
	if (seq)   *seq   = ((ULONG)tcp[4] << 24) | ((ULONG)tcp[5] << 16) |
	                    ((ULONG)tcp[6] << 8)  |  (ULONG)tcp[7];
	if (ack)   *ack   = ((ULONG)tcp[8] << 24) | ((ULONG)tcp[9] << 16) |
	                    ((ULONG)tcp[10] << 8) |  (ULONG)tcp[11];
	tcp_off = (ULONG)(tcp[12] >> 4) * 4;
	if (tcp_off < 20) tcp_off = 20;
	if (paylen) {
		hdrs = ip_hl + tcp_off;
		*paylen = (total_len > hdrs) ? (total_len - hdrs) : 0;
	}
	return 1;
}

/* Staging buffer for RX payload copies.
 *
 * Roadshow's BufferManagement bm_CopyToBuffer is a generic memcpy. When
 * we hand it `frame + 18` (the non-RAW payload offset inside the FPGA
 * RX window), the source is only word-aligned (18 mod 4 == 2), so its
 * memcpy falls back to move.w at best. Every RX frame then burns
 * ~750 word-sized Zorro bus cycles instead of ~375 longword cycles.
 *
 * Staging the payload through a driver-owned RAM buffer lets us issue
 * the MMIO reads ourselves as longwords (one Z3 bus cycle per 4 bytes)
 * and then hand Roadshow a RAM source, where its generic memcpy is
 * essentially free relative to the MMIO read cost.
 *
 * frame_proc stages each accepted frame once, whole (up to
 * HW_ETH_MAX_RAW = 1518 bytes, plus a 2-byte alignment offset: 1536 is
 * enough), and every reader of that frame copies its part from RAM. The
 * buffer is single-use per frame and only touched from frame_proc
 * (single worker process per devbase, serialized by AmigaOS Forbid()
 * semantics on OpenDevice/CloseDevice), so no locking is needed. The
 * pointer lives on the devbase — see `struct devbase::db_RxStage`. */
#define RX_STAGE_SIZE 1536

SAVEDS void frame_proc();
char *frame_proc_name = "ZZ9000NetFramer";

/* ZZ9000 interrupt server (INT6 default, optional INT2).
 * Reads the status once, masks+acks the ethernet bit, signals frame_proc.
 * Returns non-zero when this interrupt was ours so Exec short-circuits
 * the server chain; chains through (returns 0) when it isn't.
 *
 * Exec tests the Z flag when a server returns and ignores D0. The compiler
 * may restore a saved register after it has loaded the result, and that
 * restore sets Z from the restored value. Exec therefore enters through the
 * dev_isr frame in asmfuncs.s, which calls this function and sets the flags
 * from its result.
 */
extern ULONG dev_isr(struct devbase* db __asm("a1"));

SAVEDS ULONG cdev_isr(struct devbase* db __asm("a1")) {
  volatile USHORT* status_reg = (volatile USHORT*)(ZZ9K_REGS+0x04);
  USHORT status = *status_reg;

  if (!(status & 1)) {
    return 0;
  }

  /* Disable the ethernet IRQ bit, then ack it. frame_proc re-enables bit 0. */
  *status_reg = status & 0xfffe;
  *status_reg = 8|16;

  if (db->db_Proc) {
    Signal((struct Task*)db->db_Proc, SIGBREAKF_CTRL_F);
  }
  return 1;
}

static UBYTE HW_MAC[] = {0x00,0x00,0x00,0x00,0x00,0x00};

/* The presented frame's Ethernet header, read from the window once per
 * frame by frame_proc (3 longwords and a word) and used from RAM. Only
 * frame_proc touches it. */
static ULONG zznet_rx_hdr[4];

static int zznet_mcast_hw_capable(void *ctx)
{
	(void)ctx;
	return (*(volatile USHORT *)(ZZ9K_REGS + ZZNET_ETH_CONFIG) &
	        ZZNET_ETH_CONFIG_CAP_MCAST_HASH) != 0;
}

static void zznet_mcast_hw_command(void *ctx, uint16_t command)
{
	(void)ctx;
	*(volatile USHORT *)(ZZ9K_REGS + ZZNET_ETH_CONFIG) = (USHORT)command;
}

static const struct zznet_mcast_io zznet_mcast_hw = {
	zznet_mcast_hw_capable,
	zznet_mcast_hw_command,
	0
};

static LONG zznet_mcast_change(DEVBASETYPE *db, const UBYTE *addr, BOOL add)
{
	LONG result;

	ObtainSemaphore(&db->db_McastSem);
	result = zznet_mcast_update(&db->db_Mcast, &zznet_mcast_hw,
	                            (const uint8_t *)addr, add ? 1 : 0);
	ReleaseSemaphore(&db->db_McastSem);
	return result;
}

/* Unicast and broadcast do not consult the group table, so they do not
 * take db_McastSem. Group frames do: exact membership is the collision filter. */
static struct zznet_rx_plan zznet_frame_plan(DEVBASETYPE *db,
                                             volatile const UBYTE *addr)
{
	uint8_t local[ZZNET_MCAST_ADDR_LEN];
	unsigned i;
	struct zznet_rx_plan plan;

	for (i = 0; i < ZZNET_MCAST_ADDR_LEN; i++)
		local[i] = addr[i];
	if (!zznet_mcast_membership_required(local))
		return zznet_mcast_rx_plan(0, local);
	ObtainSemaphore(&db->db_McastSem);
	plan = zznet_mcast_rx_plan(&db->db_Mcast, local);
	ReleaseSemaphore(&db->db_McastSem);
	return plan;
}

void set_mac_from_string(UBYTE* buf) {
  int k=0;
  for (int i=0; i<6; i++) {
    int c = buf[k];
    int v = 0;

    if (c>='0' && c<='9') c-='0';
    else if (c>='a' && c<='f') c=c+10-'a';
    else if (c>='A' && c<='F') c=c+10-'A';

    v = c<<4;
    c = buf[k+1];

    if (c>='0' && c<='9') c-='0';
    else if (c>='a' && c<='f') c=c+10-'a';
    else if (c>='A' && c<='F') c=c+10-'A';

    HW_MAC[i] = v+c;

    k+=3;
  }
}

struct ProcInit
{
   struct Message msg;
   struct devbase *db;
   BOOL  error;
   UBYTE pad[2];
};

SAVEDS struct Device *DevInit( ASMR(d0) DEVBASEP                  ASMREG(d0),
                                   ASMR(a0) BPTR seglist              ASMREG(a0),
				   ASMR(a6) struct Library *_SysBase  ASMREG(a6) )
{
	UBYTE*p;
	ULONG i;
	LONG  ok;

	p = ((UBYTE*)db) + sizeof(struct Library);
	i = sizeof(DEVBASETYPE)-sizeof(struct Library);
	while( i-- )
		*p++ = 0;

	db->db_SysBase = _SysBase;
	db->db_SegList = seglist;
	db->db_Flags   = 0;

	ok = 0;
	if( (DOSBase = OpenLibrary("dos.library", 36)) ) {
		if( (UtilityBase = OpenLibrary("utility.library", 37)) ) {
			ok = 0;

      struct ConfigDev* cd = NULL;

      if ((ExpansionBase = OpenLibrary("expansion.library", 0)) ) {
        // Find Z2 or Z3 model of MNT ZZ9000
        if ((cd = (struct ConfigDev*)FindConfigDev(cd,0x6d6e,0x4)) || (cd = (struct ConfigDev*)FindConfigDev(cd,0x6d6e,0x3))) {
          BPTR fh;

          D(("ZZ9000Net: MNT ZZ9000 found.\n"));
          ZZ9K_REGS = (ULONG)cd->cd_BoardAddr;
          zznet_z2 = (cd->cd_Rom.er_Product == 0x3);

          BOOL have_env_mac = FALSE;

          if ((fh=Open("ENV:ZZ9K_MAC",MODE_OLDFILE))) {
            UBYTE char_buf[32];
            char* res = FGets(fh,char_buf,18);
            if (!res || strlen(char_buf)<17) {
              D(("ZZ9000Net: MAC address in ENV:ZZ9K_MAC has invalid syntax.\n"));
            } else {
              D(("ZZ9000Net: Setting MAC address from ENV:ZZ9K_MAC.\n"));
              set_mac_from_string(char_buf);
              have_env_mac = TRUE;
            }
            Close(fh);
          }

          if (have_env_mac) {
            // ENV override wins: push it into the firmware
            // FIXME
            *(volatile USHORT*)(ZZ9K_REGS+0x84) = (HW_MAC[0]<<8)|HW_MAC[1];
            *(volatile USHORT*)(ZZ9K_REGS+0x84) = (HW_MAC[0]<<8)|HW_MAC[1];
            *(volatile USHORT*)(ZZ9K_REGS+0x86) = (HW_MAC[2]<<8)|HW_MAC[3];
            *(volatile USHORT*)(ZZ9K_REGS+0x86) = (HW_MAC[2]<<8)|HW_MAC[3];
            *(volatile USHORT*)(ZZ9K_REGS+0x88) = (HW_MAC[4]<<8)|HW_MAC[5];
          } else {
            // Adopt the firmware's current MAC instead of forcing the
            // old built-in default: honors a `mac` line in ZZ9000.CFG
            // (applied at cold boot, firmware 2.3+) and reads back the
            // same 68:82:F2:00:01:00 default otherwise.
            USHORT mac_hi  = *(volatile USHORT*)(ZZ9K_REGS+0x84);
            USHORT mac_mid = *(volatile USHORT*)(ZZ9K_REGS+0x86);
            USHORT mac_lo  = *(volatile USHORT*)(ZZ9K_REGS+0x88);
            HW_MAC[0] = mac_hi >> 8;
            HW_MAC[1] = mac_hi & 0xff;
            HW_MAC[2] = mac_mid >> 8;
            HW_MAC[3] = mac_mid & 0xff;
            HW_MAC[4] = mac_lo >> 8;
            HW_MAC[5] = mac_lo & 0xff;
            D(("ZZ9000Net: Using firmware MAC.\n"));
          }

          /* Firmware with the asynchronous TX path reports it in bit 15 of
           * ETH_TX_STATUS; older firmware reads 0 there and keeps the
           * synchronous send. */
          InitSemaphore(&db->db_TxSem);
          if (zznet_tx_reset(&db->db_Tx,
                             *(volatile USHORT*)(ZZ9K_REGS+ZZ9K_TX_STATUS))) {
            D(("ZZ9000Net: Using asynchronous TX.\n"));
            db->db_Flags |= DEVF_TXASYNC;
            /* Firmware without the register reads 0 there. */
            if (*(volatile USHORT*)(ZZ9K_REGS+ZZ9K_RX_META) &
                ZZ9K_RX_META_TX_OFFSET2)
              db->db_Flags |= DEVF_TXSHIFT;
          }

          ok = 1;

        } else {
          D(("ZZ9000Net: MNT ZZ9000 not found!\n"));
        }
				CloseLibrary(ExpansionBase);
      } else {
        D(("ZZ9000Net: failed to open expansion.library!\n"));
      }

			if (!ok) {
				CloseLibrary(DOSBase);
				CloseLibrary(UtilityBase);
			}
		}
		else {
			D(("ZZ9000Net: Could not open utility.library.\n"));
			CloseLibrary(DOSBase);
		}
	}
	else {
		D(("ZZ9000Net: Could not open dos.library.\n"));
	}

	{
		BPTR fh;
		UWORD cfg_present = 0;
		if ((fh=Open("ENV:ZZ9K_INT2",MODE_OLDFILE))) {
			D(("ZZ9000Net: Using INT2 mode (ENV).\n"));
			Close(fh);
			db->db_Flags |= DEVF_INT2MODE;
		} else if (ok && ZZ9K_REGS &&
				zzcfg_query(ZZ9K_REGS, ZZ_CFG_KEY_INT2, &cfg_present) && cfg_present) {
			// `int2 = on` in ZZ9000.CFG (firmware 2.3+)
			D(("ZZ9000Net: Using INT2 mode (ZZ9000.CFG).\n"));
			db->db_Flags |= DEVF_INT2MODE;
		} else {
			D(("ZZ9000Net: Using INT6 mode (default).\n"));
		}
	}

	/* no hardware found, reject init */
	return (ok > 0) ? (struct Device*)db : (0);
}

SAVEDS LONG DevOpen( ASMR(a1) struct IOSana2Req *ioreq           ASMREG(a1),
                         ASMR(d0) ULONG unit                         ASMREG(d0),
                         ASMR(d1) ULONG flags                        ASMREG(d1),
                         ASMR(a6) DEVBASEP                           ASMREG(a6) )
{
	LONG ok = 0,ret = IOERR_OPENFAIL;
  struct BufferManagement *bm;

	D(("ZZ9000Net: DevOpen for %ld\n",unit));

	db->db_Lib.lib_OpenCnt++; /* avoid Expunge, see below for separate "unit" open count */

  /* Multi-open support: the original driver rejected any opener past the
   * first. That blocks diagnostics like ZZNetStats from attaching while
   * Roadshow has the device open. SANA-II allows multiple openers with
   * independent BufferManagement — we do the heavy one-time init (RX
   * list, worker process, interrupt server, stats reset) only on the
   * very first open, and just hand the per-opener BM out on subsequent
   * opens. */
  if (unit==0 && db->db_Lib.lib_OpenCnt >= 1) {
    BOOL first_open = (db->db_Lib.lib_OpenCnt == 1);

    if ((bm = (struct BufferManagement*)AllocVec(sizeof(struct BufferManagement), MEMF_CLEAR|MEMF_PUBLIC))) {
      bm->bm_CopyToBuffer = (BMFunc)GetTagData(S2_CopyToBuff, 0, (struct TagItem *)ioreq->ios2_BufferManagement);
      bm->bm_CopyFromBuffer = (BMFunc)GetTagData(S2_CopyFromBuff, 0, (struct TagItem *)ioreq->ios2_BufferManagement);

      ioreq->ios2_BufferManagement = (VOID *)bm;
      ioreq->ios2_Req.io_Error = 0;
      ioreq->ios2_Req.io_Unit = (struct Unit *)unit; // not a real pointer, but id integer
      ioreq->ios2_Req.io_Device = (struct Device *)db;

      if (!first_open) {
        /* Secondary opener — hardware and worker process are already up.
         * Defensive: explicitly verify first-open init actually completed
         * (db_Proc and db_interrupt set) instead of trusting lib_OpenCnt
         * as a proxy. Under AmigaOS Forbid()-serialized OpenDevice this
         * race isn't reachable, but the explicit check is cheap and
         * protects against a future caller that opens without Forbid(). */
        if (db->db_Proc && db->db_interrupt) {
          ok  = 1;
          ret = 0;
        } else {
          D(("ZZ9000Net: secondary open rejected, first-open init incomplete\n"));
          FreeVec(bm);
          ioreq->ios2_BufferManagement = NULL;
          ret = IOERR_OPENFAIL;
          ok  = 0;
        }
      } else {

      memset(&global_stats, 0, sizeof(global_stats));
      /* Reset the file-scope diagnostic counters alongside global_stats so a
       * close/reopen presents a consistent baseline: S2_GETGLOBALSTATS starts
       * from zero here, and S2_GETSPECIALSTATS (RxEmptySlot) must too, else it
       * would report totals accumulated across previous device sessions. */
      rxv_empty_slot = 0;
      rxv_srv_ack = rxv_srv_ack_upd = rxv_p445_in = 0;
      rxv_tx_seq = rxv_tx_seq_max = rxv_p445_out = 0;

      NEWLIST(&db->db_ReadList);
      NEWLIST(&db->db_OrphanList);
      InitSemaphore(&db->db_ReadListSem);
      InitSemaphore(&db->db_McastSem);
      zznet_mcast_reset(&db->db_Mcast, &zznet_mcast_hw);

      struct ProcInit init;
      struct MsgPort *port;

      if ((port = CreateMsgPort()) != NULL) {
        D(("ZZ9000Net: Starting Process\n"));
        /* Not CreateNewProcTags(): GCC 16's NDK makes the varargs call a
         * static inline compiled before device.h maps DOSBase to
         * db->db_DOSBase, so it reads a global DOSBase. Nothing opens one
         * in a device; the TagList call stays a macro and uses ours. */
        struct TagItem proc_tags[] = {
          { NP_Entry, (ULONG)frame_proc },
          { NP_Name, (ULONG)frame_proc_name },
          { NP_Priority, ZZNET_FRAMER_PRI },
          { TAG_DONE, 0 }
        };
        if ((db->db_Proc = CreateNewProcTagList(proc_tags))) {
          InitSemaphore(&db->db_ProcExitSem);

          init.error = 1;
          init.db = db;
          init.msg.mn_Length = sizeof(init);
          init.msg.mn_ReplyPort = port;

          D(("ZZ9000Net: handover db: %lx\n",init.db));

          PutMsg(&db->db_Proc->pr_MsgPort, (struct Message*)&init);
          WaitPort(port);

          if (!init.error) {
            ok = 1;

            // Register Interrupt server
            if ((db->db_interrupt = AllocMem(sizeof(struct Interrupt), MEMF_PUBLIC|MEMF_CLEAR))) {
              db->db_interrupt->is_Node.ln_Type = NT_INTERRUPT;
              db->db_interrupt->is_Node.ln_Pri = 125;
              db->db_interrupt->is_Node.ln_Name = "ZZ9000Net";
              db->db_interrupt->is_Data = (APTR)db;
              db->db_interrupt->is_Code = (void(*)())dev_isr;

              Disable();
              AddIntServer((db->db_Flags & DEVF_INT2MODE) ? INTB_PORTS : INTB_EXTER, db->db_interrupt);
              Enable();

              D(("ZZ9000Net: Interrupt server registered, using INT%ld\n",(db->db_Flags & DEVF_INT2MODE) ? 2L : 6L));
              ret = 0;
              ok = 1;

              /* Allocate the RX payload staging buffer in Fast RAM. This
               * runs only after all fallible first-open init has
               * succeeded, so a failure above cannot leak the buffer.
               * Failure here is non-fatal: read_frame falls back to a
               * direct bm_CopyToBuffer from MMIO when db_RxStage is
               * NULL. AllocVec is expected to return 8-byte alignment
               * per the Exec contract; the explicit runtime check keeps
               * us honest about zznet_mmio_read_block's longword
               * alignment precondition. */
              if (!db->db_RxStage) {
                db->db_RxStage = AllocVec(RX_STAGE_SIZE, MEMF_FAST);
                if (db->db_RxStage && ((ULONG)db->db_RxStage & 3)) {
                  D(("ZZ9000Net: AllocVec returned misaligned pointer %lx; refusing staging\n",
                     (ULONG)db->db_RxStage));
                  FreeVec(db->db_RxStage);
                  db->db_RxStage = NULL;
                }
                if (!db->db_RxStage) {
                  D(("ZZ9000Net: db_RxStage unavailable; falling back to direct MMIO copy\n"));
                }
              }

              // enable HW interrupt
              *(volatile USHORT*)(ZZ9K_REGS+0x04) = 1;

              D(("ZZ9000Net: ZZ interrupt enabled\n"));
            } else {
              D(("ZZ9000Net: failed to alloc struct Interrupt\n"));
              ret = IOERR_OPENFAIL;
              ok = 0;

              Signal((struct Task*)db->db_Proc, SIGBREAKF_CTRL_C);
              // this will block until the process has really quit and released the semaphore
              ObtainSemaphore(&db->db_ProcExitSem);
              ReleaseSemaphore(&db->db_ProcExitSem);
            }
          } else {
            D(("ZZ9000Net:process startup error\n"));
            ret = IOERR_OPENFAIL;
            ok = 0;
          }
        } else {
          D(("ZZ9000Net:couldn't create process\n"));
          ret = IOERR_OPENFAIL;
          ok = 0;
        }
        DeleteMsgPort(port);
      }
      } /* end first_open init */
    }
  } else {
    ret = IOERR_OPENFAIL;
    ok = 0;
  }

	if (ok) {
		ret = 0;
    db->db_Lib.lib_Flags &= ~LIBF_DELEXP;
	}

	if (ret == IOERR_OPENFAIL) {
		ioreq->ios2_Req.io_Unit   = (0);
		ioreq->ios2_Req.io_Device = (0);
		ioreq->ios2_Req.io_Error  = ret;
		db->db_Lib.lib_OpenCnt--;
	}
	ioreq->ios2_Req.io_Message.mn_Node.ln_Type = NT_REPLYMSG;

	D(("ZZ9000Net: DevOpen return code %ld\n",ret));

	return ret;
}

SAVEDS BPTR DevClose(   ASMR(a1) struct IORequest *ioreq        ASMREG(a1),
                            ASMR(a6) DEVBASEP                       ASMREG(a6) )
{
	/* ULONG unit; */
	BPTR  ret = (0);

	D(("ZZ9000Net: DevClose open count %ld\n",db->db_Lib.lib_OpenCnt));

	if (!ioreq)
		return ret;

	/* Free this opener's BufferManagement. Each OpenDevice allocates one;
	 * previously this was leaked on every close. */
	{
		struct IOSana2Req *s2 = (struct IOSana2Req *)ioreq;
		if (s2->ios2_BufferManagement) {
			FreeVec(s2->ios2_BufferManagement);
			s2->ios2_BufferManagement = NULL;
		}
	}

	db->db_Lib.lib_OpenCnt--;

  if (db->db_Lib.lib_OpenCnt == 0) {
    /* Last opener gone — disable HW IRQ, tear down worker process.
     * Previously the IRQ was disabled on every close, which killed
     * Roadshow's RX if a diagnostic tool opened+closed the device. */
    *(volatile USHORT*)(ZZ9K_REGS+0x04) = 0;
    D(("ZZ9000Net: ZZ interrupt disabled\n"));

    if (db->db_interrupt) {
      D(("ZZ9000Net: Remove IntServer...\n"));
      Forbid();
      RemIntServer((db->db_Flags & DEVF_INT2MODE) ? INTB_PORTS : INTB_EXTER, db->db_interrupt);
      db->db_interrupt = 0;
      Permit();
    }
    if (db->db_Proc) {
      D(("ZZ9000Net: End Proc...\n"));
      Signal((struct Task*)db->db_Proc, SIGBREAKF_CTRL_C);
      db->db_Proc = 0;

      ObtainSemaphore(&db->db_ProcExitSem);
      ReleaseSemaphore(&db->db_ProcExitSem);
    }

    /* No RX worker can be consulting the group table past this point. */
    zznet_mcast_reset(&db->db_Mcast, &zznet_mcast_hw);

    /* Staging buffer is freed only after the worker process has
     * exited above (ObtainSemaphore/ReleaseSemaphore pair). That
     * guarantees no read_frame can still be in flight referencing
     * db_RxStage, because all RX paths run inside frame_proc. */
    if (db->db_RxStage) {
      FreeVec(db->db_RxStage);
      db->db_RxStage = NULL;
    }
  }

	ioreq->io_Device = (0);
	ioreq->io_Unit   = (struct Unit *)(-1);

	if (db->db_Lib.lib_Flags & LIBF_DELEXP)
		ret = DevExpunge(db);

	return ret;
}

static uint16_t read_tx_status(void *context)
{
	(void)context;
	return *(volatile USHORT*)(ZZ9K_REGS+ZZ9K_TX_STATUS);
}

SAVEDS BPTR DevExpunge( ASMR(a6) DEVBASEP                        ASMREG(a6) )
{
	BPTR seglist = db->db_SegList;

	if( db->db_Lib.lib_OpenCnt )
	{
		db->db_Lib.lib_Flags |= LIBF_DELEXP;
		return (0);
	}

	/* Asynchronous sends still outstanding own their TX-window slots until
	 * the card retires them. A reloaded driver would hand those slots out
	 * again and count the old completions against its new sends, so give
	 * them a moment and refuse the expunge if they are still in DMA (the
	 * firmware retires a stalled send, so a later expunge succeeds). */
	if ((db->db_Flags & DEVF_TXASYNC) &&
	    !zznet_tx_drain(&db->db_Tx, read_tx_status, NULL,
	                    ZZNET_TX_WAIT_READS))
	{
		D(("ZZ9000Net: TX still in flight, expunge deferred\n"));
		db->db_Lib.lib_Flags |= LIBF_DELEXP;
		return (0);
	}

  D(("ZZ9000Net: Remove Device Node...\n"));
  Remove((struct Node*)db);

	CloseLibrary(DOSBase);
	CloseLibrary(UtilityBase);
	FreeMem( ((BYTE*)db)-db->db_Lib.lib_NegSize,(ULONG)(db->db_Lib.lib_PosSize + db->db_Lib.lib_NegSize));

	return seglist;
}

struct Device *TimerBase;
static void set_last_start()
{
  struct { void *db_SysBase; } *db = (void*)0x4;
  struct IORequest req;
  memset(&req, 0, sizeof(req));
  req.io_Message.mn_Length = sizeof(req);

  if (OpenDevice(TIMERNAME, UNIT_MICROHZ, &req, 0) == 0)
  {
    TimerBase = req.io_Device;
    GetSysTime(&global_stats.LastStart);
    CloseDevice(&req);
  }
}

ULONG read_frame(struct IOSana2Req *req, volatile UBYTE *eth, const ULONG *hdr, USHORT sz, USHORT tp);
ULONG write_frame(DEVBASETYPE *db, struct IOSana2Req *req, UBYTE *frame, int slot);
static ULONG write_frame_async(DEVBASETYPE *db, struct IOSana2Req *req);

SAVEDS VOID DevBeginIO( ASMR(a1) struct IOSana2Req *ioreq       ASMREG(a1),
                            ASMR(a6) DEVBASEP                       ASMREG(a6) )
{
	ULONG unit = (ULONG)ioreq->ios2_Req.io_Unit;
	(void)unit;

	ioreq->ios2_Req.io_Message.mn_Node.ln_Type = NT_MESSAGE;
  ioreq->ios2_Req.io_Error = S2ERR_NO_ERROR;
  ioreq->ios2_WireError = S2WERR_GENERIC_ERROR;

	//D(("BeginIO command %ld unit %ld\n",(LONG)ioreq->ios2_Req.io_Command,unit));

	switch( ioreq->ios2_Req.io_Command ) {
  case CMD_READ:
    if (ioreq->ios2_BufferManagement == NULL) {
      ioreq->ios2_Req.io_Error = S2ERR_BAD_ARGUMENT;
      ioreq->ios2_WireError = S2WERR_BUFF_ERROR;
    }
    else {
      // not quick, add request to reader list
      // will be handled on interrupts by frame_proc
      ioreq->ios2_Req.io_Flags &= ~SANA2IOF_QUICK;
      ObtainSemaphore(&db->db_ReadListSem);
      AddHead((struct List*)&db->db_ReadList, (struct Node*)ioreq);
      ReleaseSemaphore(&db->db_ReadListSem);
      ioreq = NULL;
    }
    break;
  case S2_BROADCAST:
    /* SANA-II: S2_BROADCAST writes the broadcast address into the
     * request's inline ios2_DstAddr array. The old guard tested the array
     * address, which can never be NULL (it is a member, not a pointer) —
     * write the address unconditionally and drop the dead branch. */
    memset(ioreq->ios2_DstAddr, 0xff, HW_ADDRFIELDSIZE);
    /* fall through */
  case S2_MULTICAST:
    if (!zznet_mcast_send_ok(ioreq->ios2_DstAddr)) {
      ioreq->ios2_Req.io_Error = S2ERR_BAD_ADDRESS;
      ioreq->ios2_WireError = S2WERR_BAD_MULTICAST;
      break;
    }
    /* fall through */
  case CMD_WRITE: {
    ULONG res = (db->db_Flags & DEVF_TXASYNC)
        ? write_frame_async(db, ioreq)
        : write_frame(db, ioreq, (UBYTE*)(ZZ9K_REGS+ZZ9K_TX), -1);
    if (res!=0) {
      ioreq->ios2_Req.io_Error = S2ERR_NO_RESOURCES;
      ioreq->ios2_WireError = S2WERR_GENERIC_ERROR;
    } else {
      ioreq->ios2_Req.io_Error = 0;
      global_stats.PacketsSent++;
    }
    break;
  }

  case S2_ADDMULTICASTADDRESS:
  case S2_DELMULTICASTADDRESS:
    if ((ioreq->ios2_SrcAddr[0] & 1) == 0) {
      ioreq->ios2_Req.io_Error = S2ERR_BAD_ADDRESS;
      ioreq->ios2_WireError = S2WERR_BAD_MULTICAST;
    } else {
      LONG result = zznet_mcast_change(db, ioreq->ios2_SrcAddr,
          ioreq->ios2_Req.io_Command == S2_ADDMULTICASTADDRESS);
      if (result != 0) {
        ioreq->ios2_Req.io_Error = result;
        ioreq->ios2_WireError =
            (result == S2ERR_NO_RESOURCES) ? S2WERR_MULTICAST_FULL :
            (result == S2ERR_BAD_STATE) ? S2WERR_BAD_MULTICAST :
            S2WERR_GENERIC_ERROR;
      } else {
        ioreq->ios2_WireError = 0;
      }
    }
    break;

  case S2_READORPHAN:
    if (!ioreq->ios2_BufferManagement)
			{
				ioreq->ios2_Req.io_Error = S2ERR_BAD_ARGUMENT;
				ioreq->ios2_WireError = S2WERR_BUFF_ERROR;
			}
    else
			{
        /* Queue it like a CMD_READ: frame_proc replies to it with a
         * frame that no read of its packet type wants, and DevAbortIO
         * can find it. Setting ioreq = NULL without queueing it left the
         * request with no reply and no way to abort it. AddTail keeps
         * orphan readers first come, first served. */
        ioreq->ios2_Req.io_Flags &= ~SANA2IOF_QUICK;
        ObtainSemaphore(&db->db_ReadListSem);
        AddTail((struct List*)&db->db_OrphanList, (struct Node*)ioreq);
        ReleaseSemaphore(&db->db_ReadListSem);
        ioreq = NULL;
			}
    break;

  case S2_CONFIGINTERFACE:   /* forward request */
    /* fall through */
  case S2_ONLINE:
    set_last_start();
    is_online = TRUE;
    break;
  case S2_OFFLINE:
    is_online = FALSE;
    break;

  case S2_GETSTATIONADDRESS:
    memcpy(ioreq->ios2_SrcAddr, HW_MAC, HW_ADDRFIELDSIZE); /* current */
    memcpy(ioreq->ios2_DstAddr, HW_MAC, HW_ADDRFIELDSIZE); /* default */
    break;
  case S2_DEVICEQUERY:
    {
      struct Sana2DeviceQuery *devquery;

      devquery = ioreq->ios2_StatData;
      devquery->DevQueryFormat = 0;        /* "this is format 0" */
      devquery->DeviceLevel = 0;           /* "this spec defines level 0" */

      if (devquery->SizeAvailable >= 18) devquery->AddrFieldSize = HW_ADDRFIELDSIZE * 8; /* Bits! */
      if (devquery->SizeAvailable >= 22) devquery->MTU           = 1500;
      if (devquery->SizeAvailable >= 26) devquery->BPS           = 1000*1000*100;
      if (devquery->SizeAvailable >= 30) devquery->HardwareType  = S2WireType_Ethernet;

      devquery->SizeSupplied = (devquery->SizeAvailable<30?devquery->SizeAvailable:30);
    }
    break;
  case S2_GETGLOBALSTATS:
    if (ioreq->ios2_StatData) {
      memcpy(ioreq->ios2_StatData, &global_stats, sizeof(struct Sana2DeviceStats));
    }
    break;
  case S2_GETSPECIALSTATS:
    {
      /* issue #29: expose RxEmptySlot — empty (firmware-cleared) RX slots the
       * framer skipped instead of acking. ZZNetStats prints it by name. */
      struct Sana2SpecialStatHeader *s2ssh = (struct Sana2SpecialStatHeader *)ioreq->ios2_StatData;
      if (s2ssh) {
        struct Sana2SpecialStatRecord *rec =
            (struct Sana2SpecialStatRecord *)(s2ssh + 1);
        ULONG max = s2ssh->RecordCountMax;
        ULONG n = 0;
        if (n < max) { rec[n].Type = ZZSS_RX_EMPTY_SLOT; rec[n].Count = rxv_empty_slot;   rec[n].String = (char*)"RxEmptySlot"; n++; }
        /* issue #29 ACK probe (send-wedge diagnostic) */
        if (n < max) { rec[n].Type = ZZSS_RX_P445_IN;    rec[n].Count = rxv_p445_in;      rec[n].String = (char*)"P445In";     n++; }
        if (n < max) { rec[n].Type = ZZSS_RX_SRV_ACK;    rec[n].Count = rxv_srv_ack;      rec[n].String = (char*)"SrvAck";     n++; }
        if (n < max) { rec[n].Type = ZZSS_RX_SRV_ACK_UPD;rec[n].Count = rxv_srv_ack_upd;  rec[n].String = (char*)"SrvAckUpd";  n++; }
        if (n < max) { rec[n].Type = ZZSS_RX_P445_OUT;   rec[n].Count = rxv_p445_out;     rec[n].String = (char*)"P445Out";    n++; }
        if (n < max) { rec[n].Type = ZZSS_RX_TX_SEQ;     rec[n].Count = rxv_tx_seq;       rec[n].String = (char*)"TxSeq";      n++; }
        if (n < max) { rec[n].Type = ZZSS_RX_TX_SEQ_MAX; rec[n].Count = rxv_tx_seq_max;   rec[n].String = (char*)"TxSeqMax";   n++; }
        s2ssh->RecordCountSupplied = n;
      }
    }
    break;
  default:
    {
      ioreq->ios2_Req.io_Error = S2ERR_NOT_SUPPORTED;
      ioreq->ios2_WireError = S2WERR_GENERIC_ERROR;
      break;
    }
	}

	if (ioreq) {
		DevTermIO(db, (struct IORequest*)ioreq);
  }
}

SAVEDS LONG DevAbortIO( ASMR(a1) struct IORequest *ioreq        ASMREG(a1),
                            ASMR(a6) DEVBASEP                       ASMREG(a6) )
{
	struct IOSana2Req* ios2 = (struct IOSana2Req*)ioreq;
	struct Node* n;
	LONG ret = -1;

	D(("ZZ9000Net: AbortIO on %lx\n",(ULONG)ioreq));

	/* Walk the read list under the semaphore to make sure the IO is still
	 * pending (and not already being serviced by frame_proc). Only then is
	 * it safe to Remove()/Reply it; otherwise the caller gets -1 meaning
	 * "IO was not abortable". */
	ObtainSemaphore(&db->db_ReadListSem);
	for (n = db->db_ReadList.lh_Head; n->ln_Succ; n = n->ln_Succ) {
		if (n == (struct Node*)ioreq) {
			Remove(n);
			ret = 0;
			break;
		}
	}
	if (ret != 0) {
		for (n = db->db_OrphanList.lh_Head; n->ln_Succ; n = n->ln_Succ) {
			if (n == (struct Node*)ioreq) {
				Remove(n);
				ret = 0;
				break;
			}
		}
	}
	ReleaseSemaphore(&db->db_ReadListSem);

	if (ret == 0) {
		ioreq->io_Error = IOERR_ABORTED;
		ios2->ios2_WireError = 0;
		ReplyMsg((struct Message*)ioreq);
	}
	return ret;
}

void DevTermIO( DEVBASEP, struct IORequest *ioreq )
{
  struct IOSana2Req* ios2 = (struct IOSana2Req*)ioreq;

  if (!(ios2->ios2_Req.io_Flags & SANA2IOF_QUICK)) {
    ReplyMsg((struct Message *)ioreq);
  } else {
    ioreq->io_Message.mn_Node.ln_Type = NT_REPLYMSG;
  }
}

/* Frame header layout in the ZZ9000 RX window (MMIO-backed):
 *   +0..+1   USHORT  total size
 *   +2..+3   USHORT  serial (increments each new frame)
 *   +4..+9   UBYTE[] destination MAC
 *   +10..+15 UBYTE[] source MAC
 *   +16..+17 USHORT  ethertype
 *   +18..    payload
 */

static uint16_t zznet_rx_hw_word(void *ctx, unsigned off)
{
	(void)ctx;
	return *(volatile USHORT *)(ZZ9K_REGS + ZZ9K_RX + off);
}

/* Fetch [size:2][serial:2] in one bus cycle on Z3 (32-bit) — the two
 * values always move together and live in adjacent words, so there is
 * no reason to poke the card twice.  Zorro II splits that read, size
 * first, so read the serial first there (zznet_rx_header_split) when the
 * firmware allows it. */
static uint32_t zznet_rx_hw_header(void *ctx)
{
	if (zznet_rx_split)
		return zznet_rx_header_split(zznet_rx_hw_word, ctx);
	(void)ctx;
	return *(volatile ULONG *)(ZZ9K_REGS + ZZ9K_RX);
}

static uint16_t zznet_rx_hw_status(void *ctx)
{
	(void)ctx;
	return *(volatile USHORT *)(ZZ9K_REGS + ZZ_REG_ETH_RX_STATUS);
}

static const struct zznet_rx_io zznet_rx_hw = {
	zznet_rx_hw_header,
	zznet_rx_hw_status,
	0
};

/* Bulk MMIO→RAM copy for an RX payload.
 *
 * Source is the FPGA RX window (word-aligned for non-RAW at frame+18,
 * longword-aligned for RAW at frame+4). We place the destination
 * inside `base` at the same 2-byte phase as the source so the body of
 * the copy can be done in aligned longword reads on both sides — the
 * expensive side (MMIO) drops to 1 bus cycle per 4 bytes instead of 2.
 *
 * Returns the start of the valid bytes inside `base`, which the caller
 * then passes to Roadshow's CopyToBuffer as a RAM source.
 */
/* 32 bytes per block, eight registers in and out: on a 68060 reading the
 * Zorro III RX window the per-longword loop spends as much on instructions
 * as on the bus.  `blocks` is at least 1. */
static void zznet_copy_blocks(ULONG *dst, volatile ULONG *src, ULONG blocks)
{
	register ULONG *d __asm__("a0") = dst;
	register volatile ULONG *s __asm__("a1") = src;
	register ULONG n __asm__("d0") = blocks;

	__asm__ volatile(
		"1:	movem.l (%1)+,%%d1-%%d7/%%a2\n"
		"	movem.l %%d1-%%d7/%%a2,(%0)\n"
		"	lea 32(%0),%0\n"
		"	subq.l #1,%2\n"
		"	bne.s 1b\n"
		: "+a"(d), "+a"(s), "+d"(n)
		:
		: "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a2", "cc", "memory");
}

static inline UBYTE* zznet_mmio_read_block(volatile UBYTE *src, UBYTE *base, ULONG n) {
	/* Caller contract: `base` is longword-aligned (enforced at AllocVec
	 * time in DevOpen). `src` is word-aligned and its 2-byte phase
	 * picks whether the body of the copy starts at `base` (RAW, src
	 * 4-aligned) or `base + 2` (non-RAW, src at frame+18). After the
	 * leading-word branch fires (if any), both src and dst are
	 * longword-aligned, and they stay that way through the longword
	 * loop — so every typed wide access in this function lands on an
	 * aligned address. */
	UBYTE *dst = base + ((ULONG)src & 2);   /* match source 2-byte phase */
	UBYTE *dst_start = dst;

	if (n == 0) return dst_start;

	/* Consume a leading 2-byte misalignment once — but only when at
	 * least 2 bytes remain. A stray 1-byte payload (runt frame) would
	 * otherwise underflow the unsigned `n` and walk the longword loop
	 * across the whole FPGA window. For n == 1 we fall straight through
	 * to the final single-byte copy below. */
	if (((ULONG)src & 2) && n >= 2) {
		*(USHORT*)dst = *(volatile USHORT*)src;
		src += 2; dst += 2; n -= 2;
	}

	/* Bulk longword stream runs only when src is actually 4-aligned. If
	 * the leading-word branch was skipped because n < 2, src is still
	 * 2-aligned and we drop straight to the byte tail. */
	if (((ULONG)src & 3) == 0) {
		volatile ULONG *ls = (volatile ULONG*)src;
		ULONG          *ld = (ULONG*)dst;
		ULONG longs = n >> 2;
		if (longs >= 8) {
			zznet_copy_blocks(ld, ls, longs >> 3);
			ld += longs & ~7UL;
			ls += longs & ~7UL;
			longs &= 7;
		}
		while (longs--) *ld++ = *ls++;
		src = (volatile UBYTE*)ls;
		dst = (UBYTE*)ld;
		n &= 3;
	}

	if (n >= 2) {
		*(USHORT*)dst = *(volatile USHORT*)src;
		src += 2; dst += 2; n -= 2;
	}
	if (n) {
		*dst = *src;
	}

	return dst_start;
}

/* Deliver one received frame to one read request. frame_proc has already
 * staged the frame: `eth` is its first byte, in db_RxStage (RAM), or in
 * the RX window itself when no staging buffer could be allocated. `hdr`
 * is the frame's header as frame_proc read it (zznet_rx_hdr). When
 * several openers read the same packet type, frame_proc calls this once
 * per opener on the same staged frame, so the frame crosses the Zorro bus
 * only once. */
ULONG read_frame(struct IOSana2Req *req, volatile UBYTE *eth, const ULONG *hdr, USHORT sz, USHORT tp)
{
	struct BufferManagement *bm;
	volatile UBYTE *frame_ptr;
	ULONG datasize;
	ULONG err = 0;

	/* Size policy split by listener type:
	 *   - RAW   : accept up to HW_ETH_MAX_RAW  (1518, VLAN-tagged).
	 *   - non-RAW : accept up to HW_ETH_MAX_STD (1514, untagged), since
	 *               we advertise MTU = 1500 to the SANA-II client.
	 *
	 * frame_proc already drops wire-level garbage (sz < 18 or sz >
	 * HW_ETH_MAX_RAW) before matching a listener, so these checks only
	 * fire for frames that are protocol-shaped but don't fit the
	 * listener's contract — e.g. a VLAN-tagged frame delivered to a
	 * non-RAW listener. In that case returning an error is correct:
	 * the oversized frame genuinely cannot be delivered through the
	 * non-RAW path without overrunning the client's MTU-sized buffer. */
	if (req->ios2_Req.io_Flags & SANA2IOF_RAW) {
		if (sz > HW_ETH_MAX_RAW) {
			req->ios2_Req.io_Error = S2ERR_SOFTWARE;
			req->ios2_WireError    = S2WERR_BUFF_ERROR;
			return 1;
		}
		frame_ptr = eth;
		datasize  = sz;
		req->ios2_Req.io_Flags = SANA2IOF_RAW;
	} else {
		if (sz < HW_ETH_HDR_SIZE || sz > HW_ETH_MAX_STD) {
			req->ios2_Req.io_Error = S2ERR_SOFTWARE;
			req->ios2_WireError    = S2WERR_BUFF_ERROR;
			return 1;
		}
		frame_ptr = eth + HW_ETH_HDR_SIZE;
		datasize  = (ULONG)sz - HW_ETH_HDR_SIZE;   /* ≤ HW_ETH_MTU by the check above */
		req->ios2_Req.io_Flags = 0;
	}

	req->ios2_DataLength = datasize;

	/* SANA-II contract: bm_CopyToBuffer is a synchronous copy — it reads
	 * `datasize` bytes from the source into the client-owned destination
	 * and returns success/failure of a completed copy. frame_proc relies
	 * on that twice: it reuses db_RxStage for the next frame, and it acks
	 * the firmware slot (rx_accept) once every reader has been served. */
	bm = (struct BufferManagement *)req->ios2_BufferManagement;
	if (!(*bm->bm_CopyToBuffer)((void*)req->ios2_Data, (void*)frame_ptr, datasize)) {
		req->ios2_Req.io_Error = S2ERR_SOFTWARE;
		req->ios2_WireError    = S2WERR_BUFF_ERROR;
		err = 1;
	} else {
		req->ios2_Req.io_Error = req->ios2_WireError = 0;
	}

	/* The 12-byte dst+src MAC header comes from the copy frame_proc made
	 * of it (three longwords), so a second reader costs no bus cycles
	 * here. The destination ios2_DstAddr / ios2_SrcAddr fields are
	 * word-aligned per SANA-II, so splitting each long back into two word
	 * stores is safe. */
	{
		ULONG m0 = hdr[0];    /* dst[0..3]           */
		ULONG m1 = hdr[1];    /* dst[4..5] src[0..1] */
		ULONG m2 = hdr[2];    /* src[2..5]           */

		USHORT *wd = (USHORT*)req->ios2_DstAddr;
		USHORT *ws = (USHORT*)req->ios2_SrcAddr;
		wd[0] = (USHORT)(m0 >> 16);
		wd[1] = (USHORT)(m0 & 0xFFFF);
		wd[2] = (USHORT)(m1 >> 16);
		ws[0] = (USHORT)(m1 & 0xFFFF);
		ws[1] = (USHORT)(m2 >> 16);
		ws[2] = (USHORT)(m2 & 0xFFFF);

		req->ios2_Req.io_Flags |= zznet_mcast_rx_flags(req->ios2_DstAddr);
	}

	req->ios2_PacketType = tp;

	return err;
}

/* slot < 0: the synchronous send from the start of the TX window. slot
 * 0..3: an asynchronous send from that slot, which the caller has taken
 * from db_Tx under db_TxSem. */
ULONG write_frame(DEVBASETYPE *db, struct IOSana2Req *req, UBYTE *frame, int slot)
{
	struct BufferManagement *bm;
	USHORT sz = 0;
	ULONG  rc = 0;

	if (req->ios2_Req.io_Flags & SANA2IOF_RAW) {
		sz = req->ios2_DataLength;
	} else {
		sz = req->ios2_DataLength + HW_ETH_HDR_SIZE;

		/* Build the 14-byte Ethernet header. Using memcpy (non-volatile
		 * frame pointer) lets libc / the compiler emit move.l where the
		 * alignment permits; forcing word stores here costs Zorro III
		 * bandwidth versus the baseline. The reg write below is volatile
		 * and serves as the commit barrier before we kick TX. */
		*((USHORT*)(frame + 12)) = (USHORT)req->ios2_PacketType;
		memcpy(frame,     req->ios2_DstAddr, HW_ADDRFIELDSIZE);
		memcpy(frame + 6, HW_MAC,            HW_ADDRFIELDSIZE);
		frame += HW_ETH_HDR_SIZE;
	}

	if (sz == 0) {
		return 0;
	}

	bm = (struct BufferManagement *)req->ios2_BufferManagement;
	if (!(*bm->bm_CopyFromBuffer)(frame, req->ios2_Data, req->ios2_DataLength)) {
		return 1;
	}

	/* issue #29 ACK probe: for the SMB (445) connection, record the Amiga's
	 * outbound send seq from the staged TX-window frame (non-RAW: `frame` now
	 * points at the IP packet). dst port 445 = Amiga -> server. Parsed before
	 * the kick so it never races the FPGA DMA. Compared against rxv_srv_ack at
	 * the stall: rxv_tx_seq < rxv_srv_ack ⇒ resending already-acked data. */
	if (!(req->ios2_Req.io_Flags & SANA2IOF_RAW) &&
	    (USHORT)req->ios2_PacketType == 0x0800) {
		USHORT sp = 0, dp = 0;
		ULONG  seq = 0, paylen = 0;
		if (zznet_parse_ip_tcp((volatile const UBYTE *)frame,
		                       req->ios2_DataLength, &sp, &dp,
		                       &seq, NULL, &paylen) &&
		    dp == 445) {
			ULONG end = seq + paylen;
			rxv_p445_out++;
			rxv_tx_seq = seq;
			if ((LONG)(end - rxv_tx_seq_max) > 0)
				rxv_tx_seq_max = end;
		}
	}

	if (slot >= 0) {
		/* Queued, not sent: the bus cycle returns at once and the slot
		 * stays the firmware's until ETH_TX_STATUS retires it. A refused
		 * submission is retired the same way and cannot be told apart
		 * from a sent one, so there is no result to read back. */
		USHORT word = zznet_tx_word(slot, sz);

		if (db->db_Flags & DEVF_TXSHIFT)
			word |= ZZNET_TX_OFFSET2;
		*(volatile USHORT*)(ZZ9K_REGS+0x80) = word;
		zznet_tx_submitted(&db->db_Tx);
		return 0;
	}

	{
		volatile USHORT *reg = (volatile USHORT*)(ZZ9K_REGS+0x80);
		*reg = sz;      /* kick the TX engine */
		rc   = *reg;    /* read back hardware status */
		if (rc) {
			D(("tx err: %d\n",rc));
		}
	}

	return rc;
}

/* Asynchronous send: take the next TX slot in submission order, waiting
 * for the firmware to retire the oldest one while all four are in flight.
 * A slot is reused only after ETH_TX_STATUS has counted its frame, so the
 * copy into it can never overwrite a frame the GEM is still reading. */
static ULONG write_frame_async(DEVBASETYPE *db, struct IOSana2Req *req)
{
	ULONG rc = 1;
	ULONG reads;
	int slot;

	/* A frame longer than a slot would run into the next one. */
	if (req->ios2_DataLength > HW_ETH_MAX_RAW)
		return 1;

	ObtainSemaphore(&db->db_TxSem);
	for (reads = 0; (slot = zznet_tx_slot(&db->db_Tx)) < 0 &&
	                reads < ZZNET_TX_WAIT_READS; reads++)
		zznet_tx_reclaim(&db->db_Tx,
		                 *(volatile USHORT*)(ZZ9K_REGS+ZZ9K_TX_STATUS));
	if (slot >= 0) {
		/* Shifted, the frame starts 2 bytes into the slot and the
		 * stack's CopyFromBuff writes the IP payload to a longword
		 * aligned card address. */
		rc = write_frame(db, req,
		                 (UBYTE*)(ZZ9K_REGS + ZZ9K_TX +
		                          (ULONG)slot * ZZNET_TX_SLOT_SIZE +
		                          ((db->db_Flags & DEVF_TXSHIFT) ? 2 : 0)),
		                 slot);
	} else {
		D(("tx: no slot retired\n"));
	}
	ReleaseSemaphore(&db->db_TxSem);
	return rc;
}

/* Detach from `list` at most one request per opener, up to `limit`
 * requests in `matches`, and return how many. The selection rule is
 * zznet_reader_take (readers.h, host-tested in net/tests). With any_type
 * every request matches (S2_READORPHAN); otherwise only those reading
 * packet type `type`. Taking `next` before Remove() keeps the walk safe.
 * The caller holds db_ReadListSem. */
static UWORD take_readers(DEVBASETYPE *db, struct List *list, BOOL any_type, USHORT type,
                          struct IOSana2Req **matches, UWORD limit)
{
  const void *owners[ZZNET_MAX_FRAME_READERS];
  struct IOSana2Req *ior, *next;
  unsigned nmatch = 0;

  for (ior = (struct IOSana2Req *)list->lh_Head;
       nmatch < limit &&
       (next = (struct IOSana2Req *)ior->ios2_Req.io_Message.mn_Node.ln_Succ);
       ior = next) {
    if (!any_type && ior->ios2_PacketType != type)
      continue;
    if (zznet_reader_take(owners, &nmatch, limit, ior->ios2_BufferManagement)) {
      Remove((struct Node*)ior);
      matches[nmatch - 1] = ior;
    }
  }
  return (UWORD)nmatch;
}

SAVEDS void frame_proc() {
  ULONG wmask;

  D(("ZZ9000Net: frame_proc()\n"));

  struct ProcInit* init;

  {
    struct { void *db_SysBase; } *db = (void*)0x4;
    struct Process* proc;

    proc = (struct Process*)FindTask(NULL);
    WaitPort(&proc->pr_MsgPort);
    init = (struct ProcInit*)GetMsg(&proc->pr_MsgPort);
  }

  struct devbase* db = init->db;

  init->error = 0;
  db = init->db;
  ObtainSemaphore(&db->db_ProcExitSem);
  ReplyMsg((struct Message*)init);

  wmask = SIGBREAKF_CTRL_F | SIGBREAKF_CTRL_C;

  struct Task *self = FindTask(NULL);
  struct zznet_rx_drain drain = {0};
  struct zznet_rx_state rx_state;
  USHORT fw_version = *(volatile USHORT *)(ZZ9K_REGS + ZZ_REG_FW_VERSION);
  zznet_rx_reset(&rx_state, fw_version);
  zznet_rx_split = zznet_z2 && zznet_rx_serial_first(fw_version);
  zznet_rx_drain_reset(&drain);
  /* Ask for the payload longword aligned in the window when the firmware
   * can do it: the staging copy then reads the window aligned. The
   * firmware flags each frame written that way, so a frame queued before
   * the switch is still read correctly. */
  BOOL rx_offset2 = (*(volatile USHORT *)(ZZ9K_REGS + ZZNET_ETH_CONFIG) &
                     ZZNET_ETH_CONFIG_CAP_RX_OFFSET2) != 0;
  if (rx_offset2)
    *(volatile USHORT *)(ZZ9K_REGS + ZZNET_ETH_CONFIG) =
      ZZNET_ETH_CONFIG_RX_OFFSET2 | 1;
  ULONG  recv          = Wait(wmask);   /* wait for first packet */

  volatile UBYTE*  frm_base  = (volatile UBYTE*)(ZZ9K_REGS+ZZ9K_RX);
  volatile USHORT* rx_accept = (volatile USHORT*)(ZZ9K_REGS+0x82);
  volatile USHORT* irq_ctrl  = (volatile USHORT*)(ZZ9K_REGS+0x04);

  while (1) {
    if (recv & SIGBREAKF_CTRL_C) {
      D(("ZZ9000Net: process end\n"));
      break;
    }

    struct zznet_rx_decision d = zznet_rx_next(&rx_state, &zznet_rx_hw);
    USHORT sz = d.size, serial = d.serial;
    /* frm + 4 is the frame's first byte; 2 later on an offset-2 frame. */
    volatile UBYTE* frm = frm_base + (d.offset2 ? 2 : 0);

    if (d.empty)
      rxv_empty_slot++;
    global_stats.BadData  += d.bad_data;
    global_stats.Overruns += d.overruns;

    if (d.action == ZZNET_RX_WAIT) {
      /* Nothing new or an empty slot. Re-enable the ethernet IRQ so the
       * ISR can wake us, then sleep. Enable-before-wait is correct: if a
       * frame raced in between our header read and the enable, the ISR
       * will signal and Wait returns immediately. */
      int pri = zznet_rx_drain_reset(&drain);
      if (pri != ZZNET_RX_PRI_KEEP)
        SetTaskPri(self, pri);
      *irq_ctrl = 1;
      recv = Wait(wmask);
      continue;
    }

    /* Bound the drain: under a flood the backlog never empties and the
     * WAIT branch never sleeps. Every ZZNET_RX_DRAIN_BUDGET frames,
     * alternate with a budget at ZZNET_FRAMER_YIELD_PRI, where tasks
     * above it preempt the framer and equal tasks share time slices. */
    {
      int pri = zznet_rx_drain_frame(&drain);
      if (pri != ZZNET_RX_PRI_KEEP)
        SetTaskPri(self, pri);
    }

    if (d.action == ZZNET_RX_DROP) {
      /* Ack with the frame's serial so the firmware RX-accept handshake
       * advances past exactly this (bad) frame and nothing else. */
      *rx_accept = serial;
      continue;
    }

    zznet_rx_hdr[0] = *(volatile ULONG*)(frm + 4);
    zznet_rx_hdr[1] = *(volatile ULONG*)(frm + 8);
    zznet_rx_hdr[2] = *(volatile ULONG*)(frm + 12);
    zznet_rx_hdr[3] = (ULONG)*(volatile USHORT*)(frm + 16) << 16;
    USHORT packet_type = (USHORT)(zznet_rx_hdr[3] >> 16);
    struct IOSana2Req *matches[ZZNET_MAX_FRAME_READERS];
    UWORD nmatch, m, limit;
    BOOL typed;

    /* GEM hash collisions are not unknown packet types. Ack and drop
     * the exact miss before reader selection; UnknownTypesReceived
     * stays reserved for an accepted frame with no reader or a failed
     * read. */
    {
      struct zznet_rx_plan plan = zznet_frame_plan(db, (const UBYTE *)zznet_rx_hdr);

      if (!plan.select_reader) {
        if (plan.count_unknown)
          global_stats.UnknownTypesReceived++;
        *rx_accept = serial;
        continue;
      }
    }

    /* Detach one read request per opener for this packet type (see
     * take_readers). There can be no more matches than openers, so the
     * walk stops there: with one opener (the usual case) it ends at the
     * first match, as it did before readers were per opener. lib_OpenCnt
     * also counts openers that never read (ZZNetStats), so it is only an
     * upper bound, which is all the walk needs. A frame no read of its
     * type wants goes to the S2_READORPHAN requests instead, one per
     * opener as well. Doing the payload copy (read_frame) and ReplyMsg
     * outside the semaphore keeps DevAbortIO / CMD_READ unblocked for
     * the duration of the copies. */
    limit = db->db_Lib.lib_OpenCnt;
    if (limit > ZZNET_MAX_FRAME_READERS)
      limit = ZZNET_MAX_FRAME_READERS;
    ObtainSemaphore(&db->db_ReadListSem);
    nmatch = take_readers(db, &db->db_ReadList, FALSE, packet_type, matches, limit);
    typed = (nmatch != 0);
    if (!typed)
      nmatch = take_readers(db, &db->db_OrphanList, TRUE, 0, matches, limit);
    ReleaseSemaphore(&db->db_ReadListSem);

    if (nmatch) {
      /* Stage step: read the whole frame out of the RX window once, into
       * Fast RAM, so that every reader's bm_CopyToBuffer (Roadshow's
       * generic memcpy) sees a RAM source and copies at memory speed
       * instead of stalling the Zorro bus word by word, and so that a
       * second reader does not cross the bus again. The copy keeps the
       * window's 2-byte phase (zznet_mmio_read_block), so a non-RAW
       * reader's IP header lands just as it did before. Without a
       * staging buffer (the Fast RAM allocation failed at open time)
       * every reader copies from the window: slower, same result. */
      volatile UBYTE *eth = frm + 4;
      BOOL delivered = FALSE, failed = FALSE;

      if (db->db_RxStage && (ULONG)sz + 2 <= RX_STAGE_SIZE)
        eth = zznet_mmio_read_block(frm + 4, db->db_RxStage, sz);

      /* Deliver step: one read_frame per opener. Statistics count the
       * frame, not the copies: one PacketsReceived however many readers
       * got it, one UnknownTypesReceived if no read of its type wanted it
       * (orphan readers or none) or any of the reads failed. */
      for (m = 0; m < nmatch; m++) {
        ULONG res = read_frame(matches[m], eth, zznet_rx_hdr, sz, packet_type);
        if (res == 0) {
          delivered = TRUE;
        } else {
          /* read_frame already set io_Error/ios2_WireError; reply so the
           * caller learns the request failed instead of leaving it on
           * a now-dangling list entry. */
          D(("RERR %ld\n", res));
          failed = TRUE;
        }
        ReplyMsg((struct Message *)matches[m]);
      }
      if (delivered)
        global_stats.PacketsReceived++;
      if (failed || !typed)
        global_stats.UnknownTypesReceived++;

      /* issue #29 ACK probe, once per frame: for the SMB (445)
       * connection, record the server's cumulative ack from the same
       * bytes the stack received (the staged IP packet). src port 445 =
       * server -> Amiga. */
      if (delivered && packet_type == 0x0800 && sz > HW_ETH_HDR_SIZE) {
        USHORT sp = 0, dp = 0;
        ULONG  ack = 0;
        if (zznet_parse_ip_tcp(eth + HW_ETH_HDR_SIZE, (ULONG)sz - HW_ETH_HDR_SIZE,
                               &sp, &dp, NULL, &ack, NULL) &&
            sp == 445) {
          rxv_p445_in++;
          if (ack != rxv_srv_ack) {
            if ((LONG)(ack - rxv_srv_ack) > 0)
              rxv_srv_ack_upd++;
            rxv_srv_ack = ack;
          }
        }
      }
    } else {
      /* No reader of this type and no orphan reader: frame dropped. */
      global_stats.UnknownTypesReceived++;
    }

    /* Release the FPGA RX slot so the next frame can land. We ack with the
     * frame's own serial so the firmware RX-accept handshake advances past
     * exactly the frame we just read (a stray ack of an empty/other slot is
     * rejected firmware-side). We do NOT re-enable the ethernet IRQ here —
     * staying masked lets us drain any already-queued frames via the next
     * loop iteration without paying for an IRQ we'd ignore anyway. */
    *rx_accept = serial;
  }
  // disable interrupt
  *(volatile USHORT*)(ZZ9K_REGS+0x04) = 0;
  /* Hand the default layout back for whatever opens the card next. */
  if (rx_offset2)
    *(volatile USHORT *)(ZZ9K_REGS + ZZNET_ETH_CONFIG) = ZZNET_ETH_CONFIG_RX_OFFSET2;

  Forbid();
  ReleaseSemaphore(&db->db_ProcExitSem);
}
