// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "common/Console.h"
#if defined(NW_DIAG_PERIODIC_TOGGLE) && NW_DIAG_PERIODIC_TOGGLE && defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <atomic>
namespace NWDiagPeriodic
{
inline std::atomic<bool> enabled{true};
inline void Refresh()
{
	Boolean valid = false;
	const Boolean on = CFPreferencesGetAppBooleanValue(CFSTR("nw.diagnostics.enabled"), kCFPreferencesCurrentApplication, &valid);
	enabled.store(!valid || on, std::memory_order_relaxed);
}
inline bool Enabled() { return enabled.load(std::memory_order_relaxed); }
}
#else
namespace NWDiagPeriodic
{
inline void Refresh() {}
inline constexpr bool Enabled() { return true; }
}
#endif
#if defined(NW_DIAG_ASYNC_LOG) && NW_DIAG_ASYNC_LOG
#include "common/Threading.h"
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#if defined(__APPLE__)
#include <pthread.h>
#include <sys/qos.h>
#endif

namespace NWDiagLog
{
inline constexpr unsigned Slots = 256;
inline constexpr unsigned Bytes = 2048;

struct Cell
{
	std::atomic<size_t> seq;
	char text[Bytes];
};

struct Queue
{
	Cell cells[Slots];
	alignas(64) std::atomic<size_t> head{0};
	alignas(64) size_t tail = 0;
	std::atomic<unsigned long long> dropped{0};
	unsigned long long reportedDropped = 0;
	std::mutex drain;
	Threading::KernelSemaphore wake;
	std::once_flag started;
	Queue()
	{
		for (unsigned i = 0; i < Slots; i++)
			cells[i].seq.store(i, std::memory_order_relaxed);
	}
};

inline Queue& Instance()
{
	static Queue& q = *new Queue;
	return q;
}

inline void Flush()
{
	Queue& q = Instance();
	std::lock_guard<std::mutex> lock(q.drain);
	for (;;)
	{
		Cell& c = q.cells[q.tail % Slots];
		if (c.seq.load(std::memory_order_acquire) != q.tail + 1)
			break;
		Console.WriteLn("%s", c.text);
		c.seq.store(q.tail + Slots, std::memory_order_release);
		q.tail++;
	}
	const unsigned long long dropped = q.dropped.load(std::memory_order_relaxed);
	if (dropped != q.reportedDropped)
	{
		Console.WriteLn("@@NW_DIAG_DROPPED@@ lines=%llu", dropped);
		q.reportedDropped = dropped;
	}
}

inline void Start(Queue& q)
{
	std::call_once(q.started, [&q]() {
		std::thread([&q]() {
			Threading::SetNameOfCurrentThread("NW diag log");
#if defined(__APPLE__)
			pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
			for (;;)
			{
				q.wake.Wait();
				Flush();
			}
		}).detach();
		std::atexit(Flush);
	});
}

inline void WriteLn(const char* format, ...)
{
	Queue& q = Instance();
	Start(q);
	size_t pos = q.head.load(std::memory_order_relaxed);
	Cell* cell;
	for (;;)
	{
		cell = &q.cells[pos % Slots];
		const size_t seq = cell->seq.load(std::memory_order_acquire);
		const intptr_t diff = static_cast<intptr_t>(seq) - static_cast<intptr_t>(pos);
		if (diff == 0)
		{
			if (q.head.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed))
				break;
		}
		else if (diff < 0)
		{
			q.dropped.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		else
			pos = q.head.load(std::memory_order_relaxed);
	}
	va_list ap;
	va_start(ap, format);
	std::vsnprintf(cell->text, Bytes, format, ap);
	va_end(ap);
	cell->seq.store(pos + 1, std::memory_order_release);
	q.wake.Post();
}
}
#define NW_DIAG_LINE(...) NWDiagLog::WriteLn(__VA_ARGS__)
#define NW_DIAG_FLUSH() NWDiagLog::Flush()
#else
#define NW_DIAG_LINE(...) Console.WriteLn(__VA_ARGS__)
#define NW_DIAG_FLUSH() ((void)0)
#endif
