#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif
#include "AppIcon.h"
#include "CommandLine.h"
#include "Format.h"
#include "Strings.h"
#include "SelectionStore.h"

using namespace winrt;
using namespace Microsoft::UI;
using namespace Microsoft::UI::Windowing;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace Core = ::FileSize::Core;
namespace Strings = ::FileSize::Strings;
namespace Format = ::FileSize::Format;
namespace WinShell = ::FileSize::Shell;

namespace winrt::FileSize::implementation
{
    namespace
    {
        wchar_t const* DriveGlyph(unsigned type)
        {
            switch (type)
            {
            case DRIVE_REMOVABLE: return L"";   // USB
            case DRIVE_REMOTE: return L"";      // MapDrive
            case DRIVE_CDROM: return L"";       // CD
            default: return L"";                // HardDrive
            }
        }

        /// The saved scan's file: by letter and volume serial, so a
        /// different USB stick that gets the same letter starts fresh.
        std::wstring CacheFile(WinShell::Drive const& drive)
        {
            wchar_t name[32]{};
            swprintf_s(name, L"%c-%08X.bin", drive.Root[0], drive.Serial);
            return Core::AppSettings::ScanDirectory() + L"\\" + name;
        }
    }

    MainWindow::MainWindow()
    {
        InitializeComponent();

        m_settings = Core::AppSettings::Load();
        CreateDirectoryW((Core::AppSettings::ScanDirectory() + L"\\..").c_str(), nullptr);
        CreateDirectoryW(Core::AppSettings::ScanDirectory().c_str(), nullptr);

        SetUpChrome();

        auto queue = DispatcherQueue();
        m_rebuildTimer = queue.CreateTimer();
        m_rebuildTimer.Interval(std::chrono::milliseconds(120));
        m_rebuildTimer.IsRepeating(false);
        m_rebuildTimer.Tick([this](auto&&, auto&&) { Rebuild(); });

        // Free space moves with everything on the drive, not only what
        // the watched folders say: read it again now and then.
        m_spaceTimer = queue.CreateTimer();
        m_spaceTimer.Interval(std::chrono::seconds(10));
        m_spaceTimer.Tick([this](auto&&, auto&&)
        {
            std::uint64_t free = 0, capacity = 0;
            for (auto& entry : m_drives)
            {
                WinShell::UpdateSpace(entry->Info);
                free += entry->Info.Free;
                capacity += entry->Info.Capacity;
            }
            PcSummary().Text(Strings::Format(L"PcFree", { Format::Bytes(free), Format::Bytes(capacity) }));
            UpdateSummary();
        });
        m_spaceTimer.Start();

        m_statusTimer = queue.CreateTimer();
        m_statusTimer.Interval(std::chrono::milliseconds(300));
        m_statusTimer.Tick([this](auto&&, auto&&)
        {
            UpdateSummary();
            // A scan being shown as it goes: the rows grow with it.
            if (m_current && m_current->Model->Status().Live) ScheduleRebuild();
        });

        // ---- the tables

        WireTableEvents(FolderList());

        // The filter, as you type; Escape clears it, Ctrl+F gets to it.
        FilterBox().PlaceholderText(Strings::Get(L"FilterPlaceholder"));
        Automation::AutomationProperties::SetName(FilterBox(), Strings::Get(L"FilterPlaceholder"));
        FilterBox().TextChanged([this](AutoSuggestBox const& box, auto&&)
        {
            m_filter = box.Text();
            ScheduleRebuild();
        });
        FilterBox().KeyDown([this](auto&&, Xaml::Input::KeyRoutedEventArgs const& e)
        {
            if (e.Key() == Windows::System::VirtualKey::Escape && !FilterBox().Text().empty())
            {
                FilterBox().Text(L"");
                e.Handled(true);
            }
        });

        // Every file under the open folder in one list.
        ToolTipService::SetToolTip(ExplorerButton(), box_value(Strings::Get(L"OpenInExplorer")));
        Automation::AutomationProperties::SetName(ExplorerButton(), Strings::Get(L"OpenInExplorer"));
        ExplorerButton().Click([this](auto&&, auto&&)
        {
            if (m_current && !m_list && !m_current->ViewRoot.empty()) OpenInShell(m_current->ViewRoot);
        });
        FlatButton().IsChecked(m_settings.FlatList);
        ToolTipService::SetToolTip(FlatButton(), box_value(Strings::Get(L"FlatList")));
        Automation::AutomationProperties::SetName(FlatButton(), Strings::Get(L"FlatList"));
        auto flat = [this](auto&&, auto&&)
        {
            bool on = FlatButton().IsChecked() && FlatButton().IsChecked().Value();
            if (on == m_settings.FlatList) return;
            m_settings.FlatList = on;
            Rebuild();
        };
        FlatButton().Checked(flat);
        FlatButton().Unchecked(flat);

        // Columns that no longer fit go, from the end of the user's order.
        HeaderHost().SizeChanged([this](auto&&, auto&&) { FitColumns(); });

        // Right-click the headings to choose the columns.
        HeaderHost().ContextRequested([this](UIElement const&, Xaml::Input::ContextRequestedEventArgs const& e)
        {
            Windows::Foundation::Point point{ 0, 0 };
            if (!e.TryGetPosition(HeaderHost(), point)) point = { 8, 32 };
            ShowColumnMenu(HeaderHost(), point);
            e.Handled(true);
        });
        HeaderHost().Background(Media::SolidColorBrush(Windows::UI::Colors::Transparent()));

        Crumbs().ItemClicked([this](auto&&, BreadcrumbBarItemClickedEventArgs const& e)
        {
            auto index = static_cast<std::size_t>(e.Index());
            // On what is worth deleting in a folder, the folder's part goes back.
            if (m_list && !m_list->Scope.empty() && index == 0) GoUp();
            else if (!m_list && index < m_crumbPaths.size()) OpenFolder(m_crumbPaths[index]);
        });

        ScanButton().Click([this](auto&&, auto&&)
        {
            if (!m_current) return;
            if (m_current->Model->Status().Scanning)
            {
                m_current->Model->CancelScan();
            }
            else
            {
                // How far the last scan got, before the new one replaces it.
                m_current->ScanGoal = m_current->Model->Read([](Core::DirTree const* tree)
                {
                    return tree ? (*tree)[0].Total.OnDisk : std::uint64_t{};
                });
                m_current->Scanned = true;
                m_current->Model->Rescan(true);
            }
        });

        WireSelection();
        WirePaneGrip();

        // What is worth deleting in the folder shown: all of it into the
        // selection, or a page of it.
        WorthSelectButton().Content(box_value(Strings::Get(L"WorthSelect")));
        WorthSelectButton().Click([this](auto&&, auto&&) { SelectWorth(); });
        WorthShowButton().Content(box_value(Strings::Get(L"WorthShow")));
        WorthShowButton().Click([this](auto&&, auto&&)
        {
            if (m_current) OpenWorthPage(m_current->ViewRoot);
        });

        // F5 scans again; Backspace and Alt+Left go up a folder, as in Explorer.
        auto addKey = [this](Windows::System::VirtualKey key, Windows::System::VirtualKeyModifiers modifiers,
                             std::function<void()> action)
        {
            Xaml::Input::KeyboardAccelerator accelerator;
            accelerator.Key(key);
            accelerator.Modifiers(modifiers);
            accelerator.Invoked([action](auto&&, Xaml::Input::KeyboardAcceleratorInvokedEventArgs const& e)
            {
                e.Handled(true);
                action();
            });
            DrivePage().KeyboardAccelerators().Append(accelerator);
        };
        using Windows::System::VirtualKey;
        using Windows::System::VirtualKeyModifiers;
        addKey(VirtualKey::F5, VirtualKeyModifiers::None, [this]
        {
            if (m_current && !m_current->Model->Status().Scanning)
            {
                m_current->Scanned = true;
                m_current->Model->Rescan(true);
            }
        });
        addKey(VirtualKey::Back, VirtualKeyModifiers::None, [this] { GoUp(); });
        addKey(VirtualKey::Left, VirtualKeyModifiers::Menu, [this] { GoUp(); });
        addKey(VirtualKey::F, VirtualKeyModifiers::Control, [this] { FilterBox().Focus(FocusState::Keyboard); });
        DrivePage().KeyboardAcceleratorPlacementMode(Xaml::Input::KeyboardAcceleratorPlacementMode::Hidden);

        // ---- the title bar: back goes up a folder; the pane's button shows
        // once the pane has folded away, as in Settings.

        AppTitleBar().BackRequested([this](auto&&, auto&&) { GoUp(); });
        AppTitleBar().PaneToggleRequested([this](auto&&, auto&&) { Nav().IsPaneOpen(!Nav().IsPaneOpen()); });
        Nav().DisplayModeChanged([this](NavigationView const&, NavigationViewDisplayModeChangedEventArgs const& e)
        {
            AppTitleBar().IsPaneToggleButtonVisible(e.DisplayMode() != NavigationViewDisplayMode::Expanded);
        });

        // This PC, at the top of the pane.
        PcImage().Source(WinShell::ComputerPicture(96));
        PcName().Text(WinShell::ComputerName());

        // ---- the pane

        Nav().SelectionChanged([this](NavigationView const&, NavigationViewSelectionChangedEventArgs const& e)
        {
            // What the last delete did belongs to the page it was done on.
            DoneBar().IsOpen(false);

            if (e.IsSettingsSelected())
            {
                ShowPage(Page::Settings);
                return;
            }

            // Nothing: the pane's items are being made again - the page stays.
            auto item = e.SelectedItem().try_as<NavigationViewItem>();
            if (!item) return;

            std::wstring tag{ unbox_value_or<hstring>(item.Tag(), L"") };
            if (tag.starts_with(L"suggest:"))
            {
                DispatcherQueue().TryEnqueue([weak = get_weak(), kind = std::stoi(tag.substr(8))]
                {
                    if (auto self = weak.get()) self->OpenListAsync(kind);
                });
                return;
            }
            CloseList();
            ShowPage(Page::Drive);
            SelectDrive(FindDrive(tag));
        });

        // ---- Settings

        auto onOff = [](bool on) { return Strings::Get(on ? L"On" : L"Off"); };
        OtherDrives().IsOn(m_settings.OtherDrives);
        OtherDrivesState().Text(onOff(m_settings.OtherDrives));
        OtherDrives().Toggled([this, onOff](auto&&, auto&&)
        {
            bool on = OtherDrives().IsOn();
            OtherDrivesState().Text(onOff(on));
            if (m_loading || on == m_settings.OtherDrives) return;
            m_settings.OtherDrives = on;
            SaveSettings();
            RefreshDrives();
        });

        ClearScansButton().Click([this](auto&&, auto&&)
        {
            auto folder = Core::AppSettings::ScanDirectory();
            WIN32_FIND_DATAW data{};
            HANDLE find = FindFirstFileW((folder + L"\\*.bin").c_str(), &data);
            if (find != INVALID_HANDLE_VALUE)
            {
                do DeleteFileW((folder + L"\\" + data.cFileName).c_str());
                while (FindNextFileW(find, &data));
                FindClose(find);
            }
            ClearScansButton().Content(box_value(Strings::Get(L"Cleared")));
            ClearScansButton().IsEnabled(false);
        });

        if (auto version = WinShell::Version(); !version.empty())
            VersionText().Text(Strings::Format(L"Version", { version }));

        BuildHeader();
        RefreshDrives();
        m_loading = false;

        // Started to show a folder (the MCP server's open_in_file_size).
        if (auto folder = ::FileSize::CommandLine::Value(L"--open")) OpenFromOutside(*folder);

        Closed([this](auto&&, auto&&) { Shutdown(); });
    }

