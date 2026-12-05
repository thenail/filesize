#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "CommandLine.h"

namespace
{
    /// The window of a File Size already running in this session, which
    /// marks itself with this property (MainWindow.xaml.cpp).
    HWND FindRunningWindow()
    {
        HWND found = nullptr;
        EnumWindows([](HWND window, LPARAM result) -> BOOL
        {
            if (!GetPropW(window, winrt::FileSize::implementation::MainWindow::InstanceProperty)) return TRUE;
            *reinterpret_cast<HWND*>(result) = window;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&found));
        return found;
    }
}

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    // One File Size per session: two would scan the same drives twice and
    // write the same saved scans. A second launch - Start clicked again -
    // brings the first one forward instead. The handle stays open for the
    // life of the process.
    CreateMutexW(nullptr, FALSE, L"Local\\FileSize.App");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        // The first may still be starting; give its window a moment.
        for (int i = 0; i < 50; ++i)
        {
            if (HWND window = FindRunningWindow())
            {
                if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
                SetForegroundWindow(window);

                // --open=<folder> (the MCP server's open_in_file_size): the
                // window that is already open shows it.
                if (auto folder = FileSize::CommandLine::Value(L"--open"))
                {
                    COPYDATASTRUCT data{};
                    data.dwData = winrt::FileSize::implementation::MainWindow::OpenMessage;
                    data.cbData = static_cast<DWORD>((folder->size() + 1) * sizeof(wchar_t));
                    data.lpData = folder->data();
                    DWORD_PTR result = 0;
                    SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 5000,
                                        &result);
                }
                break;
            }
            Sleep(100);
        }
        return 0;
    }

    // What XAML would generate as the entry point, written out: it is
    // renamed away under DISABLE_XAML_GENERATED_MAIN so the check above can
    // come first.
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    winrt::Microsoft::UI::Xaml::Application::Start([](auto&&)
    {
        winrt::make<winrt::FileSize::implementation::App>();
    });
    return 0;
}
