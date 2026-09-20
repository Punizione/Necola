#pragma once

#include "../../utils/Math.h"
#include "../includes/const.h"

#include <cstddef>
#include <cstdint>

typedef unsigned char byte;
typedef float Quaternion[4];
typedef float RadianEuler[3];

#define MAX_QPATH  260

#define BONE_CALCULATE_MASK             0x1F
#define BONE_PHYSICALLY_SIMULATED       0x01    // bone is physically simulated when physics are active
#define BONE_PHYSICS_PROCEDURAL         0x02    // procedural when physics is active
#define BONE_ALWAYS_PROCEDURAL          0x04    // bone is always procedurally animated
#define BONE_SCREEN_ALIGN_SPHERE        0x08    // bone aligns to the screen, not constrained in motion.
#define BONE_SCREEN_ALIGN_CYLINDER      0x10    // bone aligns to the screen, constrained by it's own axis.

#define BONE_USED_MASK                  0x0007FF00
#define BONE_USED_BY_ANYTHING           0x0007FF00
#define BONE_USED_BY_HITBOX             0x00000100    // bone (or child) is used by a hit box
#define BONE_USED_BY_ATTACHMENT         0x00000200    // bone (or child) is used by an attachment point
#define BONE_USED_BY_VERTEX_MASK        0x0003FC00
#define BONE_USED_BY_VERTEX_LOD0        0x00000400    // bone (or child) is used by the toplevel model via skinned vertex
#define BONE_USED_BY_VERTEX_LOD1        0x00000800    
#define BONE_USED_BY_VERTEX_LOD2        0x00001000  
#define BONE_USED_BY_VERTEX_LOD3        0x00002000
#define BONE_USED_BY_VERTEX_LOD4        0x00004000
#define BONE_USED_BY_VERTEX_LOD5        0x00008000
#define BONE_USED_BY_VERTEX_LOD6        0x00010000
#define BONE_USED_BY_VERTEX_LOD7        0x00020000
#define BONE_USED_BY_BONE_MERGE         0x00040000    // bone is available for bone merge to occur against it

#define BONE_USED_BY_VERTEX_AT_LOD(lod) ( BONE_USED_BY_VERTEX_LOD0 << (lod) )
#define BONE_USED_BY_ANYTHING_AT_LOD(lod) ( ( BONE_USED_BY_ANYTHING & ~BONE_USED_BY_VERTEX_MASK ) | BONE_USED_BY_VERTEX_AT_LOD(lod) )

#define MAX_NUM_LODS 8
#define MAXSTUDIOBONES		128		// total bones actually used

inline constexpr int STUDIO_PROC_JIGGLE = 5;
inline constexpr int STUDIOHDR_FLAGS_STATIC_PROP = 0x10;

#define BONE_TYPE_MASK                  0x00F00000
#define BONE_FIXED_ALIGNMENT            0x00100000    // bone can't spin 360 degrees, all interpolation is normalized around a fixed orientation

#define BONE_HAS_SAVEFRAME_POS          0x00200000    // Vector48
#define BONE_HAS_SAVEFRAME_ROT64        0x00400000    // Quaternion64
#define BONE_HAS_SAVEFRAME_ROT32        0x00800000    // Quaternion32


#define HITGROUP_GENERIC 0
#define HITGROUP_HEAD 1
#define HITGROUP_CHEST 2
#define HITGROUP_STOMACH 3
#define HITGROUP_LEFTARM 4    
#define HITGROUP_RIGHTARM 5
#define HITGROUP_LEFTLEG 6
#define HITGROUP_RIGHTLEG 7
#define HITGROUP_GEAR 10

enum modtype_t
{
    mod_bad = 0,
    mod_brush,
    mod_sprite,
    mod_studio
};

enum Hitboxes
{
	HITBOX_HEAD,
	HITBOX_NECK,
	HITBOX_PELVIS,
	HITBOX_STOMACH,
	HITBOX_LOWER_CHEST,
	HITBOX_CHEST,
	HITBOX_UPPER_CHEST,
	HITBOX_RIGHT_THIGH,
	HITBOX_LEFT_THIGH,
	HITBOX_RIGHT_CALF,
	HITBOX_LEFT_CALF,
	HITBOX_RIGHT_FOOT,
	HITBOX_LEFT_FOOT,
	HITBOX_RIGHT_HAND,
	HITBOX_LEFT_HAND,
	HITBOX_RIGHT_UPPER_ARM,
	HITBOX_RIGHT_FOREARM,
	HITBOX_LEFT_UPPER_ARM,
	HITBOX_LEFT_FOREARM,
	HITBOX_MAX
};