    void MainWindow::SetUpChrome()
    {
        // The title lives in the title bar, as in the Settings app. The
        // caption buttons stay Windows' own, snap layouts and all.
        ExtendsContentIntoTitleBar(true);
        SetTitleBar(AppTitleBar());
        AppWindow().TitleBar().PreferredHeightOption(TitleBarHeightOption::Tall);

        // The caption buttons are drawn by Windows for the SYSTEM theme; when
        // the window's own theme differs they vanish into the background, so
        // they are recoloured from the window's theme whenever it changes.
        auto paintCaption = [this]
        {
            bool dark = Root().ActualTheme() == ElementTheme::Dark;
            auto titleBar = AppWindow().TitleBar();
            Windows::UI::Color text = dark ? Windows::UI::Color{ 255, 255, 255, 255 } : Windows::UI::Color{ 228, 0, 0, 0 };
            Windows::UI::Color dim = dark ? Windows::UI::Color{ 93, 255, 255, 255 } : Windows::UI::Color{ 92, 0, 0, 0 };
            Windows::UI::Color hover = dark ? Windows::UI::Color{ 15, 255, 255, 255 } : Windows::UI::Color{ 9, 0, 0, 0 };
            Windows::UI::Color press = dark ? Windows::UI::Color{ 10, 255, 255, 255 } : Windows::UI::Color{ 6, 0, 0, 0 };
            titleBar.ButtonForegroundColor(text);
            titleBar.ButtonHoverForegroundColor(text);
            titleBar.ButtonPressedForegroundColor(dim);
            titleBar.ButtonInactiveForegroundColor(dim);
            titleBar.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
            titleBar.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());
            titleBar.ButtonHoverBackgroundColor(hover);
            titleBar.ButtonPressedBackgroundColor(press);
        };
        Root().ActualThemeChanged([paintCaption](auto&&, auto&&) { paintCaption(); });
        Root().Loaded([paintCaption](auto&&, auto&&) { paintCaption(); });

