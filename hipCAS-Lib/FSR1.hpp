#pragma once
#include "hip/hip_runtime.h"
#include "hip_math.hpp"
#include <type_traits>

// AMD FSR 1.0 (EASU + RCAS) kernels operating in perceptual sRGB [0, 1]

struct TexReader {
    hipTextureObject_t texObj;

    __device__ inline float4 load(const int x, const int y) const { return tex2D<float4>(texObj, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f); }
    __device__ inline float4 loadCenter(const int x, const int y, unsigned char& alphaOut) const {
        const float4 p = load(x, y);
        alphaOut = floatToUchar(p.w);
        return p;
    }
};

// reads half4 EASU intermediate buffer
struct HalfReader {
    const uint2* __restrict__ data;
    int width;
    int height;

    __device__ inline float4 load(int x, int y) const {
        x = min(max(x, 0), width - 1);
        y = min(max(y, 0), height - 1);
        return unpackHalf4(loadGlobalReadOnly(data, y * width + x));
    }
    __device__ inline float4 loadCenter(const int x, const int y, unsigned char& alphaOut) const {
        const float4 p = load(x, y);
        alphaOut = floatToUchar(p.w);
        return p;
    }
};

// blend transparent neighbors toward visible color by alpha to stop edge bleed
__device__ inline void fadeTransparent(float4& p, const float3 visible) {
    p.x = visible.x + (p.x - visible.x) * p.w;
    p.y = visible.y + (p.y - visible.y) * p.w;
    p.z = visible.z + (p.z - visible.z) * p.w;
}

__device__ inline void fadeTransparent(float4& a, float4& b, float4& c, float4& d, const float3 visible) {
    if (fminf(fmin3(a.w, b.w, c.w), d.w) >= 1.0f)
        return;
    fadeTransparent(a, visible);
    fadeTransparent(b, visible);
    fadeTransparent(c, visible);
    fadeTransparent(d, visible);
}

// EASU, adapted from AMD ffx_fsr1.h

__device__ inline void easuSetF(
    float2& dir, float& len, const float2 pp, const bool biS, const bool biT, const bool biU, const bool biV, const float lA, const float lB, const float lC, const float lD, const float lE) {
    float w = 0.0f;
    if (biS)
        w = (1.0f - pp.x) * (1.0f - pp.y);
    else if (biT)
        w = pp.x * (1.0f - pp.y);
    else if (biU)
        w = (1.0f - pp.x) * pp.y;
    else if (biV)
        w = pp.x * pp.y;

    const float dc = lD - lC;
    const float cb = lC - lB;
    float lenX = fmaxf(fabsf(dc), fabsf(cb));
    const float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = lenX > 1e-6f ? saturatef(fabsf(dirX) / lenX) : 0.0f;
    len += (lenX * lenX) * w;

    const float ec = lE - lC;
    const float ca = lC - lA;
    float lenY = fmaxf(fabsf(ec), fabsf(ca));
    const float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = lenY > 1e-6f ? saturatef(fabsf(dirY) / lenY) : 0.0f;
    len += (lenY * lenY) * w;
}

__device__ inline void easuTapF(float3& aC, float& aW, const float2 off, const float2 dir, const float2 len, const float lob, const float clp, const float4 c) {
    const float vx = (off.x * dir.x + off.y * dir.y) * len.x;
    const float vy = (off.x * (-dir.y) + off.y * dir.x) * len.y;
    const float d2 = fminf(vx * vx + vy * vy, clp);

    float wB = (2.0f / 5.0f) * d2 - 1.0f;
    float wA = lob * d2 - 1.0f;
    wB *= wB;
    wA *= wA;
    wB = (25.0f / 16.0f) * wB - (25.0f / 16.0f - 1.0f);
    const float w = wB * wA;

    aC.x += c.x * w;
    aC.y += c.y * w;
    aC.z += c.z * w;
    aW += w;
}