typedef std::uint16_t MDLHandle_t;


struct mstudiobone_t
{
	int                    sznameindex;
	inline char * const    pszName(void) const { return ((char *)this) + sznameindex; }
	int                    parent;
	int                    bonecontroller[6];    // bone controller index, -1 == none
	Vector                 pos;
	Quaternion             quat;
	RadianEuler            rot;
	// compression scale
	Vector                 posscale;
	Vector                 rotscale;

	matrix3x4_t            poseToBone;
	Quaternion             qAlignment;
	int                    flags;
	int                    proctype;
	int                    procindex;
	mutable int            physicsbone;
	inline void *          pProcedure() const { if (procindex == 0) return NULL; else return  (void *)(((byte *)this) + procindex); };
	int                    surfacepropidx;
	inline char * const    pszSurfaceProp(void) const { return ((char *)this) + surfacepropidx; }
	inline int             GetSurfaceProp(void) const { return surfacepropLookup; }

	int                    contents;
	int                    surfacepropLookup;
	int                    m_iPad01[7];

	mstudiobone_t() {}
private:
	// No copy constructors allowed
	mstudiobone_t(const mstudiobone_t& vOther);
};


struct mstudiobbox_t
{
    int         bone;
    int         group;
    Vector      bbmin;
    Vector      bbmax;
    int         szhitboxnameindex;
    int32_t     m_iPad01[3];
    float       m_flRadius;
    int32_t     m_iPad02[4];

    const char* GetName()
    {
        if(!szhitboxnameindex) return nullptr;
        return (const char*)((uint8_t*)this + szhitboxnameindex);
    }
};

struct mstudiohitboxset_t
{
    int    sznameindex;
    int    numhitboxes;
    int    hitboxindex;

    const char* GetName()
    {
        if(!sznameindex) return nullptr;
        return (const char*)((uint8_t*)this + sznameindex);
    }

    mstudiobbox_t* GetHitbox(int i)
    {
        if(i > numhitboxes) return nullptr;
        return (mstudiobbox_t*)((uint8_t*)this + hitboxindex) + i;
    }
};

struct model_t
{
    void*   fnHandle;               //0x0000 
    char    szName[260];            //0x0004 
    __int32 nLoadFlags;             //0x0108 
    __int32 nServerCount;           //0x010C 
    __int32 type;                   //0x0110 
    __int32 flags;                  //0x0114 
    Vector  vecMins;                //0x0118 
    Vector  vecMaxs;                //0x0124 
    float   radius;                 //0x0130 
    MDLHandle_t studio;             //0x0134 - retail engine.dll GetCacheHandle
    char    pad[0x1A];              //0x0136
};//Size=0x0150

static_assert(offsetof(model_t, studio) == 0x134,
              "Retail L4D2 model_t::studio offset changed");
static_assert(sizeof(model_t) == 0x150,
              "Retail L4D2 model_t size changed");

struct mstudio_boneweight_t
{
    float weight[3];
    char bone[3];
    byte numbones;
};

struct mstudiovertex_t
{
    mstudio_boneweight_t m_BoneWeights;
    Vector m_vecPosition;
    Vector m_vecNormal;
    Vector2D m_vecTexCoord;
};

struct mstudiomodel_t;

struct mstudio_modelvertexdata_t
{
    const mstudiovertex_t* pVertexData;
    const void* pTangentData;

    int GetGlobalVertexIndex(int i) const;
    const mstudiovertex_t* Vertex(int i) const;
};

struct mstudio_meshvertexdata_t
{
    const mstudio_modelvertexdata_t* modelvertexdata;
    int numLODVertexes[MAX_NUM_LODS];
};

struct mstudiomesh_t
{
    int material;
    int modelindex;
    int numvertices;
    int vertexoffset;
    int numflexes;
    int flexindex;
    int materialtype;
    int materialparam;
    int meshid;
    Vector center;
    mstudio_meshvertexdata_t vertexdata;
    int unused[8];
};

struct mstudiomodel_t
{
    char name[64];
    int type;
    float boundingradius;
    int nummeshes;
    int meshindex;
    int numvertices;
    int vertexindex;
    int tangentsindex;
    int numattachments;
    int attachmentindex;
    int numeyeballs;
    int eyeballindex;
    mstudio_modelvertexdata_t vertexdata;
    int unused[8];

