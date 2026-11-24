//
// Created by DiaLight on 6/27/2025.
//

#ifndef BTN_AUTOSAVE_H
#define BTN_AUTOSAVE_H


#include <dk2/CWorld.h>
#include <dk2/button/CButton.h>
#include <dk2/utils/Area4s.h>
#include <Windows.h>

typedef struct DIDEVICEOBJECTDATA DIDEVICEOBJECTDATA;

namespace patch::autosave {

    extern bool enabled;

    void Autosave_tick();
    void updateLastAutoSaveTime();
    bool isFrontEndSave(const char *savePath);
    dk2::ButtonCfg Save_AutosaveSwitch_btn(dk2::Area4s a1, dk2::Area4s a2);
    dk2::ButtonCfg Save_KeepLastAutosavesSwitch_btn(dk2::Area4s a1, dk2::Area4s a2);

    // F7 = quicksave to QuickSave.SAV, F8 = quickload it. The key press only raises a
    // request; Autosave_tick carries it out in the game loop, under the same checks as autosave
    void quick_onKeyboard(DIDEVICEOBJECTDATA *data);
    void quick_window_proc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);

}

#endif //BTN_AUTOSAVE_H