// Pixel is uchar4 for direct output or uint2 (half4) when RCAS follows
template <class Reader, class Pixel>
__global__ void easu_kernel(
    const Reader reader, const float scaleX, const float scaleY, const float offsetX, const float offsetY, Pixel* __restrict__ outBuf, const unsigned int outCols, const unsigned int outRows) {
    const unsigned int ox = blockIdx.x * blockDim.x + threadIdx.x;
    const unsigned int oy = blockIdx.y * blockDim.y + threadIdx.y;
    if (ox >= outCols || oy >= outRows)
        return;

    // keep coords in FP32, FP16 loses subpixel precision past 2048 px
    // floorf handles negative pp at ox=0 or oy=0
    float2 pp = make_float2(static_cast<float>(ox) * scaleX + offsetX, static_cast<float>(oy) * scaleY + offsetY);
    const float2 fp = make_float2(floorf(pp.x), floorf(pp.y));
    pp.x -= fp.x;
    pp.y -= fp.y;

    const int bx = static_cast<int>(fp.x);
    const int by = static_cast<int>(fp.y);

    float4 b = reader.load(bx + 0, by - 1);
    float4 c = reader.load(bx + 1, by - 1);
    float4 e = reader.load(bx - 1, by + 0);
    float4 f = reader.load(bx + 0, by + 0);
    float4 g = reader.load(bx + 1, by + 0);
    float4 h = reader.load(bx + 2, by + 0);
    float4 i = reader.load(bx - 1, by + 1);
    float4 j = reader.load(bx + 0, by + 1);
    float4 k = reader.load(bx + 1, by + 1);
    float4 l = reader.load(bx + 2, by + 1);
    float4 n = reader.load(bx + 0, by + 2);
    float4 o = reader.load(bx + 1, by + 2);

    const float minAlpha = fminf(fmin3(fmin3(b.w, c.w, e.w), fmin3(f.w, g.w, h.w), fmin3(i.w, j.w, k.w)), fmin3(l.w, n.w, o.w));
    if (minAlpha < 1.0f) {
        const float sumW = f.w + g.w + j.w + k.w;
        if (sumW > 0.0f) {
            const float invSum = 1.0f / sumW;
            const float3 visible = make_float3(
                (f.x * f.w + g.x * g.w + j.x * j.w + k.x * k.w) * invSum, (f.y * f.w + g.y * g.w + j.y * j.w + k.y * k.w) * invSum, (f.z * f.w + g.z * g.w + j.z * j.w + k.z * k.w) * invSum);
            fadeTransparent(b, c, e, f, visible);
            fadeTransparent(g, h, i, j, visible);
            fadeTransparent(k, l, n, o, visible);
        }
    }

    auto luma2 = [](const float4 p) { return p.z * 0.5f + (p.x * 0.5f + p.y); };
    const float bL = luma2(b);
    const float cL = luma2(c);
    const float eL = luma2(e);
    const float fL = luma2(f);
    const float gL = luma2(g);
    const float hL = luma2(h);
    const float iL = luma2(i);
    const float jL = luma2(j);
    const float kL = luma2(k);
    const float lL = luma2(l);
    const float nL = luma2(n);
    const float oL = luma2(o);

    float2 dir = make_float2(0.0f, 0.0f);
    float len = 0.0f;
    easuSetF(dir, len, pp, true, false, false, false, bL, eL, fL, gL, jL);
    easuSetF(dir, len, pp, false, true, false, false, cL, fL, gL, hL, kL);
    easuSetF(dir, len, pp, false, false, true, false, fL, iL, jL, kL, nL);
    easuSetF(dir, len, pp, false, false, false, true, gL, jL, kL, lL, oL);

    float dirR = dir.x * dir.x + dir.y * dir.y;
    const bool zro = dirR < (1.0f / 32768.0f);
    dirR = zro ? 1.0f : rsqrtf(dirR);
    dir.x = zro ? 1.0f : dir.x * dirR;
    dir.y = zro ? 0.0f : dir.y * dirR;

    len = len * 0.5f;
    len *= len;

    const float stretch = (dir.x * dir.x + dir.y * dir.y) / fmaxf(fabsf(dir.x), fabsf(dir.y));
    const float2 len2 = make_float2(1.0f + (stretch - 1.0f) * len, 1.0f - 0.5f * len);
    const float lob = 0.5f + ((1.0f / 4.0f - 0.04f) - 0.5f) * len;
    const float clp = 1.0f / lob;

    const float minR = fminf(fminf(f.x, g.x), fminf(j.x, k.x));
    const float minG = fminf(fminf(f.y, g.y), fminf(j.y, k.y));
    const float minB = fminf(fminf(f.z, g.z), fminf(j.z, k.z));
    const float maxR = fmaxf(fmaxf(f.x, g.x), fmaxf(j.x, k.x));
    const float maxG = fmaxf(fmaxf(f.y, g.y), fmaxf(j.y, k.y));
    const float maxB = fmaxf(fmaxf(f.z, g.z), fmaxf(j.z, k.z));

    float3 aC = make_float3(0.0f, 0.0f, 0.0f);
    float aW = 0.0f;
    easuTapF(aC, aW, make_float2(0.0f - pp.x, -1.0f - pp.y), dir, len2, lob, clp, b);
    easuTapF(aC, aW, make_float2(1.0f - pp.x, -1.0f - pp.y), dir, len2, lob, clp, c);
    easuTapF(aC, aW, make_float2(-1.0f - pp.x, 1.0f - pp.y), dir, len2, lob, clp, i);
    easuTapF(aC, aW, make_float2(0.0f - pp.x, 1.0f - pp.y), dir, len2, lob, clp, j);
    easuTapF(aC, aW, make_float2(0.0f - pp.x, 0.0f - pp.y), dir, len2, lob, clp, f);
    easuTapF(aC, aW, make_float2(-1.0f - pp.x, 0.0f - pp.y), dir, len2, lob, clp, e);
    easuTapF(aC, aW, make_float2(1.0f - pp.x, 1.0f - pp.y), dir, len2, lob, clp, k);
    easuTapF(aC, aW, make_float2(2.0f - pp.x, 1.0f - pp.y), dir, len2, lob, clp, l);
    easuTapF(aC, aW, make_float2(2.0f - pp.x, 0.0f - pp.y), dir, len2, lob, clp, h);
    easuTapF(aC, aW, make_float2(1.0f - pp.x, 0.0f - pp.y), dir, len2, lob, clp, g);
    easuTapF(aC, aW, make_float2(1.0f - pp.x, 2.0f - pp.y), dir, len2, lob, clp, o);
    easuTapF(aC, aW, make_float2(0.0f - pp.x, 2.0f - pp.y), dir, len2, lob, clp, n);

    const float invW = fabsf(aW) > 1e-6f ? (1.0f / aW) : 0.0f;
    const float outR = fminf(maxR, fmaxf(minR, aC.x * invW));
    const float outG = fminf(maxG, fmaxf(minG, aC.y * invW));
    const float outB = fminf(maxB, fmaxf(minB, aC.z * invW));

    const float topA = f.w + (g.w - f.w) * pp.x;
    const float botA = j.w + (k.w - j.w) * pp.x;
    const float outA = topA + (botA - topA) * pp.y;

    Pixel& out = outBuf[static_cast<size_t>(oy) * outCols + ox];
    if constexpr (std::is_same_v<Pixel, uint2>)
        out = packHalf4(outR, outG, outB, outA);
    else
        out = float4ToUchar4(outR, outG, outB, outA);
}

