// =============================================================================
//  GrassGreen 5.0 -- !vd++! GPU Backend (Direct3D 11 / OpenGL 3.3+)
//  Analytical Pixel SDF Primitives + Hyprland-style Dual Kawase Frosted Blur
//  Low-RAM footprint, WDA_NONE screenshot-visible capture, cached blur passes
// =============================================================================
#include "media/gui_engine.h"
#include "baremetal/GrassHAL.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#include <d3d11.h>
#include <dxgi.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <d3dcommon.h>
#if defined(_MSC_VER)
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")
#endif
#else
#include <dlfcn.h>
#include <GL/gl.h>
#endif

namespace {

constexpr int kMaxKawaseLevels = 6;

inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline int clampi(int v, int lo, int hi) {
    return std::max(lo, std::min(hi, v));
}

inline void colorref_to_float4(COLORREF c, float alpha, float out[4]) {
    out[0] = (float)GetRValue(c) / 255.0f;
    out[1] = (float)GetGValue(c) / 255.0f;
    out[2] = (float)GetBValue(c) / 255.0f;
    out[3] = alpha;
}

inline uint64_t fnv1a_bytes(uint64_t h, const void* data, size_t len) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

template <typename T>
inline uint64_t fnv1a_val(uint64_t h, const T& v) {
    return fnv1a_bytes(h, &v, sizeof(T));
}

inline uint64_t fnv1a_wstr(uint64_t h, const std::wstring& s) {
    uint64_t len = (uint64_t)s.size();
    h = fnv1a_val(h, len);
    if (!s.empty()) h = fnv1a_bytes(h, s.data(), s.size() * sizeof(wchar_t));
    return h;
}

inline uint64_t fnv1a_str(uint64_t h, const std::string& s) {
    uint64_t len = (uint64_t)s.size();
    h = fnv1a_val(h, len);
    if (!s.empty()) h = fnv1a_bytes(h, s.data(), s.size());
    return h;
}

static uint64_t compute_overlay_slice_hash(
    const GuiRenderState& state, const size_t* indices, size_t count,
    bool include_header, bool include_tooltip
) {
    uint64_t h = 14695981039346656037ULL;
    h = fnv1a_val(h, state.width);
    h = fnv1a_val(h, state.height);
    h = fnv1a_val(h, state.app_border_radius);
    h = fnv1a_val(h, count);
    h = fnv1a_val(h, include_header);
    h = fnv1a_val(h, include_tooltip);
    if (include_header) {
        h = fnv1a_val(h, state.is_modern_frameless);
        h = fnv1a_val(h, state.header_style);
        h = fnv1a_val(h, state.header_bar_height);
        h = fnv1a_val(h, state.header_txt_color);
        h = fnv1a_val(h, state.header_buttons_offset);
        h = fnv1a_val(h, state.is_maximized);
        h = fnv1a_str(h, state.header_buttons_mode);
        h = fnv1a_str(h, state.header_buttons_pos);
        h = fnv1a_str(h, state.header_title_align);
        h = fnv1a_wstr(h, state.window_title);
        bool in_hdr = state.is_modern_frameless && state.header_style != HeaderStyle::None &&
                      state.cursor_y >= 0 && state.cursor_y < state.header_bar_height;
        h = fnv1a_val(h, in_hdr);
        if (in_hdr) {
            h = fnv1a_val(h, state.cursor_x);
            h = fnv1a_val(h, state.cursor_y);
        }
    }
    h = fnv1a_str(h, state.active_tab);
    if (include_tooltip) {
        h = fnv1a_wstr(h, state.hovered_tooltip);
        if (!state.hovered_tooltip.empty()) {
            h = fnv1a_val(h, state.tooltip_x);
            h = fnv1a_val(h, state.tooltip_y);
        }
        h = fnv1a_val(h, state.gui_located_mode);
        if (state.gui_located_mode) {
            h = fnv1a_val(h, state.inspector_hovered_idx);
            h = fnv1a_val(h, state.inspector_selected_idx);
            h = fnv1a_val(h, state.inspector_drag_mode);
            h = fnv1a_val(h, state.inspector_active_handle);
            h = fnv1a_val(h, state.inspector_snap_active);
            h = fnv1a_val(h, state.inspector_alt_passthrough);
            h = fnv1a_str(h, state.inspector_toast_text);
            h = fnv1a_val(h, (int)std::lround(state.inspector_toast_alpha * 100.0f));
            if (state.inspector_snap_lines) {
                h = fnv1a_val(h, state.inspector_snap_lines->size());
                for (const auto& sl : *state.inspector_snap_lines) {
                    h = fnv1a_val(h, sl.vertical);
                    h = fnv1a_val(h, sl.pos);
                    h = fnv1a_val(h, sl.start);
                    h = fnv1a_val(h, sl.end);
                }
            }
            if (state.elements) {
                for (const auto& el : *state.elements) {
                    h = fnv1a_val(h, el.x);
                    h = fnv1a_val(h, el.y);
                    h = fnv1a_val(h, el.w);
                    h = fnv1a_val(h, el.h);
                    h = fnv1a_val(h, el.z_index);
                    h = fnv1a_val(h, el.inspector_modified);
                    h = fnv1a_str(h, el.id);
                    h = fnv1a_str(h, el.type);
                }
            }
        }
    }
    int caret_step = (int)(std::sin(state.caret_pulse_phase) * 8.0f);
    if (state.elements && indices && count > 0) {
        for (size_t i = 0; i < count; ++i) {
            size_t idx = indices[i];
            if (idx >= state.elements->size()) continue;
            const auto& el = (*state.elements)[idx];
            if (!GrassGUI::is_element_visible_in_state(el, state.active_tab)) continue;
            h = fnv1a_val(h, idx);
            h = fnv1a_str(h, el.type);
            h = fnv1a_wstr(h, el.text);
            h = fnv1a_wstr(h, el.placeholder);
            h = fnv1a_wstr(h, el.media_path);
            h = fnv1a_val(h, el.x);
            h = fnv1a_val(h, el.y);
            h = fnv1a_val(h, el.w);
            h = fnv1a_val(h, el.h);
            h = fnv1a_val(h, el.f_size);
            h = fnv1a_val(h, el.font_bold);
            h = fnv1a_val(h, el.txt_color);
            h = fnv1a_val(h, el.align);
            h = fnv1a_val(h, el.pad);
            h = fnv1a_val(h, el.alpha);
            h = fnv1a_val(h, el.is_pressed);
            h = fnv1a_val(h, el.is_focused);
            if (el.is_focused) {
                h = fnv1a_val(h, el.caret_pos);
                h = fnv1a_val(h, caret_step);
            }
            h = fnv1a_val(h, el.is_checked);
            h = fnv1a_val(h, el.progress_val);
            h = fnv1a_val(h, el.list_selected_idx);
            h = fnv1a_val(h, el.list_scroll_y);
            h = fnv1a_val(h, (int)std::lround((el.rot_x + el.cur_tilt_x) * 20.0f));
            h = fnv1a_val(h, (int)std::lround((el.rot_y + el.cur_tilt_y) * 20.0f));
            h = fnv1a_val(h, (int)std::lround(el.rot_z * 20.0f));
            h = fnv1a_val(h, (int)std::lround(el.depth_z * 4.0f));
            h = fnv1a_val(h, (int)std::lround(el.perspective));
            uint64_t lsz = (uint64_t)el.list_items.size();
            h = fnv1a_val(h, lsz);
            for (const auto& li : el.list_items) h = fnv1a_wstr(h, li);
        }
    }
    return h;
}

} // namespace

#if defined(_WIN32)

// =============================================================================
//  WINDOWS IMPLEMENTATION: Direct3D 11 + DWM + Scoped Low-RAM Backdrop Capture
// =============================================================================

namespace {

static const char* kVdppHlslSource = R"HLSL(
cbuffer QuadCB : register(b0) {
    float4 g_viewport;    // xy = width, height; zw = 1/width, 1/height
    float4 g_rect;        // xy = left, top (px); zw = width, height (px)
    float4 g_expand;      // xy = expandX, expandY (px); z = radius (px); w = borderWidth (px)
    float4 g_color1;      // rgba
    float4 g_color2;      // rgba
    float4 g_borderColor; // rgba
    float4 g_shadowColor; // rgba
    float4 g_glowColor;   // rgba
    float4 g_effects;     // x = shadowBlur, y = glowRadius, z = gradAngleRad, w = mode (0=SDF, 1=Glass, 2=Blit, 3=Circle)
    float4 g_blurParams;  // x = vibrancy, y = noise, z = texelSizeX, w = texelSizeY
    float4 g_kawase;      // x = offset, y = useMask, z = seed, w = extraAlpha (<0 => DWM Acrylic tint/noise pass)
    float4 g_uvScale;     // xy = activeW/texW, activeH/texH; zw = maxU, maxV clamp
    float4 g_xform25d;    // x = rotXrad, y = rotYrad, z = rotZrad, w = perspDist
    float4 g_pivot25d;    // x = pivX, y = pivY, z = depthZ, w = enable25D (>0.5)
    float4 g_glassHighlight; // rgb = highlightColor, w = innerHighlightStrength
    float4 g_capRect;     // xy = capOrigin (px), zw = 1/capW, 1/capH (0 if full viewport)
    float4 g_glassExtra;  // x = preset (1=Frosted..11=DepthLayered), y = noiseScale, z = luminosityOpacity, w = reserved
    float4 g_liquidParams;// x = refractionStrength, y = edgeThickness, z = chromaticAberration, w = specularIntensity
    float4 g_mousePos;    // xy = cursorPos (px), zw = timeSec, reserved
    float4 g_fluteParams; // x = fluteFrequency, y = fluteAmplitude, z = fluteAngleRad, w = reserved
    float4 g_glassPack2;  // x = thawRadius, y = crtCurvature, z = hexScale, w = parallaxDepth
};

Texture2D    g_tex0 : register(t0);
SamplerState g_samp : register(s0);

struct VSOut {
    float4 pos       : SV_POSITION;
    float2 uv        : TEXCOORD0;
    float2 pixelPos  : TEXCOORD1;
    float2 localPos  : TEXCOORD2;
};

VSOut VS_Fullscreen(uint vid : SV_VertexID) {
    VSOut o;
    float2 uv = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f, 0.0f, 1.0f);
    o.uv = uv;
    o.pixelPos = uv * g_viewport.xy;
    o.localPos = o.pixelPos - (g_rect.xy + g_rect.zw * 0.5f);
    return o;
}

VSOut VS_Quad(uint vid : SV_VertexID) {
    static const float2 kCorners[4] = {
        float2(0.0f, 0.0f),
        float2(1.0f, 0.0f),
        float2(0.0f, 1.0f),
        float2(1.0f, 1.0f)
    };
    float2 c = kCorners[vid & 3];
    float2 exOrigin = g_rect.xy - g_expand.xy;
    float2 exSize   = g_rect.zw + g_expand.xy * 2.0f;
    float2 px = exOrigin + c * exSize;

    VSOut o;
    if (g_pivot25d.w > 0.5f) {
        float2 piv = g_pivot25d.xy;
        float dx = px.x - piv.x;
        float dy = px.y - piv.y;
        float cz = cos(g_xform25d.z), sz = sin(g_xform25d.z);
        float x1 = dx * cz - dy * sz;
        float y1 = dx * sz + dy * cz;
        float cy = cos(g_xform25d.y), sy = sin(g_xform25d.y);
        float x2 = x1 * cy;
        float y2 = y1;
        float z2 = -x1 * sy;
        float cx = cos(g_xform25d.x), sx = sin(g_xform25d.x);
        float x3 = x2;
        float y3 = y2 * cx - z2 * sx;
        float z3 = y2 * sx + z2 * cx + g_pivot25d.z;
        float D = max(120.0f, g_xform25d.w);
        float w_clip = max(0.05f, (D - z3) / D);
        float ndc_piv_x = piv.x * g_viewport.z * 2.0f - 1.0f;
        float ndc_piv_y = 1.0f - piv.y * g_viewport.w * 2.0f;
        o.pos = float4(
            ndc_piv_x * w_clip + x3 * g_viewport.z * 2.0f,
            ndc_piv_y * w_clip - y3 * g_viewport.w * 2.0f,
            0.5f * w_clip,
            w_clip
        );
    } else {
        float2 ndc = float2(px.x * g_viewport.z * 2.0f - 1.0f, 1.0f - px.y * g_viewport.w * 2.0f);
        o.pos = float4(ndc, 0.0f, 1.0f);
    }
    o.uv = (g_uvScale.x > 0.0f && g_kawase.y > 1.5f) ? c : (px * g_viewport.zw);
    o.pixelPos = px;
    o.localPos = px - (g_rect.xy + g_rect.zw * 0.5f);
    return o;
}

float sdRoundedBox(float2 p, float2 halfSize, float r) {
    float rr = min(r, min(halfSize.x, halfSize.y));
    float2 q = abs(p) - halfSize + rr;
    return min(max(q.x, q.y), 0.0f) + length(max(q, 0.0f)) - rr;
}

float hash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float2 hash22(float2 p) {
    float3 p3 = frac(float3(p.xyx) * float3(0.1031f, 0.1030f, 0.0973f));
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.xx + p3.yz) * p3.zy);
}

float2 mapUV(float2 uv) {
    float2 sc = (g_uvScale.x > 0.0f) ? g_uvScale.xy : float2(1.0f, 1.0f);
    float2 mx = (g_uvScale.z > 0.0f) ? g_uvScale.zw : float2(1.0f, 1.0f);
    return clamp(uv * sc, float2(0.0f, 0.0f), mx);
}

float2 pxToGlassUV(float2 px) {
    if (g_capRect.z > 0.0f) {
        return mapUV(saturate((px - g_capRect.xy) * g_capRect.zw));
    }
    return mapUV(saturate(px * g_viewport.zw));
}

float4 PS_KawaseDown(VSOut input) : SV_TARGET {
    float2 uv = input.uv * ((g_uvScale.x > 0.0f) ? g_uvScale.xy : float2(1.0f, 1.0f));
    float2 mx = (g_uvScale.z > 0.0f) ? g_uvScale.zw : float2(1.0f, 1.0f);
    float2 hp = g_blurParams.zw * g_kawase.x;
    float4 sum = g_tex0.Sample(g_samp, clamp(uv, 0.0f, mx)) * 4.0f;
    sum += g_tex0.Sample(g_samp, clamp(uv - hp, 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + hp, 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(hp.x, -hp.y), 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(-hp.x, hp.y), 0.0f, mx));
    return sum * 0.125f;
}

float4 PS_KawaseUp(VSOut input) : SV_TARGET {
    float2 uv = input.uv * ((g_uvScale.x > 0.0f) ? g_uvScale.xy : float2(1.0f, 1.0f));
    float2 mx = (g_uvScale.z > 0.0f) ? g_uvScale.zw : float2(1.0f, 1.0f);
    float2 hp = g_blurParams.zw * g_kawase.x;
    float4 sum = 0.0f;
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(-hp.x * 2.0f, 0.0f), 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(-hp.x, hp.y), 0.0f, mx)) * 2.0f;
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(0.0f, hp.y * 2.0f), 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(hp.x, hp.y), 0.0f, mx)) * 2.0f;
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(hp.x * 2.0f, 0.0f), 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(hp.x, -hp.y), 0.0f, mx)) * 2.0f;
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(0.0f, -hp.y * 2.0f), 0.0f, mx));
    sum += g_tex0.Sample(g_samp, clamp(uv + float2(-hp.x, -hp.y), 0.0f, mx)) * 2.0f;
    return sum / 12.0f;
}

float4 PS_GlassComposite(VSOut input) : SV_TARGET {
    float noiseScale = max(0.5f, g_glassExtra.y);
    float2 noiseCoord = floor(input.pos.xy / noiseScale);

    if (g_kawase.w < 0.0f) {
        // Hardware DWM Acrylic mode: translucent premultiplied tint + subtle procedural noise
        float3 col = g_color1.rgb;
        float a = saturate(g_color1.a);
        if (g_blurParams.y > 0.0001f) {
            float n = (hash12(noiseCoord + g_kawase.z) - 0.5f) * g_blurParams.y;
            col = saturate(col + n);
        }
        return float4(col * a, a);
    }

    float maskAlpha = 1.0f;
    float d_sdf = -10.0f;
    float2 hs = g_rect.zw * 0.5f;
    if (g_kawase.y > 0.5f) {
        d_sdf = sdRoundedBox(input.localPos, hs, g_expand.z);
        maskAlpha = 1.0f - smoothstep(-0.75f, 0.75f, d_sdf);
        if (maskAlpha <= 0.001f) discard;
    }

    float2 screenPx = (g_pivot25d.w > 0.5f) ? input.pos.xy : input.pixelPos;
    int presetId = (int)(g_glassExtra.x + 0.5f);
    bool isMica = (presetId == 4);
    bool isSmoked = (presetId == 5);
    bool isFluted = (presetId == 6) && (g_kawase.y > 0.5f);
    bool isPrism = (presetId == 7) && (g_kawase.y > 0.5f);
    bool isLiquid = (presetId == 3) && (g_kawase.y > 0.5f);
    bool isFrostbite = (presetId == 8) && (g_kawase.y > 0.5f);
    bool isCrt = (presetId == 9) && (g_kawase.y > 0.5f);
    bool isHexMesh = (presetId == 10) && (g_kawase.y > 0.5f);
    bool isDepthLayered = (presetId == 11) && (g_kawase.y > 0.5f);
    bool isBevelPreset = isLiquid || isPrism;
    float2 grad2 = float2(0.0f, 0.0f);
    float bevelProfile = 0.0f;
    float3 surfN = float3(0.0f, 0.0f, 1.0f);
    float edgeThick = max(2.0f, g_liquidParams.y);
    if (isBevelPreset) {
        float rr = min(g_expand.z, min(hs.x, hs.y));
        float2 b = hs - rr;
        float2 q = abs(input.localPos) - b;
        float2 sgn = float2(input.localPos.x >= 0.0f ? 1.0f : -1.0f, input.localPos.y >= 0.0f ? 1.0f : -1.0f);
        if (q.x > 0.0f && q.y > 0.0f) {
            float lenQ = max(0.0001f, length(q));
            grad2 = sgn * (q / lenQ);
        } else {
            float wDiag = saturate(0.5f + (q.x - q.y) * 0.25f);
            float2 gRaw = sgn * float2(wDiag, 1.0f - wDiag);
            grad2 = gRaw / max(0.0001f, length(gRaw));
        }
        float distIn = max(0.0f, -d_sdf);
        float t = saturate(distIn / edgeThick);
        float oneMinusT = 1.0f - t;
        bevelProfile = oneMinusT * oneMinusT;
        float tilt = bevelProfile * 0.88f;
        surfN = normalize(float3(grad2 * tilt, sqrt(max(0.06f, 1.0f - tilt * tilt * 0.85f))));
    }

    float2 sampleUV;
    if (g_pivot25d.w > 0.5f) {
        sampleUV = (g_capRect.z > 0.0f)
            ? mapUV((input.pos.xy - g_capRect.xy) * g_capRect.zw)
            : mapUV(input.pos.xy * g_viewport.zw);
    } else {
        sampleUV = (g_capRect.z > 0.0f)
            ? mapUV((input.pixelPos - g_capRect.xy) * g_capRect.zw)
            : mapUV(input.uv);
    }

    float flutePhase = 0.0f;
    float frostAmount = 0.0f;
    float frostRidge = 0.0f;
    float frostThaw = 0.0f;
    float crtR2 = 0.0f;
    float crtCurv = clamp((g_glassPack2.y > 0.001f) ? g_glassPack2.y : 0.18f, 0.0f, 1.0f);
    float depthInnerRim = 0.0f;
    bool hasCursor = (g_mousePos.x > -5000.0f && g_mousePos.y > -5000.0f);
    float4 sampled;
    if (isFluted) {
        float fluteFreq = max(1.0f, g_fluteParams.x);
        float fluteAmp = max(0.0f, g_fluteParams.y);
        float ca = cos(g_fluteParams.z);
        float sa = sin(g_fluteParams.z);
        float uFlute = (input.localPos.x * ca + input.localPos.y * sa) / max(1.0f, g_rect.z) + 0.5f;
        flutePhase = uFlute * fluteFreq * 6.2831853f;
        float shiftPx = sin(flutePhase) * fluteAmp * 18.0f;
        float2 refractPxPos = screenPx - float2(ca, sa) * shiftPx;
        sampled = g_tex0.Sample(g_samp, pxToGlassUV(refractPxPos));
    } else if (isFrostbite) {
        float distIn = max(0.0f, -d_sdf);
        float frostDepth = max(24.0f, min(hs.x, hs.y) * 0.65f);
        float edgeBand = max(0.16f, 1.0f - smoothstep(0.0f, frostDepth, distIn));
        float thawRad = max(8.0f, (g_glassPack2.x > 0.01f) ? g_glassPack2.x : 95.0f);
        if (hasCursor) {
            float dCur = length(screenPx - g_mousePos.xy);
            frostThaw = 1.0f - smoothstep(thawRad * 0.25f, thawRad, dCur);
        }
        frostAmount = saturate(edgeBand * (1.0f - frostThaw * 0.96f));

        float2 vp = screenPx / 18.0f;
        float2 ip = floor(vp);
        float2 fp = frac(vp);
        float f1 = 10.0f, f2 = 10.0f;
        float2 cellVec = float2(0.0f, 0.0f);
        [unroll] for (int oy = -1; oy <= 1; ++oy) {
            [unroll] for (int ox = -1; ox <= 1; ++ox) {
                float2 nb = float2((float)ox, (float)oy);
                float2 seed = hash22(ip + nb);
                float2 diff = nb + seed - fp;
                float dd = length(diff);
                if (dd < f1) { f2 = f1; f1 = dd; cellVec = diff; }
                else if (dd < f2) { f2 = dd; }
            }
        }
        float ridge1 = 1.0f - smoothstep(0.0f, 0.16f, f2 - f1);
        float2 vp2 = vp * 2.3f + float2(3.7f, 1.9f);
        float2 ip2 = floor(vp2);
        float2 fp2 = frac(vp2);
        float f1b = 10.0f, f2b = 10.0f;
        [unroll] for (int oy2 = -1; oy2 <= 1; ++oy2) {
            [unroll] for (int ox2 = -1; ox2 <= 1; ++ox2) {
                float2 nb2 = float2((float)ox2, (float)oy2);
                float2 seed2 = hash22(ip2 + nb2);
                float dd2 = length(nb2 + seed2 - fp2);
                if (dd2 < f1b) { f2b = f1b; f1b = dd2; }
                else if (dd2 < f2b) { f2b = dd2; }
            }
        }
        float ridge2 = 1.0f - smoothstep(0.0f, 0.18f, f2b - f1b);
        frostRidge = saturate(ridge1 * 0.72f + ridge2 * 0.45f);

        float2 iceDir = cellVec / max(0.001f, length(cellVec));
        float frostRefr = (g_liquidParams.x > 0.001f) ? g_liquidParams.x : 0.28f;
        float2 iceShift = iceDir * (frostAmount * (0.45f + 0.55f * frostRidge) * frostRefr * 14.0f);
        sampled = g_tex0.Sample(g_samp, pxToGlassUV(screenPx + iceShift));
    } else if (isCrt) {
        float2 normLocal = input.localPos / max(hs, float2(1.0f, 1.0f));
        crtR2 = dot(normLocal, normLocal);
        float2 ctrPx = g_rect.xy + hs;
        float2 distPx = ctrPx + input.localPos * (1.0f + crtCurv * crtR2 * 0.35f);
        float dispPx = crtCurv * crtR2 * 2.5f;
        float4 sR = g_tex0.Sample(g_samp, pxToGlassUV(distPx + float2(normLocal.x * dispPx, 0.0f)));
        float4 sG = g_tex0.Sample(g_samp, pxToGlassUV(distPx));
        float4 sB = g_tex0.Sample(g_samp, pxToGlassUV(distPx - float2(normLocal.x * dispPx, 0.0f)));
        sampled = float4(sR.r, sG.g, sB.b, sG.a);
    } else if (isDepthLayered) {
        float depthPar = max(0.0f, (g_glassPack2.w > 0.001f) ? g_glassPack2.w : 14.0f);
        float2 viewOff = hasCursor
            ? clamp((g_mousePos.xy - (g_rect.xy + hs)) / max(hs, float2(1.0f, 1.0f)), float2(-1.5f, -1.5f), float2(1.5f, 1.5f))
            : float2(0.25f, -0.25f);
        float4 sDeep = g_tex0.Sample(g_samp, pxToGlassUV(screenPx - viewOff * depthPar));
        float4 sMid = g_tex0.Sample(g_samp, pxToGlassUV(screenPx - viewOff * (depthPar * 0.45f)));
        sampled = lerp(sDeep, sMid, 0.28f);
        float dInner = sdRoundedBox(input.localPos + viewOff * (depthPar * 0.35f), max(float2(1.0f, 1.0f), hs - 3.0f), max(0.0f, g_expand.z - 3.0f));
        depthInnerRim = exp(-abs(dInner) * 0.45f);
    } else if (isBevelPreset && bevelProfile > 0.0005f) {
        float refractPx = bevelProfile * max(0.0f, g_liquidParams.x) * edgeThick * 1.45f;
        float2 refractPxPos = screenPx - grad2 * refractPx;
        float disp = max(0.0f, g_liquidParams.z);
        if (disp > 0.0001f) {
            float dispMult = isPrism ? 10.0f : 8.0f;
            float2 dispPx = grad2 * (bevelProfile * disp * edgeThick * dispMult);
            float4 sR = g_tex0.Sample(g_samp, pxToGlassUV(refractPxPos + dispPx));
            float4 sG = g_tex0.Sample(g_samp, pxToGlassUV(refractPxPos));
            float4 sB = g_tex0.Sample(g_samp, pxToGlassUV(refractPxPos - dispPx));
            sampled = float4(sR.r, sG.g, sB.b, sG.a);
        } else {
            sampled = g_tex0.Sample(g_samp, pxToGlassUV(refractPxPos));
        }
    } else {
        sampled = g_tex0.Sample(g_samp, sampleUV);
    }
    float3 col = sampled.rgb;

    float luma = dot(col, float3(0.2126f, 0.7152f, 0.0722f));
    col = saturate(lerp(float3(luma, luma, luma), col, g_blurParams.x));
    float outA = saturate(max(sampled.a, g_color1.a));

    if (presetId == 2 || isMica || g_glassExtra.z > 0.001f) {
        float lumOp = saturate(g_glassExtra.z);
        if (lumOp > 0.001f) {
            float tintLuma = dot(g_color1.rgb, float3(0.2126f, 0.7152f, 0.0722f));
            float targetLum = lerp(0.22f, 0.78f, tintLuma);
            float3 lumBalanced = lerp(col, float3(targetLum, targetLum, targetLum) * outA, 0.45f);
            col = lerp(col, lumBalanced, lumOp);
        }
    }

    float effTintA = isFrostbite ? (g_color1.a * (1.0f - frostThaw * 0.78f)) : g_color1.a;
    col = lerp(col, g_color1.rgb * outA, effTintA);

    if (isFrostbite) {
        float vein = frostRidge * frostAmount;
        float sparkle = pow(frostRidge, 3.0f) * frostAmount;
        col = saturate(col + (float3(0.32f, 0.40f, 0.46f) * vein + float3(0.28f, 0.34f, 0.38f) * sparkle) * outA);
    } else if (isCrt) {
        float scanline = 0.78f + 0.22f * sin(screenPx.y * 3.14159265f);
        float subX = fmod(floor(screenPx.x), 3.0f);
        if (subX < 0.0f) subX += 3.0f;
        float3 grille = (subX < 0.5f) ? float3(1.16f, 0.88f, 0.88f)
                      : ((subX < 1.5f) ? float3(0.88f, 1.16f, 0.88f) : float3(0.88f, 0.88f, 1.16f));
        float vig = clamp(1.0f - crtR2 * (0.28f + crtCurv * 0.45f), 0.35f, 1.0f);
        col = saturate(col * scanline * grille * vig);
    } else if (isHexMesh) {
        float hexSc = max(4.0f, (g_glassPack2.z > 0.01f) ? g_glassPack2.z : 16.0f);
        float hexSpec = max(0.0f, (g_liquidParams.w > 0.001f) ? g_liquidParams.w : 0.85f);
        float2 hp = screenPx / hexSc;
        float2 hr = float2(1.0f, 1.7320508f);
        float2 hh = hr * 0.5f;
        float2 ha = hp - hr * floor(hp / hr) - hh;
        float2 hb = (hp - hh) - hr * floor((hp - hh) / hr) - hh;
        float2 gv = (dot(ha, ha) < dot(hb, hb)) ? ha : hb;
        float2 cellId = hp - gv;
        float2 cellCenterPx = cellId * hexSc;
        float hexDist = max(abs(gv.x), abs(gv.x) * 0.5f + abs(gv.y) * 0.8660254f);
        float hexBorder = smoothstep(0.41f, 0.49f, hexDist);
        float hexFill = 1.0f - smoothstep(0.35f, 0.48f, hexDist);
        float hexProx = 0.0f;
        float hexShimmer = 0.0f;
        if (hasCursor) {
            float dc = length(cellCenterPx - g_mousePos.xy);
            hexProx = exp(-(dc * dc) / (2.0f * 110.0f * 110.0f));
            float ch = hash12(floor(cellId * 2.0f + 0.5f));
            hexShimmer = 0.5f + 0.5f * sin(ch * 6.2831853f + dc * 0.035f);
        }
        float3 techCol = lerp(float3(0.22f, 0.78f, 1.0f), float3(0.55f, 0.45f, 1.0f), hexShimmer);
        float tot = hexBorder * 0.14f + hexBorder * hexProx * 0.85f * hexSpec + hexFill * hexProx * 0.24f * hexSpec;
        col = saturate(col + techCol * (tot * outA));
    } else if (isDepthLayered) {
        float depthSpec = max(0.0f, (g_liquidParams.w > 0.001f) ? g_liquidParams.w : 0.80f);
        float caust = depthInnerRim * 0.34f * depthSpec;
        col = saturate(col + g_glassHighlight.rgb * (caust * outA));
    }

    if (g_blurParams.y > 0.0001f) {
        float n = (hash12(noiseCoord + g_kawase.z) - 0.5f) * g_blurParams.y;
        col = saturate(col + n * outA);
    }

    if (g_kawase.y > 0.5f) {
        if (isBevelPreset) {
            float specStr = max(0.0f, g_liquidParams.w);
            if (specStr > 0.001f) {
                float3 V = float3(0.0f, 0.0f, 1.0f);
                float ndv = saturate(surfN.z);
                float edgeFresnel = bevelProfile * (0.28f + 0.72f * pow(1.0f - ndv, 2.2f));
                float3 L_studio = normalize(float3(-0.45f, -0.75f, 0.48f));
                float3 H_studio = normalize(L_studio + V);
                float specStudio = pow(saturate(dot(surfN, H_studio)), 34.0f) * bevelProfile;

                float3 lightVec = float3(g_mousePos.xy - screenPx, 140.0f);
                float lightDist = length(lightVec);
                float3 L_mouse = lightVec / max(1.0f, lightDist);
                float3 H_mouse = normalize(L_mouse + V);
                float specBevel = pow(saturate(dot(surfN, H_mouse)), 26.0f) * bevelProfile;
                float cursorProx = exp(-(lightDist * lightDist) / (2.0f * 155.0f * 155.0f));
                float surfaceSheen = pow(saturate(dot(surfN, H_mouse)), 12.0f) * cursorProx * 0.22f;

                float specTotal = specStr * (specBevel * 0.95f + edgeFresnel * 0.40f + specStudio * 0.34f + surfaceSheen);
                col = saturate(col + g_glassHighlight.rgb * specTotal * outA);

                if (isPrism && bevelProfile > 0.001f) {
                    float2 mDir = g_mousePos.xy - screenPx;
                    float mLen = max(1.0f, length(mDir));
                    float specAngle = dot(grad2, mDir / mLen) * 3.1415926f + bevelProfile * 4.5f + mLen * 0.015f;
                    float3 rainbow = 0.5f + 0.5f * cos(specAngle + float3(0.0f, 2.094395f, 4.188790f));
                    float iridStr = specStr * bevelProfile * (0.30f + 0.55f * cursorProx + 0.35f * specBevel);
                    col = saturate(col + rainbow * (iridStr * 0.65f * outA));
                }
            }
            if (g_glassHighlight.w > 0.001f) {
                float localYNorm = input.localPos.y / max(1.0f, hs.y);
                float rim = exp(min(0.0f, d_sdf) * 0.85f);
                float dirFactor = clamp(0.60f - 0.55f * localYNorm, 0.08f, 1.0f);
                float hlA = min(0.65f, saturate(g_glassHighlight.w * rim * dirFactor * 0.45f));
                col = lerp(col, g_glassHighlight.rgb * outA, hlA);
            }
        } else if (isFluted) {
            float crest = pow(saturate(0.5f + 0.5f * cos(flutePhase)), 8.0f);
            float valley = pow(saturate(0.5f - 0.5f * cos(flutePhase)), 6.0f);
            float ribSpec = max(0.0f, g_liquidParams.w) * crest * 0.32f;
            col = saturate(col * (1.0f - valley * 0.08f) + g_glassHighlight.rgb * (ribSpec * outA));
            if (g_glassHighlight.w > 0.001f) {
                float localYNorm = input.localPos.y / max(1.0f, hs.y);
                float dirFactor = clamp(0.68f - 0.56f * localYNorm, 0.10f, 1.0f);
                float rim = exp(min(0.0f, d_sdf) * 0.65f);
                float sheenH = max(12.0f, min(g_rect.w * 0.42f, 44.0f));
                float topSheen = saturate(1.0f - (input.pixelPos.y - g_rect.y) / sheenH);
                float hlA = min(0.80f, saturate(g_glassHighlight.w * (rim * dirFactor * 0.65f + topSheen * topSheen * 0.14f)));
                col = lerp(col, g_glassHighlight.rgb * outA, hlA);
            }
        } else if (g_glassHighlight.w > 0.001f) {
            if (isSmoked) {
                float localXNorm = input.localPos.x / max(1.0f, hs.x);
                float localYNorm = input.localPos.y / max(1.0f, hs.y);
                float sharpDir = clamp(0.85f - 0.65f * localYNorm - 0.32f * localXNorm, 0.05f, 1.0f);
                float sharpRim = exp(min(0.0f, d_sdf) * 1.45f);
                float specBoost = 0.55f + 0.45f * clamp(g_liquidParams.w, 0.0f, 1.5f);
                float sheenH = max(12.0f, min(g_rect.w * 0.42f, 44.0f));
                float topSheen = saturate(1.0f - (input.pixelPos.y - g_rect.y) / sheenH);
                float hlA = min(0.95f, saturate(g_glassHighlight.w * sharpRim * sharpDir * specBoost * 0.92f + topSheen * topSheen * 0.08f));
                col = lerp(col, g_glassHighlight.rgb * outA, hlA);
            } else if (presetId == 2 || isMica) {
                float localXNorm = input.localPos.x / max(1.0f, hs.x);
                float localYNorm = input.localPos.y / max(1.0f, hs.y);
                float topLeftFactor = clamp(0.72f - 0.50f * localYNorm - 0.24f * localXNorm, 0.12f, 1.0f);
                float rim = exp(min(0.0f, d_sdf) * 0.55f);
                float sheenH = max(14.0f, min(g_rect.w * 0.45f, 48.0f));
                float topSheen = saturate(1.0f - (input.pixelPos.y - g_rect.y) / sheenH);
                float leftSheenW = max(12.0f, min(g_rect.z * 0.25f, 32.0f));
                float leftSheen = saturate(1.0f - (input.pixelPos.x - g_rect.x) / leftSheenW);
                float hlA = min(0.90f, saturate(g_glassHighlight.w * (rim * topLeftFactor * 0.85f + topSheen * topSheen * 0.16f + leftSheen * leftSheen * 0.08f)));
                col = lerp(col, g_glassHighlight.rgb * outA, hlA);
            } else {
                float localYNorm = input.localPos.y / max(1.0f, hs.y);
                float dirFactor = clamp(0.68f - 0.56f * localYNorm, 0.10f, 1.0f);
                float rim = exp(min(0.0f, d_sdf) * 0.65f);
                float sheenH = max(12.0f, min(g_rect.w * 0.42f, 44.0f));
                float topSheen = saturate(1.0f - (input.pixelPos.y - g_rect.y) / sheenH);
                float hlA = min(0.85f, saturate(g_glassHighlight.w * (rim * dirFactor * 0.72f + topSheen * topSheen * 0.14f)));
                col = lerp(col, g_glassHighlight.rgb * outA, hlA);
            }
        }
        if (g_expand.w > 0.01f && g_borderColor.a > 0.001f) {
            float bMask = smoothstep(-0.75f, 0.75f, d_sdf + g_expand.w) * maskAlpha;
            col = lerp(col, g_borderColor.rgb * outA, bMask * g_borderColor.a);
        }
    }

    return float4(col, outA * maskAlpha * g_kawase.w);
}

