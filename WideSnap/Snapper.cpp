#include "Snapper.h"
#include "Log.h"
#include <dwmapi.h>
#include <algorithm>
#include <cstdlib>

#pragma comment(lib, "dwmapi.lib")

namespace {

constexpr UINT_PTR kDragTimer = 1;
constexpr UINT kDragTimerMs = 16;
constexpr double kWheelStep = 0.02;  // 2% of the monitor width per wheel notch
constexpr int kUnlockDistance = 8;   // pixels the cursor must move after a wheel step to retarget zones
constexpr int kSpanDistance = 40;    // within this many pixels of the edge between two zones, target both

bool KeyDown(int vk) {
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

}  // namespace

Snapper* Snapper::s_self = nullptr;

bool Snapper::Start(HINSTANCE instance, HWND messageWindow) {
    s_self = this;
    m_wnd = messageWindow;
    m_layouts.Load();
    if (!m_overlay.Create(instance))
        return false;

    m_eventHook = SetWinEventHook(EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND, nullptr, WinEventProc, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    return m_eventHook != nullptr;
}

void Snapper::Stop() {
    StopDragHooks();
    if (m_eventHook)
        UnhookWinEvent(m_eventHook);
    m_eventHook = nullptr;
    m_overlay.Destroy();
    if (m_layoutsDirty)
        m_layouts.Save();
    s_self = nullptr;
}

bool Snapper::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kDragTimer)
            return false;
        UpdateDrag();
        return true;
    case WM_APP_WHEEL:
        OnWheel(static_cast<short>(wp), lp != 0);
        return true;
    case WM_APP_MIDDLE:
        OnMiddleClick();
        return true;
    }
    return false;
}

void Snapper::ResetLayouts() {
    m_layouts.ResetAll();
    m_layouts.Save();
    m_layoutsDirty = false;
    ReflowAll();
}

void CALLBACK Snapper::WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD,
                                    DWORD) {
    if (!s_self || idObject != OBJID_WINDOW || idChild != CHILDID_SELF)
        return;
    if (event == EVENT_SYSTEM_MOVESIZESTART)
        s_self->OnMoveSizeStart(hwnd);
    else if (event == EVENT_SYSTEM_MOVESIZEEND)
        s_self->OnMoveSizeEnd(hwnd);
}

// Runs on our UI thread. Must return fast or Windows silently removes the hook, so it only posts messages.
// Without Shift the wheel and middle button pass through untouched.
LRESULT CALLBACK Snapper::MouseProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && s_self && s_self->m_drag.hwnd && !s_self->m_drag.resizing) {
        const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        const bool shift = KeyDown(VK_SHIFT);
        switch (wp) {
        case WM_MOUSEWHEEL:
            if (!shift)
                break;
            PostMessageW(s_self->m_wnd, WM_APP_WHEEL, static_cast<WPARAM>(static_cast<short>(HIWORD(info->mouseData))),
                         KeyDown(VK_CONTROL) ? 1 : 0);
            return 1;
        case WM_MBUTTONDOWN:
            if (!shift)
                break;
            s_self->m_middleSwallowed = true;
            PostMessageW(s_self->m_wnd, WM_APP_MIDDLE, 0, 0);
            return 1;
        case WM_MBUTTONUP:
            if (!s_self->m_middleSwallowed)
                break;
            s_self->m_middleSwallowed = false;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

void Snapper::OnMoveSizeStart(HWND hwnd) {
    if (!IsSnappable(hwnd))
        return;
    if (m_drag.hwnd) {  // a previous drag never reported its end
        StopDragHooks();
        m_overlay.Hide();
    }

    m_drag = Drag{};
    m_drag.hwnd = hwnd;
    GetWindowRect(hwnd, &m_drag.startRect);

    // The move/size loop starts on mouse down, so the cursor is still on the part of the frame that was grabbed.
    POINT pt;
    GetCursorPos(&pt);
    DWORD_PTR hit = HTCAPTION;
    if (!SendMessageTimeoutW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y), SMTO_ABORTIFHUNG, 100, &hit))
        hit = HTCAPTION;
    m_drag.resizing = hit >= HTLEFT && hit <= HTBOTTOMRIGHT;
    if (m_drag.resizing)
        return;

    if (auto it = m_snapped.find(hwnd); it != m_snapped.end()) {
        m_drag.previous = it->second;
        m_snapped.erase(it);
    }

    m_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);
    if (!m_mouseHook)
        Log(L"SetWindowsHookEx failed: %lu", GetLastError());
    SetTimer(m_wnd, kDragTimer, kDragTimerMs, nullptr);
    UpdateDrag();
}

