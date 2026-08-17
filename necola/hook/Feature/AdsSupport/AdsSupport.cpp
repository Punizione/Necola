#include "AdsSupport.h"
#include "../../Vars.h"
#include "../SequenceModify/SequenceModify.h"
#include "../ModPolymorphism/ModPolymorphism.h"
#include "../BodygroupFix/BodygroupFix.h"
#include "../../../sdk/utils/FeatureConfigManager.h"
#include <spdlog/spdlog.h>
#include <unordered_map>

namespace F {

static constexpr float ADS_TRANSITION_DURATION = 0.4f;
static constexpr float MIXED_TRANSITION_DURATION = 0.4f;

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
        return pAnim->SelectWeightedSequenceOffset(activity);
    }

    // For Necola custom activities, use direct model data activity name string matching.
    // This bypasses the engine's CActivityToSequenceMapping cache which doesn't contain
    // custom activities, especially on dedicated servers where the client-side Activity
    // registry is separate from the server's and custom activities are not registered.
    const char* actName = GetNecolaActivityName(activity);
    if (!actName) return -1;

    return pAnim->LookupFirstSequenceByActivityName(actName);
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
        if (seq != -1) return seq;
        seq = pAnim->SelectWeightedSequenceOffset(activity);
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

void AdsSupport::Init() {
    m_adsState = ADS_NONE;
    m_isMixed = false;
    m_isAdsTransitioning = false;
    m_isMixedTransitioning = false;
    m_adsTransitionEndTime = 0.0f;
    m_mixedTransitionEndTime = 0.0f;
    m_cachedWeaponEntIdx = -1;
    m_cachedWeaponId = -1;
    m_cachedIsDualPistol = false;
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
    if (G::Vars.adsLog) spdlog::info("[ADS] Init: state reset to ADS_NONE");
}

bool AdsSupport::IsDualPistolCheck(C_TerrorWeapon* weapon) const {
    return weapon && weapon->GetWeaponID() == WEAPON_PISTOL && weapon->IsDualWielding();
}

int AdsSupport::GetNormalizedWeaponId(C_TerrorWeapon* weapon) const {
    if (!weapon) return -1;
    int id = weapon->GetWeaponID();
    if (id == WEAPON_PISTOL && weapon->IsDualWielding()) return NECOLA_WEAPON_PISTOL_DUAL;
    return id;
}

void AdsSupport::OnZoomPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnZoomPressed");

    if (!G::Vars.enableAdsSupport) return;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) {
        if (m_adsState != ADS_NONE) SilentExitADS();
        return;
    }

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // CanAttackFull + CanPrimaryAttack check
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return;

    int weaponId = GetNormalizedWeaponId(weapon);

    // Per-weapon ADS enable check
    if (!IsWeaponAdsEnabled(weaponId)) return;

    // 原生瞄准镜武器处理：根据scope mode决定行为
    if (IsNativeScopeWeapon(weaponId)) {
        int mode = GetScopeMode(weaponId);
        if (mode == SCOPE_DISABLED) {
            // 关闭：不启用ADS，允许原生zoom通过
            return;
        } else if (mode == SCOPE_MIXED) {
            // 混合：+zoom使用原生瞄准镜，ADS通过necola_ads
            return;
        }
        // mode == SCOPE_ADS_ONLY: 继续执行ADS逻辑（原生zoom在IN_KeyEvent中被拦截）
    }

    PerformAdsToggle();
}

void AdsSupport::OnNecolaAdsPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnNecolaAdsPressed");

    if (!G::Vars.enableAdsSupport) return;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // CanAttackFull + CanPrimaryAttack check
    if (!pLocal->CanAttackFull() || !weapon->CanPrimaryAttack()) return;

    // Check scope mode: DISABLED means no ADS on this weapon
    int weaponId = GetNormalizedWeaponId(weapon);

    // Per-weapon ADS enable check
    if (!IsWeaponAdsEnabled(weaponId)) return;

    if (IsNativeScopeWeapon(weaponId) && GetScopeMode(weaponId) == SCOPE_DISABLED) {
        return;
    }

    PerformAdsToggle();
}

