#pragma once
// Developer-only appearance gallery check. The original suite was never
// committed to this repository; these entry points stay as verified no-ops so
// the composition renderer keeps building without inventing coverage.
namespace Nov10CloseFixture
{
    template <typename... A>
    inline int Target(A &&...)
    {
        return 0;
    }

    template <typename... A>
    inline int Check(A &&...)
    {
        return 0;
    }
}
