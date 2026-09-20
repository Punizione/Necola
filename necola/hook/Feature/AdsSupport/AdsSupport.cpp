#include "AdsSupport.h"
#include "EmptyReloadController.h"
#include "AdsScopeRenderTarget.h"
#include "../../Vars.h"
#include "../SequenceModify/SequenceModify.h"
#include "../ModPolymorphism/ModPolymorphism.h"
#include "../BodygroupFix/BodygroupFix.h"
#include "../ViewModelCamera/ViewModelCameraController.h"
#include "../../../sdk/utils/FeatureConfigManager.h"
#include <algorithm>
#include <cmath>
#include <spdlog/spdlog.h>
#include <string>
#include <unordered_map>

namespace F {

static constexpr float ADS_TRANSITION_DURATION = 0.4f;
static constexpr float MIXED_TRANSITION_DURATION = 0.4f;

// Keep sequence lookup diagnostics at the point where the integer sequence is
// produced.  A later GetSequenceActivityOffset failure only tells us that the
// returned index is unusable for the current model; this context tells us which
// weapon/model produced it and whether the result was valid at lookup time.
static void LogSequenceLookupContext(C_BaseAnimating* pAnim, int activity, int sequence, const char* source) {
    if (!G::Vars.adsLog) return;

    int weaponID = -1;
    int weaponEntIndex = -1;
    const char* weaponClass = "<none>";
    if (I::EngineClient && I::ClientEntityList
        && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList
            ->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        C_TerrorWeapon* weapon = pLocal ? pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>() : nullptr;
        if (weapon) {
            weaponID = weapon->GetWeaponID();
            weaponEntIndex = weapon->entindex();
            ClientClass* weaponClientClass = weapon->GetClientClass();
            if (weaponClientClass && weaponClientClass->m_pNetworkName) {
                weaponClass = weaponClientClass->m_pNetworkName;
            }
        }
    }

    int modelIndex = -1;
    const char* modelName = "<none>";
    int rawNumLocalSequences = -1;
    int resolvedActivity = -1;
    bool sequenceInRawLocalRange = false;
    if (pAnim) {
        modelIndex = pAnim->m_nModelIndex();
        const model_t* model = pAnim->GetModel();
        if (model && I::ModelInfo) {
            modelName = I::ModelInfo->GetModelName(model);
            const studiohdr_t* studio = I::ModelInfo->GetStudiomodel(model);
            if (studio) rawNumLocalSequences = studio->numlocalseq;
        }
        sequenceInRawLocalRange = sequence >= 0
            && rawNumLocalSequences >= 0
            && sequence < rawNumLocalSequences;
        if (sequenceInRawLocalRange) {
            resolvedActivity = pAnim->GetSequenceActivityOffset(sequence);
        }
    }

    // An included/virtual model can expose no sequences in its raw studiohdr_t
    // while CStudioHdr still resolves a valid engine sequence from an included
    // model. Keep that state distinct from a genuinely negative lookup result,
    // and suppress identical per-frame diagnostics for a short interval.
    const bool engineSequenceOutsideRawLocal =
        sequence >= 0 && !sequenceInRawLocalRange;
    const float currentTime = I::GlobalVars ? I::GlobalVars->curtime : -1.0f;
    const char* normalizedSource = source ? source : "<unknown>";
    static thread_local std::string lastSource;
    static thread_local int lastActivity = -1;
    static thread_local int lastSequence = -1;
    static thread_local int lastRawNumLocalSequences = -2;
    static thread_local int lastModelIndex = -1;
    static thread_local int lastWeaponEntIndex = -1;
    static thread_local float lastLogTime = -1.0f;
    const bool sameContext = lastSource == normalizedSource
        && lastActivity == activity
        && lastSequence == sequence
        && lastRawNumLocalSequences == rawNumLocalSequences
        && lastModelIndex == modelIndex
        && lastWeaponEntIndex == weaponEntIndex;
    if (sameContext && currentTime >= 0.0f && lastLogTime >= 0.0f
        && currentTime >= lastLogTime
        && currentTime - lastLogTime < 0.25f) {
        return;
    }
    lastSource = normalizedSource;
    lastActivity = activity;
    lastSequence = sequence;
    lastRawNumLocalSequences = rawNumLocalSequences;
    lastModelIndex = modelIndex;
    lastWeaponEntIndex = weaponEntIndex;
    lastLogTime = currentTime;

    spdlog::info(
        "[ADS] SequenceLookup: source={} requestAct={} resultSeq={} resultAct={} "
        "rawLocalRange={} rawNumLocalSeq={} engineSeqOutsideRawLocal={} "
        "weaponID={} weaponEnt={} weaponClass={} "
        "modelIndex={} model={}",
        normalizedSource, activity, sequence, resolvedActivity,
        sequenceInRawLocalRange, rawNumLocalSequences,
        engineSequenceOutsideRawLocal, weaponID, weaponEntIndex, weaponClass,
        modelIndex, modelName ? modelName : "<unnamed>");
}

// Human-readable runtime mode name for AdsLog lines (not for gameplay logic).
static const char* RuntimeModeName(F::AdsSupport::AdsRuntimeMode mode) {
    switch (mode) {
        case F::AdsSupport::AdsRuntimeMode::ModeASequence:    return "ModeASequence";
        case F::AdsSupport::AdsRuntimeMode::ModeBBodygroup:   return "ModeBBodygroup";
        case F::AdsSupport::AdsRuntimeMode::ModeCAddonCamera: return "ModeCAddonCamera";
        default:                                              return "None";
    }
}

static bool IsFiniteModeCVector(const Vector& value) {
    return std::isfinite(value.x) && std::isfinite(value.y)
        && std::isfinite(value.z);
}

static void BuildModeCViewBasis(const Vector& angles, Vector& forward,
        Vector& right, Vector& up) {
    const float pitch = DEG2RADF(angles.x);
    const float yaw = DEG2RADF(angles.y);
    const float roll = DEG2RADF(angles.z);
    const float sp = std::sin(pitch), cp = std::cos(pitch);
    const float sy = std::sin(yaw), cy = std::cos(yaw);
    const float sr = std::sin(roll), cr = std::cos(roll);

    forward = Vector{cp * cy, cp * sy, -sp};
    right = Vector{-sr * sp * cy + cr * sy,
                   -sr * sp * sy - cr * cy,
                   -sr * cp};
    up = Vector{cr * sp * cy + sr * sy,
                cr * sp * sy - sr * cy,
                cr * cp};
}

static bool IsSupportedMeleeWeaponId(int weaponId);

// Activity enum value → name string map for all Necola custom activities (>= 2001).
// Used to look up sequences by activity name in raw model data, bypassing the engine's
// CActivityToSequenceMapping cache which doesn't include custom activities.
static const std::unordered_map<int, const char*>& GetActivityNameMap() {
    static const std::unordered_map<int, const char*> map = {
        // ADS Level 1 extended
        { ACT_PRIMARY_VM_MELEE,          "ACT_PRIMARY_VM_MELEE" },
        { ACT_PRIMARY_VM_INSPECT,        "ACT_PRIMARY_VM_INSPECT" },
        { ACT_PRIMARY_VM_DRYFIRE_LEFT,   "ACT_PRIMARY_VM_DRYFIRE_LEFT" },
        { ACT_PRIMARY_VM_RELOAD_EMPTY,   "ACT_PRIMARY_VM_RELOAD_EMPTY" },
        { ACT_PRIMARY_VM_RELOAD_LOOP,    "ACT_PRIMARY_VM_RELOAD_LOOP" },
        { ACT_PRIMARY_VM_RELOAD_END,     "ACT_PRIMARY_VM_RELOAD_END" },
        { ACT_PRIMARY_VM_IDLE_TO_NEXT,   "ACT_PRIMARY_VM_IDLE_TO_NEXT" },
        // ADS Level 2 extended
        { ACT_SECONDARY_VM_MELEE,        "ACT_SECONDARY_VM_MELEE" },
        { ACT_SECONDARY_VM_INSPECT,      "ACT_SECONDARY_VM_INSPECT" },
        { ACT_SECONDARY_VM_DRYFIRE_LEFT, "ACT_SECONDARY_VM_DRYFIRE_LEFT" },
        { ACT_SECONDARY_VM_RELOAD_EMPTY, "ACT_SECONDARY_VM_RELOAD_EMPTY" },
        { ACT_SECONDARY_VM_RELOAD_LOOP,  "ACT_SECONDARY_VM_RELOAD_LOOP" },
        { ACT_SECONDARY_VM_RELOAD_END,   "ACT_SECONDARY_VM_RELOAD_END" },
        { ACT_SECONDARY_VM_IDLE_TO_NEXT, "ACT_SECONDARY_VM_IDLE_TO_NEXT" },
        // ADS Level 3
        { ACT_TERTIARY_VM_IDLE,             "ACT_TERTIARY_VM_IDLE" },
        { ACT_TERTIARY_VM_PRIMARYATTACK,    "ACT_TERTIARY_VM_PRIMARYATTACK" },
        { ACT_TERTIARY_VM_SECONDARYATTACK,  "ACT_TERTIARY_VM_SECONDARYATTACK" },
        { ACT_TERTIARY_VM_RELOAD,           "ACT_TERTIARY_VM_RELOAD" },
        { ACT_TERTIARY_VM_DRYFIRE,          "ACT_TERTIARY_VM_DRYFIRE" },
        { ACT_TERTIARY_VM_IDLE_LOWERED,     "ACT_TERTIARY_VM_IDLE_LOWERED" },
        { ACT_TERTIARY_VM_IDLE_TO_LOWERED,  "ACT_TERTIARY_VM_IDLE_TO_LOWERED" },
        { ACT_TERTIARY_VM_LOWERED_TO_IDLE,  "ACT_TERTIARY_VM_LOWERED_TO_IDLE" },
        { ACT_TERTIARY_VM_MELEE,            "ACT_TERTIARY_VM_MELEE" },
        { ACT_TERTIARY_VM_INSPECT,          "ACT_TERTIARY_VM_INSPECT" },
        { ACT_TERTIARY_VM_DRYFIRE_LEFT,     "ACT_TERTIARY_VM_DRYFIRE_LEFT" },
        { ACT_TERTIARY_VM_RELOAD_EMPTY,     "ACT_TERTIARY_VM_RELOAD_EMPTY" },
        { ACT_TERTIARY_VM_RELOAD_LOOP,      "ACT_TERTIARY_VM_RELOAD_LOOP" },
        { ACT_TERTIARY_VM_RELOAD_END,       "ACT_TERTIARY_VM_RELOAD_END" },
        { ACT_TERTIARY_VM_IDLE_TO_NEXT,     "ACT_TERTIARY_VM_IDLE_TO_NEXT" },
        // ADS Level 4
        { ACT_FOURTH_VM_IDLE,               "ACT_FOURTH_VM_IDLE" },
        { ACT_FOURTH_VM_PRIMARYATTACK,      "ACT_FOURTH_VM_PRIMARYATTACK" },
        { ACT_FOURTH_VM_SECONDARYATTACK,    "ACT_FOURTH_VM_SECONDARYATTACK" },
        { ACT_FOURTH_VM_RELOAD,             "ACT_FOURTH_VM_RELOAD" },
        { ACT_FOURTH_VM_DRYFIRE,            "ACT_FOURTH_VM_DRYFIRE" },
        { ACT_FOURTH_VM_IDLE_LOWERED,       "ACT_FOURTH_VM_IDLE_LOWERED" },
        { ACT_FOURTH_VM_IDLE_TO_LOWERED,    "ACT_FOURTH_VM_IDLE_TO_LOWERED" },
        { ACT_FOURTH_VM_LOWERED_TO_IDLE,    "ACT_FOURTH_VM_LOWERED_TO_IDLE" },
        { ACT_FOURTH_VM_MELEE,              "ACT_FOURTH_VM_MELEE" },
        { ACT_FOURTH_VM_INSPECT,            "ACT_FOURTH_VM_INSPECT" },
        { ACT_FOURTH_VM_DRYFIRE_LEFT,       "ACT_FOURTH_VM_DRYFIRE_LEFT" },
        { ACT_FOURTH_VM_RELOAD_EMPTY,       "ACT_FOURTH_VM_RELOAD_EMPTY" },
        { ACT_FOURTH_VM_RELOAD_LOOP,        "ACT_FOURTH_VM_RELOAD_LOOP" },
        { ACT_FOURTH_VM_RELOAD_END,         "ACT_FOURTH_VM_RELOAD_END" },
        { ACT_FOURTH_VM_IDLE_TO_NEXT,       "ACT_FOURTH_VM_IDLE_TO_NEXT" },
        // ADS Level 1-4 melee-specific activities
        { ACT_TERTIARY_VM_DRAW,             "ACT_TERTIARY_VM_DRAW" },
        { ACT_FOURTH_VM_DRAW,               "ACT_FOURTH_VM_DRAW" },
        { ACT_PRIMARY_VM_HITCENTER,         "ACT_PRIMARY_VM_HITCENTER" },
        { ACT_SECONDARY_VM_HITCENTER,       "ACT_SECONDARY_VM_HITCENTER" },
        { ACT_TERTIARY_VM_HITCENTER,        "ACT_TERTIARY_VM_HITCENTER" },
        { ACT_FOURTH_VM_HITCENTER,          "ACT_FOURTH_VM_HITCENTER" },
        { ACT_PRIMARY_VM_HITLEFT,           "ACT_PRIMARY_VM_HITLEFT" },
        { ACT_SECONDARY_VM_HITLEFT,         "ACT_SECONDARY_VM_HITLEFT" },
        { ACT_TERTIARY_VM_HITLEFT,          "ACT_TERTIARY_VM_HITLEFT" },
        { ACT_FOURTH_VM_HITLEFT,            "ACT_FOURTH_VM_HITLEFT" },
        { ACT_PRIMARY_VM_HITRIGHT,          "ACT_PRIMARY_VM_HITRIGHT" },
        { ACT_SECONDARY_VM_HITRIGHT,        "ACT_SECONDARY_VM_HITRIGHT" },
        { ACT_TERTIARY_VM_HITRIGHT,         "ACT_TERTIARY_VM_HITRIGHT" },
        { ACT_FOURTH_VM_HITRIGHT,           "ACT_FOURTH_VM_HITRIGHT" },
        { ACT_VM_SWINGHARD_LAYER,           "ACT_VM_SWINGHARD_LAYER" },
        { ACT_PRIMARY_VM_SWINGHARD_LAYER,   "ACT_PRIMARY_VM_SWINGHARD_LAYER" },
        { ACT_SECONDARY_VM_SWINGHARD_LAYER, "ACT_SECONDARY_VM_SWINGHARD_LAYER" },
        { ACT_TERTIARY_VM_SWINGHARD_LAYER,  "ACT_TERTIARY_VM_SWINGHARD_LAYER" },
        { ACT_FOURTH_VM_SWINGHARD_LAYER,    "ACT_FOURTH_VM_SWINGHARD_LAYER" },
        { ACT_PRIMARY_VM_SHOOT_LAYER,       "ACT_PRIMARY_VM_SHOOT_LAYER" },
        { ACT_SECONDARY_VM_SHOOT_LAYER,     "ACT_SECONDARY_VM_SHOOT_LAYER" },
        { ACT_TERTIARY_VM_SHOOT_LAYER,      "ACT_TERTIARY_VM_SHOOT_LAYER" },
        { ACT_FOURTH_VM_SHOOT_LAYER,        "ACT_FOURTH_VM_SHOOT_LAYER" },
        // MIXED transitions
        { ACT_VM_MIXED_ON,                  "ACT_VM_MIXED_ON" },
        { ACT_VM_MIXED_OFF,                 "ACT_VM_MIXED_OFF" },
        { ACT_PRIMARY_VM_MIXED_ON,          "ACT_PRIMARY_VM_MIXED_ON" },
        { ACT_PRIMARY_VM_MIXED_OFF,         "ACT_PRIMARY_VM_MIXED_OFF" },
        { ACT_SECONDARY_VM_MIXED_ON,        "ACT_SECONDARY_VM_MIXED_ON" },
        { ACT_SECONDARY_VM_MIXED_OFF,       "ACT_SECONDARY_VM_MIXED_OFF" },
        { ACT_TERTIARY_VM_MIXED_ON,         "ACT_TERTIARY_VM_MIXED_ON" },
        { ACT_TERTIARY_VM_MIXED_OFF,        "ACT_TERTIARY_VM_MIXED_OFF" },
        { ACT_FOURTH_VM_MIXED_ON,           "ACT_FOURTH_VM_MIXED_ON" },
        { ACT_FOURTH_VM_MIXED_OFF,          "ACT_FOURTH_VM_MIXED_OFF" },
        // MIXED state activities - Normal (ADS_NONE)
        { MIXED_ACT_VM_IDLE,                "MIXED_ACT_VM_IDLE" },
        { MIXED_ACT_VM_IDLE_LOWERED,        "MIXED_ACT_VM_IDLE_LOWERED" },
        { MIXED_ACT_VM_PRIMARYATTACK,       "MIXED_ACT_VM_PRIMARYATTACK" },
        { MIXED_ACT_VM_SECONDARYATTACK,     "MIXED_ACT_VM_SECONDARYATTACK" },
        { MIXED_ACT_VM_RELOAD,              "MIXED_ACT_VM_RELOAD" },
        { MIXED_ACT_VM_MELEE,               "MIXED_ACT_VM_MELEE" },
        { MIXED_ACT_VM_DRYFIRE,             "MIXED_ACT_VM_DRYFIRE" },
        { MIXED_ACT_VM_DRYFIRE_LEFT,        "MIXED_ACT_VM_DRYFIRE_LEFT" },
        { MIXED_ACT_VM_RELOAD_EMPTY,        "MIXED_ACT_VM_RELOAD_EMPTY" },
        { MIXED_ACT_VM_RELOAD_LOOP,         "MIXED_ACT_VM_RELOAD_LOOP" },
        { MIXED_ACT_VM_RELOAD_END,          "MIXED_ACT_VM_RELOAD_END" },
        // MIXED state activities - ADS Level 1
        { MIXED_ACT_PRIMARY_VM_IDLE,              "MIXED_ACT_PRIMARY_VM_IDLE" },
        { MIXED_ACT_PRIMARY_VM_IDLE_LOWERED,      "MIXED_ACT_PRIMARY_VM_IDLE_LOWERED" },
        { MIXED_ACT_PRIMARY_VM_PRIMARYATTACK,     "MIXED_ACT_PRIMARY_VM_PRIMARYATTACK" },
        { MIXED_ACT_PRIMARY_VM_SECONDARYATTACK,   "MIXED_ACT_PRIMARY_VM_SECONDARYATTACK" },
        { MIXED_ACT_PRIMARY_VM_RELOAD,            "MIXED_ACT_PRIMARY_VM_RELOAD" },
        { MIXED_ACT_PRIMARY_VM_MELEE,             "MIXED_ACT_PRIMARY_VM_MELEE" },
        { MIXED_ACT_PRIMARY_VM_DRYFIRE,           "MIXED_ACT_PRIMARY_VM_DRYFIRE" },
        { MIXED_ACT_PRIMARY_VM_DRYFIRE_LEFT,      "MIXED_ACT_PRIMARY_VM_DRYFIRE_LEFT" },
        { MIXED_ACT_PRIMARY_VM_RELOAD_EMPTY,      "MIXED_ACT_PRIMARY_VM_RELOAD_EMPTY" },
        { MIXED_ACT_PRIMARY_VM_RELOAD_LOOP,       "MIXED_ACT_PRIMARY_VM_RELOAD_LOOP" },
        { MIXED_ACT_PRIMARY_VM_RELOAD_END,        "MIXED_ACT_PRIMARY_VM_RELOAD_END" },
        // MIXED state activities - ADS Level 2
        { MIXED_ACT_SECONDARY_VM_IDLE,            "MIXED_ACT_SECONDARY_VM_IDLE" },
        { MIXED_ACT_SECONDARY_VM_IDLE_LOWERED,    "MIXED_ACT_SECONDARY_VM_IDLE_LOWERED" },
        { MIXED_ACT_SECONDARY_VM_PRIMARYATTACK,   "MIXED_ACT_SECONDARY_VM_PRIMARYATTACK" },
        { MIXED_ACT_SECONDARY_VM_SECONDARYATTACK, "MIXED_ACT_SECONDARY_VM_SECONDARYATTACK" },
        { MIXED_ACT_SECONDARY_VM_RELOAD,          "MIXED_ACT_SECONDARY_VM_RELOAD" },
        { MIXED_ACT_SECONDARY_VM_MELEE,           "MIXED_ACT_SECONDARY_VM_MELEE" },
        { MIXED_ACT_SECONDARY_VM_DRYFIRE,         "MIXED_ACT_SECONDARY_VM_DRYFIRE" },
        { MIXED_ACT_SECONDARY_VM_DRYFIRE_LEFT,    "MIXED_ACT_SECONDARY_VM_DRYFIRE_LEFT" },
        { MIXED_ACT_SECONDARY_VM_RELOAD_EMPTY,    "MIXED_ACT_SECONDARY_VM_RELOAD_EMPTY" },
        { MIXED_ACT_SECONDARY_VM_RELOAD_LOOP,     "MIXED_ACT_SECONDARY_VM_RELOAD_LOOP" },
        { MIXED_ACT_SECONDARY_VM_RELOAD_END,      "MIXED_ACT_SECONDARY_VM_RELOAD_END" },
        // MIXED state activities - ADS Level 3
        { MIXED_ACT_TERTIARY_VM_IDLE,             "MIXED_ACT_TERTIARY_VM_IDLE" },
        { MIXED_ACT_TERTIARY_VM_IDLE_LOWERED,     "MIXED_ACT_TERTIARY_VM_IDLE_LOWERED" },
        { MIXED_ACT_TERTIARY_VM_PRIMARYATTACK,    "MIXED_ACT_TERTIARY_VM_PRIMARYATTACK" },
        { MIXED_ACT_TERTIARY_VM_SECONDARYATTACK,  "MIXED_ACT_TERTIARY_VM_SECONDARYATTACK" },
        { MIXED_ACT_TERTIARY_VM_RELOAD,           "MIXED_ACT_TERTIARY_VM_RELOAD" },
        { MIXED_ACT_TERTIARY_VM_MELEE,            "MIXED_ACT_TERTIARY_VM_MELEE" },
        { MIXED_ACT_TERTIARY_VM_DRYFIRE,          "MIXED_ACT_TERTIARY_VM_DRYFIRE" },
        { MIXED_ACT_TERTIARY_VM_DRYFIRE_LEFT,     "MIXED_ACT_TERTIARY_VM_DRYFIRE_LEFT" },
        { MIXED_ACT_TERTIARY_VM_RELOAD_EMPTY,     "MIXED_ACT_TERTIARY_VM_RELOAD_EMPTY" },
        { MIXED_ACT_TERTIARY_VM_RELOAD_LOOP,      "MIXED_ACT_TERTIARY_VM_RELOAD_LOOP" },
        { MIXED_ACT_TERTIARY_VM_RELOAD_END,       "MIXED_ACT_TERTIARY_VM_RELOAD_END" },
        // MIXED state activities - ADS Level 4
        { MIXED_ACT_FOURTH_VM_IDLE,               "MIXED_ACT_FOURTH_VM_IDLE" },
        { MIXED_ACT_FOURTH_VM_IDLE_LOWERED,       "MIXED_ACT_FOURTH_VM_IDLE_LOWERED" },
        { MIXED_ACT_FOURTH_VM_PRIMARYATTACK,      "MIXED_ACT_FOURTH_VM_PRIMARYATTACK" },
        { MIXED_ACT_FOURTH_VM_SECONDARYATTACK,    "MIXED_ACT_FOURTH_VM_SECONDARYATTACK" },
        { MIXED_ACT_FOURTH_VM_RELOAD,             "MIXED_ACT_FOURTH_VM_RELOAD" },
        { MIXED_ACT_FOURTH_VM_MELEE,              "MIXED_ACT_FOURTH_VM_MELEE" },
        { MIXED_ACT_FOURTH_VM_DRYFIRE,            "MIXED_ACT_FOURTH_VM_DRYFIRE" },
        { MIXED_ACT_FOURTH_VM_DRYFIRE_LEFT,       "MIXED_ACT_FOURTH_VM_DRYFIRE_LEFT" },
        { MIXED_ACT_FOURTH_VM_RELOAD_EMPTY,       "MIXED_ACT_FOURTH_VM_RELOAD_EMPTY" },
        { MIXED_ACT_FOURTH_VM_RELOAD_LOOP,        "MIXED_ACT_FOURTH_VM_RELOAD_LOOP" },
        { MIXED_ACT_FOURTH_VM_RELOAD_END,         "MIXED_ACT_FOURTH_VM_RELOAD_END" },
        // MIXED state melee-specific activities (normal + per ADS level)
        { MIXED_ACT_VM_DRAW,                      "MIXED_ACT_VM_DRAW" },
        { MIXED_ACT_PRIMARY_VM_DRAW,              "MIXED_ACT_PRIMARY_VM_DRAW" },
        { MIXED_ACT_SECONDARY_VM_DRAW,            "MIXED_ACT_SECONDARY_VM_DRAW" },
        { MIXED_ACT_TERTIARY_VM_DRAW,             "MIXED_ACT_TERTIARY_VM_DRAW" },
        { MIXED_ACT_FOURTH_VM_DRAW,               "MIXED_ACT_FOURTH_VM_DRAW" },
        { MIXED_ACT_VM_HITCENTER,                 "MIXED_ACT_VM_HITCENTER" },
        { MIXED_ACT_PRIMARY_VM_HITCENTER,         "MIXED_ACT_PRIMARY_VM_HITCENTER" },
        { MIXED_ACT_SECONDARY_VM_HITCENTER,       "MIXED_ACT_SECONDARY_VM_HITCENTER" },
        { MIXED_ACT_TERTIARY_VM_HITCENTER,        "MIXED_ACT_TERTIARY_VM_HITCENTER" },
        { MIXED_ACT_FOURTH_VM_HITCENTER,          "MIXED_ACT_FOURTH_VM_HITCENTER" },
        { MIXED_ACT_VM_HITLEFT,                   "MIXED_ACT_VM_HITLEFT" },
        { MIXED_ACT_PRIMARY_VM_HITLEFT,           "MIXED_ACT_PRIMARY_VM_HITLEFT" },
        { MIXED_ACT_SECONDARY_VM_HITLEFT,         "MIXED_ACT_SECONDARY_VM_HITLEFT" },
        { MIXED_ACT_TERTIARY_VM_HITLEFT,          "MIXED_ACT_TERTIARY_VM_HITLEFT" },
        { MIXED_ACT_FOURTH_VM_HITLEFT,            "MIXED_ACT_FOURTH_VM_HITLEFT" },
        { MIXED_ACT_VM_HITRIGHT,                  "MIXED_ACT_VM_HITRIGHT" },
        { MIXED_ACT_PRIMARY_VM_HITRIGHT,          "MIXED_ACT_PRIMARY_VM_HITRIGHT" },
        { MIXED_ACT_SECONDARY_VM_HITRIGHT,        "MIXED_ACT_SECONDARY_VM_HITRIGHT" },
        { MIXED_ACT_TERTIARY_VM_HITRIGHT,         "MIXED_ACT_TERTIARY_VM_HITRIGHT" },
        { MIXED_ACT_FOURTH_VM_HITRIGHT,           "MIXED_ACT_FOURTH_VM_HITRIGHT" },
        { MIXED_ACT_VM_SWINGHARD_LAYER,           "MIXED_ACT_VM_SWINGHARD_LAYER" },
        { MIXED_ACT_PRIMARY_VM_SWINGHARD_LAYER,   "MIXED_ACT_PRIMARY_VM_SWINGHARD_LAYER" },
        { MIXED_ACT_SECONDARY_VM_SWINGHARD_LAYER, "MIXED_ACT_SECONDARY_VM_SWINGHARD_LAYER" },
        { MIXED_ACT_TERTIARY_VM_SWINGHARD_LAYER,  "MIXED_ACT_TERTIARY_VM_SWINGHARD_LAYER" },
        { MIXED_ACT_FOURTH_VM_SWINGHARD_LAYER,    "MIXED_ACT_FOURTH_VM_SWINGHARD_LAYER" },
        { MIXED_ACT_VM_SHOOT_LAYER,               "MIXED_ACT_VM_SHOOT_LAYER" },
        { MIXED_ACT_PRIMARY_VM_SHOOT_LAYER,       "MIXED_ACT_PRIMARY_VM_SHOOT_LAYER" },
        { MIXED_ACT_SECONDARY_VM_SHOOT_LAYER,     "MIXED_ACT_SECONDARY_VM_SHOOT_LAYER" },
        { MIXED_ACT_TERTIARY_VM_SHOOT_LAYER,      "MIXED_ACT_TERTIARY_VM_SHOOT_LAYER" },
        { MIXED_ACT_FOURTH_VM_SHOOT_LAYER,        "MIXED_ACT_FOURTH_VM_SHOOT_LAYER" },
        // MIXED ADS level transition activities
        { MIXED_ACT_VM_IDLE_TO_NEXT,              "MIXED_ACT_VM_IDLE_TO_NEXT" },
        { MIXED_ACT_VM_LOWERED_TO_NEXT,           "MIXED_ACT_VM_LOWERED_TO_NEXT" },
        { MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT,      "MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT" },
        { MIXED_ACT_PRIMARY_VM_LOWERED_TO_NEXT,   "MIXED_ACT_PRIMARY_VM_LOWERED_TO_NEXT" },
        { MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT,    "MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT" },
        { MIXED_ACT_SECONDARY_VM_LOWERED_TO_NEXT, "MIXED_ACT_SECONDARY_VM_LOWERED_TO_NEXT" },
        { MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT,     "MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT" },
        { MIXED_ACT_TERTIARY_VM_LOWERED_TO_NEXT,  "MIXED_ACT_TERTIARY_VM_LOWERED_TO_NEXT" },
        { MIXED_ACT_FOURTH_VM_IDLE_TO_NEXT,       "MIXED_ACT_FOURTH_VM_IDLE_TO_NEXT" },
        { MIXED_ACT_FOURTH_VM_LOWERED_TO_NEXT,    "MIXED_ACT_FOURTH_VM_LOWERED_TO_NEXT" },
        // MIXED forceback/exit-to-normal transition activities
        { MIXED_ACT_VM_LOWERED_TO_IDLE,                  "MIXED_ACT_VM_LOWERED_TO_IDLE" },
        { MIXED_ACT_PRIMARY_VM_LOWERED_TO_IDLE,          "MIXED_ACT_PRIMARY_VM_LOWERED_TO_IDLE" },
        { MIXED_ACT_SECONDARY_VM_LOWERED_TO_IDLE,        "MIXED_ACT_SECONDARY_VM_LOWERED_TO_IDLE" },
        { MIXED_ACT_TERTIARY_VM_LOWERED_TO_IDLE,         "MIXED_ACT_TERTIARY_VM_LOWERED_TO_IDLE" },
        { MIXED_ACT_FOURTH_VM_LOWERED_TO_IDLE,           "MIXED_ACT_FOURTH_VM_LOWERED_TO_IDLE" },
        { MIXED_ACT_VM_LOWERED_TO_MIXED_IDLE,            "MIXED_ACT_VM_LOWERED_TO_MIXED_IDLE" },
        { MIXED_ACT_PRIMARY_VM_LOWERED_TO_MIXED_IDLE,    "MIXED_ACT_PRIMARY_VM_LOWERED_TO_MIXED_IDLE" },
        { MIXED_ACT_SECONDARY_VM_LOWERED_TO_MIXED_IDLE,  "MIXED_ACT_SECONDARY_VM_LOWERED_TO_MIXED_IDLE" },
        { MIXED_ACT_TERTIARY_VM_LOWERED_TO_MIXED_IDLE,   "MIXED_ACT_TERTIARY_VM_LOWERED_TO_MIXED_IDLE" },
        { MIXED_ACT_FOURTH_VM_LOWERED_TO_MIXED_IDLE,     "MIXED_ACT_FOURTH_VM_LOWERED_TO_MIXED_IDLE" },
        // MIXED state INSPECT activities
        { MIXED_ACT_VM_INSPECT,                          "MIXED_ACT_VM_INSPECT" },
        { MIXED_ACT_PRIMARY_VM_INSPECT,                  "MIXED_ACT_PRIMARY_VM_INSPECT" },
        { MIXED_ACT_SECONDARY_VM_INSPECT,                "MIXED_ACT_SECONDARY_VM_INSPECT" },
        { MIXED_ACT_TERTIARY_VM_INSPECT,                 "MIXED_ACT_TERTIARY_VM_INSPECT" },
        { MIXED_ACT_FOURTH_VM_INSPECT,                   "MIXED_ACT_FOURTH_VM_INSPECT" },
        // ADS back transition activities (necola_ads_back)
        { ACT_PRIMARY_VM_IDLE_TO_MIXED_IDLE,             "ACT_PRIMARY_VM_IDLE_TO_MIXED_IDLE" },
        { ACT_SECONDARY_VM_IDLE_TO_MIXED_IDLE,           "ACT_SECONDARY_VM_IDLE_TO_MIXED_IDLE" },
        { ACT_TERTIARY_VM_IDLE_TO_MIXED_IDLE,            "ACT_TERTIARY_VM_IDLE_TO_MIXED_IDLE" },
        { ACT_FOURTH_VM_IDLE_TO_MIXED_IDLE,              "ACT_FOURTH_VM_IDLE_TO_MIXED_IDLE" },
        { ACT_PRIMARY_VM_IDLE_TO_PREV,                   "ACT_PRIMARY_VM_IDLE_TO_PREV" },
        { ACT_SECONDARY_VM_IDLE_TO_PREV,                 "ACT_SECONDARY_VM_IDLE_TO_PREV" },
        { ACT_TERTIARY_VM_IDLE_TO_PREV,                  "ACT_TERTIARY_VM_IDLE_TO_PREV" },
        { ACT_FOURTH_VM_IDLE_TO_PREV,                    "ACT_FOURTH_VM_IDLE_TO_PREV" },
        { ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV,             "ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV" },
        { ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV,           "ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV" },
        { ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV,            "ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV" },
        { ACT_FOURTH_VM_IDLE_TO_MIXED_PREV,              "ACT_FOURTH_VM_IDLE_TO_MIXED_PREV" },
        { MIXED_ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV,       "MIXED_ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV" },
        { MIXED_ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV,     "MIXED_ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV" },
        { MIXED_ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV,      "MIXED_ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV" },
        { MIXED_ACT_FOURTH_VM_IDLE_TO_MIXED_PREV,        "MIXED_ACT_FOURTH_VM_IDLE_TO_MIXED_PREV" },
        { MIXED_ACT_PRIMARY_VM_IDLE_TO_PREV,             "MIXED_ACT_PRIMARY_VM_IDLE_TO_PREV" },
        { MIXED_ACT_SECONDARY_VM_IDLE_TO_PREV,           "MIXED_ACT_SECONDARY_VM_IDLE_TO_PREV" },
        { MIXED_ACT_TERTIARY_VM_IDLE_TO_PREV,            "MIXED_ACT_TERTIARY_VM_IDLE_TO_PREV" },
        { MIXED_ACT_FOURTH_VM_IDLE_TO_PREV,              "MIXED_ACT_FOURTH_VM_IDLE_TO_PREV" },
        // MIXED0 → MIXED-N direct entry (necola_ads_back)
        { MIXED_ACT_SECONDARY_VM_IDLE_TO_LOWERED,        "MIXED_ACT_SECONDARY_VM_IDLE_TO_LOWERED" },
        { MIXED_ACT_TERTIARY_VM_IDLE_TO_LOWERED,         "MIXED_ACT_TERTIARY_VM_IDLE_TO_LOWERED" },
        { MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED,           "MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED" },
    };
    return map;
}

const char* AdsSupport::GetNecolaActivityName(int activity) {
    const auto& map = GetActivityNameMap();
    auto it = map.find(activity);
    return (it != map.end()) ? it->second : nullptr;
}

int AdsSupport::LookupSequenceForActivity(C_BaseAnimating* pAnim, int activity) {
    if (!pAnim) return -1;

    // For engine-native activities, use the engine's built-in lookup
    if (activity < ACT_PRIMARY_VM_MELEE) {
        int sequence = pAnim->SelectWeightedSequenceOffset(activity);
        LogSequenceLookupContext(pAnim, activity, sequence, "LookupSequence/native-SWS");
        return sequence;
    }

    // For Necola custom activities, use direct model data activity name string matching.
    // This bypasses the engine's CActivityToSequenceMapping cache which doesn't contain
    // custom activities, especially on dedicated servers where the client-side Activity
    // registry is separate from the server's and custom activities are not registered.
    const char* actName = GetNecolaActivityName(activity);
    if (!actName) return -1;

    int sequence = pAnim->LookupFirstSequenceByActivityName(actName);
    LogSequenceLookupContext(pAnim, activity, sequence, "LookupSequence/custom-name");
    return sequence;
}

int AdsSupport::LookupRandomSequenceForActivity(C_BaseAnimating* pAnim, int activity) {
    if (!pAnim) return -1;

    // For engine-native activities, prefer SelectRandomSequence (supports random variant
    // selection for models with multiple sequences per activity).  Fall back to
    // SelectWeightedSequenceOffset, which bypasses the engine's global activity registry
    // and indexes the model's CActivityToSequenceMapping directly by integer — necessary
    // for ADS-range activities (>= ACT_PRIMARY_VM_DRAW) that exist in L4D2's client.dll
    // but may not be registered in the engine's ActivityList on all server configurations,
    // causing SelectRandomSequence to return -1 even when the model has the sequence.
    if (activity < ACT_PRIMARY_VM_MELEE) {
        int seq = pAnim->SelectRandomSequence(activity);
        if (seq != -1) {
            LogSequenceLookupContext(pAnim, activity, seq, "LookupRandom/native");
            return seq;
        }
        seq = pAnim->SelectWeightedSequenceOffset(activity);
        LogSequenceLookupContext(pAnim, activity, seq, "LookupRandom/native-SWS-fallback");
        if (G::Vars.adsLog) {
            spdlog::info("[ADS] LookupRandomSequenceForActivity: engine act={} -> seq={} (SelectRandomSequence failed, used SelectWeightedSequenceOffset)", activity, seq);
        }
        return seq;
    }

    // For Necola custom activities, use activity name string matching with random selection
    const char* actName = GetNecolaActivityName(activity);
    if (!actName) {
        if (G::Vars.adsLog) {
            spdlog::info("[ADS] LookupRandomSequenceForActivity: custom act={} has no name mapping", activity);
        }
        return -1;
    }

    int seq = pAnim->LookupRandomSequenceByActivityName(actName);
    LogSequenceLookupContext(pAnim, activity, seq, "LookupRandom/custom-name");
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] LookupRandomSequenceForActivity: custom act={} name='{}' -> seq={}", activity, actName, seq);
    }
    return seq;
}

