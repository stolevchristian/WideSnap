#include "Layout.h"
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

constexpr double kEpsilon = 1e-9;

std::wstring StorePath() {
    PWSTR appData = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData))) {
        path = appData;
        path += L"\\WideSnap";
        CreateDirectoryW(path.c_str(), nullptr);
        path += L"\\layouts.txt";
    }
    CoTaskMemFree(appData);
    return path;
}

}  // namespace

Layout::Layout(size_t zones) : m_widths(std::clamp<size_t>(zones, 1, kMaxZones)) {
    std::fill(m_widths.begin(), m_widths.end(), 1.0 / m_widths.size());
}

double Layout::Left(size_t i) const {
    double left = 0;
    for (size_t j = 0; j < i; ++j)
        left += m_widths[j];
    return left;
}

size_t Layout::ZoneAt(double fraction) const {
    double right = 0;
    for (size_t i = 0; i < m_widths.size(); ++i) {
        right += m_widths[i];
        if (fraction < right)
            return i;
    }
    return m_widths.size() - 1;
}

double Layout::Width(ZoneSpan span) const {
    double width = 0;
    for (size_t j = span.first; j <= span.last; ++j)
        width += m_widths[j];
    return width;
}

bool Layout::Grow(ZoneSpan span, double amount) {
    double slack = 0;  // what the zones outside the span can still give up
    for (size_t j = 0; j < m_widths.size(); ++j)
        if (!span.Contains(j))
            slack += std::max(0.0, m_widths[j] - kMinWidth);

    amount = std::min(amount, slack);
    if (amount < kEpsilon)
        return false;

    const double spanWidth = Width(span);
    for (size_t j = 0; j < m_widths.size(); ++j) {
        if (span.Contains(j))
            m_widths[j] += amount * m_widths[j] / spanWidth;
        else
            m_widths[j] -= amount * std::max(0.0, m_widths[j] - kMinWidth) / slack;
    }
    Normalize();
    return true;
}

bool Layout::Shrink(ZoneSpan span, double amount) {
    double slack = 0;  // what the zones inside the span can still give up
    for (size_t j = span.first; j <= span.last; ++j)
        slack += std::max(0.0, m_widths[j] - kMinWidth);

    const double others = 1.0 - Width(span);
    amount = std::min(amount, slack);
    if (others < kEpsilon || amount < kEpsilon)
        return false;

    for (size_t j = 0; j < m_widths.size(); ++j) {
        if (span.Contains(j))
            m_widths[j] -= amount * std::max(0.0, m_widths[j] - kMinWidth) / slack;
        else
            m_widths[j] += amount * m_widths[j] / others;
    }
    Normalize();
    return true;
}

bool Layout::Split(size_t i) {
    const double half = m_widths[i] / 2;
    if (m_widths.size() >= kMaxZones || half < kMinWidth)
        return false;

    m_widths[i] = half;
    m_widths.insert(m_widths.begin() + i + 1, half);
    return true;
}

bool Layout::Remove(size_t i) {
    if (m_widths.size() < 2)
        return false;

    const double freed = m_widths[i];
    m_widths.erase(m_widths.begin() + i);
    if (i == 0) {
        m_widths[0] += freed;
    } else if (i == m_widths.size()) {
        m_widths[i - 1] += freed;
    } else {
        m_widths[i - 1] += freed / 2;
        m_widths[i] += freed / 2;
    }
    Normalize();
    return true;
}

void Layout::Normalize() {
    double sum = 0;
    for (double w : m_widths)
        sum += w;
    for (double& w : m_widths)
        w /= sum;
}

std::wstring Layout::Serialize() const {
    std::wstring text;
    wchar_t buffer[32];
    for (size_t i = 0; i < m_widths.size(); ++i) {
        swprintf_s(buffer, L"%s%.6f", i ? L"," : L"", m_widths[i]);
        text += buffer;
    }
    return text;
}

bool Layout::Parse(const std::wstring& text, Layout& out) {
    std::vector<double> widths;
    const wchar_t* p = text.c_str();
    while (*p) {
        wchar_t* end = nullptr;
        const double w = wcstod(p, &end);
        // Widths are relative and normalized below; the upper bound rejects "inf" and sums that would overflow.
        if (end == p || !(w > 0 && w <= 1e6) || (*end != L',' && *end != L'\0'))
            return false;
        widths.push_back(w);
        p = (*end == L',') ? end + 1 : end;
    }
    if (widths.empty() || widths.size() > kMaxZones)
        return false;

    out.m_widths = std::move(widths);
    out.Normalize();
    return true;
}

RECT ZoneRect(const RECT& work, const Layout& layout, size_t i) {
    const double width = work.right - work.left;
    const double left = layout.Left(i);
    RECT r = work;
    r.left = work.left + static_cast<LONG>(std::lround(left * width));
    r.right = (i + 1 == layout.Count()) ? work.right
                                        : work.left + static_cast<LONG>(std::lround((left + layout.Width(i)) * width));
    return r;
}

RECT SpanRect(const RECT& work, const Layout& layout, ZoneSpan span) {
    RECT r = ZoneRect(work, layout, span.first);
    r.right = ZoneRect(work, layout, span.last).right;
    return r;
}

void LayoutStore::Load() {
    m_layouts.clear();
    const std::wstring path = StorePath();
    FILE* file = nullptr;
    if (path.empty() || _wfopen_s(&file, path.c_str(), L"r, ccs=UTF-8") != 0 || !file)
        return;

    wchar_t line[1024];
    while (fgetws(line, _countof(line), file)) {
        std::wstring entry = line;
        while (!entry.empty() && (entry.back() == L'\n' || entry.back() == L'\r'))
            entry.pop_back();

        const size_t tab = entry.find(L'\t');
        Layout layout;
        if (tab != std::wstring::npos && Layout::Parse(entry.substr(tab + 1), layout))
            m_layouts[entry.substr(0, tab)] = layout;
    }
    fclose(file);
}

void LayoutStore::Save() const {
    const std::wstring path = StorePath();
    FILE* file = nullptr;
    if (path.empty() || _wfopen_s(&file, path.c_str(), L"w, ccs=UTF-8") != 0 || !file)
        return;

    for (const auto& [monitor, layout] : m_layouts)
        fwprintf(file, L"%s\t%s\n", monitor.c_str(), layout.Serialize().c_str());
    fclose(file);
}

Layout& LayoutStore::Get(const std::wstring& monitor) {
    return m_layouts.try_emplace(monitor, kDefaultZones).first->second;
}

void LayoutStore::Reset(const std::wstring& monitor) {
    m_layouts.insert_or_assign(monitor, Layout(kDefaultZones));
}

void LayoutStore::ResetAll() {
    for (auto& [monitor, layout] : m_layouts)
        layout = Layout(kDefaultZones);
}
