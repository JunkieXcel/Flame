//
// Created by Alex on 29.10.2026.
//

#include "unity_bridge.h"
#include <Windows.h>
#include <cmath>
#include <cstring>
#include <new>
#include <unordered_map>
#include <vector>
#include "dk2/CBridge.h"
#include "dk2/CCamera.h"
#include "dk2/CDefaultPlayerInterface.h"
#include "dk2/CLight.h"
#include "dk2/CWorld.h"
#include "dk2/MyCESurfHandle.h"
#include "dk2/MyCESurfScale.h"
#include "dk2/MyScaledSurface.h"
#include "dk2/MyStringHashMap_MyCESurfHandle_entry.h"
#include "dk2/NewObj571B3B.h"
#include "dk2/engine/CWorldEntry.h"
#include "dk2/entities/CObject.h"
#include "dk2/entities/CCreature.h"
#include "dk2/entities/CDeadBody.h"
#include "dk2/entities/CTrap.h"
#include "dk2/entities/data/MyTrapDataObj.h"
#include "dk2/entities/CDoor.h"
#include "dk2/entities/data/MyDoorDataObj.h"
#include "dk2/entities/data/MyCreatureDataObj.h"
#include "dk2/RtGuiView.h"
#include "patches/big_resolution_fix/expand_surf_idx_array.h"
#include "patches/gui_upload_once.h"
#include "dk2/CState.h"
#include "dk2/entities/CRoom.h"
#include "dk2/world/map/MyMapElement.h"
#include "dk2/entities/data/MyTerrainDataObj.h"
#include "dk2/utils/MyCameraState.h"
#include "dk2/text/textmap/font/MyTextFont.h"
#include "dk2_globals.h"
#include "dk2_functions.h"
#include "patches/logging.h"
#include <tools/flame_config.h>

flame_config::define_flame_option<bool> o_unityBridge(
    "flame:unity-bridge", flame_config::OG_Config,
    "Write the 3D camera into the shared memory \"Local\\FlameUnityBridge\" every frame,\n"
    "for the Unity project in D:\\Dev\\DK2-Unity to follow",
    false
);

namespace {

    HANDLE g_mapping = NULL;
    patch::unity_bridge::Header *g_header = nullptr;
    DWORD g_retryAt = 0;  // v54: GetTickCount when to try opening the mapping again after a failure (0 = now)

    // what was last written to the block, to write the tiles again only when they change
    std::vector<patch::unity_bridge::Tile> g_writtenTiles;
    uint32_t g_writtenFlags[256] = {};
    patch::unity_bridge::TerrainLight g_writtenTerrainLights[256] = {};
    int g_writtenWidth = 0;
    int g_writtenHeight = 0;
    // built every frame, then compared with the above
    std::vector<patch::unity_bridge::Tile> g_tiles;
    uint32_t g_flags[256] = {};
    patch::unity_bridge::TerrainLight g_terrainLights[256] = {};

    // the bent tile shapes, kept between frames: the engine's cache only holds the tiles drawn in the last frame
    // (NewObj571B3B_sub_576010 frees the others every frame), so a tile keeps its last known points here until the
    // engine builds them again. Reset when the level ends or the map size changes
    std::vector<patch::unity_bridge::TileBend> g_bend;
    int g_bendWidth = 0;
    int g_bendHeight = 0;

    // v33: DK2 draws the thing in the hand with CDefaultPlayerInterface::sub_40D670(x, y), called once, from
    // sub_40CAE0 at 0x40CBCA, only when its conditions hold (Research\Keeper-Hand.md). That call is redirected
    // through handDrawHook, which counts and then calls the original unchanged
    const uintptr_t c_handDrawSite = 0x40CBCA;
    const uintptr_t c_handDrawOriginal = 0x40D670;
    typedef dk2::CTag *(__thiscall *HandDrawFn)(void *self, int x, int y);
    uint32_t g_handDrawCalls = 0;  // since the last frame was written

    // __fastcall: ecx = this, edx unused, x and y on the stack, cleaned by the callee like the original's ret 8
    dk2::CTag *__fastcall handDrawHook(void *self, void *, int x, int y) {
        g_handDrawCalls++;
        return ((HandDrawFn) c_handDrawOriginal)(self, x, y);
    }