float4 PS_SdfRect(VSOut input) : SV_TARGET {
    float2 hs = g_rect.zw * 0.5f;

    if (g_effects.w > 2.5f) {
        float d = length(input.localPos) - hs.x;
        float a = (1.0f - smoothstep(-1.0f, 1.0f, d)) * g_color1.a;
        return float4(g_color1.rgb, a);
    }

    float d = sdRoundedBox(input.localPos, hs, g_expand.z);
    float fillMask = 1.0f - smoothstep(-0.75f, 0.75f, d);

    float2 dir = float2(cos(g_effects.z), sin(g_effects.z));
    float span = max(1.0f, abs(hs.x * dir.x) + abs(hs.y * dir.y));
    float gradT = saturate(dot(input.localPos, dir) / (span * 2.0f) + 0.5f);
    float4 fillCol = lerp(g_color1, g_color2, gradT);

    float bw = g_expand.w;
    float4 innerCol = fillCol;
    if (bw > 0.01f && g_borderColor.a > 0.001f) {
        float bDist = d + bw;
        float bMask = smoothstep(-0.75f, 0.75f, bDist) * fillMask;
        innerCol.rgb = lerp(fillCol.rgb, g_borderColor.rgb, bMask * g_borderColor.a);
        innerCol.a = max(fillCol.a, g_borderColor.a * bMask);
    }

    float4 outCol = float4(0.0f, 0.0f, 0.0f, 0.0f);
    if (g_effects.x > 0.5f && g_shadowColor.a > 0.001f) {
        float2 shadowOff = float2(0.0f, g_effects.x * 0.35f);
        float ds = sdRoundedBox(input.localPos - shadowOff, hs, g_expand.z);
        float shAlpha = (1.0f - smoothstep(0.0f, g_effects.x * 1.4f, ds)) * g_shadowColor.a * 0.65f;
        shAlpha *= (1.0f - fillMask);
        outCol.rgb = g_shadowColor.rgb;
        outCol.a = shAlpha;
    }

    if (g_effects.y > 0.5f && g_glowColor.a > 0.001f) {
        float glAlpha = exp(-max(0.0f, d) / max(1.0f, g_effects.y * 0.45f)) * g_glowColor.a * 0.65f;
        glAlpha *= (1.0f - fillMask);
        outCol.rgb = lerp(outCol.rgb, g_glowColor.rgb, saturate(glAlpha / max(0.001f, outCol.a + glAlpha)));
        outCol.a = saturate(outCol.a + glAlpha);
    }

    float finalFillA = innerCol.a * fillMask;
    float3 finalRgb = lerp(outCol.rgb, innerCol.rgb, finalFillA);
    float finalA = saturate(outCol.a * (1.0f - finalFillA) + finalFillA);
    if (finalA <= 0.001f) discard;
    return float4(finalRgb, finalA);
}

float4 PS_TextureBlit(VSOut input) : SV_TARGET {
    return g_tex0.Sample(g_samp, mapUV(input.uv));
}

float4 PS_TextureBlitRounded(VSOut input) : SV_TARGET {
    float4 c = g_tex0.Sample(g_samp, mapUV(input.uv));
    float r = g_expand.z;
    float mask = 1.0f;
    if (r > 0.5f) {
        float2 hs = g_rect.zw * 0.5f;
        float d = sdRoundedBox(input.localPos, hs, r);
        mask = 1.0f - smoothstep(-0.75f, 0.75f, d);
    }
    if (mask <= 0.001f) discard;
    return float4(c.rgb, c.a * mask);
}

float4 PS_WindowMask(VSOut input) : SV_TARGET {
    float4 c = g_tex0.Sample(g_samp, mapUV(input.uv));
    float r = g_expand.z;
    float mask = 1.0f;
    if (r > 0.5f) {
        float2 hs = g_rect.zw * 0.5f;
        float d = sdRoundedBox(input.localPos, hs, r);
        mask = 1.0f - smoothstep(-0.75f, 0.75f, d);
    }
    if (mask <= 0.001f) discard;
    float outA = (g_kawase.x > 0.5f) ? 1.0f : saturate(c.a);
    return float4(c.rgb * mask, outA * mask);
}
)HLSL";

static constexpr GUID kIID_ID3D11Texture2D    = { 0x6f15aaf2, 0xd208, 0x4e89, { 0x9a, 0xb4, 0x48, 0x95, 0x35, 0xd3, 0x4f, 0x9c } };
static constexpr GUID kIID_IDXGIDevice        = { 0x54ec77fa, 0x1377, 0x44e6, { 0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c } };
static constexpr GUID kIID_IDXGIAdapter       = { 0x2411e7e1, 0x12ac, 0x4ccf, { 0xbd, 0x14, 0x97, 0x98, 0xe8, 0x53, 0x4d, 0xc0 } };
static constexpr GUID kIID_IDXGIFactory2      = { 0x50c83a1c, 0xe072, 0x4c48, { 0x87, 0xb0, 0x36, 0x30, 0xfa, 0x36, 0xa6, 0xd0 } };
static constexpr GUID kIID_IDCompositionDevice= { 0xc37ea93a, 0xe7aa, 0x450d, { 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3 } };

struct alignas(16) QuadConstants {
    float viewport[4];
    float rect[4];
    float expand[4];
    float color1[4];
    float color2[4];
    float borderColor[4];
    float shadowColor[4];
    float glowColor[4];
    float effects[4];
    float blurParams[4];
    float kawase[4];
    float uvScale[4];
    float xform25d[4];
    float pivot25d[4];
    float glassHighlight[4];
    float capRect[4];
    float glassExtra[4];
    float liquidParams[4];
    float mousePos[4];
    float fluteParams[4];
    float glassPack2[4];
};

static const char* kScene3DHlslSource = R"HLSL(
cbuffer Scene3DCB : register(b0) {
    row_major float4x4 g_model;
    row_major float4x4 g_mvp;
    row_major float4x4 g_lightMvp;
    float4 g_camPos;
    float4 g_sunDir;
    float4 g_sunColor;
    float4 g_ambColor;
    float4 g_baseColor;
    float4 g_emitColor;
    float4 g_pbrParams;
    float4 g_fogParams;
    float4 g_fogRange;
    float4 g_lightCount;
    float4 g_pointPosRange[8];
    float4 g_pointColorInt[8];
};

Texture2D    g_albedoTex : register(t0);
Texture2D    g_shadowTex : register(t1);
SamplerState g_samp3d    : register(s0);

struct VSIn3D {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float2 uv     : TEXCOORD0;
};

struct VSOut3D {
    float4 clipPos   : SV_POSITION;
    float3 worldPos  : TEXCOORD0;
    float3 worldNorm : TEXCOORD1;
    float2 uv        : TEXCOORD2;
    float4 lightPos  : TEXCOORD3;
};

VSOut3D VS_Scene3D(VSIn3D input) {
    VSOut3D o;
    float4 wp = mul(g_model, float4(input.pos, 1.0f));
    o.worldPos = wp.xyz;
    o.worldNorm = normalize(mul((float3x3)g_model, input.normal));
    o.uv = input.uv;
    o.clipPos = mul(g_mvp, float4(input.pos, 1.0f));
    o.lightPos = mul(g_lightMvp, wp);
    return o;
}

float4 VS_Shadow3D(VSIn3D input) : SV_POSITION {
    return mul(g_lightMvp, mul(g_model, float4(input.pos, 1.0f)));
}

float calcShadow(float4 lp, float ndotl) {
    if (g_sunDir.w < 0.5f) return 1.0f;
    float3 proj = lp.xyz / max(0.0001f, lp.w);
    float2 suv = float2(proj.x * 0.5f + 0.5f, 0.5f - proj.y * 0.5f);
    if (suv.x < 0.0f || suv.x > 1.0f || suv.y < 0.0f || suv.y > 1.0f || proj.z > 1.0f) return 1.0f;
    float bias = max(0.0015f, 0.005f * (1.0f - ndotl));
    float vis = 0.0f;
    float texel = 1.0f / 1024.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            float d = g_shadowTex.SampleLevel(g_samp3d, suv + float2(x, y) * texel, 0).r;
            vis += ((proj.z - bias) <= d) ? 1.0f : 0.25f;
        }
    }
    return vis / 9.0f;
}

float4 PS_Scene3D(VSOut3D input) : SV_TARGET {
    float3 N = normalize(input.worldNorm);
    float3 V = normalize(g_camPos.xyz - input.worldPos);

    float4 albedo = g_baseColor;
    if (g_pbrParams.z > 0.5f) {
        albedo *= g_albedoTex.Sample(g_samp3d, input.uv);
    }

    float metal = saturate(g_pbrParams.x);
    float rough = clamp(g_pbrParams.y, 0.05f, 1.0f);
    float shininess = lerp(128.0f, 6.0f, rough);
    float specStrength = lerp(0.25f, 1.0f, metal);
    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo.rgb, metal);

    float3 lit = albedo.rgb * g_ambColor.rgb * g_ambColor.w;

    // Directional Sun
    float3 Ls = normalize(-g_sunDir.xyz);
    float NdotLs = max(dot(N, Ls), 0.0f);
    if (NdotLs > 0.0f) {
        float sh = calcShadow(input.lightPos, NdotLs);
        float3 Hs = normalize(Ls + V);
        float spec = pow(max(dot(N, Hs), 0.0f), shininess) * specStrength;
        float3 diff = albedo.rgb * (1.0f - metal * 0.65f);
        lit += (diff * NdotLs + F0 * spec) * g_sunColor.rgb * g_sunColor.w * sh;
    }

    // Up to 8 Point Lights
    int nLights = (int)g_lightCount.x;
    [loop]
    for (int i = 0; i < nLights; ++i) {
        float3 delta = g_pointPosRange[i].xyz - input.worldPos;
        float dist = length(delta);
        float range = max(0.1f, g_pointPosRange[i].w);
        if (dist < range) {
            float att = saturate(1.0f - (dist / range));
            att = att * att;
            float3 L = delta / max(0.0001f, dist);
            float NdotL = max(dot(N, L), 0.0f);
            float3 H = normalize(L + V);
            float spec = pow(max(dot(N, H), 0.0f), shininess) * specStrength;
            float3 lc = g_pointColorInt[i].rgb * g_pointColorInt[i].w * att;
            lit += (albedo.rgb * (1.0f - metal * 0.65f) * NdotL + F0 * spec) * lc;
        }
    }

    lit += g_emitColor.rgb * g_emitColor.w;

    float outA = albedo.a;
    if (g_pbrParams.w > 0.5f) {
        float fresnel = pow(1.0f - saturate(dot(N, V)), g_fogRange.w);
        lit = lerp(lit, lit + float3(0.45f, 0.65f, 0.85f), fresnel * 0.65f);
        outA = saturate(g_fogRange.z + fresnel * 0.45f);
    }

    if (g_fogParams.w > 0.5f) {
        float camDist = length(g_camPos.xyz - input.worldPos);
        float fogT = saturate((camDist - g_fogRange.x) / max(0.1f, g_fogRange.y - g_fogRange.x));
        lit = lerp(lit, g_fogParams.rgb, fogT);
    }

    return float4(saturate(lit), outA);
}
)HLSL";

struct alignas(16) Scene3DCB {
    Mat4f model;
    Mat4f mvp;
    Mat4f lightMvp;
    float camPos[4];
    float sunDir[4];
    float sunColor[4];
    float ambColor[4];
    float baseColor[4];
    float emitColor[4];
    float pbrParams[4];
    float fogParams[4];
    float fogRange[4];
    float lightCount[4];
    float pointPosRange[8][4];
    float pointColorInt[8][4];
};

struct UI25DPassParams {
    bool active = false;
    float rotX = 0.0f;
    float rotY = 0.0f;
    float rotZ = 0.0f;
    float persp = 900.0f;
    float pivX = 0.0f;
    float pivY = 0.0f;
    float depthZ = 0.0f;
};

inline int align_up(int v, int a) {
    return ((std::max(1, v) + a - 1) / a) * a;
}

template <typename T>
inline void safe_release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

struct RenderTargetTex {
    ID3D11Texture2D* tex = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    int w = 0;
    int h = 0;

    void release() {
        safe_release(srv);
        safe_release(rtv);
        safe_release(tex);
        w = 0;
        h = 0;
    }

    bool ensure_aligned(ID3D11Device* dev, int reqW, int reqH, bool forceExact = false, DXGI_FORMAT fmt = DXGI_FORMAT_B8G8R8A8_UNORM) {
        int aw = align_up(reqW, 128);
        int ah = align_up(reqH, 128);
        if (tex && !forceExact && reqW <= w && reqH <= h) return true;
        if (tex && w == aw && h == ah) return true;
        return ensure(dev, aw, ah, fmt);
    }

    bool ensure(ID3D11Device* dev, int width, int height, DXGI_FORMAT fmt = DXGI_FORMAT_B8G8R8A8_UNORM) {
        width = std::max(1, width);
        height = std::max(1, height);
        if (tex && w == width && h == height) return true;
        release();
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = (UINT)width;
        td.Height = (UINT)height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex))) return false;
        if (FAILED(dev->CreateRenderTargetView(tex, nullptr, &rtv))) { release(); return false; }
        if (FAILED(dev->CreateShaderResourceView(tex, nullptr, &srv))) { release(); return false; }
        w = width;
        h = height;
        return true;
    }
};

} // namespace

struct GpuVdppRenderer::Impl {
    HWND hwnd = nullptr;
    int width = 0;
    int height = 0;
    bool initialized = false;

    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    IDXGISwapChain1* swapChain1 = nullptr;
    IDXGIDevice* dxgiDevice = nullptr;
    IDXGIFactory2* dxgiFactory2 = nullptr;
    IDCompositionDevice* dcompDevice = nullptr;
    IDCompositionTarget* dcompTarget = nullptr;
    IDCompositionVisual* dcompVisual = nullptr;
    bool usingDirectComp = false;

    ID3D11VertexShader* vsFullscreen = nullptr;
    ID3D11VertexShader* vsQuad = nullptr;
    ID3D11PixelShader* psKawaseDown = nullptr;
    ID3D11PixelShader* psKawaseUp = nullptr;
    ID3D11PixelShader* psGlass = nullptr;
    ID3D11PixelShader* psSdfRect = nullptr;
    ID3D11PixelShader* psBlit = nullptr;
    ID3D11PixelShader* psBlitRounded = nullptr;
    ID3D11PixelShader* psWindowMask = nullptr;

    // 3D Pipeline resources (D3D11 Scene3D)
    ID3D11VertexShader* vsScene3D = nullptr;
    ID3D11PixelShader* psScene3D = nullptr;
    ID3D11VertexShader* vsShadow3D = nullptr;
    ID3D11InputLayout* inputLayout3D = nullptr;
    ID3D11Buffer* cbScene3D = nullptr;
    ID3D11RasterizerState* rasterWireframe = nullptr;
    ID3D11DepthStencilState* dsEnabled = nullptr;
    ID3D11DepthStencilState* dsReadOnly = nullptr;
    ID3D11DepthStencilState* dsDisabled = nullptr;
    ID3D11Texture2D* shadowTex = nullptr;
    ID3D11DepthStencilView* shadowDSV = nullptr;
    ID3D11ShaderResourceView* shadowSRV = nullptr;