    mstudiomesh_t* pMesh(int i) const
    {
        if (i < 0 || i >= nummeshes) return nullptr;
        return reinterpret_cast<mstudiomesh_t*>(
            reinterpret_cast<byte*>(const_cast<mstudiomodel_t*>(this))
            + meshindex) + i;
    }
};

inline int mstudio_modelvertexdata_t::GetGlobalVertexIndex(int i) const
{
    const auto* model = reinterpret_cast<const mstudiomodel_t*>(
        reinterpret_cast<const byte*>(this)
        - offsetof(mstudiomodel_t, vertexdata));
    return i + model->vertexindex / static_cast<int>(sizeof(mstudiovertex_t));
}

inline const mstudiovertex_t* mstudio_modelvertexdata_t::Vertex(int i) const
{
    return pVertexData ? pVertexData + GetGlobalVertexIndex(i) : nullptr;
}

struct mstudiobodyparts_t
{
    int sznameindex;
    int nummodels;
    int base;
    int modelindex;

    mstudiomodel_t* pModel(int i) const
    {
        if (i < 0 || i >= nummodels) return nullptr;
        return reinterpret_cast<mstudiomodel_t*>(
            reinterpret_cast<byte*>(const_cast<mstudiobodyparts_t*>(this))
            + modelindex) + i;
    }
};

struct vertexFileHeader_t
{
    int id;
    int version;
    int checksum;
    int numLODs;
    int numLODVertexes[MAX_NUM_LODS];
    int numFixups;
    int fixupTableStart;
    int vertexDataStart;
    int tangentDataStart;

    const mstudiovertex_t* GetVertexData() const
    {
        if (vertexDataStart <= 0) return nullptr;
        return reinterpret_cast<const mstudiovertex_t*>(
            reinterpret_cast<const byte*>(this) + vertexDataStart);
    }
};

static_assert(sizeof(mstudio_boneweight_t) == 0x10);
static_assert(offsetof(mstudiovertex_t, m_vecTexCoord) == 0x28);
static_assert(sizeof(mstudiovertex_t) == 0x30);
static_assert(offsetof(mstudiomesh_t, vertexdata) == 0x30);
static_assert(offsetof(mstudiomesh_t, vertexdata)
              + offsetof(mstudio_meshvertexdata_t, numLODVertexes) == 0x34);
static_assert(sizeof(mstudiomesh_t) == 0x74);
static_assert(offsetof(mstudiomodel_t, nummeshes) == 0x48);
static_assert(offsetof(mstudiomodel_t, vertexindex) == 0x54);
static_assert(offsetof(mstudiomodel_t, vertexdata) == 0x6C);
static_assert(sizeof(mstudiomodel_t) == 0x94);
static_assert(sizeof(mstudiobodyparts_t) == 0x10);
static_assert(sizeof(vertexFileHeader_t) == 0x40);

// Only the retail-verified prefix currently used by Necola is represented.
// Do not treat sizeof(studiohdr_t) as the full on-disk studio header size.
inline constexpr std::size_t STUDIOHDR_VERIFIED_PREFIX_SIZE = 0xF0;

class studiohdr_t
{
public:
    __int32 id;                     //0x0000 
    __int32 version;                //0x0004 
    long    checksum;               //0x0008 
    char    szName[64];             //0x000C 
    __int32 length;                 //0x004C 
    Vector  vecEyePos;              //0x0050 
    Vector  vecIllumPos;            //0x005C 
    Vector  vecHullMin;             //0x0068 
    Vector  vecHullMax;             //0x0074 
    Vector  vecBBMin;               //0x0080 
    Vector  vecBBMax;               //0x008C 
    __int32 flags;                  //0x0098 
    __int32 numbones;               //0x009C 
    __int32 boneindex;              //0x00A0 
    __int32 numbonecontrollers;     //0x00A4 
    __int32 bonecontrollerindex;    //0x00A8 
    __int32 numhitboxsets;          //0x00AC 
    __int32 hitboxsetindex;         //0x00B0 
    __int32 numlocalanim;           //0x00B4 
    __int32 localanimindex;         //0x00B8 
    __int32 numlocalseq;            //0x00BC 
    __int32 localseqindex;          //0x00C0 
    __int32 activitylistversion;    //0x00C4 
    __int32 eventsindexed;          //0x00C8 
    __int32 numtextures;            //0x00CC 
    __int32 textureindex;           //0x00D0
    __int32 numcdtextures;          //0x00D4
    __int32 cdtextureindex;         //0x00D8
    __int32 numskinref;             //0x00DC
    __int32 numskinfamilies;        //0x00E0
    __int32 skinindex;              //0x00E4
    __int32 numbodyparts;           //0x00E8
    __int32 bodypartindex;          //0x00EC

