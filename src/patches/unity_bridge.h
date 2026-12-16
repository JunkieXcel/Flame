//
// Created by Alex on 29.10.2026.
//

#ifndef FLAME_UNITY_BRIDGE_H
#define FLAME_UNITY_BRIDGE_H

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace patch::unity_bridge {

    // named shared memory read by the Unity project (D:\Dev\DK2-Unity, FlameBridge.cs).
    // the layout is pinned on both sides: change it together with FlameBridge.cs and bump c_version
    constexpr const char *c_mappingName = "Local\\FlameUnityBridge";
    constexpr uint32_t c_mappingSize = 16 * 1024 * 1024;  // v54: 8 -> 16 MB, the second half for text view pixels
    constexpr char c_magic[4] = {'F', 'L', 'U', 'B'};
    // v23-25 (2026-11-15, one feature; v23/v24 were test builds): objects' last position/facing, width/height scale
    // and draw offset. v26 (2026-11-16): each room's door tile (Prison, Combat Pit), Room 12 -> 16 bytes.
    // v27 (2026-11-20): objects' two tilt angles (in the old pad3 / pad4 slots, same size)
    // v28 (2026-11-21): each object's art slot (in the old Object pad2 byte, same size)
    // v29-30 (2026-11-21, one feature; v29 was a test build without the offset): creatures' two tilt angles and
    // draw offset, Creature 76 -> 88 bytes
    // v31 (2026-11-23): the Keeper hand pointer (picture set, frame, slot, mouse position), Header 288 -> 328 bytes
    // v34 (2026-11-28): each object's and creature's picture counter (CRenderInfo +0x34), in the old Object pad and
    // Creature pad2 slots, same sizes
    // v35 (2026-11-28): the traps (Trap table)
    // v36 (2026-11-28): the doors (Door table after the traps), Header 348 -> 356 bytes
    // v37 (2026-11-28): the texture DK2 swaps in on each trap and door (blueprint blue/red), Trap pad slot (same
    // size), Door 84 -> 88 bytes
    // v38 (2026-11-29): the world tooltip DK2 shows when the hand rests on a thing (text, place, box), Header
    // 356 -> 392 bytes, text at c_tooltipTextOffset
    // v39 (2026-11-29): the height of the font DK2 draws the tooltip with, Header 392 -> 396 bytes
    // v40 (2026-11-29): the icons DK2 draws above creatures, traps and doors (health ring, level, mood, job ...),
    // MoodIcon table at c_moodIconsOffset, Header 396 -> 408 bytes
    // v41 (2026-11-29): the small icons DK2 draws beside the hand (things in the hand, action icon, No_Go), HandIcon
    // table at c_handIconsOffset, Header 408 -> 416 bytes
    // v42 (2026-11-30): each hand icon's picture name (e.g. gui\creatures\evil\warlock), name table at
    // c_handIconNamesOffset, same sizes otherwise
    // v43 (2026-11-30): the cost / income number beside the hand: digit records (HK_Digit) with DK2's colour and
    // draw mode, HandIcon 28 -> 32 bytes
    // v44 (2026-12-02): DK2's live effects and effect pieces (room edge flames first, Research\Room-Edge-Flames.md),
    // Effect table at c_effectsOffset + picture name table at c_effectPicturesOffset, Header 416 -> 432 bytes
    // v45 (2026-12-05): the hand selection box (tile under a held thing, tag / room drag area), Header 432 -> 464
    // bytes (Research\Hand-Selection-Boxes.md)
    // v46 (2026-12-05): the hover box (the 1x1 box DK2 shows under the hand over walls), Header 464 -> 480 bytes
    // v47 (2026-12-06): each effect's angle (Effect::pad -> Effect::angle), for flat pictures such as footprints;
    // same sizes (Research\Footprints.md)
    // v48 (2026-12-06): each effect's sprite offset (Effect::endOffset, ri _endx / _endy) for the digits of Mana /
    // Gold Cost numbers; Effect 56 -> 60 bytes (Research\Mana-Numbers.md)
    // v49 (2026-12-09): the picture names of traps' and doors' own icons (MoodIcon::pad -> MoodIcon::nameIndex) in a
    // name table at c_moodIconNamesOffset; same sizes
    // v50 (2026-12-09): the hover tint (DK2's red layer over the thing under the hand) on objects, creatures, traps
    // and doors (Object::mapWhoType 4 -> 2 bytes + hoverTint, the others use a pad byte); same sizes
    // (Research\Hover-Tint.md)
    // v51 (2026-12-14): the dig tag (rock / gold / gems marked for digging by the local player) as bit
    // WP_DigTagged of Tile::wallPanels; same sizes (Research\Dig-Tag.md)
    // v52 (2026-12-14): the in-game panel's pictures (control panel, top bar, mini map slot, Research\Panel.md):
    // PanelPicture table at c_panelOffset + picture name table at c_panelNamesOffset, Header 480 -> 500 bytes
    // v53 (2026-12-14): room for 4096 panel pictures (a message box is ~1300 small text_box tiles), table moved
    // v54 (2026-12-14): the panel's text (help line, button labels, message text): TextView table at
    // c_textViewsOffset + their pixels at c_textPixelsOffset; mapping 8 -> 16 MB, Header 500 -> 512 bytes
    // v55 (2026-12-14): the mini map's picture (Header::miniMap*), pixels in the text pixel area after the text views;
    // Header 512 -> 532 bytes
    // v56 (2026-12-15): the panel's shapes (CEngine2DMeshSurface_create: the mini map's level picture, its camera
    // outline, button rectangles): PanelShape table at c_panelShapesOffset, Header 532 -> 544 bytes; gui\map\map
    // is now sent as an ordinary picture (it is the mini map's frame), PK_MiniMap only on shapes
    // v57 (2026-12-15): Object::pad -> Object::modelList (which model list artSlot counts in, + DK2's show bit), for
    // the campaign map table's lands, multiplayer maps and arrows (Research\Front-End-3D.md); size unchanged
    // v58 (2026-12-15): the drag fill (tiles DK2 lights like the dig tag while they are inside the drag / hand
    // selection rectangle) as bit WP_DragTagged of Tile::wallPanels; same sizes (Research\Dig-Tag.md)
    // v59 (2026-12-16): each effect's animation phase (Effect::currentFrame / lastFrame, ri +0x94 / +0x90) for pieces
    // drawn as animated models (the main menu's sun beams, Research\Front-End-3D.md); Effect 60 -> 64 bytes
    constexpr uint32_t c_version = 59;

    // fixed places in the block after the header
    constexpr uint32_t c_handIconsOffset = 1024;  // v41: HandIcon[handIconsCount], in the gap before the tooltip text
    constexpr uint32_t c_maxHandIcons = 32;  // more in one frame are counted in Header::handIconsDropped
    constexpr uint32_t c_tooltipTextOffset = 2048;  // v38: wchar_t[c_maxTooltipText], Header::tooltipLength used
    constexpr uint32_t c_maxTooltipText = 512;  // the size of g_wchar_buf, where DK2 builds the text
    constexpr uint32_t c_terrainFlagsOffset = 4096;  // uint32_t[256]: MyTerrainDataObj::_flags of each terrain type
    constexpr uint32_t c_terrainLightsOffset = 5120;  // TerrainLight[256]: the light each terrain type gives a tile
    constexpr uint32_t c_tilesOffset = 8192;  // Tile[mapHeight][mapWidth], row by row (y outer, x inner)
    constexpr int c_maxMapSide = 512;
    // v22: Creature[creaturesCount], in the free gap between the largest tile table (ends ~2.01 MB) and the lights
    // v44: Effect[effectsCount], in the gap between the tiles (end 2 MB + 8 KB) and the creatures
    constexpr uint32_t c_effectsOffset = 2 * 1024 * 1024 + 64 * 1024;
    constexpr uint32_t c_maxEffects = 4096;  // the size of sceneEffects, so every effect and piece fits
    // v44: char[c_maxEffectPictures][c_effectPictureNameSize]: the picture names Effect::pictureIndex points into
    constexpr uint32_t c_effectPicturesOffset = 2 * 1024 * 1024 + 256 * 1024 + 64 * 1024;
    constexpr uint32_t c_maxEffectPictures = 255;  // different pictures in one frame (255 = none); more get 255 too
    constexpr uint32_t c_effectPictureNameSize = 64;
    // v52: PanelPicture[panelCount], in the gap between the effect picture names (end 2 MB + 336 KB) and the creatures
    constexpr uint32_t c_panelOffset = 2 * 1024 * 1024 + 336 * 1024;
    // 203 seen in one frame without a message box, 1305 with one (2026-12-14); more are counted in Header::panelDropped
    constexpr uint32_t c_maxPanelPictures = 4096;
    // v52: char[c_maxPanelNames][c_panelNameSize]: the picture names PanelPicture::nameIndex points into. Each name
    // once per frame; ASCII, zero-terminated
    constexpr uint32_t c_panelNamesOffset = 2 * 1024 * 1024 + 464 * 1024;
    constexpr uint32_t c_maxPanelNames = 256;  // different pictures in one frame; more get nameIndex 0xFFFF
    constexpr uint32_t c_panelNameSize = 64;
    // v54: TextView[textViewsCount], after the panel names (they end at 2 MB + 480 KB)
    constexpr uint32_t c_textViewsOffset = 2 * 1024 * 1024 + 480 * 1024;
    constexpr uint32_t c_maxTextViews = 64;  // text views drawn in one frame (~5 seen); more in Header::textViewsDropped
    // v56: PanelShape[panelShapesCount], after the text views (they end before 2 MB + 485 KB)
    constexpr uint32_t c_panelShapesOffset = 2 * 1024 * 1024 + 488 * 1024;
    constexpr uint32_t c_maxPanelShapes = 64;  // shapes drawn in one frame (2-3 expected); more in panelShapesDropped
    constexpr uint32_t c_maxShapeCorners = 8;  // the most any of the 3 callers makes (sub_41C660 / sub_41B180 / 41EF70)
    constexpr uint32_t c_maxShapeTriangles = 8;
    // v54: the text views' pixels, each TextView::pixelOffset bytes from the block start, rows top to bottom, no gaps
    constexpr uint32_t c_textPixelsOffset = 8 * 1024 * 1024;
    constexpr uint32_t c_textPixelsSize = 8 * 1024 * 1024;
    constexpr uint32_t c_creaturesOffset = 2 * 1024 * 1024 + 512 * 1024;
    constexpr uint32_t c_maxCreatures = 4096;  // the size of the game's thing table, so every creature fits
    constexpr uint32_t c_lightsOffset = 3 * 1024 * 1024;  // Light[lightsCount]
    constexpr uint32_t c_maxLights = 1024;
    constexpr uint32_t c_maxListWalk = 65536;  // a longer light list is taken as broken
    // v35: Trap[trapsCount], in the gap between the lights (end at 3 MB + 48 KB) and the objects
    constexpr uint32_t c_trapsOffset = 3 * 1024 * 1024 + 64 * 1024;
    constexpr uint32_t c_maxTraps = 4096;  // the size of the game's thing table, so every trap fits
    // v36: Door[doorsCount], in the rest of that gap (the traps end at 3 MB + 336 KB)
    constexpr uint32_t c_doorsOffset = 3 * 1024 * 1024 + 336 * 1024;
    constexpr uint32_t c_maxDoors = 2048;  // half the thing table: a level with more doors gets DS_TooMany
    constexpr uint32_t c_objectsOffset = 3 * 1024 * 1024 + 512 * 1024;  // Object[objectsCount]
    constexpr uint32_t c_maxObjects = 4096;  // the size of the game's thing table, so every object fits
    // v20: Room[roomsCount]; v24: moved from +768 KB, the bigger objects (84 bytes x 4096) end at +848 KB
    constexpr uint32_t c_roomsOffset = 3 * 1024 * 1024 + 848 * 1024;
    constexpr uint32_t c_maxRooms = 4096;  // the size of the game's thing table, so every room fits
    // v40: MoodIcon[moodIconsCount], after the rooms (they end at 3 MB + 912 KB)
    constexpr uint32_t c_moodIconsOffset = 3 * 1024 * 1024 + 912 * 1024;
    constexpr uint32_t c_maxMoodIcons = 1024;  // more in one frame are counted in Header::moodIconsDropped
    // v42: char[c_maxHandIcons][c_handIconNameSize], the picture name of each HandIcon (same order), after the mood
    // icons (they end at 3 MB + 972 KB). ASCII, zero-terminated, empty if not found; longer names are cut
    constexpr uint32_t c_handIconNamesOffset = 3 * 1024 * 1024 + 976 * 1024;
    constexpr uint32_t c_handIconNameSize = 64;
    // v49: char[c_maxMoodIconNames][c_moodIconNameSize], the picture names MoodIcon::nameIndex points into (traps' and
    // doors' own icons), after the hand icon names (they end at 3 MB + 978 KB). Only the entries used this frame are
    // written; ASCII, zero-terminated
    constexpr uint32_t c_moodIconNamesOffset = 3 * 1024 * 1024 + 980 * 1024;
    constexpr uint32_t c_maxMoodIconNames = 64;  // different pictures in one frame; more get nameIndex 255
    constexpr uint32_t c_moodIconNameSize = 64;
    constexpr uint32_t c_bendOffset = 4 * 1024 * 1024;  // TileBend[mapHeight][mapWidth], row by row like the tiles
    constexpr uint32_t c_maxBendTiles = 32768;  // a bigger map gets no TileBend table (BS_MapTooBig)

    enum Flags : uint32_t {
        F_CameraValid = 1 << 0,
        F_InLevel = 1 << 1,  // a level is played
        F_MainMenu3d = 1 << 2,  // the 3D main menu scene
    };

    // why the tiles of this frame were or were not exported
    enum TilesState : uint32_t {
        TS_Exported = 0,  // the tiles in the block are the current map
        TS_NotInLevel = 1,  // no level: the block holds no map (mapWidth = mapHeight = 0)
        // the states below skip the frame: the block keeps the last consistent map
        TS_NoWorld = 2,  // g_pCWorld is null
        TS_MapNotOpened = 3,  // CMap::opened is 0
        TS_WorldMismatch = 4,  // CMap::world doesn't point back to g_pCWorld
        TS_BadSize = 5,  // map width or height out of range
        TS_NoTiles = 6,  // CMap::mapElements is null
    };

    // why the lights of this frame were or were not exported
    enum LightsState : uint32_t {
        LS_Exported = 0,  // lightsCount lights of the list (all of them unless lightsInList > c_maxLights)
        LS_NotInLevel = 1,  // no level: lightsCount = 0
        LS_TooLong = 2,  // the list didn't end within c_maxListWalk steps (broken or looped): lightsCount = 0
    };

    // why the objects of this frame were or were not exported
    enum ObjectsState : uint32_t {
        OS_Exported = 0,  // objectsCount objects: every CObject in the game's thing table
        OS_NotInLevel = 1,  // no level: objectsCount = 0
    };

    // v20: why the rooms of this frame were or were not exported
    enum RoomsState : uint32_t {
        RS_Exported = 0,  // roomsCount rooms: every CRoom in the game's thing table except type 0 (unused records)
        RS_NotInLevel = 1,  // no level: roomsCount = 0
    };

    // v22: why the creatures of this frame were or were not exported
    enum CreaturesState : uint32_t {
        CS_Exported = 0,  // creaturesCount records: every CCreature and CDeadBody in the game's thing table
        CS_NotInLevel = 1,  // no level: creaturesCount = 0
    };

    // v35: why the traps of this frame were or were not exported
    enum TrapsState : uint32_t {
        TPS_Exported = 0,  // trapsCount records: every CTrap in the game's thing table
        TPS_NotInLevel = 1,  // no level: trapsCount = 0
    };

    // v36: why the doors of this frame were or were not exported
    enum DoorsState : uint32_t {
        DS_Exported = 0,  // doorsCount records: every CDoor in the game's thing table
        DS_NotInLevel = 1,  // no level: doorsCount = 0
        DS_TooMany = 2,  // more than c_maxDoors CDoors: only the first c_maxDoors (by tag) were exported
    };

    // which of the game's three cursor slots the hand picture came from (Header::pointerSlot)
    enum PointerSlot : uint32_t {
        PS_None = 0,  // not in a level (handValid == 0)
        PS_Hover = 1,  // ingameCursor: what the empty hand does over things (point, pickaxe, slap ...)
        PS_Spell = 2,  // f12F6: a spell is selected
        PS_Hold = 3,  // f12DA: the default hand, or what it holds (creatures, gold)
    };

    // v44: why the Effect table of this frame is what it is
    enum EffectsState : uint32_t {
        ES_Exported = 0,  // every CEffect and CEffectElement in sceneEffects, in slot order
        ES_NotInLevel = 1,  // no level: effectsCount = 0
    };

    // v44: Effect::kind
    enum EffectKind : uint8_t {
        EK_Effect = 0,  // a CEffect (vtable 0x66CBB4): Effect::id = its Effects.kwd id (+0x105)
        EK_Element = 1,  // a CEffectElement (vtable 0x66CBDC): Effect::id = its EffectElements.kwd id (+0x101)
    };

    // why the TileBend table of this frame is what it is
    enum BendState : uint32_t {
        BS_Exported = 0,  // the table is the current map's (tiles the engine hasn't built yet are not known)
        BS_NotInLevel = 1,  // no level: bendTiles = 0
        BS_NoMap = 2,  // no tiles exported yet: bendTiles = 0
        BS_MapTooBig = 3,  // mapWidth * mapHeight > c_maxBendTiles: bendTiles = 0
    };

#pragma pack(push, 1)
    struct Header {
        char magic[4];
        uint32_t version;
        // odd while a frame is written. a reader copies the data between two equal, even reads
        std::atomic<uint32_t> sequence;
        uint32_t frame;  // +1 for every drawn frame
        uint32_t timeMs;  // GetTickCount when the frame was written
        uint32_t flags;  // Flags
        float pos[3];  // render camera position, g_camState.v3f
        float rot[9];  // render camera matrix, g_camState.m, row by row. column 2 is the view direction
        float focal;  // focal length in pixels, g_camState.ww240
        int32_t viewWidth;  // 3D view size in pixels
        int32_t viewHeight;
        int32_t worldPos[3];  // logical camera position, CCamera::arrx3__worldCameraPos
        uint32_t zoom;  // CCamera::curZoomLevel
        uint16_t direction;  // CCamera::direction
        uint16_t pad;
        int32_t mapWidth;  // size of the exported tile array, 0 when there is none
        int32_t mapHeight;
        uint32_t tilesVersion;  // +1 whenever the exported tiles or terrain flags change
        uint32_t tilesState;  // TilesState of this frame
        uint32_t tilesSkipped;  // frames skipped because the map looked inconsistent, since the game started
        uint32_t pad2;
        // what is under the hand cursor: CDefaultPlayerInterface::_underHand
        uint32_t handValid;  // 1 if the fields below were read this frame (in a level, player interface present)
        int32_t handX;  // ObjUnderHand::x, the map tile (assumed: the game passes it to tile functions)
        int32_t handY;  // ObjUnderHand::y
        int32_t handFineX;  // ObjUnderHand::x_if12, assumed 1/4096 of a tile
        int32_t handFineY;  // ObjUnderHand::y_if12
        uint32_t handType;  // ObjUnderHand::type, meaning unknown
        // the 3D view in screen pixels, from g_camState. MyCameraState_575A00 sets trg to the midpoint
        // of leftRight and topBottom, so trg is the picture centre the projection uses
        float viewLeftRight[2];  // g_camState.leftRight
        float viewTopBottom[2];  // g_camState.topBottom
        float viewCentre[2];  // g_camState.trg
        int32_t renderLeft;  // g_sc_renderLeft: where the 3D view starts on the screen
        int32_t renderTop;  // g_sc_renderTop
        int32_t sceneWidth;  // g_sc_sceneWidth: the whole screen
        int32_t sceneHeight;  // g_sc_sceneHeight
        // the game's lights: CBridge::light_list, copied every frame (they flicker and pulse)
        uint32_t lightsCount;  // Light records at c_lightsOffset
        uint32_t lightsInList;  // lights in the game's list, may be more than lightsCount
        uint32_t lightsState;  // LightsState of this frame
        // g_vec_760A98: the grey light every static mesh, sprite and height field starts from, 0..255 scale.
        // sub_5747E0 sets it to Ambient Light option / 4096 (clamped 0..0.5) * 255; 0 until then
        float ambient[3];
        // words at 6F29F0/2/4 (no name yet): sub_441CD0 uses them instead of the terrain's colour
        // for tiles marked TL_OtherColour
        int16_t tileLightOtherColour[3];
        uint16_t pad3;
        // the engine's bent tile shapes: TileBend records at c_bendOffset
        uint32_t bendVersion;  // +1 whenever the TileBend table changes
        uint32_t bendTiles;  // tiles whose TileBend is known
        uint32_t bendState;  // BendState of this frame
        uint32_t bendClamped;  // moves of this frame that didn't fit an int16 and were clamped (expected 0)
        // the game's objects (beds, chickens, gold ...): Object records at c_objectsOffset, copied every frame
        uint32_t objectsCount;  // Object records: the things in sceneObjects whose class is CObject (by vtable)
        uint32_t objectsTyped;  // things whose CThing::fE_type is 2 (expected = objectsCount: a check that 2 = object)
        uint32_t objectsState;  // ObjectsState of this frame
        uint32_t objectsMismatch;  // CObjects whose fE_type is not 2 (expected 0)
        // v14: how much gold one room tile holds, from the level's variables (set by CWorld::sub_51CD90). Treasury
        // gold changes its mesh by goldHeld in thirds of this (CRoom::fun_4F4440, read 2026-11-04): < 1/3 art 5
        // (Gold Urn1), < 2/3 art 6 (Gold Urn2), else the main mesh (Gold Chest)
        int32_t goldPerTile;  // global 6F25A4, variable 24 (GlobalVariables.kwd: 3000)
        int32_t goldPerTileHeart;  // global 6F25A8, variable 178 (1000): used instead when CRoom +0x18 == 5
                                   // (probably the Dungeon Heart) and CRoom +0x9A bit 0 is clear
        // v19: how far the game is into the current tick, 0..255 (MyGameSession::tickPercent256, set before each draw).
        // DK2 passes it / 256 to MyCameraState_575A00 (global 0x760B7C) and blends animations with it: phase =
        // lastFrame + (currentFrame - lastFrame) x blend (CEngineAnimMesh constructor, read 2026-11-09)
        uint32_t tickPercent256;
        // v20: the game's rooms: Room records at c_roomsOffset, copied every frame (a room can be destroyed any time)
        uint32_t roomsCount;
        uint32_t roomsState;  // RoomsState of this frame
        // v22: the game's creatures and dead bodies: Creature records at c_creaturesOffset, copied every frame
        uint32_t creaturesCount;
        uint32_t creaturesState;  // CreaturesState of this frame
        uint32_t creaturesMismatch;  // things whose vtable and CThing::fE_type disagree (expected 0)
        // v31: the Keeper hand pointer (read 2026-11-23, Research\Keeper-Hand.md). The game keeps three cursor slots
        // (DefaultPlayerInterfaceCursor) in CDefaultPlayerInterface and draws (sub_40ACD0): the hover slot
        // ingameCursor if its index != 0, else the spell slot f12F6 if != 0, else the holding slot f12DA.
        // The index is a row of the game's cursor table at 0x68F638 (Point, SmallPoint, Idle, PickAxeHold ...);
        // Unity keeps its own copy of that fixed table. Valid when handValid == 1
        int32_t pointerSet;  // the chosen slot's index into the cursor table (0 = no picture)
        int32_t pointerFrame;  // the chosen slot's animation frame (slot +0x10, set by sub_40AAE0)
        uint32_t pointerSlot;  // PointerSlot: which slot was chosen
        int32_t cursorHoverIdx;  // ingameCursor.currentCursorIdx (raw, for checking)
        int32_t cursorHoldIdx;  // f12DA.currentCursorIdx
        int32_t cursorSpellIdx;  // f12F6.currentCursorIdx
        // the mouse in DK2 screen pixels, read whenever a frame is written. mouseX/Y: MyMouse_static_getPos (the
        // position the game itself uses). drawerMouseX/Y: CursorDrawer::mousePos, kept for one comparison test
        // (it read the screen centre while a mouse button was held)
        int32_t mouseX;
        int32_t mouseY;
        int32_t drawerMouseX;
        int32_t drawerMouseY;
        // v32: what the hand holds (read 2026-11-23, Research\Keeper-Hand.md). The player's own list (CPlayer
        // fB2_thingsInHand, not the interface's queue of pending drops), read through the CWorld calls the game uses.
        // DK2 draws only the top thing under the hand (CDefaultPlayerInterface::sub_40D670). Valid when handValid == 1
        uint32_t handThingsCount;  // things in the hand, 0 = empty
        uint16_t handTopTag;  // tag of the top (last picked up) thing, 0 = none
        // v33: 1 if DK2 drew the top thing under the hand since the previous frame was written (its one call to
        // sub_40D670, in sub_40CAE0 at 0x40CBCA, is redirected through a counter). DK2 skips it over diggable walls,
        // some things under the hand, etc. (sub_40CAE0's conditions). 0 also when the redirect could not be installed
        uint16_t handTopDrawn;
        // v35: the game's traps (Sentry, Alarm, Guard Post ...): Trap records at c_trapsOffset, copied every frame
        uint32_t trapsCount;
        uint32_t trapsState;  // TrapsState of this frame
        uint32_t trapsMismatch;  // CTraps whose CThing::fE_type is not 3 (expected 0)
        // v36: the game's doors (Wooden, Braced, Steel, Magic, Secret, Barricades, Hero Portcullis): Door records at
        // c_doorsOffset, copied every frame
        uint32_t doorsCount;
        uint32_t doorsState;  // DoorsState of this frame
        // v38: the world tooltip (read 2026-11-29, Research\World-Tooltips.md). CDefaultPlayerInterface::sub_42E590
        // draws it after DK2's own hover delay and only with World Tooltips on: the text that sub_42D4A0 built in
        // g_wchar_buf when the tooltip id (+0x48FB) is -1 (other ids are panel button help, left out). It puts the
        // _tooltip text view on the screen with sub_42CEE0 (counted here) after a box with sub_411D00 (redirected at
        // 0x42E933). Screen pixels like mouseX/Y
        uint32_t tooltipShown;  // 1 if DK2 drew the world tooltip since the previous frame was written
        uint32_t tooltipLength;  // characters of text at c_tooltipTextOffset (UTF-16, no ending 0), valid when shown
        int32_t tooltipTextPos[2];  // where the text view's top-left corner went (sub_42CEE0 x, y)
        int32_t tooltipBox[4];  // the box DK2 drew behind it: sub_411D00's four numbers (assumed left, top, right, bottom)
        uint32_t tooltipDraws;  // times the text was drawn since the previous frame (for checking, expected 0 or 1)
        // v39: MyTextFont::getMaxHeight of the font sub_42E590 prints with (FontObj_3's font, global 0x741560): the
        // maxHeight byte of its FONT_INGAME<size>.bf4 header, different for every size (36 px -> 63). 0 = none.
        // Written every frame in a level, also when no tooltip shows
        int32_t tooltipFontHeight;
        // v40: the icons DK2 drew above things since the previous frame was written (MyMoodRender,
        // Research\Creature-Icons.md): MoodIcon records at c_moodIconsOffset, in DK2's drawing order
        uint32_t moodIconsCount;
        uint32_t moodIconsDropped;  // icons past c_maxMoodIcons (left out)
        uint32_t moodIconsUnknown;  // icons whose picture is not one of the mood pictures (MoodIcon::set = 255)
        // v41: the small icons DK2 drew beside the hand since the previous frame was written
        // (CDefaultPlayerInterface::sub_40CAE0, Research\Hand-Indicator.md): HandIcon records at c_handIconsOffset,
        // in DK2's drawing order (later ones on top)
        uint32_t handIconsCount;
        uint32_t handIconsDropped;  // icons past c_maxHandIcons (left out)
        // v44: DK2's live effects and effect pieces (sceneEffects, Research\Room-Edge-Flames.md): Effect records at
        // c_effectsOffset, picture names at c_effectPicturesOffset. Sent in a level and on the 3D title screen
        uint32_t effectsCount;
        uint32_t effectsState;  // EffectsState of this frame
        uint32_t effectPicturesCount;  // names used at c_effectPicturesOffset
        uint32_t effectsUnnamed;  // records whose picture didn't fit the name table (pictureIndex 255 though drawn)
        // v45: the hand selection box (Research\Hand-Selection-Boxes.md). DK2 outlines a rectangle of tiles: the
        // tile under a held thing, the walls being tagged, the room being dragged. CBridge::createMeshes draws it
        // from CBridge +0x10 (or +0x4E when that is empty), one outline piece per edge tile, coloured by +0x36
        uint32_t selValid;  // 1 = a box is shown this frame (in a level and the rectangle is not empty)
        int32_t selRect[4];  // x1, y1, x2, y2 in tiles; x2 / y2 one past the last tile. 0 when selValid == 0
        uint32_t selAllowed;  // CBridge +0x36: 1 = allowed (blue / violet line), 0 = not allowed (red line)
        uint32_t selHandMode;  // CDefaultPlayerInterface +0x13DB: 0 default hand, 1 tag drag, 3 place room (seen)
        uint32_t selFlags;  // CDefaultPlayerInterface +0x132E, raw (0x02 not allowed, 0x10 allowed), for checking
        // v46: the hover box: DK2's second box piece (CBridge +0x33E), moved to the hand each frame by
        // CBridge::fun_43B220 and shown only when there is no selection rectangle; lit (colour words 0x1FF) only on
        // tiles whose map element byte 9 has bit 0x20 (walls, seen), else 0. Read from the piece itself
        uint32_t hoverShown;  // piece visible (+0xD5 bit 0): 0 no, 1 faint (colour words 0: thin violet line),
                              // 2 bright (+0x111 != 0: blue line with a glow)
        int32_t hoverTile[2];  // its tile x, y (piece position +0xD6 / 4096); 0 when hoverShown == 0
        uint32_t hoverAllowed;  // edge bits +0x81 bit 0x20: 1 = allowed colour, 0 = not allowed (red)
        // v52: the in-game panel's pictures DK2 drew since the previous frame was written (every
        // CBridge::v_f5C_createMeshAt call except the icons beside the hand, Research\Panel.md): PanelPicture records
        // at c_panelOffset in DK2's drawing order, names at c_panelNamesOffset. 0 outside a level
        uint32_t panelCount;
        uint32_t panelDropped;  // pictures past c_maxPanelPictures (left out)
        uint32_t panelNamesCount;  // names used at c_panelNamesOffset
        uint32_t panelUnnamed;  // pictures whose name wasn't found (nameIndex 0xFFFF)
        uint32_t panelNamesFull;  // pictures whose name didn't fit the name table (nameIndex 0xFFFF too)
        // v54: the text views DK2 drew since the previous frame was written (CDefaultPlayerInterface::sub_42CEE0):
        // TextView records at c_textViewsOffset in DK2's drawing order. 0 outside a level
        uint32_t textViewsCount;
        uint32_t textViewsDropped;  // views past c_maxTextViews (left out)
        uint32_t textViewsNoPixels;  // views sent without pixels (TF_NoPixels: no room left, or not 32-bit)
        // v55: the mini map's picture, as DK2 last painted it into the gui\map\map picture (CBridge vtable +0x68
        // with the picture number at CDefaultPlayerInterface +0x137E; fun_41A9B0 / sub_41ADA0), converted to bytes
        // B, G, R, A, width * 4 bytes a row, top row first. All 0 when none was painted yet in this level
        int32_t miniMapWidth;
        int32_t miniMapHeight;
        uint32_t miniMapPixelOffset;  // bytes from the block start, inside c_textPixelsOffset .. + c_textPixelsSize
        uint32_t miniMapVersion;  // changes only when the pixels change (same counter as TextView::version)
        uint32_t miniMapSourceBits;  // bits per pixel of DK2's own picture (converted from), for checking
        // v56: the panel's shapes DK2 drew since the previous frame was written: PanelShape records at
        // c_panelShapesOffset in DK2's drawing order. 0 outside a level
        uint32_t panelShapesCount;
        uint32_t panelShapesDropped;  // shapes past c_maxPanelShapes (left out)
        uint32_t panelShapesTooBig;  // shapes with more corners or triangles than a PanelShape holds (left out)
    };

    // HandIcon::kind: which picture
    enum HandIconKind : uint8_t {
        HK_Thing = 0,  // the icon of the thing in the hand (its creature or object type's art), HandIcon::tagId/typeId
        HK_Indicator = 1,  // one of the 13 gui\cursors\I-* pictures, HandIcon::index (0 Dig, 1 Dismiss, 2 Kill,
                           // 3 Lv_up, 4 Max_Lv, 5 No_Go, 6 Place_Door, 7 Place_Room, 8 Place_Trap, 9 Query,
                           // 10 Resurrect, 11 Sell, 12 Transfer)
        HK_Other = 2,  // anything else drawn there (e.g. the more-than-8 icon), HandIcon::pictureHandle for checking
        HK_Digit = 3,  // v43: one character of the cost / income number (CDefaultPlayerInterface::sub_415650),
                       // HandIcon::index 0..9 = that digit, 10 = minus; HandIcon::colour = DK2's colour for it
    };

    // v41: one icon DK2 drew beside the hand this frame. Every one is a CBridge::v_f5C_createMeshAt(x, y, 1, ri)
    // call made while DK2 is inside sub_40CAE0
    struct HandIcon {
        int32_t x;  // createMeshAt's first two arguments: screen pixels, like Header::mouseX/Y (assumed the top-left)
        int32_t y;
        uint32_t widthScale;  // render info +0x4 / +0x8 (DK2 sets both to 0x20 = 32 for these)
        int32_t heightScale;
        uint32_t pictureHandle;  // the loaded picture's handle (world entry +0xF), for checking
        uint16_t tagId;  // HK_Thing: the thing in the hand (CTag::f0_tagId), else 0
        uint8_t kind;  // HandIconKind
        uint8_t index;  // HK_Indicator: the I-* picture (0..12); HK_Thing: the slot beside the hand (0..7)
        uint8_t thingKind;  // HK_Thing: CThing::fE_type (0 creature, 2 object), else 255
        uint8_t typeId;  // HK_Thing: CCreature::typeId or CObject::typeId, else 0
        uint8_t drawMode;  // v43: createMeshAt's third argument (1 for the icons, 2 for the number's digits)
        uint8_t pad;
        // v43: render info +0x48..+0x4B as DK2 set them, byte 0 first (sub_415650 copies the number's colour there;
        // assumed R, G, B, A). Number: 80 FF FF FF = money coming in, FF 80 80 FF = a cost you can afford,
        // FF 00 00 FF = one you can't (Research\Hand-Indicator.md)
        uint8_t colour[4];
    };

    // PanelPicture::kind: what the picture is, told by its name
    enum PanelKind : uint8_t {
        PK_Picture = 0,  // a fixed picture from the game files (gui\Windows\*, gui\tabs\*, gui\icons\* ...)
        PK_PointerInfoPage = 1,  // "PointerInfo Page<col>_<row>": a piece of the help line in the top bar, text DK2
                                 // renders into a picture at run time (pixels not sent yet)
        PK_ToolTipPage = 2,  // "ToolTip Page<col>_<row>": a piece of the small label under the hand, text rendered at
                             // run time (pixels not sent yet)
        PK_MiniMap = 3,  // v56: only on a PanelShape: its picture is the mini map's level picture (Header::miniMap*).
                         // v52-v55 put it on the gui\map\map picture, which is really the mini map's frame
    };

    // PanelPicture::bridgeFlags
    enum PanelFlags : uint8_t {
        PF_WorldTooltipBox = 1 << 0,  // drawn inside sub_411D00 for the world tooltip (the box Header::tooltipBox
                                      // describes, already drawn by Unity from that)
    };

    // v52: one picture of the in-game panel DK2 drew this frame: a CBridge::v_f5C_createMeshAt(x, y, layer, ri) call
    // (Research\Panel.md)
    struct PanelPicture {
        int32_t x;  // createMeshAt's first two arguments: screen pixels, like Header::mouseX/Y (assumed the top-left)
        int32_t y;
        int32_t width;  // render info +0x4 / +0x8 (_widthScale / _heightScale): the size in screen pixels
        int32_t height;
        uint8_t colour[4];  // render info +0x48..+0x4B, byte 0 first (assumed R, G, B, A), e.g. the gold digits' colour
        uint32_t riFlags;  // render info +0x4C, raw (0x8 on gui\icons\hilight, 0x400 on text pages; meaning unread)
        uint8_t layer;  // createMeshAt's third argument (0..9 seen; assumed a depth layer, 0 = front)
        uint8_t kind;  // PanelKind
        uint16_t nameIndex;  // its picture's name at c_panelNamesOffset, 0xFFFF = none (not found, or table full)
        uint8_t bridgeFlags;  // PanelFlags
        uint8_t pad[3];
    };

    // PanelShape::site: which of DK2's 3 calls of CEngine2DMeshSurface_create drew it (Research\Panel.md "Step 3b")
    enum PanelShapeSite : uint8_t {
        PS_MiniMap = 0,  // 0x41CC15 in CDefaultPlayerInterface::sub_41C660: the level picture inside the map's frame
        PS_CameraOutline = 1,  // 0x41C41F in sub_41B180: the camera's outline on the mini map (assumed)
        PS_Rectangle = 2,  // 0x41F45F in CEngine2DMeshSurface_create2: a rectangle drawn by some panel buttons
    };

    // v56: one shape of the in-game panel DK2 drew this frame: a CEngine2DMeshSurface_create call. Triangles of
    // corners, each corner a point in screen pixels and a place in the picture (0..1)
    struct PanelShape {
        uint32_t order;  // PanelPictures DK2 had drawn this frame before it: it goes between those and the next
        float depth;  // the 5th argument (0.8 the map, 0.75 the outline; assumed depth, GUESS x 10 = layer)
        float detail;  // the 8th argument (times the picture's level count picks a level; 0 seen)
        int32_t arg9;  // the 9th argument, raw (0 seen)
        uint8_t colour[4];  // the colour (Vec3f 0..1, DK2 multiplies by 255), R, G, B, then 255
        uint16_t nameIndex;  // its picture's name at c_panelNamesOffset, 0xFFFF = none (not found, or table full)
        uint8_t kind;  // PanelKind: PK_MiniMap = the mini map's level picture, else PK_Picture
        uint8_t site;  // PanelShapeSite
        uint8_t cornerCount;  // 1..c_maxShapeCorners
        uint8_t triangleCount;  // 1..c_maxShapeTriangles
        uint16_t pad;
        float corners[c_maxShapeCorners][4];  // x, y (screen pixels), u, v
        uint16_t triangles[c_maxShapeTriangles][3];  // corner numbers
    };

    // TextView::flags
    enum TextViewFlags : uint8_t {
        TF_WorldTooltip = 1 << 0,  // the world tooltip's text (Header::tooltip*, drawn by Unity from that)
        TF_NoPixels = 1 << 1,  // pixelOffset not valid: no room left at c_textPixelsOffset, or not a 32-bit view
    };

    // v54: one text view DK2 drew this frame (Research\Panel.md): DK2 prints the text into the view's buffer
    // (RtGuiView, 32-bit ARGB = bytes B, G, R, A), then draws it as 128 x 32 pages ("<name> Page<col>_<row>",
    // also sent as PanelPictures) with sub_42CEE0
    struct TextView {
        int32_t x;  // sub_42CEE0's x, y: the view's top-left corner in screen pixels, like PanelPicture::x / y
        int32_t y;
        int32_t width;  // RtGuiView::width / height: the pixels sent (the pages cover a little more, 128 x 32 steps)
        int32_t height;
        uint32_t pixelOffset;  // bytes from the block start to the first pixel row (width * 4 bytes a row)
        // +1 (from a counter shared by all views) each time the view's pixels change: same version = same pixels
        uint32_t version;
        uint8_t layer;  // sub_42CEE0's last argument, passed on to createMeshAt (same as its pages' PanelPicture::layer)
        uint8_t flags;  // TextViewFlags
        uint16_t pad;
        char name[40];  // the view's name, from its first page's picture name without " Page0_0" (e.g. PointerInfo)
    };

    // MoodIcon::drawKind: how DK2 drew it
    enum MoodDrawKind : uint8_t {
        MD_Picture = 0,  // CPCEngineInterface::createMesh with the mood render info: a picture facing the camera
                         // (or the Dollar 3D model, set 8)
        MD_Pie = 1,  // CRenderInfo_sub_595990: the level disc drawn as a part of a circle, from pieFrom to pieTo
    };

    // v40: one icon DK2 drew above a thing this frame (Research\Creature-Icons.md). Copied when DK2 hands it to the
    // engine, so only things DK2 itself draws on its screen have icons
    struct MoodIcon {
        // MyMoodRender +0x25 / +0x31: the thing's position and last position with the icon's height above it added
        // (MyMoodRender::sub_5955C0). 1/4096 of a tile, up = +z like Creature::pos
        int32_t pos[3];
        int32_t lastPos[3];
        uint16_t tagId;  // the thing's CTag::f0_tagId (its creature, trap or door record)
        uint8_t thingKind;  // CThing::fE_type: 0 creature, 3 trap, 4 door (assumed)
        uint8_t drawKind;  // MoodDrawKind
        // which picture: the MyMoodRender set (0 = +0x108 health ring ... 8 = +0x128 Dollar) and the place in it,
        // matched by the loaded picture's handle (world entry +0xF). 255 = not a mood picture (a trap's or door's own art)
        uint8_t set;
        uint8_t index;
        uint8_t site;  // which of DK2's draw calls it came from (0..8, MoodSite), for checking
        uint8_t pieFlag;  // MD_Pie: CRenderInfo_sub_595990's 6th argument (1 for the dark layer, 0 for the bright one)
        uint8_t colour[4];  // render info +0x48..0x4B (MyMoodRender +0x85): the tint, e.g. the owner's colour
        uint32_t widthScale;  // render info +0x4 (0x200, 0x400 or 0x1000 seen in the code; 4096 = 1.0 assumed)
        int32_t heightScale;  // render info +0x8
        int32_t entrySize[2];  // the picture's world entry +0x0 / +0x4 (0x1000, or 0x2000 for Imprison and Objective)
        uint16_t pieFrom;  // MD_Pie: the 4th and 5th arguments, low 16 bits (2048 = full turn assumed)
        uint16_t pieTo;
        uint16_t pictureCounter;  // render info +0x34, like Creature::pictureCounter
        // v49: for set 255 (a trap's or door's own art), the place of its picture name in the table at
        // c_moodIconNamesOffset (e.g. gui\moods\st-fire); 255 = none (a mood picture, not found, or the table is full)
        uint16_t nameIndex;
    };

    // MoodIcon::site
    enum MoodSite : uint8_t {
        MS_TrapDoor = 0,  // 0x59559A MyMoodRender::createMesh_p: a trap's or door's own art
        MS_Health = 1,  // 0x595980 createMesh_pp: health ring
        MS_Dollar = 2,  // 0x59624E createMesh: the Dollar model
        MS_Countdown = 3,  // 0x596302 createMesh: leaving countdown
        MS_Phase = 4,  // 0x596348 createMesh: mood, anger reason, job or special icon
        MS_Imprison = 5,  // 0x5963DD createMesh: Imprison marker
        MS_Objective = 6,  // 0x596834 createMesh_curPl: Objective
        MS_LevelDark = 7,  // 0x59672F sub_5966B0: level disc, dark layer
        MS_LevelBright = 8,  // 0x59675A sub_5966B0: level disc, bright layer
    };

    // Tile::light: the one steady light the engine gives a tile (CBridge::sub_441CD0, a temporary
    // scene effect passed to maybeAddLight, never in CBridge::light_list). 0 = none
    enum TileLight : uint8_t {
        TL_TerrainMask = 0x7F,  // index of the terrain type whose TerrainLight it is, chosen by
                                // MyMapElement::sub_452DC0 (e.g. 38 "Claim Scan" on some rock)
        TL_OtherColour = 0x80,  // colour from Header::tileLightOtherColour instead of the terrain's
    };

    // MyTerrainDataObj light fields
    struct TerrainLight {
        int16_t colour[3];  // f1AF/f1B1/f1B3, 0..511 like the CLight colours
        int16_t pad;
        int32_t height;  // f1BF: the light's height above the tile, assumed 1/4096 of a tile
    };

    // one CLight. units and colour scale assumed, check in game
    struct Light {
        int32_t pos[3];  // CBridgeThing::fD2_pos, assumed 1/4096 of a tile like the camera
        int16_t colour[3];  // CLight +0x111/113/115: current colour, after flicker or pulse
        int16_t baseColour[3];  // CLight +0x11F/121/123: the colour CLight::init was given
        uint32_t radius;  // CLight +0x117, CLight::init caps it at 0x2780
        uint32_t flags;  // CLight +0x134, 0x4 = pulsing (CLight's tick animates the colour); other bits unknown
        uint8_t strength;  // CLight +0x145: the engine multiplies the light by strength / 128 (maybeAddLight)
        // v13: 1 = a moving light: CBridgeThing +0xE4 (header name field_E0) != 0, so CBridge::createMeshes gives it to
        // the engine as a moving light (createMesh_light); 0 = steady (CBridge::fun_43C310). Objects light moving and
        // flickering lights per vertex by facing, steady ones evenly (CEngineDynamicMesh, read 2026-11-03)
        uint8_t moving;
        // v15: the light's own mesh, e.g. a wall torch's holder (read 2026-11-05: CBridge::fun_439B90 makes a torch as
        // a CLight with flags 0x4052 and gives it the room's or CBridge's "Torch1" mesh). LightMesh bits
        uint8_t meshFlags;
        uint8_t pad;
        // v15: CBridgeThing +0xE2 (header name fDE_angle), 0..2047 = a full turn. torches: 0, 512, 1024 or 1536 by the
        // wall side (fun_439B90: ((side - 1) & 3) * 512, sides in g_deltaLocs order -y, +x, +y, -x)
        uint16_t direction;
        // v15: where the mesh sits from the light, 1/4096 tile, up = +z like pos: render info +0x51/53/55 (CLight
        // +0x77/79/7B). torches: 1/8 tile toward the wall (table 6D3980), so the holder sits on the wall face
        int16_t meshOffset[3];
        // v17: the tile whose effect list (CBridge +0x326 grid, chained through CBridgeThing +6) holds the light, -1 if
        // none. CBridge::fun_43C310 adds a tile's steady effects to the engine only when the tile is drawn normally
        // (0x43CA72..0x43CA9F), so a light linked to an unseen tile gives no light and draws no mesh (LM_UnseenTile)
        int16_t linkTile[2];
    };

    enum LightMesh : uint8_t {
        LM_HasMesh = 1 << 0,  // render info pWorldEntry is set (rooms without a torch holder, e.g. the Temple, have none)
        LM_Flame = 1 << 1,  // the mesh's world entry flag 1 (+0xB): CBridge::createMeshes draws the shared KTorch flame
                            // on a steady light with it, 0x4B0 above the light and 1/8 tile toward the wall
        LM_Drawn = 1 << 2,  // render info _flags2 bit 0 (CLight +0xD5); fun_439B90 clears it when a room has no holder
        LM_UnseenTile = 1 << 3,  // v17: linkTile is a tile DK2 doesn't draw normally (not seen, not revealed, camera
                                 // mode not 2/10/11), so fun_43C310 leaves the light out (fog of war)
    };

    // Tile::wallPanels: which of a room tile's full-width wall panels use the room's second panel piece
    // (fC1[8], e.g. the Hatchery's decorated "Hatchery1") instead of the first (fC1[7], plain plaster).
    // CBridge::sub_444F10 decides it from CRoom::roomWallAlignmentMapX/Y (+0x92/+0x96, -1 = never):
    enum WallPanels : uint8_t {
        WP_NorthSouth = 0x1,  // the N and S walls: alignX >= 0 and (x + alignX) even
        WP_EastWest = 0x2,    // the E and W walls: alignY >= 0 and (y + alignY) odd
        // v51: not a wall panel. The tile is drawn as marked for digging: bit 0x2000 of its word in the CBridge +0x326
        // grid, set / cleared by sub_443540 from the local player's dig jobs, read by the tile mesh builder
        // CBridge::sub_43E860 (0x43E923, 0x43FC5F). Any tile, not only room tiles (Research\Dig-Tag.md)
        WP_DigTagged = 0x80,
        // v58: not a wall panel either. The tile is drawn as tagged because it is inside the drag rectangle
        // (CBridge +0x10) right now: sub_43E860 0x43FC6A..0x43FCD1, terrain drawn has flag 0x8, or grid word bit
        // 0x8000 and an owner other than the local player. Gone when the drag ends
        WP_DragTagged = 0x40,
    };

    // How the 3D engine bends a tile (read 2026-11-02). Every static mesh vertex goes through
    // Obj58EF60::sub_58F030 (Obj57AD20::constructor): a blend of the 8 nearest control points of a grid every half
    // tile, at 5 heights (engine z -2.5, -2, -1.5, -1, -0.5; up is -z). Each tile owns 2 x 2 columns of 5 points at
    // engine (x + i/2, y + j/2, -2.5 + k/2), i, j = 0..1, k = 0..4, which CPCEngineInterface::sub_5A3590 moves a little
    // (from the map position and the neighbours) when the engine first builds the tile. They live in the engine's tile
    // cache (g_NewObj571B3B_hashTable, NewObj571B3B::ptr3C, 20 Vec3f, point index (2i + j) * 5 + k).
    // TileBend holds each point's move away from that regular place, in 1/4096 of a tile
    struct TileBend {
        int16_t move[20][3];  // [(2i + j) * 5 + k][engine x, y, z]
        uint8_t known;  // 1 once the engine has built the tile's points (kept until the level ends or the map size changes)
        uint8_t pad[7];
    };

    // v57: where an object's model comes from (Object::modelList, low 7 bits). The front end gives its map table
    // objects models that are not their object type's: CRenderInfo +0x28 pWorldEntry points into one of these lists
    // of 27-byte CWorldEntry records (read 2026-12-15, Research\Front-End-3D.md)
    enum ModelList : uint8_t {
        ML_ObjectType = 0,  // the object type's own 8 models (artSlot 0..7, or 255 = none / unknown list)
        ML_CampaignMap = 1,  // CWorld +0x9F24, 30: 3dmap_level1..21 (with 6a/b, 11a/b/c, 15a/b), Secret_Level1..5
        ML_MultiplayerMap = 2,  // CWorld +0xA26A, 7: MPD_map1..7
        ML_MapArrows = 3,  // CFrontEndComponent +0x5CF2, 24: g_map3dLevelName order, 3dmaplevel1_arrows ..
        ML_Shown = 0x80,  // flag: DK2 draws it (CRenderInfo +0xAF bit 0)
    };

    // one CObject from the game's thing table (sceneObjects / sceneObjectsPresent). Read 2026-11-03, units assumed
    struct Object {
        int32_t pos[3];  // CThing::f16_pos, assumed 1/4096 of a tile with up = +z like a CLight's position
        uint16_t tagId;  // CTag::f0_tagId, its slot in the thing table
        uint16_t owner;  // CThing::f24_playerId
        uint16_t direction;  // CPhysicalThing::fF0_direction, assumed 0..2047 for a full turn (unchecked)
        uint8_t typeId;  // CObject::typeId: the object type (Objects.kwd), names checked later
        uint8_t animationId;  // CRenderInfo::animationId
        uint32_t flags;  // CObject::flags, meaning unknown
        uint32_t stateId;  // CObject::stateId
        int32_t currentFrame;  // CRenderInfo::currentFrame
        // CThing::f12_mapWhoType, meaning unknown (2 = in the hand). A uint32 in the game; v50 sends it as 16 bits
        // (0xFFFF = bigger), only small values seen
        uint16_t mapWhoType;
        uint8_t hoverTint;  // v50: HoverTint
        // v57: low 7 bits = ModelList, the list artSlot counts in; bit 7 (ML_Shown) = CRenderInfo +0xAF bit 0, set =
        // drawn (the constructor 0x4B36EC sets it; createMesh 0x59B919 / createMeshAt 0x59B102 / createMesh2 0x59D288
        // skip a thing without it). The front end hides map lands and arrows by clearing it (sub_5395A0)
        uint8_t modelList;
        int16_t floorHeight;  // CThing::f22_floorHeight
        // v34: CRenderInfo +0x34, 0..4096: which picture of a several-picture material DK2 draws, picture =
        // floor(count x pictureCounter / 4096) clamped (MyScaledSurface::sub_581B80, via createCEngineAnimMesh; read
        // 2026-11-28, Research\Material-Picture-Lists.md). E.g. the MPD Level Indicator's number
        uint16_t pictureCounter;
        int32_t goldHeld;  // v14: CObject +0x14A (unionData.l40_gold.goldHeld) for gold (types 1, 2, 3), else 0
        // v18: the colour the engine starts the object's light from, before adding the lights (CRenderInfo +0x48/49/4A,
        // CObject +0x8C/8D/8E). CRoom::fun_4E6220 sets it to the room terrain's ambient for room furniture (terrain flag
        // 0x20000000); 0 for most other objects; 255,255,255 while highlighted. Read as 0..255
        uint8_t baseColour[3];
        // v28: which of the object type's models the engine draws now: (CRenderInfo +0x28 pWorldEntry - CObject +0x12D
        // typeObj) / 27, the 27-byte CWorldEntry records of MyObjectDataObj: 1 = f1B (Objects.kwd art 4), 2 = f36 (art 3),
        // 3 = f51 (art 0, the usual mesh), 4..7 = f6C[0..3] (art 5..8); 0 = f0 (art use not read); 255 = none / not one
        // of them. E.g. the Prison Door: state 44 opens it with art 0 'dooropen', state 45 closes it with art 5
        // 'doorclose' (CObject::state44_4A3640 / state45_4A36D0, read 2026-11-21, Research/Rooms.md)
        // v57: with modelList other than ML_ObjectType, the model's number in that list instead (0-based)
        uint8_t artSlot;
        // v19: CRenderInfo::lastFrame (+0x90), the animation phase at the previous game tick (1/4096 of the whole
        // animation, like currentFrame)
        int32_t lastFrame;
        // v23: CMovingThing::fF6_lastPosition / f102_lastAngle (CObject is a CMovingThing, offsets as for creatures):
        // where the object was and which way it faced at the previous tick. DK2 draws it between the two by
        // tickPercent256 (CPCEngineInterface::createCPhysicalThing 0x59D380, read for creatures)
        int32_t lastPos[3];
        uint16_t lastDirection;
        // v27: CRenderInfo +0x20 (f20): a tilt angle, 2048 = full turn. createCEngineDynamicMesh (0x59CCF0) turns the
        // still mesh by it, by tiltB and by the facing. Room furniture placement sets 0x600 for Torture Wheels (type 8,
        // 0x4EE3FF), which lays them flat (read 2026-11-20, Research/Rooms.md)
        uint16_t tiltA;
        // v23: CRenderInfo +0x4 _widthScale / +0x8 _heightScale, as for creatures: createCEngineDynamicMesh (0x59CD82,
        // 0x59CD8D, read 2026-11-15) sizes an object's still mesh by them too. 4096 = 1 for creatures (checked)
        uint32_t widthScale;
        int32_t heightScale;
        // v24: CRenderInfo +0x51/+0x53/+0x55 (f51, f53, f55): an offset the engine adds to both pos and lastPos before
        // drawing (static_CRenderInfo_sub_59C2A0, read 2026-11-15), same units. E.g. lifts Library spell books
        int16_t drawOffset[3];
        // v27: CRenderInfo +0x24 (f24): the second tilt angle, same units. CObject::state30 (0x4A1C60) spins a wheel by
        // it (in its own plane) when it doesn't spin the facing
        uint16_t tiltB;
    };

    // v44: one live CEffect or CEffectElement from sceneEffects (Research\Room-Edge-Flames.md, live diag 2026-12-02).
    // Both are CBridgeThings: position +0xD6, CRenderInfo at +0x26 (the ri+ offsets below). Slots are reused within
    // half a second, so sceneIndex only identifies a piece within one frame. Units as for objects (assumed)
    struct Effect {
        int32_t pos[3];  // CBridgeThing +0xD6, 1/4096 of a tile, up = +z
        uint16_t id;  // EK_Effect: Effects.kwd id (20 = Flame Round Room); EK_Element: EffectElements.kwd id (265)
        // EK_Element: the Effects.kwd id of the effect it belongs to (the CEffect at sceneIndex +0x111), 0 if that
        // slot holds no CEffect; EK_Effect: 0
        uint16_t parentId;
        uint8_t kind;  // EffectKind
        uint8_t pictureIndex;  // its picture's name at c_effectPicturesOffset, 255 = no picture (or table full)
        uint8_t renderFlags;  // ri +0x4C
        uint8_t renderFlags2;  // ri +0x4D
        uint8_t colour[4];  // ri +0x48..+0x4B, byte 0 first (assumed R, G, B, A): E6 32 32 FF on the room flame
        uint32_t widthScale;  // ri +0x4 (room flame 496, its sparkles ~300-400; 4096 = 1.0 assumed)
        int32_t heightScale;  // ri +0x8
        uint16_t pictureCounter;  // ri +0x34, 0..4096: which picture of the material's list (as Object::pictureCounter)
        uint16_t sceneIndex;  // its slot in sceneEffects (1..4095)
        int32_t life;  // EK_Element: +0x109, the life left (counts down; seen 37 -> 6); EK_Effect: 0
        uint32_t pictureHandle;  // the loaded picture's handle (world entry +0xF), 0xFFFFFFFF = none; for checking
        uint8_t riFlags;  // ri +0xAD (CRenderInfo::flags)
        uint8_t animationId;  // ri +0xAE
        // v47: CBridgeThing +0xE2 (header name fDE_angle), 0..2047 = a full turn. DK2 turns a picture whose art flags
        // have 0x100 (drawn as a flat quad lying on the floor, e.g. effect 100 Water Footprints) by angle x pi x
        // (-1/1024) (CRenderInfo_createCEngineQuadPlane, 0x59C720; Research\Footprints.md)
        uint16_t angle;
        int32_t entrySize[2];  // the picture's world entry +0x0 / +0x4 (as MoodIcon::entrySize), 0 = no picture
        // v48: ri +0x57 / +0x59 (CRenderInfo _endx / _endy), the sprite's own sideways / up offset. CEffect::sub_439480
        // gives each digit of a Mana Cost (364) / Gold Cost (22) number its own _endx (same position for all digits,
        // least significant digit first, start (n / 2) x width then - width each); _endy 0. CRenderInfo_createCEngineSprite
        // reads them x (-1/1024) (Research\Mana-Numbers.md). 0 for everything else seen
        int16_t endOffset[2];
        // v59: ri +0x94 / +0x90 (CRenderInfo currentFrame / lastFrame), the animation phase, 0..4096 = the whole
        // animation, of a piece drawn as an animated model (art type 6, createCEngineAnimMesh 0x59C880), e.g. the
        // main menu's sun beams (565 `3dfe_beams`, +41 per tick, Research\Front-End-3D.md). 16 bits so the record
        // stays 64 bytes (4096 records fill the table exactly); clamped to 0..65535
        uint16_t currentFrame;
        uint16_t lastFrame;
    };

    // v20: one CRoom from the game's thing table. Tile::room is its tagId (MyMapElement::getRoom, 0x4559B0, is
    // sceneObjects[_roomIdFFF & 0xFFF]). Read 2026-11-10
    struct Room {
        uint16_t tagId;  // CTag::f0_tagId, its slot in the thing table = Tile::room of its tiles
        uint8_t typeId;  // CRoom +0x18: the room type (Rooms.kwd: 5 Dungeon Heart, 20 Hero Gate 2x2, 23 Hero Gate 3x1 ...)
        uint8_t flags;  // RoomFlags
        // CRoom +0x9B (orientation): which way the room faces, 0..3. The level loader (CWorld_loadThing_Room) sets it
        // from the level file for terrain 37 (Hero Gate 3x1); MyRooms::eventAttachAndReset when a room is placed (8 =
        // keep). CBridge draws the 3x1 gate's pieces turned by (orientation + 1) & 3 (MyRooms::sub_4F00F0)
        int32_t orientation;
        uint8_t firstSlab[2];  // CRoom +0x2D/+0x2E: the room's first (top-left) tile x, y (assumed; the gates use it so)
        uint16_t owner;  // CRoom +0x1D (playerId)
        // v26: the room's door tile x, y; 255, 255 = none. Prison (type 11): CRoom +0x51/+0x55 (int32 each, read by
        // CRoom::sub_4E3270, set by 0x4E32C0: 0, 0 when no tile qualifies). Combat Pit (type 16): CRoom +0x4B/+0x4F
        // (sub_4D7160). CBridge::sub_443F20 draws only piece 14, whole and unturned, on that tile (read 2026-11-16)
        uint8_t doorTile[2];
        uint8_t pad[2];
    };

    // v22: one CCreature or CDeadBody from the game's thing table. Read 2026-11-14 (Research\Creatures.md)
    struct Creature {
        int32_t pos[3];  // CThing +0x1A f16_pos, 1/4096 of a tile, up = +z like the objects
        // CMovingThing +0xF6 (a CDeadBody keeps the same place): what getLastPosition (0x4B5D40) returns. The engine
        // draws the thing between lastPos and pos by tickPercent256 (CPCEngineInterface::createCPhysicalThing 0x59D380)
        int32_t lastPos[3];
        uint16_t tagId;  // CTag::f0_tagId, its slot in the thing table
        uint16_t owner;  // CThing +0x28 f24_playerId
        uint16_t direction;  // CPhysicalThing +0xF4 fF0_direction, 0..2047 (the engine adds 0x400 to both facings)
        uint16_t lastDirection;  // CMovingThing +0x102 lastAngle: what getLastDirection (0x4B5D50) returns
        // CThing::fE_type: 0 = creature, 6 = dead body, 9 = the leftover CCreature of a creature that died or left
        // (owner 0, health 0, left where it was; a dying Wizard's record turned 9 when its body appeared, 2026-11-15 -
        // first guessed as "in a Portal"). Not on the map (counted as mismatch)
        uint8_t kind;
        uint8_t typeId;  // CCreature +0x36F / CDeadBody +0x128: the creature type (Creatures.kwd)
        uint8_t animationId;  // render info +0xAE: DK2's animation id 0..41 (a dead body says 7 but shows slot 41)
        // the art slot actually drawn, 0..47: (render info pWorldEntry - the type's MyCreatureDataObj) / 27, after
        // DK2's fallback for missing animations (MyCreatureDataObj::fun_494880). 0..41 follow the animation ids,
        // 42..47 are six extra animations (e.g. idle Imps draw 42). 255 = not inside the type's 48 slots
        uint8_t artSlot;
        int32_t currentFrame;  // render info +0x94, 1/4096 of the whole animation like the objects
        int32_t lastFrame;  // render info +0x90, the phase at the previous tick
        uint32_t stateFlags;  // CCreature +0x3E6 (creature_state.h StateFlags1_*: 0x1 in hand, 0x80 possessed ...), 0 for a body
        uint32_t stateFlags2;  // CCreature +0x3EA (StateFlags2_*: 0x2 animation backwards ...), 0 for a body
        uint32_t stateId;  // CCreature cstate.currentStateId (+0x24E + 0x10), 0 for a body
        int32_t health;  // CPhysicalThing +0x40 f3C_health
        uint8_t level;  // CCreature +0x403 / CDeadBody +0x12D
        uint8_t baseColour[3];  // render info +0x48..4A, like Object::baseColour (255,255,255 while highlighted)
        uint8_t textureBank;  // render info +0xAC: 1 = alternate skin (mercenaries, creature data flag 0x8000000)
        uint8_t hoverTint;  // v50: HoverTint
        uint8_t pad[2];
        uint32_t widthScale;  // render info +0x4 _widthScale: createCEngineAnimMesh reads it (units unchecked)
        int32_t heightScale;  // render info +0x8 _heightScale
        // v29: render info +0x20 / +0x24, the same two tilt angles as Object::tiltA / tiltB (2048 = full turn).
        // createCEngineAnimMesh (0x59C880) reads both (0x59C8F4, 0x59C916): a creature on a Torture Wheel lies flat
        uint16_t tiltA;
        uint16_t tiltB;
        // v29: render info +0x51/+0x53/+0x55, like Object::drawOffset: static_CRenderInfo_sub_59C2A0 adds it to pos and
        // lastPos, and createCEngineAnimMesh calls it too (0x59CA93). Lifts a creature onto a Torture Wheel (assumed)
        int16_t drawOffset[3];
        uint16_t pictureCounter;  // v34: render info +0x34, like Object::pictureCounter (e.g. Fairy wings flapping)
    };

    // v35: one CTrap from the game's thing table (a CPhysicalThing: no last position or facing, traps don't move).
    // Read 2026-11-28 (Research\Traps.md)
    struct Trap {
        int32_t pos[3];  // CThing +0x1A f16_pos, 1/4096 of a tile, up = +z like the objects
        uint16_t tagId;  // CTag::f0_tagId, its slot in the thing table
        uint16_t owner;  // CThing +0x28 f24_playerId
        uint16_t direction;  // CPhysicalThing +0xF4 fF0_direction, 0..2047
        uint8_t typeId;  // CTrap +0xF6: the trap type (Traps.kwd)
        // which of the type's 4 models (27-byte CWorldEntry records of MyTrapDataObj) the engine draws now:
        // (render info pWorldEntry - CTrap +0xF7 typeData) / 27. 2 = idle (typeData +0x36, set by CTrap::init), 3 =
        // firing (+0x51, set when it shoots, back to 2 when that animation ends unless type flag 0x200); 255 = none
        uint8_t artSlot;
        uint8_t animationId;  // render info +0xAE
        // CTrap +0x10C raw. Bit 0x10 is copied from type flag 0x20 at creation and makes CTrap::fun_4AA050 answer no:
        // guessed "hidden from other players until found" - to be checked in game
        uint8_t trapFlags;
        uint8_t baseColour[3];  // render info +0x48..4A, like Object::baseColour
        uint8_t kind;  // CThing::fE_type (expected 3)
        uint16_t pictureCounter;  // render info +0x34, like Object::pictureCounter
        int32_t currentFrame;  // render info +0x94, 1/4096 of the whole animation
        int32_t lastFrame;  // render info +0x90, the phase at the previous tick
        int32_t health;  // CPhysicalThing +0x40 f3C_health
        uint32_t widthScale;  // render info +0x4
        int32_t heightScale;  // render info +0x8
        uint16_t tiltA;  // render info +0x20, like Object::tiltA
        uint16_t tiltB;  // render info +0x24
        int16_t drawOffset[3];  // render info +0x51/+0x53/+0x55, like Object::drawOffset
        uint16_t beingDisarmed;  // CTrap +0x115 (Flame's name, unchecked)
        uint32_t typeFlags;  // MyTrapDataObj +0x88 (the type's flags: 0x20 copied to trapFlags 0x10, 0x200 above)
        uint8_t renderFlags;  // render info +0xAD (CTrap::tick: & 6 = the fire animation has ended)
        uint8_t renderFlags2;  // render info +0xAF (bit 0 tested by CTrap::fun_4AA050)
        uint8_t overrideTexture;  // v37: OverrideTexture
        uint8_t hoverTint;  // v50: HoverTint
    };

    // v36: one CDoor from the game's thing table (a CPhysicalThing like CTrap: doors don't move).
    // Read 2026-11-28 (Research\Doors.md). Field names after Flame's CDoor.h; meanings unchecked unless said
    struct Door {
        int32_t pos[3];  // CThing +0x1A f16_pos, 1/4096 of a tile, up = +z like the objects
        uint16_t tagId;  // CTag::f0_tagId, its slot in the thing table
        uint16_t owner;  // CThing +0x28 f24_playerId
        uint16_t direction;  // CPhysicalThing +0xF4 fF0_direction, 0..2047
        uint8_t typeId;  // CDoor +0xF6: the door type (Doors.kwd)
        // which of the type's 5 models (27-byte CWorldEntry records of MyDoorDataObj) the engine draws now:
        // (render info pWorldEntry - CDoor +0xF7 typeData) / 27. 2 = still door (+0x36, types with flag 0x40),
        // 3 = opening (+0x51), 4 = closing (+0x6C; CDoor::init starts the other types on it); 255 = none
        uint8_t artSlot;
        // render info +0xAE (= CDoor +0xF2): CDoor::tick reads it as the way the door swings, 1 = open(ing), 0 =
        // clos(ing); when it differs from doorOpen the tick swaps the model and carries on from 1 - currentFrame
        uint8_t animationId;
        uint8_t doorDirection;  // CDoor +0x119: CDoor::tick picks the x or the y neighbours by it (which way it faces)
        uint8_t baseColour[3];  // render info +0x48..4A, like Object::baseColour
        uint8_t kind;  // CThing::fE_type (raw; the number DK2 uses for doors is not read yet)
        uint16_t pictureCounter;  // render info +0x34, like Object::pictureCounter
        int32_t currentFrame;  // render info +0x94, 1/4096 of the whole animation
        int32_t lastFrame;  // render info +0x90, the phase at the previous tick
        int32_t health;  // CPhysicalThing +0x40 f3C_health
        uint32_t widthScale;  // render info +0x4
        int32_t heightScale;  // render info +0x8
        uint16_t tiltA;  // render info +0x20, like Object::tiltA
        uint16_t tiltB;  // render info +0x24
        int16_t drawOffset[3];  // render info +0x51/+0x53/+0x55, like Object::drawOffset
        uint16_t frameObjectTag;  // CDoor +0x103: tag of the door's frame object (from CDoor::init's argument)
        uint16_t keyLockedObjectTag;  // CDoor +0x101 (assumed: the lock chain object while locked)
        uint8_t renderFlags;  // render info +0xAD
        uint8_t renderFlags2;  // render info +0xAF (bit 0 = drawn for the local player, as for traps: unchecked)
        int32_t doorPosition;  // CDoor +0xFB (CDoor::init sets 0x2000)
        int32_t doorOpen;  // CDoor +0x10D: CDoor::tick swings the door open while non-zero
        int32_t doorLock;  // CDoor +0x111 (CDoor::tick compares it with 3)
        int32_t blueprint;  // CDoor +0x109: CDoor::init sets 1 (assumed: placed, waiting for its crate)
        uint32_t typeFlags;  // MyDoorDataObj +0x8B (0x40 = no open/close: the still model, slot 2)
        uint8_t overrideTexture;  // v37: OverrideTexture
        uint8_t hoverTint;  // v50: HoverTint
        uint8_t pad[2];
    };

    // v37: the one texture DK2 draws every material of a trap or door with, when render info +0x4D & 0x02 is set
    // (CRenderInfo::sub_4B4580; CTrap::sub_4A9F10 / CDoor::sub_4A6B70 set it while the thing waits for its crate:
    // blue, or blue/red swapping every game tick while the owner has no Workshop. Research\Blueprint-Blue.md)
    enum OverrideTexture : uint8_t {
        OT_None = 0,  // +0x4D & 0x02 clear: the model's own materials
        OT_Blue = 1,  // render info +0x73 = one of CWorld's three BlueTexture ids (+0xA367 / +0xA36F / +0xA377)
        OT_Red = 2,  // one of the three RedTexture ids (+0xA363 / +0xA36B / +0xA373)
        OT_Other = 3,  // some other texture id (not seen yet)
    };

    // v50: the extra layer DK2 draws over a thing's model, mostly the thing under the hand (Research\Hover-Tint.md).
    // CBridge::fun_43B220 (0x43BF2C) calls CRenderInfo::fun_4B45B0(CWorld +0xA36B RedTexture, blink, kind) on it and
    // sets render info +0x48..4A = 255 (full bright); kind 0 sets +0x4C bit 0x80, kind 1 (things whose type +0xF6 is
    // 8 among thing types 3 and 4) +0x4D bit 0x01; the texture id goes in +0x77, the blink in +0x7B.
    // CRenderInfo_sub_59D4B0 turns them into mesh flag 0x200 (0x80) or 0x600 (0x01) with texture +0x77, only on
    // frames where blink is 0 or (uint16 +0x26) % blink == 0. CEngineAnimMesh (0x584FDD) then draws every material
    // a second time with that one texture (RedTexture kind 3: additive, unlit, no depth write); flag 0x400 also
    // does it for see-through materials. Low 4 bits = the texture, like OverrideTexture (0 = no layer this frame)
    enum HoverTint : uint8_t {
        HT_None = 0,
        HT_Blue = 1,  // one of the BlueTexture ids (not seen yet)
        HT_Red = 2,  // one of the RedTexture ids (the hover)
        HT_Other = 3,  // some other texture id
        HT_TextureMask = 0x0F,
        HT_AlsoSeeThrough = 0x10,  // mesh flag 0x400 (+0x4D bit 0x01): the layer covers see-through materials too
    };

    enum RoomFlags : uint8_t {
        RF_Destroyed = 1 << 0,  // CRoom +0x9A bit 0, set by CRoom::fun_4E9130: DK2 draws the room's destroyed pieces
        // v21: CRoom +0x80 (specialTileOffset) bit 0, set by MyRooms::calcSpecialTileOffset (0x4EF5E0) for the Guard
        // Room, Workshop and Casino. Their whole-tile floor piece goes on tiles where (x + y + this bit) is even
        // (MyMapElement::sub_454110, read 2026-11-13)
        RF_SpecialTileOffset = 1 << 1,
    };

    struct Tile {
        uint8_t terrain;  // MyMapElement::arr6DA4A8_idx, the terrain type (index into g_MyTerrainDataObj_arr)
        uint8_t light;  // TileLight
        uint16_t owner;  // MyMapElement::_playerIdFFF & 0xFFF
        uint16_t room;  // MyMapElement::_roomIdFFF & 0xFFF, 0 = no room
        uint8_t wallPanels;  // WallPanels; the panel bits are 0 for tiles that aren't in a room (v51: + WP_DigTagged)
        // v16: the terrain DK2 draws the tile as (index into g_MyTerrainDataObj_arr), the way CBridge::sub_43E320 picks
        // it: the tile's own terrain once seen, else 27 "Fog Of War" or 38 "Claim Scan" (both drawn as rock)
        uint8_t drawnTerrain;
    };
#pragma pack(pop)

    static_assert(sizeof(std::atomic<uint32_t>) == 4 && std::atomic<uint32_t>::is_always_lock_free);
    static_assert(offsetof(Header, magic) == 0);
    static_assert(offsetof(Header, version) == 4);
    static_assert(offsetof(Header, sequence) == 8);
    static_assert(offsetof(Header, frame) == 12);
    static_assert(offsetof(Header, timeMs) == 16);
    static_assert(offsetof(Header, flags) == 20);
    static_assert(offsetof(Header, pos) == 24);
    static_assert(offsetof(Header, rot) == 36);
    static_assert(offsetof(Header, focal) == 72);
    static_assert(offsetof(Header, viewWidth) == 76);
    static_assert(offsetof(Header, viewHeight) == 80);
    static_assert(offsetof(Header, worldPos) == 84);
    static_assert(offsetof(Header, zoom) == 96);
    static_assert(offsetof(Header, direction) == 100);
    static_assert(offsetof(Header, pad) == 102);
    static_assert(offsetof(Header, mapWidth) == 104);
    static_assert(offsetof(Header, mapHeight) == 108);
    static_assert(offsetof(Header, tilesVersion) == 112);
    static_assert(offsetof(Header, tilesState) == 116);
    static_assert(offsetof(Header, tilesSkipped) == 120);
    static_assert(offsetof(Header, pad2) == 124);
    static_assert(offsetof(Header, handValid) == 128);
    static_assert(offsetof(Header, handX) == 132);
    static_assert(offsetof(Header, handY) == 136);
    static_assert(offsetof(Header, handFineX) == 140);
    static_assert(offsetof(Header, handFineY) == 144);
    static_assert(offsetof(Header, handType) == 148);
    static_assert(offsetof(Header, viewLeftRight) == 152);
    static_assert(offsetof(Header, viewTopBottom) == 160);
    static_assert(offsetof(Header, viewCentre) == 168);
    static_assert(offsetof(Header, renderLeft) == 176);
    static_assert(offsetof(Header, renderTop) == 180);
    static_assert(offsetof(Header, sceneWidth) == 184);
    static_assert(offsetof(Header, sceneHeight) == 188);
    static_assert(offsetof(Header, lightsCount) == 192);
    static_assert(offsetof(Header, lightsInList) == 196);
    static_assert(offsetof(Header, lightsState) == 200);
    static_assert(offsetof(Header, ambient) == 204);
    static_assert(offsetof(Header, tileLightOtherColour) == 216);
    static_assert(offsetof(Header, bendVersion) == 224);
    static_assert(offsetof(Header, bendTiles) == 228);
    static_assert(offsetof(Header, bendState) == 232);
    static_assert(offsetof(Header, bendClamped) == 236);
    static_assert(offsetof(Header, objectsCount) == 240);
    static_assert(offsetof(Header, objectsTyped) == 244);
    static_assert(offsetof(Header, objectsState) == 248);
    static_assert(offsetof(Header, objectsMismatch) == 252);
    static_assert(offsetof(Header, goldPerTile) == 256);
    static_assert(offsetof(Header, goldPerTileHeart) == 260);
    static_assert(offsetof(Header, tickPercent256) == 264);
    static_assert(offsetof(Header, roomsCount) == 268);
    static_assert(offsetof(Header, roomsState) == 272);
    static_assert(offsetof(Header, creaturesCount) == 276);
    static_assert(offsetof(Header, creaturesState) == 280);
    static_assert(offsetof(Header, creaturesMismatch) == 284);
    static_assert(offsetof(Header, pointerSet) == 288);
    static_assert(offsetof(Header, pointerFrame) == 292);
    static_assert(offsetof(Header, pointerSlot) == 296);
    static_assert(offsetof(Header, cursorHoverIdx) == 300);
    static_assert(offsetof(Header, cursorHoldIdx) == 304);
    static_assert(offsetof(Header, cursorSpellIdx) == 308);
    static_assert(offsetof(Header, mouseX) == 312);
    static_assert(offsetof(Header, mouseY) == 316);
    static_assert(offsetof(Header, drawerMouseX) == 320);
    static_assert(offsetof(Header, drawerMouseY) == 324);
    static_assert(offsetof(Header, handThingsCount) == 328);
    static_assert(offsetof(Header, handTopTag) == 332);
    static_assert(offsetof(Header, handTopDrawn) == 334);
    static_assert(offsetof(Header, trapsCount) == 336);
    static_assert(offsetof(Header, trapsState) == 340);
    static_assert(offsetof(Header, trapsMismatch) == 344);
    static_assert(offsetof(Header, doorsCount) == 348);
    static_assert(offsetof(Header, doorsState) == 352);
    static_assert(offsetof(Header, tooltipShown) == 356);
    static_assert(offsetof(Header, tooltipLength) == 360);
    static_assert(offsetof(Header, tooltipTextPos) == 364);
    static_assert(offsetof(Header, tooltipBox) == 372);
    static_assert(offsetof(Header, tooltipDraws) == 388);
    static_assert(offsetof(Header, tooltipFontHeight) == 392);
    static_assert(offsetof(Header, moodIconsCount) == 396);
    static_assert(offsetof(Header, moodIconsDropped) == 400);
    static_assert(offsetof(Header, moodIconsUnknown) == 404);
    static_assert(offsetof(Header, handIconsCount) == 408);
    static_assert(offsetof(Header, handIconsDropped) == 412);
    static_assert(offsetof(Header, effectsCount) == 416);
    static_assert(offsetof(Header, effectsState) == 420);
    static_assert(offsetof(Header, effectPicturesCount) == 424);
    static_assert(offsetof(Header, effectsUnnamed) == 428);
    static_assert(offsetof(Header, selValid) == 432);
    static_assert(offsetof(Header, selRect) == 436);
    static_assert(offsetof(Header, selAllowed) == 452);
    static_assert(offsetof(Header, selHandMode) == 456);
    static_assert(offsetof(Header, selFlags) == 460);
    static_assert(offsetof(Header, hoverShown) == 464);
    static_assert(offsetof(Header, hoverTile) == 468);
    static_assert(offsetof(Header, hoverAllowed) == 476);
    static_assert(offsetof(Header, panelCount) == 480);
    static_assert(offsetof(Header, panelDropped) == 484);
    static_assert(offsetof(Header, panelNamesCount) == 488);
    static_assert(offsetof(Header, panelUnnamed) == 492);
    static_assert(offsetof(Header, panelNamesFull) == 496);
    static_assert(offsetof(Header, textViewsCount) == 500);
    static_assert(offsetof(Header, textViewsDropped) == 504);
    static_assert(offsetof(Header, textViewsNoPixels) == 508);
    static_assert(offsetof(Header, miniMapWidth) == 512);
    static_assert(offsetof(Header, miniMapHeight) == 516);
    static_assert(offsetof(Header, miniMapPixelOffset) == 520);
    static_assert(offsetof(Header, miniMapVersion) == 524);
    static_assert(offsetof(Header, miniMapSourceBits) == 528);
    static_assert(offsetof(Header, panelShapesCount) == 532);
    static_assert(offsetof(Header, panelShapesDropped) == 536);
    static_assert(offsetof(Header, panelShapesTooBig) == 540);
    static_assert(sizeof(Header) == 544);
    static_assert(offsetof(PanelShape, depth) == 4);
    static_assert(offsetof(PanelShape, colour) == 16);
    static_assert(offsetof(PanelShape, nameIndex) == 20);
    static_assert(offsetof(PanelShape, kind) == 22);
    static_assert(offsetof(PanelShape, site) == 23);
    static_assert(offsetof(PanelShape, cornerCount) == 24);
    static_assert(offsetof(PanelShape, triangleCount) == 25);
    static_assert(offsetof(PanelShape, corners) == 28);
    static_assert(offsetof(PanelShape, triangles) == 156);
    static_assert(sizeof(PanelShape) == 204);
    static_assert(offsetof(TextView, pixelOffset) == 16);
    static_assert(offsetof(TextView, version) == 20);
    static_assert(offsetof(TextView, layer) == 24);
    static_assert(offsetof(TextView, flags) == 25);
    static_assert(offsetof(TextView, name) == 28);
    static_assert(sizeof(TextView) == 68);
    static_assert(offsetof(PanelPicture, width) == 8);
    static_assert(offsetof(PanelPicture, colour) == 16);
    static_assert(offsetof(PanelPicture, riFlags) == 20);
    static_assert(offsetof(PanelPicture, layer) == 24);
    static_assert(offsetof(PanelPicture, kind) == 25);
    static_assert(offsetof(PanelPicture, nameIndex) == 26);
    static_assert(offsetof(PanelPicture, bridgeFlags) == 28);
    static_assert(sizeof(PanelPicture) == 32);
    static_assert(offsetof(Effect, id) == 12);
    static_assert(offsetof(Effect, parentId) == 14);
    static_assert(offsetof(Effect, kind) == 16);
    static_assert(offsetof(Effect, pictureIndex) == 17);
    static_assert(offsetof(Effect, renderFlags) == 18);
    static_assert(offsetof(Effect, renderFlags2) == 19);
    static_assert(offsetof(Effect, colour) == 20);
    static_assert(offsetof(Effect, widthScale) == 24);
    static_assert(offsetof(Effect, heightScale) == 28);
    static_assert(offsetof(Effect, pictureCounter) == 32);
    static_assert(offsetof(Effect, sceneIndex) == 34);
    static_assert(offsetof(Effect, life) == 36);
    static_assert(offsetof(Effect, pictureHandle) == 40);
    static_assert(offsetof(Effect, riFlags) == 44);
    static_assert(offsetof(Effect, animationId) == 45);
    static_assert(offsetof(Effect, angle) == 46);
    static_assert(offsetof(Effect, entrySize) == 48);
    static_assert(offsetof(Effect, endOffset) == 56);
    static_assert(offsetof(Effect, currentFrame) == 60);
    static_assert(offsetof(Effect, lastFrame) == 62);
    static_assert(sizeof(Effect) == 64);
    static_assert(sizeof(Header) <= c_handIconsOffset);
    static_assert(offsetof(HandIcon, widthScale) == 8);
    static_assert(offsetof(HandIcon, pictureHandle) == 16);
    static_assert(offsetof(HandIcon, tagId) == 20);
    static_assert(offsetof(HandIcon, kind) == 22);
    static_assert(offsetof(HandIcon, index) == 23);
    static_assert(offsetof(HandIcon, thingKind) == 24);
    static_assert(offsetof(HandIcon, typeId) == 25);
    static_assert(offsetof(HandIcon, drawMode) == 26);
    static_assert(offsetof(HandIcon, colour) == 28);
    static_assert(sizeof(HandIcon) == 32);
    static_assert(c_handIconsOffset + c_maxHandIcons * sizeof(HandIcon) <= c_tooltipTextOffset);
    static_assert(offsetof(MoodIcon, lastPos) == 12);
    static_assert(offsetof(MoodIcon, tagId) == 24);
    static_assert(offsetof(MoodIcon, thingKind) == 26);
    static_assert(offsetof(MoodIcon, drawKind) == 27);
    static_assert(offsetof(MoodIcon, set) == 28);
    static_assert(offsetof(MoodIcon, index) == 29);
    static_assert(offsetof(MoodIcon, site) == 30);
    static_assert(offsetof(MoodIcon, pieFlag) == 31);
    static_assert(offsetof(MoodIcon, colour) == 32);
    static_assert(offsetof(MoodIcon, widthScale) == 36);
    static_assert(offsetof(MoodIcon, heightScale) == 40);
    static_assert(offsetof(MoodIcon, entrySize) == 44);
    static_assert(offsetof(MoodIcon, pieFrom) == 52);
    static_assert(offsetof(MoodIcon, pieTo) == 54);
    static_assert(offsetof(MoodIcon, pictureCounter) == 56);
    static_assert(offsetof(MoodIcon, nameIndex) == 58);
    static_assert(sizeof(MoodIcon) == 60);
    static_assert(offsetof(Door, tagId) == 12);
    static_assert(offsetof(Door, owner) == 14);
    static_assert(offsetof(Door, direction) == 16);
    static_assert(offsetof(Door, typeId) == 18);
    static_assert(offsetof(Door, artSlot) == 19);
    static_assert(offsetof(Door, animationId) == 20);
    static_assert(offsetof(Door, doorDirection) == 21);
    static_assert(offsetof(Door, baseColour) == 22);
    static_assert(offsetof(Door, kind) == 25);
    static_assert(offsetof(Door, pictureCounter) == 26);
    static_assert(offsetof(Door, currentFrame) == 28);
    static_assert(offsetof(Door, lastFrame) == 32);
    static_assert(offsetof(Door, health) == 36);
    static_assert(offsetof(Door, widthScale) == 40);
    static_assert(offsetof(Door, heightScale) == 44);
    static_assert(offsetof(Door, tiltA) == 48);
    static_assert(offsetof(Door, tiltB) == 50);
    static_assert(offsetof(Door, drawOffset) == 52);
    static_assert(offsetof(Door, frameObjectTag) == 58);
    static_assert(offsetof(Door, keyLockedObjectTag) == 60);
    static_assert(offsetof(Door, renderFlags) == 62);
    static_assert(offsetof(Door, renderFlags2) == 63);
    static_assert(offsetof(Door, doorPosition) == 64);
    static_assert(offsetof(Door, doorOpen) == 68);
    static_assert(offsetof(Door, doorLock) == 72);
    static_assert(offsetof(Door, blueprint) == 76);
    static_assert(offsetof(Door, typeFlags) == 80);
    static_assert(offsetof(Door, overrideTexture) == 84);
    static_assert(offsetof(Door, hoverTint) == 85);
    static_assert(sizeof(Door) == 88);
    static_assert(offsetof(Trap, tagId) == 12);
    static_assert(offsetof(Trap, owner) == 14);
    static_assert(offsetof(Trap, direction) == 16);
    static_assert(offsetof(Trap, typeId) == 18);
    static_assert(offsetof(Trap, artSlot) == 19);
    static_assert(offsetof(Trap, animationId) == 20);
    static_assert(offsetof(Trap, trapFlags) == 21);
    static_assert(offsetof(Trap, baseColour) == 22);
    static_assert(offsetof(Trap, kind) == 25);
    static_assert(offsetof(Trap, pictureCounter) == 26);
    static_assert(offsetof(Trap, currentFrame) == 28);
    static_assert(offsetof(Trap, lastFrame) == 32);
    static_assert(offsetof(Trap, health) == 36);
    static_assert(offsetof(Trap, widthScale) == 40);
    static_assert(offsetof(Trap, heightScale) == 44);
    static_assert(offsetof(Trap, tiltA) == 48);
    static_assert(offsetof(Trap, tiltB) == 50);
    static_assert(offsetof(Trap, drawOffset) == 52);
    static_assert(offsetof(Trap, beingDisarmed) == 58);
    static_assert(offsetof(Trap, typeFlags) == 60);
    static_assert(offsetof(Trap, renderFlags) == 64);
    static_assert(offsetof(Trap, renderFlags2) == 65);
    static_assert(offsetof(Trap, overrideTexture) == 66);
    static_assert(offsetof(Trap, hoverTint) == 67);
    static_assert(sizeof(Trap) == 68);
    static_assert(offsetof(Creature, lastPos) == 12);
    static_assert(offsetof(Creature, tagId) == 24);
    static_assert(offsetof(Creature, owner) == 26);
    static_assert(offsetof(Creature, direction) == 28);
    static_assert(offsetof(Creature, lastDirection) == 30);
    static_assert(offsetof(Creature, kind) == 32);
    static_assert(offsetof(Creature, typeId) == 33);
    static_assert(offsetof(Creature, animationId) == 34);
    static_assert(offsetof(Creature, artSlot) == 35);
    static_assert(offsetof(Creature, currentFrame) == 36);
    static_assert(offsetof(Creature, lastFrame) == 40);
    static_assert(offsetof(Creature, stateFlags) == 44);
    static_assert(offsetof(Creature, stateFlags2) == 48);
    static_assert(offsetof(Creature, stateId) == 52);
    static_assert(offsetof(Creature, health) == 56);
    static_assert(offsetof(Creature, level) == 60);
    static_assert(offsetof(Creature, baseColour) == 61);
    static_assert(offsetof(Creature, textureBank) == 64);
    static_assert(offsetof(Creature, hoverTint) == 65);
    static_assert(offsetof(Creature, widthScale) == 68);
    static_assert(offsetof(Creature, heightScale) == 72);
    static_assert(offsetof(Creature, tiltA) == 76);
    static_assert(offsetof(Creature, tiltB) == 78);
    static_assert(offsetof(Creature, drawOffset) == 80);
    static_assert(offsetof(Creature, pictureCounter) == 86);
    static_assert(sizeof(Creature) == 88);
    static_assert(offsetof(Room, typeId) == 2);
    static_assert(offsetof(Room, flags) == 3);
    static_assert(offsetof(Room, orientation) == 4);
    static_assert(offsetof(Room, firstSlab) == 8);
    static_assert(offsetof(Room, owner) == 10);
    static_assert(offsetof(Room, doorTile) == 12);
    static_assert(sizeof(Room) == 16);
    static_assert(offsetof(Object, tagId) == 12);
    static_assert(offsetof(Object, owner) == 14);
    static_assert(offsetof(Object, direction) == 16);
    static_assert(offsetof(Object, typeId) == 18);
    static_assert(offsetof(Object, animationId) == 19);
    static_assert(offsetof(Object, flags) == 20);
    static_assert(offsetof(Object, stateId) == 24);
    static_assert(offsetof(Object, currentFrame) == 28);
    static_assert(offsetof(Object, mapWhoType) == 32);
    static_assert(offsetof(Object, hoverTint) == 34);
    static_assert(offsetof(Object, modelList) == 35);
    static_assert(offsetof(Object, floorHeight) == 36);
    static_assert(offsetof(Object, pictureCounter) == 38);
    static_assert(offsetof(Object, goldHeld) == 40);
    static_assert(offsetof(Object, baseColour) == 44);
    static_assert(offsetof(Object, artSlot) == 47);
    static_assert(offsetof(Object, lastFrame) == 48);
    static_assert(offsetof(Object, lastPos) == 52);
    static_assert(offsetof(Object, lastDirection) == 64);
    static_assert(offsetof(Object, tiltA) == 66);
    static_assert(offsetof(Object, widthScale) == 68);
    static_assert(offsetof(Object, heightScale) == 72);
    static_assert(offsetof(Object, drawOffset) == 76);
    static_assert(offsetof(Object, tiltB) == 82);
    static_assert(sizeof(Object) == 84);
    static_assert(sizeof(TileBend) == 128);
    static_assert(offsetof(TileBend, known) == 120);
    static_assert(sizeof(Tile) == 8);
    static_assert(offsetof(Tile, light) == 1);
    static_assert(offsetof(Tile, wallPanels) == 6);
    static_assert(offsetof(Tile, drawnTerrain) == 7);
    static_assert(offsetof(TerrainLight, height) == 8);
    static_assert(sizeof(TerrainLight) == 12);
    static_assert(offsetof(Light, colour) == 12);
    static_assert(offsetof(Light, baseColour) == 18);
    static_assert(offsetof(Light, radius) == 24);
    static_assert(offsetof(Light, flags) == 28);
    static_assert(offsetof(Light, strength) == 32);
    static_assert(offsetof(Light, moving) == 33);
    static_assert(offsetof(Light, meshFlags) == 34);
    static_assert(offsetof(Light, direction) == 36);
    static_assert(offsetof(Light, meshOffset) == 38);
    static_assert(offsetof(Light, linkTile) == 44);
    static_assert(sizeof(Light) == 48);
    static_assert(sizeof(Header) <= c_tooltipTextOffset);
    static_assert(c_tooltipTextOffset + c_maxTooltipText * sizeof(uint16_t) <= c_terrainFlagsOffset);
    static_assert(c_terrainFlagsOffset + 256 * sizeof(uint32_t) <= c_terrainLightsOffset);
    static_assert(c_terrainLightsOffset + 256 * sizeof(TerrainLight) <= c_tilesOffset);
    static_assert(c_tilesOffset + c_maxMapSide * c_maxMapSide * sizeof(Tile) <= c_effectsOffset);
    static_assert(c_effectsOffset + c_maxEffects * sizeof(Effect) <= c_effectPicturesOffset);
    static_assert(c_effectPicturesOffset + c_maxEffectPictures * c_effectPictureNameSize <= c_panelOffset);
    static_assert(c_panelOffset + c_maxPanelPictures * sizeof(PanelPicture) <= c_panelNamesOffset);
    static_assert(c_panelNamesOffset + c_maxPanelNames * c_panelNameSize <= c_textViewsOffset);
    static_assert(c_textViewsOffset + c_maxTextViews * sizeof(TextView) <= c_panelShapesOffset);
    static_assert(c_panelShapesOffset + c_maxPanelShapes * sizeof(PanelShape) <= c_creaturesOffset);
    static_assert(c_creaturesOffset + c_maxCreatures * sizeof(Creature) <= c_lightsOffset);
    static_assert(c_lightsOffset + c_maxLights * sizeof(Light) <= c_trapsOffset);
    static_assert(c_trapsOffset + c_maxTraps * sizeof(Trap) <= c_doorsOffset);
    static_assert(c_doorsOffset + c_maxDoors * sizeof(Door) <= c_objectsOffset);
    static_assert(c_objectsOffset + c_maxObjects * sizeof(Object) <= c_roomsOffset);
    static_assert(c_roomsOffset + c_maxRooms * sizeof(Room) <= c_moodIconsOffset);
    static_assert(c_moodIconsOffset + c_maxMoodIcons * sizeof(MoodIcon) <= c_handIconNamesOffset);
    static_assert(c_handIconNamesOffset + c_maxHandIcons * c_handIconNameSize <= c_moodIconNamesOffset);
    static_assert(c_moodIconNamesOffset + c_maxMoodIconNames * c_moodIconNameSize <= c_bendOffset);
    static_assert(c_bendOffset + c_maxBendTiles * sizeof(TileBend) <= c_textPixelsOffset);
    static_assert(c_textPixelsOffset + c_textPixelsSize <= c_mappingSize);

    // called once per frame from engine_drawScene. does nothing unless flame:unity-bridge is set
    void write_frame();

    // called once at startup (flame_main): redirects DK2's call that draws the thing in the hand through a counter
    // (Header::handTopDrawn). does nothing unless flame:unity-bridge is set
    void init();

    // v38: called by CDefaultPlayerInterface::sub_42CEE0 (Flame's copy) whenever DK2 puts a text view on the screen.
    // keeps the world tooltip's text and place for the next frame; v54: and a copy of every view's pixels (TextView).
    // layer = sub_42CEE0's last argument. does nothing unless the bridge is open
    void onViewDrawn(void *playerInterface, void *view, int x, int y, int layer);

}

#endif //FLAME_UNITY_BRIDGE_H