// Helper: send animation for an activity.  For Necola custom activities (>= 2001),
// resolve the sequence via activity name string matching and use SendViewModelAnim
// (engine SendWeaponAnim cannot trigger custom activities).
// For engine-native activities (< 2001), use weapon->SendWeaponAnim directly.
static bool SendActivityAnim(C_TerrorWeapon* weapon, C_BaseViewModel* viewModel, int activity) {
    if (!weapon) return false;
    if (activity >= ACT_PRIMARY_VM_MELEE) {
        C_BaseAnimating* pAnim = viewModel ? viewModel->GetBaseAnimating() : nullptr;
        if (pAnim) {
            int seq = AdsSupport::LookupRandomSequenceForActivity(pAnim, activity);
            if (seq != -1) {
                weapon->SendViewModelAnim(seq);
                return true;
            }
        }
        return false;
    }
    return weapon->SendWeaponAnim(activity);
}

void AdsSupport::ResetLevelTransientState(const char* reason) {
    ResetModeCImmediate(reason);
    ClearPendingPreservedAdsRestore();
    F::EmptyReloadMgr.Clear(reason);
    F::SModify.ResetAdsParityCoordination();

    m_adsState = ADS_NONE;
    m_runtimeMode = AdsRuntimeMode::None;
    m_isModeBAsset = false;
    m_modeCPhase = AdsModeCPhase::None;
    m_modeCPoseIdentity = {};
    m_modeCWeaponHandle.Term();
    m_modeCLockedTargetPose = F::ViewModelCameraTransform::IdentityPose();
    m_modeCHasLockedTarget = false;
    m_modeCControllerUsesViewSpace = false;
    m_modeCPreserveBlocks.clear();
    m_isMixed = false;
    m_isAdsTransitioning = false;
    m_isMixedTransitioning = false;
    m_adsTransitionEndTime = 0.0f;
    m_mixedTransitionEndTime = 0.0f;
    m_holdAdsKeyDown = false;
    m_holdAdsEngaged = false;
    m_holdAdsKeyNum = -1;
    m_holdAdsWeaponEntIndex = -1;
    m_consumedZoomKeyNum = -1;

    m_cachedWeaponEntIdx = -1;
    m_cachedWeaponId = -1;
    m_cachedIsDualPistol = false;
    m_cachedViewModelModelIndex = -1;
    m_adsAnimationCacheInvalidated = false;

    m_hasAds1 = false;
    m_hasAds2 = false;
    m_hasAds3 = false;
    m_hasAds4 = false;
    m_ads1 = {};
    m_ads2 = {};
    m_ads3 = {};
    m_ads4 = {};
    m_ads1ToAds2 = -1;
    m_ads2ToAds3 = -1;
    m_ads3ToAds4 = -1;

    m_hasMixedNormal = false;
    m_hasMixedAds1 = false;
    m_hasMixedAds2 = false;
    m_hasMixedAds3 = false;
    m_hasMixedAds4 = false;
    m_mixedNormal = {};
    m_mixedAds1 = {};
    m_mixedAds2 = {};
    m_mixedAds3 = {};
    m_mixedAds4 = {};
    m_hasPrevState = false;
    m_prevAdsState = ADS_NONE;
    m_prevIsMixed = false;

    m_preservePrimary = {};
    m_preserveSecondary = {};

    F::ViewModelAddonMgr.SetScopeAddonAdsActive(false);
    F::ViewModelAddonMgr.SetScopeAddonModeCSessionActive(false);
    AdsScopeRT.UpdateMaterialBinding(false);
}

void AdsSupport::Init() {
    AdsScopeRT.Init();
    ResetLevelTransientState("init");
    if (G::Vars.adsLog) spdlog::info("[ADS] Init: state reset to ADS_NONE");
}

void AdsSupport::OnLevelInit() {
    ResetLevelTransientState("level_init");
}

void AdsSupport::OnLevelShutdown() {
    ResetLevelTransientState("level_shutdown");
}

bool AdsSupport::ModeCPoseIdentityMatches(
        const ViewModelScopeAddonPose& pose) const {
    return pose.weaponEntityIndex == m_modeCPoseIdentity.weaponEntityIndex
        && pose.viewModelEntityIndex == m_modeCPoseIdentity.viewModelEntityIndex
        && pose.weaponEntity == m_modeCPoseIdentity.weaponEntity
        && pose.viewModelEntity == m_modeCPoseIdentity.viewModelEntity
        && pose.viewModelModel == m_modeCPoseIdentity.viewModelModel
        && pose.attachmentEntity == m_modeCPoseIdentity.attachmentEntity
        && pose.profileIdentity == m_modeCPoseIdentity.profileIdentity
        && pose.cameraBackwardDistance
            == m_modeCPoseIdentity.cameraBackwardDistance;
}

bool AdsSupport::ValidateModeCSession(C_BasePlayer* local,
        C_BaseViewModel*& viewModel, C_TerrorWeapon*& weapon) {
    viewModel = nullptr;
    weapon = nullptr;
    if (!IsModeCSession() || !G::Vars.enableAdsSupport
        || !F::ViewModelAddonMgr.RuntimeEnabled()
        || !F::ViewModelCameraMgr.Available()
        || !local || !I::EngineClient || !I::ClientEntityList
        || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
        return false;
    }

    auto* localEntity = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer());
    if (!localEntity || localEntity->As<C_BasePlayer*>() != local) return false;
    auto* terror = localEntity->As<C_TerrorPlayer*>();
    if (!terror || terror->deadflag()) return false;

    auto* viewModelEntity = terror->m_hViewModel().Get();
    viewModel = viewModelEntity
        ? viewModelEntity->As<C_BaseViewModel*>() : nullptr;
    auto* weaponEntity = terror->GetActiveWeapon();
    weapon = weaponEntity ? weaponEntity->As<C_TerrorWeapon*>() : nullptr;
    if (!viewModel || !ModeCWeaponIdentityMatches(weapon)
        || viewModel->entindex() != m_modeCPoseIdentity.viewModelEntityIndex
        || viewModel != m_modeCPoseIdentity.viewModelEntity
        || viewModel->GetModel() != m_modeCPoseIdentity.viewModelModel
        || !IsWeaponAdsEnabled(GetNormalizedWeaponId(weapon))) {
        return false;
    }
    return true;
}

bool AdsSupport::TryBeginModeC(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, const ViewModelScopeAddonPose& pose) {
    const bool reversingExit = IsModeCSession()
        && m_modeCPhase == AdsModeCPhase::Exiting;
    const bool reuseLockedTarget = reversingExit && m_modeCHasLockedTarget
        && ModeCPoseIdentityMatches(pose);
    if (!viewModel || !weapon || !F::ViewModelAddonMgr.RuntimeEnabled()
        || !F::ViewModelCameraMgr.Available()
        || pose.weaponEntityIndex != weapon->entindex()
        || pose.viewModelEntityIndex != viewModel->entindex()
        || pose.weaponEntity != weapon
        || pose.viewModelEntity != viewModel
        || pose.viewModelModel != viewModel->GetModel()
        || !pose.attachmentEntity || !pose.profileIdentity
        || !std::isfinite(pose.cameraBackwardDistance)
        || pose.cameraBackwardDistance
            < ViewModelAddonConfig::MIN_CAMERA_BACKWARD_DISTANCE
        || pose.cameraBackwardDistance
            > ViewModelAddonConfig::MAX_CAMERA_BACKWARD_DISTANCE
        || !F::ViewModelCameraTransform::IsFinitePose(
            pose.rootToCameraLocatorPose)) {
        return false;
    }
    const CBaseHandle& weaponHandle = weapon->GetRefEHandle();
    if (!weaponHandle.IsValid()) return false;

    if (reuseLockedTarget) {
        if (!F::ViewModelCameraMgr.SetTargetPose(m_modeCLockedTargetPose))
            return false;
        F::ViewModelAddonMgr.ArmModeCVerification();
    } else if (!F::ViewModelAddonMgr.BeginModeCCalibration(pose)) {
        return false;
    }

    m_cachedWeaponEntIdx = weapon->entindex();
    m_cachedWeaponId = GetNormalizedWeaponId(weapon);
    m_cachedIsDualPistol = IsDualPistolCheck(weapon);
    m_cachedViewModelModelIndex = viewModel->m_nModelIndex();
    m_modeCPoseIdentity = pose;
    m_modeCWeaponHandle = weaponHandle;
    ClearPendingPreservedAdsRestore("mode_c_enter");
    F::EmptyReloadMgr.Clear("mode_c_enter");
    AddModeCPreserveBlock(weapon, m_cachedWeaponId);
    if (!reuseLockedTarget) {
        m_modeCLockedTargetPose = F::ViewModelCameraTransform::IdentityPose();
        m_modeCHasLockedTarget = false;
        m_modeCControllerUsesViewSpace = false;
    }
    m_runtimeMode = AdsRuntimeMode::ModeCAddonCamera;
    m_modeCPhase = reuseLockedTarget
        ? AdsModeCPhase::Entering : AdsModeCPhase::Calibrating;
    m_adsState = ADS_LEVEL1;
    m_isMixed = false;
    m_hasPrevState = false;
    m_prevAdsState = ADS_NONE;
    m_prevIsMixed = false;
    m_isAdsTransitioning = false;
    m_isMixedTransitioning = false;
    F::ViewModelAddonMgr.SetScopeAddonModeCSessionActive(true);
    F::ViewModelAddonMgr.SetScopeAddonAdsActive(true);
    AdsScopeRT.OnViewModelModelChanged(viewModel, true);
    if (G::Vars.adsModeCLog) {
        spdlog::info("[ADS C] enter weaponEnt={} viewModelEnt={} phase={}",
            pose.weaponEntityIndex, pose.viewModelEntityIndex,
            reuseLockedTarget ? "Entering(reversed)" : "Calibrating");
    }
    return true;
}

void AdsSupport::BeginModeCExit() {
    if (!IsModeCSession()
        || (m_modeCPhase != AdsModeCPhase::Calibrating
            && m_modeCPhase != AdsModeCPhase::Entering
            && m_modeCPhase != AdsModeCPhase::Active)) return;

    if (m_modeCPhase == AdsModeCPhase::Calibrating)
        F::ViewModelAddonMgr.CancelModeCCalibration();
    if (!F::ViewModelCameraMgr.ResetTargetPose()) {
        ResetModeCImmediate();
        return;
    }
    m_adsState = ADS_NONE;
    m_modeCPhase = AdsModeCPhase::Exiting;
    F::ViewModelAddonMgr.SetScopeAddonAdsActive(false);
    AdsScopeRT.UpdateMaterialBinding(false);
    if (G::Vars.adsModeCLog) spdlog::info("[ADS C] begin exit");
}

void AdsSupport::FinishModeCExit() {
    if (!IsModeCSession()) return;
    m_adsState = ADS_NONE;
    m_runtimeMode = AdsRuntimeMode::None;
    m_modeCPhase = AdsModeCPhase::None;
    m_modeCPoseIdentity = {};
    m_modeCWeaponHandle.Term();
    m_modeCLockedTargetPose = F::ViewModelCameraTransform::IdentityPose();
    m_modeCHasLockedTarget = false;
    m_modeCControllerUsesViewSpace = false;
    F::ViewModelCameraMgr.ResetImmediate();
    F::ViewModelAddonMgr.CancelModeCCalibration();
    F::ViewModelAddonMgr.SetScopeAddonAdsActive(false);
    F::ViewModelAddonMgr.SetScopeAddonModeCSessionActive(false);
    AdsScopeRT.UpdateMaterialBinding(false);
}

void AdsSupport::ResetModeCImmediate(const char* reason) {
    if (!IsModeCSession() && m_modeCPhase == AdsModeCPhase::None) return;
    if (G::Vars.adsModeCLog) {
        if (reason && reason[0]) spdlog::info("[ADS C] immediate reset reason={}", reason);
        else spdlog::info("[ADS C] immediate reset reason=unspecified");
    }
    FinishModeCExit();
    m_holdAdsKeyDown = false;
    m_holdAdsEngaged = false;
    m_holdAdsKeyNum = -1;
    m_holdAdsWeaponEntIndex = -1;
}

void AdsSupport::OnScopeAddonRuntimeCleared() {
    ResetModeCImmediate("scope addon runtime cleared");
}

void AdsSupport::ObserveModeCWeaponActivity(C_TerrorWeapon* weapon,
        int activity) {
    if (!IsModeCSession()
        || (m_modeCPhase != AdsModeCPhase::Calibrating
            && m_modeCPhase != AdsModeCPhase::Entering
            && m_modeCPhase != AdsModeCPhase::Active)
        || !IsModeCReloadOrShoveActivity(weapon, activity)) return;
    if (G::Vars.adsModeCLog)
        spdlog::info("[ADS C] reload/melee activity={} begins passthrough exit", activity);
    BeginModeCExit();
}

bool AdsSupport::ModeCWeaponIdentityMatches(C_TerrorWeapon* weapon) const {
    if (!IsModeCSession() || !weapon || !m_modeCWeaponHandle.IsValid())
        return false;
    const CBaseHandle& currentHandle = weapon->GetRefEHandle();
    return currentHandle.IsValid() && currentHandle == m_modeCWeaponHandle
        && weapon == m_modeCPoseIdentity.weaponEntity
        && weapon->entindex() == m_modeCPoseIdentity.weaponEntityIndex
        && GetNormalizedWeaponId(weapon) == m_cachedWeaponId;
}

bool AdsSupport::IsModeCReloadOrShoveActivity(C_TerrorWeapon* weapon,
        int activity) const {
    if (!ModeCWeaponIdentityMatches(weapon)) return false;
    // Mode C is firearm-only. Firearm shoves use explicit ACT_VM_MELEE activity,
    // so every SECONDARYATTACK activity remains ordinary fire and is ignored.
    // This intentionally does not inherit GameUtil's broad classifier.
    switch (activity) {
        case ACT_VM_RELOAD:
        case ACT_VM_RELOAD_EMPTY:
        case ACT_VM_RELOAD_SILENCED:
        case ACT_VM_RELOAD_PUMP:
        case ACT_VM_RELOAD_PUMP_LAYER:
        case ACT_VM_RELOAD_LAYER:
        case ACT_VM_RELOAD_CLIPOUT:
        case ACT_VM_RELOAD_CLIPOUT_LAYER:
        case ACT_VM_RELOAD_CLIPIN:
        case ACT_VM_RELOAD_CLIPIN_LAYER:
        case ACT_VM_RELOAD_EMPTY_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN2:
        case ACT_VM_RELOAD_EMPTY_CLIPIN2_LAYER:
        case ACT_VM_RELOAD_DUAL_PISTOL:
        case ACT_VM_RELOAD_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_CLIPOUT_DUAL_PISTOL:
        case ACT_VM_RELOAD_CLIPOUT_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_CLIPIN_DUAL_PISTOL:
        case ACT_VM_RELOAD_CLIPIN_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_DUAL_PISTOL:
        case ACT_VM_RELOAD_EMPTY_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_DUAL_PISTOL:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_DUAL_PISTOL:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN2_DUAL_PISTOL:
        case ACT_VM_RELOAD_EMPTY_CLIPIN2_DUAL_PISTOL_LAYER:
        case ACT_VM_RELOAD_PISTOL:
        case ACT_VM_RELOAD_PISTOL_LAYER:
        case ACT_VM_RELOAD_CLIPOUT_PISTOL:
        case ACT_VM_RELOAD_CLIPOUT_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_PISTOL:
        case ACT_VM_RELOAD_EMPTY_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_PISTOL:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_PISTOL_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_PISTOL:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_PISTOL_LAYER:
        case ACT_VM_RELOAD_RIFLE:
        case ACT_VM_RELOAD_RIFLE_LAYER:
        case ACT_VM_RELOAD_CLIPOUT_RIFLE:
        case ACT_VM_RELOAD_CLIPOUT_RIFLE_LAYER:
        case ACT_VM_RELOAD_EMPTY_RIFLE:
        case ACT_VM_RELOAD_EMPTY_RIFLE_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_RIFLE:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_RIFLE_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_RIFLE:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_RIFLE_LAYER:
        case ACT_VM_RELOAD_SMG:
        case ACT_VM_RELOAD_SMG_LAYER:
        case ACT_VM_RELOAD_CLIPOUT_SMG:
        case ACT_VM_RELOAD_CLIPOUT_SMG_LAYER:
        case ACT_VM_RELOAD_EMPTY_SMG:
        case ACT_VM_RELOAD_EMPTY_SMG_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_SMG:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_SMG_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_SMG:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_SMG_LAYER:
        case ACT_VM_RELOAD_SNIPER:
        case ACT_VM_RELOAD_SNIPER_LAYER:
        case ACT_VM_RELOAD_CLIPOUT_SNIPER:
        case ACT_VM_RELOAD_CLIPOUT_SNIPER_LAYER:
        case ACT_VM_RELOAD_EMPTY_SNIPER:
        case ACT_VM_RELOAD_EMPTY_SNIPER_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_SNIPER:
        case ACT_VM_RELOAD_EMPTY_CLIPOUT_SNIPER_LAYER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_SNIPER:
        case ACT_VM_RELOAD_EMPTY_CLIPIN_SNIPER_LAYER:
        case ACT_VM_RELOAD_LOOP:
        case ACT_VM_RELOAD_LOOP_LAYER:
        case ACT_VM_RELOAD_END:
        case ACT_VM_RELOAD_END_LAYER:
        case ACT_VM_MELEE:
        case ACT_VM_MELEE_LAYER:
        case ACT_VM_MELEE_BAREHAND:
        case ACT_VM_MELEE_BAREHAND_LAYER:
        case ACT_VM_MELEE_DUAL_PISTOL:
        case ACT_VM_MELEE_DUAL_PISTOL_LAYER:
        case ACT_VM_MELEE_PISTOL:
        case ACT_VM_MELEE_PISTOL_LAYER:
        case ACT_VM_MELEE_RIFLE:
        case ACT_VM_MELEE_RIFLE_LAYER:
        case ACT_VM_MELEE_SMG:
        case ACT_VM_MELEE_SMG_LAYER:
        case ACT_VM_MELEE_SNIPER:
        case ACT_VM_MELEE_SNIPER_LAYER:
        case ACT_VM_MELEE_PIPEBOMB:
        case ACT_VM_MELEE_PIPEBOMB_LAYER:
        case ACT_VM_MELEE_MOLOTOV:
        case ACT_VM_MELEE_MOLOTOV_LAYER:
        case ACT_VM_MELEE_PAINPILLS:
        case ACT_VM_MELEE_PAINPILLS_LAYER:
        case ACT_VM_MELEE_MEDKIT:
        case ACT_VM_MELEE_MEDKIT_LAYER:
        case ACT_VM_MELEE_GASCAN:
            return true;
        default:
            return false;
    }
}

void AdsSupport::AdjustModeCViewModelCamera(C_BasePlayer* player,
        const Vector& originalEyeOrigin, const Vector& originalEyeAngles,
        Vector& adjustedEyeOrigin, Vector& adjustedEyeAngles) {
    adjustedEyeOrigin = originalEyeOrigin;
    adjustedEyeAngles = originalEyeAngles;
    if (!IsModeCSession()) {
        adjustedEyeOrigin = F::ViewModelCameraMgr.AdjustViewModelOrigin(
            player, originalEyeOrigin);
        return;
    }
    // CalcViewModelView may run for other players. Such callbacks are unrelated
    // to the local session and must not reach validation or mutate controller C.
    if (player && I::EngineClient && I::ClientEntityList) {
        auto* localEntity = I::ClientEntityList->GetClientEntity(
            I::EngineClient->GetLocalPlayer());
        if (localEntity && localEntity->As<C_BasePlayer*>() != player)
            return;
    }
    if (!IsFiniteModeCVector(originalEyeOrigin)
        || !IsFiniteModeCVector(originalEyeAngles)) {
        ResetModeCImmediate("non-finite raw ViewModel camera");
        return;
    }

    C_BaseViewModel* viewModel = nullptr;
    C_TerrorWeapon* weapon = nullptr;
    if (!ValidateModeCSession(player, viewModel, weapon)) {
        ResetModeCImmediate("Mode C session validation failed");
        return;
    }
    if (m_modeCPhase == AdsModeCPhase::Active && G::Vars.adsModeCLog) {
        F::ViewModelAddonMgr.CaptureModeCVerificationCamera(
            player, originalEyeOrigin, originalEyeAngles);
    }

    Vector forward{};
    Vector right{};
    Vector up{};
    BuildModeCViewBasis(originalEyeAngles, forward, right, up);
    if (!IsFiniteModeCVector(forward)
        || !IsFiniteModeCVector(right)
        || !IsFiniteModeCVector(up)) {
        ResetModeCImmediate("raw ViewModel camera basis is invalid");
        return;
    }

    if (m_modeCPhase == AdsModeCPhase::Calibrating) {
        F::ViewModelCameraPose targetPose{};
        if (F::ViewModelAddonMgr.TryConsumeModeCCalibrationTarget(
                viewModel, weapon, targetPose)) {
            Vector currentWorld{};
            bool transitioning = false;
            if (!F::ViewModelCameraMgr.SampleCurrentOffset(
                    currentWorld, transitioning)) {
                ResetModeCImmediate("diagnostic camera offset sampling failed");
                return;
            }
            F::ViewModelCameraPose currentLocal =
                F::ViewModelCameraTransform::IdentityPose();
            currentLocal.position = Vector{currentWorld.Dot(forward),
                -currentWorld.Dot(right), currentWorld.Dot(up)};
            if (!F::ViewModelCameraMgr.RebaseAndSetTargetPose(
                    currentLocal, targetPose)) {
                ResetModeCImmediate("full camera target rebase failed");
                return;
            }
            m_modeCLockedTargetPose = targetPose;
            m_modeCHasLockedTarget = true;
            m_modeCControllerUsesViewSpace = true;
            m_modeCPhase = AdsModeCPhase::Entering;
            if (G::Vars.adsModeCLog) {
                spdlog::info("[ADS C] calibrated target "
                    "position=[{:.3f},{:.3f},{:.3f}] "
                    "quaternion=[{:.4f},{:.4f},{:.4f},{:.4f}]",
                    targetPose.position.x, targetPose.position.y,
                    targetPose.position.z, targetPose.rotation.x,
                    targetPose.rotation.y, targetPose.rotation.z,
                    targetPose.rotation.w);
            }
        } else {
            Vector diagnosticWorld{};
            bool transitioning = false;
            if (!F::ViewModelCameraMgr.SampleCurrentOffset(
                    diagnosticWorld, transitioning)
                || !F::ViewModelAddonMgr.CaptureModeCCameraSample(
                    player, originalEyeOrigin, originalEyeAngles,
                    diagnosticWorld)) {
                ResetModeCImmediate("one-time camera calibration capture failed");
                return;
            }
            adjustedEyeOrigin = F::ViewModelCameraMgr.AdjustViewModelOrigin(
                player, originalEyeOrigin);
            return;
        }
    }

    if (m_modeCControllerUsesViewSpace) {
        if (!F::ViewModelCameraMgr.AdjustViewModelCamera(player,
                originalEyeOrigin, originalEyeAngles,
                adjustedEyeOrigin, adjustedEyeAngles)) {
            ResetModeCImmediate("full ViewModel camera pose application failed");
            return;
        }
    } else {
        adjustedEyeOrigin = F::ViewModelCameraMgr.AdjustViewModelOrigin(
            player, originalEyeOrigin);
    }

    bool transitioning = false;
    F::ViewModelCameraPose currentPose{};
    Vector currentOffset{};
    const bool sampled = m_modeCControllerUsesViewSpace
        ? F::ViewModelCameraMgr.SampleCurrentPose(currentPose, transitioning)
        : F::ViewModelCameraMgr.SampleCurrentOffset(currentOffset, transitioning);
    if (!sampled) {
        ResetModeCImmediate("camera controller pose sampling failed");
        adjustedEyeOrigin = originalEyeOrigin;
        adjustedEyeAngles = originalEyeAngles;
        return;
    }
    if (m_modeCPhase == AdsModeCPhase::Entering
        && m_modeCHasLockedTarget && !transitioning) {
        m_modeCPhase = AdsModeCPhase::Active;
        if (G::Vars.adsModeCLog) spdlog::info("[ADS C] enter complete phase=Active");
    } else if (m_modeCPhase == AdsModeCPhase::Exiting && !transitioning) {
        FinishModeCExit();
    }
}

bool AdsSupport::IsDualPistolCheck(C_TerrorWeapon* weapon) const {
    return weapon && weapon->GetWeaponID() == WEAPON_PISTOL && weapon->IsDualWielding();
}

static bool IsSupportedMeleeWeaponId(int weaponId) {
    switch (weaponId) {
        case NECOLA_WEAPON_MELEE_BAT:
        case NECOLA_WEAPON_MELEE_CRICKETBAT:
        case NECOLA_WEAPON_MELEE_CROWBAR:
        case NECOLA_WEAPON_MELEE_GUITAR:
        case NECOLA_WEAPON_MELEE_FIREAXE:
        case NECOLA_WEAPON_MELEE_PAN:
        case NECOLA_WEAPON_MELEE_GOLFGLUB:
        case NECOLA_WEAPON_MELEE_KATANA:
        case NECOLA_WEAPON_MELEE_KNIFE:
        case NECOLA_WEAPON_MELEE_MACHETE:
        case NECOLA_WEAPON_MELEE_PITCHFORK:
        case NECOLA_WEAPON_MELEE_SHIELD:
        case NECOLA_WEAPON_MELEE_SHOVEL:
        case NECOLA_WEAPON_MELEE_TONFA:
            return true;
        default:
            return false;
    }
}

static bool IsOfficialMeleeViewModel(int weaponId, const char* modelName) {
    if (!modelName || !IsSupportedMeleeWeaponId(weaponId)) return false;

    // getWeaponIDWithViewModelSubtype() recognizes the known melee families,
    // while this comparison prevents a map-exclusive model such as
    // v_bat_custom.mdl from being accepted merely because its name contains
    // "v_bat".  _ncl variants are reduced to their official source model.
    const std::string baseModel = G::Util.stripNclSuffix(modelName);
    if (!G::WeaponPoly.hasModelName(weaponId)) return false;

    for (const std::string& sourceModel : G::WeaponPoly.getModelNames(weaponId)) {
        if (sourceModel.find("/v_") == std::string::npos
            && sourceModel.find("\\v_") == std::string::npos) {
            continue;
        }
        if (_stricmp(baseModel.c_str(), sourceModel.c_str()) == 0) return true;
    }
    return false;
}

