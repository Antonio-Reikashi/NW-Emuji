#pragma once
#include "Cafe/OS/libs/coreinit/coreinit_Thread.h"

namespace coreinit
{
	class OSHostAlarm;
	OSHostAlarm* OSHostAlarmCreate(uint64 nextFire, uint64 period, void(*callbackFunc)(uint64 currentTick, void* context), void* context);
	void OSHostAlarmDestroy(OSHostAlarm* hostAlarm);
#ifdef NW_WIIU_HOST
	struct OSAlarmStateRecord
	{
		uint32 alarm;
		uint32 pad;
		uint64 nextFire;
		uint64 period;
	};
	std::vector<OSAlarmStateRecord> OSAlarmStates_Save();
	bool OSAlarmStates_WaitDeadline(OSThread_t* thread, uint64& nextFire);
	void OSAlarmStates_DropThreadTimeout(OSThread_t* thread);
	void OSAlarmStates_Restore(const std::vector<OSAlarmStateRecord>& alarms);
#endif

	struct OSAlarm_t;

	struct OSAlarmQueue
	{
		/* +0x00 */ uint32be magic;
		/* +0x04 */ MEMPTR<const char> name;
		/* +0x08 */ uint32be ukn08;
		/* +0x0C */ OSThreadQueue threadQueue;
		/* +0x1C */ MEMPTR<OSAlarm_t> head;
		/* +0x20 */ MEMPTR<OSAlarm_t> tail;
	};

	static_assert(sizeof(OSAlarmQueue) == 0x24);

	struct OSAlarm_t
	{
		/* +0x00 */ betype<uint32>  magic;
		/* +0x04 */ MEMPTR<const char> name;
		/* +0x08 */ uint32	        ukn08;
		/* +0x0C */ MPTR			handler;
		/* +0x10 */ uint32be        group;
		/* +0x14 */ uint32			padding14;
		/* +0x18 */ uint64	        nextTime; // next fire time
		/* +0x20 */ MEMPTR<OSAlarm_t> prev;
		/* +0x24 */ MEMPTR<OSAlarm_t> next;
		/* +0x28 */ uint64          period; // period (zero for non-periodic timer)
		/* +0x30 */ uint64          startTime; // period start
		/* +0x38 */ uint32be        userData;
		/* +0x3C */ uint32		    ukn3C;
		/* +0x40 */ OSThreadQueue   uknThreadQueue;
		/* +0x50 */ MEMPTR<OSAlarmQueue> alarmQueue;
		/* +0x54 */ MEMPTR<void>    context;

		void setMagic()
		{
			magic = (uint32)'aLrM';
		}

		bool checkMagic()
		{
			return magic == (uint32)'aLrM';
		}
	};

	static_assert(sizeof(OSAlarm_t) == 0x58);

	void OSCreateAlarm(OSAlarm_t* alarm);
	bool OSCancelAlarm(OSAlarm_t* alarm);
	bool OSSetAlarm(OSAlarm_t* alarm, uint64 time, MPTR handlerFunc);
	void OSSetAlarmUserData(OSAlarm_t* alarm, uint32 userData);
	bool OSSetPeriodicAlarm(OSAlarm_t* OSAlarm, uint64 startTick, uint64 periodTick, MPTR OSAlarmHandler);

	void OSAlarm_Shutdown();

	void alarm_update();

	void MapAlarmExports();
	void InitializeAlarm();
}