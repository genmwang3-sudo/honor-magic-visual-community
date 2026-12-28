#pragma once
#include <windows.h>

namespace magic::system
{
// Raw input includes both edges for each key. Keep only modifier bits and
// whether a normal key participated; ordinary shortcut keys are never stored.
struct InputSwitchGesture
{
    unsigned held = 0;
    bool consumed = false, spaceHeld = false;

    bool Observe(RAWKEYBOARD const &input)
    {
        auto key = input.VKey;
        bool up = (input.Flags & RI_KEY_BREAK) != 0;
        bool right = (input.Flags & RI_KEY_E0) != 0;
        unsigned bit = 0;
        switch (key)
        {
        case VK_SHIFT: bit = input.MakeCode == 0x36 ? 2 : 1; break;
        case VK_CONTROL: bit = right ? 8 : 4; break;
        case VK_MENU: bit = right ? 32 : 16; break;
        case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU: bit = 1u << (key - VK_LSHIFT); break;
        case VK_LWIN: bit = 64; break;
        case VK_RWIN: bit = 128; break;
        }
        if (bit)
        {
            if (!up) { held |= bit; return false; }
            if (!(held & bit)) return false;
            held &= ~bit;
            if (held) return false;
            bool switchCandidate = !consumed && bit < 64;
            consumed = false;
            return switchCandidate;
        }
        if (!up && held) consumed = true;
        if (key == VK_SPACE)
        {
            bool firstPress = !up && !spaceHeld;
            spaceHeld = !up;
            return firstPress && (held & (4 | 8 | 64 | 128)) != 0;
        }
        return up && (key == VK_CAPITAL || key == VK_KANA || key == VK_CONVERT ||
                      key == VK_NONCONVERT || key == VK_IME_ON || key == VK_IME_OFF);
    }
};
}
