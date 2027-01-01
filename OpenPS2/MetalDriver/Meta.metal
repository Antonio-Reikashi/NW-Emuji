// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef __METAL_VERSION__
#include <metal_stdlib>
#define NW_META(...) __VA_ARGS__
#else
#define NW_STRINGIFY_META(...) #__VA_ARGS__
#define NW_META(...) NW_STRINGIFY_META(__VA_ARGS__)
#endif

NW_META(
using namespace metal;

struct Region {
    float4 startStep;
    float depth;
    uint mip;
    uint slice;
    uint firstLayer;
};

static float4 positionFor(uint index) {
    return float4(index == 1 ? 3.f : -1.f, index == 2 ? 3.f : -1.f, 0.f, 1.f);
}
vertex float4 nwMetaVertex(uint index [[vertex_id]]) {
    return positionFor(index);
}
struct LayerVertex {
    float4 position [[position]];
    uint layer [[render_target_array_index]];
};
vertex LayerVertex nwMetaLayer(uint index [[vertex_id]], uint instance [[instance_id]],
                              constant Region& r [[buffer(0)]]) {
    return {positionFor(index), r.firstLayer + instance};
}

constant ushort attachment [[function_constant(0)]];
template<typename T> struct Color {
    T value [[color(attachment)]];
};
fragment Color<float4> nwClearF(constant uint4& v [[buffer(0)]]) { return {as_type<float4>(v)}; }
fragment Color<int4> nwClearI(constant uint4& v [[buffer(0)]]) { return {as_type<int4>(v)}; }
fragment Color<uint4> nwClearU(constant uint4& v [[buffer(0)]]) { return {v}; }
struct Depth { float z [[depth(any)]]; };
struct Stencil { uint s [[stencil]]; };
struct DepthStencil { float z [[depth(any)]]; uint s [[stencil]]; };
fragment Depth nwClearDepth(constant uint4& v [[buffer(0)]]) { return {as_type<float>(v.x)}; }
fragment void nwClearStencil() {}

static float2 texelAt(float4 pos, constant Region& r) {
    return fma(pos.xy, r.startStep.zw, r.startStep.xy);
}
template<typename T>
static uint2 nearest(T tex, float4 pos, constant Region& r) {
    float2 dimensions(tex.get_width(r.mip),tex.get_height(r.mip));
    return uint2(clamp(texelAt(pos,r),float2(0),dimensions - 1.f));
}
template<typename T>
static float2 uv(T tex, float4 pos, constant Region& r) {
    return texelAt(pos,r) / float2(tex.get_width(r.mip),tex.get_height(r.mip));
}
constexpr sampler bilinear(coord::normalized, address::clamp_to_edge, filter::linear, mip_filter::nearest);
)

#define NW_BLIT_READ(NAME, T, PIXEL) \
fragment PIXEL nwBlit##NAME##2D(texture2d<T> t [[texture(0)]], float4 p [[position]], \
                                constant Region& r [[buffer(0)]]) { \
    return t.read(nearest(t,p,r),r.mip); \
} \
fragment PIXEL nwBlit##NAME##Array(texture2d_array<T> t [[texture(0)]], float4 p [[position]], \
                                   constant Region& r [[buffer(0)]]) { \
    return t.read(nearest(t,p,r),r.slice,r.mip); \
} \
fragment PIXEL nwBlit##NAME##3D(texture3d<T> t [[texture(0)]], float4 p [[position]], \
                                constant Region& r [[buffer(0)]]) { \
    uint d=t.get_depth(r.mip); \
    return t.read(uint3(nearest(t,p,r),min(uint(r.depth*d),d-1)),r.mip); \
}

NW_META(
NW_BLIT_READ(F,float,float4)
NW_BLIT_READ(U,uint,uint4)
NW_BLIT_READ(I,int,int4)
fragment float4 nwBlitL2D(texture2d<float> t [[texture(0)]], float4 p [[position]],
                          constant Region& r [[buffer(0)]]) {
    return t.sample(bilinear,uv(t,p,r),level(r.mip));
}
fragment float4 nwBlitLArray(texture2d_array<float> t [[texture(0)]], float4 p [[position]],
                             constant Region& r [[buffer(0)]]) {
    return t.sample(bilinear,uv(t,p,r),r.slice,level(r.mip));
}
fragment float4 nwBlitL3D(texture3d<float> t [[texture(0)]], float4 p [[position]],
                          constant Region& r [[buffer(0)]]) {
    return t.sample(bilinear,float3(uv(t,p,r),r.depth),level(r.mip));
}
)

