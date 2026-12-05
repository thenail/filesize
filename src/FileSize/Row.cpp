#include "pch.h"
#include "Row.h"
#if __has_include("Row.g.cpp")
#include "Row.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::FileSize::implementation
{
    Thickness Row::Indent() const
    {
        // 20 per level: the width of the chevron, so a child's chevron sits
        // under its parent's folder icon, as in Explorer's tree.
        return ThicknessHelper::FromLengths(m_data.Depth * 20.0, 0, 0, 0);
    }

    hstring Row::ExpanderGlyph() const
    {
        // ChevronDown when open, ChevronRight when closed.
        return m_data.Expanded ? L"" : L"";
    }

    void Row::Ticked(bool ticked)
    {
        if (m_ticked == ticked) return;
        m_ticked = ticked;
        Raise(L"Ticked");
    }

    Visibility Row::TickVisibility() const
    {
        bool item = m_data.Kind == ::FileSize::RowKind::File || m_data.Kind == ::FileSize::RowKind::Folder;
        return item && !m_data.NoTick ? Visibility::Visible : Visibility::Collapsed;
    }

    hstring Row::ToString() const
    {
        if (m_data.OnDisk.empty()) return hstring{ m_data.Name };
        return hstring{ m_data.Name + L", " + m_data.OnDisk };
    }

    void Row::Raise(wchar_t const* name)
    {
        m_propertyChanged(*this, Data::PropertyChangedEventArgs{ name });
    }

    void Row::Assign(::FileSize::RowData data)
    {
        auto old = std::move(m_data);
        m_data = std::move(data);

        // Only what changed: a live update touches a few numbers in a few
        // rows, and every notification re-renders its binding.
        if (old.Name != m_data.Name) Raise(L"Name");
        if (old.Glyph != m_data.Glyph) Raise(L"Glyph");
        if (old.Depth != m_data.Depth) Raise(L"Indent");
        if (old.Expanded != m_data.Expanded) Raise(L"ExpanderGlyph");
        if (old.CanExpand != m_data.CanExpand) Raise(L"ExpanderOpacity");
        if (old.OnDisk != m_data.OnDisk) Raise(L"OnDisk");
        if (old.Size != m_data.Size) Raise(L"Size");
        if (old.Share != m_data.Share) Raise(L"Share");
        if (old.ShareText != m_data.ShareText)
        {
            Raise(L"ShareText");
            Raise(L"ShareOpacity");
        }
        if (old.Files != m_data.Files) Raise(L"Files");
        if (old.Folders != m_data.Folders) Raise(L"Folders");
        if (old.Modified != m_data.Modified) Raise(L"Modified");
        if (old.Detail != m_data.Detail) Raise(L"Detail");
        if (old.Note != m_data.Note)
        {
            Raise(L"Note");
            Raise(L"NoteVisibility");
            Raise(L"NameSpan");
            Raise(L"DetailVisibility");
            Raise(L"Hint");
        }
        else if (old.Hint != m_data.Hint) Raise(L"Hint");
        if (old.Dim != m_data.Dim) Raise(L"TextOpacity");
        if (old.Kind != m_data.Kind || old.NoTick != m_data.NoTick)
        {
            Raise(L"TickVisibility");
            Raise(L"GroupVisibility");
        }
        if (old.Action != m_data.Action) Raise(L"ActionVisibility");
    }
}