int AdsSupport::GetNormalizedWeaponId(C_TerrorWeapon* weapon) const {
    if (!weapon) return -1;
    int id = weapon->GetWeaponID();
    if (id == WEAPON_PISTOL && weapon->IsDualWielding()) return NECOLA_WEAPON_PISTOL_DUAL;
    if (id == WEAPON_MELEE) {
        if (!I::ModelInfo) return -1;
        const model_t* model = I::ModelInfo->GetModel(weapon->m_iViewModelIndex());
        if (!model) return -1;

        const char* modelName = I::ModelInfo->GetModelName(model);
        if (!modelName) return -1;
        int meleeId = G::Util.getWeaponIDWithViewModelSubtype(modelName);
        return IsOfficialMeleeViewModel(meleeId, modelName) ? meleeId : -1;
    }
    return id;
}

bool AdsSupport::OnZoomPressed(int keyNum) {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnZoomPressed");

    if (!G::Vars.enableAdsSupport) return false;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return false;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) {
        if (m_adsState != ADS_NONE || IsModeCSession()) SilentExitADS();
        return false;
    }

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return false;

    int weaponId = GetNormalizedWeaponId(weapon);
    const bool nativeAdsOnly = ShouldBlockNativeZoom(weapon->GetWeaponID());
    const auto consumeZoomPress = [&]() {
        m_consumedZoomKeyNum = keyNum;
        return true;
    };

    // Preserve ADS_ONLY ownership even when a temporary action/transition gate
    // rejects this press, provided the current model already proved ADS support.
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) {
        return nativeAdsOnly && (HasAdsAnimations() || IsModeCSession())
            ? consumeZoomPress() : false;
    }

    // Per-weapon ADS enable check
    if (!IsWeaponAdsEnabled(weaponId)) return false;
    if (IsHoldAdsEnabledForWeapon(weaponId)) {
        // Native middle-mouse input cannot use the engine's +/-necola_ads pair.
        // Acquire the same Hold state from its raw key edge only where +zoom is
        // already owned by Necola. Mixed/disabled native scopes remain native.
        if (!IsNativeScopeWeapon(weaponId)
            || GetScopeMode(weaponId) == SCOPE_ADS_ONLY) {
            const bool engaged = OnNecolaAdsHoldPressed(keyNum);
            if (!engaged && m_holdAdsKeyDown && m_holdAdsKeyNum == keyNum) {
                // No ADS1/Mode C target accepted this raw press. Relinquish it so
                // BaseClient can forward both native +zoom and -zoom edges.
                OnNecolaAdsHoldReleased();
            }
            if (engaged) return consumeZoomPress();
            return nativeAdsOnly && (HasAdsAnimations() || IsModeCSession())
                ? consumeZoomPress() : false;
        }
        return false;
    }

    // 原生瞄准镜武器处理：根据scope mode决定行为
    if (IsNativeScopeWeapon(weaponId)) {
        int mode = GetScopeMode(weaponId);
        if (mode == SCOPE_DISABLED) {
            // 关闭：不启用ADS，允许原生zoom通过
            return false;
        } else if (mode == SCOPE_MIXED) {
            // 混合：+zoom使用原生瞄准镜，ADS通过necola_ads
            return false;
        }
        // mode == SCOPE_ADS_ONLY: 继续执行ADS逻辑（原生zoom在IN_KeyEvent中被拦截）
    }

    PerformAdsToggle();
    return nativeAdsOnly && (HasAdsAnimations() || IsModeCSession())
        ? consumeZoomPress() : false;
}

bool AdsSupport::OnZoomReleased(int keyNum) {
    bool consumed = m_consumedZoomKeyNum == keyNum;
    if (consumed) m_consumedZoomKeyNum = -1;
    if (m_holdAdsKeyDown && m_holdAdsKeyNum == keyNum) {
        OnNecolaAdsHoldReleased();
        consumed = true;
    }
    return consumed;
}

void AdsSupport::OnNecolaAdsPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnNecolaAdsPressed");

    if (!G::Vars.enableAdsSupport) return;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) {
        if (IsModeCSession()) ResetModeCImmediate();
        return;
    }

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // CanAttackFull + CanPrimaryAttack check
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return;

    // Check scope mode: DISABLED means no ADS on this weapon
    int weaponId = GetNormalizedWeaponId(weapon);

    // Per-weapon ADS enable check
    if (!IsWeaponAdsEnabled(weaponId)) return;

    // Hold mode is driven by the +/- command pair or raw middle-mouse edges.
    // A direct necola_ads invocation has no release edge and must not leave ADS
    // stuck or advance to ADS2/3/4.
    if (IsHoldAdsEnabledForWeapon(weaponId)) {
        if (G::Vars.adsLog) {
            spdlog::info("[ADS Hold] direct necola_ads command ignored; use a bound key");
        }
        return;
    }

    if (IsNativeScopeWeapon(weaponId) && GetScopeMode(weaponId) == SCOPE_DISABLED) {
        return;
    }

    PerformAdsToggle();
}

void AdsSupport::OnNecolaAdsPlusPressed() {
    if (ShouldUseHoldAdsForCurrentWeapon()) {
        OnNecolaAdsHoldPressed(HOLD_ADS_COMMAND_KEY);
        return;
    }
    // One +necola_ads binding can remain installed while switching between
    // hold-enabled and toggle weapons. Its release edge is a no-op unless this
    // press acquired the command-owned hold state.
    OnNecolaAdsPressed();
}

void AdsSupport::OnNecolaAdsMinusReleased() {
    if (!m_holdAdsKeyDown || m_holdAdsKeyNum != HOLD_ADS_COMMAND_KEY) return;
    OnNecolaAdsHoldReleased();
}

void AdsSupport::OnDirectAdsLevelPressed(AdsState target) {
    if (G::Vars.adsLog) {
        spdlog::info("[ADS Direct] click target={}", static_cast<int>(target));
    }
    // Plain direct commands cannot own a release edge. Hold-enabled weapons
    // must use the matching +/- command pair.
    if (ShouldUseHoldAdsForCurrentWeapon()) return;
    PerformDirectAdsLevel(target);
}

void AdsSupport::OnDirectAdsLevelPlusPressed(AdsState target) {
    if (!ShouldUseHoldAdsForCurrentWeapon()) {
        OnDirectAdsLevelPressed(target);
        return;
    }
    if (target < ADS_LEVEL1 || target > ADS_LEVEL4 || m_holdAdsKeyDown
        || IsModeCSession() || m_isAdsTransitioning || m_isMixedTransitioning) {
        return;
    }

    if (!PerformDirectAdsLevel(target, true)) return;

    m_holdAdsKeyDown = true;
    m_holdAdsEngaged = true;
    m_holdAdsKeyNum = DIRECT_ADS_HOLD_KEY_BASE - static_cast<int>(target);
    m_holdAdsWeaponEntIndex = m_cachedWeaponEntIdx;
    if (G::Vars.adsLog) {
        spdlog::info("[ADS Direct Hold] press target={} weaponEnt={}",
            static_cast<int>(target), m_holdAdsWeaponEntIndex);
    }
}

void AdsSupport::OnDirectAdsLevelMinusReleased(AdsState target) {
    if (target < ADS_LEVEL1 || target > ADS_LEVEL4) return;
    const int holdKey = DIRECT_ADS_HOLD_KEY_BASE - static_cast<int>(target);
    if (!m_holdAdsKeyDown || m_holdAdsKeyNum != holdKey) return;
    OnNecolaAdsHoldReleased();
}

bool AdsSupport::PerformDirectAdsLevel(AdsState target,
                                       bool holdOnlyFromNormal) {
    if (target < ADS_LEVEL1 || target > ADS_LEVEL4
        || !G::Vars.enableAdsSupport || !I::EngineClient
        || !I::ClientEntityList || !I::EngineClient->IsConnected()
        || !I::EngineClient->IsInGame() || IsModeCSession()
        || m_isAdsTransitioning || m_isMixedTransitioning) {
        return false;
    }

    auto* localEntity = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer());
    C_TerrorPlayer* local = localEntity
        ? localEntity->As<C_TerrorPlayer*>() : nullptr;
    if (!local || local->deadflag()) return false;

    C_BaseEntity* viewModelEntity = local->m_hViewModel().Get();
    C_BaseViewModel* viewModel = viewModelEntity
        ? viewModelEntity->As<C_BaseViewModel*>() : nullptr;
    C_BaseEntity* weaponEntity = local->GetActiveWeapon();
    C_TerrorWeapon* weapon = weaponEntity
        ? weaponEntity->As<C_TerrorWeapon*>() : nullptr;
    if (!viewModel || !weapon || !local->CanAttackFull()
        || !weapon->CanPrimaryAttack()) {
        return false;
    }

    const int weaponId = GetNormalizedWeaponId(weapon);
    if (!IsWeaponAdsEnabled(weaponId)
        || (IsNativeScopeWeapon(weaponId)
            && GetScopeMode(weaponId) == SCOPE_DISABLED)) {
        return false;
    }

    // A ready type-4 scope pose identifies Mode C even before a Mode C session
    // starts. Direct level commands must never enter or alter Mode C.
    ViewModelScopeAddonPose modeCPose;
    if (F::ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
            viewModel, weapon, modeCPose)) {
        return false;
    }

    const int weaponEntIndex = weapon->entindex();
    const bool isDual = IsDualPistolCheck(weapon);
    if (weaponEntIndex != m_cachedWeaponEntIdx
        || isDual != m_cachedIsDualPistol
        || m_adsAnimationCacheInvalidated) {
        if (m_adsState != ADS_NONE) {
            SavePreservedAdsForCachedWeapon();
            SilentExitADS();
        } else if (m_isMixed) {
            SilentExitMixed();
        }
        m_cachedWeaponEntIdx = weaponEntIndex;
        m_cachedWeaponId = weaponId;
        m_cachedIsDualPistol = isDual;
        CacheAdsAnimations(viewModel);
        CacheMixedAnimations(viewModel);
    }

    // Hold commands reconcile stale weapon/model identity first, then enforce
    // their N-only contract against the resulting live state.
    if (holdOnlyFromNormal && (m_adsState != ADS_NONE || m_isMixed)) {
        return false;
    }

    bool targetExists = false;
    int normalEntrySequence = -1;
    int normalEntryActivity = -1;
    switch (target) {
        case ADS_LEVEL1:
            targetExists = m_hasAds1;
            normalEntrySequence = m_ads1.enterFromNormal;
            normalEntryActivity = ACT_PRIMARY_VM_IDLE_TO_LOWERED;
            break;
        case ADS_LEVEL2:
            targetExists = m_hasAds2;
            normalEntrySequence = m_ads2.enterFromNormal;
            normalEntryActivity = ACT_SECONDARY_VM_IDLE_TO_LOWERED;
            break;
        case ADS_LEVEL3:
            targetExists = m_hasAds3;
            normalEntrySequence = m_ads3.enterFromNormal;
            normalEntryActivity = ACT_TERTIARY_VM_IDLE_TO_LOWERED;
            break;
        case ADS_LEVEL4:
            targetExists = m_hasAds4;
            normalEntrySequence = m_ads4.enterFromNormal;
            normalEntryActivity = ACT_FOURTH_VM_IDLE_TO_LOWERED;
            break;
        default:
            return false;
    }

    auto applyTransition = [&](AdsState nextAds, bool nextMixed,
                               int transitionActivity,
                               bool requireActivity) -> bool {
        if (transitionActivity == -1) {
            if (requireActivity) return false;
        } else if (!SendActivityAnim(weapon, viewModel, transitionActivity)) {
            return false;
        }

        const AdsState previousAds = m_adsState;
        const bool previousMixed = m_isMixed;
        if (nextAds != ADS_NONE) {
            ClearPendingPreservedAdsRestore("direct_ads_level");
        }
        m_prevAdsState = previousAds;
        m_prevIsMixed = previousMixed;
        m_hasPrevState = true;
        m_adsState = nextAds;
        m_isMixed = nextMixed;
        m_runtimeMode = nextAds == ADS_NONE
            ? AdsRuntimeMode::None : SessionRuntimeMode();
        if (nextAds != ADS_NONE) {
            RemoveModeCPreserveBlock(weapon, weaponId);
        } else {
            RestoreNormalLayerSequence(viewModel);
        }
        UpdatePreserveSlotForCurrentWeapon();

        m_isAdsTransitioning = true;
        m_adsTransitionEndTime = I::GlobalVars
            ? I::GlobalVars->curtime + ADS_TRANSITION_DURATION : 0.0f;
        if (previousMixed != nextMixed) {
            m_isMixedTransitioning = true;
            m_mixedTransitionEndTime = I::GlobalVars
                ? I::GlobalVars->curtime + MIXED_TRANSITION_DURATION : 0.0f;
        }
        if (G::Vars.adsLog) {
            spdlog::info("[ADS Direct] ({},{}) -> ({},{}) act={} mode={}",
                static_cast<int>(previousAds), previousMixed,
                static_cast<int>(nextAds), nextMixed, transitionActivity,
                RuntimeModeName(m_runtimeMode));
        }
        return true;
    };

    if (m_adsState == ADS_NONE) {
        if (!m_isMixed) {
            return targetExists && normalEntrySequence != -1
                && applyTransition(target, false, normalEntryActivity, true);
        }

        if (m_isModeBAsset) {
            return targetExists && normalEntrySequence != -1
                && applyTransition(target, true, normalEntryActivity, true);
        }

        int mixedEntrySequence = -1;
        int mixedEntryActivity = -1;
        switch (target) {
            case ADS_LEVEL1:
                mixedEntrySequence = m_mixedNormal.loweredToNext;
                mixedEntryActivity = MIXED_ACT_VM_LOWERED_TO_NEXT;
                break;
            case ADS_LEVEL2:
                mixedEntrySequence = m_mixedAds2.enterFromMixedNormal;
                mixedEntryActivity = MIXED_ACT_SECONDARY_VM_IDLE_TO_LOWERED;
                break;
            case ADS_LEVEL3:
                mixedEntrySequence = m_mixedAds3.enterFromMixedNormal;
                mixedEntryActivity = MIXED_ACT_TERTIARY_VM_IDLE_TO_LOWERED;
                break;
            case ADS_LEVEL4:
                mixedEntrySequence = m_mixedAds4.enterFromMixedNormal;
                mixedEntryActivity = MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED;
                break;
            default:
                break;
        }
        if (mixedEntrySequence != -1) {
            return applyTransition(target, true, mixedEntryActivity, true);
        }
        return targetExists && normalEntrySequence != -1
            && applyTransition(target, false, normalEntryActivity, true);
    }

    if (target == m_adsState) {
        if (!m_isMixed) {
            m_prevAdsState = m_adsState;
            m_prevIsMixed = false;
            m_hasPrevState = true;
            SetStateWithTransition(viewModel, weapon, m_adsState, ADS_NONE);
            m_isAdsTransitioning = true;
            m_adsTransitionEndTime = I::GlobalVars
                ? I::GlobalVars->curtime + ADS_TRANSITION_DURATION : 0.0f;
            return m_adsState == ADS_NONE && !m_isMixed;
        }

        int mixedExitSequence = -1;
        int mixedExitActivity = -1;
        int normalExitSequence = -1;
        int normalExitActivity = -1;
        switch (m_adsState) {
            case ADS_LEVEL1:
                mixedExitSequence = m_mixedAds1.loweredToMixedIdle;
                mixedExitActivity = MIXED_ACT_PRIMARY_VM_LOWERED_TO_MIXED_IDLE;
                normalExitSequence = m_ads1.exitToNormal;
                normalExitActivity = ACT_PRIMARY_VM_LOWERED_TO_IDLE;
                break;
            case ADS_LEVEL2:
                mixedExitSequence = m_mixedAds2.loweredToMixedIdle;
                mixedExitActivity = MIXED_ACT_SECONDARY_VM_LOWERED_TO_MIXED_IDLE;
                normalExitSequence = m_ads2.exitToNormal;
                normalExitActivity = ACT_SECONDARY_VM_LOWERED_TO_IDLE;
                break;
            case ADS_LEVEL3:
                mixedExitSequence = m_mixedAds3.loweredToMixedIdle;
                mixedExitActivity = MIXED_ACT_TERTIARY_VM_LOWERED_TO_MIXED_IDLE;
                normalExitSequence = m_ads3.exitToNormal;
                normalExitActivity = ACT_TERTIARY_VM_LOWERED_TO_IDLE;
                break;
            case ADS_LEVEL4:
                mixedExitSequence = m_mixedAds4.loweredToMixedIdle;
                mixedExitActivity = MIXED_ACT_FOURTH_VM_LOWERED_TO_MIXED_IDLE;
                normalExitSequence = m_ads4.exitToNormal;
                normalExitActivity = ACT_FOURTH_VM_LOWERED_TO_IDLE;
                break;
            default:
                return false;
        }
        if (mixedExitSequence != -1) {
            return applyTransition(
                ADS_NONE, true, mixedExitActivity, false);
        }
        return applyTransition(ADS_NONE, true,
            normalExitSequence != -1 ? normalExitActivity : -1, false);
    }

    if (static_cast<int>(target) != static_cast<int>(m_adsState) + 1
        || !targetExists) {
        return false;
    }

    PerformAdsToggle();
    return m_adsState == target;
}

bool AdsSupport::OnNecolaAdsHoldPressed(int keyNum) {
    if (m_holdAdsKeyDown) return false;
    m_holdAdsKeyDown = true;
    m_holdAdsEngaged = false;
    m_holdAdsKeyNum = keyNum;
    m_holdAdsWeaponEntIndex = -1;

    if (!G::Vars.enableAdsSupport || !ShouldUseHoldAdsForCurrentWeapon()) return false;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return false;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return false;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon || !pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return false;

    const int weaponId = GetNormalizedWeaponId(weapon);
    if (!IsWeaponAdsEnabled(weaponId)
        || (IsNativeScopeWeapon(weaponId) && GetScopeMode(weaponId) == SCOPE_DISABLED)) {
        return false;
    }

    if (PerformHoldAdsEnter()) {
        m_holdAdsEngaged = true;
        m_holdAdsWeaponEntIndex = weapon->entindex();
        if (G::Vars.adsLog) {
            spdlog::info("[ADS Hold] press entered ADS1 weaponEnt={}",
                         m_holdAdsWeaponEntIndex);
        }
    }
    return m_holdAdsEngaged;
}

void AdsSupport::OnNecolaAdsHoldReleased() {
    if (!m_holdAdsKeyDown) return;
    m_holdAdsKeyDown = false;
    m_holdAdsKeyNum = -1;

    const bool wasEngaged = m_holdAdsEngaged;
    const int heldWeaponEntIndex = m_holdAdsWeaponEntIndex;
    m_holdAdsEngaged = false;
    m_holdAdsWeaponEntIndex = -1;
    if (!wasEngaged || (m_adsState == ADS_NONE && !IsModeCSession())) return;

    C_TerrorWeapon* activeWeapon = nullptr;
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(
            I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            activeWeapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
        }
    }

    if (activeWeapon && activeWeapon->entindex() == heldWeaponEntIndex) {
        if (IsModeCSession()) {
            BeginModeCExit();
            if (G::Vars.adsModeCLog) {
                spdlog::info("[ADS Hold] release began Mode C exit weaponEnt={}",
                    heldWeaponEntIndex);
            }
            return;
        }
        ForceExitADS();
        m_isAdsTransitioning = true;
        m_adsTransitionEndTime = I::GlobalVars
            ? I::GlobalVars->curtime + ADS_TRANSITION_DURATION
            : 0.0f;
    } else {
        // Never play the old weapon's exit animation on a newly selected gun.
        SilentExitADS();
    }

    if (G::Vars.adsLog) {
        spdlog::info("[ADS Hold] release restored normal weaponEnt={}",
                     heldWeaponEntIndex);
    }
}

void AdsSupport::OnHoldAdsConfigurationChanged() {
    const bool shouldExit = m_holdAdsEngaged
        || (m_adsState != ADS_NONE && ShouldUseHoldAdsForCurrentWeapon());
    m_holdAdsKeyDown = false;
    m_holdAdsEngaged = false;
    m_holdAdsKeyNum = -1;
    m_holdAdsWeaponEntIndex = -1;
    if (shouldExit) ForceExitADS();
}

void AdsSupport::OnHoldAdsWeaponConfigurationChanged(int weaponId) {
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
        return;
    }
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon || GetNormalizedWeaponId(weapon) != weaponId) return;
    OnHoldAdsConfigurationChanged();
}

void AdsSupport::OnMixedPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnMixedPressed");

    if (!G::Vars.enableAdsSupport) return;
    if (IsModeCSession()) return;
    if (ShouldUseHoldAdsForCurrentWeapon()) return;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // CanAttackFull + CanPrimaryAttack check
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return;

    // Per-weapon ADS enable check
    if (!IsWeaponAdsEnabled(GetNormalizedWeaponId(weapon))) return;

    PerformMixedToggle();
}

void AdsSupport::OnForcebackPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed");

    if (!G::Vars.enableAdsSupport) return;
    if (IsModeCSession()) {
        BeginModeCExit();
        return;
    }
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;
    if (m_adsState == ADS_NONE) return;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // CanAttackFull + CanPrimaryAttack check
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return;

    // Block during ADS/MIXED transition
    if (m_isAdsTransitioning || m_isMixedTransitioning) {
        if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: blocked by transition");
        return;
    }

    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
    if (!viewModel) return;

    // Check if current ADS level has ACT_XXX_VM_LOWERED_TO_IDLE
    int loweredToIdleSeq = -1;
    switch (m_adsState) {
        case ADS_LEVEL1: loweredToIdleSeq = m_ads1.exitToNormal; break;
        case ADS_LEVEL2: loweredToIdleSeq = m_ads2.exitToNormal; break;
        case ADS_LEVEL3: loweredToIdleSeq = m_ads3.exitToNormal; break;
        case ADS_LEVEL4: loweredToIdleSeq = m_ads4.exitToNormal; break;
        default: return;
    }
    if (loweredToIdleSeq == -1) {
        if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: no LOWERED_TO_IDLE for level={}", (int)m_adsState);
        return;
    }

    // Determine target state: if currently MIXED and normal state has MIXED, go to normal MIXED
    bool targetMixed = false;
    if (m_isMixed && m_hasMixedNormal) {
        targetMixed = true;
    }

    if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: level={} mixed={} -> ADS_NONE mixed={}", (int)m_adsState, m_isMixed, targetMixed);

    // Save current state as previous for necola_ads_back
    m_prevAdsState = m_adsState;
    m_prevIsMixed = m_isMixed;
    m_hasPrevState = true;

    // Choose transition activity based on MIXED state
    int transAct = -1;
    if (m_isMixed) {
        if (targetMixed) {
            // MIXED ADS → MIXED Normal: prefer MIXED_ACT_XXX_VM_LOWERED_TO_MIXED_IDLE (keep MIXED)
            int mixedSeq = -1;
            switch (m_adsState) {
                case ADS_LEVEL1: mixedSeq = m_mixedAds1.loweredToMixedIdle; break;
                case ADS_LEVEL2: mixedSeq = m_mixedAds2.loweredToMixedIdle; break;
                case ADS_LEVEL3: mixedSeq = m_mixedAds3.loweredToMixedIdle; break;
                case ADS_LEVEL4: mixedSeq = m_mixedAds4.loweredToMixedIdle; break;
                default: break;
            }
            if (mixedSeq != -1) {
                switch (m_adsState) {
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_LOWERED_TO_MIXED_IDLE; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_LOWERED_TO_MIXED_IDLE; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_LOWERED_TO_MIXED_IDLE; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_MIXED_IDLE; break;
                    default: break;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: MIXED LOWERED_TO_MIXED_IDLE (keep MIXED at normal)");
            } else {
                // Fallback: use non-MIXED LOWERED_TO_IDLE, keep MIXED state
                switch (m_adsState) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE; break;
                    default: break;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: fallback non-MIXED LOWERED_TO_IDLE (keep MIXED at normal)");
            }
        } else {
            // MIXED ADS → non-MIXED Normal: prefer MIXED_ACT_XXX_VM_LOWERED_TO_IDLE (exit MIXED)
            int mixedSeq = -1;
            switch (m_adsState) {
                case ADS_LEVEL1: mixedSeq = m_mixedAds1.loweredToIdle; break;
                case ADS_LEVEL2: mixedSeq = m_mixedAds2.loweredToIdle; break;
                case ADS_LEVEL3: mixedSeq = m_mixedAds3.loweredToIdle; break;
                case ADS_LEVEL4: mixedSeq = m_mixedAds4.loweredToIdle; break;
                default: break;
            }
            if (mixedSeq != -1) {
                switch (m_adsState) {
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_IDLE; break;
                    default: break;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: MIXED LOWERED_TO_IDLE (exit MIXED)");
            } else {
                // Fallback: use non-MIXED LOWERED_TO_IDLE
                switch (m_adsState) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE; break;
                    default: break;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: fallback non-MIXED LOWERED_TO_IDLE (exit MIXED)");
            }
        }
    } else {
        // Non-MIXED: use non-MIXED LOWERED_TO_IDLE
        switch (m_adsState) {
            case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE; break;
            case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE; break;
            case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE; break;
            case ADS_LEVEL4: transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE; break;
            default: break;
        }
    }
    if (transAct != -1) {
        SendActivityAnim(weapon, viewModel, transAct);
        if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: SendActivityAnim({})", transAct);
    }

    // Set state to ADS_NONE
    m_adsState = ADS_NONE;
    m_runtimeMode = AdsRuntimeMode::None;
    RestoreNormalLayerSequence(viewModel);

    // Handle MIXED state
    if (m_isMixed && !targetMixed) {
        // Exit MIXED entirely (animation handles the visual exit)
        m_isMixed = false;
        m_isMixedTransitioning = true;
        m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;
    } else if (m_isMixed && targetMixed) {
        // Stay in MIXED (now at normal/ADS_NONE level)
        // m_isMixed remains true
    }

    // Set transition flag
    m_isAdsTransitioning = true;
    m_adsTransitionEndTime = I::GlobalVars->curtime + ADS_TRANSITION_DURATION;

    if (G::Vars.adsLog) spdlog::info("[ADS] OnForcebackPressed: state now=ADS_NONE mixed={}", m_isMixed);
}

void AdsSupport::OnAdsBackPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnAdsBackPressed");

    if (!G::Vars.enableAdsSupport) return;
    if (IsModeCSession()) return;
    if (ShouldUseHoldAdsForCurrentWeapon()) return;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

    // No previous state to go back to
    if (!m_hasPrevState) {
        if (G::Vars.adsLog) spdlog::info("[ADS] OnAdsBackPressed: no prev state");
        return;
    }

    // Already at prev state
    if (m_adsState == m_prevAdsState && m_isMixed == m_prevIsMixed) {
        if (G::Vars.adsLog) spdlog::info("[ADS] OnAdsBackPressed: already at prev state");
        return;
    }

    // Block during transition
    if (m_isAdsTransitioning || m_isMixedTransitioning) {
        if (G::Vars.adsLog) spdlog::info("[ADS] OnAdsBackPressed: blocked by transition");
        return;
    }

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // CanAttackFull + CanPrimaryAttack check
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return;

    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
    if (!viewModel) return;

    // Weapon change check
    int weaponEntIdx = weapon->entindex();
    bool isDual = IsDualPistolCheck(weapon);
    if (weaponEntIdx != m_cachedWeaponEntIdx || isDual != m_cachedIsDualPistol) {
        m_hasPrevState = false;
        if (G::Vars.adsLog) spdlog::info("[ADS] OnAdsBackPressed: weapon changed, clearing prev state");
        return;
    }

    PerformAdsBack(viewModel, weapon);
}

