#pragma once

#include "Row.g.h"

namespace FileSize
{
    enum class RowKind
    {
        Folder,
        File,
        /// "312 more items": the rest of a long folder.
        More,
        Type,
        /// A heading in the Selected pane: where the items below it were picked.
        Group,
    };

    /// What a row says, and what it stands for.
    struct RowData
    {
        RowKind Kind{ RowKind::Folder };

        /// Unique in its table: a path, "more:" and a folder's path, or
        /// "type:" and an extension.
        std::wstring Key;
        /// The file or folder; for More, the folder it continues.
        std::wstring Path;
        int Depth{};
        bool CanExpand{};
        bool Expanded{};

        std::wstring Name;
        std::wstring Glyph;
        std::wstring OnDisk;
        std::wstring Size;
        double Share{};
        std::wstring ShareText;
        std::wstring Files;
        std::wstring Folders;
        std::wstring Modified;
        std::wstring Detail;
        std::wstring Note;
        /// A tooltip's longer text; the note's, when there is none.
        std::wstring Hint;
        /// Where a selected item was picked (Core::SelectedItem::Source).
        std::wstring Source;
        /// A group heading with its own Clear: there is more than one group.
        bool Action{};
        /// Shown, but not to be ticked: what is in the Recycle Bin.
        bool NoTick{};
        /// Dimmed for folders that could not be read, and links.
        bool Dim{};

        /// For sorting, and for the delete confirmation.
        std::uint64_t OnDiskBytes{};
        std::uint64_t SizeBytes{};
        std::uint64_t FileCount{};
        std::uint64_t FolderCount{};
        std::int64_t ModifiedTime{};
    };
}

namespace winrt::FileSize::implementation
{
    struct Row : RowT<Row>
    {
        Row() = default;

        ::FileSize::RowData const& Data() const { return m_data; }

        /// Takes new values, telling the bindings about those that changed.
        void Assign(::FileSize::RowData data);

        hstring Name() const { return hstring{ m_data.Name }; }
        hstring Glyph() const { return hstring{ m_data.Glyph }; }
        Microsoft::UI::Xaml::Thickness Indent() const;
        hstring ExpanderGlyph() const;
        double ExpanderOpacity() const { return m_data.CanExpand ? 1.0 : 0.0; }
        hstring OnDisk() const { return hstring{ m_data.OnDisk }; }
        hstring Size() const { return hstring{ m_data.Size }; }
        double Share() const { return m_data.Share; }
        hstring ShareText() const { return hstring{ m_data.ShareText }; }
        double ShareOpacity() const { return m_data.ShareText.empty() ? 0.0 : 1.0; }
        hstring Files() const { return hstring{ m_data.Files }; }
        hstring Folders() const { return hstring{ m_data.Folders }; }
        hstring Modified() const { return hstring{ m_data.Modified }; }
        hstring Detail() const { return hstring{ m_data.Detail }; }
        hstring Note() const { return hstring{ m_data.Note }; }
        Microsoft::UI::Xaml::Visibility NoteVisibility() const
        {
            return m_data.Note.empty() ? Microsoft::UI::Xaml::Visibility::Collapsed : Microsoft::UI::Xaml::Visibility::Visible;
        }
        int32_t NameSpan() const { return m_data.Note.empty() ? 2 : 1; }
        Microsoft::UI::Xaml::Visibility DetailVisibility() const
        {
            return m_data.Note.empty() ? Microsoft::UI::Xaml::Visibility::Visible : Microsoft::UI::Xaml::Visibility::Collapsed;
        }
        Microsoft::UI::Xaml::Visibility GroupVisibility() const
        {
            return m_data.Kind == ::FileSize::RowKind::Group ? Microsoft::UI::Xaml::Visibility::Visible
                                                             : Microsoft::UI::Xaml::Visibility::Collapsed;
        }
        Microsoft::UI::Xaml::Visibility ActionVisibility() const
        {
            return m_data.Action ? Microsoft::UI::Xaml::Visibility::Visible : Microsoft::UI::Xaml::Visibility::Collapsed;
        }
        hstring Hint() const { return hstring{ m_data.Hint.empty() ? m_data.Note : m_data.Hint }; }
        double TextOpacity() const { return m_data.Dim ? 0.6 : 1.0; }
        bool Ticked() const { return m_ticked; }
        void Ticked(bool ticked);
        Microsoft::UI::Xaml::Visibility TickVisibility() const;

        /// What a screen reader says for the row: its name and its size.
        hstring ToString() const;

        event_token PropertyChanged(Microsoft::UI::Xaml::Data::PropertyChangedEventHandler const& handler)
        {
            return m_propertyChanged.add(handler);
        }
        void PropertyChanged(event_token const& token) noexcept { m_propertyChanged.remove(token); }

    private:
        void Raise(wchar_t const* name);

        ::FileSize::RowData m_data;
        bool m_ticked{};
        event<Microsoft::UI::Xaml::Data::PropertyChangedEventHandler> m_propertyChanged;
    };
}
