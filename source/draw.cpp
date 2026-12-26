#include "draw.h"
#include <d2d1.h>
#include <wincodec.h>
#include <math.h>
#include <emmintrin.h>
#include <algorithm>
using std::min; using std::max;

float S = 1;

// ---------------------------------------------------------------- surfaces
void Surf::alloc(int X, int Y, int W, int H) {
    release();
    x = X; y = Y; w = max(1, W); h = max(1, H);
    p = (uint32_t*)VirtualAlloc(0, (size_t)w * h * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!p) w = h = 0;
    unclip();
}
void Surf::release() { if (p) VirtualFree(p, 0, MEM_RELEASE); p = 0; w = h = 0; }
void Surf::clip(float X, float Y, float W, float H) {
    cx0 = max(x, (int)floorf(X * S)); cy0 = max(y, (int)floorf(Y * S));
    cx1 = min(x + w, (int)ceilf((X + W) * S)); cy1 = min(y + h, (int)ceilf((Y + H) * S));
}

static inline uint32_t div255(uint32_t v) { v += 128; return (v + (v >> 8)) >> 8; }
static inline void put(uint32_t& d, uint32_t rgb, uint32_t a) {
    if (!a) return;
    if (a >= 255) { d = 0xFF000000 | rgb; return; }
    uint32_t i = 255 - a;
    uint32_t A = a + div255((d >> 24) * i);
    uint32_t r = div255(((rgb >> 16) & 255) * a + ((d >> 16) & 255) * i);
    uint32_t g = div255(((rgb >> 8) & 255) * a + ((d >> 8) & 255) * i);
    uint32_t b = div255((rgb & 255) * a + (d & 255) * i);
    d = (A << 24) | (r << 16) | (g << 8) | b;
}

// One colour at one opacity over a row, four pixels at a time. Rounds like put().
static void putRow(uint32_t* d, int n, uint32_t rgb, uint32_t a) {
    if (!a) return;
    const __m128i zero = _mm_setzero_si128(), half = _mm_set1_epi16(128), inv = _mm_set1_epi16((short)(255 - min(a, 255u)));
    const __m128i src = _mm_mullo_epi16(_mm_unpacklo_epi8(_mm_set1_epi32((int)(0xFF000000 | rgb)), zero), _mm_set1_epi16((short)min(a, 255u)));
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128i v = _mm_loadu_si128((__m128i*)(d + i));
        __m128i lo = _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(v, zero), inv), src), half);
        __m128i hi = _mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(v, zero), inv), src), half);
        lo = _mm_srli_epi16(_mm_add_epi16(lo, _mm_srli_epi16(lo, 8)), 8);
        hi = _mm_srli_epi16(_mm_add_epi16(hi, _mm_srli_epi16(hi, 8)), 8);
        _mm_storeu_si128((__m128i*)(d + i), _mm_packus_epi16(lo, hi));
    }
    for (; i < n; i++) put(d[i], rgb, a);
}

// Runs fn(px, py) -> coverage 0..1 over the clipped device box.
template <class F> static void shade(Surf& s, float x0, float y0, float x1, float y1, Col c, F fn) {
    int ax = max(s.cx0, (int)floorf(x0)), ay = max(s.cy0, (int)floorf(y0));
    int bx = min(s.cx1, (int)ceilf(x1)), by = min(s.cy1, (int)ceilf(y1));
    float a = c.a * 255;
    for (int y = ay; y < by; y++) {
        uint32_t* row = s.p + (size_t)(y - s.y) * s.w - s.x;
        for (int x = ax; x < bx; x++) {
            float v = fn(x + .5f, y + .5f);
            if (v > 0) put(row[x], c.rgb, (uint32_t)(min(v, 1.f) * a + .5f));
        }
    }
}

