// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include <metal_stdlib>
using namespace metal;

struct FGSearchUniform
{
	int level;
	int range;
	int patch;
	int neighbors;
	float lambda;
	float zero_bias;
	int block;
	int direction;
};

struct FGSynthUniform
{
	float phase;
	float static_epsilon;
	float reject;
	float keep_zero;
	float cut_cost;
	float cut_fraction;
	uint block_cols;
	uint block_rows;
	uint block;
	uint pad;
	float consistency_px;
	float consistency_rel;
	float skip_fraction;
	float glyph_edge;
	uint mask_cols;
	uint mask_rows;
	uint mask_tile;
	uint mask_used;
};

struct FGState
{
	float gain;
	uint cut;
	int2 global;
	uint global_ok;
	float change;
	uint unconfirmed;
	uint pad2;
};

struct FGGlobalUniform
{
	int quant;
	int radius;
	int around;
	float min_share;
};

static inline half fg_luma(float4 c)
{
	return half(dot(c.rgb, float3(0.299f, 0.587f, 0.114f)));
}

kernel void fg_luma_full(texture2d<float, access::read> src [[texture(0)]],
	texture2d<half, access::write> dst [[texture(1)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= dst.get_width() || gid.y >= dst.get_height())
		return;
	dst.write(half4(fg_luma(src.read(gid))), gid);
}

kernel void fg_luma_down(texture2d<half, access::read> src [[texture(0)]],
	texture2d<half, access::write> dst [[texture(1)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= dst.get_width() || gid.y >= dst.get_height())
		return;
	const uint2 m = uint2(src.get_width() - 1, src.get_height() - 1);
	const uint2 s = gid * 2;
	const half v = src.read(min(s, m)).r + src.read(min(s + uint2(1, 0), m)).r +
		src.read(min(s + uint2(0, 1), m)).r + src.read(min(s + uint2(1, 1), m)).r;
	dst.write(half4(v * 0.25h), gid);
}

kernel void fg_gain(texture2d<half, access::read> prev [[texture(0)]],
	texture2d<half, access::read> curr [[texture(1)]],
	device FGState* state [[buffer(0)]],
	uint tid [[thread_index_in_threadgroup]],
	uint threads [[threads_per_threadgroup]])
{
	threadgroup float2 sums[256];
	const uint w = prev.get_width();
	const uint n = w * prev.get_height();
	float2 s = 0.0f;
	for (uint i = tid; i < n; i += threads)
	{
		const uint2 p = uint2(i % w, i / w);
		s += float2(prev.read(p).r, curr.read(p).r);
	}
	sums[tid] = s;
	threadgroup_barrier(mem_flags::mem_threadgroup);
	for (uint stride = threads / 2; stride > 0; stride /= 2)
	{
		if (tid < stride)
			sums[tid] += sums[tid + stride];
		threadgroup_barrier(mem_flags::mem_threadgroup);
	}
	if (tid == 0)
	{
		const float2 m = sums[0] / float(n);
		state->gain = m.x > 0.02f ? clamp(m.y / m.x, 0.25f, 4.0f) : 1.0f;
		state->cut = 0u;
	}
}

static inline half fg_tap(texture2d<half, access::read> t, int2 p, int2 hi)
{
	return t.read(uint2(clamp(p, int2(0), hi))).r;
}

static float fg_window_cost(texture2d<half, access::read> a, texture2d<half, access::read> b,
	int2 origin, int2 ha, int2 hb, int size, half gain)
{
	const int2 hi = int2(a.get_width() - 1, a.get_height() - 1);
	const int step = size >= 8 ? 2 : 1;
	half s = 0.0h;
	int count = 0;
	for (int y = 0; y < size; y++)
	{
		half row = 0.0h;
		for (int x = (step == 2 ? (y & 1) : 0); x < size; x += step)
		{
			const int2 q = origin + int2(x, y);
			row += abs(fg_tap(a, q - ha, hi) * gain - fg_tap(b, q + hb, hi));
			count++;
		}
		s += row;
	}
	return float(s) / float(count);
}

static inline float2 fg_field(texture2d<float, access::read> f, int2 c)
{
	const int2 hi = int2(f.get_width() - 1, f.get_height() - 1);
	return f.read(uint2(clamp(c, int2(0), hi))).xy;
}

static inline int fg_add_unique(thread int2* seen, int n, int2 h)
{
	for (int j = 0; j < n; j++)
		if (all(seen[j] == h))
			return n;
	seen[n] = h;
	return n + 1;
}

static inline float fg_simd_min(float v)
{
	for (ushort m = 16; m > 0; m >>= 1)
		v = min(v, simd_shuffle_xor(v, m));
	return v;
}

static inline ushort fg_simd_min(ushort v)
{
	for (ushort m = 16; m > 0; m >>= 1)
		v = min(v, simd_shuffle_xor(v, m));
	return v;
}

static inline int2 fg_simd_pick(thread float& cost, int2 h, ushort lane)
{
	const float m = fg_simd_min(cost);
	const ushort winner = fg_simd_min(cost == m ? lane : ushort(0xffff));
	cost = m;
	return int2(simd_shuffle(h.x, winner), simd_shuffle(h.y, winner));
}

kernel void fg_search(texture2d<half, access::read> prev [[texture(0)]],
	texture2d<half, access::read> curr [[texture(1)]],
	texture2d<float, access::read> field_in [[texture(2)]],
	texture2d<float, access::write> field_out [[texture(3)]],
	constant FGSearchUniform& u [[buffer(0)]],
	device const FGState* state [[buffer(1)]],
	uint2 cell [[threadgroup_position_in_grid]],
	ushort lane [[thread_index_in_simdgroup]])
{
	if (cell.x >= field_out.get_width() || cell.y >= field_out.get_height())
		return;

	const half gain = half(state->gain);
	const float scale = float(1 << u.level);
	const float2 centre = (float2(cell) * float(u.block) + float(u.block) * 0.5f) / scale;
	const int2 origin = int2(floor(centre - float(u.patch) * 0.5f));
	const int2 c = int2(cell);

	int2 seen[6];
	int n = 0;
	n = fg_add_unique(seen, n, u.neighbors < 0 ? int2(0) : int2(round(fg_field(field_in, c) / (2.0f * scale))));
	if (u.neighbors > 0)
	{
		n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(-1, 0)) / (2.0f * scale))));
		n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(1, 0)) / (2.0f * scale))));
		n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(0, -1)) / (2.0f * scale))));
		n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(0, 1)) / (2.0f * scale))));
	}
	if (state->global_ok != 0u)
		n = fg_add_unique(seen, n, int2(round(float2(state->global) / (2.0f * scale))));

	const int side = 2 * u.range + 1;
	const int per = side * side;
	const int total = n * per + 1;
	float best = INFINITY, zero_cost = INFINITY;
	int2 best_h = int2(0);
	for (int k = lane; k < total; k += 32)
	{
		int2 h = int2(0);
		float pen = 0.0f;
		if (k < total - 1)
		{
			const int o = k % per;
			const int2 d = int2(o % side - u.range, o / side - u.range);
			h = seen[k / per] + d;
			pen = u.lambda * float(abs(d.x) + abs(d.y));
		}
		const float cost = fg_window_cost(prev, curr, origin, h, h, u.patch, gain);
		if (k == total - 1)
			zero_cost = cost;
		if (cost + pen < best)
		{
			best = cost + pen;
			best_h = h;
		}
	}
	zero_cost = fg_simd_min(zero_cost);
	int2 h = fg_simd_pick(best, best_h, lane);
	if (zero_cost <= best + u.zero_bias)
	{
		best = zero_cost;
		h = int2(0);
	}
	if (lane == 0)
		field_out.write(float4(float2(h) * 2.0f * scale, best, 0.0f), cell);
}

