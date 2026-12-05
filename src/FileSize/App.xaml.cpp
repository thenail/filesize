#include "pch.h"
#include "App.xaml.h"
#include "CommandLine.h"
#include "MainWindow.xaml.h"
#include "Strings.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::FileSize::implementation
{
    App::App()
    {
        // --theme=light|dark: look at a theme without switching the desktop.
        // Must be set before any resources load.
        if (auto theme = ::FileSize::CommandLine::Value(L"--theme"))
        {
            if (_wcsicmp(theme->c_str(), L"dark") == 0) RequestedTheme(ApplicationTheme::Dark);
            if (_wcsicmp(theme->c_str(), L"light") == 0) RequestedTheme(ApplicationTheme::Light);
        }

#if defined _DEBUG && !defined DISABLE_XAML_GENERATED_BREAK_ON_UNHANDLED_EXCEPTION
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            if (IsDebuggerPresent())
            {
                auto errorMessage = e.Message();
                __debugbreak();
            }
        });
#endif
    }

    void App::OnLaunched([[maybe_unused]] LaunchActivatedEventArgs const& e)
    {
        // Before the window is built: it resolves its strings as it loads.
        ::FileSize::Strings::UseDisplayLanguage();

        m_window = FileSize::MainWindow();
        m_window.Activate();
    }
}
