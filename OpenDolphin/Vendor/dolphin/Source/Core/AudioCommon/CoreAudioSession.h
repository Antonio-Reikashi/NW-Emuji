// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>

namespace CoreAudioSession
{
enum class Event
{
  Resume,
  Reset,
};

void* Observe(std::function<void(Event)> handler);
void Unobserve(void* token);
}