kernel void fg_refine(texture2d<half, access::read> prev [[texture(0)]],
	texture2d<half, access::read> curr [[texture(1)]],
	texture2d<float, access::read> field_in [[texture(2)]],
	texture2d<float, access::write> field_out [[texture(3)]],
	constant FGSearchUniform& u [[buffer(0)]],
	device const FGState* state [[buffer(1)]],
	uint2 cell [[threadgroup_position_in_grid]],
	ushort lane [[thread_index_in_simdgroup]])
{
	if (cell.x >= field_out.get_width() || cell.y >= field_out.get_height())
		return;
	const half gain = half(state->gain);
	const float scale = float(1 << u.level);
	const int texels = max(1, u.block >> u.level);
	const int2 origin = int2(cell) * texels - 1;
	const int size = texels + 2;
	const int2 c = int2(cell);

	int2 seen[6];
	int n = 0;
	n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c) / (2.0f * scale))));
	n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(-1, 0)) / (2.0f * scale))));
	n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(1, 0)) / (2.0f * scale))));
	n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(0, -1)) / (2.0f * scale))));
	n = fg_add_unique(seen, n, int2(round(fg_field(field_in, c + int2(0, 1)) / (2.0f * scale))));
	if (state->global_ok != 0u)
		n = fg_add_unique(seen, n, int2(round(float2(state->global) / (2.0f * scale))));

	const int total = n * 9 + 1;
	float best = INFINITY, zero_cost = INFINITY;
	int2 best_v = int2(0);
	float mine_cost[2] = {INFINITY, INFINITY};
	int2 mine_v[2] = {int2(0), int2(0)};
	int slot = 0;
	for (int k = lane; k < total; k += 32, slot++)
	{
		int2 h = int2(0);
		float pen = 0.0f;
		if (k < total - 1)
		{
			const int2 d = int2(k % 9 % 3 - 1, k % 9 / 3 - 1);
			h = seen[k / 9] + d;
			pen = u.lambda * float(abs(d.x) + abs(d.y));
		}
		const float cost = fg_window_cost(prev, curr, origin, h, h, size, gain);
		if (k == total - 1)
			zero_cost = cost;
		if (slot < 2)
		{
			mine_cost[slot] = cost + pen;
			mine_v[slot] = h * 2;
		}
		if (cost + pen < best)
		{
			best = cost + pen;
			best_v = h * 2;
		}
	}
	zero_cost = fg_simd_min(zero_cost);
	int2 even = fg_simd_pick(best, best_v, lane);

	float far_cost = INFINITY;
	for (int i = 0; i < 2; i++)
	{
		const int2 dv = abs(mine_v[i] - even);
		if (max(dv.x, dv.y) > 2)
			far_cost = min(far_cost, mine_cost[i]);
	}
	far_cost = fg_simd_min(far_cost);
	bool unresolved = false;
	if (far_cost <= best + u.zero_bias)
	{
		float2 prior;
		bool known = state->global_ok != 0u;
		if (known)
		{
			prior = float2(state->global) / scale;
		}
		else
		{
			float2 m = 0.0f, lo = INFINITY, hi2 = -INFINITY;
			for (int i = 1; i < 5; i++)
			{
				const float2 q = fg_field(field_in, c + int2(i == 1 ? -1 : (i == 2 ? 1 : 0), i == 3 ? -1 : (i == 4 ? 1 : 0))) / scale;
				m += q;
				lo = min(lo, q);
				hi2 = max(hi2, q);
			}
			prior = m * 0.25f;
			known = max(hi2.x - lo.x, hi2.y - lo.y) <= 2.0f;
		}
		if (known)
		{
			float dist = INFINITY;
			int2 pick = even;
			for (int i = 0; i < 2; i++)
				if (mine_cost[i] <= best + u.zero_bias)
				{
					const float dd = length(float2(mine_v[i]) - prior);
					if (dd < dist)
					{
						dist = dd;
						pick = mine_v[i];
					}
				}
			even = fg_simd_pick(dist, pick, lane);
		}
		else
		{
			unresolved = true;
		}
	}
	float best2 = INFINITY;
	int2 v2 = even;
	if (lane < 8)
	{
		const int i = lane < 4 ? lane : lane + 1;
		v2 = even + int2(i % 3 - 1, i / 3 - 1);
		const int2 ha = int2(floor(float2(v2) * 0.5f));
		best2 = fg_window_cost(prev, curr, origin, ha, v2 - ha, size, gain) + u.lambda;
	}
	int2 v = fg_simd_pick(best2, v2, lane);
	if (!(best2 < best))
	{
		best2 = best;
		v = even;
	}
	if (zero_cost <= best2 + u.zero_bias)
	{
		best2 = zero_cost;
		v = int2(0);
	}
	if (lane == 0)
		field_out.write(float4(float2(v) * scale, best2, unresolved ? 1.0f : 0.0f), cell);
}

