// Copyright 2017 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/AsyncShaderCompiler.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

#include "Common/Assert.h"
#include "Common/Logging/Log.h"
#include "Common/NWThreadQoS.h"
#include "Common/Thread.h"

#include "Core/Core.h"
#include "Core/System.h"

std::atomic<int> g_nw_prepare_active{0};
std::atomic<unsigned> g_nw_prepare_done{0}, g_nw_prepare_total{0};
std::atomic<bool> g_nw_prepare_skip{false};
std::atomic<long long> g_nw_prepare_deadline_ms{0};

bool NWPrepareShouldStop()
{
  if (!g_nw_prepare_active.load(std::memory_order_acquire))
    return false;
  if (g_nw_prepare_skip.load(std::memory_order_relaxed))
    return true;
  const long long deadline = g_nw_prepare_deadline_ms.load(std::memory_order_relaxed);
  const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
  return deadline > 0 && now >= deadline;
}

namespace VideoCommon
{
AsyncShaderCompiler::AsyncShaderCompiler()
{
}

AsyncShaderCompiler::~AsyncShaderCompiler()
{
  // Pending work can be left at shutdown.
  // The work item classes are expected to clean up after themselves.
  ASSERT(!HasWorkerThreads());
}

void AsyncShaderCompiler::QueueWorkItem(WorkItemPtr item, u32 priority)
{
  // If no worker threads are available, compile synchronously.
  if (!HasWorkerThreads())
  {
    item->Compile();
    m_completed_work.push_back(std::move(item));
  }
  else
  {
    std::lock_guard guard(m_pending_work_lock);
    m_pending_work.emplace(priority, std::move(item));
    m_worker_thread_wake.notify_one();
  }
}

void AsyncShaderCompiler::RetrieveWorkItems()
{
  std::deque<WorkItemPtr> completed_work;
  {
    std::lock_guard guard(m_completed_work_lock);
    m_completed_work.swap(completed_work);
  }

  while (!completed_work.empty())
  {
    completed_work.front()->Retrieve();
    completed_work.pop_front();
  }
}

bool AsyncShaderCompiler::HasPendingWork()
{
  std::lock_guard guard(m_pending_work_lock);
  return !m_pending_work.empty() || m_busy_workers.load() != 0;
}

bool AsyncShaderCompiler::HasCompletedWork()
{
  std::lock_guard guard(m_completed_work_lock);
  return !m_completed_work.empty();
}

void AsyncShaderCompiler::ClearAllWork()
{
  {
    std::lock_guard guard(m_pending_work_lock);
    m_pending_work.clear();
  }

  {
    std::lock_guard guard(m_completed_work_lock);
    m_completed_work.clear();
  }
}

bool AsyncShaderCompiler::WaitUntilCompletion(
    const std::function<void(size_t, size_t)>& progress_callback)
{
  if (!HasPendingWork())
    return true;

  size_t total_items;
  {
    // Safe to hold both locks here, since nowhere else does.
    std::lock_guard pending_guard(m_pending_work_lock);
    std::lock_guard completed_guard(m_completed_work_lock);
    total_items = m_completed_work.size() + m_pending_work.size() + m_busy_workers.load() + 1;
  }
  const auto nw_publish = [&] {
    size_t remaining;
    {
      std::lock_guard pending_guard(m_pending_work_lock);
      remaining = m_pending_work.size() + m_busy_workers.load();
    }
    g_nw_prepare_total.store(static_cast<unsigned>(total_items), std::memory_order_relaxed);
    g_nw_prepare_done.store(static_cast<unsigned>(total_items - std::min(remaining + 1, total_items)),
                            std::memory_order_relaxed);
  };
  nw_publish();

  // Wait a second before opening a progress dialog.
  // This way, if the operation completes quickly, we don't annoy the user.
  constexpr u32 CHECK_INTERVAL_MS = 1000 / 30;
  constexpr auto CHECK_INTERVAL = std::chrono::milliseconds(CHECK_INTERVAL_MS);
  for (u32 i = 0; i < (1000 / CHECK_INTERVAL_MS); i++)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(CHECK_INTERVAL));
    if (!HasPendingWork())
      return true;
    nw_publish();
    if (NWPrepareShouldStop())
      return true;
  }

  // Update progress while the compiles complete.
  while (Core::GetState(Core::System::GetInstance()) != Core::State::Stopping)
  {
    size_t remaining_items;
    {
      std::lock_guard pending_guard(m_pending_work_lock);
      if (m_pending_work.empty() && !m_busy_workers.load())
        return true;
      remaining_items = m_pending_work.size();
    }

    progress_callback(total_items - remaining_items, total_items);
    nw_publish();
    if (NWPrepareShouldStop())
      return true;
    std::this_thread::sleep_for(CHECK_INTERVAL);
  }
  return false;
}