    struct SceneRT3D {
        RenderTargetTex color;
        ID3D11Texture2D* depthTex = nullptr;
        ID3D11DepthStencilView* dsv = nullptr;
        int dw = 0, dh = 0;
        void release() {
            color.release();
            if (dsv) { dsv->Release(); dsv = nullptr; }
            if (depthTex) { depthTex->Release(); depthTex = nullptr; }
            dw = dh = 0;
        }
        bool ensure(ID3D11Device* dev, int w, int h, ID3D11DeviceContext* ctx = nullptr) {
            int tw = std::max(1, w);
            int th = std::max(1, h);
            if (color.tex && color.rtv && color.srv && depthTex && dsv &&
                color.w == tw && color.h == th && dw == tw && dh == th) {
                return true;
            }
            if (ctx) {
                ctx->OMSetRenderTargets(0, nullptr, nullptr);
            }
            release();
            if (!color.ensure(dev, tw, th)) {
                release();
                return false;
            }
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = (UINT)color.w;
            td.Height = (UINT)color.h;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &depthTex))) {
                release();
                return false;
            }
            if (FAILED(dev->CreateDepthStencilView(depthTex, nullptr, &dsv))) {
                release();
                return false;
            }
            dw = color.w;
            dh = color.h;
            return (color.rtv != nullptr && dsv != nullptr);
        }
    };
    struct GpuMesh3D {
        ID3D11Buffer* vb = nullptr;
        ID3D11Buffer* ib = nullptr;
        UINT indexCount = 0;
        void release() {
            if (vb) { vb->Release(); vb = nullptr; }
            if (ib) { ib->Release(); ib = nullptr; }
            indexCount = 0;
        }
    };
    struct GpuTex3D {
        ID3D11Texture2D* tex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        void release() {
            if (srv) { srv->Release(); srv = nullptr; }
            if (tex) { tex->Release(); tex = nullptr; }
        }
    };
    std::vector<SceneRT3D> scene3dTargets;
    std::unordered_map<std::string, GpuMesh3D> meshGpuCache;
    std::unordered_map<std::string, GpuTex3D> texGpuCache;

    ID3D11Buffer* constantBuf = nullptr;
    ID3D11SamplerState* linearClampSampler = nullptr;
    ID3D11SamplerState* pointClampSampler = nullptr;
    ID3D11BlendState* blendAlpha = nullptr;
    ID3D11BlendState* blendPremul = nullptr;
    ID3D11RasterizerState* rasterState = nullptr;

    RenderTargetTex sceneTarget;
    RenderTargetTex sceneCopy;      // Allocated lazily ONLY if any element uses backdrop-blur / glass
    RenderTargetTex windowBlurTex;  // Quarter-res cached window blur (W/2 x H/2)
    RenderTargetTex kawaseTargets[kMaxKawaseLevels];

    struct MicaCacheEntryD3D11 {
        RenderTargetTex rt;
        int capX0 = 0, capY0 = 0, capW = 0, capH = 0;
        int activeW = 0, activeH = 0, totalW = 0, totalH = 0;
        float blurRadius = -1.0f;
        int passes = 0;
        uint64_t generation = 0;
        bool valid = false;
    };
    std::unordered_map<std::string, MicaCacheEntryD3D11> micaCache;

    // Hardware DWM Acrylic state (0% CPU, 144/180 Hz native compositor blur)
    bool dwmAcrylicActive = false;
    std::atomic<bool> isResizing{false};
    uint64_t lastAcrylicConfigHash = 0;

    // Fallback dynamic backdrop texture (aligned 128px, Map/WRITE_DISCARD, <= 60 Hz)
    ID3D11Texture2D* backdropTex = nullptr;
    ID3D11ShaderResourceView* backdropSRV = nullptr;
    int backdropW = 0;
    int backdropH = 0;
    bool backdropDirty = true;
    float cachedWinBlurRadius = -1.0f;
    int cachedWinBlurPasses = -1;
    ULONGLONG lastCaptureTick = 0;
    HDC persistentMemDC = nullptr;
    HBITMAP persistentBmp = nullptr;
    void* persistentBits = nullptr;
    int persistentBmpW = 0;
    int persistentBmpH = 0;

    struct OverlaySliceCache {
        ID3D11Texture2D* tex = nullptr;
        ID3D11ShaderResourceView* srv = nullptr;
        int w = 0;
        int h = 0;
        uint64_t hash = 0;
        bool valid = false;

        void release() {
            safe_release(srv);
            safe_release(tex);
            w = 0;
            h = 0;
            hash = 0;
            valid = false;
        }

        bool ensure(ID3D11Device* dev, int cw, int ch) {
            int aw = align_up(cw, 128);
            int ah = align_up(ch, 128);
            if (tex && srv && cw <= w && ch <= h) return true;
            release();
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = (UINT)aw;
            td.Height = (UINT)ah;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex))) return false;
            if (FAILED(dev->CreateShaderResourceView(tex, nullptr, &srv))) { release(); return false; }
            w = aw;
            h = ah;
            valid = false;
            return true;
        }
    };

    // Text/SVG overlay texture + hash cache (aligned 128px, supports layered slicing around glass cards)
    ID3D11Texture2D* overlayTex = nullptr;
    ID3D11ShaderResourceView* overlaySRV = nullptr;
    int overlayW = 0;
    int overlayH = 0;
    uint64_t lastOverlayHash = 0;
    bool hasOverlayHash = false;
    std::vector<OverlaySliceCache> overlaySlices;
    std::vector<uint32_t> tmpOverlayPixels;

    static void set_uv_scale(QuadConstants& qc, int activeW, int activeH, int texW, int texH) {
        float tw = (float)std::max(1, texW);
        float th = (float)std::max(1, texH);
        float aw = (float)std::max(1, activeW);
        float ah = (float)std::max(1, activeH);
        qc.uvScale[0] = aw / tw;
        qc.uvScale[1] = ah / th;
        qc.uvScale[2] = std::max(0.0f, (aw - 0.5f) / tw);
        qc.uvScale[3] = std::max(0.0f, (ah - 0.5f) / th);
    }

    bool sync_dwm_acrylic(bool wantBlur, const GlassBlurParams& blur, COLORREF bgColor) {
        if (!usingDirectComp || !hwnd) {
            dwmAcrylicActive = false;
            return false;
        }
        uint64_t cfgHash = fnv1a_val(14695981039346656037ULL, wantBlur);
        if (wantBlur) {
            cfgHash = fnv1a_val(cfgHash, blur.has_tint);
            cfgHash = fnv1a_val(cfgHash, blur.tint_r);
            cfgHash = fnv1a_val(cfgHash, blur.tint_g);
            cfgHash = fnv1a_val(cfgHash, blur.tint_b);
            cfgHash = fnv1a_val(cfgHash, bgColor);
        }
        if (cfgHash == lastAcrylicConfigHash) {
            return dwmAcrylicActive;
        }
        lastAcrylicConfigHash = cfgHash;

        HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
        if (!hUser32) {
            dwmAcrylicActive = false;
            return false;
        }
        typedef BOOL(WINAPI* SetWindowCompositionAttributeProc)(HWND, void*);
        auto pSetWCA = reinterpret_cast<SetWindowCompositionAttributeProc>(
            reinterpret_cast<void*>(GetProcAddress(hUser32, "SetWindowCompositionAttribute")));
        if (!pSetWCA) {
            dwmAcrylicActive = false;
            return false;
        }

        struct ACCENT_POLICY {
            int AccentState;
            int AccentFlags;
            DWORD GradientColor;
            int AnimationId;
        };
        struct WINDOWCOMPOSITIONATTRIBDATA {
            int Attrib;
            void* pvData;
            SIZE_T cbData;
        };

        ACCENT_POLICY policy = {};
        if (wantBlur) {
            uint8_t r = blur.has_tint ? blur.tint_r : GetRValue(bgColor);
            uint8_t g = blur.has_tint ? blur.tint_g : GetGValue(bgColor);
            uint8_t b = blur.has_tint ? blur.tint_b : GetBValue(bgColor);
            policy.AccentState = 4; // ACCENT_ENABLE_ACRYLICBLURBEHIND
            policy.AccentFlags = 2;
            policy.GradientColor = (0x08u << 24) | ((DWORD)b << 16) | ((DWORD)g << 8) | (DWORD)r;
        } else {
            policy.AccentState = 0; // ACCENT_DISABLED
        }

        WINDOWCOMPOSITIONATTRIBDATA data = { 19 /* WCA_ACCENT_POLICY */, &policy, sizeof(policy) };
        if (pSetWCA(hwnd, &data)) {
            dwmAcrylicActive = wantBlur;
            return dwmAcrylicActive;
        }
        if (wantBlur) {
            policy.AccentState = 3; // ACCENT_ENABLE_BLURBEHIND fallback
            policy.GradientColor = 0;
            if (pSetWCA(hwnd, &data)) {
                dwmAcrylicActive = true;
                return true;
            }
        }
        dwmAcrylicActive = false;
        return false;
    }

    bool compile_shaders() {
        typedef HRESULT(WINAPI* D3DCompileProc)(
            LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
            LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

        HMODULE hCompiler = LoadLibraryW(L"d3dcompiler_47.dll");
        if (!hCompiler) hCompiler = LoadLibraryW(L"d3dcompiler_43.dll");
        if (!hCompiler) return false;

        auto pCompile = reinterpret_cast<D3DCompileProc>(
            reinterpret_cast<void*>(GetProcAddress(hCompiler, "D3DCompile")));
        if (!pCompile) {
            FreeLibrary(hCompiler);
            return false;
        }

        auto compile_src = [&](const char* src, const char* fname, const char* entry, const char* target, ID3DBlob** outBlob) -> bool {
            static constexpr UINT kD3DCompileOptLevel3 = (1u << 15);
            ID3DBlob* errBlob = nullptr;
            HRESULT hr = pCompile(
                src, std::strlen(src),
                fname, nullptr, nullptr,
                entry, target, kD3DCompileOptLevel3, 0,
                outBlob, &errBlob
            );
            if (errBlob) errBlob->Release();
            return SUCCEEDED(hr) && *outBlob != nullptr;
        };
        auto compile = [&](const char* entry, const char* target, ID3DBlob** outBlob) -> bool {
            return compile_src(kVdppHlslSource, "vdpp_shaders.hlsl", entry, target, outBlob);
        };

        bool ok = true;
        ID3DBlob* blob = nullptr;

        if (ok && compile("VS_Fullscreen", "vs_4_0", &blob)) {
            ok = SUCCEEDED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vsFullscreen));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("VS_Quad", "vs_4_0", &blob)) {
            ok = SUCCEEDED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vsQuad));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_KawaseDown", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psKawaseDown));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_KawaseUp", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psKawaseUp));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_GlassComposite", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psGlass));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_SdfRect", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psSdfRect));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_TextureBlit", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psBlit));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_TextureBlitRounded", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psBlitRounded));
            safe_release(blob);
        } else ok = false;

        if (ok && compile("PS_WindowMask", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psWindowMask));
            safe_release(blob);
        } else ok = false;

        if (ok && compile_src(kScene3DHlslSource, "vdpp_3d.hlsl", "VS_Scene3D", "vs_4_0", &blob)) {
            if (SUCCEEDED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vsScene3D))) {
                D3D11_INPUT_ELEMENT_DESC ied[3] = {
                    { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                    { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                    { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 }
                };
                if (FAILED(device->CreateInputLayout(ied, 3, blob->GetBufferPointer(), blob->GetBufferSize(), &inputLayout3D))) {
                    ok = false;
                }
            } else ok = false;
            safe_release(blob);
        } else ok = false;

        if (ok && compile_src(kScene3DHlslSource, "vdpp_3d.hlsl", "PS_Scene3D", "ps_4_0", &blob)) {
            ok = SUCCEEDED(device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &psScene3D));
            safe_release(blob);
        } else ok = false;

        if (ok && compile_src(kScene3DHlslSource, "vdpp_3d.hlsl", "VS_Shadow3D", "vs_4_0", &blob)) {
            ok = SUCCEEDED(device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &vsShadow3D));
            safe_release(blob);
        } else ok = false;

        safe_release(blob);
        // Immediately unload d3dcompiler_47.dll and trim cold pages to save RAM
        FreeLibrary(hCompiler);
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        return ok;
    }

    bool create_pipeline_states() {
        D3D11_BUFFER_DESC cbd = {};
        cbd.ByteWidth = sizeof(QuadConstants);
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&cbd, nullptr, &constantBuf))) return false;

        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(device->CreateSamplerState(&sd, &linearClampSampler))) return false;

        D3D11_SAMPLER_DESC psd = sd;
        psd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        if (FAILED(device->CreateSamplerState(&psd, &pointClampSampler))) return false;

        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(device->CreateBlendState(&bd, &blendAlpha))) return false;

        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        if (FAILED(device->CreateBlendState(&bd, &blendPremul))) return false;

        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        if (FAILED(device->CreateRasterizerState(&rd, &rasterState))) return false;

        D3D11_RASTERIZER_DESC wrd = rd;
        wrd.FillMode = D3D11_FILL_WIREFRAME;
        if (FAILED(device->CreateRasterizerState(&wrd, &rasterWireframe))) return false;

        D3D11_BUFFER_DESC c3d = {};
        c3d.ByteWidth = sizeof(Scene3DCB);
        c3d.Usage = D3D11_USAGE_DYNAMIC;
        c3d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        c3d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(device->CreateBuffer(&c3d, nullptr, &cbScene3D))) return false;

        D3D11_DEPTH_STENCIL_DESC dsd = {};
        dsd.DepthEnable = TRUE;
        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dsEnabled))) return false;
        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dsReadOnly))) return false;
        dsd.DepthEnable = FALSE;
        if (FAILED(device->CreateDepthStencilState(&dsd, &dsDisabled))) return false;

        D3D11_TEXTURE2D_DESC shd = {};
        shd.Width = 1024; shd.Height = 1024;
        shd.MipLevels = 1; shd.ArraySize = 1;
        shd.Format = DXGI_FORMAT_R32_TYPELESS;
        shd.SampleDesc.Count = 1;
        shd.Usage = D3D11_USAGE_DEFAULT;
        shd.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        if (SUCCEEDED(device->CreateTexture2D(&shd, nullptr, &shadowTex)) && shadowTex) {
            D3D11_DEPTH_STENCIL_VIEW_DESC dsvd = {};
            dsvd.Format = DXGI_FORMAT_D32_FLOAT;
            dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
            device->CreateDepthStencilView(shadowTex, &dsvd, &shadowDSV);

            D3D11_SHADER_RESOURCE_VIEW_DESC srvd = {};
            srvd.Format = DXGI_FORMAT_R32_FLOAT;
            srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvd.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(shadowTex, &srvd, &shadowSRV);
        }

        return true;
    }

    bool ensure_targets(int w, int h, bool needWinFallbackBlur, bool needSceneCopy) {
        w = std::max(1, w);
        h = std::max(1, h);
        int aw = align_up(w, 128);
        int ah = align_up(h, 128);
        if (!sceneTarget.ensure_aligned(device, w, h)) return false;

        if (needSceneCopy) {
            if (!sceneCopy.ensure_aligned(device, w, h)) return false;
            if (sceneCopy.w != sceneTarget.w || sceneCopy.h != sceneTarget.h) {
                if (!sceneCopy.ensure(device, sceneTarget.w, sceneTarget.h)) return false;
            }
        }
        if (needWinFallbackBlur || needSceneCopy) {
            int baseW = sceneTarget.w;
            int baseH = sceneTarget.h;
            for (int i = 0; i < kMaxKawaseLevels; ++i) {
                int kw = std::max(1, baseW >> (i + 1));
                int kh = std::max(1, baseH >> (i + 1));
                if (!kawaseTargets[i].ensure(device, kw, kh)) return false;
            }
        }
        if (needWinFallbackBlur) {
            if (!windowBlurTex.ensure(device, std::max(1, sceneTarget.w >> 1), std::max(1, sceneTarget.h >> 1))) return false;
            if (!backdropTex || w > backdropW || h > backdropH) {
                safe_release(backdropSRV);
                safe_release(backdropTex);
                D3D11_TEXTURE2D_DESC td = {};
                td.Width = (UINT)aw;
                td.Height = (UINT)ah;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DYNAMIC;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                if (FAILED(device->CreateTexture2D(&td, nullptr, &backdropTex))) return false;
                if (FAILED(device->CreateShaderResourceView(backdropTex, nullptr, &backdropSRV))) return false;
                backdropW = aw;
                backdropH = ah;
                backdropDirty = true;
            }
        }
        if (!overlayTex || w > overlayW || h > overlayH) {
            safe_release(overlaySRV);
            safe_release(overlayTex);
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = (UINT)aw;
            td.Height = (UINT)ah;
            td.MipLevels = 1;
            td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_DEFAULT;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&td, nullptr, &overlayTex))) return false;
            if (FAILED(device->CreateShaderResourceView(overlayTex, nullptr, &overlaySRV))) return false;
            overlayW = aw;
            overlayH = ah;
            hasOverlayHash = false;
        }
        return true;
    }

    bool ensure_persistent_dib(HDC refDC, int w, int h) {
        int aw = align_up(w, 128);
        int ah = align_up(h, 128);
        if (persistentMemDC && persistentBmp && persistentBits && w <= persistentBmpW && h <= persistentBmpH) {
            return true;
        }
        if (persistentBmp) { DeleteObject(persistentBmp); persistentBmp = nullptr; }
        if (persistentMemDC) { DeleteDC(persistentMemDC); persistentMemDC = nullptr; }
        persistentBits = nullptr;
        persistentBmpW = 0;
        persistentBmpH = 0;

        persistentMemDC = CreateCompatibleDC(refDC);
        if (!persistentMemDC) return false;
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = aw;
        bmi.bmiHeader.biHeight = -ah;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        persistentBmp = CreateDIBSection(persistentMemDC, &bmi, DIB_RGB_COLORS, &persistentBits, NULL, 0);
        if (!persistentBmp || !persistentBits) {
            if (persistentBmp) { DeleteObject(persistentBmp); persistentBmp = nullptr; }
            DeleteDC(persistentMemDC);
            persistentMemDC = nullptr;
            return false;
        }
        SelectObject(persistentMemDC, persistentBmp);
        persistentBmpW = aw;
        persistentBmpH = ah;
        return true;
    }

    void upload_backdrop_rows(const void* srcPixels, int cw, int ch, int srcStrideBytes) {
        if (!backdropTex || !srcPixels) return;
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(context->Map(backdropTex, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            const uint8_t* s = static_cast<const uint8_t*>(srcPixels);
            uint8_t* d = static_cast<uint8_t*>(mapped.pData);
            UINT rowBytes = (UINT)(cw * 4);
            for (int y = 0; y < ch; ++y) {
                std::memcpy(d + (size_t)y * mapped.RowPitch, s + (size_t)y * srcStrideBytes, rowBytes);
            }
            context->Unmap(backdropTex, 0);
        }
    }

    void capture_desktop_backdrop(const GuiRenderState& state) {
        int cw = std::max(1, state.width);
        int ch = std::max(1, state.height);
        if (!backdropTex) return;

        ULONGLONG now = GetTickCount64();
        if (lastCaptureTick != 0 && (now - lastCaptureTick < 16)) {
            return; // Throttle to <= 60 Hz
        }
        lastCaptureTick = now;

        typedef BOOL(WINAPI* SetWindowDisplayAffinityProc)(HWND, DWORD);
        bool was_visible = (IsWindowVisible(hwnd) != FALSE);
        SetWindowDisplayAffinityProc pSetWDA = nullptr;
        bool temporarily_excluded = false;

        if (was_visible) {
            HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
            if (hUser32) {
                pSetWDA = reinterpret_cast<SetWindowDisplayAffinityProc>(
                    reinterpret_cast<void*>(GetProcAddress(hUser32, "SetWindowDisplayAffinity")));
            }
            if (pSetWDA && pSetWDA(hwnd, 0x00000011 /* WDA_EXCLUDEFROMCAPTURE */)) {
                temporarily_excluded = true;
            }
        }

        bool captured = false;
        POINT pt = { 0, 0 };
        ClientToScreen(hwnd, &pt);

        HDC screenDC = GetDC(NULL);
        if (screenDC && (!was_visible || temporarily_excluded)) {
            if (ensure_persistent_dib(screenDC, cw, ch)) {
                if (BitBlt(persistentMemDC, 0, 0, cw, ch, screenDC, pt.x, pt.y, SRCCOPY)) {
                    upload_backdrop_rows(persistentBits, cw, ch, persistentBmpW * 4);
                    captured = true;
                }
            }
        }
        if (screenDC) ReleaseDC(NULL, screenDC);

        // Always keep WDA_NONE (0) so screenshots/OBS capture the window normally
        if (temporarily_excluded && pSetWDA) {
            pSetWDA(hwnd, 0 /* WDA_NONE */);
        }

        if (!captured) {
            HWND hShell = GetShellWindow();
            if (hShell) {
                HDC shDC = GetDC(hShell);
                if (shDC) {
                    if (ensure_persistent_dib(shDC, cw, ch)) {
                        if (BitBlt(persistentMemDC, 0, 0, cw, ch, shDC, pt.x, pt.y, SRCCOPY)) {
                            upload_backdrop_rows(persistentBits, cw, ch, persistentBmpW * 4);
                            captured = true;
                        }
                    }
                    ReleaseDC(hShell, shDC);
                }
            }
        }

        if (!captured) {
            std::vector<uint32_t> fallback((size_t)cw * (size_t)ch);
            int br = GetRValue(state.bg_color);
            int bg = GetGValue(state.bg_color);
            int bb = GetBValue(state.bg_color);
            for (int y = 0; y < ch; ++y) {
                float fy = (float)y / (float)std::max(1, ch - 1);
                for (int x = 0; x < cw; ++x) {
                    float fx = (float)x / (float)std::max(1, cw - 1);
                    float glow1 = std::exp(-((fx - 0.35f) * (fx - 0.35f) + (fy - 0.30f) * (fy - 0.30f)) * 4.5f);
                    float glow2 = std::exp(-((fx - 0.78f) * (fx - 0.78f) + (fy - 0.75f) * (fy - 0.75f)) * 5.0f);
                    int r = clampi((int)(br + 18.0f * glow1 + 12.0f * glow2), 0, 255);
                    int g = clampi((int)(bg + 46.0f * glow1 + 26.0f * glow2), 0, 255);
                    int b = clampi((int)(bb + 38.0f * glow1 + 58.0f * glow2), 0, 255);
                    fallback[(size_t)y * (size_t)cw + (size_t)x] = (0xFFu << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
                }
            }
            upload_backdrop_rows(fallback.data(), cw, ch, cw * 4);
        }

        backdropDirty = false;
    }

    void update_constants(const QuadConstants& qc) {
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(context->Map(constantBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &qc, sizeof(qc));
            context->Unmap(constantBuf, 0);
        }
        context->VSSetConstantBuffers(0, 1, &constantBuf);
        context->PSSetConstantBuffers(0, 1, &constantBuf);
    }

    void set_viewport(int w, int h) {
        D3D11_VIEWPORT vp = {};
        vp.Width = (float)std::max(1, w);
        vp.Height = (float)std::max(1, h);
        vp.MaxDepth = 1.0f;
        context->RSSetViewports(1, &vp);
    }

    // Runs Dual Kawase down+up and outputs to finalTarget (or kawaseTargets[0])
    ID3D11ShaderResourceView* run_dual_kawase(
        ID3D11ShaderResourceView* srcSRV,
        int srcActiveW, int srcActiveH, int srcTexW, int srcTexH,
        float blurRadius, int passes, RenderTargetTex* finalTarget,
        int& outActiveW, int& outActiveH, int& outTexW, int& outTexH
    ) {
        int p = clampi(passes, 1, kMaxKawaseLevels);
        float offset = std::max(0.5f, blurRadius / (float)(p * 3.5f));

        context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        context->VSSetShader(vsFullscreen, nullptr, 0);
        context->PSSetSamplers(0, 1, &linearClampSampler);

        ID3D11ShaderResourceView* curSRV = srcSRV;
        int curAW = srcActiveW;
        int curAH = srcActiveH;
        int curTW = srcTexW;
        int curTH = srcTexH;

        int lvlAW[kMaxKawaseLevels];
        int lvlAH[kMaxKawaseLevels];
        for (int i = 0; i < p; ++i) {
            lvlAW[i] = std::max(1, srcActiveW >> (i + 1));
            lvlAH[i] = std::max(1, srcActiveH >> (i + 1));
        }

        context->PSSetShader(psKawaseDown, nullptr, 0);
        for (int i = 0; i < p; ++i) {
            RenderTargetTex& dst = kawaseTargets[i];
            int dAW = lvlAW[i];
            int dAH = lvlAH[i];
            set_viewport(dAW, dAH);
            context->OMSetRenderTargets(1, &dst.rtv, nullptr);

            QuadConstants qc = {};
            qc.viewport[0] = (float)dAW;
            qc.viewport[1] = (float)dAH;
            qc.viewport[2] = 1.0f / qc.viewport[0];
            qc.viewport[3] = 1.0f / qc.viewport[1];
            qc.blurParams[2] = 1.0f / (float)std::max(1, curTW);
            qc.blurParams[3] = 1.0f / (float)std::max(1, curTH);
            qc.kawase[0] = offset;
            set_uv_scale(qc, curAW, curAH, curTW, curTH);
            update_constants(qc);

            context->PSSetShaderResources(0, 1, &curSRV);
            context->Draw(3, 0);

            ID3D11ShaderResourceView* nullSRV = nullptr;
            context->PSSetShaderResources(0, 1, &nullSRV);
            curSRV = dst.srv;
            curAW = dAW;
            curAH = dAH;
            curTW = dst.w;
            curTH = dst.h;
        }

        if (p == 1 && finalTarget) {
            int fAW = lvlAW[0];
            int fAH = lvlAH[0];
            set_viewport(fAW, fAH);
            context->OMSetRenderTargets(1, &finalTarget->rtv, nullptr);
            QuadConstants qc = {};
            qc.viewport[0] = (float)fAW;
            qc.viewport[1] = (float)fAH;
            qc.viewport[2] = 1.0f / qc.viewport[0];
            qc.viewport[3] = 1.0f / qc.viewport[1];
            qc.blurParams[2] = 1.0f / (float)std::max(1, curTW);
            qc.blurParams[3] = 1.0f / (float)std::max(1, curTH);
            qc.kawase[0] = offset;
            set_uv_scale(qc, curAW, curAH, curTW, curTH);
            update_constants(qc);
            context->PSSetShader(psKawaseUp, nullptr, 0);
            context->PSSetShaderResources(0, 1, &curSRV);
            context->Draw(3, 0);
            ID3D11ShaderResourceView* nullSRV = nullptr;
            context->PSSetShaderResources(0, 1, &nullSRV);
            outActiveW = fAW;
            outActiveH = fAH;
            outTexW = finalTarget->w;
            outTexH = finalTarget->h;
            return finalTarget->srv;
        }

        context->PSSetShader(psKawaseUp, nullptr, 0);
        for (int i = p - 1; i >= 1; --i) {
            RenderTargetTex& dst = (i == 1 && finalTarget) ? *finalTarget : kawaseTargets[i - 1];
            int dAW = lvlAW[i - 1];
            int dAH = lvlAH[i - 1];
            set_viewport(dAW, dAH);
            context->OMSetRenderTargets(1, &dst.rtv, nullptr);

            QuadConstants qc = {};
            qc.viewport[0] = (float)dAW;
            qc.viewport[1] = (float)dAH;
            qc.viewport[2] = 1.0f / qc.viewport[0];
            qc.viewport[3] = 1.0f / qc.viewport[1];
            qc.blurParams[2] = 1.0f / (float)std::max(1, curTW);
            qc.blurParams[3] = 1.0f / (float)std::max(1, curTH);
            qc.kawase[0] = offset;
            set_uv_scale(qc, curAW, curAH, curTW, curTH);
            update_constants(qc);

            context->PSSetShaderResources(0, 1, &curSRV);
            context->Draw(3, 0);

            ID3D11ShaderResourceView* nullSRV = nullptr;
            context->PSSetShaderResources(0, 1, &nullSRV);
            curSRV = dst.srv;
            curAW = dAW;
            curAH = dAH;
            curTW = dst.w;
            curTH = dst.h;
        }
        outActiveW = curAW;
        outActiveH = curAH;
        outTexW = curTW;
        outTexH = curTH;
        return curSRV;
    }

    static void apply_25d_constants(QuadConstants& qc, const UI25DPassParams* xf) {
        if (!xf || !xf->active) return;
        constexpr float kD2R = 3.1415926535f / 180.0f;
        qc.xform25d[0] = xf->rotX * kD2R;
        qc.xform25d[1] = xf->rotY * kD2R;
        qc.xform25d[2] = xf->rotZ * kD2R;
        qc.xform25d[3] = xf->persp;
        qc.pivot25d[0] = xf->pivX;
        qc.pivot25d[1] = xf->pivY;
        qc.pivot25d[2] = xf->depthZ;
        qc.pivot25d[3] = 1.0f;
    }

    void draw_sdf_box(
        float x, float y, float w, float h, float radius,
        const float col1[4], const float col2[4], float gradAngleDeg,
        float borderW, const float borderCol[4],
        float shadowBlur, const float shadowCol[4],
        float glowRad, const float glowCol[4],
        float mode = 0.0f,
        const UI25DPassParams* xf = nullptr,
        int vpW = 0, int vpH = 0
    ) {
        float ex = std::max(2.0f, std::max(shadowBlur * 1.6f, glowRad * 1.6f));
        float vw = (float)(vpW > 0 ? vpW : width);
        float vh = (float)(vpH > 0 ? vpH : height);
        QuadConstants qc = {};
        qc.viewport[0] = vw;
        qc.viewport[1] = vh;
        qc.viewport[2] = 1.0f / std::max(1.0f, vw);
        qc.viewport[3] = 1.0f / std::max(1.0f, vh);
        qc.rect[0] = x;
        qc.rect[1] = y;
        qc.rect[2] = w;
        qc.rect[3] = h;
        qc.expand[0] = ex;
        qc.expand[1] = ex;
        qc.expand[2] = radius;
        qc.expand[3] = borderW;
        std::memcpy(qc.color1, col1, 16);
        std::memcpy(qc.color2, col2, 16);
        std::memcpy(qc.borderColor, borderCol, 16);
        std::memcpy(qc.shadowColor, shadowCol, 16);
        std::memcpy(qc.glowColor, glowCol, 16);
        qc.effects[0] = shadowBlur;
        qc.effects[1] = glowRad;
        qc.effects[2] = gradAngleDeg * (3.14159265f / 180.0f);
        qc.effects[3] = mode;
        apply_25d_constants(qc, xf);
        update_constants(qc);

        context->VSSetShader(vsQuad, nullptr, 0);
        context->PSSetShader(psSdfRect, nullptr, 0);
        context->Draw(4, 0);
    }

    void draw_glass_region(
        ID3D11ShaderResourceView* blurredSRV,
        int texActiveW, int texActiveH, int texTotalW, int texTotalH,
        float x, float y, float w, float h, float radius,
        bool masked, float vibrancy, float noise,
        const float tint[4], float extraAlpha = 1.0f,
        const UI25DPassParams* xf = nullptr,
        const float* borderCol = nullptr, float borderW = 0.0f,
        const float* highlightCol = nullptr, float innerHighlight = 0.0f,
        float capX = 0.0f, float capY = 0.0f, float capW = 0.0f, float capH = 0.0f,
        int glassPreset = 1, float noiseScale = 1.0f, float luminosityOpacity = 0.0f,
        float refractStrength = 0.0f, float edgeThickness = 0.0f,
        float chromaticAberration = 0.0f, float specularIntensity = 0.0f,
        float mouseX = 0.0f, float mouseY = 0.0f, float timeSec = 0.0f,
        float fluteFreq = 0.0f, float fluteAmp = 0.0f, float fluteAngle = 0.0f,
        float thawRadius = 95.0f, float crtCurvature = 0.18f, float hexScale = 16.0f, float parallaxDepth = 14.0f
    ) {
        QuadConstants qc = {};
        qc.viewport[0] = (float)width;
        qc.viewport[1] = (float)height;
        qc.viewport[2] = 1.0f / std::max(1.0f, qc.viewport[0]);
        qc.viewport[3] = 1.0f / std::max(1.0f, qc.viewport[1]);
        qc.rect[0] = x;
        qc.rect[1] = y;
        qc.rect[2] = w;
        qc.rect[3] = h;
        qc.expand[2] = radius;
        qc.expand[3] = borderW;
        std::memcpy(qc.color1, tint, 16);
        if (borderCol) std::memcpy(qc.borderColor, borderCol, 16);
        if (highlightCol) {
            qc.glassHighlight[0] = highlightCol[0];
            qc.glassHighlight[1] = highlightCol[1];
            qc.glassHighlight[2] = highlightCol[2];
        } else {
            qc.glassHighlight[0] = 1.0f;
            qc.glassHighlight[1] = 1.0f;
            qc.glassHighlight[2] = 1.0f;
        }
        qc.glassHighlight[3] = innerHighlight;
        if (capW > 0.5f && capH > 0.5f) {
            qc.capRect[0] = capX;
            qc.capRect[1] = capY;
            qc.capRect[2] = 1.0f / capW;
            qc.capRect[3] = 1.0f / capH;
        }
        qc.blurParams[0] = vibrancy;
        qc.blurParams[1] = noise;
        qc.kawase[1] = masked ? 1.0f : 0.0f;
        qc.kawase[2] = 0.37f;
        qc.kawase[3] = extraAlpha;
        qc.glassExtra[0] = (float)glassPreset;
        qc.glassExtra[1] = std::max(0.5f, noiseScale);
        qc.glassExtra[2] = std::max(0.0f, std::min(1.0f, luminosityOpacity));
        qc.glassExtra[3] = 0.0f;
        qc.liquidParams[0] = std::max(0.0f, refractStrength);
        qc.liquidParams[1] = std::max(0.0f, edgeThickness);
        qc.liquidParams[2] = std::max(0.0f, chromaticAberration);
        qc.liquidParams[3] = std::max(0.0f, specularIntensity);
        qc.mousePos[0] = mouseX;
        qc.mousePos[1] = mouseY;
        qc.mousePos[2] = timeSec;
        qc.mousePos[3] = 0.0f;
        qc.fluteParams[0] = fluteFreq;
        qc.fluteParams[1] = fluteAmp;
        qc.fluteParams[2] = fluteAngle;
        qc.fluteParams[3] = 0.0f;
        qc.glassPack2[0] = thawRadius;
        qc.glassPack2[1] = crtCurvature;
        qc.glassPack2[2] = hexScale;
        qc.glassPack2[3] = parallaxDepth;
        set_uv_scale(qc, texActiveW, texActiveH, texTotalW, texTotalH);
        apply_25d_constants(qc, xf);
        update_constants(qc);

        context->VSSetShader(masked ? vsQuad : vsFullscreen, nullptr, 0);
        context->PSSetShader(psGlass, nullptr, 0);
        context->PSSetSamplers(0, 1, &linearClampSampler);
        context->PSSetShaderResources(0, 1, &blurredSRV);
        context->Draw(masked ? 4 : 3, 0);
        ID3D11ShaderResourceView* nullSRV = nullptr;
        context->PSSetShaderResources(0, 1, &nullSRV);
    }

    void draw_textured_quad_rounded(
        ID3D11ShaderResourceView* srv,
        int texActiveW, int texActiveH, int texTotalW, int texTotalH,
        float x, float y, float w, float h, float radius,
        const UI25DPassParams* xf = nullptr
    ) {
        QuadConstants qc = {};
        qc.viewport[0] = (float)width;
        qc.viewport[1] = (float)height;
        qc.viewport[2] = 1.0f / std::max(1.0f, qc.viewport[0]);
        qc.viewport[3] = 1.0f / std::max(1.0f, qc.viewport[1]);
        qc.rect[0] = x; qc.rect[1] = y; qc.rect[2] = w; qc.rect[3] = h;
        qc.expand[2] = radius;
        qc.kawase[1] = 2.0f; // Signal VS_Quad to output unit [0,1] quad UVs mapped via uvScale
        set_uv_scale(qc, texActiveW, texActiveH, texTotalW, texTotalH);
        apply_25d_constants(qc, xf);
        update_constants(qc);

        context->VSSetShader(vsQuad, nullptr, 0);
        context->PSSetShader(psBlitRounded, nullptr, 0);
        context->PSSetSamplers(0, 1, &linearClampSampler);
        context->PSSetShaderResources(0, 1, &srv);
        context->Draw(4, 0);
        ID3D11ShaderResourceView* nullSRV = nullptr;
        context->PSSetShaderResources(0, 1, &nullSRV);
    }

    GpuMesh3D* get_gpu_mesh(const std::string& kind, const std::string& path) {
        std::string key = (kind == "mesh") ? ("mesh:" + path) : ("prim:" + kind);
        auto it = meshGpuCache.find(key);
        if (it != meshGpuCache.end()) return &it->second;

        const MeshData3D& cpu = GrassGUI::get_or_build_mesh(kind, path);
        if (cpu.vertices.empty() || cpu.indices.empty()) return nullptr;

        GpuMesh3D gm;
        D3D11_BUFFER_DESC vbd = {};
        vbd.ByteWidth = (UINT)(cpu.vertices.size() * sizeof(MeshVertex3D));
        vbd.Usage = D3D11_USAGE_IMMUTABLE;
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vsd = {};
        vsd.pSysMem = cpu.vertices.data();
        if (FAILED(device->CreateBuffer(&vbd, &vsd, &gm.vb))) return nullptr;

        D3D11_BUFFER_DESC ibd = {};
        ibd.ByteWidth = (UINT)(cpu.indices.size() * sizeof(uint32_t));
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA isd = {};
        isd.pSysMem = cpu.indices.data();
        if (FAILED(device->CreateBuffer(&ibd, &isd, &gm.ib))) { gm.release(); return nullptr; }

        gm.indexCount = (UINT)cpu.indices.size();
        meshGpuCache[key] = gm;
        return &meshGpuCache[key];
    }

    ID3D11ShaderResourceView* get_gpu_texture(const std::string& path) {
        if (path.empty()) return nullptr;
        auto it = texGpuCache.find(path);
        if (it != texGpuCache.end()) return it->second.srv;

        GpuTex3D gt;
        int tw = 0, th = 0;
        std::vector<uint32_t> px;
        if (GrassGUI::load_rgba_image(path, tw, th, px) && tw > 0 && th > 0) {
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = (UINT)tw; td.Height = (UINT)th;
            td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            td.SampleDesc.Count = 1;
            td.Usage = D3D11_USAGE_IMMUTABLE;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA sd = {};
            sd.pSysMem = px.data();
            sd.SysMemPitch = (UINT)(tw * 4);
            if (SUCCEEDED(device->CreateTexture2D(&td, &sd, &gt.tex)) && gt.tex) {
                device->CreateShaderResourceView(gt.tex, nullptr, &gt.srv);
            }
        }
        texGpuCache[path] = gt;
        return texGpuCache[path].srv;
    }

    void update_scene3d_cb(const Scene3DCB& cb) {
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(context->Map(cbScene3D, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &cb, sizeof(Scene3DCB));
            context->Unmap(cbScene3D, 0);
        }
    }

    SceneRT3D* render_scene3d_target(int rtSlot, const Scene3DData& sc, int sw, int sh) {
        if (sw <= 0 || sh <= 0) return nullptr;
        if (isResizing.load(std::memory_order_acquire)) return nullptr;
        while ((int)scene3dTargets.size() <= rtSlot) scene3dTargets.emplace_back();
        SceneRT3D& rt = scene3dTargets[rtSlot];
        if (!rt.ensure(device, sw, sh, context)) return nullptr;
        if (!rt.color.rtv || !rt.dsv || rt.color.w != rt.dw || rt.color.h != rt.dh) return nullptr;

        float aspect = (float)sw / (float)sh;
        Mat4f view = GrassGUI::build_view_matrix(sc.camera.pos, sc.camera.look, { 0.0f, 1.0f, 0.0f });
        Mat4f proj = GrassGUI::build_proj_matrix(sc.camera.fov, aspect, sc.camera.near_z, sc.camera.far_z);
        Mat4f vp = GrassGUI::mat4_mul(proj, view);

        float dl = std::sqrt(sc.sun.dir.x * sc.sun.dir.x + sc.sun.dir.y * sc.sun.dir.y + sc.sun.dir.z * sc.sun.dir.z);
        Vec3f sdir = (dl > 1e-5f) ? Vec3f{ sc.sun.dir.x / dl, sc.sun.dir.y / dl, sc.sun.dir.z / dl } : Vec3f{ -0.45f, -1.0f, -0.35f };
        Vec3f sunEye{ -sdir.x * 24.0f, -sdir.y * 24.0f, -sdir.z * 24.0f };
        Mat4f lView = GrassGUI::build_view_matrix(sunEye, { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f });
        Mat4f lProj = GrassGUI::build_ortho_matrix(-14.0f, 14.0f, -14.0f, 14.0f, 1.0f, 65.0f);
        Mat4f lVp = GrassGUI::mat4_mul(lProj, lView);

        auto fill_obj_cb = [&](const Scene3DObject& obj, Scene3DCB& cb) {
            cb = {};
            cb.model = GrassGUI::build_object_matrix(obj);
            cb.mvp = GrassGUI::mat4_mul(vp, cb.model);
            cb.lightMvp = lVp;
            cb.camPos[0] = sc.camera.pos.x; cb.camPos[1] = sc.camera.pos.y; cb.camPos[2] = sc.camera.pos.z;
            cb.sunDir[0] = sdir.x; cb.sunDir[1] = sdir.y; cb.sunDir[2] = sdir.z;
            cb.sunDir[3] = (sc.sun.shadows && shadowSRV != nullptr) ? 1.0f : 0.0f;
            cb.sunColor[0] = sc.sun.r / 255.0f; cb.sunColor[1] = sc.sun.g / 255.0f; cb.sunColor[2] = sc.sun.b / 255.0f;
            cb.sunColor[3] = sc.sun.intensity;
            cb.ambColor[0] = sc.amb_r / 255.0f; cb.ambColor[1] = sc.amb_g / 255.0f; cb.ambColor[2] = sc.amb_b / 255.0f;
            cb.ambColor[3] = sc.amb_intensity;
            cb.baseColor[0] = obj.r / 255.0f; cb.baseColor[1] = obj.g / 255.0f; cb.baseColor[2] = obj.b / 255.0f; cb.baseColor[3] = obj.a / 255.0f;
            cb.emitColor[0] = obj.emit_r / 255.0f; cb.emitColor[1] = obj.emit_g / 255.0f; cb.emitColor[2] = obj.emit_b / 255.0f;
            cb.emitColor[3] = obj.emit_power;
            cb.pbrParams[0] = obj.metal;
            cb.pbrParams[1] = obj.rough;
            cb.pbrParams[2] = (!obj.texture_path.empty() && get_gpu_texture(obj.texture_path) != nullptr) ? 1.0f : 0.0f;
            cb.pbrParams[3] = obj.is_glass3d ? 1.0f : 0.0f;
            cb.fogParams[0] = sc.fog_r / 255.0f; cb.fogParams[1] = sc.fog_g / 255.0f; cb.fogParams[2] = sc.fog_b / 255.0f;
            cb.fogParams[3] = sc.has_fog ? 1.0f : 0.0f;
            cb.fogRange[0] = sc.fog_start; cb.fogRange[1] = sc.fog_end;
            cb.fogRange[2] = obj.glass_opacity; cb.fogRange[3] = obj.glass_ior;
            int nL = std::min(8, (int)sc.lights.size());
            cb.lightCount[0] = (float)nL;
            for (int li = 0; li < nL; ++li) {
                const auto& l = sc.lights[li];
                cb.pointPosRange[li][0] = l.pos.x; cb.pointPosRange[li][1] = l.pos.y; cb.pointPosRange[li][2] = l.pos.z; cb.pointPosRange[li][3] = l.range;
                cb.pointColorInt[li][0] = l.r / 255.0f; cb.pointColorInt[li][1] = l.g / 255.0f; cb.pointColorInt[li][2] = l.b / 255.0f; cb.pointColorInt[li][3] = l.intensity;
            }
        };

        // Pass 1: Optional Directional Shadow Map
        if (sc.sun.shadows && shadowDSV) {
            set_viewport(1024, 1024);
            ID3D11ShaderResourceView* nullSRVs[2] = { nullptr, nullptr };
            context->PSSetShaderResources(0, 2, nullSRVs);
            ID3D11RenderTargetView* nullRTV = nullptr;
            context->OMSetRenderTargets(1, &nullRTV, shadowDSV);
            context->ClearDepthStencilView(shadowDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
            context->OMSetDepthStencilState(dsEnabled, 0);
            context->RSSetState(rasterState);
            context->IASetInputLayout(inputLayout3D);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            context->VSSetShader(vsShadow3D, nullptr, 0);
            context->PSSetShader(nullptr, nullptr, 0);
            context->VSSetConstantBuffers(0, 1, &cbScene3D);

            for (const auto& obj : sc.objects) {
                if (!obj.visible || obj.is_glass3d) continue;
                GpuMesh3D* gm = get_gpu_mesh(obj.kind, obj.mesh_path);
                if (!gm) continue;
                Scene3DCB cb;
                fill_obj_cb(obj, cb);
                update_scene3d_cb(cb);
                UINT stride = sizeof(MeshVertex3D), offset = 0;
                context->IASetVertexBuffers(0, 1, &gm->vb, &stride, &offset);
                context->IASetIndexBuffer(gm->ib, DXGI_FORMAT_R32_UINT, 0);
                context->DrawIndexed(gm->indexCount, 0, 0);
            }
            context->OMSetRenderTargets(0, nullptr, nullptr);
        }

        // Pass 2: Sky background into scene3d RenderTarget
        if (isResizing.load(std::memory_order_acquire) || !rt.color.rtv || !rt.dsv) {
            context->OMSetRenderTargets(0, nullptr, nullptr);
            return nullptr;
        }
        set_viewport(sw, sh);
        context->OMSetRenderTargets(1, &rt.color.rtv, nullptr);
        const float clr[4] = { 0, 0, 0, 1 };
        context->ClearRenderTargetView(rt.color.rtv, clr);
        context->OMSetDepthStencilState(dsDisabled, 0);
        context->OMSetBlendState(blendAlpha, nullptr, 0xFFFFFFFF);
        context->RSSetState(rasterState);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetConstantBuffers(0, 1, &constantBuf);
        context->PSSetConstantBuffers(0, 1, &constantBuf);
        float skyTop[4] = { sc.sky_top_r / 255.0f, sc.sky_top_g / 255.0f, sc.sky_top_b / 255.0f, 1.0f };
        float skyBot[4] = { sc.sky_bot_r / 255.0f, sc.sky_bot_g / 255.0f, sc.sky_bot_b / 255.0f, 1.0f };
        const float z4[4] = { 0, 0, 0, 0 };
        draw_sdf_box(0.0f, 0.0f, (float)sw, (float)sh, 0.0f, skyTop, skyBot, 90.0f, 0.0f, z4, 0.0f, z4, 0.0f, z4, 0.0f, nullptr, sw, sh);

        // Pass 3: Opaque + Transparent Glass3D Meshes
        if (isResizing.load(std::memory_order_acquire) || !rt.color.rtv || !rt.dsv) {
            context->OMSetRenderTargets(0, nullptr, nullptr);
            return nullptr;
        }
        context->ClearDepthStencilView(rt.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        context->OMSetRenderTargets(1, &rt.color.rtv, rt.dsv);
        context->IASetInputLayout(inputLayout3D);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vsScene3D, nullptr, 0);
        context->PSSetShader(psScene3D, nullptr, 0);
        context->VSSetConstantBuffers(0, 1, &cbScene3D);
        context->PSSetConstantBuffers(0, 1, &cbScene3D);
        context->PSSetSamplers(0, 1, &linearClampSampler);
        if (shadowSRV) context->PSSetShaderResources(1, 1, &shadowSRV);

        auto draw_obj = [&](const Scene3DObject& obj) {
            if (!rt.color.rtv || !rt.dsv) return;
            GpuMesh3D* gm = get_gpu_mesh(obj.kind, obj.mesh_path);
            if (!gm || !gm->vb || !gm->ib || gm->indexCount == 0) return;
            Scene3DCB cb;
            fill_obj_cb(obj, cb);
            update_scene3d_cb(cb);
            context->RSSetState(obj.wireframe ? rasterWireframe : rasterState);
            ID3D11ShaderResourceView* texSRV = get_gpu_texture(obj.texture_path);
            context->PSSetShaderResources(0, 1, &texSRV);
            UINT stride = sizeof(MeshVertex3D), offset = 0;
            context->IASetVertexBuffers(0, 1, &gm->vb, &stride, &offset);
            context->IASetIndexBuffer(gm->ib, DXGI_FORMAT_R32_UINT, 0);
            context->DrawIndexed(gm->indexCount, 0, 0);
        };

        context->OMSetDepthStencilState(dsEnabled, 0);
        context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
        for (const auto& obj : sc.objects) {
            if (obj.visible && !obj.is_glass3d) draw_obj(obj);
        }

        context->OMSetDepthStencilState(dsReadOnly, 0);
        context->OMSetBlendState(blendAlpha, nullptr, 0xFFFFFFFF);
        for (const auto& obj : sc.objects) {
            if (obj.visible && obj.is_glass3d) draw_obj(obj);
        }

        // Restore 2D pipeline state cleanly
        ID3D11ShaderResourceView* nullSRVs[2] = { nullptr, nullptr };
        context->PSSetShaderResources(0, 2, nullSRVs);
        context->OMSetDepthStencilState(nullptr, 0);
        context->RSSetState(rasterState);
        context->IASetInputLayout(nullptr);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetConstantBuffers(0, 1, &constantBuf);
        context->PSSetConstantBuffers(0, 1, &constantBuf);
        return &rt;
    }

    void release_all() {
        sceneTarget.release();
        sceneCopy.release();
        windowBlurTex.release();
        for (int i = 0; i < kMaxKawaseLevels; ++i) kawaseTargets[i].release();
        for (auto& kv : micaCache) kv.second.rt.release();
        micaCache.clear();
        for (auto& s : scene3dTargets) s.release();
        scene3dTargets.clear();
        for (auto& kv : meshGpuCache) kv.second.release();
        meshGpuCache.clear();
        for (auto& kv : texGpuCache) kv.second.release();
        texGpuCache.clear();
        safe_release(shadowSRV);
        safe_release(shadowDSV);
        safe_release(shadowTex);
        safe_release(dsDisabled);
        safe_release(dsReadOnly);
        safe_release(dsEnabled);
        safe_release(rasterWireframe);
        safe_release(cbScene3D);
        safe_release(inputLayout3D);
        safe_release(vsShadow3D);
        safe_release(psScene3D);
        safe_release(vsScene3D);
        safe_release(psBlitRounded);
        if (persistentBmp) { DeleteObject(persistentBmp); persistentBmp = nullptr; }
        if (persistentMemDC) { DeleteDC(persistentMemDC); persistentMemDC = nullptr; }
        persistentBits = nullptr;
        persistentBmpW = 0;
        persistentBmpH = 0;
        backdropW = 0;
        backdropH = 0;
        overlayW = 0;
        overlayH = 0;
        dwmAcrylicActive = false;
        lastAcrylicConfigHash = 0;
        lastCaptureTick = 0;
        safe_release(backdropSRV);
        safe_release(backdropTex);
        for (auto& sl : overlaySlices) sl.release();
        overlaySlices.clear();
        safe_release(overlaySRV);
        safe_release(overlayTex);
        safe_release(rasterState);
        safe_release(blendPremul);
        safe_release(blendAlpha);
        safe_release(linearClampSampler);
        safe_release(pointClampSampler);
        safe_release(constantBuf);
        safe_release(psWindowMask);
        safe_release(psBlit);
        safe_release(psSdfRect);
        safe_release(psGlass);
        safe_release(psKawaseUp);
        safe_release(psKawaseDown);
        safe_release(vsQuad);
        safe_release(vsFullscreen);
        if (dcompVisual) { dcompVisual->SetContent(nullptr); }
        if (dcompTarget) { dcompTarget->SetRoot(nullptr); }
        if (dcompDevice) { dcompDevice->Commit(); }
        safe_release(dcompVisual);
        safe_release(dcompTarget);
        safe_release(dcompDevice);
        safe_release(swapChain1);
        safe_release(swapChain);
        safe_release(dxgiFactory2);
        safe_release(dxgiDevice);
        usingDirectComp = false;
        safe_release(context);
        safe_release(device);
        initialized = false;
        backdropDirty = true;
        hasOverlayHash = false;
        cachedWinBlurRadius = -1.0f;
        cachedWinBlurPasses = -1;
    }
};

GpuVdppRenderer::GpuVdppRenderer() : impl_(std::make_unique<Impl>()) {}
GpuVdppRenderer::~GpuVdppRenderer() { shutdown(); }

const char* GpuVdppRenderer::name() const {
    return "GpuVdppRenderer (Direct3D 11 + Dual Kawase SDF)";
}

void GpuVdppRenderer::invalidate_backdrop() {
    if (impl_) {
        impl_->backdropDirty = true;
        impl_->cachedWinBlurRadius = -1.0f;
    }
}

bool GpuVdppRenderer::initialize(HWND hwnd, int width, int height) {
    if (GrassHAL::is_freestanding() || !hwnd) return false;
    if (impl_->initialized && impl_->hwnd == hwnd) {
        resize(width, height);
        return true;
    }
    impl_->release_all();
    impl_->hwnd = hwnd;
    impl_->width = std::max(1, width);
    impl_->height = std::max(1, height);

    D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL outLevel = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        levels, 3, D3D11_SDK_VERSION,
        &impl_->device, &outLevel, &impl_->context
    );
    if (FAILED(hr) || !impl_->device || !impl_->context) {
        impl_->release_all();
        return false;
    }

    if (SUCCEEDED(impl_->device->QueryInterface(kIID_IDXGIDevice, (void**)&impl_->dxgiDevice)) && impl_->dxgiDevice) {
        IDXGIAdapter* adapter = nullptr;
        if (SUCCEEDED(impl_->dxgiDevice->GetAdapter(&adapter)) && adapter) {
            adapter->GetParent(kIID_IDXGIFactory2, (void**)&impl_->dxgiFactory2);
            adapter->Release();
        }
    }

    // Try DirectComposition transparent premultiplied SwapChain (Windows 10 & 11 rounded corners via SDF alpha)
    bool scOk = false;
    if (impl_->dxgiDevice && impl_->dxgiFactory2) {
        HRESULT dcHr = DCompositionCreateDevice(
            impl_->dxgiDevice, kIID_IDCompositionDevice, (void**)&impl_->dcompDevice);
        if (SUCCEEDED(dcHr) && impl_->dcompDevice) {
            DXGI_SWAP_CHAIN_DESC1 scd1 = {};
            scd1.Width = (UINT)impl_->width;
            scd1.Height = (UINT)impl_->height;
            scd1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            scd1.SampleDesc.Count = 1;
            scd1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            scd1.BufferCount = 2;
            scd1.Scaling = DXGI_SCALING_STRETCH;
            scd1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            scd1.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
            if (SUCCEEDED(impl_->dxgiFactory2->CreateSwapChainForComposition(
                    impl_->device, &scd1, nullptr, &impl_->swapChain1)) && impl_->swapChain1) {
                if (SUCCEEDED(impl_->dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &impl_->dcompTarget)) &&
                    SUCCEEDED(impl_->dcompDevice->CreateVisual(&impl_->dcompVisual)) &&
                    SUCCEEDED(impl_->dcompVisual->SetContent(impl_->swapChain1)) &&
                    SUCCEEDED(impl_->dcompTarget->SetRoot(impl_->dcompVisual)) &&
                    SUCCEEDED(impl_->dcompDevice->Commit())) {
                    impl_->usingDirectComp = true;
                    scOk = true;
                }
            }
        }
    }

    // Fallback to standard HWND swap chain if DirectComposition is unavailable
    if (!scOk) {
        safe_release(impl_->dcompVisual);
        safe_release(impl_->dcompTarget);
        safe_release(impl_->dcompDevice);
        safe_release(impl_->swapChain1);
        impl_->usingDirectComp = false;

        if (impl_->dxgiFactory2) {
            DXGI_SWAP_CHAIN_DESC1 scd1 = {};
            scd1.Width = (UINT)impl_->width;
            scd1.Height = (UINT)impl_->height;
            scd1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            scd1.SampleDesc.Count = 1;
            scd1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            scd1.BufferCount = 1;
            scd1.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            scd1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
            if (SUCCEEDED(impl_->dxgiFactory2->CreateSwapChainForHwnd(
                    impl_->device, hwnd, &scd1, nullptr, nullptr, &impl_->swapChain1)) && impl_->swapChain1) {
                scOk = true;
            }
        }
    }

    if (!scOk) {
        impl_->release_all();
        return false;
    }

    if (!impl_->compile_shaders() || !impl_->create_pipeline_states() ||
        !impl_->ensure_targets(impl_->width, impl_->height, false, false)) {
        impl_->release_all();
        return false;
    }

    impl_->initialized = true;
    return true;
}