void fillRect(Surf& s, float x, float y, float w, float h, Col c) {
    int ax = max(s.cx0, (int)roundf(x * S)), ay = max(s.cy0, (int)roundf(y * S));
    int bx = min(s.cx1, (int)roundf((x + w) * S)), by = min(s.cy1, (int)roundf((y + h) * S));
    uint32_t a = (uint32_t)(c.a * 255 + .5f);
    for (int yy = ay; yy < by; yy++) {
        uint32_t* row = s.p + (size_t)(yy - s.y) * s.w - s.x;
        if (bx > ax) putRow(row + ax, bx - ax, c.rgb, a);
    }
}

static inline float boxDist(float px, float py, float cx, float cy, float hw, float hh, float r) {
    float dx = fabsf(px - cx) - (hw - r), dy = fabsf(py - cy) - (hh - r);
    if (dx <= 0 || dy <= 0) return max(dx, dy) - r;
    return sqrtf(dx * dx + dy * dy) - r;
}

void roundRect(Surf& s, float x, float y, float w, float h, float r, Col fill, Col border) {
    float x0 = roundf(x * S), y0 = roundf(y * S), x1 = roundf((x + w) * S), y1 = roundf((y + h) * S);
    float hw = (x1 - x0) / 2, hh = (y1 - y0) / 2, cx = x0 + hw, cy = y0 + hh, R = min(r * S, min(hw, hh));
    if (fill.a > 0) shade(s, x0, y0, x1, y1, fill, [&](float px, float py) { return .5f - boxDist(px, py, cx, cy, hw, hh, R); });
    if (border.a > 0) {
        float bw = max(1.f, roundf(S));
        shade(s, x0, y0, x1, y1, border, [&](float px, float py) {
            float d = boxDist(px, py, cx, cy, hw, hh, R);
            return min(.5f - d, d + bw + .5f);
        });
    }
}

void softShadow(Surf& s, float x, float y, float w, float h, float r, float spread, float alpha) {
    float hw = w * S / 2, hh = h * S / 2, cx = x * S + hw, cy = y * S + hh, sp = spread * S;
    shade(s, x * S - sp, y * S - sp, (x + w) * S + sp, (y + h) * S + sp, { 0, alpha }, [&](float px, float py) {
        float v = 1 - max(0.f, boxDist(px, py, cx, cy, hw, hh, r * S)) / sp;
        return v > 0 ? v * v : 0;
    });
}

static inline float segDist(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
    float t = l > 0 ? ((px - ax) * dx + (py - ay) * dy) / l : 0;
    t = max(0.f, min(1.f, t));
    dx = ax + dx * t - px; dy = ay + dy * t - py;
    return sqrtf(dx * dx + dy * dy);
}

void line(Surf& s, const float* pt, int n, bool closed, float width, Col c) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, hw = max(width * S / 2, .5f);
    for (int i = 0; i < n; i++) {
        x0 = min(x0, pt[i * 2] * S); x1 = max(x1, pt[i * 2] * S);
        y0 = min(y0, pt[i * 2 + 1] * S); y1 = max(y1, pt[i * 2 + 1] * S);
    }
    shade(s, x0 - hw - 1, y0 - hw - 1, x1 + hw + 1, y1 + hw + 1, c, [&](float px, float py) {
        float d = 1e9f;
        for (int i = 0; i + 1 < n + (closed ? 1 : 0); i++) {
            int j = (i + 1) % n;
            d = min(d, segDist(px, py, pt[i * 2] * S, pt[i * 2 + 1] * S, pt[j * 2] * S, pt[j * 2 + 1] * S));
        }
        return hw + .5f - d;
    });
}

void circle(Surf& s, float cx, float cy, float r, float width, Col c) {
    float X = cx * S, Y = cy * S, R = r * S, hw = max(width * S / 2, .5f);
    float e = R + (width > 0 ? hw : 0) + 1;
    shade(s, X - e, Y - e, X + e, Y + e, c, [&](float px, float py) {
        float d = sqrtf((px - X) * (px - X) + (py - Y) * (py - Y));
        return width > 0 ? hw + .5f - fabsf(d - R) : R + .5f - d;
    });
}

