//
// Created by Alex on 28.11.2026.
//

#include "minimap_buttons.h"
#include <dk2/button/CButton.h>
#include <dk2/gui/ButtonCfg.h>
#include <dk2/gui/CWindow.h>
#include <dk2/CDefaultPlayerInterface.h>
#include <dk2/utils/AABB.h>
#include <tools/flame_config.h>
#include <cstdint>


flame_config::define_flame_option<bool> o_fixMinimapButtons(
    "flame:fix-minimap-buttons", flame_config::OG_Config,
    "Make the mini map's four corner buttons (Query, Sell, Zoom, Options) clickable where they are drawn.\n"
    "On screens wider than 4:3 DKII draws the mini map panel narrower than its click areas, so Sell and Zoom\n"
    "only reacted to clicks right of their icons. Also makes each button's whole tile clickable",
    true
);

namespace {

    constexpr uint16_t c_fromRightEdge = 2;  // ButtonCfg::posFlags: x is measured from the window's right edge
    constexpr int c_cornerCount = 4;

    // as the game sets a button up from its config (CButton::configure)
    void setOriginal(dk2::CButton &btn, const dk2::ButtonCfg &cfg) {
        btn.pos.x = cfg.x;
        btn.pos.w = cfg.w;
        btn.f61_posFlags = cfg.posFlags;
        btn.x_offs = cfg.x_offs;
        btn.y_offs = cfg.y_offs;
        btn.width = cfg.x_offs + cfg.width;
        btn.height = cfg.y_offs + cfg.height;
    }

}

void patch::minimap_buttons::update(dk2::CButton *firstButton, const dk2::ButtonCfg *cornerCfgs,
                                    dk2::CDefaultPlayerInterface *plif) {
    if (!firstButton || !firstButton->f51_pWindow) return;
    dk2::CButton *btn = firstButton;
    if (!*o_fixMinimapButtons) {
        for (int i = 0; i < c_cornerCount && btn; ++i, btn = btn->f78_next) setOriginal(*btn, cornerCfgs[i]);
        return;
    }
    // the GUI is laid out in 2560x1920 units. boxes are stretched to the screen by width / 2560, the panel art
    // by height / 1920 (both from the screen's left edge). k takes a box's x to where its tile is drawn
    int64_t width = plif->cgui_manager.width;
    int64_t height = plif->cgui_manager.height;
    if (width <= 0 || height <= 0) return;
    int64_t num = height * 2560;
    int64_t den = width * 1920;
    if (num > den) num = den;  // not seen on screens narrower than 4:3: leave the positions alone there
    dk2::AABB win;
    btn->f51_pWindow->getScreenPos(&win);
    for (int i = 0; i < c_cornerCount && btn; ++i, btn = btn->f78_next) {
        const dk2::ButtonCfg &cfg = cornerCfgs[i];
        // the box as the game places it (CButton::getScreenAABB), in GUI units
        int minX = (cfg.posFlags & c_fromRightEdge) ? win.maxX - cfg.x - cfg.w : win.minX + cfg.x;
        int maxX = minX + cfg.w;
        int drawnMinX = (int) (minX * num / den);
        int drawnMaxX = (int) (maxX * num / den);
        btn->pos.x = drawnMinX - win.minX;
        btn->pos.w = drawnMaxX - drawnMinX;
        btn->f61_posFlags = cfg.posFlags & ~c_fromRightEdge;
        // the click area, relative to the box: the whole tile
        btn->x_offs = 0;
        btn->y_offs = 0;
        btn->width = btn->pos.w;
        btn->height = btn->pos.h;
    }
}
