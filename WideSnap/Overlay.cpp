#include "Overlay.h"
#include <algorithm>
#include <cstdio>

namespace {

constexpr wchar_t kClassName[] = L"WideSnapOverlay";
constexpr int kZoneInset = 6;  // visual gap between zones, in pixels
constexpr int kBorder = 3;

}  // namespace

bool Overlay::Create(HINSTANCE instance) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = instance;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                             kClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    return m_hwnd != nullptr;
}

void Overlay::Destroy() {
    ReleaseSurface();
    if (m_hwnd)
        DestroyWindow(m_hwnd);
    m_hwnd = nullptr;
}

bool Overlay::EnsureSurface(int width, int height) {
    if (m_bits && width == m_width && height == m_height)
        return true;
    ReleaseSurface();

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;  // top-down rows
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    m_dc = CreateCompatibleDC(nullptr);
    void* bits = nullptr;
    m_bitmap = CreateDIBSection(m_dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!m_bitmap) {
        ReleaseSurface();
        return false;
    }
    m_bits = static_cast<uint32_t*>(bits);
    m_oldBitmap = SelectObject(m_dc, m_bitmap);
    m_width = width;
    m_height = height;

    m_font = CreateFontW(-std::max(16, height / 30), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    SelectObject(m_dc, m_font);
    SetBkMode(m_dc, TRANSPARENT);
    SetTextColor(m_dc, RGB(255, 255, 255));
    return true;
}

void Overlay::ReleaseSurface() {
    if (m_dc) {
        if (m_oldBitmap)
            SelectObject(m_dc, m_oldBitmap);
        DeleteDC(m_dc);
    }
    if (m_bitmap)
        DeleteObject(m_bitmap);
    if (m_font)
        DeleteObject(m_font);
    m_dc = nullptr;
    m_bitmap = nullptr;
    m_oldBitmap = nullptr;
    m_font = nullptr;
    m_bits = nullptr;
    m_width = m_height = 0;
}

void Overlay::Fill(RECT r, uint8_t a, uint8_t red, uint8_t green, uint8_t blue) {
    r.left = std::max<LONG>(r.left, 0);
    r.top = std::max<LONG>(r.top, 0);
    r.right = std::min<LONG>(r.right, m_width);
    r.bottom = std::min<LONG>(r.bottom, m_height);
    if (r.left >= r.right)  // zone narrower than its inset/border, or off the surface
        return;

    // UpdateLayeredWindow expects premultiplied alpha.
    const uint32_t pixel = (uint32_t(a) << 24) | (uint32_t(red * a / 255) << 16) | (uint32_t(green * a / 255) << 8) |
                           uint32_t(blue * a / 255);
    for (LONG y = r.top; y < r.bottom; ++y)
        std::fill(m_bits + y * m_width + r.left, m_bits + y * m_width + r.right, pixel);
}

void Overlay::Frame(const RECT& r, int t, uint8_t a, uint8_t red, uint8_t green, uint8_t blue) {
    Fill({r.left, r.top, r.right, r.top + t}, a, red, green, blue);
    Fill({r.left, r.bottom - t, r.right, r.bottom}, a, red, green, blue);
    Fill({r.left, r.top + t, r.left + t, r.bottom - t}, a, red, green, blue);
    Fill({r.right - t, r.top + t, r.right, r.bottom - t}, a, red, green, blue);
}

void Overlay::Label(const RECT& zone, const wchar_t* text) {
    RECT measure{0, 0, 0, 0};
    DrawTextW(m_dc, text, -1, &measure, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    const int w = measure.right, h = measure.bottom;
    const int pad = h / 2;
    const int cx = (zone.left + zone.right) / 2, cy = (zone.top + zone.bottom) / 2;

    RECT pill{cx - w / 2 - pad, cy - h / 2 - pad / 2, cx + w / 2 + pad, cy + h / 2 + pad / 2};
    Fill(pill, 0xE0, 0x20, 0x20, 0x20);

    RECT textRect{cx - w / 2, cy - h / 2, cx - w / 2 + w, cy - h / 2 + h};
    GdiFlush();
    DrawTextW(m_dc, text, -1, &textRect, DT_SINGLELINE | DT_NOPREFIX);
    GdiFlush();

    // GDI clears the alpha byte of every pixel it draws; make the text opaque again.
    for (LONG y = std::max<LONG>(textRect.top, 0); y < std::min<LONG>(textRect.bottom, m_height); ++y)
        for (LONG x = std::max<LONG>(textRect.left, 0); x < std::min<LONG>(textRect.right, m_width); ++x) {
            uint32_t& p = m_bits[y * m_width + x];
            if ((p >> 24) == 0)
                p |= 0xFF000000;
        }
}

void Overlay::Show(const RECT& work, const Layout& layout, ZoneSpan target) {
    const int width = work.right - work.left, height = work.bottom - work.top;
    if (!m_hwnd || !EnsureSurface(width, height))
        return;

    std::fill(m_bits, m_bits + size_t(width) * height, 0u);
    const RECT local{0, 0, width, height};
    for (size_t i = 0; i < layout.Count(); ++i) {
        // The targeted zones are drawn once, merged into a single highlighted zone.
        const bool active = target.Contains(i);
        if (active && i != target.first)
            continue;
        const ZoneSpan span = active ? target : ZoneSpan{i, i};

        RECT r = SpanRect(local, layout, span);
        InflateRect(&r, -kZoneInset, -kZoneInset);
        if (active) {
            Fill(r, 0x60, 0x00, 0x78, 0xD4);
            Frame(r, kBorder, 0xE0, 0x3A, 0x96, 0xDD);
        } else {
            Fill(r, 0x30, 0x40, 0x40, 0x40);
            Frame(r, kBorder, 0x90, 0xA0, 0xA0, 0xA0);
        }

        wchar_t text[16];
        swprintf_s(text, L"%.0f%%", layout.Width(span) * 100);
        Label(r, text);
    }

    POINT dst{work.left, work.top};
    SIZE size{width, height};
    POINT src{0, 0};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(m_hwnd, nullptr, &dst, &size, m_dc, &src, 0, &blend, ULW_ALPHA);

    SetWindowPos(m_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (m_visible ? 0 : SWP_SHOWWINDOW));
    m_visible = true;
}

void Overlay::Hide() {
    if (m_hwnd && m_visible)
        ShowWindow(m_hwnd, SW_HIDE);
    m_visible = false;
}