void triangle(Surf& s, const float* t, Col c) {  // filled, corners given clockwise
    float p[6], x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < 6; i++) p[i] = t[i] * S;
    for (int i = 0; i < 6; i += 2) { x0 = min(x0, p[i]); x1 = max(x1, p[i]); y0 = min(y0, p[i + 1]); y1 = max(y1, p[i + 1]); }
    shade(s, x0 - 1, y0 - 1, x1 + 1, y1 + 1, c, [&](float px, float py) {
        float d = 1e9f;
        for (int i = 0; i < 3; i++) {
            const float *a = p + i * 2, *b = p + (i + 1) % 3 * 2;
            float ex = b[0] - a[0], ey = b[1] - a[1];
            d = min(d, (ex * (py - a[1]) - ey * (px - a[0])) / sqrtf(ex * ex + ey * ey));
        }
        return d + .5f;
    });
}

void roundCorners(Surf& im, float r) {
    Surf mk;
    mk.alloc(0, 0, im.w, im.h);
    roundRect(mk, 0, 0, im.w / S, im.h / S, r, { 0xFFFFFF, 1 });
    if (mk.p) for (size_t i = 0, n = (size_t)im.w * im.h; i < n; i++) {
        uint32_t a = mk.p[i] >> 24, v = im.p[i], o = 0;
        for (int k = 0; k < 32; k += 8) o |= (((v >> k) & 255) * a / 255) << k;
        im.p[i] = o;
    }
    mk.release();
}

// Columns rising from the bottom, fading in towards their full height; edge = extra opacity along the top.
void columns(Surf& s, const float* tall, const float* opacity, int bottom, float full, Col c, float edge) {
    const float e = max(1.f, 2 * S);
    static std::vector<float> thick;  // the line along the top is measured straight down, so slopes need more of it
    if (edge > 0) {
        thick.assign(s.cx1, 1);
        for (int x = max(1, s.cx0); x + 1 < s.cx1; x++) { float d = (tall[x + 1] - tall[x - 1]) / 2; thick[x] = sqrtf(1 + d * d); }
    }
    for (int y = max(s.cy0, bottom - (int)ceilf(full)); y < min(s.cy1, bottom); y++) {
        uint32_t* row = s.p + (size_t)(y - s.y) * s.w - s.x;
        const float up = (float)(bottom - 1 - y), a = c.a * (.35f + .65f * up / full) * 255;
        for (int x = s.cx0; x < s.cx1;) {
            float v = tall[x] - up;
            if (v <= 0) { x++; continue; }
            float rim = edge > 0 ? e * thick[x] : 1;
            if (v >= rim) {  // inside: runs of equal opacity go fast
                int n = x + 1;
                while (n < s.cx1 && opacity[n] == opacity[x] && tall[n] - up >= (edge > 0 ? e * thick[n] : 1)) n++;
                putRow(row + x, n - x, c.rgb, (uint32_t)(a * opacity[x] + .5f));
                x = n;
            } else { put(row[x], c.rgb, (uint32_t)min(255.f, (a + edge * 255) * opacity[x] * min(v, 1.f))); x++; }
        }
    }
}

void blit(Surf& d, const Surf& s, int X, int Y, float alpha, bool opaque) {
    int ax = max(d.cx0, X), ay = max(d.cy0, Y), bx = min(d.cx1, X + s.w), by = min(d.cy1, Y + s.h);
    uint32_t k = (uint32_t)(max(0.f, min(1.f, alpha)) * 255 + .5f);
    if (!k || !s.p) return;
    for (int y = ay; y < by; y++) {
        uint32_t* dr = d.p + (size_t)(y - d.y) * d.w - d.x;
        const uint32_t* sr = s.p + (size_t)(y - Y) * s.w - X;
        if (opaque && bx > ax) { memcpy(dr + ax, sr + ax, (size_t)(bx - ax) * 4); continue; }
        for (int x = ax; x < bx; x++) {
            uint32_t c = sr[x];
            if (!(c >> 24)) continue;
            if (k < 255) c = (div255((c >> 24) * k) << 24) | (div255(((c >> 16) & 255) * k) << 16) | (div255(((c >> 8) & 255) * k) << 8) | div255((c & 255) * k);
            uint32_t i = 255 - (c >> 24), o = dr[x];
            if (!i) { dr[x] = c; continue; }
            dr[x] = c + ((div255((o >> 24) * i) << 24) | (div255(((o >> 16) & 255) * i) << 16) | (div255(((o >> 8) & 255) * i) << 8) | div255((o & 255) * i));
        }
    }
}