void Snapper::OnMoveSizeEnd(HWND hwnd) {
    if (!hwnd || hwnd != m_drag.hwnd)
        return;

    const Drag drag = std::move(m_drag);
    m_drag = Drag{};
    StopDragHooks();
    m_overlay.Hide();

    RECT end{};
    GetWindowRect(hwnd, &end);
    const bool moved = !EqualRect(&end, &drag.startRect);

    if (drag.resizing) {
        if (moved)
            m_snapped.erase(hwnd);  // resized by hand, stop managing it
        return;
    }

    if (m_layoutsDirty) {
        m_layouts.Save();
        m_layoutsDirty = false;
    }

    // An unmoved window means a plain title bar click or a drag cancelled with Esc: it keeps its old zone,
    // re-fitted in case the layout changed during the drag.
    std::optional<Snapped> target;
    Monitor monitor = drag.monitor;
    if (!moved) {
        target = drag.previous;
        if (!GetMonitor(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), monitor))
            return;
    } else if (KeyDown(VK_SHIFT) && drag.target) {
        target = Snapped{drag.monitor.key, *drag.target};
    }
    if (!target || target->monitor != monitor.key)
        return;

    const Layout& layout = m_layouts.Get(monitor.key);
    if (target->zones.last >= layout.Count())
        return;

    if (IsZoomed(hwnd))
        ShowWindow(hwnd, SW_RESTORE);
    SnapWindow(hwnd, SpanRect(monitor.work, layout, target->zones), false);
    m_snapped[hwnd] = *target;
}

void Snapper::UpdateDrag() {
    if (!m_drag.hwnd || m_drag.resizing)
        return;

    // Safety net: if the end event was lost, don't keep swallowing the wheel forever.
    GUITHREADINFO gti{sizeof(gti)};
    const DWORD thread = GetWindowThreadProcessId(m_drag.hwnd, nullptr);
    if (!IsWindow(m_drag.hwnd) || (GetGUIThreadInfo(thread, &gti) && !(gti.flags & GUI_INMOVESIZE))) {
        OnMoveSizeEnd(m_drag.hwnd);
        return;
    }

    if (!m_drag.moved) {
        RECT now;
        if (!GetWindowRect(m_drag.hwnd, &now) || EqualRect(&now, &m_drag.startRect))
            return;
        m_drag.moved = true;
    }

    POINT pt;
    GetCursorPos(&pt);
    Monitor monitor;
    if (!GetMonitor(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), monitor))
        return;

    const bool sameMonitor = monitor.handle == m_drag.monitor.handle && EqualRect(&monitor.work, &m_drag.monitor.work);
    if (m_drag.locked && (!sameMonitor || std::abs(pt.x - m_drag.lockPoint.x) > kUnlockDistance ||
                          std::abs(pt.y - m_drag.lockPoint.y) > kUnlockDistance))
        m_drag.locked = false;

    const std::optional<ZoneSpan> target = m_drag.locked ? m_drag.target : TargetUnderCursor(monitor);
    const bool active = KeyDown(VK_SHIFT);
    const bool changed = !sameMonitor || target != m_drag.target || active != m_drag.active;

    m_drag.monitor = monitor;
    m_drag.target = target;
    m_drag.active = active;
    if (changed)
        Redraw();
}

