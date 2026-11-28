//
// Created by Alex on 28.11.2026.
//

#ifndef FLAME_MINIMAP_BUTTONS_H
#define FLAME_MINIMAP_BUTTONS_H

namespace dk2 {
    struct CButton;
    struct ButtonCfg;
    struct CDefaultPlayerInterface;
}

namespace patch::minimap_buttons {

    // the mini map panel's art (frame and corner icons) is drawn with the height's scale on wider than 4:3 screens,
    // its buttons' boxes with the width's. puts the four corner buttons' boxes on their drawn tiles and makes the
    // whole tile clickable. called once per frame with the panel's first button and the four corner button configs
    void update(dk2::CButton *firstButton, const dk2::ButtonCfg *cornerCfgs, dk2::CDefaultPlayerInterface *plif);

}

#endif //FLAME_MINIMAP_BUTTONS_H