// ---------------------------------------------------------------- DirectWrite text
static IDWriteFactory* g_dw;
static IDWriteFactory2* g_dw2;
IDWriteFactory* dw() { return g_dw; }

bool drawInit() {
    auto create = SYS("dwrite.dll", DWriteCreateFactory);
    if (!create || FAILED(create(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dw))) return false;
    g_dw->QueryInterface(__uuidof(IDWriteFactory2), (void**)&g_dw2);
    return true;
}

static void drawRun(Surf& s, const DWRITE_GLYPH_RUN* run, float x, float y, Col c) {
    IDWriteGlyphRunAnalysis* a = 0;
    if (FAILED(g_dw->CreateGlyphRunAnalysis(run, 1, 0, DWRITE_RENDERING_MODE_CLEARTYPE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL, x, y, &a)) || !a) return;
    RECT r = {};
    a->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &r);
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w > 0 && h > 0 && w < 20000 && h < 4000) {
        std::vector<uint8_t> t((size_t)w * h * 3);
        if (SUCCEEDED(a->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &r, t.data(), (UINT32)t.size()))) {
            int ax = max(s.cx0, (int)r.left), bx = min(s.cx1, (int)r.right);
            for (int yy = max(s.cy0, (int)r.top); yy < min(s.cy1, (int)r.bottom); yy++) {
                uint32_t* row = s.p + (size_t)(yy - s.y) * s.w - s.x;
                const uint8_t* q = &t[(size_t)(yy - r.top) * w * 3] + (ax - r.left) * 3;
                for (int xx = ax; xx < bx; xx++, q += 3) {
                    int v = (q[0] + q[1] + q[2]) / 3;  // greyscale smoothing
                    if (v) put(row[xx], c.rgb, (uint32_t)(v * c.a + .5f));
                }
            }
        }
    }
    a->Release();
}

struct Renderer final : IDWriteTextRenderer {
    Surf* s; Col c; float limit;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** o) override {
        // Must refuse everything else: Windows asks for newer versions (IDWriteTextRenderer1) and would call methods that do not exist here.
        if (IsEqualGUID(id, __uuidof(IUnknown)) || IsEqualGUID(id, __uuidof(IDWritePixelSnapping)) || IsEqualGUID(id, __uuidof(IDWriteTextRenderer))) { *o = this; return S_OK; }
        *o = 0;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* b) override { *b = FALSE; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) override { *m = { 1, 0, 0, 1, 0, 0 }; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* p) override { *p = 1; return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT x, FLOAT y, DWRITE_MEASURING_MODE m, const DWRITE_GLYPH_RUN* run, const DWRITE_GLYPH_RUN_DESCRIPTION* d, IUnknown*) override {
        if (y > limit) return S_OK;
        y = roundf(y);
        IDWriteColorGlyphRunEnumerator* e = 0;
        if (g_dw2 && SUCCEEDED(g_dw2->TranslateColorGlyphRun(x, y, run, d, m, 0, 0, &e)) && e) {  // colour emoji
            BOOL more = FALSE;
            while (SUCCEEDED(e->MoveNext(&more)) && more) {
                const DWRITE_COLOR_GLYPH_RUN* cr = 0;
                if (FAILED(e->GetCurrentRun(&cr)) || !cr) break;
                Col k = c;
                if (cr->paletteIndex != 0xFFFF)
                    k = { ((uint32_t)(cr->runColor.r * 255 + .5f) << 16) | ((uint32_t)(cr->runColor.g * 255 + .5f) << 8) | (uint32_t)(cr->runColor.b * 255 + .5f), cr->runColor.a };
                drawRun(*s, &cr->glyphRun, cr->baselineOriginX, cr->baselineOriginY, k);
            }
            e->Release();
        } else drawRun(*s, run, x, y, c);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT, const DWRITE_STRIKETHROUGH*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void* k, FLOAT x, FLOAT y, IDWriteInlineObject* o, BOOL a, BOOL b, IUnknown* e) override { return o ? o->Draw(k, this, x, y, a, b, e) : S_OK; }
};