int AdsSupport::SelectAdsBackTransAct() const {
    AdsState curAds = m_adsState;
    bool curMixed = m_isMixed;
    AdsState prevAds = m_prevAdsState;
    bool prevMixed = m_prevIsMixed;

    int transAct = -1;

    // Determine transition ACT based on current state, previous state, and direction.
    // When the direction matches a standard forward/exit chain, prioritize those ACTs.
    // Only use back-specific ACTs (IDLE_TO_PREV, IDLE_TO_MIXED_PREV) for actual backward transitions.
    if (curAds == ADS_NONE && !curMixed) {
        // From Normal state
        if (prevAds != ADS_NONE && !prevMixed) {
            // Case 1: Normal → prev ADS (non-MIXED): use standard entry ACT_XXX_VM_IDLE_TO_LOWERED
            switch (prevAds) {
                case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_IDLE_TO_LOWERED; break;
                case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_IDLE_TO_LOWERED; break;
                case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_IDLE_TO_LOWERED; break;
                case ADS_LEVEL4: transAct = ACT_FOURTH_VM_IDLE_TO_LOWERED; break;
                default: break;
            }
        } else if (prevAds != ADS_NONE && prevMixed) {
            // Case 2: Normal → prev MIXED at ADS level (non-MIXED0): ACT_XXX_VM_IDLE_TO_MIXED_IDLE
            // Mode B fallback: no dedicated idle→MIXED-idle transition; use the plain
            // enter transition (MIXED state is restored by the state swap).
            switch (prevAds) {
                case ADS_LEVEL1:
                    transAct = (m_ads1.idleToMixedIdle != -1)
                        ? ACT_PRIMARY_VM_IDLE_TO_MIXED_IDLE : ACT_PRIMARY_VM_IDLE_TO_LOWERED;
                    break;
                case ADS_LEVEL2:
                    transAct = (m_ads2.idleToMixedIdle != -1)
                        ? ACT_SECONDARY_VM_IDLE_TO_MIXED_IDLE : ACT_SECONDARY_VM_IDLE_TO_LOWERED;
                    break;
                case ADS_LEVEL3:
                    transAct = (m_ads3.idleToMixedIdle != -1)
                        ? ACT_TERTIARY_VM_IDLE_TO_MIXED_IDLE : ACT_TERTIARY_VM_IDLE_TO_LOWERED;
                    break;
                case ADS_LEVEL4:
                    transAct = (m_ads4.idleToMixedIdle != -1)
                        ? ACT_FOURTH_VM_IDLE_TO_MIXED_IDLE : ACT_FOURTH_VM_IDLE_TO_LOWERED;
                    break;
                default: break;
            }
        }
    }
    else if (curAds != ADS_NONE && !curMixed) {
        // From ADS (non-MIXED)
        if (!prevMixed) {
            // Case 3: ADS → prev ADS/Normal (both non-MIXED) — direction-aware
            if (prevAds == ADS_NONE) {
                // Exit to normal: use standard LOWERED_TO_IDLE
                switch (curAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE; break;
                    default: break;
                }
            } else if (prevAds > curAds) {
                // Forward direction (cur level < prev level, going to higher level): use standard IDLE_TO_NEXT
                switch (curAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_IDLE_TO_NEXT; break;
                    default: break;
                }
            } else {
                // Backward direction (higher→lower): use back-specific IDLE_TO_PREV
                switch (curAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_IDLE_TO_PREV; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_IDLE_TO_PREV; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_IDLE_TO_PREV; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_IDLE_TO_PREV; break;
                    default: break;
                }
            }
        } else if (prevAds != ADS_NONE) {
            // Case 5: ADS → prev MIXED (non-MIXED0) — direction-aware for same-level
            if (prevAds == curAds) {
                // Same level, entering MIXED: use standard MIXED_ON
                switch (curAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_MIXED_ON; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_MIXED_ON; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_MIXED_ON; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_MIXED_ON; break;
                    default: break;
                }
            } else {
                // Cross-level + MIXED change: use back-specific IDLE_TO_MIXED_PREV
                // (no standard equivalent for simultaneous level change + MIXED entry)
                // Mode B fallback: direction-aware non-MIXED level transition (MIXED
                // state is restored by the state swap and carried by bodygroups).
                if (prevAds > curAds) {
                    switch (curAds) {
                        case ADS_LEVEL1:
                            transAct = (m_ads1.idleToMixedPrev != -1)
                                ? ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV : ACT_PRIMARY_VM_IDLE_TO_NEXT;
                            break;
                        case ADS_LEVEL2:
                            transAct = (m_ads2.idleToMixedPrev != -1)
                                ? ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV : ACT_SECONDARY_VM_IDLE_TO_NEXT;
                            break;
                        case ADS_LEVEL3:
                            transAct = (m_ads3.idleToMixedPrev != -1)
                                ? ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV : ACT_TERTIARY_VM_IDLE_TO_NEXT;
                            break;
                        default: break;
                    }
                } else {
                    switch (curAds) {
                        case ADS_LEVEL1:
                            transAct = (m_ads1.idleToMixedPrev != -1)
                                ? ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV : ACT_PRIMARY_VM_IDLE_TO_PREV;
                            break;
                        case ADS_LEVEL2:
                            transAct = (m_ads2.idleToMixedPrev != -1)
                                ? ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV : ACT_SECONDARY_VM_IDLE_TO_PREV;
                            break;
                        case ADS_LEVEL3:
                            transAct = (m_ads3.idleToMixedPrev != -1)
                                ? ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV : ACT_TERTIARY_VM_IDLE_TO_PREV;
                            break;
                        case ADS_LEVEL4:
                            transAct = (m_ads4.idleToMixedPrev != -1)
                                ? ACT_FOURTH_VM_IDLE_TO_MIXED_PREV : ACT_FOURTH_VM_IDLE_TO_PREV;
                            break;
                        default: break;
                    }
                }
            }
        }
    }
    else if (curAds != ADS_NONE && curMixed) {
        // From MIXED (non-MIXED0, since curAds != ADS_NONE)
        if (prevMixed && prevAds != ADS_NONE) {
            // Case 4: MIXED → prev MIXED (both non-MIXED0) — direction-aware
            if (prevAds > curAds) {
                // Forward direction (cur level < prev level, going to higher level): use standard LOWERED_TO_NEXT
                // Mode B fallback: non-MIXED IDLE_TO_NEXT (MIXED state kept, visuals via bodygroup)
                switch (curAds) {
                    case ADS_LEVEL1:
                        transAct = (m_mixedAds1.loweredToNext != -1)
                            ? MIXED_ACT_PRIMARY_VM_LOWERED_TO_NEXT : ACT_PRIMARY_VM_IDLE_TO_NEXT;
                        break;
                    case ADS_LEVEL2:
                        transAct = (m_mixedAds2.loweredToNext != -1)
                            ? MIXED_ACT_SECONDARY_VM_LOWERED_TO_NEXT : ACT_SECONDARY_VM_IDLE_TO_NEXT;
                        break;
                    case ADS_LEVEL3:
                        transAct = (m_mixedAds3.loweredToNext != -1)
                            ? MIXED_ACT_TERTIARY_VM_LOWERED_TO_NEXT : ACT_TERTIARY_VM_IDLE_TO_NEXT;
                        break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_NEXT; break;
                    default: break;
                }
            } else {
                // Backward direction: use back-specific IDLE_TO_MIXED_PREV
                // Mode B fallback: non-MIXED IDLE_TO_PREV (MIXED state kept)
                switch (curAds) {
                    case ADS_LEVEL1:
                        transAct = (m_mixedAds1.idleToMixedPrev != -1)
                            ? MIXED_ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV : ACT_PRIMARY_VM_IDLE_TO_PREV;
                        break;
                    case ADS_LEVEL2:
                        transAct = (m_mixedAds2.idleToMixedPrev != -1)
                            ? MIXED_ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV : ACT_SECONDARY_VM_IDLE_TO_PREV;
                        break;
                    case ADS_LEVEL3:
                        transAct = (m_mixedAds3.idleToMixedPrev != -1)
                            ? MIXED_ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV : ACT_TERTIARY_VM_IDLE_TO_PREV;
                        break;
                    case ADS_LEVEL4:
                        transAct = (m_mixedAds4.idleToMixedPrev != -1)
                            ? MIXED_ACT_FOURTH_VM_IDLE_TO_MIXED_PREV : ACT_FOURTH_VM_IDLE_TO_PREV;
                        break;
                    default: break;
                }
            }
        } else if (!prevMixed) {
            // Case 6: MIXED → prev ADS/Normal (non-MIXED) — direction-aware
            if (prevAds == ADS_NONE) {
                // Exit to normal from MIXED ADS: use standard MIXED LOWERED_TO_IDLE with fallback
                switch (curAds) {
                    case ADS_LEVEL1:
                        transAct = (m_mixedAds1.loweredToIdle != -1)
                            ? MIXED_ACT_PRIMARY_VM_LOWERED_TO_IDLE : ACT_PRIMARY_VM_LOWERED_TO_IDLE;
                        break;
                    case ADS_LEVEL2:
                        transAct = (m_mixedAds2.loweredToIdle != -1)
                            ? MIXED_ACT_SECONDARY_VM_LOWERED_TO_IDLE : ACT_SECONDARY_VM_LOWERED_TO_IDLE;
                        break;
                    case ADS_LEVEL3:
                        transAct = (m_mixedAds3.loweredToIdle != -1)
                            ? MIXED_ACT_TERTIARY_VM_LOWERED_TO_IDLE : ACT_TERTIARY_VM_LOWERED_TO_IDLE;
                        break;
                    case ADS_LEVEL4:
                        transAct = (m_mixedAds4.loweredToIdle != -1)
                            ? MIXED_ACT_FOURTH_VM_LOWERED_TO_IDLE : ACT_FOURTH_VM_LOWERED_TO_IDLE;
                        break;
                    default: break;
                }
            } else if (prevAds > curAds) {
                // Forward direction (cur level < prev level, going to higher level): use standard IDLE_TO_NEXT exiting MIXED
                // Mode B fallback: non-MIXED IDLE_TO_NEXT (MIXED exit handled by state change)
                switch (curAds) {
                    case ADS_LEVEL1:
                        transAct = (m_mixedAds1.idleToNext != -1)
                            ? MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT : ACT_PRIMARY_VM_IDLE_TO_NEXT;
                        break;
                    case ADS_LEVEL2:
                        transAct = (m_mixedAds2.idleToNext != -1)
                            ? MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT : ACT_SECONDARY_VM_IDLE_TO_NEXT;
                        break;
                    case ADS_LEVEL3:
                        transAct = (m_mixedAds3.idleToNext != -1)
                            ? MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT : ACT_TERTIARY_VM_IDLE_TO_NEXT;
                        break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_IDLE_TO_NEXT; break;
                    default: break;
                }
            } else if (prevAds == curAds) {
                // Same level, exiting MIXED: use standard MIXED_OFF
                switch (curAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_MIXED_OFF; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_MIXED_OFF; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_MIXED_OFF; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_MIXED_OFF; break;
                    default: break;
                }
            } else {
                // Backward direction: use back-specific IDLE_TO_PREV
                // Mode B fallback: non-MIXED IDLE_TO_PREV (MIXED exit handled by state change)
                switch (curAds) {
                    case ADS_LEVEL1:
                        transAct = (m_mixedAds1.idleToPrev != -1)
                            ? MIXED_ACT_PRIMARY_VM_IDLE_TO_PREV : ACT_PRIMARY_VM_IDLE_TO_PREV;
                        break;
                    case ADS_LEVEL2:
                        transAct = (m_mixedAds2.idleToPrev != -1)
                            ? MIXED_ACT_SECONDARY_VM_IDLE_TO_PREV : ACT_SECONDARY_VM_IDLE_TO_PREV;
                        break;
                    case ADS_LEVEL3:
                        transAct = (m_mixedAds3.idleToPrev != -1)
                            ? MIXED_ACT_TERTIARY_VM_IDLE_TO_PREV : ACT_TERTIARY_VM_IDLE_TO_PREV;
                        break;
                    case ADS_LEVEL4:
                        transAct = (m_mixedAds4.idleToPrev != -1)
                            ? MIXED_ACT_FOURTH_VM_IDLE_TO_PREV : ACT_FOURTH_VM_IDLE_TO_PREV;
                        break;
                    default: break;
                }
            }
        }
    }
    else if (curAds == ADS_NONE && curMixed) {
        // Case 7: MIXED0 → prev state — direction-aware
        if (prevAds != ADS_NONE && prevMixed) {
            // MIXED0 → MIXED-N (forward, keep MIXED)
            // MIXED0→MIXED1: one-step, use existing MIXED_ACT_VM_LOWERED_TO_NEXT
            // MIXED0→MIXED2/3/4: use dedicated IDLE_TO_LOWERED ACTs (same concept as Normal→ADS2/3/4)
            // Mode B fallback: plain enter transition (MIXED state restored by the state swap)
            switch (prevAds) {
                case ADS_LEVEL1:
                    transAct = (m_mixedNormal.loweredToNext != -1)
                        ? MIXED_ACT_VM_LOWERED_TO_NEXT : ACT_PRIMARY_VM_IDLE_TO_LOWERED;
                    break;
                case ADS_LEVEL2:
                    transAct = (m_mixedAds2.enterFromMixedNormal != -1)
                        ? MIXED_ACT_SECONDARY_VM_IDLE_TO_LOWERED : ACT_SECONDARY_VM_IDLE_TO_LOWERED;
                    break;
                case ADS_LEVEL3:
                    transAct = (m_mixedAds3.enterFromMixedNormal != -1)
                        ? MIXED_ACT_TERTIARY_VM_IDLE_TO_LOWERED : ACT_TERTIARY_VM_IDLE_TO_LOWERED;
                    break;
                case ADS_LEVEL4:
                    transAct = (m_mixedAds4.enterFromMixedNormal != -1)
                        ? MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED : ACT_FOURTH_VM_IDLE_TO_LOWERED;
                    break;
                default: break;
            }
        } else if (prevAds != ADS_NONE && !prevMixed) {
            // MIXED0 → ADS-N (forward, exit MIXED)
            // Only reachable when MIXED-N doesn't exist; ADS-N is effectively the next level
            // Mode B fallback: plain enter transition of the previous level
            if (m_mixedNormal.idleToNext != -1) {
                transAct = MIXED_ACT_VM_IDLE_TO_NEXT;
            } else {
                switch (prevAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_IDLE_TO_LOWERED; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_IDLE_TO_LOWERED; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_IDLE_TO_LOWERED; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_IDLE_TO_LOWERED; break;
                    default: break;
                }
            }
        } else if (prevAds == ADS_NONE && !prevMixed) {
            // MIXED0 → Normal (exit MIXED): ACT_VM_MIXED_OFF
            transAct = ACT_VM_MIXED_OFF;
        }
    }

    return transAct;
}

int AdsSupport::SelectAdsBackTransSeq() const {
    AdsState curAds = m_adsState;
    bool curMixed = m_isMixed;
    AdsState prevAds = m_prevAdsState;
    bool prevMixed = m_prevIsMixed;

    // Mirrors SelectAdsBackTransAct() but returns the already-cached sequence index
    // for each transition, avoiding a redundant LookupSequenceForActivity call.
    if (curAds == ADS_NONE && !curMixed) {
        if (prevAds != ADS_NONE && !prevMixed) {
            switch (prevAds) {
                case ADS_LEVEL1: return m_ads1.enterFromNormal;
                case ADS_LEVEL2: return m_ads2.enterFromNormal;
                case ADS_LEVEL3: return m_ads3.enterFromNormal;
                case ADS_LEVEL4: return m_ads4.enterFromNormal;
                default: return -1;
            }
        } else if (prevAds != ADS_NONE && prevMixed) {
            switch (prevAds) {
                case ADS_LEVEL1: return (m_ads1.idleToMixedIdle != -1) ? m_ads1.idleToMixedIdle : m_ads1.enterFromNormal;
                case ADS_LEVEL2: return (m_ads2.idleToMixedIdle != -1) ? m_ads2.idleToMixedIdle : m_ads2.enterFromNormal;
                case ADS_LEVEL3: return (m_ads3.idleToMixedIdle != -1) ? m_ads3.idleToMixedIdle : m_ads3.enterFromNormal;
                case ADS_LEVEL4: return (m_ads4.idleToMixedIdle != -1) ? m_ads4.idleToMixedIdle : m_ads4.enterFromNormal;
                default: return -1;
            }
        }
    }
    else if (curAds != ADS_NONE && !curMixed) {
        if (!prevMixed) {
            if (prevAds == ADS_NONE) {
                switch (curAds) {
                    case ADS_LEVEL1: return m_ads1.exitToNormal;
                    case ADS_LEVEL2: return m_ads2.exitToNormal;
                    case ADS_LEVEL3: return m_ads3.exitToNormal;
                    case ADS_LEVEL4: return m_ads4.exitToNormal;
                    default: return -1;
                }
            } else if (prevAds > curAds) {
                switch (curAds) {
                    case ADS_LEVEL1: return m_ads1ToAds2;
                    case ADS_LEVEL2: return m_ads2ToAds3;
                    case ADS_LEVEL3: return m_ads3ToAds4;
                    default: return -1;
                }
            } else {
                switch (curAds) {
                    case ADS_LEVEL1: return m_ads1.idleToPrev;
                    case ADS_LEVEL2: return m_ads2.idleToPrev;
                    case ADS_LEVEL3: return m_ads3.idleToPrev;
                    case ADS_LEVEL4: return m_ads4.idleToPrev;
                    default: return -1;
                }
            }
        } else if (prevAds != ADS_NONE) {
            if (prevAds == curAds) {
                switch (curAds) {
                    case ADS_LEVEL1: return m_mixedAds1.mixedOn;
                    case ADS_LEVEL2: return m_mixedAds2.mixedOn;
                    case ADS_LEVEL3: return m_mixedAds3.mixedOn;
                    case ADS_LEVEL4: return m_mixedAds4.mixedOn;
                    default: return -1;
                }
            } else {
                if (prevAds > curAds) {
                    switch (curAds) {
                        case ADS_LEVEL1: return (m_ads1.idleToMixedPrev != -1) ? m_ads1.idleToMixedPrev : m_ads1ToAds2;
                        case ADS_LEVEL2: return (m_ads2.idleToMixedPrev != -1) ? m_ads2.idleToMixedPrev : m_ads2ToAds3;
                        case ADS_LEVEL3: return (m_ads3.idleToMixedPrev != -1) ? m_ads3.idleToMixedPrev : m_ads3ToAds4;
                        default: return -1;
                    }
                } else {
                    switch (curAds) {
                        case ADS_LEVEL1: return (m_ads1.idleToMixedPrev != -1) ? m_ads1.idleToMixedPrev : m_ads1.idleToPrev;
                        case ADS_LEVEL2: return (m_ads2.idleToMixedPrev != -1) ? m_ads2.idleToMixedPrev : m_ads2.idleToPrev;
                        case ADS_LEVEL3: return (m_ads3.idleToMixedPrev != -1) ? m_ads3.idleToMixedPrev : m_ads3.idleToPrev;
                        case ADS_LEVEL4: return (m_ads4.idleToMixedPrev != -1) ? m_ads4.idleToMixedPrev : m_ads4.idleToPrev;
                        default: return -1;
                    }
                }
            }
        }
    }
    else if (curAds != ADS_NONE && curMixed) {
        if (prevMixed && prevAds != ADS_NONE) {
            if (prevAds > curAds) {
                switch (curAds) {
                    case ADS_LEVEL1: return (m_mixedAds1.loweredToNext != -1) ? m_mixedAds1.loweredToNext : m_ads1ToAds2;
                    case ADS_LEVEL2: return (m_mixedAds2.loweredToNext != -1) ? m_mixedAds2.loweredToNext : m_ads2ToAds3;
                    case ADS_LEVEL3: return (m_mixedAds3.loweredToNext != -1) ? m_mixedAds3.loweredToNext : m_ads3ToAds4;
                    case ADS_LEVEL4: return m_mixedAds4.loweredToNext;
                    default: return -1;
                }
            } else {
                switch (curAds) {
                    case ADS_LEVEL1: return (m_mixedAds1.idleToMixedPrev != -1) ? m_mixedAds1.idleToMixedPrev : m_ads1.idleToPrev;
                    case ADS_LEVEL2: return (m_mixedAds2.idleToMixedPrev != -1) ? m_mixedAds2.idleToMixedPrev : m_ads2.idleToPrev;
                    case ADS_LEVEL3: return (m_mixedAds3.idleToMixedPrev != -1) ? m_mixedAds3.idleToMixedPrev : m_ads3.idleToPrev;
                    case ADS_LEVEL4: return (m_mixedAds4.idleToMixedPrev != -1) ? m_mixedAds4.idleToMixedPrev : m_ads4.idleToPrev;
                    default: return -1;
                }
            }
        } else if (!prevMixed) {
            if (prevAds == ADS_NONE) {
                switch (curAds) {
                    case ADS_LEVEL1: return (m_mixedAds1.loweredToIdle != -1) ? m_mixedAds1.loweredToIdle : m_ads1.exitToNormal;
                    case ADS_LEVEL2: return (m_mixedAds2.loweredToIdle != -1) ? m_mixedAds2.loweredToIdle : m_ads2.exitToNormal;
                    case ADS_LEVEL3: return (m_mixedAds3.loweredToIdle != -1) ? m_mixedAds3.loweredToIdle : m_ads3.exitToNormal;
                    case ADS_LEVEL4: return (m_mixedAds4.loweredToIdle != -1) ? m_mixedAds4.loweredToIdle : m_ads4.exitToNormal;
                    default: return -1;
                }
            } else if (prevAds > curAds) {
                switch (curAds) {
                    case ADS_LEVEL1: return (m_mixedAds1.idleToNext != -1) ? m_mixedAds1.idleToNext : m_ads1ToAds2;
                    case ADS_LEVEL2: return (m_mixedAds2.idleToNext != -1) ? m_mixedAds2.idleToNext : m_ads2ToAds3;
                    case ADS_LEVEL3: return (m_mixedAds3.idleToNext != -1) ? m_mixedAds3.idleToNext : m_ads3ToAds4;
                    case ADS_LEVEL4: return m_mixedAds4.idleToNext;
                    default: return -1;
                }
            } else if (prevAds == curAds) {
                switch (curAds) {
                    case ADS_LEVEL1: return m_mixedAds1.mixedOff;
                    case ADS_LEVEL2: return m_mixedAds2.mixedOff;
                    case ADS_LEVEL3: return m_mixedAds3.mixedOff;
                    case ADS_LEVEL4: return m_mixedAds4.mixedOff;
                    default: return -1;
                }
            } else {
                switch (curAds) {
                    case ADS_LEVEL1: return (m_mixedAds1.idleToPrev != -1) ? m_mixedAds1.idleToPrev : m_ads1.idleToPrev;
                    case ADS_LEVEL2: return (m_mixedAds2.idleToPrev != -1) ? m_mixedAds2.idleToPrev : m_ads2.idleToPrev;
                    case ADS_LEVEL3: return (m_mixedAds3.idleToPrev != -1) ? m_mixedAds3.idleToPrev : m_ads3.idleToPrev;
                    case ADS_LEVEL4: return (m_mixedAds4.idleToPrev != -1) ? m_mixedAds4.idleToPrev : m_ads4.idleToPrev;
                    default: return -1;
                }
            }
        }
    }
    else if (curAds == ADS_NONE && curMixed) {
        if (prevAds != ADS_NONE && prevMixed) {
            switch (prevAds) {
                case ADS_LEVEL1: return (m_mixedNormal.loweredToNext != -1) ? m_mixedNormal.loweredToNext : m_ads1.enterFromNormal;
                case ADS_LEVEL2: return (m_mixedAds2.enterFromMixedNormal != -1) ? m_mixedAds2.enterFromMixedNormal : m_ads2.enterFromNormal;
                case ADS_LEVEL3: return (m_mixedAds3.enterFromMixedNormal != -1) ? m_mixedAds3.enterFromMixedNormal : m_ads3.enterFromNormal;
                case ADS_LEVEL4: return (m_mixedAds4.enterFromMixedNormal != -1) ? m_mixedAds4.enterFromMixedNormal : m_ads4.enterFromNormal;
                default: return -1;
            }
        } else if (prevAds != ADS_NONE && !prevMixed) {
            if (m_mixedNormal.idleToNext != -1) return m_mixedNormal.idleToNext;
            switch (prevAds) {
                case ADS_LEVEL1: return m_ads1.enterFromNormal;
                case ADS_LEVEL2: return m_ads2.enterFromNormal;
                case ADS_LEVEL3: return m_ads3.enterFromNormal;
                case ADS_LEVEL4: return m_ads4.enterFromNormal;
                default: return -1;
            }
        } else if (prevAds == ADS_NONE && !prevMixed) {
            return m_mixedNormal.mixedOff;
        }
    }

    return -1;
}

void AdsSupport::PerformAdsBack(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon) {
    AdsState curAds = m_adsState;
    bool curMixed = m_isMixed;
    AdsState prevAds = m_prevAdsState;
    bool prevMixed = m_prevIsMixed;

    int transAct = SelectAdsBackTransAct();

    if (transAct == -1) {
        if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsBack: no matching ACT for cur=({},{}) -> prev=({},{})",
            (int)curAds, curMixed, (int)prevAds, prevMixed);
        return;
    }

    // Use cached sequence index to verify the model has this animation
    if (SelectAdsBackTransSeq() == -1) {
        if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsBack: no sequence for ACT {} (cur=({},{}) -> prev=({},{}))",
            transAct, (int)curAds, curMixed, (int)prevAds, prevMixed);
        return;
    }

    // Check viewModel is accessible for animation playback
    C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
    if (!pAnim) return;

    // Play the transition animation
    SendActivityAnim(weapon, viewModel, transAct);
    if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsBack: SendActivityAnim({}) for ({},{})->({},{}) mode={}",
        transAct, (int)curAds, curMixed, (int)prevAds, prevMixed, RuntimeModeName(m_runtimeMode));

    // Swap states: current becomes prev, prev becomes current
    m_prevAdsState = curAds;
    m_prevIsMixed = curMixed;
    m_adsState = prevAds;
    m_runtimeMode = m_adsState == ADS_NONE
        ? AdsRuntimeMode::None : SessionRuntimeMode();
    m_isMixed = prevMixed;

    // Sync the preserve-on-switch slot with the restored level.
    UpdatePreserveSlotForCurrentWeapon();

    // Set transition flags
    m_isAdsTransitioning = true;
    m_adsTransitionEndTime = I::GlobalVars->curtime + ADS_TRANSITION_DURATION;

    if (curMixed != prevMixed) {
        m_isMixedTransitioning = true;
        m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;
    }

    // Restore layer sequence when going back to normal state (ADS_NONE, non-MIXED)
    if (m_adsState == ADS_NONE && !m_isMixed) {
        RestoreNormalLayerSequence(viewModel);
    }

    if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsBack: state now=({},{}) prev=({},{})",
        (int)m_adsState, m_isMixed, (int)m_prevAdsState, m_prevIsMixed);
}

bool AdsSupport::PerformHoldAdsEnter() {
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return false;

    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!viewModel || !weapon) return false;

    if (IsModeCSession()) {
        if (m_modeCPhase == AdsModeCPhase::Calibrating
            || m_modeCPhase == AdsModeCPhase::Entering
            || m_modeCPhase == AdsModeCPhase::Active) return true;
        ViewModelScopeAddonPose pose = m_modeCPoseIdentity;
        ViewModelScopeAddonPose refreshedPose;
        if (F::ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
                viewModel, weapon, refreshedPose)) {
            if (!ModeCPoseIdentityMatches(refreshedPose)) {
                ResetModeCImmediate();
                return false;
            }
            pose = refreshedPose;
        }
        if (m_modeCPhase == AdsModeCPhase::Exiting) {
            return TryBeginModeC(viewModel, weapon, pose);
        }
        ResetModeCImmediate();
        return false;
    }

    if (m_adsState == ADS_NONE && !m_isMixed) {
        ViewModelScopeAddonPose pose;
        if (F::ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
                viewModel, weapon, pose)
            && TryBeginModeC(viewModel, weapon, pose)) {
            return true;
        }
    }

    if (m_isAdsTransitioning || m_isMixedTransitioning
        || m_adsState != ADS_NONE || m_isMixed) {
        return false;
    }

    const int weaponEntIdx = weapon->entindex();
    const bool isDual = IsDualPistolCheck(weapon);
    if (weaponEntIdx != m_cachedWeaponEntIdx || isDual != m_cachedIsDualPistol
        || m_adsAnimationCacheInvalidated) {
        m_cachedWeaponEntIdx = weaponEntIdx;
        m_cachedWeaponId = GetNormalizedWeaponId(weapon);
        m_cachedIsDualPistol = isDual;

        if (IsNativeScopeWeapon(m_cachedWeaponId)
            && GetScopeMode(m_cachedWeaponId) == SCOPE_DISABLED) {
            m_hasAds1 = false;
            return false;
        }
        CacheAdsAnimations(viewModel);
        CacheMixedAnimations(viewModel);
    }

    // Hold mode intentionally recognizes ADS1 only. A model that provides only
    // ADS2/3/4 is unsupported instead of silently entering a higher level.
    if (!m_hasAds1) return false;

    m_prevAdsState = ADS_NONE;
    m_prevIsMixed = false;
    m_hasPrevState = true;
    SetStateWithTransition(viewModel, weapon, ADS_NONE, ADS_LEVEL1);
    m_isAdsTransitioning = true;
    m_adsTransitionEndTime = I::GlobalVars
        ? I::GlobalVars->curtime + ADS_TRANSITION_DURATION
        : 0.0f;
    return m_adsState == ADS_LEVEL1;
}

void AdsSupport::PerformAdsToggle() {
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) {
        if (m_adsState != ADS_NONE) SilentExitADS();
        return;
    }

    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
    if (!viewModel) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    if (IsModeCSession()) {
        if (m_modeCPhase == AdsModeCPhase::Calibrating
            || m_modeCPhase == AdsModeCPhase::Entering
            || m_modeCPhase == AdsModeCPhase::Active) {
            BeginModeCExit();
        } else if (m_modeCPhase == AdsModeCPhase::Exiting) {
            ViewModelScopeAddonPose pose = m_modeCPoseIdentity;
            ViewModelScopeAddonPose refreshedPose;
            if (F::ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
                    viewModel, weapon, refreshedPose)) {
                if (!ModeCPoseIdentityMatches(refreshedPose)) {
                    ResetModeCImmediate();
                    return;
                }
                pose = refreshedPose;
            }
            if (!TryBeginModeC(viewModel, weapon, pose)) {
                ResetModeCImmediate();
            }
        }
        return;
    }

    // A ready type 4 pose owns normal-state ADS entry before any Mode A model
    // activity cache is touched. A/MIXED sessions already in progress remain A.
    if (m_adsState == ADS_NONE && !m_isMixed) {
        ViewModelScopeAddonPose pose;
        if (F::ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
                viewModel, weapon, pose)
            && TryBeginModeC(viewModel, weapon, pose)) {
            return;
        }
    }

    // Existing Mode A/MIXED mutual exclusion remains unchanged. Mode C entry
    // above intentionally does not participate in these flags.
    if (m_isAdsTransitioning || m_isMixedTransitioning) {
        if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: blocked by transition (ads={} mixed={})", m_isAdsTransitioning, m_isMixedTransitioning);
        return;
    }

    // 武器变更检测及动画缓存
    int weaponEntIdx = weapon->entindex();
    bool isDual = IsDualPistolCheck(weapon);

    if (weaponEntIdx != m_cachedWeaponEntIdx || isDual != m_cachedIsDualPistol
        || m_adsAnimationCacheInvalidated) {
        if (m_adsState != ADS_NONE) {
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: weapon changed, SilentExitADS");
            SavePreservedAdsForCachedWeapon();
            SilentExitADS();
        }
        if (m_isMixed) {
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: weapon changed, SilentExitMixed");
            SilentExitMixed();
        }
        m_cachedWeaponEntIdx = weaponEntIdx;
        m_cachedWeaponId = GetNormalizedWeaponId(weapon);
        m_cachedIsDualPistol = isDual;

        // 原生瞄准镜武器且scope mode为关闭时不缓存ADS
        if (IsNativeScopeWeapon(m_cachedWeaponId) && GetScopeMode(m_cachedWeaponId) == SCOPE_DISABLED) {
            m_hasAds1 = false;
            m_hasAds2 = false;
            m_hasAds3 = false;
            m_hasAds4 = false;
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: scope weapon id={} mode=disabled, ADS disabled", m_cachedWeaponId);
            return;
        }
        CacheAdsAnimations(viewModel);
        CacheMixedAnimations(viewModel);
    }

    if (!m_hasAds1 && !m_hasAds2 && !m_hasAds3 && !m_hasAds4) return;

    // 状态切换: 常态→机瞄1→机瞄2→机瞄3→机瞄4→常态（跳过不存在的级别）
    AdsState nextState = ADS_NONE;
    switch (m_adsState) {
        case ADS_NONE:
            if (m_hasAds1)      nextState = ADS_LEVEL1;
            else if (m_hasAds2) nextState = ADS_LEVEL2;
            else if (m_hasAds3) nextState = ADS_LEVEL3;
            else if (m_hasAds4) nextState = ADS_LEVEL4;
            break;
        case ADS_LEVEL1:
            if (m_hasAds2)      nextState = ADS_LEVEL2;
            else if (m_hasAds3) nextState = ADS_LEVEL3;
            else if (m_hasAds4) nextState = ADS_LEVEL4;
            else                nextState = ADS_NONE;
            break;
        case ADS_LEVEL2:
            if (m_hasAds3)      nextState = ADS_LEVEL3;
            else if (m_hasAds4) nextState = ADS_LEVEL4;
            else                nextState = ADS_NONE;
            break;
        case ADS_LEVEL3:
            if (m_hasAds4)      nextState = ADS_LEVEL4;
            else                nextState = ADS_NONE;
            break;
        case ADS_LEVEL4:
            nextState = ADS_NONE;
            break;
    }

    if (nextState == m_adsState) return;

    // Save current state as previous for necola_ads_back (before SetStateWithTransition may change m_isMixed)
    m_prevAdsState = m_adsState;
    m_prevIsMixed = m_isMixed;
    m_hasPrevState = true;

    if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: transition {}→{} mode={}", (int)m_adsState, (int)nextState, RuntimeModeName(m_runtimeMode));
    SetStateWithTransition(viewModel, weapon, m_adsState, nextState);

    // Set ADS transition flag
    m_isAdsTransitioning = true;
    m_adsTransitionEndTime = I::GlobalVars->curtime + ADS_TRANSITION_DURATION;

    // MIXED state during level transitions is now handled inside SetStateWithTransition
    // via MIXED_ACT_XXX_VM_IDLE_TO_NEXT (exit MIXED) / LOWERED_TO_NEXT (keep MIXED)
}

void AdsSupport::PerformMixedToggle() {
    // Block MIXED toggle during active transition (either ADS or MIXED)
    if (m_isAdsTransitioning || m_isMixedTransitioning) {
        if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: blocked by transition (ads={} mixed={})", m_isAdsTransitioning, m_isMixedTransitioning);
        return;
    }

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;

    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
    if (!viewModel) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // 武器变更检测及动画缓存
    int weaponEntIdx = weapon->entindex();
    bool isDual = IsDualPistolCheck(weapon);

    if (weaponEntIdx != m_cachedWeaponEntIdx || isDual != m_cachedIsDualPistol
        || m_adsAnimationCacheInvalidated) {
        if (m_adsState != ADS_NONE) {
            SavePreservedAdsForCachedWeapon();
            SilentExitADS();
        }
        if (m_isMixed) SilentExitMixed();
        m_cachedWeaponEntIdx = weaponEntIdx;
        m_cachedWeaponId = GetNormalizedWeaponId(weapon);
        m_cachedIsDualPistol = isDual;
        CacheAdsAnimations(viewModel);
        CacheMixedAnimations(viewModel);
    }

    if (m_isMixed) {
        // Exit MIXED
        // Save current state as previous for necola_ads_back
        m_prevAdsState = m_adsState;
        m_prevIsMixed = m_isMixed;
        m_hasPrevState = true;

        // Get the MIXED OFF transition for current ADS state
        int transAct = -1;
        switch (m_adsState) {
            case ADS_NONE:   transAct = ACT_VM_MIXED_OFF; break;
            case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_MIXED_OFF; break;
            case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_MIXED_OFF; break;
            case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_MIXED_OFF; break;
            case ADS_LEVEL4: transAct = ACT_FOURTH_VM_MIXED_OFF; break;
        }
        if (transAct != -1) {
            SendActivityAnim(weapon, viewModel, transAct);
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: exit MIXED SendActivityAnim({}) mode={}", transAct, RuntimeModeName(m_runtimeMode));
        }
        m_isMixed = false;
        m_isMixedTransitioning = true;
        m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;

        // Restore layer sequence on MIXED exit (similar to ADS exit)
        RestoreNormalLayerSequence(viewModel);

        if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: MIXED now=false mode={}", RuntimeModeName(m_runtimeMode));
    } else {
        // Enter MIXED - check if current state has MIXED animations
        if (!HasMixedForCurrentState()) {
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: no MIXED for current state, skipping");
            return;
        }

        // Save current state as previous for necola_ads_back
        m_prevAdsState = m_adsState;
        m_prevIsMixed = m_isMixed;
        m_hasPrevState = true;

        int transAct = -1;
        switch (m_adsState) {
            case ADS_NONE:   transAct = ACT_VM_MIXED_ON; break;
            case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_MIXED_ON; break;
            case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_MIXED_ON; break;
            case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_MIXED_ON; break;
            case ADS_LEVEL4: transAct = ACT_FOURTH_VM_MIXED_ON; break;
        }
        if (transAct != -1) {
            SendActivityAnim(weapon, viewModel, transAct);
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: enter MIXED SendActivityAnim({}) mode={}", transAct, RuntimeModeName(m_runtimeMode));
        }
        m_isMixed = true;
        m_isMixedTransitioning = true;
        m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;

        if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: MIXED now=true mode={}", RuntimeModeName(m_runtimeMode));
    }
}