kernel void fg_refine_dir(texture2d<half, access::read> prev [[texture(0)]],
	texture2d<half, access::read> curr [[texture(1)]],
	texture2d<float, access::read> field_in [[texture(2)]],
	texture2d<float, access::write> field_out [[texture(3)]],
	constant FGSearchUniform& u [[buffer(0)]],
	device const FGState* state [[buffer(1)]],
	uint2 cell [[threadgroup_position_in_grid]],
	ushort lane [[thread_index_in_simdgroup]])
{
	if (cell.x >= field_out.get_width() || cell.y >= field_out.get_height())
		return;
	const half gain = half(state->gain);
	const float scale = float(1 << u.level);
	const float dir = u.direction < 0 ? -1.0f : 1.0f;
	const int texels = max(1, u.block >> u.level);
	const int2 origin = int2(cell) * texels - 1;
	const int size = texels + 2;
	const int2 c = int2(cell);

	int2 seen[4];
	int n = 0;
	const float2 own = fg_field(field_in, c);
	n = fg_add_unique(seen, n, int2(round(own * dir / scale)));
	const int2 mid = int2(floor((float2(c) + 0.5f) + own * dir * 0.5f / float(u.block)));
	n = fg_add_unique(seen, n, int2(round(fg_field(field_in, mid) * dir / scale)));
	if (state->global_ok != 0u)
		n = fg_add_unique(seen, n, int2(round(float2(state->global) * dir / scale)));
	n = fg_add_unique(seen, n, int2(0));

	const int2 offsets[5] = {int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
	const int total = n * 5;
	float best = INFINITY;
	int2 best_d = seen[0];
	for (int k = lane; k < total; k += 32)
	{
		const int2 d = seen[k / 5] + offsets[k % 5];
		const float pen = u.lambda * float(abs(offsets[k % 5].x) + abs(offsets[k % 5].y));
		const float cost = dir > 0.0f ? fg_window_cost(prev, curr, origin, int2(0), d, size, gain)
		                              : fg_window_cost(prev, curr, origin, -d, int2(0), size, gain);
		if (cost + pen < best)
		{
			best = cost + pen;
			best_d = d;
		}
	}
	int2 d = fg_simd_pick(best, best_d, lane);
	const float rest = fg_window_cost(prev, curr, origin, int2(0), int2(0), size, gain);
	if (rest <= best + u.zero_bias)
	{
		best = rest;
		d = int2(0);
	}
	if (lane == 0)
		field_out.write(float4(float2(d) * scale, best, 0.0f), cell);
}

kernel void fg_median(texture2d<float, access::read> field_in [[texture(0)]],
	texture2d<float, access::write> field_out [[texture(1)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= field_out.get_width() || gid.y >= field_out.get_height())
		return;
	const int2 hi = int2(field_in.get_width() - 1, field_in.get_height() - 1);
	float4 v[9];
	for (int i = 0; i < 9; i++)
		v[i] = field_in.read(uint2(clamp(int2(gid) + int2(i % 3 - 1, i / 3 - 1), int2(0), hi)));
	int best = 4;
	float best_d = INFINITY;
	for (int i = 0; i < 9; i++)
	{
		float d = 0.0f;
		for (int j = 0; j < 9; j++)
			d += abs(v[i].x - v[j].x) + abs(v[i].y - v[j].y);
		if (d < best_d || (d == best_d && i == 4))
		{
			best_d = d;
			best = i;
		}
	}
	field_out.write(float4(v[best].xy, v[4].zw), gid);
}

kernel void fg_global(texture2d<float, access::read> field [[texture(0)]],
	device FGState* state [[buffer(0)]],
	constant FGGlobalUniform& u [[buffer(1)]],
	uint tid [[thread_index_in_threadgroup]],
	uint threads [[threads_per_threadgroup]])
{
	threadgroup atomic_uint bins[65 * 65];
	threadgroup uint best_count[1024];
	threadgroup uint best_bin[1024];
	const int side = 2 * u.radius + 1;
	const int nbins = side * side;
	for (int i = int(tid); i < nbins; i += int(threads))
		atomic_store_explicit(&bins[i], 0u, memory_order_relaxed);
	threadgroup_barrier(mem_flags::mem_threadgroup);
	const int2 centre = u.around ? state->global : int2(0);
	const uint w = field.get_width();
	const uint n = w * field.get_height();
	for (uint i = tid; i < n; i += threads)
	{
		const int2 v = int2(round(field.read(uint2(i % w, i / w)).xy));
		if (all(v == int2(0)))
			continue;
		const int2 b = int2(round(float2(v - centre) / float(u.quant))) + u.radius;
		if (all(b >= 0) && all(b < side))
			atomic_fetch_add_explicit(&bins[b.y * side + b.x], 1u, memory_order_relaxed);
	}
	threadgroup_barrier(mem_flags::mem_threadgroup);
	uint bc = 0, bb = 0;
	for (int i = int(tid); i < nbins; i += int(threads))
	{
		const int2 b = int2(i % side, i / side);
		uint c = 0;
		for (int k = 0; k < 9; k++)
		{
			const int2 q = b + int2(k % 3 - 1, k / 3 - 1);
			if (all(q >= 0) && all(q < side))
				c += atomic_load_explicit(&bins[q.y * side + q.x], memory_order_relaxed);
		}
		if (c > bc)
		{
			bc = c;
			bb = uint(i);
		}
	}
	best_count[tid] = bc;
	best_bin[tid] = bb;
	threadgroup_barrier(mem_flags::mem_threadgroup);
	for (uint stride = threads / 2; stride > 0; stride /= 2)
	{
		if (tid < stride && best_count[tid + stride] > best_count[tid])
		{
			best_count[tid] = best_count[tid + stride];
			best_bin[tid] = best_bin[tid + stride];
		}
		threadgroup_barrier(mem_flags::mem_threadgroup);
	}
	if (tid == 0)
	{
		const bool ok = float(best_count[0]) >= u.min_share * float(n) && (u.around == 0 || state->global_ok != 0u);
		const int2 b = int2(int(best_bin[0]) % side, int(best_bin[0]) / side);
		float2 sum = 0.0f;
		float total = 0.0f;
		for (int k = 0; k < 9; k++)
		{
			const int2 q = b + int2(k % 3 - 1, k / 3 - 1);
			if (all(q >= 0) && all(q < side))
			{
				const float c = float(atomic_load_explicit(&bins[q.y * side + q.x], memory_order_relaxed));
				sum += c * float2(q - u.radius);
				total += c;
			}
		}
		const int2 mean = total > 0.0f ? int2(round(sum / total * float(u.quant))) : int2(0);
		state->global = ok ? centre + mean : int2(0);
		state->global_ok = ok ? 1u : 0u;
	}
}

kernel void fg_scene_cut(texture2d<float, access::read> field [[texture(0)]],
	device FGState* state [[buffer(0)]],
	constant FGSynthUniform& u [[buffer(1)]],
	uint tid [[thread_index_in_threadgroup]],
	uint threads [[threads_per_threadgroup]])
{
	threadgroup uint sums[256];
	const uint w = field.get_width();
	const uint n = w * field.get_height();
	uint s = 0;
	for (uint i = tid; i < n; i += threads)
		s += field.read(uint2(i % w, i / w)).z > u.cut_cost ? 1u : 0u;
	sums[tid] = s;
	threadgroup_barrier(mem_flags::mem_threadgroup);
	for (uint stride = threads / 2; stride > 0; stride /= 2)
	{
		if (tid < stride)
			sums[tid] += sums[tid + stride];
		threadgroup_barrier(mem_flags::mem_threadgroup);
	}
	if (tid == 0)
		state->cut = float(sums[0]) > u.cut_fraction * float(n) ? 1u : 0u;
}

static inline float2 fg_field_at(texture2d<float, access::read> f, float2 p, float block)
{
	return fg_field(f, int2(floor(p / block)));
}

kernel void fg_confidence(texture2d<float, access::read> field [[texture(0)]],
	texture2d<float, access::read> fwd [[texture(1)]],
	texture2d<float, access::read> bwd [[texture(2)]],
	constant FGSynthUniform& u [[buffer(0)]],
	device FGState* state [[buffer(1)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= field.get_width() || gid.y >= field.get_height())
		return;
	const float4 f = field.read(gid);
	const float2 v = f.xy;
	const float block = float(u.block);
	const float2 centre = (float2(gid) + 0.5f) * block;
	const float tol = u.consistency_px + u.consistency_rel * length(v);
	const bool forward = length(fg_field_at(fwd, centre - v * 0.5f, block) - v) <= tol;
	const bool backward = length(fg_field_at(bwd, centre + v * 0.5f, block) + v) <= tol;
	if ((!forward && !backward) || f.z > u.cut_cost || f.w > 0.5f)
		atomic_fetch_add_explicit((device atomic_uint*)&state->unconfirmed, 1u, memory_order_relaxed);
}

static inline float fg_err(float4 a, float4 b)
{
	const float3 d = abs(a.rgb - b.rgb);
	return d.r + d.g + d.b;
}

static inline float fg_y(float4 c)
{
	return dot(c.rgb, float3(0.299f, 0.587f, 0.114f));
}

kernel void fg_synthesize(texture2d<float, access::read> prev [[texture(0)]],
	texture2d<float, access::read> curr [[texture(1)]],
	texture2d<float, access::read> field [[texture(2)]],
	texture2d<float, access::write> dst [[texture(3)]],
	texture2d<float, access::read> fwd [[texture(4)]],
	texture2d<float, access::read> bwd [[texture(5)]],
	constant FGSynthUniform& u [[buffer(0)]],
	device const FGState* state [[buffer(1)]],
	device const uchar* mask [[buffer(2)]],
	device atomic_uint* tally [[buffer(3)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= dst.get_width() || gid.y >= dst.get_height())
		return;
	const float4 a0 = prev.read(gid);
	const float4 b0 = curr.read(gid);
	const float4 nearest = u.phase < 0.5f ? a0 : b0;
	if (state->cut != 0u || float(state->unconfirmed) > u.skip_fraction * float(u.block_cols * u.block_rows))
	{
		dst.write(nearest, gid);
		return;
	}
	if (u.mask_used != 0u)
	{
		const uint2 t = min(gid / u.mask_tile, uint2(u.mask_cols - 1, u.mask_rows - 1));
		if (mask[t.y * u.mask_cols + t.x] != 0)
		{
			dst.write(nearest, gid);
			return;
		}
	}
	const float3 d0 = abs(a0.rgb - b0.rgb);
	if (max3(d0.r, d0.g, d0.b) <= u.static_epsilon)
	{
		dst.write(b0, gid);
		return;
	}

	const float gain = state->gain;
	const int2 hi = int2(dst.get_width() - 1, dst.get_height() - 1);
	const int2 p = int2(gid);
	const int2 taps[5] = {int2(0, 0), int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};

	float in_place = 0.0f;
	bool glyph = false;
	{
		const float ya = fg_y(a0), yb = fg_y(b0);
		float ta = 0.0f, tb = 0.0f;
		for (int k = 1; k < 5; k++)
		{
			const int2 q = clamp(p + taps[k], int2(0), hi);
			ta += abs(fg_y(prev.read(uint2(q))) - ya);
			tb += abs(fg_y(curr.read(uint2(q))) - yb);
		}
		in_place = max(ta, tb);
		float lo_a = ya * gain, hi_a = lo_a, lo_b = yb, hi_b = yb, drift = abs(ya * gain - yb);
		for (int k = 1; k < 9; k++)
		{
			const int2 q = clamp(p + taps[(k - 1) % 4 + 1] * ((k + 3) / 4), int2(0), hi);
			const float na = fg_y(prev.read(uint2(q))) * gain, nb = fg_y(curr.read(uint2(q)));
			lo_a = min(lo_a, na);
			hi_a = max(hi_a, na);
			lo_b = min(lo_b, nb);
			hi_b = max(hi_b, nb);
			drift += abs(na - nb);
		}
		const float range = min(hi_a - lo_a, hi_b - lo_b);
		glyph = range >= u.glyph_edge && drift <= 9.0f * 0.12f * range;
	}

	const float2 f = (float2(gid) + 0.5f) / float(u.block) - 0.5f;
	const int2 c0 = int2(floor(f));
	const int2 fhi = int2(u.block_cols - 1, u.block_rows - 1);
	int2 cands[6];
	cands[0] = int2(0);
	for (int i = 0; i < 4; i++)
		cands[i + 1] = int2(round(field.read(uint2(clamp(c0 + int2(i & 1, i >> 1), int2(0), fhi))).xy));
	cands[5] = state->global;
	bool unresolved = false;
	for (int i = 0; i < 4; i++)
		unresolved = unresolved || field.read(uint2(clamp(c0 + int2(i & 1, i >> 1), int2(0), fhi))).w > 0.5f;
	const uint own_block = min(gid.y / u.block, u.block_rows - 1) * u.block_cols + min(gid.x / u.block, u.block_cols - 1);
	atomic_fetch_add_explicit(&tally[own_block * 2], 1u, memory_order_relaxed);
	if (unresolved)
	{
		atomic_fetch_add_explicit(&tally[own_block * 2 + 1], 1u, memory_order_relaxed);
		dst.write(nearest, gid);
		return;
	}

	const float2 here = float2(gid) + 0.5f;
	const float block = float(u.block);
	float best = INFINITY;
	float best_texture = 0.0f;
	bool best_zero = true;
	int best_rank = 3;
	uint best_side = 0u;
	float4 best_a = a0, best_b = b0;
	for (int i = 0; i < 6; i++)
	{
		const int2 v = cands[i];
		bool dup = false;
		for (int j = 0; j < i; j++)
			dup = dup || all(cands[j] == v);
		if (dup)
			continue;
		const int2 ha = int2(floor(float2(v) * u.phase + 0.5f));
		const int2 hb = v - ha;
		const bool a_out = any(p - ha < int2(0)) || any(p - ha > hi);
		const bool b_out = any(p + hb < int2(0)) || any(p + hb > hi);
		if (a_out && b_out)
			continue;
		const uint2 pa = uint2(clamp(p - ha, int2(0), hi));
		const uint2 pb = uint2(clamp(p + hb, int2(0), hi));
		const float4 ca = prev.read(pa);
		const float4 cb = curr.read(pb);
		if (i != 0)
		{
			const float3 sa = abs(ca.rgb - curr.read(pa).rgb);
			const float3 sb = abs(cb.rgb - prev.read(pb).rgb);
			if (max3(sa.r, sa.g, sa.b) <= u.static_epsilon && max3(sb.r, sb.g, sb.b) <= u.static_epsilon)
				continue;
			if (fg_err(prev.read(uint2(clamp(p - v, int2(0), hi))) * gain, b0) > 3.0f * u.reject)
				continue;
		}
		const float2 fv = float2(v);
		const float tol = u.consistency_px + u.consistency_rel * length(fv);
		const bool fwd_ok = !a_out && length(fg_field_at(fwd, here - fv * u.phase, block) - fv) <= tol;
		const bool bwd_ok = !b_out && length(fg_field_at(bwd, here + fv * (1.0f - u.phase), block) + fv) <= tol;
		const int rank = fwd_ok && bwd_ok ? 0 : (fwd_ok || bwd_ok ? 1 : 2);
		if (rank > best_rank)
			continue;
		float e = (a_out || b_out) ? 0.0f : fg_err(ca * gain, cb);
		float tex = 0.0f;
		for (int k = 1; k < 5; k++)
		{
			const float4 ta = prev.read(uint2(clamp(p + taps[k] - ha, int2(0), hi)));
			const float4 tb = curr.read(uint2(clamp(p + taps[k] + hb, int2(0), hi)));
			e += (a_out || b_out) ? 0.0f : fg_err(ta * gain, tb);
			tex += abs(fg_y(tb) - fg_y(cb)) + abs(fg_y(ta) - fg_y(ca));
		}
		if (rank < best_rank || e < best)
		{
			best = e;
			best_texture = tex * 0.5f;
			best_zero = i == 0;
			best_rank = rank;
			best_side = fwd_ok ? 1u : 2u;
			best_a = ca;
			best_b = cb;
		}
		if (i == 0 && rank == 0 && e * 0.2f <= u.keep_zero)
			break;
	}
	const float yd = abs(fg_y(a0) * gain - fg_y(b0));
	const bool flat_alibi = !best_zero && yd > 0.25f && in_place > 0.6f && best_texture < 0.15f;
	float4 out = nearest;
	if (best_rank < 2 && best * 0.2f <= u.reject && !flat_alibi && !(glyph && best_zero))
	{
		if (best_rank == 0)
			out = mix(best_a, best_b, u.phase);
		else
			out = best_side == 1u ? best_a : best_b;
	}
	else if (!(glyph && best_zero))
	{
		atomic_fetch_add_explicit(&tally[own_block * 2 + 1], 1u, memory_order_relaxed);
	}
	dst.write(out, gid);
}

kernel void fg_settle(texture2d<float, access::read> prev [[texture(0)]],
	texture2d<float, access::read> curr [[texture(1)]],
	texture2d<float, access::write> dst [[texture(3)]],
	constant FGSynthUniform& u [[buffer(0)]],
	device const uint* tally [[buffer(3)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= dst.get_width() || gid.y >= dst.get_height())
		return;
	const uint b = min(gid.y / u.block, u.block_rows - 1) * u.block_cols + min(gid.x / u.block, u.block_cols - 1);
	const uint moving = tally[b * 2], fallen = tally[b * 2 + 1];
	if (moving >= 16u && fallen * 2u >= moving)
	{
		const float4 a0 = prev.read(gid), b0 = curr.read(gid);
		dst.write(u.phase < 0.5f ? a0 : b0, gid);
	}
}

kernel void fg_blend(texture2d<float, access::read> prev [[texture(0)]],
	texture2d<float, access::read> curr [[texture(1)]],
	texture2d<float, access::write> dst [[texture(2)]],
	constant FGSynthUniform& u [[buffer(0)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= dst.get_width() || gid.y >= dst.get_height())
		return;
	dst.write(mix(prev.read(gid), curr.read(gid), u.phase), gid);
}

struct FGVideoUniform
{
	float phase;
	uint still_pairs;
	uint mask_cols;
	uint mask_rows;
	uint mask_tile;
	uint mask_used;
	uint deghost;
	uint pad;
};

static inline float3 fg_video_rgb(texture2d<float, access::sample> luma, texture2d<float, access::sample> chroma, float2 video)
{
	constexpr sampler s(coord::pixel, filter::linear, address::clamp_to_edge);
	const float y = (luma.sample(s, video).r * 255.0f - 16.0f) / 219.0f;
	const float2 c = (chroma.sample(s, video * 0.5f).rg * 255.0f - 128.0f) / 224.0f;
	return saturate(float3(y + 1.5748f * c.y, y - 0.18732f * c.x - 0.46812f * c.y, y + 1.8556f * c.x));
}

static inline bool fg_ghost(float3 g, float3 a, float3 b)
{
	const float3 ab = abs(a - b);
	const float apart = max3(ab.r, ab.g, ab.b);
	if (apart < 0.15f)
		return false;
	const float3 mid = abs(g - 0.5f * (a + b));
	const float3 da = abs(g - a), db = abs(g - b);
	return max3(mid.r, mid.g, mid.b) < 0.25f * apart && min(max3(da.r, da.g, da.b), max3(db.r, db.g, db.b)) > 0.3f * apart;
}

static inline float3 fg_shrunk(texture2d<float, access::sample> src, uint2 p, float2 scale)
{
	if (all(scale <= 1.0f))
		return src.read(min(p, uint2(src.get_width() - 1, src.get_height() - 1))).rgb;
	constexpr sampler s(coord::pixel, filter::linear, address::clamp_to_edge);
	const float2 centre = (float2(p) + 0.5f) * scale, d = 0.25f * scale;
	return 0.25f * (src.sample(s, centre + float2(-d.x, -d.y)).rgb + src.sample(s, centre + float2(d.x, -d.y)).rgb +
		src.sample(s, centre + float2(-d.x, d.y)).rgb + src.sample(s, centre + d).rgb);
}

kernel void fg_to_video(texture2d<float, access::sample> src [[texture(0)]],
	texture2d<float, access::write> luma [[texture(1)]],
	texture2d<float, access::write> chroma [[texture(2)]],
	uint2 gid [[thread_position_in_grid]])
{
	const uint2 hi = uint2(luma.get_width() - 1, luma.get_height() - 1);
	const float2 scale = float2(src.get_width(), src.get_height()) / float2(luma.get_width(), luma.get_height());
	float3 sum = 0.0f;
	for (uint i = 0; i < 4; i++)
	{
		const uint2 p = gid * 2 + uint2(i & 1, i >> 1);
		const float3 c = fg_shrunk(src, p, scale);
		sum += c;
		if (all(p <= hi))
			luma.write(float4((16.0f + 219.0f * dot(c, float3(0.2126f, 0.7152f, 0.0722f))) / 255.0f), p);
	}
	const float3 c = sum * 0.25f;
	const float y = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
	if (all(gid < uint2(chroma.get_width(), chroma.get_height())))
		chroma.write(float4((128.0f + 224.0f * (c.b - y) / 1.8556f) / 255.0f, (128.0f + 224.0f * (c.r - y) / 1.5748f) / 255.0f, 0, 0), gid);
}

kernel void fg_video_small(texture2d<float, access::sample> luma [[texture(0)]],
	texture2d<float, access::write> small [[texture(1)]],
	uint2 gid [[thread_position_in_grid]])
{
	constexpr sampler s(coord::pixel, filter::linear, address::clamp_to_edge);
	float v = 0.0f;
	for (int i = 0; i < 16; i++)
		v += luma.sample(s, float2(gid) * 16.0f + float2(i & 3, i >> 2) * 4.0f + 2.0f).r;
	small.write(float4(v / 16.0f), gid);
}

kernel void fg_video_cut(texture2d<float, access::read> prev [[texture(0)]],
	texture2d<float, access::read> curr [[texture(1)]],
	device FGState* state [[buffer(0)]],
	uint tid [[thread_index_in_threadgroup]],
	uint threads [[threads_per_threadgroup]])
{
	threadgroup float4 sums[256];
	const int2 size = int2(curr.get_width(), curr.get_height());
	const int n = size.x * size.y;
	float4 level = 0.0f;
	float change = 0.0f;
	for (int i = tid; i < n; i += threads)
	{
		const uint2 p = uint2(i % size.x, i / size.x);
		const float a = prev.read(p).r, b = curr.read(p).r;
		level += float4(a, b, a * a, b * b);
		change += abs(a - b);
	}
	sums[tid] = level;
	threadgroup_barrier(mem_flags::mem_threadgroup);
	for (uint stride = threads / 2; stride > 0; stride /= 2)
	{
		if (tid < stride)
			sums[tid] += sums[tid + stride];
		threadgroup_barrier(mem_flags::mem_threadgroup);
	}
	const float4 total = sums[0] / float(n);
	const float2 mean = total.xy;
	const float2 spread = max(sqrt(max(total.zw - mean * mean, 0.0f)), float2(0.01f));
	threadgroup_barrier(mem_flags::mem_threadgroup);
	sums[tid] = float4(change, 0, 0, 0);
	threadgroup_barrier(mem_flags::mem_threadgroup);
	for (uint stride = threads / 2; stride > 0; stride /= 2)
	{
		if (tid < stride)
			sums[tid] += sums[tid + stride];
		threadgroup_barrier(mem_flags::mem_threadgroup);
	}
	const float average_change = sums[0].x / float(n);
	threadgroup_barrier(mem_flags::mem_threadgroup);
	const int2 tiles = (size + 3) / 4;
	const int count = tiles.x * tiles.y;
	float lost = 0.0f, seen = 0.0f;
	for (int t = tid; t < count; t += threads)
	{
		const int2 origin = int2(t % tiles.x, t / tiles.x) * 4;
		float best = INFINITY;
		for (int y = -2; y <= 2; y++)
			for (int x = -4; x <= 4; x++)
			{
				float error = 0.0f;
				for (int k = 0; k < 16; k++)
				{
					const int2 p = min(origin + int2(k & 3, k >> 2), size - 1);
					const float b = (curr.read(uint2(p)).r - mean.y) / spread.y;
					const float a = (prev.read(uint2(clamp(p + int2(x, y), int2(0), size - 1))).r - mean.x) / spread.x;
					error += abs(a - b);
				}
				best = min(best, error);
			}
		lost += best > 16.0f * 0.45f ? 1.0f : 0.0f;
		seen += 1.0f;
	}
	sums[tid] = float4(lost, seen, 0, 0);
	threadgroup_barrier(mem_flags::mem_threadgroup);
	for (uint stride = threads / 2; stride > 0; stride /= 2)
	{
		if (tid < stride)
			sums[tid] += sums[tid + stride];
		threadgroup_barrier(mem_flags::mem_threadgroup);
	}
	if (tid == 0)
	{
		state->gain = 1.0f;
		state->cut = sums[0].x > 0.4f * max(sums[0].y, 1.0f) ? 1u : 0u;
		state->global = int2(0);
		state->global_ok = 0u;
		state->unconfirmed = 0u;
		state->change = average_change;
	}
}

struct FGStillUniform
{
	float static_epsilon;
	float glyph_edge;
	uint continues;
	uint pad;
};

kernel void fg_video_still(texture2d<float, access::read> prev [[texture(0)]],
	texture2d<float, access::read> curr [[texture(1)]],
	texture2d<uint, access::read> before [[texture(2)]],
	texture2d<uint, access::write> after [[texture(3)]],
	constant FGStillUniform& u [[buffer(0)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= after.get_width() || gid.y >= after.get_height())
		return;
	const float4 a = prev.read(gid), b = curr.read(gid);
	const float3 change = abs(a.rgb - b.rgb);
	bool still = max3(change.r, change.g, change.b) <= u.static_epsilon;
	if (!still)
	{
		const int2 hi = int2(prev.get_width() - 1, prev.get_height() - 1), p = int2(gid);
		const int2 taps[4] = {int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1)};
		const float ya = fg_y(a), yb = fg_y(b);
		float lo_a = ya, hi_a = ya, lo_b = yb, hi_b = yb, drift = abs(ya - yb);
		for (int k = 0; k < 8; k++)
		{
			const int2 q = clamp(p + taps[k & 3] * (1 + k / 4), int2(0), hi);
			const float na = fg_y(prev.read(uint2(q))), nb = fg_y(curr.read(uint2(q)));
			lo_a = min(lo_a, na);
			hi_a = max(hi_a, na);
			lo_b = min(lo_b, nb);
			hi_b = max(hi_b, nb);
			drift += abs(na - nb);
		}
		const float range = min(hi_a - lo_a, hi_b - lo_b);
		still = range >= u.glyph_edge && drift <= 9.0f * 0.12f * range;
	}
	const uint pairs = u.continues != 0u ? before.read(gid).r : 0u;
	after.write(uint4(still ? min(pairs + 1u, 255u) : 0u), gid);
}

kernel void fg_from_video(texture2d<float, access::read> prev [[texture(0)]],
	texture2d<float, access::read> curr [[texture(1)]],
	texture2d<float, access::sample> luma [[texture(2)]],
	texture2d<float, access::sample> chroma [[texture(3)]],
	texture2d<float, access::write> dst [[texture(4)]],
	texture2d<uint, access::read> still [[texture(5)]],
	constant FGVideoUniform& u [[buffer(0)]],
	device const FGState* state [[buffer(1)]],
	device const uchar* mask [[buffer(2)]],
	uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= dst.get_width() || gid.y >= dst.get_height())
		return;
	const float4 a = prev.read(gid), b = curr.read(gid);
	const float4 nearest = u.phase < 0.5f ? a : b;
	if (state->cut != 0u)
	{
		dst.write(nearest, gid);
		return;
	}
	if (u.mask_used != 0u)
	{
		const uint2 t = min(gid / u.mask_tile, uint2(u.mask_cols - 1, u.mask_rows - 1));
		if (mask[t.y * u.mask_cols + t.x] != 0)
		{
			dst.write(nearest, gid);
			return;
		}
	}
	if (still.read(gid).r >= u.still_pairs)
	{
		dst.write(nearest, gid);
		return;
	}
	const float2 scale = float2(luma.get_width(), luma.get_height()) / float2(dst.get_width(), dst.get_height());
	const float2 video = (float2(gid) + 0.5f) * scale;
	const float3 rgb = fg_video_rgb(luma, chroma, video);
	if (u.deghost != 0u && fg_ghost(rgb, a.rgb, b.rgb))
	{
		const int2 hi = int2(dst.get_width() - 1, dst.get_height() - 1);
		const float3 ab = abs(a.rgb - b.rgb);
		const float tolerance = 0.25f * max3(ab.r, ab.g, ab.b);
		bool matched = false;
		for (int y = -3; y <= 3 && !matched; y++)
			for (int x = -3; x <= 3 && !matched; x++)
			{
				const uint2 q = uint2(clamp(int2(gid) + int2(x, y), int2(0), hi));
				const float3 da = abs(prev.read(q).rgb - rgb), db = abs(curr.read(q).rgb - rgb);
				matched = min(max3(da.r, da.g, da.b), max3(db.r, db.g, db.b)) < tolerance;
			}
		if (!matched)
		{
			dst.write(nearest, gid);
			return;
		}
	}
	dst.write(float4(rgb, b.a), gid);
}
