// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "nwvk.h"

namespace nwvk {

bool Lost(const Device& device) noexcept;
inline VkResult Status(const Device& device) noexcept { return Lost(device) ? VK_ERROR_DEVICE_LOST : VK_SUCCESS; }

void ReportFailedBuffer(Device& device, uint64_t submission, id<MTLCommandBuffer> buffer);

void WaitForForeground();

void ForgetFailures(const Device* device);

}
