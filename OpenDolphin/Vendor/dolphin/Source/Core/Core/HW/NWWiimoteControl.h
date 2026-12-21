// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace NWWiimote
{
void SetConnected(int player, bool connected);
void ApplyExtension(int player, int extension);
void Wake(int player, bool force = false);
bool IsLinked(int player);
void ApplyPointerCalibration(bool widescreen);
void ReapplyAfterConfigLoad();
bool ShouldReconnectAfterGameDisconnect(int player);
int SelectedExtension(int player);
int WakeRequests();
}