void AdsSupport::SetStateWithTransition(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon, AdsState from, AdsState to) {
    if (to != ADS_NONE) {
        ClearPendingPreservedAdsRestore("explicit_state_transition");
    }
    // 播放过渡动画（设置m_nLayerSequence）
    int transAct = -1;

    // Check if target level has MIXED animations (for MIXED transition selection)
    bool targetHasMixed = false;
    switch (to) {
        case ADS_NONE:   targetHasMixed = m_hasMixedNormal; break;
        case ADS_LEVEL1: targetHasMixed = m_hasMixedAds1; break;
        case ADS_LEVEL2: targetHasMixed = m_hasMixedAds2; break;
        case ADS_LEVEL3: targetHasMixed = m_hasMixedAds3; break;
        case ADS_LEVEL4: targetHasMixed = m_hasMixedAds4; break;
    }

    // 退出至常态 — MIXED-aware LOWERED_TO_IDLE selection
    if (to == ADS_NONE) {
        if (m_isMixed) {
            if (targetHasMixed) {
                // MIXED ADS → MIXED Normal: prefer MIXED_ACT_XXX_VM_LOWERED_TO_MIXED_IDLE (keep MIXED)
                int mixedSeq = -1;
                switch (from) {
                    case ADS_LEVEL1: mixedSeq = m_mixedAds1.loweredToMixedIdle; break;
                    case ADS_LEVEL2: mixedSeq = m_mixedAds2.loweredToMixedIdle; break;
                    case ADS_LEVEL3: mixedSeq = m_mixedAds3.loweredToMixedIdle; break;
                    case ADS_LEVEL4: mixedSeq = m_mixedAds4.loweredToMixedIdle; break;
                    default: break;
                }
                if (mixedSeq != -1) {
                    switch (from) {
                        case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_LOWERED_TO_MIXED_IDLE; break;
                        case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_LOWERED_TO_MIXED_IDLE; break;
                        case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_LOWERED_TO_MIXED_IDLE; break;
                        case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_MIXED_IDLE; break;
                        default: break;
                    }
                    if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: MIXED LOWERED_TO_MIXED_IDLE (keep MIXED at normal)");
                } else {
                    // Fallback: use non-MIXED LOWERED_TO_IDLE, keep MIXED state
                    if      (from == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE;
                    else if (from == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE;
                    else if (from == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE;
                    else if (from == ADS_LEVEL4) transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE;
                    if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: fallback non-MIXED LOWERED_TO_IDLE (keep MIXED at normal)");
                }
            } else {
                // MIXED ADS → non-MIXED Normal: prefer MIXED_ACT_XXX_VM_LOWERED_TO_IDLE (exit MIXED)
                int mixedSeq = -1;
                switch (from) {
                    case ADS_LEVEL1: mixedSeq = m_mixedAds1.loweredToIdle; break;
                    case ADS_LEVEL2: mixedSeq = m_mixedAds2.loweredToIdle; break;
                    case ADS_LEVEL3: mixedSeq = m_mixedAds3.loweredToIdle; break;
                    case ADS_LEVEL4: mixedSeq = m_mixedAds4.loweredToIdle; break;
                    default: break;
                }
                if (mixedSeq != -1) {
                    switch (from) {
                        case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_LOWERED_TO_IDLE; break;
                        case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_LOWERED_TO_IDLE; break;
                        case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_LOWERED_TO_IDLE; break;
                        case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_IDLE; break;
                        default: break;
                    }
                    if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: MIXED LOWERED_TO_IDLE (exit MIXED)");
                } else {
                    // Fallback: use non-MIXED LOWERED_TO_IDLE
                    if      (from == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE;
                    else if (from == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE;
                    else if (from == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE;
                    else if (from == ADS_LEVEL4) transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE;
                    if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: fallback non-MIXED LOWERED_TO_IDLE (exit MIXED)");
                }
                // Exit MIXED
                m_isMixed = false;
                m_isMixedTransitioning = true;
                m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;
            }
        } else {
            // Non-MIXED: use non-MIXED LOWERED_TO_IDLE
            if      (from == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_LOWERED_TO_IDLE;
            else if (from == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_LOWERED_TO_IDLE;
            else if (from == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_LOWERED_TO_IDLE;
            else if (from == ADS_LEVEL4) transAct = ACT_FOURTH_VM_LOWERED_TO_IDLE;
        }
    }
    // 从常态进入或级别间切换 — handle MIXED state transitions
    else if (m_isMixed) {
        // Currently in MIXED state: use MIXED transition activities
        if (targetHasMixed) {
            // Both current and target have MIXED → LOWERED_TO_NEXT (keep MIXED)
            // Mode B fallback: when the model has no MIXED-state level transition
            // (no dedicated MIXED acts), use the non-MIXED level transition and keep
            // MIXED — the bodygroup visual state persists across the transition.
            int mixedSeq = -1;
            switch (from) {
                case ADS_NONE:   mixedSeq = m_mixedNormal.loweredToNext; break;
                case ADS_LEVEL1: mixedSeq = m_mixedAds1.loweredToNext; break;
                case ADS_LEVEL2: mixedSeq = m_mixedAds2.loweredToNext; break;
                case ADS_LEVEL3: mixedSeq = m_mixedAds3.loweredToNext; break;
                case ADS_LEVEL4: mixedSeq = m_mixedAds4.loweredToNext; break;
                default: break;
            }
            if (mixedSeq != -1) {
                switch (from) {
                    case ADS_NONE:   transAct = MIXED_ACT_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_NEXT; break;
                    default: break;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: MIXED LOWERED_TO_NEXT (keep MIXED)");
            } else {
                if (from == ADS_NONE) {
                    if      (to == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_IDLE_TO_LOWERED;
                    else if (to == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_IDLE_TO_LOWERED;
                    else if (to == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_IDLE_TO_LOWERED;
                    else if (to == ADS_LEVEL4) transAct = ACT_FOURTH_VM_IDLE_TO_LOWERED;
                } else {
                    if      (from == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_IDLE_TO_NEXT;
                    else if (from == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_IDLE_TO_NEXT;
                    else if (from == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_IDLE_TO_NEXT;
                    else if (from == ADS_LEVEL4) transAct = ACT_FOURTH_VM_IDLE_TO_NEXT;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: fallback non-MIXED {} (keep MIXED, Mode B)", transAct);
            }
        } else {
            // Current has MIXED but target doesn't → IDLE_TO_NEXT (exit MIXED)
            // Mode B fallback: same non-MIXED level transition when the MIXED
            // variant is missing; the explicit m_isMixed=false below still applies.
            int mixedSeq = -1;
            switch (from) {
                case ADS_NONE:   mixedSeq = m_mixedNormal.idleToNext; break;
                case ADS_LEVEL1: mixedSeq = m_mixedAds1.idleToNext; break;
                case ADS_LEVEL2: mixedSeq = m_mixedAds2.idleToNext; break;
                case ADS_LEVEL3: mixedSeq = m_mixedAds3.idleToNext; break;
                case ADS_LEVEL4: mixedSeq = m_mixedAds4.idleToNext; break;
                default: break;
            }
            if (mixedSeq != -1) {
                switch (from) {
                    case ADS_NONE:   transAct = MIXED_ACT_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_IDLE_TO_NEXT; break;
                    default: break;
                }
            } else {
                if (from == ADS_NONE) {
                    if      (to == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_IDLE_TO_LOWERED;
                    else if (to == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_IDLE_TO_LOWERED;
                    else if (to == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_IDLE_TO_LOWERED;
                    else if (to == ADS_LEVEL4) transAct = ACT_FOURTH_VM_IDLE_TO_LOWERED;
                } else {
                    if      (from == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_IDLE_TO_NEXT;
                    else if (from == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_IDLE_TO_NEXT;
                    else if (from == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_IDLE_TO_NEXT;
                    else if (from == ADS_LEVEL4) transAct = ACT_FOURTH_VM_IDLE_TO_NEXT;
                }
                if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: fallback non-MIXED {} (exit MIXED, Mode B)", transAct);
            }
            // Exit MIXED (the transition animation handles the visual exit)
            m_isMixed = false;
            m_isMixedTransitioning = true;
            m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;
            if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: MIXED IDLE_TO_NEXT (exit MIXED)");
        }
    }
    // 非MIXED状态：从常态进入
    else if (from == ADS_NONE) {
        if      (to == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_IDLE_TO_LOWERED;
        else if (to == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_IDLE_TO_LOWERED;
        else if (to == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_IDLE_TO_LOWERED;
        else if (to == ADS_LEVEL4) transAct = ACT_FOURTH_VM_IDLE_TO_LOWERED;
    }
    // 非MIXED状态：级别间切换（使用源级别的IDLE_TO_NEXT过渡）
    else {
        if      (from == ADS_LEVEL1) transAct = ACT_PRIMARY_VM_IDLE_TO_NEXT;
        else if (from == ADS_LEVEL2) transAct = ACT_SECONDARY_VM_IDLE_TO_NEXT;
        else if (from == ADS_LEVEL3) transAct = ACT_TERTIARY_VM_IDLE_TO_NEXT;
        else if (from == ADS_LEVEL4) transAct = ACT_FOURTH_VM_IDLE_TO_NEXT;
    }

    if (transAct != -1) {
        SendActivityAnim(weapon, viewModel, transAct);
        if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: {}→{} SendActivityAnim({})", (int)from, (int)to, transAct);
    }

    m_adsState = to;
    m_runtimeMode = to == ADS_NONE
        ? AdsRuntimeMode::None : SessionRuntimeMode();
    if (to != ADS_NONE && weapon)
        RemoveModeCPreserveBlock(weapon, GetNormalizedWeaponId(weapon));

    // When exiting ADS, restore m_nLayerSequence to the server's normal sequence.
    if (to == ADS_NONE) {
        RestoreNormalLayerSequence(viewModel);
    }

    // Keep the preserve-on-switch slot in sync with the new ADS state so a weapon
    // switch restores the latest level (and a manual exit records ADS_NONE).
    if (weapon) {
        int preserveId = GetNormalizedWeaponId(weapon);
        PreserveSlot& ps = GetPreserveSlotForWeaponId(preserveId);
        ps.adsState = m_adsState;
        ps.isMixed = m_isMixed;
        ps.weaponType = preserveId;
        ps.weaponEntIdx = weapon->entindex();
    }

    if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: state now={} mode={}", (int)m_adsState, RuntimeModeName(m_runtimeMode));
}

void AdsSupport::ForceExitADS() {
    if (IsModeCSession()) {
        if (G::Vars.enableAdsSupport) BeginModeCExit();
        else ResetModeCImmediate();
        return;
    }
    if (m_adsState == ADS_NONE && !m_isMixed) {
        AdsScopeRT.UpdateMaterialBinding(false);
        return;
    }
    if (G::Vars.adsLog) spdlog::info("[ADS] ForceExitADS: from level={} mixed={}", (int)m_adsState, m_isMixed);

    if (m_isMixed) SilentExitMixed();

    if (m_adsState == ADS_NONE) {
        AdsScopeRT.UpdateMaterialBinding(false);
        return;
    }

    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
            C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
            if (viewModel && weapon) {
                SetStateWithTransition(viewModel, weapon, m_adsState, ADS_NONE);
                AdsScopeRT.UpdateMaterialBinding(false);
                return;
            }
        }
    }
    m_adsState = ADS_NONE;
    m_runtimeMode = AdsRuntimeMode::None;
    AdsScopeRT.UpdateMaterialBinding(false);
}

void AdsSupport::SilentExitADS() {
    if (IsModeCSession()) {
        ResetModeCImmediate();
        return;
    }
    if (G::Vars.adsLog) spdlog::info("[ADS] SilentExitADS: from level={}", (int)m_adsState);

    // Save current state as prev so necola_ads_back can return after silent exit
    m_prevAdsState = m_adsState;
    m_prevIsMixed = m_isMixed;
    m_hasPrevState = true;

    m_adsState = ADS_NONE;
    m_runtimeMode = AdsRuntimeMode::None;
    m_isAdsTransitioning = false;
    AdsScopeRT.UpdateMaterialBinding(false);

    // Also exit MIXED silently; skip re-saving prev (already captured above)
    if (m_isMixed) SilentExitMixed(false);

    // Restore m_nLayerSequence to the server's normal (non-ADS) sequence.
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
            if (viewModel) {
                RestoreNormalLayerSequence(viewModel);
            }
        }
    }

    // Preserve-on-switch: when exiting ADS on the SAME weapon (manual exit, missing
    // action, ModPoly poly switch, ...), record ADS_NONE so a later weapon switch-back
    // does not restore a stale state.  Weapon-change exits save their state BEFORE
    // calling SilentExitADS (SavePreservedAdsForCachedWeapon) and are skipped here
    // because the current active weapon no longer matches the cached weapon.
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocalPreserve = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocalPreserve && !pLocalPreserve->deadflag()) {
            C_TerrorWeapon* pWeaponPreserve = pLocalPreserve->GetActiveWeapon()->As<C_TerrorWeapon*>();
            if (pWeaponPreserve && pWeaponPreserve->entindex() == m_cachedWeaponEntIdx) {
                UpdatePreserveSlotForCurrentWeapon();
            }
        }
    }
}

void AdsSupport::SilentExitAdsKeepMixed() {
    if (IsModeCSession()) {
        ResetModeCImmediate();
        return;
    }
    if (G::Vars.adsLog) spdlog::info("[ADS] SilentExitAdsKeepMixed: from level={} mixed={}", (int)m_adsState, m_isMixed);

    // Save current state as prev so necola_ads_back can return after silent exit
    m_prevAdsState = m_adsState;
    m_prevIsMixed = m_isMixed;
    m_hasPrevState = true;

    m_adsState = ADS_NONE;
    m_runtimeMode = AdsRuntimeMode::None;
    m_isAdsTransitioning = false;
    AdsScopeRT.UpdateMaterialBinding(false);

    // MIXED 保留：不调 SilentExitMixed（其内部 ClearBodygroupCache 会把 bodygroup
    // 复位到常态值）；仅恢复 layer 序列。MIXED 视觉值由 BodygroupFix 现有缓存
    //（mode B MIXED 态 = 2）继续逐帧重应用，降级后即为 MIXED0 视觉。
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
            if (viewModel) {
                RestoreNormalLayerSequence(viewModel);
            }
        }
    }

    // Preserve-on-switch：与 SilentExitADS 同源，记录降级后的 (ADS_NONE, MIXED)，
    // 避免后续换枪回切时恢复过期的 MIXED1。武器变更路径在调用前已保存并跳过。
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocalPreserve = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocalPreserve && !pLocalPreserve->deadflag()) {
            C_TerrorWeapon* pWeaponPreserve = pLocalPreserve->GetActiveWeapon()->As<C_TerrorWeapon*>();
            if (pWeaponPreserve && pWeaponPreserve->entindex() == m_cachedWeaponEntIdx) {
                UpdatePreserveSlotForCurrentWeapon();
            }
        }
    }
}

void AdsSupport::SilentExitMixed(bool savePrev) {
    if (G::Vars.adsLog) spdlog::info("[ADS] SilentExitMixed");

    // Save current state as prev so necola_ads_back can return after silent exit
    if (savePrev) {
        m_prevAdsState = m_adsState;
        m_prevIsMixed = true;
        m_hasPrevState = true;
    }

    m_isMixed = false;
    m_isMixedTransitioning = false;

    // Restore layer sequence and clear bodygroup cache when exiting MIXED
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
            if (viewModel) {
                RestoreNormalLayerSequence(viewModel);
                // Reset bodygroups to default (Mode 2 MIXED_OFF animation won't fire during silent exit)
                F::BodygroupFix.ClearBodygroupCache(viewModel->GetBaseAnimating());
            }
        }
    }
}

// 统一的常态 idle 解析语义：HUNTING_RIFLE 无 ACT_VM_IDLE、只有
// ACT_VM_IDLE_SNIPER，其余武器相反。优先解析武器对应的 idle 活动，
// 未命中时回退另一条。FrameUpdate 的常态分支与 Mode B MIXED0 回退共用。
static int ResolveNormalIdleSeq(C_BaseAnimating* pAnim, C_TerrorWeapon* weapon) {
    if (!pAnim) return -1;
    const bool preferSniperIdle =
        weapon && weapon->GetWeaponID() == WEAPON_HUNTING_RIFLE;
    int idleSeq = AdsSupport::LookupSequenceForActivity(
        pAnim, preferSniperIdle ? ACT_VM_IDLE_SNIPER : ACT_VM_IDLE);
    if (idleSeq == -1) {
        idleSeq = AdsSupport::LookupSequenceForActivity(
            pAnim, preferSniperIdle ? ACT_VM_IDLE : ACT_VM_IDLE_SNIPER);
    }
    return idleSeq;
}

void AdsSupport::FrameUpdate() {
    // Mode C never reaches the sequence-maintenance half of this function.
    // Its interpolation remains wholly owned by ViewModelCameraController.
    if (IsModeCSession()) {
        C_BaseViewModel* viewModel = nullptr;
        C_TerrorWeapon* weapon = nullptr;
        C_BasePlayer* localPlayer = nullptr;
        if (I::EngineClient && I::ClientEntityList
            && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
            auto* localEntity = I::ClientEntityList->GetClientEntity(
                I::EngineClient->GetLocalPlayer());
            localPlayer = localEntity ? localEntity->As<C_BasePlayer*>() : nullptr;
        }
        if (!ValidateModeCSession(localPlayer, viewModel, weapon)) {
            ResetModeCImmediate();
            m_holdAdsEngaged = false;
            m_holdAdsWeaponEntIndex = -1;
            AdsScopeRT.UpdateMaterialBinding(false);
            return;
        }

        ViewModelScopeAddonPose livePose;
        if ((m_modeCPhase == AdsModeCPhase::Calibrating
                || m_modeCHasLockedTarget)
            && F::ViewModelAddonMgr.TryGetCurrentScopeAddonPose(
                viewModel, weapon, livePose)) {
            if (!ModeCPoseIdentityMatches(livePose)) {
                ResetModeCImmediate();
                m_holdAdsEngaged = false;
                m_holdAdsWeaponEntIndex = -1;
                AdsScopeRT.OnViewModelModelChanged(viewModel, false);
                return;
            }
        }

        bool transitioning = false;
        F::ViewModelCameraPose currentPose{};
        Vector currentOffset{};
        const bool sampled = m_modeCControllerUsesViewSpace
            ? F::ViewModelCameraMgr.SampleCurrentPose(currentPose, transitioning)
            : F::ViewModelCameraMgr.SampleCurrentOffset(currentOffset, transitioning);
        if (!sampled) {
            ResetModeCImmediate();
            AdsScopeRT.OnViewModelModelChanged(viewModel, false);
            return;
        }
        if (m_modeCPhase == AdsModeCPhase::Entering
            && m_modeCHasLockedTarget && !transitioning) {
            m_modeCPhase = AdsModeCPhase::Active;
            if (G::Vars.adsModeCLog)
                spdlog::info("[ADS C] enter complete phase=Active");
        } else if (m_modeCPhase == AdsModeCPhase::Exiting && !transitioning) {
            FinishModeCExit();
        }
        AdsScopeRT.OnViewModelModelChanged(viewModel, IsAdsActive());
        return;
    }

    // Clear expired transition flags
    if (m_isAdsTransitioning && I::GlobalVars->curtime >= m_adsTransitionEndTime) {
        m_isAdsTransitioning = false;
    }
    if (m_isMixedTransitioning && I::GlobalVars->curtime >= m_mixedTransitionEndTime) {
        m_isMixedTransitioning = false;
    }

    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
        if (m_holdAdsEngaged && m_adsState != ADS_NONE) SilentExitADS();
        m_holdAdsEngaged = false;
        m_holdAdsWeaponEntIndex = -1;
        AdsScopeRT.UpdateMaterialBinding(false);
        return;
    }

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) {
        if (m_holdAdsEngaged && m_adsState != ADS_NONE) SilentExitADS();
        m_holdAdsEngaged = false;
        m_holdAdsWeaponEntIndex = -1;
        AdsScopeRT.UpdateMaterialBinding(false);
        return;
    }

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();

    // Frame-stage work only tracks the expected local viewmodel and updates the
    // scope session. Consumer materials are confirmed from the actual
    // DrawModelExecute identity and are not enumerated here.
    AdsScopeRT.OnViewModelModelChanged(viewModel, IsAdsActive());

    // ModPoly can replace the viewmodel model without changing the weapon
    // entity.  Invalidate model-dependent ADS/MIXED state here; the next
    // ADS/MIXED input performs the normal activity lookup.
    OnViewModelModelChanged(viewModel);

    if (ProcessPendingPreservedAdsRestore(viewModel, weapon)) {
        // The first scope update above observed ADS_NONE. Refresh once after the
        // delayed restore so the same frame sees the restored Mode A session.
        AdsScopeRT.OnViewModelModelChanged(viewModel, IsAdsActive());
    }

    // ADS/MIXED状态退出检测：仅在非常态时执行
    if (m_adsState != ADS_NONE || m_isMixed) {
        bool doExit = false;
        // 武器变更检测
        if (!weapon || weapon->entindex() != m_cachedWeaponEntIdx) {
            if (G::Vars.adsLog) spdlog::info("[ADS] FrameUpdate: weapon mismatch (active={} cached={}), SilentExitADS",
                weapon ? weapon->entindex() : -1, m_cachedWeaponEntIdx);
            SavePreservedAdsForCachedWeapon();
            doExit = true;
        } else {
            // 双持小手枪检测（weapon非空时才检测）
            if (weapon->GetWeaponID() == WEAPON_PISTOL) {
                bool isDual = weapon->IsDualWielding();
                if (isDual != m_cachedIsDualPistol) {
                    if (G::Vars.adsLog) spdlog::info("[ADS] FrameUpdate: pistol dual state changed (was={} now={}), SilentExitADS",
                        m_cachedIsDualPistol, isDual);
                    doExit = true;
                }
            }

            // 武器独立ADS开关：若当前武器禁用ADS，且尚未触发其他退出
            if (!doExit && !IsWeaponAdsEnabled(GetNormalizedWeaponId(weapon))) {
                if (G::Vars.adsLog) spdlog::info("[ADS] FrameUpdate: weapon ADS disabled (id={}), SilentExitADS",
                    GetNormalizedWeaponId(weapon));
                doExit = true;
            }
        }

        if (doExit) {
            SilentExitADS();
            m_holdAdsEngaged = false;
            m_holdAdsWeaponEntIndex = -1;
        }
    }
    if (!viewModel) return;

    // 非ADS/MIXED状态（含刚退出ADS/MIXED后）：写入常态IDLE到viewmodel和weapon，
    // 刷新骨骼缓存以确保GetAttachment("attach_muzzle")返回正确的枪口位置
    // （用于弹道粒子起始点），并确保退出ADS/MIXED后m_nSequence立即恢复常态。
    if (m_adsState == ADS_NONE && !m_isMixed) {
        int idleSeq = ResolveNormalIdleSeq(viewModel->GetBaseAnimating(), weapon);
        if (idleSeq != -1) {
            viewModel->m_nSequence() = idleSeq;
        }
        return;
    }

    
    // ADS/MIXED状态：持续维护m_nSequence；引擎预测每帧重置viewmodel m_nSequence，
    // 在FRAME_RENDER_START（预测完成后、渲染前）直接写入ADS/MIXED对应的IDLE序列。
    int targetIdleSeq = -1;
    if (m_isMixed) {
        targetIdleSeq = GetMixedIdleSeq();
        if (targetIdleSeq == -1) {
            // MIXED状态下无MIXED IDLE，回退到非MIXED的ADS/常态IDLE（不退出MIXED状态）
            targetIdleSeq = GetAdsIdleSeq();
            if (targetIdleSeq == -1 && m_adsState == ADS_NONE) {
                // Mode B MIXED0：模型无 MIXED_ACT_VM_IDLE，常态级也无 ADS idle。
                // 必须显式写常态 idle：服务端序列未变化时引擎不会重新解析活动，
                // 不写则 viewmodel 停在上一条过渡序列的最后一帧（叠加 bodygroup
                // 2 的举枪网格后表现为"卡在机瞄姿态"）。语义与常态分支统一。
                targetIdleSeq = ResolveNormalIdleSeq(viewModel->GetBaseAnimating(), weapon);
            }
        }
    } else {
        targetIdleSeq = GetAdsIdleSeq();
    }

    if (targetIdleSeq != -1 && viewModel->m_nSequence() != targetIdleSeq) {
        viewModel->m_nSequence() = targetIdleSeq;
    }
}

int AdsSupport::GetAdsIdleSeq() const {
    if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera) return -1;
    switch (m_adsState) {
        case ADS_LEVEL1: return m_ads1.idle;
        case ADS_LEVEL2: return m_ads2.idle;
        case ADS_LEVEL3: return m_ads3.idle;
        case ADS_LEVEL4: return m_ads4.idle;
        default: return -1;
    }
}

int AdsSupport::GetMixedIdleSeq() const {
    switch (m_adsState) {
        case ADS_NONE:   return m_mixedNormal.idle;
        case ADS_LEVEL1: return m_mixedAds1.idle;
        case ADS_LEVEL2: return m_mixedAds2.idle;
        case ADS_LEVEL3: return m_mixedAds3.idle;
        case ADS_LEVEL4: return m_mixedAds4.idle;
        default: return -1;
    }
}

bool AdsSupport::HasMixedForCurrentState() const {
    switch (m_adsState) {
        case ADS_NONE:   return m_hasMixedNormal;
        case ADS_LEVEL1: return m_hasMixedAds1;
        case ADS_LEVEL2: return m_hasMixedAds2;
        case ADS_LEVEL3: return m_hasMixedAds3;
        case ADS_LEVEL4: return m_hasMixedAds4;
        default: return false;
    }
}

bool AdsSupport::IsNativeScopeWeapon(int weaponId) const {
    return weaponId == WEAPON_HUNTING_RIFLE ||
           weaponId == WEAPON_MILITARY_SNIPER ||
           weaponId == WEAPON_SSG552 ||
           weaponId == WEAPON_AWP ||
           weaponId == WEAPON_SCOUT;
}

int AdsSupport::GetScopeMode(int weaponId) const {
    switch (weaponId) {
        case WEAPON_MILITARY_SNIPER: return G::Vars.adsScopeMilitarySniper;
        case WEAPON_HUNTING_RIFLE:   return G::Vars.adsScopeHuntingRifle;
        case WEAPON_SSG552:          return G::Vars.adsScopeSSG552;
        case WEAPON_AWP:             return G::Vars.adsScopeAWP;
        case WEAPON_SCOUT:           return G::Vars.adsScopeScout;
        default: return -1; // not a scope weapon
    }
}

bool AdsSupport::ShouldBlockNativeZoom(int weaponId) const {
    if (!IsNativeScopeWeapon(weaponId)) return false;
    return GetScopeMode(weaponId) == SCOPE_ADS_ONLY;
}

void AdsSupport::OnViewModelModelChanged(C_BaseViewModel* viewModel) {
    if (IsModeCSession()) {
        if (!viewModel
            || viewModel != m_modeCPoseIdentity.viewModelEntity
            || viewModel->entindex() != m_modeCPoseIdentity.viewModelEntityIndex
            || viewModel->GetModel() != m_modeCPoseIdentity.viewModelModel) {
            ResetModeCImmediate();
        }
        return;
    }
    if (!viewModel) return;

    int modelIndex = viewModel->m_nModelIndex();
    if (modelIndex <= 0) {
        m_cachedViewModelModelIndex = -1;
        return;
    }
    if (modelIndex == m_cachedViewModelModelIndex) return;

    m_cachedViewModelModelIndex = modelIndex;
    F::SModify.InvalidateModelCaches();

    // Do not scan the new model during a frame-stage/model-sync callback.  The
    // active ADS/MIXED toggle path already performs the normal activity lookup;
    // only mark the old model-dependent cache as stale here.
    m_adsAnimationCacheInvalidated = true;
    m_isModeBAsset = false;
    m_hasAds1 = false;
    m_hasAds2 = false;
    m_hasAds3 = false;
    m_hasAds4 = false;
    m_hasMixedNormal = false;
    m_hasMixedAds1 = false;
    m_hasMixedAds2 = false;
    m_hasMixedAds3 = false;
    m_hasMixedAds4 = false;
    m_ads1 = {};
    m_ads2 = {};
    m_ads3 = {};
    m_ads4 = {};
    m_mixedNormal = {};
    m_mixedAds1 = {};
    m_mixedAds2 = {};
    m_mixedAds3 = {};
    m_mixedAds4 = {};
    m_ads1ToAds2 = -1;
    m_ads2ToAds3 = -1;
    m_ads3ToAds4 = -1;
}

void AdsSupport::CacheAdsAnimations(C_BaseViewModel* viewModel) {
    if (!viewModel) {
        m_hasAds1 = false;
        m_hasAds2 = false;
        m_hasAds3 = false;
        m_hasAds4 = false;
        return;
    }
    C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
    if (!pAnim) {
        m_hasAds1 = false;
        m_hasAds2 = false;
        m_hasAds3 = false;
        m_hasAds4 = false;
        return;
    }
    m_cachedViewModelModelIndex = viewModel->m_nModelIndex();
    m_adsAnimationCacheInvalidated = false;

    if (G::Vars.adsLog) {
        int activeWeaponId = -1;
        int activeWeaponEntIndex = -1;
        const char* activeWeaponClass = "<none>";
        if (I::EngineClient && I::ClientEntityList
            && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
            IClientEntity* localEntity = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
            C_TerrorPlayer* pLocal = localEntity ? localEntity->As<C_TerrorPlayer*>() : nullptr;
            C_TerrorWeapon* weapon = pLocal ? pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>() : nullptr;
            if (weapon) {
                activeWeaponId = weapon->GetWeaponID();
                activeWeaponEntIndex = weapon->entindex();
                ClientClass* weaponClientClass = weapon->GetClientClass();
                if (weaponClientClass && weaponClientClass->m_pNetworkName) {
                    activeWeaponClass = weaponClientClass->m_pNetworkName;
                }
            }
        }

        int modelIndex = pAnim->m_nModelIndex();
        const char* modelName = "<none>";
        const model_t* model = pAnim->GetModel();
        if (model && I::ModelInfo) {
            modelName = I::ModelInfo->GetModelName(model);
        }
        spdlog::info(
            "[ADS] CacheAdsAnimations begin: activeWeaponID={} activeWeaponEnt={} "
            "activeWeaponClass={} cachedWeaponID={} cachedWeaponEnt={} "
            "modelIndex={} model={}",
            activeWeaponId, activeWeaponEntIndex, activeWeaponClass,
            m_cachedWeaponId, m_cachedWeaponEntIdx, modelIndex,
            modelName ? modelName : "<unnamed>");
    }

    // Use LookupSequenceForActivity for all lookups: it uses SelectWeightedSequenceOffset
    // for engine-native activities (< 2001) and activity name string matching for Necola
    // custom activities (>= 2001) which can't be found via the engine's cached mapping.
    auto seqLookup = [pAnim](int act) { return LookupSequenceForActivity(pAnim, act); };

    // ADS1
    m_ads1.idle = seqLookup(ACT_PRIMARY_VM_IDLE);
    m_hasAds1 = (m_ads1.idle != -1);
    if (m_hasAds1) {
        m_ads1.enterFromNormal = seqLookup(ACT_PRIMARY_VM_IDLE_TO_LOWERED);
        m_ads1.exitToNormal = seqLookup(ACT_PRIMARY_VM_LOWERED_TO_IDLE);
        m_ads1.idleToPrev = seqLookup(ACT_PRIMARY_VM_IDLE_TO_PREV);
        m_ads1.idleToMixedPrev = seqLookup(ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV);
        m_ads1.idleToMixedIdle = seqLookup(ACT_PRIMARY_VM_IDLE_TO_MIXED_IDLE);
    }
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheAdsAnimations ADS1: has={}", m_hasAds1);
        spdlog::info("[ADS]   ADS1 idle={} enter={} exit={}",
            m_ads1.idle, m_ads1.enterFromNormal, m_ads1.exitToNormal);
        spdlog::info("[ADS]   ADS1 primaryattack={} secondaryattack={} reload={} melee={} inspect={}",
            seqLookup(ACT_PRIMARY_VM_PRIMARYATTACK),
            seqLookup(ACT_PRIMARY_VM_SECONDARYATTACK),
            seqLookup(ACT_PRIMARY_VM_RELOAD),
            seqLookup(ACT_PRIMARY_VM_MELEE),
            seqLookup(ACT_PRIMARY_VM_INSPECT));
        spdlog::info("[ADS]   ADS1 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={}",
            seqLookup(ACT_PRIMARY_VM_DRYFIRE),
            seqLookup(ACT_PRIMARY_VM_DRYFIRE_LEFT),
            seqLookup(ACT_PRIMARY_VM_RELOAD_EMPTY),
            seqLookup(ACT_PRIMARY_VM_RELOAD_LOOP),
            seqLookup(ACT_PRIMARY_VM_RELOAD_END));
    }

    // ADS2
    m_ads2.idle = seqLookup(ACT_SECONDARY_VM_IDLE);
    m_hasAds2 = (m_ads2.idle != -1);
    if (m_hasAds2) {
        m_ads2.enterFromNormal = seqLookup(ACT_SECONDARY_VM_IDLE_TO_LOWERED);
        m_ads2.exitToNormal = seqLookup(ACT_SECONDARY_VM_LOWERED_TO_IDLE);
        m_ads2.idleToPrev = seqLookup(ACT_SECONDARY_VM_IDLE_TO_PREV);
        m_ads2.idleToMixedPrev = seqLookup(ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV);
        m_ads2.idleToMixedIdle = seqLookup(ACT_SECONDARY_VM_IDLE_TO_MIXED_IDLE);
    }
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheAdsAnimations ADS2: has={}", m_hasAds2);
        spdlog::info("[ADS]   ADS2 idle={} enter={} exit={}",
            m_ads2.idle, m_ads2.enterFromNormal, m_ads2.exitToNormal);
        spdlog::info("[ADS]   ADS2 primaryattack={} secondaryattack={} reload={} melee={} inspect={}",
            seqLookup(ACT_SECONDARY_VM_PRIMARYATTACK),
            seqLookup(ACT_SECONDARY_VM_SECONDARYATTACK),
            seqLookup(ACT_SECONDARY_VM_RELOAD),
            seqLookup(ACT_SECONDARY_VM_MELEE),
            seqLookup(ACT_SECONDARY_VM_INSPECT));
        spdlog::info("[ADS]   ADS2 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={}",
            seqLookup(ACT_SECONDARY_VM_DRYFIRE),
            seqLookup(ACT_SECONDARY_VM_DRYFIRE_LEFT),
            seqLookup(ACT_SECONDARY_VM_RELOAD_EMPTY),
            seqLookup(ACT_SECONDARY_VM_RELOAD_LOOP),
            seqLookup(ACT_SECONDARY_VM_RELOAD_END));
    }

    // ADS3
    m_ads3.idle = seqLookup(ACT_TERTIARY_VM_IDLE);
    m_hasAds3 = (m_ads3.idle != -1);
    if (m_hasAds3) {
        m_ads3.enterFromNormal = seqLookup(ACT_TERTIARY_VM_IDLE_TO_LOWERED);
        m_ads3.exitToNormal = seqLookup(ACT_TERTIARY_VM_LOWERED_TO_IDLE);
        m_ads3.idleToPrev = seqLookup(ACT_TERTIARY_VM_IDLE_TO_PREV);
        m_ads3.idleToMixedPrev = seqLookup(ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV);
        m_ads3.idleToMixedIdle = seqLookup(ACT_TERTIARY_VM_IDLE_TO_MIXED_IDLE);
    }
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheAdsAnimations ADS3: has={}", m_hasAds3);
        spdlog::info("[ADS]   ADS3 idle={} enter={} exit={}",
            m_ads3.idle, m_ads3.enterFromNormal, m_ads3.exitToNormal);
        spdlog::info("[ADS]   ADS3 primaryattack={} secondaryattack={} reload={} melee={} inspect={}",
            seqLookup(ACT_TERTIARY_VM_PRIMARYATTACK),
            seqLookup(ACT_TERTIARY_VM_SECONDARYATTACK),
            seqLookup(ACT_TERTIARY_VM_RELOAD),
            seqLookup(ACT_TERTIARY_VM_MELEE),
            seqLookup(ACT_TERTIARY_VM_INSPECT));
        spdlog::info("[ADS]   ADS3 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={}",
            seqLookup(ACT_TERTIARY_VM_DRYFIRE),
            seqLookup(ACT_TERTIARY_VM_DRYFIRE_LEFT),
            seqLookup(ACT_TERTIARY_VM_RELOAD_EMPTY),
            seqLookup(ACT_TERTIARY_VM_RELOAD_LOOP),
            seqLookup(ACT_TERTIARY_VM_RELOAD_END));
    }

    // ADS4
    m_ads4.idle = seqLookup(ACT_FOURTH_VM_IDLE);
    m_hasAds4 = (m_ads4.idle != -1);
    if (m_hasAds4) {
        m_ads4.enterFromNormal = seqLookup(ACT_FOURTH_VM_IDLE_TO_LOWERED);
        m_ads4.exitToNormal = seqLookup(ACT_FOURTH_VM_LOWERED_TO_IDLE);
        m_ads4.idleToPrev = seqLookup(ACT_FOURTH_VM_IDLE_TO_PREV);
        m_ads4.idleToMixedPrev = seqLookup(ACT_FOURTH_VM_IDLE_TO_MIXED_PREV);
        m_ads4.idleToMixedIdle = seqLookup(ACT_FOURTH_VM_IDLE_TO_MIXED_IDLE);
    }
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheAdsAnimations ADS4: has={}", m_hasAds4);
        spdlog::info("[ADS]   ADS4 idle={} enter={} exit={}",
            m_ads4.idle, m_ads4.enterFromNormal, m_ads4.exitToNormal);
        spdlog::info("[ADS]   ADS4 primaryattack={} secondaryattack={} reload={} melee={} inspect={}",
            seqLookup(ACT_FOURTH_VM_PRIMARYATTACK),
            seqLookup(ACT_FOURTH_VM_SECONDARYATTACK),
            seqLookup(ACT_FOURTH_VM_RELOAD),
            seqLookup(ACT_FOURTH_VM_MELEE),
            seqLookup(ACT_FOURTH_VM_INSPECT));
        spdlog::info("[ADS]   ADS4 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={}",
            seqLookup(ACT_FOURTH_VM_DRYFIRE),
            seqLookup(ACT_FOURTH_VM_DRYFIRE_LEFT),
            seqLookup(ACT_FOURTH_VM_RELOAD_EMPTY),
            seqLookup(ACT_FOURTH_VM_RELOAD_LOOP),
            seqLookup(ACT_FOURTH_VM_RELOAD_END));
    }

    // 级别间过渡
    m_ads1ToAds2 = seqLookup(ACT_PRIMARY_VM_IDLE_TO_NEXT);
    m_ads2ToAds3 = seqLookup(ACT_SECONDARY_VM_IDLE_TO_NEXT);
    m_ads3ToAds4 = seqLookup(ACT_TERTIARY_VM_IDLE_TO_NEXT);
    if (G::Vars.adsLog) spdlog::info("[ADS] CacheAdsAnimations transitions: ads1ToAds2={} ads2ToAds3={} ads3ToAds4={}", m_ads1ToAds2, m_ads2ToAds3, m_ads3ToAds4);
}

void AdsSupport::CacheMixedAnimations(C_BaseViewModel* viewModel) {
    if (!viewModel) {
        m_isModeBAsset = false;
        m_hasMixedNormal = false;
        m_hasMixedAds1 = false;
        m_hasMixedAds2 = false;
        m_hasMixedAds3 = false;
        m_hasMixedAds4 = false;
        return;
    }
    C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
    if (!pAnim) {
        m_isModeBAsset = false;
        m_hasMixedNormal = false;
        m_hasMixedAds1 = false;
        m_hasMixedAds2 = false;
        m_hasMixedAds3 = false;
        m_hasMixedAds4 = false;
        return;
    }

    auto seqLookup = [pAnim](int act) { return LookupSequenceForActivity(pAnim, act); };

    // Normal MIXED — detect via MIXED_ON transition, not IDLE
    m_mixedNormal.mixedOn = seqLookup(ACT_VM_MIXED_ON);
    m_hasMixedNormal = (m_mixedNormal.mixedOn != -1);
    m_mixedNormal.idle = seqLookup(MIXED_ACT_VM_IDLE);
    m_mixedNormal.mixedOff = seqLookup(ACT_VM_MIXED_OFF);
    m_mixedNormal.idleToNext = seqLookup(MIXED_ACT_VM_IDLE_TO_NEXT);
    m_mixedNormal.loweredToNext = seqLookup(MIXED_ACT_VM_LOWERED_TO_NEXT);
    m_mixedNormal.loweredToIdle = seqLookup(MIXED_ACT_VM_LOWERED_TO_IDLE);
    m_mixedNormal.loweredToMixedIdle = seqLookup(MIXED_ACT_VM_LOWERED_TO_MIXED_IDLE);
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheMixedAnimations MIXED_NORMAL: has={}", m_hasMixedNormal);
        spdlog::info("[ADS]   MIXED_NORMAL idle={} mixedOn={} mixedOff={} idleToNext={} loweredToNext={} loweredToIdle={} loweredToMixedIdle={}",
            m_mixedNormal.idle, m_mixedNormal.mixedOn, m_mixedNormal.mixedOff,
            m_mixedNormal.idleToNext, m_mixedNormal.loweredToNext,
            m_mixedNormal.loweredToIdle, m_mixedNormal.loweredToMixedIdle);
        spdlog::info("[ADS]   MIXED_NORMAL primaryattack={} secondaryattack={} reload={} melee={}",
            seqLookup(MIXED_ACT_VM_PRIMARYATTACK),
            seqLookup(MIXED_ACT_VM_SECONDARYATTACK),
            seqLookup(MIXED_ACT_VM_RELOAD),
            seqLookup(MIXED_ACT_VM_MELEE));
        spdlog::info("[ADS]   MIXED_NORMAL dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={} inspect={}",
            seqLookup(MIXED_ACT_VM_DRYFIRE),
            seqLookup(MIXED_ACT_VM_DRYFIRE_LEFT),
            seqLookup(MIXED_ACT_VM_RELOAD_EMPTY),
            seqLookup(MIXED_ACT_VM_RELOAD_LOOP),
            seqLookup(MIXED_ACT_VM_RELOAD_END),
            seqLookup(MIXED_ACT_VM_INSPECT));
    }

    // ADS1 MIXED — detect via MIXED_ON transition, not IDLE
    m_mixedAds1.mixedOn = seqLookup(ACT_PRIMARY_VM_MIXED_ON);
    m_hasMixedAds1 = (m_mixedAds1.mixedOn != -1);
    m_mixedAds1.idle = seqLookup(MIXED_ACT_PRIMARY_VM_IDLE);
    m_mixedAds1.mixedOff = seqLookup(ACT_PRIMARY_VM_MIXED_OFF);
    m_mixedAds1.idleToNext = seqLookup(MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT);
    m_mixedAds1.loweredToNext = seqLookup(MIXED_ACT_PRIMARY_VM_LOWERED_TO_NEXT);
    m_mixedAds1.loweredToIdle = seqLookup(MIXED_ACT_PRIMARY_VM_LOWERED_TO_IDLE);
    m_mixedAds1.loweredToMixedIdle = seqLookup(MIXED_ACT_PRIMARY_VM_LOWERED_TO_MIXED_IDLE);
    m_mixedAds1.idleToMixedPrev = seqLookup(MIXED_ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV);
    m_mixedAds1.idleToPrev = seqLookup(MIXED_ACT_PRIMARY_VM_IDLE_TO_PREV);
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheMixedAnimations MIXED_ADS1: has={}", m_hasMixedAds1);
        spdlog::info("[ADS]   MIXED_ADS1 idle={} mixedOn={} mixedOff={} idleToNext={} loweredToNext={} loweredToIdle={} loweredToMixedIdle={}",
            m_mixedAds1.idle, m_mixedAds1.mixedOn, m_mixedAds1.mixedOff,
            m_mixedAds1.idleToNext, m_mixedAds1.loweredToNext,
            m_mixedAds1.loweredToIdle, m_mixedAds1.loweredToMixedIdle);
        spdlog::info("[ADS]   MIXED_ADS1 primaryattack={} secondaryattack={} reload={} melee={}",
            seqLookup(MIXED_ACT_PRIMARY_VM_PRIMARYATTACK),
            seqLookup(MIXED_ACT_PRIMARY_VM_SECONDARYATTACK),
            seqLookup(MIXED_ACT_PRIMARY_VM_RELOAD),
            seqLookup(MIXED_ACT_PRIMARY_VM_MELEE));
        spdlog::info("[ADS]   MIXED_ADS1 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={} inspect={}",
            seqLookup(MIXED_ACT_PRIMARY_VM_DRYFIRE),
            seqLookup(MIXED_ACT_PRIMARY_VM_DRYFIRE_LEFT),
            seqLookup(MIXED_ACT_PRIMARY_VM_RELOAD_EMPTY),
            seqLookup(MIXED_ACT_PRIMARY_VM_RELOAD_LOOP),
            seqLookup(MIXED_ACT_PRIMARY_VM_RELOAD_END),
            seqLookup(MIXED_ACT_PRIMARY_VM_INSPECT));
    }

    // ADS2 MIXED — detect via MIXED_ON transition, not IDLE
    m_mixedAds2.mixedOn = seqLookup(ACT_SECONDARY_VM_MIXED_ON);
    m_hasMixedAds2 = (m_mixedAds2.mixedOn != -1);
    m_mixedAds2.idle = seqLookup(MIXED_ACT_SECONDARY_VM_IDLE);
    m_mixedAds2.mixedOff = seqLookup(ACT_SECONDARY_VM_MIXED_OFF);
    m_mixedAds2.idleToNext = seqLookup(MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT);
    m_mixedAds2.loweredToNext = seqLookup(MIXED_ACT_SECONDARY_VM_LOWERED_TO_NEXT);
    m_mixedAds2.loweredToIdle = seqLookup(MIXED_ACT_SECONDARY_VM_LOWERED_TO_IDLE);
    m_mixedAds2.loweredToMixedIdle = seqLookup(MIXED_ACT_SECONDARY_VM_LOWERED_TO_MIXED_IDLE);
    m_mixedAds2.idleToMixedPrev = seqLookup(MIXED_ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV);
    m_mixedAds2.idleToPrev = seqLookup(MIXED_ACT_SECONDARY_VM_IDLE_TO_PREV);
    m_mixedAds2.enterFromMixedNormal = seqLookup(MIXED_ACT_SECONDARY_VM_IDLE_TO_LOWERED);
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheMixedAnimations MIXED_ADS2: has={}", m_hasMixedAds2);
        spdlog::info("[ADS]   MIXED_ADS2 idle={} mixedOn={} mixedOff={} idleToNext={} loweredToNext={} loweredToIdle={} loweredToMixedIdle={} enterFromMixedNormal={}",
            m_mixedAds2.idle, m_mixedAds2.mixedOn, m_mixedAds2.mixedOff,
            m_mixedAds2.idleToNext, m_mixedAds2.loweredToNext,
            m_mixedAds2.loweredToIdle, m_mixedAds2.loweredToMixedIdle, m_mixedAds2.enterFromMixedNormal);
        spdlog::info("[ADS]   MIXED_ADS2 primaryattack={} secondaryattack={} reload={} melee={}",
            seqLookup(MIXED_ACT_SECONDARY_VM_PRIMARYATTACK),
            seqLookup(MIXED_ACT_SECONDARY_VM_SECONDARYATTACK),
            seqLookup(MIXED_ACT_SECONDARY_VM_RELOAD),
            seqLookup(MIXED_ACT_SECONDARY_VM_MELEE));
        spdlog::info("[ADS]   MIXED_ADS2 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={} inspect={}",
            seqLookup(MIXED_ACT_SECONDARY_VM_DRYFIRE),
            seqLookup(MIXED_ACT_SECONDARY_VM_DRYFIRE_LEFT),
            seqLookup(MIXED_ACT_SECONDARY_VM_RELOAD_EMPTY),
            seqLookup(MIXED_ACT_SECONDARY_VM_RELOAD_LOOP),
            seqLookup(MIXED_ACT_SECONDARY_VM_RELOAD_END),
            seqLookup(MIXED_ACT_SECONDARY_VM_INSPECT));
    }

    // ADS3 MIXED — detect via MIXED_ON transition, not IDLE
    m_mixedAds3.mixedOn = seqLookup(ACT_TERTIARY_VM_MIXED_ON);
    m_hasMixedAds3 = (m_mixedAds3.mixedOn != -1);
    m_mixedAds3.idle = seqLookup(MIXED_ACT_TERTIARY_VM_IDLE);
    m_mixedAds3.mixedOff = seqLookup(ACT_TERTIARY_VM_MIXED_OFF);
    m_mixedAds3.idleToNext = seqLookup(MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT);
    m_mixedAds3.loweredToNext = seqLookup(MIXED_ACT_TERTIARY_VM_LOWERED_TO_NEXT);
    m_mixedAds3.loweredToIdle = seqLookup(MIXED_ACT_TERTIARY_VM_LOWERED_TO_IDLE);
    m_mixedAds3.loweredToMixedIdle = seqLookup(MIXED_ACT_TERTIARY_VM_LOWERED_TO_MIXED_IDLE);
    m_mixedAds3.idleToMixedPrev = seqLookup(MIXED_ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV);
    m_mixedAds3.idleToPrev = seqLookup(MIXED_ACT_TERTIARY_VM_IDLE_TO_PREV);
    m_mixedAds3.enterFromMixedNormal = seqLookup(MIXED_ACT_TERTIARY_VM_IDLE_TO_LOWERED);
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheMixedAnimations MIXED_ADS3: has={}", m_hasMixedAds3);
        spdlog::info("[ADS]   MIXED_ADS3 idle={} mixedOn={} mixedOff={} idleToNext={} loweredToNext={} loweredToIdle={} loweredToMixedIdle={} enterFromMixedNormal={}",
            m_mixedAds3.idle, m_mixedAds3.mixedOn, m_mixedAds3.mixedOff,
            m_mixedAds3.idleToNext, m_mixedAds3.loweredToNext,
            m_mixedAds3.loweredToIdle, m_mixedAds3.loweredToMixedIdle, m_mixedAds3.enterFromMixedNormal);
        spdlog::info("[ADS]   MIXED_ADS3 primaryattack={} secondaryattack={} reload={} melee={}",
            seqLookup(MIXED_ACT_TERTIARY_VM_PRIMARYATTACK),
            seqLookup(MIXED_ACT_TERTIARY_VM_SECONDARYATTACK),
            seqLookup(MIXED_ACT_TERTIARY_VM_RELOAD),
            seqLookup(MIXED_ACT_TERTIARY_VM_MELEE));
        spdlog::info("[ADS]   MIXED_ADS3 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={} inspect={}",
            seqLookup(MIXED_ACT_TERTIARY_VM_DRYFIRE),
            seqLookup(MIXED_ACT_TERTIARY_VM_DRYFIRE_LEFT),
            seqLookup(MIXED_ACT_TERTIARY_VM_RELOAD_EMPTY),
            seqLookup(MIXED_ACT_TERTIARY_VM_RELOAD_LOOP),
            seqLookup(MIXED_ACT_TERTIARY_VM_RELOAD_END),
            seqLookup(MIXED_ACT_TERTIARY_VM_INSPECT));
    }

    // ADS4 MIXED — detect via MIXED_ON transition, not IDLE
    m_mixedAds4.mixedOn = seqLookup(ACT_FOURTH_VM_MIXED_ON);
    m_hasMixedAds4 = (m_mixedAds4.mixedOn != -1);
    m_mixedAds4.idle = seqLookup(MIXED_ACT_FOURTH_VM_IDLE);
    m_mixedAds4.mixedOff = seqLookup(ACT_FOURTH_VM_MIXED_OFF);
    m_mixedAds4.idleToNext = seqLookup(MIXED_ACT_FOURTH_VM_IDLE_TO_NEXT);
    m_mixedAds4.loweredToNext = seqLookup(MIXED_ACT_FOURTH_VM_LOWERED_TO_NEXT);
    m_mixedAds4.loweredToIdle = seqLookup(MIXED_ACT_FOURTH_VM_LOWERED_TO_IDLE);
    m_mixedAds4.loweredToMixedIdle = seqLookup(MIXED_ACT_FOURTH_VM_LOWERED_TO_MIXED_IDLE);
    m_mixedAds4.idleToMixedPrev = seqLookup(MIXED_ACT_FOURTH_VM_IDLE_TO_MIXED_PREV);
    m_mixedAds4.idleToPrev = seqLookup(MIXED_ACT_FOURTH_VM_IDLE_TO_PREV);
    m_mixedAds4.enterFromMixedNormal = seqLookup(MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED);
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] CacheMixedAnimations MIXED_ADS4: has={}", m_hasMixedAds4);
        spdlog::info("[ADS]   MIXED_ADS4 idle={} mixedOn={} mixedOff={} idleToNext={} loweredToNext={} loweredToIdle={} loweredToMixedIdle={} enterFromMixedNormal={}",
            m_mixedAds4.idle, m_mixedAds4.mixedOn, m_mixedAds4.mixedOff,
            m_mixedAds4.idleToNext, m_mixedAds4.loweredToNext,
            m_mixedAds4.loweredToIdle, m_mixedAds4.loweredToMixedIdle, m_mixedAds4.enterFromMixedNormal);
        spdlog::info("[ADS]   MIXED_ADS4 primaryattack={} secondaryattack={} reload={} melee={}",
            seqLookup(MIXED_ACT_FOURTH_VM_PRIMARYATTACK),
            seqLookup(MIXED_ACT_FOURTH_VM_SECONDARYATTACK),
            seqLookup(MIXED_ACT_FOURTH_VM_RELOAD),
            seqLookup(MIXED_ACT_FOURTH_VM_MELEE));
        spdlog::info("[ADS]   MIXED_ADS4 dryfire={} dryfire_left={} reload_empty={} reload_loop={} reload_end={} inspect={}",
            seqLookup(MIXED_ACT_FOURTH_VM_DRYFIRE),
            seqLookup(MIXED_ACT_FOURTH_VM_DRYFIRE_LEFT),
            seqLookup(MIXED_ACT_FOURTH_VM_RELOAD_EMPTY),
            seqLookup(MIXED_ACT_FOURTH_VM_RELOAD_LOOP),
            seqLookup(MIXED_ACT_FOURTH_VM_RELOAD_END),
            seqLookup(MIXED_ACT_FOURTH_VM_INSPECT));
    }

    // Mode classification: an asset that provides MIXED enter/exit transitions but
    // no MIXED-state idle/fire/reload activities is a Mode B (bodygroup) asset —
    // its MIXED visuals are carried by QC bodygroup events instead of dedicated acts.
    const bool hasAnyMixedTransition = m_hasMixedNormal || m_hasMixedAds1
        || m_hasMixedAds2 || m_hasMixedAds3 || m_hasMixedAds4;
    const bool hasAnyMixedStateAct =
        m_mixedNormal.idle != -1 || m_mixedAds1.idle != -1
        || m_mixedAds2.idle != -1 || m_mixedAds3.idle != -1 || m_mixedAds4.idle != -1
        || seqLookup(MIXED_ACT_VM_PRIMARYATTACK) != -1
        || seqLookup(MIXED_ACT_PRIMARY_VM_PRIMARYATTACK) != -1
        || seqLookup(MIXED_ACT_VM_RELOAD) != -1
        || seqLookup(MIXED_ACT_PRIMARY_VM_RELOAD) != -1;
    m_isModeBAsset = hasAnyMixedTransition && !hasAnyMixedStateAct;
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] Mode classification: {} (mixedTransitions={} mixedStateActs={})",
            m_isModeBAsset ? "ModeBBodygroup" : "ModeASequence",
            hasAnyMixedTransition, hasAnyMixedStateAct);
    }
}

