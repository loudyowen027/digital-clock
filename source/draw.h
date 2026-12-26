// Small software renderer: no GPU, no Direct2D, no browser engine. Everything takes 96-dpi units and is scaled by S.
#pragma once
#include "app.h"
#include <dwrite_2.h>

extern float S;  // dpi scale

struct Col { uint32_t rgb; float a; };

struct Surf {
    int x = 0, y = 0, w = 0, h = 0;      // position and size in device pixels
    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;  // clip, device pixels, same space as x/y
    uint32_t* p = 0;                      // premultiplied BGRA
    void alloc(int X, int Y, int W, int H);
    void release();
    void clip(float X, float Y, float W, float H);
    void unclip() { cx0 = x; cy0 = y; cx1 = x + w; cy1 = y + h; }
};

enum { AL_LEFT, AL_CENTER, AL_RIGHT };
struct TextOpt { float size = 12.5f; int weight = 400; int align = AL_LEFT; int maxLines = 1; const wchar_t* family = 0; };

bool drawInit();
IDWriteFactory* dw();
void fillRect(Surf&, float x, float y, float w, float h, Col);
void roundRect(Surf&, float x, float y, float w, float h, float r, Col fill, Col border = { 0, 0 });
void softShadow(Surf&, float x, float y, float w, float h, float r, float spread, float alpha);
void line(Surf&, const float* pts, int n, bool closed, float width, Col);  // n points, round joins
void circle(Surf&, float cx, float cy, float r, float width, Col);          // width 0 = filled
void triangle(Surf&, const float* pts, Col);                                 // 3 points, clockwise
void roundCorners(Surf&, float r);                                          // cuts the corners off a picture
void columns(Surf&, const float* tall, const float* opacity, int bottom, float full, Col, float edge);  // one height and opacity per device pixel column, for the visualizer
void blit(Surf& dst, const Surf& src, int atX, int atY, float alpha, bool opaque = false);  // opaque = src has no see-through pixels
SIZE textSize(const wstr&, float maxW, const TextOpt&);                     // device pixels
void text(Surf&, const wstr&, float x, float y, float w, Col, const TextOpt&);

// Large text drawn from the font outlines, with every digit the same width.
struct BigText { int w, h; float ascent; };
BigText bigTextSize(const wstr& s, const wchar_t* family, float size);
void bigText(Surf&, const wstr& s, const wchar_t* family, float size, float devX, float devBaseline, Col);

void blurMask(uint8_t* m, int w, int h, int radius);
void blurColor(Surf&, int radius);
bool loadImage(const wstr& path, int w, int h, bool contain, Surf& out);    // scaled to w x h device pixels
bool loadImage(const std::vector<uint8_t>& file, int w, int h, Surf& out);  // same, from an image file held in memory
