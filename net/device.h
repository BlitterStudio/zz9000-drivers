/*
 * MNT ZZ9000 Network Driver (ZZ9000Net.device)
 * Copyright (C) 2016-2026, Lucie L. Hartmann <lucie@mntre.com>
 *                          MNT Research GmbH, Berlin
 *                          https://mntre.com
 * Copyright (C) 2018 Henryk Richter <henryk.richter@gmx.net>
 *
 * 2026 GCC port: Copyright (C) 2026, Dimitris Panokostas <midwan@gmail.com>
 *
 * More Info: https://mntre.com/zz9000
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * GNU General Public License v3.0 or later
 *
 * https://spdx.org/licenses/GPL-3.0-or-later.html
 */

/*
  device.h

  (C) 2018 Henryk Richter <henryk.richter@gmx.net>

  Device Functions and Definitions


*/
#ifndef _INC_DEVICE_H
#define _INC_DEVICE_H

/* defaults */
#define MAX_UNITS 4
#define HW_ADDRFIELDSIZE 6

/* includes */
#include "compiler.h"
#include "mcast.h"
#include "tx.h"
#include "txmap.h"
#include <dos/dos.h>
#include <exec/lists.h>
#include <exec/libraries.h>
#include <exec/devices.h>
#include <exec/semaphores.h>
#include "debug.h"
#include "sana2.h"

/* reassign Library bases from global definitions to own struct */
#define SysBase       db->db_SysBase
#define DOSBase       db->db_DOSBase
#define UtilityBase   db->db_UtilityBase
#define ExpansionBase db->db_ExpansionBase

struct DevUnit {
	/* HW Data (generic for now) (example only, unused in construct)*/
	ULONG	du_hwl0;
	ULONG	du_hwl1;
	ULONG	du_hwl2;
	APTR	du_hwp0;
	APTR	du_hwp1;
	APTR	du_hwp2;
};


#define DEVF_INT2MODE		(1L << 0)
#define DEVF_TXASYNC		(1L << 1) /* firmware has the asynchronous TX path */
#define DEVF_TXSHIFT		(1L << 2) /* ... and shifted slots (ETH_TX bit 14) */

struct devbase {
	struct Library db_Lib;
	BPTR db_SegList; /* from Device Init */

	ULONG db_Flags;   /* misc */
	struct Library *db_SysBase; /* Exec Base */
	struct Library *db_DOSBase;
	struct Library *db_UtilityBase;
	struct Library *db_ExpansionBase;
	struct Interrupt *db_interrupt;

	struct List db_ReadList;
	/* Pending S2_READORPHAN requests: they get a frame no CMD_READ of
	 * its packet type wants. Guarded by db_ReadListSem as well. */
	struct List db_OrphanList;
	struct SignalSemaphore db_ReadListSem;
	struct zznet_mcast db_Mcast; /* exact groups; lock is db_McastSem */
	struct SignalSemaphore db_McastSem;
	struct Process* db_Proc;
	struct SignalSemaphore db_ProcExitSem;

	/* RX payload staging buffer (see RX_STAGE_SIZE in device.c). Lifetime
	 * is tied to this device base: allocated on first open before the HW
	 * IRQ is enabled, freed on last close after the worker process has
	 * exited. Kept here (instead of file-static) so ownership and
	 * lifetime are bound to the devbase the RX path dereferences. */
	UBYTE *db_RxStage;

	/* Asynchronous TX slots (DEVF_TXASYNC). Set up once in DevInit and kept
	 * across close/reopen: frames submitted before a close may still be
	 * owned by the firmware, so their slots must retire before reuse. */
	struct zznet_tx_state db_Tx;
	struct SignalSemaphore db_TxSem;
	struct zznet_txmap db_TxMap;

	struct DevUnit db_Units[MAX_UNITS]; /* unused in construct */
};

#ifndef DEVBASETYPE
#define DEVBASETYPE struct devbase
#endif
#ifndef DEVBASEP
#define DEVBASEP DEVBASETYPE *db
#endif