void AsyncShaderCompiler::WaitForCompletedWork(std::chrono::milliseconds timeout)
{
  std::unique_lock guard(m_completed_work_lock);
  m_completed_work_wake.wait_for(guard, timeout, [this] { return !m_completed_work.empty(); });
}

size_t AsyncShaderCompiler::GetOutstandingWorkCount()
{
  size_t count;
  {
    std::lock_guard pending_guard(m_pending_work_lock);
    count = m_pending_work.size() + m_busy_workers.load();
  }
  std::lock_guard completed_guard(m_completed_work_lock);
  return count + m_completed_work.size();
}

bool AsyncShaderCompiler::StartWorkerThreads(u32 num_worker_threads)
{
  if (num_worker_threads == 0)
    return true;

  for (u32 i = 0; i < num_worker_threads; i++)
  {
    void* thread_param = nullptr;
    if (!WorkerThreadInitMainThread(&thread_param))
    {
      WARN_LOG_FMT(VIDEO, "Failed to initialize shader compiler worker thread.");
      break;
    }

    m_worker_thread_start_result.store(false);

    std::thread thr(&AsyncShaderCompiler::WorkerThreadEntryPoint, this, thread_param,
                    static_cast<u32>(m_worker_threads.size()));
    m_init_event.Wait();

    if (!m_worker_thread_start_result.load())
    {
      WARN_LOG_FMT(VIDEO, "Failed to start shader compiler worker thread.");
      thr.join();
      break;
    }

    m_worker_threads.push_back(std::move(thr));
  }

  return HasWorkerThreads();
}

bool AsyncShaderCompiler::ResizeWorkerThreads(u32 num_worker_threads)
{
  if (m_worker_threads.size() == num_worker_threads && m_busy_worker_limit.load() == UINT32_MAX &&
      m_idle_worker_limit.load() == UINT32_MAX)
  {
    return true;
  }

  StopWorkerThreads();
  return StartWorkerThreads(num_worker_threads);
}

bool AsyncShaderCompiler::HasWorkerThreads() const
{
  return !m_worker_threads.empty();
}

void AsyncShaderCompiler::StopWorkerThreads()
{
  if (!HasWorkerThreads())
    return;

  // Signal worker threads to stop, and wake all of them.
  {
    std::lock_guard guard(m_pending_work_lock);
    m_exit_flag.Set();
    m_worker_thread_wake.notify_all();
  }

  // Wait for worker threads to exit.
  for (std::thread& thr : m_worker_threads)
    thr.join();
  m_worker_threads.clear();
  m_exit_flag.Clear();
  m_busy_worker_limit.store(UINT32_MAX);
  m_idle_worker_limit.store(UINT32_MAX);
}

void AsyncShaderCompiler::ReduceWorkerThreads(u32 busy_limit, u32 idle_limit)
{
  std::lock_guard guard(m_pending_work_lock);
  m_busy_worker_limit.store(busy_limit);
  m_idle_worker_limit.store(idle_limit);
  m_worker_thread_wake.notify_all();
}

bool AsyncShaderCompiler::WorkerThreadInitMainThread(void** param)
{
  return true;
}

bool AsyncShaderCompiler::WorkerThreadInitWorkerThread(void* param)
{
  return true;
}

void AsyncShaderCompiler::WorkerThreadExit(void* param)
{
}

void AsyncShaderCompiler::WorkerThreadEntryPoint(void* param, u32 index)
{
  Common::SetCurrentThreadName("AsyncShaderCompiler Worker");
  NWThreadQoS::Apply(NWThreadQoS::Role::Support);

  // Initialize worker thread with backend-specific method.
  if (!WorkerThreadInitWorkerThread(param))
  {
    WARN_LOG_FMT(VIDEO, "Failed to initialize shader compiler worker.");
    m_worker_thread_start_result.store(false);
    m_init_event.Set();
    return;
  }

  m_worker_thread_start_result.store(true);
  m_init_event.Set();

  WorkerThreadRun(index);

  WorkerThreadExit(param);
}

void AsyncShaderCompiler::WorkerThreadRun(u32 index)
{
  std::unique_lock pending_lock(m_pending_work_lock);
  while (!m_exit_flag.IsSet())
  {
    m_worker_thread_wake.wait(pending_lock);

    while (!m_pending_work.empty() && !m_exit_flag.IsSet())
    {
      if (index >= m_busy_worker_limit.load())
        return;

      m_busy_workers++;
      auto iter = m_pending_work.begin();
      WorkItemPtr item(std::move(iter->second));
      m_pending_work.erase(iter);
      pending_lock.unlock();

      if (item->Compile())
      {
        {
          std::lock_guard completed_guard(m_completed_work_lock);
          m_completed_work.push_back(std::move(item));
        }
        m_completed_work_wake.notify_all();
      }

      pending_lock.lock();
      m_busy_workers--;
    }

    if (index >= m_idle_worker_limit.load())
      return;
  }
}

}  // namespace VideoCommon