    // points one E8 call at hook, if it still calls target (as the diag branches do)
    bool redirectCall(uintptr_t site, uintptr_t target, void *hook) {
        uint8_t *p = (uint8_t *) site;
        if (p[0] != 0xE8 || (uintptr_t) (site + 5 + *(int32_t *) (p + 1)) != target) {
            patch::log::err("unity-bridge: call site %08X not as expected, left alone", (unsigned) site);
            return false;
        }
        DWORD old;
        if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) {
            patch::log::err("unity-bridge: VirtualProtect failed %d", GetLastError());
            return false;
        }
        *(int32_t *) (p + 1) = (int32_t) ((uintptr_t) hook - (site + 5));
        VirtualProtect(p, 5, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 5);
        return true;
    }
    bool g_bendDirty = false;  // g_bend differs from the block

    // v38: the world tooltip (Header::tooltipShown). CDefaultPlayerInterface::sub_42E590 draws the box with
    // sub_411D00 (its one call at 0x42E933 is redirected through tooltipBoxHook), then the text view _tooltip with
    // sub_42CEE0, which Flame replaces and which calls onViewDrawn. Tooltip id +0x48FB == -1 = the world tooltip,
    // built in g_wchar_buf; any other id is a panel button's help text (left out)
    const uintptr_t c_tooltipBoxSite = 0x42E933;
    const uintptr_t c_tooltipBoxOriginal = 0x411D00;
    typedef void (__thiscall *TooltipBoxFn)(void *self, int a, int b, int c, int d, uint8_t e);
    uint32_t g_tooltipDraws = 0;  // since the last frame was written
    uint32_t g_tooltipLength = 0;
    uint16_t g_tooltipText[patch::unity_bridge::c_maxTooltipText] = {};
    int32_t g_tooltipTextPos[2] = {};
    int32_t g_tooltipBox[4] = {};
    int32_t g_pendingBox[4] = {};  // the last world tooltip box, taken over when its text is drawn
    int g_worldTooltipBoxDepth = 0;  // v52: > 0 while sub_411D00 draws the world tooltip's box (PF_WorldTooltipBox)

    bool isWorldTooltip(const void *playerInterface) {
        return *(const int32_t *) ((const char *) playerInterface + 0x48FB) == -1;
    }

    // __fastcall: ecx = this, edx unused, five numbers on the stack (the byte pushed as 4 bytes), cleaned by the
    // callee like the original's ret 0x14
    void __fastcall tooltipBoxHook(void *self, void *, int a, int b, int c, int d, uint8_t e) {
        bool world = g_header && isWorldTooltip(self);
        if (world) {
            g_pendingBox[0] = a;
            g_pendingBox[1] = b;
            g_pendingBox[2] = c;
            g_pendingBox[3] = d;
            g_worldTooltipBoxDepth++;
        }
        ((TooltipBoxFn) c_tooltipBoxOriginal)(self, a, b, c, d, e);
        if (world) g_worldTooltipBoxDepth--;
    }

    // the tile's steady light, decided the way CBridge::sub_441CD0 does
    uint8_t tileLight(dk2::MyMapElement &e, int x, int y) {
        using namespace patch::unity_bridge;
        dk2::MyTerrainDataObj *terrain = nullptr;
        if (!e.sub_452DC0(x, y, &terrain) || !terrain) return 0;
        // sub_452DC0 may hand back another terrain than the tile's own (Claim Scan): find its index
        int idx = e.arr6DA4A8_idx;
        if (dk2::g_MyTerrainDataObj_arr[idx] != terrain) {
            idx = -1;
            for (int i = 0; i < 128; ++i) {
                if (dk2::g_MyTerrainDataObj_arr[i] == terrain) { idx = i; break; }
            }
            if (idx < 0) return 0;
        }
        uint8_t light = (uint8_t) (idx & TL_TerrainMask);
        // sub_441CD0: map element byte +9 bit 0x20 clear, +0xB bit 0x40 set, terrain f185 == 0
        bool bit9 = (((uint16_t) e._playerIdFFF >> 8) & 0x20) != 0;
        bool bitB = (e.flags_and_burnLevel & 0x40) != 0;
        if (!bit9 && bitB && terrain->f185 == 0) light |= TL_OtherColour;
        return light;
    }

    // the index of a terrain in g_MyTerrainDataObj_arr, or -1
    int terrainIndex(dk2::MyTerrainDataObj *terrain) {
        if (!terrain) return -1;
        for (int i = 0; i < 128; ++i) {
            if (dk2::g_MyTerrainDataObj_arr[i] == terrain) return i;
        }
        return -1;
    }

    // the terrain DK2 draws the tile as, decided the way CBridge::sub_43E320 does (src/dk2/CBridge.cpp): a tile not
    // yet seen (map element bit 0x2000 clear), outside a reveal area and with the camera not in mode 2/10/11 is drawn
    // as "Claim Scan" (38) if +0xB bit 0x40 is set and its own terrain lacks flag 0x1000000, else as "Fog Of War" (27).
    // fogTerrain / scanTerrain: the indices of those two terrains (-1 if unknown); cameraReveals: CCamera_sub_44DB70
    // whether DK2 draws the tile normally (fun_43C310 0x43CA72..0x43CA9F, sub_43E320): seen (map element bit 0x2000),
    // or the camera shows everything (CCamera_sub_44DB70), or the tile is in a temporary reveal area
    bool shownNormally(dk2::MyMapElement &e, int x, int y, bool cameraReveals) {
        if ((e._playerIdFFF & 0x2000) != 0 || cameraReveals) return true;
        // CBridge vtable +0xDC (v_fDC) = 441B00, called directly
        return dk2::CBridge_instance.fun_441B00(x, y) != 0;
    }

    uint8_t drawnTerrain(dk2::MyMapElement &e, int x, int y, int fogTerrain, int scanTerrain, bool cameraReveals) {
        uint8_t own = e.arr6DA4A8_idx;
        if (shownNormally(e, x, y, cameraReveals)) return own;
        if ((e.flags_and_burnLevel & 0x40) != 0) {
            dk2::MyTerrainDataObj *terrain = dk2::g_MyTerrainDataObj_arr[own];
            if (terrain && (terrain->_flags & 0x1000000) != 0) return own;
            return scanTerrain >= 0 ? (uint8_t) scanTerrain : own;
        }
        return fogTerrain >= 0 ? (uint8_t) fogTerrain : own;
    }

    // which full wall panels of a room tile use the second panel piece, the way CBridge::sub_444F10 picks them
    uint8_t wallPanels(dk2::MyMapElement &e, int x, int y) {
        using namespace patch::unity_bridge;
        if ((e._roomIdFFF & 0xFFF) == 0) return 0;
        dk2::CRoom *room = e.getRoom();  // a lookup in the game's object table, may be null
        if (!room) return 0;
        uint8_t panels = 0;
        int alignX = room->roomWallAlignmentMapX;
        int alignY = room->roomWallAlignmentMapY;
        if (alignX >= 0 && ((x + alignX) & 1) == 0) panels |= WP_NorthSouth;
        if (alignY >= 0 && ((y + alignY) & 1) == 1) panels |= WP_EastWest;
        return panels;
    }

    // reads the map into g_tiles / g_flags. TS_Exported if the map looked whole and consistent
    patch::unity_bridge::TilesState readMap(bool inLevel, int &width, int &height) {
        using namespace patch::unity_bridge;
        width = height = 0;
        if (!inLevel) return TS_NotInLevel;
        dk2::CWorld *world = dk2::g_pCWorld;
        if (!world) return TS_NoWorld;
        dk2::CMap &map = world->cmap;
        if (!map.opened) return TS_MapNotOpened;
        if (map.world != world) return TS_WorldMismatch;
        // read once: the checks and the copy below use the same values
        int w = map.width;
        int h = map.height;
        dk2::MyMapElement *elements = map.mapElements;
        if (w <= 0 || h <= 0 || w > c_maxMapSide || h > c_maxMapSide) return TS_BadSize;
        if (!elements) return TS_NoTiles;

        // the two terrains unseen tiles are drawn as, looked up the way sub_43E320 does
        int fogTerrain = terrainIndex(world->v_f70_508DD0_getTerrainDataObj(27));
        int scanTerrain = terrainIndex(world->v_f70_508DD0_getTerrainDataObj(38));
        bool cameraReveals = dk2::CCamera_sub_44DB70(dk2::CBridge_instance.camera._mode) != 0;
        // the CBridge +0x326 grid (see readEffectTiles): bit 0x2000 of a tile's word = drawn as marked for digging.
        // Only used when its size matches the map
        const uint32_t *grid = dk2::CBridge_instance.dword_arr_x4_objStart;
        auto *gridWords = (const uint16_t *) grid[1];
        if (gridWords && ((int) grid[2] != w || (int) grid[3] != h)) gridWords = nullptr;
        // v58: the drag fill. The tile mesh builder CBridge::sub_43E860 (0x43FC5F..0x43FCD1, read 2026-12-15) also
        // draws a tile as tagged while it is inside the CBridge +0x10 rectangle (the drag / hand selection box) and
        // either the terrain it is drawn as has flag 0x8, or its grid word has bit 0x8000 (not decoded) and its owner
        // is not the local player (CWorld::getMEPlayerTagId). Room tiles never get here (sub_43E320 sends terrains
        // with flag 0x10 to sub_443610). Same look as the dig tag; sent as its own bit so Unity can tell them apart
        const int32_t *dragRect = (const int32_t *) ((const uint8_t *) &dk2::CBridge_instance + 0x10);
        int dragX1 = dragRect[0], dragY1 = dragRect[1], dragX2 = dragRect[2], dragY2 = dragRect[3];
        uint16_t localPlayer = world->v_getMEPlayerTagId();

        g_tiles.resize((size_t) w * h);
        for (int i = 0; i < w * h; ++i) {
            dk2::MyMapElement &e = elements[i];
            Tile &t = g_tiles[i];
            t.terrain = e.arr6DA4A8_idx;
            t.light = tileLight(e, i % w, i / w);
            t.owner = (uint16_t) (e._playerIdFFF & 0xFFF);
            t.room = (uint16_t) (e._roomIdFFF & 0xFFF);
            t.wallPanels = wallPanels(e, i % w, i / w);
            if (gridWords && (gridWords[i] & 0x2000) != 0) t.wallPanels |= WP_DigTagged;
            t.drawnTerrain = drawnTerrain(e, i % w, i / w, fogTerrain, scanTerrain, cameraReveals);
            int x = i % w, y = i / w;
            if (x >= dragX1 && x < dragX2 && y >= dragY1 && y < dragY2) {
                dk2::MyTerrainDataObj *drawn = dk2::g_MyTerrainDataObj_arr[t.drawnTerrain];
                if (drawn && (drawn->_flags & 0x10) == 0) {
                    bool lit = (drawn->_flags & 0x8) != 0;
                    if (!lit && gridWords && (gridWords[i] & 0x8000) != 0 && t.owner != localPlayer) lit = true;
                    if (lit) t.wallPanels |= WP_DragTagged;
                }
            }
            // CBridge::fun_43C310 (0x43CB44) skips sub_441CD0, the tile light, for a tile that is neither seen, revealed
            // nor shown by the camera and has no +0xB bit 0x40 - exactly the tiles drawn as "Fog Of War"
            if (fogTerrain >= 0 && t.drawnTerrain == fogTerrain && t.terrain != fogTerrain) t.light = 0;
        }
        for (int i = 0; i < 256; ++i) {
            dk2::MyTerrainDataObj *terrain = dk2::g_MyTerrainDataObj_arr[i];
            g_flags[i] = terrain ? (uint32_t) terrain->_flags : 0;
            TerrainLight &l = g_terrainLights[i];
            l = {};
            if (terrain) {
                l.colour[0] = terrain->f1AF;
                l.colour[1] = terrain->f1B1;
                l.colour[2] = terrain->f1B3;
                l.height = terrain->f1BF;
            }
        }
        width = w;
        height = h;
        return TS_Exported;
    }

    // called between the odd and even sequence, like the camera
    void writeTiles(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        int width, height;
        TilesState state = readMap(inLevel, width, height);
        h.tilesState = state;
        if (state != TS_Exported && state != TS_NotInLevel) {
            // something looked inconsistent: keep the last whole map rather than export part of one
            h.tilesSkipped++;
            return;
        }
        size_t count = (size_t) width * height;
        bool same = width == g_writtenWidth && height == g_writtenHeight
                    && memcmp(g_flags, g_writtenFlags, sizeof(g_flags)) == 0
                    && memcmp(g_terrainLights, g_writtenTerrainLights, sizeof(g_terrainLights)) == 0
                    && (count == 0 || memcmp(g_tiles.data(), g_writtenTiles.data(), count * sizeof(Tile)) == 0);
        if (same) return;

        auto *base = (uint8_t *) &h;
        if (count) {
            memcpy(base + c_tilesOffset, g_tiles.data(), count * sizeof(Tile));
            memcpy(base + c_terrainFlagsOffset, g_flags, sizeof(g_flags));
            memcpy(base + c_terrainLightsOffset, g_terrainLights, sizeof(g_terrainLights));
            g_writtenTiles.assign(g_tiles.begin(), g_tiles.begin() + (ptrdiff_t) count);
            memcpy(g_writtenFlags, g_flags, sizeof(g_flags));
            memcpy(g_writtenTerrainLights, g_terrainLights, sizeof(g_terrainLights));
        } else {
            g_writtenTiles.clear();
        }
        g_writtenWidth = width;
        g_writtenHeight = height;
        h.mapWidth = width;
        h.mapHeight = height;
        h.tilesVersion++;
    }

    // the moves of one tile's 20 control points away from their regular places. false if the engine hasn't built them
    bool readBend(dk2::NewObj571B3B &o, int x, int y, patch::unity_bridge::TileBend &out, uint32_t &clamped) {
        if (!o.ptr3C) return false;
        auto *p = (const float *) o.ptr3C;  // Vec3f[20]
        out = {};
        out.known = 1;
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 2; ++j) {
                for (int k = 0; k < 5; ++k) {
                    int point = (2 * i + j) * 5 + k;
                    float regular[3] = {(float) x + 0.5f * (float) i, (float) y + 0.5f * (float) j, -2.5f + 0.5f * (float) k};
                    for (int c = 0; c < 3; ++c) {
                        float move = std::round((p[point * 3 + c] - regular[c]) * 4096.0f);
                        if (!(move >= -32768.0f && move <= 32767.0f)) {  // also catches NaN
                            clamped++;
                            move = move > 0 ? 32767.0f : -32768.0f;
                        }
                        out.move[point][c] = (int16_t) move;
                    }
                }
            }
        }
        return true;
    }

    // copies the bent tile shapes from the engine's tile cache. called between the odd and even sequence, after
    // writeTiles (it uses the exported map size)
    void writeBend(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.bendClamped = 0;
        int w = g_writtenWidth;
        int hh = g_writtenHeight;
        BendState state = !inLevel ? BS_NotInLevel
                        : (w <= 0 || hh <= 0) ? BS_NoMap
                        : (size_t) w * hh > c_maxBendTiles ? BS_MapTooBig
                        : BS_Exported;
        h.bendState = state;
        if (state != BS_Exported) {
            if (!g_bend.empty() || h.bendTiles != 0) {
                g_bend.clear();
                g_bendWidth = g_bendHeight = 0;
                h.bendTiles = 0;
                h.bendVersion++;
            }
            return;
        }
        if (w != g_bendWidth || hh != g_bendHeight || g_bend.empty()) {
            g_bend.assign((size_t) w * hh, TileBend{});
            g_bendWidth = w;
            g_bendHeight = hh;
            g_bendDirty = true;
        }
        // the cache: 64 x 64 chains, [x & 63][y & 63] (NewObj571B3B_add), linked by +0x14. Every entry in it is
        // live: the engine unlinks an entry before freeing it (NewObj571B3B_sub_576010, NewObj571B3B_clear), and
        // sets ptr3C to 0 when it frees the points (sub_571DA0, freeSmthInLoc/Area). NewObj571B3B::f4 is not a
        // level: it is g_ddSceneSessionId, which onDdSceneInitialized adds 1 to every drawn frame
        uint32_t clamped = 0;
        uint32_t steps = 0;
        TileBend bend;
        // read by address: the header's [64][64] declaration doesn't link (the export is typed differently)
        auto *table = (dk2::NewObj571B3B *const *) 0x760B90;  // g_NewObj571B3B_hashTable
        for (int slot = 0; slot < 64 * 64; ++slot) {
            for (dk2::NewObj571B3B *o = table[slot]; o; o = o->prev) {
                if (++steps > c_maxListWalk) goto walked;  // a broken chain: keep what we have
                int x = o->a2;
                int y = o->a3;
                if (x < 0 || y < 0 || x >= w || y >= hh) continue;
                if (!readBend(*o, x, y, bend, clamped)) continue;
                TileBend &dst = g_bend[(size_t) y * w + x];
                if (memcmp(&dst, &bend, sizeof(TileBend)) != 0) {
                    dst = bend;
                    g_bendDirty = true;
                }
            }
        }
        walked:
        h.bendClamped = clamped;
        if (!g_bendDirty) return;
        memcpy((uint8_t *) &h + c_bendOffset, g_bend.data(), g_bend.size() * sizeof(TileBend));
        uint32_t known = 0;
        for (const TileBend &b : g_bend) known += b.known;
        h.bendTiles = known;
        h.bendVersion++;
        g_bendDirty = false;
    }

    // copies the game's light list. called between the odd and even sequence, like the camera
    // the "moving" field the engine checks at +0xE4 (CBridge::createMeshes 43CF7E, CBridge::fun_43C310 43C6DA)
    static_assert(offsetof(dk2::CBridgeThing, field_E0) == 0xE4);

    // which tile's effect list each scene effect is linked into: CBridge +0x326 is a grid (dword 1 = uint16_t heads,
    // 2 = width, 3 = height, read by sub_4435E0) of sceneEffects indices (& 0x1FFF), chained through CBridgeThing +6
    // (fun_43C310 0x43CAA4..0x43CB42). Value = y * width + x of the map, or absent
    std::unordered_map<const void *, int> g_effectTile;

    // fills g_effectTile; false if the grid or map doesn't look usable (then no light gets a tile)
    bool readEffectTiles(int &mapWidth, int &mapHeight) {
        g_effectTile.clear();
        mapWidth = mapHeight = 0;
        dk2::CWorld *world = dk2::g_pCWorld;
        if (!world || !world->cmap.opened || !world->cmap.mapElements) return false;
        int w = world->cmap.width, h = world->cmap.height;
        const uint32_t *grid = dk2::CBridge_instance.dword_arr_x4_objStart;
        auto *heads = (const uint16_t *) grid[1];
        if (!heads || (int) grid[2] != w || (int) grid[3] != h) return false;
        for (int i = 0; i < w * h; ++i) {
            uint16_t index = heads[i] & 0x1FFF;
            for (int steps = 0; index != 0 && steps < 4096; ++steps) {
                dk2::CBridgeThing *thing = dk2::sceneEffects[index];
                if (!thing) break;
                g_effectTile[thing] = i;
                index = (uint16_t) thing->field_2;  // +6: the next effect on the same tile
            }
        }
        mapWidth = w;
        mapHeight = h;
        return true;
    }

    void writeLights(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.lightsCount = 0;
        h.lightsInList = 0;
        if (!inLevel) {
            h.lightsState = LS_NotInLevel;
            return;
        }
        int linkWidth = 0, linkHeight = 0;
        bool linked = readEffectTiles(linkWidth, linkHeight);
        dk2::MyMapElement *elements = linked ? dk2::g_pCWorld->cmap.mapElements : nullptr;
        bool cameraReveals = dk2::CCamera_sub_44DB70(dk2::CBridge_instance.camera._mode) != 0;
        auto *out = (Light *) ((uint8_t *) &h + c_lightsOffset);
        uint32_t count = 0;
        uint32_t inList = 0;
        for (dk2::CLight *light = dk2::CBridge_instance.light_list; light; light = light->f13c_next) {
            if (++inList > c_maxListWalk) {
                h.lightsState = LS_TooLong;
                return;
            }
            if (count >= c_maxLights) continue;  // keep counting the rest
            Light &l = out[count++];
            l.pos[0] = light->fD2_pos.x;
            l.pos[1] = light->fD2_pos.y;
            l.pos[2] = light->fD2_pos.z;
            l.colour[0] = light->word_111;
            l.colour[1] = light->word_113;
            l.colour[2] = light->word_115;
            l.baseColour[0] = light->word_11f;
            l.baseColour[1] = light->word_121;
            l.baseColour[2] = light->word_123;
            l.radius = (uint32_t) light->dword_117;
            l.flags = (uint32_t) light->dword_134;
            l.strength = (uint8_t) light->eos;  // a char in the header, but the engine reads it unsigned
            l.moving = light->field_E0 != 0 ? 1 : 0;  // the field at +0xE4 (the header's names are 4 lower)
            const dk2::CRenderInfo &ri = light->renderInfo;
            uint8_t meshFlags = 0;
            if (ri.pWorldEntry) {
                meshFlags |= LM_HasMesh;
                if (ri.pWorldEntry->u.weB_flags & 1) meshFlags |= LM_Flame;
            }
            if (ri._flags2 & 1) meshFlags |= LM_Drawn;
            l.linkTile[0] = l.linkTile[1] = -1;
            if (linked) {
                auto found = g_effectTile.find(static_cast<dk2::CBridgeThing *>(light));
                if (found != g_effectTile.end()) {
                    int x = found->second % linkWidth, y = found->second / linkWidth;
                    l.linkTile[0] = (int16_t) x;
                    l.linkTile[1] = (int16_t) y;
                    if (!shownNormally(elements[found->second], x, y, cameraReveals)) meshFlags |= LM_UnseenTile;
                }
            }
            l.meshFlags = meshFlags;
            l.direction = light->fDE_angle;
            l.meshOffset[0] = ri.f51;
            l.meshOffset[1] = ri.f53;
            l.meshOffset[2] = ri.f55;
        }
        h.lightsCount = count;
        h.lightsInList = inList;
        h.lightsState = LS_Exported;
    }

    uint8_t thingHoverTint(const dk2::CThing *t, const dk2::CRenderInfo &ri, uint8_t baseColour[3]);  // v50, below

    // v34: CRenderInfo +0x34 (_randVal2), the counter that picks the picture of a several-picture material, 0..4096
    // (CRenderInfo::sub_4B4550 wraps it at +0x3C = 0x1000). Clamped so it fits the bridge's 16 bits
    uint16_t pictureCounterOf(const dk2::CRenderInfo &ri) {
        static_assert(offsetof(dk2::CRenderInfo, _randVal2) == 0x34);
        int v = ri._randVal2;
        return (uint16_t) (v < 0 ? 0 : v > 0x1000 ? 0x1000 : v);
    }

    // v28: which of the object type's 8 models (27-byte CWorldEntry records of MyObjectDataObj) the engine draws now,
    // 0..7; 255 = none or not one of them. See Object::artSlot
    static_assert(sizeof(dk2::CWorldEntry) == 27);
    static_assert(offsetof(dk2::CObject, typeObj) == 0x12D);
    static_assert(offsetof(dk2::CRenderInfo, pWorldEntry) == 0x28);
    uint8_t objectArtSlot(const dk2::CObject *o) {
        if (!o->typeObj || !o->renderInfo.pWorldEntry) return 255;
        intptr_t diff = (intptr_t) o->renderInfo.pWorldEntry - (intptr_t) o->typeObj;
        if (diff < 0 || diff % 27 != 0 || diff / 27 >= 8) return 255;
        return (uint8_t) (diff / 27);
    }

    // v57: the front end's map table objects draw models from lists outside their object type (read 2026-12-15,
    // Research\Front-End-3D.md): HeroGateFrontEnd_cpp_4DEF30 / CFrontEndComponent::sub_5357F0 point CRenderInfo +0x28
    // into one of these. Returns the list (ModelList) and the model's number in it, or false if none matches
    struct ModelListPlace {
        uintptr_t first;  // the list's first 27-byte CWorldEntry record
        uint32_t count;
        uint8_t list;
    };
    bool objectOtherModel(const dk2::CObject *o, uint8_t &list, uint8_t &index) {
        const uintptr_t entry = (uintptr_t) o->renderInfo.pWorldEntry;
        if (!entry) return false;
        const uintptr_t world = (uintptr_t) dk2::g_CWorld_ptr;
        const uintptr_t frontEnd = (uintptr_t) &dk2::CFrontEndComponent_instance;
        const ModelListPlace places[] = {
            {world ? world + 0x9F24 : 0, 30, patch::unity_bridge::ML_CampaignMap},  // CWorld::fun_4DFAA0
            {world ? world + 0xA26A : 0, 7, patch::unity_bridge::ML_MultiplayerMap},  // same
            {frontEnd + 0x5CF2, 24, patch::unity_bridge::ML_MapArrows},  // CFrontEndComponent::sub_535950
        };
        for (const ModelListPlace &p : places) {
            if (!p.first || entry < p.first) continue;
            uintptr_t diff = entry - p.first;
            if (diff % 27 != 0 || diff / 27 >= p.count) continue;
            list = p.list;
            index = (uint8_t) (diff / 27);
            return true;
        }
        return false;
    }

    // copies every object in the game's thing table. called between the odd and even sequence, like the camera
    void writeObjects(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.objectsCount = 0;
        h.objectsTyped = 0;
        h.objectsMismatch = 0;
        if (!inLevel) {
            h.objectsState = OS_NotInLevel;
            return;
        }
        auto *out = (Object *) ((uint8_t *) &h + c_objectsOffset);
        uint32_t count = 0;
        uint32_t typed = 0;
        uint32_t mismatch = 0;
        // the table also holds players, rooms and other tags that aren't things: only CObjects are read,
        // recognised by their vtable (nothing derives from CObject). Slot 0 is never used
        for (int tag = 1; tag < 4096; ++tag) {
            if (!dk2::sceneObjectsPresent[tag]) continue;
            dk2::CTag *t = dk2::sceneObjects[tag];
            if (!t) continue;
            if (t->getVtbl() != dk2::CObject::vftable) continue;
            auto *o = (dk2::CObject *) t;
            if (o->fE_type == 2) typed++;
            else mismatch++;
            if (count >= c_maxObjects) continue;
            Object &r = out[count++];
            r.pos[0] = o->f16_pos.x;
            r.pos[1] = o->f16_pos.y;
            r.pos[2] = o->f16_pos.z;
            r.tagId = o->f0_tagId;
            r.owner = o->f24_playerId;
            r.direction = o->fF0_direction;
            r.typeId = o->typeId;
            r.animationId = o->renderInfo.animationId;
            r.flags = o->flags;
            r.stateId = o->stateId;
            r.currentFrame = o->renderInfo.currentFrame;
            r.mapWhoType = (uint16_t) (o->f12_mapWhoType > 0xFFFF ? 0xFFFF : o->f12_mapWhoType);
            r.modelList = ML_ObjectType;
            r.floorHeight = o->f22_floorHeight;
            r.pictureCounter = pictureCounterOf(o->renderInfo);
            r.goldHeld = (o->typeId >= 1 && o->typeId <= 3) ? o->unionData.l40_gold.goldHeld : 0;
            r.baseColour[0] = (uint8_t) o->renderInfo.x48;
            r.baseColour[1] = (uint8_t) o->renderInfo.y49;
            r.baseColour[2] = (uint8_t) o->renderInfo.z4A;
            r.hoverTint = thingHoverTint(o, o->renderInfo, r.baseColour);  // after baseColour: may set it
            r.artSlot = objectArtSlot(o);
            // v57: only when the type's own models don't match, so ordinary objects are sent exactly as before
            uint8_t list, index;
            if (r.artSlot == 255 && objectOtherModel(o, list, index)) {
                r.modelList = list;
                r.artSlot = index;
            }
            if (o->renderInfo._flags2 & 1) r.modelList |= ML_Shown;
            r.lastFrame = o->renderInfo.lastFrame;
            r.lastPos[0] = o->lastPosition.x;
            r.lastPos[1] = o->lastPosition.y;
            r.lastPos[2] = o->lastPosition.z;
            r.lastDirection = o->lastAngle;
            r.tiltA = (uint16_t) o->renderInfo.f20;
            r.widthScale = o->renderInfo._widthScale;
            r.heightScale = o->renderInfo._heightScale;
            r.drawOffset[0] = o->renderInfo.f51;
            r.drawOffset[1] = o->renderInfo.f53;
            r.drawOffset[2] = o->renderInfo.f55;
            r.tiltB = o->renderInfo.f24;
        }
        h.objectsCount = count;
        h.objectsTyped = typed;
        h.objectsMismatch = mismatch;
        h.objectsState = OS_Exported;
    }

    // the CRoom fields the room table reads (offsets read in DKII.EXE 2026-11-10)
    static_assert(offsetof(dk2::CRoom, typeId) == 0x18);
    static_assert(offsetof(dk2::CRoom, playerId) == 0x1D);
    static_assert(offsetof(dk2::CRoom, firstSlab) == 0x2D);
    static_assert(offsetof(dk2::CRoom, specialTileOffset) == 0x80);
    static_assert(offsetof(dk2::CRoom, destroyed) == 0x9A);
    static_assert(offsetof(dk2::CRoom, orientation) == 0x9B);
    // v26: the door tiles (Prison +0x51/+0x55, Combat Pit +0x4B/+0x4F) lie inside this 30-byte union
    static_assert(offsetof(dk2::CRoom, field_49_union_start) == 0x49);
    static_assert(0x55 + 4 <= 0x49 + sizeof(dk2::CRoom::field_49_union_start));

    // copies every room in the game's thing table. called between the odd and even sequence, like the camera
    void writeRooms(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.roomsCount = 0;
        if (!inLevel) {
            h.roomsState = RS_NotInLevel;
            return;
        }
        auto *out = (Room *) ((uint8_t *) &h + c_roomsOffset);
        uint32_t count = 0;
        // rooms recognised by their vtable, like the objects. Slot 0 is never used
        for (int tag = 1; tag < 4096 && count < c_maxRooms; ++tag) {
            if (!dk2::sceneObjectsPresent[tag]) continue;
            dk2::CTag *t = dk2::sceneObjects[tag];
            if (!t) continue;
            if (t->getVtbl() != dk2::CRoom::vftable) continue;
            auto *room = (dk2::CRoom *) t;
            // type 0 = an unused room record: DK2 keeps ~1800 of them in the table, none with tiles (seen 2026-11-10)
            if (room->typeId == 0) continue;
            Room &r = out[count++];
            r.tagId = (uint16_t) tag;
            r.typeId = room->typeId;
            r.flags = ((room->destroyed & 1) ? RF_Destroyed : 0)
                      | ((room->specialTileOffset & 1) ? RF_SpecialTileOffset : 0);
            r.orientation = room->orientation;
            r.firstSlab[0] = room->firstSlab.x;
            r.firstSlab[1] = room->firstSlab.y;
            r.owner = room->playerId;
            // v26: the door tile, from the room type's own two int32s inside CRoom's union (+0x49)
            r.doorTile[0] = r.doorTile[1] = 255;
            r.pad[0] = r.pad[1] = 0;
            int doorAt = room->typeId == 11 ? 0x51 : room->typeId == 16 ? 0x4B : 0;
            if (doorAt != 0) {
                int32_t door[2];
                std::memcpy(door, (const uint8_t *) room + doorAt, sizeof(door));
                if (door[0] >= 0 && door[0] < 255 && door[1] >= 0 && door[1] < 255) {
                    r.doorTile[0] = (uint8_t) door[0];
                    r.doorTile[1] = (uint8_t) door[1];
                }
            }
        }
        h.roomsCount = count;
        h.roomsState = RS_Exported;
    }

    // the fields the creature table reads (offsets read in DKII.EXE 2026-11-14, Research\Creatures.md)
    static_assert(offsetof(dk2::CThing, f16_pos) == 0x1A);
    static_assert(offsetof(dk2::CThing, f24_playerId) == 0x28);
    static_assert(offsetof(dk2::CPhysicalThing, f3C_health) == 0x40);
    static_assert(offsetof(dk2::CPhysicalThing, renderInfo) == 0x44);
    static_assert(offsetof(dk2::CRenderInfo, f20) == 0x20);  // v27 tilt angles, CObject +0x64 / +0x68
    static_assert(offsetof(dk2::CRenderInfo, f24) == 0x24);
    static_assert(offsetof(dk2::CPhysicalThing, fF0_direction) == 0xF4);
    static_assert(offsetof(dk2::CMovingThing, lastPosition) == 0xF6);
    static_assert(offsetof(dk2::CMovingThing, lastAngle) == 0x102);
    static_assert(offsetof(dk2::CCreature, cstate) == 0x24E);
    static_assert(offsetof(dk2::CState, currentStateId) == 0x10);
    static_assert(offsetof(dk2::CCreature, typeId) == 0x36F);
    static_assert(offsetof(dk2::CCreature, creatureData) == 0x370);
    static_assert(offsetof(dk2::CCreature, level) == 0x403);
    static_assert(offsetof(dk2::CCreature, stateFlags) == 0x3E6);
    static_assert(offsetof(dk2::CCreature, stateFlags2) == 0x3EA);
    static_assert(offsetof(dk2::CDeadBody, fF6) == 0xF6);  // last position (getLastPosition 0x4B5D40, shared)
    static_assert(offsetof(dk2::CDeadBody, f102) == 0x102);  // last facing (getLastDirection 0x4B5D50, shared)
    static_assert(offsetof(dk2::CDeadBody, typeId) == 0x128);
    static_assert(offsetof(dk2::CDeadBody, f129) == 0x129);  // its MyCreatureDataObj * (CDeadBody::init 0x4B0FEC)
    static_assert(offsetof(dk2::CDeadBody, level) == 0x12D);
    static_assert(offsetof(dk2::CRenderInfo, _widthScale) == 0x4);
    static_assert(offsetof(dk2::CRenderInfo, _heightScale) == 0x8);
    static_assert(offsetof(dk2::CRenderInfo, pWorldEntry) == 0x28);
    static_assert(offsetof(dk2::CRenderInfo, f51) == 0x51);  // the draw offset (static_CRenderInfo_sub_59C2A0)
    static_assert(offsetof(dk2::CRenderInfo, f53) == 0x53);
    static_assert(offsetof(dk2::CRenderInfo, f55) == 0x55);
    static_assert(offsetof(dk2::CRenderInfo, lastFrame) == 0x90);
    static_assert(offsetof(dk2::CRenderInfo, currentFrame) == 0x94);
    static_assert(offsetof(dk2::CRenderInfo, textureBank) == 0xAC);
    static_assert(offsetof(dk2::CRenderInfo, animationId) == 0xAE);
    static_assert(sizeof(dk2::CWorldEntry) == 27);
    static_assert(offsetof(dk2::CObject, typeObj) == 0x12D);
    static_assert(offsetof(dk2::CRenderInfo, pWorldEntry) == 0x28);

    // which of the type's 48 creature art slots (27-byte CWorldEntry records from the start of MyCreatureDataObj, read
    // 2026-11-14: MyCreatureDataObj::fun_494860) the render info draws. Slots 0..41 follow the animation ids; 42..47
    // are six extra animations (alternative idles, digs, attacks; loadCreatureType loop at 0x493307, read 2026-11-15:
    // idle Imps draw slot 42). Slots 48..52 hold interface pictures, never a creature's model. 255 = anywhere else
    uint8_t artSlotOf(const dk2::CRenderInfo &ri, const void *creatureData) {
        if (!creatureData || !ri.pWorldEntry) return 255;
        intptr_t diff = (intptr_t) ri.pWorldEntry - (intptr_t) creatureData;
        if (diff < 0 || diff % 27 != 0 || diff / 27 >= 48) return 255;
        return (uint8_t) (diff / 27);
    }

    // the fields creatures and dead bodies share (both are CPhysicalThings; their last position and facing sit at the
    // same offsets, see the asserts above)
    void fillPhysical(patch::unity_bridge::Creature &r, dk2::CPhysicalThing *p, const dk2::Vec3i &lastPos,
                      uint16_t lastDirection) {
        r.pos[0] = p->f16_pos.x;
        r.pos[1] = p->f16_pos.y;
        r.pos[2] = p->f16_pos.z;
        r.lastPos[0] = lastPos.x;
        r.lastPos[1] = lastPos.y;
        r.lastPos[2] = lastPos.z;
        r.tagId = p->f0_tagId;
        r.owner = p->f24_playerId;
        r.direction = p->fF0_direction;
        r.lastDirection = lastDirection;
        r.animationId = p->renderInfo.animationId;
        r.currentFrame = p->renderInfo.currentFrame;
        r.lastFrame = p->renderInfo.lastFrame;
        r.health = p->f3C_health;
        r.baseColour[0] = (uint8_t) p->renderInfo.x48;
        r.baseColour[1] = (uint8_t) p->renderInfo.y49;
        r.baseColour[2] = (uint8_t) p->renderInfo.z4A;
        r.textureBank = p->renderInfo.textureBank;
        r.hoverTint = thingHoverTint(p, p->renderInfo, r.baseColour);
        r.pad[0] = r.pad[1] = 0;
        r.widthScale = p->renderInfo._widthScale;
        r.heightScale = p->renderInfo._heightScale;
        r.tiltA = (uint16_t) p->renderInfo.f20;  // v29: createCEngineAnimMesh reads both (0x59C8F4 / 0x59C916)
        r.tiltB = p->renderInfo.f24;
        r.drawOffset[0] = p->renderInfo.f51;  // v29: the engine adds it before drawing (0x59C2A0)
        r.drawOffset[1] = p->renderInfo.f53;
        r.drawOffset[2] = p->renderInfo.f55;
        r.pictureCounter = pictureCounterOf(p->renderInfo);
    }

    // copies every creature and dead body in the game's thing table (creatures in the hand stay in it, with
    // stateFlags 0x1). called between the odd and even sequence, like the camera
    void writeCreatures(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.creaturesCount = 0;
        h.creaturesMismatch = 0;
        if (!inLevel) {
            h.creaturesState = CS_NotInLevel;
            return;
        }
        auto *out = (Creature *) ((uint8_t *) &h + c_creaturesOffset);
        uint32_t count = 0;
        uint32_t mismatch = 0;
        // recognised by their vtable, like the objects. Slot 0 is never used
        for (int tag = 1; tag < 4096 && count < c_maxCreatures; ++tag) {
            if (!dk2::sceneObjectsPresent[tag]) continue;
            dk2::CTag *t = dk2::sceneObjects[tag];
            if (!t) continue;
            void *vtbl = t->getVtbl();
            if (vtbl == dk2::CCreature::vftable) {
                auto *c = (dk2::CCreature *) t;
                // DK2 keeps spare creature records in the table (seen 2026-11-15: 429 all-zero records, slots
                // 8..436); type 0 is no creature type (Imp = 1), so those are left out
                if (c->typeId == 0) continue;
                if (c->fE_type != 0) mismatch++;
                Creature &r = out[count++];
                fillPhysical(r, c, c->lastPosition, c->lastAngle);
                r.kind = (uint8_t) c->fE_type;
                r.typeId = c->typeId;
                r.artSlot = artSlotOf(c->renderInfo, c->creatureData);
                r.stateFlags = c->stateFlags;
                r.stateFlags2 = c->stateFlags2;
                r.stateId = c->cstate.currentStateId;
                r.level = c->level;
            } else if (vtbl == dk2::CDeadBody::vftable) {
                auto *b = (dk2::CDeadBody *) t;
                if (b->fE_type != 6) mismatch++;
                Creature &r = out[count++];
                fillPhysical(r, b, *(const dk2::Vec3i *) &b->fF6, (uint16_t) b->f102);
                r.kind = (uint8_t) b->fE_type;
                r.typeId = b->typeId;
                r.artSlot = artSlotOf(b->renderInfo, (const void *) (uintptr_t) b->f129);
                r.stateFlags = 0;
                r.stateFlags2 = 0;
                r.stateId = 0;
                r.level = b->level;
            }
        }
        h.creaturesCount = count;
        h.creaturesMismatch = mismatch;
        h.creaturesState = CS_Exported;
    }

    // v35: the CTrap fields the trap table reads (offsets read in DKII.EXE 2026-11-28, Research\Traps.md)
    static_assert(offsetof(dk2::CTrap, typeId) == 0xF6);
    static_assert(offsetof(dk2::CTrap, typeData) == 0xF7);
    static_assert(offsetof(dk2::CTrap, triggerTrapsInRange_flags) == 0x10C);
    static_assert(offsetof(dk2::CTrap, beingDisarmed) == 0x115);
    static_assert(offsetof(dk2::CPhysicalThing, renderInfo) == 0x44);
    static_assert(offsetof(dk2::CRenderInfo, flags) == 0xAD);
    static_assert(offsetof(dk2::CRenderInfo, _flags2) == 0xAF);
    static_assert(offsetof(dk2::MyTrapDataObj, f88) == 0x88);

    // v37: the texture DK2 swaps in on a trap or door (CRenderInfo::sub_4B4580: +0x4D |= 0x02, +0x73 = the texture id;
    // CRenderInfo_sub_59D4B0 tests 0x02 at 0x59D538. 0x01 is a different mode, set by sub_4B45B0)
    static_assert(offsetof(dk2::CRenderInfo, f4D) == 0x4D);
    static_assert(offsetof(dk2::CRenderInfo, f73) == 0x73);
    static_assert(offsetof(dk2::CWorld, RedTexture_texIdx) == 0xA363);
    static_assert(offsetof(dk2::CWorld, BlueTexture_texIdx_A377) == 0xA377);
    // which of CWorld's Blue/RedTextures a texture id is (OverrideTexture values; HoverTint uses the same numbers)
    uint8_t textureKindOf(int tex) {
        using namespace patch::unity_bridge;
        const dk2::CWorld *w = dk2::g_pCWorld;
        if (!w) return OT_Other;
        if (tex == w->BlueTexture_texIdx || tex == w->BlueTexture_texIdx_A36F || tex == w->BlueTexture_texIdx_A377)
            return OT_Blue;
        if (tex == w->RedTexture_texIdx || tex == w->RedTexture_texIdx_A36B || tex == w->RedTexture_texIdx_A373)
            return OT_Red;
        return OT_Other;
    }

    uint8_t overrideTextureOf(const dk2::CRenderInfo &ri) {
        using namespace patch::unity_bridge;
        if ((ri.f4D & 2) == 0) return OT_None;
        return textureKindOf(ri.f73);
    }

    // v50: the layer CRenderInfo_sub_59D4B0 would give the mesh now (see HoverTint): +0x4C bit 0x80 first, else
    // +0x4D bit 0x01; nothing on a frame the blink (+0x7B) hides. A set 0x80 whose blink hides it gives nothing,
    // as in 59D4B0 (it doesn't go on to test +0x4D)
    static_assert(offsetof(dk2::CRenderInfo, f4C) == 0x4C);
    static_assert(offsetof(dk2::CRenderInfo, f26) == 0x26);
    static_assert(offsetof(dk2::CRenderInfo, f77) == 0x77);
    static_assert(offsetof(dk2::CRenderInfo, f7B) == 0x7B);
    uint8_t hoverTintOf(const dk2::CRenderInfo &ri) {
        using namespace patch::unity_bridge;
        uint8_t extra;
        if (ri.f4C & 0x80) extra = 0;
        else if (ri.f4D & 1) extra = HT_AlsoSeeThrough;
        else return HT_None;
        uint32_t blink = (uint32_t) ri.f7B;
        if (blink != 0 && ((uint32_t) (uint16_t) ri.f26) % blink != 0) return HT_None;
        return (uint8_t) (textureKindOf(ri.f77) | extra);
    }

    // v50: DK2 puts the hover highlight on the thing only while it draws the scene: CBridge::fun_43B220 sets it
    // (0x43BF2C, render info +0x48..4A = 255), draws, then puts the old state back (0x43C19A / 0x43C1D6 / 0x43C1E6),
    // so between frames the render info never shows it. The thing it picks is CBridge +0x34 (CEngineInterface
    // f30_tagId30, 0 = none; live-checked 2026-12-09: changes as the hand moves over things)
    const uint32_t c_hoverTagOffset = 0x34;
    static_assert(offsetof(dk2::CThing, fE_type) == 0x12);

    // the layer DK2 draws a thing with this frame: the hover (RedTexture; kind 1 = also over see-through materials,
    // for thing types 3 and 4 whose byte +0xF6 is 8, 0x43BEF8) with full-bright base colour, or else whatever its
    // render info says now (e.g. a flash set by the game itself)
    uint8_t thingHoverTint(const dk2::CThing *t, const dk2::CRenderInfo &ri, uint8_t baseColour[3]) {
        using namespace patch::unity_bridge;
        uint16_t tag = *(const uint16_t *) ((const uint8_t *) &dk2::CBridge_instance + c_hoverTagOffset);
        if (tag != 0 && tag == t->f0_tagId) {
            uint32_t type = t->fE_type;
            bool kind1 = (type == 3 || type == 4) && *((const uint8_t *) t + 0xF6) == 8;
            baseColour[0] = baseColour[1] = baseColour[2] = 255;
            uint8_t tex = dk2::g_pCWorld ? textureKindOf(dk2::g_pCWorld->RedTexture_texIdx_A36B) : (uint8_t) OT_Red;
            return (uint8_t) (tex | (kind1 ? HT_AlsoSeeThrough : 0));
        }
        return hoverTintOf(ri);
    }

    // which of the trap type's 4 models the render info draws, 0..3 (2 = idle, 3 = firing); 255 = anywhere else
    uint8_t trapArtSlot(const dk2::CTrap *t) {
        if (!t->typeData || !t->renderInfo.pWorldEntry) return 255;
        intptr_t diff = (intptr_t) t->renderInfo.pWorldEntry - (intptr_t) t->typeData;
        if (diff < 0 || diff % 27 != 0 || diff / 27 >= 4) return 255;
        return (uint8_t) (diff / 27);
    }

    // v35: copies every trap in the game's thing table. called between the odd and even sequence, like the camera
    void writeTraps(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.trapsCount = 0;
        h.trapsMismatch = 0;
        if (!inLevel) {
            h.trapsState = TPS_NotInLevel;
            return;
        }
        auto *out = (Trap *) ((uint8_t *) &h + c_trapsOffset);
        uint32_t count = 0;
        uint32_t mismatch = 0;
        // recognised by their vtable, like the objects (CTrap::constructor 0x4B7400 sets it). Slot 0 is never used
        for (int tag = 1; tag < 4096 && count < c_maxTraps; ++tag) {
            if (!dk2::sceneObjectsPresent[tag]) continue;
            dk2::CTag *tg = dk2::sceneObjects[tag];
            if (!tg) continue;
            if (tg->getVtbl() != dk2::CTrap::vftable) continue;
            auto *t = (dk2::CTrap *) tg;
            // every record is kept, spare ones too (whether DK2 keeps spare trap records, like creatures, isn't known)
            if (t->fE_type != 3) mismatch++;
            const dk2::CRenderInfo &ri = t->renderInfo;
            Trap &r = out[count++];
            r.pos[0] = t->f16_pos.x;
            r.pos[1] = t->f16_pos.y;
            r.pos[2] = t->f16_pos.z;
            r.tagId = t->f0_tagId;
            r.owner = t->f24_playerId;
            r.direction = t->fF0_direction;
            r.typeId = t->typeId;
            r.artSlot = trapArtSlot(t);
            r.animationId = ri.animationId;
            r.trapFlags = (uint8_t) t->triggerTrapsInRange_flags;
            r.baseColour[0] = (uint8_t) ri.x48;
            r.baseColour[1] = (uint8_t) ri.y49;
            r.baseColour[2] = (uint8_t) ri.z4A;
            r.kind = (uint8_t) t->fE_type;
            r.pictureCounter = pictureCounterOf(ri);
            r.currentFrame = ri.currentFrame;
            r.lastFrame = ri.lastFrame;
            r.health = t->f3C_health;
            r.widthScale = ri._widthScale;
            r.heightScale = ri._heightScale;
            r.tiltA = (uint16_t) ri.f20;
            r.tiltB = ri.f24;
            r.drawOffset[0] = ri.f51;
            r.drawOffset[1] = ri.f53;
            r.drawOffset[2] = ri.f55;
            r.beingDisarmed = t->beingDisarmed;
            r.typeFlags = t->typeData ? (uint32_t) t->typeData->f88 : 0;
            r.renderFlags = (uint8_t) ri.flags;
            r.renderFlags2 = (uint8_t) ri._flags2;
            r.overrideTexture = overrideTextureOf(ri);
            r.hoverTint = thingHoverTint(t, ri, r.baseColour);
        }
        h.trapsCount = count;
        h.trapsMismatch = mismatch;
        h.trapsState = TPS_Exported;
    }

    // v36: the CDoor fields the door table reads (offsets read in DKII.EXE 2026-11-28, Research\Doors.md)
    static_assert(offsetof(dk2::CDoor, typeId) == 0xF6);
    static_assert(offsetof(dk2::CDoor, typeData) == 0xF7);
    static_assert(offsetof(dk2::CDoor, doorPosition) == 0xFB);
    static_assert(offsetof(dk2::CDoor, keyLockedObjectTag) == 0x101);
    static_assert(offsetof(dk2::CDoor, frameObjectTag) == 0x103);
    static_assert(offsetof(dk2::CDoor, blueprint) == 0x109);
    static_assert(offsetof(dk2::CDoor, doorOpen) == 0x10D);
    static_assert(offsetof(dk2::CDoor, doorLock) == 0x111);
    static_assert(offsetof(dk2::CDoor, doorDirection) == 0x119);
    static_assert(offsetof(dk2::CRenderInfo, animationId) == 0xAE);  // CDoor +0xF2, read by CDoor::tick
    static_assert(offsetof(dk2::MyDoorDataObj, f8B) == 0x8B);

    // which of the door type's 5 models the render info draws, 0..4 (2 = still, 3 = opening, 4 = closing);
    // 255 = anywhere else
    uint8_t doorArtSlot(const dk2::CDoor *d) {
        if (!d->typeData || !d->renderInfo.pWorldEntry) return 255;
        intptr_t diff = (intptr_t) d->renderInfo.pWorldEntry - (intptr_t) d->typeData;
        if (diff < 0 || diff % 27 != 0 || diff / 27 >= 5) return 255;
        return (uint8_t) (diff / 27);
    }

    // v36: copies every door in the game's thing table. called between the odd and even sequence, like the traps
    void writeDoors(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        h.doorsCount = 0;
        if (!inLevel) {
            h.doorsState = DS_NotInLevel;
            return;
        }
        auto *out = (Door *) ((uint8_t *) &h + c_doorsOffset);
        uint32_t count = 0;
        bool tooMany = false;
        // recognised by their vtable, like the traps (CDoor::constructor 0x4B7310 sets it). Slot 0 is never used
        for (int tag = 1; tag < 4096; ++tag) {
            if (!dk2::sceneObjectsPresent[tag]) continue;
            dk2::CTag *tg = dk2::sceneObjects[tag];
            if (!tg) continue;
            if (tg->getVtbl() != dk2::CDoor::vftable) continue;
            if (count >= c_maxDoors) {
                tooMany = true;
                break;
            }
            auto *d = (dk2::CDoor *) tg;
            const dk2::CRenderInfo &ri = d->renderInfo;
            Door &r = out[count++];
            r.pos[0] = d->f16_pos.x;
            r.pos[1] = d->f16_pos.y;
            r.pos[2] = d->f16_pos.z;
            r.tagId = d->f0_tagId;
            r.owner = d->f24_playerId;
            r.direction = d->fF0_direction;
            r.typeId = d->typeId;
            r.artSlot = doorArtSlot(d);
            r.animationId = ri.animationId;
            r.doorDirection = d->doorDirection;
            r.baseColour[0] = (uint8_t) ri.x48;
            r.baseColour[1] = (uint8_t) ri.y49;
            r.baseColour[2] = (uint8_t) ri.z4A;
            r.kind = (uint8_t) d->fE_type;
            r.pictureCounter = pictureCounterOf(ri);
            r.currentFrame = ri.currentFrame;
            r.lastFrame = ri.lastFrame;
            r.health = d->f3C_health;
            r.widthScale = ri._widthScale;
            r.heightScale = ri._heightScale;
            r.tiltA = (uint16_t) ri.f20;
            r.tiltB = ri.f24;
            r.drawOffset[0] = ri.f51;
            r.drawOffset[1] = ri.f53;
            r.drawOffset[2] = ri.f55;
            r.frameObjectTag = d->frameObjectTag;
            r.keyLockedObjectTag = d->keyLockedObjectTag;
            r.renderFlags = (uint8_t) ri.flags;
            r.renderFlags2 = (uint8_t) ri._flags2;
            r.doorPosition = d->doorPosition;
            r.doorOpen = d->doorOpen;
            r.doorLock = d->doorLock;
            r.blueprint = d->blueprint;
            r.typeFlags = d->typeData ? (uint32_t) d->typeData->f8B : 0;
            r.overrideTexture = overrideTextureOf(ri);
            r.hoverTint = thingHoverTint(d, ri, r.baseColour);
            r.pad[0] = r.pad[1] = 0;
        }
        h.doorsCount = count;
        h.doorsState = tooMany ? DS_TooMany : DS_Exported;
    }

    bool open() {
        using namespace patch::unity_bridge;
        g_mapping = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, c_mappingSize, c_mappingName);
        if (!g_mapping) {
            patch::log::err("unity-bridge: CreateFileMapping failed: %d", GetLastError());
            return false;
        }
        void *view = MapViewOfFile(g_mapping, FILE_MAP_WRITE, 0, 0, c_mappingSize);
        if (!view) {
            patch::log::err("unity-bridge: MapViewOfFile failed: %d", GetLastError());
            CloseHandle(g_mapping);
            g_mapping = NULL;
            return false;
        }
        // a new mapping is zeroed. start the sequence even, then publish magic and version
        g_header = new (view) Header{};
        g_header->version = c_version;
        memcpy(g_header->magic, c_magic, sizeof(c_magic));
        g_header->sequence.store(0, std::memory_order_release);
        patch::log::dbg("unity-bridge: writing the camera to %s", c_mappingName);
        return true;
    }

    // v40: the icons above things (Header::moodIconsCount, Research\Creature-Icons.md). DK2 draws them from
    // CPCEngineInterface::createMeshWtihMood through MyMoodRender::createMesh_p (its one call, at 0x599C4D, is
    // redirected so the hooks know whose icons they are), which hands each icon to the engine at seven
    // CPCEngineInterface::createMesh calls and draws the level disc with two CRenderInfo_sub_595990 calls. Each of
    // those nine calls is redirected through a hook that copies what is drawn, then calls the original unchanged
    const uintptr_t c_moodThingSite = 0x599C4D;
    const uintptr_t c_moodThingOriginal = 0x5953D0;  // MyMoodRender::createMesh_p
    const uintptr_t c_engineCreateMesh = 0x59B880;  // CPCEngineInterface::createMesh
    const uintptr_t c_pieOriginal = 0x595990;  // CRenderInfo_sub_595990
    const uintptr_t c_moodMeshSites[] = {0x59559A, 0x595980, 0x59624E, 0x596302, 0x596348, 0x5963DD, 0x596834};
    const uintptr_t c_moodPieSites[] = {0x59672F, 0x59675A};  // MS_LevelDark, MS_LevelBright
    // the MyMoodRender picture sets (loadMoods 0x596850): pointer at this offset, entries of 27 bytes
    const uint32_t c_moodSetOffsets[] = {0x108, 0x10C, 0x110, 0x114, 0x118, 0x11C, 0x120, 0x124, 0x128};
    const uint8_t c_moodSetCounts[] = {6, 10, 10, 3, 6, 11, 10, 11, 1};
    const uint32_t c_moodRenderInfoOffset = 0x3D;  // the MyMoodRender's own CRenderInfo, passed to every draw

    typedef int (__thiscall *MoodThingFn)(void *self, void *thing, int time);
    typedef void (__thiscall *EngineCreateMeshFn)(void *self, void *ri, void *lastPos, void *pos, void *a, void *b,
                                                   void *thing);
    typedef void *(__stdcall *PieFn)(void *ri, void *lastPos, void *pos, uint32_t from, uint32_t to, int flag,
                                     int time);

    dk2::CPhysicalThing *g_moodThing = nullptr;  // the thing createMesh_p is drawing the icons of
    patch::unity_bridge::MoodIcon g_moodIcons[patch::unity_bridge::c_maxMoodIcons] = {};
    uint32_t g_moodCount = 0;  // since the last frame was written
    uint32_t g_moodDropped = 0;
    uint32_t g_moodUnknown = 0;
    // v49: the picture names of this frame's trap / door icons (MoodIcon::nameIndex), and the handle each was found for
    char g_moodNames[patch::unity_bridge::c_maxMoodIconNames][patch::unity_bridge::c_moodIconNameSize] = {};
    uint32_t g_moodNameHandles[patch::unity_bridge::c_maxMoodIconNames] = {};
    uint32_t g_moodNameCount = 0;

    void pictureNameOf(uint32_t handle, char *out, size_t outSize);  // below (v42)

    // v49: the place of a picture's name in this frame's table, adding it if new; 255 if not found or the table is full
    uint16_t moodNameIndex(const uint8_t *entry) {
        using namespace patch::unity_bridge;
        if (!entry) return 255;
        uint32_t handle = *(const uint32_t *) (entry + 0xF);
        for (uint32_t i = 0; i < g_moodNameCount; ++i)
            if (g_moodNameHandles[i] == handle) return (uint16_t) i;
        if (g_moodNameCount >= c_maxMoodIconNames) return 255;
        char *name = g_moodNames[g_moodNameCount];
        pictureNameOf(handle, name, c_moodIconNameSize);
        if (!name[0]) return 255;
        g_moodNameHandles[g_moodNameCount] = handle;
        return (uint16_t) g_moodNameCount++;
    }

    // which picture set and place the render info's current world entry is, by the loaded picture's handle
    void matchMoodPicture(const uint8_t *mood, const uint8_t *entry, uint8_t &set, uint8_t &index) {
        set = 255;
        index = 255;
        if (!entry) return;
        uint32_t handle = *(const uint32_t *) (entry + 0xF);
        for (int s = 0; s < 9; ++s) {
            const uint8_t *arr = *(const uint8_t *const *) (mood + c_moodSetOffsets[s]);
            if (!arr) continue;
            for (int i = 0; i < c_moodSetCounts[s]; ++i) {
                if (*(const uint32_t *) (arr + i * 27 + 0xF) == handle) {
                    set = (uint8_t) s;
                    index = (uint8_t) i;
                    return;
                }
            }
        }
    }

    void recordMood(uint8_t site, uint8_t drawKind, void *riPtr, const void *lastPos, const void *pos,
                    uint16_t pieFrom, uint16_t pieTo, uint8_t pieFlag) {
        using namespace patch::unity_bridge;
        if (!g_header || !riPtr || !g_moodThing) return;
        if (g_moodCount >= c_maxMoodIcons) {
            g_moodDropped++;
            return;
        }
        auto *ri = (dk2::CRenderInfo *) riPtr;
        const uint8_t *raw = (const uint8_t *) riPtr;
        const uint8_t *mood = raw - c_moodRenderInfoOffset;
        MoodIcon &r = g_moodIcons[g_moodCount++];
        r = MoodIcon{};
        for (int i = 0; i < 3; ++i) {
            r.pos[i] = pos ? ((const int32_t *) pos)[i] : 0;
            r.lastPos[i] = lastPos ? ((const int32_t *) lastPos)[i] : r.pos[i];
        }
        r.tagId = g_moodThing->f0_tagId;
        r.thingKind = (uint8_t) g_moodThing->fE_type;
        r.drawKind = drawKind;
        const uint8_t *entry = (const uint8_t *) ri->pWorldEntry;
        matchMoodPicture(mood, entry, r.set, r.index);
        if (r.set == 255) g_moodUnknown++;
        r.site = site;
        r.pieFlag = pieFlag;
        for (int i = 0; i < 4; ++i) r.colour[i] = raw[0x48 + i];
        r.widthScale = ri->_widthScale;
        r.heightScale = (int32_t) ri->_heightScale;
        if (entry) {
            r.entrySize[0] = *(const int32_t *) (entry + 0x0);
            r.entrySize[1] = *(const int32_t *) (entry + 0x4);
        }
        r.pieFrom = pieFrom;
        r.pieTo = pieTo;
        r.pictureCounter = pictureCounterOf(*ri);
        r.nameIndex = r.set == 255 ? moodNameIndex(entry) : 255;
    }

    // __fastcall: ecx = the MyMoodRender, edx unused, two arguments on the stack like the original's ret 8
    int __fastcall moodThingHook(void *self, void *, void *thing, int time) {
        dk2::CPhysicalThing *previous = g_moodThing;
        g_moodThing = (dk2::CPhysicalThing *) thing;
        int result = ((MoodThingFn) c_moodThingOriginal)(self, thing, time);
        g_moodThing = previous;
        return result;
    }

    // __fastcall: ecx = the CPCEngineInterface, edx unused, six arguments on the stack like the original's ret 0x18
    template<uint8_t Site>
    void __fastcall moodMeshHook(void *self, void *, void *ri, void *lastPos, void *pos, void *a, void *b,
                                 void *thing) {
        recordMood(Site, patch::unity_bridge::MD_Picture, ri, lastPos, pos, 0, 0, 0);
        ((EngineCreateMeshFn) c_engineCreateMesh)(self, ri, lastPos, pos, a, b, thing);
    }

    // __stdcall like the original (its caller puts the MyMoodRender in ecx, which it doesn't use)
    template<uint8_t Site>
    void *__stdcall moodPieHook(void *ri, void *lastPos, void *pos, uint32_t from, uint32_t to, int flag, int time) {
        recordMood(Site, patch::unity_bridge::MD_Pie, ri, lastPos, pos, (uint16_t) from, (uint16_t) to,
                   (uint8_t) flag);
        return ((PieFn) c_pieOriginal)(ri, lastPos, pos, from, to, flag, time);
    }

    void writeMoodIcons(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        uint32_t count = inLevel ? g_moodCount : 0;
        if (count) memcpy((uint8_t *) &h + c_moodIconsOffset, g_moodIcons, count * sizeof(MoodIcon));
        h.moodIconsCount = count;
        h.moodIconsDropped = g_moodDropped;
        h.moodIconsUnknown = g_moodUnknown;
        // v49: the names the icons point into (all of them are only used by this frame's icons, so none if out of level)
        uint32_t names = count ? g_moodNameCount : 0;
        if (names) memcpy((uint8_t *) &h + c_moodIconNamesOffset, g_moodNames, names * c_moodIconNameSize);
        g_moodNameCount = 0;
        g_moodCount = 0;
        g_moodDropped = 0;
        g_moodUnknown = 0;
    }

    void hookMoodIcons() {
        using namespace patch::unity_bridge;
        if (!redirectCall(c_moodThingSite, c_moodThingOriginal, (void *) &moodThingHook)) return;
        void *meshHooks[] = {
                (void *) &moodMeshHook<MS_TrapDoor>, (void *) &moodMeshHook<MS_Health>,
                (void *) &moodMeshHook<MS_Dollar>, (void *) &moodMeshHook<MS_Countdown>,
                (void *) &moodMeshHook<MS_Phase>, (void *) &moodMeshHook<MS_Imprison>,
                (void *) &moodMeshHook<MS_Objective>,
        };
        int hooked = 0;
        for (int i = 0; i < 7; ++i) hooked += redirectCall(c_moodMeshSites[i], c_engineCreateMesh, meshHooks[i]);
        hooked += redirectCall(c_moodPieSites[0], c_pieOriginal, (void *) &moodPieHook<MS_LevelDark>);
        hooked += redirectCall(c_moodPieSites[1], c_pieOriginal, (void *) &moodPieHook<MS_LevelBright>);
        patch::log::dbg("unity-bridge: copying the icons above things (%d of 9 draw calls)", hooked);
    }

    // v41: the small icons beside the hand (Header::handIconsCount, Research\Hand-Indicator.md). DK2 draws them in
    // CDefaultPlayerInterface::sub_40CAE0 (its one call, at 0x404D88, is redirected so the hook below knows it is
    // running), one per thing in the hand through sub_40D450 (its two calls, at 0x40D10E and 0x40D1B6, are
    // redirected to know which thing), every picture with CBridge::v_f5C_createMeshAt. That method has one slot in
    // CBridge's vtable and is called through it, so the slot is pointed at a hook that copies the draws made while
    // sub_40CAE0 runs, then calls the original unchanged
    const uintptr_t c_handIndicatorSite = 0x404D88;
    const uintptr_t c_handIndicatorOriginal = 0x40CAE0;  // CDefaultPlayerInterface::sub_40CAE0
    const uintptr_t c_handThingIconSites[] = {0x40D10E, 0x40D1B6};
    const uintptr_t c_handThingIconOriginal = 0x40D450;  // CDefaultPlayerInterface::sub_40D450
    const uintptr_t c_createMeshAtSlot = 0x66CC94 + 0x5C;  // CBridge::vftable entry
    const uintptr_t c_createMeshAtOriginal = 0x440FF0;  // CBridge::v_f5C_createMeshAt
    // the 13 gui\cursors\I-* pictures loaded by sub_40C710: pointer to 13 world entries of 27 bytes
    const uintptr_t c_handIndicatorEntries = 0x6CE958;
    const int c_handIndicatorCount = 13;
    // v43: the digit pictures sub_415650 draws the cost / income number with (Research\Hand-Indicator.md): player
    // interface +0x12BE (screen width >= 640) or +0x12C6 (narrower) points at 10 world entries of 27 bytes, '0'..'9';
    // the minus sign is the entry at [+0x12B6] + 0xB2E
    const uint32_t c_digitEntriesWide = 0x12BE;
    const uint32_t c_digitEntriesNarrow = 0x12C6;
    const uint32_t c_minusEntryBase = 0x12B6;
    const uint32_t c_minusEntryOffset = 0xB2E;

    typedef void (__thiscall *HandIndicatorFn)(void *self, int x, int y);
    typedef void (__thiscall *HandThingIconFn)(void *self, void *thing, int x, int y, int slot);
    typedef void (__thiscall *CreateMeshAtFn)(void *self, int x, int y, int a, void *ri);

    int g_handIndicatorDepth = 0;  // > 0 while sub_40CAE0 runs
    const uint8_t *g_handIndicatorSelf = nullptr;  // v43: the player interface sub_40CAE0 runs for
    dk2::CThing *g_handIconThing = nullptr;  // the thing sub_40D450 is drawing the icon of
    int g_handIconSlot = 0;
    patch::unity_bridge::HandIcon g_handIcons[patch::unity_bridge::c_maxHandIcons] = {};
    uint32_t g_handIconCount = 0;  // since the last frame was written
    uint32_t g_handIconDropped = 0;
    char g_handIconNames[patch::unity_bridge::c_maxHandIcons][patch::unity_bridge::c_handIconNameSize] = {};

    // v42: the name of the picture a world entry's handle (+0xF) stands for (Research\Hand-Indicator.md). The handle
    // is an index into the material list; the name is that of the material's first picture at full size, as the
    // surface name map holds it (e.g. gui\creatures\evil\warlock). Every step is checked; out stays empty if one fails
    void pictureNameOf(uint32_t handle, char *out, size_t outSize) {
        out[0] = '\0';
        auto &materials = dk2::MyEntryBuf_MyScaledSurface_instance;
        if (!materials.buf || materials.count <= 0 || handle >= (uint32_t) materials.count) return;
        dk2::MyScaledSurface *mat = materials.buf[handle];
        if (!mat || !mat->scaledSurfArr) return;
        dk2::MyCESurfHandle *surfh = mat->scaledSurfArr[0].surfScaledArr[0];
        if (!surfh) return;
        auto &names = dk2::MyStringHashMap_MyCESurfHandle_instance.entries;
        if (!names.buf || surfh->mapIdx >= names.maxCount) return;
        const char *name = names.buf[surfh->mapIdx].name;
        if (!name) return;
        size_t i = 0;
        for (; i + 1 < outSize && name[i]; ++i) out[i] = name[i];
        out[i] = '\0';
    }

    // v44: DK2's live effects and effect pieces (Research\Room-Edge-Flames.md). Both classes are CBridgeThings in
    // sceneEffects, told apart by vtable; the other things there (lights ...) are skipped
    const uintptr_t c_effectVtable = 0x66CBB4;  // CEffect::vftable
    const uintptr_t c_effectElementVtable = 0x66CBDC;  // CEffectElement::vftable
    const uint32_t c_effectIdOffset = 0x105;  // CEffect::_id (int16), the Effects.kwd id (20 Flame Round Room, seen)
    const uint32_t c_elementIdOffset = 0x101;  // CEffectElement::word_101, the EffectElements.kwd id (265, seen)
    const uint32_t c_elementLifeOffset = 0x109;  // CEffectElement::dword_109, life left (counts down, seen)
    const uint32_t c_elementParentOffset = 0x111;  // CEffectElement::word_111, sceneEffects slot of its CEffect (seen)

    uintptr_t vtableOf(const dk2::CBridgeThing *t) { return *(const uintptr_t *) t; }
    uint32_t entryHandle(const uint8_t *entry);  // below (v43)

    // v45: the hand selection box (Research\Hand-Selection-Boxes.md, checked live 2026-12-05). The player interface
    // works out the rectangle each frame and sub_40ACD0 hands it to the CBridge (an engine interface), which keeps it
    // at +0x10 and +0x4E and the allowed flag at +0x36; createMeshes (0x43D501) uses +0x10, or +0x4E when +0x10 is
    // empty. Offsets are read raw: the generated CBridge struct has no names for them
    const uint32_t c_selRectOffset = 0x10;  // CBridge: AABB x1, y1, x2, y2 (tiles, x2 / y2 exclusive)
    const uint32_t c_selRect2Offset = 0x4E;  // CBridge: the second copy createMeshes falls back to
    const uint32_t c_selAllowedOffset = 0x36;  // CBridge: int, 1 = allowed
    const uint32_t c_selHandModeOffset = 0x13DB;  // CDefaultPlayerInterface: int, the hand mode (jump table 0x40BFC0)
    const uint32_t c_selFlagsOffset = 0x132E;  // CDefaultPlayerInterface: byte, the selection flags

    // v46: the hover box piece (a CLight in sceneEffects, slot at CBridge +0x33E; live-checked 2026-12-05)
    const uint32_t c_hoverPieceOffset = 0x33E;  // CBridge: uint16 sceneEffects slot
    const uint32_t c_pieceVisibleOffset = 0xD5;  // piece: byte, bit 0 = shown (set by CBridge::fun_43B220)
    const uint32_t c_piecePosOffset = 0xD6;  // piece: Vec3i, 1/4096 tiles (CEffectElement::init writes it)
    const uint32_t c_pieceColourOffset = 0x111;  // piece: 3 x uint16, 0x1FF on lit tiles, 0 elsewhere
    const uint32_t c_pieceEdgesOffset = 0x81;  // piece: int, edge bits; 0x20 = allowed colour

    void writeHoverBox(patch::unity_bridge::Header &h, const dk2::CDefaultPlayerInterface *player) {
        h.hoverShown = 0;
        h.hoverTile[0] = h.hoverTile[1] = 0;
        h.hoverAllowed = 0;
        if (!player) return;
        uint16_t slot = *(const uint16_t *) ((const uint8_t *) &dk2::CBridge_instance + c_hoverPieceOffset);
        if (slot == 0 || slot >= 4096) return;
        const uint8_t *piece = (const uint8_t *) dk2::sceneEffects[slot];
        if (!piece) return;
        // live 2026-12-05: with the colour words 0 DK2 still draws a thin violet line (fog-of-war rock), with 0x1FF
        // the bright blue line with a glow (reinforced wall): the colour is bright / faint, not shown / hidden
        bool visible = (piece[c_pieceVisibleOffset] & 1) != 0;
        bool bright = *(const uint16_t *) (piece + c_pieceColourOffset) != 0;
        if (!visible) return;
        const int32_t *pos = (const int32_t *) (piece + c_piecePosOffset);
        h.hoverShown = bright ? 2 : 1;
        h.hoverTile[0] = pos[0] >> 12;
        h.hoverTile[1] = pos[1] >> 12;
        h.hoverAllowed = (*(const int32_t *) (piece + c_pieceEdgesOffset) & 0x20) != 0 ? 1 : 0;
    }

    void writeSelectionBox(patch::unity_bridge::Header &h, const dk2::CDefaultPlayerInterface *player) {
        writeHoverBox(h, player);
        h.selValid = 0;
        for (int i = 0; i < 4; ++i) h.selRect[i] = 0;
        h.selAllowed = 0;
        h.selHandMode = 0;
        h.selFlags = 0;
        if (!player) return;
        const uint8_t *bridge = (const uint8_t *) &dk2::CBridge_instance;
        const int32_t *rect = (const int32_t *) (bridge + c_selRectOffset);
        if (rect[0] == rect[2] && rect[1] == rect[3]) rect = (const int32_t *) (bridge + c_selRect2Offset);
        const uint8_t *pi = (const uint8_t *) player;
        h.selHandMode = (uint32_t) *(const int32_t *) (pi + c_selHandModeOffset);
        h.selFlags = pi[c_selFlagsOffset];
        h.selAllowed = *(const int32_t *) (bridge + c_selAllowedOffset) != 0 ? 1 : 0;
        // createMeshes draws nothing when x1 == x2 and y1 == y2; a real box is at least one tile each way
        if (rect[2] <= rect[0] || rect[3] <= rect[1]) return;
        h.selValid = 1;
        for (int i = 0; i < 4; ++i) h.selRect[i] = rect[i];
    }

    void writeEffects(patch::unity_bridge::Header &h, bool worldShown) {
        using namespace patch::unity_bridge;
        h.effectsCount = 0;
        h.effectPicturesCount = 0;
        h.effectsUnnamed = 0;
        if (!worldShown) {
            h.effectsState = ES_NotInLevel;
            return;
        }
        h.effectsState = ES_Exported;
        auto *out = (Effect *) ((uint8_t *) &h + c_effectsOffset);
        auto *names = (char (*)[c_effectPictureNameSize]) ((uint8_t *) &h + c_effectPicturesOffset);
        uint32_t handles[c_maxEffectPictures];  // the handle each name in the table belongs to
        uint32_t pictures = 0, count = 0, unnamed = 0;
        for (uint32_t i = 1; i < 4096 && count < c_maxEffects; ++i) {
            const dk2::CBridgeThing *t = dk2::sceneEffects[i];
            if (!t) continue;
            uintptr_t vt = vtableOf(t);
            bool isEffect = vt == c_effectVtable;
            if (!isEffect && vt != c_effectElementVtable) continue;
            const uint8_t *p = (const uint8_t *) t;
            const dk2::CRenderInfo &ri = t->renderInfo;
            Effect &e = out[count++];
            e = Effect{};
            e.pos[0] = t->fD2_pos.x;
            e.pos[1] = t->fD2_pos.y;
            e.pos[2] = t->fD2_pos.z;
            e.kind = isEffect ? EK_Effect : EK_Element;
            if (isEffect) {
                e.id = *(const uint16_t *) (p + c_effectIdOffset);
            } else {
                e.id = *(const uint16_t *) (p + c_elementIdOffset);
                e.life = *(const int32_t *) (p + c_elementLifeOffset);
                uint16_t parent = *(const uint16_t *) (p + c_elementParentOffset);
                const dk2::CBridgeThing *pt = parent < 4096 ? dk2::sceneEffects[parent] : nullptr;
                if (pt && vtableOf(pt) == c_effectVtable) e.parentId = *(const uint16_t *) ((const uint8_t *) pt + c_effectIdOffset);
            }
            e.renderFlags = (uint8_t) ri.f4C;
            e.renderFlags2 = (uint8_t) ri.f4D;
            e.colour[0] = (uint8_t) ri.x48;
            e.colour[1] = (uint8_t) ri.y49;
            e.colour[2] = (uint8_t) ri.z4A;
            e.colour[3] = (uint8_t) ri.f4B;
            e.widthScale = ri._widthScale;
            e.heightScale = ri._heightScale;
            e.pictureCounter = pictureCounterOf(ri);
            e.sceneIndex = (uint16_t) i;
            e.riFlags = (uint8_t) ri.flags;
            e.animationId = ri.animationId;
            static_assert(offsetof(dk2::CBridgeThing, fDE_angle) == 0xE2);
            e.angle = t->fDE_angle;  // v47: 0..2047, a full turn (Research\Footprints.md)
            // v48: the sprite's own offset (CEffect::sub_439480 sets _endx per digit of a Mana / Gold Cost number;
            // Research\Mana-Numbers.md). CBridgeThing +0x7D / +0x7F
            static_assert(offsetof(dk2::CBridgeThing, renderInfo) + offsetof(dk2::CRenderInfo, _endx) == 0x7D);
            static_assert(offsetof(dk2::CBridgeThing, renderInfo) + offsetof(dk2::CRenderInfo, _endy) == 0x7F);
            e.endOffset[0] = ri._endx;
            e.endOffset[1] = ri._endy;
            // v59: the animation phase of a piece drawn as an animated model (Research\Front-End-3D.md)
            auto frame16 = [](int32_t v) { return (uint16_t) (v < 0 ? 0 : v > 0xFFFF ? 0xFFFF : v); };
            e.currentFrame = frame16(ri.currentFrame);
            e.lastFrame = frame16(ri.lastFrame);
            e.pictureIndex = 255;
            e.pictureHandle = entryHandle((const uint8_t *) ri.pWorldEntry);
            if (e.pictureHandle == 0xFFFFFFFFu) continue;
            e.entrySize[0] = *(const int32_t *) ((const uint8_t *) ri.pWorldEntry + 0x0);
            e.entrySize[1] = *(const int32_t *) ((const uint8_t *) ri.pWorldEntry + 0x4);
            uint32_t n = 0;
            while (n < pictures && handles[n] != e.pictureHandle) ++n;
            if (n == pictures) {
                if (pictures >= c_maxEffectPictures) {
                    unnamed++;
                    continue;
                }
                handles[pictures++] = e.pictureHandle;
                pictureNameOf(e.pictureHandle, names[n], c_effectPictureNameSize);
            }
            e.pictureIndex = (uint8_t) n;
        }
        h.effectsCount = count;
        h.effectPicturesCount = pictures;
        h.effectsUnnamed = unnamed;
    }

    // v43: the handle (world entry +0xF) of an entry, 0xFFFFFFFF if the pointer is null
    uint32_t entryHandle(const uint8_t *entry) {
        return entry ? *(const uint32_t *) (entry + 0xF) : 0xFFFFFFFFu;
    }

    // v43: which character of the number a picture handle is: 0..9 a digit, 10 the minus sign, -1 neither
    int digitOf(uint32_t handle) {
        const uint8_t *self = g_handIndicatorSelf;
        if (!self) return -1;
        for (uint32_t field : {c_digitEntriesWide, c_digitEntriesNarrow}) {
            const uint8_t *digits = *(const uint8_t *const *) (self + field);
            if (!digits) continue;
            for (int d = 0; d < 10; ++d)
                if (entryHandle(digits + d * 27) == handle) return d;
        }
        const uint8_t *minusBase = *(const uint8_t *const *) (self + c_minusEntryBase);
        if (minusBase && entryHandle(minusBase + c_minusEntryOffset) == handle) return 10;
        return -1;
    }

    void recordHandIcon(int x, int y, int drawMode, void *riPtr) {
        using namespace patch::unity_bridge;
        if (!g_header || !riPtr) return;
        if (g_handIconCount >= c_maxHandIcons) {
            g_handIconDropped++;
            return;
        }
        auto *ri = (dk2::CRenderInfo *) riPtr;
        char *name = g_handIconNames[g_handIconCount];
        HandIcon &r = g_handIcons[g_handIconCount++];
        r = HandIcon{};
        name[0] = '\0';
        r.x = x;
        r.y = y;
        r.widthScale = ri->_widthScale;
        r.heightScale = (int32_t) ri->_heightScale;
        r.thingKind = 255;
        r.kind = HK_Other;
        r.drawMode = (uint8_t) drawMode;
        memcpy(r.colour, (const uint8_t *) ri + 0x48, sizeof(r.colour));
        const uint8_t *entry = (const uint8_t *) ri->pWorldEntry;
        if (entry) {
            r.pictureHandle = *(const uint32_t *) (entry + 0xF);
            pictureNameOf(r.pictureHandle, name, c_handIconNameSize);
        }
        const uint8_t *indicators = *(const uint8_t *const *) c_handIndicatorEntries;
        if (entry && indicators) {
            for (int i = 0; i < c_handIndicatorCount; ++i) {
                if (*(const uint32_t *) (indicators + i * 27 + 0xF) == r.pictureHandle) {
                    r.kind = HK_Indicator;
                    r.index = (uint8_t) i;
                    return;
                }
            }
        }
        if (entry) {
            int digit = digitOf(r.pictureHandle);
            if (digit >= 0) {
                r.kind = HK_Digit;
                r.index = (uint8_t) digit;
                return;
            }
        }
        if (g_handIconThing) {
            dk2::CThing *thing = g_handIconThing;
            r.kind = HK_Thing;
            r.index = (uint8_t) g_handIconSlot;
            r.tagId = thing->f0_tagId;
            r.thingKind = (uint8_t) thing->fE_type;
            if (thing->fE_type == 0) r.typeId = ((dk2::CCreature *) thing)->typeId;
            else if (thing->fE_type == 2) r.typeId = ((dk2::CObject *) thing)->typeId;
        }
    }

    // __fastcall: ecx = the player interface, edx unused, x and y on the stack like the original's ret 8
    void __fastcall handIndicatorHook(void *self, void *, int x, int y) {
        const uint8_t *previousSelf = g_handIndicatorSelf;
        g_handIndicatorSelf = (const uint8_t *) self;
        g_handIndicatorDepth++;
        ((HandIndicatorFn) c_handIndicatorOriginal)(self, x, y);
        g_handIndicatorDepth--;
        g_handIndicatorSelf = previousSelf;
    }

    // __fastcall: ecx = the player interface, edx unused, four arguments on the stack like the original's ret 0x10
    void __fastcall handThingIconHook(void *self, void *, void *thing, int x, int y, int slot) {
        dk2::CThing *previousThing = g_handIconThing;
        int previousSlot = g_handIconSlot;
        g_handIconThing = (dk2::CThing *) thing;
        g_handIconSlot = slot;
        ((HandThingIconFn) c_handThingIconOriginal)(self, thing, x, y, slot);
        g_handIconThing = previousThing;
        g_handIconSlot = previousSlot;
    }

    // v52: the in-game panel's pictures (Research\Panel.md): every createMeshAt draw outside the hand icons, kept
    // until the next frame is written. Names are listed once each, found by the picture's handle
    patch::unity_bridge::PanelPicture g_panel[patch::unity_bridge::c_maxPanelPictures] = {};
    uint32_t g_panelCount = 0;  // since the last frame was written
    uint32_t g_panelDropped = 0;
    uint32_t g_panelUnnamed = 0;
    uint32_t g_panelNamesFull = 0;
    char g_panelNames[patch::unity_bridge::c_maxPanelNames][patch::unity_bridge::c_panelNameSize] = {};
    uint32_t g_panelNameHandles[patch::unity_bridge::c_maxPanelNames] = {};
    uint32_t g_panelNamesCount = 0;

    bool startsWith(const char *s, const char *prefix) {
        for (; *prefix; ++s, ++prefix) {
            if (*s != *prefix) return false;
        }
        return true;
    }

    // the place of the handle's picture name in the frame's table, added if new. 0xFFFF = not found or table full
    uint16_t panelNameIndex(uint32_t handle) {
        using namespace patch::unity_bridge;
        for (uint32_t i = 0; i < g_panelNamesCount; ++i) {
            if (g_panelNameHandles[i] == handle) return (uint16_t) i;
        }
        char name[c_panelNameSize];
        pictureNameOf(handle, name, sizeof(name));
        if (!name[0]) {
            g_panelUnnamed++;
            return 0xFFFF;
        }
        if (g_panelNamesCount >= c_maxPanelNames) {
            g_panelNamesFull++;
            return 0xFFFF;
        }
        memcpy(g_panelNames[g_panelNamesCount], name, sizeof(name));
        g_panelNameHandles[g_panelNamesCount] = handle;
        return (uint16_t) g_panelNamesCount++;
    }

    void recordPanelPicture(int x, int y, int layer, void *riPtr) {
        using namespace patch::unity_bridge;
        if (!g_header || !riPtr) return;
        if (g_panelCount >= c_maxPanelPictures) {
            g_panelDropped++;
            return;
        }
        auto *ri = (dk2::CRenderInfo *) riPtr;
        PanelPicture &r = g_panel[g_panelCount++];
        r = PanelPicture{};
        r.x = x;
        r.y = y;
        r.width = (int32_t) ri->_widthScale;
        r.height = (int32_t) ri->_heightScale;
        memcpy(r.colour, (const uint8_t *) ri + 0x48, sizeof(r.colour));
        r.riFlags = *(const uint32_t *) ((const uint8_t *) ri + 0x4C);
        r.layer = (uint8_t) layer;
        r.kind = PK_Picture;
        r.nameIndex = 0xFFFF;
        if (g_worldTooltipBoxDepth > 0) r.bridgeFlags |= PF_WorldTooltipBox;
        const uint8_t *entry = (const uint8_t *) ri->pWorldEntry;
        if (!entry) {
            g_panelUnnamed++;
            return;
        }
        r.nameIndex = panelNameIndex(*(const uint32_t *) (entry + 0xF));
        if (r.nameIndex == 0xFFFF) return;
        const char *name = g_panelNames[r.nameIndex];
        if (startsWith(name, "PointerInfo Page")) r.kind = PK_PointerInfoPage;
        else if (startsWith(name, "ToolTip Page")) r.kind = PK_ToolTipPage;
        // v56: gui\map\map stays PK_Picture: it is the mini map's frame (the level picture is a PanelShape)
    }

    // __fastcall: ecx = the CBridge, edx unused, four arguments on the stack like the original's ret 0x10
    void __fastcall createMeshAtHook(void *self, void *, int x, int y, int a, void *ri) {
        if (g_handIndicatorDepth > 0) recordHandIcon(x, y, a, ri);
        else recordPanelPicture(x, y, a, ri);
        ((CreateMeshAtFn) c_createMeshAtOriginal)(self, x, y, a, ri);
    }

    // v54: the text views DK2 drew since the last frame was written (Research\Panel.md). Each view's pixels are
    // copied when it is drawn (sub_42CEE0 runs before the frame is written, and the text may change before then),
    // into a copy kept per view; its version goes up only when a row differs from the last copy
    struct TextViewCopy {
        std::vector<uint8_t> pixels;  // width * 4 bytes a row, height rows
        int32_t width = 0;
        int32_t height = 0;
        uint32_t version = 0;
    };
    struct TextViewDraw {
        const dk2::RtGuiView *view;
        patch::unity_bridge::TextView record;  // all but pixelOffset (and TF_NoPixels) filled when drawn
    };
    std::unordered_map<const dk2::RtGuiView *, TextViewCopy> g_textCopies;
    std::vector<TextViewDraw> g_textDraws;  // since the last frame was written
    uint32_t g_textViewsDropped = 0;
    uint32_t g_textVersionCounter = 0;

    // the picture handle of the view's first page, as sub_42C7D0 stored it
    int firstPageId(const dk2::RtGuiView *view) {
        if (patch::expand_surf_idx_array::enabled) {
            const int *ids = (const int *) view->Arrp31x400_ids[0];
            return ids ? ids[0] : -1;
        }
        return view->Arrp31x400_ids[0];
    }

    // copies the view's pixels into its copy; true if they could be read (32-bit view with a buffer)
    bool copyViewPixels(dk2::RtGuiView *view, TextViewCopy &copy) {
        if (!patch::gui_upload_once::hasPixels(view) || view->dwRGBBitCount != 32) return false;
        const auto *src = (const uint8_t *) view->surf.lpSurface;
        int pitch = view->surf.lPitch;
        int w = view->width, h = view->height;
        if (!src || w <= 0 || h <= 0 || pitch < w * 4) return false;
        size_t rowBytes = (size_t) w * 4;
        bool changed = copy.width != w || copy.height != h;
        if (changed) {
            copy.pixels.assign(rowBytes * h, 0);
            copy.width = w;
            copy.height = h;
        }
        for (int row = 0; row < h; ++row) {
            uint8_t *dst = copy.pixels.data() + rowBytes * row;
            const uint8_t *line = src + (size_t) pitch * row;
            if (changed || memcmp(dst, line, rowBytes) != 0) {
                memcpy(dst, line, rowBytes);
                changed = true;
            }
        }
        if (changed || copy.version == 0) copy.version = ++g_textVersionCounter;
        return true;
    }

    void recordTextView(void *playerInterface, dk2::RtGuiView *view, int x, int y, int layer, bool worldTooltip) {
        using namespace patch::unity_bridge;
        if (g_textDraws.size() >= c_maxTextViews) {
            g_textViewsDropped++;
            return;
        }
        TextViewDraw draw{view, TextView{}};
        TextView &r = draw.record;
        r.x = x;
        r.y = y;
        r.layer = (uint8_t) layer;
        if (worldTooltip) r.flags |= TF_WorldTooltip;
        // name: "<name> Page0_0" without the page part
        char name[c_panelNameSize];
        int id = firstPageId(view);
        name[0] = '\0';
        if (id >= 0) pictureNameOf((uint32_t) id, name, sizeof(name));
        const char *page = strstr(name, " Page");
        size_t len = page ? (size_t) (page - name) : strlen(name);
        if (len >= sizeof(r.name)) len = sizeof(r.name) - 1;
        memcpy(r.name, name, len);
        r.name[len] = '\0';
        TextViewCopy &copy = g_textCopies[view];
        if (copyViewPixels(view, copy)) {
            r.width = copy.width;
            r.height = copy.height;
            r.version = copy.version;
        } else {
            r.width = view->width;
            r.height = view->height;
            r.flags |= TF_NoPixels;
        }
        (void) playerInterface;
        g_textDraws.push_back(draw);
    }

    // v55: the mini map's picture (Research\Panel.md). DK2 paints it in memory (fun_41A9B0 / sub_41ADA0), then hands
    // it to CBridge's vtable +0x68 (fun_441020, "paint this surface into picture id") with the id at
    // CDefaultPlayerInterface +0x137E. That slot is pointed at paintSurfHook, which copies the mini map's pixels
    // (converted to B, G, R, A by the surface's own bit masks) and calls the original unchanged
    const uintptr_t c_paintSurfSlot = 0x66CC94 + 0x68;  // CBridge::vftable entry
    const uintptr_t c_paintSurfOriginal = 0x441020;  // CBridge::fun_441020
    const uint32_t c_miniMapIdOffset = 0x137E;  // CDefaultPlayerInterface: the mini map's picture id (seen in both)
    typedef int (__thiscall *PaintSurfFn)(void *self, int id, dk2::MySurface *surf, int a3);
    struct MiniMapCopy {
        std::vector<uint8_t> pixels;  // B, G, R, A, width * 4 bytes a row
        std::vector<uint8_t> row;  // one converted row, compared before copying
        int32_t width = 0;
        int32_t height = 0;
        uint32_t version = 0;
        uint32_t sourceBits = 0;
    };
    MiniMapCopy g_miniMap;

    // the channel's value scaled to 0..255; 255 when the mask is empty (no alpha)
    struct Channel {
        uint32_t mask = 0;
        int shift = 0;
        uint32_t max = 0;
        void init(uint32_t m) {
            mask = m;
            shift = 0;
            max = 0;
            if (!m) return;
            while (!((m >> shift) & 1)) ++shift;
            max = m >> shift;
        }
        uint8_t get(uint32_t px) const {
            if (!mask || !max) return 255;
            return (uint8_t) ((((px & mask) >> shift) * 255 + max / 2) / max);
        }
    };

    void copyMiniMap(const dk2::MySurface *surf) {
        if (!surf || !surf->lpSurface) return;
        uint32_t bits = surf->desc.dwRGBBitCount;
        int w = surf->size.w, h = surf->size.h, pitch = surf->lPitch;
        uint32_t bytesPerPx = bits / 8;
        if ((bits != 16 && bits != 24 && bits != 32) || w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
            pitch < w * (int) bytesPerPx)
            return;
        Channel r, g, b, a;
        r.init(surf->desc.dwRBitMask);
        g.init(surf->desc.dwGBitMask);
        b.init(surf->desc.dwBBitMask);
        a.init(surf->desc.dwRGBAlphaBitMask);
        size_t rowBytes = (size_t) w * 4;
        MiniMapCopy &m = g_miniMap;
        bool changed = m.width != w || m.height != h || m.sourceBits != bits;
        if (changed) {
            m.pixels.assign(rowBytes * h, 0);
            m.width = w;
            m.height = h;
            m.sourceBits = bits;
        }
        m.row.resize(rowBytes);
        const auto *src = (const uint8_t *) surf->lpSurface;
        for (int y = 0; y < h; ++y) {
            const uint8_t *line = src + (size_t) pitch * y;
            uint8_t *out = m.row.data();
            for (int x = 0; x < w; ++x) {
                uint32_t px = 0;
                memcpy(&px, line + x * bytesPerPx, bytesPerPx);
                out[x * 4 + 0] = b.get(px);
                out[x * 4 + 1] = g.get(px);
                out[x * 4 + 2] = r.get(px);
                out[x * 4 + 3] = a.get(px);
            }
            uint8_t *dst = m.pixels.data() + rowBytes * y;
            if (changed || memcmp(dst, out, rowBytes) != 0) {
                memcpy(dst, out, rowBytes);
                changed = true;
            }
        }
        if (changed || m.version == 0) m.version = ++g_textVersionCounter;
    }

    // __fastcall: ecx = the CBridge, edx unused, three arguments on the stack like the original's ret 0xC
    int __fastcall paintSurfHook(void *self, void *, int id, dk2::MySurface *surf, int a3) {
        if (g_header) {
            dk2::CDefaultPlayerInterface *player = dk2::CGameComponent_instance.gameSession.pPlayer;
            if (player && id == *(const int32_t *) ((const uint8_t *) player + c_miniMapIdOffset)) copyMiniMap(surf);
        }
        return ((PaintSurfFn) c_paintSurfOriginal)(self, id, surf, a3);
    }

    bool hookPaintSurfSlot() {
        auto *slot = (uintptr_t *) c_paintSurfSlot;
        if (*slot != c_paintSurfOriginal) {
            patch::log::err("unity-bridge: vtable slot %08X not as expected, left alone", (unsigned) c_paintSurfSlot);
            return false;
        }
        DWORD old;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
            patch::log::err("unity-bridge: VirtualProtect failed %d", GetLastError());
            return false;
        }
        *slot = (uintptr_t) &paintSurfHook;
        VirtualProtect(slot, sizeof(*slot), old, &old);
        return true;
    }

    // v56: the panel's shapes (Research\Panel.md "Step 3b"). DK2 draws the mini map's level picture, its camera
    // outline and some button rectangles with CEngine2DMeshSurface_create (0x5794B0, __cdecl, not through
    // createMeshAt). Its 3 call sites are pointed at shapeHook<site>, which copies the shape and calls the original
    const uintptr_t c_shapeCreateOriginal = 0x5794B0;
    const uintptr_t c_shapeSites[3] = {0x41CC15, 0x41C41F, 0x41F45F};  // PanelShapeSite order
    typedef int (__cdecl *ShapeCreateFn)(int nCorners, int nTriangles, const void *corners, const void *triangles,
                                         float depth, int pictureId, const float *colour, float detail, int arg9);
    patch::unity_bridge::PanelShape g_shapes[patch::unity_bridge::c_maxPanelShapes] = {};
    uint32_t g_shapeCount = 0;  // since the last frame was written
    uint32_t g_shapesDropped = 0;
    uint32_t g_shapesTooBig = 0;

    uint8_t colourByte(float c) {
        float v = c * 255.0f + 0.5f;  // DK2's constructor multiplies by 255 (0x66FA4C)
        return v <= 0.0f ? 0 : v >= 255.0f ? 255 : (uint8_t) v;
    }

    void recordShape(uint8_t site, int nCorners, int nTriangles, const void *corners, const void *triangles,
                     float depth, int pictureId, const float *colour, float detail, int arg9) {
        using namespace patch::unity_bridge;
        if (!g_header || !corners || !triangles) return;
        if (nCorners <= 0 || nTriangles <= 0 || nCorners > (int) c_maxShapeCorners ||
            nTriangles > (int) c_maxShapeTriangles) {
            g_shapesTooBig++;
            return;
        }
        if (g_shapeCount >= c_maxPanelShapes) {
            g_shapesDropped++;
            return;
        }
        PanelShape &r = g_shapes[g_shapeCount++];
        r = PanelShape{};
        r.order = g_panelCount;
        r.depth = depth;
        r.detail = detail;
        r.arg9 = arg9;
        r.colour[3] = 255;
        if (colour)
            for (int c = 0; c < 3; ++c) r.colour[c] = colourByte(colour[c]);
        r.site = site;
        r.cornerCount = (uint8_t) nCorners;
        r.triangleCount = (uint8_t) nTriangles;
        memcpy(r.corners, corners, (size_t) nCorners * 16);  // 4 floats each, as the constructor 0x578A80 copies
        memcpy(r.triangles, triangles, (size_t) nTriangles * 6);  // 3 uint16 each
        r.kind = PK_Picture;
        dk2::CDefaultPlayerInterface *player = dk2::CGameComponent_instance.gameSession.pPlayer;
        if (player && pictureId == *(const int32_t *) ((const uint8_t *) player + c_miniMapIdOffset)) r.kind = PK_MiniMap;
        r.nameIndex = pictureId >= 0 ? panelNameIndex((uint32_t) pictureId) : 0xFFFF;
    }

    template<uint8_t Site>
    int __cdecl shapeHook(int nCorners, int nTriangles, const void *corners, const void *triangles, float depth,
                          int pictureId, const float *colour, float detail, int arg9) {
        recordShape(Site, nCorners, nTriangles, corners, triangles, depth, pictureId, colour, detail, arg9);
        return ((ShapeCreateFn) c_shapeCreateOriginal)(nCorners, nTriangles, corners, triangles, depth, pictureId,
                                                         colour, detail, arg9);
    }

    void hookShapes() {
        using namespace patch::unity_bridge;
        int hooked = 0;
        hooked += redirectCall(c_shapeSites[PS_MiniMap], c_shapeCreateOriginal, (void *) &shapeHook<PS_MiniMap>);
        hooked += redirectCall(c_shapeSites[PS_CameraOutline], c_shapeCreateOriginal,
                               (void *) &shapeHook<PS_CameraOutline>);
        hooked += redirectCall(c_shapeSites[PS_Rectangle], c_shapeCreateOriginal, (void *) &shapeHook<PS_Rectangle>);
        patch::log::dbg("unity-bridge: copying the panel's shapes (v56), %d of 3 calls", hooked);
    }

    void writePanelShapes(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        uint32_t count = inLevel ? g_shapeCount : 0;
        if (count) memcpy((uint8_t *) &h + c_panelShapesOffset, g_shapes, count * sizeof(PanelShape));
        h.panelShapesCount = count;
        h.panelShapesDropped = g_shapesDropped;
        h.panelShapesTooBig = g_shapesTooBig;
        g_shapeCount = 0;
        g_shapesDropped = 0;
        g_shapesTooBig = 0;
    }

    void writeTextViews(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        uint32_t count = 0, noPixels = 0;
        uint32_t used = 0;  // bytes of the pixel area handed out this frame
        if (inLevel) {
            auto *records = (TextView *) ((uint8_t *) &h + c_textViewsOffset);
            for (TextViewDraw &draw : g_textDraws) {
                TextView r = draw.record;
                if (!(r.flags & TF_NoPixels)) {
                    auto it = g_textCopies.find(draw.view);
                    size_t bytes = it != g_textCopies.end() ? it->second.pixels.size() : 0;
                    if (bytes == 0 || used + bytes > c_textPixelsSize) {
                        r.flags |= TF_NoPixels;
                        r.version = 0;
                    } else {
                        r.pixelOffset = c_textPixelsOffset + used;
                        memcpy((uint8_t *) &h + r.pixelOffset, it->second.pixels.data(), bytes);
                        used += (uint32_t) ((bytes + 15) & ~(size_t) 15);
                    }
                }
                if (r.flags & TF_NoPixels) noPixels++;
                records[count++] = r;
            }
        }
        h.textViewsCount = count;
        h.textViewsDropped = g_textViewsDropped;
        h.textViewsNoPixels = noPixels;
        // v55: the mini map, after the text views
        h.miniMapWidth = h.miniMapHeight = 0;
        h.miniMapPixelOffset = h.miniMapVersion = 0;
        h.miniMapSourceBits = g_miniMap.sourceBits;
        size_t mapBytes = g_miniMap.pixels.size();
        if (!inLevel) {
            g_miniMap = MiniMapCopy{};  // a new level paints its own
        } else if (mapBytes && used + mapBytes <= c_textPixelsSize) {
            h.miniMapPixelOffset = c_textPixelsOffset + used;
            memcpy((uint8_t *) &h + h.miniMapPixelOffset, g_miniMap.pixels.data(), mapBytes);
            used += (uint32_t) ((mapBytes + 15) & ~(size_t) 15);
            h.miniMapWidth = g_miniMap.width;
            h.miniMapHeight = g_miniMap.height;
            h.miniMapVersion = g_miniMap.version;
        }
        g_textDraws.clear();
        g_textViewsDropped = 0;
    }

    void writePanel(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        uint32_t count = inLevel ? g_panelCount : 0;
        uint32_t names = inLevel ? g_panelNamesCount : 0;
        if (count) memcpy((uint8_t *) &h + c_panelOffset, g_panel, count * sizeof(PanelPicture));
        if (names) memcpy((uint8_t *) &h + c_panelNamesOffset, g_panelNames, names * c_panelNameSize);
        h.panelCount = count;
        h.panelDropped = g_panelDropped;
        h.panelNamesCount = names;
        h.panelUnnamed = g_panelUnnamed;
        h.panelNamesFull = g_panelNamesFull;
        g_panelCount = 0;
        g_panelDropped = 0;
        g_panelUnnamed = 0;
        g_panelNamesFull = 0;
        g_panelNamesCount = 0;
    }

    void writeHandIcons(patch::unity_bridge::Header &h, bool inLevel) {
        using namespace patch::unity_bridge;
        uint32_t count = inLevel ? g_handIconCount : 0;
        if (count) {
            memcpy((uint8_t *) &h + c_handIconsOffset, g_handIcons, count * sizeof(HandIcon));
            memcpy((uint8_t *) &h + c_handIconNamesOffset, g_handIconNames, count * c_handIconNameSize);
        }
        h.handIconsCount = count;
        h.handIconsDropped = g_handIconDropped;
        g_handIconCount = 0;
        g_handIconDropped = 0;
    }

    // points CBridge's createMeshAt vtable slot at the hook, if it still holds the original
    bool hookCreateMeshAtSlot() {
        auto *slot = (uintptr_t *) c_createMeshAtSlot;
        if (*slot != c_createMeshAtOriginal) {
            patch::log::err("unity-bridge: vtable slot %08X not as expected, left alone", (unsigned) c_createMeshAtSlot);
            return false;
        }
        DWORD old;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) {
            patch::log::err("unity-bridge: VirtualProtect failed %d", GetLastError());
            return false;
        }
        *slot = (uintptr_t) &createMeshAtHook;
        VirtualProtect(slot, sizeof(*slot), old, &old);
        return true;
    }

    void hookHandIcons() {
        // the vtable slot last: by then both callers are known to be as expected
        if (!redirectCall(c_handIndicatorSite, c_handIndicatorOriginal, (void *) &handIndicatorHook)) return;
        int hooked = 0;
        for (uintptr_t site : c_handThingIconSites)
            hooked += redirectCall(site, c_handThingIconOriginal, (void *) &handThingIconHook);
        bool slot = hookCreateMeshAtSlot();
        patch::log::dbg("unity-bridge: copying the icons beside the hand (%d of 2 thing calls, slot %d)", hooked,
                        slot ? 1 : 0);
    }

}