// RCAS, adapted from AMD ffx_fsr1.h

template <bool Denoise>
__device__ inline uchar4 rcasResolve(const float3 e, const float3 b, const float3 d, const float3 f, const float3 h, const float sharpness, const unsigned char alphaOut) {
    const float mn4R = fminf(fmin3(b.x, d.x, f.x), h.x);
    const float mn4G = fminf(fmin3(b.y, d.y, f.y), h.y);
    const float mn4B = fminf(fmin3(b.z, d.z, f.z), h.z);
    const float mx4R = fmaxf(fmax3(b.x, d.x, f.x), h.x);
    const float mx4G = fmaxf(fmax3(b.y, d.y, f.y), h.y);
    const float mx4B = fmaxf(fmax3(b.z, d.z, f.z), h.z);

    // guard 0/0 on pure black or pure white neighborhoods
    const float hitMinR = (mx4R > 1e-5f) ? (fminf(mn4R, e.x) / (4.0f * mx4R)) : 0.0f;
    const float hitMinG = (mx4G > 1e-5f) ? (fminf(mn4G, e.y) / (4.0f * mx4G)) : 0.0f;
    const float hitMinB = (mx4B > 1e-5f) ? (fminf(mn4B, e.z) / (4.0f * mx4B)) : 0.0f;

    const float hitMaxR = (mn4R < (1.0f - 1e-5f)) ? ((1.0f - fmaxf(mx4R, e.x)) / (4.0f * mn4R - 4.0f)) : 0.0f;
    const float hitMaxG = (mn4G < (1.0f - 1e-5f)) ? ((1.0f - fmaxf(mx4G, e.y)) / (4.0f * mn4G - 4.0f)) : 0.0f;
    const float hitMaxB = (mn4B < (1.0f - 1e-5f)) ? ((1.0f - fmaxf(mx4B, e.z)) / (4.0f * mn4B - 4.0f)) : 0.0f;

    const float lobeR = fmaxf(-hitMinR, hitMaxR);
    const float lobeG = fmaxf(-hitMinG, hitMaxG);
    const float lobeB = fmaxf(-hitMinB, hitMaxB);

    constexpr float FSR_RCAS_LIMIT = 0.25f - (1.0f / 16.0f);
    const float maxLobeRGB = fminf(fmax3(lobeR, lobeG, lobeB), 0.0f);
    float lobe = fmaxf(-FSR_RCAS_LIMIT, maxLobeRGB) * sharpness;

    if constexpr (Denoise) {
        const float bL = b.z * 0.5f + (b.x * 0.5f + b.y);
        const float dL = d.z * 0.5f + (d.x * 0.5f + d.y);
        const float eL = e.z * 0.5f + (e.x * 0.5f + e.y);
        const float fL = f.z * 0.5f + (f.x * 0.5f + f.y);
        const float hL = h.z * 0.5f + (h.x * 0.5f + h.y);
        const float hiL = fmaxf(fmax3(bL, dL, eL), fmaxf(fL, hL));
        const float loL = fminf(fmin3(bL, dL, eL), fminf(fL, hL));
        const float rangeL = hiL - loL;
        float nz = 0.25f * (bL + dL + fL + hL) - eL;
        nz = (rangeL > 1e-5f) ? saturatef(fabsf(nz) / rangeL) : 0.0f;
        lobe *= (-0.5f * nz + 1.0f);
    }

    const float rcpL = 1.0f / (4.0f * lobe + 1.0f);
    const float outR = (lobe * (b.x + d.x + f.x + h.x) + e.x) * rcpL;
    const float outG = (lobe * (b.y + d.y + f.y + h.y) + e.y) * rcpL;
    const float outB = (lobe * (b.z + d.z + f.z + h.z) + e.z) * rcpL;
    return float3AlphaToUchar4(outR, outG, outB, alphaOut);
}

