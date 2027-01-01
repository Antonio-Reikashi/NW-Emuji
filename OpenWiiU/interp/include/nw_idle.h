#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <sys/event.h>
#include <unistd.h>

extern bool g_nwIdleSleep;
extern bool g_nwHleChain;
extern bool g_nwFastTime;
extern bool g_nwHleInline;
extern bool g_nwPollSleep;
extern bool g_nwPreciseWait;
extern bool g_nwAudioCatchUp;
extern uint32_t g_nwAudioFloorMs;

class NWIdleWaker
{
public:
	uint32_t Sequence() const { return m_seq.load(std::memory_order_seq_cst); }

	void Notify()
	{
		m_seq.fetch_add(1, std::memory_order_seq_cst);
		if (m_waiters.load(std::memory_order_seq_cst) != 0)
		{
			std::lock_guard l(m_mutex);
			m_cond.notify_all();
		}
		if (m_preciseWaiters.load(std::memory_order_seq_cst) != 0)
		{
			struct kevent ev;
			EV_SET(&ev, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0, nullptr);
			kevent(m_kq, &ev, 1, nullptr, 0, nullptr);
		}
	}

	void WaitForPrecise(uint32_t seen, std::chrono::nanoseconds d)
	{
		std::call_once(m_kqOnce, [this] {
			m_kq = kqueue();
			struct kevent ev;
			EV_SET(&ev, 1, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, nullptr);
			kevent(m_kq, &ev, 1, nullptr, 0, nullptr);
		});
		m_preciseWaiters.fetch_add(1, std::memory_order_seq_cst);
		if (m_seq.load(std::memory_order_seq_cst) == seen)
		{
			struct kevent ev[2], out;
			EV_SET(&ev[0], 2, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_NSECONDS | NOTE_CRITICAL, d.count(), nullptr);
			kevent(m_kq, ev, 1, &out, 1, nullptr);
			if (out.filter == EVFILT_USER)
			{
				EV_SET(&ev[1], 2, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
				kevent(m_kq, &ev[1], 1, nullptr, 0, nullptr);
			}
		}
		m_preciseWaiters.fetch_sub(1, std::memory_order_seq_cst);
	}

	void WaitFor(uint32_t seen, std::chrono::nanoseconds d)
	{
		m_waiters.fetch_add(1, std::memory_order_seq_cst);
		{
			std::unique_lock l(m_mutex);
			m_cond.wait_for(l, d, [&] { return m_seq.load(std::memory_order_seq_cst) != seen; });
		}
		m_waiters.fetch_sub(1, std::memory_order_seq_cst);
	}

private:
	std::atomic<uint32_t> m_seq{0};
	std::atomic<int> m_waiters{0};
	std::mutex m_mutex;
	std::condition_variable m_cond;
	std::atomic<int> m_preciseWaiters{0};
	std::once_flag m_kqOnce;
	int m_kq = -1;
};

extern std::atomic<uint32_t> g_nwSpeed;

extern NWIdleWaker g_nwGpuWork;
extern NWIdleWaker g_nwCpuWork;