ZoneSpan Snapper::TargetUnderCursor(const Monitor& monitor) {
    POINT pt;
    GetCursorPos(&pt);
    const Layout& layout = m_layouts.Get(monitor.key);

    for (size_t i = 0; i + 1 < layout.Count(); ++i)
        if (std::abs(pt.x - ZoneRect(monitor.work, layout, i).right) <= kSpanDistance)
            return {i, i + 1};

    const double width = monitor.work.right - monitor.work.left;
    const size_t zone = layout.ZoneAt(std::clamp((pt.x - monitor.work.left) / width, 0.0, 1.0));
    return {zone, zone};
}

void Snapper::OnWheel(int delta, bool ctrl) {
    UpdateDrag();  // Shift may have been pressed since the last timer tick
    if (!m_drag.hwnd || m_drag.resizing || !m_drag.active || !m_drag.target)
        return;

    Layout& layout = m_layouts.Get(m_drag.monitor.key);
    const std::wstring& key = m_drag.monitor.key;
    bool changed = false;

    m_drag.wheelRemainder += delta;
    while (std::abs(m_drag.wheelRemainder) >= WHEEL_DELTA) {
        const int direction = m_drag.wheelRemainder > 0 ? 1 : -1;
        m_drag.wheelRemainder -= direction * WHEEL_DELTA;
        const ZoneSpan span = *m_drag.target;

        if (!ctrl) {
            changed |= direction > 0 ? layout.Grow(span, kWheelStep) : layout.Shrink(span, kWheelStep);
        } else if (!span.Single()) {
            // Splitting or removing is ambiguous while two zones are targeted.
        } else if (direction > 0) {
            if (layout.Split(span.first)) {
                OnZoneSplit(key, span.first);
                changed = true;
            }
        } else if (layout.Remove(span.first)) {
            OnZoneRemoved(key, span.first);
            const size_t zone = std::min(span.first, layout.Count() - 1);
            m_drag.target = ZoneSpan{zone, zone};
            changed = true;
        }
    }
    if (!changed)
        return;

    // Growing/shrinking keeps the same target even if its edges move past the cursor.
    // After a split or removal, target whatever is under the cursor now.
    if (ctrl) {
        m_drag.locked = false;
        m_drag.target = TargetUnderCursor(m_drag.monitor);
    } else {
        m_drag.locked = true;
        GetCursorPos(&m_drag.lockPoint);
    }

    m_layoutsDirty = true;
    Reflow(m_drag.monitor);
    Redraw();
}

void Snapper::OnMiddleClick() {
    UpdateDrag();
    if (!m_drag.hwnd || m_drag.resizing || !m_drag.active)
        return;

    m_layouts.Reset(m_drag.monitor.key);
    m_layoutsDirty = true;
    m_drag.locked = false;
    m_drag.target = TargetUnderCursor(m_drag.monitor);
    Reflow(m_drag.monitor);
    Redraw();
}

void Snapper::StopDragHooks() {
    KillTimer(m_wnd, kDragTimer);
    if (m_mouseHook)
        UnhookWindowsHookEx(m_mouseHook);
    m_mouseHook = nullptr;
    m_middleSwallowed = false;  // the button-up may never reach the hook now
}

void Snapper::Redraw() {
    if (!m_drag.active || !m_drag.target)
        m_overlay.Hide();
    else
        m_overlay.Show(m_drag.monitor.work, m_layouts.Get(m_drag.monitor.key), *m_drag.target);
}