void GpuVdppRenderer::resize(int width, int height) {
    if (!impl_->initialized) return;
    IDXGISwapChain* sc = impl_->swapChain1 ? static_cast<IDXGISwapChain*>(impl_->swapChain1) : impl_->swapChain;
    if (!sc) return;
    int nw = std::max(1, width);
    int nh = std::max(1, height);
    if (nw == impl_->width && nh == impl_->height) return;

    struct ResizeFlagGuard {
        std::atomic<bool>& flag;
        explicit ResizeFlagGuard(std::atomic<bool>& f) : flag(f) { flag.store(true, std::memory_order_release); }
        ~ResizeFlagGuard() { flag.store(false, std::memory_order_release); }
    } resizeGuard(impl_->isResizing);

    impl_->width = nw;
    impl_->height = nh;
    impl_->backdropDirty = true;
    impl_->hasOverlayHash = false;
    for (auto& sl : impl_->overlaySlices) sl.valid = false;
    impl_->cachedWinBlurRadius = -1.0f;
    impl_->context->OMSetRenderTargets(0, nullptr, nullptr);
    ID3D11ShaderResourceView* nullSRVs[2] = { nullptr, nullptr };
    impl_->context->PSSetShaderResources(0, 2, nullSRVs);
    sc->ResizeBuffers(0, (UINT)nw, (UINT)nh, DXGI_FORMAT_UNKNOWN, 0);
    if (impl_->usingDirectComp && impl_->dcompDevice) {
        impl_->dcompDevice->Commit();
    }
}

