#pragma once
#include "Layout.h"
#include "Overlay.h"
#include <optional>

constexpr UINT WM_APP_WHEEL = WM_APP + 1;   // wParam: wheel delta (signed short), lParam: 1 when Ctrl is held
constexpr UINT WM_APP_MIDDLE = WM_APP + 2;  // middle click during a drag

// Watches window drags, shows the zones, snaps dropped windows and keeps snapped windows in their zones.
//
// Zones are only shown and used while a window is dragged with Shift held:
//   drop                                 = snap the window to the zone under the cursor
//   drop near the edge between two zones = span the window across both zones
//   wheel up/down                        = grow/shrink the targeted zone(s)
//   Ctrl+wheel up/down                   = split/remove the targeted zone (single zone only)
//   middle click                         = reset this monitor to the default layout
// Release Shift before dropping to drop the window normally.
class Snapper {
public:
    bool Start(HINSTANCE instance, HWND messageWindow);
    void Stop();
    bool HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void ResetLayouts();

private:
    struct Monitor {
        HMONITOR handle = nullptr;
        RECT work{};
        std::wstring key;
    };
    struct Snapped {
        std::wstring monitor;
        ZoneSpan zones;
    };
    struct Drag {
        HWND hwnd = nullptr;
        bool resizing = false;
        RECT startRect{};
        bool moved = false;  // nothing is shown until the window actually moves (a title bar click also starts a drag)
        bool active = false;  // Shift is held: zones are shown and the window snaps on drop
        Monitor monitor;
        std::optional<ZoneSpan> target;  // zone(s) the window snaps to on drop
        bool locked = false;  // keep the same target after a wheel step until the cursor moves away
        POINT lockPoint{};
        int wheelRemainder = 0;
        std::optional<Snapped> previous;
    };

    static void CALLBACK WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD,
                                      DWORD);
    static LRESULT CALLBACK MouseProc(int code, WPARAM wp, LPARAM lp);

    void OnMoveSizeStart(HWND hwnd);
    void OnMoveSizeEnd(HWND hwnd);
    void UpdateDrag();
    void OnWheel(int delta, bool ctrl);
    void OnMiddleClick();
    ZoneSpan TargetUnderCursor(const Monitor& monitor);
    void StopDragHooks();
    void Redraw();

    void OnZoneSplit(const std::wstring& monitor, size_t zone);
    void OnZoneRemoved(const std::wstring& monitor, size_t zone);
    void Reflow(const Monitor& monitor);
    void ReflowAll();

    static void SnapWindow(HWND hwnd, const RECT& zone, bool async);
    static bool GetMonitor(HMONITOR handle, Monitor& out);
    static bool IsSnappable(HWND hwnd);

    static Snapper* s_self;

    HWND m_wnd = nullptr;
    HWINEVENTHOOK m_eventHook = nullptr;
    HHOOK m_mouseHook = nullptr;
    bool m_middleSwallowed = false;  // so the matching button-up is swallowed even if Shift was released
    Overlay m_overlay;
    LayoutStore m_layouts;
    bool m_layoutsDirty = false;
    std::unordered_map<HWND, Snapped> m_snapped;
    Drag m_drag;
};