NW_META(
struct Resolve {
    uint2 source, target;
    uint slice, mode;
};
static uint2 sourceCoord(float4 p, constant Resolve& r) {
    return uint2(p.xy) - r.target + r.source;
}
)
#define NW_SAMPLE_2D(t,xy,r,i) t.read(xy,i)
#define NW_SAMPLE_Array(t,xy,r,i) t.read(xy,r.slice,i)
#define NW_RESOLVE_DS(NAME, D, S) \
static float resolve##NAME(D<float> d, uint2 xy, constant Resolve& r) { \
    float z=NW_SAMPLE_##NAME(d,xy,r,0); \
    if (r.mode) { \
        uint n=d.get_num_samples(); \
        for (uint i=1;i<n;++i) { \
            float sampleZ=NW_SAMPLE_##NAME(d,xy,r,i); \
            z=r.mode==1 ? min(z,sampleZ) : max(z,sampleZ); \
        } \
    } \
    return z; \
} \
fragment Depth nwResolveDepth##NAME(D<float> d [[texture(0)]], float4 p [[position]], \
                                    constant Resolve& r [[buffer(0)]]) { \
    return {resolve##NAME(d,sourceCoord(p,r),r)}; \
} \
fragment Stencil nwResolveStencil##NAME(S<uint> s [[texture(0)]], float4 p [[position]], \
                                        constant Resolve& r [[buffer(0)]]) { \
    return {NW_SAMPLE_##NAME(s,sourceCoord(p,r),r,0).r}; \
} \
fragment DepthStencil nwResolveBoth##NAME(D<float> d [[texture(0)]], S<uint> s [[texture(1)]], \
                                          float4 p [[position]], constant Resolve& r [[buffer(0)]]) { \
    uint2 xy=sourceCoord(p,r); \
    return {resolve##NAME(d,xy,r),NW_SAMPLE_##NAME(s,xy,r,0).r}; \
}
NW_META(
NW_RESOLVE_DS(2D,depth2d_ms,texture2d_ms)
NW_RESOLVE_DS(Array,depth2d_ms_array,texture2d_ms_array)
)
#undef NW_RESOLVE_DS
#undef NW_SAMPLE_Array
#undef NW_SAMPLE_2D

#define NW_READ_2D(t,p,r) t.read(nearest(t,p,r),r.mip)
#define NW_READ_Array(t,p,r) t.read(nearest(t,p,r),r.slice,r.mip)
#define NW_BLIT_DS(NAME, D, S) \
fragment Depth nwBlitDepth##NAME(D<float> d [[texture(0)]], float4 p [[position]], \
                                 constant Region& r [[buffer(0)]]) { \
    return {NW_READ_##NAME(d,p,r)}; \
} \
fragment Stencil nwBlitStencil##NAME(S<uint> s [[texture(0)]], float4 p [[position]], \
                                     constant Region& r [[buffer(0)]]) { \
    return {NW_READ_##NAME(s,p,r).r}; \
} \
fragment DepthStencil nwBlitBoth##NAME(D<float> d [[texture(0)]], S<uint> s [[texture(1)]], \
                                       float4 p [[position]], constant Region& r [[buffer(0)]]) { \
    return {NW_READ_##NAME(d,p,r),NW_READ_##NAME(s,p,r).r}; \
}

NW_META(
NW_BLIT_DS(2D,depth2d,texture2d)
NW_BLIT_DS(Array,depth2d_array,texture2d_array)

struct IndexInfo {
    ulong source, target;
    uint count, width, restart, fan;
};
kernel void nwFill(device uint* target [[buffer(0)]], constant uint& word [[buffer(1)]],
                   uint i [[thread_position_in_grid]]) {
    target[i]=word;
}
kernel void nwCopy(device const uint* source [[buffer(0)]], device uint* target [[buffer(1)]],
                   uint i [[thread_position_in_grid]]) {
    target[i]=source[i];
}

static uint indexAt(device const uchar* source,uint width,uint index) {
    if (width==4) return reinterpret_cast<device const uint*>(source)[index];
    if (width==2) return reinterpret_cast<device const ushort*>(source)[index];
    return source[index];
}

kernel void nwIndices(device const uchar* in [[buffer(0)]], device uchar* out [[buffer(1)]],
                      constant IndexInfo& arg [[buffer(2)]], uint i [[thread_position_in_grid]]) {
    in+=arg.source;
    out+=arg.target;
    if (!arg.fan) {
        reinterpret_cast<device ushort*>(out)[i]=(arg.restart && in[i]==255) ? 65535 : in[i];
        return;
    }
    device uint* dst=reinterpret_cast<device uint*>(out);
    uint w=arg.width;
    if (!arg.restart) {
        dst[3*i]=indexAt(in,w,i+1);
        dst[3*i+1]=indexAt(in,w,i+2);
        dst[3*i+2]=indexAt(in,w,0);
        return;
    }
    uint marker=0xffffffffu >> (32-8*w);
    uint a=indexAt(in,w,i), b=indexAt(in,w,i+1), c=indexAt(in,w,i+2);
    if (a==marker || b==marker || c==marker) {
        uint fallback=a!=marker ? a : b!=marker ? b : c!=marker ? c : 0u;
        dst[3*i]=dst[3*i+1]=dst[3*i+2]=fallback;
        return;
    }
    if (i && indexAt(in,w,i-1)!=marker) return;
    for (;;) {
        dst[3*i]=b;
        dst[3*i+1]=c;
        dst[3*i+2]=a;
        if (++i>=arg.count-2) break;
        b=c;
        c=indexAt(in,w,i+2);
        if (c==marker) break;
    }
}
)
#undef NW_BLIT_DS
#undef NW_READ_Array
#undef NW_READ_2D
#undef NW_BLIT_READ
#undef NW_META
#undef NW_STRINGIFY_META