void patch::unity_bridge::write_frame() {
    if (!*o_unityBridge) return;
    if (!g_header) {
        // v54: a failed open is tried again every 3 s instead of never. It fails e.g. when Unity still holds an
        // older, smaller block of the same name (bridge v53 and older: 8 MB): Windows hands that one back
        if (g_retryAt && (int32_t) (GetTickCount() - g_retryAt) < 0) return;
        if (!open()) {
            g_retryAt = GetTickCount() + 3000;
            if (!g_retryAt) g_retryAt = 1;
            return;
        }
    }
    Header &h = *g_header;
    uint32_t seq = h.sequence.load(std::memory_order_relaxed);
    h.sequence.store(seq + 1, std::memory_order_relaxed);  // odd: writing
    // keeps the data writes below after the odd sequence
    std::atomic_thread_fence(std::memory_order_release);

    dk2::MyCameraState &state = dk2::g_camState;
    dk2::CCamera &camera = dk2::CBridge_instance.camera;
    bool mainMenu3d = dk2::MyResources_instance.gameCfg.useFe3d != 0;
    bool inLevel = !mainMenu3d && dk2::CGameComponent_instance.gameSession.pPlayer;
    h.frame++;
    h.timeMs = GetTickCount();
    h.flags = F_CameraValid | (inLevel ? F_InLevel : 0) | (mainMenu3d ? F_MainMenu3d : 0);
    h.pos[0] = state.v3f.x;
    h.pos[1] = state.v3f.y;
    h.pos[2] = state.v3f.z;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) h.rot[r * 3 + c] = state.m.m[r][c];
    }
    h.focal = state.ww240;
    h.viewWidth = dk2::g_sc_renderWidth;
    h.viewHeight = dk2::g_sc_renderHeight;
    h.viewLeftRight[0] = state.leftRight.x;
    h.viewLeftRight[1] = state.leftRight.y;
    h.viewTopBottom[0] = state.topBottom.x;
    h.viewTopBottom[1] = state.topBottom.y;
    h.viewCentre[0] = state.trg.x;
    h.viewCentre[1] = state.trg.y;
    h.renderLeft = dk2::g_sc_renderLeft;
    h.renderTop = dk2::g_sc_renderTop;
    h.sceneWidth = dk2::g_sc_sceneWidth;
    h.sceneHeight = dk2::g_sc_sceneHeight;
    h.worldPos[0] = camera.arrx3__worldCameraPos.x;
    h.worldPos[1] = camera.arrx3__worldCameraPos.y;
    h.worldPos[2] = camera.arrx3__worldCameraPos.z;
    h.zoom = camera.curZoomLevel;
    h.direction = camera.direction;
    // 2026-11-30: the 3D title screen is a real level too (FrontEnd3DLevel, Research\Front-End-3D.md), so its world
    // (map, lights, objects, rooms ...) is sent as well. Each writer checks the world and map itself. The hand,
    // tooltip and icons stay level-only: they belong to a player who is playing
    bool worldShown = inLevel || mainMenu3d;
    writeTiles(h, worldShown);
    writeLights(h, worldShown);
    writeBend(h, worldShown);
    writeObjects(h, worldShown);
    writeRooms(h, worldShown);
    writeCreatures(h, worldShown);
    writeTraps(h, worldShown);
    writeDoors(h, worldShown);
    writeEffects(h, worldShown);
    writeMoodIcons(h, inLevel);
    writeHandIcons(h, inLevel);
    writePanelShapes(h, inLevel);  // v56: before writePanel, which empties the picture names the shapes use
    writePanel(h, inLevel);
    writeTextViews(h, inLevel);
    h.ambient[0] = dk2::g_vec_760A98.x;
    h.ambient[1] = dk2::g_vec_760A98.y;
    h.ambient[2] = dk2::g_vec_760A98.z;
    for (int c = 0; c < 3; ++c) h.tileLightOtherColour[c] = ((const int16_t *) 0x6F29F0)[c];
    h.goldPerTile = *(const int32_t *) 0x6F25A4;  // no names for these globals yet
    h.goldPerTileHeart = *(const int32_t *) 0x6F25A8;
    h.tickPercent256 = dk2::CGameComponent_instance.gameSession.tickPercent256;
    dk2::CDefaultPlayerInterface *player = inLevel ? dk2::CGameComponent_instance.gameSession.pPlayer : nullptr;
    h.handValid = player ? 1 : 0;
    h.handThingsCount = 0;
    h.handTopTag = 0;
    h.handTopDrawn = (player && g_handDrawCalls != 0) ? 1 : 0;
    g_handDrawCalls = 0;
    h.tooltipShown = (player && g_tooltipDraws != 0) ? 1 : 0;
    h.tooltipDraws = g_tooltipDraws;
    g_tooltipDraws = 0;
    if (h.tooltipShown) {
        h.tooltipLength = g_tooltipLength;
        memcpy((char *) &h + c_tooltipTextOffset, g_tooltipText, g_tooltipLength * sizeof(uint16_t));
        for (int i = 0; i < 2; ++i) h.tooltipTextPos[i] = g_tooltipTextPos[i];
        for (int i = 0; i < 4; ++i) h.tooltipBox[i] = g_tooltipBox[i];
    } else {
        h.tooltipLength = 0;
    }
    // the font pointer gui_scale.cpp also uses for FontObj_3 (not declared in the dkii api)
    dk2::MyTextFont *font3 = player ? *(dk2::MyTextFont **) 0x00741560 : nullptr;
    h.tooltipFontHeight = font3 ? font3->getMaxHeight() : 0;
    if (player) {
        dk2::ObjUnderHand &hand = player->_underHand;
        h.handX = (int32_t) hand.x;
        h.handY = hand.y;
        h.handFineX = hand.x_if12;
        h.handFineY = hand.y_if12;
        h.handType = (uint32_t) hand.type;
        // the same choice the game makes when it draws the hand (sub_40ACD0)
        const dk2::DefaultPlayerInterfaceCursor &hover = player->ingameCursor;
        const dk2::DefaultPlayerInterfaceCursor &spell = player->f12F6;
        const dk2::DefaultPlayerInterfaceCursor &hold = player->f12DA;
        const dk2::DefaultPlayerInterfaceCursor &chosen =
                hover.currentCursorIdx != 0 ? hover : spell.currentCursorIdx != 0 ? spell : hold;
        h.pointerSet = chosen.currentCursorIdx;
        h.pointerFrame = chosen.dword_10;
        h.pointerSlot = &chosen == &hover ? PS_Hover : &chosen == &spell ? PS_Spell : PS_Hold;
        h.cursorHoverIdx = hover.currentCursorIdx;
        h.cursorHoldIdx = hold.currentCursorIdx;
        h.cursorSpellIdx = spell.currentCursorIdx;
        // the hand list, the way sub_40D670 reads it before drawing the top thing
        if (player->pCWorld && player->pCWorld->v_hasThingsInHand_5094B0(player->playerTagId)) {
            int count = player->pCWorld->v_getNumThingsInPlayerHand_5094D0(player->playerTagId);
            uint16_t top = 0;
            if (count > 0 && player->pCWorld->v_getThingInPlayerHand_5094F0(player->playerTagId, count - 1, &top)) {
                h.handThingsCount = (uint32_t) count;
                h.handTopTag = top;
            }
        }
        // MyMouse_static_getPos returns (mouse object at MyInputManagerCb +0x64) + 0x10 without checking it
        if (*(void *const *) ((const char *) &dk2::MyInputManagerCb_instance + 0x64)) {
            const dk2::Pos2i *mouse = dk2::MyMouse_static_getPos();
            h.mouseX = mouse->x;
            h.mouseY = mouse->y;
        }
    }
    writeSelectionBox(h, player);
    if (dk2::CursorDrawer_initialized) {
        h.drawerMouseX = dk2::CursorDrawer_instance.mousePos.x;
        h.drawerMouseY = dk2::CursorDrawer_instance.mousePos.y;
    }

    h.sequence.store(seq + 2, std::memory_order_release);  // even: done, publishes the writes above
}