bool GpuVdppRenderer::render_frame(const GuiRenderState& state, void* native_paint_ctx) {
    (void)native_paint_ctx;
    if (impl_->isResizing.load(std::memory_order_acquire)) return true;
    if (!impl_->initialized) {
        if (!initialize(state.hwnd, state.width, state.height)) return false;
    }
    if (state.width != impl_->width || state.height != impl_->height) {
        resize(state.width, state.height);
    }

    bool hasWinBlur = (state.window_blur.blur_radius > 0.01f) || state.window_is_glass;
    bool useDwmAcrylic = impl_->sync_dwm_acrylic(hasWinBlur, state.window_blur, state.bg_color);
    bool needWinFallbackBlur = hasWinBlur && !useDwmAcrylic;

    bool hasLocalGlass = false;
    if (state.elements) {
        for (const auto& el : *state.elements) {
            if (GrassGUI::is_element_visible_in_state(el, state.active_tab) &&
                GrassGUI::resolve_glass_material(el).is_active()) {
                hasLocalGlass = true;
                break;
            }
        }
    }

    if (!impl_->ensure_targets(impl_->width, impl_->height, needWinFallbackBlur, hasLocalGlass)) {
        return false;
    }

    int cw = impl_->width;
    int ch = impl_->height;
    auto* ctx = impl_->context;

    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->RSSetState(impl_->rasterState);

    const bool isOpaqueWindow = (!hasWinBlur && !state.window_is_glass && state.bg_alpha >= 255);
    const float winAlpha = isOpaqueWindow ? 1.0f : clampf((float)state.bg_alpha / 255.0f, 0.0f, 1.0f);

    const float clearTransparent[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float clearBg[4];
    colorref_to_float4(state.bg_color, winAlpha, clearBg);

    // 1. Background pass: hardware DWM Acrylic (0% CPU) OR cached dynamic Dual Kawase OR solid/gradient SDF
    if (hasWinBlur) {
        float tint[4];
        if (state.window_blur.has_tint) {
            tint[0] = (float)state.window_blur.tint_r / 255.0f;
            tint[1] = (float)state.window_blur.tint_g / 255.0f;
            tint[2] = (float)state.window_blur.tint_b / 255.0f;
            tint[3] = (float)state.window_blur.tint_a / 255.0f;
        } else {
            colorref_to_float4(state.bg_color, state.window_is_glass ? 0.55f : 0.45f, tint);
        }

        impl_->set_viewport(cw, ch);
        ctx->OMSetRenderTargets(1, &impl_->sceneTarget.rtv, nullptr);
        ctx->ClearRenderTargetView(impl_->sceneTarget.rtv, clearTransparent);
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);

        if (useDwmAcrylic) {
            impl_->draw_glass_region(
                nullptr,
                cw, ch, cw, ch,
                0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                false,
                clampf(state.window_blur.blur_vibrancy, 0.5f, 2.0f),
                clampf(state.window_blur.blur_noise, 0.0f, 1.0f),
                tint, -1.0f
            );
        } else {
            float radius = (state.window_blur.blur_radius > 0.01f) ? state.window_blur.blur_radius : 18.0f;
            int passes = clampi(state.window_blur.blur_passes, 1, kMaxKawaseLevels);

            if (impl_->backdropDirty) {
                impl_->capture_desktop_backdrop(state);
                impl_->cachedWinBlurRadius = -1.0f;
            }
            static int s_blurAW = 1, s_blurAH = 1;
            if (impl_->cachedWinBlurRadius != radius || impl_->cachedWinBlurPasses != passes) {
                int dummyTW = 1, dummyTH = 1;
                impl_->run_dual_kawase(
                    impl_->backdropSRV, cw, ch, impl_->backdropW, impl_->backdropH,
                    radius, passes, &impl_->windowBlurTex,
                    s_blurAW, s_blurAH, dummyTW, dummyTH);
                impl_->cachedWinBlurRadius = radius;
                impl_->cachedWinBlurPasses = passes;
            }

            impl_->set_viewport(cw, ch);
            ctx->OMSetRenderTargets(1, &impl_->sceneTarget.rtv, nullptr);
            ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
            impl_->draw_glass_region(
                impl_->windowBlurTex.srv,
                s_blurAW, s_blurAH, impl_->windowBlurTex.w, impl_->windowBlurTex.h,
                0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                false,
                clampf(state.window_blur.blur_vibrancy, 0.5f, 2.0f),
                clampf(state.window_blur.blur_noise, 0.0f, 1.0f),
                tint, 1.0f
            );
        }
    } else {
        impl_->set_viewport(cw, ch);
        ctx->OMSetRenderTargets(1, &impl_->sceneTarget.rtv, nullptr);
        ctx->ClearRenderTargetView(impl_->sceneTarget.rtv, isOpaqueWindow ? clearBg : clearTransparent);
        ctx->OMSetBlendState(impl_->blendAlpha, nullptr, 0xFFFFFFFF);

        float bgTop[4] = {
            std::min(1.0f, (GetRValue(state.bg_color) + 5) / 255.0f),
            std::min(1.0f, (GetGValue(state.bg_color) + 5) / 255.0f),
            std::min(1.0f, (GetBValue(state.bg_color) + 6) / 255.0f),
            winAlpha
        };
        float bgBot[4];
        colorref_to_float4(state.bg_color, winAlpha, bgBot);
        const float zero4[4] = { 0, 0, 0, 0 };
        impl_->draw_sdf_box(0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                            bgTop, bgBot, 90.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
    }

    // 2. Particles
    const float zero4[4] = { 0, 0, 0, 0 };
    if (state.particles_active && state.particles && !state.particles->empty()) {
        ctx->OMSetBlendState(impl_->blendAlpha, nullptr, 0xFFFFFFFF);
        for (const auto& p : *state.particles) {
            float pcol[4];
            colorref_to_float4(state.particle_color, clampf(p.alpha / 255.0f, 0.0f, 1.0f), pcol);
            impl_->draw_sdf_box(p.x - p.size * 0.5f, p.y - p.size * 0.5f, p.size, p.size, p.size * 0.5f,
                                pcol, pcol, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4, 3.0f);
        }
    }

    // 3. Window header bar
    if (state.is_modern_frameless && state.header_style != HeaderStyle::None) {
        float hH = (float)state.header_bar_height;
        ctx->OMSetBlendState(impl_->blendAlpha, nullptr, 0xFFFFFFFF);
        float hc1[4], hc2[4];
        if (state.header_style == HeaderStyle::Emerald) {
            hc1[0] = 6.0f / 255.0f; hc1[1] = 78.0f / 255.0f; hc1[2] = 59.0f / 255.0f; hc1[3] = 1.0f;
            hc2[0] = 2.0f / 255.0f; hc2[1] = 44.0f / 255.0f; hc2[2] = 34.0f / 255.0f; hc2[3] = 1.0f;
        } else if (state.header_style == HeaderStyle::Glass) {
            hc1[0] = 30.0f / 255.0f; hc1[1] = 41.0f / 255.0f; hc1[2] = 59.0f / 255.0f; hc1[3] = 0.55f;
            hc2[0] = 15.0f / 255.0f; hc2[1] = 23.0f / 255.0f; hc2[2] = 42.0f / 255.0f; hc2[3] = 0.40f;
        } else if (state.has_custom_header_color) {
            colorref_to_float4(state.header_bg_color, 1.0f, hc1);
            std::memcpy(hc2, hc1, 16);
        } else {
            hc1[0] = 15.0f / 255.0f; hc1[1] = 23.0f / 255.0f; hc1[2] = 42.0f / 255.0f; hc1[3] = 0.85f;
            std::memcpy(hc2, hc1, 16);
        }
        impl_->draw_sdf_box(0.0f, 0.0f, (float)cw, hH, 0.0f,
                            hc1, hc2, 90.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
        float divCol[4] = { 1.0f, 1.0f, 1.0f, 0.08f };
        impl_->draw_sdf_box(0.0f, hH - 1.0f, (float)cw, 1.0f, 0.0f,
                            divCol, divCol, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
    }

    // Helper to rasterize and composite a slice of text/SVG/icons into sceneTarget
    std::vector<size_t> sortedIndices = state.elements ? GrassGUI::get_sorted_element_indices(*state.elements) : std::vector<size_t>{};
    size_t overlaySliceSlot = 0;
    auto flush_overlay_slice = [&](size_t sortBegin, size_t sortEnd, bool includeHeader, bool includeTooltip) {
        bool hasInspector = includeTooltip && state.gui_located_mode;
        if (sortBegin >= sortEnd && !includeHeader && !hasInspector && (!includeTooltip || state.hovered_tooltip.empty())) {
            return;
        }
        const size_t* slicePtr = (sortBegin < sortEnd && !sortedIndices.empty()) ? (sortedIndices.data() + sortBegin) : nullptr;
        size_t sliceCount = (sortBegin < sortEnd) ? (sortEnd - sortBegin) : 0;
        uint64_t ohash = compute_overlay_slice_hash(state, slicePtr, sliceCount, includeHeader, includeTooltip);
        ID3D11ShaderResourceView* sliceSRV = nullptr;
        int sliceTW = impl_->overlayW;
        int sliceTH = impl_->overlayH;
        if (overlaySliceSlot == 0) {
            if (!impl_->hasOverlayHash || ohash != impl_->lastOverlayHash) {
                size_t need = (size_t)cw * (size_t)ch;
                impl_->tmpOverlayPixels.assign(need, 0u);
                GrassGUI::render_gpu_text_and_media_overlay_list(
                    state, impl_->tmpOverlayPixels.data(), cw, ch, slicePtr, sliceCount, includeHeader, includeTooltip);
                D3D11_BOX dstBox = { 0, 0, 0, (UINT)cw, (UINT)ch, 1 };
                ctx->UpdateSubresource(impl_->overlayTex, 0, &dstBox, impl_->tmpOverlayPixels.data(), (UINT)(cw * 4), 0);
                impl_->lastOverlayHash = ohash;
                impl_->hasOverlayHash = true;
            }
            sliceSRV = impl_->overlaySRV;
        } else {
            size_t vecIdx = overlaySliceSlot - 1;
            if (impl_->overlaySlices.size() <= vecIdx) impl_->overlaySlices.resize(vecIdx + 1);
            auto& sl = impl_->overlaySlices[vecIdx];
            if (!sl.ensure(impl_->device, cw, ch)) return;
            if (!sl.valid || ohash != sl.hash) {
                size_t need = (size_t)cw * (size_t)ch;
                impl_->tmpOverlayPixels.assign(need, 0u);
                GrassGUI::render_gpu_text_and_media_overlay_list(
                    state, impl_->tmpOverlayPixels.data(), cw, ch, slicePtr, sliceCount, includeHeader, includeTooltip);
                D3D11_BOX dstBox = { 0, 0, 0, (UINT)cw, (UINT)ch, 1 };
                ctx->UpdateSubresource(sl.tex, 0, &dstBox, impl_->tmpOverlayPixels.data(), (UINT)(cw * 4), 0);
                sl.hash = ohash;
                sl.valid = true;
            }
            sliceSRV = sl.srv;
            sliceTW = sl.w;
            sliceTH = sl.h;
        }
        ++overlaySliceSlot;

        impl_->set_viewport(cw, ch);
        ctx->OMSetRenderTargets(1, &impl_->sceneTarget.rtv, nullptr);
        ctx->OMSetBlendState(impl_->blendPremul, nullptr, 0xFFFFFFFF);
        QuadConstants qc = {};
        qc.viewport[0] = (float)cw;
        qc.viewport[1] = (float)ch;
        qc.viewport[2] = 1.0f / (float)cw;
        qc.viewport[3] = 1.0f / (float)ch;
        Impl::set_uv_scale(qc, cw, ch, sliceTW, sliceTH);
        impl_->update_constants(qc);
        ctx->VSSetShader(impl_->vsFullscreen, nullptr, 0);
        ctx->PSSetShader(impl_->psBlit, nullptr, 0);
        ID3D11SamplerState* overlaySamp = (sliceTW == cw && sliceTH == ch && impl_->pointClampSampler)
            ? impl_->pointClampSampler
            : impl_->linearClampSampler;
        ctx->PSSetSamplers(0, 1, &overlaySamp);
        ctx->PSSetShaderResources(0, 1, &sliceSRV);
        ctx->Draw(3, 0);
        ID3D11ShaderResourceView* nullSRV = nullptr;
        ctx->PSSetShaderResources(0, 1, &nullSRV);
    };

    // 4. UI Elements & Nested Backdrop-Blur Cards/Panels (GPU Dual Kawase + SDF + 2.5D + Scene3D)
    size_t overlaySliceStart = 0;
    size_t elemCount = sortedIndices.size();
    if (state.elements) {
        int s3d_rt_slot = 0;
        for (size_t sortPos = 0; sortPos < elemCount; ++sortPos) {
            size_t elemIdx = sortedIndices[sortPos];
            const auto& elem = (*state.elements)[elemIdx];
            if (!GrassGUI::is_element_visible_in_state(elem, state.active_tab)) continue;

            float ex = (float)elem.x;
            float ey = (float)elem.y;
            float ew = (float)elem.w;
            float eh = (float)elem.h;
            float er = (float)elem.radius;

            if (elem.animated && elem.anim_type == "pulse") {
                float pScale = 1.0f + 0.03f * std::sin(elem.pulse_phase);
                float oldW = ew, oldH = eh;
                ew *= pScale;
                eh *= pScale;
                ex -= (ew - oldW) * 0.5f;
                ey -= (eh - oldH) * 0.5f;
            }

            UI25DPassParams xf;
            xf.rotX = elem.rot_x + elem.cur_tilt_x;
            xf.rotY = elem.rot_y + elem.cur_tilt_y;
            xf.rotZ = elem.rot_z;
            xf.depthZ = elem.depth_z;
            xf.persp = elem.perspective;
            xf.pivX = ex + ew * 0.5f;
            xf.pivY = ey + eh * 0.5f;
            xf.active = elem.has_25d_transform();
            if (elem.parent_idx >= 0 && elem.parent_idx < (int)state.elements->size()) {
                const auto& par = (*state.elements)[elem.parent_idx];
                if (par.has_25d_transform()) {
                    xf.active = true;
                    xf.pivX = (float)par.x + (float)par.w * 0.5f;
                    xf.pivY = (float)par.y + (float)par.h * 0.5f;
                    xf.rotX += par.rot_x + par.cur_tilt_x;
                    xf.rotY += par.rot_y + par.cur_tilt_y;
                    xf.rotZ += par.rot_z;
                    xf.depthZ += par.depth_z;
                    if (par.perspective > 120.0f) xf.persp = par.perspective;
                }
            }

            if (elem.is_scene3d && state.scenes3d && elem.scene3d_index >= 0 &&
                elem.scene3d_index < (int)state.scenes3d->size()) {
                int sw = std::max(16, (int)ew);
                int sh = std::max(16, (int)eh);
                auto* rt3d = impl_->render_scene3d_target(s3d_rt_slot++, (*state.scenes3d)[elem.scene3d_index], sw, sh);
                impl_->set_viewport(cw, ch);
                ctx->OMSetRenderTargets(1, &impl_->sceneTarget.rtv, nullptr);
                ctx->OMSetBlendState(impl_->blendAlpha, nullptr, 0xFFFFFFFF);
                if (rt3d && rt3d->color.srv) {
                    impl_->draw_textured_quad_rounded(
                        rt3d->color.srv, sw, sh, rt3d->color.w, rt3d->color.h,
                        ex, ey, ew, eh, er, xf.active ? &xf : nullptr
                    );
                }
                if (elem.has_border && elem.border_width > 0) {
                    float bCol[4]; colorref_to_float4(elem.border_color, 1.0f, bCol);
                    impl_->draw_sdf_box(ex, ey, ew, eh, er, zero4, zero4, 0.0f, (float)elem.border_width, bCol,
                                        0.0f, zero4, 0.0f, zero4, 0.0f, xf.active ? &xf : nullptr);
                }
                continue;
            }

            GlassMaterial glassMat = GrassGUI::resolve_glass_material(elem);
            bool hasGlass = glassMat.is_active();
            if (hasGlass) {
                // Flush any text/icons drawn BEFORE this glass surface so they get captured & blurred behind it!
                if (overlaySliceStart < sortPos) {
                    flush_overlay_slice(overlaySliceStart, sortPos, false, false);
                    overlaySliceStart = sortPos;
                }

                float localRadius = clampf(glassMat.blur_radius, 0.0f, 64.0f);
                int defaultPasses = (localRadius >= 24.0f) ? 4 : 3;
                int localPasses = clampi(glassMat.blur_passes > 0 ? glassMat.blur_passes : defaultPasses, 1, kMaxKawaseLevels);

                // Scoped Backdrop Capture strictly under widget + padding = blur_radius (or edge margin for Liquid/Prism/Fluted)
                float extraPad = 0.0f;
                if (glassMat.preset == GlassPreset::Liquid || glassMat.preset == GlassPreset::Prism) {
                    extraPad = std::max(8.0f, glassMat.edge_thickness * 0.5f);
                } else if (glassMat.preset == GlassPreset::Fluted) {
                    extraPad = std::max(8.0f, glassMat.flute_amplitude * 18.0f);
                } else if (glassMat.preset == GlassPreset::Frostbite) {
                    extraPad = std::max(8.0f, glassMat.refraction_strength * 20.0f);
                } else if (glassMat.preset == GlassPreset::Crt) {
                    extraPad = std::max(8.0f, glassMat.crt_curvature * 32.0f);
                } else if (glassMat.preset == GlassPreset::DepthLayered) {
                    extraPad = std::max(8.0f, glassMat.parallax_depth * 1.6f);
                } else if (glassMat.preset == GlassPreset::Frostbite) {
                    extraPad = std::max(8.0f, glassMat.refraction_strength * 20.0f);
                } else if (glassMat.preset == GlassPreset::Crt) {
                    extraPad = std::max(8.0f, glassMat.crt_curvature * 32.0f);
                } else if (glassMat.preset == GlassPreset::DepthLayered) {
                    extraPad = std::max(8.0f, glassMat.parallax_depth * 1.6f);
                }
                int pad = (int)std::ceil(std::max(localRadius, extraPad));
                float bxMin = ex, byMin = ey, bxMax = ex + ew, byMax = ey + eh;
                if (xf.active) {
                    UI25DQuad q = compute_element_25d_quad(elem, state.elements);
                    bxMin = std::min(std::min(q.sx[0], q.sx[1]), std::min(q.sx[2], q.sx[3]));
                    bxMax = std::max(std::max(q.sx[0], q.sx[1]), std::max(q.sx[2], q.sx[3]));
                    byMin = std::min(std::min(q.sy[0], q.sy[1]), std::min(q.sy[2], q.sy[3]));
                    byMax = std::max(std::max(q.sy[0], q.sy[1]), std::max(q.sy[2], q.sy[3]));
                }
                int capX0 = clampi((int)std::floor(bxMin) - pad, 0, cw - 1);
                int capY0 = clampi((int)std::floor(byMin) - pad, 0, ch - 1);
                int capX1 = clampi((int)std::ceil(bxMax) + pad, capX0 + 1, cw);
                int capY1 = clampi((int)std::ceil(byMax) + pad, capY0 + 1, ch);
                int capW = std::max(1, capX1 - capX0);
                int capH = std::max(1, capY1 - capY0);

                int cardAW = capW, cardAH = capH, cardTW = impl_->sceneCopy.w, cardTH = impl_->sceneCopy.h;
                ID3D11ShaderResourceView* cardBlurredSRV = impl_->sceneCopy.srv;

                const bool isMicaPreset = (glassMat.preset == GlassPreset::Mica);
                const uint64_t micaGen = isMicaPreset ? GrassGUI::get_mica_cache_generation() : 0;
                const std::string micaKey = !elem.id.empty() ? elem.id : ("__d3d_mica_" + std::to_string(elemIdx));
                bool micaCacheHit = false;
                if (isMicaPreset) {
                    auto& entry = impl_->micaCache[micaKey];
                    if (entry.valid &&
                        entry.generation == micaGen &&
                        entry.capX0 == capX0 && entry.capY0 == capY0 &&
                        entry.capW == capW && entry.capH == capH &&
                        std::fabs(entry.blurRadius - localRadius) < 0.05f &&
                        entry.passes == localPasses &&
                        entry.rt.srv != nullptr) {
                        cardBlurredSRV = entry.rt.srv;
                        cardAW = entry.activeW;
                        cardAH = entry.activeH;
                        cardTW = entry.totalW;
                        cardTH = entry.totalH;
                        micaCacheHit = true;
                    }
                }

                if (!micaCacheHit) {
                    D3D11_BOX srcBox = { (UINT)capX0, (UINT)capY0, 0, (UINT)capX1, (UINT)capY1, 1 };
                    ctx->CopySubresourceRegion(impl_->sceneCopy.tex, 0, 0, 0, 0, impl_->sceneTarget.tex, 0, &srcBox);

                    if (isMicaPreset) {
                        auto& entry = impl_->micaCache[micaKey];
                        if (localRadius > 0.1f && entry.rt.ensure(impl_->device, capW, capH)) {
                            cardBlurredSRV = impl_->run_dual_kawase(
                                impl_->sceneCopy.srv, capW, capH, impl_->sceneCopy.w, impl_->sceneCopy.h,
                                localRadius, localPasses, &entry.rt,
                                cardAW, cardAH, cardTW, cardTH);
                            entry.capX0 = capX0; entry.capY0 = capY0;
                            entry.capW = capW; entry.capH = capH;
                            entry.activeW = cardAW; entry.activeH = cardAH;
                            entry.totalW = cardTW; entry.totalH = cardTH;
                            entry.blurRadius = localRadius; entry.passes = localPasses;
                            entry.generation = micaGen;
                            entry.valid = (cardBlurredSRV != nullptr);
                        } else if (entry.rt.ensure(impl_->device, capW, capH)) {
                            D3D11_BOX cbox = { 0, 0, 0, (UINT)capW, (UINT)capH, 1 };
                            ctx->CopySubresourceRegion(entry.rt.tex, 0, 0, 0, 0, impl_->sceneCopy.tex, 0, &cbox);
                            cardBlurredSRV = entry.rt.srv;
                            cardAW = capW; cardAH = capH;
                            cardTW = entry.rt.w; cardTH = entry.rt.h;
                            entry.capX0 = capX0; entry.capY0 = capY0;
                            entry.capW = capW; entry.capH = capH;
                            entry.activeW = cardAW; entry.activeH = cardAH;
                            entry.totalW = cardTW; entry.totalH = cardTH;
                            entry.blurRadius = localRadius; entry.passes = localPasses;
                            entry.generation = micaGen;
                            entry.valid = true;
                        }
                    } else if (localRadius > 0.1f) {
                        cardBlurredSRV = impl_->run_dual_kawase(
                            impl_->sceneCopy.srv, capW, capH, impl_->sceneCopy.w, impl_->sceneCopy.h,
                            localRadius, localPasses, nullptr,
                            cardAW, cardAH, cardTW, cardTH);
                    }
                }

                impl_->set_viewport(cw, ch);
                ctx->OMSetRenderTargets(1, &impl_->sceneTarget.rtv, nullptr);
                ctx->OMSetBlendState(impl_->blendAlpha, nullptr, 0xFFFFFFFF);

                float cardTint[4];
                float effTintOp = clampf(glassMat.tint_opacity, 0.0f, 1.0f);
                float effSpec = glassMat.specular_intensity;
                float effHighlight = glassMat.inner_highlight;
                if (elem.type == "button") {
                    if (elem.is_pressed) {
                        effTintOp = std::min(1.0f, effTintOp + 0.14f);
                        effSpec *= 1.15f;
                    } else if (elem.is_hovered) {
                        effTintOp = std::min(1.0f, effTintOp + 0.08f);
                        effSpec *= 1.35f;
                        effHighlight = std::min(1.0f, effHighlight + 0.12f);
                    }
                }
                colorref_to_float4(glassMat.tint_color, effTintOp, cardTint);

                float gBorderCol[4];
                colorref_to_float4(glassMat.border_color, clampf(glassMat.border_opacity, 0.0f, 1.0f), gBorderCol);
                float gHighlightCol[4];
                colorref_to_float4(glassMat.highlight_color, 1.0f, gHighlightCol);

                impl_->draw_glass_region(
                    cardBlurredSRV,
                    cardAW, cardAH, cardTW, cardTH,
                    ex, ey, ew, eh, er,
                    true,
                    clampf(glassMat.vibrancy, 0.5f, 2.0f),
                    clampf(glassMat.noise, 0.0f, 1.0f),
                    cardTint, (float)elem.alpha / 255.0f,
                    xf.active ? &xf : nullptr,
                    gBorderCol, glassMat.border_width,
                    gHighlightCol, effHighlight,
                    (float)capX0, (float)capY0, (float)capW, (float)capH,
                    static_cast<int>(glassMat.preset), glassMat.noise_scale, glassMat.luminosity_opacity,
                    glassMat.refraction_strength, glassMat.edge_thickness,
                    glassMat.chromatic_aberration, effSpec,
                    (float)state.cursor_x, (float)state.cursor_y, state.time_sec,
                    glassMat.flute_frequency, glassMat.flute_amplitude, glassMat.flute_angle,
                    glassMat.thaw_radius, glassMat.crt_curvature, glassMat.hex_scale, glassMat.parallax_depth
                );
            }

            ctx->OMSetBlendState(impl_->blendAlpha, nullptr, 0xFFFFFFFF);

            float shBlur = elem.has_shadow ? (float)elem.shadow_blur : 0.0f;
            float shCol[4] = { 0, 0, 0, 0 };
            if (elem.has_shadow) colorref_to_float4(elem.shadow_color, 0.6f, shCol);

            float glRad = 0.0f;
            float glCol[4] = { 0, 0, 0, 0 };
            if (elem.has_glow || (elem.animated && elem.anim_type == "glow")) {
                glRad = (float)elem.glow_radius;
                if (elem.animated && elem.anim_type == "glow") {
                    glRad *= (0.8f + 0.4f * std::sin(elem.pulse_phase));
                }
                colorref_to_float4(elem.glow_color, 0.7f, glCol);
            }

            float c1[4] = { 0, 0, 0, 0 };
            float c2[4] = { 0, 0, 0, 0 };
            float bCol[4] = { 0, 0, 0, 0 };
            float bW = elem.has_border ? (float)std::max(1, elem.border_width) : 0.0f;
            if (elem.has_border) colorref_to_float4(elem.border_color, 1.0f, bCol);

            if (elem.is_container || elem.type == "panel" || elem.type == "card" || elem.type == "group") {
                if (!hasGlass) {
                    if (elem.has_gradient) {
                        colorref_to_float4(elem.grad_color1, (float)elem.bg_alpha / 255.0f, c1);
                        colorref_to_float4(elem.grad_color2, (float)elem.bg_alpha / 255.0f, c2);
                    } else if (elem.has_custom_btn_color) {
                        colorref_to_float4(elem.btn_color, (float)elem.bg_alpha / 255.0f, c1);
                        std::memcpy(c2, c1, 16);
                    } else {
                        c1[0] = 24.0f / 255.0f; c1[1] = 24.0f / 255.0f; c1[2] = 27.0f / 255.0f; c1[3] = 0.80f;
                        std::memcpy(c2, c1, 16);
                    }
                    if (!elem.has_border) {
                        bW = 1.0f;
                        bCol[0] = 1.0f; bCol[1] = 1.0f; bCol[2] = 1.0f; bCol[3] = 0.14f;
                    }
                    impl_->draw_sdf_box(ex, ey, ew, eh, er, c1, c2, elem.grad_angle, bW, bCol, shBlur, shCol, glRad, glCol, 0.0f, xf.active ? &xf : nullptr);
                } else if (shBlur > 0.5f || glRad > 0.5f) {
                    // Exterior shadow / glow only (glass interior & border already composited)
                    impl_->draw_sdf_box(ex, ey, ew, eh, er, zero4, zero4, 90.0f, 0.0f, zero4, shBlur, shCol, glRad, glCol, 0.0f, xf.active ? &xf : nullptr);
                }
            } else if (elem.type == "button") {
                if (hasGlass) {
                    if (elem.is_hovered && glRad <= 0.1f) {
                        glRad = 6.0f;
                        glCol[0] = 56.0f / 255.0f; glCol[1] = 189.0f / 255.0f; glCol[2] = 248.0f / 255.0f; glCol[3] = 0.45f;
                    }
                    if (shBlur > 0.5f || glRad > 0.5f) {
                        impl_->draw_sdf_box(ex, ey, ew, eh, er, zero4, zero4, 90.0f, 0.0f, zero4, shBlur, shCol, glRad, glCol, 0.0f, xf.active ? &xf : nullptr);
                    }
                } else {
                    if (elem.has_gradient) {
                        colorref_to_float4(elem.grad_color1, 1.0f, c1);
                        colorref_to_float4(elem.grad_color2, 1.0f, c2);
                    } else if (elem.has_custom_btn_color) {
                        colorref_to_float4(elem.btn_color, 1.0f, c1);
                        c2[0] = std::max(0.0f, c1[0] - 0.08f);
                        c2[1] = std::max(0.0f, c1[1] - 0.08f);
                        c2[2] = std::max(0.0f, c1[2] - 0.08f);
                        c2[3] = 1.0f;
                    } else {
                        c1[0] = 34.0f / 255.0f; c1[1] = 197.0f / 255.0f; c1[2] = 94.0f / 255.0f; c1[3] = 1.0f;
                        c2[0] = 22.0f / 255.0f; c2[1] = 163.0f / 255.0f; c2[2] = 74.0f / 255.0f; c2[3] = 1.0f;
                    }
                    if (elem.is_hovered) {
                        if (elem.has_hover_color) {
                            colorref_to_float4(elem.hover_color, 1.0f, c1);
                            std::memcpy(c2, c1, 16);
                        } else {
                            for (int k = 0; k < 3; ++k) {
                                c1[k] = std::min(1.0f, c1[k] + 0.1f);
                                c2[k] = std::min(1.0f, c2[k] + 0.1f);
                            }
                        }
                        if (glRad <= 0.1f) {
                            glRad = 6.0f;
                            glCol[0] = 34.0f / 255.0f; glCol[1] = 197.0f / 255.0f; glCol[2] = 94.0f / 255.0f; glCol[3] = 0.65f;
                        }
                    }
                    if (elem.is_pressed) {
                        if (elem.has_active_color) {
                            colorref_to_float4(elem.active_color, 1.0f, c1);
                            std::memcpy(c2, c1, 16);
                        } else {
                            for (int k = 0; k < 3; ++k) {
                                c1[k] = std::max(0.0f, c1[k] - 0.12f);
                                c2[k] = std::max(0.0f, c2[k] - 0.12f);
                            }
                        }
                    }
                    if (!elem.has_border) {
                        bW = 1.0f;
                        bCol[0] = 1.0f; bCol[1] = 1.0f; bCol[2] = 1.0f;
                        bCol[3] = elem.is_hovered ? 0.35f : 0.12f;
                    }
                    impl_->draw_sdf_box(ex, ey, ew, eh, er, c1, c2, elem.grad_angle, bW, bCol, shBlur, shCol, glRad, glCol, 0.0f, xf.active ? &xf : nullptr);
                }
            } else if (elem.type == "enter") {
                c1[0] = 24.0f / 255.0f; c1[1] = 24.0f / 255.0f; c1[2] = 27.0f / 255.0f; c1[3] = 0.92f;
                std::memcpy(c2, c1, 16);
                bW = elem.is_focused ? 2.0f : std::max(1.0f, bW);
                if (elem.is_focused) {
                    bCol[0] = 34.0f / 255.0f; bCol[1] = 197.0f / 255.0f; bCol[2] = 94.0f / 255.0f; bCol[3] = 1.0f;
                    glRad = 4.0f;
                    std::memcpy(glCol, bCol, 16);
                } else if (!elem.has_border) {
                    bCol[0] = 63.0f / 255.0f; bCol[1] = 63.0f / 255.0f; bCol[2] = 70.0f / 255.0f; bCol[3] = 1.0f;
                }
                impl_->draw_sdf_box(ex, ey, ew, eh, er, c1, c2, 90.0f, bW, bCol, shBlur, shCol, glRad, glCol, 0.0f, xf.active ? &xf : nullptr);
            } else if (elem.type == "label" || elem.type == "clock") {
                if (!hasGlass && (elem.has_gradient || elem.has_custom_btn_color || elem.has_border)) {
                    if (elem.has_gradient) {
                        colorref_to_float4(elem.grad_color1, (float)elem.bg_alpha / 255.0f, c1);
                        colorref_to_float4(elem.grad_color2, (float)elem.bg_alpha / 255.0f, c2);
                    } else if (elem.has_custom_btn_color) {
                        colorref_to_float4(elem.btn_color, 0.90f, c1);
                        std::memcpy(c2, c1, 16);
                    }
                    impl_->draw_sdf_box(ex, ey, ew, eh, er, c1, c2, elem.grad_angle, bW, bCol, shBlur, shCol, glRad, glCol, 0.0f, xf.active ? &xf : nullptr);
                }
            } else if (elem.type == "progress") {
                c1[0] = 39.0f / 255.0f; c1[1] = 39.0f / 255.0f; c1[2] = 42.0f / 255.0f; c1[3] = 0.9f;
                std::memcpy(c2, c1, 16);
                impl_->draw_sdf_box(ex, ey, ew, eh, er, c1, c2, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                float pct = clampf((float)elem.progress_val / 100.0f, 0.0f, 1.0f);
                if (pct > 0.005f) {
                    float f1[4] = { 34.0f / 255.0f, 197.0f / 255.0f, 94.0f / 255.0f, 1.0f };
                    float f2[4] = { 16.0f / 255.0f, 185.0f / 255.0f, 129.0f / 255.0f, 1.0f };
                    impl_->draw_sdf_box(ex, ey, ew * pct, eh, er, f1, f2, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                }
            } else if (elem.type == "slider") {
                float trackY = ey + eh * 0.5f - 3.0f;
                float tc[4] = { 63.0f / 255.0f, 63.0f / 255.0f, 70.0f / 255.0f, 1.0f };
                impl_->draw_sdf_box(ex, trackY, ew, 6.0f, 3.0f, tc, tc, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                float denom = (float)(elem.slider_max - elem.slider_min);
                float pct = denom > 0.0f ? clampf((float)(elem.slider_val - elem.slider_min) / denom, 0.0f, 1.0f) : 0.0f;
                float fc[4] = { 34.0f / 255.0f, 197.0f / 255.0f, 94.0f / 255.0f, 1.0f };
                if (pct > 0.005f) {
                    impl_->draw_sdf_box(ex, trackY, ew * pct, 6.0f, 3.0f, fc, fc, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                }
                float knobD = 16.0f;
                float knobX = ex + ew * pct - knobD * 0.5f;
                float knobY = ey + eh * 0.5f - knobD * 0.5f;
                float kc[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
                impl_->draw_sdf_box(knobX, knobY, knobD, knobD, knobD * 0.5f, kc, kc, 0.0f, 2.0f, fc, 4.0f, zero4, 0.0f, zero4);
            } else if (elem.type == "list") {
                c1[0] = 18.0f / 255.0f; c1[1] = 18.0f / 255.0f; c1[2] = 22.0f / 255.0f; c1[3] = 0.92f;
                std::memcpy(c2, c1, 16);
                bCol[0] = 39.0f / 255.0f; bCol[1] = 39.0f / 255.0f; bCol[2] = 42.0f / 255.0f; bCol[3] = 1.0f;
                impl_->draw_sdf_box(ex, ey, ew, eh, er, c1, c2, 90.0f, 1.0f, bCol, 0.0f, zero4, 0.0f, zero4);
            }
        }
    }

    // 5. Window outer SDF border
    if (state.win_border_width > 0) {
        float wb[4];
        colorref_to_float4(state.win_border_color, 1.0f, wb);
        impl_->draw_sdf_box(0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                            zero4, zero4, 0.0f, (float)state.win_border_width, wb, 0.0f, zero4, 0.0f, zero4);
    }

    // 6. Final crisp text/icon overlay slice + header + tooltip
    flush_overlay_slice(overlaySliceStart, elemCount, true, true);
    ID3D11ShaderResourceView* nullSRV = nullptr;

    // 7. Present to SwapChain backbuffer with SDF window rounded corner mask
    IDXGISwapChain* sc = impl_->swapChain1 ? static_cast<IDXGISwapChain*>(impl_->swapChain1) : impl_->swapChain;
    ID3D11Texture2D* backBuffer = nullptr;
    if (sc && SUCCEEDED(sc->GetBuffer(0, kIID_ID3D11Texture2D, (void**)&backBuffer)) && backBuffer) {
        ID3D11RenderTargetView* bbRTV = nullptr;
        if (SUCCEEDED(impl_->device->CreateRenderTargetView(backBuffer, nullptr, &bbRTV)) && bbRTV) {
            impl_->set_viewport(cw, ch);
            ctx->OMSetRenderTargets(1, &bbRTV, nullptr);
            ctx->ClearRenderTargetView(bbRTV, clearTransparent);
            ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);

            QuadConstants mqc = {};
            mqc.viewport[0] = (float)cw;
            mqc.viewport[1] = (float)ch;
            mqc.viewport[2] = 1.0f / (float)cw;
            mqc.viewport[3] = 1.0f / (float)ch;
            mqc.rect[0] = 0.0f;
            mqc.rect[1] = 0.0f;
            mqc.rect[2] = (float)cw;
            mqc.rect[3] = (float)ch;
            mqc.expand[2] = (state.app_border_radius > 0 && !state.is_maximized) ? (float)state.app_border_radius : 0.0f;
            mqc.kawase[0] = isOpaqueWindow ? 1.0f : 0.0f;
            Impl::set_uv_scale(mqc, cw, ch, impl_->sceneTarget.w, impl_->sceneTarget.h);
            impl_->update_constants(mqc);

            ctx->VSSetShader(impl_->vsFullscreen, nullptr, 0);
            ctx->PSSetShader(impl_->psWindowMask, nullptr, 0);
            ctx->PSSetSamplers(0, 1, &impl_->linearClampSampler);
            ctx->PSSetShaderResources(0, 1, &impl_->sceneTarget.srv);
            ctx->Draw(3, 0);

            ctx->PSSetShaderResources(0, 1, &nullSRV);
            ID3D11RenderTargetView* nullRTV = nullptr;
            ctx->OMSetRenderTargets(1, &nullRTV, nullptr);
            bbRTV->Release();
        }
        backBuffer->Release();

        sc->Present(impl_->usingDirectComp ? 0 : 1, 0);
        if (impl_->usingDirectComp && impl_->dcompDevice) {
            impl_->dcompDevice->Commit();
        }

        static bool s_trimmed_first_present = false;
        if (!s_trimmed_first_present) {
            s_trimmed_first_present = true;
            SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        }
        return true;
    }
    return false;
}

void GpuVdppRenderer::shutdown() {
    if (impl_) impl_->release_all();
}

#else

// =============================================================================
//  LINUX IMPLEMENTATION: OpenGL 3.3+ FBO Dual Kawase Blur + GLSL SDF Shaders
// =============================================================================

namespace {

typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef char GLchar;
typedef float GLfloat;
typedef unsigned int GLenum;

#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_ONE
#define GL_ONE 1
#endif

static const char* kGlVertShader = R"GLSL(
#version 330 core
uniform vec4 u_viewport;
uniform vec4 u_rect;
uniform vec4 u_expand;
uniform float u_fullscreen;
uniform vec4 u_xform25d;
uniform vec4 u_pivot25d;

out vec2 v_uv;
out vec2 v_pixelPos;
out vec2 v_localPos;

void main() {
    if (u_fullscreen > 0.5) {
        vec2 uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
        gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
        v_uv = vec2(uv.x, 1.0 - uv.y);
        v_pixelPos = uv * u_viewport.xy;
        v_localPos = v_pixelPos - (u_rect.xy + u_rect.zw * 0.5);
    } else {
        vec2 corners[4] = vec2[4](vec2(0,0), vec2(1,0), vec2(0,1), vec2(1,1));
        vec2 c = corners[gl_VertexID & 3];
        vec2 px = (u_rect.xy - u_expand.xy) + c * (u_rect.zw + u_expand.xy * 2.0);
        if (u_pivot25d.w > 0.5) {
            vec2 piv = u_pivot25d.xy;
            float dx = px.x - piv.x, dy = px.y - piv.y;
            float cz = cos(u_xform25d.z), sz = sin(u_xform25d.z);
            float x1 = dx * cz - dy * sz, y1 = dx * sz + dy * cz;
            float cy = cos(u_xform25d.y), sy = sin(u_xform25d.y);
            float x2 = x1 * cy, y2 = y1, z2 = -x1 * sy;
            float cx = cos(u_xform25d.x), sx = sin(u_xform25d.x);
            float x3 = x2, y3 = y2 * cx - z2 * sx, z3 = y2 * sx + z2 * cx + u_pivot25d.z;
            float D = max(120.0, u_xform25d.w);
            float w_clip = max(0.05, (D - z3) / D);
            float np_x = piv.x * u_viewport.z * 2.0 - 1.0;
            float np_y = 1.0 - piv.y * u_viewport.w * 2.0;
            gl_Position = vec4(np_x * w_clip + x3 * u_viewport.z * 2.0, np_y * w_clip - y3 * u_viewport.w * 2.0, 0.0, w_clip);
        } else {
            vec2 ndc = vec2(px.x * u_viewport.z * 2.0 - 1.0, 1.0 - px.y * u_viewport.w * 2.0);
            gl_Position = vec4(ndc, 0.0, 1.0);
        }
        v_uv = (u_expand.w < -0.5) ? c : vec2(px.x * u_viewport.z, 1.0 - px.y * u_viewport.w);
        v_pixelPos = px;
        v_localPos = px - (u_rect.xy + u_rect.zw * 0.5);
    }
}
)GLSL";

static const char* kGlVert3DShader = R"GLSL(
#version 330 core
layout(location=0) in vec3 a_pos;
layout(location=1) in vec3 a_norm;
layout(location=2) in vec2 a_uv;
uniform mat4 u_model;
uniform mat4 u_mvp;
out vec3 v_worldPos;
out vec3 v_worldNorm;
out vec2 v_uv;
void main() {
    vec4 wp = u_model * vec4(a_pos, 1.0);
    v_worldPos = wp.xyz;
    v_worldNorm = normalize(mat3(u_model) * a_norm);
    v_uv = a_uv;
    vec4 clip = u_mvp * vec4(a_pos, 1.0);
    clip.z = clip.z * 2.0 - clip.w;
    gl_Position = clip;
}
)GLSL";

static const char* kGlFrag3DShader = R"GLSL(
#version 330 core
in vec3 v_worldPos;
in vec3 v_worldNorm;
in vec2 v_uv;
uniform vec4 u_camPos;
uniform vec4 u_sunDir;
uniform vec4 u_sunColor;
uniform vec4 u_ambColor;
uniform vec4 u_baseColor;
uniform vec4 u_emitColor;
uniform vec4 u_pbr;
uniform vec4 u_fogColor;
uniform vec4 u_fogRange;
uniform float u_lightCount;
uniform vec4 u_pointPosRange[8];
uniform vec4 u_pointColorInt[8];
out vec4 fragColor;
void main() {
    vec3 N = normalize(v_worldNorm);
    vec3 V = normalize(u_camPos.xyz - v_worldPos);
    vec4 albedo = u_baseColor;
    float metal = clamp(u_pbr.x, 0.0, 1.0);
    float rough = clamp(u_pbr.y, 0.05, 1.0);
    float shin = mix(128.0, 6.0, rough);
    float spS = mix(0.25, 1.0, metal);
    vec3 F0 = mix(vec3(0.04), albedo.rgb, metal);
    vec3 lit = albedo.rgb * u_ambColor.rgb * u_ambColor.w;
    vec3 Ls = normalize(-u_sunDir.xyz);
    float NdotLs = max(dot(N, Ls), 0.0);
    if (NdotLs > 0.0) {
        vec3 Hs = normalize(Ls + V);
        float sp = pow(max(dot(N, Hs), 0.0), shin) * spS;
        lit += (albedo.rgb * (1.0 - metal * 0.65) * NdotLs + F0 * sp) * u_sunColor.rgb * u_sunColor.w;
    }
    int nl = int(u_lightCount);
    for (int i = 0; i < nl; ++i) {
        vec3 d = u_pointPosRange[i].xyz - v_worldPos;
        float dist = length(d);
        float rng = max(0.1, u_pointPosRange[i].w);
        if (dist < rng) {
            float att = clamp(1.0 - dist / rng, 0.0, 1.0);
            att *= att;
            vec3 L = d / max(0.0001, dist);
            float ndl = max(dot(N, L), 0.0);
            vec3 H = normalize(L + V);
            float sp = pow(max(dot(N, H), 0.0), shin) * spS;
            lit += (albedo.rgb * (1.0 - metal * 0.65) * ndl + F0 * sp) * u_pointColorInt[i].rgb * u_pointColorInt[i].w * att;
        }
    }
    lit += u_emitColor.rgb * u_emitColor.w;
    float outA = albedo.a;
    if (u_pbr.w > 0.5) {
        float fres = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), u_fogRange.w);
        outA = clamp(u_fogRange.z + fres * 0.45, 0.0, 1.0);
    }
    if (u_fogColor.w > 0.5) {
        float cd = length(u_camPos.xyz - v_worldPos);
        float ft = clamp((cd - u_fogRange.x) / max(0.1, u_fogRange.y - u_fogRange.x), 0.0, 1.0);
        lit = mix(lit, u_fogColor.rgb, ft);
    }
    fragColor = vec4(clamp(lit, 0.0, 1.0), outA);
}
)GLSL";

static const char* kGlFragBlitRounded = R"GLSL(
#version 330 core
uniform sampler2D u_tex;
uniform vec4 u_rect;
uniform vec4 u_expand;
in vec2 v_uv;
in vec2 v_localPos;
out vec4 fragColor;
float sdBoxR(vec2 p, vec2 hs, float r) {
    float rr = min(r, min(hs.x, hs.y));
    vec2 q = abs(p) - hs + rr;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rr;
}
void main() {
    vec4 c = texture(u_tex, vec2(v_uv.x, 1.0 - v_uv.y));
    float mask = 1.0;
    if (u_expand.z > 0.5) {
        float d = sdBoxR(v_localPos, u_rect.zw * 0.5, u_expand.z);
        mask = 1.0 - smoothstep(-0.75, 0.75, d);
    }
    if (mask <= 0.001) discard;
    fragColor = vec4(c.rgb, c.a * mask);
}
)GLSL";

static const char* kGlFragKawaseDown = R"GLSL(
#version 330 core
uniform sampler2D u_tex;
uniform vec2 u_texelSize;
uniform float u_offset;
uniform vec4 u_uvScale;
in vec2 v_uv;
out vec4 fragColor;
void main() {
    vec2 sc = (u_uvScale.x > 0.0) ? u_uvScale.xy : vec2(1.0);
    vec2 mx = (u_uvScale.z > 0.0) ? u_uvScale.zw : vec2(1.0);
    vec2 uv = v_uv * sc;
    vec2 hp = u_texelSize * u_offset;
    vec4 sum = texture(u_tex, clamp(uv, vec2(0.0), mx)) * 4.0;
    sum += texture(u_tex, clamp(uv - hp, vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + hp, vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + vec2(hp.x, -hp.y), vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + vec2(-hp.x, hp.y), vec2(0.0), mx));
    fragColor = sum * 0.125;
}
)GLSL";

static const char* kGlFragKawaseUp = R"GLSL(
#version 330 core
uniform sampler2D u_tex;
uniform vec2 u_texelSize;
uniform float u_offset;
uniform vec4 u_uvScale;
in vec2 v_uv;
out vec4 fragColor;
void main() {
    vec2 sc = (u_uvScale.x > 0.0) ? u_uvScale.xy : vec2(1.0);
    vec2 mx = (u_uvScale.z > 0.0) ? u_uvScale.zw : vec2(1.0);
    vec2 uv = v_uv * sc;
    vec2 hp = u_texelSize * u_offset;
    vec4 sum = vec4(0.0);
    sum += texture(u_tex, clamp(uv + vec2(-hp.x * 2.0, 0.0), vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + vec2(-hp.x, hp.y), vec2(0.0), mx)) * 2.0;
    sum += texture(u_tex, clamp(uv + vec2(0.0, hp.y * 2.0), vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + vec2(hp.x, hp.y), vec2(0.0), mx)) * 2.0;
    sum += texture(u_tex, clamp(uv + vec2(hp.x * 2.0, 0.0), vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + vec2(hp.x, -hp.y), vec2(0.0), mx)) * 2.0;
    sum += texture(u_tex, clamp(uv + vec2(0.0, -hp.y * 2.0), vec2(0.0), mx));
    sum += texture(u_tex, clamp(uv + vec2(-hp.x, -hp.y), vec2(0.0), mx)) * 2.0;
    fragColor = sum / 12.0;
}
)GLSL";