// Zone `zone` became `zone` and `zone + 1`. A window in just that zone keeps the left half (making room for
// the new zone); a window spanning across it keeps covering both halves.
// The dragged window's previous zone is updated too, since cancelling the drag puts it back there.
void Snapper::OnZoneSplit(const std::wstring& monitor, size_t zone) {
    const auto adjust = [&](Snapped& snapped) {
        if (snapped.monitor != monitor)
            return;
        ZoneSpan& s = snapped.zones;
        if (s.first > zone) {
            ++s.first;
            ++s.last;
        } else if (s.last >= zone && !s.Single()) {
            ++s.last;
        }
    };
    for (auto& entry : m_snapped)
        adjust(entry.second);
    if (m_drag.previous)
        adjust(*m_drag.previous);
}

// Windows in only the removed zone are forgotten (left where they are); spans across it shrink by one zone.
void Snapper::OnZoneRemoved(const std::wstring& monitor, size_t zone) {
    const auto removed = [&](const Snapped& snapped) {
        return snapped.monitor == monitor && snapped.zones == ZoneSpan{zone, zone};
    };
    const auto adjust = [&](Snapped& snapped) {
        if (snapped.monitor != monitor)
            return;
        ZoneSpan& s = snapped.zones;
        if (s.first > zone)
            --s.first;
        if (s.last >= zone)
            --s.last;
    };
    std::erase_if(m_snapped, [&](const auto& entry) { return removed(entry.second); });
    for (auto& entry : m_snapped)
        adjust(entry.second);
    if (m_drag.previous && removed(*m_drag.previous))
        m_drag.previous.reset();
    else if (m_drag.previous)
        adjust(*m_drag.previous);
}

void Snapper::Reflow(const Monitor& monitor) {
    const Layout& layout = m_layouts.Get(monitor.key);
    for (auto it = m_snapped.begin(); it != m_snapped.end();) {
        const auto& [hwnd, snapped] = *it;
        if (!IsWindow(hwnd) || (snapped.monitor == monitor.key && snapped.zones.last >= layout.Count())) {
            it = m_snapped.erase(it);
            continue;
        }
        if (snapped.monitor == monitor.key && !IsIconic(hwnd) && !IsZoomed(hwnd))
            SnapWindow(hwnd, SpanRect(monitor.work, layout, snapped.zones), true);
        ++it;
    }
}

void Snapper::ReflowAll() {
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR handle, HDC, LPRECT, LPARAM self) -> BOOL {
            Monitor monitor;
            if (GetMonitor(handle, monitor))
                reinterpret_cast<Snapper*>(self)->Reflow(monitor);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(this));
}

// Places the window so its visible frame (without the invisible resize borders of Windows 10/11) fills the zone.
void Snapper::SnapWindow(HWND hwnd, const RECT& zone, bool async) {
    // A second synchronous pass corrects windows that changed DPI (and so border size) while moving between monitors.
    const int passes = async ? 1 : 2;
    for (int pass = 0; pass < passes; ++pass) {
        RECT window, frame;
        if (!GetWindowRect(hwnd, &window))
            return;
        if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
            frame = window;
        if (pass > 0 && EqualRect(&frame, &zone))
            return;

        const int left = zone.left - (frame.left - window.left);
        const int top = zone.top - (frame.top - window.top);
        const int right = zone.right + (window.right - frame.right);
        const int bottom = zone.bottom + (window.bottom - frame.bottom);
        SetWindowPos(hwnd, nullptr, left, top, right - left, bottom - top,
                     SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | (async ? SWP_ASYNCWINDOWPOS : 0));
    }
}

bool Snapper::GetMonitor(HMONITOR handle, Monitor& out) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!handle || !GetMonitorInfoW(handle, &info))
        return false;
    out.handle = handle;
    out.work = info.rcWork;
    out.key = info.szDevice;
    return true;
}

bool Snapper::IsSnappable(HWND hwnd) {
    if (!hwnd || !IsWindowVisible(hwnd) || GetAncestor(hwnd, GA_ROOT) != hwnd)
        return false;
    const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    const LONG exStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    // Fixed-size dialogs and tool palettes can't be resized into a zone.
    return !(style & WS_CHILD) && (style & WS_THICKFRAME) && !(exStyle & WS_EX_TOOLWINDOW);
}