// Helper macro to avoid repetition in GetAdsRemappedActivity
#define REMAP_COMMON_ACTIVITIES(PREFIX) \
    case ACT_VM_IDLE:                   result = PREFIX##_VM_IDLE; break; \
    case ACT_VM_IDLE_LOWERED:            result = PREFIX##_VM_IDLE_LOWERED; break; \
    case ACT_VM_PRIMARYATTACK_LAYER:    result = PREFIX##_VM_PRIMARYATTACK; break; \
    case ACT_VM_MELEE_LAYER:            result = PREFIX##_VM_MELEE; break; \
    case ACT_VM_RELOAD_LAYER:           result = PREFIX##_VM_RELOAD; break; \
    case ACT_VM_SHOOT_SNIPER_LAYER:     result = PREFIX##_VM_PRIMARYATTACK; break; \
    case ACT_VM_RELOAD_SNIPER_LAYER:    result = PREFIX##_VM_RELOAD; break; \
    case ACT_VM_MELEE_SNIPER_LAYER:     result = PREFIX##_VM_MELEE; break; \
    case ACT_VM_SECONDARYATTACK_LAYER:  result = PREFIX##_VM_SECONDARYATTACK; break; \
    case ACT_VM_DRYFIRE_LEFT:           result = PREFIX##_VM_DRYFIRE_LEFT; break; \
    case ACT_VM_DRYFIRE:                result = PREFIX##_VM_DRYFIRE; break; \
    case ACT_VM_RELOAD_EMPTY_LAYER:     result = PREFIX##_VM_RELOAD_EMPTY; break; \
    case ACT_VM_RELOAD_LOOP_LAYER:      result = PREFIX##_VM_RELOAD_LOOP; break; \
    case ACT_VM_RELOAD_END_LAYER:       result = PREFIX##_VM_RELOAD_END; break; \
    case ACT_VM_DRAW:                   result = PREFIX##_VM_DRAW; break; \
    case ACT_VM_HITCENTER:              result = PREFIX##_VM_HITCENTER; break; \
    case ACT_VM_HITLEFT:                result = PREFIX##_VM_HITLEFT; break; \
    case ACT_VM_HITRIGHT:               result = PREFIX##_VM_HITRIGHT; break; \
    case ACT_VM_SWINGHARD_LAYER:        result = PREFIX##_VM_SWINGHARD_LAYER; break; \
    case ACT_VM_SHOOT_LAYER:            result = PREFIX##_VM_SHOOT_LAYER; break; \
    case ACT_VM_DEPLOY_LAYER:          result = PREFIX##_VM_DRAW; break; \
    case ACT_VM_DEPLOY_SNIPER_LAYER:   result = PREFIX##_VM_DRAW; break;

int AdsSupport::GetAdsRemappedActivity(int normalActivity) const {
    if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera) return -1;
    int result = -1;

    if (m_isMixed) {
        // MIXED state: use MIXED activities
        if (m_adsState == ADS_NONE) {
            switch (normalActivity) {
                REMAP_COMMON_ACTIVITIES(MIXED_ACT)
                default: break;
            }
        } else if (m_adsState == ADS_LEVEL1) {
            switch (normalActivity) {
                REMAP_COMMON_ACTIVITIES(MIXED_ACT_PRIMARY)
                default: break;
            }
        } else if (m_adsState == ADS_LEVEL2) {
            switch (normalActivity) {
                REMAP_COMMON_ACTIVITIES(MIXED_ACT_SECONDARY)
                default: break;
            }
        } else if (m_adsState == ADS_LEVEL3) {
            switch (normalActivity) {
                REMAP_COMMON_ACTIVITIES(MIXED_ACT_TERTIARY)
                default: break;
            }
        } else if (m_adsState == ADS_LEVEL4) {
            switch (normalActivity) {
                REMAP_COMMON_ACTIVITIES(MIXED_ACT_FOURTH)
                default: break;
            }
        }

        // If MIXED remap failed, fall back to non-MIXED ADS remap
        if (result == -1 && m_adsState != ADS_NONE) {
            // Fall through to non-MIXED ADS remapping below
        } else {
            if (G::Vars.adsLog && result != -1) spdlog::info("[ADS] GetAdsRemappedActivity(MIXED): {} -> {} level={}", normalActivity, result, (int)m_adsState);
            return result;
        }
        result = -1;
    }

    // Non-MIXED ADS remapping
    if (m_adsState == ADS_LEVEL1) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES(ACT_PRIMARY)
            default: break;
        }
    } else if (m_adsState == ADS_LEVEL2) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES(ACT_SECONDARY)
            default: break;
        }
    } else if (m_adsState == ADS_LEVEL3) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES(ACT_TERTIARY)
            default: break;
        }
    } else if (m_adsState == ADS_LEVEL4) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES(ACT_FOURTH)
            default: break;
        }
    }

    if (G::Vars.adsLog && result != -1) spdlog::info("[ADS] GetAdsRemappedActivity: {} -> {} level={}", normalActivity, result, (int)m_adsState);

    // Fallback: if MIXED + ADS and non-MIXED ADS remap also failed, try normal MIXED remap
    // Priority chain for MIXED+ADS: MIXED ADS → non-MIXED ADS → normal MIXED → (normal activity)
    if (result == -1 && m_isMixed && m_adsState != ADS_NONE) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES(MIXED_ACT)
            default: break;
        }
        if (G::Vars.adsLog && result != -1) spdlog::info("[ADS] GetAdsRemappedActivity(MIXED fallback to normal MIXED): {} -> {} level={}", normalActivity, result, (int)m_adsState);
    }

    return result;
}

// Non-MIXED ADS remap: same as GetAdsRemappedActivity but ignoring MIXED state.
// Used by AdsResolveRemappedSequence as a fallback when MIXED remap has no sequence
// (Mode 2 MIXED: only MIXED_ON/OFF exist, no other MIXED activities).
#define REMAP_COMMON_ACTIVITIES_NONMIXED(PREFIX) \
    case ACT_VM_IDLE:                   result = PREFIX##_VM_IDLE; break; \
    case ACT_VM_IDLE_LOWERED:            result = PREFIX##_VM_IDLE_LOWERED; break; \
    case ACT_VM_PRIMARYATTACK_LAYER:    result = PREFIX##_VM_PRIMARYATTACK; break; \
    case ACT_VM_MELEE_LAYER:            result = PREFIX##_VM_MELEE; break; \
    case ACT_VM_RELOAD_LAYER:           result = PREFIX##_VM_RELOAD; break; \
    case ACT_VM_SHOOT_SNIPER_LAYER:     result = PREFIX##_VM_PRIMARYATTACK; break; \
    case ACT_VM_RELOAD_SNIPER_LAYER:    result = PREFIX##_VM_RELOAD; break; \
    case ACT_VM_MELEE_SNIPER_LAYER:     result = PREFIX##_VM_MELEE; break; \
    case ACT_VM_SECONDARYATTACK_LAYER:  result = PREFIX##_VM_SECONDARYATTACK; break; \
    case ACT_VM_DRYFIRE_LEFT:           result = PREFIX##_VM_DRYFIRE_LEFT; break; \
    case ACT_VM_DRYFIRE:                result = PREFIX##_VM_DRYFIRE; break; \
    case ACT_VM_RELOAD_EMPTY_LAYER:     result = PREFIX##_VM_RELOAD_EMPTY; break; \
    case ACT_VM_RELOAD_LOOP_LAYER:      result = PREFIX##_VM_RELOAD_LOOP; break; \
    case ACT_VM_RELOAD_END_LAYER:       result = PREFIX##_VM_RELOAD_END; break; \
    case ACT_VM_DRAW:                   result = PREFIX##_VM_DRAW; break; \
    case ACT_VM_HITCENTER:              result = PREFIX##_VM_HITCENTER; break; \
    case ACT_VM_HITLEFT:                result = PREFIX##_VM_HITLEFT; break; \
    case ACT_VM_HITRIGHT:               result = PREFIX##_VM_HITRIGHT; break; \
    case ACT_VM_SWINGHARD_LAYER:        result = PREFIX##_VM_SWINGHARD_LAYER; break; \
    case ACT_VM_SHOOT_LAYER:            result = PREFIX##_VM_SHOOT_LAYER; break; \
    case ACT_VM_DEPLOY_LAYER:          result = PREFIX##_VM_DRAW; break; \
    case ACT_VM_DEPLOY_SNIPER_LAYER:   result = PREFIX##_VM_DRAW; break;

int AdsSupport::GetNonMixedAdsRemappedActivity(int normalActivity) const {
    if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera) return -1;
    int result = -1;

    if (m_adsState == ADS_LEVEL1) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES_NONMIXED(ACT_PRIMARY)
            default: break;
        }
    } else if (m_adsState == ADS_LEVEL2) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES_NONMIXED(ACT_SECONDARY)
            default: break;
        }
    } else if (m_adsState == ADS_LEVEL3) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES_NONMIXED(ACT_TERTIARY)
            default: break;
        }
    } else if (m_adsState == ADS_LEVEL4) {
        switch (normalActivity) {
            REMAP_COMMON_ACTIVITIES_NONMIXED(ACT_FOURTH)
            default: break;
        }
    }

    return result;
}

#undef REMAP_COMMON_ACTIVITIES_NONMIXED

