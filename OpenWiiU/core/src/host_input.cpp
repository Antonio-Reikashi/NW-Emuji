// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/libs/vpad/vpad.h"
#include "host.h"

namespace nwhost
{
	Input g_input;
}

namespace
{
	constexpr uint32 kStickLUp = 0x10000000, kStickLDown = 0x08000000, kStickLLeft = 0x40000000, kStickLRight = 0x20000000;
	constexpr uint32 kStickRUp = 0x01000000, kStickRDown = 0x00800000, kStickRLeft = 0x04000000, kStickRRight = 0x02000000;
	constexpr float kPress = 0.5f, kHold = 0.25f;

	uint32 Directions(float x, float y, uint32 last, uint32 up, uint32 down, uint32 left, uint32 right)
	{
		uint32 r = 0;
		if (x <= -kPress || ((last & left) && x <= -kHold))
			r |= left;
		else if (x >= kPress || ((last & right) && x >= kHold))
			r |= right;
		if (y <= -kPress || ((last & down) && y <= -kHold))
			r |= down;
		else if (y >= kPress || ((last & up) && y >= kHold))
			r |= up;
		return r;
	}
}

void NWHost_VpadRead(VPADStatus_t* status)
{
	static uint32 s_lastHold = 0;
	static glm::ivec2 s_lastTouch{2048, 2048};
	auto& in = nwhost::g_input;
	float lx = in.lx.load(std::memory_order_relaxed), ly = in.ly.load(std::memory_order_relaxed);
	float rx = in.rx.load(std::memory_order_relaxed), ry = in.ry.load(std::memory_order_relaxed);
	uint32 hold = in.buttons.load(std::memory_order_relaxed) & 0x0007FFFF;
	hold |= Directions(lx, ly, s_lastHold, kStickLUp, kStickLDown, kStickLLeft, kStickLRight);
	hold |= Directions(rx, ry, s_lastHold, kStickRUp, kStickRDown, kStickRLeft, kStickRRight);
	status->hold = hold;
	status->trig = hold & ~s_lastHold;
	status->release = s_lastHold & ~hold;
	s_lastHold = hold;
	status->leftStick.x = lx;
	status->leftStick.y = ly;
	status->rightStick.x = rx;
	status->rightStick.y = ry;

	status->tpData.touch = kTpTouchOff;
	status->tpData.validity = kTpInvalid;
	status->tpData.x = (uint16)s_lastTouch.x;
	status->tpData.y = (uint16)s_lastTouch.y;
	if (in.touch.load(std::memory_order_relaxed))
	{
		float tx = std::clamp(in.tx.load(std::memory_order_relaxed), 0.0f, 1.0f);
		float ty = std::clamp(in.ty.load(std::memory_order_relaxed), 0.0f, 1.0f);
		s_lastTouch = {(int)(tx * 3883.0f + 92.0f), (int)(4095.0f - ty * 3694.0f - 254.0f)};
		status->tpData.touch = kTpTouchOn;
		status->tpData.validity = kTpValid;
		status->tpData.x = (uint16)s_lastTouch.x;
		status->tpData.y = (uint16)s_lastTouch.y;
	}
	status->tpProcessed1 = status->tpData;
	status->tpProcessed2 = status->tpData;

	status->acc.x = in.acc[0].load(std::memory_order_relaxed);
	status->acc.y = in.acc[1].load(std::memory_order_relaxed);
	status->acc.z = in.acc[2].load(std::memory_order_relaxed);
	status->accMagnitude = 1.0f;
	status->accXY = {1.0f, 0.0f};
	status->gyroChange.x = in.gyro[0].load(std::memory_order_relaxed);
	status->gyroChange.y = in.gyro[1].load(std::memory_order_relaxed);
	status->gyroChange.z = in.gyro[2].load(std::memory_order_relaxed);
	status->dir.x = {1, 0, 0};
	status->dir.y = {0, 1, 0};
	status->dir.z = {0, 0, 1};
}