void AdsSupport::OnMixedPressed() {
    if (G::Vars.adsLog) spdlog::info("[ADS] OnMixedPressed");

    if (!G::Vars.enableAdsSupport) return;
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
            switch (prevAds) {
                case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_IDLE_TO_MIXED_IDLE; break;
                case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_IDLE_TO_MIXED_IDLE; break;
                case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_IDLE_TO_MIXED_IDLE; break;
                case ADS_LEVEL4: transAct = ACT_FOURTH_VM_IDLE_TO_MIXED_IDLE; break;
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
                switch (curAds) {
                    case ADS_LEVEL1: transAct = ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV; break;
                    case ADS_LEVEL2: transAct = ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV; break;
                    case ADS_LEVEL3: transAct = ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV; break;
                    case ADS_LEVEL4: transAct = ACT_FOURTH_VM_IDLE_TO_MIXED_PREV; break;
                    default: break;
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
                switch (curAds) {
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_LOWERED_TO_NEXT; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_LOWERED_TO_NEXT; break;
                    default: break;
                }
            } else {
                // Backward direction: use back-specific IDLE_TO_MIXED_PREV
                switch (curAds) {
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_IDLE_TO_MIXED_PREV; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_IDLE_TO_MIXED_PREV; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_IDLE_TO_MIXED_PREV; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_IDLE_TO_MIXED_PREV; break;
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
                switch (curAds) {
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT; break;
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
                switch (curAds) {
                    case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_IDLE_TO_PREV; break;
                    case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_IDLE_TO_PREV; break;
                    case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_IDLE_TO_PREV; break;
                    case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_IDLE_TO_PREV; break;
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
            switch (prevAds) {
                case ADS_LEVEL1: transAct = MIXED_ACT_VM_LOWERED_TO_NEXT; break;
                case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_IDLE_TO_LOWERED; break;
                case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_IDLE_TO_LOWERED; break;
                case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_IDLE_TO_LOWERED; break;
                default: break;
            }
        } else if (prevAds != ADS_NONE && !prevMixed) {
            // MIXED0 → ADS-N (forward, exit MIXED)
            // Only reachable when MIXED-N doesn't exist; ADS-N is effectively the next level
            transAct = MIXED_ACT_VM_IDLE_TO_NEXT;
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
                case ADS_LEVEL1: return m_ads1.idleToMixedIdle;
                case ADS_LEVEL2: return m_ads2.idleToMixedIdle;
                case ADS_LEVEL3: return m_ads3.idleToMixedIdle;
                case ADS_LEVEL4: return m_ads4.idleToMixedIdle;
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
                switch (curAds) {
                    case ADS_LEVEL1: return m_ads1.idleToMixedPrev;
                    case ADS_LEVEL2: return m_ads2.idleToMixedPrev;
                    case ADS_LEVEL3: return m_ads3.idleToMixedPrev;
                    case ADS_LEVEL4: return m_ads4.idleToMixedPrev;
                    default: return -1;
                }
            }
        }
    }
    else if (curAds != ADS_NONE && curMixed) {
        if (prevMixed && prevAds != ADS_NONE) {
            if (prevAds > curAds) {
                switch (curAds) {
                    case ADS_LEVEL1: return m_mixedAds1.loweredToNext;
                    case ADS_LEVEL2: return m_mixedAds2.loweredToNext;
                    case ADS_LEVEL3: return m_mixedAds3.loweredToNext;
                    case ADS_LEVEL4: return m_mixedAds4.loweredToNext;
                    default: return -1;
                }
            } else {
                switch (curAds) {
                    case ADS_LEVEL1: return m_mixedAds1.idleToMixedPrev;
                    case ADS_LEVEL2: return m_mixedAds2.idleToMixedPrev;
                    case ADS_LEVEL3: return m_mixedAds3.idleToMixedPrev;
                    case ADS_LEVEL4: return m_mixedAds4.idleToMixedPrev;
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
                    case ADS_LEVEL1: return m_mixedAds1.idleToNext;
                    case ADS_LEVEL2: return m_mixedAds2.idleToNext;
                    case ADS_LEVEL3: return m_mixedAds3.idleToNext;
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
                    case ADS_LEVEL1: return m_mixedAds1.idleToPrev;
                    case ADS_LEVEL2: return m_mixedAds2.idleToPrev;
                    case ADS_LEVEL3: return m_mixedAds3.idleToPrev;
                    case ADS_LEVEL4: return m_mixedAds4.idleToPrev;
                    default: return -1;
                }
            }
        }
    }
    else if (curAds == ADS_NONE && curMixed) {
        if (prevAds != ADS_NONE && prevMixed) {
            switch (prevAds) {
                case ADS_LEVEL1: return m_mixedNormal.loweredToNext;
                case ADS_LEVEL2: return m_mixedAds2.enterFromMixedNormal;
                case ADS_LEVEL3: return m_mixedAds3.enterFromMixedNormal;
                case ADS_LEVEL4: return m_mixedAds4.enterFromMixedNormal;
                default: return -1;
            }
        } else if (prevAds != ADS_NONE && !prevMixed) {
            return m_mixedNormal.idleToNext;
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
    if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsBack: SendActivityAnim({}) for ({},{})->({},{})",
        transAct, (int)curAds, curMixed, (int)prevAds, prevMixed);

    // Swap states: current becomes prev, prev becomes current
    m_prevAdsState = curAds;
    m_prevIsMixed = curMixed;
    m_adsState = prevAds;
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

void AdsSupport::PerformAdsToggle() {
    // Block ADS toggle during active transition (either ADS or MIXED)
    if (m_isAdsTransitioning || m_isMixedTransitioning) {
        if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: blocked by transition (ads={} mixed={})", m_isAdsTransitioning, m_isMixedTransitioning);
        return;
    }

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) {
        if (m_adsState != ADS_NONE) SilentExitADS();
        return;
    }

    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
    if (!viewModel) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;

    // 武器变更检测及动画缓存
    int weaponEntIdx = weapon->entindex();
    bool isDual = IsDualPistolCheck(weapon);

    if (weaponEntIdx != m_cachedWeaponEntIdx || isDual != m_cachedIsDualPistol) {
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
        m_cachedWeaponId = weapon->GetWeaponID();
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

    if (G::Vars.adsLog) spdlog::info("[ADS] PerformAdsToggle: transition {}→{}", (int)m_adsState, (int)nextState);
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

    if (weaponEntIdx != m_cachedWeaponEntIdx || isDual != m_cachedIsDualPistol) {
        if (m_adsState != ADS_NONE) {
            SavePreservedAdsForCachedWeapon();
            SilentExitADS();
        }
        if (m_isMixed) SilentExitMixed();
        m_cachedWeaponEntIdx = weaponEntIdx;
        m_cachedWeaponId = weapon->GetWeaponID();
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
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: exit MIXED SendActivityAnim({})", transAct);
        }
        m_isMixed = false;
        m_isMixedTransitioning = true;
        m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;

        // Restore layer sequence on MIXED exit (similar to ADS exit)
        RestoreNormalLayerSequence(viewModel);

        if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: MIXED now=false");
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
            if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: enter MIXED SendActivityAnim({})", transAct);
        }
        m_isMixed = true;
        m_isMixedTransitioning = true;
        m_mixedTransitionEndTime = I::GlobalVars->curtime + MIXED_TRANSITION_DURATION;

        if (G::Vars.adsLog) spdlog::info("[ADS] PerformMixedToggle: MIXED now=true");
    }
}

void AdsSupport::SetStateWithTransition(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon, AdsState from, AdsState to) {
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
            // Current has MIXED but target doesn't → IDLE_TO_NEXT (exit MIXED)
            switch (from) {
                case ADS_NONE:   transAct = MIXED_ACT_VM_IDLE_TO_NEXT; break;
                case ADS_LEVEL1: transAct = MIXED_ACT_PRIMARY_VM_IDLE_TO_NEXT; break;
                case ADS_LEVEL2: transAct = MIXED_ACT_SECONDARY_VM_IDLE_TO_NEXT; break;
                case ADS_LEVEL3: transAct = MIXED_ACT_TERTIARY_VM_IDLE_TO_NEXT; break;
                case ADS_LEVEL4: transAct = MIXED_ACT_FOURTH_VM_IDLE_TO_NEXT; break;
                default: break;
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

    if (G::Vars.adsLog) spdlog::info("[ADS] SetStateWithTransition: state now={}", (int)m_adsState);
}

void AdsSupport::ForceExitADS() {
    if (m_adsState == ADS_NONE && !m_isMixed) return;
    if (G::Vars.adsLog) spdlog::info("[ADS] ForceExitADS: from level={} mixed={}", (int)m_adsState, m_isMixed);

    if (m_isMixed) SilentExitMixed();

    if (m_adsState == ADS_NONE) return;

    if (I::EngineClient && I::EngineClient->IsConnected() && I::EngineClient->IsInGame()) {
        C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
        if (pLocal && !pLocal->deadflag()) {
            C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();
            C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
            if (viewModel && weapon) {
                SetStateWithTransition(viewModel, weapon, m_adsState, ADS_NONE);
                return;
            }
        }
    }
    m_adsState = ADS_NONE;
}

void AdsSupport::SilentExitADS() {
    if (G::Vars.adsLog) spdlog::info("[ADS] SilentExitADS: from level={}", (int)m_adsState);

    // Save current state as prev so necola_ads_back can return after silent exit
    m_prevAdsState = m_adsState;
    m_prevIsMixed = m_isMixed;
    m_hasPrevState = true;

    m_adsState = ADS_NONE;
    m_isAdsTransitioning = false;
    m_hasCachedMuzzle = false;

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
    m_hasCachedMuzzle = false;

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

void AdsSupport::FrameUpdate() {
    // 每帧重置枪口缓存，仅在ADS激活且成功读取附件时置true
    m_hasCachedMuzzle = false;

    // Clear expired transition flags
    if (m_isAdsTransitioning && I::GlobalVars->curtime >= m_adsTransitionEndTime) {
        m_isAdsTransitioning = false;
    }
    if (m_isMixedTransitioning && I::GlobalVars->curtime >= m_mixedTransitionEndTime) {
        m_isMixedTransitioning = false;
    }

    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;

    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;

    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    C_BaseViewModel* viewModel = pLocal->m_hViewModel()->As<C_BaseViewModel*>();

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

        if (doExit) SilentExitADS();
    }
    if (!viewModel) return;

    // 非ADS/MIXED状态（含刚退出ADS/MIXED后）：写入常态IDLE到viewmodel和weapon，
    // 刷新骨骼缓存以确保GetAttachment("attach_muzzle")返回正确的枪口位置
    // （用于弹道粒子起始点），并确保退出ADS/MIXED后m_nSequence立即恢复常态。
    if (m_adsState == ADS_NONE && !m_isMixed) {
        C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
        if (pAnim) {
            int idleSeq = LookupSequenceForActivity(pAnim, ACT_VM_IDLE);
            if(weapon && weapon->GetWeaponID() == WEAPON_HUNTING_RIFLE) {
                idleSeq = LookupSequenceForActivity(pAnim, ACT_VM_IDLE_SNIPER);
            }
            if (idleSeq != -1) {
                viewModel->m_nSequence() = idleSeq;
            }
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
        }
    } else {
        targetIdleSeq = GetAdsIdleSeq();
    }

    if (targetIdleSeq != -1 && viewModel->m_nSequence() != targetIdleSeq) {
        viewModel->m_nSequence() = targetIdleSeq;
    }
}

int AdsSupport::GetAdsIdleSeq() const {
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
        m_hasMixedNormal = false;
        m_hasMixedAds1 = false;
        m_hasMixedAds2 = false;
        m_hasMixedAds3 = false;
        m_hasMixedAds4 = false;
        return;
    }
    C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
    if (!pAnim) {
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
}

// Helper macro to avoid repetition in GetAdsRemappedActivity
#define REMAP_COMMON_ACTIVITIES(PREFIX) \
    case ACT_VM_IDLE:                   result = PREFIX##_VM_IDLE; break; \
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
        case NECOLA_WEAPON_MELEE:            return G::Vars.adsEnableMelee;
        case NECOLA_WEAPON_CHAINSAW:         return G::Vars.adsEnableMelee;
        default: return true; // unknown weapons default to enabled
    }
}

bool AdsSupport::IsPrimarySlotWeapon(int weaponId) const {
    // Secondary slot: pistols / dual pistols / melee / chainsaw.
    switch (weaponId) {
        case NECOLA_WEAPON_PISTOL:
        case NECOLA_WEAPON_PISTOL_DUAL:
        case NECOLA_WEAPON_DEAGLE:
        case NECOLA_WEAPON_MELEE:
        case NECOLA_WEAPON_CHAINSAW:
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

// Save the CURRENT ADS state to the preserve slot of the CURRENT active weapon.
void AdsSupport::UpdatePreserveSlotForCurrentWeapon() {
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return;
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return;
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return;
    int weaponId = GetNormalizedWeaponId(weapon);
    PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    slot.adsState = m_adsState;
    slot.isMixed = m_isMixed;
    slot.weaponType = weaponId;
    slot.weaponEntIdx = weapon->entindex();
}

// Save the CURRENT ADS state to the preserve slot of the CACHED (ADS-active) weapon.
// Called BEFORE SilentExitADS in weapon-change paths so the state that was active on
// the weapon being left is recorded for restore on switch-back.
void AdsSupport::SavePreservedAdsForCachedWeapon() {
    if (m_cachedWeaponEntIdx < 0) return;
    int weaponId = m_cachedWeaponId;
    if (weaponId == WEAPON_PISTOL && m_cachedIsDualPistol) weaponId = NECOLA_WEAPON_PISTOL_DUAL;
    if (weaponId < 0) return;
    PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    slot.adsState = m_adsState;
    slot.isMixed = m_isMixed;
    slot.weaponType = weaponId;
    slot.weaponEntIdx = m_cachedWeaponEntIdx;
    if (G::Vars.adsLog) spdlog::info("[ADS] PreserveSave: weapon={} ent={} level={} mixed={}", weaponId, m_cachedWeaponEntIdx, (int)m_adsState, m_isMixed);
}


bool AdsSupport::IsPreserveAdsEnabledForWeapon(int weaponId) const {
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
        case NECOLA_WEAPON_MELEE:            return G::Vars.adsPreserveSwitchMelee;
        case NECOLA_WEAPON_CHAINSAW:         return G::Vars.adsPreserveSwitchMelee;
        default: return false; // unknown weapons (throwables etc.) don't preserve
    }
}

// Restore the preserved ADS state when a deploy/draw server activity is received for
// the current weapon.  Returns the ADS-remapped sequence to apply, or -1 when no
// restore should happen (feature disabled / slot mismatch / no ADS animation found).
// When no ADS animation exists for the weapon model, the ADS state is NOT written.
int AdsSupport::TryRestorePreservedAdsOnDeploy(C_BaseViewModel* viewModel, int serverAct) {
    if (!G::Vars.enableAdsSupport) return -1;
    // Already ADS/MIXED active: nothing to restore.
    if (m_adsState != ADS_NONE || m_isMixed) return -1;
    // Only deploy/draw activities trigger a restore.
    if (!G::Util.IsDeployActivity(serverAct) && serverAct != ACT_VM_DRAW) return -1;
    if (!viewModel) return -1;
    if (!I::EngineClient || !I::EngineClient->IsConnected() || !I::EngineClient->IsInGame()) return -1;
    C_TerrorPlayer* pLocal = I::ClientEntityList->GetClientEntity(I::EngineClient->GetLocalPlayer())->As<C_TerrorPlayer*>();
    if (!pLocal || pLocal->deadflag()) return -1;
    C_TerrorWeapon* weapon = pLocal->GetActiveWeapon()->As<C_TerrorWeapon*>();
    if (!weapon) return -1;

    int weaponId = GetNormalizedWeaponId(weapon);
    if (!IsPreserveAdsEnabledForWeapon(weaponId)) return -1;

    PreserveSlot& slot = GetPreserveSlotForWeaponId(weaponId);
    if (slot.weaponType != weaponId || slot.weaponEntIdx != weapon->entindex()) return -1;
    if (slot.adsState == ADS_NONE) return -1; // nothing to preserve at normal state

    C_BaseAnimating* pAnim = viewModel->GetBaseAnimating();
    if (!pAnim) return -1;

    // Temporarily adopt the stored state so GetAdsRemappedActivity resolves the
    // deploy/draw activity to the ADS draw for the restored level.
    AdsState savedState = m_adsState;
    bool savedMixed = m_isMixed;
    m_adsState = slot.adsState;
    m_isMixed = slot.isMixed;

    int seq = -1;
    // 1) Direct mapping: Deploy/DRAW -> ADS draw (PREFIX##_VM_DRAW).
    int adsAct = GetAdsRemappedActivity(serverAct);
    if (adsAct != -1) seq = LookupRandomSequenceForActivity(pAnim, adsAct);

    // 2) Fallback: normal-state -> ADS-state mapping (ADS idle).
    if (seq == -1) {
        int idleAct = GetAdsRemappedActivity(ACT_VM_IDLE);
        if (idleAct != -1) seq = LookupRandomSequenceForActivity(pAnim, idleAct);
    }

    if (seq == -1) {
        // No usable ADS animation: do NOT write the ADS state.
        m_adsState = savedState;
        m_isMixed = savedMixed;
        if (G::Vars.adsLog) spdlog::info("[ADS] PreserveRestore: no ADS anim for act={}, skip restore", serverAct);
        return -1;
    }

    // Commit restore: track the new weapon and re-cache ADS/MIXED animations.
    // Sync the viewmodel to the active weapon's ModPoly _ncl variant first so the
    // sequence lookups and caches run against the correct model.
    if (G::Vars.enableModelPolymorphism && F::Polymorphism.IsEnabled()) {
        F::Polymorphism.SyncViewModelToActiveWeapon();
    }
    m_cachedWeaponEntIdx = weapon->entindex();
    m_cachedWeaponId = weapon->GetWeaponID();
    m_cachedIsDualPistol = IsDualPistolCheck(weapon);
    CacheAdsAnimations(viewModel);
    CacheMixedAnimations(viewModel);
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

    if (G::Vars.adsLog) spdlog::info("[ADS] PreserveRestore: act={} level={} mixed={} seq={} weapon={} ent={}",
        serverAct, (int)m_adsState, m_isMixed, seq, weaponId, weapon->entindex());
    return seq;
}

void AdsSupport::LoadConfig(const nlohmann::json& doc) {
    if (!doc.contains("AdsSupport")) return;
    const auto& ads = doc["AdsSupport"];
    G::Vars.enableAdsSupport      = ads.value("EnableAdsSupport", false);
    G::Vars.adsLog                = ads.value("AdsLog", false);
    G::Vars.adsDisableFireDuringTransition = ads.value("DisableFireDuringTransition", true);
    G::Vars.adsDisableMiddleMouseToggle    = ads.value("DisableMiddleMouseToggle", false);
    G::Vars.adsDisableUseToggle            = ads.value("adsDisableUseToggle", false);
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
    G::Vars.adsPreserveSwitchMelee        = ads.value("PreserveSwitchMelee", true);
}

void AdsSupport::SaveConfig(nlohmann::json& doc) const {
    doc["AdsSupport"]["EnableAdsSupport"]      = G::Vars.enableAdsSupport;
    doc["AdsSupport"]["AdsLog"]                = G::Vars.adsLog;
    doc["AdsSupport"]["DisableFireDuringTransition"] = G::Vars.adsDisableFireDuringTransition;
    doc["AdsSupport"]["DisableMiddleMouseToggle"]    = G::Vars.adsDisableMiddleMouseToggle;
    doc["AdsSupport"]["adsDisableUseToggle"]         = G::Vars.adsDisableUseToggle;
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
    doc["AdsSupport"]["PreserveSwitchMelee"]        = G::Vars.adsPreserveSwitchMelee;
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
    m_cachedWeaponEntIdx = -1;
    m_cachedWeaponId = -1;
    m_cachedIsDualPistol = false;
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