    mstudiohitboxset_t* GetHitboxSet(int i)
    {
        if(i > numhitboxsets) return nullptr;
        return (mstudiohitboxset_t*)((uint8_t*)this + hitboxsetindex) + i;
    }
    mstudiobone_t* GetBone(int i)
    {
        if(i < 0 || i >= numbones) return nullptr;
        return (mstudiobone_t*)((uint8_t*)this + boneindex) + i;
    }
    const mstudiobone_t* GetBone(int i) const
    {
        if(i < 0 || i >= numbones) return nullptr;
        return reinterpret_cast<const mstudiobone_t*>(
            reinterpret_cast<const uint8_t*>(this) + boneindex) + i;
    }

    mstudiobodyparts_t* pBodypart(int i)
    {
        if (i < 0 || i >= numbodyparts) return nullptr;
        return reinterpret_cast<mstudiobodyparts_t*>(
            reinterpret_cast<byte*>(this) + bodypartindex) + i;
    }

};//Fields used by Necola are verified through 0x00F0

static_assert(offsetof(studiohdr_t, numtextures) == 0xCC);
static_assert(offsetof(studiohdr_t, numskinref) == 0xDC);
static_assert(offsetof(studiohdr_t, numbodyparts) == 0xE8);
static_assert(sizeof(studiohdr_t) == STUDIOHDR_VERIFIED_PREFIX_SIZE);

// Retail L4D2 x86 CModelRender::DrawModelExecute reads studiohdr_t fields
// directly through this first pointer (including flags at 0x98 and
// numflexdesc at 0x104). It is not a CStudioHdr wrapper.
struct DrawModelState_t {
    studiohdr_t* m_pStudioHdr;
    void* m_pStudioHWData;
    IClientRenderable* m_pRenderable;
    const matrix3x4_t* m_pModelToWorld;
    void* m_decals;
    int m_drawFlags;
    int m_lod;
};

static_assert(offsetof(DrawModelState_t, m_pStudioHdr) == 0x00);
static_assert(offsetof(DrawModelState_t, m_pRenderable) == 0x08);
static_assert(offsetof(DrawModelState_t, m_drawFlags) == 0x14);
static_assert(offsetof(DrawModelState_t, m_lod) == 0x18);
static_assert(sizeof(DrawModelState_t) == 0x1C);

struct ModelRenderInfo_t {
    Vector origin;
    Vector angles;
    IClientRenderable* pRenderable;
    const model_t* pModel;
    const matrix3x4_t* pModelToWorld;
    const matrix3x4_t* pLightingOffset;
    const Vector* pLightingOrigin;
    int flags;
    int entity_index;
    int skin;
    int body;
    int hitboxset;
    unsigned short instance;

    ModelRenderInfo_t()
    {
        pModelToWorld = NULL;
        pLightingOffset = NULL;
        pLightingOrigin = NULL;
    }
};

struct StaticPropRenderInfo_t {
    const matrix3x4_t* pModelToWorld;
    const void* pModel;
    IClientRenderable* pRenderable;
    Vector* pLightingOrigin;
    short skin;
    unsigned short instance;
};

struct DrawModelInfo_t {
    studiohdr_t* m_pStudioHdr;
    void* m_pHardwareData;
    void* m_Decals;
    int             m_Skin;
    int             m_Body;
    int             m_HitboxSet;
    void* m_pClientEntity;
    int             m_Lod;
    void* m_pColorMeshes;
    bool            m_bStaticLighting;
    Vector          m_vecAmbientCube[6];
    int             m_nLocalLightCount;
    LightDesc_t     m_LocalLightDescs[4];
};


struct CStudioHdr
{
    const studiohdr_t* m_studioHdr;
    void* m_vModel;

    // CUtlVector<const studiohdr_t*> m_studioHdrCache;
    // int m_sizeframeUnlockCounter;
    // int* m_frameUnlockCounter;

    // PAD(8);
    // CUtlVector<int> m_boneFlags;
    // CUtlVector<int> m_boneParent;
};
