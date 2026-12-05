#pragma once

#include "App.xaml.g.h"

namespace winrt::FileSize::implementation
{
    struct App : AppT<App>
    {
        App();

        void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);

    private:
        FileSize::MainWindow m_window{ nullptr };
    };
}