template <class Reader, int RadiusSpec, bool Denoise>
__global__ void rcas_kernel(const Reader reader, const float sharpness, const int radius, uchar4* __restrict__ outBuf, const unsigned int cols, const unsigned int rows) {
    const unsigned int x = blockIdx.x * blockDim.x + threadIdx.x;
    const unsigned int y = blockIdx.y * blockDim.y + threadIdx.y;
    if (x >= cols || y >= rows)
        return;

    const int ix = static_cast<int>(x);
    const int iy = static_cast<int>(y);

    unsigned char alphaOut = 255;
    const float4 e4 = reader.loadCenter(ix, iy, alphaOut);
    const float3 e = make_float3(e4.x, e4.y, e4.z);

    float3 b, d, f, h;
    if constexpr (RadiusSpec == 1) {
        float4 b4 = reader.load(ix, iy - 1);
        float4 d4 = reader.load(ix - 1, iy);
        float4 f4 = reader.load(ix + 1, iy);
        float4 h4 = reader.load(ix, iy + 1);
        fadeTransparent(b4, d4, f4, h4, e);
        b = make_float3(b4.x, b4.y, b4.z);
        d = make_float3(d4.x, d4.y, d4.z);
        f = make_float3(f4.x, f4.y, f4.z);
        h = make_float3(h4.x, h4.y, h4.z);
    } else {
        b = make_float3(0.0f, 0.0f, 0.0f);
        d = make_float3(0.0f, 0.0f, 0.0f);
        f = make_float3(0.0f, 0.0f, 0.0f);
        h = make_float3(0.0f, 0.0f, 0.0f);
        for (int k = 1; k <= radius; ++k) {
            float4 bk = reader.load(ix, iy - k);
            float4 dk = reader.load(ix - k, iy);
            float4 fk = reader.load(ix + k, iy);
            float4 hk = reader.load(ix, iy + k);
            fadeTransparent(bk, dk, fk, hk, e);
            b.x += bk.x;
            b.y += bk.y;
            b.z += bk.z;
            d.x += dk.x;
            d.y += dk.y;
            d.z += dk.z;
            f.x += fk.x;
            f.y += fk.y;
            f.z += fk.z;
            h.x += hk.x;
            h.y += hk.y;
            h.z += hk.z;
        }
        const float invR = 1.0f / static_cast<float>(radius);
        b.x *= invR;
        b.y *= invR;
        b.z *= invR;
        d.x *= invR;
        d.y *= invR;
        d.z *= invR;
        f.x *= invR;
        f.y *= invR;
        f.z *= invR;
        h.x *= invR;
        h.y *= invR;
        h.z *= invR;
    }

    outBuf[static_cast<size_t>(y) * cols + x] = rcasResolve<Denoise>(e, b, d, f, h, sharpness, alphaOut);
}
