//
// Created by Alex on 29.11.2026.
//
// DKII's sound thread can crash while the game starts (seen 3 times, access violation at 0061755E).
// A sound channel (MyUnk674208) keeps a pointer to its sound driver object (+0x18) and a "ready" bit (+0x24 & 1).
// When DKII rebuilds the driver (initSoundBuf_ -> sub_618040) it leaves "ready" on, and while it swaps from the
// first driver to the fallback the pointer is briefly null (or stays null if both fail). The sound thread then
// calls a method on the null pointer in sub_617510. Fix: treat a channel without a driver as not ready, which is
// what DKII already does when the ready bit is off. Details: DK2 Project Files\Research\Sound-Startup-Crash.md
//

#include <dk2/sound/MyUnk674208.h>
#include <dk2/MyObj6181A0.h>
#include <tools/flame_config.h>
#include <cstdint>
#include <cstring>


flame_config::define_flame_option<bool> o_fixSoundStartupCrash(
    "flame:fix-sound-startup-crash", flame_config::OG_Config,
    "Stop a rare crash in DKII's sound thread while the game starts.\n"
    "A sound channel whose sound driver is missing is skipped, as DKII does for a channel that is not ready",
    true
);

// same as the original 006173D0, plus the driver check
uint32_t dk2::MyUnk674208::sub_6173D0(uint32_t a1, int *a2) {
    if (!(this->dword_24 & 1)) return 0;
    if (*o_fixSoundStartupCrash && this->pObj674378Base == nullptr) return 0;
    uint32_t value = (uint32_t) a2;  // sub_618F10 may update it; DKII then passes its bits on as a float
    uint32_t result = this->pobj_MyObj6181A0->sub_618F10(a1, a2, &value, this->pobj20);
    if (result) {
        float valueF;
        memcpy(&valueF, &value, sizeof(valueF));
        int status;
        this->sub_617510(&status, result, (int) a2, valueF);
    }
    return result;
}