static const char* kGlFragGlass = R"GLSL(
#version 330 core
uniform sampler2D u_tex;
uniform vec4 u_viewport;
uniform vec4 u_rect;
uniform float u_radius;
uniform vec4 u_tint;
uniform float u_vibrancy;
uniform float u_noise;
uniform float u_masked;
uniform vec4 u_uvScale;
uniform vec4 u_capRect;
uniform vec4 u_borderColor;
uniform float u_borderWidth;
uniform vec4 u_highlightColor;
uniform float u_innerHighlight;
uniform float u_glassPreset;
uniform float u_noiseScale;
uniform float u_luminosityOpacity;
uniform vec4 u_liquidParams;
uniform vec2 u_mousePos;
uniform vec4 u_fluteParams;
uniform vec4 u_glassPack2;
in vec2 v_uv;
in vec2 v_pixelPos;
in vec2 v_localPos;
out vec4 fragColor;

float sdRoundedBox(vec2 p, vec2 b, float r) {
    float rr = min(r, min(b.x, b.y));
    vec2 q = abs(p) - b + rr;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rr;
}

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

vec2 pxToGlassUV(vec2 px, vec2 sc, vec2 mx) {
    if (u_capRect.z > 0.0) {
        float u = clamp((px.x - u_capRect.x) * u_capRect.z, 0.0, 1.0) * sc.x;
        float v = clamp(1.0 - (px.y - u_capRect.y) * u_capRect.w, 0.0, 1.0) * sc.y;
        return clamp(vec2(u, v), vec2(0.0), mx);
    }
    return clamp(vec2(px.x * u_viewport.z, 1.0 - px.y * u_viewport.w) * sc, vec2(0.0), mx);
}

void main() {
    float maskAlpha = 1.0;
    float d = -10.0;
    vec2 hs = u_rect.zw * 0.5;
    if (u_masked > 0.5) {
        d = sdRoundedBox(v_localPos, hs, u_radius);
        maskAlpha = 1.0 - smoothstep(-0.75, 0.75, d);
        if (maskAlpha <= 0.001) discard;
    }
    vec2 sc = (u_uvScale.x > 0.0) ? u_uvScale.xy : vec2(1.0);
    vec2 mx = (u_uvScale.z > 0.0) ? u_uvScale.zw : vec2(1.0);
    vec2 sampleUV = clamp(v_uv * sc, vec2(0.0), mx);
    if (u_capRect.z > 0.0) {
        float u = clamp((v_pixelPos.x - u_capRect.x) * u_capRect.z, 0.0, 1.0) * sc.x;
        float v = clamp(1.0 - (v_pixelPos.y - u_capRect.y) * u_capRect.w, 0.0, 1.0) * sc.y;
        sampleUV = clamp(vec2(u, v), vec2(0.0), mx);
    }

    int presetId = int(u_glassPreset + 0.5);
    bool isMica = (presetId == 4);
    bool isSmoked = (presetId == 5);
    bool isFluted = (presetId == 6) && (u_masked > 0.5);
    bool isPrism = (presetId == 7) && (u_masked > 0.5);
    bool isLiquid = (presetId == 3) && (u_masked > 0.5);
    bool isFrostbite = (presetId == 8) && (u_masked > 0.5);
    bool isCrt = (presetId == 9) && (u_masked > 0.5);
    bool isHexMesh = (presetId == 10) && (u_masked > 0.5);
    bool isDepthLayered = (presetId == 11) && (u_masked > 0.5);
    bool isBevelPreset = isLiquid || isPrism;
    vec2 grad2 = vec2(0.0);
    float bevelProfile = 0.0;
    vec3 surfN = vec3(0.0, 0.0, 1.0);
    float edgeThick = max(2.0, u_liquidParams.y);
    if (isBevelPreset) {
        float rr = min(u_radius, min(hs.x, hs.y));
        vec2 b = hs - rr;
        vec2 q = abs(v_localPos) - b;
        vec2 sgn = vec2(v_localPos.x >= 0.0 ? 1.0 : -1.0, v_localPos.y >= 0.0 ? 1.0 : -1.0);
        if (q.x > 0.0 && q.y > 0.0) {
            float lenQ = max(0.0001, length(q));
            grad2 = sgn * (q / lenQ);
        } else {
            float wDiag = clamp(0.5 + (q.x - q.y) * 0.25, 0.0, 1.0);
            vec2 gRaw = sgn * vec2(wDiag, 1.0 - wDiag);
            grad2 = gRaw / max(0.0001, length(gRaw));
        }
        float distIn = max(0.0, -d);
        float t = clamp(distIn / edgeThick, 0.0, 1.0);
        float oneMinusT = 1.0 - t;
        bevelProfile = oneMinusT * oneMinusT;
        float tilt = bevelProfile * 0.88;
        surfN = normalize(vec3(grad2 * tilt, sqrt(max(0.06, 1.0 - tilt * tilt * 0.85))));
    }

    float flutePhase = 0.0;
    float frostAmount = 0.0;
    float frostRidge = 0.0;
    float frostThaw = 0.0;
    float crtR2 = 0.0;
    float crtCurv = clamp((u_glassPack2.y > 0.001) ? u_glassPack2.y : 0.18, 0.0, 1.0);
    float depthInnerRim = 0.0;
    bool hasCursor = (u_mousePos.x > -5000.0 && u_mousePos.y > -5000.0);
    vec3 col;
    if (isFluted) {
        float fluteFreq = max(1.0, u_fluteParams.x);
        float fluteAmp = max(0.0, u_fluteParams.y);
        float ca = cos(u_fluteParams.z);
        float sa = sin(u_fluteParams.z);
        float uFlute = (v_localPos.x * ca + v_localPos.y * sa) / max(1.0, u_rect.z) + 0.5;
        flutePhase = uFlute * fluteFreq * 6.2831853;
        float shiftPx = sin(flutePhase) * fluteAmp * 18.0;
        vec2 refractPxPos = v_pixelPos - vec2(ca, sa) * shiftPx;
        col = texture(u_tex, pxToGlassUV(refractPxPos, sc, mx)).rgb;
    } else if (isFrostbite) {
        float distIn = max(0.0, -d);
        float frostDepth = max(24.0, min(hs.x, hs.y) * 0.65);
        float edgeBand = max(0.16, 1.0 - smoothstep(0.0, frostDepth, distIn));
        float thawRad = max(8.0, (u_glassPack2.x > 0.01) ? u_glassPack2.x : 95.0);
        if (hasCursor) {
            float dCur = length(v_pixelPos - u_mousePos);
            frostThaw = 1.0 - smoothstep(thawRad * 0.25, thawRad, dCur);
        }
        frostAmount = clamp(edgeBand * (1.0 - frostThaw * 0.96), 0.0, 1.0);

        vec2 vp = v_pixelPos / 18.0;
        vec2 ip = floor(vp);
        vec2 fp = fract(vp);
        float f1 = 10.0, f2 = 10.0;
        vec2 cellVec = vec2(0.0);
        for (int oy = -1; oy <= 1; ++oy) {
            for (int ox = -1; ox <= 1; ++ox) {
                vec2 nb = vec2(float(ox), float(oy));
                vec2 seed = hash22(ip + nb);
                vec2 diff = nb + seed - fp;
                float dd = length(diff);
                if (dd < f1) { f2 = f1; f1 = dd; cellVec = diff; }
                else if (dd < f2) { f2 = dd; }
            }
        }
        float ridge1 = 1.0 - smoothstep(0.0, 0.16, f2 - f1);
        vec2 vp2 = vp * 2.3 + vec2(3.7, 1.9);
        vec2 ip2 = floor(vp2);
        vec2 fp2 = fract(vp2);
        float f1b = 10.0, f2b = 10.0;
        for (int oy2 = -1; oy2 <= 1; ++oy2) {
            for (int ox2 = -1; ox2 <= 1; ++ox2) {
                vec2 nb2 = vec2(float(ox2), float(oy2));
                vec2 seed2 = hash22(ip2 + nb2);
                float dd2 = length(nb2 + seed2 - fp2);
                if (dd2 < f1b) { f2b = f1b; f1b = dd2; }
                else if (dd2 < f2b) { f2b = dd2; }
            }
        }
        float ridge2 = 1.0 - smoothstep(0.0, 0.18, f2b - f1b);
        frostRidge = clamp(ridge1 * 0.72 + ridge2 * 0.45, 0.0, 1.0);

        vec2 iceDir = cellVec / max(0.001, length(cellVec));
        float frostRefr = (u_liquidParams.x > 0.001) ? u_liquidParams.x : 0.28;
        vec2 iceShift = iceDir * (frostAmount * (0.45 + 0.55 * frostRidge) * frostRefr * 14.0);
        col = texture(u_tex, pxToGlassUV(v_pixelPos + iceShift, sc, mx)).rgb;
    } else if (isCrt) {
        vec2 normLocal = v_localPos / max(hs, vec2(1.0));
        crtR2 = dot(normLocal, normLocal);
        vec2 ctrPx = u_rect.xy + hs;
        vec2 distPx = ctrPx + v_localPos * (1.0 + crtCurv * crtR2 * 0.35);
        float dispPx = crtCurv * crtR2 * 2.5;
        float rC = texture(u_tex, pxToGlassUV(distPx + vec2(normLocal.x * dispPx, 0.0), sc, mx)).r;
        float gC = texture(u_tex, pxToGlassUV(distPx, sc, mx)).g;
        float bC = texture(u_tex, pxToGlassUV(distPx - vec2(normLocal.x * dispPx, 0.0), sc, mx)).b;
        col = vec3(rC, gC, bC);
    } else if (isDepthLayered) {
        float depthPar = max(0.0, (u_glassPack2.w > 0.001) ? u_glassPack2.w : 14.0);
        vec2 viewOff = hasCursor
            ? clamp((u_mousePos - (u_rect.xy + hs)) / max(hs, vec2(1.0)), vec2(-1.5), vec2(1.5))
            : vec2(0.25, -0.25);
        vec3 sDeep = texture(u_tex, pxToGlassUV(v_pixelPos - viewOff * depthPar, sc, mx)).rgb;
        vec3 sMid = texture(u_tex, pxToGlassUV(v_pixelPos - viewOff * (depthPar * 0.45), sc, mx)).rgb;
        col = mix(sDeep, sMid, 0.28);
        float dInner = sdRoundedBox(v_localPos + viewOff * (depthPar * 0.35), max(vec2(1.0), hs - 3.0), max(0.0, u_radius - 3.0));
        depthInnerRim = exp(-abs(dInner) * 0.45);
    } else if (isBevelPreset && bevelProfile > 0.0005) {
        float refractPx = bevelProfile * max(0.0, u_liquidParams.x) * edgeThick * 1.45;
        vec2 refractPxPos = v_pixelPos - grad2 * refractPx;
        float disp = max(0.0, u_liquidParams.z);
        if (disp > 0.0001) {
            float dispMult = isPrism ? 10.0 : 8.0;
            vec2 dispPx = grad2 * (bevelProfile * disp * edgeThick * dispMult);
            float rC = texture(u_tex, pxToGlassUV(refractPxPos + dispPx, sc, mx)).r;
            float gC = texture(u_tex, pxToGlassUV(refractPxPos, sc, mx)).g;
            float bC = texture(u_tex, pxToGlassUV(refractPxPos - dispPx, sc, mx)).b;
            col = vec3(rC, gC, bC);
        } else {
            col = texture(u_tex, pxToGlassUV(refractPxPos, sc, mx)).rgb;
        }
    } else {
        col = texture(u_tex, sampleUV).rgb;
    }

    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    col = clamp(mix(vec3(luma), col, u_vibrancy), 0.0, 1.0);
    if (presetId == 2 || isMica || u_luminosityOpacity > 0.001) {
        float lumOp = clamp(u_luminosityOpacity, 0.0, 1.0);
        if (lumOp > 0.001) {
            float tintLuma = dot(u_tint.rgb, vec3(0.2126, 0.7152, 0.0722));
            float targetLum = mix(0.22, 0.78, tintLuma);
            vec3 lumBalanced = mix(col, vec3(targetLum), 0.45);
            col = mix(col, lumBalanced, lumOp);
        }
    }
    float effTintA = isFrostbite ? (u_tint.a * (1.0 - frostThaw * 0.78)) : u_tint.a;
    col = mix(col, u_tint.rgb, effTintA);
    if (isFrostbite) {
        float vein = frostRidge * frostAmount;
        float sparkle = pow(frostRidge, 3.0) * frostAmount;
        col = clamp(col + vec3(0.32, 0.40, 0.46) * vein + vec3(0.28, 0.34, 0.38) * sparkle, 0.0, 1.0);
    } else if (isCrt) {
        float scanline = 0.78 + 0.22 * sin(v_pixelPos.y * 3.14159265);
        float subX = mod(floor(v_pixelPos.x), 3.0);
        vec3 grille = (subX < 0.5) ? vec3(1.16, 0.88, 0.88)
                    : ((subX < 1.5) ? vec3(0.88, 1.16, 0.88) : vec3(0.88, 0.88, 1.16));
        float vig = clamp(1.0 - crtR2 * (0.28 + crtCurv * 0.45), 0.35, 1.0);
        col = clamp(col * scanline * grille * vig, 0.0, 1.0);
    } else if (isHexMesh) {
        float hexSc = max(4.0, (u_glassPack2.z > 0.01) ? u_glassPack2.z : 16.0);
        float hexSpec = max(0.0, (u_liquidParams.w > 0.001) ? u_liquidParams.w : 0.85);
        vec2 hp = v_pixelPos / hexSc;
        vec2 hr = vec2(1.0, 1.7320508);
        vec2 hh = hr * 0.5;
        vec2 ha = mod(hp, hr) - hh;
        vec2 hb = mod(hp - hh, hr) - hh;
        vec2 gv = (dot(ha, ha) < dot(hb, hb)) ? ha : hb;
        vec2 cellId = hp - gv;
        vec2 cellCenterPx = cellId * hexSc;
        float hexDist = max(abs(gv.x), abs(gv.x) * 0.5 + abs(gv.y) * 0.8660254);
        float hexBorder = smoothstep(0.41, 0.49, hexDist);
        float hexFill = 1.0 - smoothstep(0.35, 0.48, hexDist);
        float hexProx = 0.0;
        float hexShimmer = 0.0;
        if (hasCursor) {
            float dc = length(cellCenterPx - u_mousePos);
            hexProx = exp(-(dc * dc) / (2.0 * 110.0 * 110.0));
            float ch = hash12(floor(cellId * 2.0 + 0.5));
            hexShimmer = 0.5 + 0.5 * sin(ch * 6.2831853 + dc * 0.035);
        }
        vec3 techCol = mix(vec3(0.22, 0.78, 1.0), vec3(0.55, 0.45, 1.0), hexShimmer);
        float tot = hexBorder * 0.14 + hexBorder * hexProx * 0.85 * hexSpec + hexFill * hexProx * 0.24 * hexSpec;
        col = clamp(col + techCol * tot, 0.0, 1.0);
    } else if (isDepthLayered) {
        float depthSpec = max(0.0, (u_liquidParams.w > 0.001) ? u_liquidParams.w : 0.80);
        float caust = depthInnerRim * 0.34 * depthSpec;
        col = clamp(col + u_highlightColor.rgb * caust, 0.0, 1.0);
    }
    vec2 noiseCoord = floor(gl_FragCoord.xy / max(0.5, u_noiseScale));
    col = clamp(col + (hash12(noiseCoord + vec2(0.37)) - 0.5) * u_noise, 0.0, 1.0);
    if (u_masked > 0.5) {
        if (isBevelPreset) {
            float specStr = max(0.0, u_liquidParams.w);
            if (specStr > 0.001) {
                vec3 V = vec3(0.0, 0.0, 1.0);
                float ndv = clamp(surfN.z, 0.0, 1.0);
                float edgeFresnel = bevelProfile * (0.28 + 0.72 * pow(1.0 - ndv, 2.2));
                vec3 L_studio = normalize(vec3(-0.45, -0.75, 0.48));
                vec3 H_studio = normalize(L_studio + V);
                float specStudio = pow(clamp(dot(surfN, H_studio), 0.0, 1.0), 34.0) * bevelProfile;

                vec3 lightVec = vec3(u_mousePos - v_pixelPos, 140.0);
                float lightDist = length(lightVec);
                vec3 L_mouse = lightVec / max(1.0, lightDist);
                vec3 H_mouse = normalize(L_mouse + V);
                float specBevel = pow(clamp(dot(surfN, H_mouse), 0.0, 1.0), 26.0) * bevelProfile;
                float cursorProx = exp(-(lightDist * lightDist) / (2.0 * 155.0 * 155.0));
                float surfaceSheen = pow(clamp(dot(surfN, H_mouse), 0.0, 1.0), 12.0) * cursorProx * 0.22;

                float specTotal = specStr * (specBevel * 0.95 + edgeFresnel * 0.40 + specStudio * 0.34 + surfaceSheen);
                col = clamp(col + u_highlightColor.rgb * specTotal, 0.0, 1.0);

                if (isPrism && bevelProfile > 0.001) {
                    vec2 mDir = u_mousePos - v_pixelPos;
                    float mLen = max(1.0, length(mDir));
                    float specAngle = dot(grad2, mDir / mLen) * 3.1415926 + bevelProfile * 4.5 + mLen * 0.015;
                    vec3 rainbow = 0.5 + 0.5 * cos(specAngle + vec3(0.0, 2.094395, 4.188790));
                    float iridStr = specStr * bevelProfile * (0.30 + 0.55 * cursorProx + 0.35 * specBevel);
                    col = clamp(col + rainbow * (iridStr * 0.65), 0.0, 1.0);
                }
            }
            if (u_innerHighlight > 0.001) {
                float localYNorm = v_localPos.y / max(1.0, hs.y);
                float rim = exp(min(0.0, d) * 0.85);
                float dirFactor = clamp(0.60 - 0.55 * localYNorm, 0.08, 1.0);
                float hlA = min(0.65, clamp(u_innerHighlight * rim * dirFactor * 0.45, 0.0, 1.0));
                col = mix(col, u_highlightColor.rgb, hlA);
            }
        } else if (isFluted) {
            float crest = pow(clamp(0.5 + 0.5 * cos(flutePhase), 0.0, 1.0), 8.0);
            float valley = pow(clamp(0.5 - 0.5 * cos(flutePhase), 0.0, 1.0), 6.0);
            float ribSpec = max(0.0, u_liquidParams.w) * crest * 0.32;
            col = clamp(col * (1.0 - valley * 0.08) + u_highlightColor.rgb * ribSpec, 0.0, 1.0);
            if (u_innerHighlight > 0.001) {
                float localYNorm = v_localPos.y / max(1.0, hs.y);
                float dirFactor = clamp(0.68 - 0.56 * localYNorm, 0.10, 1.0);
                float rim = exp(min(0.0, d) * 0.65);
                float sheenH = max(12.0, min(u_rect.w * 0.42, 44.0));
                float topSheen = clamp(1.0 - (v_pixelPos.y - u_rect.y) / sheenH, 0.0, 1.0);
                float hlA = min(0.80, clamp(u_innerHighlight * (rim * dirFactor * 0.65 + topSheen * topSheen * 0.14), 0.0, 1.0));
                col = mix(col, u_highlightColor.rgb, hlA);
            }
        } else if (u_innerHighlight > 0.001) {
            if (isSmoked) {
                float localXNorm = v_localPos.x / max(1.0, hs.x);
                float localYNorm = v_localPos.y / max(1.0, hs.y);
                float sharpDir = clamp(0.85 - 0.65 * localYNorm - 0.32 * localXNorm, 0.05, 1.0);
                float sharpRim = exp(min(0.0, d) * 1.45);
                float specBoost = 0.55 + 0.45 * clamp(u_liquidParams.w, 0.0, 1.5);
                float sheenH = max(12.0, min(u_rect.w * 0.42, 44.0));
                float topSheen = clamp(1.0 - (v_pixelPos.y - u_rect.y) / sheenH, 0.0, 1.0);
                float hlA = min(0.95, clamp(u_innerHighlight * sharpRim * sharpDir * specBoost * 0.92 + topSheen * topSheen * 0.08, 0.0, 1.0));
                col = mix(col, u_highlightColor.rgb, hlA);
            } else if (presetId == 2 || isMica) {
                float localXNorm = v_localPos.x / max(1.0, hs.x);
                float localYNorm = v_localPos.y / max(1.0, hs.y);
                float topLeftFactor = clamp(0.72 - 0.50 * localYNorm - 0.24 * localXNorm, 0.12, 1.0);
                float rim = exp(min(0.0, d) * 0.55);
                float sheenH = max(14.0, min(u_rect.w * 0.45, 48.0));
                float topSheen = clamp(1.0 - (v_pixelPos.y - u_rect.y) / sheenH, 0.0, 1.0);
                float leftSheenW = max(12.0, min(u_rect.z * 0.25, 32.0));
                float leftSheen = clamp(1.0 - (v_pixelPos.x - u_rect.x) / leftSheenW, 0.0, 1.0);
                float hlA = min(0.90, clamp(u_innerHighlight * (rim * topLeftFactor * 0.85 + topSheen * topSheen * 0.16 + leftSheen * leftSheen * 0.08), 0.0, 1.0));
                col = mix(col, u_highlightColor.rgb, hlA);
            } else {
                float localYNorm = v_localPos.y / max(1.0, hs.y);
                float dirFactor = clamp(0.68 - 0.56 * localYNorm, 0.10, 1.0);
                float rim = exp(min(0.0, d) * 0.65);
                float sheenH = max(12.0, min(u_rect.w * 0.42, 44.0));
                float topSheen = clamp(1.0 - (v_pixelPos.y - u_rect.y) / sheenH, 0.0, 1.0);
                float hlA = min(0.85, clamp(u_innerHighlight * (rim * dirFactor * 0.72 + topSheen * topSheen * 0.14), 0.0, 1.0));
                col = mix(col, u_highlightColor.rgb, hlA);
            }
        }
        if (u_borderWidth > 0.01 && u_borderColor.a > 0.001) {
            float bMask = smoothstep(-0.75, 0.75, d + u_borderWidth) * maskAlpha;
            col = mix(col, u_borderColor.rgb, bMask * u_borderColor.a);
        }
    }
    fragColor = vec4(col, maskAlpha);
}
)GLSL";