void AdsSupport::RestoreNormalLayerSequence(C_BaseViewModel* viewModel) {
    if (!viewModel) return;

    // Check if the weapon has changed — if so, lastRawServerLayerSeq belongs to the
    // OLD weapon and must NOT be written to the viewmodel (the sequence number maps
    // to a different animation on the new weapon's model).
    bool weaponStale = false;
    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
            if (weapon && weapon->entindex() != m_cachedWeaponEntIdx) {
                weaponStale = true;
            }
        }
    }

    if (!weaponStale) {
        int serverLayerSeq = F::SModify.lastRawServerLayerSeq;
        if (serverLayerSeq >= 0) {
            //viewModel->m_nLayerSequence() = serverLayerSeq;
            if (G::Vars.adsLog) spdlog::info("[ADS] RestoreNormalLayerSequence: seq={}", serverLayerSeq);
        }
    } else {
        if (G::Vars.adsLog) spdlog::info("[ADS] RestoreNormalLayerSequence: skipped (weapon changed, stale seq={})", F::SModify.lastRawServerLayerSeq);
    }

    // 清除SequenceModify缓存：防止退出ADS/MIXED后残留的机瞄序列
    // 在后续parity驱动的Hook中被重播（delta压缩下服务端不会重发相同序列）
    F::SModify.lastLayerPickServerSeq = -1;
    F::SModify.lastLayerPickAct       = -1;
    F::SModify.lastLayerPickSeq       = -1;
    F::SModify.lastProcessedAnimParity = -1;
    F::SModify.animParityChosenSeq     = -1;
}

bool AdsSupport::IsWeaponAdsEnabled(int weaponId) const {
    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:           return G::Vars.adsEnablePistol;
        case NECOLA_WEAPON_PISTOL_DUAL:      return G::Vars.adsEnablePistolDual;
        case NECOLA_WEAPON_DEAGLE:           return G::Vars.adsEnableDeagle;
        case NECOLA_WEAPON_UZI:              return G::Vars.adsEnableUzi;
        case NECOLA_WEAPON_MAC10:            return G::Vars.adsEnableMac10;
        case NECOLA_WEAPON_MP5:              return G::Vars.adsEnableMP5;
        case NECOLA_WEAPON_PUMP_SHOTGUN:     return G::Vars.adsEnablePumpShotgun;
        case NECOLA_WEAPON_CHROME_SHOTGUN:   return G::Vars.adsEnableChromeShotgun;
        case NECOLA_WEAPON_AUTO_SHOTGUN:     return G::Vars.adsEnableAutoShotgun;
        case NECOLA_WEAPON_SPAS:             return G::Vars.adsEnableSpas;
        case NECOLA_WEAPON_M16A1:            return G::Vars.adsEnableM16A1;
        case NECOLA_WEAPON_SCAR:             return G::Vars.adsEnableScar;
        case NECOLA_WEAPON_AK47:             return G::Vars.adsEnableAK47;
        case NECOLA_WEAPON_SSG552:           return G::Vars.adsEnableSSG552;
        case NECOLA_WEAPON_HUNTING_RIFLE:    return G::Vars.adsEnableHuntingRifle;
        case NECOLA_WEAPON_MILITARY_SNIPER:  return G::Vars.adsEnableMilitarySniper;
        case NECOLA_WEAPON_SCOUT:            return G::Vars.adsEnableScout;
        case NECOLA_WEAPON_AWP:              return G::Vars.adsEnableAWP;
        case NECOLA_WEAPON_M60:              return G::Vars.adsEnableM60;
        case NECOLA_WEAPON_GRENADE_LAUNCHER: return G::Vars.adsEnableGrenadeLauncher;
        case NECOLA_WEAPON_MELEE_BAT:
        case NECOLA_WEAPON_MELEE_CRICKETBAT:
        case NECOLA_WEAPON_MELEE_CROWBAR:
        case NECOLA_WEAPON_MELEE_GUITAR:
        case NECOLA_WEAPON_MELEE_FIREAXE:
        case NECOLA_WEAPON_MELEE_PAN:
        case NECOLA_WEAPON_MELEE_GOLFGLUB:
        case NECOLA_WEAPON_MELEE_KATANA:
        case NECOLA_WEAPON_MELEE_KNIFE:
        case NECOLA_WEAPON_MELEE_MACHETE:
        case NECOLA_WEAPON_MELEE_PITCHFORK:
        case NECOLA_WEAPON_MELEE_SHIELD:
        case NECOLA_WEAPON_MELEE_SHOVEL:
        case NECOLA_WEAPON_MELEE_TONFA:
            return G::Vars.adsEnableMelee;
        case NECOLA_WEAPON_MELEE:     // unresolved/generic melee is not supported
        case NECOLA_WEAPON_CHAINSAW:  // chainsaw ADS is intentionally unsupported
        default:
            return false;
    }
}

bool AdsSupport::IsHoldAdsEnabledForWeapon(int weaponId) const {
    const bool globalOn = G::Vars.adsHoldMode == 1;
    const bool custom = G::Vars.adsHoldMode == 2;
    if (!globalOn && !custom) return false;

    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:           return globalOn || G::Vars.adsHoldPistol;
        case NECOLA_WEAPON_PISTOL_DUAL:      return globalOn || G::Vars.adsHoldPistolDual;
        case NECOLA_WEAPON_DEAGLE:           return globalOn || G::Vars.adsHoldDeagle;
        case NECOLA_WEAPON_UZI:              return globalOn || G::Vars.adsHoldUzi;
        case NECOLA_WEAPON_MAC10:            return globalOn || G::Vars.adsHoldMac10;
        case NECOLA_WEAPON_MP5:              return globalOn || G::Vars.adsHoldMP5;
        case NECOLA_WEAPON_PUMP_SHOTGUN:     return globalOn || G::Vars.adsHoldPumpShotgun;
        case NECOLA_WEAPON_CHROME_SHOTGUN:   return globalOn || G::Vars.adsHoldChromeShotgun;
        case NECOLA_WEAPON_AUTO_SHOTGUN:     return globalOn || G::Vars.adsHoldAutoShotgun;
        case NECOLA_WEAPON_SPAS:             return globalOn || G::Vars.adsHoldSpas;
        case NECOLA_WEAPON_M16A1:            return globalOn || G::Vars.adsHoldM16A1;
        case NECOLA_WEAPON_SCAR:             return globalOn || G::Vars.adsHoldScar;
        case NECOLA_WEAPON_AK47:             return globalOn || G::Vars.adsHoldAK47;
        case NECOLA_WEAPON_SSG552:           return globalOn || G::Vars.adsHoldSSG552;
        case NECOLA_WEAPON_HUNTING_RIFLE:    return globalOn || G::Vars.adsHoldHuntingRifle;
        case NECOLA_WEAPON_MILITARY_SNIPER:  return globalOn || G::Vars.adsHoldMilitarySniper;
        case NECOLA_WEAPON_SCOUT:            return globalOn || G::Vars.adsHoldScout;
        case NECOLA_WEAPON_AWP:              return globalOn || G::Vars.adsHoldAWP;
        case NECOLA_WEAPON_M60:              return globalOn || G::Vars.adsHoldM60;
        case NECOLA_WEAPON_GRENADE_LAUNCHER: return globalOn || G::Vars.adsHoldGrenadeLauncher;
        default: return false; // melee, chainsaw, items and unknown weapons
    }
}

bool AdsSupport::ShouldUseHoldAdsForCurrentWeapon() const {
    if (!G::Vars.enableAdsSupport || G::Vars.adsHoldMode == 0
        || !I::EngineClient || !I::ClientEntityList
        || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
        return false;
    }

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return false;
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    return weapon && IsHoldAdsEnabledForWeapon(GetNormalizedWeaponId(weapon));
}

bool AdsSupport::IsPrimarySlotWeapon(int weaponId) const {
    // Secondary slot: pistols / dual pistols / melee / chainsaw.
    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:
        case NECOLA_WEAPON_PISTOL_DUAL:
        case NECOLA_WEAPON_DEAGLE:
        case NECOLA_WEAPON_MELEE:
        case NECOLA_WEAPON_CHAINSAW:
        case NECOLA_WEAPON_MELEE_BAT:
        case NECOLA_WEAPON_MELEE_CRICKETBAT:
        case NECOLA_WEAPON_MELEE_CROWBAR:
        case NECOLA_WEAPON_MELEE_GUITAR:
        case NECOLA_WEAPON_MELEE_FIREAXE:
        case NECOLA_WEAPON_MELEE_PAN:
        case NECOLA_WEAPON_MELEE_GOLFGLUB:
        case NECOLA_WEAPON_MELEE_KATANA:
        case NECOLA_WEAPON_MELEE_KNIFE:
        case NECOLA_WEAPON_MELEE_MACHETE:
        case NECOLA_WEAPON_MELEE_PITCHFORK:
        case NECOLA_WEAPON_MELEE_SHIELD:
        case NECOLA_WEAPON_MELEE_SHOVEL:
        case NECOLA_WEAPON_MELEE_TONFA:
            return false;
        default:
            return true; // primary slot (all guns)
    }
}

AdsSupport::PreserveSlot& AdsSupport::GetPreserveSlotForWeaponId(int weaponId) {
    return IsPrimarySlotWeapon(weaponId) ? m_preservePrimary : m_preserveSecondary;
}

const AdsSupport::PreserveSlot& AdsSupport::GetPreserveSlotForWeaponId(int weaponId) const {
    return IsPrimarySlotWeapon(weaponId) ? m_preservePrimary : m_preserveSecondary;
}

bool AdsSupport::ModeCPreserveBlockMatches(const ModeCPreserveBlock& block,
        C_TerrorWeapon* weapon, int weaponId) const {
    if (!weapon) return false;
    const CBaseHandle& handle = weapon->GetRefEHandle();
    if (handle.IsValid() && block.weaponHandle.IsValid())
        return block.weaponHandle == handle;
    return block.weaponEntity == weapon
        && block.weaponEntityIndex == weapon->entindex()
        && block.weaponId == weaponId;
}

bool AdsSupport::IsModeCPreserveBlocked(C_TerrorWeapon* weapon,
        int weaponId) const {
    return std::any_of(m_modeCPreserveBlocks.begin(), m_modeCPreserveBlocks.end(),
        [&](const ModeCPreserveBlock& block) {
            return ModeCPreserveBlockMatches(block, weapon, weaponId);
        });
}

void AdsSupport::AddModeCPreserveBlock(C_TerrorWeapon* weapon, int weaponId) {
    if (!weapon || weaponId < 0 || IsModeCPreserveBlocked(weapon, weaponId)) return;
    const CBaseHandle& handle = weapon->GetRefEHandle();
    ModeCPreserveBlock block;
    block.weaponHandle = handle;
    block.weaponEntityIndex = weapon->entindex();
    block.weaponId = weaponId;
    block.weaponEntity = weapon;
    m_modeCPreserveBlocks.push_back(block);
}

void AdsSupport::RemoveModeCPreserveBlock(C_TerrorWeapon* weapon,
        int weaponId) {
    m_modeCPreserveBlocks.erase(
        std::remove_if(m_modeCPreserveBlocks.begin(), m_modeCPreserveBlocks.end(),
            [&](const ModeCPreserveBlock& block) {
                return ModeCPreserveBlockMatches(block, weapon, weaponId);
            }),
        m_modeCPreserveBlocks.end());
}

// Save the CURRENT ADS state to the preserve slot of the CURRENT active weapon.
void AdsSupport::UpdatePreserveSlotForCurrentWeapon() {
    if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera) return;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;
    int weaponId = GetNormalizedWeaponId(weapon);
    PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    const bool holdMode = IsHoldAdsEnabledForWeapon(weaponId);
    slot.adsState = holdMode ? ADS_NONE : m_adsState;
    slot.isMixed = holdMode ? false : m_isMixed;
    slot.weaponType = weaponId;
    slot.weaponEntIdx = weapon->entindex();
}

// Save the CURRENT ADS state to the preserve slot of the CACHED (ADS-active) weapon.
// Called BEFORE SilentExitADS in weapon-change paths so the state that was active on
// the weapon being left is recorded for restore on switch-back.
void AdsSupport::SavePreservedAdsForCachedWeapon() {
    if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera) return;
    if (m_cachedWeaponEntIdx < 0) return;
    int weaponId = m_cachedWeaponId;
    if (weaponId == WEAPON_PISTOL && m_cachedIsDualPistol) weaponId = NECOLA_WEAPON_PISTOL_DUAL;
    if (weaponId < 0) return;
    PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    const bool holdMode = IsHoldAdsEnabledForWeapon(weaponId);
    slot.adsState = holdMode ? ADS_NONE : m_adsState;
    slot.isMixed = holdMode ? false : m_isMixed;
    slot.weaponType = weaponId;
    slot.weaponEntIdx = m_cachedWeaponEntIdx;
    if (G::Vars.adsLog) spdlog::info("[ADS] PreserveSave: weapon={} ent={} level={} mixed={}", weaponId, m_cachedWeaponEntIdx, (int)slot.adsState, slot.isMixed);
}

void AdsSupport::ClearPendingPreservedAdsRestore(const char* reason) {
    if (m_pendingPreserveRestore.active && G::Vars.adsLog && reason && reason[0]) {
        spdlog::info("[ADS] PreserveRestorePending: cleared reason={} weapon={} ent={} viewModelEnt={} serverSeq={}",
            reason, m_pendingPreserveRestore.weaponId,
            m_pendingPreserveRestore.weaponEntityIndex,
            m_pendingPreserveRestore.viewModelEntityIndex,
            m_pendingPreserveRestore.serverSequence);
    }
    m_pendingPreserveRestore.active = false;
    m_pendingPreserveRestore.weaponHandle.Term();
    m_pendingPreserveRestore.viewModelHandle.Term();
    m_pendingPreserveRestore.weaponEntityIndex = -1;
    m_pendingPreserveRestore.weaponId = -1;
    m_pendingPreserveRestore.viewModelEntityIndex = -1;
    m_pendingPreserveRestore.serverSequence = -1;
    m_pendingPreserveRestore.authoritativeSequence = false;
    m_pendingPreserveRestore.expiresAt = 0.0f;
}

void AdsSupport::QueuePendingPreservedAdsRestore(C_BaseViewModel* viewModel,
        int serverSequence, const char* source, bool authoritativeSequence) {
    if (!G::Vars.enableAdsSupport || !viewModel || serverSequence < 0
        || m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera
        || !I::EngineClient || !I::ClientEntityList
        || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) {
        return;
    }

    auto* localEntity = I::ClientEntityList->GetClientEntity(
        I::EngineClient->GetLocalPlayer());
    C_TerrorPlayer* local = localEntity
        ? localEntity->As<C_TerrorPlayer*>() : nullptr;
    if (!local || local->deadflag()) return;

    C_BaseEntity* activeWeaponEntity = local->GetActiveWeapon();
    C_TerrorWeapon* weapon = activeWeaponEntity
        ? activeWeaponEntity->As<C_TerrorWeapon*>() : nullptr;
    C_BaseEntity* localViewModelEntity = local->m_hViewModel().Get();
    C_BaseViewModel* localViewModel = localViewModelEntity
        ? localViewModelEntity->As<C_BaseViewModel*>() : nullptr;
    if (!weapon || !localViewModel || localViewModel != viewModel
        || localViewModel->entindex() != viewModel->entindex()) {
        return;
    }

    if (m_adsState != ADS_NONE || m_isMixed) {
        const bool weaponChanged = weapon->entindex() != m_cachedWeaponEntIdx;
        const bool dualChanged = !weaponChanged
            && weapon->GetWeaponID() == WEAPON_PISTOL
            && IsDualPistolCheck(weapon) != m_cachedIsDualPistol;
        if (!weaponChanged && !dualChanged) return;
        if (G::Vars.adsLog) {
            spdlog::info("[ADS] PreserveRestorePending: {} reached before old ADS exit (active={} cached={}), saving and exiting old state",
                source ? source : "unknown", weapon->entindex(),
                m_cachedWeaponEntIdx);
        }
        SavePreservedAdsForCachedWeapon();
        SilentExitADS();
    }

    const int weaponId = GetNormalizedWeaponId(weapon);
    if (IsModeCPreserveBlocked(weapon, weaponId)
        || !IsPreserveAdsEnabledForWeapon(weaponId)) {
        return;
    }
    const PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    if (slot.weaponType != weaponId
        || slot.weaponEntIdx != weapon->entindex()
        || slot.adsState == ADS_NONE) {
        return;
    }

    const CBaseHandle& weaponHandle = weapon->GetRefEHandle();
    const CBaseHandle& viewModelHandle = viewModel->GetRefEHandle();
    if (!weaponHandle.IsValid() || !viewModelHandle.IsValid()) return;

    const bool sameRequest = m_pendingPreserveRestore.active
        && m_pendingPreserveRestore.weaponHandle.IsValid()
        && m_pendingPreserveRestore.viewModelHandle.IsValid()
        && m_pendingPreserveRestore.weaponHandle == weaponHandle
        && m_pendingPreserveRestore.viewModelHandle == viewModelHandle
        && m_pendingPreserveRestore.weaponEntityIndex == weapon->entindex()
        && m_pendingPreserveRestore.weaponId == weaponId
        && m_pendingPreserveRestore.viewModelEntityIndex == viewModel->entindex();
    if (sameRequest) {
        if (authoritativeSequence
            || !m_pendingPreserveRestore.authoritativeSequence) {
            m_pendingPreserveRestore.serverSequence = serverSequence;
            m_pendingPreserveRestore.authoritativeSequence =
                m_pendingPreserveRestore.authoritativeSequence
                || authoritativeSequence;
            if (G::Vars.adsLog) {
                spdlog::info("[ADS] PreserveRestorePending: updated source={} serverSeq={} authoritative={}",
                    source ? source : "unknown", serverSequence,
                    m_pendingPreserveRestore.authoritativeSequence);
            }
        }
        return;
    }

    ClearPendingPreservedAdsRestore("replaced");
    m_pendingPreserveRestore.active = true;
    m_pendingPreserveRestore.weaponHandle = weaponHandle;
    m_pendingPreserveRestore.viewModelHandle = viewModelHandle;
    m_pendingPreserveRestore.weaponEntityIndex = weapon->entindex();
    m_pendingPreserveRestore.weaponId = weaponId;
    m_pendingPreserveRestore.viewModelEntityIndex = viewModel->entindex();
    m_pendingPreserveRestore.serverSequence = serverSequence;
    m_pendingPreserveRestore.authoritativeSequence = authoritativeSequence;
    m_pendingPreserveRestore.expiresAt = I::GlobalVars
        ? I::GlobalVars->realtime + PENDING_PRESERVE_RESTORE_TIMEOUT : 0.0f;
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] PreserveRestorePending: queued source={} weapon={} ent={} viewModelEnt={} serverSeq={} authoritative={} expiresAt={}",
            source ? source : "unknown", weaponId, weapon->entindex(),
            viewModel->entindex(), serverSequence, authoritativeSequence,
            m_pendingPreserveRestore.expiresAt);
    }
}

bool AdsSupport::ProcessPendingPreservedAdsRestore(
        C_BaseViewModel* viewModel, C_TerrorWeapon* weapon) {
    if (!m_pendingPreserveRestore.active) return false;
    if (I::GlobalVars && m_pendingPreserveRestore.expiresAt > 0.0f
        && I::GlobalVars->realtime >= m_pendingPreserveRestore.expiresAt) {
        ClearPendingPreservedAdsRestore("timeout");
        return false;
    }
    if (!G::Vars.enableAdsSupport
        || m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera
        || m_adsState != ADS_NONE || m_isMixed) {
        ClearPendingPreservedAdsRestore("ads_state_changed");
        return false;
    }
    if (!viewModel || !weapon) return false;

    const CBaseHandle& weaponHandle = weapon->GetRefEHandle();
    const CBaseHandle& viewModelHandle = viewModel->GetRefEHandle();
    const int weaponId = GetNormalizedWeaponId(weapon);
    if (!weaponHandle.IsValid()
        || weaponHandle != m_pendingPreserveRestore.weaponHandle
        || weapon->entindex() != m_pendingPreserveRestore.weaponEntityIndex
        || weaponId != m_pendingPreserveRestore.weaponId) {
        ClearPendingPreservedAdsRestore("weapon_identity_changed");
        return false;
    }
    if (!viewModelHandle.IsValid()
        || viewModelHandle != m_pendingPreserveRestore.viewModelHandle
        || viewModel->entindex() != m_pendingPreserveRestore.viewModelEntityIndex) {
        ClearPendingPreservedAdsRestore("viewmodel_identity_changed");
        return false;
    }
    if (IsModeCPreserveBlocked(weapon, weaponId)
        || !IsPreserveAdsEnabledForWeapon(weaponId)) {
        ClearPendingPreservedAdsRestore("preserve_no_longer_allowed");
        return false;
    }

    const PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    if (slot.weaponType != weaponId
        || slot.weaponEntIdx != weapon->entindex()
        || slot.adsState == ADS_NONE) {
        ClearPendingPreservedAdsRestore("preserve_slot_changed");
        return false;
    }

    C_BaseEntity* viewModelWeapon = viewModel->m_hWeapon().Get();
    if (!viewModelWeapon
        || viewModelWeapon->entindex() != weapon->entindex()) {
        return false;
    }
    if (G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()
        && !F::Polymorphism.SyncViewModelToActiveWeapon()) {
        return false;
    }

    C_BaseAnimating* animating = viewModel->GetBaseAnimating();
    if (!animating) {
        ClearPendingPreservedAdsRestore("animating_missing");
        return false;
    }
    const int serverAct = animating->GetSequenceActivityOffset(
        m_pendingPreserveRestore.serverSequence);
    if (!G::Util.IsDeployActivity(serverAct) && serverAct != ACT_VM_DRAW) {
        if (G::Vars.adsLog) {
            spdlog::info("[ADS] PreserveRestorePending: rejected non-deploy serverSeq={} serverAct={} authoritative={}",
                m_pendingPreserveRestore.serverSequence, serverAct,
                m_pendingPreserveRestore.authoritativeSequence);
        }
        ClearPendingPreservedAdsRestore("not_deploy_after_sync");
        return false;
    }

    const int restoreSequence = TryRestorePreservedAdsOnDeploy(viewModel,
        m_pendingPreserveRestore.serverSequence, serverAct);
    if (restoreSequence == -1) {
        ClearPendingPreservedAdsRestore("restore_rejected");
        return false;
    }

    weapon->SendViewModelAnim(restoreSequence);
    if (G::Vars.adsLog) {
        spdlog::info("[ADS] PreserveRestorePending: applied serverSeq={} serverAct={} restoreSeq={} weapon={} ent={}",
            m_pendingPreserveRestore.serverSequence, serverAct,
            restoreSequence, weaponId, weapon->entindex());
    }
    ClearPendingPreservedAdsRestore("applied");
    return true;
}


bool AdsSupport::IsPreserveAdsEnabledForWeapon(int weaponId) const {
    // Preserve must use the same ADS allowlist.  This blocks chainsaw and
    // unresolved/map-exclusive melee models even when preserve mode is global.
    if (!IsWeaponAdsEnabled(weaponId)) return false;
    // Hold ADS is an input-owned transient state. It must never be restored on
    // deploy without a currently held necola_ads key.
    if (IsHoldAdsEnabledForWeapon(weaponId)) return false;

    int mode = G::Vars.adsPreserveSwitchMode;
    if (mode == 1) return true;   // global on
    if (mode == 0) return false;  // global off
    // mode == 2: custom per-weapon toggles
    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:           return G::Vars.adsPreserveSwitchPistol;
        case NECOLA_WEAPON_PISTOL_DUAL:      return G::Vars.adsPreserveSwitchPistolDual;
        case NECOLA_WEAPON_DEAGLE:           return G::Vars.adsPreserveSwitchDeagle;
        case NECOLA_WEAPON_UZI:              return G::Vars.adsPreserveSwitchUzi;
        case NECOLA_WEAPON_MAC10:            return G::Vars.adsPreserveSwitchMac10;
        case NECOLA_WEAPON_MP5:              return G::Vars.adsPreserveSwitchMP5;
        case NECOLA_WEAPON_PUMP_SHOTGUN:     return G::Vars.adsPreserveSwitchPumpShotgun;
        case NECOLA_WEAPON_CHROME_SHOTGUN:   return G::Vars.adsPreserveSwitchChromeShotgun;
        case NECOLA_WEAPON_AUTO_SHOTGUN:     return G::Vars.adsPreserveSwitchAutoShotgun;
        case NECOLA_WEAPON_SPAS:             return G::Vars.adsPreserveSwitchSpas;
        case NECOLA_WEAPON_M16A1:            return G::Vars.adsPreserveSwitchM16A1;
        case NECOLA_WEAPON_SCAR:             return G::Vars.adsPreserveSwitchScar;
        case NECOLA_WEAPON_AK47:             return G::Vars.adsPreserveSwitchAK47;
        case NECOLA_WEAPON_SSG552:           return G::Vars.adsPreserveSwitchSSG552;
        case NECOLA_WEAPON_HUNTING_RIFLE:    return G::Vars.adsPreserveSwitchHuntingRifle;
        case NECOLA_WEAPON_MILITARY_SNIPER:  return G::Vars.adsPreserveSwitchMilitarySniper;
        case NECOLA_WEAPON_SCOUT:            return G::Vars.adsPreserveSwitchScout;
        case NECOLA_WEAPON_AWP:              return G::Vars.adsPreserveSwitchAWP;
        case NECOLA_WEAPON_M60:              return G::Vars.adsPreserveSwitchM60;
        case NECOLA_WEAPON_GRENADE_LAUNCHER: return G::Vars.adsPreserveSwitchGrenadeLauncher;
        case NECOLA_WEAPON_MELEE_BAT:
            return G::Vars.adsPreserveSwitchMeleeBat;
        case NECOLA_WEAPON_MELEE_CRICKETBAT:
            return G::Vars.adsPreserveSwitchMeleeCricketbat;
        case NECOLA_WEAPON_MELEE_CROWBAR:
            return G::Vars.adsPreserveSwitchMeleeCrowbar;
        case NECOLA_WEAPON_MELEE_GUITAR:
            return G::Vars.adsPreserveSwitchMeleeGuitar;
        case NECOLA_WEAPON_MELEE_FIREAXE:
            return G::Vars.adsPreserveSwitchMeleeFireaxe;
        case NECOLA_WEAPON_MELEE_PAN:
            return G::Vars.adsPreserveSwitchMeleePan;
        case NECOLA_WEAPON_MELEE_GOLFGLUB:
            return G::Vars.adsPreserveSwitchMeleeGolfclub;
        case NECOLA_WEAPON_MELEE_KATANA:
            return G::Vars.adsPreserveSwitchMeleeKatana;
        case NECOLA_WEAPON_MELEE_KNIFE:
            return G::Vars.adsPreserveSwitchMeleeKnife;
        case NECOLA_WEAPON_MELEE_MACHETE:
            return G::Vars.adsPreserveSwitchMeleeMachete;
        case NECOLA_WEAPON_MELEE_PITCHFORK:
            return G::Vars.adsPreserveSwitchMeleePitchfork;
        case NECOLA_WEAPON_MELEE_SHIELD:
            return G::Vars.adsPreserveSwitchMeleeShield;
        case NECOLA_WEAPON_MELEE_SHOVEL:
            return G::Vars.adsPreserveSwitchMeleeShovel;
        case NECOLA_WEAPON_MELEE_TONFA:
            return G::Vars.adsPreserveSwitchMeleeTonfa;
        case NECOLA_WEAPON_MELEE:
        case NECOLA_WEAPON_CHAINSAW:
        default: return false; // unknown weapons (throwables etc.) don't preserve
    }
}

// Restore the preserved ADS state when a deploy/draw server activity is received for
// the current weapon.  Returns the ADS-remapped sequence to apply, or -1 when no
// restore should happen (feature disabled / slot mismatch / no ADS animation found).
// When no ADS animation exists for the weapon model, the ADS state is NOT written.
int AdsSupport::TryRestorePreservedAdsOnDeploy(C_BaseViewModel* viewModel, int serverSequence, int serverAct) {
    int diagnosticWeaponId = -1;
    int diagnosticWeaponEnt = -1;
    int diagnosticSlotWeaponType = -1;
    int diagnosticSlotWeaponEnt = -1;
    int diagnosticSlotState = -1;
    auto logSkip = [&](const char* reason) -> int {
        if (G::Vars.adsLog) {
            spdlog::info("[ADS] PreserveRestoreSkip: reason={} serverSeq={} serverAct={} runtimeMode={} state={} mixed={} weapon={} ent={} slotWeapon={} slotEnt={} slotState={}",
                reason ? reason : "unknown", serverSequence, serverAct,
                static_cast<int>(m_runtimeMode), static_cast<int>(m_adsState),
                m_isMixed, diagnosticWeaponId, diagnosticWeaponEnt,
                diagnosticSlotWeaponType, diagnosticSlotWeaponEnt,
                diagnosticSlotState);
        }
        return -1;
    };

    if (!G::Vars.enableAdsSupport) return logSkip("ads_disabled");
    if (m_runtimeMode == AdsRuntimeMode::ModeCAddonCamera)
        return logSkip("mode_c_active");
    // Already ADS/MIXED active: nothing to restore.
    if (m_adsState != ADS_NONE || m_isMixed)
        return logSkip("ads_or_mixed_active");
    // Only deploy/draw activities trigger a restore.
    if (!G::Util.IsDeployActivity(serverAct) && serverAct != ACT_VM_DRAW)
        return logSkip("not_deploy_activity");
    if (!viewModel) return logSkip("viewmodel_missing");
    if (!I::EngineClient) return logSkip("engine_client_missing");
    if (!I::EngineClient->IsConnected()) return logSkip("not_connected");
    if (!I::EngineClient->IsInGame()) return logSkip("not_in_game");
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal) return logSkip("local_player_missing");
    if (pLocal->deadflag()) return logSkip("local_player_dead");
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return logSkip("active_weapon_missing");

    int weaponId = GetNormalizedWeaponId(weapon);
    diagnosticWeaponId = weaponId;
    diagnosticWeaponEnt = weapon->entindex();
    if (IsModeCPreserveBlocked(weapon, weaponId))
        return logSkip("mode_c_preserve_blocked");
    if (!IsPreserveAdsEnabledForWeapon(weaponId))
        return logSkip("preserve_disabled_for_weapon");

    PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    diagnosticSlotWeaponType = slot.weaponType;
    diagnosticSlotWeaponEnt = slot.weaponEntIdx;
    diagnosticSlotState = static_cast<int>(slot.adsState);
    if (slot.weaponType != weaponId) return logSkip("slot_weapon_type_mismatch");
    if (slot.weaponEntIdx != weapon->entindex())
        return logSkip("slot_weapon_entity_mismatch");
    if (slot.adsState == ADS_NONE)
        return logSkip("slot_ads_none"); // nothing to preserve at normal state

    // Sequence indices are model-dependent.  Synchronize the viewmodel before
    // resolving the preserved ADS deploy/idle transition, otherwise the lookup
    // can run against the base model and then be applied to an _ncl model.
    if (G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()
        && !F::Polymorphism.SyncViewModelToActiveWeapon()) {
        return logSkip("modpoly_not_ready");
    }

    C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
    if (!pAnim) return logSkip("animating_missing");

    // Temporarily adopt the stored state so GetAdsRemappedActivity resolves the
    // deploy/draw activity to the ADS draw for the restored level.
    AdsState savedState = m_adsState;
    bool savedMixed = m_isMixed;
    m_adsState = slot.adsState;
    m_isMixed = slot.isMixed;

	int seq = -1;
	const char* restoreSource = nullptr;

	// Preserve restore priority is intentional:
	//   1) ADS-state DEPLOY/DRAW
	//   2) the corresponding ADS-state IDLE_TO_LOWERED transition
	// A normal-state DEPLOY/DRAW is deliberately not a restore candidate: playing
	// it is visually equivalent to leaving ADS and conflicts with preservation.
	int adsAct = GetAdsRemappedActivity(serverAct);
	if (adsAct != -1) {
		seq = LookupRandomSequenceForActivity(pAnim, adsAct);
		if (seq != -1) restoreSource = "ads_deploy";
	}

	if (seq == -1) {
		int transitionAct = -1;
		switch (slot.adsState) {
			case ADS_LEVEL1: transitionAct = ACT_PRIMARY_VM_IDLE_TO_LOWERED; break;
			case ADS_LEVEL2: transitionAct = ACT_SECONDARY_VM_IDLE_TO_LOWERED; break;
			case ADS_LEVEL3: transitionAct = ACT_TERTIARY_VM_IDLE_TO_LOWERED; break;
			case ADS_LEVEL4: transitionAct = ACT_FOURTH_VM_IDLE_TO_LOWERED; break;
			default: break;
		}
		if (transitionAct != -1) {
			seq = LookupRandomSequenceForActivity(pAnim, transitionAct);
			if (seq != -1) restoreSource = "ads_idle_to_lowered";
		}
	}

    if (seq == -1) {
        // No usable ADS animation: do NOT write the ADS state.
        m_adsState = savedState;
        m_isMixed = savedMixed;
		return logSkip("no_deploy_or_idle_to_lowered_animation");
    }

    // Commit restore: track the new weapon and re-cache ADS/MIXED animations.
    m_cachedWeaponEntIdx = weapon->entindex();
    m_cachedWeaponId = GetNormalizedWeaponId(weapon);
    m_cachedIsDualPistol = IsDualPistolCheck(weapon);
    CacheAdsAnimations(viewModel);
    CacheMixedAnimations(viewModel);
    m_runtimeMode = SessionRuntimeMode();
    // Keep the slot in sync with the restored state (re-switch keeps restoring).
    UpdatePreserveSlotForCurrentWeapon();

    // Clear stale SequenceModify caches from the previous weapon so old sequences
    // are not reused on the new weapon's model (same invalidation as weapon change).
    F::SModify.locallyChosenSeq = -1;
    F::SModify.locallyChosenAct = -1;
    F::SModify.locallyApplied = false;
    F::SModify.locallyChosenWeaponEntIdx = -1;
    F::SModify.lastProcessedAnimParity = -1;
    F::SModify.animParityChosenSeq = -1;
	F::SModify.lastLayerPickServerSeq = -1;
	F::SModify.lastLayerPickAct = -1;
	F::SModify.lastLayerPickSeq = -1;
	F::SModify.preserveRestoreInThisUpdate = true;
	F::SModify.preserveRestoreFrame = I::GlobalVars ? I::GlobalVars->framecount : -1;
	F::SModify.preserveRestoreServerSequence = serverSequence;
	F::SModify.preserveRestoreSequence = seq;

	if (G::Vars.adsLog) spdlog::info("[ADS] PreserveRestore: act={} level={} mixed={} seq={} source={} weapon={} ent={}",
		serverAct, (int)m_adsState, m_isMixed, seq, restoreSource ? restoreSource : "unknown", weaponId, weapon->entindex());
    return seq;
}

