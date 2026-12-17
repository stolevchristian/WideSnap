#pragma once
#include <windows.h>
#include <string>
#include <unordered_map>
#include <vector>

// A run of adjacent zones, first..last inclusive. A single zone is a span with first == last.
struct ZoneSpan {
    size_t first = 0;
    size_t last = 0;

    bool Single() const { return first == last; }
    bool Contains(size_t i) const { return i >= first && i <= last; }
    bool operator==(const ZoneSpan&) const = default;
};

// Column widths for one monitor, stored as fractions of the work area that sum to 1.
class Layout {
public:
    static constexpr double kMinWidth = 0.05;  // 5% of the monitor (~256 px on a 5120 px wide screen)
    static constexpr size_t kMaxZones = 8;

    Layout() : Layout(1) {}
    explicit Layout(size_t zones);

    size_t Count() const { return m_widths.size(); }
    double Width(size_t i) const { return m_widths[i]; }
    double Width(ZoneSpan span) const;
    double Left(size_t i) const;
    size_t ZoneAt(double fraction) const;

    // Each returns false when nothing changed (zones already at their limit).
    // Grow/Shrink resize the span as a whole, keeping the proportions of the zones inside it.
    bool Grow(ZoneSpan span, double amount);    // takes space from the other zones in proportion to their slack
    bool Shrink(ZoneSpan span, double amount);  // gives space to the other zones in proportion to their width
    bool Split(size_t i);                       // zone i becomes two halves at i and i + 1
    bool Remove(size_t i);                      // the freed width goes to the neighbouring zones

    std::wstring Serialize() const;
    static bool Parse(const std::wstring& text, Layout& out);

private:
    void Normalize();
    std::vector<double> m_widths;
};

// Pixel rectangle of zone i inside a monitor's work area. Adjacent zones share edges exactly.
RECT ZoneRect(const RECT& work, const Layout& layout, size_t i);
RECT SpanRect(const RECT& work, const Layout& layout, ZoneSpan span);

// One layout per monitor, persisted to %APPDATA%\WideSnap\layouts.txt.
class LayoutStore {
public:
    static constexpr size_t kDefaultZones = 3;

    void Load();
    void Save() const;
    Layout& Get(const std::wstring& monitor);
    void Reset(const std::wstring& monitor);
    void ResetAll();

private:
    std::unordered_map<std::wstring, Layout> m_layouts;
};