static const char* kGlFragBlit = R"GLSL(
#version 330 core
uniform sampler2D u_tex;
uniform float u_flipY;
in vec2 v_uv;
out vec4 fragColor;
void main() {
    vec2 uv = (u_flipY > 0.5) ? vec2(v_uv.x, 1.0 - v_uv.y) : v_uv;
    fragColor = texture(u_tex, uv);
}
)GLSL";

static const char* kGlFragWindowMask = R"GLSL(
#version 330 core
uniform sampler2D u_tex;
uniform vec4 u_rect;
uniform float u_radius;
uniform float u_opaque;
in vec2 v_uv;
in vec2 v_localPos;
out vec4 fragColor;
float sdRoundedBox(vec2 p, vec2 b, float r) {
    float rr = min(r, min(b.x, b.y));
    vec2 q = abs(p) - b + rr;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rr;
}
void main() {
    vec4 c = texture(u_tex, v_uv);
    float mask = 1.0;
    if (u_radius > 0.5) {
        float d = sdRoundedBox(v_localPos, u_rect.zw * 0.5, u_radius);
        mask = 1.0 - smoothstep(-0.75, 0.75, d);
    }
    if (mask <= 0.001) discard;
    float outA = (u_opaque > 0.5) ? 1.0 : clamp(c.a, 0.0, 1.0);
    fragColor = vec4(c.rgb * mask, outA * mask);
}
)GLSL";

static const char* kGlFragSdf = R"GLSL(
#version 330 core
uniform vec4 u_rect;
uniform vec4 u_expand;
uniform vec4 u_color1;
uniform vec4 u_color2;
uniform vec4 u_borderColor;
uniform vec4 u_shadowColor;
uniform vec4 u_glowColor;
uniform vec4 u_effects;
in vec2 v_localPos;
out vec4 fragColor;

float sdRoundedBox(vec2 p, vec2 b, float r) {
    float rr = min(r, min(b.x, b.y));
    vec2 q = abs(p) - b + rr;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - rr;
}

void main() {
    vec2 hs = u_rect.zw * 0.5;
    if (u_effects.w > 2.5) {
        float dc = length(v_localPos) - hs.x;
        float ac = (1.0 - smoothstep(-1.0, 1.0, dc)) * u_color1.a;
        if (ac <= 0.001) discard;
        fragColor = vec4(u_color1.rgb, ac);
        return;
    }
    float d = sdRoundedBox(v_localPos, hs, u_expand.z);
    float fillMask = 1.0 - smoothstep(-0.75, 0.75, d);
    vec2 dir = vec2(cos(u_effects.z), sin(u_effects.z));
    float span = max(1.0, abs(hs.x * dir.x) + abs(hs.y * dir.y));
    float gt = clamp(dot(v_localPos, dir) / (span * 2.0) + 0.5, 0.0, 1.0);
    vec4 fillCol = mix(u_color1, u_color2, gt);
    float bw = u_expand.w;
    if (bw > 0.01 && u_borderColor.a > 0.001) {
        float bm = smoothstep(-0.75, 0.75, d + bw) * fillMask;
        fillCol.rgb = mix(fillCol.rgb, u_borderColor.rgb, bm * u_borderColor.a);
        fillCol.a = max(fillCol.a, u_borderColor.a * bm);
    }
    vec4 outCol = vec4(0.0);
    if (u_effects.x > 0.5 && u_shadowColor.a > 0.001) {
        float ds = sdRoundedBox(v_localPos - vec2(0.0, u_effects.x * 0.35), hs, u_expand.z);
        float sa = (1.0 - smoothstep(0.0, u_effects.x * 1.4, ds)) * u_shadowColor.a * 0.65 * (1.0 - fillMask);
        outCol = vec4(u_shadowColor.rgb, sa);
    }
    if (u_effects.y > 0.5 && u_glowColor.a > 0.001) {
        float ga = exp(-max(0.0, d) / max(1.0, u_effects.y * 0.45)) * u_glowColor.a * 0.65 * (1.0 - fillMask);
        outCol.rgb = mix(outCol.rgb, u_glowColor.rgb, clamp(ga / max(0.001, outCol.a + ga), 0.0, 1.0));
        outCol.a = clamp(outCol.a + ga, 0.0, 1.0);
    }
    float fa = fillCol.a * fillMask;
    vec3 rgb = mix(outCol.rgb, fillCol.rgb, fa);
    float a = clamp(outCol.a * (1.0 - fa) + fa, 0.0, 1.0);
    if (a <= 0.001) discard;
    fragColor = vec4(rgb, a);
}
)GLSL";

struct GlFboTex {
    GLuint fbo = 0;
    GLuint tex = 0;
    int w = 0;
    int h = 0;
};

} // namespace

struct GpuVdppRenderer::Impl {
    void* gl_lib = nullptr;
    bool initialized = false;
    int width = 0;
    int height = 0;

    GLuint vao = 0;
    GLuint progDown = 0;
    GLuint progUp = 0;
    GLuint progGlass = 0;
    GLuint progSdf = 0;
    GLuint progBlit = 0;
    GLuint progBlitRounded = 0;
    GLuint progWindowMask = 0;
    GLuint prog3D = 0;
    GlFboTex fboScene;
    GlFboTex fboSceneCopy;
    GlFboTex fboScene3D;
    GLuint overlayTex = 0;
    int overlayW = 0, overlayH = 0;
    std::vector<uint32_t> tmpOverlayPixels;
    GLuint rboDepth3D = 0;
    int rboW = 0, rboH = 0;
    GlFboTex fboKawase[kMaxKawaseLevels];
    struct MicaCacheEntryGL {
        GlFboTex ft;
        int capX0 = 0, capY0 = 0, capW = 0, capH = 0;
        int activeW = 0, activeH = 0, totalW = 0, totalH = 0;
        float blurRadius = -1.0f;
        int passes = 0;
        uint64_t generation = 0;
        bool valid = false;
    };
    std::unordered_map<std::string, MicaCacheEntryGL> micaCache;
    std::unordered_map<std::string, GLuint> glMeshVAOs;
    std::unordered_map<std::string, GLuint> glMeshVBOs;
    std::unordered_map<std::string, GLuint> glMeshIBOs;
    std::unordered_map<std::string, GLsizei> glMeshCounts;