void AdsSupport::LoadConfig(const nlohmann::json& doc) {
    if (!doc.contains("AdsSupport")) {
        G::Vars.adsModeCLog = false;
        G::Vars.adsScopeLog = false;
        G::Vars.adsEmptyReload = false;
        F::EmptyReloadMgr.Clear("config_section_missing");
        AdsScopeRT.LoadZoomConfig(doc);
        return;
    }
    const auto& ads = doc["AdsSupport"];
    G::Vars.enableAdsSupport      = ads.value("EnableAdsSupport", false);
    G::Vars.adsLog                = ads.value("AdsLog", false);
    G::Vars.adsModeCLog           = ads.value("ModeCLog", false);
    G::Vars.adsScopeLog           = ads.value("ScopeLog", false);
    G::Vars.adsDisableFireDuringTransition = ads.value("DisableFireDuringTransition", true);
    G::Vars.adsEmptyReload                = ads.value("EmptyReload", false);
    if (!G::Vars.adsEmptyReload) {
        F::EmptyReloadMgr.Clear("config_disabled");
    }
    G::Vars.adsDisableMiddleMouseToggle    = ads.value("DisableMiddleMouseToggle", false);
    G::Vars.adsDisableUseToggle            = ads.value("adsDisableUseToggle", false);
    if (ads.contains("HoldAdsMode")) {
        G::Vars.adsHoldMode = std::clamp(ads.value("HoldAdsMode", 0), 0, 2);
    } else {
        // The legacy master switch used per-weapon flags, so true maps to custom.
        G::Vars.adsHoldMode = ads.value("HoldToAim", false) ? 2 : 0;
    }
    G::Vars.adsHoldPistol                  = ads.value("HoldPistol", false);
    G::Vars.adsHoldPistolDual              = ads.value("HoldPistolDual", false);
    G::Vars.adsHoldDeagle                  = ads.value("HoldDeagle", false);
    G::Vars.adsHoldUzi                     = ads.value("HoldUzi", false);
    G::Vars.adsHoldMac10                   = ads.value("HoldMac10", false);
    G::Vars.adsHoldMP5                     = ads.value("HoldMP5", false);
    G::Vars.adsHoldPumpShotgun             = ads.value("HoldPumpShotgun", false);
    G::Vars.adsHoldChromeShotgun           = ads.value("HoldChromeShotgun", false);
    G::Vars.adsHoldAutoShotgun             = ads.value("HoldAutoShotgun", false);
    G::Vars.adsHoldSpas                    = ads.value("HoldSpas", false);
    G::Vars.adsHoldM16A1                   = ads.value("HoldM16A1", false);
    G::Vars.adsHoldScar                    = ads.value("HoldScar", false);
    G::Vars.adsHoldAK47                    = ads.value("HoldAK47", false);
    G::Vars.adsHoldSSG552                  = ads.value("HoldSSG552", false);
    G::Vars.adsHoldHuntingRifle            = ads.value("HoldHuntingRifle", false);
    G::Vars.adsHoldMilitarySniper          = ads.value("HoldMilitarySniper", false);
    G::Vars.adsHoldScout                   = ads.value("HoldScout", false);
    G::Vars.adsHoldAWP                     = ads.value("HoldAWP", false);
    G::Vars.adsHoldM60                     = ads.value("HoldM60", false);
    G::Vars.adsHoldGrenadeLauncher         = ads.value("HoldGrenadeLauncher", false);
    G::Vars.adsScopeRenderTarget           = ads.value("ScopeRenderTarget", true);
    G::Vars.adsScopeCompatibility          = ads.value("ScopeCompatibility", true);
    // ScopeRenderTargetSize is owned by kpatch.ini (sanitized in Vars::Load);
    // legacy persisted values here are intentionally ignored.
    G::Vars.adsScopeZoomMin                = ads.value("ScopeZoomMin", 1.0f);
    G::Vars.adsScopeZoomMax                = ads.value("ScopeZoomMax", 32.0f);
    G::Vars.adsScopeZoomStep               = ads.value("ScopeZoomStep", 0.5f);
    G::Vars.adsScopeZoomDefault            = ads.value("ScopeZoomDefault", 2.0f);
    G::Vars.adsScopeWheelZoom              = ads.value("ScopeWheelZoom", true);
    G::Vars.adsScopeRenderEveryNFrames     = ads.value("ScopeRenderEveryNFrames", 1);
    G::Vars.adsHideCrosshairMode  = ads.value("AdsHideCrosshairMode", 0);
    // Per-weapon crosshair hide toggles
    G::Vars.adsHideCrosshairPistol         = ads.value("HideCrosshairPistol", false);
    G::Vars.adsHideCrosshairUzi            = ads.value("HideCrosshairUzi", false);
    G::Vars.adsHideCrosshairPumpShotgun    = ads.value("HideCrosshairPumpShotgun", false);
    G::Vars.adsHideCrosshairAutoShotgun    = ads.value("HideCrosshairAutoShotgun", false);
    G::Vars.adsHideCrosshairM16A1          = ads.value("HideCrosshairM16A1", false);
    G::Vars.adsHideCrosshairHuntingRifle   = ads.value("HideCrosshairHuntingRifle", false);
    G::Vars.adsHideCrosshairMac10          = ads.value("HideCrosshairMac10", false);
    G::Vars.adsHideCrosshairChromeShotgun  = ads.value("HideCrosshairChromeShotgun", false);
    G::Vars.adsHideCrosshairScar           = ads.value("HideCrosshairScar", false);
    G::Vars.adsHideCrosshairMilitarySniper = ads.value("HideCrosshairMilitarySniper", false);
    G::Vars.adsHideCrosshairSpas           = ads.value("HideCrosshairSpas", false);
    G::Vars.adsHideCrosshairGrenadeLauncher = ads.value("HideCrosshairGrenadeLauncher", false);
    G::Vars.adsHideCrosshairAK47           = ads.value("HideCrosshairAK47", false);
    G::Vars.adsHideCrosshairDeagle         = ads.value("HideCrosshairDeagle", false);
    G::Vars.adsHideCrosshairMP5            = ads.value("HideCrosshairMP5", false);
    G::Vars.adsHideCrosshairSSG552         = ads.value("HideCrosshairSSG552", false);
    G::Vars.adsHideCrosshairAWP            = ads.value("HideCrosshairAWP", false);
    G::Vars.adsHideCrosshairScout          = ads.value("HideCrosshairScout", false);
    G::Vars.adsHideCrosshairM60            = ads.value("HideCrosshairM60", false);
    G::Vars.adsHideCrosshairPistolDual     = ads.value("HideCrosshairPistolDual", false);
    // Scope settings
    G::Vars.adsScopeMilitarySniper = ads.value("ScopeMilitarySniper", 0);
    G::Vars.adsScopeHuntingRifle  = ads.value("ScopeHuntingRifle", 0);
    G::Vars.adsScopeSSG552        = ads.value("ScopeSSG552", 0);
    G::Vars.adsScopeAWP           = ads.value("ScopeAWP", 0);
    G::Vars.adsScopeScout         = ads.value("ScopeScout", 0);
    // Per-weapon ADS enable toggles
    G::Vars.adsEnablePistol          = ads.value("EnablePistol", true);
    G::Vars.adsEnablePistolDual      = ads.value("EnablePistolDual", true);
    G::Vars.adsEnableDeagle          = ads.value("EnableDeagle", true);
    G::Vars.adsEnableUzi             = ads.value("EnableUzi", true);
    G::Vars.adsEnableMac10           = ads.value("EnableMac10", true);
    G::Vars.adsEnableMP5             = ads.value("EnableMP5", true);
    G::Vars.adsEnablePumpShotgun     = ads.value("EnablePumpShotgun", true);
    G::Vars.adsEnableChromeShotgun   = ads.value("EnableChromeShotgun", true);
    G::Vars.adsEnableAutoShotgun     = ads.value("EnableAutoShotgun", true);
    G::Vars.adsEnableSpas            = ads.value("EnableSpas", true);
    G::Vars.adsEnableM16A1           = ads.value("EnableM16A1", true);
    G::Vars.adsEnableScar            = ads.value("EnableScar", true);
    G::Vars.adsEnableAK47            = ads.value("EnableAK47", true);
    G::Vars.adsEnableSSG552          = ads.value("EnableSSG552", true);
    G::Vars.adsEnableHuntingRifle    = ads.value("EnableHuntingRifle", true);
    G::Vars.adsEnableMilitarySniper  = ads.value("EnableMilitarySniper", true);
    G::Vars.adsEnableScout           = ads.value("EnableScout", true);
    G::Vars.adsEnableAWP             = ads.value("EnableAWP", true);
    G::Vars.adsEnableM60             = ads.value("EnableM60", true);
    G::Vars.adsEnableGrenadeLauncher = ads.value("EnableGrenadeLauncher", true);
    G::Vars.adsEnableMelee          = ads.value("EnableMelee", true);
    // Preserve ADS state on weapon switch
    G::Vars.adsPreserveSwitchMode         = ads.value("PreserveSwitchMode", 0);
    G::Vars.adsPreserveSwitchPistol       = ads.value("PreserveSwitchPistol", true);
    G::Vars.adsPreserveSwitchPistolDual   = ads.value("PreserveSwitchPistolDual", true);
    G::Vars.adsPreserveSwitchDeagle       = ads.value("PreserveSwitchDeagle", true);
    G::Vars.adsPreserveSwitchUzi          = ads.value("PreserveSwitchUzi", true);
    G::Vars.adsPreserveSwitchMac10        = ads.value("PreserveSwitchMac10", true);
    G::Vars.adsPreserveSwitchMP5          = ads.value("PreserveSwitchMP5", true);
    G::Vars.adsPreserveSwitchPumpShotgun  = ads.value("PreserveSwitchPumpShotgun", true);
    G::Vars.adsPreserveSwitchChromeShotgun = ads.value("PreserveSwitchChromeShotgun", true);
    G::Vars.adsPreserveSwitchAutoShotgun  = ads.value("PreserveSwitchAutoShotgun", true);
    G::Vars.adsPreserveSwitchSpas         = ads.value("PreserveSwitchSpas", true);
    G::Vars.adsPreserveSwitchM16A1        = ads.value("PreserveSwitchM16A1", true);
    G::Vars.adsPreserveSwitchScar         = ads.value("PreserveSwitchScar", true);
    G::Vars.adsPreserveSwitchAK47         = ads.value("PreserveSwitchAK47", true);
    G::Vars.adsPreserveSwitchSSG552       = ads.value("PreserveSwitchSSG552", true);
    G::Vars.adsPreserveSwitchHuntingRifle = ads.value("PreserveSwitchHuntingRifle", true);
    G::Vars.adsPreserveSwitchMilitarySniper = ads.value("PreserveSwitchMilitarySniper", true);
    G::Vars.adsPreserveSwitchScout        = ads.value("PreserveSwitchScout", true);
    G::Vars.adsPreserveSwitchAWP          = ads.value("PreserveSwitchAWP", true);
    G::Vars.adsPreserveSwitchM60          = ads.value("PreserveSwitchM60", true);
    G::Vars.adsPreserveSwitchGrenadeLauncher = ads.value("PreserveSwitchGrenadeLauncher", true);
    const bool legacyMeleePreserve = ads.value("PreserveSwitchMelee", true);
    G::Vars.adsPreserveSwitchMelee        = legacyMeleePreserve;
    G::Vars.adsPreserveSwitchMeleeBat    = ads.value("PreserveSwitchMeleeBat", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeCricketbat = ads.value("PreserveSwitchMeleeCricketbat", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeCrowbar = ads.value("PreserveSwitchMeleeCrowbar", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeGuitar = ads.value("PreserveSwitchMeleeGuitar", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeFireaxe = ads.value("PreserveSwitchMeleeFireaxe", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleePan = ads.value("PreserveSwitchMeleePan", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeGolfclub = ads.value("PreserveSwitchMeleeGolfclub", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeKatana = ads.value("PreserveSwitchMeleeKatana", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeKnife = ads.value("PreserveSwitchMeleeKnife", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeMachete = ads.value("PreserveSwitchMeleeMachete", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleePitchfork = ads.value("PreserveSwitchMeleePitchfork", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeShield = ads.value("PreserveSwitchMeleeShield", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeShovel = ads.value("PreserveSwitchMeleeShovel", legacyMeleePreserve);
    G::Vars.adsPreserveSwitchMeleeTonfa = ads.value("PreserveSwitchMeleeTonfa", legacyMeleePreserve);
    AdsScopeRT.LoadZoomConfig(doc);
}

void AdsSupport::SaveConfig(nlohmann::json& doc) const {
    doc["AdsSupport"]["EnableAdsSupport"]      = G::Vars.enableAdsSupport;
    // Diagnostic log switches (AdsLog/ModeCLog/ScopeLog) and
    // ScopeRenderTargetSize are READ-ONLY semi-hidden knobs: they are consumed
    // from FeatureConfig.json at load time and are never written back here, so
    // user-added keys survive every save.
    doc["AdsSupport"]["DisableFireDuringTransition"] = G::Vars.adsDisableFireDuringTransition;
    doc["AdsSupport"]["EmptyReload"]                 = G::Vars.adsEmptyReload;
    doc["AdsSupport"]["DisableMiddleMouseToggle"]    = G::Vars.adsDisableMiddleMouseToggle;
    doc["AdsSupport"]["adsDisableUseToggle"]         = G::Vars.adsDisableUseToggle;
    doc["AdsSupport"]["HoldAdsMode"]                 = G::Vars.adsHoldMode;
    doc["AdsSupport"].erase("HoldToAim");
    doc["AdsSupport"]["HoldPistol"]                  = G::Vars.adsHoldPistol;
    doc["AdsSupport"]["HoldPistolDual"]              = G::Vars.adsHoldPistolDual;
    doc["AdsSupport"]["HoldDeagle"]                  = G::Vars.adsHoldDeagle;
    doc["AdsSupport"]["HoldUzi"]                     = G::Vars.adsHoldUzi;
    doc["AdsSupport"]["HoldMac10"]                   = G::Vars.adsHoldMac10;
    doc["AdsSupport"]["HoldMP5"]                     = G::Vars.adsHoldMP5;
    doc["AdsSupport"]["HoldPumpShotgun"]             = G::Vars.adsHoldPumpShotgun;
    doc["AdsSupport"]["HoldChromeShotgun"]           = G::Vars.adsHoldChromeShotgun;
    doc["AdsSupport"]["HoldAutoShotgun"]             = G::Vars.adsHoldAutoShotgun;
    doc["AdsSupport"]["HoldSpas"]                    = G::Vars.adsHoldSpas;
    doc["AdsSupport"]["HoldM16A1"]                   = G::Vars.adsHoldM16A1;
    doc["AdsSupport"]["HoldScar"]                    = G::Vars.adsHoldScar;
    doc["AdsSupport"]["HoldAK47"]                    = G::Vars.adsHoldAK47;
    doc["AdsSupport"]["HoldSSG552"]                  = G::Vars.adsHoldSSG552;
    doc["AdsSupport"]["HoldHuntingRifle"]            = G::Vars.adsHoldHuntingRifle;
    doc["AdsSupport"]["HoldMilitarySniper"]          = G::Vars.adsHoldMilitarySniper;
    doc["AdsSupport"]["HoldScout"]                   = G::Vars.adsHoldScout;
    doc["AdsSupport"]["HoldAWP"]                     = G::Vars.adsHoldAWP;
    doc["AdsSupport"]["HoldM60"]                     = G::Vars.adsHoldM60;
    doc["AdsSupport"]["HoldGrenadeLauncher"]         = G::Vars.adsHoldGrenadeLauncher;
    doc["AdsSupport"]["ScopeRenderTarget"]           = G::Vars.adsScopeRenderTarget;
    doc["AdsSupport"]["ScopeCompatibility"]          = G::Vars.adsScopeCompatibility;
    doc["AdsSupport"]["ScopeZoomMin"]                = G::Vars.adsScopeZoomMin;
    doc["AdsSupport"]["ScopeZoomMax"]                = G::Vars.adsScopeZoomMax;
    doc["AdsSupport"]["ScopeZoomStep"]               = G::Vars.adsScopeZoomStep;
    doc["AdsSupport"]["ScopeZoomDefault"]            = G::Vars.adsScopeZoomDefault;
    doc["AdsSupport"]["ScopeWheelZoom"]              = G::Vars.adsScopeWheelZoom;
    doc["AdsSupport"].erase("ScopeSaveZoom");
    doc["AdsSupport"].erase("ScopeSavedZoom");
    doc["AdsSupport"]["ScopeRenderEveryNFrames"]     = G::Vars.adsScopeRenderEveryNFrames;
    doc["AdsSupport"]["AdsHideCrosshairMode"]        = G::Vars.adsHideCrosshairMode;
    // Per-weapon crosshair hide toggles
    doc["AdsSupport"]["HideCrosshairPistol"]         = G::Vars.adsHideCrosshairPistol;
    doc["AdsSupport"]["HideCrosshairUzi"]            = G::Vars.adsHideCrosshairUzi;
    doc["AdsSupport"]["HideCrosshairPumpShotgun"]    = G::Vars.adsHideCrosshairPumpShotgun;
    doc["AdsSupport"]["HideCrosshairAutoShotgun"]    = G::Vars.adsHideCrosshairAutoShotgun;
    doc["AdsSupport"]["HideCrosshairM16A1"]          = G::Vars.adsHideCrosshairM16A1;
    doc["AdsSupport"]["HideCrosshairHuntingRifle"]   = G::Vars.adsHideCrosshairHuntingRifle;
    doc["AdsSupport"]["HideCrosshairMac10"]          = G::Vars.adsHideCrosshairMac10;
    doc["AdsSupport"]["HideCrosshairChromeShotgun"]  = G::Vars.adsHideCrosshairChromeShotgun;
    doc["AdsSupport"]["HideCrosshairScar"]           = G::Vars.adsHideCrosshairScar;
    doc["AdsSupport"]["HideCrosshairMilitarySniper"] = G::Vars.adsHideCrosshairMilitarySniper;
    doc["AdsSupport"]["HideCrosshairSpas"]           = G::Vars.adsHideCrosshairSpas;
    doc["AdsSupport"]["HideCrosshairGrenadeLauncher"] = G::Vars.adsHideCrosshairGrenadeLauncher;
    doc["AdsSupport"]["HideCrosshairAK47"]           = G::Vars.adsHideCrosshairAK47;
    doc["AdsSupport"]["HideCrosshairDeagle"]         = G::Vars.adsHideCrosshairDeagle;
    doc["AdsSupport"]["HideCrosshairMP5"]            = G::Vars.adsHideCrosshairMP5;
    doc["AdsSupport"]["HideCrosshairSSG552"]         = G::Vars.adsHideCrosshairSSG552;
    doc["AdsSupport"]["HideCrosshairAWP"]            = G::Vars.adsHideCrosshairAWP;
    doc["AdsSupport"]["HideCrosshairScout"]          = G::Vars.adsHideCrosshairScout;
    doc["AdsSupport"]["HideCrosshairM60"]            = G::Vars.adsHideCrosshairM60;
    doc["AdsSupport"]["HideCrosshairPistolDual"]     = G::Vars.adsHideCrosshairPistolDual;
    // Scope settings
    doc["AdsSupport"]["ScopeMilitarySniper"]   = G::Vars.adsScopeMilitarySniper;
    doc["AdsSupport"]["ScopeHuntingRifle"]     = G::Vars.adsScopeHuntingRifle;
    doc["AdsSupport"]["ScopeSSG552"]           = G::Vars.adsScopeSSG552;
    doc["AdsSupport"]["ScopeAWP"]              = G::Vars.adsScopeAWP;
    doc["AdsSupport"]["ScopeScout"]            = G::Vars.adsScopeScout;
    // Per-weapon ADS enable toggles
    doc["AdsSupport"]["EnablePistol"]          = G::Vars.adsEnablePistol;
    doc["AdsSupport"]["EnablePistolDual"]      = G::Vars.adsEnablePistolDual;
    doc["AdsSupport"]["EnableDeagle"]          = G::Vars.adsEnableDeagle;
    doc["AdsSupport"]["EnableUzi"]             = G::Vars.adsEnableUzi;
    doc["AdsSupport"]["EnableMac10"]           = G::Vars.adsEnableMac10;
    doc["AdsSupport"]["EnableMP5"]             = G::Vars.adsEnableMP5;
    doc["AdsSupport"]["EnablePumpShotgun"]     = G::Vars.adsEnablePumpShotgun;
    doc["AdsSupport"]["EnableChromeShotgun"]   = G::Vars.adsEnableChromeShotgun;
    doc["AdsSupport"]["EnableAutoShotgun"]     = G::Vars.adsEnableAutoShotgun;
    doc["AdsSupport"]["EnableSpas"]            = G::Vars.adsEnableSpas;
    doc["AdsSupport"]["EnableM16A1"]           = G::Vars.adsEnableM16A1;
    doc["AdsSupport"]["EnableScar"]            = G::Vars.adsEnableScar;
    doc["AdsSupport"]["EnableAK47"]            = G::Vars.adsEnableAK47;
    doc["AdsSupport"]["EnableSSG552"]          = G::Vars.adsEnableSSG552;
    doc["AdsSupport"]["EnableHuntingRifle"]    = G::Vars.adsEnableHuntingRifle;
    doc["AdsSupport"]["EnableMilitarySniper"]  = G::Vars.adsEnableMilitarySniper;
    doc["AdsSupport"]["EnableScout"]           = G::Vars.adsEnableScout;
    doc["AdsSupport"]["EnableAWP"]             = G::Vars.adsEnableAWP;
    doc["AdsSupport"]["EnableM60"]             = G::Vars.adsEnableM60;
    doc["AdsSupport"]["EnableGrenadeLauncher"] = G::Vars.adsEnableGrenadeLauncher;
    doc["AdsSupport"]["EnableMelee"]          = G::Vars.adsEnableMelee;
    // Preserve ADS state on weapon switch
    doc["AdsSupport"]["PreserveSwitchMode"]         = G::Vars.adsPreserveSwitchMode;
    doc["AdsSupport"]["PreserveSwitchPistol"]       = G::Vars.adsPreserveSwitchPistol;
    doc["AdsSupport"]["PreserveSwitchPistolDual"]   = G::Vars.adsPreserveSwitchPistolDual;
    doc["AdsSupport"]["PreserveSwitchDeagle"]       = G::Vars.adsPreserveSwitchDeagle;
    doc["AdsSupport"]["PreserveSwitchUzi"]          = G::Vars.adsPreserveSwitchUzi;
    doc["AdsSupport"]["PreserveSwitchMac10"]        = G::Vars.adsPreserveSwitchMac10;
    doc["AdsSupport"]["PreserveSwitchMP5"]          = G::Vars.adsPreserveSwitchMP5;
    doc["AdsSupport"]["PreserveSwitchPumpShotgun"]  = G::Vars.adsPreserveSwitchPumpShotgun;
    doc["AdsSupport"]["PreserveSwitchChromeShotgun"] = G::Vars.adsPreserveSwitchChromeShotgun;
    doc["AdsSupport"]["PreserveSwitchAutoShotgun"]  = G::Vars.adsPreserveSwitchAutoShotgun;
    doc["AdsSupport"]["PreserveSwitchSpas"]         = G::Vars.adsPreserveSwitchSpas;
    doc["AdsSupport"]["PreserveSwitchM16A1"]        = G::Vars.adsPreserveSwitchM16A1;
    doc["AdsSupport"]["PreserveSwitchScar"]         = G::Vars.adsPreserveSwitchScar;
    doc["AdsSupport"]["PreserveSwitchAK47"]         = G::Vars.adsPreserveSwitchAK47;
    doc["AdsSupport"]["PreserveSwitchSSG552"]       = G::Vars.adsPreserveSwitchSSG552;
    doc["AdsSupport"]["PreserveSwitchHuntingRifle"] = G::Vars.adsPreserveSwitchHuntingRifle;
    doc["AdsSupport"]["PreserveSwitchMilitarySniper"] = G::Vars.adsPreserveSwitchMilitarySniper;
    doc["AdsSupport"]["PreserveSwitchScout"]        = G::Vars.adsPreserveSwitchScout;
    doc["AdsSupport"]["PreserveSwitchAWP"]          = G::Vars.adsPreserveSwitchAWP;
    doc["AdsSupport"]["PreserveSwitchM60"]          = G::Vars.adsPreserveSwitchM60;
    doc["AdsSupport"]["PreserveSwitchGrenadeLauncher"] = G::Vars.adsPreserveSwitchGrenadeLauncher;
    // Keep the legacy aggregate key for backwards compatibility; new configs
    // use one setting per supported melee weapon.
    doc["AdsSupport"]["PreserveSwitchMelee"]          = G::Vars.adsPreserveSwitchMelee;
    doc["AdsSupport"]["PreserveSwitchMeleeBat"]      = G::Vars.adsPreserveSwitchMeleeBat;
    doc["AdsSupport"]["PreserveSwitchMeleeCricketbat"] = G::Vars.adsPreserveSwitchMeleeCricketbat;
    doc["AdsSupport"]["PreserveSwitchMeleeCrowbar"]  = G::Vars.adsPreserveSwitchMeleeCrowbar;
    doc["AdsSupport"]["PreserveSwitchMeleeGuitar"]   = G::Vars.adsPreserveSwitchMeleeGuitar;
    doc["AdsSupport"]["PreserveSwitchMeleeFireaxe"]  = G::Vars.adsPreserveSwitchMeleeFireaxe;
    doc["AdsSupport"]["PreserveSwitchMeleePan"]      = G::Vars.adsPreserveSwitchMeleePan;
    doc["AdsSupport"]["PreserveSwitchMeleeGolfclub"] = G::Vars.adsPreserveSwitchMeleeGolfclub;
    doc["AdsSupport"]["PreserveSwitchMeleeKatana"]   = G::Vars.adsPreserveSwitchMeleeKatana;
    doc["AdsSupport"]["PreserveSwitchMeleeKnife"]    = G::Vars.adsPreserveSwitchMeleeKnife;
    doc["AdsSupport"]["PreserveSwitchMeleeMachete"]  = G::Vars.adsPreserveSwitchMeleeMachete;
    doc["AdsSupport"]["PreserveSwitchMeleePitchfork"] = G::Vars.adsPreserveSwitchMeleePitchfork;
    doc["AdsSupport"]["PreserveSwitchMeleeShield"]   = G::Vars.adsPreserveSwitchMeleeShield;
    doc["AdsSupport"]["PreserveSwitchMeleeShovel"]   = G::Vars.adsPreserveSwitchMeleeShovel;
    doc["AdsSupport"]["PreserveSwitchMeleeTonfa"]    = G::Vars.adsPreserveSwitchMeleeTonfa;
    AdsScopeRT.SaveZoomConfig(doc);
}

bool AdsSupport::ShouldHideCrosshair() const {
    // Only hide crosshair when in actual ADS state, not in normal MIXED (ADS_NONE + m_isMixed)
    if (!IsAdsActive()) return false;

    int mode = G::Vars.adsHideCrosshairMode;
    if (mode == 0) return false;   // 全局关
    if (mode == 1) return true;    // 全局开

    // mode == 2: 自定义 per-weapon — get current weapon dynamically via GetActiveWeapon()
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return false;
    if (!I::ClientEntityList) return false;
    auto* pLocalEntity = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer());
    if (!pLocalEntity) return false;
    C_TerrorPlayer* pLocal = pLocalEntity->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return false;
    auto* pActiveWeapon = pLocal->GetActiveWeapon();
    if (!pActiveWeapon) return false;
    C_TerrorWeapon* weapon = pActiveWeapon->As<C_TerrorWeapon*>();
    if (!weapon) return false;

    int weaponId = weapon->GetWeaponID();
    if (weaponId == WEAPON_PISTOL && weapon->IsDualWielding()) weaponId = NECOLA_WEAPON_PISTOL_DUAL;

    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:           return G::Vars.adsHideCrosshairPistol;
        case NECOLA_WEAPON_UZI:              return G::Vars.adsHideCrosshairUzi;
        case NECOLA_WEAPON_PUMP_SHOTGUN:     return G::Vars.adsHideCrosshairPumpShotgun;
        case NECOLA_WEAPON_AUTO_SHOTGUN:     return G::Vars.adsHideCrosshairAutoShotgun;
        case NECOLA_WEAPON_M16A1:            return G::Vars.adsHideCrosshairM16A1;
        case NECOLA_WEAPON_HUNTING_RIFLE:    return G::Vars.adsHideCrosshairHuntingRifle;
        case NECOLA_WEAPON_MAC10:            return G::Vars.adsHideCrosshairMac10;
        case NECOLA_WEAPON_CHROME_SHOTGUN:   return G::Vars.adsHideCrosshairChromeShotgun;
        case NECOLA_WEAPON_SCAR:             return G::Vars.adsHideCrosshairScar;
        case NECOLA_WEAPON_MILITARY_SNIPER:  return G::Vars.adsHideCrosshairMilitarySniper;
        case NECOLA_WEAPON_SPAS:             return G::Vars.adsHideCrosshairSpas;
        case NECOLA_WEAPON_GRENADE_LAUNCHER: return G::Vars.adsHideCrosshairGrenadeLauncher;
        case NECOLA_WEAPON_AK47:             return G::Vars.adsHideCrosshairAK47;
        case NECOLA_WEAPON_DEAGLE:           return G::Vars.adsHideCrosshairDeagle;
        case NECOLA_WEAPON_MP5:              return G::Vars.adsHideCrosshairMP5;
        case NECOLA_WEAPON_SSG552:           return G::Vars.adsHideCrosshairSSG552;
        case NECOLA_WEAPON_AWP:              return G::Vars.adsHideCrosshairAWP;
        case NECOLA_WEAPON_SCOUT:            return G::Vars.adsHideCrosshairScout;
        case NECOLA_WEAPON_M60:              return G::Vars.adsHideCrosshairM60;
        case NECOLA_WEAPON_PISTOL_DUAL:      return G::Vars.adsHideCrosshairPistolDual;
        default: return false;
    }
}


void AdsSupport::ClearCache()  {
    ResetModeCImmediate();
    ClearPendingPreservedAdsRestore();
    AdsScopeRT.OnLevelShutdown();
    m_holdAdsKeyDown = false;
    m_holdAdsEngaged = false;
    m_holdAdsKeyNum = -1;
    m_holdAdsWeaponEntIndex = -1;
    m_cachedWeaponEntIdx = -1;
    m_cachedWeaponId = -1;
    m_cachedIsDualPistol = false;
    m_cachedViewModelModelIndex = -1;
    m_adsAnimationCacheInvalidated = false;
    m_hasAds1 = false;
    m_hasAds2 = false;
    m_hasAds3 = false;
    m_hasAds4 = false;
    m_hasMixedNormal = false;
    m_hasMixedAds1 = false;
    m_hasMixedAds2 = false;
    m_hasMixedAds3 = false;
    m_hasMixedAds4 = false;
}


} // namespace F
