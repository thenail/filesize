#include "pch.h"
#include "Controls/SizeGrip.h"
#if __has_include("SizeGrip.g.cpp")
#include "SizeGrip.g.cpp"
#endif

using namespace winrt;
using namespace Microsoft::UI::Input;

namespace winrt::FileSize::implementation
{
    SizeGrip::SizeGrip()
    {
        ProtectedCursor(InputSystemCursor::Create(InputSystemCursorShape::SizeWestEast));
    }
}