    void* (*p_glXGetProcAddressARB)(const unsigned char*) = nullptr;
    GLuint (*p_glCreateShader)(GLenum) = nullptr;
    void (*p_glShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (*p_glCompileShader)(GLuint) = nullptr;
    void (*p_glGetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    GLuint (*p_glCreateProgram)(void) = nullptr;
    void (*p_glAttachShader)(GLuint, GLuint) = nullptr;
    void (*p_glLinkProgram)(GLuint) = nullptr;
    void (*p_glGetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*p_glDeleteShader)(GLuint) = nullptr;
    void (*p_glDeleteProgram)(GLuint) = nullptr;
    void (*p_glUseProgram)(GLuint) = nullptr;
    GLint (*p_glGetUniformLocation)(GLuint, const GLchar*) = nullptr;
    void (*p_glUniform1f)(GLint, GLfloat) = nullptr;
    void (*p_glUniform2f)(GLint, GLfloat, GLfloat) = nullptr;
    void (*p_glUniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (*p_glGenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (*p_glDeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    void (*p_glBindFramebuffer)(GLenum, GLuint) = nullptr;
    void (*p_glFramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    GLenum (*p_glCheckFramebufferStatus)(GLenum) = nullptr;
    void (*p_glGenVertexArrays)(GLsizei, GLuint*) = nullptr;
    void (*p_glDeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
    void (*p_glBindVertexArray)(GLuint) = nullptr;
    void (*p_glActiveTexture)(GLenum) = nullptr;
    void (*p_glUniformMatrix4fv)(GLint, GLsizei, unsigned char, const GLfloat*) = nullptr;
    void (*p_glUniform4fv)(GLint, GLsizei, const GLfloat*) = nullptr;
    void (*p_glGenBuffers)(GLsizei, GLuint*) = nullptr;
    void (*p_glDeleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void (*p_glBindBuffer)(GLenum, GLuint) = nullptr;
    void (*p_glBufferData)(GLenum, ptrdiff_t, const void*, GLenum) = nullptr;
    void (*p_glEnableVertexAttribArray)(GLuint) = nullptr;
    void (*p_glVertexAttribPointer)(GLuint, GLint, GLenum, unsigned char, GLsizei, const void*) = nullptr;
    void (*p_glGenRenderbuffers)(GLsizei, GLuint*) = nullptr;
    void (*p_glDeleteRenderbuffers)(GLsizei, const GLuint*) = nullptr;
    void (*p_glBindRenderbuffer)(GLenum, GLuint) = nullptr;
    void (*p_glRenderbufferStorage)(GLenum, GLenum, GLsizei, GLsizei) = nullptr;
    void (*p_glFramebufferRenderbuffer)(GLenum, GLenum, GLenum, GLuint) = nullptr;

    template <typename Fn>
    bool load_proc(Fn& out, const char* sym) {
        if (!p_glXGetProcAddressARB) return false;
        out = reinterpret_cast<Fn>(p_glXGetProcAddressARB(reinterpret_cast<const unsigned char*>(sym)));
        return out != nullptr;
    }

    GLuint build_program(const char* vsrc, const char* fsrc) {
        GLuint vs = p_glCreateShader(GL_VERTEX_SHADER);
        p_glShaderSource(vs, 1, &vsrc, nullptr);
        p_glCompileShader(vs);
        GLint ok = 0;
        p_glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
        if (!ok) { p_glDeleteShader(vs); return 0; }

        GLuint fs = p_glCreateShader(GL_FRAGMENT_SHADER);
        p_glShaderSource(fs, 1, &fsrc, nullptr);
        p_glCompileShader(fs);
        p_glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
        if (!ok) { p_glDeleteShader(vs); p_glDeleteShader(fs); return 0; }

        GLuint prog = p_glCreateProgram();
        p_glAttachShader(prog, vs);
        p_glAttachShader(prog, fs);
        p_glLinkProgram(prog);
        p_glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        p_glDeleteShader(vs);
        p_glDeleteShader(fs);
        if (!ok) { p_glDeleteProgram(prog); return 0; }
        return prog;
    }

    bool ensure_fbo(GlFboTex& ft, int w, int h) {
        w = std::max(1, w);
        h = std::max(1, h);
        if (ft.fbo && ft.w == w && ft.h == h) return true;
        if (ft.fbo) { p_glDeleteFramebuffers(1, &ft.fbo); ft.fbo = 0; }
        if (ft.tex) { glDeleteTextures(1, &ft.tex); ft.tex = 0; }

        glGenTextures(1, &ft.tex);
        glBindTexture(GL_TEXTURE_2D, ft.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        p_glGenFramebuffers(1, &ft.fbo);
        p_glBindFramebuffer(GL_FRAMEBUFFER, ft.fbo);
        p_glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ft.tex, 0);
        bool complete = (p_glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
        p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
        ft.w = w;
        ft.h = h;
        return complete;
    }

    void release_all() {
        if (initialized && p_glDeleteProgram) {
            if (progDown) p_glDeleteProgram(progDown);
            if (progUp) p_glDeleteProgram(progUp);
            if (progGlass) p_glDeleteProgram(progGlass);
            if (progSdf) p_glDeleteProgram(progSdf);
            if (progBlit) p_glDeleteProgram(progBlit);
            if (progBlitRounded) p_glDeleteProgram(progBlitRounded);
            if (progWindowMask) p_glDeleteProgram(progWindowMask);
            if (prog3D) p_glDeleteProgram(prog3D);
            if (overlayTex) glDeleteTextures(1, &overlayTex);
            if (rboDepth3D && p_glDeleteRenderbuffers) p_glDeleteRenderbuffers(1, &rboDepth3D);
            if (vao && p_glDeleteVertexArrays) p_glDeleteVertexArrays(1, &vao);
            auto free_fbo = [&](GlFboTex& ft) {
                if (ft.fbo && p_glDeleteFramebuffers) p_glDeleteFramebuffers(1, &ft.fbo);
                if (ft.tex) glDeleteTextures(1, &ft.tex);
                ft = {};
            };
            free_fbo(fboScene);
            free_fbo(fboSceneCopy);
            free_fbo(fboScene3D);
            for (int i = 0; i < kMaxKawaseLevels; ++i) free_fbo(fboKawase[i]);
            for (auto& kv : micaCache) free_fbo(kv.second.ft);
            micaCache.clear();
            for (auto& kv : glMeshVAOs) if (kv.second && p_glDeleteVertexArrays) p_glDeleteVertexArrays(1, &kv.second);
            for (auto& kv : glMeshVBOs) if (kv.second && p_glDeleteBuffers) p_glDeleteBuffers(1, &kv.second);
            for (auto& kv : glMeshIBOs) if (kv.second && p_glDeleteBuffers) p_glDeleteBuffers(1, &kv.second);
            glMeshVAOs.clear(); glMeshVBOs.clear(); glMeshIBOs.clear(); glMeshCounts.clear();
        }
        progDown = progUp = progGlass = progSdf = progBlit = progBlitRounded = progWindowMask = prog3D = vao = rboDepth3D = overlayTex = 0;
        overlayW = overlayH = 0;
        if (gl_lib) { dlclose(gl_lib); gl_lib = nullptr; }
        initialized = false;
    }
};

GpuVdppRenderer::GpuVdppRenderer() : impl_(std::make_unique<Impl>()) {}
GpuVdppRenderer::~GpuVdppRenderer() { shutdown(); }

const char* GpuVdppRenderer::name() const {
    return "GpuVdppRenderer (OpenGL 3.3+ Dual Kawase SDF)";
}

void GpuVdppRenderer::invalidate_backdrop() {}

bool GpuVdppRenderer::initialize(HWND hwnd, int width, int height) {
    (void)hwnd;
    if (GrassHAL::is_freestanding()) return false;
    impl_->width = std::max(1, width);
    impl_->height = std::max(1, height);

    const char* disp = std::getenv("DISPLAY");
    if (!disp || !disp[0]) {
        return false;
    }
    impl_->gl_lib = dlopen("libGL.so.1", RTLD_LAZY);
    if (!impl_->gl_lib) return false;

    impl_->p_glXGetProcAddressARB = reinterpret_cast<void* (*)(const unsigned char*)>(
        dlsym(impl_->gl_lib, "glXGetProcAddressARB"));
    if (!impl_->p_glXGetProcAddressARB) {
        impl_->release_all();
        return false;
    }

    using glXGetCurrentContextFn = void* (*)();
    auto p_glXGetCurrentContext = reinterpret_cast<glXGetCurrentContextFn>(
        dlsym(impl_->gl_lib, "glXGetCurrentContext"));
    if (!p_glXGetCurrentContext || !p_glXGetCurrentContext()) {
        impl_->release_all();
        return false;
    }

    if (!impl_->load_proc(impl_->p_glCreateShader, "glCreateShader") ||
        !impl_->load_proc(impl_->p_glShaderSource, "glShaderSource") ||
        !impl_->load_proc(impl_->p_glCompileShader, "glCompileShader") ||
        !impl_->load_proc(impl_->p_glGetShaderiv, "glGetShaderiv") ||
        !impl_->load_proc(impl_->p_glCreateProgram, "glCreateProgram") ||
        !impl_->load_proc(impl_->p_glAttachShader, "glAttachShader") ||
        !impl_->load_proc(impl_->p_glLinkProgram, "glLinkProgram") ||
        !impl_->load_proc(impl_->p_glGetProgramiv, "glGetProgramiv") ||
        !impl_->load_proc(impl_->p_glDeleteShader, "glDeleteShader") ||
        !impl_->load_proc(impl_->p_glDeleteProgram, "glDeleteProgram") ||
        !impl_->load_proc(impl_->p_glUseProgram, "glUseProgram") ||
        !impl_->load_proc(impl_->p_glGetUniformLocation, "glGetUniformLocation") ||
        !impl_->load_proc(impl_->p_glUniform1f, "glUniform1f") ||
        !impl_->load_proc(impl_->p_glUniform2f, "glUniform2f") ||
        !impl_->load_proc(impl_->p_glUniform4f, "glUniform4f") ||
        !impl_->load_proc(impl_->p_glGenFramebuffers, "glGenFramebuffers") ||
        !impl_->load_proc(impl_->p_glDeleteFramebuffers, "glDeleteFramebuffers") ||
        !impl_->load_proc(impl_->p_glBindFramebuffer, "glBindFramebuffer") ||
        !impl_->load_proc(impl_->p_glFramebufferTexture2D, "glFramebufferTexture2D") ||
        !impl_->load_proc(impl_->p_glCheckFramebufferStatus, "glCheckFramebufferStatus") ||
        !impl_->load_proc(impl_->p_glGenVertexArrays, "glGenVertexArrays") ||
        !impl_->load_proc(impl_->p_glDeleteVertexArrays, "glDeleteVertexArrays") ||
        !impl_->load_proc(impl_->p_glBindVertexArray, "glBindVertexArray") ||
        !impl_->load_proc(impl_->p_glActiveTexture, "glActiveTexture")) {
        impl_->release_all();
        return false;
    }

    impl_->progDown = impl_->build_program(kGlVertShader, kGlFragKawaseDown);
    impl_->progUp = impl_->build_program(kGlVertShader, kGlFragKawaseUp);
    impl_->progGlass = impl_->build_program(kGlVertShader, kGlFragGlass);
    impl_->progSdf = impl_->build_program(kGlVertShader, kGlFragSdf);
    impl_->progBlit = impl_->build_program(kGlVertShader, kGlFragBlit);
    impl_->progBlitRounded = impl_->build_program(kGlVertShader, kGlFragBlitRounded);
    impl_->progWindowMask = impl_->build_program(kGlVertShader, kGlFragWindowMask);
    impl_->prog3D = impl_->build_program(kGlVert3DShader, kGlFrag3DShader);
    impl_->load_proc(impl_->p_glUniformMatrix4fv, "glUniformMatrix4fv");
    impl_->load_proc(impl_->p_glUniform4fv, "glUniform4fv");
    impl_->load_proc(impl_->p_glGenBuffers, "glGenBuffers");
    impl_->load_proc(impl_->p_glDeleteBuffers, "glDeleteBuffers");
    impl_->load_proc(impl_->p_glBindBuffer, "glBindBuffer");
    impl_->load_proc(impl_->p_glBufferData, "glBufferData");
    impl_->load_proc(impl_->p_glEnableVertexAttribArray, "glEnableVertexAttribArray");
    impl_->load_proc(impl_->p_glVertexAttribPointer, "glVertexAttribPointer");
    impl_->load_proc(impl_->p_glGenRenderbuffers, "glGenRenderbuffers");
    impl_->load_proc(impl_->p_glDeleteRenderbuffers, "glDeleteRenderbuffers");
    impl_->load_proc(impl_->p_glBindRenderbuffer, "glBindRenderbuffer");
    impl_->load_proc(impl_->p_glRenderbufferStorage, "glRenderbufferStorage");
    impl_->load_proc(impl_->p_glFramebufferRenderbuffer, "glFramebufferRenderbuffer");
    if (!impl_->progDown || !impl_->progUp || !impl_->progGlass || !impl_->progSdf || !impl_->progBlit || !impl_->progWindowMask) {
        impl_->release_all();
        return false;
    }

    impl_->p_glGenVertexArrays(1, &impl_->vao);
    if (!impl_->ensure_fbo(impl_->fboScene, impl_->width, impl_->height) ||
        !impl_->ensure_fbo(impl_->fboSceneCopy, impl_->width, impl_->height)) {
        impl_->release_all();
        return false;
    }
    for (int i = 0; i < kMaxKawaseLevels; ++i) {
        if (!impl_->ensure_fbo(impl_->fboKawase[i], std::max(1, impl_->width >> (i + 1)), std::max(1, impl_->height >> (i + 1)))) {
            impl_->release_all();
            return false;
        }
    }

    impl_->initialized = true;
    return true;
}

void GpuVdppRenderer::resize(int width, int height) {
    if (!impl_->initialized) return;
    impl_->width = std::max(1, width);
    impl_->height = std::max(1, height);
    impl_->ensure_fbo(impl_->fboScene, impl_->width, impl_->height);
    impl_->ensure_fbo(impl_->fboSceneCopy, impl_->width, impl_->height);
    for (int i = 0; i < kMaxKawaseLevels; ++i) {
        impl_->ensure_fbo(impl_->fboKawase[i], std::max(1, impl_->width >> (i + 1)), std::max(1, impl_->height >> (i + 1)));
    }
}

bool GpuVdppRenderer::render_frame(const GuiRenderState& state, void* native_paint_ctx) {
    (void)native_paint_ctx;
    if (!impl_->initialized) return false;
    if (state.width != impl_->width || state.height != impl_->height) {
        resize(state.width, state.height);
    }

    int cw = impl_->width;
    int ch = impl_->height;
    impl_->p_glBindVertexArray(impl_->vao);

    if (!impl_->overlayTex || impl_->overlayW != cw || impl_->overlayH != ch) {
        if (impl_->overlayTex) glDeleteTextures(1, &impl_->overlayTex);
        glGenTextures(1, &impl_->overlayTex);
        glBindTexture(GL_TEXTURE_2D, impl_->overlayTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, cw, ch, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        impl_->overlayW = cw;
        impl_->overlayH = ch;
    }

    const bool hasGlWinBlur = (state.window_blur.blur_radius > 0.01f || state.window_is_glass);
    const bool isOpaqueGlWindow = (!hasGlWinBlur && state.bg_alpha >= 255);
    const float glWinAlpha = isOpaqueGlWindow ? 1.0f : clampf((float)state.bg_alpha / 255.0f, 0.0f, 1.0f);

    impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, impl_->fboScene.fbo);
    glViewport(0, 0, cw, ch);
    if (isOpaqueGlWindow) {
        glClearColor(GetRValue(state.bg_color) / 255.0f, GetGValue(state.bg_color) / 255.0f, GetBValue(state.bg_color) / 255.0f, 1.0f);
    } else {
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    }
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    auto draw_gl_sdf = [&](float x, float y, float w, float h, float rad,
                           const float c1[4], const float c2[4], float gradAngleDeg,
                           float bw, const float bc[4], float shBlur, const float sc[4],
                           float glRad, const float gc[4], float mode = 0.0f,
                           float rX = 0.0f, float rY = 0.0f, float rZ = 0.0f,
                           float pD = 900.0f, float pX = 0.0f, float pY = 0.0f, float dZ = 0.0f, bool has25 = false) {
        constexpr float kD2R = 3.1415926535f / 180.0f;
        float ex = std::max(2.0f, std::max(shBlur * 1.6f, glRad * 1.6f));
        impl_->p_glUseProgram(impl_->progSdf);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_viewport"), (float)cw, (float)ch, 1.0f / cw, 1.0f / ch);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_rect"), x, y, w, h);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_expand"), ex, ex, rad, bw);
        impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_fullscreen"), 0.0f);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_xform25d"), rX * kD2R, rY * kD2R, rZ * kD2R, pD);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_pivot25d"), pX, pY, dZ, has25 ? 1.0f : 0.0f);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_color1"), c1[0], c1[1], c1[2], c1[3]);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_color2"), c2[0], c2[1], c2[2], c2[3]);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_borderColor"), bc[0], bc[1], bc[2], bc[3]);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_shadowColor"), sc[0], sc[1], sc[2], sc[3]);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_glowColor"), gc[0], gc[1], gc[2], gc[3]);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progSdf, "u_effects"),
            shBlur, glRad, gradAngleDeg * kD2R, mode);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    };

    const float zero4[4] = { 0, 0, 0, 0 };
    // 1. Background gradient
    {
        float bgTop[4] = {
            std::min(1.0f, (GetRValue(state.bg_color) + 5) / 255.0f),
            std::min(1.0f, (GetGValue(state.bg_color) + 5) / 255.0f),
            std::min(1.0f, (GetBValue(state.bg_color) + 6) / 255.0f),
            glWinAlpha
        };
        float bgBot[4];
        colorref_to_float4(state.bg_color, glWinAlpha, bgBot);
        draw_gl_sdf(0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                    bgTop, bgBot, 90.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
    }

    // 2. Particles
    if (state.particles_active && state.particles && !state.particles->empty()) {
        for (const auto& p : *state.particles) {
            float pcol[4];
            colorref_to_float4(state.particle_color, clampf(p.alpha / 255.0f, 0.0f, 1.0f), pcol);
            draw_gl_sdf(p.x - p.size * 0.5f, p.y - p.size * 0.5f, p.size, p.size, p.size * 0.5f,
                        pcol, pcol, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4, 3.0f);
        }
    }

    // 3. Header bar
    if (state.is_modern_frameless && state.header_style != HeaderStyle::None) {
        float hH = (float)state.header_bar_height;
        float hc1[4], hc2[4];
        if (state.header_style == HeaderStyle::Emerald) {
            hc1[0] = 6.0f / 255.0f; hc1[1] = 78.0f / 255.0f; hc1[2] = 59.0f / 255.0f; hc1[3] = 1.0f;
            hc2[0] = 2.0f / 255.0f; hc2[1] = 44.0f / 255.0f; hc2[2] = 34.0f / 255.0f; hc2[3] = 1.0f;
        } else if (state.header_style == HeaderStyle::Glass) {
            hc1[0] = 30.0f / 255.0f; hc1[1] = 41.0f / 255.0f; hc1[2] = 59.0f / 255.0f; hc1[3] = 0.55f;
            hc2[0] = 15.0f / 255.0f; hc2[1] = 23.0f / 255.0f; hc2[2] = 42.0f / 255.0f; hc2[3] = 0.40f;
        } else if (state.has_custom_header_color) {
            colorref_to_float4(state.header_bg_color, 1.0f, hc1);
            std::memcpy(hc2, hc1, 16);
        } else {
            hc1[0] = 15.0f / 255.0f; hc1[1] = 23.0f / 255.0f; hc1[2] = 42.0f / 255.0f; hc1[3] = 0.85f;
            std::memcpy(hc2, hc1, 16);
        }
        draw_gl_sdf(0.0f, 0.0f, (float)cw, hH, 0.0f, hc1, hc2, 90.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
        float divCol[4] = { 1.0f, 1.0f, 1.0f, 0.08f };
        draw_gl_sdf(0.0f, hH - 1.0f, (float)cw, 1.0f, 0.0f, divCol, divCol, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
    }

    auto set_gl_uv_scale = [&](GLuint prog, int aw, int ah, int tw, int th) {
        float ftw = (float)std::max(1, tw), fth = (float)std::max(1, th);
        float faw = (float)std::max(1, aw), fah = (float)std::max(1, ah);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(prog, "u_uvScale"),
            faw / ftw, fah / fth, std::max(0.0f, (faw - 0.5f) / ftw), std::max(0.0f, (fah - 0.5f) / fth));
    };

    auto run_kawase = [&](GLuint srcTex, int srcAW, int srcAH, int srcTW, int srcTH,
                          float radius, int passes, int& outAW, int& outAH, int& outTW, int& outTH) -> GLuint {
        int p = clampi(passes, 1, kMaxKawaseLevels);
        float offset = std::max(0.5f, radius / (float)(p * 3.5f));
        glDisable(GL_BLEND);
        GLuint curTex = srcTex;
        int curAW = srcAW, curAH = srcAH, curTW = srcTW, curTH = srcTH;
        int lvlAW[kMaxKawaseLevels], lvlAH[kMaxKawaseLevels];
        for (int i = 0; i < p; ++i) {
            lvlAW[i] = std::max(1, srcAW >> (i + 1));
            lvlAH[i] = std::max(1, srcAH >> (i + 1));
        }

        impl_->p_glUseProgram(impl_->progDown);
        for (int i = 0; i < p; ++i) {
            GlFboTex& dst = impl_->fboKawase[i];
            int dAW = lvlAW[i], dAH = lvlAH[i];
            impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
            glViewport(0, 0, dAW, dAH);
            impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progDown, "u_viewport"), (float)dAW, (float)dAH, 1.0f / dAW, 1.0f / dAH);
            impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progDown, "u_fullscreen"), 1.0f);
            impl_->p_glUniform2f(impl_->p_glGetUniformLocation(impl_->progDown, "u_texelSize"), 1.0f / curTW, 1.0f / curTH);
            impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progDown, "u_offset"), offset);
            set_gl_uv_scale(impl_->progDown, curAW, curAH, curTW, curTH);
            impl_->p_glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, curTex);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            curTex = dst.tex;
            curAW = dAW; curAH = dAH; curTW = dst.w; curTH = dst.h;
        }

        impl_->p_glUseProgram(impl_->progUp);
        for (int i = p - 1; i >= 1; --i) {
            GlFboTex& dst = impl_->fboKawase[i - 1];
            int dAW = lvlAW[i - 1], dAH = lvlAH[i - 1];
            impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, dst.fbo);
            glViewport(0, 0, dAW, dAH);
            impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progUp, "u_viewport"), (float)dAW, (float)dAH, 1.0f / dAW, 1.0f / dAH);
            impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progUp, "u_fullscreen"), 1.0f);
            impl_->p_glUniform2f(impl_->p_glGetUniformLocation(impl_->progUp, "u_texelSize"), 1.0f / curTW, 1.0f / curTH);
            impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progUp, "u_offset"), offset);
            set_gl_uv_scale(impl_->progUp, curAW, curAH, curTW, curTH);
            impl_->p_glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, curTex);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            curTex = dst.tex;
            curAW = dAW; curAH = dAH; curTW = dst.w; curTH = dst.h;
        }
        glEnable(GL_BLEND);
        outAW = curAW; outAH = curAH; outTW = curTW; outTH = curTH;
        return curTex;
    };

    std::vector<size_t> sortedIndices = state.elements ? GrassGUI::get_sorted_element_indices(*state.elements) : std::vector<size_t>{};
    auto flush_gl_overlay_slice = [&](size_t sortBegin, size_t sortEnd, bool includeHeader, bool includeTooltip) {
        bool hasInspector = includeTooltip && state.gui_located_mode;
        if (sortBegin >= sortEnd && !includeHeader && !hasInspector && (!includeTooltip || state.hovered_tooltip.empty())) return;
        const size_t* slicePtr = (sortBegin < sortEnd && !sortedIndices.empty()) ? (sortedIndices.data() + sortBegin) : nullptr;
        size_t sliceCount = (sortBegin < sortEnd) ? (sortEnd - sortBegin) : 0;
        impl_->tmpOverlayPixels.assign((size_t)cw * (size_t)ch, 0u);
        GrassGUI::render_gpu_text_and_media_overlay_list(
            state, impl_->tmpOverlayPixels.data(), cw, ch, slicePtr, sliceCount, includeHeader, includeTooltip);
        glBindTexture(GL_TEXTURE_2D, impl_->overlayTex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, cw, ch, GL_BGRA, GL_UNSIGNED_BYTE, impl_->tmpOverlayPixels.data());
        impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, impl_->fboScene.fbo);
        glViewport(0, 0, cw, ch);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        impl_->p_glUseProgram(impl_->progBlit);
        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progBlit, "u_viewport"), (float)cw, (float)ch, 1.0f / cw, 1.0f / ch);
        impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progBlit, "u_fullscreen"), 1.0f);
        impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progBlit, "u_flipY"), 1.0f);
        impl_->p_glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, impl_->overlayTex);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    };

    size_t overlaySliceStart = 0;
    size_t elemCount = sortedIndices.size();
    if (state.elements) {
        for (size_t sortPos = 0; sortPos < elemCount; ++sortPos) {
            size_t elemIdx = sortedIndices[sortPos];
            const auto& elem = (*state.elements)[elemIdx];
            if (!GrassGUI::is_element_visible_in_state(elem, state.active_tab)) continue;
            float ex = (float)elem.x, ey = (float)elem.y, ew = (float)elem.w, eh = (float)elem.h, er = (float)elem.radius;

            constexpr float kD2R = 3.1415926535f / 180.0f;
            float rX = (elem.rot_x + elem.cur_tilt_x), rY = (elem.rot_y + elem.cur_tilt_y), rZ = elem.rot_z;
            float dZ = elem.depth_z, pD = elem.perspective, pX = ex + ew * 0.5f, pY = ey + eh * 0.5f;
            bool has25 = elem.has_25d_transform();
            if (elem.parent_idx >= 0 && elem.parent_idx < (int)state.elements->size()) {
                const auto& par = (*state.elements)[elem.parent_idx];
                if (par.has_25d_transform()) {
                    has25 = true;
                    pX = par.x + par.w * 0.5f; pY = par.y + par.h * 0.5f;
                    rX += par.rot_x + par.cur_tilt_x; rY += par.rot_y + par.cur_tilt_y; rZ += par.rot_z; dZ += par.depth_z;
                    if (par.perspective > 120.0f) pD = par.perspective;
                }
            }
            auto set_gl_25d = [&](GLuint prog) {
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(prog, "u_xform25d"), rX * kD2R, rY * kD2R, rZ * kD2R, pD);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(prog, "u_pivot25d"), pX, pY, dZ, has25 ? 1.0f : 0.0f);
            };

            if (elem.is_scene3d && state.scenes3d && elem.scene3d_index >= 0 &&
                elem.scene3d_index < (int)state.scenes3d->size() && impl_->prog3D && impl_->progBlitRounded && impl_->p_glGenBuffers) {
                const Scene3DData& sc = (*state.scenes3d)[elem.scene3d_index];
                int sw = std::max(16, (int)ew), sh = std::max(16, (int)eh);
                if (impl_->ensure_fbo(impl_->fboScene3D, sw, sh)) {
                    if (!impl_->rboDepth3D || impl_->rboW != sw || impl_->rboH != sh) {
                        if (impl_->rboDepth3D && impl_->p_glDeleteRenderbuffers) impl_->p_glDeleteRenderbuffers(1, &impl_->rboDepth3D);
                        impl_->p_glGenRenderbuffers(1, &impl_->rboDepth3D);
                        impl_->p_glBindRenderbuffer(0x8D41, impl_->rboDepth3D);
                        impl_->p_glRenderbufferStorage(0x8D41, 0x81A6, sw, sh);
                        impl_->rboW = sw; impl_->rboH = sh;
                    }
                    impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, impl_->fboScene3D.fbo);
                    impl_->p_glFramebufferRenderbuffer(GL_FRAMEBUFFER, 0x8D00, 0x8D41, impl_->rboDepth3D);
                    glViewport(0, 0, sw, sh);
                    glClearColor(sc.sky_bot_r / 255.0f, sc.sky_bot_g / 255.0f, sc.sky_bot_b / 255.0f, 1.0f);
                    glClear(0x00004000 | 0x00000100);
                    glEnable(0x0B71); // GL_DEPTH_TEST
                    impl_->p_glUseProgram(impl_->prog3D);
                    Mat4f view = GrassGUI::build_view_matrix(sc.camera.pos, sc.camera.look, {0,1,0});
                    Mat4f proj = GrassGUI::build_proj_matrix(sc.camera.fov, (float)sw / (float)sh, sc.camera.near_z, sc.camera.far_z);
                    Mat4f vp = GrassGUI::mat4_mul(proj, view);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_camPos"), sc.camera.pos.x, sc.camera.pos.y, sc.camera.pos.z, 1.0f);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_sunDir"), sc.sun.dir.x, sc.sun.dir.y, sc.sun.dir.z, 0.0f);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_sunColor"), sc.sun.r/255.f, sc.sun.g/255.f, sc.sun.b/255.f, sc.sun.intensity);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_ambColor"), sc.amb_r/255.f, sc.amb_g/255.f, sc.amb_b/255.f, sc.amb_intensity);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_fogColor"), sc.fog_r/255.f, sc.fog_g/255.f, sc.fog_b/255.f, sc.has_fog ? 1.f : 0.f);
                    int nl = std::min(8, (int)sc.lights.size());
                    impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_lightCount"), (float)nl);
                    for (const auto& obj : sc.objects) {
                        if (!obj.visible) continue;
                        std::string mkey = (obj.kind == "mesh") ? ("mesh:" + obj.mesh_path) : ("prim:" + obj.kind);
                        if (!impl_->glMeshVAOs.count(mkey)) {
                            const MeshData3D& cpu = GrassGUI::get_or_build_mesh(obj.kind, obj.mesh_path);
                            GLuint vao3 = 0, vbo3 = 0, ibo3 = 0;
                            impl_->p_glGenVertexArrays(1, &vao3);
                            impl_->p_glBindVertexArray(vao3);
                            impl_->p_glGenBuffers(1, &vbo3);
                            impl_->p_glBindBuffer(0x8892, vbo3);
                            impl_->p_glBufferData(0x8892, (ptrdiff_t)(cpu.vertices.size() * sizeof(MeshVertex3D)), cpu.vertices.data(), 0x88E4);
                            impl_->p_glGenBuffers(1, &ibo3);
                            impl_->p_glBindBuffer(0x8893, ibo3);
                            impl_->p_glBufferData(0x8893, (ptrdiff_t)(cpu.indices.size() * sizeof(uint32_t)), cpu.indices.data(), 0x88E4);
                            impl_->p_glEnableVertexAttribArray(0); impl_->p_glVertexAttribPointer(0, 3, 0x1406, 0, sizeof(MeshVertex3D), (void*)0);
                            impl_->p_glEnableVertexAttribArray(1); impl_->p_glVertexAttribPointer(1, 3, 0x1406, 0, sizeof(MeshVertex3D), (void*)12);
                            impl_->p_glEnableVertexAttribArray(2); impl_->p_glVertexAttribPointer(2, 2, 0x1406, 0, sizeof(MeshVertex3D), (void*)24);
                            impl_->glMeshVAOs[mkey] = vao3; impl_->glMeshVBOs[mkey] = vbo3;
                            impl_->glMeshIBOs[mkey] = ibo3; impl_->glMeshCounts[mkey] = (GLsizei)cpu.indices.size();
                        }
                        impl_->p_glBindVertexArray(impl_->glMeshVAOs[mkey]);
                        Mat4f model = GrassGUI::build_object_matrix(obj);
                        Mat4f mvp = GrassGUI::mat4_mul(vp, model);
                        if (impl_->p_glUniformMatrix4fv) {
                            impl_->p_glUniformMatrix4fv(impl_->p_glGetUniformLocation(impl_->prog3D, "u_model"), 1, 1, model.m);
                            impl_->p_glUniformMatrix4fv(impl_->p_glGetUniformLocation(impl_->prog3D, "u_mvp"), 1, 1, mvp.m);
                        }
                        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_baseColor"), obj.r/255.f, obj.g/255.f, obj.b/255.f, obj.a/255.f);
                        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_emitColor"), obj.emit_r/255.f, obj.emit_g/255.f, obj.emit_b/255.f, obj.emit_power);
                        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_pbr"), obj.metal, obj.rough, 0.f, obj.is_glass3d ? 1.f : 0.f);
                        impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->prog3D, "u_fogRange"), sc.fog_start, sc.fog_end, obj.glass_opacity, obj.glass_ior);
                        glDrawElements(GL_TRIANGLES, impl_->glMeshCounts[mkey], GL_UNSIGNED_INT, 0);
                    }
                    glDisable(0x0B71);
                    impl_->p_glBindVertexArray(impl_->vao);
                    impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, impl_->fboScene.fbo);
                    glViewport(0, 0, cw, ch);
                    impl_->p_glUseProgram(impl_->progBlitRounded);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progBlitRounded, "u_viewport"), (float)cw, (float)ch, 1.0f/cw, 1.0f/ch);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progBlitRounded, "u_rect"), ex, ey, ew, eh);
                    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progBlitRounded, "u_expand"), 0, 0, er, -1.0f);
                    impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progBlitRounded, "u_fullscreen"), 0.0f);
                    set_gl_25d(impl_->progBlitRounded);
                    impl_->p_glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, impl_->fboScene3D.tex);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                }
                continue;
            }

            GlassMaterial glassMat = GrassGUI::resolve_glass_material(elem);
            bool hasGlass = glassMat.is_active();
            if (hasGlass) {
                if (overlaySliceStart < sortPos) {
                    flush_gl_overlay_slice(overlaySliceStart, sortPos, false, false);
                    overlaySliceStart = sortPos;
                }

                float localRadius = clampf(glassMat.blur_radius, 0.0f, 64.0f);
                int defaultPasses = (localRadius >= 24.0f) ? 4 : 3;
                int localPasses = clampi(glassMat.blur_passes > 0 ? glassMat.blur_passes : defaultPasses, 1, kMaxKawaseLevels);

                float extraPad = 0.0f;
                if (glassMat.preset == GlassPreset::Liquid || glassMat.preset == GlassPreset::Prism) {
                    extraPad = std::max(8.0f, glassMat.edge_thickness * 0.5f);
                } else if (glassMat.preset == GlassPreset::Fluted) {
                    extraPad = std::max(8.0f, glassMat.flute_amplitude * 18.0f);
                } else if (glassMat.preset == GlassPreset::Frostbite) {
                    extraPad = std::max(8.0f, glassMat.refraction_strength * 20.0f);
                } else if (glassMat.preset == GlassPreset::Crt) {
                    extraPad = std::max(8.0f, glassMat.crt_curvature * 32.0f);
                } else if (glassMat.preset == GlassPreset::DepthLayered) {
                    extraPad = std::max(8.0f, glassMat.parallax_depth * 1.6f);
                } else if (glassMat.preset == GlassPreset::Frostbite) {
                    extraPad = std::max(8.0f, glassMat.refraction_strength * 20.0f);
                } else if (glassMat.preset == GlassPreset::Crt) {
                    extraPad = std::max(8.0f, glassMat.crt_curvature * 32.0f);
                } else if (glassMat.preset == GlassPreset::DepthLayered) {
                    extraPad = std::max(8.0f, glassMat.parallax_depth * 1.6f);
                }
                int pad = (int)std::ceil(std::max(localRadius, extraPad));
                int capX0 = clampi((int)std::floor(ex) - pad, 0, cw - 1);
                int capY0 = clampi((int)std::floor(ey) - pad, 0, ch - 1);
                int capX1 = clampi((int)std::ceil(ex + ew) + pad, capX0 + 1, cw);
                int capY1 = clampi((int)std::ceil(ey + eh) + pad, capY0 + 1, ch);
                int capW = std::max(1, capX1 - capX0);
                int capH = std::max(1, capY1 - capY0);

                int outAW = capW, outAH = capH, outTW = impl_->fboSceneCopy.w, outTH = impl_->fboSceneCopy.h;
                GLuint bTex = impl_->fboSceneCopy.tex;

                const bool isMicaPreset = (glassMat.preset == GlassPreset::Mica);
                const uint64_t micaGen = isMicaPreset ? GrassGUI::get_mica_cache_generation() : 0;
                const std::string micaKey = !elem.id.empty() ? elem.id : ("__gl_mica_" + std::to_string(elemIdx));
                bool micaCacheHit = false;
                if (isMicaPreset) {
                    auto& entry = impl_->micaCache[micaKey];
                    if (entry.valid &&
                        entry.generation == micaGen &&
                        entry.capX0 == capX0 && entry.capY0 == capY0 &&
                        entry.capW == capW && entry.capH == capH &&
                        std::fabs(entry.blurRadius - localRadius) < 0.05f &&
                        entry.passes == localPasses &&
                        entry.ft.tex != 0) {
                        bTex = entry.ft.tex;
                        outAW = entry.activeW;
                        outAH = entry.activeH;
                        outTW = entry.totalW;
                        outTH = entry.totalH;
                        micaCacheHit = true;
                    }
                }

                if (!micaCacheHit) {
                    impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, impl_->fboScene.fbo);
                    glBindTexture(GL_TEXTURE_2D, impl_->fboSceneCopy.tex);
                    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, capX0, ch - capY1, capW, capH);

                    if (localRadius > 0.1f) {
                        bTex = run_kawase(impl_->fboSceneCopy.tex, capW, capH, impl_->fboSceneCopy.w, impl_->fboSceneCopy.h,
                                          localRadius, localPasses, outAW, outAH, outTW, outTH);
                    }

                    if (isMicaPreset && impl_->ensure_fbo(impl_->micaCache[micaKey].ft, outAW, outAH)) {
                        auto& entry = impl_->micaCache[micaKey];
                        GLuint srcFbo = (localRadius > 0.1f) ? impl_->fboKawase[0].fbo : impl_->fboSceneCopy.fbo;
                        impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, srcFbo);
                        glBindTexture(GL_TEXTURE_2D, entry.ft.tex);
                        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, outAW, outAH);
                        bTex = entry.ft.tex;
                        outTW = entry.ft.w;
                        outTH = entry.ft.h;
                        entry.capX0 = capX0; entry.capY0 = capY0;
                        entry.capW = capW; entry.capH = capH;
                        entry.activeW = outAW; entry.activeH = outAH;
                        entry.totalW = outTW; entry.totalH = outTH;
                        entry.blurRadius = localRadius; entry.passes = localPasses;
                        entry.generation = micaGen;
                        entry.valid = true;
                    }
                }

                float effTintOp = clampf(glassMat.tint_opacity, 0.0f, 1.0f);
                float effSpec = glassMat.specular_intensity;
                float effHighlight = glassMat.inner_highlight;
                if (elem.type == "button") {
                    if (elem.is_pressed) {
                        effTintOp = std::min(1.0f, effTintOp + 0.14f);
                        effSpec *= 1.15f;
                    } else if (elem.is_hovered) {
                        effTintOp = std::min(1.0f, effTintOp + 0.08f);
                        effSpec *= 1.35f;
                        effHighlight = std::min(1.0f, effHighlight + 0.12f);
                    }
                }

                impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, impl_->fboScene.fbo);
                glViewport(0, 0, cw, ch);
                impl_->p_glUseProgram(impl_->progGlass);
                set_gl_25d(impl_->progGlass);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_viewport"), (float)cw, (float)ch, 1.0f / cw, 1.0f / ch);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_rect"), ex, ey, ew, eh);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_expand"), 0, 0, er, 0);
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_fullscreen"), 0.0f);
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_radius"), er);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_tint"),
                    GetRValue(glassMat.tint_color) / 255.0f, GetGValue(glassMat.tint_color) / 255.0f,
                    GetBValue(glassMat.tint_color) / 255.0f, effTintOp);
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_vibrancy"), clampf(glassMat.vibrancy, 0.5f, 2.0f));
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_noise"), clampf(glassMat.noise, 0.0f, 1.0f));
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_masked"), 1.0f);
                set_gl_uv_scale(impl_->progGlass, outAW, outAH, outTW, outTH);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_capRect"),
                    (float)capX0, (float)capY0, 1.0f / (float)capW, 1.0f / (float)capH);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_borderColor"),
                    GetRValue(glassMat.border_color) / 255.0f, GetGValue(glassMat.border_color) / 255.0f,
                    GetBValue(glassMat.border_color) / 255.0f, clampf(glassMat.border_opacity, 0.0f, 1.0f));
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_borderWidth"), glassMat.border_width);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_highlightColor"),
                    GetRValue(glassMat.highlight_color) / 255.0f, GetGValue(glassMat.highlight_color) / 255.0f,
                    GetBValue(glassMat.highlight_color) / 255.0f, 1.0f);
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_innerHighlight"), clampf(effHighlight, 0.0f, 1.0f));
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_glassPreset"), (float)static_cast<int>(glassMat.preset));
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_noiseScale"), std::max(0.5f, glassMat.noise_scale));
                impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_luminosityOpacity"), clampf(glassMat.luminosity_opacity, 0.0f, 1.0f));
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_liquidParams"),
                    std::max(0.0f, glassMat.refraction_strength), std::max(0.0f, glassMat.edge_thickness),
                    std::max(0.0f, glassMat.chromatic_aberration), std::max(0.0f, effSpec));
                if (impl_->p_glUniform2f) {
                    impl_->p_glUniform2f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_mousePos"),
                        (float)state.cursor_x, (float)state.cursor_y);
                }
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_fluteParams"),
                    glassMat.flute_frequency, glassMat.flute_amplitude, glassMat.flute_angle, 0.0f);
                impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progGlass, "u_glassPack2"),
                    glassMat.thaw_radius, glassMat.crt_curvature, glassMat.hex_scale, glassMat.parallax_depth);
                impl_->p_glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, bTex);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            }

            float shBlur = elem.has_shadow ? (float)elem.shadow_blur : 0.0f;
            float glRad = elem.has_glow ? (float)elem.glow_radius : 0.0f;
            float c1[4] = {0,0,0,0}, c2[4] = {0,0,0,0}, bc[4] = {0,0,0,0}, sc[4] = {0,0,0,0}, gc[4] = {0,0,0,0};
            if (elem.has_shadow) colorref_to_float4(elem.shadow_color, 0.6f, sc);
            if (elem.has_glow) colorref_to_float4(elem.glow_color, 0.7f, gc);
            float bw = elem.has_border ? (float)std::max(1, elem.border_width) : 0.0f;
            if (elem.has_border) colorref_to_float4(elem.border_color, 1.0f, bc);

            if (elem.is_container || elem.type == "panel" || elem.type == "card" || elem.type == "group") {
                if (!hasGlass) {
                    if (elem.has_gradient) {
                        colorref_to_float4(elem.grad_color1, (float)elem.bg_alpha / 255.0f, c1);
                        colorref_to_float4(elem.grad_color2, (float)elem.bg_alpha / 255.0f, c2);
                    } else if (elem.has_custom_btn_color) {
                        colorref_to_float4(elem.btn_color, (float)elem.bg_alpha / 255.0f, c1);
                        std::memcpy(c2, c1, 16);
                    } else {
                        c1[0] = 24.0f / 255.0f; c1[1] = 24.0f / 255.0f; c1[2] = 27.0f / 255.0f; c1[3] = 0.80f;
                        std::memcpy(c2, c1, 16);
                    }
                    if (!elem.has_border) { bw = 1.0f; bc[0] = 1.0f; bc[1] = 1.0f; bc[2] = 1.0f; bc[3] = 0.14f; }
                    draw_gl_sdf(ex, ey, ew, eh, er, c1, c2, elem.grad_angle, bw, bc, shBlur, sc, glRad, gc, 0.0f, rX, rY, rZ, pD, pX, pY, dZ, has25);
                } else if (shBlur > 0.5f || glRad > 0.5f) {
                    draw_gl_sdf(ex, ey, ew, eh, er, zero4, zero4, 90.0f, 0.0f, zero4, shBlur, sc, glRad, gc, 0.0f, rX, rY, rZ, pD, pX, pY, dZ, has25);
                }
            } else if (elem.type == "button") {
                if (hasGlass) {
                    if (elem.is_hovered && glRad <= 0.1f) {
                        glRad = 6.0f;
                        gc[0] = 56.0f / 255.0f; gc[1] = 189.0f / 255.0f; gc[2] = 248.0f / 255.0f; gc[3] = 0.45f;
                    }
                    if (shBlur > 0.5f || glRad > 0.5f) {
                        draw_gl_sdf(ex, ey, ew, eh, er, zero4, zero4, 90.0f, 0.0f, zero4, shBlur, sc, glRad, gc, 0.0f, rX, rY, rZ, pD, pX, pY, dZ, has25);
                    }
                } else {
                    if (elem.has_gradient) {
                        colorref_to_float4(elem.grad_color1, 1.0f, c1);
                        colorref_to_float4(elem.grad_color2, 1.0f, c2);
                    } else {
                        colorref_to_float4(elem.btn_color, 1.0f, c1);
                        std::memcpy(c2, c1, 16);
                    }
                    if (!elem.has_border) { bw = 1.0f; bc[0] = 1.0f; bc[1] = 1.0f; bc[2] = 1.0f; bc[3] = elem.is_hovered ? 0.35f : 0.12f; }
                    draw_gl_sdf(ex, ey, ew, eh, er, c1, c2, elem.grad_angle, bw, bc, shBlur, sc, glRad, gc, 0.0f, rX, rY, rZ, pD, pX, pY, dZ, has25);
                }
            } else if (elem.type == "label" || elem.type == "clock") {
                if (!hasGlass && (elem.has_gradient || elem.has_custom_btn_color || elem.has_border)) {
                    if (elem.has_gradient) {
                        colorref_to_float4(elem.grad_color1, (float)elem.bg_alpha / 255.0f, c1);
                        colorref_to_float4(elem.grad_color2, (float)elem.bg_alpha / 255.0f, c2);
                    } else if (elem.has_custom_btn_color) {
                        colorref_to_float4(elem.btn_color, 0.90f, c1);
                        std::memcpy(c2, c1, 16);
                    }
                    draw_gl_sdf(ex, ey, ew, eh, er, c1, c2, elem.grad_angle, bw, bc, shBlur, sc, glRad, gc, 0.0f, rX, rY, rZ, pD, pX, pY, dZ, has25);
                }
            } else if (elem.type == "enter" || elem.type == "list") {
                colorref_to_float4(elem.btn_color, 0.92f, c1);
                std::memcpy(c2, c1, 16);
                draw_gl_sdf(ex, ey, ew, eh, er, c1, c2, 90.0f, std::max(1.0f, bw), bc, shBlur, sc, glRad, gc, 0.0f, rX, rY, rZ, pD, pX, pY, dZ, has25);
            } else if (elem.type == "progress") {
                float bg[4] = { 39.0f/255.0f, 39.0f/255.0f, 42.0f/255.0f, 0.9f };
                draw_gl_sdf(ex, ey, ew, eh, er, bg, bg, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                float pct = clampf((float)elem.progress_val / 100.0f, 0.0f, 1.0f);
                if (pct > 0.005f) {
                    float f1[4] = { 34.0f/255.0f, 197.0f/255.0f, 94.0f/255.0f, 1.0f };
                    float f2[4] = { 16.0f/255.0f, 185.0f/255.0f, 129.0f/255.0f, 1.0f };
                    draw_gl_sdf(ex, ey, ew * pct, eh, er, f1, f2, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                }
            } else if (elem.type == "slider") {
                float trackY = ey + eh * 0.5f - 3.0f;
                float tc[4] = { 63.0f/255.0f, 63.0f/255.0f, 70.0f/255.0f, 1.0f };
                draw_gl_sdf(ex, trackY, ew, 6.0f, 3.0f, tc, tc, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                float denom = (float)(elem.slider_max - elem.slider_min);
                float pct = denom > 0.0f ? clampf((float)(elem.slider_val - elem.slider_min) / denom, 0.0f, 1.0f) : 0.0f;
                float fc[4] = { 34.0f/255.0f, 197.0f/255.0f, 94.0f/255.0f, 1.0f };
                if (pct > 0.005f) draw_gl_sdf(ex, trackY, ew * pct, 6.0f, 3.0f, fc, fc, 0.0f, 0.0f, zero4, 0.0f, zero4, 0.0f, zero4);
                float knobD = 16.0f;
                float kc[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
                draw_gl_sdf(ex + ew * pct - knobD * 0.5f, ey + eh * 0.5f - knobD * 0.5f, knobD, knobD, knobD * 0.5f, kc, kc, 0.0f, 2.0f, fc, 4.0f, zero4, 0.0f, zero4);
            }
        }
    }

    if (state.win_border_width > 0) {
        float wb[4];
        colorref_to_float4(state.win_border_color, 1.0f, wb);
        draw_gl_sdf(0.0f, 0.0f, (float)cw, (float)ch, (float)state.app_border_radius,
                    zero4, zero4, 0.0f, (float)state.win_border_width, wb, 0.0f, zero4, 0.0f, zero4);
    }

    flush_gl_overlay_slice(overlaySliceStart, elemCount, true, true);

    // Blit composited scene FBO to default framebuffer (with rounded window SDF mask)
    impl_->p_glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, cw, ch);
    glDisable(GL_BLEND);
    impl_->p_glUseProgram(impl_->progWindowMask);
    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progWindowMask, "u_viewport"), (float)cw, (float)ch, 1.0f / cw, 1.0f / ch);
    impl_->p_glUniform4f(impl_->p_glGetUniformLocation(impl_->progWindowMask, "u_rect"), 0.0f, 0.0f, (float)cw, (float)ch);
    impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progWindowMask, "u_radius"), (state.app_border_radius > 0 && !state.is_maximized) ? (float)state.app_border_radius : 0.0f);
    impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progWindowMask, "u_opaque"), isOpaqueGlWindow ? 1.0f : 0.0f);
    impl_->p_glUniform1f(impl_->p_glGetUniformLocation(impl_->progWindowMask, "u_fullscreen"), 1.0f);
    impl_->p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, impl_->fboScene.tex);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glEnable(GL_BLEND);
    return true;
}

void GpuVdppRenderer::shutdown() {
    if (impl_) impl_->release_all();
}

#endif