/* PROTOS */

ASM LONG LibNull( void );

ASM SAVEDS struct Device *DevInit(ASMR(d0) DEVBASEP                  ASMREG(d0), 
                                  ASMR(a0) BPTR seglist              ASMREG(a0), 
				  ASMR(a6) struct Library *_SysBase  ASMREG(a6) );

ASM SAVEDS LONG DevOpen( ASMR(a1) struct IOSana2Req *ios2            ASMREG(a1), 
                         ASMR(d0) ULONG unit                         ASMREG(d0), 
                         ASMR(d1) ULONG flags                        ASMREG(d1),
                         ASMR(a6) DEVBASEP                           ASMREG(a6) );

ASM SAVEDS BPTR DevClose(   ASMR(a1) struct IORequest *ios2         ASMREG(a1),
                            ASMR(a6) DEVBASEP                        ASMREG(a6) );

ASM SAVEDS BPTR DevExpunge( ASMR(a6) DEVBASEP                        ASMREG(a6) );

ASM SAVEDS VOID DevBeginIO( ASMR(a1) struct IOSana2Req *ios2         ASMREG(a1),
                            ASMR(a6) DEVBASEP                        ASMREG(a6) );

ASM SAVEDS LONG DevAbortIO( ASMR(a1) struct IORequest *ios2         ASMREG(a1),
                            ASMR(a6) DEVBASEP                        ASMREG(a6) );

void DevTermIO( DEVBASETYPE*, struct IORequest * );

/* private functions */
#ifdef DEVICE_MAIN

//static void dbNewList( struct List * );
//static LONG dbIsInList( struct List *, struct Node * );

#endif /* DEVICE_MAIN */

#define HW_ETH_HDR_SIZE          14       /* ethernet header: dst, src, type */
#define HW_ETH_MTU               1500
#define HW_ETH_VLAN_TAG          4        /* 802.1Q tag adds 4 bytes */
/* Untagged Ethernet frame without FCS, used as the non-RAW size ceiling
 * because the driver advertises MTU = 1500 to SANA-II clients. */
#define HW_ETH_MAX_STD           (HW_ETH_HDR_SIZE + HW_ETH_MTU)              /* 1514 */
/* VLAN-tagged Ethernet frame without FCS, used as the RAW / wire-level
 * size ceiling. Frames up to 802.1Q size are legitimate on tagged links
 * and must be accepted by RAW consumers (packet capture, bridging). */
#define HW_ETH_MAX_RAW           (HW_ETH_MAX_STD + HW_ETH_VLAN_TAG)          /* 1518 */

/* Most openers that can each get a copy of one received frame. */
#define ZZNET_MAX_FRAME_READERS   8

typedef BOOL (*BMFunc)(void* a __asm("a0"), void* b __asm("a1"), long c __asm("d0"));

typedef void* (*BMDirectFunc)(void* cookie __asm("a0"));
typedef void (*BMRxSumFunc)(void* cookie __asm("a0"), ULONG sum __asm("d0"), ULONG len __asm("d1"));

typedef struct BufferManagement
{
  struct MinNode   bm_Node;
  BMFunc           bm_CopyFromBuffer;
  BMFunc           bm_CopyToBuffer;
  BMDirectFunc     bm_DirectBuffer;   /* S2_DMACopyToBuff32, optional */
  BMRxSumFunc      bm_RxSum;          /* S2_PN_RxSum, optional */
} BufferManagement;

struct HWFrame {
   USHORT   hwf_Size;
   /* use layout of ethernet header here */
   UBYTE    hwf_DstAddr[HW_ADDRFIELDSIZE];
   UBYTE    hwf_SrcAddr[HW_ADDRFIELDSIZE];
   USHORT   hwf_Type;
   /*UBYTE    hwf_Data[MTU];*/
};

struct InitTable
{
  ULONG LibBaseSize;
  APTR  FunctionTable;
  APTR  DataTable;
  APTR  InitLibTable;
};

#endif /* _INC_DEVICE_H */
