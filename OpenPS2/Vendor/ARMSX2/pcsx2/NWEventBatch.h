// SPDX-License-Identifier: GPL-3.0+
#pragma once
#include "R3000A.h"
#include "IopCounters.h"
#include "IopHw.h"

static __fi void nwIopEventTestAtBoundary()
{
#if defined(NW_NOJIT_EE_EVENT_BATCH) && NW_NOJIT_EE_EVENT_BATCH
	if (!psxRegs.interrupt &&
		static_cast<int>(psxRegs.cycle - psxNextStartCounter) < psxNextDeltaCounter &&
		!(psxHu32(HW_ICTRL) && (psxHu32(HW_ISTAT) & psxHu32(HW_IMASK)) &&
		  (psxRegs.CP0.n.Status & 0xFE01) >= 0x401))
	{
		psxRegs.iopNextEventCycle = psxRegs.cycle + 384;
		if (psxNextDeltaCounter < static_cast<s32>(psxRegs.iopNextEventCycle - psxNextStartCounter))
			psxRegs.iopNextEventCycle = psxNextStartCounter + psxNextDeltaCounter;
		return;
	}
#endif
	iopEventTest();
}
