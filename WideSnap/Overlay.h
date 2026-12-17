#pragma once
#include "Layout.h"
#include <cstdint>

// Click-through, topmost layered window that draws the zones of one monitor while a window is dragged.
class Overlay {
public:
    bool Create(HINSTANCE instance);
    void Destroy();

    void Show(const RECT& work, const Layout& layout, ZoneSpan target);
    void Hide();

private:
    bool EnsureSurface(int width, int height);
    void ReleaseSurface();
    void Fill(RECT r, uint8_t a, uint8_t red, uint8_t green, uint8_t blue);
    void Frame(const RECT& r, int thickness, uint8_t a, uint8_t red, uint8_t green, uint8_t blue);
    void Label(const RECT& zone, const wchar_t* text);

    HWND m_hwnd = nullptr;
    HDC m_dc = nullptr;
    HBITMAP m_bitmap = nullptr;
    HGDIOBJ m_oldBitmap = nullptr;
    HFONT m_font = nullptr;
    uint32_t* m_bits = nullptr;
    int m_width = 0;
    int m_height = 0;
    bool m_visible = false;
};
