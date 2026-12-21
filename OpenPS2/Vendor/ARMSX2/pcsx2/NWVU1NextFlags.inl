// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

[[gnu::always_inline]] inline u32 CauseOf(u32 mac)
{
	return ((mac & 0xFu) ? 1u : 0u) | ((mac & 0xF0u) ? 2u : 0u) | ((mac & 0xF00u) ? 4u : 0u) | ((mac & 0xF000u) ? 8u : 0u);
}

[[gnu::always_inline]] inline uint32x4_t MacWord(u32 mac) { return uint32x4_t{MacTag, mac, CauseOf(mac), 0}; }

[[gnu::always_inline]] inline u32 MacOf(const Vec& slot)
{
	const uint32x4_t v = vld1q_u32(slot.w);
	if (__builtin_expect(slot.w[0] == MacTag, 0))
		return slot.w[1];
	alignas(16) static constexpr u32 weights[4] = {0x88u, 0x44u, 0x22u, 0x11u};
	const uint32x4_t zero = vceqzq_f32(vreinterpretq_f32_u32(v)), sign = vcltzq_s32(vreinterpretq_s32_u32(v));
	return vaddvq_u32(vandq_u32(vsliq_n_u32(zero, sign, 4), vld1q_u32(weights)));
}
[[gnu::always_inline]] inline u32 CauseOf(const Vec& slot)
{
	return __builtin_expect(slot.w[0] == MacTag, 0) ? slot.w[2] : CauseOf(MacOf(slot));
}

[[gnu::noinline, gnu::cold]] static void RaiseSticky(Ctx* cx, u64 cycle, u32 bits)
{
	cx->uoLive |= bits;
	cx->event[cx->events++] = {cycle + 4, bits};
}
[[gnu::noinline, gnu::cold]] static void SettleSticky(Ctx* cx, u64 now)
{
	while (cx->events && cx->event[0].visible <= now)
	{
		cx->uoPub |= cx->event[0].bits;
		cx->event[0] = cx->event[1];
		--cx->events;
	}
}

[[gnu::always_inline]] inline u32 StatusOf(Ctx* cx, const Vec& slot, u64 now)
{
	if (__builtin_expect(cx->events, 0))
		SettleSticky(cx, now);
	return CauseOf(slot) | 0xC0u | cx->uoPub | cx->diPub;
}