static IDWriteTextFormat* format(const TextOpt& o) {
    struct E { float size; int weight; wstr fam; IDWriteTextFormat* f; };
    static std::vector<E> cache;
    const wchar_t* fam = o.family ? o.family : L"Segoe UI";
    float px = o.size * S;
    for (auto& e : cache) if (e.size == px && e.weight == o.weight && e.fam == fam) return e.f;
    if (cache.size() > 24) { for (auto& e : cache) e.f->Release(); cache.clear(); }
    IDWriteTextFormat* f = 0;
    g_dw->CreateTextFormat(fam, 0, (DWRITE_FONT_WEIGHT)o.weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"en-us", &f);
    if (f) cache.push_back({ px, o.weight, fam, f });
    return f;
}

// Builds a layout; for multi-line text also returns how tall the allowed lines are.
static IDWriteTextLayout* layout(const wstr& s, float maxW, const TextOpt& o, float& height) {
    IDWriteTextFormat* f = format(o);
    IDWriteTextLayout* l = 0;
    if (!f || FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, maxW * S, 10000, &l)) || !l) return 0;
    l->SetWordWrapping(o.maxLines > 1 ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    DWRITE_LINE_METRICS lm[8];
    UINT32 n = 0;
    std::vector<DWRITE_LINE_METRICS> big;
    DWRITE_LINE_METRICS* p = lm;
    if (l->GetLineMetrics(lm, 8, &n) == E_NOT_SUFFICIENT_BUFFER) { big.resize(n); l->GetLineMetrics(big.data(), n, &n); p = big.data(); }
    height = 0;
    for (UINT32 i = 0; i < n && i < (UINT32)o.maxLines; i++) height += p[i].height;
    IDWriteInlineObject* dots = 0;
    g_dw->CreateEllipsisTrimmingSign(f, &dots);
    DWRITE_TRIMMING t = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
    l->SetTrimming(&t, dots);
    if (dots) dots->Release();
    l->SetMaxHeight(height + .5f);
    l->SetTextAlignment(o.align == AL_CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER : o.align == AL_RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    return l;
}

SIZE textSize(const wstr& s, float maxW, const TextOpt& o) {
    float h = 0;
    SIZE z = {};
    if (IDWriteTextLayout* l = layout(s, maxW, o, h)) {
        DWRITE_TEXT_METRICS m = {};
        l->GetMetrics(&m);
        z.cx = (LONG)ceilf(min(m.widthIncludingTrailingWhitespace, maxW * S)); z.cy = (LONG)ceilf(h);
        l->Release();
    }
    return z;
}

void text(Surf& s, const wstr& str, float x, float y, float w, Col c, const TextOpt& o) {
    // Skip layout work for text that is entirely outside the area being painted.
    if ((y + o.size * 1.6f * o.maxLines) * S < s.cy0 || y * S > s.cy1 || x * S > s.cx1 || (x + w) * S < s.cx0) return;
    float h = 0;
    if (IDWriteTextLayout* l = layout(str, w, o, h)) {
        Renderer r;
        r.s = &s; r.c = c; r.limit = y * S + h;
        l->Draw(0, &r, roundf(x * S), y * S);
        l->Release();
    }
}

// ---------------------------------------------------------------- outline text for the clock
struct Raster {
    int w, h; std::vector<float> a;
    void seg(float x0, float y0, float x1, float y1) {  // signed area accumulation
        if (y0 == y1) return;
        float dir = 1;
        if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); dir = -1; }
        float dxdy = (x1 - x0) / (y1 - y0), x = x0;
        if (y0 < 0) { x -= y0 * dxdy; y0 = 0; }
        for (int y = (int)y0; y < min(h, (int)ceilf(y1)); y++) {
            float* row = &a[(size_t)y * w];
            float dy = min(y + 1.f, y1) - max((float)y, y0), xn = x + dxdy * dy, d = dy * dir;
            float l = max(0.f, min(x, xn)), r = max(0.f, max(x, xn));
            int li = (int)l, ri = (int)ceilf(r);
            if (li >= w - 2) { x = xn; continue; }
            if (ri > w - 2) ri = w - 2;
            if (ri <= li + 1) {
                float mid = .5f * (l + r) - li;
                row[li] += d - d * mid; row[li + 1] += d * mid;
            } else {
                float k = 1 / (r - l), f = l - li, a0 = .5f * k * (1 - f) * (1 - f), e = r - ri + 1, am = .5f * k * e * e;
                row[li] += d * a0;
                if (ri == li + 2) row[li + 1] += d * (1 - a0 - am);
                else {
                    float a1 = k * (1.5f - f);
                    row[li + 1] += d * (a1 - a0);
                    for (int i = li + 2; i < ri - 1; i++) row[i] += d * k;
                    float a2 = a1 + (ri - li - 3) * k;
                    row[ri - 1] += d * (1 - a2 - am);
                }
                row[ri] += d * am;
            }
            x = xn;
        }
    }
};

