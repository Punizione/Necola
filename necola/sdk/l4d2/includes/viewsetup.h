#pragma once

#include "../../utils/Vector.h"

#include <cstddef>
#include <cstdint>

enum ClearFlags_t
{
    VIEW_CLEAR_COLOR = 0x1,
    VIEW_CLEAR_DEPTH = 0x2,
    VIEW_CLEAR_FULL_TARGET = 0x4,
    VIEW_NO_DRAW = 0x8,
    VIEW_CLEAR_OBEY_STENCIL = 0x10,
    VIEW_CLEAR_STENCIL = 0x20,
};

enum RenderViewInfo_t
{
    RENDERVIEW_UNSPECIFIED = 0,
    RENDERVIEW_DRAWVIEWMODEL = (1 << 0),
    RENDERVIEW_DRAWHUD = (1 << 1),
    RENDERVIEW_SUPPRESSMONITORRENDERING = (1 << 2),
};

// Retail L4D2's current x86 client copies 0xD0 bytes for CViewSetup.  Public
// SDK definitions are shorter and place fov at the wrong offset.  Only the
// prefix whose offsets have been verified against the installed client.dll is
// named here; the build-specific tail remains opaque so feature code cannot
// accidentally depend on an unverified flag layout.
class CViewSetup
{
public:
    int x;
    int m_nUnscaledX;
    int y;
    int m_nUnscaledY;
    int width;
    int m_nUnscaledWidth;
    int height;
    int m_nUnscaledHeight;

    std::uint8_t m_bOrtho;
    std::uint8_t m_orthoPadding[3];
    float m_OrthoLeft;
    float m_OrthoTop;
    float m_OrthoRight;
    float m_OrthoBottom;

    float fov;
    float fovViewmodel;

    Vector origin;
    Vector angles;

    float zNear;
    float zFar;
    float zNearViewmodel;
    float zFarViewmodel;

    std::uint8_t m_bRenderToSubrectOfLargerScreen;
    std::uint8_t m_subrectPadding[3];
    float m_flAspectRatio;

    std::uint8_t m_bOffCenter;
    std::uint8_t m_offCenterPadding[3];
    float m_flOffCenterTop;
    float m_flOffCenterBottom;
    float m_flOffCenterLeft;
    float m_flOffCenterRight;

    std::uint8_t m_retailOpaqueTail[0x50];
};

static_assert(offsetof(CViewSetup, fov) == 0x34,
              "Unexpected retail L4D2 CViewSetup::fov offset");
static_assert(offsetof(CViewSetup, m_flAspectRatio) == 0x68,
              "Unexpected retail L4D2 CViewSetup::aspect offset");
static_assert(offsetof(CViewSetup, m_bOffCenter) == 0x6C,
              "Unexpected retail L4D2 CViewSetup::off-center offset");
static_assert(sizeof(CViewSetup) == 0xD0,
              "Unexpected retail L4D2 CViewSetup size");
