/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef ZZ9000_BEAM_SLEEP_H
#define ZZ9000_BEAM_SLEEP_H

#include <proto/exec.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include "boardinfo.h"

static inline void zz_beam_sleep(const struct BoardInfo *b,
	const struct timerequest *timer, ULONG us)
{
	struct ExecBase *SysBase = b->ExecBase;
	struct Task *task = SysBase->ThisTask;
	struct MsgPort port = {0};
	struct timerequest request = {0};
	LONG bit;

	/* Wait would break a Forbid or Disable. Interrupts run on the
	 * supervisor stack, outside the interrupted task's stack bounds. */
	if (SysBase->TDNestCnt >= 0 || SysBase->IDNestCnt >= 0 || !task ||
	    (ULONG)&port < (ULONG)task->tc_SPLower || (ULONG)&port >= (ULONG)task->tc_SPUpper ||
	    (b->BoardLock.ss_Owner && b->BoardLock.ss_Owner != task))
		return;

	bit = AllocSignal(-1);
	if (bit < 0)
		return;

	/* Each caller owns its signal, reply queue and request until DoIO
	 * returns. Share only the open device and unit, never a pending IO. */
	port.mp_Node.ln_Type = NT_MSGPORT;
	port.mp_Flags = PA_SIGNAL;
	port.mp_SigBit = bit;
	port.mp_SigTask = task;
	port.mp_MsgList.lh_Head = (struct Node *)&port.mp_MsgList.lh_Tail;
	port.mp_MsgList.lh_TailPred = (struct Node *)&port.mp_MsgList.lh_Head;
	request.tr_node.io_Message.mn_ReplyPort = &port;
	request.tr_node.io_Message.mn_Length = sizeof(request);
	request.tr_node.io_Device = timer->tr_node.io_Device;
	request.tr_node.io_Unit = timer->tr_node.io_Unit;
	request.tr_node.io_Command = TR_ADDREQUEST;
	request.tr_time.tv_micro = us;
	DoIO((struct IORequest *)&request);
	FreeSignal(bit);
}

#endif