struct Sink final : ID2D1SimplifiedGeometrySink {
    Raster* r; float ox, oy; D2D1_POINT_2F start, cur;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** o) override {
        if (IsEqualGUID(id, __uuidof(IUnknown)) || IsEqualGUID(id, IID_ID2D1SimplifiedGeometrySink)) { *o = this; return S_OK; }
        *o = 0;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}
    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}
    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F p, D2D1_FIGURE_BEGIN) override { start = cur = p; }
    void to(D2D1_POINT_2F p) { r->seg(cur.x + ox, cur.y + oy, p.x + ox, p.y + oy); cur = p; }
    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* p, UINT32 n) override { for (UINT32 i = 0; i < n; i++) to(p[i]); }
    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT* b, UINT32 n) override {
        for (UINT32 i = 0; i < n; i++) {
            D2D1_POINT_2F a = cur;
            for (int k = 1; k <= 16; k++) {
                float t = k / 16.f, u = 1 - t, c0 = u * u * u, c1 = 3 * u * u * t, c2 = 3 * u * t * t, c3 = t * t * t;
                to({ c0 * a.x + c1 * b[i].point1.x + c2 * b[i].point2.x + c3 * b[i].point3.x, c0 * a.y + c1 * b[i].point1.y + c2 * b[i].point2.y + c3 * b[i].point3.y });
            }
        }
    }
    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override { to(start); }
    HRESULT STDMETHODCALLTYPE Close() override { return S_OK; }
};

static IDWriteFontFace* faceFor(const wchar_t* family) {
    static wstr name;
    static IDWriteFontFace* face;
    if (face && name == family) return face;
    IDWriteFontCollection* col = 0;
    if (FAILED(g_dw->GetSystemFontCollection(&col, FALSE)) || !col) return face;
    IDWriteFontFace* found = 0;
    const wchar_t* tries[] = { family, L"Segoe UI", L"Arial" };
    for (int i = 0; i < 4 && !found; i++) {
        UINT32 idx = 0; BOOL ex = i == 3;
        if (i < 3) col->FindFamilyName(tries[i], &idx, &ex);
        IDWriteFontFamily* fam = 0; IDWriteFont* font = 0;
        if (ex && SUCCEEDED(col->GetFontFamily(idx, &fam)) && fam) {
            if (SUCCEEDED(fam->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &font)) && font) {
                BOOL digits = FALSE;
                font->HasCharacter('0', &digits);  // symbol fonts have no digits: fall through to the next choice
                if (digits) font->CreateFontFace(&found);
                font->Release();
            }
            fam->Release();
        }
    }
    col->Release();
    if (found) { if (face) face->Release(); face = found; name = family; }
    return face;
}