void patch::unity_bridge::init() {
    if (!*o_unityBridge) return;
    if (redirectCall(c_handDrawSite, c_handDrawOriginal, (void *) &handDrawHook))
        patch::log::dbg("unity-bridge: counting DK2's hand-thing draws");
    if (redirectCall(c_tooltipBoxSite, c_tooltipBoxOriginal, (void *) &tooltipBoxHook))
        patch::log::dbg("unity-bridge: watching DK2's world tooltip box");
    hookMoodIcons();
    hookHandIcons();
    if (hookPaintSurfSlot()) patch::log::dbg("unity-bridge: copying the mini map (v55)");
    hookShapes();
}

void patch::unity_bridge::onViewDrawn(void *playerInterface, void *view, int x, int y, int layer) {
    if (!g_header || !playerInterface || !view) return;
    auto *player = (dk2::CDefaultPlayerInterface *) playerInterface;
    bool worldTooltip = view == &player->_tooltip && isWorldTooltip(playerInterface);
    recordTextView(playerInterface, (dk2::RtGuiView *) view, x, y, layer, worldTooltip);  // v54
    if (!worldTooltip) return;
    uint32_t length = 0;
    while (length < c_maxTooltipText && dk2::g_wchar_buf[length] != 0) ++length;
    memcpy(g_tooltipText, dk2::g_wchar_buf, length * sizeof(uint16_t));
    g_tooltipLength = length;
    g_tooltipTextPos[0] = x;
    g_tooltipTextPos[1] = y;
    for (int i = 0; i < 4; ++i) g_tooltipBox[i] = g_pendingBox[i];
    g_tooltipDraws++;
}
