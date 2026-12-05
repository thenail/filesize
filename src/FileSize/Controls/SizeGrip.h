#pragma once

#include "SizeGrip.g.h"

namespace winrt::FileSize::implementation
{
    struct SizeGrip : SizeGripT<SizeGrip>
    {
        SizeGrip();
    };
}

namespace winrt::FileSize::factory_implementation
{
    struct SizeGrip : SizeGripT<SizeGrip, implementation::SizeGrip>
    {
    };
}