struct Placed { UINT16 g; float x; };
static BigText place(const wstr& s, const wchar_t* family, float size, std::vector<Placed>* out, IDWriteFontFace** pf) {
    BigText r = {};
    IDWriteFontFace* f = faceFor(family);
    if (!f) return r;
    if (pf) *pf = f;
    DWRITE_FONT_METRICS fm;
    f->GetMetrics(&fm);
    float k = size * S / fm.designUnitsPerEm, x = 0, sp = .02f * size * S, dig = 0;
    UINT32 cp[10]; UINT16 gi[10]; DWRITE_GLYPH_METRICS gm[10];
    for (int i = 0; i < 10; i++) cp[i] = '0' + i;
    f->GetGlyphIndices(cp, 10, gi);
    f->GetDesignGlyphMetrics(gi, 10, gm, FALSE);
    for (auto& m : gm) dig = max(dig, m.advanceWidth * k);
    for (wchar_t c : s) {
        UINT32 u = c; UINT16 g; DWRITE_GLYPH_METRICS m;
        f->GetGlyphIndices(&u, 1, &g);
        f->GetDesignGlyphMetrics(&g, 1, &m, FALSE);
        float adv = m.advanceWidth * k, cell = c >= '0' && c <= '9' ? dig : adv;
        if (out) out->push_back({ g, x + (cell - adv) / 2 });
        x += cell + sp;
    }
    r.w = (int)ceilf(x); r.ascent = fm.ascent * k; r.h = (int)ceilf((fm.ascent + fm.descent) * k);
    return r;
}

BigText bigTextSize(const wstr& s, const wchar_t* family, float size) { return place(s, family, size, 0, 0); }

void bigText(Surf& s, const wstr& str, const wchar_t* family, float size, float X, float base, Col c) {
    std::vector<Placed> g;
    IDWriteFontFace* f = 0;
    BigText m = place(str, family, size, &g, &f);
    if (!f || g.empty()) return;
    int pad = (int)(size * S * .25f) + 4, x0 = (int)floorf(X) - pad, y0 = (int)floorf(base - m.ascent) - pad;
    Raster r;
    r.w = m.w + pad * 2 + 4; r.h = m.h + pad * 2;
    r.a.assign((size_t)r.w * r.h, 0.f);
    for (auto& q : g) {
        Sink k;
        k.r = &r; k.ox = X + q.x - x0; k.oy = base - y0; k.start = k.cur = { 0, 0 };
        f->GetGlyphRunOutline(size * S, &q.g, 0, 0, 1, FALSE, FALSE, &k);
    }
    for (int y = 0; y < r.h; y++) {
        int dy = y + y0;
        if (dy < s.cy0 || dy >= s.cy1) continue;
        uint32_t* row = s.p + (size_t)(dy - s.y) * s.w - s.x;
        float acc = 0;
        for (int x = 0; x < r.w; x++) {
            acc += r.a[(size_t)y * r.w + x];
            int dx = x + x0;
            if (dx >= s.cx0 && dx < s.cx1) { float v = min(1.f, fabsf(acc)); if (v > .003f) put(row[dx], c.rgb, (uint32_t)(v * c.a * 255 + .5f)); }
        }
    }
}