        // Sized in DIPs for the monitor it opens on, and centred there.
        m_hwnd = GetWindowFromWindowId(AppWindow().Id());
        double scale = GetDpiForWindow(m_hwnd) / 96.0;
        auto area = DisplayArea::GetFromWindowId(AppWindow().Id(), DisplayAreaFallback::Primary).WorkArea();
        int width = std::min(static_cast<int>(1280 * scale), area.Width);
        int height = std::min(static_cast<int>(820 * scale), area.Height);
        AppWindow().MoveAndResize({ area.X + (area.Width - width) / 2, area.Y + (area.Height - height) / 2, width, height });

        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
        {
            presenter.PreferredMinimumWidth(static_cast<int>(900 * scale));
            presenter.PreferredMinimumHeight(static_cast<int>(560 * scale));
        }

        RestoreWindow();

        // The app's own icon, for the taskbar button and Alt+Tab.
        m_icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                               64, 64, LR_DEFAULTCOLOR));
        AppWindow().SetIcon(GetIconIdFromIcon(m_icon));

        // Found by a second launch, which brings this window forward.
        SetPropW(m_hwnd, InstanceProperty, reinterpret_cast<HANDLE>(1));

        // Drives arriving and leaving: WM_DEVICECHANGE goes to top-level
        // windows, which WinUI does not pass on.
        SetWindowSubclass(m_hwnd, &MainWindow::SubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));
    }

    LRESULT CALLBACK MainWindow::SubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                                              DWORD_PTR data)
    {
        // A second launch with --open=<folder>, handing it to this window.
        if (message == WM_COPYDATA)
        {
            auto copy = reinterpret_cast<COPYDATASTRUCT const*>(lParam);
            // The MCP server changed the selection: read it again.
            if (copy && copy->dwData == Core::SelectionChangedMessage)
            {
                auto self = reinterpret_cast<MainWindow*>(data);
                self->DispatcherQueue().TryEnqueue([weak = self->get_weak()]
                {
                    if (auto strong = weak.get()) strong->ReloadSelection(true);
                });
                return TRUE;
            }
            if (copy && copy->dwData == OpenMessage && copy->lpData && copy->cbData >= sizeof(wchar_t))
            {
                std::wstring path(static_cast<wchar_t const*>(copy->lpData), copy->cbData / sizeof(wchar_t));
                while (!path.empty() && path.back() == L'\0') path.pop_back();
                auto self = reinterpret_cast<MainWindow*>(data);
                self->DispatcherQueue().TryEnqueue([weak = self->get_weak(), path]
                {
                    if (auto strong = weak.get()) strong->OpenFromOutside(path);
                });
                return TRUE;
            }
        }

        if (message == WM_DEVICECHANGE && (wParam == DBT_DEVICEARRIVAL || wParam == DBT_DEVICEREMOVECOMPLETE))
        {
            auto header = reinterpret_cast<DEV_BROADCAST_HDR const*>(lParam);
            if (header && header->dbch_devicetype == DBT_DEVTYP_VOLUME)
            {
                auto self = reinterpret_cast<MainWindow*>(data);
                self->DispatcherQueue().TryEnqueue([weak = self->get_weak()]
                {
                    if (auto strong = weak.get()) strong->RefreshDrives();
                });
            }
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    MainWindow::DriveEntry* MainWindow::FindDrive(std::wstring const& root)
    {
        for (auto& entry : m_drives)
            if (entry->Info.Root == root) return entry.get();
        return nullptr;
    }

    void MainWindow::RefreshDrives()
    {
        if (m_closed) return;

        auto drives = WinShell::Drives(m_settings.OtherDrives);
        std::wstring selected = m_current ? m_current->Info.Root : m_settings.LastDrive;

        // Keep the models of drives still here; a drive whose volume changed
        // under the same letter is a different drive.
        std::vector<std::unique_ptr<DriveEntry>> kept;
        for (auto const& drive : drives)
        {
            auto it = std::find_if(m_drives.begin(), m_drives.end(), [&](auto const& e)
            {
                return e && e->Info.Root == drive.Root && e->Info.Serial == drive.Serial;
            });
            if (it != m_drives.end())
            {
                (*it)->Info = drive;
                kept.push_back(std::move(*it));
                continue;
            }

            auto entry = std::make_unique<DriveEntry>();
            entry->Info = drive;
            entry->ViewRoot = drive.Root;
            if (auto saved = m_settings.Drives.find(drive.Root); saved != m_settings.Drives.end())
            {
                // Where the user was last time: the open folder, and those
                // opened in place. A folder that has gone since falls back
                // on its own when the table is built.
                if (!saved->second.ViewRoot.empty()) entry->ViewRoot = saved->second.ViewRoot;
                entry->Expanded.insert(saved->second.Expanded.begin(), saved->second.Expanded.end());
                entry->AutoExpanded = true;
            }

            // Removable drives are not watched: an open handle on one stops
            // Windows from ejecting it.
            bool watch = drive.Type == DRIVE_FIXED || drive.Type == DRIVE_REMOTE;
            entry->Model = std::make_unique<Core::DriveModel>(drive.Root, CacheFile(drive), watch);

            auto weak = get_weak();
            auto queue = DispatcherQueue();
            std::wstring root = drive.Root;
            entry->Model->Changed = [weak, queue, root](Core::DriveChange const& change)
            {
                queue.TryEnqueue([weak, root, change]
                {
                    if (auto self = weak.get()) self->OnDriveChanged(root, change);
                });
            };
            entry->Model->StatusChanged = [weak, queue, root]
            {
                queue.TryEnqueue([weak, root]
                {
                    if (auto self = weak.get()) self->OnDriveStatus(root);
                });
            };
            entry->Model->Start(false);
            kept.push_back(std::move(entry));
        }

        // Drives that went: their models stop (and save) as they go.
        bool currentGone = m_current && std::none_of(kept.begin(), kept.end(), [&](auto const& e) { return e.get() == m_current; });
        if (currentGone) m_current = nullptr;
        m_drives = std::move(kept);

        std::uint64_t free = 0, capacity = 0;
        for (auto const& entry : m_drives)
        {
            free += entry->Info.Free;
            capacity += entry->Info.Capacity;
        }
        PcSummary().Text(Strings::Format(L"PcFree", { Format::Bytes(free), Format::Bytes(capacity) }));

        auto items = Nav().MenuItems();
        items.Clear();
        for (auto& entry : m_drives)
        {
            NavigationViewItem item;
            item.Content(box_value(entry->Info.Name));
            item.Tag(box_value(entry->Info.Root));
            // Explorer's own coloured drive icon, as Settings' categories have
            // theirs; a plain glyph where there is none.
            if (auto picture = WinShell::Picture(entry->Info.Root, 48))
            {
                ImageIcon icon;
                icon.Source(picture);
                item.Icon(icon);
            }
            else
            {
                FontIcon icon;
                icon.Glyph(DriveGlyph(entry->Info.Type));
                item.Icon(icon);
            }
            entry->Item = item;
            items.Append(item);
        }

        // Below the drives, after a gap: the fixed lists of what is worth
        // deleting.
        AddSuggestionItems();

        // The Selected pane's groups are headed by their drives' names.
        m_savingSelection = false;
        UpdateSelectionPanel();

        if (SettingsPage().Visibility() == Visibility::Visible) return;

        DriveEntry* target = FindDrive(selected);
        if (!target && !m_drives.empty()) target = m_drives.front().get();
        if (target)
            Nav().SelectedItem(target->Item);
        else
            SelectDrive(nullptr);

        PumpScans();
    }

    void MainWindow::SelectDrive(DriveEntry* entry)
    {
        if (entry != m_current)
        {
            m_current = entry;
            m_files.clear();
            m_filesLoading.clear();
            m_flatFiles.clear();
            m_flatLoading.clear();
            m_folderRows.clear();
            FolderList().Items().Clear();
        }

        if (m_current)
        {
            m_settings.LastDrive = m_current->Info.Root;

            // A drive that is not fixed is scanned when first opened: there is
            // no telling what is on a USB stick now.
            if (!m_current->Scanned && m_current->Info.Type != DRIVE_FIXED)
            {
                m_current->Scanned = true;
                m_current->Model->Rescan();
            }
        }

        DrivePage().Visibility(m_current ? Visibility::Visible : Visibility::Collapsed);
        UpdateSummary();
        UpdateCrumbs();
        Rebuild();
        PumpScans();
    }

    void MainWindow::PumpScans()
    {
        // The fixed drives are scanned again at startup, one at a time - two
        // scans on one disk are slower than one after the other - and the
        // drive being looked at first.
        for (auto const& entry : m_drives)
            if (entry->Model->Status().Scanning || entry->Model->Status().Loading) return;

        auto wants = [](DriveEntry const& e) { return e.Info.Type == DRIVE_FIXED && !e.Scanned; };
        DriveEntry* next = (m_current && wants(*m_current)) ? m_current : nullptr;
        for (auto& entry : m_drives)
            if (!next && wants(*entry)) next = entry.get();

        if (next)
        {
            next->Scanned = true;
            next->Model->Rescan();
        }
    }

    void MainWindow::OnDriveChanged(std::wstring const& root, Core::DriveChange const& change)
    {
        if (!m_current || m_current->Info.Root != root) return;

        if (change.Everything)
        {
            m_files.clear();
            m_flatFiles.clear();
        }
        else
        {
            for (auto const& folder : change.Folders)
            {
                std::erase_if(m_files, [&](auto const& item) { return Core::SameName(item.first, folder); });

                // A one-list view of any folder this change is inside.
                std::erase_if(m_flatFiles, [&](auto const& item)
                {
                    auto const& under = item.first;
                    return folder.size() >= under.size() && Core::SameName(std::wstring_view(folder).substr(0, under.size()), under);
                });
            }
        }
        WinShell::UpdateSpace(m_current->Info);
        UpdateSummary();
        ScheduleRebuild();
    }

    void MainWindow::OnDriveStatus(std::wstring const& root)
    {
        // A scan whole and new, saved or just made: what is worth deleting
        // is drawn up again from it.
        if (auto entry = FindDrive(root))
        {
            auto status = entry->Model->Status();
            if (status.HasTree && !status.Scanning && !status.Loading && status.ScanTime != entry->WorthScan)
            {
                entry->WorthScan = status.ScanTime;
                RefreshWorth();
            }
        }

        if (m_current && m_current->Info.Root == root)
        {
            auto status = m_current->Model->Status();
            if (status.Scanning) m_statusTimer.Start();
            else m_statusTimer.Stop();
            UpdateSummary();
            ScheduleRebuild();
        }
        PumpScans();
    }

    void MainWindow::UpdateSummary()
    {
        if (!m_current) return;
        auto const& info = m_current->Info;
        auto status = m_current->Model->Status();

        if (m_heroDrive != info.Root)
        {
            m_heroDrive = info.Root;
            DriveTitle().Text(info.Name);
            DriveImage().Source(WinShell::Picture(info.Root, 256));
        }

        std::uint64_t used = info.Capacity > info.Free ? info.Capacity - info.Free : 0;
        UsedText().Text(Strings::Format(L"DriveUsed", { Format::Bytes(used), Format::Bytes(info.Capacity) }));
        UsedBar().Value(info.Capacity ? 1000.0 * static_cast<double>(used) / static_cast<double>(info.Capacity) : 0);
        FreeText().Text(Strings::Format(L"DriveFree", { Format::Bytes(info.Free) }));

        std::wstring title, text;
        if (status.Scanning)
        {
            // How far: against the last scan's total while that is still
            // shown, else the space in use - which holds a little the scan
            // cannot read, so it may end short of the bar's end.
            auto& goal = m_current->ScanGoal;
            if (goal == 0)
            {
                if (status.HasTree && !status.Live)
                    goal = m_current->Model->Read([](Core::DirTree const* tree) { return tree ? (*tree)[0].Total.OnDisk : std::uint64_t{}; });
                if (goal == 0) goal = used;
            }
            double done = goal ? std::min(0.99, static_cast<double>(status.OnDisk) / static_cast<double>(goal)) : 0.0;
            ScanBar().IsIndeterminate(goal == 0);
            ScanBar().Value(1000.0 * done);

            title = Strings::Get(L"Scanning");
            if (goal) title += L" \u00b7 " + Strings::Format(L"Percent", { Format::Count(static_cast<std::uint64_t>(done * 100)) });
            text = Strings::Format(L"ScanProgress", { Format::Count(status.Folders), Format::Count(status.Files),
                                                      Format::Bytes(status.OnDisk) });
            if (status.HasTree && !status.Live)
                text += L"\n" + Strings::Format(L"StatusShowingSaved", { Format::When(status.ScanTime) });
        }
        else if (status.Loading)
        {
            title = Strings::Get(L"StatusLoading");
        }
        else if (status.HasTree)
        {
            title = Strings::Format(status.Saved ? L"LastScanned" : L"StatusScanned", { Format::When(status.ScanTime) });
            text = status.Saved ? Strings::Get(L"SavedHint") : status.Watching ? Strings::Get(L"StatusWatching") : L"";

            // What the scan could not see: the drive's own bookkeeping,
            // and folders that belong to Windows or other users.
            auto scanned = m_current->Model->Read([](Core::DirTree const* tree) { return (*tree)[0].Total.OnDisk; });
            if (used > scanned && used - scanned > info.Capacity / 100)
                text += (text.empty() ? L"" : L"\n") + Strings::Format(L"Unreadable", { Format::Bytes(used - scanned) });
        }
        else
        {
            title = Strings::Get(L"StatusNotScanned");
        }
        if (!status.Scanning) m_current->ScanGoal = 0;
        StatusTitle().Text(title);
        StatusText().Text(text);
        StatusText().Visibility(text.empty() ? Visibility::Collapsed : Visibility::Visible);
        ScanBar().Visibility(status.Scanning ? Visibility::Visible : Visibility::Collapsed);
        ScanButton().Content(box_value(Strings::Get(status.Scanning ? L"Stop" : status.HasTree ? L"ScanAgain" : L"Scan")));

        // The first scan of a drive fills the table only when it is done;
        // until then the table says how far it has got.
        if (status.Scanning && !status.HasTree)
            UpdateEmptyState(false);
    }

    void MainWindow::ShowPage(Page page)
    {
        SettingsPage().Visibility(page == Page::Settings ? Visibility::Visible : Visibility::Collapsed);
        DrivePage().Visibility(page == Page::Drive && (m_current || m_list) ? Visibility::Visible : Visibility::Collapsed);
    }

    void MainWindow::SaveSettings()
    {
        m_settings.Save();
    }

    void MainWindow::OpenFromOutside(std::wstring path)
    {
        // "--open=C:\" (Explorer's menu on a drive, installer\FileSize.iss)
        // arrives as C:" - the \" read as a quote. No path holds a quote.
        while (!path.empty() && path.back() == L'"') path.pop_back();
        while (path.size() > 3 && path.back() == L'\\') path.pop_back();
        if (path.size() < 2 || path[1] != L':') return;
        if (path.size() == 2) path += L'\\';

        std::wstring root = path.substr(0, 2) + L"\\";
        root[0] = static_cast<wchar_t>(towupper(root[0]));
        auto entry = FindDrive(root);
        if (!entry) return;

        // The drive's page, at that folder; a folder the scan has not seen
        // falls back to the drive when the table is built.
        entry->ViewRoot = path;
        entry->AutoExpanded = true;
        CloseList();
        ShowPage(Page::Drive);
        // Picked in the pane, which a list's page may have had instead.
        Nav().SelectedItem(entry->Item);
        if (entry == m_current) Rebuild();

        if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>())
            if (presenter.State() == OverlappedPresenterState::Minimized) presenter.Restore();
        Activate();
    }

    void MainWindow::RestoreWindow()
    {
        auto const& saved = m_settings.Window;
        if (!saved.Known) return;

        // Only somewhere still on a screen: a monitor unplugged since would
        // leave the window out of reach.
        Windows::Graphics::RectInt32 rect{ saved.X, saved.Y, saved.Width, saved.Height };
        auto area = DisplayArea::GetFromRect(rect, DisplayAreaFallback::None);
        if (!area) return;

        // Twice: moving onto a monitor with another scale makes Windows
        // rescale the window, and only the second time does the size stay.
        AppWindow().MoveAndResize(rect);
        AppWindow().MoveAndResize(rect);
        if (saved.Maximized)
            if (auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>()) presenter.Maximize();
    }

    void MainWindow::RememberWindow()
    {
        auto presenter = AppWindow().Presenter().try_as<OverlappedPresenter>();
        auto state = presenter ? presenter.State() : OverlappedPresenterState::Restored;
        if (state == OverlappedPresenterState::Minimized) return;

        auto& saved = m_settings.Window;
        saved.Maximized = state == OverlappedPresenterState::Maximized;

        // A maximized window's own size is the screen's; the size to come
        // back to is the one it had before, already saved.
        if (!saved.Maximized || !saved.Known)
        {
            auto position = AppWindow().Position();
            auto size = AppWindow().Size();
            saved.X = position.X;
            saved.Y = position.Y;
            saved.Width = size.Width;
            saved.Height = size.Height;
        }
        saved.Known = true;
    }

    void MainWindow::Shutdown()
    {
        if (m_closed) return;
        m_closed = true;
        *m_suggestCancel = true;

        m_rebuildTimer.Stop();
        m_statusTimer.Stop();
        m_spaceTimer.Stop();
        m_settings.PaneWidth = static_cast<int>(Nav().OpenPaneLength());

        // Where everything was, for next time.
        RememberWindow();
        for (auto const& entry : m_drives)
        {
            Core::DriveState state;
            state.ViewRoot = entry->ViewRoot;
            state.Expanded.assign(entry->Expanded.begin(), entry->Expanded.end());
            if (state.Expanded.size() > Core::AppSettings::ExpandedLimit) state.Expanded.resize(Core::AppSettings::ExpandedLimit);
            m_settings.Drives[entry->Info.Root] = std::move(state);
        }
        SaveSettings();

        RemoveWindowSubclass(m_hwnd, &MainWindow::SubclassProc, 1);
        RemovePropW(m_hwnd, InstanceProperty);

        // Stopping a model waits for its thread and saves what changed.
        m_current = nullptr;
        m_drives.clear();

        if (m_icon) DestroyIcon(m_icon);
        m_icon = nullptr;
    }
}
