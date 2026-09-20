#pragma once

#include "../../../sdk/SDK.h"

namespace F {

struct EmptyReloadChoice {
    int sourceActivity = -1;
    int selectedActivity = -1;
    int selectedSequence = -1;
};

class EmptyReloadController {
public:
    void OnReloadPressed();
    void ObserveActivity(C_TerrorWeapon* weapon, int activity);
    bool TryResolve(C_BaseViewModel* viewModel, C_TerrorWeapon* weapon,
        int sourceActivity, EmptyReloadChoice& choice);
    bool TryReuseDecision(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int observedActivity,
        bool allowUnappliedParityReuse, EmptyReloadChoice& choice);
    bool WasLayerAppliedThisFrame(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int sourceActivity) const;
    void MarkLayerApplied(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int sourceActivity);
    void Clear(const char* reason = nullptr);

private:
    static constexpr float DECISION_TIMEOUT = 1.0f;

    struct ReloadInputSnapshot {
        bool active = false;
        int weaponEntIndex = -1;
        int weaponId = -1;
        int clip = -1;
        float expiresAt = 0.0f;
    };

    struct ReloadDecision {
        bool active = false;
        int weaponEntIndex = -1;
        int weaponId = -1;
        int sourceActivity = -1;
        int selectedActivity = -1;
        int selectedSequence = -1;
        int viewModelModelIndex = -1;
        float expiresAt = 0.0f;
        int appliedFrame = -1;
    };

    static int NormalizeWeaponId(C_TerrorWeapon* weapon);
    static bool IsEligibleWeapon(int weaponId);
    static bool IsSupportedSourceActivity(int activity);
    static int NormalEmptyActivity(int sourceActivity);
    static int AdsReloadActivity(int adsLevel, bool empty);
    static int MixedReloadActivity(int adsLevel, bool empty);
    static float Now();

    bool DecisionMatches(C_BaseViewModel* viewModel,
        C_TerrorWeapon* weapon, int sourceActivity) const;
    void ClearSnapshot();
    void ClearDecision();

    ReloadInputSnapshot m_snapshot;
    ReloadDecision m_decision;
};

inline EmptyReloadController EmptyReloadMgr;

} // namespace F