// ---------------------------------------------------------------- blur (three box passes)
template <int N> static void box(const uint8_t* s, uint8_t* d, int n, int stride, int r) {
    int sum[N], div = 2 * r + 1;
    for (int c = 0; c < N; c++) {
        sum[c] = s[c] * (r + 1);
        for (int i = 1; i <= r; i++) sum[c] += s[(size_t)min(i, n - 1) * stride + c];
    }
    for (int i = 0; i < n; i++)
        for (int c = 0; c < N; c++) {
            d[(size_t)i * N + c] = (uint8_t)(sum[c] / div);
            sum[c] += s[(size_t)min(i + r + 1, n - 1) * stride + c] - s[(size_t)max(i - r, 0) * stride + c];
        }
}
template <int N> static void blurN(uint8_t* m, int w, int h, int r) {
    std::vector<uint8_t> t((size_t)max(w, h) * N);
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++) { box<N>(m + (size_t)y * w * N, t.data(), w, N, r); memcpy(m + (size_t)y * w * N, t.data(), (size_t)w * N); }
        for (int x = 0; x < w; x++) {
            box<N>(m + x * N, t.data(), h, w * N, r);
            for (int y = 0; y < h; y++) memcpy(m + ((size_t)y * w + x) * N, &t[(size_t)y * N], N);
        }
    }
}
void blurMask(uint8_t* m, int w, int h, int r) { if (r > 0) blurN<1>(m, w, h, r); }
void blurColor(Surf& s, int r) { if (r > 0 && s.p) blurN<4>((uint8_t*)s.p, s.w, s.h, r); }

// ---------------------------------------------------------------- images
static bool loadFrom(const wstr* path, const std::vector<uint8_t>* mem, int w, int h, bool contain, Surf& out) {
    static IWICImagingFactory* wic;
    if (!wic) {
        SYS("ole32.dll", CoInitializeEx)(0, COINIT_APARTMENTTHREADED);
        SYS("ole32.dll", CoCreateInstance)(CLSID_WICImagingFactory, 0, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&wic);
    }
    if (!wic || w <= 0 || h <= 0) return false;
    bool ok = false;
    IWICStream* st = 0;
    IWICBitmapDecoder* dec = 0; IWICBitmapFrameDecode* fr = 0; IWICBitmapScaler* sc = 0; IWICFormatConverter* cv = 0;
    UINT iw = 0, ih = 0;
    HRESULT hr;
    if (path) hr = wic->CreateDecoderFromFilename(path->c_str(), 0, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec);
    else if (SUCCEEDED(hr = wic->CreateStream(&st)) && SUCCEEDED(hr = st->InitializeFromMemory((BYTE*)mem->data(), (DWORD)mem->size())))
        hr = wic->CreateDecoderFromStream(st, 0, WICDecodeMetadataCacheOnDemand, &dec);
    if (SUCCEEDED(hr) && dec &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&iw, &ih)) && iw && ih) {
        double k = contain ? min((double)w / iw, (double)h / ih) : max((double)w / iw, (double)h / ih);
        int sw = max(contain ? 1 : w, (int)(iw * k + .5)), sh = max(contain ? 1 : h, (int)(ih * k + .5));
        if (sw <= 16384 && sh <= 16384 && SUCCEEDED(wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, sw, sh, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(wic->CreateFormatConverter(&cv)) &&
            SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, 0, 0, WICBitmapPaletteTypeCustom))) {
            out.alloc(0, 0, w, h);  // zero-filled
            WICRect rc = { max(0, (sw - w) / 2), max(0, (sh - h) / 2), min(sw, w), min(sh, h) };
            int dx = max(0, (w - sw) / 2), dy = max(0, (h - sh) / 2);
            if (out.p) ok = SUCCEEDED(cv->CopyPixels(&rc, w * 4, (UINT)((size_t)w * (h - dy) * 4 - dx * 4), (BYTE*)(out.p + (size_t)dy * w + dx)));
            if (!ok) out.release();
        }
    }
    if (cv) cv->Release();
    if (sc) sc->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    if (st) st->Release();
    return ok;
}
bool loadImage(const wstr& path, int w, int h, bool contain, Surf& out) { return loadFrom(&path, 0, w, h, contain, out); }
bool loadImage(const std::vector<uint8_t>& file, int w, int h, Surf& out) { return !file.empty() && loadFrom(0, &file, w, h, false, out); }
